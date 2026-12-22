#pragma once

#include <cstdint>

namespace stickos {

enum class usb_mode_t : uint8_t {
    STUDIO = 0, // Composite CDC (logs/CLI) + WebUSB Vendor Bulk (PID 0x4001)
    MSC    = 1, // USB Mass Storage MicroSD Reader (PID 0x4002, requires /sd)
    HID    = 2  // USB-OTG Boot Keyboard Gadget (PID 0x4003, BadUSB / Automation)
};

using usb_launch_cb_t     = bool (*)(const char* app_id);
using usb_screenshot_cb_t = bool (*)(uint16_t* dst_rgb565);

bool        ar_usb_init(usb_launch_cb_t on_launch, usb_screenshot_cb_t on_screenshot);
bool        ar_usb_set_mode(usb_mode_t mode);
usb_mode_t  ar_usb_get_mode();
const char* ar_usb_mode_name(usb_mode_t m);
bool        ar_usb_is_mounted();

// USB-HID keyboard helpers (active when in USB_MODE_HID)
bool        ar_usb_hid_key(uint8_t keycode, uint8_t modifier);
bool        ar_usb_hid_type(const char* ascii_str);

} // namespace stickos
