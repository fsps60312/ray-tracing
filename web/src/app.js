  const apps = document.querySelectorAll(".rt-app:not([data-rt-init])");
  const root = apps[apps.length - 1];
  if (!root) return;
  root.setAttribute("data-rt-init", "1");

  const stage = root.querySelector('[data-role="stage"]');
  const canvas = root.querySelector(".rt-canvas");
  const roadHlCanvas = root.querySelector('[data-role="road-hl"]');
  const backendEl = root.querySelector('[data-role="backend"]');
  const statsEl = root.querySelector('[data-role="stats"]');
  const errorEl = root.querySelector('[data-role="error"]');
  const sceneSel = root.querySelector('[data-role="scene"]');
  const dragSel = root.querySelector('[data-role="drag-mode"]');
  const scrollSel = root.querySelector('[data-role="scroll-mode"]');
  const btnRealTaipei = root.querySelector('[data-role="load-real-taipei"]');
  const groundResSel = root.querySelector('[data-role="ground-res"]');
  const btnTour = root.querySelector('[data-role="toggle-tour"]');
  const adaptiveWrap = root.querySelector('[data-role="adaptive-60-wrap"]');
  const adaptiveChk = root.querySelector('[data-role="adaptive-60"]');
  const btnLoad = root.querySelector('[data-role="load-files"]');
  const fileInput = root.querySelector('[data-role="file-input"]');
  const btnResetCam = root.querySelector('[data-role="reset-cam"]');
  const btnExportCam = root.querySelector('[data-role="export-cam"]');
  const btnResetAccum = root.querySelector('[data-role="reset-accum"]');
  const speedHud = root.querySelector('[data-role="speed-hud"]');
  const speedDownBtn = root.querySelector('[data-role="speed-down"]');
  const speedUpBtn = root.querySelector('[data-role="speed-up"]');
  const speedPresetBtn = root.querySelector('[data-role="speed-preset"]');
  const overlayBtn = root.querySelector('[data-role="overlay-btn"]');
  const overlayChk = root.querySelector('[data-role="overlay-toggle"]');
  const fullscreenBtn = root.querySelector('[data-role="fullscreen-btn"]');
  const navOverlayEl = root.querySelector('[data-role="nav-overlay"]');
  const roadLabelsEl = root.querySelector('[data-role="road-labels"]');
  const compassNeedleEl = root.querySelector('[data-role="compass-needle"]');
  const navHeadingEl = root.querySelector('[data-role="nav-heading"]');
  const navPosEl = root.querySelector('[data-role="nav-pos"]');
  const navRoadEl = root.querySelector('[data-role="nav-road"]');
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
    groundMatIndex: -1,
    detailMatIndex: -1,
    detailLodTier: 3,
    detailResCurrent: 0,
    detailRings: createEmptyDetailRings(),
    decalRings: createEmptyDecalRings(),
    decalsEnabled: false,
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
    overlayEnabled: false,
    sceneResetSeq: 1,
    cameraScript: null,
    pendingReplayScript: null,
    scriptPlaying: false,
    scriptTime: 0
  };

  function updateTourButton() {
    if (!btnTour) return;
    btnTour.textContent = state.scriptPlaying ? "Pause Tour" : "Play Tour";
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
    if (speedPresetBtn) speedPresetBtn.textContent = `${state.moveSpeed.toFixed(2)}\u00d7`;
    set("roughness", state.roughness, v => Number(v).toFixed(2));
    set("sky", state.sky, v => Number(v).toFixed(2));
  }

  function packRoughness() {
    for (let i = 0; i < state.sphereCount; i++) {
      if (state.spheres[i*12 + 7] === MAT_METAL) state.spheres[i*12 + 8] = state.roughness;
    }
    for (let i = 0; i < state.matCount; i++) {
      if (state.mats[i*16 + 3] === MAT_METAL) state.mats[i*16 + 4] = state.roughness;
    }
    if (state.wasmHandle > 0) wasmSetRoughness(state.wasmHandle, state.roughness);
    state.geoDirty = true;
  }

  function loadScene(id) {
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
