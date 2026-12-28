#include "../apps_demo/include/stickos_v1.h"

// Expressive BLE-MIDI Gesture Synth: 3 Scales + Auto-Arpeggiator + Octave + IMU Mod/Filter
static uint16_t* fb = 0;
static int       started = 0, note_idx = 0, scale_idx = 0, oct = 0, arp_on = 0;
static int       cc_mod = 64, cc_cut = 64, active_note = -1;
static uint32_t  last_cc_ms = 0, note_off_ms = 0, last_arp_ms = 0;

static const uint8_t SCALES[3][8] = {
    {60, 62, 64, 67, 69, 72, 74, 76}, // C Major Pentatonic
    {57, 59, 60, 62, 64, 65, 67, 69}, // A Natural Minor
    {62, 64, 65, 67, 69, 71, 72, 74}  // D Dorian
};
static const uint16_t FREQS[3][8] = {
    {262, 294, 330, 392, 440, 523, 587, 659},
    {220, 247, 262, 294, 330, 349, 392, 440},
    {294, 330, 349, 392, 440, 494, 523, 587}
};
static const char* SCALE_N[3] = {"C-PENT", "A-MIN ", "D-DOR "};
static const char* OCT_N[3]   = {"OCT0", "OCT+", "OCT-"};

static void fmt_u(char* o, int v) {
    if (v < 0) v = 0;
    if (v >= 100) { o[0]=(char)('0'+(v/100)%10); o[1]=(char)('0'+(v/10)%10); o[2]=(char)('0'+v%10); o[3]=0; }
    else if (v >= 10) { o[0]=(char)('0'+(v/10)%10); o[1]=(char)('0'+v%10); o[2]=0; }
    else { o[0]=(char)('0'+v); o[1]=0; }
}

static void trigger_note(int conn, uint32_t now, int idx) {
    int shift = (oct == 1) ? 12 : ((oct == 2) ? -12 : 0);
    int n = (int)SCALES[scale_idx][idx] + shift;
    if (n < 24) n = 24; if (n > 108) n = 108;
    if (active_note >= 0 && conn) net_ble_midi_send(0x80, (uint32_t)active_note, 0);
    if (conn) net_ble_midi_send(0x90, (uint32_t)n, 110);
    uint32_t hz = FREQS[scale_idx][idx];
    if (oct == 1) hz *= 2u; else if (oct == 2) hz /= 2u;
    audio_tone(hz, arp_on ? 50 : 80);
    active_note = n;
    note_off_ms = now + (arp_on ? 110u : 220u);
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    started = net_ble_midi_start();
    note_idx = 0; scale_idx = 0; oct = 0; arp_on = 0; active_note = -1;
    last_cc_ms = 0; note_off_ms = 0; last_arp_ms = 0;
    sys_log("ble_midi.wasm initialized (3 scales + arpeggiator + octave)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    if (!started) started = net_ble_midi_start();

    int conn = net_ble_midi_conn();
    uint32_t now = sys_millis();
    uint32_t inp = input_poll();

    float ax = 0, ay = 0, az = 1, gx = 0, gy = 0, gz = 0;
    input_imu_read(&ax, &ay, &az, &gx, &gy, &gz);
    int m = 64 + (int)(ay * 63.0f); if (m < 0) m = 0; if (m > 127) m = 127;
    int c = 64 + (int)(ax * 63.0f); if (c < 0) c = 0; if (c > 127) c = 127;
    cc_mod = m; cc_cut = c;

    if (conn && (now - last_cc_ms >= 55u)) {
        last_cc_ms = now;
        net_ble_midi_send(0xB0, 1, (uint32_t)cc_mod);
        net_ble_midi_send(0xB0, 74, (uint32_t)cc_cut);
    }

    if (inp & INPUT_KEY1_LONG) {
        arp_on = !arp_on;
        audio_tone(arp_on ? 1320 : 740, 35);
    } else if (inp & INPUT_KEY1_CLICK) {
        if (arp_on) {
            oct = (oct + 1) % 3;
        } else {
            trigger_note(conn, now, note_idx);
        }
    }
    if (inp & INPUT_KEY2_CLICK) {
        if (arp_on) scale_idx = (scale_idx + 1) % 3;
        else note_idx = (note_idx + 1) & 7;
    }

    // Auto-Arpeggiator rate modulated live by IMU filter tilt!
    if (arp_on) {
        uint32_t rate_ms = 260u - (uint32_t)((cc_cut * 170) / 127);
        if (rate_ms < 85u) rate_ms = 85u;
        if (now - last_arp_ms >= rate_ms) {
            last_arp_ms = now;
            note_idx = (note_idx + 1) & 7;
            trigger_note(conn, now, note_idx);
        }
    }

    if (active_note >= 0 && now >= note_off_ms) {
        if (conn) net_ble_midi_send(0x80, (uint32_t)active_note, 0);
        active_note = -1;
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, arp_on ? "BLE MIDI [ARP]" : "BLE MIDI SYNTH", arp_on ? COL_MAGENTA : COL_CYAN, COL_SLATE);
    gfx_text(104, 4, SCALE_N[scale_idx], COL_YELLOW, COL_SLATE);
    gfx_text(176, 4, conn ? "PAIRED" : "ADV...", conn ? COL_GREEN : COL_ORANGE, COL_SLATE);

    // 8-step interactive pitch keyboard strip
    for (int i = 0; i < 8; ++i) {
        int x = 8 + i * 28;
        int is_n = (i == note_idx);
        uint16_t bg = is_n ? (active_note >= 0 ? COL_GREEN : rgb565(30, 90, 160)) : COL_SLATE;
        gfx_round_rect(x, 21, 25, 28, 4, bg);
        char ns[4]; fmt_u(ns, (int)SCALES[scale_idx][i]);
        gfx_text(x + 6, 31, ns, is_n ? COL_BLACK : COL_WHITE, bg);
    }

    // Live CC bars
    char b1[8], b2[8]; fmt_u(b1, cc_mod); fmt_u(b2, cc_cut);
    gfx_text(8, 56, "CC#1  Mod :", COL_CYAN, COL_DARKBG);
    gfx_text(82, 56, b1, COL_WHITE, COL_DARKBG);
    gfx_round_rect(108, 56, 124, 10, 3, COL_SLATE);
    gfx_round_rect(108, 56, (cc_mod * 124) / 127, 10, 3, COL_CYAN);

    gfx_text(8, 73, "CC#74 Filt:", COL_YELLOW, COL_DARKBG);
    gfx_text(82, 73, b2, COL_WHITE, COL_DARKBG);
    gfx_round_rect(108, 73, 124, 10, 3, COL_SLATE);
    gfx_round_rect(108, 73, (cc_cut * 124) / 127, 10, 3, COL_YELLOW);

    gfx_text(8, 94, "BLE: StickOS-MIDI  | ", rgb565(160, 185, 205), COL_DARKBG);
    gfx_text(142, 94, OCT_N[oct], COL_GREEN, COL_DARKBG);
    gfx_text(182, 94, arp_on ? "ARP:ON" : "MANUAL", arp_on ? COL_MAGENTA : COL_CYAN, COL_DARKBG);

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, arp_on ? "[A]Oct [B]Scale Hold[A]StopArp" : "[A]Play [B]Note Hold[A]Arp", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
