#include "stickos_v1.h"

#define NUM_SLOTS  5
#define TOTAL_CELL 6 // S1..S5 + S6=MACRO(S1->S2)
#define MAX_RAW_US 160

typedef struct {
    uint8_t  valid;
    uint8_t  proto;
    uint16_t addr;
    uint16_t cmd;
    uint16_t raw_cnt;
} ir_slot_t;

static uint16_t* fb = 0;
static ir_slot_t slots[NUM_SLOTS];
static uint16_t  raw_buf[MAX_RAW_US];
static int       cur_cell = 0; // 0..4 = slots, 5 = MACRO S1->S2
static int       rx_armed = 0;
static uint32_t  last_flick_ms = 0;
static char      status_msg[38] = "[A]Capture Hold[A]TX [B]Slot";

static void put_hex2(char* dst, uint32_t v) {
    const char* H = "0123456789ABCDEF";
    dst[0] = H[(v >> 4) & 0xF];
    dst[1] = H[v & 0xF];
}

static void put_hex4(char* dst, uint32_t v) {
    put_hex2(dst, v >> 8);
    put_hex2(dst + 2, v & 0xFF);
}

static void set_status(const char* s) {
    int i = 0;
    while (s[i] && i < 37) { status_msg[i] = s[i]; i++; }
    status_msg[i] = 0;
}

static void raw_fname(char* out, int slot_idx) {
    out[0] = 'r'; out[1] = 'a'; out[2] = 'w'; out[3] = '_';
    out[4] = (char)('0' + slot_idx);
    out[5] = '.'; out[6] = 'b'; out[7] = 'i'; out[8] = 'n'; out[9] = 0;
}

static void save_slots(void) {
    int32_t fd = vfs_open("slots_v2.bin", VFS_MODE_WRITE);
    if (fd >= 0) {
        vfs_write(fd, slots, sizeof(slots));
        vfs_close(fd);
    }
}

static void load_slots(void) {
    int32_t fd = vfs_open("slots_v2.bin", VFS_MODE_READ);
    if (fd >= 0) {
        vfs_read(fd, slots, sizeof(slots));
        vfs_close(fd);
    }
}

static void save_raw_slot(int idx, const uint16_t* data, uint16_t cnt) {
    char fn[16]; raw_fname(fn, idx);
    int32_t fd = vfs_open(fn, VFS_MODE_WRITE);
    if (fd >= 0) {
        vfs_write(fd, data, (uint32_t)cnt * 2u);
        vfs_close(fd);
    }
}

static int tx_slot(int idx) {
    if (idx < 0 || idx >= NUM_SLOTS || !slots[idx].valid) return 0;
    if (slots[idx].proto == IR_PROTO_NEC) {
        return ir_tx_nec(slots[idx].addr, slots[idx].cmd);
    }
    if (slots[idx].raw_cnt >= 2) {
        char fn[16]; raw_fname(fn, idx);
        int32_t fd = vfs_open(fn, VFS_MODE_READ);
        if (fd >= 0) {
            uint32_t want = (uint32_t)slots[idx].raw_cnt * 2u;
            if (want > sizeof(raw_buf)) want = sizeof(raw_buf);
            int32_t got = vfs_read(fd, raw_buf, want);
            vfs_close(fd);
            if (got >= 4) {
                return ir_tx_raw(raw_buf, (uint32_t)(got / 2));
            }
        }
    }
    return 0;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    for (int i = 0; i < NUM_SLOTS; ++i) {
        slots[i].valid = 0; slots[i].proto = 0;
        slots[i].addr  = 0; slots[i].cmd   = 0; slots[i].raw_cnt = 0;
    }
    load_slots();
    cur_cell = 0;
    rx_armed = 0;
    sys_log("ir_cloner.wasm v2 initialized (NEC + RAW Replay + Macro)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();

    uint32_t inp = input_poll();
    uint32_t now = sys_millis();

    if (inp & INPUT_KEY2_CLICK) {
        cur_cell = (cur_cell + 1) % TOTAL_CELL;
    }

    if (inp & INPUT_KEY1_CLICK) {
        if (cur_cell == 5) {
            // Run 2-step Macro: S1 -> 350ms -> S2
            if (rx_armed) { ir_rx_stop(); rx_armed = 0; }
            int ok1 = tx_slot(0);
            uint32_t t0 = sys_millis();
            while (sys_millis() - t0 < 350) { if (sys_yield()) return; }
            int ok2 = tx_slot(1);
            set_status((ok1 || ok2) ? "Macro S1->S2 Transmitted!" : "Save S1 & S2 first!");
        } else if (rx_armed) {
            ir_rx_stop();
            rx_armed = 0;
            set_status("RX Stopped (Speaker Restored)");
        } else {
            if (ir_rx_start()) {
                rx_armed = 1;
                set_status("Listening (AW8737 Auto-Muted)...");
            } else {
                set_status("IR RX Acquire Failed!");
            }
        }
    }

    // Hold [A] OR crisp wrist-flick transmits active slot (NEC or RAW!)
    float ax = 0, ay = 0, az = 1, gx = 0, gy = 0, gz = 0;
    input_imu_read(&ax, &ay, &az, &gx, &gy, &gz);
    float agz = gz < 0 ? -gz : gz;
    int flick = (!rx_armed && agz > 220.0f && (now - last_flick_ms) > 950);

    if ((inp & INPUT_KEY1_LONG) || flick) {
        last_flick_ms = now;
        if (rx_armed) { ir_rx_stop(); rx_armed = 0; }
        if (cur_cell == 5) {
            tx_slot(0);
            uint32_t t0 = sys_millis();
            while (sys_millis() - t0 < 350) { if (sys_yield()) return; }
            tx_slot(1);
            set_status(flick ? "Flick Macro S1->S2 Sent!" : "Macro S1->S2 Sent!");
        } else if (slots[cur_cell].valid) {
            int ok = tx_slot(cur_cell);
            if (ok) {
                set_status(slots[cur_cell].proto == IR_PROTO_NEC
                           ? (flick ? "Flick NEC Sent!" : "TX NEC Sent!")
                           : (flick ? "Flick RAW Replay Sent!" : "TX RAW Replay Sent!"));
            } else {
                set_status("IR TX Failed!");
            }
        } else if (inp & INPUT_KEY1_LONG) {
            ir_tx_nec(0x00, 0x45);
            set_status("TX Test NEC 00/45 Sent");
        }
    }

    if (rx_armed && cur_cell < NUM_SLOTS) {
        uint32_t proto = 0, addr = 0, cmd = 0, syms = 0, dur = 0;
        if (ir_rx_poll(&proto, &addr, &cmd, &syms, &dur)) {
            if (proto != IR_PROTO_NEC_REPEAT) {
                slots[cur_cell].valid = 1;
                slots[cur_cell].proto = (uint8_t)proto;
                slots[cur_cell].addr  = (uint16_t)addr;
                slots[cur_cell].cmd   = (uint16_t)cmd;
                int32_t rcnt = ir_rx_copy_raw(raw_buf, MAX_RAW_US);
                slots[cur_cell].raw_cnt = (uint16_t)(rcnt > 0 ? rcnt : 0);
                if (rcnt >= 2) save_raw_slot(cur_cell, raw_buf, (uint16_t)rcnt);
                save_slots();
                set_status(proto == IR_PROTO_NEC ? "Cloned NEC + RAW!" : "Cloned RAW Waveform!");
            }
        }
    }

    // --- Render Polished UI ---
    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "IR CLONE & MACRO", COL_CYAN, COL_SLATE);
    uint16_t pill = rx_armed ? COL_GREEN : rgb565(50, 65, 85);
    gfx_round_rect(164, 2, 72, 12, 3, pill);
    gfx_text(170, 4, rx_armed ? "RX:ARMED" : "RX:IDLE ", rx_armed ? COL_BLACK : COL_YELLOW, pill);

    // 2x3 rounded slot cards (S1..S5 + MACRO)
    for (int i = 0; i < TOTAL_CELL; ++i) {
        int col_i = i % 3;
        int row_i = i / 3;
        int x = 6 + col_i * 77;
        int y = 21 + row_i * 30;
        int sel = (i == cur_cell);
        uint16_t bg = sel ? rgb565(20, 82, 145) : COL_SLATE;
        gfx_round_rect(x, y, 73, 26, 4, bg);

        if (i < NUM_SLOTS) {
            char lbl[12] = "S1:----";
            lbl[1] = (char)('1' + i);
            if (slots[i].valid) {
                if (slots[i].proto == IR_PROTO_NEC) {
                    lbl[3] = '0'; lbl[4] = 'x';
                    put_hex2(lbl + 5, slots[i].cmd);
                    lbl[7] = 0;
                } else {
                    lbl[3] = 'R'; lbl[4] = 'A'; lbl[5] = 'W'; lbl[6] = 0;
                }
            }
            gfx_text(x + 5, y + 4, lbl, slots[i].valid ? COL_GREEN : rgb565(135, 150, 170), bg);
            gfx_text(x + 5, y + 14, sel ? "ACTIVE" : (slots[i].valid ? "SAVED" : "EMPTY"),
                     sel ? COL_YELLOW : rgb565(120, 140, 160), bg);
        } else {
            gfx_text(x + 5, y + 4, "MACRO", COL_MAGENTA, bg);
            gfx_text(x + 5, y + 14, "S1->S2", sel ? COL_WHITE : rgb565(170, 185, 205), bg);
        }
    }

    // Selected slot detail bar
    char det[38] = "Select slot to clone or replay";
    if (cur_cell == 5) {
        const char* m = "MACRO: Sends S1, waits 350ms, S2";
        int i = 0; while (m[i]) { det[i] = m[i]; i++; } det[i] = 0;
    } else if (slots[cur_cell].valid) {
        if (slots[cur_cell].proto == IR_PROTO_NEC) {
            char d[32] = "NEC ADDR:0x0000 CMD:0x00";
            put_hex4(d + 11, slots[cur_cell].addr);
            put_hex2(d + 22, slots[cur_cell].cmd);
            int i = 0; while (d[i]) { det[i] = d[i]; i++; } det[i] = 0;
        } else {
            const char* p = "RAW 38kHz Replay Ready (Flick/HoldA)";
            int i = 0; while (p[i] && i < 37) { det[i] = p[i]; i++; } det[i] = 0;
        }
    }
    gfx_text(6, 86, det, COL_CYAN, COL_DARKBG);
    gfx_text(6, 102, status_msg, COL_YELLOW, COL_DARKBG);

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Cap Hold[A]/Flick:TX [B]Slot", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
