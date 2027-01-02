  // Zero-reset hover-only road highlight decals + dynamic bilingual 3D Taipei street-name sign atlas
  // driven by C++23 Wasm SSOT (road names live on 3D traffic-signal & street-light signs + HUD card).
  const RT_CARDINALS = ["N", "NE", "E", "SE", "S", "SW", "W", "NW"];
  const RT_DECAL_RES = [1024, 768, 512];
  const RT_SIGN_W = 256;
  const RT_SIGN_H = 64;

  let rtRoadLoadState = "idle"; // idle | loading | ready | fallback
  let rtPlacesLoadState = "idle"; // idle | loading | ready | unavailable
  let rtNavDemUploaded = false;
  let rtNavPosePtr = 0;
  let rtNavInitPending = false;
  let rtHoveredRoadNid = -1;
  let rtHoveredPlaceId = -1;
  let rtSearchBound = false;
  let rtLastOverlayKey = "";
  let rtLastOverlayAt = 0;
  let rtLastPickAt = 0;
  let rtPickSeq = 0;
  let rtPickInFlight = false;
  let rtPendingPickClient = null;
  let rtSignCanvas = null;
  let rtSignCtx = null;
  const rtSignSlotsSeen = new Set();

  const rtDecalCache = [0, 1, 2].map(() => ({
    workCanvas: null,
    w: 0,
    h: 0,
    baseVersion: -1,
    lastEnabled: false,
    lastHovered: -1,
    lastWorldRect: [0, 0, 0, 0]
  }));

  if (typeof window !== "undefined") {
    window.__rtRoadTexStats = {
      lastStampMs: 0,
      lastHoverMs: 0,
      hoveredNid: -1,
      lastPickMs: 0,
      decalsEnabled: false,
      hoveredPlaceId: -1,
      hoverBldEnabled: false,
      assignedSignCount: 0,
      signSlotsUsed: 0
    };
  }

  function rtResetStreetSignCache() {
    rtSignSlotsSeen.clear();
    if (rtWasmExports && rtWasmExports.rt_nav_reset_sign_cache) {
      rtWasmExports.rt_nav_reset_sign_cache();
    }
    if (typeof window !== "undefined" && window.__rtRoadTexStats) {
      window.__rtRoadTexStats.assignedSignCount = 0;
      window.__rtRoadTexStats.signSlotsUsed = 0;
    }
  }

  function rtAbbrevRoadEn(en) {
    if (!en || !rtWasmExports || !rtWasmExports.rt_nav_abbrev_en) return en || "";
    const ex = rtWasmExports;
    const enc = rtTextEnc.encode(en);
    const inP = ex.rt_alloc(enc.length);
    const outCap = Math.max(64, enc.length + 16);
    const outP = ex.rt_alloc(outCap);
    if (!inP || !outP) {
      if (inP) ex.rt_free(inP);
      if (outP) ex.rt_free(outP);
      return en;
    }
    new Uint8Array(ex.memory.buffer, inP, enc.length).set(enc);
    const n = ex.rt_nav_abbrev_en(inP, enc.length, outP, outCap);
    const out = n > 0 ? rtTextDec.decode(new Uint8Array(ex.memory.buffer, outP, n)) : en;
    ex.rt_free(inP);
    ex.rt_free(outP);
    return out;
  }

  function rtRenderSignTile(zh, en, isCantilever) {
    if (!rtSignCanvas) {
      rtSignCanvas = rtMakeCanvas(RT_SIGN_W, RT_SIGN_H);
      rtSignCtx = rtSignCanvas.getContext("2d", { willReadFrequently: true });
    }
    const ctx = rtSignCtx;
    ctx.setTransform(1, 0, 0, 1, 0, 0);
    // Taipei emerald green (#006B46)
    ctx.fillStyle = "#006b46";
    ctx.fillRect(0, 0, RT_SIGN_W, RT_SIGN_H);
    // Rounded white inner border
    ctx.strokeStyle = "#f6f8f7";
    ctx.lineWidth = 3;
    ctx.beginPath();
    if (ctx.roundRect) ctx.roundRect(4, 4, RT_SIGN_W - 8, RT_SIGN_H - 8, 6);
    else ctx.rect(4, 4, RT_SIGN_W - 8, RT_SIGN_H - 8);
    ctx.stroke();
    // Subtle left & right chevron arrows on cantilever lightbox signs
    if (isCantilever) {
      ctx.fillStyle = "#f0f7f4";
      ctx.beginPath(); ctx.moveTo(10, 32); ctx.lineTo(21, 22); ctx.lineTo(21, 42); ctx.closePath(); ctx.fill();
      ctx.beginPath(); ctx.moveTo(RT_SIGN_W - 10, 32); ctx.lineTo(RT_SIGN_W - 21, 22); ctx.lineTo(RT_SIGN_W - 21, 42); ctx.closePath(); ctx.fill();
    }
    const maxW = isCantilever ? (RT_SIGN_W - 54) : (RT_SIGN_W - 24);
    ctx.fillStyle = "#ffffff";
    ctx.textAlign = "center";
    ctx.textBaseline = "middle";
    const drawFit = (txt, fam, weight, startPx, minPx, cy) => {
      if (!txt) return;
      for (let px = startPx; px >= minPx; px -= 1) {
        ctx.font = `${weight} ${px}px ${fam}`;
        if (ctx.measureText(txt).width <= maxW || px <= minPx) {
          ctx.fillText(txt, RT_SIGN_W * 0.5, cy);
          return;
        }
      }
    };
    const zhFam = '"Noto Sans TC", "Microsoft JhengHei", "PingFang TC", sans-serif';
    const enFam = 'ui-sans-serif, system-ui, "Segoe UI", sans-serif';
    if (zh && en) {
      drawFit(zh, zhFam, 700, 26, 15, 24);
      drawFit(en, enFam, 600, 14, 9, 47);
    } else if (zh) {
      drawFit(zh, zhFam, 700, 28, 15, 32);
    } else {
      drawFit(en || "Taipei City", enFam, 700, 19, 10, 32);
    }
    return ctx.getImageData(0, 0, RT_SIGN_W, RT_SIGN_H).data;
  }

  function rtUpdateStreetSigns() {
    if (!rtWasmExports || !rtEnsureNavWasmReady()) return false;
    if (rtRoadLoadState === "idle" || rtRoadLoadState === "loading") return false;
    if (state.signAtlasY0 < 0 || state.signMatBase < 0 || state.instCount <= 0) return false;
    if (state.signCantileverRoot < 0 && state.signPoleRoot < 0) return false;

    const ex = rtWasmExports;
    const instCount = state.instCount | 0;
    const byteLen = instCount * 32;
    const instPtr = ex.rt_alloc(byteLen);
    const outCntPtr = rtNavPosePtr;
    if (!instPtr || !outCntPtr) {
      if (instPtr) ex.rt_free(instPtr);
      return false;
    }
    new Float32Array(ex.memory.buffer, instPtr, instCount * 8).set(state.instances.subarray(0, instCount * 8));
    const nJobs = ex.rt_nav_assign_sign_slots(
      instPtr, instCount >>> 0,
      state.signCantileverRoot | 0, state.signPoleRoot | 0,
      state.signMatBase | 0, outCntPtr
    );
    const assigned = new Uint32Array(ex.memory.buffer, outCntPtr, 1)[0];
    state.instances.set(new Float32Array(ex.memory.buffer, instPtr, instCount * 8), 0);
    ex.rt_free(instPtr);

    if (nJobs > 0 && state.atlas && state.atlas.data && state.atlas.w >= RT_SIGN_W) {
      const cols = Math.floor(state.atlas.w / RT_SIGN_W);
      const jobsPtr = ex.rt_nav_sign_jobs_ptr();
      if (jobsPtr && cols > 0) {
        const jobs = new Int32Array(ex.memory.buffer, jobsPtr, nJobs * 3);
        for (let i = 0; i < nJobs; i++) {
          const slot = jobs[i * 3 + 0];
          const nid = jobs[i * 3 + 1];
          const isCant = jobs[i * 3 + 2] !== 0;
          let zh = "\u81fa\u5317\u5e02";
          let en = "Taipei City";
          if (nid >= 0) {
            const [p, s] = rtReadNavName(nid);
            const hasNonAscii = /[^\x20-\x7e]/.test(p);
            zh = hasNonAscii ? p : "";
            en = rtAbbrevRoadEn(s || (hasNonAscii ? "" : p));
          }
          const rgba = new Uint8Array(rtRenderSignTile(zh, en, isCant));
          const col = slot % cols;
          const row = Math.floor(slot / cols);
          const dstX = col * RT_SIGN_W;
          const dstY = state.signAtlasY0 + row * RT_SIGN_H;
          for (let y = 0; y < RT_SIGN_H; y++) {
            const sOff = y * RT_SIGN_W * 4;
            const dOff = ((dstY + y) * state.atlas.w + dstX) * 4;
            state.atlas.data.set(rgba.subarray(sOff, sOff + RT_SIGN_W * 4), dOff);
          }
          if (!state.signAtlasDirtyTiles) state.signAtlasDirtyTiles = [];
          state.signAtlasDirtyTiles.push({ col, row, rgba });
          rtSignSlotsSeen.add(slot);
        }
      }
    }
    if (assigned > 0) state.instBufDirty = true;
    if (typeof window !== "undefined" && window.__rtRoadTexStats) {
      window.__rtRoadTexStats.assignedSignCount = assigned;
      window.__rtRoadTexStats.signSlotsUsed = rtSignSlotsSeen.size;
    }
    return assigned > 0;
  }

  function rtIsTaipeiScene() {
    return state.sceneId === "taipei_city" || state.sceneId === "__real_taipei";
  }

  function rtEnsureNavWasmReady() {
    const ex = rtWasmExports;
    if (!ex) return false;
    if (!rtNavDemUploaded) {
      if (typeof TAIPEI_DEM_GRID !== "undefined" && TAIPEI_DEM_GRID && TAIPEI_DEM_GRID.heights_m) {
        const [bx0, bx1, bz0, bz1] = TAIPEI_DEM_GRID.bounds;
        const arr = new Float32Array(TAIPEI_DEM_GRID.heights_m);
        const p = ex.rt_alloc(arr.byteLength);
        if (p) {
          new Float32Array(ex.memory.buffer, p, arr.length).set(arr);
          ex.rt_nav_set_dem(p, TAIPEI_DEM_GRID.nx | 0, TAIPEI_DEM_GRID.nz | 0, bx0, bx1, bz0, bz1);
          ex.rt_free(p);
        }
      }
      if (ex.rt_nav_anchor_count() === 0) ex.rt_nav_load_fallback();
      rtNavDemUploaded = true;
    }
    if (!rtNavPosePtr) rtNavPosePtr = ex.rt_alloc(12 * 8);
    return rtNavPosePtr !== 0;
  }

  function rtReadNavName(nid) {
    const ex = rtWasmExports;
    if (!ex || nid < 0) return ["", ""];
    const mem = new Uint8Array(ex.memory.buffer);
    const p1 = ex.rt_nav_name_primary_ptr(nid >>> 0);
    const l1 = ex.rt_nav_name_primary_len(nid >>> 0);
    const p2 = ex.rt_nav_name_secondary_ptr(nid >>> 0);
    const l2 = ex.rt_nav_name_secondary_len(nid >>> 0);
    return [
      l1 > 0 ? rtTextDec.decode(mem.subarray(p1, p1 + l1)) : "",
      l2 > 0 ? rtTextDec.decode(mem.subarray(p2, p2 + l2)) : ""
    ];
  }

  function rtReadPlace(pid) {
    const ex = rtWasmExports;
    if (!ex || !ex.rt_nav_place_addr_ptr || pid < 0) return ["", ""];
    const mem = new Uint8Array(ex.memory.buffer);
    const ap = ex.rt_nav_place_addr_ptr(pid >>> 0);
    const al = ex.rt_nav_place_addr_len(pid >>> 0);
    const sp = ex.rt_nav_place_store_ptr(pid >>> 0);
    const sl = ex.rt_nav_place_store_len(pid >>> 0);
    return [
      al > 0 ? rtTextDec.decode(mem.subarray(ap, ap + al)) : "",
      sl > 0 ? rtTextDec.decode(mem.subarray(sp, sp + sl)) : ""
    ];
  }

  function rtRenderPlaceEl(pid, isHover) {
    if (!navPlaceEl) return;
    if (pid < 0) {
      navPlaceEl.style.display = "none";
      navPlaceEl.textContent = "";
      return;
    }
    const [addr, store] = rtReadPlace(pid);
    if (!addr && !store) {
      navPlaceEl.style.display = "none";
      return;
    }
    navPlaceEl.style.display = "";
    navPlaceEl.textContent = "";
    if (addr) {
      const aSpan = document.createElement("span");
      aSpan.textContent = `${isHover ? "\u{1F4CD} " : ""}${addr}`;
      navPlaceEl.appendChild(aSpan);
    }
    if (store) {
      const sSpan = document.createElement("span");
      sSpan.className = "rt-nav-store";
      sSpan.textContent = `\u{1F3EA} ${store}`;
      navPlaceEl.appendChild(sSpan);
    }
  }

  function rtBindNavSearch() {
    if (rtSearchBound || !navSearchInputEl || !navSearchListEl) return;
    rtSearchBound = true;
    const stopEv = (e) => { e.stopPropagation(); };
    for (const ev of ["keydown", "keyup", "keypress", "pointerdown", "pointerup", "wheel", "touchstart"]) {
      navSearchWrapEl && navSearchWrapEl.addEventListener(ev, stopEv, { passive: false });
    }
    let timer = 0;
    const runSearch = () => {
      const q = (navSearchInputEl.value || "").trim();
      const ex = rtWasmExports;
      if (!q || !ex || !ex.rt_nav_search_places || rtPlacesLoadState !== "ready") {
        navSearchListEl.style.display = "none";
        navSearchListEl.innerHTML = "";
        return;
      }
      const enc = rtTextEnc.encode(q);
      const qp = ex.rt_alloc(enc.length);
      if (!qp) return;
      new Uint8Array(ex.memory.buffer, qp, enc.length).set(enc);
      const n = ex.rt_nav_search_places(qp, enc.length, 8);
      ex.rt_free(qp);
      navSearchListEl.innerHTML = "";
      if (n <= 0) {
        navSearchListEl.style.display = "none";
        return;
      }
      const idsPtr = ex.rt_nav_search_ids_ptr();
      const ids = new Uint32Array(ex.memory.buffer, idsPtr, n);
      for (let i = 0; i < n; i++) {
        const pid = ids[i];
        const [addr, store] = rtReadPlace(pid);
        const btn = document.createElement("button");
        btn.type = "button";
        btn.className = "rt-nav-search-item";
        btn.textContent = addr || store;
        if (store && addr) {
          const sm = document.createElement("small");
          sm.textContent = store;
          btn.appendChild(sm);
        }
        btn.addEventListener("click", () => {
          const outP = ex.rt_alloc(12);
          if (outP && ex.rt_nav_place_center(pid, outP)) {
            const c = new Float32Array(ex.memory.buffer, outP, 3);
            const wx = c[0], wz = c[1], wr = c[2];
            ex.rt_free(outP);
            const gy = (typeof TAIPEI_DEM_GRID !== "undefined" && TAIPEI_DEM_GRID && TAIPEI_DEM_GRID.heights_m)
              ? state.target[1] : 0.08;
            state.target[0] = wx;
            state.target[1] = Math.max(0.08, gy);
            state.target[2] = wz;
            state.distance = Math.max(0.65, Math.min(2.2, wr * 3.8));
            state.pitch = -0.34;
            rtHoveredPlaceId = pid;
            navSearchListEl.style.display = "none";
            if (typeof resetAccum === "function") resetAccum();
            updateNavOverlay(true);
          } else if (outP) {
            ex.rt_free(outP);
          }
        });
        navSearchListEl.appendChild(btn);
      }
      navSearchListEl.style.display = "";
    };
    navSearchInputEl.addEventListener("input", () => {
      clearTimeout(timer);
      timer = setTimeout(runSearch, 120);
    });
    navSearchInputEl.addEventListener("keydown", (e) => {
      if (e.key === "Escape") {
        navSearchListEl.style.display = "none";
        navSearchInputEl.blur();
      }
    });
  }

  function rtClearHoveredRoad() {
    rtPickSeq++;
    rtPendingPickClient = null;
    if (rtHoveredRoadNid !== -1 || rtHoveredPlaceId !== -1 || state.hoverBldEnabled) {
      rtHoveredRoadNid = -1;
      rtHoveredPlaceId = -1;
      state.hoverBldEnabled = false;
      state.hoverBldBox = [0, 0, 0, 0];
      state.hoverBldRot = [1, 0, 0.010, 0];
      state.hoverBldY = [0, 0, 0, 0];
      if (typeof window !== "undefined" && window.__rtRoadTexStats) {
        window.__rtRoadTexStats.hoveredNid = -1;
        window.__rtRoadTexStats.hoveredPlaceId = -1;
        window.__rtRoadTexStats.hoverBldEnabled = false;
      }
      rtSyncRoadTextureOverlay(true, true);
    }
  }

  function rtGetActiveCanvasRect() {
    const sw = stage.clientWidth || canvas.width || 1280;
    const sh = stage.clientHeight || canvas.height || 720;
    const cAsp = (canvas.width && canvas.height) ? (canvas.width / canvas.height) : (16 / 9);
    const sAsp = sw / Math.max(1, sh);
    if (sAsp > cAsp) {
      const h = sh, w = h * cAsp;
      return { left: (sw - w) * 0.5, top: 0, width: w, height: h };
    }
    const w = sw, h = w / cAsp;
    return { left: 0, top: (sh - h) * 0.5, width: w, height: h };
  }

  function rtMakeCanvas(w, h) {
    const c = document.createElement("canvas");
    c.width = w;
    c.height = h;
    return c;
  }

  function rtSyncRoadTextureOverlay(force = false, isHoverChange = false) {
    if (!state.detailRings || !state.decalRings || !rtIsTaipeiScene()) {
      state.decalsEnabled = false;
      if (typeof window !== "undefined" && window.__rtRoadTexStats) window.__rtRoadTexStats.decalsEnabled = false;
      return false;
    }
    const ex = rtWasmExports;
    const active = !!state.overlayEnabled && rtHoveredRoadNid >= 0 && !!ex && rtEnsureNavWasmReady();
    state.decalsEnabled = active;
    if (typeof window !== "undefined" && window.__rtRoadTexStats) {
      window.__rtRoadTexStats.decalsEnabled = active;
      window.__rtRoadTexStats.hoveredNid = rtHoveredRoadNid;
    }
    if (!active) return false; // instant off — ZERO accumulation reset & ZERO decal sampling when not hovering!

    const t0 = performance.now();
    let anyChanged = false;

    for (let r = 0; r < DETAIL_RING_COUNT; r++) {
      const ring = state.detailRings[r];
      const dr = state.decalRings[r];
      const cache = rtDecalCache[r];
      if (!ring || !ring.uvRect || ring.uvRect[2] <= 0 ||
          !ring.worldRect || ring.worldRect[2] <= ring.worldRect[0]) {
        cache.lastEnabled = false;
        cache.baseVersion = -1;
        cache.lastWorldRect = [0, 0, 0, 0];
        dr.worldRect = [0, 0, 0, 0];
        dr.canvasSource = null;
        dr.dirty = true;
        continue;
      }

      const wr = ring.worldRect;
      const lwr = cache.lastWorldRect;
      const rectChanged = Math.abs(wr[0] - lwr[0]) > 1e-4 || Math.abs(wr[1] - lwr[1]) > 1e-4 ||
                          Math.abs(wr[2] - lwr[2]) > 1e-4 || Math.abs(wr[3] - lwr[3]) > 1e-4;
      const needStamp = force ||
        (ring.baseVersion !== cache.baseVersion) ||
        !cache.lastEnabled ||
        (rtHoveredRoadNid !== cache.lastHovered) ||
        rectChanged;
      if (!needStamp) continue;

      const dw = RT_DECAL_RES[r];
      const dh = RT_DECAL_RES[r];
      if (!cache.workCanvas || cache.w !== dw || cache.h !== dh) {
        cache.workCanvas = rtMakeCanvas(dw, dh);
        cache.w = dw;
        cache.h = dh;
      }

      const wctx = cache.workCanvas.getContext("2d");
      wctx.setTransform(1, 0, 0, 1, 0, 0);
      wctx.clearRect(0, 0, dw, dh); // transparent clear — hover highlight only!

      const [wx0, wz0, wx1, wz1] = wr;
      const hwPtr = rtNavPosePtr; // reuse 4 bytes of Wasm scratch
      const nSegs = ex.rt_nav_tile_highlight(rtHoveredRoadNid >>> 0, wx0, wz0, wx1, wz1, dw, hwPtr);
      if (nSegs > 0) {
        const hwPx = Math.max(2.5, new Float32Array(ex.memory.buffer, hwPtr, 1)[0]);
        const segPtr = ex.rt_nav_tile_hl_ptr();
        if (segPtr) {
          const segs = new Float32Array(ex.memory.buffer, segPtr, nSegs * 4);
          wctx.save();
          wctx.beginPath();
          for (let i = 0; i < nSegs; i++) {
            const o = i * 4;
            wctx.moveTo(segs[o], segs[o + 1]);
            wctx.lineTo(segs[o + 2], segs[o + 3]);
          }
          wctx.lineCap = "round";
          wctx.lineJoin = "round";
          wctx.strokeStyle = "rgba(251, 191, 36, 0.56)";
          wctx.lineWidth = hwPx * 2.35;
          wctx.stroke();
          wctx.strokeStyle = "rgba(254, 249, 195, 0.86)";
          wctx.lineWidth = hwPx * 0.90;
          wctx.stroke();
          wctx.restore();
        }
      }

      dr.w = dw;
      dr.h = dh;
      dr.worldRect = wr.slice();
      dr.canvasSource = cache.workCanvas;
      dr.dirty = true;
      cache.baseVersion = ring.baseVersion;
      cache.lastEnabled = true;
      cache.lastHovered = rtHoveredRoadNid;
      cache.lastWorldRect = wr.slice();
      anyChanged = true;
    }

    if (anyChanged) {
      const dt = performance.now() - t0;
      if (typeof window !== "undefined" && window.__rtRoadTexStats) {
        window.__rtRoadTexStats.lastStampMs = Number(dt.toFixed(2));
        if (isHoverChange) window.__rtRoadTexStats.lastHoverMs = Number(dt.toFixed(2));
        window.__rtRoadTexStats.hoveredNid = rtHoveredRoadNid;
      }
      // Intentionally DO NOT touch state.frame or state.sceneResetSeq — ZERO accumulation reset!
    }
    return anyChanged;
  }

  function rtPickRoadAtClientPos(clientX, clientY) {
    if (!state.overlayEnabled || !rtIsTaipeiScene() || !rtWasmExports || !rtEnsureNavWasmReady()) return -1;
    if (state.wasmHandle > 0 && state.groundMatIndex >= 0 && typeof wasmPickRay === "function") {
      if (rtPickInFlight) {
        rtPendingPickClient = [clientX, clientY];
        return rtHoveredRoadNid;
      }
      rtLastPickAt = performance.now();
      const sr = stage.getBoundingClientRect();
      const sx = clientX - sr.left;
      const sy = clientY - sr.top;
      const rect = rtGetActiveCanvasRect();
      const seq = ++rtPickSeq;
      const t0 = performance.now();
      rtPickInFlight = true;
      wasmPickRay(state, sx, sy, rect).then((res) => {
        if (seq !== rtPickSeq || !state.overlayEnabled) return;
        let nid = (res && res.isGround)
          ? rtWasmExports.rt_nav_pick_road_xz(res.x, res.z, res.t)
          : -1;
        let pid = (nid < 0 && res && res.hit && !res.isGround && rtPlacesLoadState === "ready" && rtWasmExports.rt_nav_pick_place_xz)
          ? rtWasmExports.rt_nav_pick_place_xz(res.x, res.z, 0.06)
          : -1;
        // Strict single-owner mutual exclusion: every pixel owns at most one road OR one building.
        if (nid >= 0) {
          pid = -1;
          state.hoverBldEnabled = false;
        } else if (pid >= 0) {
          nid = -1;
          state.decalsEnabled = false;
          if (res && res.obb && res.obb.length >= 8) {
            state.hoverBldBox = [res.obb[0], res.obb[1], res.obb[2], res.obb[3]];
            state.hoverBldRot = [res.obb[4], res.obb[5], 0.010, 0];
            state.hoverBldY = [res.obb[6], res.obb[7], 0, 0];
            state.hoverBldEnabled = true;
          } else if (rtWasmExports.rt_nav_place_obb) {
            const out8Ptr = rtNavPosePtr; // reuse scratch buffer (96 bytes >= 32 bytes)
            const ok = rtWasmExports.rt_nav_place_obb(0, pid >>> 0, res.x, res.z, out8Ptr);
            if (ok) {
              const obb = new Float32Array(rtWasmExports.memory.buffer, out8Ptr, 8);
              state.hoverBldBox = [obb[0], obb[1], obb[2], obb[3]];
              state.hoverBldRot = [obb[4], obb[5], 0.010, 0];
              state.hoverBldY = [obb[6], obb[7], 0, 0];
              state.hoverBldEnabled = true;
            } else {
              state.hoverBldEnabled = false;
            }
          } else {
            state.hoverBldEnabled = false;
          }
        } else {
          state.hoverBldEnabled = false;
        }
        if (typeof window !== "undefined" && window.__rtRoadTexStats) {
          window.__rtRoadTexStats.lastPickMs = Number((performance.now() - t0).toFixed(2));
          window.__rtRoadTexStats.hoveredPlaceId = pid;
          window.__rtRoadTexStats.hoverBldEnabled = !!state.hoverBldEnabled;
        }
        const changed = (nid !== rtHoveredRoadNid) || (pid !== rtHoveredPlaceId);
        if (changed) {
          const roadChanged = (nid !== rtHoveredRoadNid);
          rtHoveredRoadNid = nid;
          rtHoveredPlaceId = pid;
          if (roadChanged) rtSyncRoadTextureOverlay(true, true);
          updateNavOverlay(true);
        }
      }).catch(() => {}).finally(() => {
        rtPickInFlight = false;
        if (rtPendingPickClient && state.overlayEnabled) {
          const [nx, ny] = rtPendingPickClient;
          rtPendingPickClient = null;
          rtPickRoadAtClientPos(nx, ny);
        }
      });
      return rtHoveredRoadNid;
    }
    const now = performance.now();
    if (now - rtLastPickAt < 25) return rtHoveredRoadNid;
    rtLastPickAt = now;
    const sr = stage.getBoundingClientRect();
    const sx = clientX - sr.left;
    const sy = clientY - sr.top;
    const rect = rtGetActiveCanvasRect();
    const t0 = performance.now();
    const nid = rtWasmExports.rt_nav_pick_road(
      sx, sy,
      state.target[0], state.target[1], state.target[2],
      state.yaw, state.pitch, state.distance, state.fov,
      rect.left, rect.top, rect.width, rect.height
    );
    if (typeof window !== "undefined" && window.__rtRoadTexStats) {
      window.__rtRoadTexStats.lastPickMs = Number((performance.now() - t0).toFixed(2));
    }
    if (nid !== rtHoveredRoadNid) {
      rtHoveredRoadNid = nid;
      rtSyncRoadTextureOverlay(true, true);
      updateNavOverlay(true);
    }
    return nid;
  }

  async function ensurePlacesLoaded() {
    if (rtPlacesLoadState === "ready" || rtPlacesLoadState === "loading" || rtPlacesLoadState === "unavailable") return;
    if (!canFetchAssets || !rtWasmExports || !rtWasmExports.rt_nav_load_places) {
      rtPlacesLoadState = "unavailable";
      return;
    }
    rtPlacesLoadState = "loading";
    try {
      const url = new URL("taipei/taipei_places.bin", resolveRepoAssetsBase()).href;
      const resp = await fetch(url);
      if (!resp.ok) throw new Error(`HTTP ${resp.status}`);
      const bytes = new Uint8Array(await resp.arrayBuffer());
      const ex = rtWasmExports;
      const p = ex.rt_alloc(bytes.length);
      if (!p) throw new Error("WASM alloc failed for taipei_places.bin");
      new Uint8Array(ex.memory.buffer, p, bytes.length).set(bytes);
      const count = ex.rt_nav_load_places(p, bytes.length);
      ex.rt_free(p);
      if (count > 0) {
        rtPlacesLoadState = "ready";
        rtBindNavSearch();
        if (navSearchWrapEl) navSearchWrapEl.style.display = "";
        updateNavOverlay(true);
        return;
      }
      rtPlacesLoadState = "unavailable";
    } catch (err) {
      console.warn("[overlay] Places index unavailable:", err.message || err);
      rtPlacesLoadState = "unavailable";
    }
  }

  async function ensureRoadLabelsLoaded() {
    ensurePlacesLoaded();
    if (rtRoadLoadState === "ready" || rtRoadLoadState === "loading") return;
    if (!rtWasmExports) {
      await initWasmCore();
    }
    rtEnsureNavWasmReady();
    if (!canFetchAssets) {
      rtRoadLoadState = "fallback";
      return;
    }
    rtRoadLoadState = "loading";
    try {
      const url = new URL("taipei/road_labels.json", resolveRepoAssetsBase()).href;
      const resp = await fetch(url);
      if (!resp.ok) throw new Error(`HTTP ${resp.status}`);
      const bytes = new Uint8Array(await resp.arrayBuffer());
      const ex = rtWasmExports;
      const p = ex.rt_alloc(bytes.length);
      if (!p) throw new Error("WASM alloc failed for road_labels.json");
      new Uint8Array(ex.memory.buffer, p, bytes.length).set(bytes);
      const loaded = ex.rt_nav_load_json(p, bytes.length);
      ex.rt_free(p);
      if (loaded > 0) {
        rtRoadLoadState = "ready";
        rtHoveredRoadNid = -1;
        rtUpdateStreetSigns();
        rtSyncRoadTextureOverlay(true);
        updateNavOverlay(true);
        return;
      }
      throw new Error("Invalid road_labels.json schema");
    } catch (err) {
      console.warn("[overlay] Using fallback road labels:", err.message || err);
      if (rtWasmExports) rtWasmExports.rt_nav_load_fallback();
      rtRoadLoadState = "fallback";
      rtUpdateStreetSigns();
      rtSyncRoadTextureOverlay(true);
    }
  }

  function updateNavOverlay(force = false) {
    if (!state.overlayEnabled || !navOverlayEl) return;
    if (!rtWasmExports) {
      if (!rtNavInitPending) {
        rtNavInitPending = true;
        initWasmCore().then(() => { rtNavInitPending = false; updateNavOverlay(true); }).catch(() => { rtNavInitPending = false; });
      }
      return;
    }
    if (!rtEnsureNavWasmReady()) return;

    const now = performance.now();
    const key = `${state.sceneId}|${state.target[0].toFixed(3)},${state.target[1].toFixed(3)},${state.target[2].toFixed(3)}|${state.yaw.toFixed(4)},${state.pitch.toFixed(4)},${state.distance.toFixed(3)},${state.fov.toFixed(1)}|${rtRoadLoadState}|${rtPlacesLoadState}|${rtHoveredRoadNid}|${rtHoveredPlaceId}`;
    if (!force && (key === rtLastOverlayKey || now - rtLastOverlayAt < 65)) return;
    rtLastOverlayKey = key;
    rtLastOverlayAt = now;

    if (roadLabelsEl) roadLabelsEl.style.display = "none";
    if (roadHlCanvas) roadHlCanvas.style.display = "none";

    const taipei = rtIsTaipeiScene();
    const ex = rtWasmExports;
    ex.rt_nav_query_pose(
      state.target[0], state.target[1], state.target[2],
      state.yaw, state.pitch, state.distance, state.fov,
      taipei ? 1 : 0, rtNavPosePtr
    );
    const q = new Float64Array(ex.memory.buffer, rtNavPosePtr, 12);
    const headingDeg = q[0];
    const pitchDeg = q[1];
    const cardinal = RT_CARDINALS[Math.max(0, Math.min(7, q[2] | 0))];
    const eyeX = q[3], eyeY = q[4], eyeZ = q[5];
    const hStr = String(Math.round(headingDeg) % 360).padStart(3, "0");
    const pSign = pitchDeg >= 0 ? "+" : "";

    if (compassNeedleEl) compassNeedleEl.setAttribute("transform", `rotate(${headingDeg.toFixed(1)} 22 22)`);
    if (navHeadingEl) navHeadingEl.textContent = `${cardinal} ${hStr}\u00b0 \u00b7 Pitch ${pSign}${Math.round(pitchDeg)}\u00b0`;

    if (taipei) {
      ensureRoadLabelsLoaded();
      const lat = q[6], lon = q[7], altM = q[8];
      const primaryNid = Math.round(q[9]);
      const primaryDistM = q[10];
      const crossNid = Math.round(q[11]);
      if (navPosEl) {
        navPosEl.textContent = `${lat.toFixed(5)}\u00b0N, ${lon.toFixed(5)}\u00b0E \u00b7 Alt ${Math.round(altM)}m (${eyeX.toFixed(1)}, ${eyeY.toFixed(2)}, ${eyeZ.toFixed(1)})`;
      }
      const setLabeledRow = (el, label, primary, subText) => {
        if (!el) return;
        if (!primary) {
          el.style.display = "none";
          el.textContent = "";
          return;
        }
        el.style.display = "";
        el.textContent = "";
        const lbl = document.createElement("span");
        lbl.className = "rt-nav-lbl";
        lbl.textContent = label;
        el.appendChild(lbl);
        el.appendChild(document.createTextNode(primary));
        if (subText) {
          const sub = document.createElement("span");
          sub.className = "rt-nav-road-en";
          sub.textContent = subText;
          el.appendChild(sub);
        }
      };

      // 1. Current Location (ALWAYS camera's current road/intersection — never overwritten by hover)
      if (navCurrentEl) {
        if (primaryNid >= 0) {
          const [zh, en] = rtReadNavName(primaryNid);
          const xName = crossNid >= 0 ? rtReadNavName(crossNid)[0] : "";
          const xLabel = xName ? ` \u00d7 ${xName}` : "";
          setLabeledRow(navCurrentEl, "Current", `${zh}${xLabel} \u00b7 ${Math.round(primaryDistM)}m`, en || "");
        } else {
          setLabeledRow(navCurrentEl, "Current", rtRoadLoadState === "loading" ? "Loading road names..." : "Taipei City", "");
        }
      }

      // 2. Passive nearby address/place when at low altitude
      if (rtPlacesLoadState === "ready" && ex.rt_nav_pick_place_xz) {
        const nearPid = altM < 90.0 ? ex.rt_nav_pick_place_xz(eyeX, eyeZ, 0.35) : -1;
        rtRenderPlaceEl(nearPid, false);
        if (navSearchWrapEl) navSearchWrapEl.style.display = "";
      } else {
        rtRenderPlaceEl(-1, false);
        if (navSearchWrapEl) navSearchWrapEl.style.display = "none";
      }

      // 3. Separated Hover Location & Hover Name (if available)
      if (rtHoveredPlaceId >= 0 && rtPlacesLoadState === "ready") {
        const [pAddr, pStore] = rtReadPlace(rtHoveredPlaceId);
        setLabeledRow(navHoverLocEl, "Hover Loc", pAddr || "", "");
        setLabeledRow(navHoverNameEl, "Hover Name", pStore || "", "");
      } else if (rtHoveredRoadNid >= 0) {
        const [hz, he] = rtReadNavName(rtHoveredRoadNid);
        setLabeledRow(navHoverLocEl, "Hover Loc", hz || he || "", (he && he !== hz) ? he : "");
        setLabeledRow(navHoverNameEl, "Hover Name", "", "");
      } else {
        setLabeledRow(navHoverLocEl, "Hover Loc", "", "");
        setLabeledRow(navHoverNameEl, "Hover Name", "", "");
      }
    } else {
      rtRenderPlaceEl(-1, false);
      if (navSearchWrapEl) navSearchWrapEl.style.display = "none";
      if (navPosEl) navPosEl.textContent = `Pos (${eyeX.toFixed(2)}, ${eyeY.toFixed(2)}, ${eyeZ.toFixed(2)})`;
      if (navCurrentEl) {
        const opt = sceneSel && sceneSel.selectedOptions && sceneSel.selectedOptions[0];
        navCurrentEl.textContent = opt ? opt.textContent : state.sceneId;
      }
      if (navHoverLocEl) { navHoverLocEl.style.display = "none"; navHoverLocEl.textContent = ""; }
      if (navHoverNameEl) { navHoverNameEl.style.display = "none"; navHoverNameEl.textContent = ""; }
    }
  }
