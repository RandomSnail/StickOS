#include "../apps_demo/include/stickos_v1.h"

// Real compact QR Code Version 1-L (21x21, up to 17 ASCII bytes, scannable by any phone!)
static uint16_t* fb = 0;
static uint8_t   qr[21][21];
static uint8_t   is_func[21][21];
static int       card_idx = 0;
static char      custom_txt[20] = "";
static int       has_custom = 0;

static const char* PRESETS[3] = {
    "https://m5stack.c",
    "STICKOS-S3-V1.0",
    "WIFI:S:StickOS;;"
};
static const char* LABELS[4] = {
    "M5Stack URL",
    "StickOS Tag",
    "Guest Wi-Fi",
    "Custom VFS"
};

static uint8_t gf_mul(uint8_t a, uint8_t b) {
    uint8_t r = 0;
    for (int i = 0; i < 8; ++i) {
        if (b & 1) r ^= a;
        uint8_t hi = a & 0x80;
        a <<= 1;
        if (hi) a ^= 0x1D; // x^8 + x^4 + x^3 + x^2 + 1
        b >>= 1;
    }
    return r;
}

static void set_mod(int r, int c, int dark, int func) {
    if (r < 0 || r >= 21 || c < 0 || c >= 21) return;
    qr[r][c] = (uint8_t)(dark ? 1 : 0);
    if (func) is_func[r][c] = 1;
}

static void draw_finder(int r0, int c0) {
    for (int dr = -1; dr <= 7; ++dr) {
        for (int dc = -1; dc <= 7; ++dc) {
            int r = r0 + dr, c = c0 + dc;
            if (r < 0 || r >= 21 || c < 0 || c >= 21) continue;
            int dark = (dr >= 0 && dr <= 6 && dc >= 0 && dc <= 6) &&
                       (dr == 0 || dr == 6 || dc == 0 || dc == 6 ||
                        (dr >= 2 && dr <= 4 && dc >= 2 && dc <= 4));
            set_mod(r, c, dark, 1);
        }
    }
}

static void encode_qr_v1_l(const char* text) {
    for (int r = 0; r < 21; ++r)
        for (int c = 0; c < 21; ++c) { qr[r][c] = 0; is_func[r][c] = 0; }

    draw_finder(0, 0);
    draw_finder(0, 14);
    draw_finder(14, 0);

    for (int i = 8; i <= 12; ++i) {
        set_mod(6, i, (i % 2) == 0, 1);
        set_mod(i, 6, (i % 2) == 0, 1);
    }
    set_mod(13, 8, 1, 1); // Dark module

    // Reserve format info bits (ECL=L, Mask=0 -> format bits 0x77C4)
    uint16_t fmt = 0x77C4u;
    for (int i = 0; i < 6; ++i) set_mod(8, i, (fmt >> (14 - i)) & 1, 1);
    set_mod(8, 7, (fmt >> 8) & 1, 1);
    set_mod(8, 8, (fmt >> 7) & 1, 1);
    set_mod(7, 8, (fmt >> 6) & 1, 1);
    for (int i = 0; i < 6; ++i) set_mod(5 - i, 8, (fmt >> (5 - i)) & 1, 1);

    for (int i = 0; i < 8; ++i) set_mod(8, 20 - i, (fmt >> i) & 1, 1);
    for (int i = 0; i < 7; ++i) set_mod(20 - i, 8, (fmt >> (14 - i)) & 1, 1);

    // Byte-mode bitstream: 19 data codewords for V1-L
    uint8_t cw[26];
    for (int i = 0; i < 26; ++i) cw[i] = 0;
    int len = 0;
    while (text[len] && len < 17) len++;

    uint8_t bits[152];
    for (int i = 0; i < 152; ++i) bits[i] = 0;
    int bp = 0;
    // Mode 0100 (Byte)
    bits[bp++] = 0; bits[bp++] = 1; bits[bp++] = 0; bits[bp++] = 0;
    for (int i = 7; i >= 0; --i) bits[bp++] = (uint8_t)((len >> i) & 1);
    for (int k = 0; k < len; ++k)
        for (int i = 7; i >= 0; --i) bits[bp++] = (uint8_t)(((uint8_t)text[k] >> i) & 1);
    for (int i = 0; i < 4 && bp < 152; ++i) bits[bp++] = 0;
    while (bp & 7) bits[bp++] = 0;

    for (int i = 0; i < 19; ++i) {
        if (i * 8 < bp) {
            uint8_t b = 0;
            for (int j = 0; j < 8; ++j) b = (uint8_t)((b << 1) | bits[i * 8 + j]);
            cw[i] = b;
        } else {
            cw[i] = ((i - (bp / 8)) & 1) ? 0x11 : 0xEC;
        }
    }

    // Reed-Solomon 7 EC codewords for V1-L (generator polynomial coefficients)
    static const uint8_t GEN[7] = {0x7F, 0x7A, 0x9A, 0xA4, 0x0B, 0x44, 0x75};
    uint8_t ecc[7] = {0, 0, 0, 0, 0, 0, 0};
    for (int i = 0; i < 19; ++i) {
        uint8_t f = (uint8_t)(cw[i] ^ ecc[0]);
        for (int j = 0; j < 6; ++j) ecc[j] = (uint8_t)(ecc[j + 1] ^ gf_mul(GEN[j], f));
        ecc[6] = gf_mul(GEN[6], f);
    }
    for (int i = 0; i < 7; ++i) cw[19 + i] = ecc[i];

    // Place 208 bits in zigzag with Mask 0 ((r + c) % 2 == 0)
    int bit_idx = 0;
    int upward = 1;
    for (int right = 20; right >= 1; right -= 2) {
        if (right == 6) right = 5;
        for (int step = 0; step < 21; ++step) {
            int r = upward ? (20 - step) : step;
            for (int dx = 0; dx < 2; ++dx) {
                int c = right - dx;
                if (is_func[r][c]) continue;
                int dark = 0;
                if (bit_idx < 208) {
                    dark = (cw[bit_idx >> 3] >> (7 - (bit_idx & 7))) & 1;
                    bit_idx++;
                }
                if (((r + c) & 1) == 0) dark ^= 1;
                qr[r][c] = (uint8_t)dark;
            }
        }
        upward = !upward;
    }
}

static void rebuild_current(void) {
    const char* txt = (card_idx == 3 && has_custom) ? custom_txt : PRESETS[card_idx % 3];
    encode_qr_v1_l(txt);
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    card_idx = 0; has_custom = 0;
    int32_t fd = vfs_open("text.txt", VFS_MODE_READ);
    if (fd >= 0) {
        int32_t n = vfs_read(fd, custom_txt, 17);
        vfs_close(fd);
        if (n > 0) { custom_txt[n] = 0; has_custom = 1; }
    }
    rebuild_current();
    sys_log("qr_wallet.wasm initialized (Real V1-L QR Encoder)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t inp = input_poll();

    if (inp & (INPUT_KEY1_CLICK | INPUT_KEY2_CLICK)) {
        int total = has_custom ? 4 : 3;
        card_idx = (card_idx + 1) % total;
        rebuild_current();
        audio_tone(1200, 25);
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);

    // Crisp white quiet-zone card on left (117x117 centered vertically)
    int qx = 12, qy = 9;
    gfx_round_rect(qx - 6, qy - 5, 117, 115, 6, COL_WHITE);
    for (int r = 0; r < 21; ++r) {
        for (int c = 0; c < 21; ++c) {
            if (qr[r][c]) gfx_rect(qx + c * 5, qy + r * 5, 5, 5, COL_BLACK);
        }
    }

    // Card info on right side
    gfx_text(132, 14, "QR WALLET", COL_CYAN, COL_DARKBG);
    gfx_round_rect(130, 30, 104, 54, 5, COL_SLATE);
    gfx_text(136, 38, LABELS[card_idx], COL_YELLOW, COL_SLATE);
    const char* txt = (card_idx == 3 && has_custom) ? custom_txt : PRESETS[card_idx % 3];
    gfx_text(136, 56, txt, COL_WHITE, COL_SLATE);

    gfx_text(132, 94, "Push text.txt via", rgb565(150, 175, 200), COL_DARKBG);
    gfx_text(132, 106, "StickOS Studio!", rgb565(150, 175, 200), COL_DARKBG);

    gfx_rect(0, 121, STICKOS_FB_W, 14, COL_SLATE);
    gfx_text(4, 124, "[A]/[B] Next QR Card  Hold[B]Exit", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
