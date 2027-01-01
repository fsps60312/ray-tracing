  async function boot() {
    loadScene("showcase");
    let backend = null;
    const [, gpuRes] = await Promise.all([
      initWasmCore().catch((err) => { console.error("WASM init failed:", err); return null; }),
      initWebGPU().catch((err) => { console.warn("WebGPU init skipped:", err); return null; })
    ]);
    backend = gpuRes;
    rtActiveBackend = backend;
    if (!backend) {
      backendEl.textContent = "WebGPU Required"; backendEl.classList.add("rt-fallback");
      errorEl.style.display = "flex";
      errorEl.textContent = "WebGPU is not available in this browser. Please use a WebGPU-enabled browser (Chrome, Edge, Safari 18+, or Firefox).";
      return;
    }
    backendEl.textContent = backend.label;
    state.triBudget = 1050000;
    if (adaptiveWrap && backend.supportsAdaptive) adaptiveWrap.style.display = "";

    let lastFrameTime = performance.now(), lastFpsTime = lastFrameTime, fpsFrames = 0, fps = 0, wasNav = false;
    const tick = (now) => {
      const dt = Math.min(0.1, Math.max(0.0, (now - lastFrameTime) * 0.001));
      lastFrameTime = now;
      if (state.driveMode && state.wasmHandle && !state.driveInFlight) {
        state.driveInFlight = true;
        const inp = getDriveInput();
        wasmDriveStep(state, Math.min(dt, 0.05), inp, state.driveCamMode, 0, 0.24).then((res) => {
          if (state.driveMode && res) applyDriveResult(res);
        }).catch((err) => {
          console.warn("[drive] step failed:", err);
        }).finally(() => {
          state.driveInFlight = false;
        });
      }
      applyKeyboardCamera(dt);
      if (state.scriptPlaying && state.cameraScript) {
        const dur = state.cameraScript.duration;
        state.scriptTime += dt;
        if (dur > 1e-5) {
          if (state.cameraScript.loop) state.scriptTime %= dur;
          else if (state.scriptTime >= dur) {
            state.scriptTime = dur;
            state.scriptPlaying = false;
            updateTourButton();
          }
        } else {
          state.scriptTime = 0;
          state.scriptPlaying = false;
          updateTourButton();
        }
        applyCameraScriptToState(state.cameraScript, state.scriptTime);
        state.frame = 0;
        state.lastMoveAt = now;
      }
      const nav = state.fastNav && state.lastMoveAt > 0 && (now - state.lastMoveAt) < 160;
      if (wasNav && !nav && !(backend.supportsAdaptive && state.adaptive60)) state.frame = 0;
      wasNav = nav;
      const idleMs = state.lastMoveAt > 0 ? (now - state.lastMoveAt) : 1000;
      if (!state.driveMode) {
        wasmStepLod(state, nav, idleMs, false);
        wasmStepGroundDetail(state, nav, idleMs, false);
      } else if (!state.driveInFlight && state.driveTelemetry) {
        const cx = state.driveTelemetry[21], cz = state.driveTelemetry[23];
        if (!state._drvLodPos) state._drvLodPos = [cx, cz];
        if (Math.hypot(cx - state._drvLodPos[0], cz - state._drvLodPos[1]) > 2.5) {
          state._drvLodPos[0] = cx; state._drvLodPos[1] = cz;
          wasmStepLod(state, true, 1000, false);
          wasmStepGroundDetail(state, true, 1000, false);
        }
      }
      if (state.overlayEnabled) updateNavOverlay(false);
      if (!backend.canRender || backend.canRender()) {
        backend.render(backend.supportsAdaptive && state.adaptive60 ? false : nav);
        fpsFrames++;
      }
      if (now - lastFpsTime >= 350) { fps = (fpsFrames * 1000) / (now - lastFpsTime); fpsFrames = 0; lastFpsTime = now; }
      let gndTag = "";
      if (state.groundMatIndex >= 0) {
        if (state.detailMatIndex >= 0 && state.detailLodTier < DETAIL_RING_COUNT) {
          gndTag = state.detailLodTier < DETAIL_RING_COUNT - 1
            ? ` | Gnd: T${state.detailLodTier}..${DETAIL_RING_COUNT - 1} ${state.detailResCurrent}px`
            : ` | Gnd: T${state.detailLodTier} ${state.detailResCurrent}px`;
        } else {
          gndTag = " | Gnd: Global";
        }
      }
      if (backend.getStats && backend.supportsAdaptive && state.adaptive60) {
        const bs = backend.getStats();
        const kRays = Math.round(bs.raysPerFrame / 1000);
        statsEl.textContent = `SPP: ${bs.avgSpp.toFixed(1)} | FPS: ${fps.toFixed(1)} | ${kRays}k/f | ${state.triCount} tri${gndTag}`;
      } else {
        statsEl.textContent = `SPP: ${state.frame}${nav ? " (nav)" : ""} | FPS: ${fps.toFixed(1)} | ${state.triCount} tri${gndTag}`;
      }
      requestAnimationFrame(tick);
    };
    requestAnimationFrame(tick);
  }

  boot();
