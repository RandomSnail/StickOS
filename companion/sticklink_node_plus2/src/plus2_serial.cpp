#include "plus2_serial.h"
#include "plus2_hw.h"
#include "plus2_link.h"
#include "plus2_vfs.h"
#include "plus2_wasm.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <M5Unified.h>
#include <driver/uart.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

namespace plus2 {

static std::string s_line;
static bool        s_uart0_ready = false;

static int b64_val(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

static std::vector<uint8_t> b64_decode(const char* s) {
    std::vector<uint8_t> out;
    if (!s) return out;
    out.reserve(std::strlen(s) * 3 / 4 + 4);
    uint32_t acc = 0; int bits = 0;
    for (const char* p = s; *p; ++p) {
        int v = b64_val(*p);
        if (v < 0) continue;
        acc = (acc << 6) | static_cast<uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<uint8_t>((acc >> bits) & 0xFFu));
        }
    }
    return out;
}

static void write_str(const std::string& s) {
    if (s_uart0_ready) {
        uart_write_bytes(UART_NUM_0, s.data(), s.size());
    } else {
        std::fwrite(s.data(), 1, s.size(), stdout);
        std::fflush(stdout);
    }
}

static void send_info_json(int active_builtin) {
    auto dt   = M5.Rtc.getDateTime();
    auto& pr  = hw_prefs();
    auto& lk  = link_get_stats();
    auto vfs  = vfs_get_info();
    auto ws   = wasm_get_status();
    uint32_t mask = hw_app_mask_get();

    char rstr[24];
    if (dt.date.year >= 2024 && dt.time.hours >= 0 && dt.time.hours <= 23) {
        std::snprintf(rstr, sizeof(rstr), "%04d-%02d-%02d %02d:%02d:%02d",
                      dt.date.year, dt.date.month, dt.date.date,
                      dt.time.hours, dt.time.minutes, dt.time.seconds);
    } else {
        std::snprintf(rstr, sizeof(rstr), "Unsynced");
    }

    std::string out;
    out.reserve(2048);
    char b[512];
    std::snprintf(b, sizeof(b),
                  "<<<{\"ok\":true,\"device\":\"M5StickC-Plus2\",\"fw\":\"Plus2 OS v3.0 (WAMR)\","
                  "\"node\":\"%s\",\"battery_pct\":%d,\"battery_mv\":%d,"
                  "\"free_heap\":%lu,\"psram_free\":%lu,\"psram_total\":%lu,"
                  "\"uptime_s\":%lu,\"rotation\":%u,\"brightness\":%u,\"volume\":%u,"
                  "\"app_mask\":%lu,\"active_app\":%d,"
                  "\"rx_count\":%lu,\"tx_count\":%lu,\"last_hub\":\"%s\",\"last_via\":\"%s\","
                  "\"rtc_time\":\"%s\",\"rtc_epoch\":%lu,"
                  "\"fs_used\":%lu,\"fs_total\":%lu,"
                  "\"wasm_running\":%s,\"wasm_active_id\":\"%s\",\"wasm_active_name\":\"%s\",",
                  pr.node_name, static_cast<int>(hw_battery_pct()), static_cast<int>(hw_battery_mv()),
                  (unsigned long)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                  (unsigned long)ws.psram_free, (unsigned long)ws.psram_total,
                  (unsigned long)(hw_millis() / 1000u),
                  pr.rotation, pr.brightness, pr.volume,
                  (unsigned long)mask, active_builtin,
                  (unsigned long)lk.rx_count, (unsigned long)lk.tx_count,
                  lk.last_hub, lk.last_via,
                  rstr, (unsigned long)hw_rtc_get_epoch(),
                  (unsigned long)vfs.used_bytes, (unsigned long)vfs.total_bytes,
                  ws.running ? "true" : "false", ws.app_id, ws.app_name);
    out += b;

    out += "\"apps\":[";
    for (int i = 0; i < BUILTIN_APP_COUNT; ++i) {
        if (i > 0) out += ",";
        std::snprintf(b, sizeof(b), "{\"id\":%d,\"name\":\"%s\",\"enabled\":%s}",
                      i, BUILTIN_APP_TITLES[i], (mask & (1u << i)) ? "true" : "false");
        out += b;
    }

    out += "],\"wasm_apps\":[";
    const auto& wapps = vfs_get_apps();
    for (size_t i = 0; i < wapps.size(); ++i) {
        if (i > 0) out += ",";
        std::snprintf(b, sizeof(b), "{\"id\":\"%s\",\"name\":\"%s\",\"size\":%lu}",
                      wapps[i].id, wapps[i].name, (unsigned long)wapps[i].wasm_size);
        out += b;
    }

    out += "],\"packs\":[";
    auto pks = vfs_list_packs();
    for (size_t i = 0; i < pks.size(); ++i) {
        if (i > 0) out += ",";
        std::snprintf(b, sizeof(b), "{\"name\":\"%s\",\"size\":%lu}",
                      pks[i].name, (unsigned long)pks[i].size);
        out += b;
    }
    out += "]}\n";
    write_str(out);
}

static void handle_cmd(const std::string& raw, int* active_builtin) {
    if (raw.empty() || raw[0] != '@') return;

    if (raw == "@INFO" || raw == "@PING") {
        if (raw == "@PING") {
            link_send(SL_CMD_PING, 0, 0, "Studio Ping");
            hw_tone(1200, 40);
        }
        send_info_json(*active_builtin);
    } else if (raw == "@BEEP") {
        hw_tone(1320, 70);
        write_str("<<<{\"ok\":true,\"cmd\":\"BEEP\"}\n");
    } else if (raw.rfind("@APPS ", 0) == 0) {
        uint32_t m = static_cast<uint32_t>(std::strtoul(raw.c_str() + 6, nullptr, 10));
        hw_app_mask_set(m);
        send_info_json(*active_builtin);
    } else if (raw.rfind("@LAUNCH ", 0) == 0) {
        int id = std::atoi(raw.c_str() + 8);
        if (id >= -1 && id < BUILTIN_APP_COUNT) {
            wasm_stop_active();
            hw_grove_set_i2c_mode(false);
            hw_mic_stop();
            *active_builtin = id;
        }
        send_info_json(*active_builtin);
    } else if (raw.rfind("@TIME ", 0) == 0) {
        uint32_t ep = static_cast<uint32_t>(std::strtoul(raw.c_str() + 6, nullptr, 10));
        if (ep > 1700000000u) {
            hw_rtc_set_epoch(ep);
            link_send(SL_CMD_TIME_SYNC, ep, 0, "Studio RTC Sync");
            hw_tone(1400, 45);
        }
        send_info_json(*active_builtin);
    } else if (raw.rfind("@PREF ", 0) == 0) {
        int rot = 1, bri = 180, vol = 150;
        char nm[16]{};
        if (std::sscanf(raw.c_str() + 6, "%d %d %d %15s", &rot, &bri, &vol, nm) >= 3) {
            auto& pr = hw_prefs();
            if (rot == 1 || rot == 3) { pr.rotation = static_cast<uint8_t>(rot); M5.Display.setRotation(pr.rotation); }
            if (bri < 30) bri = 30;
            if (bri > 255) bri = 255;
            if (vol < 0) vol = 0;
            if (vol > 255) vol = 255;
            pr.brightness = static_cast<uint8_t>(bri); M5.Display.setBrightness(pr.brightness);
            pr.volume     = static_cast<uint8_t>(vol); M5.Speaker.setVolume(pr.volume);
            if (nm[0]) std::snprintf(pr.node_name, sizeof(pr.node_name), "%s", nm);
            hw_prefs_save();
        }
        send_info_json(*active_builtin);
    } else if (raw.rfind("@PACK_DEL ", 0) == 0) {
        vfs_delete_pack(raw.c_str() + 10);
        send_info_json(*active_builtin);
    } else if (raw.rfind("@PACK_B64 ", 0) == 0) {
        size_t sp = raw.find(' ', 10);
        if (sp != std::string::npos) {
            std::string fn = raw.substr(10, sp - 10);
            auto bytes = b64_decode(raw.c_str() + sp + 1);
            vfs_write_pack(fn.c_str(), bytes.data(), bytes.size());
        }
        send_info_json(*active_builtin);
    }
    // --- Modular .wasm Cartridge Commands ---
    else if (raw.rfind("@WASM_BEGIN ", 0) == 0) {
        size_t sp = raw.find(' ', 12);
        std::string id = (sp == std::string::npos) ? raw.substr(12) : raw.substr(12, sp - 12);
        std::string nm = id;
        if (sp != std::string::npos) {
            auto d = b64_decode(raw.c_str() + sp + 1);
            if (!d.empty()) nm.assign(reinterpret_cast<const char*>(d.data()), d.size());
        }
        wasm_unload_if_loaded(id.c_str());
        bool ok = vfs_wasm_upload_begin(id.c_str(), nm.c_str());
        write_str(ok ? "<<<{\"ok\":true,\"cmd\":\"WASM_BEGIN\"}\n"
                     : "<<<{\"ok\":false,\"cmd\":\"WASM_BEGIN\"}\n");
    } else if (raw.rfind("@WASM_CHUNK ", 0) == 0) {
        auto bytes = b64_decode(raw.c_str() + 12);
        bool ok = vfs_wasm_upload_chunk(bytes.data(), bytes.size());
        write_str(ok ? "<<<{\"ok\":true,\"cmd\":\"WASM_CHUNK\"}\n"
                     : "<<<{\"ok\":false,\"cmd\":\"WASM_CHUNK\"}\n");
    } else if (raw == "@WASM_END") {
        vfs_wasm_upload_end(true);
        hw_tone(1500, 45);
        send_info_json(*active_builtin);
    } else if (raw.rfind("@WASM_RUN ", 0) == 0) {
        std::string id = raw.substr(10);
        const auto* a = vfs_find_app(id.c_str());
        if (a) {
            *active_builtin = APP_LAUNCHER;
            wasm_launch_vfs(a->id, a->name, a->wasm_path);
        }
        send_info_json(*active_builtin);
    } else if (raw == "@WASM_STOP") {
        wasm_stop_active();
        *active_builtin = APP_LAUNCHER;
        send_info_json(*active_builtin);
    } else if (raw.rfind("@WASM_DEL ", 0) == 0) {
        std::string id = raw.substr(10);
        wasm_unload_if_loaded(id.c_str());
        vfs_wasm_delete_app(id.c_str());
        send_info_json(*active_builtin);
    } else if (raw.rfind("@WASM_DATA ", 0) == 0) {
        size_t s1 = raw.find(' ', 11);
        size_t s2 = (s1 != std::string::npos) ? raw.find(' ', s1 + 1) : std::string::npos;
        if (s1 != std::string::npos && s2 != std::string::npos) {
            std::string id = raw.substr(11, s1 - 11);
            std::string fn = raw.substr(s1 + 1, s2 - s1 - 1);
            auto bytes = b64_decode(raw.c_str() + s2 + 1);
            vfs_write_data_file(id.c_str(), fn.c_str(), bytes.data(), bytes.size());
        }
        send_info_json(*active_builtin);
    }
}

void serial_init() {
    if (s_uart0_ready) return;
    if (uart_driver_install(UART_NUM_0, 4096, 0, 0, nullptr, 0) == ESP_OK) {
        s_uart0_ready = true;
    }
    s_line.reserve(2560);
}

void serial_poll(int* active_builtin_app) {
    if (!s_uart0_ready) return;
    uint8_t buf[256];
    int n = uart_read_bytes(UART_NUM_0, buf, sizeof(buf), 0);
    for (int i = 0; i < n; ++i) {
        char c = static_cast<char>(buf[i]);
        if (c == '\n' || c == '\r') {
            if (!s_line.empty()) {
                handle_cmd(s_line, active_builtin_app);
                s_line.clear();
            }
        } else if (s_line.size() < 4096) {
            s_line.push_back(c);
        }
    }
}

} // namespace plus2
