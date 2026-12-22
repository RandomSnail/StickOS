#include "../apps_demo/include/stickos_v1.h"

typedef struct {
    char trig[14];
    char act[16];
    uint8_t trig_id; // 0=FLICK, 1=SHAKE, 2=FACEDOWN, 3=BTN_A
    uint8_t act_id;  // 0=IR_NEC, 1=BLE_KEY, 2=BEEP, 3=USB_TYPE
    uint32_t p1, p2;
} rule_t;

static uint16_t* fb = 0;
static rule_t rules[4];
static int rule_cnt = 0, sel = 0, armed = 1;
static uint32_t last_fire_ms = 0, fire_cnt = 0;
static char last_evt[34] = "Armed! Flick/Shake or [A] Test";

static void set_str(char* d, const char* s, int m) {
    int i = 0; while (s[i] && i < m - 1) { d[i] = s[i]; i++; } d[i] = 0;
}

static void load_default_rules(void) {
    rule_cnt = 4;
    set_str(rules[0].trig, "WRIST FLICK", 14); set_str(rules[0].act, "IR NEC 00/45", 16);
    rules[0].trig_id = 0; rules[0].act_id = 0; rules[0].p1 = 0x00; rules[0].p2 = 0x45;

    set_str(rules[1].trig, "SHAKE >2.2g", 14); set_str(rules[1].act, "CHIME ALERT", 16);
    rules[1].trig_id = 1; rules[1].act_id = 2; rules[1].p1 = 1560; rules[1].p2 = 90;

    set_str(rules[2].trig, "FACE-DOWN",   14); set_str(rules[2].act, "BLE NEXT SLD", 16);
    rules[2].trig_id = 2; rules[2].act_id = 1; rules[2].p1 = 0; rules[2].p2 = 0x4F;

    set_str(rules[3].trig, "BUTTON [A]",  14); set_str(rules[3].act, "IR NEC 04/08", 16);
    rules[3].trig_id = 3; rules[3].act_id = 0; rules[3].p1 = 0x04; rules[3].p2 = 0x08;
}

static void load_vfs_rules(void) {
    int fd = vfs_open("rules.txt", 0);
    if (fd < 0) return;
    char buf[256];
    int n = vfs_read(fd, buf, 255);
    vfs_close(fd);
    if (n <= 4) return;
    buf[n] = 0;
    // Simple line format from Studio: "FLICK->IR:04:08" (overrides slot 0/1/2/3 labels)
    int idx = 0, p = 0;
    while (p < n && idx < 4) {
        int e = p;
        while (e < n && buf[e] != '\n' && buf[e] != '\r') e++;
        if (e > p + 3) {
            char line[32]; int k = 0;
            for (int i = p; i < e && k < 31; ++i) line[k++] = buf[i];
            line[k] = 0;
            // Parse trigger prefix
            if (line[0] == 'F' && line[1] == 'L') rules[idx].trig_id = 0;
            else if (line[0] == 'S') rules[idx].trig_id = 1;
            else if (line[0] == 'D') rules[idx].trig_id = 2;
            else rules[idx].trig_id = 3;
            set_str(rules[idx].act, line, 16);
            idx++;
        }
        p = e + 1;
    }
    if (idx > 0) set_str(last_evt, "Loaded rules.txt from Studio!", 34);
}

static void fire_rule(int idx) {
    if (idx < 0 || idx >= rule_cnt) return;
    last_fire_ms = sys_millis();
    fire_cnt++;
    if (rules[idx].act_id == 0) {
        ir_tx_nec(rules[idx].p1, rules[idx].p2);
        audio_tone(1200, 45);
    } else if (rules[idx].act_id == 1) {
        net_ble_hid_send(rules[idx].p1, rules[idx].p2);
        audio_tone(1400, 45);
    } else {
        audio_tone(rules[idx].p1 ? rules[idx].p1 : 1500, rules[idx].p2 ? rules[idx].p2 : 80);
    }
    set_str(last_evt, rules[idx].act, 34);
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    load_default_rules();
    load_vfs_rules();
    sel = 0; armed = 1; fire_cnt = 0; last_fire_ms = 0;
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t now = sys_millis();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY2_CLICK) sel = (sel + 1) % rule_cnt;
    if (inp & INPUT_KEY1_LONG)  armed = !armed;
    if (inp & INPUT_KEY1_CLICK) fire_rule(sel);

    if (armed && (now - last_fire_ms >= 900)) {
        float ax=0, ay=0, az=1, gx=0, gy=0, gz=0;
        input_imu_read(&ax, &ay, &az, &gx, &gy, &gz);
        float gmag = ax*ax + ay*ay + az*az;
        for (int i = 0; i < rule_cnt; ++i) {
            if (rules[i].trig_id == 0 && (gy > 240.0f || gy < -240.0f)) { fire_rule(i); break; }
            if (rules[i].trig_id == 1 && gmag > 5.0f)                   { fire_rule(i); break; }
            if (rules[i].trig_id == 2 && az < -0.75f)                   { fire_rule(i); break; }
        }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "MACRO RULE ENGINE", COL_CYAN, COL_SLATE);
    gfx_text(174, 4, armed ? "ARMED" : "PAUSE", armed ? COL_GREEN : COL_YELLOW, COL_SLATE);

    for (int i = 0; i < rule_cnt; ++i) {
        int y = 20 + i * 20;
        uint16_t bg = (i == sel) ? rgb565(25, 78, 132) : COL_SLATE;
        gfx_round_rect(6, y, 228, 17, 3, bg);
        gfx_text(10, y + 5, rules[i].trig, (i == sel) ? COL_WHITE : COL_CYAN, bg);
        gfx_text(106, y + 5, "->", COL_YELLOW, bg);
        gfx_text(124, y + 5, rules[i].act, COL_GREEN, bg);
    }

    gfx_text(6, 104, last_evt, COL_YELLOW, COL_DARKBG);
    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Run Hld[A]Arm [B]Sel Hld[B]X", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
