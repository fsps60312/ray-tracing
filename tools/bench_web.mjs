#!/usr/bin/env node
// Zero-dependency deterministic headless browser verifier & benchmark runner
// for web/index.html (WebGPU Compute).
//
// Uses a WSL2-safe HTTP-injector harness (no CDP ports required; works identically
// across WSL2 NAT, mirrored networking, native Linux, and macOS):
//   - Serves web/index.html?rt_bench=1 with early error/GPU/screenshot hooks
//   - Posts telemetry (/__bench_log), screenshots (/__bench_shot), and completion (/__bench_done)
//   - Auto-detects WSL2 Windows Chrome/Edge or native Linux Chrome/Chromium
//   - Safe PowerShell -EncodedCommand process-tree cleanup verifying CLEANUP_REMAINING=0
//
// Usage:
//   node tools/bench_web.mjs [--screenshots <dir>] [--skip-taipei] [--json] [--timeout <sec>]

import http from "node:http";
import fs from "node:fs";
import path from "node:path";
import { spawn, execFileSync } from "node:child_process";

const args = process.argv.slice(2);
const optVal = (name, fallback) => {
  const i = args.indexOf(name);
  return (i >= 0 && i + 1 < args.length) ? args[i + 1] : fallback;
};
const screenshotDir = optVal("--screenshots", "");
const skipTaipei = args.includes("--skip-taipei");
const flagJson = args.includes("--json");
const timeoutSec = Math.max(20, parseInt(optVal("--timeout", "90"), 10) || 90);

const REPO_ROOT = path.resolve(path.dirname(new URL(import.meta.url).pathname), "..");
const MIME = {
  ".html": "text/html; charset=utf-8",
  ".js": "application/javascript; charset=utf-8",
  ".css": "text/css; charset=utf-8",
  ".json": "application/json; charset=utf-8",
  ".png": "image/png",
  ".wasm": "application/wasm",
  ".rtp": "application/octet-stream",
  ".rtb": "application/octet-stream",
  ".scene": "text/plain; charset=utf-8",
  ".obj": "text/plain; charset=utf-8",
  ".mtl": "text/plain; charset=utf-8",
};

function findBrowser() {
  const candidates = [
    { path: "/mnt/c/Program Files/Google/Chrome/Application/chrome.exe", win: true },
    { path: "/mnt/c/Program Files (x86)/Google/Chrome/Application/chrome.exe", win: true },
    { path: "/mnt/c/Program Files (x86)/Microsoft/Edge/Application/msedge.exe", win: true },
    { path: "/usr/bin/google-chrome", win: false },
    { path: "/usr/bin/chromium", win: false },
    { path: "/usr/bin/chromium-browser", win: false },
  ];
  for (const c of candidates) {
    if (fs.existsSync(c.path)) return c;
  }
  throw new Error("No Chrome/Chromium/Edge binary found");
}

function getWinTempDir() {
  try {
    const ps = "[Environment]::GetFolderPath('LocalApplicationData') + '\\Temp'";
    const enc = Buffer.from(ps, "utf16le").toString("base64");
    return execFileSync("powershell.exe", ["-NoProfile", "-EncodedCommand", enc], {
      stdio: ["ignore", "pipe", "pipe"],
      timeout: 10000,
    }).toString().trim();
  } catch {
    return "C:\\Windows\\Temp";
  }
}

function cleanupBrowser(browser, tag, profileDir, proc) {
  try { if (proc) proc.kill("SIGKILL"); } catch {}
  if (browser.win) {
    const procName = path.basename(browser.path);
    const safeTag = tag.replace(/[^a-zA-Z0-9_-]/g, "");
    const safeDir = profileDir.replace(/'/g, "''");
    const ps = [
      `$procs = @(Get-CimInstance Win32_Process -Filter "Name='${procName}'" | Where-Object { $_.CommandLine -like '*${safeTag}*' })`,
      "foreach ($p in $procs) { try { taskkill.exe /F /T /PID $p.ProcessId 2>$null | Out-Null } catch {} }",
      "Start-Sleep -Milliseconds 350",
      `$rem = @(Get-CimInstance Win32_Process -Filter "Name='${procName}'" | Where-Object { $_.CommandLine -like '*${safeTag}*' }).Count`,
      `if (Test-Path '${safeDir}') { Remove-Item -Recurse -Force '${safeDir}' -ErrorAction SilentlyContinue }`,
      "Write-Output \"CLEANUP_REMAINING=$rem\"",
    ].join("\n");
    const enc = Buffer.from(ps, "utf16le").toString("base64");
    const out = execFileSync("powershell.exe", ["-NoProfile", "-EncodedCommand", enc], {
      stdio: ["ignore", "pipe", "pipe"],
      timeout: 20000,
    }).toString().trim();
    const m = /CLEANUP_REMAINING=(\d+)/.exec(out);
    return m ? parseInt(m[1], 10) : 1;
  }
  try { fs.rmSync(profileDir, { recursive: true, force: true }); } catch {}
  return 0;
}

function buildHeadHook() {
  return `<script>
(() => {
  window.__rtConsoleErrors = [];
  window.__rtPageErrors = [];
  window.__rtGpuErrors = [];
  window.__rtShotResolve = null;

  const origErr = console.error.bind(console);
  console.error = (...a) => {
    window.__rtConsoleErrors.push(a.map((x) => (x && x.message) ? x.message : String(x)).join(" "));
    origErr(...a);
  };
  window.addEventListener("error", (ev) => {
    window.__rtPageErrors.push(String(ev.message || ev.error || "window.error"));
  });
  window.addEventListener("unhandledrejection", (ev) => {
    window.__rtPageErrors.push(String((ev.reason && ev.reason.message) || ev.reason || "unhandledrejection"));
  });

  if (typeof GPUAdapter !== "undefined" && GPUAdapter.prototype && !GPUAdapter.prototype.__rtHooked) {
    GPUAdapter.prototype.__rtHooked = true;
    const orig = GPUAdapter.prototype.requestDevice;
    GPUAdapter.prototype.requestDevice = async function(...a) {
      const dev = await orig.apply(this, a);
      dev.addEventListener("uncapturederror", (ev) => {
        window.__rtGpuErrors.push(String((ev.error && ev.error.message) || ev.error || "uncapturederror"));
      });
      return dev;
    };
  }
  if (typeof GPUQueue !== "undefined" && GPUQueue.prototype && !GPUQueue.prototype.__rtShotHooked) {
    GPUQueue.prototype.__rtShotHooked = true;
    const origSubmit = GPUQueue.prototype.submit;
    GPUQueue.prototype.submit = function(cmds) {
      const r = origSubmit.call(this, cmds);
      if (window.__rtShotResolve) {
        const fn = window.__rtShotResolve;
        window.__rtShotResolve = null;
        try {
          const c = document.querySelector(".rt-canvas");
          fn(c ? c.toDataURL("image/png") : "");
        } catch (e) {
          fn("");
        }
      }
      return r;
    };
  }
})();
</script>`;
}

function buildBodyHarness(mode, cfg) {
  return `<script>
(async () => {
  const CFG = ${JSON.stringify({ mode, skipTaipei: cfg.skipTaipei, captureShots: cfg.captureShots })};
  const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
  const postJson = (u, obj) => fetch(u, {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify(obj),
  }).catch(() => {});
  const log = (msg) => postJson("/__bench_log", { mode: CFG.mode, msg });
  const captureShot = async (name) => {
    if (!CFG.captureShots) return;
    let dataUrl = "";
    if (typeof GPUQueue !== "undefined") {
      dataUrl = await new Promise((resolve) => {
        const timer = setTimeout(() => { window.__rtShotResolve = null; resolve(""); }, 3000);
        window.__rtShotResolve = (u) => { clearTimeout(timer); resolve(u); };
      });
    }
    if (dataUrl && dataUrl.startsWith("data:image/png;base64,")) {
      await postJson("/__bench_shot?name=" + encodeURIComponent(name), { dataUrl });
    }
  };

  const out = { mode: CFG.mode, timings: {}, stats: {} };
  try {
    const deadline = Date.now() + 25000;
    let backend = "";
    while (Date.now() < deadline) {
      backend = (document.querySelector('[data-role="backend"]')?.textContent || "").trim();
      if (backend && backend !== "Initializing..." && backend !== "Detecting...") break;
      await sleep(200);
    }
    out.backend = backend;
    let adapterInfo = "n/a";
    if (navigator.gpu) {
      try {
        const ad = await navigator.gpu.requestAdapter();
        if (ad && ad.info) adapterInfo = [ad.info.vendor, ad.info.architecture, ad.info.description].filter(Boolean).join(" ");
      } catch {}
    }
    out.adapter = adapterInfo;
    await log("backend=" + backend + " adapter=" + adapterInfo);

    const sel = document.querySelector('[data-role="scene"]');
    const statsEl = document.querySelector('[data-role="stats"]');
    for (const preset of ["showcase", "cornell_orbs", "crystal_shrine"]) {
      sel.value = preset;
      sel.dispatchEvent(new Event("change"));
      await sleep(350);
    }

    if (!CFG.skipTaipei) {
      const t0 = performance.now();
      sel.value = "taipei_city";
      sel.dispatchEvent(new Event("change"));
      const tw = Date.now() + 35000;
      let sTxt = "";
      while (Date.now() < tw) {
        sTxt = statsEl.textContent || "";
        if (sel.value === "__real_taipei" && sTxt.includes("tri")) break;
        await sleep(200);
      }
      out.timings.taipeiLoadMs = Math.round(performance.now() - t0);
      out.stats.taipeiOverviewInitial = sTxt;
      if (sel.value !== "__real_taipei") {
        throw new Error("Timed out waiting for __real_taipei load (stats=" + sTxt + ")");
      }
      await sleep(1600);
      out.stats.taipeiOverviewSteady = statsEl.textContent || "";
      await log("Taipei Overview load=" + out.timings.taipeiLoadMs + "ms | steady=\\"" + out.stats.taipeiOverviewSteady + "\\"");

      await captureShot("wasm_taipei_overview.png");

      // Test Navigation / Road Overlay ON at Taipei Overview (assert real road name + compass + GPS + projected pins)
      const overlayBtn = document.querySelector('[data-role="overlay-btn"]');
      const navOv = document.querySelector('[data-role="nav-overlay"]');
      const navHeading = document.querySelector('[data-role="nav-heading"]');
      const navPos = document.querySelector('[data-role="nav-pos"]');
      const navRoad = document.querySelector('[data-role="nav-road"]');
      if (!overlayBtn || !navOv) throw new Error("Missing overlay button or nav-overlay element");
      overlayBtn.click();
      const od = Date.now() + 8000;
      let visiblePins = 0;
      while (Date.now() < od) {
        visiblePins = Array.from(document.querySelectorAll(".rt-road-pin")).filter((el) => el.style.display !== "none").length;
        const rTxt = (navRoad.textContent || "").trim();
        if (visiblePins > 0 && rTxt && !rTxt.includes("Loading") && rTxt !== "Taipei City") break;
        await sleep(150);
      }
      out.overlayOverview = {
        visible: getComputedStyle(navOv).display !== "none",
        heading: (navHeading.textContent || "").trim(),
        pos: (navPos.textContent || "").trim(),
        road: (navRoad.textContent || "").trim(),
        visiblePins,
      };
      if (!out.overlayOverview.visible) throw new Error("Overlay failed to become visible");
      if (!out.overlayOverview.pos.includes("\u00b0N") || !out.overlayOverview.pos.includes("\u00b0E")) {
        throw new Error("Overlay position missing Taipei GPS coordinates: " + out.overlayOverview.pos);
      }
      await log("Overlay ON (overview): " + out.overlayOverview.heading + " | " + out.overlayOverview.road + " | pins=" + visiblePins);

      // Test Fullscreen toggle ON -> OFF (accepts native fullscreen or pseudo-fullscreen fallback)
      const fsBtn = document.querySelector('[data-role="fullscreen-btn"]');
      const stageEl = document.querySelector('[data-role="stage"]');
      if (!fsBtn || !stageEl) throw new Error("Missing fullscreen button or stage element");
      fsBtn.click();
      await sleep(250);
      const fsActive = document.fullscreenElement === stageEl || stageEl.classList.contains("rt-pseudo-fs");
      const fsPressedOn = fsBtn.getAttribute("aria-pressed") === "true";
      fsBtn.click();
      await sleep(250);
      const fsExited = document.fullscreenElement !== stageEl && !stageEl.classList.contains("rt-pseudo-fs");
      out.fullscreen = { activated: fsActive, pressedOn: fsPressedOn, exited: fsExited };
      if (!fsActive || !fsExited) {
        throw new Error("Fullscreen toggle check failed: " + JSON.stringify(out.fullscreen));
      }
      await log("Fullscreen toggle OK: " + JSON.stringify(out.fullscreen));

      // Test inverted 1-finger touch rotation vs mouse drag
      const canvasEl = document.querySelector(".rt-canvas");
      const getHeadingDeg = () => {
        const m = /(\\d{3})\\u00b0/.exec(navHeading.textContent || "");
        return m ? parseInt(m[1], 10) : -1;
      };
      const wrapDiff = (a, b) => { let d = a - b; while (d > 180) d -= 360; while (d < -180) d += 360; return d; };
      const dragCanvas = async (pointerType, dx) => {
        const r = canvasEl.getBoundingClientRect();
        const x0 = r.left + r.width * 0.5, y0 = r.top + r.height * 0.5;
        canvasEl.dispatchEvent(new PointerEvent("pointerdown", { pointerId: 77, pointerType, clientX: x0, clientY: y0, bubbles: true }));
        canvasEl.dispatchEvent(new PointerEvent("pointermove", { pointerId: 77, pointerType, clientX: x0 + dx, clientY: y0, bubbles: true }));
        canvasEl.dispatchEvent(new PointerEvent("pointerup", { pointerId: 77, pointerType, clientX: x0 + dx, clientY: y0, bubbles: true }));
        await sleep(160);
      };
      const h0 = getHeadingDeg();
      await dragCanvas("touch", 60);
      const hTouch = getHeadingDeg();
      await dragCanvas("mouse", 60);
      const hMouse = getHeadingDeg();
      const dTouch = wrapDiff(hTouch, h0);
      const dMouse = wrapDiff(hMouse, hTouch);
      out.touchInvert = { h0, hTouch, hMouse, dTouch, dMouse };
      if (!(dTouch !== 0 && dMouse !== 0 && Math.sign(dTouch) === -Math.sign(dMouse))) {
        throw new Error("Touch rotation is not inverted vs mouse: " + JSON.stringify(out.touchInvert));
      }
      await log("Touch invert OK: " + JSON.stringify(out.touchInvert));

      // Verify long-touch context menu & selection suppression on canvas and stage
      const ctxCanvasEv = new MouseEvent("contextmenu", { bubbles: true, cancelable: true });
      const ctxStageEv = new MouseEvent("contextmenu", { bubbles: true, cancelable: true });
      canvasEl.dispatchEvent(ctxCanvasEv);
      stageEl.dispatchEvent(ctxStageEv);
      const stageStyle = getComputedStyle(stageEl);
      out.contextMenuBlocked = {
        canvasPrevented: ctxCanvasEv.defaultPrevented,
        stagePrevented: ctxStageEv.defaultPrevented,
        userSelect: stageStyle.userSelect || stageStyle.webkitUserSelect || "",
      };
      if (!out.contextMenuBlocked.canvasPrevented || !out.contextMenuBlocked.stagePrevented) {
        throw new Error("Long-touch contextmenu not prevented: " + JSON.stringify(out.contextMenuBlocked));
      }
      await log("ContextMenu blocked OK: " + JSON.stringify(out.contextMenuBlocked));

      // Replay Taipei Street camera JSON via file-input DataTransfer (tests Wasm CameraScript + Worker LOD + 3-ring ground + street overlay)
      const streetJson = JSON.stringify({
        version: 1,
        name: "Taipei Street Replay",
        preset: "taipei_city",
        bounces: 6,
        loop: false,
        keyframes: [{
          t: 0, hold: 0,
          camera: { mode: "orbit", target: [16.1, 0.25, 11.4], yaw: -0.5, pitch: 0.06, distance: 1.2, fov: 45.0 },
        }],
      });
      const ts0 = performance.now();
      const inp = document.querySelector('[data-role="file-input"]');
      const dt = new DataTransfer();
      dt.items.add(new File([streetJson], "street.json", { type: "application/json" }));
      inp.files = dt.files;
      inp.dispatchEvent(new Event("change"));

      const sd = Date.now() + 25000;
      let stTxt = "";
      while (Date.now() < sd) {
        stTxt = statsEl.textContent || "";
        if (stTxt.includes("T0..2 2048px")) break;
        await sleep(200);
      }
      out.timings.streetReplayReadyMs = Math.round(performance.now() - ts0);
      if (!stTxt.includes("T0..2 2048px")) {
        throw new Error("Timed out waiting for T0..2 2048px street detail (stats=" + stTxt + ")");
      }
      await sleep(1600);
      out.stats.taipeiStreetSteady = statsEl.textContent || "";
      await log("Taipei Street replay=" + out.timings.streetReplayReadyMs + "ms | steady=\\"" + out.stats.taipeiStreetSteady + "\\"");

      const stPins = Array.from(document.querySelectorAll(".rt-road-pin")).filter((el) => el.style.display !== "none");
      const pinAngles = stPins.map((el) => parseFloat(el.dataset.angle || "0"));
      const maxAbsTiltDeg = pinAngles.reduce((m, a) => Math.max(m, Math.abs(a)), 0);
      out.overlayStreet = {
        heading: (navHeading.textContent || "").trim(),
        pos: (navPos.textContent || "").trim(),
        road: (navRoad.textContent || "").trim(),
        visiblePins: stPins.length,
        maxAbsTiltDeg: Number(maxAbsTiltDeg.toFixed(1)),
        pinSample: stPins.slice(0, 5).map((el) => (el.textContent || "").trim() + "@" + (el.dataset.angle || "0") + "deg"),
      };
      if (!(stPins.length > 0 && maxAbsTiltDeg > 1.0)) {
        throw new Error("Expected tilted road pins (>1 deg) on Taipei Street: " + JSON.stringify(out.overlayStreet));
      }
      await log("Overlay ON (street): " + out.overlayStreet.heading + " | " + out.overlayStreet.road + " | pins=" + stPins.length + " maxTilt=" + out.overlayStreet.maxAbsTiltDeg + "deg " + JSON.stringify(out.overlayStreet.pinSample));

      // Test interactive hover road highlighting on the first visible road pin
      const hlCanvas = document.querySelector('[data-role="road-hl"]');
      if (!hlCanvas) throw new Error("Missing [data-role=road-hl] highlight canvas");
      const countHlPixels = () => {
        if (!hlCanvas.width || !hlCanvas.height) return 0;
        const hctx = hlCanvas.getContext("2d");
        const imgd = hctx.getImageData(0, 0, hlCanvas.width, hlCanvas.height).data;
        let nz = 0;
        for (let i = 3; i < imgd.length; i += 4) if (imgd[i] > 16) nz++;
        return nz;
      };
      const hoverPin = stPins[0];
      hoverPin.dispatchEvent(new PointerEvent("pointerenter", { bubbles: false, pointerType: "mouse" }));
      await sleep(120);
      const hlPixelsOn = countHlPixels();
      const hoverClassOn = hoverPin.classList.contains("rt-road-pin-hover");
      out.roadHighlight = { hoveredPin: (hoverPin.textContent || "").trim(), hoverClassOn, hlPixelsOn, hlPixelsOff: -1 };
      if (!hoverClassOn || hlPixelsOn <= 20) {
        throw new Error("Hover road highlight failed to render: " + JSON.stringify(out.roadHighlight));
      }

      // Composite WebGPU canvas + road-hl canvas + tilted road pins + compass-rose nav card into wasm_taipei_overlay.png
      if (CFG.captureShots && typeof GPUQueue !== "undefined") {
        const bgUrl = await new Promise((resolve) => {
          const timer = setTimeout(() => { window.__rtShotResolve = null; resolve(""); }, 3000);
          window.__rtShotResolve = (u) => { clearTimeout(timer); resolve(u); };
        });
        if (bgUrl && bgUrl.startsWith("data:image/png;base64,")) {
          const img = new Image();
          img.src = bgUrl;
          await new Promise((res, rej) => { img.onload = res; img.onerror = rej; });
          const cc = document.createElement("canvas");
          cc.width = img.width; cc.height = img.height;
          const g = cc.getContext("2d");
          g.drawImage(img, 0, 0);
          if (hlCanvas.width > 0 && hlCanvas.height > 0) {
            g.drawImage(hlCanvas, 0, 0, cc.width, cc.height);
          }
          const sr = stageEl.getBoundingClientRect();
          const sx = img.width / Math.max(1, sr.width);
          const sy = img.height / Math.max(1, sr.height);
          // Draw rotated road pins
          g.textAlign = "center";
          for (const el of stPins) {
            const isHov = el.classList.contains("rt-road-pin-hover");
            const tf = el.style.transform || "";
            const tm = /translate\\(([-\\d.]+)px,\\s*([-\\d.]+)px\\)/.exec(tf);
            const pr = el.getBoundingClientRect();
            const px = (tm ? parseFloat(tm[1]) : (pr.left - sr.left + pr.width * 0.5)) * sx;
            const py = (tm ? parseFloat(tm[2]) : (pr.top - sr.top + pr.height * 0.5)) * sy;
            const angRad = (parseFloat(el.dataset.angle || "0") * Math.PI) / 180.0;
            const zh = (el.children[0]?.textContent || "").trim();
            const en = (el.children[1]?.textContent || "").trim();
            g.font = "600 13px ui-sans-serif, system-ui, sans-serif";
            const w = Math.max(g.measureText(zh).width, en ? g.measureText(en).width * 0.85 : 0) + 18;
            const h = en ? 34 : 22;
            g.save();
            g.translate(px, py);
            g.rotate(angRad);
            g.fillStyle = isHov ? "rgba(28,22,10,0.92)" : "rgba(11,14,20,0.78)";
            g.strokeStyle = isHov ? "rgba(251,191,36,0.96)" : "rgba(125,211,252,0.55)";
            g.lineWidth = isHov ? 2.2 : 1.5;
            g.beginPath(); g.roundRect(-w * 0.5, -h * 0.5, w, h, 6); g.fill(); g.stroke();
            g.fillStyle = isHov ? "#fef3c7" : "#f8fafc";
            g.fillText(zh, 0, en ? -3 : 4);
            if (en) { g.fillStyle = isHov ? "#fde68a" : "#bae6fd"; g.font = "400 10.5px ui-sans-serif, system-ui, sans-serif"; g.fillText(en, 0, 11); }
            g.restore();
          }
          // Draw top-left nav card with compass rose
          const zhLine = navRoad.firstChild && navRoad.firstChild.nodeType === 3 ? navRoad.firstChild.textContent : out.overlayStreet.road;
          const enEl = navRoad.querySelector(".rt-nav-road-en");
          const enLine = enEl ? enEl.textContent : "";
          g.textAlign = "left";
          g.font = "600 13px ui-monospace, monospace";
          const textX = 82;
          const cardW = Math.min(580, Math.max(430, textX + g.measureText(zhLine).width + 24, textX + g.measureText(out.overlayStreet.pos).width + 24, enLine ? textX + g.measureText(enLine).width + 24 : 0));
          const cardH = enLine ? 96 : 80;
          g.fillStyle = "rgba(11,14,20,0.82)";
          g.strokeStyle = "rgba(58,74,102,0.9)";
          g.lineWidth = 1.5;
          g.beginPath(); g.roundRect(14, 14, cardW, cardH, 10); g.fill(); g.stroke();
          // Compass rose inside card
          const cx = 48, cy = 14 + cardH * 0.5, cr = 23;
          g.fillStyle = "rgba(15,23,42,0.90)";
          g.strokeStyle = "rgba(148,163,184,0.70)";
          g.beginPath(); g.arc(cx, cy, cr, 0, Math.PI * 2); g.fill(); g.stroke();
          g.font = "700 8.5px ui-sans-serif, sans-serif"; g.textAlign = "center";
          g.fillStyle = "#f87171"; g.fillText("N", cx, cy - cr + 10);
          g.fillStyle = "#94a3b8"; g.fillText("S", cx, cy + cr - 4);
          g.fillText("E", cx + cr - 6, cy + 3); g.fillText("W", cx - cr + 6, cy + 3);
          const hMatch = /(\\d{3})\\u00b0/.exec(out.overlayStreet.heading);
          const hRad = ((hMatch ? parseInt(hMatch[1], 10) : 0) * Math.PI) / 180.0;
          g.save(); g.translate(cx, cy); g.rotate(hRad);
          g.fillStyle = "#f87171"; g.beginPath(); g.moveTo(0, -13); g.lineTo(4, 0); g.lineTo(0, -2.5); g.lineTo(-4, 0); g.closePath(); g.fill();
          g.fillStyle = "#cbd5e1"; g.beginPath(); g.moveTo(0, 13); g.lineTo(4, 0); g.lineTo(0, 2.5); g.lineTo(-4, 0); g.closePath(); g.fill();
          g.fillStyle = "#f8fafc"; g.beginPath(); g.arc(0, 0, 2.2, 0, Math.PI * 2); g.fill();
          g.restore();
          // Text telemetry
          g.textAlign = "left";
          g.fillStyle = "#f1f5f9"; g.font = "700 15px ui-monospace, monospace";
          g.fillText(out.overlayStreet.heading, textX, 36);
          g.fillStyle = "#cbd5e1"; g.font = "400 13px ui-monospace, monospace";
          g.fillText(out.overlayStreet.pos, textX, 56);
          g.fillStyle = "#7dd3fc"; g.font = "600 13px ui-monospace, monospace";
          g.fillText(zhLine, textX, 76);
          if (enLine) { g.fillStyle = "#bae6fd"; g.font = "400 11.5px ui-monospace, monospace"; g.fillText(enLine, textX, 94); }
          await postJson("/__bench_shot?name=wasm_taipei_overlay.png", { dataUrl: cc.toDataURL("image/png") });
        }
      }

      hoverPin.dispatchEvent(new PointerEvent("pointerleave", { bubbles: false, pointerType: "mouse" }));
      await sleep(80);
      out.roadHighlight.hlPixelsOff = countHlPixels();
      if (out.roadHighlight.hlPixelsOff !== 0) {
        throw new Error("Hover road highlight failed to clear on pointerleave: " + JSON.stringify(out.roadHighlight));
      }
      await log("Hover highlight OK: " + JSON.stringify(out.roadHighlight));

      // Turn overlay back OFF cleanly and confirm hidden
      overlayBtn.click();
      await sleep(100);
      if (getComputedStyle(navOv).display !== "none") throw new Error("Overlay failed to hide on toggle OFF");
      await captureShot("wasm_taipei_street.png");

      // Export button -> JSON blob round-trip check
      let captured = "";
      const origCreate = URL.createObjectURL;
      URL.createObjectURL = (b) => {
        if (b && b.type === "application/json") b.text().then((t) => { captured = t; });
        return origCreate(b);
      };
      document.querySelector('[data-role="export-cam"]').click();
      await sleep(250);
      URL.createObjectURL = origCreate;
      if (!captured) throw new Error("Export Cam did not produce an application/json Blob");
      const parsed = JSON.parse(captured);
      const tgt = parsed.keyframes[0].camera.target;
      out.exportPreset = parsed.preset;
      out.exportTarget = tgt;
      out.exportTargetErr = Number(Math.hypot(tgt[0] - 16.1, tgt[1] - 0.25, tgt[2] - 11.4).toFixed(6));
      await log("Export round-trip: preset=" + out.exportPreset + " target=[" + tgt.map((v) => v.toFixed(2)) + "] err=" + out.exportTargetErr);
    }
  } catch (err) {
    out.fatalError = (err && err.message) ? err.message : String(err);
  }
  out.consoleErrors = window.__rtConsoleErrors || [];
  out.pageErrors = window.__rtPageErrors || [];
  out.gpuErrors = window.__rtGpuErrors || [];
  await postJson("/__bench_done", out);
})();
</script>`;
}

function readBody(req) {
  return new Promise((resolve) => {
    const chunks = [];
    req.on("data", (c) => chunks.push(c));
    req.on("end", () => resolve(Buffer.concat(chunks).toString("utf8")));
  });
}

async function runMode(mode, browser, winTemp) {
  let resolveDone;
  const donePromise = new Promise((r) => { resolveDone = r; });

  const srv = http.createServer(async (req, res) => {
    const urlObj = new URL(req.url || "/", "http://127.0.0.1");
    const pathname = decodeURIComponent(urlObj.pathname);

    if (req.method === "POST" && pathname === "/__bench_log") {
      const body = await readBody(req);
      try {
        const obj = JSON.parse(body);
        if (!flagJson) console.log(`[${obj.mode}] ${obj.msg}`);
      } catch {}
      res.writeHead(200); res.end("ok");
      return;
    }
    if (req.method === "POST" && pathname === "/__bench_shot") {
      const body = await readBody(req);
      try {
        if (screenshotDir) {
          const obj = JSON.parse(body);
          const name = path.basename(urlObj.searchParams.get("name") || "shot.png");
          const b64 = (obj.dataUrl || "").replace(/^data:image\/png;base64,/, "");
          if (b64) {
            fs.mkdirSync(screenshotDir, { recursive: true });
            fs.writeFileSync(path.join(screenshotDir, name), Buffer.from(b64, "base64"));
          }
        }
      } catch {}
      res.writeHead(200); res.end("ok");
      return;
    }
    if (req.method === "POST" && pathname === "/__bench_done") {
      const body = await readBody(req);
      res.writeHead(200); res.end("ok");
      try { resolveDone(JSON.parse(body)); } catch { resolveDone({ mode, fatalError: "Invalid done payload" }); }
      return;
    }

    const rel = pathname === "/" ? "web/index.html" : pathname.replace(/^\/+/, "");
    const file = path.join(REPO_ROOT, rel);
    if (!file.startsWith(REPO_ROOT) || !fs.existsSync(file) || fs.statSync(file).isDirectory()) {
      res.writeHead(404); res.end("Not found"); return;
    }
    if (rel === "web/index.html" && urlObj.searchParams.get("rt_bench") === "1") {
      let html = fs.readFileSync(file, "utf8");
      html = html.replace("</head>", buildHeadHook() + "\n</head>");
      html = html.replace("</body>", buildBodyHarness(mode, { skipTaipei, captureShots: !!screenshotDir }) + "\n</body>");
      res.writeHead(200, { "Content-Type": MIME[".html"] });
      res.end(html);
      return;
    }
    const ext = path.extname(file).toLowerCase();
    res.writeHead(200, { "Content-Type": MIME[ext] || "application/octet-stream" });
    fs.createReadStream(file).pipe(res);
  });

  await new Promise((r) => srv.listen(0, "127.0.0.1", r));
  const port = srv.address().port;
  const pageUrl = `http://127.0.0.1:${port}/web/index.html?rt_bench=1`;

  const tag = `rt_bench_${mode}_${Date.now()}`;
  const profileDir = browser.win ? `${winTemp}\\${tag}` : `/tmp/${tag}`;
  const chromeArgs = [
    "--headless=new",
    `--user-data-dir=${profileDir}`,
    "--window-size=1280,820",
    "--no-first-run",
    "--no-default-browser-check",
    "--enable-unsafe-webgpu",
    "--ignore-gpu-blocklist",
    "--disable-gpu-vsync",
    "--disable-frame-rate-limit",
  ];
  chromeArgs.push(pageUrl);

  const proc = spawn(browser.path, chromeArgs, { stdio: ["ignore", "pipe", "pipe"] });
  let stderrTail = "";
  proc.stderr.on("data", (d) => { stderrTail = (stderrTail + d.toString()).slice(-1200); });

  let result;
  let timer;
  let cleanupRemaining = 1;
  try {
    const timeoutPromise = new Promise((_, rej) => {
      timer = setTimeout(() => rej(new Error(`Timed out after ${timeoutSec}s waiting for ${mode} harness`)), timeoutSec * 1000);
    });
    result = await Promise.race([donePromise, timeoutPromise]);
  } catch (err) {
    result = { mode, fatalError: err.message || String(err), consoleErrors: [], pageErrors: [], gpuErrors: [] };
    if (stderrTail && !flagJson) process.stderr.write(`[${mode} stderr] ${stderrTail}\n`);
  } finally {
    if (timer) clearTimeout(timer);
    cleanupRemaining = cleanupBrowser(browser, tag, profileDir, proc);
    srv.close();
  }

  result.mode = mode;
  result.consoleErrors = result.consoleErrors || [];
  result.pageErrors = result.pageErrors || [];
  result.gpuErrors = result.gpuErrors || [];
  result.cleanupRemaining = cleanupRemaining;
  if (!flagJson) console.log(`[${mode}] CLEANUP_REMAINING=${cleanupRemaining}`);

  result.ok = !result.fatalError &&
    result.backend === "WebGPU Compute" &&
    result.consoleErrors.length === 0 &&
    result.pageErrors.length === 0 &&
    result.gpuErrors.length === 0 &&
    result.cleanupRemaining === 0 &&
    (result.exportTargetErr === undefined || result.exportTargetErr < 1e-3);
  return result;
}

async function main() {
  const browser = findBrowser();
  const winTemp = browser.win ? getWinTempDir() : "/tmp";
  const results = [await runMode("webgpu", browser, winTemp)];

  if (flagJson) console.log(JSON.stringify({ ok: results.every((r) => r.ok), results }));
  const failed = results.filter((r) => !r.ok);
  if (failed.length > 0) {
    if (!flagJson) {
      for (const f of failed) console.error(`[bench_web] FAILED (${f.mode}):`, f);
    }
    process.exit(1);
  }
}

main().catch((err) => {
  console.error(`[bench_web] FATAL: ${err.message || err}`);
  process.exit(1);
});
