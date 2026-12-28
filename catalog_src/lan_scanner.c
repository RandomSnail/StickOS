#include "../apps_demo/include/stickos_v1.h"

// LAN TCP Port Scanner v2 (reads optional config.txt: SSID=, PASS=, TARGET=192.168.1.1)
static uint16_t* fb = 0;
static char      ssid[32] = "";
static char      pass[32] = "";
static char      cfg_target[20] = "192.168.1.1";
static char      target_ip[20]  = "192.168.1.1";
static int       preset_idx = 0;
static uint8_t   host_bump = 0;
static uint8_t   port_st[9]; // 0=idle, 1=OPEN, 2=CLOSED
static uint32_t  last_scan_ms = 0;
static char      msg[38] = "[A]Scan  Hld[A]+1 Host  [B]Target";

#define NUM_PORTS 9
static const uint16_t PORTS[NUM_PORTS]  = {22, 53, 80, 443, 445, 1883, 5000, 8080, 8123};
static const char*    PNAMES[NUM_PORTS] = {
    "22 SSH", "53 DNS", "80 HTTP",
    "443 TLS", "445 SMB", "1883 MQ",
    "5000 AP", "8080 WB", "8123 HA"
};

#define NUM_TARGETS 4
static const char* PRESET_IPS[NUM_TARGETS] = {
    "192.168.1.1", "192.168.0.1", "10.0.0.1", "192.168.4.1"
};

static char* put_str(char* p, const char* s) {
    while (*s) *p++ = *s++;
    *p = 0;
    return p;
}

static char* put_u(char* p, uint32_t v) {
    char t[12]; int k = 0;
    if (!v) { *p++ = '0'; *p = 0; return p; }
    while (v && k < 11) { t[k++] = (char)('0' + (v % 10)); v /= 10; }
    while (k--) *p++ = t[k];
    *p = 0;
    return p;
}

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

static void rebuild_target_ip(void) {
    const char* base = (preset_idx == 0) ? cfg_target : PRESET_IPS[preset_idx];
    cp(target_ip, base, 20);
    if (host_bump == 0) return;
    // Find last dot and increment final octet
    int last_dot = -1;
    for (int i = 0; target_ip[i]; ++i) if (target_ip[i] == '.') last_dot = i;
    if (last_dot < 0) return;
    uint32_t oct = 0;
    for (int i = last_dot + 1; target_ip[i] >= '0' && target_ip[i] <= '9'; ++i) {
        oct = oct * 10u + (uint32_t)(target_ip[i] - '0');
    }
    oct = ((oct - 1u + host_bump) % 254u) + 1u;
    put_u(target_ip + last_dot + 1, oct);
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
        else if (sw(ln, "TARGET=")) cp(cfg_target, ln + 7, 20);
    }
    rebuild_target_ip();
}

static void log_scan_vfs(int open_cnt) {
    int32_t fd = vfs_open("scan_log.txt", VFS_MODE_APPEND);
    if (fd < 0) return;
    char line[96];
    char* p = put_str(line, target_ip);
    p = put_str(p, " OPEN(");
    p = put_u(p, (uint32_t)open_cnt);
    p = put_str(p, "):");
    for (int i = 0; i < NUM_PORTS; ++i) {
        if (port_st[i] == 1) { *p++ = ' '; p = put_u(p, PORTS[i]); }
    }
    *p++ = '\n'; *p = 0;
    vfs_write(fd, line, (uint32_t)(p - line));
    vfs_close(fd);
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    preset_idx = 0; host_bump = 0; last_scan_ms = 0;
    for (int i = 0; i < NUM_PORTS; ++i) port_st[i] = 0;
    load_cfg();
    rebuild_target_ip();
    sys_log("lan_scanner.wasm v2 initialized");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    char ip[16]; for (int i = 0; i < 16; ++i) ip[i] = 0;
    int conn = net_wifi_status(ip);

    uint32_t inp = input_poll();
    if (inp & INPUT_KEY2_CLICK) {
        preset_idx = (preset_idx + 1) % NUM_TARGETS;
        host_bump = 0;
        rebuild_target_ip();
        for (int i = 0; i < NUM_PORTS; ++i) port_st[i] = 0;
        audio_tone(880, 16);
    }
    if (inp & INPUT_KEY1_LONG) {
        host_bump++;
        rebuild_target_ip();
        for (int i = 0; i < NUM_PORTS; ++i) port_st[i] = 0;
        audio_tone(1060, 16);
    } else if (inp & INPUT_KEY1_CLICK) {
        if (!conn) {
            set_msg("Connecting Wi-Fi STA...");
            gfx_rect(0, 102, STICKOS_FB_W, 16, COL_DARKBG);
            gfx_text(6, 105, msg, COL_YELLOW, COL_DARKBG);
            gfx_present();
            conn = net_wifi_connect(ssid, pass);
        }
        if (conn) {
            uint32_t t0 = sys_millis();
            int open_cnt = 0;
            for (int i = 0; i < NUM_PORTS; ++i) {
                char pb[32];
                put_str(put_str(pb, "Probing "), PNAMES[i]);
                set_msg(pb);
                gfx_rect(0, 102, STICKOS_FB_W, 16, COL_DARKBG);
                gfx_text(6, 105, msg, COL_YELLOW, COL_DARKBG);
                gfx_present();
                int ok = net_tcp_probe(target_ip, PORTS[i]);
                port_st[i] = ok ? 1 : 2;
                if (ok) open_cnt++;
            }
            last_scan_ms = sys_millis() - t0;
            log_scan_vfs(open_cnt);
            char res[38];
            char* rp = put_str(res, "Done: ");
            rp = put_u(rp, (uint32_t)open_cnt);
            rp = put_str(rp, "/9 OPEN (");
            rp = put_u(rp, last_scan_ms);
            put_str(rp, "ms) Logged");
            set_msg(res);
            audio_tone(open_cnt > 0 ? 1560 : 700, 40);
        } else {
            set_msg("Push Wi-Fi config.txt in Studio!");
            audio_tone(360, 45);
        }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "LAN PORT SCANNER", COL_CYAN, COL_SLATE);
    gfx_text(136, 4, conn ? ip : "OFFLINE", conn ? COL_GREEN : COL_ORANGE, COL_SLATE);

    gfx_text(6, 19, "HOST:", rgb565(150, 175, 200), COL_DARKBG);
    gfx_text(40, 19, target_ip, COL_YELLOW, COL_DARKBG);
    gfx_text(176, 19, "9 PORTS", COL_CYAN, COL_DARKBG);

    // 3x3 compact port grid
    for (int i = 0; i < NUM_PORTS; ++i) {
        int col = i % 3, row = i / 3;
        int x = 6 + col * 77;
        int y = 31 + row * 23;
        uint16_t bg = (port_st[i] == 1) ? rgb565(18, 96, 48) :
                      ((port_st[i] == 2) ? rgb565(56, 26, 32) : COL_SLATE);
        gfx_round_rect(x, y, 73, 20, 3, bg);
        gfx_text(x + 4, y + 3, PNAMES[i], COL_WHITE, bg);
        gfx_text(x + 4, y + 12, port_st[i] == 1 ? "OPEN" : (port_st[i] == 2 ? "CLSD" : "----"),
                 port_st[i] == 1 ? COL_GREEN : (port_st[i] == 2 ? COL_RED : COL_CYAN), bg);
    }

    gfx_text(6, 105, msg, COL_YELLOW, COL_DARKBG);
    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Scan Hld[A]+1IP [B]Host Hld[B]X", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
