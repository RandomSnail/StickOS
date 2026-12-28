#include "../apps_demo/include/stickos_v1.h"

// Editable Conference Pixel Badge: 5 Visual Modes + On-Device Text Editor + VFS Save
static uint16_t* fb = 0;
static int       theme = 0; // 0=Neon Marquee, 1=EQ Badge, 2=Matrix, 3=Cyber Glitch, 4=Big Name Card
static int       editing = 0;
static int       edit_pos = 0;
static int       mic_ok = 0;
static uint32_t  frame = 0;
static int       scroll_x = 240;
static uint8_t   rain_y[20];
static char      badge_txt[20] = "STICKOS PRO";

static const char* ALPHABET = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_!";

static int find_alpha(char c) {
    for (int i = 0; ALPHABET[i]; ++i) if (ALPHABET[i] == c) return i;
    return 0;
}

static void save_badge(void) {
    int len = 0; while (badge_txt[len]) len++;
    // Trim trailing spaces
    while (len > 1 && badge_txt[len - 1] == ' ') len--;
    badge_txt[len] = 0;
    int32_t fd = vfs_open("name.txt", VFS_MODE_WRITE);
    if (fd >= 0) { vfs_write(fd, badge_txt, (uint32_t)len); vfs_close(fd); }
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    theme = 0; editing = 0; edit_pos = 0; frame = 0; scroll_x = 240;
    for (int i = 0; i < 20; ++i) rain_y[i] = (uint8_t)((i * 19) % 120);
    int32_t fd = vfs_open("name.txt", VFS_MODE_READ);
    if (fd >= 0) {
        int32_t n = vfs_read(fd, badge_txt, 18);
        vfs_close(fd);
        if (n > 0) {
            badge_txt[n] = 0;
            for (int i = 0; i < n; ++i) if (badge_txt[i] == '\r' || badge_txt[i] == '\n') badge_txt[i] = 0;
        }
    }
    mic_ok = audio_mic_start();
    sys_log("pixel_badge.wasm initialized (5 themes + on-device editor)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    frame++;

    uint32_t inp = input_poll();
    if (inp & INPUT_KEY1_LONG) {
        editing = !editing;
        if (editing) {
            int l = 0; while (badge_txt[l]) l++;
            while (l < 12) badge_txt[l++] = ' ';
            badge_txt[12] = 0;
            edit_pos = 0;
        } else {
            save_badge();
        }
        audio_tone(editing ? 1320 : 1560, 40);
    } else if (editing) {
        if (inp & INPUT_KEY2_CLICK) edit_pos = (edit_pos + 1) % 12;
        if (inp & INPUT_KEY1_CLICK) {
            int ai = find_alpha(badge_txt[edit_pos]);
            ai = (ai + 1) % 40;
            badge_txt[edit_pos] = ALPHABET[ai];
            audio_tone(1100, 18);
        }
    } else {
        if (inp & (INPUT_KEY1_CLICK | INPUT_KEY2_CLICK)) {
            theme = (theme + 1) % 5;
            audio_tone(1000 + (uint32_t)theme * 120u, 20);
        }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_BLACK);

    if (editing) {
        gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
        gfx_text(4, 4, "BADGE TEXT EDITOR", COL_YELLOW, COL_SLATE);
        gfx_text(170, 4, "AUTO-SAVE", COL_GREEN, COL_SLATE);

        gfx_round_rect(8, 28, 224, 52, 6, COL_SLATE);
        for (int i = 0; i < 12; ++i) {
            int x = 14 + i * 18;
            int sel = (i == edit_pos);
            if (sel) gfx_round_rect(x - 2, 36, 16, 32, 3, rgb565(30, 95, 165));
            char cs[2] = {badge_txt[i], 0};
            gfx_text_scaled(x, 42, cs, sel ? COL_YELLOW : COL_WHITE, COL_TRANSPARENT, 2);
        }
        gfx_text(12, 92, "Tap [A] cycle letter, [B] next slot", rgb565(170, 195, 215), COL_BLACK);
        gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
        gfx_text(4, 123, "[A]Char [B]Next Hold[A]Save&Done", COL_WHITE, COL_SLATE);
        gfx_present();
        sys_yield();
        return;
    }

    if (theme == 0) {
        uint16_t border = ((frame / 10) & 1) ? COL_CYAN : COL_MAGENTA;
        gfx_round_rect(4, 12, 232, 100, 10, border);
        gfx_round_rect(8, 16, 224, 92, 8, rgb565(10, 14, 26));
        int len = 0; while (badge_txt[len]) len++;
        scroll_x -= 3;
        if (scroll_x < -(len * 24)) scroll_x = 240;
        gfx_text_scaled(scroll_x, 44, badge_txt, COL_YELLOW, COL_TRANSPARENT, 4);
        gfx_text(22, 90, "STICKOS WASM ECOSYSTEM  |  LIVE", COL_CYAN, rgb565(10, 14, 26));
    } else if (theme == 1) {
        if (!mic_ok) mic_ok = audio_mic_start();
        uint8_t bins[32]; uint32_t phz = 0, db = 0;
        audio_fft_read(bins, &phz, &db);
        for (int i = 0; i < 24; ++i) {
            int h = (bins[i] * 104) / 255;
            uint16_t c = (i < 8) ? COL_CYAN : (i < 16 ? COL_GREEN : COL_MAGENTA);
            gfx_rect(4 + i * 10, 118 - h, 8, h, c);
        }
        gfx_round_rect(18, 38, 204, 40, 8, rgb565(8, 12, 20));
        gfx_text_scaled(28, 49, badge_txt, COL_WHITE, COL_TRANSPARENT, 2);
    } else if (theme == 2) {
        const char* GLYPHS = "01S3WASM#$";
        for (int i = 0; i < 20; ++i) {
            rain_y[i] = (uint8_t)((rain_y[i] + 4 + (i % 3)) % 125);
            char g[2] = {GLYPHS[(frame + (uint32_t)i * 3) % 10], 0};
            gfx_text(i * 12 + 2, rain_y[i], g, COL_GREEN, COL_BLACK);
            if (rain_y[i] > 10) gfx_text(i * 12 + 2, rain_y[i] - 10, g, rgb565(0, 110, 40), COL_BLACK);
        }
        gfx_round_rect(20, 42, 200, 36, 6, rgb565(5, 22, 12));
        gfx_text_scaled(30, 51, badge_txt, COL_GREEN, COL_TRANSPARENT, 2);
    } else if (theme == 3) {
        // Cyber Glitch scanline badge
        for (int y = 0; y < 118; y += 4) gfx_rect(0, y, 240, 1, rgb565(12, 18, 28));
        int jx = ((frame % 17) == 0) ? 4 : (((frame % 23) == 0) ? -4 : 0);
        gfx_text_scaled(24 + jx, 42, badge_txt, COL_MAGENTA, COL_TRANSPARENT, 3);
        gfx_text_scaled(22 - jx, 42, badge_txt, COL_CYAN, COL_TRANSPARENT, 3);
        gfx_text_scaled(23,      42, badge_txt, COL_WHITE, COL_TRANSPARENT, 3);
        gfx_text(34, 88, "// HARDWARE HACKER //", COL_YELLOW, COL_BLACK);
    } else {
        // Clean High-Contrast Conference Name Tag
        gfx_round_rect(6, 6, 228, 108, 10, COL_WHITE);
        gfx_round_rect(10, 10, 220, 28, 6, rgb565(220, 45, 45));
        gfx_text_scaled(56, 16, "HELLO MY NAME IS", COL_WHITE, COL_TRANSPARENT, 1);
        gfx_text_scaled(20, 56, badge_txt, COL_BLACK, COL_TRANSPARENT, 3);
    }

    gfx_rect(0, 121, STICKOS_FB_W, 14, COL_SLATE);
    gfx_text(4, 124, "[A]/[B]Theme Hold[A]Edit Hold[B]X", rgb565(190, 210, 225), COL_SLATE);
    gfx_present();
    sys_yield();
}
