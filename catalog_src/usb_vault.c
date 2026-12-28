#include "../apps_demo/include/stickos_v1.h"

// PIN-Locked (A-B-A) USB Hardware Password & Snippet Vault
// Loads custom entries from /data/usb_vault/vault.txt (format: Label:Text per line)
#define MAX_VAULT 12

static uint16_t* fb = 0;
static int       unlocked = 0, pin_step = 0, hid_on = 0, sel = 0, mask_val = 1;
static uint32_t  last_act_ms = 0;
static char      msg[38] = "Unlock PIN: [A] -> [B] -> [A]";

static char      labels[MAX_VAULT][24];
static char      values[MAX_VAULT][64];
static int       item_cnt = 0;

static void cp(char* d, const char* s, int m) {
    int i = 0; while (s[i] && i < m - 1) { d[i] = s[i]; i++; } d[i] = 0;
}

static void fmt_u32(char* out, uint32_t v) {
    char t[12]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 10) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < n; ++i) out[i] = t[n - 1 - i];
    out[n] = 0;
}

static void load_vault(void) {
    item_cnt = 0;
    int32_t fd = vfs_open("vault.txt", VFS_MODE_READ);
    if (fd >= 0) {
        char buf[1024];
        int32_t n = vfs_read(fd, buf, sizeof(buf) - 1);
        vfs_close(fd);
        if (n > 0) {
            buf[n] = 0;
            int p = 0;
            while (p < n && item_cnt < MAX_VAULT) {
                char ln[92]; int k = 0;
                while (p < n && buf[p] != '\n' && buf[p] != '\r') {
                    if (k < 91) ln[k++] = buf[p];
                    p++;
                }
                ln[k] = 0;
                while (p < n && (buf[p] == '\n' || buf[p] == '\r')) p++;
                if (k < 3 || ln[0] == '#') continue;
                int sep = -1;
                for (int i = 0; i < k; ++i) {
                    if (ln[i] == ':' || ln[i] == '=') { sep = i; break; }
                }
                if (sep > 0 && sep + 1 < k) {
                    ln[sep] = 0;
                    cp(labels[item_cnt], ln, 24);
                    cp(values[item_cnt], ln + sep + 1, 62);
                    int vl = 0; while (values[item_cnt][vl]) vl++;
                    values[item_cnt][vl] = '\n';
                    values[item_cnt][vl + 1] = 0;
                    item_cnt++;
                }
            }
        }
    }
    if (item_cnt == 0) {
        cp(labels[0], "SSH Lab Server",   24); cp(values[0], "ssh admin@192.168.1.10\n", 64);
        cp(labels[1], "Wi-Fi Guest Key",  24); cp(values[1], "StickOS-Guest-2026!\n",    64);
        cp(labels[2], "Git Status Macro", 24); cp(values[2], "git status -sb\n",         64);
        cp(labels[3], "Docker PS Quick",  24); cp(values[3], "docker ps --format table\n", 64);
        item_cnt = 4;
    }
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    unlocked = 0; pin_step = 0; hid_on = 0; sel = 0; mask_val = 1;
    last_act_ms = sys_millis();
    load_vault();
    sys_log("usb_vault.wasm initialized (VFS vault.txt + auto-lock)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t now = sys_millis();
    uint32_t inp = input_poll();

    if (!unlocked) {
        if (inp & INPUT_KEY1_CLICK) {
            if (pin_step == 0 || pin_step == 2) {
                pin_step++;
                audio_tone(1150 + (uint32_t)pin_step * 220u, 30);
                if (pin_step >= 3) {
                    unlocked = 1;
                    last_act_ms = now;
                    hid_on = usb_set_mode(USB_MODE_HID);
                    cp(msg, hid_on ? "Unlocked! Plug USB-C & press [A]" : "Unlocked (HID unavailable)", 38);
                }
            } else { pin_step = 0; audio_tone(300, 70); cp(msg, "Wrong PIN! Try [A]->[B]->[A]", 38); }
        } else if (inp & INPUT_KEY2_CLICK) {
            if (pin_step == 1) { pin_step++; audio_tone(1370, 30); }
            else               { pin_step = 0; audio_tone(300, 70); cp(msg, "Wrong PIN! Try [A]->[B]->[A]", 38); }
        }
    } else {
        // 60-second idle auto-lock for security
        if (now - last_act_ms >= 60000u) {
            unlocked = 0; pin_step = 0;
            usb_set_mode(USB_MODE_STUDIO);
            audio_tone(520, 60);
            cp(msg, "Auto-locked after 60s idle", 38);
        } else {
            if (inp & INPUT_KEY2_CLICK) {
                sel = (sel + 1) % item_cnt;
                last_act_ms = now;
            }
            if (inp & INPUT_KEY1_LONG) {
                mask_val = !mask_val;
                last_act_ms = now;
                audio_tone(980, 25);
                cp(msg, mask_val ? "Preview masked (****)" : "Showing plaintext preview", 38);
            } else if (inp & INPUT_KEY1_CLICK) {
                last_act_ms = now;
                if (usb_is_mounted()) {
                    usb_hid_type(values[sel]);
                    cp(msg, "Typed entry via USB-HID!", 38);
                    audio_tone(1560, 45);
                } else {
                    cp(msg, "USB-HID not mounted on PC/Phone", 38);
                    audio_tone(400, 50);
                }
            }
        }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "USB VAULT", COL_ORANGE, COL_SLATE);
    if (unlocked) {
        uint32_t rem = (now - last_act_ms < 60000u) ? (60u - (now - last_act_ms) / 1000u) : 0u;
        char tb[14] = "LOCK:00s";
        tb[5] = (char)('0' + (rem / 10u) % 10u);
        tb[6] = (char)('0' + (rem % 10u));
        gfx_text(112, 4, tb, rem <= 10 ? COL_RED : COL_YELLOW, COL_SLATE);
        gfx_text(182, 4, usb_is_mounted() ? "HID OK" : "NO USB", usb_is_mounted() ? COL_GREEN : COL_ORANGE, COL_SLATE);
    } else {
        gfx_text(182, 4, "LOCKED", COL_RED, COL_SLATE);
    }

    if (!unlocked) {
        gfx_round_rect(14, 24, 212, 74, 8, COL_SLATE);
        gfx_text_scaled(52, 32, "PIN REQUIRED", COL_ORANGE, COL_TRANSPARENT, 2);
        gfx_text(30, 56, "Sequence: [A] -> [B] -> [A]", COL_WHITE, COL_SLATE);
        for (int i = 0; i < 3; ++i)
            gfx_round_rect(72 + i * 34, 72, 24, 14, 4, i < pin_step ? COL_GREEN : rgb565(35, 50, 70));
    } else {
        int vis = 3;
        int sc = (sel >= vis) ? (sel - vis + 1) : 0;
        for (int r = 0; r < vis && (sc + r) < item_cnt; ++r) {
            int i = sc + r;
            int y = 20 + r * 20;
            uint16_t bg = (i == sel) ? rgb565(25, 80, 140) : COL_SLATE;
            gfx_round_rect(6, y, 228, 17, 4, bg);
            char idx_s[6]; fmt_u32(idx_s, (uint32_t)(i + 1));
            gfx_text(10, y + 5, idx_s, COL_YELLOW, bg);
            gfx_text(26, y + 5, labels[i], i == sel ? COL_WHITE : COL_CYAN, bg);
        }
        // Preview strip for selected entry
        gfx_round_rect(6, 82, 228, 17, 4, rgb565(12, 20, 30));
        if (mask_val) {
            gfx_text(10, 87, "VAL: **************** (Hold[A]Peek)", rgb565(130, 155, 180), rgb565(12, 20, 30));
        } else {
            char pv[36]; cp(pv, values[sel], 35);
            for (int k = 0; pv[k]; ++k) if (pv[k] == '\n') pv[k] = 0;
            gfx_text(10, 87, pv, COL_GREEN, rgb565(12, 20, 30));
        }
    }

    gfx_text(6, 104, msg, COL_YELLOW, COL_DARKBG);
    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, unlocked ? "[A]Type Hold[A]Peek [B]Next" : "PIN: A, B, A (Push vault.txt)", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
