  // Client-side Wavefront .OBJ / .MTL / .PNG loader (drag-drop & on-demand HTTP fetch)
  async function decodePngBlob(blob) {
    const bmp = await createImageBitmap(blob);
    const c = document.createElement("canvas");
    c.width = bmp.width; c.height = bmp.height;
    const g = c.getContext("2d");
    g.drawImage(bmp, 0, 0);
    const id = g.getImageData(0, 0, bmp.width, bmp.height);
    if (bmp.close) bmp.close();
    return { w: id.width, h: id.height, data: new Uint8Array(id.data.buffer) };
  }

  function parseMtlText(text, outMap, mtlDirUrl = "") {
    let cur = null;
    for (const raw of text.split(/\r?\n/)) {
      const line = raw.trim();
      if (!line || line.startsWith("#")) continue;
      const parts = line.split(/\s+/);
      const key = parts[0];
      if (key === "newmtl") {
        cur = { kd: [0.78,0.78,0.78], ke: [0,0,0], ks: [0,0,0], ns: 0, pr: -1, pm: -1, ni: 1.5, d: 1, illum: 2, mapKd: "", mapKdRaw: "", mapKe: "", mapKeRaw: "", mtlDirUrl };
        outMap.set(line.slice(6).trim(), cur);
      } else if (cur) {
        if (key === "Kd") cur.kd = [+parts[1]||0, +parts[2]||0, +parts[3]||0];
        else if (key === "Ke") cur.ke = [+parts[1]||0, +parts[2]||0, +parts[3]||0];
        else if (key === "Ks") cur.ks = [+parts[1]||0, +parts[2]||0, +parts[3]||0];
        else if (key === "Ns") cur.ns = +parts[1]||0;
        else if (key === "Pr") cur.pr = +parts[1];
        else if (key === "Pm") cur.pm = +parts[1];
        else if (key === "Ni") cur.ni = +parts[1]||1.5;
        else if (key === "d") cur.d = +parts[1];
        else if (key === "Tr") cur.d = 1 - (+parts[1]||0);
        else if (key === "illum") cur.illum = (+parts[1])|0;
        else if (key === "map_Kd") {
          const rawPath = line.slice(6).trim().replace(/\\/g, "/");
          cur.mapKdRaw = rawPath;
          cur.mapKd = rawPath.split("/").pop().toLowerCase();
        } else if (key === "map_Ke") {
          const rawPath = line.slice(6).trim().replace(/\\/g, "/");
          cur.mapKeRaw = rawPath;
          cur.mapKe = rawPath.split("/").pop().toLowerCase();
        }
      }
    }
  }

  // Single-source-of-truth Wavefront .OBJ parser backed by C++23 Wasm (`src/io/obj_parse.cpp`).
  function rtWasmParseObjText(text) {
    if (!rtWasmExports || !rtWasmExports.rt_obj_parse) {
      throw new Error("WASM C++ OBJ parser (rt_obj_parse) is not initialized");
    }
    const ex = rtWasmExports;
    const bytes = rtTextEnc.encode(text);
    if (bytes.length === 0) return { triCount: 0, pos: null, nrm: null, uv: null, matIds: null, bbox: [0,0,0,0,0,0], mtlNames: [] };
    const p = ex.rt_alloc(bytes.length);
    if (!p) throw new Error("WASM rt_alloc failed for OBJ text (" + bytes.length + " bytes)");
    let triCount = 0;
    try {
      new Uint8Array(ex.memory.buffer, p, bytes.length).set(bytes);
      triCount = ex.rt_obj_parse(p, bytes.length >>> 0) >>> 0;
    } finally {
      ex.rt_free(p);
    }
    if (triCount === 0) return { triCount: 0, pos: null, nrm: null, uv: null, matIds: null, bbox: [0,0,0,0,0,0], mtlNames: [] };
    const mem = ex.memory.buffer;
    const pos = new Float32Array(mem, ex.rt_obj_pos_ptr() >>> 0, triCount * 9).slice();
    const nrm = new Float32Array(mem, ex.rt_obj_nrm_ptr() >>> 0, triCount * 9).slice();
    const uv = new Float32Array(mem, ex.rt_obj_uv_ptr() >>> 0, triCount * 6).slice();
    const matIds = new Uint32Array(mem, ex.rt_obj_mat_ids_ptr() >>> 0, triCount).slice();
    const bbox = Array.from(new Float32Array(mem, ex.rt_obj_bbox_ptr() >>> 0, 6));
    const mtlCount = ex.rt_obj_mtl_count() >>> 0;
    const u8 = new Uint8Array(mem);
    const mtlNames = [];
    for (let i = 0; i < mtlCount; i++) {
      const np = ex.rt_obj_mtl_name_ptr(i) >>> 0;
      const nl = ex.rt_obj_mtl_name_len(i) >>> 0;
      mtlNames.push((np && nl > 0) ? rtTextDec.decode(u8.subarray(np, np + nl)) : "");
    }
    return { triCount, pos, nrm, uv, matIds, bbox, mtlNames };
  }

  function assembleObjScene({ name, objTexts, mtlMap, texByKey, textures, manifestMeta }) {
    const materials = [];
    const matCache = new Map();
    const getMat = (mtlName) => {
      if (matCache.has(mtlName)) return matCache.get(mtlName);
      const d = mtlMap.get(mtlName) || { kd:[0.78,0.78,0.78], ke:[0,0,0], ks:[0,0,0], ns:0, pr:-1, pm:-1, ni:1.5, d:1, illum:2, mapKd:"", mapKdRaw:"", mapKe:"", mapKeRaw:"", mtlDirUrl:"" };
      let type = MAT_DIFFUSE, albedo = d.kd.slice(), emis = 0;
      const keMax = Math.max(d.ke[0], d.ke[1], d.ke[2]);
      const hasEmMap = !!d.mapKe;
      if (!hasEmMap && keMax > 1e-4) { type = MAT_EMISSIVE; emis = keMax; albedo = d.ke.map(x => x / keMax); }
      else {
        if (hasEmMap) emis = keMax > 1e-4 ? keMax : 1.0;
        if (d.d < 0.85 || d.illum === 4 || d.illum === 6 || d.illum === 7) type = MAT_DIELECTRIC;
        else if (d.pm >= 0.5 || d.illum === 3 || d.illum === 5) type = MAT_METAL;
        else if (Math.max(d.ks[0], d.ks[1], d.ks[2]) > 0.5) type = MAT_COAT;
      }
      const rough = d.pr >= 0 ? Math.max(0, Math.min(1, d.pr)) : Math.max(0, Math.min(1, Math.sqrt(2 / (Math.max(d.ns,0)+2))));
      let texIdx = -1;
      if (d.mapKdRaw && texByKey.has(d.mapKdRaw)) texIdx = texByKey.get(d.mapKdRaw);
      else if (d.mapKd && texByKey.has(d.mapKd)) texIdx = texByKey.get(d.mapKd);
      let emTexIdx = -1;
      if (d.mapKeRaw && texByKey.has(d.mapKeRaw)) emTexIdx = texByKey.get(d.mapKeRaw);
      else if (d.mapKe && texByKey.has(d.mapKe)) emTexIdx = texByKey.get(d.mapKe);
      const flags = (texIdx >= 0 ? 1 : 0) | (emTexIdx >= 0 ? 2 : 0);
      const idx = materials.length;
      materials.push({ albedo, type, rough, ior: Math.max(1, Math.min(2.5, d.ni)), emis, texIdx, emTexIdx, hasTex: flags, texRect: [0,0,1,1], emissiveRect: [0,0,1,1] });
      matCache.set(mtlName, idx);
      return idx;
    };

    const tris = [];
    let bx0=1e30,by0=1e30,bz0=1e30,bx1=-1e30,by1=-1e30,bz1=-1e30;
    for (const text of objTexts) {
      const parsed = rtWasmParseObjText(text);
      if (parsed.triCount === 0) continue;
      if (parsed.bbox[0] < bx0) bx0 = parsed.bbox[0];
      if (parsed.bbox[1] < by0) by0 = parsed.bbox[1];
      if (parsed.bbox[2] < bz0) bz0 = parsed.bbox[2];
      if (parsed.bbox[3] > bx1) bx1 = parsed.bbox[3];
      if (parsed.bbox[4] > by1) by1 = parsed.bbox[4];
      if (parsed.bbox[5] > bz1) bz1 = parsed.bbox[5];
      const slotToMat = parsed.mtlNames.map((nm) => getMat(nm));
      const { pos, nrm, uv, matIds, triCount } = parsed;
      for (let t = 0; t < triCount; t++) {
        const p = t * 9, u = t * 6;
        const v0 = [pos[p], pos[p + 1], pos[p + 2]];
        const e1 = [pos[p + 3] - v0[0], pos[p + 4] - v0[1], pos[p + 5] - v0[2]];
        const e2 = [pos[p + 6] - v0[0], pos[p + 7] - v0[1], pos[p + 8] - v0[2]];
        const slot = matIds[t] >>> 0;
        tris.push({
          v0, e1, e2,
          n0: [nrm[p], nrm[p + 1], nrm[p + 2]],
          n1: [nrm[p + 3], nrm[p + 4], nrm[p + 5]],
          n2: [nrm[p + 6], nrm[p + 7], nrm[p + 8]],
          uv0: [uv[u], uv[u + 1]],
          uv1: [uv[u + 2], uv[u + 3]],
          uv2: [uv[u + 4], uv[u + 5]],
          matIdx: slot < slotToMat.length ? slotToMat[slot] : getMat("")
        });
      }
    }
    if (tris.length === 0) return null;

    if (manifestMeta) {
      return {
        name,
        cam: manifestMeta.cam,
        sky: manifestMeta.sky,
        roughness: manifestMeta.roughness,
        sun: manifestMeta.sun,
        haze: manifestMeta.haze,
        sunDirect: manifestMeta.sunDirect || 0.0,
        spheres: [],
        materials,
        tris,
        textures
      };
    }

    const cx = (bx0+bx1)*0.5, cy = (by0+by1)*0.5, cz = (bz0+bz1)*0.5;
    const rad = Math.max(0.25, 0.5*Math.hypot(bx1-bx0, by1-by0, bz1-bz0));
    return {
      name,
      cam: { target: [cx, cy, cz], yaw: 0.45, pitch: 0.3, distance: Math.max(1.5, Math.min(350, rad*2.8)), fov: 45 },
      sky: 1.0, roughness: 0.08,
      sun: DEFAULT_SUN_DIR.slice(), haze: 0.0,
      spheres: [
        [cx, by0 - 80, cz, 80, 0.45, 0.47, 0.52, MAT_DIFFUSE, 0, 1, 0, 0],
        [cx - rad*1.4, cy + rad*2.6, cz + rad*1.6, rad*0.7, 1.0, 0.9, 0.74, MAT_EMISSIVE, 0, 1, 6.0, 0]
      ],
      materials, tris, textures
    };
  }

  async function applyLoadedCameraScript(parsed) {
    const known = ["showcase", "cornell_orbs", "crystal_shrine", "taipei_city"];
    const targetPreset = (parsed.preset && known.includes(parsed.preset))
      ? parsed.preset
      : (parsed.fallbackPreset && known.includes(parsed.fallbackPreset) ? parsed.fallbackPreset : "");
    if (targetPreset) {
      if (targetPreset === "taipei_city" && canFetchAssets && !realTaipeiSceneObj) {
        if (state.pendingReplayScript) destroyCameraScript(state.pendingReplayScript);
        state.pendingReplayScript = parsed;
        if (state.sceneId !== "taipei_city" && state.sceneId !== "__real_taipei") {
          sceneSel.value = "taipei_city";
          loadScene("taipei_city");
        } else if (!realTaipeiLoading) {
          loadRealTaipeiCity();
        }
        statsEl.textContent = `Loading Taipei City for ${parsed.name}...`;
        return;
      }
      const sameTaipei = targetPreset === "taipei_city" && (state.sceneId === "taipei_city" || state.sceneId === "__real_taipei");
      if (state.sceneId !== targetPreset && !sameTaipei) {
        sceneSel.value = targetPreset;
        loadScene(targetPreset);
      }
    }
    if (state.cameraScript && state.cameraScript !== parsed) destroyCameraScript(state.cameraScript);
    state.cameraScript = parsed;
    state.scriptTime = 0;
    if (parsed.bounces > 0) state.bounces = parsed.bounces;
    applyCameraScriptToState(parsed, 0);
    const isBookmark = parsed.duration <= 1e-5;
    state.scriptPlaying = !isBookmark;
    if (isBookmark && state.wasmHandle > 0) {
      const lodP = wasmStepLod(state, false, 1000, true);
      if (lodP) await lodP;
      const gndP = wasmStepGroundDetail(state, false, 1000, true);
      if (gndP) await gndP;
    }
    state.frame = 0;
    state.sceneResetSeq++;
    syncSliders();
    updateTourButton();
    statsEl.textContent = isBookmark ? `Loaded camera: ${parsed.name}` : `Loaded script: ${parsed.name}`;
  }

  async function loadUserFiles(fileList) {
    const files = Array.from(fileList);
    const jsonFile = files.find(f => f.name.toLowerCase().endsWith(".json"));
    if (jsonFile && files.length === 1) {
      try {
        await initWasmCore();
        const parsed = parseCameraScript(await jsonFile.text());
        await applyLoadedCameraScript(parsed);
      } catch (err) {
        console.error("Camera script load failed:", err);
        statsEl.textContent = `Script error: ${err.message || err}`;
      }
      return;
    }
    const rtpFile = files.find(f => f.name.toLowerCase().endsWith(".rtp"));
    if (rtpFile) {
      statsEl.textContent = `Loading ${rtpFile.name}...`;
      try {
        const oldHandle = (customSceneObj && customSceneObj.wasmHandle) || 0;
        const built = await wasmLoadRtp(
          await rtpFile.arrayBuffer(), rtpFile.name, 1024, state.triBudget || 1050000
        );
        customSceneObj = built;
        let opt = sceneSel.querySelector('option[value="__custom"]');
        if (!opt) {
          opt = document.createElement("option");
          opt.value = "__custom";
          sceneSel.appendChild(opt);
        }
        opt.textContent = "RTP: " + rtpFile.name;
        sceneSel.value = "__custom";
        loadScene("__custom");
        if (oldHandle && oldHandle !== built.wasmHandle) wasmDestroyScene(oldHandle);
      } catch (err) {
        console.error("RTP load failed:", err);
        statsEl.textContent = `RTP load failed: ${err.message || err}`;
      }
      return;
    }
    const rtbFile = files.find(f => f.name.toLowerCase().endsWith(".rtb"));
    if (rtbFile) {
      statsEl.textContent = `Loading ${rtbFile.name}...`;
      try {
        const oldHandle = (customSceneObj && customSceneObj.wasmHandle) || 0;
        const gRes = groundResSel ? (parseInt(groundResSel.value, 10) || 2048) : 2048;
        const built = await wasmLoadRtb(await rtbFile.arrayBuffer(), rtbFile.name, gRes);
        customSceneObj = built;
        let opt = sceneSel.querySelector('option[value="__custom"]');
        if (!opt) {
          opt = document.createElement("option");
          opt.value = "__custom";
          sceneSel.appendChild(opt);
        }
        opt.textContent = "RTB: " + rtbFile.name;
        sceneSel.value = "__custom";
        loadScene("__custom");
        if (oldHandle && oldHandle !== built.wasmHandle) wasmDestroyScene(oldHandle);
      } catch (err) {
        console.error("RTB load failed:", err);
        statsEl.textContent = `RTB load failed: ${err.message || err}`;
      }
      return;
    }

    const objFiles = files.filter(f => f.name.toLowerCase().endsWith(".obj"));
    if (objFiles.length === 0) return;

    const mtlMap = new Map();
    for (const f of files.filter(f => f.name.toLowerCase().endsWith(".mtl"))) {
      parseMtlText(await f.text(), mtlMap);
    }
    const texByKey = new Map();
    const textures = [];
    for (const f of files.filter(f => f.name.toLowerCase().endsWith(".png"))) {
      try {
        const img = await decodePngBlob(f);
        texByKey.set(f.name.toLowerCase(), textures.length);
        textures.push(img);
      } catch (err) { console.warn("PNG decode failed:", f.name, err); }
    }
    await initWasmCore();
    const objTexts = await Promise.all(objFiles.map(f => f.text()));
    const built = assembleObjScene({ name: objFiles[0].name, objTexts, mtlMap, texByKey, textures, manifestMeta: null });
    if (!built) return;
    customSceneObj = built;
    let opt = sceneSel.querySelector('option[value="__custom"]');
    if (!opt) {
      opt = document.createElement("option");
      opt.value = "__custom";
      sceneSel.appendChild(opt);
    }
    opt.textContent = "Custom: " + objFiles[0].name;
    sceneSel.value = "__custom";
    loadScene("__custom");
  }

  function resolveRepoAssetsBase() {
    let p = window.location.pathname;
    if (p.endsWith("/index.html")) p = p.slice(0, -"/index.html".length);
    if (p.endsWith("/")) p = p.slice(0, -1);
    const idx = p.lastIndexOf("/web");
    const rootPath = idx >= 0 ? p.slice(0, idx) : p.replace(/\/[^/]*$/, "");
    return window.location.origin + rootPath + "/assets/";
  }

  function parseManifestMetaAndMeshes(text) {
    const meta = {
      cam: { target: [35.0, 1.6, 8.0], yaw: 0.44, pitch: 0.19, distance: 36.0, fov: 42.0 },
      sky: 0.65, roughness: 0.22, sun: DEFAULT_SUN_DIR.slice(), haze: 0.0, sunDirect: 0.0
    };
    const meshes = [];
    for (const raw of text.split(/\r?\n/)) {
      const line = raw.split("#", 1)[0].trim();
      if (!line) continue;
      const t = line.split(/\s+/);
      if (t[0] === "sky") meta.sky = +t[1];
      else if (t[0] === "metal_roughness") meta.roughness = +t[1];
      else if (t[0] === "haze") meta.haze = Math.max(0, +t[1] || 0);
      else if (t[0] === "sun_direct") meta.sunDirect = Math.max(0, +t[1] || 0);
      else if (t[0] === "sun" && t.length >= 4) meta.sun = vNorm([+t[1]||0, +t[2]||0, +t[3]||0]);
      else if (t[0] === "camera") {
        for (let i = 1; i < t.length; i++) {
          if (t[i] === "target") { meta.cam.target = [+t[i+1], +t[i+2], +t[i+3]]; i += 3; }
          else if (t[i] === "yaw" || t[i] === "pitch" || t[i] === "distance" || t[i] === "fov") { meta.cam[t[i]] = +t[i+1]; i += 1; }
        }
      } else if (t[0] === "mesh" && t[1]) {
        meshes.push(t[1]);
      }
    }
    return { meta, meshes };
  }

  async function loadRealTaipeiCity() {
    if (!canFetchAssets || realTaipeiLoading) return;
    if (realTaipeiSceneObj) {
      sceneSel.value = "__real_taipei";
      loadScene("__real_taipei");
      return;
    }
    realTaipeiLoading = true;
    const prevLabel = btnRealTaipei ? btnRealTaipei.textContent : "";
    if (btnRealTaipei) { btnRealTaipei.disabled = true; btnRealTaipei.textContent = "Loading..."; }
    try {
      const assetsBase = resolveRepoAssetsBase();
      // Primary fast path: full 125,952-building parametric RTP1 blueprint with adaptive multi-LOD
      if (typeof DecompressionStream !== "undefined") {
        try {
          const rtpUrl = new URL("taipei/taipei_city.rtp", assetsBase).href;
          statsEl.textContent = "Fetching taipei_city.rtp...";
          const rtpResp = await fetch(rtpUrl);
          if (rtpResp.ok) {
            const buf = await rtpResp.arrayBuffer();
            const budget = 1050000;
            state.triBudget = budget;
            statsEl.textContent = "Building adaptive Taipei City (WASM)...";
            const builtRtp = await wasmLoadRtp(buf, "Taipei City (Full OSM)", 1024, budget);
            realTaipeiSceneObj = builtRtp;
            let opt = sceneSel.querySelector('option[value="__real_taipei"]');
            if (!opt) {
              opt = document.createElement("option");
              opt.value = "__real_taipei";
              sceneSel.appendChild(opt);
            }
            opt.textContent = "Taipei City (Full OSM)";
            sceneSel.value = "__real_taipei";
            loadScene("__real_taipei");
            if (state.pendingReplayScript) {
              const p = state.pendingReplayScript;
              state.pendingReplayScript = null;
              await applyLoadedCameraScript(p);
            }
            return;
          }
        } catch (rtpErr) {
          console.warn("RTP1 fast path skipped, falling back to RTB1:", rtpErr);
        }
        // Fallback: compact prebuilt-BVH RTB1 showcase binary
        try {
          const rtbUrl = new URL("taipei/taipei_city.rtb", assetsBase).href;
          statsEl.textContent = "Fetching taipei_city.rtb...";
          const rtbResp = await fetch(rtbUrl);
          if (rtbResp.ok) {
            const buf = await rtbResp.arrayBuffer();
            const gRes = groundResSel ? (parseInt(groundResSel.value, 10) || 2048) : 2048;
            statsEl.textContent = `Synthesizing ${gRes}px roads & SAH BVH (WASM)...`;
            const builtRtb = await wasmLoadRtb(buf, "Taipei City (Real OSM)", gRes);
            realTaipeiSceneObj = builtRtb;
            let opt = sceneSel.querySelector('option[value="__real_taipei"]');
            if (!opt) {
              opt = document.createElement("option");
              opt.value = "__real_taipei";
              sceneSel.appendChild(opt);
            }
            opt.textContent = "Taipei City (Real OSM)";
            sceneSel.value = "__real_taipei";
            loadScene("__real_taipei");
            if (state.pendingReplayScript) {
              const p = state.pendingReplayScript;
              state.pendingReplayScript = null;
              await applyLoadedCameraScript(p);
            }
            return;
          }
        } catch (rtbErr) {
          console.warn("RTB fast path skipped, falling back to OBJ:", rtbErr);
        }
      }
      const sceneUrl = new URL("scenes/taipei_city.scene", assetsBase).href;
      statsEl.textContent = "Fetching taipei_city.scene...";
      const sceneResp = await fetch(sceneUrl);
      if (!sceneResp.ok) throw new Error(`HTTP ${sceneResp.status} for taipei_city.scene`);
      const { meta, meshes } = parseManifestMetaAndMeshes(await sceneResp.text());
      if (meshes.length === 0) throw new Error("No mesh entries in manifest");

      let done = 0;
      const objUrls = meshes.map(rel => new URL(rel, sceneUrl).href);
      const objTexts = await Promise.all(objUrls.map(async (u) => {
        const r = await fetch(u);
        if (!r.ok) throw new Error(`HTTP ${r.status} for ${u.split("/").pop()}`);
        const txt = await r.text();
        done++;
        statsEl.textContent = `Fetching OBJ (${done}/${objUrls.length})...`;
        return txt;
      }));

      const mtlUrlSet = new Set();
      for (let i = 0; i < objTexts.length; i++) {
        for (const raw of objTexts[i].split(/\r?\n/)) {
          const line = raw.trim();
          if (line.startsWith("mtllib ")) {
            const rel = line.slice(7).trim();
            if (rel) mtlUrlSet.add(new URL(rel, objUrls[i]).href);
          }
        }
      }
      const mtlMap = new Map();
      statsEl.textContent = `Fetching ${mtlUrlSet.size} MTL...`;
      await Promise.all(Array.from(mtlUrlSet).map(async (mu) => {
        const r = await fetch(mu);
        if (!r.ok) throw new Error(`HTTP ${r.status} for ${mu.split("/").pop()}`);
        parseMtlText(await r.text(), mtlMap, mu);
      }));

      const texUrlMap = new Map(); // resolvedUrl -> rawKey
      for (const m of mtlMap.values()) {
        if (m.mapKdRaw && m.mtlDirUrl) {
          const tu = new URL(m.mapKdRaw, m.mtlDirUrl).href;
          if (!texUrlMap.has(tu)) texUrlMap.set(tu, m.mapKdRaw);
        }
      }
      const texByKey = new Map();
      const textures = [];
      let td = 0;
      statsEl.textContent = `Fetching textures (0/${texUrlMap.size})...`;
      await Promise.all(Array.from(texUrlMap.entries()).map(async ([tu, rawKey]) => {
        const r = await fetch(tu);
        if (!r.ok) return;
        const img = await decodePngBlob(await r.blob());
        const idx = textures.length;
        textures.push(img);
        texByKey.set(rawKey, idx);
        texByKey.set(rawKey.split("/").pop().toLowerCase(), idx);
        td++;
        statsEl.textContent = `Fetching textures (${td}/${texUrlMap.size})...`;
      }));

      statsEl.textContent = "Building SAH BVH...";
      await initWasmCore();
      await new Promise(res => setTimeout(res, 16));
      const built = assembleObjScene({ name: "Taipei City (Real OSM)", objTexts, mtlMap, texByKey, textures, manifestMeta: meta });
      if (!built) throw new Error("Failed to assemble triangles");

      realTaipeiSceneObj = built;
      let opt = sceneSel.querySelector('option[value="__real_taipei"]');
      if (!opt) {
        opt = document.createElement("option");
        opt.value = "__real_taipei";
        sceneSel.appendChild(opt);
      }
      opt.textContent = "Taipei City (Real OSM)";
      sceneSel.value = "__real_taipei";
      loadScene("__real_taipei");
      if (state.pendingReplayScript) {
        const p = state.pendingReplayScript;
        state.pendingReplayScript = null;
        await applyLoadedCameraScript(p);
      }
    } catch (err) {
      if (state.pendingReplayScript) {
        destroyCameraScript(state.pendingReplayScript);
        state.pendingReplayScript = null;
      }
      console.error("Real Taipei OSM load failed:", err);
      statsEl.textContent = `OSM fetch failed: ${err.message || err}`;
      if (btnRealTaipei) btnRealTaipei.textContent = prevLabel || "Load Real OSM";
    } finally {
      realTaipeiLoading = false;
      if (btnRealTaipei) btnRealTaipei.disabled = false;
    }
  }
