#include "../apps_demo/include/stickos_v1.h"

// Multi-File Markdown & Field Cheat-Sheet Reader (vfs_list + word wrap + tilt scroll)
#define MAX_LINES 110
#define LINE_LEN  38
#define MAX_FILES 8

static uint16_t* fb = 0;
static char      lines[MAX_LINES][LINE_LEN];
static int       line_cnt = 0;
static int       top_line = 0;
static char      file_names[MAX_FILES][24];
static int       file_is_vfs[MAX_FILES];
static int       file_cnt = 0;
static int       cur_file = 0;
static uint32_t  last_tilt_ms = 0;

static const char* BUILTIN_DOCS[3] = {
    "# STICKOS FIELD GUIDE\n"
    "## Controls\n"
    "- [A] Select / Primary Action\n"
    "- Hold[A] Secondary / Mode\n"
    "- [B] Next / Cycle Option\n"
    "- 2x[B] PSRAM Alt-Tab (S3)\n"
    "- Hold[B] or [C] Exit to Home\n"
    "- [A]+[B] 1.5s Force Kill-Chord\n"
    "## Custom Notes\n"
    "- Push any .md/.txt file into\n"
    "  /data/md_viewer/ from Studio!\n"
    "- Hold[A] here to switch docs.\n",

    "# ESP32 PINOUT CHEAT-SHEET\n"
    "## M5StickS3 Hat2 Bus\n"
    "- SPI3: MOSI=G4 SCK=G5 MISO=G6\n"
    "- CS0(SD)=G7 CS1(RF)=G1 CS2=G2\n"
    "- IRQ0=G3 IRQ1=G8 UART2=G43/44\n"
    "- Grove I2C: SDA=G9 SCL=G10\n"
    "## M5StickC Plus2\n"
    "- Grove: G32(TX/SDA) G33(RX/SCL)\n"
    "- True DAC1=G25 DAC2=G26\n"
    "- Hat ADC=G36 IR_TX=G19\n"
    "- Keep S3 EXT_5V OFF on links!\n",

    "# SUBNETS & QUICK REF\n"
    "## Common CIDR Masks\n"
    "- /24 = 255.255.255.0 (254)\n"
    "- /25 = 255.255.255.128 (126)\n"
    "- /26 = 255.255.255.192 (62)\n"
    "- /28 = 255.255.255.240 (14)\n"
    "- /30 = 255.255.255.252 (2)\n"
    "## Common Ports\n"
    "- 22 SSH | 53 DNS | 80 HTTP\n"
    "- 443 HTTPS | 1883 MQTT\n"
    "- 502 Modbus | 8123 HomeAsst\n"
};
static const char* BUILTIN_NAMES[3] = {"StickOS Guide", "Pinout Ref", "Subnets & Ports"};

static void cp(char* d, const char* s, int m) {
    int i = 0; while (s[i] && i < m - 1) { d[i] = s[i]; i++; } d[i] = 0;
}

static void fmt_u32(char* out, uint32_t v) {
    char t[12]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 10) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < n; ++i) out[i] = t[n - 1 - i];
    out[n] = 0;
}

static void parse_md(const char* src) {
    line_cnt = 0;
    const char* p = src;
    while (*p && line_cnt < MAX_LINES) {
        int k = 0;
        while (*p && *p != '\n' && *p != '\r' && k < LINE_LEN - 1) {
            lines[line_cnt][k++] = *p++;
        }
        lines[line_cnt][k] = 0;
        if (*p == '\r') p++;
        if (*p == '\n') p++;
        line_cnt++;
    }
    if (line_cnt == 0) { cp(lines[0], "(Empty document)", LINE_LEN); line_cnt = 1; }
    top_line = 0;
}

static void open_doc(int idx) {
    cur_file = idx % file_cnt;
    if (file_is_vfs[cur_file]) {
        static char buf[3072];
        int32_t fd = vfs_open(file_names[cur_file], VFS_MODE_READ);
        if (fd >= 0) {
            int32_t n = vfs_read(fd, buf, sizeof(buf) - 1);
            vfs_close(fd);
            if (n > 0) { buf[n] = 0; parse_md(buf); return; }
        }
    }
    int bi = file_is_vfs[cur_file] ? 0 : (cur_file - (file_cnt - 3));
    if (bi < 0 || bi > 2) bi = 0;
    parse_md(BUILTIN_DOCS[bi]);
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    file_cnt = 0; cur_file = 0; last_tilt_ms = 0;

    // Discover user-pushed files in /data/md_viewer/ first
    char listbuf[256];
    for (int i = 0; i < 256; ++i) listbuf[i] = 0;
    int32_t ln = vfs_list(listbuf, sizeof(listbuf) - 1);
    if (ln > 0) {
        int p = 0;
        while (p < ln && file_cnt < MAX_FILES - 3) {
            char nm[24]; int k = 0;
            while (p < ln && listbuf[p] != '\n' && listbuf[p] != '\r') {
                if (k < 23) nm[k++] = listbuf[p];
                p++;
            }
            nm[k] = 0;
            while (p < ln && (listbuf[p] == '\n' || listbuf[p] == '\r')) p++;
            if (k > 0) {
                cp(file_names[file_cnt], nm, 24);
                file_is_vfs[file_cnt] = 1;
                file_cnt++;
            }
        }
    }
    // Always append the 3 built-in pocket field guides
    for (int i = 0; i < 3 && file_cnt < MAX_FILES; ++i) {
        cp(file_names[file_cnt], BUILTIN_NAMES[i], 24);
        file_is_vfs[file_cnt] = 0;
        file_cnt++;
    }
    open_doc(0);
    sys_log("md_viewer.wasm initialized (multi-file VFS + 3 guides)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t now = sys_millis();
    uint32_t inp = input_poll();

    int max_top = (line_cnt > 7) ? (line_cnt - 7) : 0;

    if (inp & INPUT_KEY1_LONG) {
        open_doc((cur_file + 1) % file_cnt);
        audio_tone(1200, 30);
    } else if (inp & INPUT_KEY1_CLICK) {
        top_line = (top_line >= 3) ? (top_line - 3) : 0;
    }
    if (inp & INPUT_KEY2_CLICK) {
        top_line += 3;
        if (top_line > max_top) top_line = 0;
    }

    // Gentle IMU tilt scroll when tilted strongly forward/back
    float ax = 0, ay = 0, az = 1, gx = 0, gy = 0, gz = 0;
    input_imu_read(&ax, &ay, &az, &gx, &gy, &gz);
    if (now - last_tilt_ms >= 220u) {
        if (ax > 0.55f && top_line < max_top) { top_line++; last_tilt_ms = now; }
        else if (ax < -0.55f && top_line > 0) { top_line--; last_tilt_ms = now; }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, file_names[cur_file], COL_CYAN, COL_SLATE);

    char pg[16]; fmt_u32(pg, (uint32_t)(top_line + 1));
    int pl = 0; while (pg[pl]) pl++; pg[pl++] = '/';
    fmt_u32(pg + pl, (uint32_t)line_cnt);
    gfx_text(182, 4, pg, COL_YELLOW, COL_SLATE);

    for (int r = 0; r < 7 && (top_line + r) < line_cnt; ++r) {
        const char* ln = lines[top_line + r];
        uint16_t col = COL_WHITE;
        if (ln[0] == '#' && ln[1] == '#') col = COL_CYAN;
        else if (ln[0] == '#')            col = COL_YELLOW;
        else if (ln[0] == '-')            col = COL_GREEN;
        gfx_text(5, 20 + r * 14, ln, col, COL_DARKBG);
    }

    // Right scrollbar
    if (max_top > 0) {
        gfx_rect(235, 20, 3, 94, rgb565(25, 36, 52));
        int th = (7 * 94) / line_cnt;
        if (th < 10) th = 10;
        int ty = 20 + (top_line * (94 - th)) / max_top;
        gfx_round_rect(234, ty, 5, th, 2, COL_CYAN);
    }

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Up [B]Down Hold[A]Doc Hold[B]X", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
