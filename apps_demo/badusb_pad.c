#include "stickos_v1.h"

#define PAYLOAD_COUNT 4

static uint16_t* fb = 0;
static int       hid_active = 0;
static int       sel_idx = 0;
static int       confirm_step = 0;
static int       jiggler_on = 0;
static int       has_custom = 0;
static uint32_t  last_jiggle_ms = 0;
static char      custom_buf[1024];
static char      status_msg[38] = "Press [A] to Arm USB-HID Mode";

static const char* NAMES[PAYLOAD_COUNT] = {
    "1. Custom VFS DuckyScript",
    "2. Hello StickOS Banner",
    "3. Sys Timestamp Comment",
    "4. Live Keep-Awake Jiggler"
};

static const char* BUILTIN_1 =
    "STRING Hello from StickOS M5StickS3 USB-HID!\n"
    "ENTER\n";

static const char* BUILTIN_2 =
    "STRING # StickOS-S3 Automation OK\n"
    "ENTER\n";

static void set_msg(const char* s) {
    int i = 0;
    while (s[i] && i < 37) { status_msg[i] = s[i]; i++; }
    status_msg[i] = 0;
}

static int starts_with(const char* s, const char* pre) {
    while (*pre) {
        if (*s != *pre) return 0;
        s++; pre++;
    }
    return 1;
}

static uint32_t parse_u32(const char* s) {
    uint32_t v = 0;
    while (*s == ' ') s++;
    while (*s >= '0' && *s <= '9') { v = v * 10u + (uint32_t)(*s - '0'); s++; }
    return v;
}

static uint8_t char_to_hid(char c) {
    if (c >= 'a' && c <= 'z') return (uint8_t)(0x04 + (c - 'a'));
    if (c >= 'A' && c <= 'Z') return (uint8_t)(0x04 + (c - 'A'));
    if (c >= '1' && c <= '9') return (uint8_t)(0x1E + (c - '1'));
    if (c == '0') return 0x27;
    if (c == ' ') return 0x2C;
    return 0;
}

static void run_ducky_script(const char* script) {
    const char* p = script;
    char line[128];
    while (*p) {
        int n = 0;
        while (*p && *p != '\n' && *p != '\r' && n < 126) {
            line[n++] = *p++;
        }
        line[n] = 0;
        while (*p == '\r' || *p == '\n') p++;
        if (n == 0 || starts_with(line, "REM ")) continue;

        if (starts_with(line, "STRING ")) {
            usb_hid_type(line + 7);
        } else if (starts_with(line, "DELAY ")) {
            uint32_t ms = parse_u32(line + 6);
            if (ms > 5000) ms = 5000;
            uint32_t t0 = sys_millis();
            while (sys_millis() - t0 < ms) { if (sys_yield()) return; }
        } else if (starts_with(line, "ENTER")) {
            usb_hid_key(HID_KEY_ENTER, 0);
        } else if (starts_with(line, "TAB")) {
            usb_hid_key(HID_KEY_TAB, 0);
        } else if (starts_with(line, "GUI ")) {
            uint8_t kc = char_to_hid(line[4]);
            if (kc) usb_hid_key(kc, HID_MOD_LGUI);
        } else if (starts_with(line, "CTRL ")) {
            uint8_t kc = char_to_hid(line[5]);
            if (kc) usb_hid_key(kc, HID_MOD_LCTRL);
        } else if (starts_with(line, "ALT ")) {
            uint8_t kc = char_to_hid(line[4]);
            if (kc) usb_hid_key(kc, HID_MOD_LALT);
        }
    }
}

static void load_custom_script(void) {
    has_custom = 0;
    int32_t fd = vfs_open("custom.txt", VFS_MODE_READ);
    if (fd >= 0) {
        int32_t n = vfs_read(fd, custom_buf, sizeof(custom_buf) - 1);
        vfs_close(fd);
        if (n > 0) {
            custom_buf[n] = 0;
            has_custom = 1;
        }
    }
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    hid_active   = 0;
    sel_idx      = 0;
    confirm_step = 0;
    jiggler_on   = 0;
    last_jiggle_ms = 0;
    load_custom_script();
    set_msg(has_custom ? "Found custom.txt! [A]Arm HID" : "Press [A] to Arm USB-HID Mode");
    sys_log("badusb_pad.wasm v2 initialized (DuckyScript + Jiggler)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();

    uint32_t inp = input_poll();
    uint32_t now = sys_millis();

    if (inp & INPUT_KEY2_CLICK) {
        sel_idx = (sel_idx + 1) % PAYLOAD_COUNT;
        confirm_step = 0;
    }

    if (inp & INPUT_KEY1_CLICK) {
        if (!hid_active) {
            set_msg("Switching USB -> HID Keyboard...");
            gfx_rect(0, 102, STICKOS_FB_W, 16, COL_DARKBG);
            gfx_text(6, 105, status_msg, COL_YELLOW, COL_DARKBG);
            gfx_present();

            if (usb_set_mode(USB_MODE_HID)) {
                hid_active = 1;
                confirm_step = 0;
                set_msg("HID Armed! [A] Select/Confirm");
            } else {
                set_msg("USB-HID Switch Failed!");
            }
        } else if (sel_idx == 3) {
            jiggler_on = !jiggler_on;
            last_jiggle_ms = now;
            set_msg(jiggler_on ? "Anti-Sleep Jiggler RUNNING!" : "Jiggler Stopped");
        } else if (confirm_step == 0) {
            confirm_step = 1;
            set_msg("CONFIRM: Press [A] again to RUN!");
        } else {
            confirm_step = 0;
            if (!usb_is_mounted()) {
                set_msg("USB Host not mounted yet!");
            } else {
                if (sel_idx == 0) {
                    load_custom_script();
                    if (has_custom) {
                        run_ducky_script(custom_buf);
                        set_msg("Executed custom.txt DuckyScript!");
                    } else {
                        set_msg("Upload custom.txt via Studio!");
                    }
                } else if (sel_idx == 1) {
                    run_ducky_script(BUILTIN_1);
                    set_msg("Payload #2 Sent Over USB-HID!");
                } else {
                    run_ducky_script(BUILTIN_2);
                    set_msg("Payload #3 Sent Over USB-HID!");
                }
            }
        }
    }

    // Active Keep-Awake Shift tap every 25s
    if (hid_active && jiggler_on && usb_is_mounted() && (now - last_jiggle_ms) >= 25000u) {
        last_jiggle_ms = now;
        usb_hid_key(0, HID_MOD_LSHIFT);
        set_msg("Jiggler: Nudge Sent!");
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "USB-HID & DUCKY", COL_ORANGE, COL_SLATE);
    uint16_t hp = hid_active ? (usb_is_mounted() ? COL_GREEN : COL_YELLOW) : rgb565(50, 65, 85);
    gfx_round_rect(158, 2, 78, 12, 3, hp);
    gfx_text(164, 4, hid_active ? (usb_is_mounted() ? "HID:READY" : "HID:WAIT ") : "MODE:STD ",
             hid_active ? COL_BLACK : COL_YELLOW, hp);

    for (int i = 0; i < PAYLOAD_COUNT; ++i) {
        int y = 21 + i * 19;
        int sel = (i == sel_idx);
        uint16_t bg = sel ? (confirm_step ? rgb565(155, 30, 30) : rgb565(25, 80, 140)) : COL_SLATE;
        gfx_round_rect(6, y, 228, 16, 4, bg);
        gfx_text(10, y + 4, NAMES[i], sel ? COL_WHITE : rgb565(180, 195, 210), bg);

        if (i == 0) {
            gfx_text(192, y + 4, has_custom ? "[OK]" : "[--]",
                     has_custom ? COL_GREEN : rgb565(130, 145, 165), bg);
        } else if (i == 3 && jiggler_on) {
            gfx_text(192, y + 4, "[ON]", COL_GREEN, bg);
        }
    }

    // Jiggler countdown progress bar or Studio hint
    if (jiggler_on && hid_active) {
        uint32_t el = now - last_jiggle_ms;
        if (el > 25000u) el = 25000u;
        int w = (int)((el * 228u) / 25000u);
        gfx_round_rect(6, 98, 228, 4, 2, COL_SLATE);
        if (w > 0) gfx_round_rect(6, 98, w, 4, 2, COL_GREEN);
    }

    gfx_text(6, 106, status_msg, confirm_step ? COL_RED : COL_YELLOW, COL_DARKBG);
    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Arm/Confirm [B]Next Hold[B]Exit", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
