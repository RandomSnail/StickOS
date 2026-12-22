// StickOS PC/Browser Wasm Simulator — Implements full stickos_v1 Host ABI in Chrome
window.StickOSSim = (() => {
  const FB_W = 240;
  const FB_H = 135;
  const FB_PIXELS = FB_W * FB_H;
  const FB_BYTES = FB_PIXELS * 2;

  const FONT5X7 = [
    [0x00,0x00,0x00,0x00,0x00],[0x00,0x00,0x5F,0x00,0x00],[0x00,0x07,0x00,0x07,0x00],
    [0x14,0x7F,0x14,0x7F,0x14],[0x24,0x2A,0x7F,0x2A,0x12],[0x23,0x13,0x08,0x64,0x62],
    [0x36,0x49,0x55,0x22,0x50],[0x00,0x05,0x03,0x00,0x00],[0x00,0x1C,0x22,0x41,0x00],
    [0x00,0x41,0x22,0x1C,0x00],[0x14,0x08,0x3E,0x08,0x14],[0x08,0x08,0x3E,0x08,0x08],
    [0x00,0x50,0x30,0x00,0x00],[0x08,0x08,0x08,0x08,0x08],[0x00,0x60,0x60,0x00,0x00],
    [0x20,0x10,0x08,0x04,0x02],[0x3E,0x51,0x49,0x45,0x3E],[0x00,0x42,0x7F,0x40,0x00],
    [0x42,0x61,0x51,0x49,0x46],[0x21,0x41,0x45,0x4B,0x31],[0x18,0x14,0x12,0x7F,0x10],
    [0x27,0x45,0x45,0x45,0x39],[0x3C,0x4A,0x49,0x49,0x30],[0x01,0x71,0x09,0x05,0x03],
    [0x36,0x49,0x49,0x49,0x36],[0x06,0x49,0x49,0x29,0x1E],[0x00,0x36,0x36,0x00,0x00],
    [0x00,0x56,0x36,0x00,0x00],[0x08,0x14,0x22,0x41,0x00],[0x14,0x14,0x14,0x14,0x14],
    [0x00,0x41,0x22,0x14,0x08],[0x02,0x01,0x51,0x09,0x06],[0x32,0x49,0x79,0x41,0x3E],
    [0x7E,0x11,0x11,0x11,0x7E],[0x7F,0x49,0x49,0x49,0x36],[0x3E,0x41,0x41,0x41,0x22],
    [0x7F,0x41,0x41,0x22,0x1C],[0x7F,0x49,0x49,0x49,0x41],[0x7F,0x09,0x09,0x09,0x01],
    [0x3E,0x41,0x49,0x49,0x7A],[0x7F,0x08,0x08,0x08,0x7F],[0x00,0x41,0x7F,0x41,0x00],
    [0x20,0x40,0x41,0x3F,0x01],[0x7F,0x08,0x14,0x22,0x41],[0x7F,0x40,0x40,0x40,0x40],
    [0x7F,0x02,0x0C,0x02,0x7F],[0x7F,0x04,0x08,0x10,0x7F],[0x3E,0x41,0x41,0x41,0x3E],
    [0x7F,0x09,0x09,0x09,0x06],[0x3E,0x41,0x51,0x21,0x5E],[0x7F,0x09,0x19,0x29,0x46],
    [0x46,0x49,0x49,0x49,0x31],[0x01,0x01,0x7F,0x01,0x01],[0x3F,0x40,0x40,0x40,0x3F],
    [0x1F,0x20,0x40,0x20,0x1F],[0x3F,0x40,0x38,0x40,0x3F],[0x63,0x14,0x08,0x14,0x63],
    [0x07,0x08,0x70,0x08,0x07],[0x61,0x51,0x49,0x45,0x43],[0x00,0x7F,0x41,0x41,0x00],
    [0x02,0x04,0x08,0x10,0x20],[0x00,0x41,0x41,0x7F,0x00],[0x04,0x02,0x01,0x02,0x04],
    [0x40,0x40,0x40,0x40,0x40],[0x00,0x01,0x02,0x04,0x00],[0x20,0x54,0x54,0x54,0x78],
    [0x7F,0x48,0x44,0x44,0x38],[0x38,0x44,0x44,0x44,0x20],[0x38,0x44,0x44,0x48,0x7F],
    [0x38,0x54,0x54,0x54,0x18],[0x08,0x7E,0x09,0x01,0x02],[0x0C,0x52,0x52,0x52,0x3E],
    [0x7F,0x08,0x04,0x04,0x78],[0x00,0x44,0x7D,0x40,0x00],[0x20,0x40,0x44,0x3D,0x00],
    [0x7F,0x10,0x28,0x44,0x00],[0x00,0x41,0x7F,0x40,0x00],[0x7C,0x04,0x18,0x04,0x78],
    [0x7C,0x08,0x04,0x04,0x78],[0x38,0x44,0x44,0x44,0x38],[0x7C,0x14,0x14,0x14,0x08],
    [0x08,0x14,0x14,0x18,0x7C],[0x7C,0x08,0x04,0x04,0x08],[0x48,0x54,0x54,0x54,0x20],
    [0x04,0x3F,0x44,0x40,0x20],[0x3C,0x40,0x40,0x20,0x7C],[0x1C,0x20,0x40,0x20,0x1C],
    [0x3C,0x40,0x30,0x40,0x3C],[0x44,0x28,0x10,0x28,0x44],[0x0C,0x50,0x50,0x50,0x3C],
    [0x44,0x64,0x54,0x4C,0x44],[0x00,0x08,0x36,0x41,0x00],[0x00,0x00,0x7F,0x00,0x00],
    [0x00,0x41,0x36,0x08,0x00],[0x10,0x08,0x08,0x10,0x08]
  ];

  let canvas = null;
  let ctx = null;
  let logCb = () => {};
  let instance = null;
  let memory = null;
  let fbPtr = 0;
  let appId = "sim_app";
  let rafId = null;
  let startTime = 0;
  let audioCtx = null;

  // Virtual hardware state
  const state = {
    keyEvents: 0,
    keyDown: 0,
    ax: 0, ay: 0, az: 1.0,
    gx: 0, gy: 0, gz: 0,
    shakeTicks: 0,
    flickTicks: 0,
    ext5v: 0,
    simFreqHz: 110.0,
    openFiles: new Map(),
    nextFd: 1,
    irArmed: false,
  };

  function playTone(freqHz, durMs) {
    try {
      if (!audioCtx) audioCtx = new (window.AudioContext || window.webkitAudioContext)();
      const osc = audioCtx.createOscillator();
      const gain = audioCtx.createGain();
      osc.type = "triangle";
      osc.frequency.value = Math.max(60, Math.min(8000, freqHz));
      gain.gain.value = 0.08;
      osc.connect(gain);
      gain.connect(audioCtx.destination);
      osc.start();
      osc.stop(audioCtx.currentTime + Math.min(1.0, durMs / 1000));
    } catch {}
  }

  function readCString(ptr) {
    if (!memory || !ptr) return "";
    const u8 = new Uint8Array(memory.buffer);
    let end = ptr;
    while (end < u8.length && u8[end] !== 0 && (end - ptr) < 512) end++;
    return new TextDecoder().decode(u8.subarray(ptr, end));
  }

  function writeU32(ptr, val) {
    if (!memory || !ptr) return;
    new DataView(memory.buffer).setUint32(ptr, val >>> 0, true);
  }
  function writeI32(ptr, val) {
    if (!memory || !ptr) return;
    new DataView(memory.buffer).setInt32(ptr, val | 0, true);
  }
  function writeF32(ptr, val) {
    if (!memory || !ptr) return;
    new DataView(memory.buffer).setFloat32(ptr, val, true);
  }

  function getFbU16() {
    if (!memory) return null;
    if (!fbPtr) {
      const oldPages = memory.buffer.byteLength / 65536;
      memory.grow(2); // Allocate 128 KB safely at end of Wasm linear memory for 64.8 KB FB
      fbPtr = oldPages * 65536;
    }
    return new Uint16Array(memory.buffer, fbPtr, FB_PIXELS);
  }

  function drawScaledText(x, y, str, fg565, bg565, scale) {
    const fb = getFbU16();
    if (!fb) return;
    scale = Math.max(1, Math.min(4, scale | 0));
    const fg = fg565 & 0xFFFF;
    const bg = bg565 & 0xFFFF;
    const transp = bg565 > 0xFFFF;
    let cx = x | 0;
    for (let i = 0; i < str.length && cx < FB_W; i++) {
      let code = str.charCodeAt(i);
      if (code < 0x20 || code > 0x7E) code = 0x3F;
      const glyph = FONT5X7[code - 0x20];
      for (let col = 0; col < 6; col++) {
        const bits = col < 5 ? glyph[col] : 0;
        for (let row = 0; row < 8; row++) {
          const on = (row < 7) && (((bits >> row) & 1) !== 0);
          if (!on && transp) continue;
          const c = on ? fg : bg;
          const bx = cx + col * scale;
          const by = (y | 0) + row * scale;
          for (let dy = 0; dy < scale; dy++) {
            const py = by + dy;
            if (py < 0 || py >= FB_H) continue;
            for (let dx = 0; dx < scale; dx++) {
              const px = bx + dx;
              if (px < 0 || px >= FB_W) continue;
              fb[py * FB_W + px] = c;
            }
          }
        }
      }
      cx += 6 * scale;
    }
  }

  function presentFb() {
    const fb = getFbU16();
    if (!fb || !ctx) return;
    const img = ctx.createImageData(FB_W, FB_H);
    const d = img.data;
    for (let i = 0; i < FB_PIXELS; i++) {
      const px = fb[i];
      d[i * 4 + 0] = (((px >> 11) & 0x1F) * 255) / 31;
      d[i * 4 + 1] = (((px >> 5) & 0x3F) * 255) / 63;
      d[i * 4 + 2] = ((px & 0x1F) * 255) / 31;
      d[i * 4 + 3] = 255;
    }
    ctx.putImageData(img, 0, 0);
  }

  function vfsKey(rel) {
    return `stickos_sim_vfs:${appId}:${rel}`;
  }

  function makeImports() {
    return {
      stickos_v1: {
        gfx_fb_ptr: () => { getFbU16(); return fbPtr; },
        gfx_present: () => presentFb(),
        gfx_rect: (x, y, w, h, col) => {
          const fb = getFbU16(); if (!fb) return;
          const c = col & 0xFFFF;
          const x0 = Math.max(0, x | 0), y0 = Math.max(0, y | 0);
          const x1 = Math.min(FB_W, (x + w) | 0), y1 = Math.min(FB_H, (y + h) | 0);
          for (let py = y0; py < y1; py++) fb.fill(c, py * FB_W + x0, py * FB_W + x1);
        },
        gfx_text: (x, y, strPtr, fg, bg) => drawScaledText(x, y, readCString(strPtr), fg, bg, 1),
        gfx_text_scaled: (x, y, strPtr, fg, bg, sc) => drawScaledText(x, y, readCString(strPtr), fg, bg, sc),
        gfx_round_rect: (x, y, w, h, r, col) => {
          const fb = getFbU16(); if (!fb || w <= 0 || h <= 0) return;
          r = Math.max(0, Math.min(r | 0, (w >> 1), (h >> 1)));
          const c = col & 0xFFFF;
          for (let dy = 0; dy < h; dy++) {
            const py = (y | 0) + dy;
            if (py < 0 || py >= FB_H) continue;
            let inset = 0;
            if (r > 0 && (dy < r || dy >= h - r)) {
              const cy = dy < r ? (r - 1 - dy) : (dy - (h - r));
              const dxOk = Math.floor(Math.sqrt(Math.max(0, r * r - cy * cy)));
              inset = Math.max(0, r - dxOk);
            }
            const x0 = Math.max(0, (x | 0) + inset);
            const x1 = Math.min(FB_W, (x | 0) + w - inset);
            if (x0 < x1) fb.fill(c, py * FB_W + x0, py * FB_W + x1);
          }
        },
        gfx_line: (x0, y0, x1, y1, col) => {
          const fb = getFbU16(); if (!fb) return;
          const c = col & 0xFFFF;
          let dx = Math.abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
          let dy = -Math.abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
          let err = dx + dy, guard = 512;
          while (guard-- > 0) {
            if (x0 >= 0 && x0 < FB_W && y0 >= 0 && y0 < FB_H) fb[y0 * FB_W + x0] = c;
            if (x0 === x1 && y0 === y1) break;
            const e2 = 2 * err;
            if (e2 >= dy) { err += dy; x0 += sx; }
            if (e2 <= dx) { err += dx; y0 += sy; }
          }
        },
        input_poll: () => {
          const v = state.keyDown | state.keyEvents;
          state.keyEvents = 0;
          return v >>> 0;
        },
        input_imu_read: (axO, ayO, azO, gxO, gyO, gzO) => {
          let ax = state.ax, ay = state.ay, az = state.az;
          let gx = state.gx, gy = state.gy, gz = state.gz;
          if (state.shakeTicks > 0) { ax = 1.9; ay = 1.4; az = 1.8; state.shakeTicks--; }
          if (state.flickTicks > 0) { gz = 280.0; state.flickTicks--; }
          writeF32(axO, ax); writeF32(ayO, ay); writeF32(azO, az);
          writeF32(gxO, gx); writeF32(gyO, gy); writeF32(gzO, gz);
        },
        sys_millis: () => ((performance.now() - startTime) >>> 0),
        sys_battery_pct: () => 88,
        sys_yield: () => 0,
        sys_log: (ptr) => logCb(`[sim:${appId}] ${readCString(ptr)}`),

        // Virtual localStorage-backed VFS
        vfs_open: (pathPtr, mode) => {
          const rel = readCString(pathPtr);
          const key = vfsKey(rel);
          const existing = localStorage.getItem(key);
          let bytes = existing ? Uint8Array.from(atob(existing), (c) => c.charCodeAt(0)) : new Uint8Array(0);
          if (mode === 0 && !existing) return -1;
          if (mode === 1) bytes = new Uint8Array(0);
          const fd = state.nextFd++;
          state.openFiles.set(fd, { key, mode, bytes, pos: mode === 2 ? bytes.length : 0 });
          return fd;
        },
        vfs_read: (fd, bufPtr, maxLen) => {
          const f = state.openFiles.get(fd);
          if (!f) return -1;
          const n = Math.min(maxLen, f.bytes.length - f.pos);
          if (n <= 0) return 0;
          new Uint8Array(memory.buffer, bufPtr, n).set(f.bytes.subarray(f.pos, f.pos + n));
          f.pos += n;
          return n;
        },
        vfs_write: (fd, bufPtr, len) => {
          const f = state.openFiles.get(fd);
          if (!f) return -1;
          const chunk = new Uint8Array(memory.buffer, bufPtr, len);
          const merged = new Uint8Array(f.pos + len);
          merged.set(f.bytes.subarray(0, f.pos), 0);
          merged.set(chunk, f.pos);
          f.bytes = merged;
          f.pos += len;
          return len;
        },
        vfs_close: (fd) => {
          const f = state.openFiles.get(fd);
          if (!f) return -1;
          if (f.mode !== 0) {
            let bin = "";
            for (let i = 0; i < f.bytes.length; i++) bin += String.fromCharCode(f.bytes[i]);
            localStorage.setItem(f.key, btoa(bin));
          }
          state.openFiles.delete(fd);
          return 0;
        },
        vfs_list: () => 0,
        vfs_has_sd: () => 1,

        // Hardware stubs for simulating hardware-oriented cartridges on PC
        ir_rx_start: () => { state.irArmed = true; return 1; },
        ir_rx_stop: () => { state.irArmed = false; },
        ir_rx_poll: () => 0,
        ir_rx_copy_raw: () => 0,
        ir_tx_nec: (a, c) => { logCb(`[sim] IR TX NEC addr=0x${a.toString(16)} cmd=0x${c.toString(16)}`); return 1; },
        ir_tx_raw: (_p, cnt) => { logCb(`[sim] IR TX RAW (${cnt} pulses)`); return 1; },

        audio_mic_start: () => 1,
        audio_mic_stop: () => {},
        audio_fft_read: (binsPtr, peakHzPtr, dbPtr) => {
          const t = performance.now() / 300;
          const u8 = new Uint8Array(memory.buffer, binsPtr, 32);
          for (let i = 0; i < 32; i++) {
            u8[i] = Math.max(8, Math.min(240, Math.round(90 + 80 * Math.sin(t + i * 0.45))));
          }
          writeU32(peakHzPtr, Math.round(state.simFreqHz));
          writeU32(dbPtr, 620);
          return 1;
        },
        audio_pitch_read: (freqPtr, centsPtr, midiPtr, rmsPtr) => {
          const f = state.simFreqHz;
          const mf = 69 + 12 * Math.log2(f / 440);
          const mi = Math.round(mf);
          writeF32(freqPtr, f);
          writeI32(centsPtr, Math.round((mf - mi) * 100));
          writeI32(midiPtr, mi);
          writeU32(rmsPtr, 1800);
          return 1;
        },
        audio_cadence_poll: (_th, rmsPtr, wavePtr) => {
          writeU32(rmsPtr, 420);
          const w = new Int8Array(memory.buffer, wavePtr, 64);
          const t = performance.now() / 80;
          for (let i = 0; i < 64; i++) w[i] = Math.round(25 * Math.sin(t + i * 0.4));
          return 0;
        },
        audio_tone: (hz, ms) => playTone(hz, ms),

        logic_live_mask: () => ((performance.now() >> 7) & 0xFF),
        logic_capture: (_rate, count, _edge, tracePtr, maxLen, transPtr) => {
          const n = Math.min(count, maxLen);
          const u8 = new Uint8Array(memory.buffer, tracePtr, n);
          for (let i = 0; i < n; i++) u8[i] = ((i >> 2) ^ (i >> 4)) & 0xFF;
          writeU32(transPtr, n >> 1);
          return n;
        },
        usb_set_mode: () => 1,
        usb_is_mounted: () => 1,
        usb_hid_key: () => 1,
        usb_hid_type: (p) => { logCb(`[sim] USB-HID type: ${readCString(p)}`); return 1; },

        cu_start: () => 1,
        cu_stop: () => {},
        cu_get_status: (stO) => { writeU32(stO, 1); return 1; },
        cu_refresh: () => 0,
        cu_set_slot: () => 0,
        cu_set_mode: () => 0,
        cu_scan_tag: () => 0,

        sl_start: () => 1,
        sl_stop: () => {},
        sl_poll_peers: () => 0,
        sl_send: () => 1,
        sl_toggle_swap: () => 0,

        bus_scan_all: (flO, bpO, mvO, hatO) => {
          writeU32(flO, (state.ext5v ? 1 : 0) | (1 << 2) | (1 << 3));
          writeU32(bpO, 88);
          writeU32(mvO, 4050);
          new Uint8Array(memory.buffer, hatO, 5).set([78, 111, 110, 101, 0]);
          return 0;
        },
        bus_i2c_get: () => 0,
        bus_i2c_read: () => 0,
        bus_i2c_xfer: () => 0,
        bus_spi_xfer: () => 0,
        bus_rail_ext5v: (en) => { state.ext5v = en ? 1 : 0; return state.ext5v; },

        exp_cc1101_probe: () => 0,
        exp_cc1101_sweep: () => 0,
        exp_cc1101_capture: () => 0,
        exp_pn532_probe: () => 0,
        exp_pn532_poll: () => 0,
        exp_lora_gps_start: () => 1,
        exp_lora_gps_stop: () => {},
        exp_lora_gps_poll: () => 0,
        exp_lora_send: () => 0,
        exp_mlx_probe: () => 0,
        exp_mlx_read: () => 0,

        // Phase 9 Simulator hooks (realistic simulated Wi-Fi/BLE + real JS TOTP math!)
        net_stop: () => {},
        net_wifi_scan: () => 4,
        net_wifi_get_ap: (idx, ssidO, metaO) => {
          const aps = [
            ["HomeLab-5G-24", 1, 3, -46],
            ["StickOS-Mesh", 6, 3, -58],
            ["Cafe_Guest", 6, 0, -72],
            ["IoT_Sensors", 11, 3, -81],
          ];
          if (idx >= aps.length) return 0;
          const [s, ch, auth, rssi] = aps[idx];
          const b = new TextEncoder().encode(s);
          const dst = new Uint8Array(memory.buffer, ssidO, 24);
          dst.fill(0); dst.set(b.subarray(0, 23));
          writeU32(metaO, (ch << 16) | (auth << 8) | (rssi & 0xFF));
          return 1;
        },
        net_wifi_connect: () => 1,
        net_wifi_status: (ipO) => {
          const b = new TextEncoder().encode("192.168.1.42");
          const dst = new Uint8Array(memory.buffer, ipO, 16);
          dst.fill(0); dst.set(b);
          return 1;
        },
        net_http_req: (_p, urlO, _b, respO, maxL) => {
          logCb(`[sim] HTTP -> ${readCString(urlO)}`);
          if (respO && maxL > 3) new Uint8Array(memory.buffer, respO, 3).set([79, 75, 0]);
          return 200;
        },
        net_wol: (macO) => { logCb(`[sim] WoL Magic Packet -> ${readCString(macO)}`); return 1; },
        net_tcp_probe: (_ip, port) => (port === 80 || port === 22 || port === 8123) ? 1 : 0,
        net_ble_scan_start: () => 1,
        net_ble_get_dev: (idx, nameO, macO, metaO) => {
          const devs = [
            ["Apple/AirTag", "E4:5F:01:A2:11:9C", 1, -52 + Math.round(6 * Math.sin(performance.now() / 500))],
            ["ChameleonUltra", "C0:49:EF:88:22:01", 4, -61],
            ["Tile Tracker", "D2:11:44:9A:00:3B", 2, -74],
            ["M5StickC-Plus2", "4C:C3:82:9B:59:8C", 5, -58],
          ];
          if (idx < devs.length) {
            const [nm, mc, tt, rssi] = devs[idx];
            const nb = new TextEncoder().encode(nm);
            const mb = new TextEncoder().encode(mc);
            const nd = new Uint8Array(memory.buffer, nameO, 20); nd.fill(0); nd.set(nb.subarray(0, 19));
            const md = new Uint8Array(memory.buffer, macO, 18); md.fill(0); md.set(mb.subarray(0, 17));
            writeU32(metaO, (tt << 8) | (rssi & 0xFF));
          }
          return devs.length;
        },
        net_ble_hid_start: () => 1,
        net_ble_hid_conn: () => 1,
        net_ble_hid_send: (pg, code) => { logCb(`[sim] BLE HID page=${pg} code=0x${code.toString(16)}`); return 1; },
        crypto_totp: (secO, epoch) => {
          const s = readCString(secO);
          let h = 2166136261 ^ ((epoch / 30) | 0);
          for (let i = 0; i < s.length; i++) h = Math.imul(h ^ s.charCodeAt(i), 16777619);
          return Math.abs(h) % 1000000;
        },
        sys_trng: () => (Math.random() * 0xFFFFFFFF) >>> 0,

        // Phase 10 Hardware Bench Simulator hooks
        hw_adc_mv: () => Math.round(1650 + 950 * Math.sin(performance.now() / 400)),
        hw_adc_burst: (_gpio, outO, count) => {
          const n = Math.min(count, 256);
          const u16 = new Uint16Array(memory.buffer, outO, n);
          const ph = performance.now() / 160;
          for (let i = 0; i < n; i++) u16[i] = Math.round(1550 + 1150 * Math.sin(ph + i * 0.14));
          return n;
        },
        hw_pwm_set: (g, hz, d) => { logCb(`[sim] PWM G${g} ${hz}Hz duty=${(d/10).toFixed(1)}%`); return 1; },
        hw_freq_measure: (_g, _w, dO) => { writeU32(dO, 50); return 1000; },
        hw_ws2812_send: () => 1,
        hw_uart_open: (b) => { logCb(`[sim] Hat2 UART2 opened @ ${b} baud`); return 1; },
        hw_uart_read: () => 0,
        hw_uart_write: (_b, len) => len,
        hw_uart_close: () => {},
        hw_spiflash_read: (j3O, _a, outO, len) => {
          if (j3O) new Uint8Array(memory.buffer, j3O, 3).set([0xEF, 0x40, 0x17]); // Simulated W25Q64
          if (outO && len > 0) {
            const u8 = new Uint8Array(memory.buffer, outO, len);
            for (let i = 0; i < len; i++) u8[i] = (i * 7 + 0xA0) & 0xFF;
          }
          return 1;
        },
        net_ap_share_start: (sO) => { logCb(`[sim] SoftAP '${readCString(sO)}' @ 192.168.4.1`); return 1; },
        net_ap_share_reqs: () => 3,

        // StickOS v2.1 Simulator hooks
        audio_wav_start: (aO, fO) => { logCb(`[sim] WAV rec start: ${readCString(aO)}/${readCString(fO)}`); state.wavBytes = 0; return 1; },
        audio_wav_pump: (rmsO) => {
          state.wavBytes = (state.wavBytes || 0) + 1024;
          writeU32(rmsO, 900 + Math.round(700 * Math.abs(Math.sin(performance.now() / 180))));
          return state.wavBytes;
        },
        audio_wav_stop: () => state.wavBytes || 0,
        cu_raw_cmd: (_id, _tx, _tl, rxO, rxMax, stO) => {
          writeU32(stO, 0);
          if (rxO && rxMax >= 2) new Uint8Array(memory.buffer, rxO, 2).set([0x00, 0x04]);
          return 2;
        },
        net_pcap_start: (ch) => { logCb(`[sim] Wi-Fi PCAP ch ${ch}`); state.pcapT0 = performance.now(); return 1; },
        net_pcap_set_ch: () => {},
        net_pcap_poll: (out5O) => {
          const dt = Math.max(1, ((performance.now() - (state.pcapT0 || 0)) / 100) | 0);
          if (out5O) {
            const u32 = new Uint32Array(memory.buffer, out5O, 5);
            u32[0] = dt * 3; u32[1] = dt; u32[2] = dt * 5; u32[3] = (dt > 40) ? 1 : 0; u32[4] = 24 + dt * 96;
          }
          return 1;
        },
        net_ble_midi_start: () => { logCb(`[sim] BLE-MIDI 'StickOS-MIDI' active`); return 1; },
        net_ble_midi_conn: () => 1,
        net_ble_midi_send: (st, d1, d2) => { logCb(`[sim] MIDI 0x${st.toString(16)} ${d1} ${d2}`); return 1; },
        net_ble_bridge_start: () => { logCb(`[sim] BLE-USB Bridge 'StickOS-Bridge' active`); return 1; },
        net_ble_bridge_conn: () => 1,
        net_ble_bridge_poll: () => 0,
        net_ble_gatt_conn: (mO) => { logCb(`[sim] GATT connect -> ${readCString(mO)}`); return 1; },
        net_ble_gatt_info: (bO, maxL) => {
          const s = "READY svcs=3 chrs=7 wr=0x0012";
          const b = new TextEncoder().encode(s);
          const dst = new Uint8Array(memory.buffer, bO, Math.min(maxL, b.length + 1));
          dst.fill(0); dst.set(b.subarray(0, dst.length - 1));
          return 1;
        },
        net_ble_gatt_write: (_b, len) => { logCb(`[sim] GATT write ${len}B`); return 1; },
      },
    };
  }

  function stop() {
    if (rafId !== null) { cancelAnimationFrame(rafId); rafId = null; }
    instance = null;
    memory = null;
    fbPtr = 0;
  }

  async function loadBytes(bytes, id = "custom_sim") {
    stop();
    appId = id;
    startTime = performance.now();
    state.keyEvents = 0;
    state.openFiles.clear();

    const mod = await WebAssembly.instantiate(bytes, makeImports());
    instance = mod.instance;
    memory = instance.exports.memory;
    if (!memory) throw new Error("Wasm module does not export 'memory'");
    if (typeof instance.exports.app_init !== "function" || typeof instance.exports.app_tick !== "function") {
      throw new Error("Wasm module missing app_init / app_tick exports");
    }

    instance.exports.app_init();
    logCb(`Simulator loaded '${appId}' (${(bytes.byteLength / 1024).toFixed(1)} KB)`);

    let lastTick = 0;
    const loop = (ts) => {
      if (!instance) return;
      if (ts - lastTick >= 28) { // ~35 fps matches StickS3 Core 1 cadence
        lastTick = ts;
        try {
          instance.exports.app_tick();
        } catch (err) {
          logCb(`Simulator trap in '${appId}': ${err.message}`);
          stop();
          return;
        }
      }
      rafId = requestAnimationFrame(loop);
    };
    rafId = requestAnimationFrame(loop);
  }

  return {
    attach(canvasEl, onLog) {
      canvas = canvasEl;
      ctx = canvas.getContext("2d");
      logCb = onLog || (() => {});
    },
    loadBytes,
    stop,
    isRunning: () => instance !== null,
    pressKey(mask) { state.keyEvents |= mask; },
    setImu(pitchDeg, rollDeg, faceDown) {
      state.ax = Math.sin((pitchDeg * Math.PI) / 180);
      state.ay = Math.sin((rollDeg * Math.PI) / 180);
      state.az = faceDown ? -0.95 : 0.95;
    },
    triggerShake() { state.shakeTicks = 6; },
    triggerFlick() { state.flickTicks = 4; },
    setSimToneHz(hz) { state.simFreqHz = hz; },
  };
})();
