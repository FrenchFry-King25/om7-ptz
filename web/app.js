"use strict";

// Host -> ESP32 command IDs (see firmware/src/uart_proto.h).
const CMD = {
  ping: 0x00,
  scan: 0x01,
  connect: 0x02,
  disconnect: 0x03,
  speed: 0x10,
  angle: 0x11,
  recenter: 0x12,
  encoder: 0x13,
  sweep: 0x14,
  zoom: 0x20,
};

const SEND_PERIOD_MS = 33;
const STOP_REPEATS = 2;
const DEADZONE = 0.08;
const CP210X_VID = 0x10c4;

const $ = (id) => document.getElementById(id);
const el = {
  serialDot: $("serialDot"), serialText: $("serialText"),
  linkDot: $("linkDot"), linkText: $("linkText"), telText: $("telText"),
  openBtn: $("openBtn"), closeBtn: $("closeBtn"),
  scanBtn: $("scanBtn"), autoBtn: $("autoBtn"), discBtn: $("discBtn"),
  devList: $("devList"), encSel: $("encSel"),
  stick: $("stick"), knob: $("knob"),
  maxSpeed: $("maxSpeed"), maxSpeedVal: $("maxSpeedVal"), roll: $("roll"),
  invPan: $("invPan"), invTilt: $("invTilt"),
  recenterBtn: $("recenterBtn"), stopBtn: $("stopBtn"), spReadout: $("spReadout"),
  angYaw: $("angYaw"), angPitch: $("angPitch"), angRoll: $("angRoll"),
  angTime: $("angTime"), angRel: $("angRel"), angBtn: $("angBtn"),
  zoom: $("zoom"),
  sweepBtn: $("sweepBtn"), sweepPeriod: $("sweepPeriod"),
  sweepWidth: $("sweepWidth"), sweepWidthVal: $("sweepWidthVal"),
  sweepSpeed: $("sweepSpeed"), sweepSpeedVal: $("sweepSpeedVal"),
  log: $("log"), clearBtn: $("clearBtn"),
  flashRow: $("flashRow"), flashBtn: $("flashBtn"),
  flashStatus: $("flashStatus"), flashBar: $("flashBar"), flashFill: $("flashFill"),
  setupLead: $("setupLead"),
  stepUsb: $("stepUsb"), stepGimbal: $("stepGimbal"),
  stepSerial: $("stepSerial"), stepBle: $("stepBle"), stepDrive: $("stepDrive"),
};

const AUTO = !!(window.om7Bridge && window.om7Bridge.isApp);

let port = null;
let writer = null;
let reader = null;
let linkState = "idle";

const stick = { x: 0, y: 0, active: false, pointerId: null };
const keys = new Set();
let stopLeft = 0;
let wasMoving = false;
let sweepOn = false;
let sweepSendTimer = null;
let autoGimbal = AUTO;
let userStoppedGimbal = false;
let reconnectTimer = null;
let flashing = false;
let everReady = false;

// ---------- logging / status ----------

function log(line) {
  const t = new Date().toLocaleTimeString();
  el.log.textContent += `[${t}] ${line}\n`;
  if (el.log.textContent.length > 60000) {
    el.log.textContent = el.log.textContent.slice(-40000);
  }
  el.log.scrollTop = el.log.scrollHeight;
}

function setSerialUi(open) {
  el.serialDot.className = "dot" + (open ? " ok" : "");
  el.serialText.textContent = open ? "Serial: open" : "Serial: closed";
  el.openBtn.disabled = open;
  el.closeBtn.disabled = !open;
  el.scanBtn.disabled = !open;
  el.autoBtn.disabled = !open;
  el.discBtn.disabled = !open;
  el.encSel.disabled = !open;
  if (!open) setLinkState("idle", "");
  updateSetupGuide();
}

function setLinkState(state, detail) {
  linkState = state;
  el.linkDot.className = "dot" + (state === "ready" ? " ok" : state === "idle" ? "" : " busy");
  el.linkText.textContent = `Gimbal: ${state}${detail ? " " + detail : ""}`;
  const ready = state === "ready";
  el.recenterBtn.disabled = !ready;
  el.stopBtn.disabled = !ready;
  el.angBtn.disabled = !ready;
  el.sweepBtn.disabled = !ready;
  if (!ready) {
    el.telText.textContent = "";
    setSweepUi(false);
  }
  updateSetupGuide();
}

function markStep(node, kind) {
  if (!node) return;
  node.classList.remove("done", "active");
  if (kind) node.classList.add(kind);
}

function updateSetupGuide() {
  if (!el.setupLead) return;
  const serialOpen = !!writer;
  const ready = linkState === "ready";
  const busy = linkState === "scanning" || linkState === "connecting";
  markStep(el.stepUsb, serialOpen || ready ? "done" : "active");
  markStep(el.stepGimbal, ready ? "done" : (serialOpen ? "active" : ""));
  markStep(el.stepSerial, serialOpen ? "done" : "active");
  markStep(el.stepBle, ready ? "done" : (serialOpen ? "active" : ""));
  markStep(el.stepDrive, ready ? "done" : "");
  if (ready) {
    el.setupLead.textContent = "Connected. Drag the pad or use WASD. Space stops, R recenters, P sweeps.";
  } else if (busy) {
    el.setupLead.textContent = "Looking for the gimbal. Keep the iPhone Bluetooth off until this says ready.";
  } else if (serialOpen) {
    el.setupLead.textContent = "ESP32 is on USB. Power the OM 7 and free it from the phone if it does not appear.";
  } else {
    el.setupLead.textContent = "Follow these steps. The app connects on its own once the hardware is ready.";
  }
}

function setSweepUi(on) {
  sweepOn = on;
  el.sweepBtn.textContent = on ? "Sweep: ON" : "Sweep: OFF";
  el.sweepBtn.classList.toggle("on", on);
}

function updateSweepLabels() {
  const width = Number(el.sweepWidth.value);
  const speed = Number(el.sweepSpeed.value);
  el.sweepWidthVal.textContent = width;
  el.sweepSpeedVal.textContent = speed;
  el.sweepPeriod.textContent = `~${((2 * Math.PI * width) / speed).toFixed(1)} s per left-right cycle`;
}

// ---------- serial transport ----------

function frame(cmd, payload = []) {
  const out = new Uint8Array(payload.length + 4);
  out[0] = 0xa5;
  out[1] = cmd;
  out[2] = payload.length;
  let x = cmd ^ payload.length;
  payload.forEach((b, i) => {
    out[3 + i] = b & 0xff;
    x ^= b & 0xff;
  });
  out[out.length - 1] = x;
  return out;
}

function i16(v) {
  const n = Math.max(-32768, Math.min(32767, Math.round(v)));
  return [n & 0xff, (n >> 8) & 0xff];
}

function u16(v) {
  const n = Math.max(0, Math.min(65535, Math.round(v)));
  return [n & 0xff, (n >> 8) & 0xff];
}

function send(cmd, payload = []) {
  if (!writer) return;
  writer.write(frame(cmd, payload)).catch((e) => log(`write failed: ${e.message || e}`));
}

async function pickPort() {
  if (navigator.serial.getPorts) {
    const granted = await navigator.serial.getPorts();
    const match = granted.find((p) => p.getInfo().usbVendorId === CP210X_VID);
    if (match) return match;
  }
  return navigator.serial.requestPort({ filters: [{ usbVendorId: CP210X_VID }] });
}

async function openSerial() {
  if (port || flashing) return;
  if (!("serial" in navigator)) {
    log("Web Serial is not available. Use Chrome or Edge from http://localhost.");
    return;
  }
  try {
    port = await pickPort();
    await port.open({ baudRate: 115200 });
  } catch (e) {
    log(`open failed: ${e.message || e}`);
    port = null;
    if (AUTO && !flashing) setTimeout(() => openSerial().then(afterSerialOpen), 2000);
    return;
  }
  writer = port.writable.getWriter();
  setSerialUi(true);
  log("serial open");
  readLoop();
  setTimeout(() => send(CMD.ping), 300);
  afterSerialOpen();
}

function afterSerialOpen() {
  if (!AUTO || !writer || userStoppedGimbal) return;
  setTimeout(() => {
    if (writer && autoGimbal && linkState !== "ready" && linkState !== "scanning") {
      log("auto: scanning for OM 7");
      send(CMD.scan, [5]);
    }
  }, 400);
}

function scheduleGimbalReconnect() {
  if (!AUTO || !autoGimbal || userStoppedGimbal || flashing || reconnectTimer) return;
  if (!writer || linkState === "ready" || linkState === "connecting" || linkState === "scanning") return;
  reconnectTimer = setTimeout(() => {
    reconnectTimer = null;
    if (!autoGimbal || userStoppedGimbal || !writer || flashing) return;
    if (linkState === "ready" || linkState === "connecting" || linkState === "scanning") return;
    log("auto: retrying scan");
    send(CMD.scan, [5]);
  }, 3500);
}

async function closeSerial() {
  if (!port) return;
  sendStop();
  try {
    if (reader) await reader.cancel();
    if (writer) {
      await writer.ready;
      writer.releaseLock();
    }
    await port.close();
  } catch (e) {
    log(`close: ${e.message || e}`);
  }
  port = null;
  writer = null;
  reader = null;
  setSerialUi(false);
  log("serial closed");
}

async function readLoop() {
  const decoder = new TextDecoder();
  let buf = "";
  while (port && port.readable) {
    reader = port.readable.getReader();
    try {
      for (;;) {
        const { value, done } = await reader.read();
        if (done) break;
        buf += decoder.decode(value, { stream: true });
        let nl;
        while ((nl = buf.indexOf("\n")) >= 0) {
          const line = buf.slice(0, nl).replace(/\r$/, "");
          buf = buf.slice(nl + 1);
          if (line) handleLine(line);
        }
        if (buf.length > 4096) buf = "";
      }
    } catch (e) {
      log(`read error: ${e.message || e}`);
    } finally {
      reader.releaseLock();
      reader = null;
    }
    if (!writer) break;
  }
}

// ---------- device lines ----------

function handleLine(line) {
  if (!line.startsWith("# ")) {
    log(line);
    return;
  }
  const body = line.slice(2);
  const [kind, ...rest] = body.split(" ");

  if (kind === "TEL") {
    el.telText.textContent = rest.join(" ");
    return;
  }
  log(body);

  if (kind === "STATE") {
    const state = rest[0];
    const peer = rest.find((t) => t.startsWith("peer="));
    const enc = rest.find((t) => t.startsWith("enc="));
    setLinkState(state, peer ? peer.slice(5) : "");
    if (enc) el.encSel.value = String(parseInt(enc.slice(4), 16));
    if (state === "scanning") el.devList.innerHTML = "";
    if (state === "ready") {
      everReady = true;
      userStoppedGimbal = false;
    }
    if (state === "idle" && AUTO && autoGimbal && !userStoppedGimbal && everReady) {
      scheduleGimbalReconnect();
    }
  } else if (kind === "SCAN" && rest[0] === "DONE") {
    if (AUTO && autoGimbal && !userStoppedGimbal && linkState !== "ready" && linkState !== "connecting") {
      log("auto: connecting best match");
      send(CMD.connect, [0xff]);
    }
  } else if (kind === "SWEEP") {
    setSweepUi(rest[0] === "on");
  } else if (kind === "SCAN" && rest[0] !== "DONE") {
    const [idx, addr, rssi, flag, ...name] = rest;
    addDevice(Number(idx), addr, rssi, flag === "*", name.join(" "));
  }
}

function addDevice(idx, addr, rssi, candidate, name) {
  const li = document.createElement("li");
  if (candidate) li.className = "cand";
  const label = document.createElement("span");
  label.textContent = `${candidate ? "* " : ""}${name}  ${addr}  ${rssi} dBm`;
  const btn = document.createElement("button");
  btn.className = "small";
  btn.textContent = "Connect";
  btn.addEventListener("click", () => send(CMD.connect, [idx]));
  li.append(label, btn);
  if (candidate) el.devList.prepend(li);
  else el.devList.append(li);
}

// ---------- input ----------

function shape(v) {
  const a = Math.abs(v);
  if (a < DEADZONE) return 0;
  const n = (a - DEADZONE) / (1 - DEADZONE);
  return Math.sign(v) * (0.35 * n + 0.65 * n * n * n);
}

function placeKnob() {
  const r = el.stick.clientWidth / 2;
  const k = el.knob.offsetWidth / 2;
  el.knob.style.left = `${r - k + stick.x * (r - k)}px`;
  el.knob.style.top = `${r - k + stick.y * (r - k)}px`;
}

function stickFromEvent(e) {
  const rect = el.stick.getBoundingClientRect();
  const r = rect.width / 2;
  let x = (e.clientX - rect.left - r) / r;
  let y = (e.clientY - rect.top - r) / r;
  const m = Math.hypot(x, y);
  if (m > 1) {
    x /= m;
    y /= m;
  }
  stick.x = x;
  stick.y = y;
  placeKnob();
}

function releaseStick() {
  stick.active = false;
  stick.pointerId = null;
  stick.x = 0;
  stick.y = 0;
  placeKnob();
}

el.stick.addEventListener("pointerdown", (e) => {
  stick.active = true;
  stick.pointerId = e.pointerId;
  el.stick.setPointerCapture(e.pointerId);
  stickFromEvent(e);
});
el.stick.addEventListener("pointermove", (e) => {
  if (stick.active && e.pointerId === stick.pointerId) stickFromEvent(e);
});
el.stick.addEventListener("pointerup", releaseStick);
el.stick.addEventListener("pointercancel", releaseStick);
el.stick.addEventListener("lostpointercapture", releaseStick);

el.roll.addEventListener("pointerup", () => { el.roll.value = 0; });
el.roll.addEventListener("keyup", () => { el.roll.value = 0; });

const KEYMAP = {
  KeyW: "up", ArrowUp: "up", KeyS: "down", ArrowDown: "down",
  KeyA: "left", ArrowLeft: "left", KeyD: "right", ArrowRight: "right",
  KeyQ: "rollL", KeyE: "rollR",
};

function typingInField(e) {
  const t = e.target;
  return t && (t.tagName === "INPUT" && t.type === "number" || t.tagName === "SELECT");
}

window.addEventListener("keydown", (e) => {
  if (typingInField(e)) return;
  if (KEYMAP[e.code]) {
    keys.add(KEYMAP[e.code]);
    e.preventDefault();
  } else if (e.code === "ShiftLeft" || e.code === "ShiftRight") {
    keys.add("fast");
  } else if (e.code === "Space") {
    e.preventDefault();
    stopAll();
  } else if (e.code === "KeyR" && !e.repeat) {
    recenter();
  } else if (e.code === "KeyP" && !e.repeat) {
    toggleSweep();
  }
});
window.addEventListener("keyup", (e) => {
  if (KEYMAP[e.code]) keys.delete(KEYMAP[e.code]);
  if (e.code === "ShiftLeft" || e.code === "ShiftRight") keys.delete("fast");
});
window.addEventListener("blur", () => {
  keys.clear();
  releaseStick();
});

// ---------- control loop ----------

function currentSetpoint() {
  const max = Number(el.maxSpeed.value) * 10; // 0.1 deg/s
  let x = shape(stick.x);
  let y = shape(stick.y);
  if (!stick.active) {
    const k = keys.has("fast") ? 1 : 0.5;
    x = ((keys.has("right") ? 1 : 0) - (keys.has("left") ? 1 : 0)) * k;
    y = ((keys.has("down") ? 1 : 0) - (keys.has("up") ? 1 : 0)) * k;
  }
  let roll = shape(Number(el.roll.value) / 100);
  if (keys.has("rollL") || keys.has("rollR")) {
    roll = ((keys.has("rollR") ? 1 : 0) - (keys.has("rollL") ? 1 : 0)) * 0.5;
  }
  const yaw = x * max * (el.invPan.checked ? -1 : 1);
  const pitch = -y * max * (el.invTilt.checked ? -1 : 1);
  return { yaw: Math.round(yaw), pitch: Math.round(pitch), roll: Math.round(roll * max) };
}

function controlTick() {
  const sp = currentSetpoint();
  el.spReadout.textContent =
    `yaw ${(sp.yaw / 10).toFixed(1)} pitch ${(sp.pitch / 10).toFixed(1)} roll ${(sp.roll / 10).toFixed(1)} deg/s`;
  if (linkState !== "ready") return;

  const moving = sp.yaw !== 0 || sp.pitch !== 0 || sp.roll !== 0;
  if (moving) {
    send(CMD.speed, [...i16(sp.yaw), ...i16(sp.pitch), ...i16(sp.roll)]);
    wasMoving = true;
  } else if (wasMoving) {
    wasMoving = false;
    stopLeft = STOP_REPEATS;
  }
  if (!moving && stopLeft > 0) {
    send(CMD.speed, [0, 0, 0, 0, 0, 0]);
    stopLeft--;
  }
}

function sendStop() {
  send(CMD.speed, [0, 0, 0, 0, 0, 0]);
}

function sendSweep() {
  send(CMD.sweep, [...u16(Number(el.sweepWidth.value) * 10), ...u16(Number(el.sweepSpeed.value) * 10)]);
}

function sendSweepOff() {
  send(CMD.sweep, [0, 0, 0, 0]);
}

function toggleSweep() {
  if (linkState !== "ready") return;
  if (sweepOn) sendSweepOff();
  else sendSweep();
}

function onSweepSlider() {
  updateSweepLabels();
  if (!sweepOn || sweepSendTimer) return;
  sweepSendTimer = setTimeout(() => {
    sweepSendTimer = null;
    if (sweepOn) sendSweep();
  }, 150);
}

function stopAll() {
  if (sweepOn) sendSweepOff();
  keys.clear();
  releaseStick();
  el.roll.value = 0;
  wasMoving = false;
  stopLeft = STOP_REPEATS;
  sendStop();
}

function recenter() {
  if (linkState !== "ready") return;
  stopAll();
  stopLeft = 0;
  send(CMD.recenter);
}

setInterval(controlTick, SEND_PERIOD_MS);

// ---------- buttons ----------

el.openBtn.addEventListener("click", openSerial);
el.closeBtn.addEventListener("click", closeSerial);
el.scanBtn.addEventListener("click", () => send(CMD.scan, [5]));
el.autoBtn.addEventListener("click", () => {
  autoGimbal = true;
  userStoppedGimbal = false;
  send(CMD.connect, [0xff]);
});
el.discBtn.addEventListener("click", () => {
  userStoppedGimbal = true;
  autoGimbal = false;
  send(CMD.disconnect);
});
el.encSel.addEventListener("change", () => send(CMD.encoder, [Number(el.encSel.value)]));
el.recenterBtn.addEventListener("click", recenter);
el.stopBtn.addEventListener("click", stopAll);
el.clearBtn.addEventListener("click", () => { el.log.textContent = ""; });
el.maxSpeed.addEventListener("input", () => { el.maxSpeedVal.textContent = el.maxSpeed.value; });

el.angBtn.addEventListener("click", () => {
  const t = Math.max(1, Math.min(255, Math.round(Number(el.angTime.value) * 10)));
  stopAll();
  stopLeft = 0;
  send(CMD.angle, [
    ...i16(Number(el.angYaw.value) * 10),
    ...i16(Number(el.angPitch.value) * 10),
    ...i16(Number(el.angRoll.value) * 10),
    t,
    el.angRel.checked ? 1 : 0,
  ]);
});

el.sweepBtn.addEventListener("click", toggleSweep);
el.sweepWidth.addEventListener("input", onSweepSlider);
el.sweepSpeed.addEventListener("input", onSweepSlider);

window.addEventListener("beforeunload", () => {
  if (sweepOn) sendSweepOff();
  sendStop();
});

if ("serial" in navigator) {
  navigator.serial.addEventListener("disconnect", (e) => {
    if (port && e.target === port) {
      log("USB device unplugged");
      port = null;
      writer = null;
      reader = null;
      setSerialUi(false);
      if (AUTO && !flashing) setTimeout(() => openSerial(), 1500);
    }
  });
  navigator.serial.addEventListener("connect", () => {
    if (AUTO && !port && !flashing) openSerial();
  });
} else {
  log("Web Serial is not available. Use Chrome, Edge, or the OM7 PTZ app.");
}

async function reflashEsp() {
  if (!AUTO || flashing) return;
  if (!confirm("Flash the bundled firmware to the ESP32 on the CP210x port? The gimbal will disconnect for about 30 seconds.")) {
    return;
  }
  flashing = true;
  autoGimbal = true;
  userStoppedGimbal = false;
  el.flashBtn.disabled = true;
  el.flashBar.hidden = false;
  el.flashFill.style.width = "0%";
  el.flashStatus.textContent = "flashing…";
  await closeSerial();
  try {
    await window.om7Bridge.flash();
    el.flashStatus.textContent = "done";
    log("flash succeeded");
  } catch (e) {
    el.flashStatus.textContent = "failed";
    log(`flash failed: ${e.message || e}`);
  } finally {
    flashing = false;
    el.flashBtn.disabled = false;
    setTimeout(() => openSerial(), 1500);
  }
}

if (AUTO) {
  el.flashRow.hidden = false;
  el.openBtn.textContent = "Open serial (auto)";
  window.om7Bridge.onFlashLog((line) => log(line));
  window.om7Bridge.onFlashProgress((pct) => {
    el.flashFill.style.width = `${pct}%`;
    el.flashStatus.textContent = `${pct}%`;
  });
  el.flashBtn.addEventListener("click", reflashEsp);
  log("OM7 PTZ app: auto-connecting");
  openSerial();
}

setSerialUi(false);
updateSweepLabels();
updateSetupGuide();
placeKnob();
