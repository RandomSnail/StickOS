#include "../apps_demo/include/stickos_v1.h"

// Pro Pocket UART Debugger: 6 Bauds + 5 TX Macros + Freeze + HEX/ASC + VFS Capture Log
#define TERM_ROWS 6
#define TERM_COLS 37

static uint16_t* fb = 0;
static const uint32_t BAUDS[6] = {115200, 9600, 57600, 38400, 19200, 921600};
static const char*    BLBL[6]  = {"115200", "9600  ", "57600 ", "38400 ", "19200 ", "921600"};
static const char*    TX_MACROS[5] = {"AT\r\n", "AT+GMR\r\n", "help\r\n", "\r\n", "status\r\n"};
static const char*    TX_LBL[5]    = {"AT", "AT+GMR", "help", "CR/LF", "status"};

static int       baud_idx = 0, tx_idx = 0;
static int       hex_mode = 0, paused = 0, log_on = 0;
static char      lines[TERM_ROWS][TERM_COLS + 1];
static int       cur_col = 0;
static uint32_t  rx_total = 0;

static void fmt_u32(char* out, uint32_t v) {
    char t[12]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 10) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < n; ++i) out[i] = t[n - 1 - i];
    out[n] = 0;
}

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

static void put_str(const char* s) {
    for (int i = 0; s[i]; ++i) put_ch(s[i]);
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    baud_idx = 0; tx_idx = 0; hex_mode = 0; paused = 0; log_on = 0;
    cur_col = 0; rx_total = 0;
    for (int r = 0; r < TERM_ROWS; ++r) lines[r][0] = 0;
    hw_uart_open(BAUDS[baud_idx]);
    put_str("UART2 G43(TX)/G44(RX) 115200 Ready");
    scroll_up();
    sys_log("uart_term.wasm initialized (6 bauds + 5 TX macros + VFS log)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY1_LONG) {
        // Send selected TX macro & cycle to next
        const char* m = TX_MACROS[tx_idx];
        uint32_t len = 0; while (m[len]) len++;
        hw_uart_write((const uint8_t*)m, len);
        put_str("> "); put_str(TX_LBL[tx_idx]); scroll_up();
        tx_idx = (tx_idx + 1) % 5;
        audio_tone(1320, 25);
    } else if (inp & INPUT_KEY1_CLICK) {
        baud_idx = (baud_idx + 1) % 6;
        hw_uart_open(BAUDS[baud_idx]);
        audio_tone(1000, 20);
    }
    if (inp & INPUT_KEY2_CLICK) {
        if (!hex_mode && !paused) hex_mode = 1;
        else if (hex_mode && !paused) { hex_mode = 0; paused = 1; }
        else if (paused) { paused = 0; log_on = !log_on; }
    }

    uint8_t buf[64];
    int32_t n = hw_uart_read(buf, sizeof(buf));
    if (n > 0) {
        rx_total += (uint32_t)n;
        if (log_on) {
            int32_t fd = vfs_open("uart.log", VFS_MODE_APPEND);
            if (fd >= 0) { vfs_write(fd, buf, (uint32_t)n); vfs_close(fd); }
        }
        if (!paused) {
            const char* H = "0123456789ABCDEF";
            for (int32_t i = 0; i < n; ++i) {
                if (hex_mode) {
                    put_ch(H[(buf[i] >> 4) & 0xF]);
                    put_ch(H[buf[i] & 0xF]);
                    put_ch(' ');
                } else {
                    put_ch((char)buf[i]);
                }
            }
        }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_BLACK);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "UART", COL_CYAN, COL_SLATE);
    gfx_text(34, 4, BLBL[baud_idx], COL_YELLOW, COL_SLATE);
    gfx_text(80, 4, paused ? "HOLD" : (hex_mode ? "HEX " : "ASC "), paused ? COL_ORANGE : COL_GREEN, COL_SLATE);
    gfx_text(114, 4, log_on ? "LOG" : "   ", COL_RED, COL_SLATE);
    char rb[16] = "RX:"; fmt_u32(rb + 3, rx_total);
    gfx_text(154, 4, rb, COL_WHITE, COL_SLATE);

    for (int r = 0; r < TERM_ROWS; ++r) {
        if (lines[r][0]) gfx_text(5, 20 + r * 14, lines[r], lines[r][0] == '>' ? COL_YELLOW : COL_GREEN, COL_BLACK);
    }

    gfx_text(5, 106, "Next Hold[A] TX:", rgb565(150, 175, 200), COL_BLACK);
    gfx_text(106, 106, TX_LBL[tx_idx], COL_CYAN, COL_BLACK);

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Baud Hold[A]TX [B]Hex/Hold/Log", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
