#include "../apps_demo/include/stickos_v1.h"

// LAN TCP Port Scanner (reads optional lan_scanner/config.txt: SSID=, PASS=, TARGET=192.168.1.1)
static uint16_t* fb = 0;
static char      ssid[32] = "";
static char      pass[32] = "";
static char      target_ip[20] = "192.168.1.1";
static int       scanning = 0;
static uint8_t   port_st[6] = {0, 0, 0, 0, 0, 0}; // 0=idle, 1=OPEN, 2=CLOSED
static char      msg[38] = "Push lan_scanner/config.txt!";

static const uint16_t PORTS[6] = {22, 80, 443, 1883, 8123, 3389};
static const char*    PNAMES[6] = {"22 SSH", "80 HTTP", "443 TLS", "1883 MQ", "8123 HA", "3389 RD"};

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

static void load_cfg(void) {
    int32_t fd = vfs_open("config.txt", VFS_MODE_READ);
    if (fd < 0) return;
    char buf[256];
    int32_t n = vfs_read(fd, buf, sizeof(buf) - 1);
    vfs_close(fd);
    if (n <= 0) return;
    buf[n] = 0;
    int p = 0;
    while (p < n) {
        char ln[64]; int k = 0;
        while (p < n && buf[p] != '\n' && buf[p] != '\r') { if (k < 63) ln[k++] = buf[p]; p++; }
        ln[k] = 0;
        while (p < n && (buf[p] == '\n' || buf[p] == '\r')) p++;
        if (sw(ln, "SSID="))        cp(ssid, ln + 5, 32);
        else if (sw(ln, "PASS="))   cp(pass, ln + 5, 32);
        else if (sw(ln, "TARGET=")) cp(target_ip, ln + 7, 20);
    }
    if (ssid[0]) set_msg("[A] Connect & Scan Ports!");
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    scanning = 0;
    for (int i = 0; i < 6; ++i) port_st[i] = 0;
    load_cfg();
    sys_log("lan_scanner.wasm initialized");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    char ip[16]; for (int i = 0; i < 16; ++i) ip[i] = 0;
    int conn = net_wifi_status(ip);

    uint32_t inp = input_poll();
    if (inp & INPUT_KEY1_CLICK) {
        if (!conn && ssid[0]) {
            set_msg("Connecting Wi-Fi STA...");
            gfx_rect(0, 102, STICKOS_FB_W, 16, COL_DARKBG);
            gfx_text(6, 105, msg, COL_YELLOW, COL_DARKBG);
            gfx_present();
            conn = net_wifi_connect(ssid, pass);
        }
        if (conn) {
            int open_cnt = 0;
            for (int i = 0; i < 6; ++i) {
                set_msg(PNAMES[i]);
                gfx_rect(0, 102, STICKOS_FB_W, 16, COL_DARKBG);
                gfx_text(6, 105, msg, COL_YELLOW, COL_DARKBG);
                gfx_present();
                int ok = net_tcp_probe(target_ip, PORTS[i]);
                port_st[i] = ok ? 1 : 2;
                if (ok) open_cnt++;
            }
            set_msg(open_cnt > 0 ? "Scan Done! Found OPEN ports" : "Scan Done (No Open Ports)");
            audio_tone(open_cnt > 0 ? 1560 : 720, 45);
        } else {
            set_msg("Set SSID/PASS in config.txt!");
        }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "LAN PORT SCANNER", COL_CYAN, COL_SLATE);
    gfx_text(138, 4, conn ? ip : "OFFLINE", conn ? COL_GREEN : COL_ORANGE, COL_SLATE);

    gfx_text(8, 20, "TARGET:", rgb565(150, 175, 200), COL_DARKBG);
    gfx_text(54, 20, target_ip, COL_YELLOW, COL_DARKBG);

    // 2x3 port tiles
    for (int i = 0; i < 6; ++i) {
        int col = i % 3, row = i / 3;
        int x = 6 + col * 77, y = 34 + row * 32;
        uint16_t bg = port_st[i] == 1 ? rgb565(20, 95, 50) :
                      (port_st[i] == 2 ? rgb565(50, 28, 34) : COL_SLATE);
        gfx_round_rect(x, y, 73, 28, 4, bg);
        gfx_text(x + 5, y + 4, PNAMES[i], COL_WHITE, bg);
        gfx_text(x + 5, y + 16, port_st[i] == 1 ? "OPEN" : (port_st[i] == 2 ? "CLOSED" : "WAIT"),
                 port_st[i] == 1 ? COL_GREEN : (port_st[i] == 2 ? COL_RED : COL_CYAN), bg);
    }

    gfx_text(6, 105, msg, COL_YELLOW, COL_DARKBG);
    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Scan Host         Hold[B]Exit", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
