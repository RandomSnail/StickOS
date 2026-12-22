#include "../apps_demo/include/stickos_v1.h"

#define TERM_ROWS 6
#define TERM_COLS 36

static uint16_t* fb = 0;
static const uint32_t BAUDS[3] = {115200, 9600, 57600};
static const char*    BLBL[3]  = {"115200", "9600  ", "57600 "};

static int       baud_idx = 0;
static int       hex_mode = 0;
static char      lines[TERM_ROWS][TERM_COLS + 1];
static int       cur_col = 0;
static uint32_t  rx_total = 0;

static void scroll_up(void) {
    for (int r = 0; r < TERM_ROWS - 1; ++r)
        for (int c = 0; c <= TERM_COLS; ++c) lines[r][c] = lines[r + 1][c];
    for (int c = 0; c <= TERM_COLS; ++c) lines[TERM_ROWS - 1][c] = 0;
    cur_col = 0;
}

static void put_ch(char ch) {
    if (ch == '\r') return;
    if (ch == '\n' || cur_col >= TERM_COLS) {
        scroll_up();
        if (ch == '\n') return;
    }
    lines[TERM_ROWS - 1][cur_col++] = (ch >= 0x20 && ch <= 0x7E) ? ch : '.';
    lines[TERM_ROWS - 1][cur_col] = 0;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    baud_idx = 0; hex_mode = 0; cur_col = 0; rx_total = 0;
    for (int r = 0; r < TERM_ROWS; ++r) lines[r][0] = 0;
    hw_uart_open(BAUDS[baud_idx]);
    const char* banner = "UART2 G43(TX)/G44(RX) Listening...";
    for (int i = 0; banner[i]; ++i) put_ch(banner[i]);
    scroll_up();
    sys_log("uart_term.wasm initialized");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY1_LONG) {
        const uint8_t ping[6] = {'A', 'T', '\r', '\n', 0, 0};
        hw_uart_write(ping, 4);
        put_ch('>'); put_ch('A'); put_ch('T'); scroll_up();
        audio_tone(1200, 25);
    } else if (inp & INPUT_KEY1_CLICK) {
        baud_idx = (baud_idx + 1) % 3;
        hw_uart_open(BAUDS[baud_idx]);
        audio_tone(1000, 20);
    }
    if (inp & INPUT_KEY2_CLICK) {
        hex_mode = !hex_mode;
    }

    uint8_t buf[64];
    int32_t n = hw_uart_read(buf, sizeof(buf));
    const char* H = "0123456789ABCDEF";
    for (int32_t i = 0; i < n; ++i) {
        rx_total++;
        if (hex_mode) {
            put_ch(H[(buf[i] >> 4) & 0xF]);
            put_ch(H[buf[i] & 0xF]);
            put_ch(' ');
        } else {
            put_ch((char)buf[i]);
        }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_BLACK);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "UART TERM G43/44", COL_CYAN, COL_SLATE);
    gfx_text(122, 4, BLBL[baud_idx], COL_YELLOW, COL_SLATE);
    gfx_text(196, 4, hex_mode ? "HEX" : "ASC", COL_GREEN, COL_SLATE);

    for (int r = 0; r < TERM_ROWS; ++r) {
        if (lines[r][0]) gfx_text(6, 22 + r * 15, lines[r], COL_GREEN, COL_BLACK);
    }

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Baud Hold[A]TX AT [B]Hex/Asc", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
