#include "../apps_demo/include/stickos_v1.h"

#define MAX_LINES 48
#define LINE_LEN  38

static uint16_t* fb = 0;
static char      lines[MAX_LINES][LINE_LEN];
static int       line_cnt = 0;
static int       top_line = 0;

static const char* DEFAULT_MD =
    "# STICKOS FIELD GUIDE\n"
    "## Controls\n"
    "- [A] Select / Primary\n"
    "- [B] Next / Cycle\n"
    "- 2x[B] PSRAM Alt-Tab\n"
    "- Hold[B] Exit to Home\n"
    "- [A]+[B] 1.5s Kill-Chord\n"
    "## Hat2 Standard Bus\n"
    "- SPI3: G4/G5/G6\n"
    "- CS0(SD)=G7 CS1(RF)=G1\n"
    "- CS2=G2 IRQ0=G3 IRQ1=G8\n"
    "- UART2: TX=G43 RX=G44\n"
    "- Grove I2C: SDA=G9 SCL=10\n"
    "## Custom Notes\n"
    "- Push md_viewer/notes.md\n"
    "  from StickOS Studio!\n";

static void parse_md(const char* src) {
    line_cnt = 0;
    const char* p = src;
    while (*p && line_cnt < MAX_LINES) {
        int k = 0;
        while (*p && *p != '\n' && *p != '\r' && k < LINE_LEN - 1) {
            lines[line_cnt][k++] = *p++;
        }
        lines[line_cnt][k] = 0;
        while (*p == '\r' || *p == '\n') p++;
        line_cnt++;
    }
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    top_line = 0;
    char buf[1024];
    int32_t fd = vfs_open("notes.md", VFS_MODE_READ);
    if (fd >= 0) {
        int32_t n = vfs_read(fd, buf, sizeof(buf) - 1);
        vfs_close(fd);
        if (n > 0) { buf[n] = 0; parse_md(buf); return; }
    }
    parse_md(DEFAULT_MD);
    sys_log("md_viewer.wasm initialized");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY2_CLICK) {
        top_line += 2;
        if (top_line >= line_cnt) top_line = 0;
    }
    if (inp & INPUT_KEY1_CLICK) {
        top_line = (top_line >= 2) ? (top_line - 2) : 0;
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "MARKDOWN READER", COL_CYAN, COL_SLATE);
    gfx_text(170, 4, "notes.md", COL_YELLOW, COL_SLATE);

    for (int r = 0; r < 7 && (top_line + r) < line_cnt; ++r) {
        const char* ln = lines[top_line + r];
        uint16_t col = COL_WHITE;
        if (ln[0] == '#' && ln[1] == '#') col = COL_CYAN;
        else if (ln[0] == '#')            col = COL_YELLOW;
        else if (ln[0] == '-')            col = COL_GREEN;
        gfx_text(6, 21 + r * 14, ln, col, COL_DARKBG);
    }

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Up  [B]Scroll Down  Hold[B]Exit", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
