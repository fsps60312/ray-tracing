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

  let rtGalleryViewCatalog = null;
  let rtGalleryViewCatalogPromise = null;

  async function loadGalleryViewCatalog() {
    if (rtGalleryViewCatalog) return rtGalleryViewCatalog;
    if (rtGalleryViewCatalogPromise) return rtGalleryViewCatalogPromise;
    rtGalleryViewCatalogPromise = (async () => {
      const map = new Map();
      // Always register built-in presets even offline / without fetch.
      const presets = (typeof PRESET_DATA !== "undefined" && PRESET_DATA) ? PRESET_DATA : {};
      for (const pid of ["showcase", "cornell_orbs", "crystal_shrine"]) {
        const pd = presets[pid];
        if (!pd || !pd.cam) continue;
        map.set(pid, {
          id: pid,
          name: pd.name || pid,
          preset: pid,
          camera: {
            mode: "orbit",
            target: pd.cam.target.slice(),
            yaw: pd.cam.yaw,
            pitch: pd.cam.pitch,
            distance: pd.cam.distance,
            fov: pd.cam.fov || 45.0
          },
          lighting: {
            sun: (pd.sun || DEFAULT_SUN_DIR).slice(),
            sky: pd.sky != null ? pd.sky : 1.0,
            sun_direct: pd.sun_direct != null ? pd.sun_direct : 0.0,
            haze: pd.haze != null ? pd.haze : 0.0,
            exposure: pd.exposure != null ? pd.exposure : 1.0
          }
        });
      }
      if (canFetchAssets) {
        const scenesBase = resolveRepoAssetsBase() + "scenes/";
        const files = ["taipei_views.json", "taipei_verify_views.json"];
        await Promise.all(files.map(async (fn) => {
          try {
            const resp = await fetch(scenesBase + fn);
            if (!resp.ok) return;
            const data = await resp.json();
            const defs = data.defaults || {};
            const presetsL = data.lighting_presets || {};
            const views = Array.isArray(data.views) ? data.views : [];
            for (const v of views) {
              if (!v || !v.id || !v.camera) continue;
              const lp = v.lighting ? (presetsL[v.lighting] || {}) : {};
              const sun = v.sun || lp.sun || defs.sun || null;
              const sky = v.sky != null ? v.sky : (lp.sky != null ? lp.sky : defs.sky);
              const sunDirect = v.sun_direct != null ? v.sun_direct : (lp.sun_direct != null ? lp.sun_direct : defs.sun_direct);
              const haze = v.haze != null ? v.haze : (lp.haze != null ? lp.haze : defs.haze);
              const exposure = v.exposure != null ? v.exposure : (lp.exposure != null ? lp.exposure : defs.exposure);
              const hasLight = !!(sun || sky != null || sunDirect != null || haze != null || exposure != null);
              map.set(v.id, {
                id: v.id,
                name: v.title || v.id,
                preset: "taipei_city",
                camera: v.camera,
                lighting: hasLight ? {
                  sun: sun ? sun.slice() : state.sunDir.slice(),
                  sky: sky != null ? sky : state.sky,
                  sun_direct: sunDirect != null ? sunDirect : state.sunDirect,
                  haze: haze != null ? haze : state.haze,
                  exposure: exposure != null ? exposure : state.exposure
                } : null
              });
            }
          } catch (err) {
            console.warn("[goto] catalog fetch skipped:", fn, err);
          }
        }));
      }
      rtGalleryViewCatalog = map;
      return map;
    })();
    return rtGalleryViewCatalogPromise;
  }

  function _parseNumCsv(str, expectedMin, expectedMax) {
    if (!str) return null;
    const parts = str.trim().split(",").map(s => Number(s.trim()));
    if (parts.length < expectedMin || parts.length > expectedMax) return null;
    return parts.every(Number.isFinite) ? parts : null;
  }

  function _camCsvToObj(csv) {
    const nums = _parseNumCsv(csv, 6, 7);
    if (!nums) return null;
    return {
      mode: "orbit",
      target: [nums[0], nums[1], nums[2]],
      yaw: nums[3],
      pitch: nums[4],
      distance: nums[5],
      fov: nums.length >= 7 ? nums[6] : state.fov
    };
  }

  function _presetFromCliText(text) {
    if (/taipei_city\.(rtp|rtb|scene)/i.test(text)) return "taipei_city";
    if (/crystal_shrine/i.test(text)) return "crystal_shrine";
    if (/cornell_orbs/i.test(text)) return "cornell_orbs";
    return "";
  }

  function parseGotoCommand(rawInput) {
    const raw = String(rawInput || "").trim();
    if (!raw) return null;
    if (raw.startsWith("{")) {
      return { kind: "json", text: raw };
    }
    // URL or query/hash params (?view=..., #cam=..., https://...?view=...)
    let paramStr = "";
    if (/^https?:\/\//i.test(raw)) {
      try {
        const u = new URL(raw);
        paramStr = (u.search ? u.search.slice(1) : "") + (u.hash ? (u.search ? "&" : "") + u.hash.slice(1) : "");
      } catch {}
    } else if (raw.startsWith("?") || raw.startsWith("#")) {
      paramStr = raw.slice(1);
    } else if (/^(?:view|scene|cam)=/i.test(raw)) {
      paramStr = raw;
    }
    if (paramStr) {
      const sp = new URLSearchParams(paramStr.replace(/^\?/, "").replace(/^#/, ""));
      if (sp.get("view")) {
        return { kind: "view", id: sp.get("view").trim() };
      }
      const camStr = sp.get("cam");
      if (camStr) {
        const cam = _camCsvToObj(camStr);
        if (!cam) throw new Error("Invalid cam= parameter (expected tx,ty,tz,yaw,pitch,dist[,fov])");
        const sun = _parseNumCsv(sp.get("sun"), 3, 3);
        const sky = sp.has("sky") ? Number(sp.get("sky")) : null;
        const sunDirect = sp.has("sun_direct") ? Number(sp.get("sun_direct")) : null;
        const haze = sp.has("haze") ? Number(sp.get("haze")) : null;
        const exposure = sp.has("exp") ? Number(sp.get("exp")) : (sp.has("exposure") ? Number(sp.get("exposure")) : null);
        const bounces = sp.has("bounces") ? (parseInt(sp.get("bounces"), 10) || 0) : 0;
        const hasLight = !!(sun || Number.isFinite(sky) || Number.isFinite(sunDirect) || Number.isFinite(haze) || Number.isFinite(exposure));
        return {
          kind: "bookmark",
          name: sp.get("name") || "URL Camera",
          preset: sp.get("scene") || "",
          bounces,
          camera: cam,
          lighting: hasLight ? {
            sun: sun || state.sunDir.slice(),
            sky: Number.isFinite(sky) ? sky : state.sky,
            sun_direct: Number.isFinite(sunDirect) ? sunDirect : state.sunDirect,
            haze: Number.isFinite(haze) ? haze : state.haze,
            exposure: Number.isFinite(exposure) ? exposure : state.exposure
          } : null
        };
      }
      if (sp.get("scene")) {
        return { kind: "view", id: sp.get("scene").trim() };
      }
    }
    // CLI command line or --cam flag fragment
    if (/--cam\s+/i.test(raw) || /^\.?\/?build\/raytracer/i.test(raw)) {
      const mCam = raw.match(/--cam\s+([^\s]+)/i);
      if (!mCam) throw new Error("CLI command missing --cam tx,ty,tz,yaw,pitch,dist[,fov]");
      const cam = _camCsvToObj(mCam[1]);
      if (!cam) throw new Error("Invalid --cam value (expected tx,ty,tz,yaw,pitch,dist[,fov])");
      const mSun = raw.match(/--sun\s+([^\s]+)/i);
      const sun = mSun ? _parseNumCsv(mSun[1], 3, 3) : null;
      const mSky = raw.match(/--sky\s+([^\s]+)/i);
      const mSd = raw.match(/--sun-direct\s+([^\s]+)/i);
      const mHaze = raw.match(/--haze\s+([^\s]+)/i);
      const mExp = raw.match(/--exposure\s+([^\s]+)/i);
      const mBnc = raw.match(/--bounces\s+([^\s]+)/i);
      const sky = mSky ? Number(mSky[1]) : null;
      const sunDirect = mSd ? Number(mSd[1]) : null;
      const haze = mHaze ? Number(mHaze[1]) : null;
      const exposure = mExp ? Number(mExp[1]) : null;
      const bounces = mBnc ? (parseInt(mBnc[1], 10) || 0) : 0;
      const hasLight = !!(sun || Number.isFinite(sky) || Number.isFinite(sunDirect) || Number.isFinite(haze) || Number.isFinite(exposure));
      return {
        kind: "bookmark",
        name: "CLI Camera",
        preset: _presetFromCliText(raw),
        bounces,
        camera: cam,
        lighting: hasLight ? {
          sun: sun || state.sunDir.slice(),
          sky: Number.isFinite(sky) ? sky : state.sky,
          sun_direct: Number.isFinite(sunDirect) ? sunDirect : state.sunDirect,
          haze: Number.isFinite(haze) ? haze : state.haze,
          exposure: Number.isFinite(exposure) ? exposure : state.exposure
        } : null
      };
    }
    // Bare 6- or 7-float CSV
    const bareCam = _camCsvToObj(raw);
    if (bareCam) {
      return { kind: "bookmark", name: "CSV Camera", preset: "", bounces: 0, camera: bareCam, lighting: null };
    }
    // Bare gallery view / preset ID
    if (/^[a-z0-9_.-]+$/i.test(raw)) {
      return { kind: "view", id: raw };
    }
    throw new Error("Unrecognized camera command. Paste a view ID, --cam ..., URL, or JSON.");
  }

  async function rtGotoCamera(rawInput) {
    const spec = parseGotoCommand(rawInput);
    if (!spec) return false;
    await initWasmCore();
    if (state.driveMode) toggleDriveMode();
    if (spec.kind === "json") {
      const parsed = parseCameraScript(spec.text);
      await applyLoadedCameraScript(parsed);
      return true;
    }
    let name = spec.name;
    let preset = spec.preset;
    let camera = spec.camera;
    let lighting = spec.lighting;
    let bounces = spec.bounces || 0;
    if (spec.kind === "view") {
      if (spec.id === "taipei_city") {
        sceneSel.value = "taipei_city";
        loadScene("taipei_city");
        return true;
      }
      const cat = await loadGalleryViewCatalog();
      const entry = cat.get(spec.id);
      if (!entry) throw new Error(`Unknown gallery view '${spec.id}'`);
      name = entry.name;
      preset = entry.preset;
      camera = entry.camera;
      lighting = entry.lighting;
    }
    const kf = { t: 0.0, camera };
    if (lighting) kf.lighting = lighting;
    const obj = {
      name: name || "Camera Bookmark",
      loop: false,
      keyframes: [kf]
    };
    if (preset) obj.preset = preset;
    if (bounces > 0) obj.bounces = bounces;
    const parsed = parseCameraScript(obj);
    await applyLoadedCameraScript(parsed);
    return true;
  }

  function rtHasGotoLocationParam() {
    if (typeof window === "undefined") return false;
    const s = window.location.search || "";
    const h = window.location.hash || "";
    return /(?:[?#&]|^)(?:view|cam|scene)=/i.test(s) || /(?:[?#&]|^)(?:view|cam|scene)=/i.test(h);
  }

  async function rtGotoFromLocation() {
    if (!rtHasGotoLocationParam()) return false;
    const q = (window.location.search ? window.location.search.slice(1) : "") +
              (window.location.hash ? (window.location.search ? "&" : "") + window.location.hash.slice(1) : "");
    try {
      const ok = await rtGotoCamera("?" + q);
      if (ok && typeof showToast === "function") showToast("Jumped to URL camera");
      return ok;
    } catch (err) {
      console.warn("[goto] URL param failed:", err);
      if (typeof showToast === "function") showToast(`Go To error: ${err.message || err}`);
      return false;
    }
  }

  if (typeof window !== "undefined") {
    window.rtGoto = rtGotoCamera;
  }
