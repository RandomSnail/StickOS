#![no_std]
mod stickos;
use core::panic::PanicInfo;
use stickos::*;

static mut COLOR_IDX: u8 = 0;

#[panic_handler]
fn panic(_info: &PanicInfo) -> ! {
    loop {}
}

#[no_mangle]
pub extern "C" fn app_init() {
    unsafe {
        let _ = gfx_fb_ptr();
        COLOR_IDX = 0;
        sys_log(b"StickOS Rust Template initialized!\0".as_ptr());
    }
}

#[no_mangle]
pub extern "C" fn app_tick() {
    unsafe {
        let inp = input_poll();
        if (inp & INPUT_KEY1_CLICK) != 0 {
            COLOR_IDX = (COLOR_IDX + 1) % 3;
            audio_tone(1480, 40);
        }
        let col = match COLOR_IDX {
            0 => COL_ORANGE,
            1 => COL_CYAN,
            _ => COL_GREEN,
        };
        gfx_rect(0, 0, FB_W, FB_H, COL_DARKBG);
        gfx_rect(0, 0, FB_W, 16, COL_SLATE);
        gfx_text(6, 4, b"STICKOS RUST TEMPLATE\0".as_ptr(), COL_ORANGE, COL_SLATE);
        gfx_round_rect(18, 28, 204, 68, 6, COL_SLATE);
        gfx_text_scaled(32, 42, b"RUST NO_STD\0".as_ptr(), col, COL_TRANSPARENT, 2);
        gfx_text(32, 70, b"Memory-Safe PSRAM Cartridge\0".as_ptr(), COL_WHITE, COL_SLATE);
        gfx_rect(0, 119, FB_W, 16, COL_SLATE);
        gfx_text(6, 123, b"[A]Color Accent      Hold[B]Exit\0".as_ptr(), COL_WHITE, COL_SLATE);
        gfx_present();
        let _ = sys_yield();
    }
}
