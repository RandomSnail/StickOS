#include "stickos_v1.h"

static uint16_t* fb = 0;
static int       started = 0;
static int       fetched_initial = 0;
static int       show_vault = 0;
static uint32_t  last_poll_ms = 0;
static char      uid_str[36] = "No tag scanned yet";
static char      status_msg[38] = "Wake ChameleonUltra (tap btn)";
static char      vault_lines[5][34];
static int       vault_cnt = 0;

static void fmt_uid(char* out, const char* tag_type, const uint8_t* uid, uint32_t len) {
    const char* H = "0123456789ABCDEF";
    int p = 0;
    while (tag_type[p]) { out[p] = tag_type[p]; p++; }
    for (uint32_t i = 0; i < len && i < 10 && p < 32; ++i) {
        if (i > 0) out[p++] = ':';
        out[p++] = H[(uid[i] >> 4) & 0xF];
        out[p++] = H[uid[i] & 0xF];
    }
    out[p] = 0;
}

static void set_msg(const char* s) {
    int i = 0;
    while (s[i] && i < 37) { status_msg[i] = s[i]; i++; }
    status_msg[i] = 0;
}

static void fmt_bat(char* out, uint32_t packed) {
    uint32_t pct = packed & 0xFFu;
    uint32_t mv  = (packed >> 16) & 0xFFFFu;
    int p = 0;
    if (pct >= 100) { out[p++] = '1'; out[p++] = '0'; out[p++] = '0'; }
    else {
        if (pct >= 10) out[p++] = (char)('0' + (pct / 10) % 10);
        out[p++] = (char)('0' + (pct % 10));
    }
    out[p++] = '%'; out[p++] = ' ';
    out[p++] = (char)('0' + (mv / 1000) % 10);
    out[p++] = '.';
    out[p++] = (char)('0' + (mv / 100) % 10);
    out[p++] = 'V';
    out[p]   = 0;
}

static void load_vault_preview(void) {
    vault_cnt = 0;
    int32_t fd = vfs_open("vault.txt", VFS_MODE_READ);
    if (fd < 0) return;
    char buf[384];
    int32_t n = vfs_read(fd, buf, sizeof(buf) - 1);
    vfs_close(fd);
    if (n <= 0) return;
    buf[n] = 0;

    int pos = 0;
    while (pos < n) {
        char line[34]; int k = 0;
        while (pos < n && buf[pos] != '\n' && buf[pos] != '\r') {
            if (k < 33) line[k++] = buf[pos];
            pos++;
        }
        line[k] = 0;
        while (pos < n && (buf[pos] == '\n' || buf[pos] == '\r')) pos++;
        if (k == 0) continue;
        // Rolling keep last 5 lines
        if (vault_cnt < 5) {
            for (int i = 0; i <= k; ++i) vault_lines[vault_cnt][i] = line[i];
            vault_cnt++;
        } else {
            for (int r = 0; r < 4; ++r)
                for (int i = 0; i < 34; ++i) vault_lines[r][i] = vault_lines[r + 1][i];
            for (int i = 0; i <= k; ++i) vault_lines[4][i] = line[i];
        }
    }
}

static void log_uid_to_vault(const char* line) {
    int32_t fd = vfs_open("vault.txt", VFS_MODE_APPEND);
    if (fd >= 0) {
        uint32_t len = 0;
        while (line[len]) len++;
        vfs_write(fd, line, len);
        vfs_write(fd, "\n", 1);
        vfs_close(fd);
    }
    load_vault_preview();
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    started = cu_start();
    fetched_initial = 0;
    show_vault = 0;
    last_poll_ms = 0;
    load_vault_preview();
    sys_log("chameleon_ctrl.wasm v2 started (BLE NUS + Offline Vault Viewer)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    if (!started) started = cu_start();

    uint32_t state = 0, slot = 0, mode = 0, bat = 0;
    char dev_name[24], slot_nick[24];
    for (int i = 0; i < 24; ++i) { dev_name[i] = 0; slot_nick[i] = 0; }
    cu_get_status(&state, &slot, &mode, &bat, dev_name, slot_nick);

    uint32_t now = sys_millis();
    if (state == CU_STATE_READY && !fetched_initial) {
        fetched_initial = 1;
        cu_refresh();
        cu_get_status(&state, &slot, &mode, &bat, dev_name, slot_nick);
        set_msg("Connected! [A]Scan [B]Slot");
    } else if (state != CU_STATE_READY) {
        fetched_initial = 0;
    }

    uint32_t inp = input_poll();

    if (state == CU_STATE_READY && !show_vault) {
        if (inp & INPUT_KEY2_CLICK) {
            uint32_t next_slot = (slot + 1u) & 7u;
            if (cu_set_slot(next_slot)) {
                cu_get_status(&state, &slot, &mode, &bat, dev_name, slot_nick);
                set_msg("Switched Chameleon Slot!");
            }
        }
        if (inp & INPUT_KEY1_CLICK) {
            set_msg("Scanning HF/LF Tag...");
            gfx_rect(0, 102, STICKOS_FB_W, 16, COL_DARKBG);
            gfx_text(6, 105, status_msg, COL_YELLOW, COL_DARKBG);
            gfx_present();

            uint8_t uid[10]; uint32_t ulen = 0, meta = 0;
            if (cu_scan_tag(0, uid, &ulen, &meta)) {
                fmt_uid(uid_str, "HF ", uid, ulen);
                log_uid_to_vault(uid_str);
                audio_tone(1480, 45);
                set_msg("HF Tag Saved to Vault!");
            } else if (cu_scan_tag(1, uid, &ulen, &meta)) {
                fmt_uid(uid_str, "LF ", uid, ulen);
                log_uid_to_vault(uid_str);
                audio_tone(1200, 45);
                set_msg("LF EM410x Saved to Vault!");
            } else {
                set_msg("No HF/LF tag near antenna");
            }
        }
        if (inp & INPUT_KEY1_LONG) {
            uint32_t next_m = mode ? 0u : 1u;
            if (cu_set_mode(next_m)) {
                set_msg(next_m ? "Mode -> READER" : "Mode -> EMULATOR");
            }
        }
        if (now - last_poll_ms > 6000) {
            last_poll_ms = now;
            cu_refresh();
        }
    } else {
        // Offline or Vault mode controls
        if (inp & INPUT_KEY2_CLICK) {
            show_vault = !show_vault;
            if (show_vault) load_vault_preview();
        }
        if ((inp & INPUT_KEY1_CLICK) && state != CU_STATE_READY) {
            cu_stop();
            started = cu_start();
            set_msg("Re-scanning BLE NUS...");
        }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, show_vault ? "CHAMELEON VAULT" : "CHAMELEON ULTRA", COL_CYAN, COL_SLATE);

    if (show_vault) {
        gfx_text(168, 4, "vault.txt", COL_YELLOW, COL_SLATE);
        gfx_round_rect(6, 20, 228, 82, 5, COL_SLATE);
        if (vault_cnt == 0) {
            gfx_text(18, 52, "Vault empty. Scan tags first!", rgb565(160, 180, 200), COL_SLATE);
        } else {
            for (int i = 0; i < vault_cnt; ++i) {
                gfx_text(12, 26 + i * 14, vault_lines[i], COL_GREEN, COL_SLATE);
            }
        }
        gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
        gfx_text(4, 123, "[B]Back to Live   Hold[B]Exit", COL_WHITE, COL_SLATE);
    } else if (state == CU_STATE_READY) {
        char bstr[16];
        fmt_bat(bstr, bat);
        gfx_text(162, 4, bstr, COL_GREEN, COL_SLATE);

        // Big 2x slot badge on left + nickname/mode card on right
        gfx_round_rect(6, 21, 46, 38, 5, rgb565(25, 80, 140));
        char snum[4] = {'S', (char)('1' + (slot & 7u)), 0};
        gfx_text_scaled(16, 32, snum, COL_YELLOW, COL_TRANSPARENT, 2);

        gfx_round_rect(58, 21, 176, 38, 5, COL_SLATE);
        uint16_t mcol = mode ? COL_ORANGE : COL_GREEN;
        gfx_text(64, 26, mode ? "MODE: READER" : "MODE: EMULATOR", mcol, COL_SLATE);
        gfx_text(64, 42, slot_nick[0] ? slot_nick : "Unnamed Slot", COL_WHITE, COL_SLATE);

        gfx_round_rect(6, 64, 228, 30, 5, rgb565(18, 32, 48));
        gfx_text(12, 68, "LAST SCANNED UID:", rgb565(140, 170, 195), rgb565(18, 32, 48));
        gfx_text(12, 80, uid_str, COL_CYAN, rgb565(18, 32, 48));

        gfx_text(6, 102, status_msg, COL_YELLOW, COL_DARKBG);
        gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
        gfx_text(4, 123, "[A]Scan Hold[A]Mode [B]Slot", COL_WHITE, COL_SLATE);
    } else {
        const char* st_txt = "BLE Scanning...";
        if (state == CU_STATE_CONNECTING)       st_txt = "Connecting GATT...";
        else if (state == CU_STATE_DISCOVERING) st_txt = "Discovering NUS...";
        else if (state == CU_STATE_ERROR)       st_txt = "BLE Error - [A]Retry";

        gfx_round_rect(10, 26, 220, 62, 6, COL_SLATE);
        gfx_text_scaled(24, 34, st_txt, COL_YELLOW, COL_TRANSPARENT, 1);
        gfx_text(24, 52, "Tap button on ChameleonUltra", COL_WHITE, COL_SLATE);
        gfx_text(24, 68, "Press [B] to view saved Vault", COL_CYAN, COL_SLATE);

        gfx_text(6, 102, status_msg, COL_YELLOW, COL_DARKBG);
        gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
        gfx_text(4, 123, "[A]Rescan [B]Vault Hold[B]Exit", COL_WHITE, COL_SLATE);
    }

    gfx_present();
    sys_yield();
}
