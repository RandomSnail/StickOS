#include "../apps_demo/include/stickos_v1.h"

// Smart Home / WLED / Home Assistant / Wake-on-LAN Pocket Remote
// Configure via Studio -> Push smart_remote/config.txt:
//   SSID=MyWiFi
//   PASS=MyPassword
//   WOL=AA:BB:CC:DD:EE:FF
//   URL1=http://192.168.1.50/win&T=2
//   URL2=http://192.168.1.10:8123/api/webhook/stickos
static uint16_t* fb = 0;
static char      ssid[32] = "";
static char      pass[32] = "";
static char      wol_mac[24] = "AA:BB:CC:DD:EE:FF";
static char      url1[80] = "http://192.168.1.50/win&T=2";
static char      url2[80] = "http://192.168.1.10:8123/api/webhook/stickos";
static int       sel = 0; // 0=Connect Wi-Fi, 1=WLED Toggle, 2=HA Webhook, 3=Wake-on-LAN
static char      msg[38] = "Push smart_remote/config.txt!";

static const char* ITEMS[4] = {
    "1. Connect Configured Wi-Fi",
    "2. WLED / REST GET (URL1)",
    "3. Home Assistant POST (URL2)",
    "4. Send Wake-on-LAN Packet"
};

static void set_msg(const char* s) {
    int i = 0; while (s[i] && i < 37) { msg[i] = s[i]; i++; } msg[i] = 0;
}

static int sw(const char* s, const char* pre) {
    while (*pre) { if (*s != *pre) return 0; s++; pre++; }
    return 1;
}

static void cp(char* dst, const char* src, int maxl) {
    int i = 0; while (src[i] && i < maxl - 1) { dst[i] = src[i]; i++; } dst[i] = 0;
}

static void load_config(void) {
    int32_t fd = vfs_open("config.txt", VFS_MODE_READ);
    if (fd < 0) return;
    char buf[512];
    int32_t n = vfs_read(fd, buf, sizeof(buf) - 1);
    vfs_close(fd);
    if (n <= 0) return;
    buf[n] = 0;
    int p = 0;
    while (p < n) {
        char ln[96]; int k = 0;
        while (p < n && buf[p] != '\n' && buf[p] != '\r') { if (k < 95) ln[k++] = buf[p]; p++; }
        ln[k] = 0;
        while (p < n && (buf[p] == '\n' || buf[p] == '\r')) p++;
        if (sw(ln, "SSID="))      cp(ssid, ln + 5, 32);
        else if (sw(ln, "PASS=")) cp(pass, ln + 5, 32);
        else if (sw(ln, "WOL="))  cp(wol_mac, ln + 4, 24);
        else if (sw(ln, "URL1=")) cp(url1, ln + 5, 80);
        else if (sw(ln, "URL2=")) cp(url2, ln + 5, 80);
    }
    if (ssid[0]) set_msg("Config loaded! [A] Connect Wi-Fi");
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    sel = 0;
    load_config();
    sys_log("smart_remote.wasm initialized");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    char ip[16]; for (int i = 0; i < 16; ++i) ip[i] = 0;
    int conn = net_wifi_status(ip);

    uint32_t inp = input_poll();
    if (inp & INPUT_KEY2_CLICK) sel = (sel + 1) % 4;
    if (inp & INPUT_KEY1_CLICK) {
        if (sel == 0) {
            if (!ssid[0]) {
                set_msg("No SSID in config.txt!");
            } else {
                set_msg("Connecting to Wi-Fi STA...");
                gfx_rect(0, 102, STICKOS_FB_W, 16, COL_DARKBG);
                gfx_text(6, 105, msg, COL_YELLOW, COL_DARKBG);
                gfx_present();
                int ok = net_wifi_connect(ssid, pass);
                set_msg(ok ? "Wi-Fi Connected!" : "Wi-Fi Connect Failed");
                audio_tone(ok ? 1480 : 380, 50);
            }
        } else if (!conn) {
            set_msg("Connect Wi-Fi first (#1)!");
        } else if (sel == 1) {
            char resp[32];
            int32_t st = net_http_req(0, url1, "", resp, 32);
            set_msg(st >= 200 && st < 300 ? "HTTP GET 200 OK!" : "HTTP GET Failed");
            audio_tone(st >= 200 && st < 300 ? 1500 : 400, 40);
        } else if (sel == 2) {
            char resp[32];
            int32_t st = net_http_req(1, url2, "{\"src\":\"sticks3\"}", resp, 32);
            set_msg(st >= 200 && st < 300 ? "Webhook POST OK!" : "Webhook Failed");
            audio_tone(st >= 200 && st < 300 ? 1500 : 400, 40);
        } else {
            int ok = net_wol(wol_mac);
            set_msg(ok ? "WoL Magic Packet Sent!" : "Invalid MAC in config.txt");
            audio_tone(ok ? 1640 : 400, 50);
        }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "SMART HOME & WOL", COL_CYAN, COL_SLATE);
    gfx_text(138, 4, conn ? ip : "OFFLINE", conn ? COL_GREEN : COL_ORANGE, COL_SLATE);

    for (int i = 0; i < 4; ++i) {
        int y = 21 + i * 20;
        int is_s = (i == sel);
        uint16_t bg = is_s ? rgb565(25, 80, 140) : COL_SLATE;
        gfx_round_rect(6, y, 228, 17, 4, bg);
        gfx_text(10, y + 5, ITEMS[i], is_s ? COL_WHITE : rgb565(180, 195, 210), bg);
    }

    gfx_text(6, 105, msg, COL_YELLOW, COL_DARKBG);
    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Execute  [B]Next  Hold[B]Exit", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
