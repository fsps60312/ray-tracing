  // Navigation HUD overlay: thin DOM/Canvas2D presenter over the C++23 Wasm SSOT nav core.
  const RT_CARDINALS = ["N", "NE", "E", "SE", "S", "SW", "W", "NW"];
  const RT_LABEL_POOL_SIZE = 12;

  let rtRoadLoadState = "idle"; // idle | loading | ready | fallback
  let rtNavDemUploaded = false;
  let rtNavPosePtr = 0;
  let rtNavInitPending = false;
  let rtLabelPool = [];
  let rtHoveredRoadNid = -1;
  let rtLastOverlayKey = "";
  let rtLastOverlayAt = 0;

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

  function rtSyncPinHoverClasses() {
    for (let i = 0; i < rtLabelPool.length; i++) {
      const slot = rtLabelPool[i];
      slot.el.classList.toggle("rt-road-pin-hover", slot.nid >= 0 && slot.nid === rtHoveredRoadNid);
    }
  }

  function rtClearRoadHighlightCanvas() {
    if (!roadHlCanvas) return;
    const ctx = roadHlCanvas.getContext("2d");
    if (ctx) ctx.clearRect(0, 0, roadHlCanvas.width, roadHlCanvas.height);
  }

  function rtClearHoveredRoad() {
    rtHoveredRoadNid = -1;
    rtSyncPinHoverClasses();
    rtClearRoadHighlightCanvas();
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

  function rtDrawHoveredRoad() {
    if (!roadHlCanvas) return;
    const sw = Math.max(1, stage.clientWidth || canvas.width || 1280);
    const sh = Math.max(1, stage.clientHeight || canvas.height || 720);
    const dpr = Math.min((typeof window !== "undefined" && window.devicePixelRatio) ? window.devicePixelRatio : 1, 2);
    const pw = Math.max(1, Math.round(sw * dpr));
    const ph = Math.max(1, Math.round(sh * dpr));
    if (roadHlCanvas.width !== pw || roadHlCanvas.height !== ph) {
      roadHlCanvas.width = pw;
      roadHlCanvas.height = ph;
    }
    const ctx = roadHlCanvas.getContext("2d");
    if (!ctx) return;
    ctx.setTransform(1, 0, 0, 1, 0, 0);
    ctx.clearRect(0, 0, pw, ph);

    const ex = rtWasmExports;
    if (!ex || !state.overlayEnabled || !rtIsTaipeiScene() || rtHoveredRoadNid < 0) return;
    if (!rtEnsureNavWasmReady()) return;

    const rect = rtGetActiveCanvasRect();
    const nSegs = ex.rt_nav_project_highlight(
      rtHoveredRoadNid >>> 0,
      state.target[0], state.target[1], state.target[2],
      state.yaw, state.pitch, state.distance, state.fov,
      rect.left, rect.top, rect.width, rect.height
    );
    if (nSegs <= 0) return;
    const ptr = ex.rt_nav_hl_ptr();
    if (!ptr) return;
    const segs = new Float32Array(ex.memory.buffer, ptr, nSegs * 4);

    ctx.save();
    ctx.beginPath();
    ctx.rect(rect.left * dpr, rect.top * dpr, rect.width * dpr, rect.height * dpr);
    ctx.clip();
    ctx.beginPath();
    for (let i = 0; i < nSegs; i++) {
      const o = i * 4;
      ctx.moveTo(segs[o] * dpr, segs[o + 1] * dpr);
      ctx.lineTo(segs[o + 2] * dpr, segs[o + 3] * dpr);
    }
    ctx.lineCap = "round";
    ctx.lineJoin = "round";
    ctx.strokeStyle = "rgba(251, 191, 36, 0.26)";
    ctx.lineWidth = 10.0 * dpr;
    ctx.stroke();
    ctx.strokeStyle = "rgba(251, 191, 36, 0.68)";
    ctx.lineWidth = 5.0 * dpr;
    ctx.stroke();
    ctx.strokeStyle = "rgba(254, 249, 195, 0.96)";
    ctx.lineWidth = 2.2 * dpr;
    ctx.stroke();
    ctx.restore();
  }

  async function ensureRoadLabelsLoaded() {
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
        updateNavOverlay(true);
        return;
      }
      throw new Error("Invalid road_labels.json schema");
    } catch (err) {
      console.warn("[overlay] Using fallback road labels:", err.message || err);
      if (rtWasmExports) rtWasmExports.rt_nav_load_fallback();
      rtRoadLoadState = "fallback";
    }
  }

  function rtEnsureLabelPool() {
    if (!roadLabelsEl || rtLabelPool.length > 0) return;
    for (let i = 0; i < RT_LABEL_POOL_SIZE; i++) {
      const el = document.createElement("div");
      el.className = "rt-road-pin";
      const zh = document.createElement("span");
      const en = document.createElement("span");
      en.className = "rt-road-pin-en";
      el.appendChild(zh);
      el.appendChild(en);
      const slot = { el, zh, en, nid: -1 };
      el.addEventListener("pointerenter", () => {
        if (slot.nid >= 0 && state.overlayEnabled && rtIsTaipeiScene()) {
          rtHoveredRoadNid = slot.nid;
          rtSyncPinHoverClasses();
          rtDrawHoveredRoad();
        }
      });
      el.addEventListener("pointerleave", () => {
        if (rtHoveredRoadNid === slot.nid) {
          rtHoveredRoadNid = -1;
          rtSyncPinHoverClasses();
          rtClearRoadHighlightCanvas();
        }
      });
      roadLabelsEl.appendChild(el);
      rtLabelPool.push(slot);
    }
  }

  function rtUpdateProjectedRoadLabels(altM) {
    if (!roadLabelsEl) return;
    rtEnsureLabelPool();
    const ex = rtWasmExports;
    if (!ex || !rtIsTaipeiScene()) {
      for (let i = 0; i < rtLabelPool.length; i++) {
        rtLabelPool[i].nid = -1;
        rtLabelPool[i].el.style.display = "none";
      }
      rtClearRoadHighlightCanvas();
      return;
    }
    const rect = rtGetActiveCanvasRect();
    const count = ex.rt_nav_project_labels(
      state.target[0], state.target[1], state.target[2],
      state.yaw, state.pitch, state.distance, state.fov,
      altM,
      rect.left, rect.top, rect.width, rect.height,
      rtLabelPool.length
    );
    const ptr = count > 0 ? ex.rt_nav_labels_ptr() : 0;
    const buf = (count > 0 && ptr) ? new Float32Array(ex.memory.buffer, ptr, count * 5) : null;
    let hoveredStillVisible = false;

    for (let i = 0; i < rtLabelPool.length; i++) {
      const slot = rtLabelPool[i];
      if (buf && i < count) {
        const o = i * 5;
        const nid = buf[o] | 0;
        const sx = buf[o + 2];
        const sy = buf[o + 3];
        const angleDeg = buf[o + 4];
        const [pName, sName] = rtReadNavName(nid);
        slot.nid = nid;
        slot.el.dataset.nid = String(nid);
        slot.el.dataset.angle = angleDeg.toFixed(1);
        slot.zh.textContent = pName || sName || "";
        const showEn = !!sName && altM <= 180;
        slot.en.textContent = showEn ? sName : "";
        slot.en.style.display = showEn ? "" : "none";
        slot.el.style.transform = `translate(${sx.toFixed(1)}px, ${sy.toFixed(1)}px) translate(-50%, -50%) rotate(${angleDeg.toFixed(1)}deg)`;
        slot.el.style.display = "flex";
        const isHover = (nid === rtHoveredRoadNid);
        slot.el.classList.toggle("rt-road-pin-hover", isHover);
        if (isHover) hoveredStillVisible = true;
      } else {
        slot.nid = -1;
        slot.el.removeAttribute("data-nid");
        slot.el.removeAttribute("data-angle");
        slot.el.classList.remove("rt-road-pin-hover");
        slot.el.style.display = "none";
      }
    }
    if (rtHoveredRoadNid >= 0 && !hoveredStillVisible) rtHoveredRoadNid = -1;
    if (rtHoveredRoadNid >= 0) rtDrawHoveredRoad();
    else rtClearRoadHighlightCanvas();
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
    const minInterval = rtHoveredRoadNid >= 0 ? 16 : 65;
    const key = `${state.sceneId}|${state.target[0].toFixed(3)},${state.target[1].toFixed(3)},${state.target[2].toFixed(3)}|${state.yaw.toFixed(4)},${state.pitch.toFixed(4)},${state.distance.toFixed(3)},${state.fov.toFixed(1)}|${stage.clientWidth}x${stage.clientHeight}|${rtRoadLoadState}|${rtHoveredRoadNid}`;
    if (!force && (key === rtLastOverlayKey || now - rtLastOverlayAt < minInterval)) return;
    rtLastOverlayKey = key;
    rtLastOverlayAt = now;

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
      if (navRoadEl) {
        if (primaryNid >= 0) {
          const [zh, en] = rtReadNavName(primaryNid);
          const xName = crossNid >= 0 ? rtReadNavName(crossNid)[0] : "";
          const xLabel = xName ? ` \u00d7 ${xName}` : "";
          navRoadEl.textContent = `${zh}${xLabel} \u00b7 ${Math.round(primaryDistM)}m`;
          if (en) {
            const sub = document.createElement("span");
            sub.className = "rt-nav-road-en";
            sub.textContent = en;
            navRoadEl.appendChild(sub);
          }
        } else {
          navRoadEl.textContent = rtRoadLoadState === "loading" ? "Loading road names..." : "Taipei City";
        }
      }
      rtUpdateProjectedRoadLabels(altM);
    } else {
      if (navPosEl) navPosEl.textContent = `Pos (${eyeX.toFixed(2)}, ${eyeY.toFixed(2)}, ${eyeZ.toFixed(2)})`;
      if (navRoadEl) {
        const opt = sceneSel && sceneSel.selectedOptions && sceneSel.selectedOptions[0];
        navRoadEl.textContent = opt ? opt.textContent : state.sceneId;
      }
      rtUpdateProjectedRoadLabels(0);
    }
  }
