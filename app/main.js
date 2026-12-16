"use strict";

const { app, BrowserWindow, ipcMain, session } = require("electron");
const { spawn } = require("child_process");
const fs = require("fs");
const path = require("path");
const { execFile } = require("child_process");

const CP210X_VID = "10C4";
const BAUD_TRIES = [921600, 460800];

let mainWindow = null;
let pendingSerialCallback = null;

function isPackaged() {
  return app.isPackaged;
}

function webRoot() {
  return isPackaged()
    ? path.join(process.resourcesPath, "web")
    : path.join(__dirname, "..", "web");
}

function firmwareRoot() {
  return isPackaged()
    ? path.join(process.resourcesPath, "firmware")
    : path.join(__dirname, "firmware");
}

function esptoolPath() {
  return path.join(firmwareRoot(), "esptool.exe");
}

function pickCp210x(portList) {
  return portList.find((p) => {
    const vid = String(p.vendorId || "").replace(/^0x/i, "").toUpperCase();
    return vid === CP210X_VID;
  });
}

function createWindow() {
  mainWindow = new BrowserWindow({
    width: 1280,
    height: 900,
    title: "OM7 PTZ",
    backgroundColor: "#111418",
    webPreferences: {
      preload: path.join(__dirname, "preload.js"),
      contextIsolation: true,
      nodeIntegration: false,
      sandbox: false,
    },
  });

  const ses = mainWindow.webContents.session;
  ses.setPermissionCheckHandler((_wc, permission) => permission === "serial");
  ses.setDevicePermissionHandler((details) => details.deviceType === "serial");

  ses.on("select-serial-port", (event, portList, _wc, callback) => {
    event.preventDefault();
    const match = pickCp210x(portList);
    if (match) {
      pendingSerialCallback = null;
      callback(match.portId);
      return;
    }
    pendingSerialCallback = callback;
  });

  ses.on("serial-port-added", (_event, port) => {
    if (!pendingSerialCallback) return;
    const vid = String(port.vendorId || "").replace(/^0x/i, "").toUpperCase();
    if (vid === CP210X_VID) {
      const cb = pendingSerialCallback;
      pendingSerialCallback = null;
      cb(port.portId);
    }
  });

  ses.on("select-serial-port-cancelled", () => {
    pendingSerialCallback = null;
  });

  mainWindow.loadFile(path.join(webRoot(), "index.html"));
  mainWindow.on("closed", () => {
    mainWindow = null;
  });
}

app.commandLine.appendSwitch("enable-experimental-web-platform-features");
app.commandLine.appendSwitch("enable-features", "Serial");

const gotLock = app.requestSingleInstanceLock();
if (!gotLock) {
  app.quit();
} else {
  app.on("second-instance", () => {
    if (!mainWindow) return;
    if (mainWindow.isMinimized()) mainWindow.restore();
    mainWindow.focus();
  });

  app.whenReady().then(createWindow);
  app.on("window-all-closed", () => app.quit());
}

function sendFlashLog(line) {
  if (mainWindow) mainWindow.webContents.send("flash-log", line);
}

function sendFlashProgress(pct) {
  if (mainWindow) mainWindow.webContents.send("flash-progress", pct);
}

function detectComPort() {
  return new Promise((resolve, reject) => {
    const ps = [
      "Get-CimInstance Win32_SerialPort |",
      "Where-Object { $_.PNPDeviceID -match 'VID_10C4' } |",
      "Select-Object -ExpandProperty DeviceID",
    ].join(" ");
    execFile("powershell.exe", ["-NoProfile", "-Command", ps], { timeout: 8000 }, (err, stdout) => {
      if (err) {
        reject(err);
        return;
      }
      const ports = stdout
        .split(/\r?\n/)
        .map((s) => s.trim())
        .filter((s) => /^COM\d+$/i.test(s));
      if (!ports.length) {
        reject(new Error("No Silicon Labs CP210x serial port found"));
        return;
      }
      resolve(ports[0]);
    });
  });
}

function runEsptool(args) {
  return new Promise((resolve, reject) => {
    const exe = esptoolPath();
    sendFlashLog(`$ esptool ${args.join(" ")}`);
    const child = spawn(exe, args, { windowsHide: true });
    let out = "";
    const onData = (buf) => {
      const text = buf.toString();
      out += text;
      for (const line of text.split(/\r?\n/)) {
        if (line.trim()) sendFlashLog(line.trimEnd());
      }
      const m = text.match(/Writing at 0x[0-9a-f]+.*\((\d+)\s*%\)/i);
      if (m) sendFlashProgress(Number(m[1]));
    };
    child.stdout.on("data", onData);
    child.stderr.on("data", onData);
    child.on("error", reject);
    child.on("close", (code) => {
      if (code === 0) resolve(out);
      else reject(new Error(`esptool exited ${code}`));
    });
  });
}

ipcMain.handle("flash-esp", async () => {
  const root = firmwareRoot();
  const files = {
    bootloader: path.join(root, "bootloader.bin"),
    partitions: path.join(root, "partitions.bin"),
    bootApp0: path.join(root, "boot_app0.bin"),
    firmware: path.join(root, "firmware.bin"),
  };
  for (const [name, p] of Object.entries(files)) {
    if (!fs.existsSync(p)) throw new Error(`Missing ${name}: ${p}`);
  }
  if (!fs.existsSync(esptoolPath())) throw new Error(`Missing esptool.exe in ${root}`);

  const port = await detectComPort();
  sendFlashLog(`Using ${port}`);

  let lastErr;
  for (const baud of BAUD_TRIES) {
    try {
      sendFlashProgress(1);
      await runEsptool([
        "--chip", "esp32s3",
        "--port", port,
        "--baud", String(baud),
        "--before", "default_reset",
        "--after", "hard_reset",
        "write_flash",
        "-z",
        "--flash_mode", "dio",
        "--flash_freq", "80m",
        "--flash_size", "8MB",
        "0x0", files.bootloader,
        "0x8000", files.partitions,
        "0xe000", files.bootApp0,
        "0x10000", files.firmware,
      ]);
      sendFlashProgress(100);
      return { ok: true, port };
    } catch (e) {
      lastErr = e;
      sendFlashLog(String(e.message || e));
      if (baud !== BAUD_TRIES[BAUD_TRIES.length - 1]) sendFlashLog("Retrying at a lower baud rate");
    }
  }
  throw lastErr;
});
