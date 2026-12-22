#include "stickos_v1.h"

static uint16_t* fb = 0;
static int       g_present = 0;
static uint32_t  g_fw = 0;
static int       g_ext5v = 0;
static int       g_auto_poll = 0;
static uint32_t  g_last_poll_ms = 0;
static uint32_t  g_scans = 0;
static char      g_uid_line[36] = "No ISO14443-A tag scanned";
static char      g_type_line[36] = "Card Type: --";
static char      g_msg[38] = "Probing PN532 on Grove 0x24...";

static void set_msg(const char* s) {
    int i = 0;
    while (s[i] && i < 37) { g_msg[i] = s[i]; i++; }
    g_msg[i] = 0;
}

static void fmt_uid(char* out, const uint8_t* uid, uint32_t len) {
    const char* H = "0123456789ABCDEF";
    int p = 0;
    out[p++] = 'U'; out[p++] = 'I'; out[p++] = 'D'; out[p++] = ':'; out[p++] = ' ';
    for (uint32_t i = 0; i < len && i < 10 && p < 33; ++i) {
        if (i > 0) out[p++] = ':';
        out[p++] = H[(uid[i] >> 4) & 0xF];
        out[p++] = H[uid[i] & 0xF];
    }
    out[p] = 0;
}

static const char* classify_sak(uint8_t sak) {
    if (sak == 0x08) return "MIFARE Classic 1K";
    if (sak == 0x18) return "MIFARE Classic 4K";
    if (sak == 0x00) return "NTAG21x / Ultralight";
    if (sak == 0x20) return "DESFire / ISO14443-4";
    if (sak == 0x09) return "MIFARE Mini";
    return "ISO14443-A Generic";
}

static void probe_hw(void) {
    g_present = exp_pn532_probe(&g_fw);
    if (g_present) {
        set_msg("PN532 Online! [A]Scan Hold[A]Auto");
    } else {
        set_msg("No PN532 @0x24. [B]5V [A]Retry");
    }
}

static void do_poll_tag(int silent_miss) {
    uint8_t uid[10]; uint32_t ulen = 0, meta = 0;
    if (exp_pn532_poll(uid, &ulen, &meta)) {
        g_scans++;
        fmt_uid(g_uid_line, uid, ulen);
        uint8_t sak = (uint8_t)(meta & 0xFFu);
        const char* ct = classify_sak(sak);
        int i = 0;
        const char* pfx = "Type: ";
        for (int j = 0; pfx[j]; ++j) g_type_line[i++] = pfx[j];
        for (int j = 0; ct[j] && i < 35; ++j) g_type_line[i++] = ct[j];
        g_type_line[i] = 0;

        int32_t fd = vfs_open("tags.txt", VFS_MODE_APPEND);
        if (fd >= 0) {
            uint32_t l = 0; while (g_uid_line[l]) l++;
            vfs_write(fd, g_uid_line, l);
            vfs_write(fd, "\n", 1);
            vfs_close(fd);
        }
        audio_tone(1560, 45);
        set_msg("Tag Logged to tags.txt!");
    } else if (!silent_miss) {
        set_msg("Hold 13.56MHz card on PN532");
    }
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    g_ext5v = 0;
    g_auto_poll = 0;
    g_last_poll_ms = 0;
    probe_hw();
    sys_log("nfc_pn532.wasm v2 started (Auto-Poll + Guarded 5V)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t inp = input_poll();
    uint32_t now = sys_millis();

    if (inp & INPUT_KEY2_CLICK) {
        int rc = bus_rail_ext5v(g_ext5v ? 0u : 1u);
        if (rc == 1) {
            g_ext5v = 1;
            set_msg("EXT_5V ON -> Re-probing PN532");
            probe_hw();
        } else if (rc == 0) {
            g_ext5v = 0;
            set_msg("EXT_5V OFF");
        } else {
            set_msg("EXT_5V Blocked (<15% Bat)");
        }
    }

    if (inp & INPUT_KEY1_LONG) {
        if (g_present) {
            g_auto_poll = !g_auto_poll;
            set_msg(g_auto_poll ? "Continuous Auto-Scan ON" : "Manual Scan Mode");
        }
    } else if (inp & INPUT_KEY1_CLICK) {
        if (!g_present) probe_hw();
        else do_poll_tag(0);
    }

    if (g_present && g_auto_poll && (now - g_last_poll_ms >= 550u)) {
        g_last_poll_ms = now;
        do_poll_tag(1);
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "PN532 NFC READER", COL_CYAN, COL_SLATE);
    if (g_auto_poll) {
        gfx_round_rect(128, 2, 42, 12, 3, COL_GREEN);
        gfx_text(134, 4, "AUTO", COL_BLACK, COL_GREEN);
    }
    gfx_text(182, 4, g_ext5v ? "5V:ON" : "5V:OFF", g_ext5v ? COL_ORANGE : COL_GREEN, COL_SLATE);

    if (g_present) {
        char fws[32] = "PN5";
        const char* H = "0123456789ABCDEF";
        uint8_t ic  = (uint8_t)((g_fw >> 24) & 0xFF);
        uint8_t ver = (uint8_t)((g_fw >> 16) & 0xFF);
        uint8_t rev = (uint8_t)((g_fw >> 8) & 0xFF);
        fws[3] = H[(ic >> 4) & 0xF]; fws[4] = H[ic & 0xF];
        fws[5] = ' '; fws[6] = 'F'; fws[7] = 'W'; fws[8] = ' ';
        fws[9] = (char)('0' + (ver % 10)); fws[10] = '.';
        fws[11] = (char)('0' + (rev % 10)); fws[12] = 0;
        gfx_text(8, 22, fws, COL_GREEN, COL_DARKBG);

        gfx_round_rect(6, 36, 228, 56, 5, COL_SLATE);
        gfx_text(12, 44, g_uid_line, COL_WHITE, COL_SLATE);
        gfx_text(12, 62, g_type_line, COL_CYAN, COL_SLATE);
        gfx_text(12, 78, "Grove I2C 0x24 (106kbps TypeA)", rgb565(160, 180, 200), COL_SLATE);
    } else {
        gfx_round_rect(8, 24, 224, 70, 5, COL_SLATE);
        gfx_text(14, 30, "PN532 NOT FOUND ON GROVE", COL_ORANGE, COL_SLATE);
        gfx_text(14, 46, "Connect Grove Port.A (G9/G10)", COL_WHITE, COL_SLATE);
        gfx_text(14, 60, "Set PN532 DIP switches -> I2C", COL_CYAN, COL_SLATE);
        gfx_text(14, 74, "Press [B] if module needs 5V", COL_YELLOW, COL_SLATE);
    }

    gfx_text(6, 108, g_msg, COL_YELLOW, COL_DARKBG);
    gfx_rect(0, 121, STICKOS_FB_W, 14, COL_SLATE);
    gfx_text(4, 124, "[A]Read Hold[A]Auto [B]5V Hold[B]X", rgb565(190, 210, 225), COL_SLATE);
    gfx_present();
    sys_yield();
}
