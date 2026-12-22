// StickOS stickos_v1 Host ABI bindings for Zig (wasm32-freestanding)
pub const FB_W: i32 = 240;
pub const FB_H: i32 = 135;

pub const INPUT_KEY1_DOWN: u32  = 1 << 0;
pub const INPUT_KEY2_DOWN: u32  = 1 << 1;
pub const INPUT_KEY1_CLICK: u32 = 1 << 2;
pub const INPUT_KEY2_CLICK: u32 = 1 << 3;
pub const INPUT_KEY1_LONG: u32  = 1 << 4;
pub const INPUT_KEY2_LONG: u32  = 1 << 5;

pub const COL_BLACK: u32       = 0x0000;
pub const COL_WHITE: u32       = 0xFFFF;
pub const COL_RED: u32         = 0xF800;
pub const COL_GREEN: u32       = 0x07E0;
pub const COL_CYAN: u32        = 0x07FF;
pub const COL_YELLOW: u32      = 0xFFE0;
pub const COL_ORANGE: u32      = 0xFD20;
pub const COL_SLATE: u32       = 0x18E3;
pub const COL_DARKBG: u32      = 0x0841;
pub const COL_TRANSPARENT: u32 = 0x10000;

pub extern "stickos_v1" fn gfx_fb_ptr() u32;
pub extern "stickos_v1" fn gfx_present() void;
pub extern "stickos_v1" fn gfx_rect(x: i32, y: i32, w: i32, h: i32, color565: u32) void;
pub extern "stickos_v1" fn gfx_text(x: i32, y: i32, str: [*:0]const u8, fg: u32, bg: u32) void;
pub extern "stickos_v1" fn gfx_text_scaled(x: i32, y: i32, str: [*:0]const u8, fg: u32, bg: u32, scale: i32) void;
pub extern "stickos_v1" fn gfx_round_rect(x: i32, y: i32, w: i32, h: i32, r: i32, color565: u32) void;
pub extern "stickos_v1" fn gfx_line(x0: i32, y0: i32, x1: i32, y1: i32, color565: u32) void;

pub extern "stickos_v1" fn input_poll() u32;
pub extern "stickos_v1" fn input_imu_read(ax: *f32, ay: *f32, az: *f32, gx: *f32, gy: *f32, gz: *f32) void;

pub extern "stickos_v1" fn sys_millis() u32;
pub extern "stickos_v1" fn sys_battery_pct() i32;
pub extern "stickos_v1" fn sys_yield() u32;
pub extern "stickos_v1" fn sys_log(msg: [*:0]const u8) void;

pub extern "stickos_v1" fn audio_tone(freq_hz: u32, dur_ms: u32) void;

pub fn rgb565(r: u8, g: u8, b: u8) u32 {
    return (@as(u32, r & 0xF8) << 8) | (@as(u32, g & 0xFC) << 3) | (@as(u32, b) >> 3);
}
