#include "../apps_demo/include/stickos_v1.h"

// Interactive Tamagotchi Cyber-Pet with VFS Persistence, Care Actions & 4 Evolution Stages
static uint16_t* fb = 0;
static int       mic_ok = 0;
static uint32_t  frame = 0;
static uint32_t  last_decay_ms = 0;
static int       happy_ticks = 0;
static int       feed_ticks = 0;
static int       play_mode = 0;
static int       sleeping = 0;
static int       act_idx = 0; // 0=FEED, 1=PET, 2=PLAY, 3=SLEEP, 4=COLOR
static int       color_idx = 0;

static int       hunger = 80; // 0..100
static int       happy  = 80; // 0..100
static int       energy = 85; // 0..100
static uint32_t  xp     = 0;
static uint32_t  last_shake_ms = 0;

static const uint16_t ORB_COLS[4] = {COL_CYAN, COL_GREEN, COL_ORANGE, COL_MAGENTA};
static const char*    ACT_LBL[5]  = {"FEED ", "PET  ", "PLAY ", "SLEEP", "COLOR"};
static const char*    EVO_LBL[4]  = {"BIT", "BLOB", "BOT", "MECH"};

typedef struct {
    uint32_t magic;
    int32_t  hunger;
    int32_t  happy;
    int32_t  energy;
    uint32_t xp;
    uint32_t color;
} pet_save_t;

static void save_pet(void) {
    pet_save_t s = {0x9E750001u, hunger, happy, energy, xp, (uint32_t)color_idx};
    int32_t fd = vfs_open("pet.bin", VFS_MODE_WRITE);
    if (fd >= 0) { vfs_write(fd, &s, sizeof(s)); vfs_close(fd); }
}

static int clamp100(int v) { return v < 0 ? 0 : (v > 100 ? 100 : v); }

static void draw_bar(int x, int y, int w, int val, uint16_t c) {
    gfx_round_rect(x, y, w, 6, 2, rgb565(22, 32, 46));
    int fw = (val * (w - 2)) / 100;
    if (fw > 1) gfx_round_rect(x + 1, y + 1, fw, 4, 1, c);
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    mic_ok = audio_mic_start();
    frame = 0; happy_ticks = 25; feed_ticks = 0; play_mode = 0; sleeping = 0; act_idx = 0;
    hunger = 80; happy = 80; energy = 85; xp = 0; color_idx = 0;
    pet_save_t s;
    int32_t fd = vfs_open("pet.bin", VFS_MODE_READ);
    if (fd >= 0) {
        if (vfs_read(fd, &s, sizeof(s)) == (int32_t)sizeof(s) && s.magic == 0x9E750001u) {
            hunger = clamp100(s.hunger); happy = clamp100(s.happy);
            energy = clamp100(s.energy); xp = s.xp; color_idx = (int)(s.color % 4u);
        }
        vfs_close(fd);
    }
    last_decay_ms = sys_millis();
    sys_log("desk_pet.wasm initialized (Tamagotchi + VFS evolution)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    if (!mic_ok) mic_ok = audio_mic_start();
    frame++;
    uint32_t now = sys_millis();

    float ax = 0, ay = 0, az = 1, gx = 0, gy = 0, gz = 0;
    input_imu_read(&ax, &ay, &az, &gx, &gy, &gz);
    int face_down = (az < -0.65f);
    float g2 = ax * ax + ay * ay + az * az;

    uint8_t bins[32]; uint32_t phz = 0, db10 = 300;
    audio_fft_read(bins, &phz, &db10);
    int loud = (db10 > 640);

    // Periodic stat tick (every 6 seconds)
    if (now - last_decay_ms >= 6000u) {
        last_decay_ms = now;
        if (sleeping || face_down) {
            energy = clamp100(energy + 6);
            hunger = clamp100(hunger - 1);
        } else {
            hunger = clamp100(hunger - 2);
            energy = clamp100(energy - 1);
            if (hunger < 25) happy = clamp100(happy - 3);
            else if (happy > 40) happy = clamp100(happy - 1);
        }
        save_pet();
    }

    // Shake-to-Play mini-game!
    if (play_mode && g2 > 3.6f && (now - last_shake_ms) > 450u) {
        last_shake_ms = now;
        happy = clamp100(happy + 12);
        energy = clamp100(energy - 5);
        xp += 8;
        happy_ticks = 40;
        audio_tone(1560, 40);
        save_pet();
    }

    uint32_t inp = input_poll();
    if (inp & INPUT_KEY2_CLICK) {
        act_idx = (act_idx + 1) % 5;
        play_mode = 0;
    }
    if (inp & INPUT_KEY1_CLICK) {
        if (act_idx == 0) { // FEED
            sleeping = 0; play_mode = 0;
            hunger = clamp100(hunger + 22);
            happy  = clamp100(happy + 4);
            xp += 5;
            feed_ticks = 35;
            audio_tone(1100, 35);
            save_pet();
        } else if (act_idx == 1) { // PET
            sleeping = 0; play_mode = 0;
            happy = clamp100(happy + 14);
            xp += 4;
            happy_ticks = 50;
            audio_tone(1420, 40);
            save_pet();
        } else if (act_idx == 2) { // PLAY
            sleeping = 0;
            play_mode = !play_mode;
            audio_tone(play_mode ? 1640 : 880, 35);
        } else if (act_idx == 3) { // SLEEP
            play_mode = 0;
            sleeping = !sleeping;
            audio_tone(sleeping ? 620 : 1200, 45);
        } else { // COLOR
            color_idx = (color_idx + 1) % 4;
            save_pet();
        }
    }

    if (happy_ticks > 0) happy_ticks--;
    if (feed_ticks > 0)  feed_ticks--;

    int is_asleep = (sleeping || face_down);
    uint32_t lvl = 1u + (xp / 40u);
    if (lvl > 9u) lvl = 9u;
    int evo = (lvl >= 6) ? 3 : ((lvl >= 4) ? 2 : ((lvl >= 2) ? 1 : 0));

    int cx = 74 + (int)(ay * 18.0f);
    int cy = 62 + (int)(ax * 10.0f) + ((frame / 8) % 2 ? -2 : 2);
    if (cx < 44) cx = 44; if (cx > 106) cx = 106;
    if (cy < 44) cy = 44; if (cy > 76)  cy = 76;

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_BLACK);
    gfx_rect(0, 0, STICKOS_FB_W, 15, COL_SLATE);
    char hdr[20] = "PET LV1 ";
    hdr[6] = (char)('0' + lvl);
    int hi = 8; for (int k = 0; EVO_LBL[evo][k]; ++k) hdr[hi++] = EVO_LBL[evo][k];
    hdr[hi] = 0;
    uint16_t main_c = ORB_COLS[color_idx];
    gfx_text(4, 4, hdr, main_c, COL_SLATE);
    gfx_text(132, 4, play_mode ? "SHAKE TO PLAY!" : (is_asleep ? "RESTING...   " : "ONLINE       "),
             play_mode ? COL_YELLOW : COL_GREEN, COL_SLATE);

    // Aura & evolution visual features
    int aura = loud ? 8 : (int)((db10 > 380 ? (db10 - 380) / 55 : 0));
    if (aura > 9) aura = 9;
    if (aura > 2) gfx_round_rect(cx - 32 - aura, cy - 22 - aura, 64 + aura * 2, 44 + aura * 2, 16, rgb565(18, 38, 56));
    if (evo >= 2) { // Antenna on BOT / MECH
        gfx_rect(cx - 1, cy - 31, 3, 10, main_c);
        gfx_round_rect(cx - 4, cy - 35, 9, 6, 3, COL_YELLOW);
    }
    if (evo >= 3) { // Crown fins on MECH
        gfx_rect(cx - 36, cy - 8, 5, 16, COL_YELLOW);
        gfx_rect(cx + 31, cy - 8, 5, 16, COL_YELLOW);
    }

    int bw = (evo == 0) ? 46 : 62;
    int bh = (evo == 0) ? 38 : 44;
    gfx_round_rect(cx - bw / 2, cy - bh / 2, bw, bh, 12, main_c);
    gfx_round_rect(cx - bw / 2 + 5, cy - bh / 2 + 5, bw - 10, bh - 10, 8, rgb565(10, 18, 28));

    int blink = ((frame % 70) < 4);
    if (is_asleep) {
        gfx_rect(cx - 14, cy - 3, 10, 2, COL_CYAN);
        gfx_rect(cx + 4,  cy - 3, 10, 2, COL_CYAN);
        gfx_text(cx + 22, cy - 24, "zZ", COL_YELLOW, COL_BLACK);
    } else if (feed_ticks > 0) {
        gfx_round_rect(cx - 14, cy - 8, 9, 9, 4, COL_WHITE);
        gfx_round_rect(cx + 5,  cy - 8, 9, 9, 4, COL_WHITE);
        gfx_round_rect(cx - 5, cy + 4, 10, 7, 3, COL_RED);
        gfx_round_rect(cx + 18, cy + 2 - (feed_ticks % 8), 8, 8, 4, COL_RED); // Apple!
    } else if (happy_ticks > 0) {
        gfx_line(cx - 14, cy - 2, cx - 9, cy - 7, COL_YELLOW);
        gfx_line(cx - 9,  cy - 7, cx - 4, cy - 2, COL_YELLOW);
        gfx_line(cx + 4,  cy - 2, cx + 9, cy - 7, COL_YELLOW);
        gfx_line(cx + 9,  cy - 7, cx + 14, cy - 2, COL_YELLOW);
        gfx_round_rect(cx - 6, cy + 4, 12, 6, 3, COL_GREEN);
    } else if (blink) {
        gfx_rect(cx - 14, cy - 4, 9, 2, main_c);
        gfx_rect(cx + 5,  cy - 4, 9, 2, main_c);
    } else {
        gfx_round_rect(cx - 14, cy - 8, 9, 9, 3, COL_WHITE);
        gfx_round_rect(cx + 5,  cy - 8, 9, 9, 3, COL_WHITE);
        gfx_rect(cx - 11, cy - 5, 3, 3, COL_BLACK);
        gfx_rect(cx + 8,  cy - 5, 3, 3, COL_BLACK);
        gfx_rect(cx - 5, cy + 5, 10, 2, hunger < 25 ? COL_RED : main_c);
    }

    // Right-hand live stats panel
    gfx_round_rect(136, 20, 98, 72, 5, COL_SLATE);
    gfx_text(142, 24, "HUNGER", rgb565(160, 185, 205), COL_SLATE);
    draw_bar(142, 34, 86, hunger, hunger < 25 ? COL_RED : COL_ORANGE);
    gfx_text(142, 44, "HAPPY", rgb565(160, 185, 205), COL_SLATE);
    draw_bar(142, 54, 86, happy, COL_GREEN);
    gfx_text(142, 64, "ENERGY", rgb565(160, 185, 205), COL_SLATE);
    draw_bar(142, 74, 86, energy, COL_CYAN);

    // 5-button care toolbar
    for (int i = 0; i < 5; ++i) {
        int x = 5 + i * 47;
        uint16_t bg = (i == act_idx) ? rgb565(25, 85, 150) : COL_SLATE;
        gfx_round_rect(x, 97, 44, 17, 4, bg);
        gfx_text(x + 7, 102, ACT_LBL[i], i == act_idx ? COL_YELLOW : COL_WHITE, bg);
    }

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Do Action  [B]Next  Hold[B]Exit", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
