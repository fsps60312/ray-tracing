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
    if (reprojectWrap && backend.supportsAdaptive) reprojectWrap.style.display = "";
    if (typeof rtPopulateOfficialSelectors === "function") {
      await rtPopulateOfficialSelectors().catch((err) => console.warn("[official-catalog] populate failed:", err));
    }
    if (typeof rtGotoFromLocation === "function" && rtHasGotoLocationParam()) {
      rtGotoFromLocation();
    }
    window.addEventListener("hashchange", () => {
      if (typeof rtGotoFromLocation === "function") rtGotoFromLocation();
    });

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
        state.scriptTime += dt * state.scriptSpeed * (shiftHeld ? 2.0 : 1.0);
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
        wasmPollHeroStream(state, now);
      } else if (state.driveTelemetry) {
        const te = state.driveTelemetry;
        const ex = te[25], ey = te[26], ez = te[27];
        const speedKmh = Math.abs(te[0]);
        if (speedKmh < 3.0) {
          if (!state._drvStillSince) state._drvStillSince = now;
        } else {
          state._drvStillSince = 0;
        }
        const stillMs = state._drvStillSince ? (now - state._drvStillSince) : 0;

        if (state.groundMatIndex >= 0 && !isWasmGroundBusy() && !isWasmLodBusy()) {
          const ringSpecs = [
            { move: 0.60, fine: 2048 },
            { move: 2.20, fine: 1536 },
            { move: 7.50, fine: 1024 }
          ];
          const noopXZ = state._drvGndNoopXZ;
          const skipNoop = noopXZ && Math.hypot(ex - noopXZ[0], ez - noopXZ[1]) < 0.25;
          let needDraft = false, needFine = false;
          for (let r = 0; r < DETAIL_RING_COUNT; r++) {
            const ring = state.detailRings[r];
            const sp = ringSpecs[r];
            if (!ring || !ring.uvRect || ring.uvRect[2] <= 0) {
              needDraft = true; break;
            }
            const wr = ring.worldRect;
            if (wr && wr[2] > wr[0]) {
              const cx = 0.5 * (wr[0] + wr[2]);
              const cz = 0.5 * (wr[1] + wr[3]);
              if (Math.hypot(ex - cx, ez - cz) >= sp.move) {
                needDraft = true; break;
              }
            }
            if (ring.resCurrent < sp.fine) needFine = true;
          }
          if (needDraft && !skipNoop) {
            const p = wasmStepGroundDetail(state, true, 0, false);
            if (p) {
              p.then((changed) => { state._drvGndNoopXZ = changed ? null : [ex, ez]; });
            }
          } else if (!needDraft && needFine && speedKmh < 3.0 && stillMs >= 200 && (!state.hasBlueprint || !!state._drvLodCenter)) {
            wasmStepGroundDetail(state, false, 1000, false);
          }
        }

        if (!isWasmLodBusy() && !isWasmGroundBusy() && (now - (state._drvLodCheckAt || 0)) >= 400) {
          if (state.hasBlueprint) {
            const lc = state._drvLodCenter;
            const dXZ = lc ? Math.hypot(ex - lc[0], ez - lc[2]) : 999;
            const dY = lc ? Math.abs(ey - lc[1]) : 999;
            const shouldRebuild = !lc || dY >= 0.45 || dXZ >= 1.6 || (speedKmh < 3.0 && stillMs >= 350 && dXZ >= 0.75);
            if (shouldRebuild) {
              state._drvLodCheckAt = now;
              const p = wasmStepLod(state, false, 1000, false);
              if (p) {
                p.finally(() => { state._drvLodCenter = [ex, ey, ez]; });
              }
            }
          } else {
            state._drvLodCenter = [ex, ey, ez];
          }
        }
        syncDriveDebugStats();
        wasmPollHeroStream(state, now);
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
      if (typeof window !== "undefined" && window.__rtRoadTexStats) {
        window.__rtRoadTexStats.wasmBusy = isWasmLodBusy() || isWasmGroundBusy();
      }
      requestAnimationFrame(tick);
    };
    requestAnimationFrame(tick);
  }

  boot();
