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

      // Test Navigation Overlay ON at Taipei Overview (road names painted directly onto ground texture)
      const overlayBtn = document.querySelector('[data-role="overlay-btn"]');
      const navOv = document.querySelector('[data-role="nav-overlay"]');
      const navHeading = document.querySelector('[data-role="nav-heading"]');
      const navPos = document.querySelector('[data-role="nav-pos"]');
      const navCurrent = document.querySelector('[data-role="nav-current"]');
      const navHoverLoc = document.querySelector('[data-role="nav-hover-loc"]');
      const navHoverName = document.querySelector('[data-role="nav-hover-name"]');
      if (!overlayBtn || !navOv) throw new Error("Missing overlay button or nav-overlay element");
      overlayBtn.click();
      const od = Date.now() + 8000;
      while (Date.now() < od) {
        const rTxt = (navCurrent ? navCurrent.textContent : "").trim();
        if (rTxt && !rTxt.includes("Loading") && !rTxt.endsWith("Taipei City")) break;
        await sleep(150);
      }
      out.overlayOverview = {
        visible: getComputedStyle(navOv).display !== "none",
        heading: (navHeading.textContent || "").trim(),
        pos: (navPos.textContent || "").trim(),
        road: (navCurrent ? navCurrent.textContent : "").trim(),
      };
      if (!out.overlayOverview.visible) throw new Error("Overlay failed to become visible");
      if (!out.overlayOverview.pos.includes("\u00b0N") || !out.overlayOverview.pos.includes("\u00b0E")) {
        throw new Error("Overlay position missing Taipei GPS coordinates: " + out.overlayOverview.pos);
      }
      await log("Overlay ON (overview): " + out.overlayOverview.heading + " | " + out.overlayOverview.road);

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

      // Replay Taipei boulevard/intersection pose looking down at road surface (Ren'ai Rd & Fuxing S Rd intersection area)
      const streetJson = JSON.stringify({
        version: 1,
        name: "Taipei Road Texture Test",
        preset: "taipei_city",
        bounces: 6,
        loop: false,
        keyframes: [{
          t: 0, hold: 0,
          camera: { mode: "orbit", target: [26.9, 0.08, 11.2], yaw: -0.35, pitch: 0.72, distance: 1.05, fov: 45.0 },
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
        const rtStats = window.__rtRoadTexStats;
        if (stTxt.includes("T0..2 2048px") && rtStats && rtStats.assignedSignCount > 0 && !rtStats.wasmBusy) break;
        await sleep(200);
      }
      out.timings.streetReplayReadyMs = Math.round(performance.now() - ts0);
      if (!stTxt.includes("T0..2 2048px")) {
        throw new Error("Timed out waiting for T0..2 2048px street detail (stats=" + stTxt + ")");
      }
      await sleep(1600);
      out.stats.taipeiStreetSteady = statsEl.textContent || "";
      out.roadTexStats = Object.assign({}, window.__rtRoadTexStats);
      await log("Taipei Street ready=" + out.timings.streetReplayReadyMs + "ms | steady=\\"" + out.stats.taipeiStreetSteady + "\\" | signStats=" + JSON.stringify(out.roadTexStats));
      if (!(out.roadTexStats.assignedSignCount > 0 && out.roadTexStats.signSlotsUsed > 1)) {
        throw new Error("Expected assignedSignCount > 0 && signSlotsUsed > 1: " + JSON.stringify(out.roadTexStats));
      }
      if (out.roadTexStats.decalsEnabled !== false) {
        throw new Error("Expected decalsEnabled=false when not hovering (no road names on road): " + JSON.stringify(out.roadTexStats));
      }

      // Let ray tracer accumulate cleanly BEFORE testing hover/unhover/off zero-reset!
      const parseSpp = (s) => {
        const m = /SPP:\\s*([\\d.]+)/.exec(s || "");
        return m ? parseFloat(m[1]) : 0;
      };
      const spDeadline = Date.now() + 8000;
      while (Date.now() < spDeadline) {
        if (parseSpp(statsEl.textContent || "") >= 1.0) break;
        await sleep(150);
      }
      const sppBeforeHover = parseSpp(statsEl.textContent || "");
      await captureShot("exp_road_tex_labels.png");

      // First hover over the large foreground building on the left — MUST NOT pick/highlight the road behind it,
      // AND MUST highlight the building + populate separated Current / Hover Loc / Hover Name fields with ZERO reset!
      const cr = canvasEl.getBoundingClientRect();
      const curBeforeHover = (navCurrent ? navCurrent.textContent : "").trim();
      const sppBeforeBldHover = parseSpp(statsEl.textContent || "");
      canvasEl.dispatchEvent(new PointerEvent("pointermove", {
        pointerId: 1, pointerType: "mouse",
        clientX: cr.left + cr.width * 0.22, clientY: cr.top + cr.height * 0.45, bubbles: true
      }));
      await sleep(320);
      const occludedCheckBefore = {
        hoveredNid: window.__rtRoadTexStats ? window.__rtRoadTexStats.hoveredNid : -99,
        decalsEnabled: window.__rtRoadTexStats ? window.__rtRoadTexStats.decalsEnabled : null,
        hoveredPlaceId: window.__rtRoadTexStats ? window.__rtRoadTexStats.hoveredPlaceId : -99,
        hoverBldEnabled: window.__rtRoadTexStats ? window.__rtRoadTexStats.hoverBldEnabled : null,
        hoverBldObjId: window.__rtRoadTexStats ? window.__rtRoadTexStats.hoverBldObjId : 0,
      };
      if (occludedCheckBefore.hoveredNid !== -1 || occludedCheckBefore.decalsEnabled !== false) {
        throw new Error("Building hover MUST NOT highlight obstructed road: " + JSON.stringify(occludedCheckBefore));
      }
      const sppAfterBldHover = parseSpp(statsEl.textContent || "");
      const curDuringBld = (navCurrent ? navCurrent.textContent : "").trim();
      const bldHoverLocTxt = (navHoverLoc ? navHoverLoc.textContent : "").trim();
      const bldHoverNameTxt = (navHoverName ? navHoverName.textContent : "").trim();
      if (occludedCheckBefore.hoveredPlaceId >= 0) {
        if (occludedCheckBefore.hoverBldEnabled !== true) {
          throw new Error("Building hover MUST enable 3D building highlight: " + JSON.stringify(occludedCheckBefore));
        }
        if (!(occludedCheckBefore.hoverBldObjId > 0)) {
          throw new Error("Procedural building hover MUST use exact hoverBldObjId > 0: " + JSON.stringify(occludedCheckBefore));
        }
        if (curDuringBld !== curBeforeHover) {
          throw new Error("Current location MUST stay unchanged during building hover: " + JSON.stringify({ curBeforeHover, curDuringBld }));
        }
        if (!bldHoverLocTxt.includes("Hover Loc") && !bldHoverNameTxt.includes("Hover Name")) {
          throw new Error("Building hover MUST populate separated Hover Loc / Hover Name fields: " + JSON.stringify({ bldHoverLocTxt, bldHoverNameTxt }));
        }
        if (sppAfterBldHover < sppBeforeBldHover) {
          throw new Error("Building hover reset path-tracer accumulation! " + JSON.stringify({ sppBeforeBldHover, sppAfterBldHover }));
        }
        await log("Building hover highlight + separated card OK: " + JSON.stringify({ ...occludedCheckBefore, cur: curDuringBld, hoverLoc: bldHoverLocTxt, hoverName: bldHoverNameTxt, sppBeforeBldHover, sppAfterBldHover }));
        await captureShot("exp_building_hover.png");
      } else {
        await log("Building hover placeId=-1 (no matched place at probe): " + JSON.stringify(occludedCheckBefore));
      }

      // Sweep pointer across unobstructed road surface to trigger exact 3D BVH+TLAS hover pick & ZERO-RESET decal highlight
      let pickedHover = -1;
      const probes = [[0.50, 0.52], [0.50, 0.62], [0.46, 0.58], [0.54, 0.58], [0.50, 0.45], [0.42, 0.65], [0.58, 0.65]];
      for (const [fx, fy] of probes) {
        canvasEl.dispatchEvent(new PointerEvent("pointermove", {
          pointerId: 1, pointerType: "mouse",
          clientX: cr.left + cr.width * fx, clientY: cr.top + cr.height * fy, bubbles: true
        }));
        await sleep(140);
        if (window.__rtRoadTexStats && window.__rtRoadTexStats.hoveredNid >= 0) {
          pickedHover = window.__rtRoadTexStats.hoveredNid;
          break;
        }
      }
      await sleep(250);
      const sppAfterHover = parseSpp(statsEl.textContent || "");
      out.roadHighlight = {
        hoveredNid: pickedHover,
        roadReadout: (navHoverLoc ? navHoverLoc.textContent : "").trim(),
        hoverNameHidden: !navHoverName || getComputedStyle(navHoverName).display === "none",
        currentUnchanged: (navCurrent ? navCurrent.textContent : "").trim() === curBeforeHover,
        lastHoverMs: window.__rtRoadTexStats ? window.__rtRoadTexStats.lastHoverMs : -1,
        lastPickMs: window.__rtRoadTexStats ? window.__rtRoadTexStats.lastPickMs : -1,
        sppBeforeHover,
        sppAfterHover,
        sppAfterOccluded: -1,
        sppAfterUnhover: -1,
        sppAfterOff: -1,
      };
      if (pickedHover < 0) {
        throw new Error("Hover raymarch did not pick any unobstructed road: " + JSON.stringify(out.roadHighlight));
      }
      if (window.__rtRoadTexStats && window.__rtRoadTexStats.hoverBldEnabled !== false) {
        throw new Error("Road hover MUST clear building highlight: " + JSON.stringify(window.__rtRoadTexStats));
      }
      if (!out.roadHighlight.roadReadout.includes("Hover Loc")) {
        throw new Error("Expected Hover Loc field to show hovered road name, got: " + JSON.stringify(out.roadHighlight));
      }
      if (!out.roadHighlight.hoverNameHidden || !out.roadHighlight.currentUnchanged) {
        throw new Error("Road hover MUST keep Current unchanged and hide Hover Name: " + JSON.stringify(out.roadHighlight));
      }
      if (sppAfterHover < sppBeforeHover) {
        throw new Error("Hover reset path-tracer accumulation! " + JSON.stringify(out.roadHighlight));
      }
      await sleep(200);
      await captureShot("exp_road_tex_hover.png");

      // Move pointer back onto the foreground building — highlight MUST clear immediately with ZERO accumulation reset!
      canvasEl.dispatchEvent(new PointerEvent("pointermove", {
        pointerId: 1, pointerType: "mouse",
        clientX: cr.left + cr.width * 0.22, clientY: cr.top + cr.height * 0.45, bubbles: true
      }));
      await sleep(250);
      const occludedCheckAfter = {
        hoveredNid: window.__rtRoadTexStats ? window.__rtRoadTexStats.hoveredNid : -99,
        decalsEnabled: window.__rtRoadTexStats ? window.__rtRoadTexStats.decalsEnabled : null,
      };
      const sppAfterOccluded = parseSpp(statsEl.textContent || "");
      out.roadHighlight.sppAfterOccluded = sppAfterOccluded;
      if (occludedCheckAfter.hoveredNid !== -1 || occludedCheckAfter.decalsEnabled !== false) {
        throw new Error("Moving hover onto building failed to clear highlight: " + JSON.stringify(occludedCheckAfter));
      }
      if (sppAfterOccluded < sppAfterHover) {
        throw new Error("Occluded hover clear reset path-tracer accumulation! " + JSON.stringify(out.roadHighlight));
      }

      canvasEl.dispatchEvent(new PointerEvent("pointerleave", { bubbles: false, pointerType: "mouse" }));
      await sleep(250);
      if (window.__rtRoadTexStats && window.__rtRoadTexStats.hoverBldEnabled !== false) {
        throw new Error("pointerleave MUST clear building highlight: " + JSON.stringify(window.__rtRoadTexStats));
      }
      const afterLeave = window.__rtRoadTexStats ? window.__rtRoadTexStats.hoveredNid : -99;
      if (afterLeave !== -1) throw new Error("Expected hoveredNid=-1 after pointerleave, got " + afterLeave);
      const sppAfterUnhover = parseSpp(statsEl.textContent || "");
      out.roadHighlight.sppAfterUnhover = sppAfterUnhover;
      if (sppAfterUnhover < sppAfterOccluded) {
        throw new Error("Unhover reset path-tracer accumulation! " + JSON.stringify(out.roadHighlight));
      }

      // Turn overlay back OFF cleanly and confirm ZERO reset
      overlayBtn.click();
      await sleep(250);
      if (getComputedStyle(navOv).display !== "none") throw new Error("Overlay failed to hide on toggle OFF");
      const sppAfterOff = parseSpp(statsEl.textContent || "");
      out.roadHighlight.sppAfterOff = sppAfterOff;
      if (sppAfterOff < sppAfterUnhover) {
        throw new Error("Overlay OFF reset path-tracer accumulation! " + JSON.stringify(out.roadHighlight));
      }
      await log("Zero-reset Decal Hover OK: " + JSON.stringify(out.roadHighlight));
      await captureShot("wasm_taipei_street.png");

      // Capture street-level close-up of refined Taipei cantilever traffic-signal LED lightbox sign
      const signReplay = async (name, target, yaw, pitch, dist, fov, shotName) => {
        const sj = JSON.stringify({
          version: 1, name, preset: "taipei_city", bounces: 6, loop: false,
          keyframes: [{ t: 0, hold: 0, camera: { mode: "orbit", target, yaw, pitch, distance: dist, fov } }],
        });
        const sdt = new DataTransfer();
        sdt.items.add(new File([sj], shotName + ".json", { type: "application/json" }));
        inp.files = sdt.files;
        inp.dispatchEvent(new Event("change"));
        const dl = Date.now() + 10000;
        await sleep(500);
        while (Date.now() < dl) {
          if (parseSpp(statsEl.textContent || "") >= 3.0) break;
          await sleep(200);
        }
        await captureShot(shotName);
        await log("Captured " + shotName + " (" + (statsEl.textContent || "") + ")");
      };
      await signReplay("Cantilever Sign Closeup", [27.199, 0.176, 10.917], -1.5708, -0.05, 0.048, 40.0, "exp_street_sign_closeup.png");
      await signReplay("Pole Sign Closeup", [27.185, 0.157, 11.061], -1.5708, -0.02, 0.048, 40.0, "exp_pole_sign_closeup.png");

      // Restore street replay target for export round-trip check
      const rdt = new DataTransfer();
      rdt.items.add(new File([streetJson], "street.json", { type: "application/json" }));
      inp.files = rdt.files;
      inp.dispatchEvent(new Event("change"));
      await sleep(300);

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
      out.exportTargetErr = Number(Math.hypot(tgt[0] - 26.9, tgt[1] - 0.08, tgt[2] - 11.2).toFixed(6));
      await log("Export round-trip: preset=" + out.exportPreset + " target=[" + tgt.map((v) => v.toFixed(2)) + "] err=" + out.exportTargetErr);

      // Drive Mode 3D Physics E2E check on Taipei City (Ren'ai Rd Sec. 4)
      const driveBtn = document.querySelector('[data-role="drive-btn"]');
      const driveHud = document.querySelector('[data-role="drive-hud"]');
      const appRoot = document.querySelector(".rt-app");
      if (!driveBtn || !driveHud || !appRoot) throw new Error("Missing drive UI elements");
      driveBtn.click();
      const drvDl = Date.now() + 60000;
      while (Date.now() < drvDl) {
        const ds = window.__rtDriveStats;
        if (ds && ds.active && ds.triCount > 300 && ds.lodReady && ds.detailLodTier === 0 && ds.r0CoversCar && ds.lodRebuilds >= 1) break;
        await sleep(120);
      }
      const dsInit = window.__rtDriveStats;
      if (!(dsInit && dsInit.active && dsInit.triCount > 300)) {
        throw new Error("Drive Mode failed to initialize: " + JSON.stringify(dsInit));
      }
      if (!(dsInit.lodReady && dsInit.detailLodTier === 0 && dsInit.r0CoversCar && dsInit.lodRebuilds >= 1)) {
        throw new Error("Drive Mode LOD / Ground Detail did not update around car: " + JSON.stringify(dsInit));
      }
      const bounceInp = document.querySelector('input[data-role="bounces"]');
      const reprojChk = document.querySelector('input[data-role="temporal-reproject"]');
      if (!(dsInit.bounces === 1 && dsInit.temporalReproject === false &&
            Number(bounceInp.value) === 1 && reprojChk.checked === false)) {
        throw new Error("Drive Mode did not switch to Max Bounces=1 & Temporal Reproject=Off: " + JSON.stringify({ dsInit, bounceVal: bounceInp.value, reprojVal: reprojChk.checked }));
      }
      await log("Drive Mode LOD + Defaults OK: " + JSON.stringify(dsInit));
      if (getComputedStyle(driveHud).display === "none") {
        throw new Error("Drive HUD did not become visible");
      }
      const hudW0 = driveHud.getBoundingClientRect().width;
      const gasBtn = document.querySelector('[data-drv-hold="gas"]');
      if (!gasBtn) throw new Error("Missing data-drv-hold=gas button");
      const tsEv = new Event("touchstart", { bubbles: true, cancelable: true });
      gasBtn.dispatchEvent(tsEv);
      const touchHoldPrevented = tsEv.defaultPrevented === true;
      if (!touchHoldPrevented) {
        throw new Error("Hold button did not preventDefault on touchstart (may trigger mobile long-press vibration)");
      }
      // Hold throttle ("w") + light steer ("d") to drive down Ren'ai Blvd
      appRoot.dispatchEvent(new KeyboardEvent("keydown", { key: "w", bubbles: true }));
      await sleep(1200);
      appRoot.dispatchEvent(new KeyboardEvent("keydown", { key: "d", bubbles: true }));
      await sleep(500);
      appRoot.dispatchEvent(new KeyboardEvent("keyup", { key: "d", bubbles: true }));
      await sleep(300);
      appRoot.dispatchEvent(new KeyboardEvent("keyup", { key: "w", bubbles: true }));
      await sleep(250);
      const hudWFwd = driveHud.getBoundingClientRect().width;
      out.drive = Object.assign({}, window.__rtDriveStats, { stats: statsEl.textContent || "" });
      await captureShot("drive_taipei_webgpu.png");
      await log("Drive Mode OK: " + JSON.stringify(out.drive));
      if (!(out.drive.speedKmh > 5.0 && out.drive.grounded >= 3)) {
        throw new Error("Drive Mode physics check failed: " + JSON.stringify(out.drive));
      }
      // Flip upright button check: keeps car in place (does not teleport to spawn)
      const flipBtn = document.querySelector('[data-role="drv-flip"]');
      if (!flipBtn) throw new Error("Missing drv-flip button");
      const posBeforeFlip = window.__rtDriveStats.pos.slice();
      flipBtn.click();
      await sleep(250);
      const dsFlip = Object.assign({}, window.__rtDriveStats);
      const flipDrift = Math.hypot(dsFlip.pos[0] - posBeforeFlip[0], dsFlip.pos[2] - posBeforeFlip[2]);
      if (!(flipDrift < 0.05)) {
        throw new Error("Flip button did not keep car in place: " + JSON.stringify({ posBeforeFlip, dsFlip, flipDrift }));
      }
      out.driveFlip = { posBeforeFlip, posAfterFlip: dsFlip.pos, drift: Number(flipDrift.toFixed(4)) };
      await log("Drive Flip OK: " + JSON.stringify(out.driveFlip));
      // Reset car ("r") and hold reverse ("s") to verify automatic reverse engagement on WebGPU
      appRoot.dispatchEvent(new KeyboardEvent("keydown", { key: "r", bubbles: true }));
      appRoot.dispatchEvent(new KeyboardEvent("keyup", { key: "r", bubbles: true }));
      await sleep(200);
      appRoot.dispatchEvent(new KeyboardEvent("keydown", { key: "s", bubbles: true }));
      await sleep(1400);
      appRoot.dispatchEvent(new KeyboardEvent("keyup", { key: "s", bubbles: true }));
      await sleep(150);
      const hudWRev = driveHud.getBoundingClientRect().width;
      out.driveReverse = Object.assign({}, window.__rtDriveStats);
      out.driveHud = { hudW0: Number(hudW0.toFixed(2)), hudWFwd: Number(hudWFwd.toFixed(2)), hudWRev: Number(hudWRev.toFixed(2)), touchHoldPrevented };
      if (!(hudW0 > 200 && Math.abs(hudWFwd - hudW0) < 0.5 && Math.abs(hudWRev - hudW0) < 0.5)) {
        throw new Error("Drive HUD width changed across states: " + JSON.stringify(out.driveHud));
      }
      await log("Drive HUD Fixed Width + Touch OK: " + JSON.stringify(out.driveHud));
      await log("Drive Reverse OK: " + JSON.stringify(out.driveReverse));
      if (!(out.driveReverse.gear === -1 && out.driveReverse.speedKmh < -5.0)) {
        throw new Error("Drive Mode reverse check failed: " + JSON.stringify(out.driveReverse));
      }
      driveBtn.click();
      await sleep(200);
      if (!(Number(bounceInp.value) === 6 && reprojChk.checked === true)) {
        throw new Error("Exiting Drive Mode did not restore Max Bounces=6 & Temporal Reproject=On: " + JSON.stringify({ bounceVal: bounceInp.value, reprojVal: reprojChk.checked }));
      }
      out.driveRestore = { bounces: Number(bounceInp.value), temporalReproject: reprojChk.checked };
      await log("Drive Restore OK: " + JSON.stringify(out.driveRestore));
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
