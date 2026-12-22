#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static int started = 0;
static uint32_t mfkey_cnt = 0, saved_dumps = 0;
static char last_uid[32] = "No tag scanned yet";
static char status_line[34] = "Connecting ChameleonUltra...";

static void hex_bytes(char* o, const uint8_t* b, int n) {
    static const char H[16] = "0123456789ABCDEF";
    int p = 0;
    for (int i = 0; i < n && p < 28; ++i) {
        if (i > 0) o[p++] = ':';
        o[p++] = H[(b[i] >> 4) & 0xF];
        o[p++] = H[b[i] & 0xF];
    }
    o[p] = 0;
}

static void fmt_u(char* o, uint32_t v) {
    char t[12]; int k = 0;
    if (!v) { o[0]='0'; o[1]=0; return; }
    while (v && k < 11) { t[k++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < k; ++i) o[i] = t[k - 1 - i];
    o[k] = 0;
}

static void set_s(char* d, const char* s, int m) {
    int i = 0; while (s[i] && i < m - 1) { d[i] = s[i]; i++; } d[i] = 0;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    started = cu_start();
    mfkey_cnt = 0; saved_dumps = 0;
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    if (!started) started = cu_start();

    uint32_t st = 0, slot = 0, mode = 0, bat = 0;
    char dev[24], nick[24];
    cu_get_status(&st, &slot, &mode, &bat, dev, nick);

    uint32_t inp = input_poll();
    if (inp & INPUT_KEY1_CLICK) {
        // Pull MFKey32 reader detection log count via raw ChameleonUltra opcode 4004
        uint8_t rx[16]; uint32_t cu_st = 0;
        int32_t rlen = cu_raw_cmd(4004, 0, 0, rx, 16, &cu_st);
        if (rlen >= 2 && cu_st == 0) {
            mfkey_cnt = ((uint32_t)rx[0] << 8) | rx[1];
            set_s(status_line, "MFKey32 log count refreshed!", 34);
            audio_tone(1350, 45);
        } else {
            set_s(status_line, "Link not READY (wake Chameleon)", 34);
        }
    }
    if (inp & INPUT_KEY2_CLICK) {
        // Scan HF tag and archive UID/ATQA/SAK dump to /data/chameleon_vault/vault.txt
        uint8_t uid[10]; uint32_t ulen = 0, meta = 0;
        if (cu_scan_tag(0, uid, &ulen, &meta) && ulen > 0) {
            hex_bytes(last_uid, uid, (int)ulen);
            int fd = vfs_open("vault.txt", 1);
            if (fd >= 0) {
                vfs_write(fd, last_uid, 20);
                vfs_write(fd, "\n", 1);
                vfs_close(fd);
                saved_dumps++;
            }
            set_s(status_line, "Saved HF Tag Dump -> vault.txt!", 34);
            audio_tone(1500, 60);
        } else {
            set_s(status_line, "No HF tag on Chameleon coil", 34);
        }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "CHAMELEON VAULT", COL_CYAN, COL_SLATE);
    gfx_text(168, 4, st == 4 ? "READY" : "SCAN..", st == 4 ? COL_GREEN : COL_YELLOW, COL_SLATE);

    char mfs[12], dps[12]; fmt_u(mfs, mfkey_cnt); fmt_u(dps, saved_dumps);
    gfx_round_rect(6, 20, 110, 34, 4, COL_SLATE);
    gfx_text(12, 24, "MFKEY32 LOGS", COL_CYAN, COL_SLATE);
    gfx_text_scaled(12, 36, mfs, COL_YELLOW, COL_SLATE, 2);

    gfx_round_rect(124, 20, 110, 34, 4, COL_SLATE);
    gfx_text(130, 24, "VAULT DUMPS", COL_GREEN, COL_SLATE);
    gfx_text_scaled(130, 36, dps, COL_WHITE, COL_SLATE, 2);

    gfx_round_rect(6, 58, 228, 36, 4, rgb565(14, 22, 32));
    gfx_text(12, 62, "Last Archived Tag UID:", COL_CYAN, rgb565(14, 22, 32));
    gfx_text(12, 76, last_uid, COL_WHITE, rgb565(14, 22, 32));

    gfx_text(6, 102, status_line, COL_YELLOW, COL_DARKBG);
    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]MFKey32 [B]DumpHF Hold[B]X", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
