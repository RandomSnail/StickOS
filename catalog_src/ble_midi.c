#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static int started = 0, note_idx = 0, cc_mod = 64, cc_cut = 64;
static int active_note = -1;
static uint32_t last_cc_ms = 0, note_off_ms = 0;
static const uint8_t SCALE[8] = {60, 62, 64, 67, 69, 72, 74, 76}; // C major pentatonic
static const char*   NAMES[8] = {"C4", "D4", "E4", "G4", "A4", "C5", "D5", "E5"};

static void fmt_u(char* o, int v) {
    if (v < 0) v = 0;
    if (v >= 100) { o[0]=(char)('0'+(v/100)%10); o[1]=(char)('0'+(v/10)%10); o[2]=(char)('0'+v%10); o[3]=0; }
    else if (v >= 10) { o[0]=(char)('0'+(v/10)%10); o[1]=(char)('0'+v%10); o[2]=0; }
    else { o[0]=(char)('0'+v); o[1]=0; }
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    started = net_ble_midi_start();
    note_idx = 0; active_note = -1;
    last_cc_ms = 0; note_off_ms = 0;
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    if (!started) started = net_ble_midi_start();

    int conn = net_ble_midi_conn();
    uint32_t now = sys_millis();
    uint32_t inp = input_poll();

    float ax=0, ay=0, az=1, gx=0, gy=0, gz=0;
    input_imu_read(&ax, &ay, &az, &gx, &gy, &gz);
    int m = 64 + (int)(ay * 63.0f); if (m < 0) m = 0; if (m > 127) m = 127;
    int c = 64 + (int)(ax * 63.0f); if (c < 0) c = 0; if (c > 127) c = 127;
    cc_mod = m; cc_cut = c;

    if (conn && (now - last_cc_ms >= 60)) {
        last_cc_ms = now;
        net_ble_midi_send(0xB0, 1, (uint32_t)cc_mod);   // CC#1 Mod Wheel
        net_ble_midi_send(0xB0, 74, (uint32_t)cc_cut);  // CC#74 Filter Cutoff
    }

    if (inp & INPUT_KEY2_CLICK) {
        note_idx = (note_idx + 1) & 7;
    }
    if (inp & INPUT_KEY1_CLICK) {
        uint8_t n = SCALE[note_idx];
        if (conn) net_ble_midi_send(0x90, n, 110);
        audio_tone(262 + note_idx * 44, 65);
        active_note = n;
        note_off_ms = now + 220;
    }
    if (active_note >= 0 && now >= note_off_ms) {
        if (conn) net_ble_midi_send(0x80, (uint32_t)active_note, 0);
        active_note = -1;
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "BLE MIDI GESTURE", COL_CYAN, COL_SLATE);
    gfx_text(168, 4, conn ? "PAIRED" : "ADV...", conn ? COL_GREEN : COL_YELLOW, COL_SLATE);

    gfx_round_rect(6, 20, 228, 28, 4, COL_SLATE);
    gfx_text(12, 24, "Device: StickOS-MIDI (Ch 1)", COL_WHITE, COL_SLATE);
    gfx_text(12, 36, "Note:", COL_CYAN, COL_SLATE);
    gfx_text(52, 36, NAMES[note_idx], active_note >= 0 ? COL_GREEN : COL_YELLOW, COL_SLATE);
    gfx_text(94, 36, active_note >= 0 ? "NOTE ON!" : "Ready", COL_WHITE, COL_SLATE);

    // Live CC bars
    char b1[8], b2[8]; fmt_u(b1, cc_mod); fmt_u(b2, cc_cut);
    gfx_text(8, 56, "CC#1  Mod :", COL_CYAN, COL_DARKBG);
    gfx_text(84, 56, b1, COL_WHITE, COL_DARKBG);
    gfx_rect(112, 56, 120, 10, COL_SLATE);
    gfx_rect(112, 56, (cc_mod * 120) / 127, 10, COL_CYAN);

    gfx_text(8, 74, "CC#74 Filt:", COL_YELLOW, COL_DARKBG);
    gfx_text(84, 74, b2, COL_WHITE, COL_DARKBG);
    gfx_rect(112, 74, 120, 10, COL_SLATE);
    gfx_rect(112, 74, (cc_cut * 120) / 127, 10, COL_YELLOW);

    gfx_text(8, 96, "Tilt StickS3 to modulate DAW!", rgb565(150, 180, 200), COL_DARKBG);

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Note [B]Pitch Hold[B]Exit", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
