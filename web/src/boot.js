  async function boot() {
    loadScene("showcase");
    let backend = null;
    try { backend = await initWebGPU(); } catch (err) { console.warn("WebGPU init skipped:", err); }
    if (!backend) {
      try { backend = initWebGL2(); } catch (err) { console.error("WebGL2 init failed:", err); }
    }
    if (!backend) {
      backendEl.textContent = "Unsupported"; backendEl.classList.add("rt-fallback");
      errorEl.style.display = "flex"; errorEl.textContent = "Neither WebGPU nor WebGL 2 is available in this browser.";
      return;
    }
    backendEl.textContent = backend.label;
    if (backend.isFallback) backendEl.classList.add("rt-fallback");

    let lastFrameTime = performance.now(), lastFpsTime = lastFrameTime, fpsFrames = 0, fps = 0, wasNav = false;
    const tick = (now) => {
      const dt = Math.min(0.1, Math.max(0.0, (now - lastFrameTime) * 0.001));
      lastFrameTime = now;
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
      if (wasNav && !nav) state.frame = 0;
      wasNav = nav;
      backend.render(nav);
      fpsFrames++;
      if (now - lastFpsTime >= 350) { fps = (fpsFrames * 1000) / (now - lastFpsTime); fpsFrames = 0; lastFpsTime = now; }
      statsEl.textContent = `SPP: ${state.frame}${nav ? " (nav)" : ""} | FPS: ${fps.toFixed(1)} | ${state.triCount} tri`;
      requestAnimationFrame(tick);
    };
    requestAnimationFrame(tick);
  }

  boot();
