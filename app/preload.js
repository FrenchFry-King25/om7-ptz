const { contextBridge, ipcRenderer } = require("electron");

contextBridge.exposeInMainWorld("om7Bridge", {
  isApp: true,
  flash: () => ipcRenderer.invoke("flash-esp"),
  onFlashLog: (cb) => {
    ipcRenderer.on("flash-log", (_e, line) => cb(line));
  },
  onFlashProgress: (cb) => {
    ipcRenderer.on("flash-progress", (_e, pct) => cb(pct));
  },
});
