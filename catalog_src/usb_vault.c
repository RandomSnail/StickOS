#include "../apps_demo/include/stickos_v1.h"

// PIN-Locked (A-B-A) USB Hardware Password / Snippet Typer
static uint16_t* fb = 0;
static int       unlocked = 0, pin_step = 0, hid_on = 0, sel = 0;
static char      msg[36] = "Unlock PIN: [A] -> [B] -> [A]";

static const char* LABELS[3] = {"1. SSH Dev Command", "2. Wi-Fi Guest Key", "3. Git Status Macro"};
static const char* VALUES[3] = {
    "ssh admin@192.168.1.10\n",
    "StickOS-Guest-2026!\n",
    "git status -sb\n"
};

static void set_msg(const char* s) {
    int i = 0; while (s[i] && i < 35) { msg[i] = s[i]; i++; } msg[i] = 0;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    unlocked = 0; pin_step = 0; hid_on = 0; sel = 0;
    sys_log("usb_vault.wasm initialized (PIN-protected USB-HID typer)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t inp = input_poll();

    if (!unlocked) {
        if (inp & INPUT_KEY1_CLICK) {
            if (pin_step == 0 || pin_step == 2) {
                pin_step++;
                audio_tone(1200 + (uint32_t)pin_step * 200u, 30);
                if (pin_step >= 3) {
                    unlocked = 1;
                    hid_on = usb_set_mode(USB_MODE_HID);
                    set_msg(hid_on ? "Unlocked & USB-HID Ready!" : "Unlocked (Plug USB-C)");
                }
            } else { pin_step = 0; audio_tone(320, 60); }
        } else if (inp & INPUT_KEY2_CLICK) {
            if (pin_step == 1) { pin_step++; audio_tone(1400, 30); }
            else               { pin_step = 0; audio_tone(320, 60); }
        }
    } else {
        if (inp & INPUT_KEY2_CLICK) sel = (sel + 1) % 3;
        if (inp & INPUT_KEY1_CLICK) {
            if (usb_is_mounted()) {
                usb_hid_type(VALUES[sel]);
                set_msg("Typed Snippet via USB-HID!");
                audio_tone(1560, 40);
            } else {
                set_msg("USB Host not mounted!");
            }
        }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "USB SNIPPET VAULT", COL_ORANGE, COL_SLATE);
    gfx_text(176, 4, unlocked ? "UNLOCK" : "LOCKED", unlocked ? COL_GREEN : COL_RED, COL_SLATE);

    if (!unlocked) {
        gfx_round_rect(14, 24, 212, 74, 8, COL_SLATE);
        gfx_text_scaled(52, 32, "PIN REQUIRED", COL_ORANGE, COL_TRANSPARENT, 2);
        gfx_text(30, 56, "Sequence: [A] -> [B] -> [A]", COL_WHITE, COL_SLATE);
        for (int i = 0; i < 3; ++i)
            gfx_round_rect(72 + i * 34, 72, 24, 14, 4, i < pin_step ? COL_GREEN : rgb565(35, 50, 70));
    } else {
        for (int i = 0; i < 3; ++i) {
            int y = 22 + i * 24;
            uint16_t bg = (i == sel) ? rgb565(25, 80, 140) : COL_SLATE;
            gfx_round_rect(8, y, 224, 20, 4, bg);
            gfx_text(14, y + 6, LABELS[i], i == sel ? COL_WHITE : COL_CYAN, bg);
        }
    }

    gfx_text(6, 104, msg, COL_YELLOW, COL_DARKBG);
    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, unlocked ? "[A]Type [B]Next      Hold[B]Exit" : "Enter PIN: A, B, A   Hold[B]Exit", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
