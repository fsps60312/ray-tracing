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
    const parsedPreset = rtWasmReadStr(ex, ex.rt_script_preset_ptr(h), ex.rt_script_preset_len(h)) || "";
    const fallbackPreset = (!parsedPreset && /taipei_city\.(rtp|rtb|scene)/i.test(text)) ? "taipei_city" : "";
    return {
      handle: h,
      name: rtWasmReadStr(ex, ex.rt_script_name_ptr(h), ex.rt_script_name_len(h)) || "Camera Tour",
      preset: parsedPreset,
      fallbackPreset,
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
  const rtGalleryViewGroups = { official: [], presets: [], verify: [] };
  const rtMotionJsonCache = new Map();

  function rtGetOfficialMotions() {
    const list = (typeof OFFICIAL_MOTIONS !== "undefined" && Array.isArray(OFFICIAL_MOTIONS)) ? OFFICIAL_MOTIONS : [];
    return canFetchAssets ? list : [];
  }

  async function loadGalleryViewCatalog() {
    if (rtGalleryViewCatalog) return rtGalleryViewCatalog;
    if (rtGalleryViewCatalogPromise) return rtGalleryViewCatalogPromise;
    rtGalleryViewCatalogPromise = (async () => {
      const map = new Map();
      rtGalleryViewGroups.official.length = 0;
      rtGalleryViewGroups.presets.length = 0;
      rtGalleryViewGroups.verify.length = 0;
      // Always register built-in presets even offline / without fetch.
      const presets = (typeof PRESET_DATA !== "undefined" && PRESET_DATA) ? PRESET_DATA : {};
      const presetTitles = {
        showcase: "Studio Spheres",
        cornell_orbs: "Prism Atrium",
        crystal_shrine: "Crystal Shrine (OBJ/BVH)",
        taipei_city: "Taipei City (12 Districts)"
      };
      const presetIds = canFetchAssets
        ? ["showcase", "cornell_orbs", "crystal_shrine"]
        : ["showcase", "cornell_orbs", "crystal_shrine", "taipei_city"];
      for (const pid of presetIds) {
        const pd = presets[pid];
        if (!pd || !pd.cam) continue;
        const entry = {
          id: pid,
          name: pd.name || presetTitles[pid] || pid,
          preset: pid,
          source: "presets",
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
        };
        map.set(pid, entry);
        map.set(pid.toLowerCase(), entry);
        rtGalleryViewGroups.presets.push(entry);
      }
      if (canFetchAssets) {
        const scenesBase = resolveRepoAssetsBase() + "scenes/";
        const sources = [
          { fn: "taipei_views.json", bucket: "official" },
          { fn: "taipei_verify_views.json", bucket: "verify" }
        ];
        const fetched = await Promise.all(sources.map(async (src) => {
          try {
            const resp = await fetch(scenesBase + src.fn);
            if (!resp.ok) return { bucket: src.bucket, data: null };
            return { bucket: src.bucket, data: await resp.json() };
          } catch (err) {
            console.warn("[goto] catalog fetch skipped:", src.fn, err);
            return { bucket: src.bucket, data: null };
          }
        }));
        for (const item of fetched) {
          const data = item.data;
          if (!data) continue;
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
            const entry = {
              id: v.id,
              name: v.title || v.id,
              preset: "taipei_city",
              source: item.bucket,
              camera: v.camera,
              lighting: hasLight ? {
                sun: sun ? sun.slice() : state.sunDir.slice(),
                sky: sky != null ? sky : state.sky,
                sun_direct: sunDirect != null ? sunDirect : state.sunDirect,
                haze: haze != null ? haze : state.haze,
                exposure: exposure != null ? exposure : state.exposure
              } : null
            };
            map.set(v.id, entry);
            map.set(v.id.toLowerCase(), entry);
            rtGalleryViewGroups[item.bucket].push(entry);
          }
        }
      }
      rtGalleryViewCatalog = map;
      return map;
    })();
    return rtGalleryViewCatalogPromise;
  }

  async function rtPlayOfficialMotion(rawId) {
    const id = String(rawId || "").trim();
    if (!id) return false;
    await initWasmCore();
    if (state.driveMode) exitDriveMode();
    if (id === "__builtin__" || id === "builtin" || id === "orbit") {
      if (state.cameraScript) destroyCameraScript(state.cameraScript);
      state.cameraScript = buildBuiltinTourForScene(state.sceneId);
      state.scriptTime = 0;
      state.scriptPlaying = true;
      updateTourButton();
      if (officialMotionSel) officialMotionSel.value = "__builtin__";
      if (typeof showToast === "function") showToast(`Playing: ${state.cameraScript.name}`);
      return true;
    }
    const list = rtGetOfficialMotions();
    const norm = id.replace(/\.json$/i, "").toLowerCase();
    const entry = list.find((m) => m.id.toLowerCase() === norm || m.file.replace(/\.json$/i, "").toLowerCase() === norm);
    if (!entry) {
      if (!canFetchAssets) throw new Error("Official motion scripts require standalone web mode");
      throw new Error(`Unknown official motion '${id}'`);
    }
    let text = rtMotionJsonCache.get(entry.id);
    if (!text) {
      statsEl.textContent = `Fetching motion: ${entry.title}...`;
      const url = resolveRepoAssetsBase() + "scenes/" + entry.file;
      const resp = await fetch(url);
      if (!resp.ok) throw new Error(`HTTP ${resp.status} loading ${entry.file}`);
      text = await resp.text();
      rtMotionJsonCache.set(entry.id, text);
    }
    const parsed = parseCameraScript(text);
    if (!parsed.preset && entry.preset) parsed.fallbackPreset = entry.preset;
    if (officialMotionSel) officialMotionSel.value = entry.id;
    await applyLoadedCameraScript(parsed);
    if (typeof showToast === "function") showToast(`Playing: ${entry.title}`);
    return true;
  }

  async function rtPopulateOfficialSelectors() {
    if (officialMotionSel) {
      const prevVal = officialMotionSel.value;
      officialMotionSel.innerHTML = "";
      const ph = document.createElement("option");
      ph.value = "";
      ph.textContent = "\u2014 Select Motion \u2014";
      officialMotionSel.appendChild(ph);

      const builtinOpt = document.createElement("option");
      builtinOpt.value = "__builtin__";
      builtinOpt.textContent = "Built-in Orbit Tour (Current Scene)";
      officialMotionSel.appendChild(builtinOpt);

      const motions = rtGetOfficialMotions();
      if (motions.length > 0) {
        const grp = document.createElement("optgroup");
        grp.label = `Official Motions (${motions.length})`;
        for (const m of motions) {
          const o = document.createElement("option");
          o.value = m.id;
          o.textContent = m.title;
          grp.appendChild(o);
        }
        officialMotionSel.appendChild(grp);
      }
      if (prevVal) officialMotionSel.value = prevVal;
    }

    if (officialViewSel) {
      await loadGalleryViewCatalog();
      const prevVal = officialViewSel.value;
      officialViewSel.innerHTML = "";
      const ph = document.createElement("option");
      ph.value = "";
      ph.textContent = "\u2014 Jump to Angle \u2014";
      officialViewSel.appendChild(ph);

      const appendGroup = (label, items) => {
        if (!items || items.length === 0) return;
        const grp = document.createElement("optgroup");
        grp.label = `${label} (${items.length})`;
        for (const v of items) {
          const o = document.createElement("option");
          o.value = v.id;
          o.textContent = v.name;
          grp.appendChild(o);
        }
        officialViewSel.appendChild(grp);
      };
      appendGroup("Official Taipei Angles", rtGalleryViewGroups.official);
      appendGroup("Built-in Scenes", rtGalleryViewGroups.presets);
      appendGroup("Verification Catalog", rtGalleryViewGroups.verify);
      if (prevVal) officialViewSel.value = prevVal;
    }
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
    } else if (/^(?:view|motion|tour|scene|cam)=/i.test(raw)) {
      paramStr = raw;
    }
    if (paramStr) {
      const sp = new URLSearchParams(paramStr.replace(/^\?/, "").replace(/^#/, ""));
      if (sp.get("motion") || sp.get("tour")) {
        return { kind: "motion", id: (sp.get("motion") || sp.get("tour")).trim() };
      }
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
    if (spec.kind === "motion") {
      return rtPlayOfficialMotion(spec.id);
    }
    if (state.driveMode) exitDriveMode();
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
      const cat = await loadGalleryViewCatalog();
      const entry = cat.get(spec.id) || cat.get(spec.id.toLowerCase());
      if (!entry) {
        if (spec.id.toLowerCase() === "taipei_city") {
          sceneSel.value = "taipei_city";
          loadScene("taipei_city");
          return true;
        }
        throw new Error(`Unknown gallery view '${spec.id}'`);
      }
      name = entry.name;
      preset = entry.preset;
      camera = entry.camera;
      lighting = entry.lighting;
      if (officialViewSel) {
        const matchOpt = Array.from(officialViewSel.options).find((o) => o.value === entry.id);
        if (matchOpt) officialViewSel.value = entry.id;
      }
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
    return /(?:[?#&]|^)(?:view|motion|tour|cam|scene)=/i.test(s) || /(?:[?#&]|^)(?:view|motion|tour|cam|scene)=/i.test(h);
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

  function rtWgs84ToWorldXZ(latDeg, lonDeg) {
    const a = 6378137.0, f = 1.0 / 298.257222101;
    const e2 = 2 * f - f * f, ep2 = e2 / (1 - e2), k0 = 0.9999;
    const lon0 = 121.0 * Math.PI / 180.0, fe = 250000.0;
    const arc = (phi) => {
      const e4 = e2 * e2, e6 = e4 * e2;
      return a * (
        (1 - e2 / 4 - 3 * e4 / 64 - 5 * e6 / 256) * phi
        - (3 * e2 / 8 + 3 * e4 / 32 + 45 * e6 / 1024) * Math.sin(2 * phi)
        + (15 * e4 / 256 + 45 * e6 / 1024) * Math.sin(4 * phi)
        - (35 * e6 / 3072) * Math.sin(6 * phi)
      );
    };
    const proj = (lat, lon) => {
      const phi = lat * Math.PI / 180.0, lam = lon * Math.PI / 180.0;
      const sp = Math.sin(phi), cp = Math.cos(phi), tp = Math.tan(phi);
      const n = a / Math.sqrt(1 - e2 * sp * sp);
      const t = tp * tp, c = ep2 * cp * cp;
      const aa = (lam - lon0) * cp, a2 = aa * aa, a3 = a2 * aa, a4 = a2 * a2, a5 = a4 * aa, a6 = a4 * a2;
      const m = arc(phi);
      const east = fe + k0 * n * (aa + (1 - t + c) * a3 / 6 + (5 - 18 * t + t * t + 72 * c - 58 * ep2) * a5 / 120);
      const north = k0 * (m + n * tp * (a2 / 2 + (5 - t + 9 * c + 4 * c * c) * a4 / 24 + (61 - 58 * t + t * t + 600 * c - 330 * ep2) * a6 / 720));
      return [east, north];
    };
    const [oe, on] = proj(25.0478, 121.5170);
    const [e, n] = proj(latDeg, lonDeg);
    return [(e - oe) / 100.0, -(n - on) / 100.0];
  }

  function rtFormatCurrentCliCommand() {
    const isTaipei = state.sceneId === "taipei_city" || state.sceneId === "__real_taipei";
    const bin = isTaipei ? "./build/raytracer assets/taipei/taipei_city.rtp"
      : (state.sceneId === "crystal_shrine" ? "./build/raytracer assets/scenes/crystal_shrine.scene" : "./build/raytracer");
    const cam = `${state.target[0].toFixed(4)},${state.target[1].toFixed(4)},${state.target[2].toFixed(4)},${state.yaw.toFixed(4)},${state.pitch.toFixed(4)},${state.distance.toFixed(4)},${state.fov.toFixed(1)}`;
    const sun = `${state.sunDir[0].toFixed(4)},${state.sunDir[1].toFixed(4)},${state.sunDir[2].toFixed(4)}`;
    let cmd = `${bin} --cam ${cam} --sun ${sun} --sky ${Number(state.sky).toFixed(2)}`;
    if (state.sunDirect > 0) cmd += ` --sun-direct ${Number(state.sunDirect).toFixed(2)}`;
    if (state.haze > 0) cmd += ` --haze ${Number(state.haze).toFixed(4)}`;
    if (Math.abs(state.exposure - 1.0) > 1e-3) cmd += ` --exposure ${Number(state.exposure).toFixed(2)}`;
    return cmd;
  }

  async function rtRunCommand(rawInput) {
    const raw = String(rawInput || "").trim();
    if (!raw) return "";
    const toks = raw.split(/\s+/);
    const verb = toks[0].toLowerCase();

    if (verb === "help" || verb === "?") {
      return "view <id> | views | motion <id> | motions | --cam ... | tp x [y] z | gps lat lon [alt_m] | fov | speed | bounces | sky | exp | haze | sun | scene | drive | overlay | reset | copy";
    }
    if (verb === "views") {
      await loadGalleryViewCatalog();
      const list = rtGalleryViewGroups.official.length > 0 ? rtGalleryViewGroups.official : rtGalleryViewGroups.presets;
      const tag = rtGalleryViewGroups.official.length > 0 ? "Official views" : "Built-in views";
      const sample = list.slice(0, 6).map(v => v.id).join(", ");
      return `${tag}: ${list.length} (e.g. ${sample}${list.length > 6 ? "..." : ""})`;
    }
    if (verb === "motions" || verb === "tours") {
      const ms = rtGetOfficialMotions();
      const ids = ["builtin", ...ms.map(m => m.id)].join(", ");
      return `Motions (${ms.length + 1}): ${ids}`;
    }
    if (verb === "view" && toks.length === 2) {
      await rtGotoCamera(toks[1]);
      return `Jumped to view: ${toks[1]}`;
    }
    if ((verb === "motion" || verb === "tour") && toks.length === 2) {
      await rtPlayOfficialMotion(toks[1]);
      return `Playing motion: ${toks[1]}`;
    }
    if (verb === "copy") {
      const cmd = rtFormatCurrentCliCommand();
      if (navigator.clipboard && navigator.clipboard.writeText) {
        await navigator.clipboard.writeText(cmd).catch(() => {});
      }
      return `Copied: ${cmd}`;
    }
    if (verb === "drive") {
      toggleDriveMode();
      return state.driveMode ? "Drive Mode ON" : "Drive Mode OFF";
    }
    if (verb === "overlay" || verb === "hud") {
      toggleOverlay();
      return state.overlayEnabled ? "Overlay ON" : "Overlay OFF";
    }
    if (verb === "reset") {
      loadScene(state.sceneId);
      return "Reset camera";
    }
    if (verb === "scene" && toks.length === 2) {
      const sid = toks[1];
      if (!["showcase", "cornell_orbs", "crystal_shrine", "taipei_city"].includes(sid)) {
        throw new Error(`Unknown scene '${sid}'`);
      }
      sceneSel.value = sid;
      loadScene(sid);
      return `Loading scene: ${sid}`;
    }
    const refreshSceneAfterCmd = async (rebuildLod) => {
      if (rebuildLod && state.wasmHandle > 0) {
        const lp = wasmStepLod(state, false, 1000, true);
        if (lp) await lp;
        const gp = wasmStepGroundDetail(state, false, 1000, true);
        if (gp) await gp;
      }
      state.frame = 0;
      state.sceneResetSeq++;
      syncSliders();
    };
    if (verb === "tp" && (toks.length === 3 || toks.length === 4)) {
      const x = Number(toks[1]);
      const y = toks.length === 4 ? Number(toks[2]) : state.target[1];
      const z = toks.length === 4 ? Number(toks[3]) : Number(toks[2]);
      if (![x, y, z].every(Number.isFinite)) throw new Error("Usage: tp <x> [y] <z>");
      stopTourIfPlaying();
      state.target = [x, y, z];
      await refreshSceneAfterCmd(true);
      return `TP (${x.toFixed(2)}, ${y.toFixed(2)}, ${z.toFixed(2)})`;
    }
    if (verb === "gps" && (toks.length === 3 || toks.length === 4)) {
      const lat = Number(toks[1]), lon = Number(toks[2]);
      const altM = toks.length === 4 ? Number(toks[3]) : state.target[1] * 100.0;
      if (![lat, lon, altM].every(Number.isFinite)) throw new Error("Usage: gps <lat> <lon> [alt_m]");
      stopTourIfPlaying();
      const [wx, wz] = rtWgs84ToWorldXZ(lat, lon);
      state.target = [wx, altM * 0.01, wz];
      await refreshSceneAfterCmd(true);
      return `GPS ${lat.toFixed(5)},${lon.toFixed(5)} -> (${wx.toFixed(2)}, ${(altM * 0.01).toFixed(2)}, ${wz.toFixed(2)})`;
    }
    if (verb === "fov" && toks.length === 2) {
      const v = Number(toks[1]);
      if (!Number.isFinite(v)) throw new Error("Usage: fov <deg>");
      state.fov = Math.max(10, Math.min(120, v));
      await refreshSceneAfterCmd(false);
      return `FOV ${state.fov.toFixed(1)}`;
    }
    if (verb === "speed" && toks.length === 2) {
      const v = Number(toks[1]);
      if (!Number.isFinite(v)) throw new Error("Usage: speed <val>");
      if (state.scriptPlaying) {
        setScriptSpeed(v, false);
        return `Motion Speed ${state.scriptSpeed.toFixed(2)}\u00d7`;
      }
      setMoveSpeed(Math.max(0.05, Math.min(50, v)), false);
      return `Speed ${state.moveSpeed.toFixed(2)}`;
    }
    if (verb === "bounces" && toks.length === 2) {
      const v = parseInt(toks[1], 10);
      if (!Number.isFinite(v)) throw new Error("Usage: bounces <1..12>");
      state.bounces = Math.max(1, Math.min(12, v));
      await refreshSceneAfterCmd(false);
      return `Bounces ${state.bounces}`;
    }
    if (verb === "sky" && toks.length === 2) {
      const v = Number(toks[1]);
      if (!Number.isFinite(v)) throw new Error("Usage: sky <val>");
      state.sky = Math.max(0, Math.min(5, v));
      await refreshSceneAfterCmd(false);
      return `Sky ${state.sky.toFixed(2)}`;
    }
    if ((verb === "exposure" || verb === "exp") && toks.length === 2) {
      const v = Number(toks[1]);
      if (!Number.isFinite(v)) throw new Error("Usage: exposure <val>");
      state.exposure = Math.max(0.05, Math.min(10, v));
      await refreshSceneAfterCmd(false);
      return `Exposure ${state.exposure.toFixed(2)}`;
    }
    if (verb === "haze" && toks.length === 2) {
      const v = Number(toks[1]);
      if (!Number.isFinite(v)) throw new Error("Usage: haze <val>");
      state.haze = Math.max(0, v);
      await refreshSceneAfterCmd(false);
      return `Haze ${state.haze.toFixed(4)}`;
    }
    if (verb === "sun_direct" && toks.length === 2) {
      const v = Number(toks[1]);
      if (!Number.isFinite(v)) throw new Error("Usage: sun_direct <val>");
      state.sunDirect = Math.max(0, Math.min(20, v));
      await refreshSceneAfterCmd(false);
      return `Sun direct ${state.sunDirect.toFixed(2)}`;
    }
    if (verb === "sun" && (toks.length === 2 || toks.length === 4)) {
      const vec = toks.length === 2 ? _parseNumCsv(toks[1], 3, 3) : [Number(toks[1]), Number(toks[2]), Number(toks[3])];
      if (!vec || !vec.every(Number.isFinite)) throw new Error("Usage: sun <x> <y> <z> (or x,y,z)");
      const len = Math.hypot(vec[0], vec[1], vec[2]);
      if (len <= 1e-6) throw new Error("Sun direction cannot be zero");
      state.sunDir = [vec[0] / len, vec[1] / len, vec[2] / len];
      await refreshSceneAfterCmd(false);
      return `Sun (${state.sunDir.map(n => n.toFixed(2)).join(", ")})`;
    }
    await rtGotoCamera(raw);
    return `Jumped: ${raw.slice(0, 48)}`;
  }

  if (typeof window !== "undefined") {
    window.rtGoto = rtGotoCamera;
    window.rtPlayMotion = rtPlayOfficialMotion;
    window.rtCmd = rtRunCommand;
  }
