const s = @import("stickos.zig");

var pulse_color_idx: u8 = 0;
var frame_cnt: u32 = 0;

export fn app_init() void {
    _ = s.gfx_fb_ptr();
    pulse_color_idx = 0;
    frame_cnt = 0;
    s.sys_log("StickOS Zig Template initialized!");
}

export fn app_tick() void {
    frame_cnt +%= 1;
    const inp = s.input_poll();
    if ((inp & s.INPUT_KEY1_CLICK) != 0) {
        pulse_color_idx = (pulse_color_idx + 1) % 3;
        s.audio_tone(1320, 40);
    }

    const accent: u32 = switch (pulse_color_idx) {
        0 => s.COL_ORANGE,
        1 => s.COL_CYAN,
        else => s.COL_GREEN,
    };

    s.gfx_rect(0, 0, s.FB_W, s.FB_H, s.COL_DARKBG);
    s.gfx_rect(0, 0, s.FB_W, 16, s.COL_SLATE);
    s.gfx_text(6, 4, "STICKOS ZIG TEMPLATE", s.COL_ORANGE, s.COL_SLATE);

    s.gfx_round_rect(18, 28, 204, 68, 6, s.COL_SLATE);
    s.gfx_text_scaled(36, 42, "ZIG WASM32", accent, s.COL_TRANSPARENT, 2);
    s.gfx_text(36, 70, "Zero-Flash Native Speed!", s.COL_WHITE, s.COL_SLATE);

    const bar_w: i32 = @intCast((frame_cnt * 3) % 190);
    s.gfx_round_rect(25, 102, 190, 8, 3, s.COL_SLATE);
    if (bar_w > 4) s.gfx_round_rect(25, 102, bar_w, 8, 3, accent);

    s.gfx_rect(0, 119, s.FB_W, 16, s.COL_SLATE);
    s.gfx_text(6, 123, "[A]Accent Color      Hold[B]Exit", s.COL_WHITE, s.COL_SLATE);
    s.gfx_present();
    _ = s.sys_yield();
}
