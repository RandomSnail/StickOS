#include "../apps_demo/include/stickos_v1.h"

// Air-Gapped RFC 6238 TOTP / 2FA Vault — ZERO Wi-Fi/BLE!
// Default unlock button sequence: [A], [B], [A]
static uint16_t* fb = 0;
static int       unlocked = 0;
static int       pin_step = 0;
static int       acc_idx = 0;
static uint32_t  base_epoch = 1766350000u; // Adjustable epoch offset + sys_millis/1000
static uint32_t  boot_ms = 0;

typedef struct {
    char label[20];
    char secret[36];
} totp_acc_t;

static totp_acc_t accs[4];
static int        acc_cnt = 0;

static void copy_str(char* dst, const char* src, int maxl) {
    int i = 0; while (src[i] && i < maxl - 1) { dst[i] = src[i]; i++; } dst[i] = 0;
}

static void load_seeds(void) {
    acc_cnt = 0;
    int32_t fd = vfs_open("seeds.txt", VFS_MODE_READ);
    if (fd >= 0) {
        char buf[256];
        int32_t n = vfs_read(fd, buf, sizeof(buf) - 1);
        vfs_close(fd);
        if (n > 0) {
            buf[n] = 0;
            int p = 0;
            while (p < n && acc_cnt < 4) {
                char ln[64]; int k = 0;
                while (p < n && buf[p] != '\n' && buf[p] != '\r') {
                    if (k < 63) ln[k++] = buf[p];
                    p++;
                }
                ln[k] = 0;
                while (p < n && (buf[p] == '\n' || buf[p] == '\r')) p++;
                // Format: Label=BASE32SECRET
                int eq = -1;
                for (int i = 0; i < k; ++i) if (ln[i] == '=') { eq = i; break; }
                if (eq > 0 && eq + 4 < k) {
                    ln[eq] = 0;
                    copy_str(accs[acc_cnt].label, ln, 20);
                    copy_str(accs[acc_cnt].secret, ln + eq + 1, 36);
                    acc_cnt++;
                }
            }
        }
    }
    if (acc_cnt == 0) {
        // RFC 6238 standard test vectors & demo accounts (push custom seeds.txt via Studio!)
        copy_str(accs[0].label,  "GitHub (Demo)",    20);
        copy_str(accs[0].secret, "JBSWY3DPEHPK3PXP", 36);
        copy_str(accs[1].label,  "Homelab SSH",      20);
        copy_str(accs[1].secret, "GEZDGNBVGY3TQOJQ", 36);
        copy_str(accs[2].label,  "AWS Root (Demo)",  20);
        copy_str(accs[2].secret, "MFRGGZDFMZTWQ2LK", 36);
        acc_cnt = 3;
    }
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    unlocked = 0; pin_step = 0; acc_idx = 0;
    boot_ms = sys_millis();
    load_seeds();
    sys_log("totp_vault.wasm initialized (100% Air-Gapped RFC 6238)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t inp = input_poll();

    if (!unlocked) {
        // 3-step button PIN: [A] -> [B] -> [A]
        if (inp & INPUT_KEY1_CLICK) {
            if (pin_step == 0 || pin_step == 2) {
                pin_step++;
                audio_tone(1200 + (uint32_t)pin_step * 200u, 30);
                if (pin_step >= 3) unlocked = 1;
            } else {
                pin_step = 0;
                audio_tone(320, 70);
            }
        } else if (inp & INPUT_KEY2_CLICK) {
            if (pin_step == 1) {
                pin_step++;
                audio_tone(1400, 30);
            } else {
                pin_step = 0;
                audio_tone(320, 70);
            }
        }
    } else {
        if (inp & INPUT_KEY2_CLICK) acc_idx = (acc_idx + 1) % acc_cnt;
        if (inp & INPUT_KEY1_CLICK) { base_epoch += 30u; audio_tone(1100, 20); } // step +30s
        if (inp & INPUT_KEY1_LONG)  { unlocked = 0; pin_step = 0; audio_tone(640, 45); }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "2FA TOTP VAULT", COL_CYAN, COL_SLATE);
    gfx_round_rect(164, 2, 72, 12, 3, rgb565(20, 90, 50));
    gfx_text(170, 4, "AIR-GAP", COL_WHITE, rgb565(20, 90, 50));

    if (!unlocked) {
        gfx_round_rect(14, 24, 212, 76, 8, COL_SLATE);
        gfx_text_scaled(52, 32, "VAULT LOCKED", COL_ORANGE, COL_TRANSPARENT, 2);
        gfx_text(30, 58, "Enter PIN: [A] -> [B] -> [A]", COL_WHITE, COL_SLATE);
        for (int i = 0; i < 3; ++i) {
            gfx_round_rect(72 + i * 34, 74, 24, 14, 4, i < pin_step ? COL_GREEN : rgb565(35, 50, 70));
        }
        gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
        gfx_text(4, 123, "Unlock: A, B, A      Hold[B]Exit", COL_WHITE, COL_SLATE);
    } else {
        uint32_t epoch = base_epoch + ((sys_millis() - boot_ms) / 1000u);
        uint32_t rem = 30u - (epoch % 30u);
        int32_t code = crypto_totp(accs[acc_idx].secret, epoch);
        if (code < 0) code = 0;

        char cstr[8];
        cstr[0] = (char)('0' + (code / 100000) % 10);
        cstr[1] = (char)('0' + (code / 10000) % 10);
        cstr[2] = (char)('0' + (code / 1000) % 10);
        cstr[3] = ' ';
        cstr[4] = (char)('0' + (code / 100) % 10);
        cstr[5] = (char)('0' + (code / 10) % 10);
        cstr[6] = (char)('0' + (code % 10));
        cstr[7] = 0;

        gfx_text(12, 22, accs[acc_idx].label, COL_YELLOW, COL_DARKBG);
        gfx_round_rect(12, 34, 216, 48, 7, COL_SLATE);
        gfx_text_scaled(36, 44, cstr, rem <= 5 ? COL_ORANGE : COL_GREEN, COL_TRANSPARENT, 3);

        // 30-second countdown bar
        int pw = (int)((rem * 216u) / 30u);
        gfx_round_rect(12, 90, 216, 10, 4, COL_SLATE);
        if (pw > 3) gfx_round_rect(12, 90, pw, 10, 4, rem <= 5 ? COL_RED : COL_CYAN);

        char tstr[28] = "Expires in 00s (seeds.txt)";
        tstr[11] = (char)('0' + (rem / 10) % 10);
        tstr[12] = (char)('0' + (rem % 10));
        gfx_text(12, 105, tstr, rgb565(160, 185, 205), COL_DARKBG);

        gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
        gfx_text(4, 123, "[A]+30s Hold[A]Lock [B]Account", COL_WHITE, COL_SLATE);
    }
    gfx_present();
    sys_yield();
}
