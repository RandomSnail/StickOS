#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static uint8_t   slave_id = 1;
static uint16_t  regs[4] = {0, 0, 0, 0};
static int       got_resp = 0;
static uint32_t  tx_cnt = 0;
static char      msg[38] = "[A]Poll Regs 0-3  [B]Slave ID";

static uint16_t modbus_crc16(const uint8_t* buf, int len) {
    uint16_t crc = 0xFFFFu;
    for (int i = 0; i < len; ++i) {
        crc ^= buf[i];
        for (int b = 0; b < 8; ++b) {
            if (crc & 1u) crc = (uint16_t)((crc >> 1) ^ 0xA001u);
            else          crc >>= 1;
        }
    }
    return crc;
}

static void put_hex4(char* out, uint16_t v) {
    const char* H = "0123456789ABCDEF";
    out[0] = H[(v >> 12) & 0xF]; out[1] = H[(v >> 8) & 0xF];
    out[2] = H[(v >> 4) & 0xF];  out[3] = H[v & 0xF];
    out[4] = 0;
}

static void set_msg(const char* s) {
    int i = 0; while (s[i] && i < 37) { msg[i] = s[i]; i++; } msg[i] = 0;
}

static void poll_modbus(void) {
    // Function 0x03: Read 4 Holding Registers starting at 0x0000
    uint8_t req[8] = {slave_id, 0x03, 0x00, 0x00, 0x00, 0x04, 0, 0};
    uint16_t crc = modbus_crc16(req, 6);
    req[6] = (uint8_t)(crc & 0xFF);
    req[7] = (uint8_t)(crc >> 8);
    hw_uart_write(req, 8);
    tx_cnt++;
    set_msg("Sent Modbus FC03 (CRC16 OK)");
    audio_tone(1200, 25);
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    slave_id = 1; got_resp = 0; tx_cnt = 0;
    hw_uart_open(9600);
    sys_log("modbus_rs485.wasm initialized (9600 8N1 G43/G44)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY2_CLICK) slave_id = (uint8_t)((slave_id % 8u) + 1u);
    if (inp & INPUT_KEY1_CLICK) poll_modbus();

    uint8_t rx[32];
    int32_t n = hw_uart_read(rx, sizeof(rx));
    if (n >= 11 && rx[0] == slave_id && rx[1] == 0x03 && rx[2] == 8) {
        uint16_t calc = modbus_crc16(rx, 11);
        uint16_t got  = (uint16_t)(rx[11] | (rx[12] << 8));
        if (n >= 13 && calc == got) {
            for (int i = 0; i < 4; ++i) regs[i] = (uint16_t)((rx[3 + i * 2] << 8) | rx[4 + i * 2]);
            got_resp = 1;
            set_msg("Valid Modbus RTU Reply!");
            audio_tone(1600, 35);
        }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "RS-485 MODBUS RTU", COL_CYAN, COL_SLATE);
    char sl[10] = "ID:01 96";
    sl[4] = (char)('0' + slave_id);
    gfx_text(176, 4, sl, COL_YELLOW, COL_SLATE);

    for (int i = 0; i < 4; ++i) {
        int col = i % 2, row = i / 2;
        int x = 6 + col * 116, y = 22 + row * 38;
        gfx_round_rect(x, y, 112, 34, 5, COL_SLATE);
        char lbl[12] = "REG 40001";
        lbl[8] = (char)('1' + i);
        gfx_text(x + 8, y + 5, lbl, rgb565(150, 175, 200), COL_SLATE);
        char hv[8] = "0x"; put_hex4(hv + 2, regs[i]);
        gfx_text_scaled(x + 8, y + 16, hv, got_resp ? COL_GREEN : COL_CYAN, COL_TRANSPARENT, 2);
    }

    gfx_text(6, 104, msg, COL_YELLOW, COL_DARKBG);
    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Poll FC03 [B]SlaveID Hold[B]X", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
