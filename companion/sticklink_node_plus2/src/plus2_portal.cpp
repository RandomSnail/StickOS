#include "plus2_portal.h"
#include "plus2_hw.h"
#include "plus2_link.h"
#include "plus2_vfs.h"
#include "plus2_wasm.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include <M5Unified.h>
#include <esp_heap_caps.h>
#include <esp_http_server.h>
#include <esp_log.h>
#include <esp_ota_ops.h>
#include <esp_system.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

namespace plus2 {

static const char* TAG = "plus2_portal";
static httpd_handle_t s_httpd = nullptr;
static bool s_running = false;

static std::string url_decode(const char* s) {
    std::string out;
    if (!s) return out;
    while (*s) {
        if (*s == '%' && s[1] && s[2]) {
            char hex[3] = {s[1], s[2], 0};
            out.push_back(static_cast<char>(std::strtol(hex, nullptr, 16)));
            s += 3;
        } else if (*s == '+') {
            out.push_back(' ');
            ++s;
        } else {
            out.push_back(*s++);
        }
    }
    return out;
}

static std::string get_qparam(httpd_req_t* req, const char* key) {
    size_t qlen = httpd_req_get_url_query_len(req);
    if (qlen == 0 || qlen > 384) return "";
    std::string q(qlen + 1, '\0');
    if (httpd_req_get_url_query_str(req, &q[0], qlen + 1) != ESP_OK) return "";
    char val[128]{};
    if (httpd_query_key_value(q.c_str(), key, val, sizeof(val)) != ESP_OK) return "";
    return url_decode(val);
}

static esp_err_t redirect_home(httpd_req_t* req) {
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", "/");
    return httpd_resp_send(req, "", 0);
}

static esp_err_t h_root(httpd_req_t* req) {
    auto ws   = wasm_get_status();
    auto vfs  = vfs_get_info();
    auto apps = vfs_get_apps();
    auto pks  = vfs_list_packs();
    uint32_t mask = hw_app_mask_get();

    std::string h;
    h.reserve(4096);
    h += "<!doctype html><html><head><meta name='viewport' content='width=device-width,initial-scale=1'>"
         "<title>StickOS Plus2 v3.0 Studio</title>"
         "<style>body{background:#0b1017;color:#e6eef8;font-family:system-ui,sans-serif;padding:14px;max-width:560px;margin:auto;}"
         ".card{background:#121a24;border:1px solid #243244;border-radius:10px;padding:13px;margin:11px 0;}"
         "h2,h3{color:#22d3ee;margin:0 0 8px;}label{display:flex;align-items:center;gap:8px;padding:4px 0;}"
         "button,input[type=text],input[type=file]{padding:8px;border-radius:6px;border:1px solid #334;background:#1b2635;color:#fff;width:100%;box-sizing:border-box;margin:4px 0;}"
         "button{background:#0284c7;font-weight:600;cursor:pointer;}button.sm{width:auto;padding:4px 9px;font-size:.82rem;}"
         "button.del{background:#b91c1c;}button.run{background:#059669;}"
         ".row{display:flex;justify-content:space-between;align-items:center;gap:6px;border-bottom:1px solid #1e293b;padding:5px 0;}"
         "a{color:#34d399;text-decoration:none;}</style></head><body>";

    char buf[256];
    std::snprintf(buf, sizeof(buf),
                  "<h2>StickOS Plus2 OS v3.0 (WAMR)</h2>"
                  "<p>Node: <strong>%s</strong> | Bat: <strong>%d%%</strong> | PSRAM: <strong>%lu/%lu KB</strong> | "
                  "<a href='/stats'>/stats</a></p>",
                  hw_prefs().node_name, static_cast<int>(hw_battery_pct()),
                  (unsigned long)(ws.psram_free / 1024), (unsigned long)(ws.psram_total / 1024));
    h += buf;

    // 1. Modular .wasm Cartridges
    h += "<div class='card'><h3>Modular .wasm Cartridges (/flash/apps/)</h3>";
    if (apps.empty()) {
        h += "<p style='color:#94a3b8'>No .wasm cartridges installed yet.</p>";
    } else {
        for (const auto& a : apps) {
            std::snprintf(buf, sizeof(buf),
                          "<div class='row'><span><b>[W] %s</b> (%lu B)</span>"
                          "<span><a href='/run_wasm?id=%s'><button class='sm run' type='button'>Run</button></a> "
                          "<a href='/del_wasm?id=%s'><button class='sm del' type='button'>Del</button></a></span></div>",
                          a.name, (unsigned long)a.wasm_size, a.id, a.id);
            h += buf;
        }
    }
    h += "<input type='file' id='wf' accept='.wasm'>"
         "<button onclick='upWasm()'>Install .wasm Cartridge to Plus2</button>"
         "<div id='wst' style='font-size:.82rem;color:#34d399'></div></div>";

    // 2. Built-in Plus2 Apps
    h += "<div class='card'><h3>Built-In Companion Apps</h3><form action='/save_apps' method='GET'>";
    for (int i = 0; i < BUILTIN_APP_COUNT - 1; ++i) {
        bool on = (mask & (1u << i)) != 0;
        std::snprintf(buf, sizeof(buf),
                      "<label><input type='checkbox' name='a%d' value='1'%s> %s</label>",
                      i, on ? " checked" : "", BUILTIN_APP_TITLES[i]);
        h += buf;
    }
    h += "<button type='submit'>Save Visible Built-Ins</button></form></div>";

    // 3. LittleFS Packs
    std::snprintf(buf, sizeof(buf),
                  "<div class='card'><h3>Custom Packs (/flash/packs/ &middot; %lu/%lu KB)</h3>",
                  (unsigned long)(vfs.used_bytes / 1024), (unsigned long)(vfs.total_bytes / 1024));
    h += buf;
    for (const auto& pk : pks) {
        std::snprintf(buf, sizeof(buf),
                      "<div class='row'><span>%s (%lu B)</span>"
                      "<a href='/del_pack?f=%s'><button class='sm del' type='button'>Remove</button></a></div>",
                      pk.name, (unsigned long)pk.size, pk.name);
        h += buf;
    }
    h += "<input type='file' id='pf' accept='.txt,.ir,.json'>"
         "<button onclick='upPack()'>Upload Pack</button></div>";

    // 4. RTC, Node Name & OTA
    h += "<div class='card'><h3>RTC Sync, Name &amp; Wi-Fi OTA</h3>"
         "<button onclick=\"fetch('/set_time?epoch='+Math.floor(Date.now()/1000)).then(r=>r.text()).then(alert)\">1-Click Sync BM8563 RTC</button>"
         "<form action='/set_name' method='GET'><input type='text' name='n' value='";
    h += hw_prefs().node_name;
    h += "' maxlength='15'><button type='submit'>Save Node Name</button></form>"
         "<input type='file' id='of' accept='.bin'>"
         "<button onclick='upOta()'>Flash Firmware OTA (.bin)</button>"
         "<div id='ost' style='font-size:.82rem;color:#fbbf24'></div></div>"
         "<script>"
         "async function upWasm(){const f=wf.files[0];if(!f)return;const id=f.name.replace(/\\.wasm$/i,'').replace(/[^a-zA-Z0-9_-]/g,'_').slice(0,28);"
         "wst.textContent='Uploading '+f.name+'...';const r=await fetch('/upload_wasm?id='+encodeURIComponent(id)+'&name='+encodeURIComponent(id),{method:'POST',body:f});"
         "wst.textContent=await r.text();setTimeout(()=>location.reload(),600);}"
         "async function upPack(){const f=pf.files[0];if(!f)return;await fetch('/upload_pack?f='+encodeURIComponent(f.name),{method:'POST',body:f});location.reload();}"
         "async function upOta(){const f=of.files[0];if(!f)return;ost.textContent='Flashing OTA... do not unplug!';"
         "const r=await fetch('/ota',{method:'POST',body:f});ost.textContent=await r.text();}"
         "</script></body></html>";

    httpd_resp_set_type(req, "text/html");
    return httpd_resp_send(req, h.c_str(), h.size());
}

static esp_err_t h_stats(httpd_req_t* req) {
    auto ws  = wasm_get_status();
    auto vfs = vfs_get_info();
    char j[384];
    std::snprintf(j, sizeof(j),
                  "{\"device\":\"M5StickC-Plus2\",\"node\":\"%s\",\"fw\":\"Plus2 OS v3.0 (WAMR)\","
                  "\"battery_pct\":%d,\"battery_mv\":%d,\"free_heap\":%lu,"
                  "\"psram_free\":%lu,\"psram_total\":%lu,\"uptime_s\":%lu,"
                  "\"wasm_apps\":%u,\"fs_used\":%lu,\"fs_total\":%lu}",
                  hw_prefs().node_name, static_cast<int>(hw_battery_pct()), static_cast<int>(hw_battery_mv()),
                  (unsigned long)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                  (unsigned long)ws.psram_free, (unsigned long)ws.psram_total,
                  (unsigned long)(hw_millis() / 1000u),
                  (unsigned)vfs_get_apps().size(),
                  (unsigned long)vfs.used_bytes, (unsigned long)vfs.total_bytes);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, j);
}

static esp_err_t h_save_apps(httpd_req_t* req) {
    uint32_t mask = (1u << APP_SETTINGS);
    for (int i = 0; i < BUILTIN_APP_COUNT - 1; ++i) {
        char k[8];
        std::snprintf(k, sizeof(k), "a%d", i);
        if (!get_qparam(req, k).empty()) mask |= (1u << i);
    }
    hw_app_mask_set(mask);
    return redirect_home(req);
}

static esp_err_t h_set_time(httpd_req_t* req) {
    auto ep = get_qparam(req, "epoch");
    if (!ep.empty()) {
        hw_rtc_set_epoch(static_cast<uint32_t>(std::strtoul(ep.c_str(), nullptr, 10)));
        return httpd_resp_sendstr(req, "BM8563 RTC Synced!");
    }
    httpd_resp_set_status(req, "400 Bad Request");
    return httpd_resp_sendstr(req, "Missing epoch");
}

static esp_err_t h_set_name(httpd_req_t* req) {
    auto nm = get_qparam(req, "n");
    if (!nm.empty()) {
        std::snprintf(hw_prefs().node_name, sizeof(hw_prefs().node_name), "%s", nm.c_str());
        hw_prefs_save();
    }
    return redirect_home(req);
}

static esp_err_t h_upload_wasm(httpd_req_t* req) {
    auto id = get_qparam(req, "id");
    auto nm = get_qparam(req, "name");
    if (id.empty() || req->content_len <= 0 || req->content_len > 256 * 1024) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "Invalid .wasm upload");
    }
    wasm_unload_if_loaded(id.c_str());
    if (!vfs_wasm_upload_begin(id.c_str(), nm.empty() ? id.c_str() : nm.c_str())) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        return httpd_resp_sendstr(req, "VFS open failed");
    }
    uint8_t buf[1024];
    int rem = req->content_len;
    bool ok = true;
    while (rem > 0) {
        int r = httpd_req_recv(req, reinterpret_cast<char*>(buf),
                               rem > static_cast<int>(sizeof(buf)) ? sizeof(buf) : rem);
        if (r <= 0) { ok = false; break; }
        if (!vfs_wasm_upload_chunk(buf, static_cast<size_t>(r))) { ok = false; break; }
        rem -= r;
    }
    ok = vfs_wasm_upload_end(ok);
    return httpd_resp_sendstr(req, ok ? "Installed .wasm cartridge!" : "Install failed");
}

static esp_err_t h_run_wasm(httpd_req_t* req) {
    auto id = get_qparam(req, "id");
    const auto* a = vfs_find_app(id.c_str());
    if (a) wasm_launch_vfs(a->id, a->name, a->wasm_path);
    return redirect_home(req);
}

static esp_err_t h_del_wasm(httpd_req_t* req) {
    auto id = get_qparam(req, "id");
    if (!id.empty()) {
        wasm_unload_if_loaded(id.c_str());
        vfs_wasm_delete_app(id.c_str());
    }
    return redirect_home(req);
}

static esp_err_t h_upload_pack(httpd_req_t* req) {
    auto fn = get_qparam(req, "f");
    if (fn.empty() || req->content_len <= 0 || req->content_len > 64 * 1024) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "Invalid pack");
    }
    std::string data;
    data.resize(static_cast<size_t>(req->content_len));
    int off = 0;
    while (off < req->content_len) {
        int r = httpd_req_recv(req, &data[off], req->content_len - off);
        if (r <= 0) return httpd_resp_send_500(req);
        off += r;
    }
    vfs_write_pack(fn.c_str(), reinterpret_cast<const uint8_t*>(data.data()), data.size());
    return httpd_resp_sendstr(req, "OK");
}

static esp_err_t h_del_pack(httpd_req_t* req) {
    auto fn = get_qparam(req, "f");
    if (!fn.empty()) vfs_delete_pack(fn.c_str());
    return redirect_home(req);
}

static esp_err_t h_ota(httpd_req_t* req) {
    const esp_partition_t* part = esp_ota_get_next_update_partition(nullptr);
    if (!part || req->content_len <= 0) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        return httpd_resp_sendstr(req, "No OTA partition");
    }
    esp_ota_handle_t ota = 0;
    if (esp_ota_begin(part, OTA_SIZE_UNKNOWN, &ota) != ESP_OK) {
        return httpd_resp_send_500(req);
    }
    uint8_t buf[1024];
    int rem = req->content_len;
    bool ok = true;
    while (rem > 0) {
        int r = httpd_req_recv(req, reinterpret_cast<char*>(buf),
                               rem > static_cast<int>(sizeof(buf)) ? sizeof(buf) : rem);
        if (r <= 0) { ok = false; break; }
        if (esp_ota_write(ota, buf, static_cast<size_t>(r)) != ESP_OK) { ok = false; break; }
        rem -= r;
    }
    if (ok && esp_ota_end(ota) == ESP_OK && esp_ota_set_boot_partition(part) == ESP_OK) {
        httpd_resp_sendstr(req, "OTA OK! Rebooting...");
        vTaskDelay(pdMS_TO_TICKS(350));
        esp_restart();
        return ESP_OK;
    }
    esp_ota_abort(ota);
    httpd_resp_set_status(req, "500 Internal Server Error");
    return httpd_resp_sendstr(req, "OTA Failed");
}

bool portal_start() {
    if (s_running) return true;
    wasm_stop_active();
    link_pause_for_wifi();

    esp_wifi_stop();
    esp_wifi_set_mode(WIFI_MODE_AP);
    wifi_config_t ap{};
    std::snprintf(reinterpret_cast<char*>(ap.ap.ssid), sizeof(ap.ap.ssid), "Plus2-Setup");
    ap.ap.ssid_len       = static_cast<uint8_t>(std::strlen("Plus2-Setup"));
    ap.ap.channel        = 1;
    ap.ap.max_connection = 4;
    ap.ap.authmode       = WIFI_AUTH_OPEN;
    esp_wifi_set_config(WIFI_IF_AP, &ap);
    if (esp_wifi_start() != ESP_OK) return false;

    httpd_config_t hcfg = HTTPD_DEFAULT_CONFIG();
    hcfg.max_uri_handlers = 14;
    hcfg.stack_size       = 6144;
    if (httpd_start(&s_httpd, &hcfg) != ESP_OK) {
        ESP_LOGE(TAG, "httpd_start failed");
        return false;
    }

    const httpd_uri_t uris[] = {
        {"/",            HTTP_GET,  h_root,        nullptr},
        {"/stats",       HTTP_GET,  h_stats,       nullptr},
        {"/save_apps",   HTTP_GET,  h_save_apps,   nullptr},
        {"/set_time",    HTTP_GET,  h_set_time,    nullptr},
        {"/set_name",    HTTP_GET,  h_set_name,    nullptr},
        {"/upload_wasm", HTTP_POST, h_upload_wasm, nullptr},
        {"/run_wasm",    HTTP_GET,  h_run_wasm,    nullptr},
        {"/del_wasm",    HTTP_GET,  h_del_wasm,    nullptr},
        {"/upload_pack", HTTP_POST, h_upload_pack, nullptr},
        {"/del_pack",    HTTP_GET,  h_del_pack,    nullptr},
        {"/ota",         HTTP_POST, h_ota,         nullptr},
    };
    for (const auto& u : uris) httpd_register_uri_handler(s_httpd, &u);

    s_running = true;
    return true;
}

void portal_stop() {
    if (!s_running) return;
    if (s_httpd) { httpd_stop(s_httpd); s_httpd = nullptr; }
    s_running = false;
    link_resume_espnow();
}

bool portal_is_running() { return s_running; }

} // namespace plus2
