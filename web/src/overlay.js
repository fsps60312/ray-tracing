  // Navigation HUD overlay: compass/direction, world+GPS position, nearest road & 3D-projected road labels.
  const RT_TWD97_A = 6378137.0;
  const RT_TWD97_F = 1.0 / 298.257222101;
  const RT_TWD97_E2 = 2.0 * RT_TWD97_F - RT_TWD97_F * RT_TWD97_F;
  const RT_TWD97_EP2 = RT_TWD97_E2 / (1.0 - RT_TWD97_E2);
  const RT_TWD97_K0 = 0.9999;
  const RT_TWD97_LON0 = 121.0 * Math.PI / 180.0;
  const RT_TWD97_FE = 250000.0;
  const RT_ORIGIN_LAT = 25.0478;
  const RT_ORIGIN_LON = 121.5170;
  const RT_METERS_PER_UNIT = 100.0;
  const RT_CARDINALS = ["N", "NE", "E", "SE", "S", "SW", "W", "NW"];
  const RT_LABEL_CELL = 2.0; // 200 m spatial hash buckets
  const RT_LABEL_POOL_SIZE = 12;

  function rtMeridionalArc(phi) {
    const e2 = RT_TWD97_E2, e4 = e2 * e2, e6 = e4 * e2;
    return RT_TWD97_A * (
      (1 - e2 / 4 - 3 * e4 / 64 - 5 * e6 / 256) * phi
      - (3 * e2 / 8 + 3 * e4 / 32 + 45 * e6 / 1024) * Math.sin(2 * phi)
      + (15 * e4 / 256 + 45 * e6 / 1024) * Math.sin(4 * phi)
      - (35 * e6 / 3072) * Math.sin(6 * phi)
    );
  }

  function rtWgs84ToTwd97(lat, lon) {
    const phi = lat * Math.PI / 180.0;
    const lam = lon * Math.PI / 180.0;
    const sp = Math.sin(phi), cp = Math.cos(phi), tp = Math.tan(phi);
    const n = RT_TWD97_A / Math.sqrt(1 - RT_TWD97_E2 * sp * sp);
    const t = tp * tp, c = RT_TWD97_EP2 * cp * cp;
    const a = (lam - RT_TWD97_LON0) * cp;
    const m = rtMeridionalArc(phi);
    const e = RT_TWD97_FE + RT_TWD97_K0 * n * (
      a + (1 - t + c) * Math.pow(a, 3) / 6
      + (5 - 18 * t + t * t + 72 * c - 58 * RT_TWD97_EP2) * Math.pow(a, 5) / 120
    );
    const no = RT_TWD97_K0 * (
      m + n * tp * (
        a * a / 2
        + (5 - t + 9 * c + 4 * c * c) * Math.pow(a, 4) / 24
        + (61 - 58 * t + t * t + 600 * c - 330 * RT_TWD97_EP2) * Math.pow(a, 6) / 720
      )
    );
    return [e, no];
  }

  const [RT_ORIGIN_E, RT_ORIGIN_N] = rtWgs84ToTwd97(RT_ORIGIN_LAT, RT_ORIGIN_LON);

  function rtWorldXZToWgs84(x, z) {
    const easting = RT_ORIGIN_E + x * RT_METERS_PER_UNIT;
    const northing = RT_ORIGIN_N - z * RT_METERS_PER_UNIT;
    const dx = easting - RT_TWD97_FE;
    const m = northing / RT_TWD97_K0;
    const s1 = Math.sqrt(1 - RT_TWD97_E2);
    const e1 = (1 - s1) / (1 + s1);
    const e2 = RT_TWD97_E2, e4 = e2 * e2, e6 = e4 * e2;
    const mu = m / (RT_TWD97_A * (1 - e2 / 4 - 3 * e4 / 64 - 5 * e6 / 256));
    const phi1 = mu
      + (1.5 * e1 - 27 / 32 * Math.pow(e1, 3)) * Math.sin(2 * mu)
      + (21 / 16 * e1 * e1 - 55 / 32 * Math.pow(e1, 4)) * Math.sin(4 * mu)
      + (151 / 96 * Math.pow(e1, 3)) * Math.sin(6 * mu)
      + (1097 / 512 * Math.pow(e1, 4)) * Math.sin(8 * mu);
    const sp = Math.sin(phi1), cp = Math.cos(phi1), tp = Math.tan(phi1);
    const denom = 1 - e2 * sp * sp;
    const n1 = RT_TWD97_A / Math.sqrt(denom);
    const r1 = RT_TWD97_A * (1 - e2) / Math.pow(denom, 1.5);
    const t1 = tp * tp, c1 = RT_TWD97_EP2 * cp * cp;
    const d = dx / (n1 * RT_TWD97_K0);
    const lat = phi1 - (n1 * tp / r1) * (
      d * d / 2
      - (5 + 3 * t1 + 10 * c1 - 4 * c1 * c1 - 9 * RT_TWD97_EP2) * Math.pow(d, 4) / 24
      + (61 + 90 * t1 + 298 * c1 + 45 * t1 * t1 - 252 * RT_TWD97_EP2 - 3 * c1 * c1) * Math.pow(d, 6) / 720
    );
    const lon = RT_TWD97_LON0 + (
      d - (1 + 2 * t1 + c1) * Math.pow(d, 3) / 6
      + (5 - 2 * c1 + 28 * t1 - 3 * c1 * c1 + 8 * RT_TWD97_EP2 + 24 * t1 * t1) * Math.pow(d, 5) / 120
    ) / cp;
    return [lat * 180.0 / Math.PI, lon * 180.0 / Math.PI];
  }

  function rtSampleTaipeiDemY(x, z) {
    if (typeof TAIPEI_DEM_GRID !== "undefined" && TAIPEI_DEM_GRID && TAIPEI_DEM_GRID.heights_m) {
      const [bx0, bx1, bz0, bz1] = TAIPEI_DEM_GRID.bounds;
      const gnx = TAIPEI_DEM_GRID.nx, gnz = TAIPEI_DEM_GRID.nz;
      const fx = Math.max(0, Math.min(gnx - 1.001, (x - bx0) / (bx1 - bx0) * (gnx - 1)));
      const fz = Math.max(0, Math.min(gnz - 1.001, (z - bz0) / (bz1 - bz0) * (gnz - 1)));
      const i0 = fx | 0, j0 = fz | 0, tx = fx - i0, tz = fz - j0;
      const hs = TAIPEI_DEM_GRID.heights_m;
      const h00 = hs[j0 * gnx + i0], h10 = hs[j0 * gnx + i0 + 1];
      const h01 = hs[(j0 + 1) * gnx + i0], h11 = hs[(j0 + 1) * gnx + i0 + 1];
      return ((h00 * (1 - tx) + h10 * tx) * (1 - tz) + (h01 * (1 - tx) + h11 * tx) * tz) * 0.01;
    }
    return 0.05;
  }

  // Minimal offline/Blogspot fallback road anchors when assets/taipei/road_labels.json cannot be fetched.
  const RT_FALLBACK_ROADS = [
    ["忠孝西路", "Zhongxiao W Rd", 4, 25.0462, 121.5170],
    ["忠孝東路", "Zhongxiao E Rd", 4, 25.0415, 121.5450],
    ["信義路", "Xinyi Rd", 4, 25.0332, 121.5435],
    ["信義路五段", "Xinyi Rd Sec 5", 4, 25.0329, 121.5648],
    ["仁愛路", "Ren'ai Rd", 4, 25.0378, 121.5400],
    ["南京東路", "Nanjing E Rd", 4, 25.0520, 121.5435],
    ["民權東路", "Minquan E Rd", 4, 25.0622, 121.5435],
    ["復興南路", "Fuxing S Rd", 4, 25.0365, 121.5438],
    ["復興北路", "Fuxing N Rd", 4, 25.0565, 121.5438],
    ["敦化南路", "Dunhua S Rd", 4, 25.0330, 121.5492],
    ["敦化北路", "Dunhua N Rd", 4, 25.0565, 121.5492],
    ["中山北路", "Zhongshan N Rd", 4, 25.0560, 121.5228],
    ["基隆路", "Keelung Rd", 4, 25.0345, 121.5605],
    ["市民大道", "Civic Blvd", 5, 25.0472, 121.5350],
    ["建國高架", "Jianguo Expy", 5, 25.0430, 121.5370],
    ["新生高架", "Xinsheng Expy", 5, 25.0520, 121.5276],
    ["大直橋", "Dazhi Bridge", 5, 25.0762, 121.5442],
    ["台北橋", "Taipei Bridge", 5, 25.0634, 121.5056],
    ["忠孝橋", "Zhongxiao Bridge", 5, 25.0501, 121.5009],
  ];

  let rtRoadDb = null;
  let rtRoadLoadState = "idle"; // idle | loading | ready | fallback
  let rtLabelPool = [];
  let rtLastOverlayKey = "";
  let rtLastOverlayAt = 0;

  function rtBuildRoadSpatialIndex(names, flatAnchors) {
    const count = (flatAnchors.length / 4) | 0;
    const grid = new Map();
    const xs = new Float32Array(count);
    const zs = new Float32Array(count);
    const nids = new Int32Array(count);
    const hws = new Uint8Array(count);
    const majorIds = [];
    for (let i = 0; i < count; i++) {
      const o = i * 4;
      const nid = flatAnchors[o];
      const hw = flatAnchors[o + 1];
      const x = flatAnchors[o + 2] * 0.01;
      const z = flatAnchors[o + 3] * 0.01;
      nids[i] = nid;
      hws[i] = hw;
      xs[i] = x;
      zs[i] = z;
      const key = `${Math.floor(x / RT_LABEL_CELL)},${Math.floor(z / RT_LABEL_CELL)}`;
      let arr = grid.get(key);
      if (!arr) { arr = []; grid.set(key, arr); }
      arr.push(i);
      if (hw >= 3) majorIds.push(i);
    }
    return { names, count, xs, zs, nids, hws, grid, majorIds };
  }

  function rtInitFallbackRoadDb() {
    const names = [];
    const flat = [];
    for (let i = 0; i < RT_FALLBACK_ROADS.length; i++) {
      const [zh, en, hw, lat, lon] = RT_FALLBACK_ROADS[i];
      const [e, n] = rtWgs84ToTwd97(lat, lon);
      const x = (e - RT_ORIGIN_E) / RT_METERS_PER_UNIT;
      const z = -(n - RT_ORIGIN_N) / RT_METERS_PER_UNIT;
      names.push([zh, en]);
      flat.push(i, hw, Math.round(x * 100), Math.round(z * 100));
    }
    rtRoadDb = rtBuildRoadSpatialIndex(names, flat);
  }

  async function ensureRoadLabelsLoaded() {
    if (rtRoadLoadState === "ready" || rtRoadLoadState === "loading") return;
    if (!rtRoadDb) rtInitFallbackRoadDb();
    if (!canFetchAssets) {
      rtRoadLoadState = "fallback";
      return;
    }
    rtRoadLoadState = "loading";
    try {
      const url = new URL("taipei/road_labels.json", resolveRepoAssetsBase()).href;
      const resp = await fetch(url);
      if (!resp.ok) throw new Error(`HTTP ${resp.status}`);
      const data = await resp.json();
      if (data && Array.isArray(data.names) && Array.isArray(data.anchors)) {
        rtRoadDb = rtBuildRoadSpatialIndex(data.names, data.anchors);
        rtRoadLoadState = "ready";
        updateNavOverlay(true);
        return;
      }
      throw new Error("Invalid road_labels.json schema");
    } catch (err) {
      console.warn("[overlay] Using fallback road labels:", err.message || err);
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
      roadLabelsEl.appendChild(el);
      rtLabelPool.push({ el, zh, en });
    }
  }

  function rtIsTaipeiScene() {
    return state.sceneId === "taipei_city" || state.sceneId === "__real_taipei";
  }

  function rtFindNearestRoads(ex, ez) {
    if (!rtRoadDb || rtRoadDb.count === 0) return null;
    const cx = Math.floor(ex / RT_LABEL_CELL);
    const cz = Math.floor(ez / RT_LABEL_CELL);
    let bestId = -1, bestD2 = Infinity;
    let crossId = -1, crossD2 = Infinity;
    const { grid, xs, zs, nids, names } = rtRoadDb;
    const check = (idx) => {
      const dx = xs[idx] - ex, dz = zs[idx] - ez;
      const d2 = dx * dx + dz * dz;
      const nid = nids[idx];
      if (d2 < bestD2) {
        if (bestId >= 0 && nids[bestId] !== nid) {
          crossId = bestId; crossD2 = bestD2;
        }
        bestId = idx; bestD2 = d2;
      } else if (nid !== (bestId >= 0 ? nids[bestId] : -1) && d2 < crossD2) {
        crossId = idx; crossD2 = d2;
      }
    };
    for (let dz = -1; dz <= 1; dz++) {
      for (let dx = -1; dx <= 1; dx++) {
        const arr = grid.get(`${cx + dx},${cz + dz}`);
        if (!arr) continue;
        for (let k = 0; k < arr.length; k++) check(arr[k]);
      }
    }
    if (bestId < 0) return null;
    const bestDistM = Math.sqrt(bestD2) * RT_METERS_PER_UNIT;
    const primary = names[nids[bestId]] || [""];
    const crossDistM = crossId >= 0 ? Math.sqrt(crossD2) * RT_METERS_PER_UNIT : Infinity;
    const cross = (crossId >= 0 && crossDistM <= 130) ? (names[nids[crossId]] || null) : null;
    return { primary, bestDistM, cross, crossDistM };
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

  function rtUpdateProjectedRoadLabels(cam, eye, altM) {
    if (!roadLabelsEl) return;
    rtEnsureLabelPool();
    if (!rtIsTaipeiScene() || !rtRoadDb || rtRoadDb.count === 0) {
      for (let i = 0; i < rtLabelPool.length; i++) rtLabelPool[i].el.style.display = "none";
      return;
    }
    const rect = rtGetActiveCanvasRect();
    const minHw = altM > 300 ? 4 : (altM > 80 ? 3 : 0);
    const maxDist = altM > 300 ? 55.0 : (altM > 80 ? 24.0 : 8.5);
    const maxDist2 = maxDist * maxDist;
    const tanHalfFov = Math.tan(cam.origin_fov[3] * Math.PI / 360.0);
    const aspect = cam.forward_aspect[3];
    const fwd = cam.forward_aspect, rgt = cam.right, up = cam.up;

    const { grid, xs, zs, nids, hws, names, majorIds } = rtRoadDb;
    const bestByName = new Map();

    const consider = (idx) => {
      const hw = hws[idx];
      if (hw < minHw) return;
      const wx = xs[idx], wz = zs[idx];
      const dx = wx - eye[0], dz = wz - eye[2];
      const d2 = dx * dx + dz * dz;
      if (d2 > maxDist2 || d2 < 0.04) return;
      const wy = rtSampleTaipeiDemY(wx, wz) + (hw >= 5 ? 0.16 : 0.06);
      const dy = wy - eye[1];
      const zc = dx * fwd[0] + dy * fwd[1] + dz * fwd[2];
      if (zc < 0.35) return;
      const xc = dx * rgt[0] + dy * rgt[1] + dz * rgt[2];
      const yc = dx * up[0] + dy * up[1] + dz * up[2];
      const nx = xc / (zc * tanHalfFov * aspect);
      const ny = yc / (zc * tanHalfFov);
      if (nx < -0.90 || nx > 0.90 || ny < -0.82 || ny > 0.80) return;
      const sx = rect.left + (nx * 0.5 + 0.5) * rect.width;
      const sy = rect.top + (0.5 - ny * 0.5) * rect.height;
      const nid = nids[idx];
      const score = hw * 8.0 - Math.sqrt(d2) * (altM > 150 ? 0.25 : 0.85);
      const prev = bestByName.get(nid);
      if (!prev || score > prev.score) {
        bestByName.set(nid, { nid, hw, sx, sy, score });
      }
    };

    if (altM > 120) {
      const step = majorIds.length > 4500 ? Math.ceil(majorIds.length / 4500) : 1;
      for (let i = 0; i < majorIds.length; i += step) consider(majorIds[i]);
    } else {
      const rCells = Math.ceil(maxDist / RT_LABEL_CELL);
      const cx = Math.floor(eye[0] / RT_LABEL_CELL);
      const cz = Math.floor(eye[2] / RT_LABEL_CELL);
      for (let dz = -rCells; dz <= rCells; dz++) {
        for (let dx = -rCells; dx <= rCells; dx++) {
          const arr = grid.get(`${cx + dx},${cz + dz}`);
          if (!arr) continue;
          for (let k = 0; k < arr.length; k++) consider(arr[k]);
        }
      }
    }

    const candidates = Array.from(bestByName.values()).sort((a, b) => b.score - a.score);
    const placed = [];
    for (let i = 0; i < candidates.length && placed.length < rtLabelPool.length; i++) {
      const c = candidates[i];
      let overlaps = false;
      for (let j = 0; j < placed.length; j++) {
        if (Math.abs(c.sx - placed[j].sx) < 118 && Math.abs(c.sy - placed[j].sy) < 28) {
          overlaps = true;
          break;
        }
      }
      if (!overlaps) placed.push(c);
    }

    for (let i = 0; i < rtLabelPool.length; i++) {
      const slot = rtLabelPool[i];
      if (i < placed.length) {
        const c = placed[i];
        const nm = names[c.nid] || [""];
        slot.zh.textContent = nm[0] || nm[1] || "";
        const showEn = nm.length > 1 && nm[1] && altM <= 180;
        slot.en.textContent = showEn ? nm[1] : "";
        slot.en.style.display = showEn ? "" : "none";
        slot.el.style.transform = `translate(-50%, -100%) translate(${c.sx.toFixed(1)}px, ${c.sy.toFixed(1)}px)`;
        slot.el.style.display = "flex";
      } else {
        slot.el.style.display = "none";
      }
    }
  }

  function updateNavOverlay(force = false) {
    if (!state.overlayEnabled || !navOverlayEl) return;
    const now = performance.now();
    const cam = computeCamera((canvas.width || 1280) / Math.max(1, canvas.height || 720));
    const eye = cam.origin_fov;
    const fwd = cam.forward_aspect;
    const key = `${state.sceneId}|${eye[0].toFixed(3)},${eye[1].toFixed(3)},${eye[2].toFixed(3)}|${fwd[0].toFixed(3)},${fwd[1].toFixed(3)},${fwd[2].toFixed(3)}|${stage.clientWidth}x${stage.clientHeight}|${rtRoadLoadState}`;
    if (!force && (key === rtLastOverlayKey || now - rtLastOverlayAt < 65)) return;
    rtLastOverlayKey = key;
    rtLastOverlayAt = now;

    const headingDeg = ((Math.atan2(fwd[0], -fwd[2]) * 180.0 / Math.PI) + 360.0) % 360.0;
    const cardinal = RT_CARDINALS[Math.round(headingDeg / 45.0) % 8];
    const pitchDeg = Math.asin(Math.max(-1.0, Math.min(1.0, fwd[1]))) * 180.0 / Math.PI;
    const hStr = String(Math.round(headingDeg) % 360).padStart(3, "0");
    const pSign = pitchDeg >= 0 ? "+" : "";

    if (compassNeedleEl) compassNeedleEl.setAttribute("transform", `rotate(${headingDeg.toFixed(1)} 18 18)`);
    if (navHeadingEl) navHeadingEl.textContent = `${cardinal} ${hStr}\u00b0 \u00b7 Pitch ${pSign}${Math.round(pitchDeg)}\u00b0`;

    if (rtIsTaipeiScene()) {
      ensureRoadLabelsLoaded();
      const [lat, lon] = rtWorldXZToWgs84(eye[0], eye[2]);
      const groundY = rtSampleTaipeiDemY(eye[0], eye[2]);
      const altM = Math.max(0.0, (eye[1] - groundY) * RT_METERS_PER_UNIT);
      if (navPosEl) {
        navPosEl.textContent = `${lat.toFixed(5)}\u00b0N, ${lon.toFixed(5)}\u00b0E \u00b7 Alt ${Math.round(altM)}m (${eye[0].toFixed(1)}, ${eye[1].toFixed(2)}, ${eye[2].toFixed(1)})`;
      }
      const near = rtFindNearestRoads(eye[0], eye[2]);
      if (navRoadEl) {
        if (near) {
          const zh = near.primary[0] || "";
          const en = near.primary.length > 1 ? near.primary[1] : "";
          const xLabel = near.cross ? ` \u00d7 ${near.cross[0]}` : "";
          const line1 = `${zh}${xLabel} \u00b7 ${Math.round(near.bestDistM)}m`;
          navRoadEl.textContent = line1;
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
      rtUpdateProjectedRoadLabels(cam, eye, altM);
    } else {
      if (navPosEl) {
        navPosEl.textContent = `Pos (${eye[0].toFixed(2)}, ${eye[1].toFixed(2)}, ${eye[2].toFixed(2)})`;
      }
      if (navRoadEl) {
        const opt = sceneSel && sceneSel.selectedOptions && sceneSel.selectedOptions[0];
        navRoadEl.textContent = opt ? opt.textContent : state.sceneId;
      }
      rtUpdateProjectedRoadLabels(cam, eye, 0);
    }
  }
