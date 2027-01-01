  // Thin WebAssembly wrapper over C++23 src/scene/camera_script.cpp (SSOT).
  function rtWasmAllocStr(ex, str) {
    const bytes = rtTextEnc.encode(str || "");
    if (bytes.length === 0) return { ptr: 0, len: 0 };
    const ptr = ex.rt_alloc(bytes.length);
    new Uint8Array(ex.memory.buffer).set(bytes, ptr);
    return { ptr, len: bytes.length };
  }

  function rtWasmReadStr(ex, ptr, len) {
    if (!ptr || len <= 0) return "";
    return rtTextDec.decode(new Uint8Array(ex.memory.buffer, ptr, len));
  }

  function rtWasmLastErr(ex) {
    return rtWasmReadStr(ex, ex.rt_last_error(), ex.rt_last_error_len()) || "Camera script error";
  }

  function destroyCameraScript(script) {
    if (script && script.handle && rtWasmExports) {
      rtWasmExports.rt_script_destroy(script.handle);
      script.handle = 0;
    }
  }

  function parseCameraScript(objOrText) {
    const ex = rtWasmExports;
    if (!ex) throw new Error("WASM core not initialized yet.");
    const text = (typeof objOrText === "string") ? objOrText : JSON.stringify(objOrText);
    const s = rtWasmAllocStr(ex, text);
    const h = ex.rt_script_parse(s.ptr, s.len);
    if (s.ptr) ex.rt_free(s.ptr);
    if (!h) throw new Error(rtWasmLastErr(ex));
    return {
      handle: h,
      name: rtWasmReadStr(ex, ex.rt_script_name_ptr(h), ex.rt_script_name_len(h)) || "Camera Tour",
      preset: rtWasmReadStr(ex, ex.rt_script_preset_ptr(h), ex.rt_script_preset_len(h)) || "",
      bounces: ex.rt_script_bounces(h),
      loop: ex.rt_script_loop(h) !== 0,
      duration: ex.rt_script_duration(h),
      isBuiltin: false
    };
  }

  function evaluateCameraScript(script, timeSec) {
    const ex = rtWasmExports;
    if (!ex || !script || !script.handle) return null;
    const outPtr = ex.rt_alloc(64);
    const ok = ex.rt_script_eval(script.handle, timeSec, outPtr);
    if (!ok) {
      ex.rt_free(outPtr);
      return null;
    }
    const f = new Float32Array(ex.memory.buffer, outPtr, 16);
    const res = {
      target: [f[0], f[1], f[2]],
      yaw: f[3],
      pitch: f[4],
      distance: f[5],
      fov: f[6],
      hasLighting: f[7] > 0.5,
      sun: [f[8], f[9], f[10]],
      sky: f[11],
      sunDirect: f[12],
      haze: f[13],
      exposure: f[14],
      isCut: f[15] > 0.5
    };
    ex.rt_free(outPtr);
    return res;
  }

  function applyCameraScriptToState(script, timeSec) {
    const s = evaluateCameraScript(script, timeSec);
    if (!s) return;
    state.target = s.target.slice();
    state.yaw = s.yaw;
    state.pitch = s.pitch;
    state.distance = s.distance;
    state.fov = s.fov;
    if (s.hasLighting) {
      state.sunDir = s.sun.slice();
      state.sky = s.sky;
      state.sunDirect = s.sunDirect;
      state.haze = s.haze;
      state.exposure = s.exposure;
    }
  }

  function buildCameraSnapshotJson() {
    const ex = rtWasmExports;
    if (!ex) throw new Error("WASM core not initialized yet.");
    const presetMap = {
      showcase: "showcase",
      cornell_orbs: "cornell_orbs",
      crystal_shrine: "crystal_shrine",
      taipei_city: "taipei_city",
      __real_taipei: "taipei_city"
    };
    const presetId = presetMap[state.sceneId] || "";
    const snapName = (presetId ? presetId : "custom") + " Snapshot";
    const sceneFile = presetId === "taipei_city" ? "assets/taipei/taipei_city.rtp" : "";
    const fallbackFile = presetId === "taipei_city" ? "assets/taipei/taipei_city.rtb" : "";

    const pBuf = ex.rt_alloc(56);
    new Float32Array(ex.memory.buffer, pBuf, 14).set([
      state.target[0], state.target[1], state.target[2],
      state.yaw, state.pitch, state.distance, state.fov,
      state.sunDir[0], state.sunDir[1], state.sunDir[2],
      state.sky, state.sunDirect, state.haze, state.exposure
    ]);
    const sName = rtWasmAllocStr(ex, snapName);
    const sPre = rtWasmAllocStr(ex, presetId);
    const sFile = rtWasmAllocStr(ex, sceneFile);
    const sFb = rtWasmAllocStr(ex, fallbackFile);
    const len = ex.rt_camera_export_json(
      pBuf,
      Math.max(1, Math.min(12, state.bounces | 0)),
      canvas.width | 0,
      canvas.height | 0,
      Math.max(2000, (state.triBudget || 1850000) | 0),
      sName.ptr, sName.len,
      sPre.ptr, sPre.len,
      sFile.ptr, sFile.len,
      sFb.ptr, sFb.len
    );
    const json = rtWasmReadStr(ex, ex.rt_export_buf_ptr(), len);
    if (sFb.ptr) ex.rt_free(sFb.ptr);
    if (sFile.ptr) ex.rt_free(sFile.ptr);
    if (sPre.ptr) ex.rt_free(sPre.ptr);
    if (sName.ptr) ex.rt_free(sName.ptr);
    ex.rt_free(pBuf);
    return json;
  }

  function buildBuiltinTourForScene(sceneId) {
    const t = state.target.slice(), y = state.yaw, p = state.pitch, d = state.distance, f = state.fov;
    if (sceneId === "taipei_city" || sceneId === "__real_taipei") {
      const sc = parseCameraScript({
        name: "Taipei Basin Tour",
        loop: true,
        keyframes: [
          { t: 0.0, hold: 0.3, camera: { mode: "orbit", target: [35.0, 1.6, 8.0], yaw: 0.44, pitch: 0.19, distance: 36.0, fov: 42.0 } },
          { duration: 3.0, camera: { mode: "orbit", target: [42.0, 2.0, 12.0], yaw: -0.35, pitch: 0.24, distance: 26.0, fov: 40.0 } },
          { duration: 3.0, camera: { mode: "orbit", target: [38.0, 1.6, 10.0], yaw: -1.45, pitch: 0.18, distance: 30.0, fov: 44.0 } },
          { duration: 3.0, camera: { mode: "orbit", target: [35.0, 1.6, 8.0], yaw: 0.44, pitch: 0.19, distance: 36.0, fov: 42.0 } }
        ]
      });
      sc.isBuiltin = true;
      return sc;
    }
    const sc = parseCameraScript({
      name: "Scene Orbit Tour",
      loop: true,
      keyframes: [
        { t: 0.0, camera: { mode: "orbit", target: t, yaw: y, pitch: p, distance: d, fov: f } },
        { duration: 2.5, ease: "linear", camera: { mode: "orbit", target: t, yaw: y + 1.57, pitch: Math.min(0.65, p + 0.12), distance: d * 0.88, fov: f } },
        { duration: 2.5, ease: "linear", camera: { mode: "orbit", target: t, yaw: y + 3.14, pitch: p, distance: d, fov: f } },
        { duration: 2.5, ease: "linear", camera: { mode: "orbit", target: t, yaw: y - 1.57, pitch: Math.max(0.05, p - 0.08), distance: d * 1.08, fov: f } },
        { duration: 2.5, ease: "linear", camera: { mode: "orbit", target: t, yaw: y, pitch: p, distance: d, fov: f } }
      ]
    });
    sc.isBuiltin = true;
    return sc;
  }
