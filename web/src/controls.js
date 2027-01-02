  // Controls binding + multi-device navigation (mouse / keyboard / touch / touchpad)
  sceneSel.addEventListener("change", () => loadScene(sceneSel.value));
  async function jumpOfficialViewById(vid) {
    if (!vid) return;
    try {
      await rtGotoCamera(vid);
      const opt = officialViewSel && officialViewSel.selectedOptions && officialViewSel.selectedOptions[0];
      showToast(`Angle: ${opt ? opt.textContent : vid}`);
    } catch (err) {
      console.warn("[official-view] jump failed:", err);
      showToast(`Angle error: ${err.message || err}`);
    }
  }
  function stepOfficialView(delta) {
    if (!officialViewSel) return;
    const opts = Array.from(officialViewSel.options).filter((o) => o.value);
    if (opts.length === 0) return;
    const curIdx = opts.findIndex((o) => o.value === officialViewSel.value);
    const nextIdx = curIdx < 0
      ? (delta >= 0 ? 0 : opts.length - 1)
      : (curIdx + delta + opts.length) % opts.length;
    officialViewSel.value = opts[nextIdx].value;
    jumpOfficialViewById(officialViewSel.value);
  }
  if (officialViewSel) {
    officialViewSel.addEventListener("change", () => {
      if (officialViewSel.value) jumpOfficialViewById(officialViewSel.value);
    });
  }
  if (officialViewPrevBtn) officialViewPrevBtn.addEventListener("click", () => stepOfficialView(-1));
  if (officialViewNextBtn) officialViewNextBtn.addEventListener("click", () => stepOfficialView(1));

  async function playSelectedOfficialMotion(mid) {
    const target = mid || (officialMotionSel && officialMotionSel.value) || "__builtin__";
    try {
      await rtPlayOfficialMotion(target);
    } catch (err) {
      console.warn("[official-motion] play failed:", err);
      showToast(`Motion error: ${err.message || err}`);
    }
  }
  if (officialMotionSel) {
    officialMotionSel.addEventListener("change", () => {
      if (officialMotionSel.value) playSelectedOfficialMotion(officialMotionSel.value);
    });
  }
  if (officialMotionPlayBtn) {
    officialMotionPlayBtn.addEventListener("click", () => playSelectedOfficialMotion(""));
  }
  function exportCameraJson() {
    const json = buildCameraSnapshotJson();
    const now = new Date();
    const pad = (n) => String(n).padStart(2, "0");
    const ts = `${now.getFullYear()}${pad(now.getMonth() + 1)}${pad(now.getDate())}_${pad(now.getHours())}${pad(now.getMinutes())}${pad(now.getSeconds())}`;
    const tag = state.sceneId === "__real_taipei" ? "taipei_city" : (state.sceneId === "__custom" ? "custom" : state.sceneId);
    const fname = `camera_${tag}_${ts}.json`;
    const blob = new Blob([json], { type: "application/json" });
    const url = URL.createObjectURL(blob);
    const a = document.createElement("a");
    a.href = url;
    a.download = fname;
    document.body.appendChild(a);
    a.click();
    a.remove();
    setTimeout(() => URL.revokeObjectURL(url), 1000);
    if (navigator.clipboard && navigator.clipboard.writeText) {
      navigator.clipboard.writeText(json).catch(() => {});
    }
    showToast(`Exported ${fname}`);
    statsEl.textContent = `Exported ${fname}`;
  }
  const cmdHistory = [];
  let cmdHistIdx = -1;
  function isCmdBarOpen() {
    return !!(cmdBarEl && cmdBarEl.style.display !== "none");
  }
  function setCmdHint(msg, isErr) {
    if (!cmdHintEl) return;
    cmdHintEl.textContent = msg;
    cmdHintEl.style.color = isErr ? "#fca5a5" : "#94a3b8";
  }
  function openCmdBar(prefill) {
    if (!cmdBarEl || !cmdInputEl) return;
    cmdBarEl.style.display = "";
    if (cmdBtn) cmdBtn.setAttribute("aria-pressed", "true");
    if (typeof prefill === "string") cmdInputEl.value = prefill;
    setCmdHint("Enter/Run to execute · Esc/✕ to close · ↑↓ history", false);
    cmdInputEl.focus({ preventScroll: true });
    const len = cmdInputEl.value.length;
    try { cmdInputEl.setSelectionRange(len, len); } catch {}
  }
  function closeCmdBar() {
    if (!cmdBarEl) return;
    cmdBarEl.style.display = "none";
    if (cmdBtn) cmdBtn.setAttribute("aria-pressed", "false");
    canvas.focus({ preventScroll: true });
  }
  function toggleCmdBar() {
    if (isCmdBarOpen()) closeCmdBar();
    else openCmdBar();
  }
  async function execCmdString(raw, fromInput) {
    const val = String(raw || "").trim();
    if (!val) return;
    if (cmdHistory[cmdHistory.length - 1] !== val) cmdHistory.push(val);
    if (cmdHistory.length > 40) cmdHistory.shift();
    cmdHistIdx = -1;
    try {
      const msg = await rtRunCommand(val);
      setCmdHint(msg || "OK", false);
      showToast(msg || "OK");
      const keepOpen = /^(help|\?|copy|views|motions|tours)$/i.test(val.split(/\s+/)[0]);
      if (fromInput && !keepOpen) {
        cmdInputEl.value = "";
        closeCmdBar();
      }
    } catch (err) {
      const em = (err && err.message) ? err.message : String(err);
      setCmdHint(em, true);
      showToast(`Cmd error: ${em}`);
    }
  }
  if (cmdBtn) cmdBtn.addEventListener("click", toggleCmdBar);
  if (btnGotoCam) btnGotoCam.addEventListener("click", toggleCmdBar);
  if (cmdCloseBtn) cmdCloseBtn.addEventListener("click", closeCmdBar);
  if (cmdRunBtn) cmdRunBtn.addEventListener("click", () => execCmdString(cmdInputEl ? cmdInputEl.value : "", true));
  if (cmdPasteBtn) {
    cmdPasteBtn.addEventListener("click", async () => {
      if (!cmdInputEl) return;
      let pasted = "";
      if (navigator.clipboard && typeof navigator.clipboard.readText === "function") {
        try {
          pasted = await navigator.clipboard.readText();
        } catch {}
      }
      if (pasted) {
        cmdInputEl.value = pasted.replace(/[\r\n]+/g, " ").trim();
        setCmdHint("Pasted clipboard — tap Run or press Enter", false);
      } else {
        cmdInputEl.focus({ preventScroll: true });
        try { cmdInputEl.select(); } catch {}
        let okExec = false;
        try { okExec = !!(document.execCommand && document.execCommand("paste")); } catch {}
        if (!okExec || !cmdInputEl.value) {
          setCmdHint("Press Ctrl+V / ⌘V (or long-press inside the input box) to paste", false);
        } else {
          cmdInputEl.value = cmdInputEl.value.replace(/[\r\n]+/g, " ").trim();
          setCmdHint("Pasted clipboard — tap Run or press Enter", false);
        }
      }
      cmdInputEl.focus({ preventScroll: true });
    });
  }
  if (cmdInputEl) {
    cmdInputEl.addEventListener("paste", (e) => {
      const txt = e.clipboardData ? e.clipboardData.getData("text") : "";
      if (txt && /[\r\n]/.test(txt)) {
        e.preventDefault();
        const clean = txt.replace(/[\r\n]+/g, " ").trim();
        const s = cmdInputEl.selectionStart ?? cmdInputEl.value.length;
        const en = cmdInputEl.selectionEnd ?? cmdInputEl.value.length;
        cmdInputEl.value = cmdInputEl.value.slice(0, s) + clean + cmdInputEl.value.slice(en);
        const pos = s + clean.length;
        try { cmdInputEl.setSelectionRange(pos, pos); } catch {}
      }
      setCmdHint("Pasted — tap Run or press Enter", false);
    });
  }
  window.addEventListener("paste", (e) => {
    if (!isCmdBarOpen() || !cmdInputEl || e.target === cmdInputEl) return;
    const txt = e.clipboardData ? e.clipboardData.getData("text") : "";
    if (!txt) return;
    e.preventDefault();
    cmdInputEl.value = txt.replace(/[\r\n]+/g, " ").trim();
    cmdInputEl.focus({ preventScroll: true });
    setCmdHint("Pasted — tap Run or press Enter", false);
  });
  if (cmdChipsEl) {
    cmdChipsEl.addEventListener("click", (e) => {
      const chip = e.target && e.target.closest ? e.target.closest(".rt-cmd-chip") : null;
      if (!chip) return;
      const runCmd = chip.getAttribute("data-cmd");
      const fill = chip.getAttribute("data-fill");
      if (runCmd) {
        if (cmdInputEl) cmdInputEl.value = runCmd;
        execCmdString(runCmd, true);
      } else if (fill && cmdInputEl) {
        cmdInputEl.value = fill;
        cmdInputEl.focus({ preventScroll: true });
        try { cmdInputEl.setSelectionRange(fill.length, fill.length); } catch {}
      }
    });
  }
  if (cmdBarEl) {
    const stopOnly = (e) => { e.stopPropagation(); };
    for (const ev of ["pointerdown", "pointermove", "pointerup", "touchstart", "touchmove", "touchend", "wheel", "dblclick"]) {
      cmdBarEl.addEventListener(ev, stopOnly, { passive: true });
    }
    cmdBarEl.addEventListener("keydown", (e) => {
      e.stopPropagation();
      if (e.key === "Escape") {
        e.preventDefault();
        closeCmdBar();
      } else if (e.key === "Enter") {
        e.preventDefault();
        execCmdString(cmdInputEl ? cmdInputEl.value : "", true);
      } else if (e.key === "ArrowUp" && cmdHistory.length > 0 && cmdInputEl) {
        e.preventDefault();
        cmdHistIdx = cmdHistIdx < 0 ? cmdHistory.length - 1 : Math.max(0, cmdHistIdx - 1);
        cmdInputEl.value = cmdHistory[cmdHistIdx];
      } else if (e.key === "ArrowDown" && cmdHistory.length > 0 && cmdInputEl) {
        e.preventDefault();
        if (cmdHistIdx >= 0) {
          cmdHistIdx++;
          if (cmdHistIdx >= cmdHistory.length) { cmdHistIdx = -1; cmdInputEl.value = ""; }
          else cmdInputEl.value = cmdHistory[cmdHistIdx];
        }
      }
    });
    for (const ev of ["keyup", "keypress"]) cmdBarEl.addEventListener(ev, stopOnly);
  }
  if (btnExportCam) btnExportCam.addEventListener("click", exportCameraJson);
  btnResetCam.addEventListener("click", () => loadScene(state.sceneId));
  btnResetAccum.addEventListener("click", () => { state.frame = 0; state.sceneResetSeq++; });
  if (adaptiveChk) {
    adaptiveChk.addEventListener("change", () => {
      state.adaptive60 = !!adaptiveChk.checked;
      state.frame = 0;
      state.sceneResetSeq++;
    });
  }
  if (reprojectChk) {
    reprojectChk.addEventListener("change", () => {
      state.temporalReproject = !!reprojectChk.checked;
      state.frame = 0;
      state.sceneResetSeq++;
    });
  }
  btnLoad.addEventListener("click", () => fileInput.click());
  function toggleTour() {
    if (!state.scriptPlaying) {
      if (!state.cameraScript) {
        if (officialMotionSel && officialMotionSel.value && officialMotionSel.value !== "__builtin__") {
          playSelectedOfficialMotion(officialMotionSel.value);
          return;
        }
        state.cameraScript = buildBuiltinTourForScene(state.sceneId);
      }
      if (!state.cameraScript.loop && state.scriptTime >= state.cameraScript.duration - 1e-4) state.scriptTime = 0;
      state.scriptPlaying = true;
    } else {
      state.scriptPlaying = false;
    }
    updateTourButton();
  }
  if (btnTour) btnTour.addEventListener("click", toggleTour);
  if (driveBtn) driveBtn.addEventListener("click", toggleDriveMode);
  if (toggleDriveBtn) toggleDriveBtn.addEventListener("click", toggleDriveMode);
  if (drvCamBtn) drvCamBtn.addEventListener("click", cycleDriveCam);
  if (drvFlipBtn) drvFlipBtn.addEventListener("click", flipDriveCar);
  if (drvResetBtn) drvResetBtn.addEventListener("click", resetDriveCar);
  if (driveHudEl) {
    for (const ev of ["pointerdown", "pointermove", "pointerup", "pointercancel", "dblclick"]) {
      driveHudEl.addEventListener(ev, e => e.stopPropagation());
    }
  }
  const isTouchDevice = (typeof window !== "undefined") &&
    ((window.matchMedia && window.matchMedia("(pointer: coarse)").matches) || "ontouchstart" in window);
  if (isTouchDevice) {
    stage.querySelectorAll("button").forEach((btn) => {
      const title = btn.getAttribute("title");
      if (title) {
        if (!btn.getAttribute("aria-label")) btn.setAttribute("aria-label", title);
        btn.removeAttribute("title");
      }
    });
  }
  root.querySelectorAll("[data-drv-hold]").forEach((btn) => {
    const key = btn.getAttribute("data-drv-hold");
    const activeIds = new Set();
    const sync = () => {
      const active = activeIds.size > 0;
      state.driveTouchInput[key] = active;
      btn.classList.toggle("rt-dt-active", active);
    };
    for (const ev of ["touchstart", "touchmove", "touchend", "touchcancel"]) {
      btn.addEventListener(ev, (e) => { e.preventDefault(); e.stopPropagation(); }, { passive: false });
    }
    btn.addEventListener("contextmenu", (e) => { e.preventDefault(); e.stopPropagation(); });
    btn.addEventListener("pointerdown", (e) => {
      e.stopPropagation();
      e.preventDefault();
      try { btn.setPointerCapture(e.pointerId); } catch {}
      activeIds.add(e.pointerId);
      sync();
    });
    const endHold = (e) => {
      e.stopPropagation();
      activeIds.delete(e.pointerId);
      sync();
    };
    btn.addEventListener("pointerup", endHold);
    btn.addEventListener("pointercancel", endHold);
    btn.addEventListener("lostpointercapture", endHold);
    window.addEventListener("blur", () => { activeIds.clear(); sync(); });
  });
  if (btnRealTaipei) btnRealTaipei.addEventListener("click", () => loadRealTaipeiCity());
  if (groundResSel) groundResSel.addEventListener("change", async () => {
    const res = parseInt(groundResSel.value, 10) || 2048;
    const active = (state.sceneId === "__real_taipei" && realTaipeiSceneObj) ? realTaipeiSceneObj
      : (state.sceneId === "__custom" && customSceneObj) ? customSceneObj : null;
    if (!active || (!active.rtbBuf && !active.rtpBuf)) return;
    statsEl.textContent = `Synthesizing ${res}px ground...`;
    try {
      const oldHandle = active.wasmHandle || 0;
      const rebuilt = active.rtpBuf
        ? await wasmLoadRtp(active.rtpBuf, active.name, res, state.triBudget)
        : await wasmLoadRtb(active.rtbBuf, active.name, res);
      if (state.sceneId === "__real_taipei") realTaipeiSceneObj = rebuilt;
      else customSceneObj = rebuilt;
      loadScene(state.sceneId);
      if (oldHandle && oldHandle !== rebuilt.wasmHandle) wasmDestroyScene(oldHandle);
    } catch (err) {
      console.error("Ground resynth failed:", err);
      statsEl.textContent = `Ground synth failed: ${err.message || err}`;
    }
  });
  fileInput.addEventListener("change", () => { if (fileInput.files.length) loadUserFiles(fileInput.files); });
  stage.addEventListener("dragover", e => { e.preventDefault(); stage.classList.add("rt-drop-active"); });
  stage.addEventListener("dragleave", () => stage.classList.remove("rt-drop-active"));
  stage.addEventListener("drop", e => {
    e.preventDefault(); stage.classList.remove("rt-drop-active");
    if (e.dataTransfer && e.dataTransfer.files.length) loadUserFiles(e.dataTransfer.files);
  });

  const bindRange = (role, onVal, fmt, resetAccum) => {
    const el = root.querySelector(`input[data-role="${role}"]`);
    const vl = root.querySelector(`[data-val="${role}"]`);
    el.addEventListener("input", () => {
      const v = Number(el.value);
      onVal(v);
      vl.textContent = fmt(v);
      if (resetAccum) { state.frame = 0; state.sceneResetSeq++; }
    });
  };
  const SPEED_PRESETS = [
    { v: 0.25, label: "Walk" },
    { v: 1.5, label: "Street" },
    { v: 5.0, label: "Cruise" },
    { v: 18.0, label: "Skyline" }
  ];
  const MOTION_SPEED_PRESETS = [
    { v: 0.25, label: "Slow-Mo" },
    { v: 0.5, label: "Half" },
    { v: 1.0, label: "Normal" },
    { v: 2.0, label: "Fast" },
    { v: 4.0, label: "Turbo" }
  ];
  let toastTimer = 0;
  function showToast(msg) {
    if (!toastEl) return;
    toastEl.textContent = msg;
    toastEl.classList.add("rt-toast-show");
    if (toastTimer) clearTimeout(toastTimer);
    toastTimer = setTimeout(() => { toastEl.classList.remove("rt-toast-show"); }, 900);
  }
  function syncSpeedHud() {
    if (!speedPresetBtn) return;
    if (state.scriptPlaying) {
      speedPresetBtn.textContent = `${state.scriptSpeed.toFixed(2)}\u00d7`;
      speedPresetBtn.title = "Motion Speed — tap to cycle Slow-Mo / Half / Normal / Fast / Turbo ([ / ])";
    } else {
      speedPresetBtn.textContent = `${state.moveSpeed.toFixed(2)}\u00d7`;
      speedPresetBtn.title = "Tap to cycle Walk / Street / Cruise / Skyline ([ / ])";
    }
  }
  function setScriptSpeed(val, announce = false, labelPrefix = "") {
    let v = Math.max(0.0625, Math.min(16.0, val));
    if (Math.abs(v - 1.0) < 0.04) v = 1.0;
    state.scriptSpeed = v;
    syncSpeedHud();
    if (announce) {
      showToast(labelPrefix ? `Motion Speed: ${labelPrefix} (${v.toFixed(2)}\u00d7)` : `Motion Speed: ${v.toFixed(2)}\u00d7`);
    }
  }
  function setMoveSpeed(val, announce = false, labelPrefix = "") {
    state.moveSpeed = Math.max(0.02, Math.min(50.0, val));
    const el = root.querySelector('input[data-role="move-speed"]');
    const vl = root.querySelector('[data-val="move-speed"]');
    if (el) el.value = String(Math.min(25.0, Math.max(0.05, state.moveSpeed)));
    if (vl) vl.textContent = state.moveSpeed.toFixed(2);
    syncSpeedHud();
    if (announce) {
      showToast(labelPrefix ? `Speed: ${labelPrefix} (${state.moveSpeed.toFixed(2)}\u00d7)` : `Speed: ${state.moveSpeed.toFixed(2)}\u00d7`);
    }
  }
  if (speedHud) {
    for (const ev of ["pointerdown", "pointermove", "pointerup", "pointercancel", "dblclick"]) {
      speedHud.addEventListener(ev, e => e.stopPropagation());
    }
  }
  if (speedDownBtn) speedDownBtn.addEventListener("click", () => {
    if (state.scriptPlaying) setScriptSpeed(state.scriptSpeed / 1.5, true);
    else setMoveSpeed(state.moveSpeed / 1.5, true);
  });
  if (speedUpBtn) speedUpBtn.addEventListener("click", () => {
    if (state.scriptPlaying) setScriptSpeed(state.scriptSpeed * 1.5, true);
    else setMoveSpeed(state.moveSpeed * 1.5, true);
  });
  if (speedPresetBtn) speedPresetBtn.addEventListener("click", () => {
    if (state.scriptPlaying) {
      const next = MOTION_SPEED_PRESETS.find(p => p.v > state.scriptSpeed * 1.08) || MOTION_SPEED_PRESETS[0];
      setScriptSpeed(next.v, true, next.label);
    } else {
      const next = SPEED_PRESETS.find(p => p.v > state.moveSpeed * 1.08) || SPEED_PRESETS[0];
      setMoveSpeed(next.v, true, next.label);
    }
  });

  function setOverlayEnabled(enabled, announce = false) {
    state.overlayEnabled = !!enabled;
    if (navOverlayEl) navOverlayEl.style.display = state.overlayEnabled ? "flex" : "none";
    if (overlayBtn) overlayBtn.setAttribute("aria-pressed", state.overlayEnabled ? "true" : "false");
    if (overlayChk) overlayChk.checked = state.overlayEnabled;
    if (state.overlayEnabled) {
      if (rtIsTaipeiScene()) ensureRoadLabelsLoaded();
      if (typeof rtSyncRoadTextureOverlay === "function") rtSyncRoadTextureOverlay(true);
      updateNavOverlay(true);
    } else {
      if (typeof rtClearHoveredRoad === "function") rtClearHoveredRoad();
      if (typeof rtSyncRoadTextureOverlay === "function") rtSyncRoadTextureOverlay(true);
    }
    if (announce) showToast(state.overlayEnabled ? "Road Texture Overlay: On" : "Road Texture Overlay: Off");
  }
  function toggleOverlay() {
    setOverlayEnabled(!state.overlayEnabled, true);
  }
  if (overlayBtn) overlayBtn.addEventListener("click", () => { toggleOverlay(); canvas.focus({ preventScroll: true }); });
  if (overlayChk) overlayChk.addEventListener("change", () => setOverlayEnabled(overlayChk.checked, false));

  function isStageFullscreen() {
    return document.fullscreenElement === stage ||
      document.webkitFullscreenElement === stage ||
      stage.classList.contains("rt-pseudo-fs");
  }
  function syncFullscreenUi() {
    const active = isStageFullscreen();
    if (fullscreenBtn) {
      fullscreenBtn.setAttribute("aria-pressed", active ? "true" : "false");
      fullscreenBtn.title = active ? "Exit Fullscreen (F / Esc)" : "Toggle Fullscreen (F)";
      fullscreenBtn.innerHTML = active ? "&#x2715;" : "&#x26F6;";
    }
    if (state.overlayEnabled) updateNavOverlay(true);
  }
  async function toggleFullscreen() {
    if (isStageFullscreen()) {
      stage.classList.remove("rt-pseudo-fs");
      try {
        if (document.fullscreenElement && document.exitFullscreen) await document.exitFullscreen();
        else if (document.webkitFullscreenElement && document.webkitExitFullscreen) document.webkitExitFullscreen();
      } catch {}
      syncFullscreenUi();
      showToast("Fullscreen: Off");
    } else {
      let entered = false;
      try {
        if (stage.requestFullscreen) { await stage.requestFullscreen(); entered = true; }
        else if (stage.webkitRequestFullscreen) { stage.webkitRequestFullscreen(); entered = true; }
      } catch {
        entered = false;
      }
      if (!entered) {
        stage.classList.add("rt-pseudo-fs");
      }
      syncFullscreenUi();
      showToast("Fullscreen: On");
    }
    canvas.focus({ preventScroll: true });
  }
  if (fullscreenBtn) fullscreenBtn.addEventListener("click", () => { toggleFullscreen(); });
  document.addEventListener("fullscreenchange", syncFullscreenUi);
  document.addEventListener("webkitfullscreenchange", syncFullscreenUi);

  bindRange("bounces", v => state.bounces = v | 0, v => String(v | 0), true);
  bindRange("exposure", v => state.exposure = v, v => v.toFixed(2), false);
  bindRange("fov", v => state.fov = v, v => String(Math.round(v)), true);
  bindRange("move-speed", v => setMoveSpeed(v, false), v => v.toFixed(2), false);
  bindRange("roughness", v => { state.roughness = v; packRoughness(); }, v => v.toFixed(2), true);
  bindRange("sky", v => state.sky = v, v => v.toFixed(2), true);

  function getViewportHeightCss() {
    return Math.max(1, canvas.clientHeight || canvas.height || 480);
  }
  function getFovRadPerPx(vh) {
    // Screen-center pinhole derivative: 1 CSS pixel subtends 2 * tan(fov / 2) / H radians.
    const fovRad = (state.fov * Math.PI) / 180.0;
    return (2.0 * Math.tan(fovRad * 0.5)) / Math.max(1, vh);
  }
  function panCameraScaled(dx, dy, worldPerPx) {
    stopTourIfPlaying();
    const cam = computeCamera(canvas.width / canvas.height);
    for (let i = 0; i < 3; i++) state.target[i] += cam.right[i] * (-dx * worldPerPx) + cam.up[i] * (dy * worldPerPx);
    state.frame = 0;
    state.lastMoveAt = performance.now();
  }
  function panCamera(dx, dy) {
    const effDist = state.distance <= 0.25 ? Math.max(0.02, state.moveSpeed * 0.16) : state.distance;
    panCameraScaled(dx, dy, effDist * 0.0022);
  }
  function dollyFreeCamera(pinchPx, vh) {
    // Linear, symmetric forward/backward translation independent of hidden orbit `state.distance`.
    stopTourIfPlaying();
    const cam = computeCamera(canvas.width / canvas.height);
    const step = (pinchPx / Math.max(1, vh)) * state.moveSpeed * 2.0;
    for (let i = 0; i < 3; i++) state.target[i] += cam.forward_aspect[i] * step;
    state.frame = 0;
    state.lastMoveAt = performance.now();
  }
  function lookCameraAngles(dYaw, dPitch) {
    stopTourIfPlaying();
    const eye = computeCamera(canvas.width / canvas.height).origin_fov;
    state.yaw += dYaw;
    state.pitch = Math.max(-1.45, Math.min(1.45, state.pitch + dPitch));
    const cp = Math.cos(state.pitch);
    state.target[0] = eye[0] - Math.sin(state.yaw) * cp * state.distance;
    state.target[1] = eye[1] - Math.sin(state.pitch) * state.distance;
    state.target[2] = eye[2] - Math.cos(state.yaw) * cp * state.distance;
    state.frame = 0;
    state.lastMoveAt = performance.now();
  }
  function lookCamera(dx, dy) {
    lookCameraAngles(-dx * 0.007, dy * 0.007);
  }
  function orbitCameraAngles(dYaw, dPitch) {
    stopTourIfPlaying();
    state.yaw += dYaw;
    state.pitch = Math.max(-1.45, Math.min(1.45, state.pitch + dPitch));
    state.frame = 0;
    state.lastMoveAt = performance.now();
  }
  function orbitCamera(dx, dy) {
    orbitCameraAngles(-dx * 0.007, dy * 0.007);
  }
  function dollyZoomByRatio(ratio) {
    if (!Number.isFinite(ratio) || ratio <= 0) return;
    stopTourIfPlaying();
    const MIN_DIST = 0.2, MAX_DIST = 500.0;
    const nextDist = state.distance * ratio;
    if (ratio < 1.0 && nextDist < MIN_DIST) {
      const remRatio = state.distance > MIN_DIST ? (nextDist / MIN_DIST) : ratio;
      state.distance = MIN_DIST;
      const cam = computeCamera(canvas.width / canvas.height);
      const baseStep = Math.max(0.015, state.moveSpeed * 0.14);
      const step = baseStep * Math.max(0.0, -Math.log(Math.max(remRatio, 0.05)));
      for (let i = 0; i < 3; i++) state.target[i] += cam.forward_aspect[i] * step;
    } else {
      state.distance = Math.max(MIN_DIST, Math.min(MAX_DIST, nextDist));
    }
    state.frame = 0;
    state.lastMoveAt = performance.now();
  }
  function zoomCamera(delta) {
    dollyZoomByRatio(Math.exp(-delta * 0.12));
  }
  function cycleScene() {
    const ids = Array.from(sceneSel.options).map(o => o.value);
    const next = ids[(ids.indexOf(state.sceneId) + 1) % ids.length];
    sceneSel.value = next;
    loadScene(next);
  }

  const pointers = new Map();
  let pointerButtonPan = false, lastTapTime = 0, lastTapX = 0, lastTapY = 0;
  let downX = 0, downY = 0, downMoved = false, prevPinchDist = 0, prevMidX = 0, prevMidY = 0;
  let prevTwistAng = 0, twistAccum = 0, twistEngaged = false;
  let touchHadMulti = false, touch1fSnap = null;
  const TWIST_MIN_SEP_PX = 28.0, TWIST_DEADZONE_RAD = 0.22, TWIST_SPEED_GAIN = 0.85;
  const wrapPi = (a) => {
    while (a > Math.PI) a -= 2 * Math.PI;
    while (a <= -Math.PI) a += 2 * Math.PI;
    return a;
  };
  const updateTwoFingerAnchor = () => {
    const arr = Array.from(pointers.values());
    if (arr.length >= 2) {
      prevMidX = (arr[0].x + arr[1].x) * 0.5; prevMidY = (arr[0].y + arr[1].y) * 0.5;
      prevPinchDist = Math.hypot(arr[1].x - arr[0].x, arr[1].y - arr[0].y);
      prevTwistAng = Math.atan2(arr[1].y - arr[0].y, arr[1].x - arr[0].x);
    }
    twistAccum = 0; twistEngaged = false;
  };
  const isInsideCmdBar = (el) => {
    const node = (el && el.nodeType === 3) ? el.parentElement : el;
    return !!(node && node.closest && node.closest(".rt-cmd-bar"));
  };
  stage.addEventListener("contextmenu", e => { if (isInsideCmdBar(e.target)) return; e.preventDefault(); e.stopPropagation(); }, { capture: true });
  stage.addEventListener("selectstart", e => { if (isInsideCmdBar(e.target)) return; e.preventDefault(); });
  stage.addEventListener("dragstart", e => e.preventDefault());
  canvas.addEventListener("touchstart", e => e.preventDefault(), { passive: false });
  canvas.addEventListener("dblclick", () => loadScene(state.sceneId));
  const onCanvasPointerDown = e => {
    canvas.focus({ preventScroll: true });
    try { canvas.setPointerCapture(e.pointerId); } catch {}
    pointers.set(e.pointerId, { x: e.clientX, y: e.clientY });
    if (pointers.size === 1) {
      pointerButtonPan = (e.button === 1 || e.button === 2 || e.shiftKey);
      downX = e.clientX; downY = e.clientY; downMoved = false;
    } else if (pointers.size >= 2) {
      pointerButtonPan = false; downMoved = true; updateTwoFingerAnchor();
      if (!touchHadMulti) {
        touchHadMulti = true;
        if (touch1fSnap) {
          // Undo any accidental 1-finger pre-rotation (and motion pause) before the 2nd finger landed.
          state.target = touch1fSnap.target.slice();
          state.yaw = touch1fSnap.yaw;
          state.pitch = touch1fSnap.pitch;
          state.distance = touch1fSnap.distance;
          if (touch1fSnap.scriptPlaying && state.cameraScript) {
            state.scriptPlaying = true;
            updateTourButton();
          }
          state.frame = 0;
          state.lastMoveAt = performance.now();
          touch1fSnap = null;
        }
      }
    }
  };
  canvas.addEventListener("pointerdown", onCanvasPointerDown);
  canvas.addEventListener("pointermove", e => {
    const prev = pointers.get(e.pointerId);
    if (!prev) {
      if (pointers.size === 0 && state.overlayEnabled && typeof rtPickRoadAtClientPos === "function") {
        rtPickRoadAtClientPos(e.clientX, e.clientY);
      }
      return;
    }
    const dx = e.clientX - prev.x, dy = e.clientY - prev.y;
    prev.x = e.clientX; prev.y = e.clientY;
    const tapSlop = (e.pointerType === "touch") ? 10 : 6;
    if (Math.hypot(e.clientX - downX, e.clientY - downY) > tapSlop) downMoved = true;
    if (pointers.size >= 2) {
      const arr = Array.from(pointers.values());
      const midX = (arr[0].x + arr[1].x) * 0.5, midY = (arr[0].y + arr[1].y) * 0.5;
      const dx2 = arr[1].x - arr[0].x, dy2 = arr[1].y - arr[0].y;
      const dist = Math.hypot(dx2, dy2);
      const ang = Math.atan2(dy2, dx2);
      if (!state.scriptPlaying) {
        const vh = getViewportHeightCss();
        const rpp = getFovRadPerPx(vh);
        const dDist = dist - prevPinchDist;
        if (dragSel.value === "orbit") {
          panCameraScaled(midX - prevMidX, midY - prevMidY, state.distance * rpp);
          if (prevPinchDist > 0 && dDist !== 0) {
            dollyZoomByRatio(Math.exp(-(dDist / vh) * 3.5));
          }
        } else {
          // Free-fly Look mode: linear, FOV/height-normalized pan & symmetric dolly driven solely by moveSpeed
          // (eliminates hidden orbit `distance` cliffs, forward/back asymmetry, and high-Hz pinch deadband drops).
          panCameraScaled(midX - prevMidX, midY - prevMidY, state.moveSpeed * 1.5 * rpp);
          if (prevPinchDist > 0 && dDist !== 0) {
            dollyFreeCamera(dDist, vh);
          }
        }
      }
      if (dist >= TWIST_MIN_SEP_PX && prevPinchDist >= TWIST_MIN_SEP_PX) {
        const dAng = wrapPi(ang - prevTwistAng);
        let emitRot = 0;
        if (!twistEngaged) {
          twistAccum += dAng;
          if (Math.abs(twistAccum) >= TWIST_DEADZONE_RAD) {
            twistEngaged = true;
            emitRot = twistAccum > 0 ? (twistAccum - TWIST_DEADZONE_RAD) : (twistAccum + TWIST_DEADZONE_RAD);
          }
        } else {
          emitRot = dAng;
        }
        if (Math.abs(emitRot) > 1e-4) {
          const fac = Math.exp(emitRot * TWIST_SPEED_GAIN);
          if (state.scriptPlaying) setScriptSpeed(state.scriptSpeed * fac, true);
          else setMoveSpeed(state.moveSpeed * fac, true);
        }
      }
      prevMidX = midX; prevMidY = midY; prevPinchDist = dist; prevTwistAng = ang;
    } else if (pointers.size === 1 && (dx !== 0 || dy !== 0)) {
      if (e.pointerType === "touch") {
        // After any 2-finger gesture, suppress 1-finger movement/rotation until ALL fingers leave the screen.
        if (touchHadMulti) return;
        const vh = getViewportHeightCss();
        const rpp = getFovRadPerPx(vh);
        if (pointerButtonPan || dragSel.value === "pan") {
          panCameraScaled(dx, dy, state.moveSpeed * 1.5 * rpp);
        } else if (dragSel.value === "zoom") {
          dollyFreeCamera(-dy, vh);
        } else {
          if (!touch1fSnap) {
            touch1fSnap = {
              target: state.target.slice(),
              yaw: state.yaw,
              pitch: state.pitch,
              distance: state.distance,
              scriptPlaying: state.scriptPlaying
            };
          }
          // Inverted grab-the-scene 1-finger rotation matched 1:1 to current FOV & viewport height.
          const dYaw = (dx * rpp) / Math.max(Math.cos(state.pitch), 0.25);
          const dPitch = -dy * rpp;
          if (dragSel.value === "orbit") orbitCameraAngles(dYaw, dPitch);
          else lookCameraAngles(dYaw, dPitch);
        }
      } else {
        if (pointerButtonPan) panCamera(dx, dy);
        else if (dragSel.value === "pan") panCamera(dx, dy);
        else if (dragSel.value === "zoom") zoomCamera(-dy * 0.05);
        else if (dragSel.value === "orbit") orbitCamera(dx, dy);
        else lookCamera(dx, dy);
      }
    }
  });
  const endPointer = e => {
    if (e.type === "pointerup" && pointers.size === 1 && !downMoved && !touchHadMulti && e.pointerType === "touch") {
      const now = performance.now();
      if (now - lastTapTime < 300 && Math.hypot(e.clientX - lastTapX, e.clientY - lastTapY) < 24) {
        loadScene(state.sceneId); lastTapTime = 0;
      } else {
        lastTapTime = now; lastTapX = e.clientX; lastTapY = e.clientY;
        if (state.overlayEnabled && typeof rtPickRoadAtClientPos === "function") {
          rtPickRoadAtClientPos(e.clientX, e.clientY);
        }
      }
    }
    pointers.delete(e.pointerId);
    if (pointers.size === 2) updateTwoFingerAnchor();
    if (pointers.size === 0) {
      pointerButtonPan = false;
      touchHadMulti = false;
      touch1fSnap = null;
    }
  };
  canvas.addEventListener("pointerup", endPointer);
  canvas.addEventListener("pointercancel", endPointer);
  canvas.addEventListener("lostpointercapture", endPointer);
  window.addEventListener("blur", () => {
    pointers.clear();
    pointerButtonPan = false;
    touchHadMulti = false;
    touch1fSnap = null;
  });
  canvas.addEventListener("pointerleave", e => {
    // Touch taps fire a synthetic pointerleave immediately after pointerup; preserve tap highlights.
    if (e.pointerType !== "touch" && typeof rtClearHoveredRoad === "function") rtClearHoveredRoad();
  });
  const onCanvasWheel = e => {
    e.preventDefault();
    const sc = e.deltaMode === 1 ? 16 : (e.deltaMode === 2 ? 320 : 1);
    const dx = e.deltaX * sc, dy = e.deltaY * sc;
    if (e.ctrlKey) { zoomCamera(-dy * 0.035); return; }
    if (scrollSel.value === "pan" || e.shiftKey) panCamera(-dx * 0.65, -dy * 0.65);
    else {
      if (dx !== 0) panCamera(-dx * 0.65, 0);
      if (dy !== 0) zoomCamera(-Math.max(-2.5, Math.min(2.5, dy / 100.0)));
    }
  };
  canvas.addEventListener("wheel", onCanvasWheel, { passive: false });

  const heldKeys = new Set(); let shiftHeld = false;
  const isTyping = el => el && (el.tagName === "INPUT" || el.tagName === "SELECT" || el.tagName === "TEXTAREA");
  root.addEventListener("keydown", e => {
    shiftHeld = e.shiftKey;
    if (isTyping(e.target) || e.ctrlKey || e.metaKey || e.altKey) return;
    const k = e.key.toLowerCase();
    if (k === "escape" && stage.classList.contains("rt-pseudo-fs")) {
      stage.classList.remove("rt-pseudo-fs");
      syncFullscreenUi();
      return;
    }
    const ok = ["arrowup","arrowdown","arrowleft","arrowright","w","a","s","d","q","e","v","u","tab"," ","+","=","-","_","[","]","r","n","p","c","g","/","`","o","f","1","2","3","4","0"].includes(k);
    if (!ok) return;
    if (k.startsWith("arrow") || k === "+" || k === "=" || k === "-" || k === "[" || k === "]" || k === "g" || k === "/" || k === "`" || (state.driveMode && (k === " " || k === "tab"))) e.preventDefault();
    if (k === "v") { toggleDriveMode(); return; }
    if (k === "u" && state.driveMode) { flipDriveCar(); return; }
    if (k === "tab" && state.driveMode) { cycleDriveCam(); return; }
    if (k === "o") { toggleOverlay(); return; }
    if (k === "f") { toggleFullscreen(); return; }
    if (k === "p") { toggleTour(); return; }
    if (k === "g" || k === "/" || k === "`") { openCmdBar(); return; }
    if (k === "c") { exportCameraJson(); return; }
    if (k === "[" || k === "]") {
      if (state.scriptPlaying) setScriptSpeed(k === "[" ? state.scriptSpeed / 1.5 : state.scriptSpeed * 1.5, true);
      else setMoveSpeed(k === "[" ? state.moveSpeed / 1.5 : state.moveSpeed * 1.5, true);
      return;
    }
    if (k === "r") {
      if (state.driveMode) resetDriveCar();
      else loadScene(state.sceneId);
      return;
    }
    if (k === "n") { cycleScene(); return; }
    if (k === "1") { sceneSel.value = "showcase"; loadScene("showcase"); return; }
    if (k === "2") { sceneSel.value = "cornell_orbs"; loadScene("cornell_orbs"); return; }
    if (k === "3") { sceneSel.value = "crystal_shrine"; loadScene("crystal_shrine"); return; }
    if (k === "4") { sceneSel.value = "taipei_city"; loadScene("taipei_city"); return; }
    if (k === "0") { state.frame = 0; state.sceneResetSeq++; return; }
    heldKeys.add(k);
  });
  root.addEventListener("keyup", e => { shiftHeld = e.shiftKey; heldKeys.delete(e.key.toLowerCase()); });
  window.addEventListener("blur", () => { shiftHeld = false; heldKeys.clear(); });

  function getDriveInput() {
    const ti = state.driveTouchInput;
    return {
      throttle: (heldKeys.has("w") || heldKeys.has("arrowup") || ti.gas) ? 1.0 : 0.0,
      brake: (heldKeys.has("s") || heldKeys.has("arrowdown") || ti.brake) ? 1.0 : 0.0,
      steer: ((heldKeys.has("d") || heldKeys.has("arrowright") || ti.right) ? 1.0 : 0.0)
           - ((heldKeys.has("a") || heldKeys.has("arrowleft") || ti.left) ? 1.0 : 0.0),
      handbrake: heldKeys.has(" ") || !!ti.hb
    };
  }

  function applyKeyboardCamera(dt) {
    if (state.driveMode || heldKeys.size === 0) return;
    const mul = shiftHeld ? 2.0 : 1.0;
    const ox = (heldKeys.has("arrowright")?1:0) - (heldKeys.has("arrowleft")?1:0);
    const oy = (heldKeys.has("arrowdown")?1:0) - (heldKeys.has("arrowup")?1:0);
    if (ox || oy) lookCamera(ox * 220 * dt * mul, oy * 220 * dt * mul);
    const fwd = (heldKeys.has("w")?1:0) - (heldKeys.has("s")?1:0);
    const rgt = (heldKeys.has("d")?1:0) - (heldKeys.has("a")?1:0);
    const up  = (heldKeys.has("e")?1:0) - (heldKeys.has("q")?1:0);
    if (fwd || rgt || up) {
      stopTourIfPlaying();
      const cam = computeCamera(canvas.width / canvas.height);
      const spd = state.moveSpeed * dt * mul;
      for (let i = 0; i < 3; i++) {
        state.target[i] += (cam.forward_aspect[i] * fwd + cam.right[i] * rgt + cam.up[i] * up) * spd;
      }
      state.frame = 0;
      state.lastMoveAt = performance.now();
    }
    const zd = ((heldKeys.has("+")||heldKeys.has("="))?1:0) - ((heldKeys.has("-")||heldKeys.has("_"))?1:0);
    if (zd) zoomCamera(zd * 4.0 * dt * mul);
  }
