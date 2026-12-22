#!/usr/bin/env python3
"""
StickOS SDK CLI (stickos_cli.py) — Zero-Dependency Cartridge Scaffolder & ABI Validator
Usage:
  python sdk/cli/stickos_cli.py new <c|zig|rust> <app_id> [dest_dir]
  python sdk/cli/stickos_cli.py validate <file.wasm> [...]
  python sdk/cli/stickos_cli.py serve [port]
"""

import http.server
import json
import os
import shutil
import socketserver
import sys
from pathlib import Path

ROOT_DIR = Path(__file__).resolve().parents[2]
SDK_DIR  = ROOT_DIR / "sdk"
STUDIO_DIR = ROOT_DIR / "studio"

KNOWN_ABI_IMPORTS = {
    "gfx_fb_ptr", "gfx_present", "gfx_rect", "gfx_text", "gfx_text_scaled",
    "gfx_round_rect", "gfx_line",
    "input_poll", "input_imu_read",
    "sys_millis", "sys_battery_pct", "sys_yield", "sys_log",
    "vfs_open", "vfs_read", "vfs_write", "vfs_close", "vfs_list", "vfs_has_sd",
    "ir_rx_start", "ir_rx_stop", "ir_rx_poll", "ir_rx_copy_raw", "ir_tx_nec", "ir_tx_raw",
    "audio_mic_start", "audio_mic_stop", "audio_fft_read", "audio_pitch_read",
    "audio_cadence_poll", "audio_tone",
    "logic_live_mask", "logic_capture",
    "usb_set_mode", "usb_is_mounted", "usb_hid_key", "usb_hid_type",
    "cu_start", "cu_stop", "cu_get_status", "cu_refresh", "cu_set_slot", "cu_set_mode", "cu_scan_tag",
    "sl_start", "sl_stop", "sl_poll_peers", "sl_send", "sl_toggle_swap",
    "bus_scan_all", "bus_i2c_get", "bus_i2c_read", "bus_i2c_xfer", "bus_spi_xfer", "bus_rail_ext5v",
    "exp_cc1101_probe", "exp_cc1101_sweep", "exp_cc1101_capture",
    "exp_pn532_probe", "exp_pn532_poll",
    "exp_lora_gps_start", "exp_lora_gps_stop", "exp_lora_gps_poll", "exp_lora_send",
    "exp_mlx_probe", "exp_mlx_read",
    "net_stop", "net_wifi_scan", "net_wifi_get_ap", "net_wifi_connect", "net_wifi_status",
    "net_http_req", "net_wol", "net_tcp_probe",
    "net_ble_scan_start", "net_ble_get_dev",
    "net_ble_hid_start", "net_ble_hid_conn", "net_ble_hid_send",
    "crypto_totp", "sys_trng",
    "hw_adc_mv", "hw_adc_burst", "hw_pwm_set", "hw_freq_measure",
    "hw_ws2812_send", "hw_uart_open", "hw_uart_read", "hw_uart_write",
    "hw_uart_close", "hw_spiflash_read", "net_ap_share_start", "net_ap_share_reqs",
    "audio_wav_start", "audio_wav_pump", "audio_wav_stop", "cu_raw_cmd",
    "net_pcap_start", "net_pcap_set_ch", "net_pcap_poll",
    "net_ble_midi_start", "net_ble_midi_conn", "net_ble_midi_send",
    "net_ble_bridge_start", "net_ble_bridge_conn", "net_ble_bridge_poll",
    "net_ble_gatt_conn", "net_ble_gatt_info", "net_ble_gatt_write",
}


def read_uleb128(buf: bytes, pos: int):
    val = 0
    shift = 0
    while True:
        b = buf[pos]
        pos += 1
        val |= (b & 0x7F) << shift
        if (b & 0x80) == 0:
            return val, pos
        shift += 7


def validate_wasm(path: Path) -> bool:
    data = path.read_bytes()
    if len(data) < 8 or data[:4] != b"\x00asm":
        print(f"[FAIL] {path.name}: Not a valid WebAssembly binary")
        return False

    pos = 8
    imports = []
    exports = set()
    mem_pages = None

    while pos < len(data):
        sec_id = data[pos]
        pos += 1
        sec_len, pos = read_uleb128(data, pos)
        sec_end = pos + sec_len

        if sec_id == 2:  # Import section
            cnt, p = read_uleb128(data, pos)
            for _ in range(cnt):
                mlen, p = read_uleb128(data, p)
                mod = data[p:p + mlen].decode("utf-8", errors="replace")
                p += mlen
                nlen, p = read_uleb128(data, p)
                name = data[p:p + nlen].decode("utf-8", errors="replace")
                p += nlen
                kind = data[p]
                p += 1
                if kind == 0:  # func
                    _, p = read_uleb128(data, p)
                elif kind == 1:  # table
                    p += 1
                    fl, p = read_uleb128(data, p)
                    _, p = read_uleb128(data, p)
                    if fl & 1:
                        _, p = read_uleb128(data, p)
                elif kind == 2:  # memory
                    fl, p = read_uleb128(data, p)
                    _, p = read_uleb128(data, p)
                    if fl & 1:
                        _, p = read_uleb128(data, p)
                elif kind == 3:  # global
                    p += 2
                imports.append((mod, name))
        elif sec_id == 5:  # Memory section
            cnt, p = read_uleb128(data, pos)
            if cnt >= 1:
                fl, p = read_uleb128(data, p)
                mn, p = read_uleb128(data, p)
                mx = None
                if fl & 1:
                    mx, p = read_uleb128(data, p)
                mem_pages = (mn, mx)
        elif sec_id == 7:  # Export section
            cnt, p = read_uleb128(data, pos)
            for _ in range(cnt):
                nlen, p = read_uleb128(data, p)
                ename = data[p:p + nlen].decode("utf-8", errors="replace")
                p += nlen
                _kind = data[p]
                p += 1
                _, p = read_uleb128(data, p)
                exports.add(ename)

        pos = sec_end

    ok = True
    missing_exp = {"app_init", "app_tick"} - exports
    if missing_exp:
        print(f"[FAIL] {path.name}: Missing required exports: {sorted(missing_exp)}")
        ok = False

    bad_imp = [(m, n) for (m, n) in imports if m != "stickos_v1" or n not in KNOWN_ABI_IMPORTS]
    if bad_imp:
        print(f"[FAIL] {path.name}: Unknown ABI imports: {bad_imp}")
        ok = False

    if mem_pages and mem_pages[0] > 32:
        print(f"[WARN] {path.name}: Initial linear memory > 2MB ({mem_pages[0]} pages)")

    if ok:
        kb = len(data) / 1024.0
        print(f"[ OK ] {path.name:22s} {kb:5.1f} KB | imports={len(imports):2d} | exports={sorted(exports & {'app_init','app_tick','memory'})}")
    return ok


def cmd_new(lang: str, app_id: str, dest_dir: Path):
    src = SDK_DIR / lang
    if not src.exists():
        print(f"Unknown template '{lang}'. Choose: c, zig, rust")
        sys.exit(1)
    target = dest_dir / app_id
    if target.exists():
        print(f"Target already exists: {target}")
        sys.exit(1)
    shutil.copytree(src, target, ignore=shutil.ignore_patterns("build", "target"))
    man_p = target / "manifest.json"
    if man_p.exists():
        man = json.loads(man_p.read_text(encoding="utf-8"))
        man["id"] = app_id
        man["name"] = app_id.replace("_", " ").title()
        man_p.write_text(json.dumps(man, indent=2) + "\n", encoding="utf-8")
    print(f"Created new StickOS ({lang}) cartridge at: {target}")


def cmd_serve(port: int):
    os.chdir(STUDIO_DIR)
    handler = http.server.SimpleHTTPRequestHandler
    with socketserver.TCPServer(("127.0.0.1", port), handler) as httpd:
        print(f"StickOS Studio & Simulator running at http://localhost:{port}")
        httpd.serve_forever()


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        sys.exit(1)
    cmd = sys.argv[1]
    if cmd == "validate" and len(sys.argv) >= 3:
        all_ok = True
        for arg in sys.argv[2:]:
            p = Path(arg)
            if p.is_dir():
                for w in sorted(p.glob("*.wasm")):
                    all_ok &= validate_wasm(w)
            else:
                all_ok &= validate_wasm(p)
        sys.exit(0 if all_ok else 1)
    elif cmd == "new" and len(sys.argv) >= 4:
        dest = Path(sys.argv[4]) if len(sys.argv) >= 5 else Path.cwd()
        cmd_new(sys.argv[2], sys.argv[3], dest)
    elif cmd == "serve":
        port = int(sys.argv[2]) if len(sys.argv) >= 3 else 8080
        cmd_serve(port)
    else:
        print(__doc__)
        sys.exit(1)


if __name__ == "__main__":
    main()
