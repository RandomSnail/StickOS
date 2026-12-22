#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static int       theme = 0; // 0=Neon Marquee, 1=Sound Equalizer Badge, 2=Matrix Rain
static int       mic_ok = 0;
static uint32_t  frame = 0;
static int       scroll_x = 240;
static uint8_t   rain_y[20];
static char      badge_txt[32] = "STICKOS S3";

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    theme = 0; frame = 0; scroll_x = 240;
    for (int i = 0; i < 20; ++i) rain_y[i] = (uint8_t)((i * 19) % 120);
    int32_t fd = vfs_open("name.txt", VFS_MODE_READ);
    if (fd >= 0) {
        int32_t n = vfs_read(fd, badge_txt, 30);
        vfs_close(fd);
        if (n > 0) badge_txt[n] = 0;
    }
    mic_ok = audio_mic_start();
    sys_log("pixel_badge.wasm initialized");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    frame++;

    uint32_t inp = input_poll();
    if (inp & (INPUT_KEY1_CLICK | INPUT_KEY2_CLICK)) {
        theme = (theme + 1) % 3;
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_BLACK);

    if (theme == 0) {
        // Neon Marquee Banner
        uint16_t border = ((frame / 10) & 1) ? COL_CYAN : COL_MAGENTA;
        gfx_round_rect(4, 14, 232, 98, 10, border);
        gfx_round_rect(8, 18, 224, 90, 8, rgb565(10, 14, 26));

        int len = 0; while (badge_txt[len]) len++;
        scroll_x -= 3;
        if (scroll_x < -(len * 24)) scroll_x = 240;
        gfx_text_scaled(scroll_x, 46, badge_txt, COL_YELLOW, COL_TRANSPARENT, 4);
        gfx_text(22, 92, "ZERO-FLASH WASM OS  |  M5STICKS3", COL_CYAN, rgb565(10, 14, 26));
    } else if (theme == 1) {
        // Sound-Reactive Equalizer Backdrop + Centered Badge
        if (!mic_ok) mic_ok = audio_mic_start();
        uint8_t bins[32]; uint32_t phz = 0, db = 0;
        audio_fft_read(bins, &phz, &db);
        for (int i = 0; i < 24; ++i) {
            int h = (bins[i] * 104) / 255;
            uint16_t c = (i < 8) ? COL_CYAN : (i < 16 ? COL_GREEN : COL_MAGENTA);
            gfx_rect(4 + i * 10, 118 - h, 8, h, c);
        }
        gfx_round_rect(22, 40, 196, 40, 8, rgb565(8, 12, 20));
        gfx_text_scaled(34, 50, badge_txt, COL_WHITE, COL_TRANSPARENT, 2);
    } else {
        // Matrix Digital Rain + Badge
        const char* GLYPHS = "01S3WASM#$";
        for (int i = 0; i < 20; ++i) {
            rain_y[i] = (uint8_t)((rain_y[i] + 4 + (i % 3)) % 125);
            char g[2] = {GLYPHS[(frame + (uint32_t)i * 3) % 10], 0};
            gfx_text(i * 12 + 2, rain_y[i], g, COL_GREEN, COL_BLACK);
            if (rain_y[i] > 10) gfx_text(i * 12 + 2, rain_y[i] - 10, g, rgb565(0, 110, 40), COL_BLACK);
        }
        gfx_round_rect(26, 44, 188, 36, 6, rgb565(5, 22, 12));
        gfx_text_scaled(38, 52, badge_txt, COL_GREEN, COL_TRANSPARENT, 2);
    }

    gfx_rect(0, 121, STICKOS_FB_W, 14, COL_SLATE);
    gfx_text(4, 124, "[A]/[B] Theme  (Push name.txt) Hold[B]X", rgb565(190, 210, 225), COL_SLATE);
    gfx_present();
    sys_yield();
}
