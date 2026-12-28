// StickOS Studio v2.2 — Unified StickS3 (WebUSB), Plus2 (WebSerial) & ESP32 Fleet Companion
(() => {
  const USB_VID = 0x303A;
  const USB_PID_STUDIO = 0x4001;
  const VENDOR_IFACE = 2;
  const EP_OUT = 3;
  const EP_IN  = 3;

  const MAGIC_0 = 0x53; // 'S'
  const MAGIC_1 = 0x54; // 'T'

  const CMD = {
    PING:           0x01,
    INFO:           0x02,
    LIST_APPS:      0x03,
    UPLOAD_BEGIN:   0x04,
    UPLOAD_CHUNK:   0x05,
    UPLOAD_END:     0x06,
    DELETE_APP:     0x07,
    LAUNCH_APP:     0x08,
    SCREENSHOT:     0x09,
    SET_ROTATION:   0x0A,
    REBOOT_BOOT:    0x0B,
    WRITE_DATA:     0x0C,
    LOGIC_DUMP:     0x0D,
    SET_WIFI:       0x0E,
  };

  let device = null;
  let curRot = 1;
  let busy = false;
  let pollTimer = null;
  let liveTimer = null;

  const $ = (id) => document.getElementById(id);
  const enc = new TextEncoder();
  const dec = new TextDecoder();

  // --- Native Android APK USB Bridge (window.StickOSAndroid) ---
  const isAndroidBridge = Boolean(window.StickOSAndroid);
  let androidCbSeq = 1;
  const androidCbs = new Map();
  let androidS3Connected = false;
  let androidP2Connected = false;
  let androidEspConnected = false;

  function u8ToB64(u8) {
    let bin = "";
    const step = 0x8000;
    for (let i = 0; i < u8.length; i += step) {
      bin += String.fromCharCode.apply(null, u8.subarray(i, Math.min(u8.length, i + step)));
    }
    return btoa(bin);
  }

  function b64ToU8(b64) {
    if (!b64) return new Uint8Array(0);
    const bin = atob(b64);
    const out = new Uint8Array(bin.length);
    for (let i = 0; i < bin.length; i++) out[i] = bin.charCodeAt(i);
    return out;
  }

  function callAndroidAsync(fn) {
    return new Promise((resolve, reject) => {
      const id = androidCbSeq++;
      androidCbs.set(id, { resolve, reject });
      try { fn(id); } catch (e) { androidCbs.delete(id); reject(e); }
    });
  }

  window.__stickosCb = (id, ok, val) => {
    const entry = androidCbs.get(id);
    if (!entry) return;
    androidCbs.delete(id);
    if (ok) entry.resolve(val);
    else entry.reject(new Error(val || "Android USB error"));
  };

  window.__stickosEvent = (type, payload) => {
    if (type === "s3_disconnect" && androidS3Connected) {
      log("StickS3 USB disconnected.");
      disconnect();
    } else if (type === "serial_rx_plus2" && androidP2Connected) {
      handleP2SerialChunk(b64ToU8(payload));
    } else if (type === "serial_disconnect_plus2" && androidP2Connected) {
      androidP2Connected = false;
      setP2UI(false);
      log("[Plus2] USB Serial disconnected.");
    } else if (type === "serial_rx_esp32" && androidEspConnected) {
      espAppend(dec.decode(b64ToU8(payload), { stream: true }));
    } else if (type === "serial_disconnect_esp32" && androidEspConnected) {
      androidEspConnected = false;
      setEspUI(false);
      espAppend("\n--- USB Disconnected ---\n");
    }
  };

  function log(msg) {
    const ts = new Date().toLocaleTimeString();
    const el = $("logOut");
    el.textContent += `[${ts}] ${msg}\n`;
    el.scrollTop = el.scrollHeight;
  }

  function setConnectedUI(on) {
    $("connStatus").textContent = on ? "StickS3: Connected" : "StickS3: Disconnected";
    $("connStatus").className = `pill ${on ? "pill-on" : "pill-off"}`;
    $("btnConnect").disabled = on;
    $("btnDisconnect").disabled = !on;
    $("btnBootloader").disabled = !on;
    $("btnRefresh").disabled = !on;
    $("btnShot").disabled = !on;
    if ($("btnSavePng")) $("btnSavePng").disabled = !on;
    $("btnLive").disabled = !on;
    $("btnRotate").disabled = !on;
    $("btnPushData").disabled = !on;
    if ($("btnSaveWifi")) $("btnSaveWifi").disabled = !on;
    if ($("btnPushIr")) $("btnPushIr").disabled = !on;
    if ($("btnPullLogic")) $("btnPullLogic").disabled = !on;
    if ($("btnPushMacros")) $("btnPushMacros").disabled = !on;
    if (!on) stopLiveMirror();
  }

  function stopLiveMirror() {
    if (liveTimer) { clearInterval(liveTimer); liveTimer = null; }
    if ($("btnLive")) $("btnLive").textContent = "Live: OFF";
  }

  function buildPacket(cmd, payloadBytes = new Uint8Array(0)) {
    const pkt = new Uint8Array(8 + payloadBytes.length);
    const dv = new DataView(pkt.buffer);
    pkt[0] = MAGIC_0;
    pkt[1] = MAGIC_1;
    pkt[2] = cmd;
    pkt[3] = 0;
    dv.setUint32(4, payloadBytes.length, true);
    pkt.set(payloadBytes, 8);
    return pkt;
  }

  async function readExact(totalBytes) {
    const out = new Uint8Array(totalBytes);
    let off = 0;
    while (off < totalBytes) {
      const want = Math.min(4096, totalBytes - off);
      const res = await device.transferIn(EP_IN, want);
      if (res.status !== "ok") throw new Error(`USB IN error: ${res.status}`);
      const chunk = new Uint8Array(res.data.buffer, res.data.byteOffset, res.data.byteLength);
      out.set(chunk, off);
      off += chunk.length;
    }
    return out;
  }

  async function sendCommand(cmd, payload = new Uint8Array(0)) {
    if (!device && !androidS3Connected) throw new Error("Not connected");
    while (busy) await new Promise((r) => setTimeout(r, 15));
    busy = true;
    try {
      if (isAndroidBridge && androidS3Connected) {
        const respB64 = await callAndroidAsync((id) =>
          window.StickOSAndroid.s3Command(id, cmd, u8ToB64(payload))
        );
        return b64ToU8(respB64);
      }
      const pkt = buildPacket(cmd, payload);
      // Send in 512-byte slices to match StickS3 USB bulk FIFO comfortably
      for (let off = 0; off < pkt.length; off += 512) {
        const slice = pkt.subarray(off, Math.min(pkt.length, off + 512));
        const res = await device.transferOut(EP_OUT, slice);
        if (res.status !== "ok") throw new Error(`USB OUT error: ${res.status}`);
      }

      const hdr = await readExact(8);
      if (hdr[0] !== MAGIC_0 || hdr[1] !== MAGIC_1) {
        throw new Error(`Bad response magic: 0x${hdr[0].toString(16)} 0x${hdr[1].toString(16)}`);
      }
      const status = hdr[3];
      const len = new DataView(hdr.buffer).getUint32(4, true);
      const data = len > 0 ? await readExact(len) : new Uint8Array(0);
      if (status !== 0) {
        throw new Error(`Device returned error status ${status}`);
      }
      return data;
    } finally {
      busy = false;
    }
  }

  async function refreshAll() {
    if (!device) return;
    const infoBytes = await sendCommand(CMD.INFO);
    const info = JSON.parse(dec.decode(infoBytes));

    const sramPct = Math.round((info.sram_free / info.sram_total) * 100);
    const psramPct = Math.round((info.psram_free / info.psram_total) * 100);
    const flashPct = info.flash_total ? Math.round((info.flash_used / info.flash_total) * 100) : 0;

    $("mSram").textContent = `${Math.round(info.sram_free / 1024)} / ${Math.round(info.sram_total / 1024)} KB`;
    $("barSram").style.width = `${sramPct}%`;

    $("mPsram").textContent = `${Math.round(info.psram_free / 1024)} / ${Math.round(info.psram_total / 1024)} KB`;
    $("barPsram").style.width = `${psramPct}%`;

    $("mFlash").textContent = `${Math.round(info.flash_used / 1024)} / ${Math.round(info.flash_total / 1024)} KB used`;
    $("barFlash").style.width = `${flashPct}%`;

    $("mSd").textContent = info.sd_mounted ? `Mounted (${Math.round(info.sd_total_mb)} MB)` : "Not Inserted";
    $("mBat").textContent = `Battery: ${info.battery_pct}% (${info.battery_mv} mV)${info.charging ? " ⚡" : ""}`;
    $("optSd").disabled = !info.sd_mounted;
    if (!info.sd_mounted && $("targetSelect").value === "sd") {
      $("targetSelect").value = "flash";
    }

    $("slotA").textContent = info.slot_a || "Empty";
    $("slotB").textContent = info.slot_b || "Empty";
    curRot = info.rotation || 1;
    if (info.wifi_ssid !== undefined && $("wifiSsid") && document.activeElement !== $("wifiSsid")) {
      if (info.wifi_ssid && !$("wifiSsid").value) $("wifiSsid").value = info.wifi_ssid;
      if ($("wifiStatus")) {
        $("wifiStatus").textContent = info.wifi_ssid
          ? `Saved global Wi-Fi: "${info.wifi_ssid}" (auto-used by all Wi-Fi apps).`
          : "No global Wi-Fi saved yet. Enter SSID & Password above and click Save Wi-Fi.";
      }
    }

    const listBytes = await sendCommand(CMD.LIST_APPS);
    const apps = JSON.parse(dec.decode(listBytes));
    renderApps(apps);
  }

  function renderApps(apps) {
    $("appCount").textContent = `${apps.length} app${apps.length === 1 ? "" : "s"}`;
    const tbody = $("appTableBody");
    if (!apps.length) {
      tbody.innerHTML = `<tr><td colspan="6" class="empty">No cartridges installed. Drop a .wasm file above!</td></tr>`;
      return;
    }
    tbody.innerHTML = "";
    for (const app of apps) {
      const tr = document.createElement("tr");
      const srcTag = app.source === "SD"
        ? `<span class="tag tag-sd">SD</span>`
        : `<span class="tag tag-flash">FLASH</span>`;
      tr.innerHTML = `
        <td><strong>${escapeHtml(app.name)}</strong></td>
        <td><code>${escapeHtml(app.id)}</code></td>
        <td>${srcTag}</td>
        <td>${escapeHtml(app.profile)}</td>
        <td>${(app.size / 1024).toFixed(1)} KB</td>
        <td class="right">
          <button class="btn btn-sm btn-primary" data-launch="${escapeHtml(app.id)}">Launch</button>
          <button class="btn btn-sm btn-danger" data-del="${escapeHtml(app.id)}" data-src="${app.source}">Delete</button>
        </td>
      `;
      tbody.appendChild(tr);
    }

    tbody.querySelectorAll("[data-launch]").forEach((btn) => {
      btn.addEventListener("click", async () => {
        const id = btn.dataset.launch;
        try {
          const idB = enc.encode(id);
          const pl = new Uint8Array(1 + idB.length);
          pl[0] = idB.length;
          pl.set(idB, 1);
          await sendCommand(CMD.LAUNCH_APP, pl);
          log(`Launched '${id}' into PSRAM`);
          setTimeout(() => refreshAll().catch(() => {}), 250);
        } catch (e) {
          log(`Launch failed: ${e.message}`);
        }
      });
    });

    tbody.querySelectorAll("[data-del]").forEach((btn) => {
      btn.addEventListener("click", async () => {
        const id = btn.dataset.del;
        const isSd = btn.dataset.src === "SD" ? 1 : 0;
        if (!confirm(`Delete cartridge '${id}' from ${isSd ? "/sd" : "/flash"}?`)) return;
        try {
          const idB = enc.encode(id);
          const pl = new Uint8Array(2 + idB.length);
          pl[0] = isSd;
          pl[1] = idB.length;
          pl.set(idB, 2);
          await sendCommand(CMD.DELETE_APP, pl);
          log(`Deleted '${id}'`);
          await refreshAll();
        } catch (e) {
          log(`Delete failed: ${e.message}`);
        }
      });
    });
  }

  function escapeHtml(s) {
    return String(s).replace(/[&<>"']/g, (c) => (
      { "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" }[c]
    ));
  }

  async function uploadSingleFile(targetSd, appId, filename, bytes) {
    const idB = enc.encode(appId);
    const fnB = enc.encode(filename);
    const beginPl = new Uint8Array(3 + idB.length + fnB.length);
    beginPl[0] = targetSd ? 1 : 0;
    beginPl[1] = idB.length;
    beginPl.set(idB, 2);
    beginPl[2 + idB.length] = fnB.length;
    beginPl.set(fnB, 3 + idB.length);

    await sendCommand(CMD.UPLOAD_BEGIN, beginPl);
    const CHUNK = 1024;
    for (let off = 0; off < bytes.length; off += CHUNK) {
      const slice = bytes.subarray(off, Math.min(bytes.length, off + CHUNK));
      await sendCommand(CMD.UPLOAD_CHUNK, slice);
      const pct = Math.min(100, Math.round(((off + slice.length) / bytes.length) * 100));
      $("uploadStatus").textContent = `Uploading ${appId}/${filename}: ${pct}%`;
    }
    await sendCommand(CMD.UPLOAD_END, new Uint8Array([1]));
  }

  async function handleFiles(fileList) {
    if (!device) {
      $("uploadStatus").textContent = "Connect StickS3 first!";
      return;
    }
    const files = Array.from(fileList);
    const wasmFile = files.find((f) => f.name.endsWith(".wasm"));
    const manifestFile = files.find((f) => f.name.endsWith(".json"));
    if (!wasmFile) {
      $("uploadStatus").textContent = "Please drop at least one .wasm file.";
      return;
    }

    const baseId = ($("appIdInput").value.trim() || wasmFile.name.replace(/\.wasm$/i, ""))
      .toLowerCase().replace(/[^a-z0-9_-]/g, "_").slice(0, 28);
    const dispName = $("appNameInput").value.trim() || baseId;
    const targetSd = $("targetSelect").value === "sd";

    try {
      const wasmBytes = new Uint8Array(await wasmFile.arrayBuffer());
      let manifestBytes;
      if (manifestFile) {
        manifestBytes = new Uint8Array(await manifestFile.arrayBuffer());
      } else {
        const autoMan = JSON.stringify({
          id: baseId,
          name: dispName,
          version: "0.1.0",
          profile: "minimal",
          permissions: ["gfx", "imu", "vfs"],
        });
        manifestBytes = enc.encode(autoMan);
      }

      log(`Installing '${baseId}' (${wasmBytes.length} B) -> ${targetSd ? "/sd" : "/flash"}...`);
      await uploadSingleFile(targetSd, baseId, "manifest.json", manifestBytes);
      await uploadSingleFile(targetSd, baseId, "app.wasm", wasmBytes);
      $("uploadStatus").textContent = `Installed '${baseId}' cleanly!`;
      log(`Installed '${baseId}' successfully.`);
      await refreshAll();
    } catch (e) {
      $("uploadStatus").textContent = `Install error: ${e.message}`;
      log(`Install error: ${e.message}`);
    }
  }

  async function captureScreenshot(silent = false) {
    if (!device) return;
    try {
      if (!silent) log("Capturing 240x135 RGB565 framebuffer...");
      const raw = await sendCommand(CMD.SCREENSHOT);
      if (raw.length !== 240 * 135 * 2) {
        throw new Error(`Unexpected framebuffer size: ${raw.length}`);
      }
      const canvas = $("screenCanvas");
      const ctx = canvas.getContext("2d");
      const img = ctx.createImageData(240, 135);
      const dv = new DataView(raw.buffer, raw.byteOffset, raw.byteLength);
      for (let i = 0; i < 240 * 135; i++) {
        const px = dv.getUint16(i * 2, true);
        const r = ((px >> 11) & 0x1F) * 255 / 31;
        const g = ((px >> 5) & 0x3F) * 255 / 63;
        const b = (px & 0x1F) * 255 / 31;
        img.data[i * 4 + 0] = r;
        img.data[i * 4 + 1] = g;
        img.data[i * 4 + 2] = b;
        img.data[i * 4 + 3] = 255;
      }
      ctx.putImageData(img, 0, 0);
      if (!silent) log("Screenshot updated.");
    } catch (e) {
      if (!silent) log(`Screenshot failed: ${e.message}`);
    }
  }

  async function connect() {
    try {
      if (isAndroidBridge) {
        await callAndroidAsync((id) => window.StickOSAndroid.connectS3(id));
        androidS3Connected = true;
        device = { android: true };
      } else {
        device = await navigator.usb.requestDevice({
          filters: [{ vendorId: USB_VID, productId: USB_PID_STUDIO }],
        });
        await device.open();
        if (device.configuration === null) {
          await device.selectConfiguration(1);
        }
        await device.claimInterface(VENDOR_IFACE);
      }
      setConnectedUI(true);
      const pong = dec.decode(await sendCommand(CMD.PING));
      log(`Connected to StickS3: ${pong}`);
      await refreshAll();
      pollTimer = setInterval(() => {
        if (device && !busy) refreshAll().catch(() => {});
      }, 3000);
    } catch (e) {
      log(`Connect error: ${e.message}`);
      androidS3Connected = false;
      device = null;
      setConnectedUI(false);
    }
  }

  async function disconnect() {
    if (pollTimer) { clearInterval(pollTimer); pollTimer = null; }
    if (isAndroidBridge && androidS3Connected) {
      try { window.StickOSAndroid.disconnectS3(); } catch {}
      androidS3Connected = false;
      device = null;
    } else if (device) {
      try { await device.close(); } catch {}
      device = null;
    }
    setConnectedUI(false);
    log("Disconnected.");
  }

  // Init listeners
  if (!isAndroidBridge && !("usb" in navigator)) {
    $("browserWarn").classList.remove("hidden");
    $("btnConnect").disabled = true;
  } else if ("usb" in navigator) {
    navigator.usb.addEventListener("disconnect", (ev) => {
      if (device && ev.device === device) {
        log("StickS3 USB disconnected.");
        disconnect();
      }
    });
  }
  if (isAndroidBridge) {
    log("StickOS Studio Android APK mode ready (Native USB-C OTG for StickS3 & Plus2).");
  }

  $("btnConnect").addEventListener("click", connect);
  $("btnDisconnect").addEventListener("click", disconnect);
  if ($("btnSavePng")) {
    $("btnSavePng").addEventListener("click", () => {
      const a = document.createElement("a");
      a.download = "stickos-screen.png";
      a.href = $("screenCanvas").toDataURL("image/png");
      a.click();
      log("Saved 240x135 screen mirror as stickos-screen.png");
    });
  }
  if ($("dataPreset")) {
    const DATA_PRESETS = {
      badusb: ["badusb_pad", "custom.txt", "REM StickOS DuckyScript\nSTRING Hello from StickOS Studio v2.2!\nDELAY 250\nENTER"],
      totp:   ["totp_vault", "seeds.txt",  "GitHub:JBSWY3DPEHPK3PXP\nHomeLab:GEZDGNBVGY3TQOJQ"],
      qr:     ["qr_wallet",  "text.txt",   "https://github.com"],
      badge:  ["pixel_badge","name.txt",   "STICKOS PRO"],
      md:     ["md_viewer",  "notes.md",   "# Field Checklist\n- Check Hat2 3V3\n- Verify EXT_5V OFF\n- Test StickLink"],
      vault:  ["usb_vault",  "vault.txt",  "SSH Lab:ssh admin@192.168.1.10\nWiFi Pass:MyLabPassword2026"],
      smart:  ["smart_remote","config.txt","WOL=AA:BB:CC:DD:EE:FF\nURL1=http://192.168.1.50/win&T=2\nURL2=http://192.168.1.10:8123/api/webhook/stickos"],
      lan:    ["lan_scanner","config.txt", "TARGET=192.168.1.1"],
    };
    $("dataPreset").addEventListener("change", () => {
      const p = DATA_PRESETS[$("dataPreset").value];
      if (!p) return;
      $("dataAppId").value = p[0];
      $("dataFileName").value = p[1];
      $("dataContent").value = p[2];
    });
  }
  $("btnBootloader").addEventListener("click", async () => {
    if (!confirm("Reboot M5StickS3 into ROM Download Mode for flashing?")) return;
    try {
      stopLiveMirror();
      await sendCommand(CMD.REBOOT_BOOT);
      log("Device rebooting into ROM Download Mode...");
      await disconnect();
    } catch (e) {
      log(`Bootloader reboot error: ${e.message}`);
    }
  });
  $("btnRefresh").addEventListener("click", () => refreshAll().catch((e) => log(e.message)));
  $("btnShot").addEventListener("click", () => captureScreenshot(false));
  $("btnLive").addEventListener("click", () => {
    if (liveTimer) {
      stopLiveMirror();
      log("Live Mirror stopped.");
    } else {
      $("btnLive").textContent = "Live: ON";
      log("Live Mirror streaming (~2.5 fps)...");
      captureScreenshot(true);
      liveTimer = setInterval(() => {
        if (device && !busy) captureScreenshot(true);
      }, 420);
    }
  });
  if ($("btnSaveWifi")) {
    $("btnSaveWifi").addEventListener("click", async () => {
      if (!device) return;
      const ssid = $("wifiSsid").value.trim();
      const pass = $("wifiPass").value;
      try {
        const sB = enc.encode(ssid);
        const pB = enc.encode(pass);
        if (sB.length > 34 || pB.length > 66) throw new Error("SSID/Password too long");
        const pl = new Uint8Array(2 + sB.length + pB.length);
        pl[0] = sB.length;
        pl.set(sB, 1);
        pl[1 + sB.length] = pB.length;
        pl.set(pB, 2 + sB.length);
        await sendCommand(CMD.SET_WIFI, pl);
        $("wifiStatus").textContent = ssid
          ? `Saved global Wi-Fi "${ssid}" to StickS3 NVS!`
          : "Cleared saved Wi-Fi credentials on StickS3.";
        log(`Saved global Wi-Fi SSID='${ssid}' to StickS3 NVS.`);
      } catch (e) {
        $("wifiStatus").textContent = `Save failed: ${e.message}`;
        log(`Wi-Fi save failed: ${e.message}`);
      }
    });
  }
  $("btnPushData").addEventListener("click", async () => {
    if (!device) return;
    const appId = $("dataAppId").value.trim();
    const fname = $("dataFileName").value.trim();
    const text  = $("dataContent").value;
    if (!appId || !fname) {
      $("dataStatus").textContent = "Enter both app_id and filename.";
      return;
    }
    try {
      const idB = enc.encode(appId);
      const fnB = enc.encode(fname);
      const dtB = enc.encode(text);
      if (2 + idB.length + fnB.length + dtB.length > 4000) {
        throw new Error("File too large for single push (max ~3.9 KB)");
      }
      const pl = new Uint8Array(2 + idB.length + fnB.length + dtB.length);
      pl[0] = idB.length;
      pl.set(idB, 1);
      pl[1 + idB.length] = fnB.length;
      pl.set(fnB, 2 + idB.length);
      pl.set(dtB, 2 + idB.length + fnB.length);
      await sendCommand(CMD.WRITE_DATA, pl);
      $("dataStatus").textContent = `Saved /flash/data/${appId}/${fname} (${dtB.length} B)!`;
      log(`Pushed ${dtB.length} B -> /flash/data/${appId}/${fname}`);
    } catch (e) {
      $("dataStatus").textContent = `Push failed: ${e.message}`;
      log(`Data push failed: ${e.message}`);
    }
  });
  $("btnRotate").addEventListener("click", async () => {
    try {
      const nextRot = curRot === 1 ? 3 : 1;
      await sendCommand(CMD.SET_ROTATION, new Uint8Array([nextRot]));
      curRot = nextRot;
      log(`Rotated display to rot=${nextRot}`);
      setTimeout(captureScreenshot, 150);
    } catch (e) {
      log(`Rotate failed: ${e.message}`);
    }
  });
  $("btnClearLog").addEventListener("click", () => { $("logOut").textContent = ""; });

  const dz = $("dropZone");
  const fi = $("fileInput");
  dz.addEventListener("click", () => fi.click());
  fi.addEventListener("change", (e) => { handleFiles(e.target.files); e.target.value = ""; });
  dz.addEventListener("dragover", (e) => { e.preventDefault(); dz.classList.add("dragover"); });
  dz.addEventListener("dragleave", () => dz.classList.remove("dragover"));
  dz.addEventListener("drop", (e) => {
    e.preventDefault();
    dz.classList.remove("dragover");
    handleFiles(e.dataTransfer.files);
  });

  // --- StickOS Studio v1.0: Tabs, Community Catalog & PC Simulator ---
  let catalogApps = [];
  let activeCatFilter = "All";
  let catSearchQuery = "";

  function switchTab(name) {
    document.querySelectorAll(".tab-btn").forEach((b) => {
      b.classList.toggle("active", b.dataset.tab === name);
    });
    document.querySelectorAll(".tab-pane").forEach((p) => {
      p.classList.toggle("hidden", p.id !== `tab-${name}`);
    });
  }

  document.querySelectorAll(".tab-btn").forEach((btn) => {
    btn.addEventListener("click", () => switchTab(btn.dataset.tab));
  });

  async function installCatalogApp(app) {
    if (!device) {
      alert("Connect your M5StickS3 over WebUSB first (top-right button) to install cartridges!");
      return;
    }
    try {
      log(`Fetching '${app.name}' (${app.wasm_url})...`);
      const resp = await fetch(app.wasm_url);
      if (!resp.ok) throw new Error(`HTTP ${resp.status}`);
      const wasmBytes = new Uint8Array(await resp.arrayBuffer());
      const manifestBytes = enc.encode(JSON.stringify({
        id: app.id,
        name: app.name,
        version: app.version,
        profile: app.profile || "minimal",
        permissions: ["gfx", "imu", "vfs", "audio"],
      }));
      const targetSd = $("targetSelect").value === "sd";
      await uploadSingleFile(targetSd, app.id, "manifest.json", manifestBytes);
      await uploadSingleFile(targetSd, app.id, "app.wasm", wasmBytes);
      log(`Installed '${app.name}' -> ${targetSd ? "/sd" : "/flash"}!`);
      await refreshAll();
      // Auto-launch into PSRAM on StickS3!
      const idB = enc.encode(app.id);
      const pl = new Uint8Array(1 + idB.length);
      pl[0] = idB.length;
      pl.set(idB, 1);
      await sendCommand(CMD.LAUNCH_APP, pl);
      log(`Auto-launched '${app.id}' on M5StickS3!`);
    } catch (e) {
      log(`Catalog install failed: ${e.message}`);
    }
  }

  async function runInSimulator(app) {
    try {
      switchTab("simulator");
      const resp = await fetch(app.wasm_url);
      if (!resp.ok) throw new Error(`HTTP ${resp.status}`);
      const bytes = await resp.arrayBuffer();
      await window.StickOSSim.loadBytes(bytes, app.id);
      if ($("simActiveBadge")) {
        $("simActiveBadge").textContent = app.name;
        $("simActiveBadge").className = "badge badge-on";
      }
    } catch (e) {
      log(`Simulator load error: ${e.message}`);
    }
  }

  function renderCatalog() {
    const grid = $("catalogGrid");
    const q = catSearchQuery.trim().toLowerCase();
    const list = catalogApps.filter((a) => {
      const catOk = activeCatFilter === "All" || a.category === activeCatFilter;
      const qOk = !q || a.name.toLowerCase().includes(q) ||
                  a.id.toLowerCase().includes(q) ||
                  a.description.toLowerCase().includes(q) ||
                  a.category.toLowerCase().includes(q);
      return catOk && qOk;
    });
    if (!list.length) {
      grid.innerHTML = `<p class="empty">No cartridges match "${escapeHtml(catSearchQuery || activeCatFilter)}".</p>`;
      return;
    }
    grid.innerHTML = "";
    for (const app of list) {
      const card = document.createElement("div");
      card.className = "cat-card";
      card.innerHTML = `
        <div>
          <div class="cat-meta">
            <span class="tag tag-b">${escapeHtml(app.category)}</span>
            <span style="color:var(--muted)">v${escapeHtml(app.version)}</span>
          </div>
          <h3 style="margin-top:8px">${escapeHtml(app.name)}</h3>
          <p style="margin-top:4px">${escapeHtml(app.description)}</p>
        </div>
        <div class="cat-actions">
          <button class="btn btn-sm" data-sim="${escapeHtml(app.id)}">Try in Simulator</button>
          <button class="btn btn-sm btn-primary" data-inst="${escapeHtml(app.id)}">Install S3</button>
          <button class="btn btn-sm" data-inst-p2="${escapeHtml(app.id)}">Install Plus2</button>
        </div>
      `;
      card.querySelector("[data-sim]").addEventListener("click", () => runInSimulator(app));
      card.querySelector("[data-inst]").addEventListener("click", () => installCatalogApp(app));
      card.querySelector("[data-inst-p2]").addEventListener("click", () => installCatalogAppToPlus2(app));
      grid.appendChild(card);
    }
  }

  async function loadCatalog() {
    try {
      const resp = await fetch("catalog/catalog.json");
      if (!resp.ok) throw new Error(`HTTP ${resp.status}`);
      catalogApps = await resp.json();
      $("catBadge").textContent = String(catalogApps.length);
      renderCatalog();

      const sel = $("simPresetSelect");
      sel.innerHTML = "";
      for (const app of catalogApps) {
        const opt = document.createElement("option");
        opt.value = app.id;
        opt.textContent = `${app.name} (${app.category})`;
        sel.appendChild(opt);
      }
    } catch (e) {
      log(`Catalog load error: ${e.message}`);
    }
  }

  document.querySelectorAll("#catFilters .filter-pill").forEach((pill) => {
    pill.addEventListener("click", () => {
      activeCatFilter = pill.dataset.cat;
      document.querySelectorAll("#catFilters .filter-pill").forEach((p) =>
        p.classList.toggle("active", p === pill)
      );
      renderCatalog();
    });
  });
  if ($("catSearch")) {
    $("catSearch").addEventListener("input", () => {
      catSearchQuery = $("catSearch").value;
      renderCatalog();
    });
  }

  // Simulator wiring
  window.StickOSSim.attach($("simCanvas"), log);

  const syncImu = () => {
    const p = Number($("simPitch").value);
    const r = Number($("simRoll").value);
    const fd = $("simFaceDown").checked;
    $("lblPitch").textContent = `${p}°`;
    $("lblRoll").textContent = `${r}°`;
    window.StickOSSim.setImu(p, r, fd);
  };
  $("simPitch").addEventListener("input", syncImu);
  $("simRoll").addEventListener("input", syncImu);
  $("simFaceDown").addEventListener("change", syncImu);
  if ($("simResetImu")) {
    $("simResetImu").addEventListener("click", () => {
      $("simPitch").value = "0";
      $("simRoll").value = "0";
      $("simFaceDown").checked = false;
      syncImu();
    });
  }
  $("simTone").addEventListener("input", () => {
    const hz = Number($("simTone").value);
    $("lblTone").textContent = `${hz} Hz`;
    window.StickOSSim.setSimToneHz(hz);
  });

  const KEY1_CLICK = 1 << 2, KEY2_CLICK = 1 << 3, KEY1_LONG = 1 << 4;
  $("simBtnA").addEventListener("click", () => window.StickOSSim.pressKey(KEY1_CLICK));
  $("simActA").addEventListener("click", () => window.StickOSSim.pressKey(KEY1_CLICK));
  $("simActHoldA").addEventListener("click", () => window.StickOSSim.pressKey(KEY1_LONG));
  $("simActB").addEventListener("click", () => window.StickOSSim.pressKey(KEY2_CLICK));
  $("simShake").addEventListener("click", () => window.StickOSSim.triggerShake());
  $("simFlick").addEventListener("click", () => window.StickOSSim.triggerFlick());

  $("btnSimLoadPreset").addEventListener("click", () => {
    const id = $("simPresetSelect").value;
    const app = catalogApps.find((a) => a.id === id);
    if (app) runInSimulator(app);
  });
  $("btnSimUpload").addEventListener("click", () => $("simFileInput").click());
  $("simFileInput").addEventListener("change", async (e) => {
    const f = e.target.files[0];
    if (!f) return;
    try {
      const bytes = await f.arrayBuffer();
      const id = f.name.replace(/\.wasm$/i, "");
      await window.StickOSSim.loadBytes(bytes, id);
      if ($("simActiveBadge")) {
        $("simActiveBadge").textContent = id;
        $("simActiveBadge").className = "badge badge-on";
      }
    } catch (err) {
      log(`Simulator error: ${err.message}`);
    } finally {
      e.target.value = "";
    }
  });
  $("btnSimStop").addEventListener("click", () => {
    window.StickOSSim.stop();
    if ($("simActiveBadge")) {
      $("simActiveBadge").textContent = "Idle";
      $("simActiveBadge").className = "badge";
    }
    log("Simulator stopped.");
  });

  // Keyboard shortcuts when Simulator tab is visible
  window.addEventListener("keydown", (e) => {
    if ($("tab-simulator").classList.contains("hidden")) return;
    if (e.target && (e.target.tagName === "INPUT" || e.target.tagName === "TEXTAREA")) return;
    if (e.key === "a" || e.key === "A") {
      window.StickOSSim.pressKey(e.shiftKey ? KEY1_LONG : KEY1_CLICK);
    } else if (e.key === "b" || e.key === "B") {
      window.StickOSSim.pressKey(KEY2_CLICK);
    } else if (e.key === "ArrowLeft") {
      $("simRoll").value = String(Math.max(-60, Number($("simRoll").value) - 10));
      syncImu(); e.preventDefault();
    } else if (e.key === "ArrowRight") {
      $("simRoll").value = String(Math.min(60, Number($("simRoll").value) + 10));
      syncImu(); e.preventDefault();
    } else if (e.key === "ArrowUp") {
      $("simPitch").value = String(Math.max(-60, Number($("simPitch").value) - 10));
      syncImu(); e.preventDefault();
    } else if (e.key === "ArrowDown") {
      $("simPitch").value = String(Math.min(60, Number($("simPitch").value) + 10));
      syncImu(); e.preventDefault();
    }
  });

  loadCatalog();

  // --- Pro Tools: Logic Analyzer Protocol Decoder (UART / I2C / SPI) ---
  let logicSamples = new Uint8Array(256);

  function synthSampleTrace(proto) {
    const out = new Uint8Array(256);
    out.fill(0xFF);
    if (proto === "uart") {
      // Encode ASCII "StickOS!" at 4 samples/bit on G1 (bit 0)
      const msg = "StickOS!";
      let p = 8;
      for (const ch of msg) {
        const b = ch.charCodeAt(0);
        const bits = [0]; // start bit
        for (let i = 0; i < 8; i++) bits.push((b >> i) & 1);
        bits.push(1); // stop bit
        for (const bit of bits) {
          for (let k = 0; k < 3 && p < 256; k++, p++) {
            out[p] = bit ? 0x01 : 0x00;
          }
        }
      }
    } else if (proto === "i2c") {
      // Synthesize I2C START, 0x68<<1 (Write), ACK, 0x00 (WHO_AM_I), ACK, STOP on G1=SDA G2=SCL
      const bytes = [0xD0, 0x00, 0x24];
      let p = 8;
      // START: SDA falls while SCL high
      out[p++] = 3; out[p++] = 3; out[p++] = 2; out[p++] = 0;
      for (const byte of bytes) {
        for (let i = 7; i >= 0; i--) {
          const sda = (byte >> i) & 1;
          out[p++] = sda; out[p++] = sda | 2; out[p++] = sda | 2; out[p++] = sda;
        }
        // ACK (SDA=0)
        out[p++] = 0; out[p++] = 2; out[p++] = 2; out[p++] = 0;
      }
      // STOP: SDA rises while SCL high
      out[p++] = 0; out[p++] = 2; out[p++] = 3; out[p++] = 3;
    } else {
      // SPI Mode 0 on G1=SCK (bit0), G2=MOSI (bit1) sending JEDEC 0x9F 0xEF 0x40 0x17
      const bytes = [0x9F, 0xEF, 0x40, 0x17];
      let p = 10;
      for (const byte of bytes) {
        for (let i = 7; i >= 0; i--) {
          const mosi = ((byte >> i) & 1) << 1;
          out[p++] = mosi;
          out[p++] = mosi | 1;
          out[p++] = mosi | 1;
          out[p++] = mosi;
        }
        p += 4;
      }
    }
    logicSamples = out;
    drawLogicCanvas();
    decodeLogicTrace();
  }

  function drawLogicCanvas() {
    const c = $("logicCanvas");
    if (!c) return;
    const g = c.getContext("2d");
    g.fillStyle = "#05080e";
    g.fillRect(0, 0, c.width, c.height);
    const cols = ["#22d3ee", "#34d399", "#fbbf24", "#fb923c", "#e879f9", "#f87171", "#60a5fa", "#a3e635"];
    for (let ch = 0; ch < 8; ch++) {
      const yBase = 10 + ch * 20;
      g.fillStyle = "#94a3b8";
      g.font = "11px monospace";
      g.fillText(`G${ch + 1}`, 6, yBase + 11);
      g.strokeStyle = cols[ch];
      g.lineWidth = 1.5;
      g.beginPath();
      for (let i = 0; i < logicSamples.length; i++) {
        const x = 32 + (i * (c.width - 42)) / logicSamples.length;
        const hi = (logicSamples[i] >> ch) & 1;
        const y = hi ? (yBase + 2) : (yBase + 14);
        if (i === 0) g.moveTo(x, y);
        else {
          const prevHi = (logicSamples[i - 1] >> ch) & 1;
          if (hi !== prevHi) g.lineTo(x, prevHi ? (yBase + 2) : (yBase + 14));
          g.lineTo(x, y);
        }
      }
      g.stroke();
    }
  }

  function decodeLogicTrace() {
    const proto = $("logicProto").value;
    const outEl = $("logicDecodeOut");
    if (proto === "uart") {
      // Decode 8N1 UART on G1 (bit 0) assuming 3 samples/bit
      const decoded = [];
      let i = 0;
      while (i < logicSamples.length - 30) {
        if ((logicSamples[i] & 1) === 0) {
          let val = 0;
          for (let b = 0; b < 8; b++) {
            const sampleIdx = i + 4 + b * 3;
            if (sampleIdx < logicSamples.length && (logicSamples[sampleIdx] & 1)) val |= (1 << b);
          }
          decoded.push(val);
          i += 30;
        } else {
          i++;
        }
      }
      const hex = decoded.map((b) => "0x" + b.toString(16).toUpperCase().padStart(2, "0")).join(" ");
      const txt = decoded.map((b) => (b >= 32 && b <= 126) ? String.fromCharCode(b) : ".").join("");
      outEl.textContent = `UART 8N1 (G1) — ${decoded.length} bytes\nASCII: "${txt}"\nHEX  : ${hex}`;
    } else if (proto === "i2c") {
      // Sample SDA (bit0) on rising edge of SCL (bit1)
      const bits = [];
      for (let i = 1; i < logicSamples.length; i++) {
        if (((logicSamples[i - 1] & 2) === 0) && ((logicSamples[i] & 2) !== 0)) {
          bits.push(logicSamples[i] & 1);
        }
      }
      const frames = [];
      for (let k = 0; k + 8 < bits.length; k += 9) {
        let v = 0;
        for (let b = 0; b < 8; b++) v = (v << 1) | bits[k + b];
        const ack = bits[k + 8] === 0 ? "ACK" : "NACK";
        frames.push(`0x${v.toString(16).toUpperCase().padStart(2, "0")}(${ack})`);
      }
      outEl.textContent = `I2C Decode (G1=SDA, G2=SCL): START -> ${frames.join(" -> ")} -> STOP`;
    } else {
      // SPI Mode 0: sample MOSI (bit1) on rising edge of SCK (bit0)
      const bits = [];
      for (let i = 1; i < logicSamples.length; i++) {
        if (((logicSamples[i - 1] & 1) === 0) && ((logicSamples[i] & 1) !== 0)) {
          bits.push((logicSamples[i] >> 1) & 1);
        }
      }
      const bytes = [];
      for (let k = 0; k + 7 < bits.length; k += 8) {
        let v = 0;
        for (let b = 0; b < 8; b++) v = (v << 1) | bits[k + b];
        bytes.push("0x" + v.toString(16).toUpperCase().padStart(2, "0"));
      }
      outEl.textContent = `SPI Mode 0 (G1=SCK, G2=MOSI) — ${bytes.length} bytes: ${bytes.join(" ")}`;
    }
  }

  if ($("btnGenTrace")) {
    $("btnGenTrace").addEventListener("click", () => synthSampleTrace($("logicProto").value));
    $("btnDecodeTrace").addEventListener("click", decodeLogicTrace);
    $("logicProto").addEventListener("change", () => synthSampleTrace($("logicProto").value));
  }
  if ($("btnPullLogic")) {
    $("btnPullLogic").addEventListener("click", async () => {
      if (!device) return;
      try {
        $("logicDecodeOut").textContent = "Capturing 512 live Hat2 G1-G8 samples from StickS3...";
        const data = await sendCommand(CMD.LOGIC_DUMP);
        if (data.length >= 12) {
          const dv = new DataView(data.buffer, data.byteOffset, data.byteLength);
          const rate = dv.getUint32(0, true);
          const cnt  = dv.getUint32(4, true);
          logicSamples = data.subarray(8, 8 + Math.min(cnt, data.length - 8));
          drawLogicCanvas();
          decodeLogicTrace();
          $("logicDecodeOut").textContent = `[LIVE WebUSB @ ${(rate/1000).toFixed(0)} kHz, ${logicSamples.length} samples]\n` + $("logicDecodeOut").textContent;
          log(`Pulled ${logicSamples.length} live Hat2 logic samples @ ${rate} Hz`);
        }
      } catch (e) {
        $("logicDecodeOut").textContent = `Live pull failed: ${e.message}`;
      }
    });
  }
  if ($("btnPushMacros")) {
    $("btnPushMacros").addEventListener("click", async () => {
      if (!device) return;
      try {
        const idB = enc.encode("macro_engine");
        const fnB = enc.encode("rules.txt");
        const txt = enc.encode($("macroRulesInput").value);
        const pl = new Uint8Array(2 + idB.length + fnB.length + txt.length);
        pl[0] = idB.length; pl.set(idB, 1);
        pl[1 + idB.length] = fnB.length; pl.set(fnB, 2 + idB.length);
        pl.set(txt, 2 + idB.length + fnB.length);
        await sendCommand(CMD.WRITE_DATA, pl);
        $("macroPushStatus").textContent = `Pushed ${txt.length} bytes -> /flash/data/macro_engine/rules.txt!`;
        log("Pushed Visual Macro Rules -> macro_engine/rules.txt");
      } catch (e) {
        $("macroPushStatus").textContent = `Push failed: ${e.message}`;
      }
    });
  }

  // --- Pro Tools: Flipper Zero .ir File Importer -> ir_cloner/slots_v2.bin ---
  let parsedFlipperSlots = [];

  function parseFlipperIr(text) {
    const blocks = text.split("#");
    const slots = [];
    for (const blk of blocks) {
      const nm = (blk.match(/name:\s*(.+)/i) || [])[1]?.trim();
      const proto = (blk.match(/protocol:\s*(.+)/i) || [])[1]?.trim();
      const addrM = (blk.match(/address:\s*([0-9A-Fa-f]{2})\s+([0-9A-Fa-f]{2})/i) || []);
      const cmdM  = (blk.match(/command:\s*([0-9A-Fa-f]{2})/i) || []);
      if (nm && proto && proto.toUpperCase().startsWith("NEC") && addrM.length >= 3 && cmdM.length >= 2) {
        const addr = parseInt(addrM[1], 16) | (parseInt(addrM[2], 16) << 8);
        const cmd  = parseInt(cmdM[1], 16);
        slots.push({ name: nm, proto: 1, addr, cmd });
      }
    }
    parsedFlipperSlots = slots.slice(0, 5);
    const summary = parsedFlipperSlots.map((s, i) =>
      `S${i + 1}:${s.name}(0x${s.addr.toString(16).padStart(2,"0")}/0x${s.cmd.toString(16).padStart(2,"0")})`
    ).join("  ");
    $("irImportStatus").textContent = parsedFlipperSlots.length
      ? `Parsed ${parsedFlipperSlots.length} NEC button(s): ${summary}`
      : "No NEC parsed blocks found in .ir text.";
    return parsedFlipperSlots;
  }

  if ($("btnParseIr")) {
    if ($("btnLoadIrFile") && $("irFileInput")) {
      $("btnLoadIrFile").addEventListener("click", () => $("irFileInput").click());
      $("irFileInput").addEventListener("change", async (e) => {
        const f = e.target.files[0];
        if (!f) return;
        $("flipperIrInput").value = await f.text();
        parseFlipperIr($("flipperIrInput").value);
        e.target.value = "";
      });
      $("flipperIrInput").addEventListener("dragover", (e) => e.preventDefault());
      $("flipperIrInput").addEventListener("drop", async (e) => {
        e.preventDefault();
        const f = e.dataTransfer.files[0];
        if (!f) return;
        $("flipperIrInput").value = await f.text();
        parseFlipperIr($("flipperIrInput").value);
      });
    }
    $("btnParseIr").addEventListener("click", () => parseFlipperIr($("flipperIrInput").value));
    $("btnPushIr").addEventListener("click", async () => {
      const slots = parseFlipperIr($("flipperIrInput").value);
      if (!slots.length || !device) return;
      // Pack 5 x 8-byte ir_slot_t structs matching ir_cloner.c slots_v2.bin!
      const bin = new Uint8Array(5 * 8);
      const dv = new DataView(bin.buffer);
      slots.forEach((s, i) => {
        const off = i * 8;
        bin[off + 0] = 1;       // valid
        bin[off + 1] = s.proto; // IR_PROTO_NEC = 1
        dv.setUint16(off + 2, s.addr, true);
        dv.setUint16(off + 4, s.cmd, true);
        dv.setUint16(off + 6, 0, true);
      });
      try {
        const idB = enc.encode("ir_cloner");
        const fnB = enc.encode("slots_v2.bin");
        const pl = new Uint8Array(2 + idB.length + fnB.length + bin.length);
        pl[0] = idB.length; pl.set(idB, 1);
        pl[1 + idB.length] = fnB.length; pl.set(fnB, 2 + idB.length);
        pl.set(bin, 2 + idB.length + fnB.length);
        await sendCommand(CMD.WRITE_DATA, pl);
        $("irImportStatus").textContent = `Pushed ${slots.length} Flipper .ir buttons into ir_cloner on StickS3!`;
        log(`Imported ${slots.length} Flipper .ir buttons -> /flash/data/ir_cloner/slots_v2.bin`);
      } catch (e) {
        $("irImportStatus").textContent = `Push failed: ${e.message}`;
      }
    });
  }

  // ==========================================================================
  // TAB 5: M5STICKC PLUS2 COMPANION MANAGER (WEBSERIAL @ 115200)
  // ==========================================================================
  let p2Port = null, p2Reader = null, p2Writer = null, p2ReadBuf = "";
  let p2PendingResolve = null, p2LastInfo = null;

  function setP2UI(on) {
    $("p2ConnPill").textContent = on ? "Connected (WebSerial)" : "Disconnected";
    $("p2ConnPill").className = `pill ${on ? "pill-on" : "pill-off"}`;
    $("p2NavBadge").textContent = on ? "ON" : "OFF";
    $("p2NavBadge").className = on ? "badge badge-on" : "badge";
    $("btnP2Connect").disabled = on;
    $("btnP2Disconnect").disabled = !on;
    $("btnP2Refresh").disabled = !on;
    $("btnP2SyncRtc").disabled = !on;
    $("btnP2Ping").disabled = !on;
    $("btnP2Home").disabled = !on;
    $("btnP2SaveApps").disabled = !on;
    $("btnP2SavePrefs").disabled = !on;
    $("btnP2UploadPack").disabled = !on;
    if ($("btnP2UploadWasm")) $("btnP2UploadWasm").disabled = !on;
    if ($("btnP2StopWasm"))   $("btnP2StopWasm").disabled = !on;
  }
  const setP2Status = (msg) => { if ($("p2Status")) $("p2Status").textContent = msg; };

  function bytesToB64(u8) {
    let bin = "";
    for (let i = 0; i < u8.length; i++) bin += String.fromCharCode(u8[i]);
    return btoa(bin);
  }

  async function p2UploadWasmBytes(id, displayName, wasmBytes, autoLaunch = true) {
    const safeId = id.replace(/[^a-zA-Z0-9_-]/g, "_").slice(0, 28) || "app";
    const nmB64  = bytesToB64(enc.encode((displayName || safeId).slice(0, 30)));
    setP2Status(`Uploading '${displayName || safeId}' (${wasmBytes.length} B)...`);
    const bResp = await p2SendCmd(`@WASM_BEGIN ${safeId} ${nmB64}`);
    if (!bResp || !bResp.ok) throw new Error("Plus2 rejected @WASM_BEGIN (needs Plus2 OS v3.0)");

    const CHUNK = 900;
    for (let off = 0; off < wasmBytes.length; off += CHUNK) {
      const slice = wasmBytes.subarray(off, Math.min(off + CHUNK, wasmBytes.length));
      const cResp = await p2SendCmd(`@WASM_CHUNK ${bytesToB64(slice)}`);
      if (!cResp || !cResp.ok) throw new Error(`Chunk failed at ${off} B`);
      const pct = Math.min(100, Math.round(((off + slice.length) * 100) / wasmBytes.length));
      setP2Status(`Uploading '${displayName || safeId}': ${pct}%...`);
    }
    let info = await p2SendCmd("@WASM_END");
    if (autoLaunch) {
      info = await p2SendCmd(`@WASM_RUN ${safeId}`);
    }
    renderP2Info(info);
    setP2Status(`Installed '${displayName || safeId}' (${wasmBytes.length} B) to Plus2!`);
    log(`[Plus2] Installed .wasm '${safeId}' (${wasmBytes.length} B)${autoLaunch ? " & launched in PSRAM!" : ""}`);
  }

  async function installCatalogAppToPlus2(app) {
    if (!p2Writer && !androidP2Connected) {
      alert("Connect your M5StickC Plus2 (OS v3.0) in the 'Plus2 Companion' tab first!");
      switchTab("plus2");
      return;
    }
    try {
      log(`[Plus2] Fetching '${app.name}' (${app.wasm_url})...`);
      const resp = await fetch(app.wasm_url);
      if (!resp.ok) throw new Error(`HTTP ${resp.status}`);
      const wasmBytes = new Uint8Array(await resp.arrayBuffer());
      await p2UploadWasmBytes(app.id, app.name, wasmBytes, true);
    } catch (e) {
      setP2Status(`Install err: ${e.message}`);
      log(`[Plus2] Catalog install failed: ${e.message}`);
    }
  }

  function handleP2SerialChunk(value) {
    p2ReadBuf += dec.decode(value, { stream: true });
    let nl;
    while ((nl = p2ReadBuf.indexOf("\n")) >= 0) {
      const line = p2ReadBuf.slice(0, nl).trim();
      p2ReadBuf = p2ReadBuf.slice(nl + 1);
      if (line.startsWith("<<<")) {
        try {
          const obj = JSON.parse(line.slice(3));
          if (p2PendingResolve) {
            const r = p2PendingResolve; p2PendingResolve = null; r(obj);
          }
        } catch (_) {}
      }
    }
  }

  async function p2ReadLoop() {
    try {
      while (p2Port && p2Reader) {
        const { value, done } = await p2Reader.read();
        if (done) break;
        if (value) handleP2SerialChunk(value);
      }
    } catch (e) {
      log(`[Plus2] Serial closed: ${e.message}`);
    }
  }

  async function p2SendCmd(cmdLine) {
    if (!p2Writer && !androidP2Connected) throw new Error("Plus2 not connected");
    const prom = new Promise((res, rej) => {
      p2PendingResolve = res;
      setTimeout(() => {
        if (p2PendingResolve === res) { p2PendingResolve = null; rej(new Error("Plus2 timeout")); }
      }, 2200);
    });
    if (isAndroidBridge && androidP2Connected) {
      window.StickOSAndroid.writeSerial("plus2", u8ToB64(enc.encode(cmdLine + "\n")));
    } else {
      await p2Writer.write(enc.encode(cmdLine + "\n"));
    }
    return prom;
  }

  function renderP2Info(info) {
    if (!info || !info.apps) return;
    p2LastInfo = info;
    $("p2Bat").textContent = `${info.battery_pct}% (${info.battery_mv} mV)`;
    $("p2NodeLbl").textContent = `Node: ${info.node} (${info.fw})`;
    $("p2Rtc").textContent = info.rtc_time || "—";
    $("p2Uptime").textContent = `Uptime: ${info.uptime_s}s`;
    $("p2Link").textContent = `RX:${info.rx_count}  TX:${info.tx_count} (${info.last_via})`;
    $("p2Hub").textContent = `Hub: ${info.last_hub}`;
    $("p2Fs").textContent = `${(info.fs_used / 1024).toFixed(1)} / ${(info.fs_total / 1024).toFixed(0)} KB`;
    const psramTxt = info.psram_total ? ` | PSRAM ${(info.psram_free / 1024).toFixed(0)}/${(info.psram_total / 1024).toFixed(0)} KB` : "";
    $("p2Heap").textContent = `Heap ${(info.free_heap / 1024).toFixed(1)} KB${psramTxt}`;

    const wlist = $("p2WasmList");
    if (wlist) {
      const wapps = info.wasm_apps || [];
      if (!wapps.length) {
        wlist.innerHTML = `<p class="empty">No .wasm cartridges installed on Plus2 yet. Click <strong>Install Local .wasm</strong> or install from the <strong>Community Catalog</strong>!</p>`;
      } else {
        wlist.innerHTML = "";
        for (const wa of wapps) {
          const isRun = info.wasm_running && info.wasm_active_id === wa.id;
          const card = document.createElement("div");
          card.style.cssText = "display:flex;justify-content:space-between;align-items:center;gap:8px;padding:7px 9px;background:#0d141d;border:1px solid var(--border);border-radius:7px;";
          card.innerHTML = `
            <div style="min-width:0;">
              <div style="font-size:0.84rem;font-weight:600;white-space:nowrap;overflow:hidden;text-overflow:ellipsis;">
                <span class="tag tag-b" style="margin-right:4px;">WSM</span>${escapeHtml(wa.name)}
                ${isRun ? `<span class="tag tag-a" style="margin-left:4px;">RUN</span>` : ""}
              </div>
              <div style="font-size:0.74rem;color:var(--muted);">${escapeHtml(wa.id)} &middot; ${(wa.size / 1024).toFixed(1)} KB</div>
            </div>
            <div class="btn-group" style="flex-shrink:0;">
              <button class="btn btn-xs btn-primary" data-wrun="${escapeHtml(wa.id)}">Run</button>
              <button class="btn btn-xs btn-danger" data-wdel="${escapeHtml(wa.id)}">Del</button>
            </div>
          `;
          card.querySelector("[data-wrun]").addEventListener("click", async () => {
            try {
              renderP2Info(await p2SendCmd(`@WASM_RUN ${wa.id}`));
              setP2Status(`Launched '${wa.name}' in Plus2 PSRAM!`);
            } catch (e) { setP2Status(`Run err: ${e.message}`); }
          });
          card.querySelector("[data-wdel]").addEventListener("click", async () => {
            try {
              renderP2Info(await p2SendCmd(`@WASM_DEL ${wa.id}`));
              setP2Status(`Removed '${wa.name}' from Plus2.`);
            } catch (e) { setP2Status(`Del err: ${e.message}`); }
          });
          wlist.appendChild(card);
        }
      }
    }

    $("p2NodeName").value = info.node || "StickC-Plus2";
    $("p2Rot").value = String(info.rotation || 1);
    $("p2Bri").value = String(info.brightness || 180);
    $("p2BriLbl").textContent = String(info.brightness || 180);
    $("p2Vol").value = String(info.volume ?? 150);
    $("p2VolLbl").textContent = String(info.volume ?? 150);

    const list = $("p2AppList");
    list.innerHTML = "";
    for (const a of info.apps) {
      const isSettings = a.id === info.apps.length - 1;
      const row = document.createElement("div");
      row.style.cssText = "display:flex;justify-content:space-between;align-items:center;padding:5px 8px;background:#0d141d;border:1px solid var(--border);border-radius:6px;";
      row.innerHTML = `
        <label style="display:flex;align-items:center;gap:8px;cursor:pointer;font-size:0.84rem;">
          <input type="checkbox" data-p2app="${a.id}" ${a.enabled ? "checked" : ""} ${isSettings ? "disabled" : ""} />
          <span>${escapeHtml(a.name)}</span>
          ${info.active_app === a.id ? `<span class="tag tag-a">OPEN</span>` : ""}
        </label>
        <button class="btn btn-xs" data-p2launch="${a.id}">Launch</button>
      `;
      row.querySelector("[data-p2launch]").addEventListener("click", async () => {
        try {
          const r = await p2SendCmd(`@LAUNCH ${a.id}`);
          renderP2Info(r);
          log(`[Plus2] Launched '${a.name}'`);
        } catch (e) { log(`[Plus2] Launch err: ${e.message}`); }
      });
      list.appendChild(row);
    }

    const plist = $("p2PackList");
    if (!info.packs || !info.packs.length) {
      plist.innerHTML = `<p class="empty">No custom packs in /packs/ yet.</p>`;
    } else {
      plist.innerHTML = "";
      for (const pk of info.packs) {
        const pr = document.createElement("div");
        pr.style.cssText = "display:flex;justify-content:space-between;align-items:center;padding:4px 8px;background:#0d141d;border:1px solid var(--border);border-radius:6px;font-size:0.8rem;";
        pr.innerHTML = `<span>${escapeHtml(pk.name)} (${pk.size} B)</span><button class="btn btn-xs btn-danger">Remove</button>`;
        pr.querySelector("button").addEventListener("click", async () => {
          try {
            const r = await p2SendCmd(`@PACK_DEL ${pk.name}`);
            renderP2Info(r);
            log(`[Plus2] Removed pack '${pk.name}'`);
          } catch (e) { log(`[Plus2] Del err: ${e.message}`); }
        });
        plist.appendChild(pr);
      }
    }
  }

  if ($("btnP2Connect")) {
    $("p2Bri").addEventListener("input", () => { $("p2BriLbl").textContent = $("p2Bri").value; });
    $("p2Vol").addEventListener("input", () => { $("p2VolLbl").textContent = $("p2Vol").value; });

    $("btnP2Connect").addEventListener("click", async () => {
      if (!isAndroidBridge && !("serial" in navigator)) { alert("WebSerial requires Chrome or Edge!"); return; }
      try {
        p2ReadBuf = "";
        if (isAndroidBridge) {
          await callAndroidAsync((id) => window.StickOSAndroid.connectSerial(id, "plus2", 115200));
          androidP2Connected = true;
        } else {
          p2Port = await navigator.serial.requestPort();
          await p2Port.open({ baudRate: 115200 });
          // Prevent CH9102 auto-reset toggling after open
          try { await p2Port.setSignals({ dataTerminalReady: false, requestToSend: false }); } catch (_) {}
          p2Writer = p2Port.writable.getWriter();
          p2Reader = p2Port.readable.getReader();
          p2ReadLoop();
        }
        setP2UI(true);
        log("[Plus2] Serial connected! Querying @INFO...");
        await new Promise((r) => setTimeout(r, 300));
        const info = await p2SendCmd("@INFO");
        renderP2Info(info);
        log(`[Plus2] Ready: ${info.node} (${info.fw}), Bat ${info.battery_pct}%`);
      } catch (e) {
        log(`[Plus2] Connect failed: ${e.message}`);
        androidP2Connected = false;
        setP2UI(false);
      }
    });

    $("btnP2Disconnect").addEventListener("click", async () => {
      try {
        if (isAndroidBridge && androidP2Connected) {
          window.StickOSAndroid.disconnectSerial("plus2");
          androidP2Connected = false;
        } else {
          if (p2Reader) { await p2Reader.cancel(); p2Reader.releaseLock(); p2Reader = null; }
          if (p2Writer) { p2Writer.releaseLock(); p2Writer = null; }
          if (p2Port)   { await p2Port.close(); p2Port = null; }
        }
      } catch (_) {}
      setP2UI(false);
      log("[Plus2] Disconnected.");
    });

    $("btnP2Refresh").addEventListener("click", async () => {
      try { renderP2Info(await p2SendCmd("@INFO")); } catch (e) { log(`[Plus2] ${e.message}`); }
    });
    $("btnP2Home").addEventListener("click", async () => {
      try { renderP2Info(await p2SendCmd("@LAUNCH -1")); } catch (e) { log(`[Plus2] ${e.message}`); }
    });
    $("btnP2Ping").addEventListener("click", async () => {
      try { await p2SendCmd("@BEEP"); renderP2Info(await p2SendCmd("@PING")); log("[Plus2] Sent Ping + Beep!"); }
      catch (e) { log(`[Plus2] ${e.message}`); }
    });
    $("btnP2SyncRtc").addEventListener("click", async () => {
      try {
        const ep = Math.floor(Date.now() / 1000);
        renderP2Info(await p2SendCmd(`@TIME ${ep}`));
        setP2Status("Synced BM8563 RTC & broadcast to StickS3!");
        log(`[Plus2] Synced BM8563 RTC -> epoch ${ep} & broadcast to StickS3!`);
      } catch (e) { setP2Status(`RTC sync err: ${e.message}`); log(`[Plus2] RTC sync err: ${e.message}`); }
    });
    $("btnP2SaveApps").addEventListener("click", async () => {
      let mask = 0;
      document.querySelectorAll("[data-p2app]").forEach((cb) => {
        if (cb.checked) mask |= (1 << Number(cb.dataset.p2app));
      });
      try {
        renderP2Info(await p2SendCmd(`@APPS ${mask}`));
        setP2Status("Saved Launcher apps to Plus2 NVS!");
        log(`[Plus2] Saved Launcher app mask 0x${mask.toString(16)}`);
      } catch (e) { setP2Status(`Save err: ${e.message}`); log(`[Plus2] Save apps err: ${e.message}`); }
    });
    $("btnP2SavePrefs").addEventListener("click", async () => {
      const rot = $("p2Rot").value, bri = $("p2Bri").value, vol = $("p2Vol").value;
      const nm = ($("p2NodeName").value || "StickC-Plus2").replace(/\s+/g, "-");
      try {
        renderP2Info(await p2SendCmd(`@PREF ${rot} ${bri} ${vol} ${nm}`));
        setP2Status(`Saved settings for '${nm}'!`);
        log(`[Plus2] Applied settings (rot=${rot} bri=${bri} vol=${vol} name=${nm})`);
      } catch (e) { setP2Status(`Pref err: ${e.message}`); log(`[Plus2] Pref err: ${e.message}`); }
    });
    $("btnP2UploadPack").addEventListener("click", () => $("p2PackFile").click());
    if ($("btnP2UploadWasm")) {
      $("btnP2UploadWasm").addEventListener("click", () => $("p2WasmFile").click());
      $("p2WasmFile").addEventListener("change", async (e) => {
        const f = e.target.files[0];
        if (!f) return;
        try {
          const bytes = new Uint8Array(await f.arrayBuffer());
          const id = f.name.replace(/\.wasm$/i, "");
          await p2UploadWasmBytes(id, id, bytes, true);
        } catch (err) { setP2Status(`Upload err: ${err.message}`); log(`[Plus2] Wasm upload err: ${err.message}`); }
        finally { e.target.value = ""; }
      });
    }
    if ($("btnP2StopWasm")) {
      $("btnP2StopWasm").addEventListener("click", async () => {
        try {
          renderP2Info(await p2SendCmd("@WASM_STOP"));
          setP2Status("Stopped active .wasm cartridge.");
        } catch (e) { setP2Status(`Stop err: ${e.message}`); }
      });
    }
    $("p2PackFile").addEventListener("change", async (e) => {
      const f = e.target.files[0];
      if (!f) return;
      if (f.size > 2800) { alert("Keep USB serial packs under 2.8 KB (or use Wi-Fi AP for larger files)."); e.target.value = ""; return; }
      try {
        const bytes = new Uint8Array(await f.arrayBuffer());
        let bin = "";
        for (let i = 0; i < bytes.length; i++) bin += String.fromCharCode(bytes[i]);
        const b64 = btoa(bin);
        const fn = f.name.replace(/[^a-zA-Z0-9._-]/g, "_");
        renderP2Info(await p2SendCmd(`@PACK_B64 ${fn} ${b64}`));
        setP2Status(`Uploaded '${fn}' (${bytes.length} B) to /packs/!`);
        log(`[Plus2] Uploaded pack '${fn}' (${bytes.length} B) -> /packs/`);
      } catch (err) { setP2Status(`Upload err: ${err.message}`); log(`[Plus2] Upload err: ${err.message}`); }
      finally { e.target.value = ""; }
    });
  }

  // ==========================================================================
  // TAB 6: OTHER ESP32 DEVICES & LAN FLEET MANAGER
  // ==========================================================================
  let espPort = null, espReader = null, espWriter = null;

  function setEspUI(on) {
    $("btnEspConnect").disabled = on;
    $("btnEspDisconnect").disabled = !on;
    $("btnEspReset").disabled = !on;
    $("btnEspSend").disabled = !on;
    $("btnEspCmdInfo").disabled = !on;
    $("btnEspCmdPing").disabled = !on;
    $("btnEspCmdLed1").disabled = !on;
    $("btnEspCmdLed0").disabled = !on;
  }

  function espAppend(txt) {
    const el = $("espTermOut");
    el.textContent += txt;
    if (el.textContent.length > 16000) el.textContent = el.textContent.slice(-12000);
    el.scrollTop = el.scrollHeight;
  }

  async function espReadLoop() {
    try {
      while (espPort && espReader) {
        const { value, done } = await espReader.read();
        if (done) break;
        if (value) espAppend(dec.decode(value, { stream: true }));
      }
    } catch (_) {}
  }

  async function espSendLine(s) {
    if (!espWriter && !androidEspConnected) return;
    if (isAndroidBridge && androidEspConnected) {
      window.StickOSAndroid.writeSerial("esp32", u8ToB64(enc.encode(s + "\n")));
    } else {
      await espWriter.write(enc.encode(s + "\n"));
    }
    espAppend(`\n> ${s}\n`);
  }

  if ($("btnEspConnect")) {
    $("btnEspConnect").addEventListener("click", async () => {
      if (!isAndroidBridge && !("serial" in navigator)) { alert("WebSerial requires Chrome or Edge!"); return; }
      try {
        const baud = Number($("espBaud").value);
        if (isAndroidBridge) {
          await callAndroidAsync((id) => window.StickOSAndroid.connectSerial(id, "esp32", baud));
          androidEspConnected = true;
        } else {
          espPort = await navigator.serial.requestPort();
          await espPort.open({ baudRate: baud });
          espWriter = espPort.writable.getWriter();
          espReader = espPort.readable.getReader();
          espReadLoop();
        }
        setEspUI(true);
        espAppend(`\n--- Connected @ ${baud} baud ---\n`);
      } catch (e) { androidEspConnected = false; log(`[ESP32] Connect failed: ${e.message}`); }
    });
    $("btnEspDisconnect").addEventListener("click", async () => {
      try {
        if (isAndroidBridge && androidEspConnected) {
          window.StickOSAndroid.disconnectSerial("esp32");
          androidEspConnected = false;
        } else {
          if (espReader) { await espReader.cancel(); espReader.releaseLock(); espReader = null; }
          if (espWriter) { espWriter.releaseLock(); espWriter = null; }
          if (espPort)   { await espPort.close(); espPort = null; }
        }
      } catch (_) {}
      setEspUI(false);
      espAppend("\n--- Disconnected ---\n");
    });
    $("btnEspReset").addEventListener("click", async () => {
      if (!espPort && !androidEspConnected) return;
      try {
        if (isAndroidBridge && androidEspConnected) {
          window.StickOSAndroid.resetSerial("esp32");
        } else {
          await espPort.setSignals({ dataTerminalReady: false, requestToSend: true });
          await new Promise((r) => setTimeout(r, 120));
          await espPort.setSignals({ dataTerminalReady: false, requestToSend: false });
        }
        espAppend("\n--- Hardware RTS Reset ---\n");
      } catch (e) { log(`[ESP32] Reset err: ${e.message}`); }
    });
    $("btnEspClear").addEventListener("click", () => { $("espTermOut").textContent = ""; });
    $("btnEspCmdInfo").addEventListener("click", () => espSendLine("@INFO"));
    $("btnEspCmdPing").addEventListener("click", () => espSendLine("@PING"));
    $("btnEspCmdLed1").addEventListener("click", () => espSendLine("@LED 1"));
    $("btnEspCmdLed0").addEventListener("click", () => espSendLine("@LED 0"));
    $("btnEspSend").addEventListener("click", () => {
      const v = $("espTxInput").value;
      if (v) { espSendLine(v); $("espTxInput").value = ""; }
    });
    $("espTxInput").addEventListener("keydown", (e) => {
      if (e.key === "Enter") $("btnEspSend").click();
    });

    // LAN ESP32 Fleet Cards (persisted in localStorage)
    const FLEET_KEY = "stickos_esp32_fleet_v1";
    let fleet = [];
    try { fleet = JSON.parse(localStorage.getItem(FLEET_KEY) || "[]"); } catch (_) {}
    if (!fleet.length) {
      fleet = [
        { name: "StickOS / Plus2 AP", url: "http://192.168.4.1", type: "stickos" },
        { name: "Example WLED Strip", url: "http://192.168.1.50", type: "wled" },
      ];
    }

    function saveAndRenderFleet() {
      localStorage.setItem(FLEET_KEY, JSON.stringify(fleet));
      const g = $("fleetGrid");
      g.innerHTML = "";
      fleet.forEach((dev, idx) => {
        const card = document.createElement("div");
        card.className = "cat-card";
        const actionLbl = dev.type === "wled" ? "Toggle WLED" : (dev.type === "stickos" ? "Fetch /stats" : "Open Web UI");
        card.innerHTML = `
          <div>
            <div class="cat-meta"><span class="tag tag-b">${escapeHtml(dev.type.toUpperCase())}</span></div>
            <h3 style="margin-top:6px">${escapeHtml(dev.name)}</h3>
            <p style="font-family:monospace;font-size:0.78rem;">${escapeHtml(dev.url)}</p>
          </div>
          <div class="cat-actions">
            <button class="btn btn-sm btn-primary" data-act="${idx}">${actionLbl}</button>
            <a class="btn btn-sm" href="${escapeHtml(dev.url)}" target="_blank" rel="noopener">Open</a>
            <button class="btn btn-sm btn-danger" data-del="${idx}">&times;</button>
          </div>
        `;
        card.querySelector("[data-act]").addEventListener("click", async () => {
          try {
            if (dev.type === "wled") {
              await fetch(`${dev.url.replace(/\/$/, "")}/win&T=2`, { mode: "no-cors" });
              log(`[Fleet] Sent WLED Toggle -> ${dev.name}`);
            } else if (dev.type === "stickos") {
              const r = await fetch(`${dev.url.replace(/\/$/, "")}/stats`);
              log(`[Fleet] ${dev.name} /stats -> ${await r.text()}`);
            } else {
              window.open(dev.url, "_blank", "noopener");
            }
          } catch (e) { log(`[Fleet] ${dev.name}: ${e.message}`); }
        });
        card.querySelector("[data-del]").addEventListener("click", () => {
          fleet.splice(idx, 1);
          saveAndRenderFleet();
        });
        g.appendChild(card);
      });
    }

    $("btnFleetAdd").addEventListener("click", () => {
      const name = $("fleetName").value.trim(), url = $("fleetUrl").value.trim(), type = $("fleetType").value;
      if (!name || !url) return;
      fleet.push({ name, url, type });
      $("fleetName").value = ""; $("fleetUrl").value = "";
      saveAndRenderFleet();
    });
    saveAndRenderFleet();
  }
})();
