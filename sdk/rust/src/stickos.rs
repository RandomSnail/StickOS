#![allow(dead_code)]

pub const FB_W: i32 = 240;
pub const FB_H: i32 = 135;

pub const INPUT_KEY1_CLICK: u32 = 1 << 2;
pub const INPUT_KEY2_CLICK: u32 = 1 << 3;
pub const INPUT_KEY1_LONG: u32  = 1 << 4;

pub const COL_BLACK: u32       = 0x0000;
pub const COL_WHITE: u32       = 0xFFFF;
pub const COL_GREEN: u32       = 0x07E0;
pub const COL_CYAN: u32        = 0x07FF;
pub const COL_YELLOW: u32      = 0xFFE0;
pub const COL_ORANGE: u32      = 0xFD20;
pub const COL_SLATE: u32       = 0x18E3;
pub const COL_DARKBG: u32      = 0x0841;
pub const COL_TRANSPARENT: u32 = 0x10000;

#[link(wasm_import_module = "stickos_v1")]
extern "C" {
    pub fn gfx_fb_ptr() -> u32;
    pub fn gfx_present();
    pub fn gfx_rect(x: i32, y: i32, w: i32, h: i32, color565: u32);
    pub fn gfx_text(x: i32, y: i32, s: *const u8, fg: u32, bg: u32);
    pub fn gfx_text_scaled(x: i32, y: i32, s: *const u8, fg: u32, bg: u32, scale: i32);
    pub fn gfx_round_rect(x: i32, y: i32, w: i32, h: i32, r: i32, color565: u32);
    pub fn gfx_line(x0: i32, y0: i32, x1: i32, y1: i32, color565: u32);
    pub fn input_poll() -> u32;
    pub fn input_imu_read(ax: *mut f32, ay: *mut f32, az: *mut f32, gx: *mut f32, gy: *mut f32, gz: *mut f32);
    pub fn sys_millis() -> u32;
    pub fn sys_battery_pct() -> i32;
    pub fn sys_yield() -> u32;
    pub fn sys_log(msg: *const u8);
    pub fn audio_tone(freq_hz: u32, dur_ms: u32);
}
