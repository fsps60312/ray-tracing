  // Experimental branch: road names & hover highlight painted directly onto the ray-traced Ground-Detail textures
  // using the C++23 Wasm SSOT nav core (zero shader changes, true occlusion & GI shading).
  const RT_CARDINALS = ["N", "NE", "E", "SE", "S", "SW", "W", "NW"];

  let rtRoadLoadState = "idle"; // idle | loading | ready | fallback
  let rtNavDemUploaded = false;
  let rtNavPosePtr = 0;
  let rtNavInitPending = false;
  let rtHoveredRoadNid = -1;
  let rtStampedYaw = 1e9;
  let rtLastOverlayKey = "";
  let rtLastOverlayAt = 0;
  let rtLastPickAt = 0;

  const rtRingTexCache = [0, 1, 2].map(() => ({
    baseCanvas: null,
    workCanvas: null,
    w: 0,
    h: 0,
    baseVersion: -1,
    lastEnabled: false,
    lastHovered: -1,
    lastYaw: 1e9
  }));

  if (typeof window !== "undefined") {
    window.__rtRoadTexStats = {
      lastStampMs: 0,
      lastHoverMs: 0,
      stampedLabelCounts: [0, 0, 0],
      hoveredNid: -1,
      lastPickMs: 0
    };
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

  function rtClearHoveredRoad() {
    if (rtHoveredRoadNid !== -1) {
      rtHoveredRoadNid = -1;
      if (typeof window !== "undefined" && window.__rtRoadTexStats) window.__rtRoadTexStats.hoveredNid = -1;
      rtSyncRoadTextureOverlay(true);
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

  function rtWrapAngleDiff(a, b) {
    let d = (a - b) % (Math.PI * 2);
    if (d > Math.PI) d -= Math.PI * 2;
    if (d < -Math.PI) d += Math.PI * 2;
    return Math.abs(d);
  }

  function rtSyncRoadTextureOverlay(force = false, isHoverChange = false) {
    if (!state.detailRings || !rtIsTaipeiScene()) return false;
    const ex = rtWasmExports;
    const enabled = !!state.overlayEnabled && !!ex && rtEnsureNavWasmReady();
    const t0 = performance.now();
    const yaw = state.yaw;
    const camRight = computeCamera(canvas.width / Math.max(1, canvas.height)).right;
    let anyChanged = false;

    for (let r = 0; r < DETAIL_RING_COUNT; r++) {
      const ring = state.detailRings[r];
      const cache = rtRingTexCache[r];
      if (!ring || !ring.uvRect || ring.uvRect[2] <= 0 || ring.w < 32 || ring.h < 32 ||
          !ring.worldRect || ring.worldRect[2] <= ring.worldRect[0]) {
        cache.lastEnabled = false;
        cache.baseVersion = -1;
        if (typeof window !== "undefined" && window.__rtRoadTexStats) window.__rtRoadTexStats.stampedLabelCounts[r] = 0;
        continue;
      }

      const yawMoved = rtWrapAngleDiff(yaw, cache.lastYaw) > 0.61; // ~35 deg
      const needStamp = force ||
        (ring.baseVersion !== cache.baseVersion) ||
        (enabled !== cache.lastEnabled) ||
        (enabled && (rtHoveredRoadNid !== cache.lastHovered || yawMoved));
      if (!needStamp) continue;

      if (!cache.baseCanvas || cache.w !== ring.w || cache.h !== ring.h) {
        cache.baseCanvas = rtMakeCanvas(ring.w, ring.h);
        cache.workCanvas = rtMakeCanvas(ring.w, ring.h);
        cache.w = ring.w;
        cache.h = ring.h;
        cache.baseVersion = -1;
      }

      if (ring.baseVersion !== cache.baseVersion) {
        const bctx = cache.baseCanvas.getContext("2d");
        const clamped = new Uint8ClampedArray(ring.data.buffer, ring.data.byteOffset, ring.w * ring.h * 4);
        bctx.putImageData(new ImageData(clamped, ring.w, ring.h), 0, 0);
        cache.baseVersion = ring.baseVersion;
      }

      if (!enabled) {
        ring.canvasSource = null;
        ring.dirty = true;
        cache.lastEnabled = false;
        cache.lastHovered = -1;
        cache.lastYaw = yaw;
        if (typeof window !== "undefined" && window.__rtRoadTexStats) window.__rtRoadTexStats.stampedLabelCounts[r] = 0;
        anyChanged = true;
        continue;
      }

      const wctx = cache.workCanvas.getContext("2d");
      wctx.setTransform(1, 0, 0, 1, 0, 0);
      wctx.clearRect(0, 0, ring.w, ring.h);
      wctx.drawImage(cache.baseCanvas, 0, 0);

      const [wx0, wz0, wx1, wz1] = ring.worldRect;

      // 1. Paint hovered road highlight directly onto the road asphalt texture
      if (rtHoveredRoadNid >= 0) {
        const hwPtr = rtNavPosePtr; // reuse 4 bytes of Wasm scratch
        const nSegs = ex.rt_nav_tile_highlight(rtHoveredRoadNid >>> 0, wx0, wz0, wx1, wz1, ring.w, hwPtr);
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
            // Outer warm amber road glow
            wctx.strokeStyle = "rgba(251, 191, 36, 0.58)";
            wctx.lineWidth = hwPx * 2.35;
            wctx.stroke();
            // Bright yellow-cream core strip
            wctx.strokeStyle = "rgba(254, 249, 195, 0.88)";
            wctx.lineWidth = hwPx * 0.90;
            wctx.stroke();
            wctx.restore();
          }
        }
      }

      // 2. Paint bilingual oriented road names directly onto the asphalt texture
      const maxLbl = (r === 0) ? 28 : (r === 1 ? 26 : 18);
      const nLbl = ex.rt_nav_tile_labels(wx0, wz0, wx1, wz1, ring.w, camRight[0], camRight[2], maxLbl);
      if (nLbl > 0) {
        const lptr = ex.rt_nav_tile_labels_ptr();
        const lbuf = lptr ? new Float32Array(ex.memory.buffer, lptr, nLbl * 6) : null;
        if (lbuf) {
          wctx.textAlign = "center";
          wctx.textBaseline = "middle";
          wctx.lineJoin = "round";
          wctx.miterLimit = 2;
          for (let i = 0; i < nLbl; i++) {
            const o = i * 6;
            const nid = lbuf[o] | 0;
            const px = lbuf[o + 2];
            const py = lbuf[o + 3];
            const ang = lbuf[o + 4];
            const fpx = lbuf[o + 5];
            const [pName, sName] = rtReadNavName(nid);
            const primary = pName || sName;
            if (!primary) continue;
            const isHov = (nid === rtHoveredRoadNid);
            wctx.save();
            wctx.translate(px, py);
            wctx.rotate(ang);
            wctx.font = `700 ${fpx.toFixed(1)}px "Noto Sans TC", "Microsoft JhengHei", ui-sans-serif, system-ui, sans-serif`;
            wctx.lineWidth = Math.max(isHov ? 3.5 : 2.5, fpx * (isHov ? 0.30 : 0.24));
            wctx.strokeStyle = isHov ? "rgba(15, 23, 42, 0.96)" : "rgba(15, 23, 42, 0.92)";
            wctx.fillStyle = isHov ? "#ffffff" : "#f8fafc";
            const showEn = (r === 0 && !!sName && fpx >= 18);
            const pyMain = showEn ? -fpx * 0.42 : 0;
            wctx.strokeText(primary, 0, pyMain);
            wctx.fillText(primary, 0, pyMain);
            if (showEn) {
              const epx = Math.max(10, fpx * 0.52);
              wctx.font = `600 ${epx.toFixed(1)}px ui-sans-serif, system-ui, sans-serif`;
              wctx.lineWidth = Math.max(isHov ? 2.4 : 1.8, epx * (isHov ? 0.30 : 0.24));
              wctx.strokeText(sName, 0, fpx * 0.48);
              wctx.fillStyle = isHov ? "#ffffff" : "#dbeafe";
              wctx.fillText(sName, 0, fpx * 0.48);
            }
            wctx.restore();
          }
        }
      }

      ring.canvasSource = cache.workCanvas;
      ring.dirty = true;
      cache.lastEnabled = true;
      cache.lastHovered = rtHoveredRoadNid;
      cache.lastYaw = yaw;
      if (typeof window !== "undefined" && window.__rtRoadTexStats) window.__rtRoadTexStats.stampedLabelCounts[r] = nLbl;
      anyChanged = true;
    }

    if (anyChanged) {
      rtStampedYaw = yaw;
      const dt = performance.now() - t0;
      if (typeof window !== "undefined" && window.__rtRoadTexStats) {
        window.__rtRoadTexStats.lastStampMs = Number(dt.toFixed(2));
        if (isHoverChange) window.__rtRoadTexStats.lastHoverMs = Number(dt.toFixed(2));
        window.__rtRoadTexStats.hoveredNid = rtHoveredRoadNid;
      }
      state.frame = 0;
    }
    return anyChanged;
  }

  function rtPickRoadAtClientPos(clientX, clientY) {
    if (!state.overlayEnabled || !rtIsTaipeiScene() || !rtWasmExports || !rtEnsureNavWasmReady()) return -1;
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
        rtSyncRoadTextureOverlay(true);
        updateNavOverlay(true);
        return;
      }
      throw new Error("Invalid road_labels.json schema");
    } catch (err) {
      console.warn("[overlay] Using fallback road labels:", err.message || err);
      if (rtWasmExports) rtWasmExports.rt_nav_load_fallback();
      rtRoadLoadState = "fallback";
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
    const key = `${state.sceneId}|${state.target[0].toFixed(3)},${state.target[1].toFixed(3)},${state.target[2].toFixed(3)}|${state.yaw.toFixed(4)},${state.pitch.toFixed(4)},${state.distance.toFixed(3)},${state.fov.toFixed(1)}|${rtRoadLoadState}|${rtHoveredRoadNid}`;
    if (!force && (key === rtLastOverlayKey || now - rtLastOverlayAt < 65)) return;
    rtLastOverlayKey = key;
    rtLastOverlayAt = now;

    // Keep floating 2D DOM pins and 2D highlight canvas hidden on this experimental branch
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
      if (rtWrapAngleDiff(state.yaw, rtStampedYaw) > 0.61) {
        rtSyncRoadTextureOverlay(false);
      }
      const lat = q[6], lon = q[7], altM = q[8];
      const primaryNid = Math.round(q[9]);
      const primaryDistM = q[10];
      const crossNid = Math.round(q[11]);
      if (navPosEl) {
        navPosEl.textContent = `${lat.toFixed(5)}\u00b0N, ${lon.toFixed(5)}\u00b0E \u00b7 Alt ${Math.round(altM)}m (${eyeX.toFixed(1)}, ${eyeY.toFixed(2)}, ${eyeZ.toFixed(1)})`;
      }
      if (navRoadEl) {
        if (rtHoveredRoadNid >= 0) {
          const [hz, he] = rtReadNavName(rtHoveredRoadNid);
          navRoadEl.style.color = "#fde047";
          navRoadEl.textContent = `Hover: ${hz || he}`;
          if (he && he !== hz) {
            const sub = document.createElement("span");
            sub.className = "rt-nav-road-en";
            sub.style.color = "#fef08a";
            sub.textContent = he;
            navRoadEl.appendChild(sub);
          }
        } else if (primaryNid >= 0) {
          navRoadEl.style.color = "";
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
          navRoadEl.style.color = "";
          navRoadEl.textContent = rtRoadLoadState === "loading" ? "Loading road names..." : "Taipei City";
        }
      }
    } else {
      if (navPosEl) navPosEl.textContent = `Pos (${eyeX.toFixed(2)}, ${eyeY.toFixed(2)}, ${eyeZ.toFixed(2)})`;
      if (navRoadEl) {
        navRoadEl.style.color = "";
        const opt = sceneSel && sceneSel.selectedOptions && sceneSel.selectedOptions[0];
        navRoadEl.textContent = opt ? opt.textContent : state.sceneId;
      }
    }
  }
