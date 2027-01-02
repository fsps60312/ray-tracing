  const apps = document.querySelectorAll(".rt-app:not([data-rt-init])");
  const root = apps[apps.length - 1];
  if (!root) return;
  root.setAttribute("data-rt-init", "1");

  const stage = root.querySelector('[data-role="stage"]');
  const canvas = root.querySelector(".rt-canvas");
  const backendEl = root.querySelector('[data-role="backend"]');
  const statsEl = root.querySelector('[data-role="stats"]');
  const errorEl = root.querySelector('[data-role="error"]');
  const sceneSel = root.querySelector('[data-role="scene"]');
  const officialViewSel = root.querySelector('[data-role="official-view"]');
  const officialViewPrevBtn = root.querySelector('[data-role="official-view-prev"]');
  const officialViewNextBtn = root.querySelector('[data-role="official-view-next"]');
  const officialMotionSel = root.querySelector('[data-role="official-motion"]');
  const officialMotionPlayBtn = root.querySelector('[data-role="official-motion-play"]');
  const dragSel = root.querySelector('[data-role="drag-mode"]');
  const scrollSel = root.querySelector('[data-role="scroll-mode"]');
  const btnRealTaipei = root.querySelector('[data-role="load-real-taipei"]');
  const groundResSel = root.querySelector('[data-role="ground-res"]');
  const btnTour = root.querySelector('[data-role="toggle-tour"]');
  const adaptiveWrap = root.querySelector('[data-role="adaptive-60-wrap"]');
  const adaptiveChk = root.querySelector('[data-role="adaptive-60"]');
  const reprojectWrap = root.querySelector('[data-role="reproject-wrap"]');
  const reprojectChk = root.querySelector('[data-role="temporal-reproject"]');
  const btnLoad = root.querySelector('[data-role="load-files"]');
  const fileInput = root.querySelector('[data-role="file-input"]');
  const btnResetCam = root.querySelector('[data-role="reset-cam"]');
  const btnGotoCam = root.querySelector('[data-role="goto-cam"]');
  const btnExportCam = root.querySelector('[data-role="export-cam"]');
  const btnResetAccum = root.querySelector('[data-role="reset-accum"]');
  const speedHud = root.querySelector('[data-role="speed-hud"]');
  const speedDownBtn = root.querySelector('[data-role="speed-down"]');
  const speedUpBtn = root.querySelector('[data-role="speed-up"]');
  const speedPresetBtn = root.querySelector('[data-role="speed-preset"]');
  const overlayBtn = root.querySelector('[data-role="overlay-btn"]');
  const driveBtn = root.querySelector('[data-role="drive-btn"]');
  const cmdBtn = root.querySelector('[data-role="cmd-btn"]');
  const cmdBarEl = root.querySelector('[data-role="cmd-bar"]');
  const cmdInputEl = root.querySelector('[data-role="cmd-input"]');
  const cmdRunBtn = root.querySelector('[data-role="cmd-run"]');
  const cmdPasteBtn = root.querySelector('[data-role="cmd-paste"]');
  const cmdCloseBtn = root.querySelector('[data-role="cmd-close"]');
  const cmdChipsEl = root.querySelector('[data-role="cmd-chips"]');
  const cmdHintEl = root.querySelector('[data-role="cmd-hint"]');
  const toggleDriveBtn = root.querySelector('[data-role="toggle-drive"]');
  const driveHudEl = root.querySelector('[data-role="drive-hud"]');
  const driveTouchEl = root.querySelector('[data-role="drive-touch"]');
  const drvSpdEl = root.querySelector('[data-role="drv-spd"]');
  const drvGearEl = root.querySelector('[data-role="drv-gear"]');
  const drvRpmEl = root.querySelector('[data-role="drv-rpm"]');
  const drvGEl = root.querySelector('[data-role="drv-g"]');
  const drvCamBtn = root.querySelector('[data-role="drv-cam"]');
  const drvFlipBtn = root.querySelector('[data-role="drv-flip"]');
  const drvResetBtn = root.querySelector('[data-role="drv-reset"]');
  const drvGasEl = root.querySelector('[data-role="drv-gas"]');
  const drvBrkEl = root.querySelector('[data-role="drv-brk"]');
  const drvWheelEls = [0, 1, 2, 3].map((i) => root.querySelector(`[data-role="drv-w${i}"]`));
  const overlayChk = root.querySelector('[data-role="overlay-toggle"]');
  const fullscreenBtn = root.querySelector('[data-role="fullscreen-btn"]');
  const navOverlayEl = root.querySelector('[data-role="nav-overlay"]');
  const compassNeedleEl = root.querySelector('[data-role="compass-needle"]');
  const navHeadingEl = root.querySelector('[data-role="nav-heading"]');
  const navPosEl = root.querySelector('[data-role="nav-pos"]');
  const navCurrentEl = root.querySelector('[data-role="nav-current"]');
  const navHoverLocEl = root.querySelector('[data-role="nav-hover-loc"]');
  const navHoverNameEl = root.querySelector('[data-role="nav-hover-name"]');
  const navPlaceEl = root.querySelector('[data-role="nav-place"]');
  const navSearchWrapEl = root.querySelector('[data-role="nav-search-wrap"]');
  const navSearchInputEl = root.querySelector('[data-role="nav-search-input"]');
  const navSearchListEl = root.querySelector('[data-role="nav-search-list"]');
  const toastEl = root.querySelector('[data-role="toast"]');

  let customSceneObj = null;
  let realTaipeiSceneObj = null;
  let realTaipeiLoading = false;
  let realTaipeiAutoTried = false;
  const canFetchAssets = root.getAttribute("data-rt-mode") === "standalone" &&
    typeof window !== "undefined" &&
    (window.location.protocol === "http:" || window.location.protocol === "https:");

  const state = {
    sceneId: "showcase",
    target: [0, 0.85, 0], yaw: 0.35, pitch: 0.22, distance: 6.2, fov: 45.0,
    moveSpeed: 3.5,
    scriptSpeed: 1.0,
    bounces: 6, exposure: 1.0, roughness: 0.08, sky: 1.0,
    sunDir: DEFAULT_SUN_DIR.slice(), haze: 0.0, sunDirect: 0.0, frame: 0,
    spheres: new Float32Array(12), sphereCount: 0,
    tris: new Float32Array(28), triGeom: null, triShade: null, triCount: 0,
    bvh: new Float32Array(8), bvhCount: 0,
    mats: new Float32Array(16), matCount: 0,
    instances: new Float32Array(8), instCount: 0, tlasRoot: -1,
    atlas: { w: 1, h: 1, data: new Uint8Array([255,255,255,255]) },
    wasmHandle: 0,
    hasBlueprint: false,
    heroCount: 0,
    groundMatIndex: -1,
    detailMatIndex: -1,
    detailLodTier: 3,
    detailResCurrent: 0,
    lodRebuildCount: 0,
    detailRings: createEmptyDetailRings(),
    decalRings: createEmptyDecalRings(),
    decalsEnabled: false,
    hoverBldEnabled: false,
    hoverBldObjId: 0,
    hoverBldBox: [0, 0, 0, 0],
    hoverBldRot: [1, 0, 0.010, 0],
    hoverBldY: [0, 0, 0, 0],
    signAtlasY0: -1,
    signMatBase: -1,
    signCantileverRoot: -1,
    signPoleRoot: -1,
    signAtlasDirtyTiles: [],
    instBufDirty: false,
    triBudget: 1050000,
    geoDirty: true,
    lastMoveAt: 0,
    fastNav: true,
    adaptive60: true,
    temporalReproject: true,
    overlayEnabled: false,
    sceneResetSeq: 1,
    cameraScript: null,
    pendingReplayScript: null,
    scriptPlaying: false,
    scriptTime: 0,
    driveMode: false,
    driveCamMode: 0,
    driveWorldScale: 0.01,
    driveInFlight: false,
    driveTouchInput: { left: false, right: false, gas: false, brake: false, hb: false },
    driveTelemetry: null,
    driveTriCount: 0,
    driveBvhCount: 0
  };
  const DRV_CAM_NAMES = ["Chase", "Hood", "FPV", "Orbit"];
  let rtActiveBackend = null;

  function syncDriveDebugStats() {
    if (typeof window === "undefined") return;
    if (!state.driveMode) {
      window.__rtDriveStats = { active: false };
      return;
    }
    const t = state.driveTelemetry;
    const pos = t ? [Number(t[21].toFixed(3)), Number(t[22].toFixed(3)), Number(t[23].toFixed(3))] : [0, 0, 0];
    const r0 = state.detailRings && state.detailRings[0];
    const r0CoversCar = !!(r0 && r0.uvRect && r0.uvRect[2] > 0 && r0.worldRect &&
      pos[0] >= r0.worldRect[0] && pos[0] <= r0.worldRect[2] &&
      pos[2] >= r0.worldRect[1] && pos[2] <= r0.worldRect[3]);
    const lodReady = !isWasmLodBusy() && !isWasmGroundBusy() && (!state.hasBlueprint || !!state._drvLodCenter);
    window.__rtDriveStats = {
      active: true,
      speedKmh: t ? Number(t[0].toFixed(2)) : 0,
      gear: t ? Math.round(t[3]) : 1,
      rpm: t ? Math.round(t[2]) : 800,
      grounded: t ? Math.round(t[12]) : 0,
      triCount: state.driveTriCount || 0,
      bvhCount: state.driveBvhCount || 0,
      pos,
      lodReady,
      lodRebuilds: state.lodRebuildCount || 0,
      detailLodTier: state.detailLodTier,
      detailResCurrent: state.detailResCurrent,
      r0CoversCar,
      bounces: state.bounces,
      temporalReproject: !!state.temporalReproject
    };
  }

  function applyDriveResult(res) {
    if (!res || !res.telemetry) return;
    const t = res.telemetry;
    state.driveTelemetry = t;
    state.driveTriCount = res.triCount || 0;
    state.driveBvhCount = res.bvhCount || 0;
    if (rtActiveBackend && rtActiveBackend.updateDynamicMesh) {
      rtActiveBackend.updateDynamicMesh(res.geom, res.shade, res.bvh, res.mats, res.triCount, res.bvhCount, res.matCount);
    }
    // Apply camera directly from telemetry (eye=25..27, target=28..30, fov=31)
    const tx = t[28], ty = t[29], tz = t[30];
    const ex = t[25], ey = t[26], ez = t[27];
    const dx = ex - tx, dy = ey - ty, dz = ez - tz;
    const dist = Math.max(0.05, Math.hypot(dx, dy, dz));
    const yaw = Math.atan2(dx, dz);
    const pitch = Math.asin(Math.max(-0.98, Math.min(0.98, dy / dist)));
    const fov = t[31] || 56.0;
    const camMoved =
      Math.hypot(tx - state.target[0], ty - state.target[1], tz - state.target[2]) > 1e-4 ||
      Math.abs(dist - state.distance) > 1e-4 ||
      Math.abs(yaw - state.yaw) > 1e-4 ||
      Math.abs(pitch - state.pitch) > 1e-4 ||
      Math.abs(fov - state.fov) > 1e-3 ||
      Math.abs(t[0]) > 0.2;
    state.target[0] = tx; state.target[1] = ty; state.target[2] = tz;
    state.distance = dist;
    state.yaw = yaw;
    state.pitch = pitch;
    state.fov = fov;
    if (camMoved) state.lastMoveAt = performance.now();

    if (drvSpdEl) drvSpdEl.textContent = String(Math.round(Math.abs(t[0])));
    if (drvGearEl) {
      const g = Math.round(t[3]);
      drvGearEl.textContent = g === -1 ? "R" : (g === 0 ? "N" : String(g));
    }
    if (drvRpmEl) {
      const pct = Math.max(0, Math.min(100, ((t[2] - 800) / 6400) * 100));
      drvRpmEl.style.width = `${pct.toFixed(1)}%`;
    }
    if (drvGEl) {
      const fmtG = (v) => {
        const n = Math.abs(v) < 0.05 ? 0 : v;
        return (n < 0 ? "-" : "+") + Math.abs(n).toFixed(1);
      };
      drvGEl.textContent = `G ${fmtG(t[8])}/${fmtG(t[9])}`;
    }
    if (drvGasEl) drvGasEl.style.height = `${Math.round(Math.max(0, Math.min(1, t[5])) * 100)}%`;
    if (drvBrkEl) drvBrkEl.style.height = `${Math.round(Math.max(0, Math.min(1, t[6])) * 100)}%`;
    for (let i = 0; i < 4; i++) {
      const el = drvWheelEls[i];
      if (!el) continue;
      const comp = Math.max(0.06, Math.min(1, t[13 + i]));
      const slip = Math.max(0, Math.min(1, t[17 + i]));
      el.style.height = `${Math.round(comp * 100)}%`;
      el.style.background = `rgb(${Math.round(52 + 196 * slip)},${Math.round(211 - 125 * slip)},${Math.round(153 - 90 * slip)})`;
    }
    if (drvCamBtn) drvCamBtn.textContent = DRV_CAM_NAMES[state.driveCamMode] || "Chase";
    syncDriveDebugStats();
  }

  function getDriveSpawn() {
    if (state.sceneId === "__real_taipei" || state.groundMatIndex >= 0) {
      return { worldScale: 0.01, x: 44.20, z: 11.20, yaw: -1.5707963 };
    }
    return { worldScale: 1.0, x: 0.0, z: 2.5, yaw: 0.0 };
  }

  function syncDriveUi() {
    if (driveHudEl) driveHudEl.style.display = state.driveMode ? "flex" : "none";
    const isTouch = (typeof window !== "undefined") && ("ontouchstart" in window || navigator.maxTouchPoints > 0);
    if (driveTouchEl) driveTouchEl.style.display = (state.driveMode && isTouch) ? "flex" : "none";
    if (driveBtn) driveBtn.setAttribute("aria-pressed", state.driveMode ? "true" : "false");
    if (toggleDriveBtn) toggleDriveBtn.textContent = state.driveMode ? "Exit Drive (V)" : "Drive Car (V)";
  }

  async function enterDriveMode() {
    if (!state.wasmHandle) {
      showToast("Wait for Wasm scene load");
      return false;
    }
    stopTourIfPlaying();
    const sp = getDriveSpawn();
    if (!state.driveMode) {
      state._savedDriveRenderOpts = {
        bounces: state.bounces,
        temporalReproject: state.temporalReproject
      };
      state.bounces = 1;
      state.temporalReproject = false;
      syncSliders();
    }
    state.driveWorldScale = sp.worldScale;
    state.driveMode = true;
    state.driveCamMode = 0;
    state._drvLodCenter = null;
    state._drvLodCheckAt = 0;
    state._drvGndNoopXZ = null;
    state._drvStillSince = 0;
    syncDriveUi();
    state.driveInFlight = true;
    try {
      const res = await wasmDriveInit(state, sp.worldScale, sp.x, sp.z, sp.yaw);
      if (state.driveMode && res) applyDriveResult(res);
    } catch (err) {
      console.error("driveInit failed:", err);
      state.driveMode = false;
      syncDriveUi();
    } finally {
      state.driveInFlight = false;
    }
    state.frame = 0;
    state.sceneResetSeq++;
    return state.driveMode;
  }

  function exitDriveMode() {
    state.driveMode = false;
    state.driveTriCount = 0;
    state.driveBvhCount = 0;
    if (state._savedDriveRenderOpts) {
      state.bounces = state._savedDriveRenderOpts.bounces;
      state.temporalReproject = state._savedDriveRenderOpts.temporalReproject;
      state._savedDriveRenderOpts = null;
      syncSliders();
    }
    if (rtActiveBackend && rtActiveBackend.clearDynamicMesh) rtActiveBackend.clearDynamicMesh();
    if (typeof window !== "undefined") window.__rtDriveStats = { active: false };
    syncDriveUi();
    state.frame = 0;
    state.sceneResetSeq++;
  }

  function toggleDriveMode() {
    if (state.driveMode) { exitDriveMode(); return false; }
    enterDriveMode();
    return true;
  }

  function flipDriveCar() {
    if (!state.driveMode || !state.wasmHandle) return;
    wasmDriveFlip(state, state.driveCamMode, 0, 0.24).then((res) => {
      if (state.driveMode && res) {
        applyDriveResult(res);
        showToast("Car flipped upright");
      }
    }).catch(() => {});
  }

  function resetDriveCar() {
    if (!state.driveMode || !state.wasmHandle) return;
    const sp = getDriveSpawn();
    state._drvLodCenter = null;
    state._drvLodCheckAt = 0;
    state._drvGndNoopXZ = null;
    state._drvStillSince = 0;
    wasmDriveReset(state, sp.x, sp.z, sp.yaw).then((res) => {
      if (state.driveMode && res) applyDriveResult(res);
    }).catch(() => {});
  }

  function cycleDriveCam() {
    state.driveCamMode = (state.driveCamMode + 1) % DRV_CAM_NAMES.length;
    if (drvCamBtn) drvCamBtn.textContent = DRV_CAM_NAMES[state.driveCamMode];
  }

  function updateTourButton() {
    if (btnTour) btnTour.textContent = state.scriptPlaying ? "Pause Tour" : "Play Tour";
    if (typeof syncSpeedHud === "function") syncSpeedHud();
  }

  function stopTourIfPlaying() {
    if (state.scriptPlaying) {
      state.scriptPlaying = false;
      updateTourButton();
    }
  }

  function syncSliders() {
    const set = (role, val, fmt) => {
      const el = root.querySelector(`input[data-role="${role}"]`);
      const vl = root.querySelector(`[data-val="${role}"]`);
      if (el) el.value = String(val);
      if (vl) vl.textContent = fmt(val);
    };
    set("bounces", state.bounces, v => String(v));
    set("exposure", state.exposure, v => Number(v).toFixed(2));
    set("fov", state.fov, v => String(Math.round(v)));
    set("move-speed", state.moveSpeed, v => Number(v).toFixed(2));
    if (typeof syncSpeedHud === "function") syncSpeedHud();
    else if (speedPresetBtn) speedPresetBtn.textContent = `${state.moveSpeed.toFixed(2)}\u00d7`;
    set("roughness", state.roughness, v => Number(v).toFixed(2));
    set("sky", state.sky, v => Number(v).toFixed(2));
    if (reprojectChk) reprojectChk.checked = !!state.temporalReproject;
  }

  function packRoughness() {
    for (let i = 0; i < state.sphereCount; i++) {
      if (state.spheres[i*12 + 7] === MAT_METAL) state.spheres[i*12 + 8] = state.roughness;
    }
    for (let i = 0; i < state.matCount; i++) {
      // Preserve mirror-polished metals (e.g., convex safety mirror chrome <= 0.02)
      if (state.mats[i*16 + 3] === MAT_METAL && state.mats[i*16 + 4] > 0.02) {
        state.mats[i*16 + 4] = state.roughness;
      }
    }
    if (state.wasmHandle > 0) wasmSetRoughness(state.wasmHandle, state.roughness);
    state.geoDirty = true;
  }

  function loadScene(id) {
    if (state.driveMode && id !== state.sceneId) exitDriveMode();
    const sc = (id === "__custom" && customSceneObj) ? customSceneObj
      : (id === "__real_taipei" && realTaipeiSceneObj) ? realTaipeiSceneObj
      : SCENES[id]();
    state.sceneId = id;
    state.target = sc.cam.target.slice();
    state.yaw = sc.cam.yaw; state.pitch = sc.cam.pitch;
    state.distance = sc.cam.distance; state.fov = sc.cam.fov;
    state.sky = sc.sky; state.roughness = sc.roughness;
    state.sunDir = sc.sun ? sc.sun.slice() : DEFAULT_SUN_DIR.slice();
    state.haze = sc.haze || 0.0;
    state.sunDirect = sc.sunDirect || 0.0;
    state.frame = 0;
    state.sceneResetSeq++;
    if (typeof rtClearHoveredRoad === "function") rtClearHoveredRoad();
    if (btnRealTaipei) {
      btnRealTaipei.style.display = (canFetchAssets && (id === "taipei_city" || id === "__real_taipei")) ? "" : "none";
      btnRealTaipei.textContent = (id === "__real_taipei") ? "Real OSM Loaded" : "Load Real OSM";
    }
    if (groundResSel) {
      groundResSel.style.display = (sc.rtbBuf || sc.rtpBuf) ? "" : "none";
    }

    state.wasmHandle = sc.wasmHandle || 0;
    state.hasBlueprint = !!sc.hasBlueprint;
    state.heroCount = sc.heroCount || 0;
    state._heroFailedIds = new Set();
    state._heroFailedHandle = state.wasmHandle;
    state.groundMatIndex = (typeof sc.groundMatIndex === "number") ? sc.groundMatIndex : -1;
    state.detailRings = sc.detailRings ? sc.detailRings.map(r => ({
      w: r.w, h: r.h, data: r.data, uvRect: r.uvRect.slice(),
      worldRect: r.worldRect ? r.worldRect.slice() : [0, 0, 0, 0],
      resCurrent: r.resCurrent, centerXZ: r.centerXZ.slice(),
      baseVersion: r.baseVersion || 0,
      dirty: true
    })) : createEmptyDetailRings();
    state.decalRings = createEmptyDecalRings();
    state.decalsEnabled = false;
    state.hoverBldEnabled = false;
    state.hoverBldObjId = 0;
    state.hoverBldBox = [0, 0, 0, 0];
    state.hoverBldRot = [1, 0, 0.010, 0];
    state.hoverBldY = [0, 0, 0, 0];
    state.signAtlasY0 = (typeof sc.signAtlasY0 === "number") ? sc.signAtlasY0 : -1;
    state.signMatBase = (typeof sc.signMatBase === "number") ? sc.signMatBase : -1;
    state.signCantileverRoot = (typeof sc.signCantileverRoot === "number") ? sc.signCantileverRoot : -1;
    state.signPoleRoot = (typeof sc.signPoleRoot === "number") ? sc.signPoleRoot : -1;
    state.signAtlasDirtyTiles = [];
    state.instBufDirty = false;
    if (typeof rtResetStreetSignCache === "function") rtResetStreetSignCache();
    state.detailMatIndex = (typeof sc.detailMatIndex === "number") ? sc.detailMatIndex : -1;
    state.detailLodTier = (typeof sc.detailLodTier === "number") ? sc.detailLodTier : DETAIL_RING_COUNT;
    state.detailResCurrent = sc.detailResCurrent || 0;
    state.lodRebuildCount = 0;
    if (state.wasmHandle > 0 && state.groundMatIndex >= 0) {
      wasmStepGroundDetail(state, false, 1000, true);
    }

    if (id === "taipei_city" && canFetchAssets && !realTaipeiSceneObj && !realTaipeiLoading && !realTaipeiAutoTried) {
      realTaipeiAutoTried = true;
      setTimeout(() => { loadRealTaipeiCity(); }, 0);
    }

    if (sc.prepacked) {
      const pp = sc.prepacked;
      state.spheres = pp.spheres; state.sphereCount = pp.sphereCount;
      state.tris = pp.tris || new Float32Array(28);
      state.triGeom = pp.triGeom || null;
      state.triShade = pp.triShade || null;
      state.triCount = pp.triCount;
      state.bvh = pp.bvh; state.bvhCount = pp.bvhCount;
      state.mats = pp.mats; state.matCount = pp.matCount;
      state.instances = pp.instances || new Float32Array(8);
      state.instCount = pp.instCount || 0;
      state.tlasRoot = (typeof pp.tlasRoot === "number") ? pp.tlasRoot : -1;
      state.atlas = pp.atlas;
      if (state.signAtlasY0 >= 0 && typeof ensureRoadLabelsLoaded === "function") {
        ensureRoadLabelsLoaded().then(() => {
          if (typeof rtUpdateStreetSigns === "function") rtUpdateStreetSigns();
        }).catch(() => {});
      }
      state.geoDirty = true;
      syncSliders();
      return;
    }

    const trisCopy = sc.tris.map(t => ({ ...t }));
    const bvhNodes = buildBvh(trisCopy);
    const matsCopy = sc.materials.map(m => ({ ...m, texRect: m.texRect.slice(), emissiveRect: (m.emissiveRect || [0,0,1,1]).slice() }));
    const atlas = packAtlas(sc.textures, matsCopy);

    state.sphereCount = sc.spheres.length;
    state.spheres = new Float32Array(Math.max(1, state.sphereCount) * 12);
    for (let i = 0; i < state.sphereCount; i++) state.spheres.set(sc.spheres[i], i * 12);

    state.triGeom = null;
    state.triShade = null;
    state.triCount = trisCopy.length;
    state.tris = new Float32Array(Math.max(1, state.triCount) * 28);
    for (let i = 0; i < state.triCount; i++) {
      const t = trisCopy[i], o = i * 28;
      state.tris[o+0]=t.v0[0]; state.tris[o+1]=t.v0[1]; state.tris[o+2]=t.v0[2]; state.tris[o+3]=t.uv0[0];
      state.tris[o+4]=t.e1[0]; state.tris[o+5]=t.e1[1]; state.tris[o+6]=t.e1[2]; state.tris[o+7]=t.uv0[1];
      state.tris[o+8]=t.e2[0]; state.tris[o+9]=t.e2[1]; state.tris[o+10]=t.e2[2]; state.tris[o+11]=t.uv1[0];
      state.tris[o+12]=t.n0[0]; state.tris[o+13]=t.n0[1]; state.tris[o+14]=t.n0[2]; state.tris[o+15]=t.uv1[1];
      state.tris[o+16]=t.n1[0]; state.tris[o+17]=t.n1[1]; state.tris[o+18]=t.n1[2]; state.tris[o+19]=t.uv2[0];
      state.tris[o+20]=t.n2[0]; state.tris[o+21]=t.n2[1]; state.tris[o+22]=t.n2[2]; state.tris[o+23]=t.uv2[1];
      state.tris[o+24]=t.matIdx;
    }

    state.bvhCount = bvhNodes.length;
    state.bvh = new Float32Array(Math.max(1, state.bvhCount) * 8);
    for (let i = 0; i < state.bvhCount; i++) {
      const n = bvhNodes[i], o = i * 8;
      state.bvh[o+0]=n.bmin[0]; state.bvh[o+1]=n.bmin[1]; state.bvh[o+2]=n.bmin[2]; state.bvh[o+3]=n.left;
      state.bvh[o+4]=n.bmax[0]; state.bvh[o+5]=n.bmax[1]; state.bvh[o+6]=n.bmax[2]; state.bvh[o+7]=n.count;
    }

    state.matCount = matsCopy.length;
    state.mats = new Float32Array(Math.max(1, state.matCount) * 16);
    for (let i = 0; i < state.matCount; i++) {
      const m = matsCopy[i], o = i * 16;
      state.mats[o+0]=m.albedo[0]; state.mats[o+1]=m.albedo[1]; state.mats[o+2]=m.albedo[2]; state.mats[o+3]=m.type;
      state.mats[o+4]=m.rough; state.mats[o+5]=m.ior; state.mats[o+6]=m.emis; state.mats[o+7]=m.hasTex;
      state.mats[o+8]=m.texRect[0]; state.mats[o+9]=m.texRect[1]; state.mats[o+10]=m.texRect[2]; state.mats[o+11]=m.texRect[3];
      state.mats[o+12]=m.emissiveRect[0]; state.mats[o+13]=m.emissiveRect[1]; state.mats[o+14]=m.emissiveRect[2]; state.mats[o+15]=m.emissiveRect[3];
    }

    state.instances = new Float32Array(8);
    state.instCount = 0;
    state.tlasRoot = -1;
    state.atlas = atlas;
    state.geoDirty = true;
    stopTourIfPlaying();
    if (state.cameraScript && state.cameraScript.isBuiltin) {
      destroyCameraScript(state.cameraScript);
      state.cameraScript = null;
    }
    syncSliders();
  }

  function computeCamera(aspect) {
    const cp = Math.cos(state.pitch);
    const origin = [
      state.target[0] + Math.sin(state.yaw) * cp * state.distance,
      state.target[1] + Math.sin(state.pitch) * state.distance,
      state.target[2] + Math.cos(state.yaw) * cp * state.distance
    ];
    const forward = vNorm(vSub(state.target, origin));
    const right = vNorm(vCross(forward, [0, 1, 0]));
    const up = vNorm(vCross(right, forward));
    return {
      origin_fov: [origin[0], origin[1], origin[2], state.fov],
      forward_aspect: [forward[0], forward[1], forward[2], aspect],
      right: [right[0], right[1], right[2], 0],
      up: [up[0], up[1], up[2], 0]
    };
  }
