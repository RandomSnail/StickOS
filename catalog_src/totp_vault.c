#include "../apps_demo/include/stickos_v1.h"

// Air-Gapped RFC 6238 TOTP / 2FA Vault — ZERO Wi-Fi/BLE!
// Supports BOTH `Label:BASE32` (Studio preset) and `Label=BASE32` in seeds.txt (up to 8 accounts)
// Features: 60s idle auto-lock, next-code preview (<8s), VFS-saved epoch offset
#define MAX_ACCS 8

static uint16_t* fb = 0;
static int       unlocked = 0;
static int       pin_step = 0;
static int       acc_idx = 0;
static int       time_adj_mode = 0; // 0=Normal, 1=Adjust Clock (+1m / +1h)
static uint32_t  base_epoch = 1798016400u; // Dec 2026 baseline (adjustable + VFS saved)
static uint32_t  boot_ms = 0;
static uint32_t  last_act_ms = 0;

typedef struct {
    char label[20];
    char secret[40];
} totp_acc_t;

static totp_acc_t accs[MAX_ACCS];
static int        acc_cnt = 0;

static void copy_str(char* dst, const char* src, int maxl) {
    int i = 0; while (src[i] && i < maxl - 1) { dst[i] = src[i]; i++; } dst[i] = 0;
}

static void fmt_code(char* out, int32_t code) {
    if (code < 0) code = 0;
    out[0] = (char)('0' + (code / 100000) % 10);
    out[1] = (char)('0' + (code / 10000) % 10);
    out[2] = (char)('0' + (code / 1000) % 10);
    out[3] = ' ';
    out[4] = (char)('0' + (code / 100) % 10);
    out[5] = (char)('0' + (code / 10) % 10);
    out[6] = (char)('0' + (code % 10));
    out[7] = 0;
}

static void save_epoch(uint32_t cur_ep) {
    int32_t fd = vfs_open("epoch.bin", VFS_MODE_WRITE);
    if (fd >= 0) { vfs_write(fd, &cur_ep, 4); vfs_close(fd); }
}

static void load_seeds(void) {
    acc_cnt = 0;
    int32_t fd = vfs_open("seeds.txt", VFS_MODE_READ);
    if (fd >= 0) {
        char buf[640];
        int32_t n = vfs_read(fd, buf, sizeof(buf) - 1);
        vfs_close(fd);
        if (n > 0) {
            buf[n] = 0;
            int p = 0;
            while (p < n && acc_cnt < MAX_ACCS) {
                char ln[72]; int k = 0;
                while (p < n && buf[p] != '\n' && buf[p] != '\r') {
                    if (k < 71) ln[k++] = buf[p];
                    p++;
                }
                ln[k] = 0;
                while (p < n && (buf[p] == '\n' || buf[p] == '\r')) p++;
                if (k < 6 || ln[0] == '#') continue;
                // Accept BOTH ':' (Studio preset) and '=' separators!
                int sep = -1;
                for (int i = 0; i < k; ++i) if (ln[i] == ':' || ln[i] == '=') { sep = i; break; }
                if (sep > 0 && sep + 4 < k) {
                    ln[sep] = 0;
                    copy_str(accs[acc_cnt].label, ln, 20);
                    copy_str(accs[acc_cnt].secret, ln + sep + 1, 40);
                    acc_cnt++;
                }
            }
        }
    }
    if (acc_cnt == 0) {
        copy_str(accs[0].label,  "GitHub (Demo)",   20); copy_str(accs[0].secret, "JBSWY3DPEHPK3PXP", 40);
        copy_str(accs[1].label,  "Homelab SSH",     20); copy_str(accs[1].secret, "GEZDGNBVGY3TQOJQ", 40);
        copy_str(accs[2].label,  "AWS Root (Demo)", 20); copy_str(accs[2].secret, "MFRGGZDFMZTWQ2LK", 40);
        copy_str(accs[3].label,  "Cloudflare 2FA",  20); copy_str(accs[3].secret, "KRSXG5CTMVRXEZLU", 40);
        acc_cnt = 4;
    }
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    unlocked = 0; pin_step = 0; acc_idx = 0; time_adj_mode = 0;
    boot_ms = sys_millis();
    last_act_ms = boot_ms;

    uint32_t saved_ep = 0;
    int32_t fd = vfs_open("epoch.bin", VFS_MODE_READ);
    if (fd >= 0) {
        if (vfs_read(fd, &saved_ep, 4) == 4 && saved_ep > 1700000000u) base_epoch = saved_ep;
        vfs_close(fd);
    }
    load_seeds();
    sys_log("totp_vault.wasm initialized (colon/eq seeds + next preview + auto-lock)");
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
                audio_tone(1200 + (uint32_t)pin_step * 200u, 30);
                if (pin_step >= 3) { unlocked = 1; last_act_ms = now; }
            } else { pin_step = 0; audio_tone(320, 70); }
        } else if (inp & INPUT_KEY2_CLICK) {
            if (pin_step == 1) { pin_step++; audio_tone(1400, 30); }
            else               { pin_step = 0; audio_tone(320, 70); }
        }
    } else {
        // 60s idle auto-lock
        if (now - last_act_ms >= 60000u) {
            unlocked = 0; pin_step = 0; time_adj_mode = 0;
            audio_tone(540, 55);
        } else {
            if (inp & INPUT_KEY1_LONG) {
                time_adj_mode = !time_adj_mode;
                last_act_ms = now;
                audio_tone(time_adj_mode ? 1320 : 880, 35);
            } else if (!time_adj_mode) {
                if (inp & INPUT_KEY2_CLICK) { acc_idx = (acc_idx + 1) % acc_cnt; last_act_ms = now; }
                if (inp & INPUT_KEY1_CLICK) {
                    unlocked = 0; pin_step = 0;
                    audio_tone(640, 45);
                }
            } else {
                uint32_t cur_ep = base_epoch + ((now - boot_ms) / 1000u);
                if (inp & INPUT_KEY1_CLICK) { base_epoch += 60u; save_epoch(cur_ep + 60u); last_act_ms = now; audio_tone(1200, 20); }
                if (inp & INPUT_KEY2_CLICK) { base_epoch += 3600u; save_epoch(cur_ep + 3600u); last_act_ms = now; audio_tone(1450, 20); }
            }
        }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, time_adj_mode ? "TOTP: SET CLOCK" : "2FA TOTP VAULT", time_adj_mode ? COL_YELLOW : COL_CYAN, COL_SLATE);
    gfx_round_rect(164, 2, 72, 12, 3, rgb565(20, 90, 50));
    gfx_text(170, 4, "AIR-GAP", COL_WHITE, rgb565(20, 90, 50));

    if (!unlocked) {
        gfx_round_rect(14, 24, 212, 76, 8, COL_SLATE);
        gfx_text_scaled(52, 32, "VAULT LOCKED", COL_ORANGE, COL_TRANSPARENT, 2);
        gfx_text(30, 58, "Enter PIN: [A] -> [B] -> [A]", COL_WHITE, COL_SLATE);
        for (int i = 0; i < 3; ++i)
            gfx_round_rect(72 + i * 34, 74, 24, 14, 4, i < pin_step ? COL_GREEN : rgb565(35, 50, 70));
        gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
        gfx_text(4, 123, "Unlock: A, B, A      Hold[B]Exit", COL_WHITE, COL_SLATE);
    } else {
        uint32_t epoch = base_epoch + ((now - boot_ms) / 1000u);
        uint32_t rem = 30u - (epoch % 30u);
        int32_t code = crypto_totp(accs[acc_idx].secret, epoch);
        int32_t next_code = crypto_totp(accs[acc_idx].secret, epoch + 30u);

        char cstr[8], nstr[8];
        fmt_code(cstr, code);
        fmt_code(nstr, next_code);

        gfx_text(10, 20, accs[acc_idx].label, COL_YELLOW, COL_DARKBG);
        char idx_s[8] = "1/4";
        idx_s[0] = (char)('1' + acc_idx);
        idx_s[2] = (char)('0' + acc_cnt);
        gfx_text(210, 20, idx_s, COL_CYAN, COL_DARKBG);

        gfx_round_rect(10, 32, 220, 48, 7, COL_SLATE);
        gfx_text_scaled(36, 42, cstr, rem <= 5 ? COL_ORANGE : COL_GREEN, COL_TRANSPARENT, 3);

        int pw = (int)((rem * 220u) / 30u);
        gfx_round_rect(10, 86, 220, 10, 4, COL_SLATE);
        if (pw > 3) gfx_round_rect(10, 86, pw, 10, 4, rem <= 5 ? COL_RED : COL_CYAN);

        if (rem <= 8) {
            gfx_text(10, 102, "NEXT:", COL_YELLOW, COL_DARKBG);
            gfx_text(46, 102, nstr, COL_CYAN, COL_DARKBG);
        } else {
            uint32_t hh = (epoch / 3600u) % 24u, mm = (epoch / 60u) % 60u;
            char clk[16] = "UTC 00:00  00s";
            clk[4] = (char)('0' + (hh / 10)); clk[5] = (char)('0' + (hh % 10));
            clk[7] = (char)('0' + (mm / 10)); clk[8] = (char)('0' + (mm % 10));
            clk[11] = (char)('0' + (rem / 10)); clk[12] = (char)('0' + (rem % 10));
            gfx_text(10, 102, clk, rgb565(160, 185, 205), COL_DARKBG);
        }

        gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
        gfx_text(4, 123, time_adj_mode ? "[A]+1m [B]+1h Hold[A]Done" : "[A]Lock [B]Acct Hold[A]Clock", COL_WHITE, COL_SLATE);
    }
    gfx_present();
    sys_yield();
}
