#!/usr/bin/env node
// Zero-dependency deterministic WebAssembly core verifier & micro-benchmark.
// Checks WASI import surface, CameraScript round-trip, RTP1 adaptive LOD,
// C++ SIMD TriGeom/TriShade split, 3-ring ground detail, and linear memory bounds.
//
// Usage:
//   node tools/test_wasm.mjs [--quick] [--json] [--wasm build/rt_core.wasm] [--rtp assets/taipei/taipei_city.rtp]

import fs from "node:fs";
import path from "node:path";
import { performance } from "node:perf_hooks";

const args = process.argv.slice(2);
const flagQuick = args.includes("--quick");
const flagJson = args.includes("--json");
const optVal = (name, fallback) => {
  const i = args.indexOf(name);
  return (i >= 0 && i + 1 < args.length) ? args[i + 1] : fallback;
};

const wasmPath = path.resolve(optVal("--wasm", "build/rt_core.wasm"));
const rtpPath = path.resolve(optVal("--rtp", "assets/taipei/taipei_city.rtp"));
const ALLOWED_IMPORTS = new Set(["fd_close", "fd_seek", "fd_write"]);

function assert(cond, msg) {
  if (!cond) throw new Error(`ASSERTION FAILED: ${msg}`);
}

async function main() {
  const report = { ok: false, wasmPath, quick: flagQuick };
  assert(fs.existsSync(wasmPath), `Missing wasm binary: ${wasmPath}`);
  const wasmBytes = fs.readFileSync(wasmPath);
  report.wasmRawBytes = wasmBytes.length;

  const t0 = performance.now();
  const mod = await WebAssembly.compile(wasmBytes);
  const imports = WebAssembly.Module.imports(mod);
  const unexpected = imports.filter((im) => im.module !== "wasi_snapshot_preview1" || !ALLOWED_IMPORTS.has(im.name));
  assert(unexpected.length === 0, `Unexpected WASM imports: ${JSON.stringify(unexpected)}`);
  report.imports = imports.map((im) => `${im.module}.${im.name}`);
  report.exportCount = WebAssembly.Module.exports(mod).length;

  let ex;
  const dec = new TextDecoder();
  const enc = new TextEncoder();
  const inst = await WebAssembly.instantiate(mod, {
    wasi_snapshot_preview1: {
      fd_write: (_fd, iovs, iovsLen, nw) => {
        const dv = new DataView(ex.memory.buffer);
        const u8 = new Uint8Array(ex.memory.buffer);
        let tot = 0, txt = "";
        for (let i = 0; i < iovsLen; i++) {
          const p = dv.getUint32(iovs + i * 8, true);
          const l = dv.getUint32(iovs + i * 8 + 4, true);
          txt += dec.decode(u8.subarray(p, p + l));
          tot += l;
        }
        dv.setUint32(nw, tot, true);
        if (txt.trim() && !flagJson) process.stderr.write(`[wasm] ${txt.trim()}\n`);
        return 0;
      },
      fd_close: () => 0,
      fd_seek: (_fd, _off, _whence, np) => {
        if (np) new DataView(ex.memory.buffer).setBigUint64(np, 0n, true);
        return 0;
      },
    },
  });
  ex = inst.exports;
  ex._initialize();
  report.compileInitMs = Number((performance.now() - t0).toFixed(2));
  report.initMemMB = Number((ex.memory.buffer.byteLength / 1048576).toFixed(2));
  assert(report.initMemMB <= 4.0, `Initial linear memory too large: ${report.initMemMB} MB (> 4 MB)`);

  // Test 1: CameraScript JSON export -> parse -> eval round-trip
  const allocStr = (s) => {
    const b = enc.encode(s);
    const ptr = ex.rt_alloc(b.length);
    new Uint8Array(ex.memory.buffer).set(b, ptr);
    return [ptr, b.length];
  };
  const camInput = [16.1, 0.25, 11.4, -0.52, 0.08, 1.35, 42.5, -0.460179, 0.664703, 0.562441, 1.05, 0.82, 0.002, 1.15];
  const pBuf = ex.rt_alloc(camInput.length * 4);
  new Float32Array(ex.memory.buffer, pBuf, camInput.length).set(camInput);
  const [np, nl] = allocStr("ABI Roundtrip");
  const [pp, pl] = allocStr("taipei_city");
  const jlen = ex.rt_camera_export_json(pBuf, 6, 1280, 720, 1050000, np, nl, pp, pl, 0, 0, 0, 0);
  assert(jlen > 64, `Exported camera JSON too short: ${jlen}`);
  const json = dec.decode(new Uint8Array(ex.memory.buffer, ex.rt_export_buf_ptr(), jlen));
  const [jp, jl] = allocStr(json);
  const sh = ex.rt_script_parse(jp, jl);
  assert(sh > 0, `rt_script_parse failed`);
  const out = ex.rt_alloc(64);
  assert(ex.rt_script_eval(sh, 0.0, out) === 1, "rt_script_eval failed");
  const f = new Float32Array(ex.memory.buffer, out, 16);
  const camErr = Math.max(
    Math.abs(f[0] - camInput[0]),
    Math.abs(f[1] - camInput[1]),
    Math.abs(f[2] - camInput[2]),
    Math.abs(f[3] - camInput[3]),
    Math.abs(f[4] - camInput[4]),
    Math.abs(f[5] - camInput[5]),
    Math.abs(f[6] - camInput[6]),
    Math.abs(f[11] - camInput[10]),
    Math.abs(f[12] - camInput[11]),
    Math.abs(f[13] - camInput[12]),
    Math.abs(f[14] - camInput[13]),
  );
  assert(camErr < 1e-4, `CameraScript round-trip max error ${camErr} >= 1e-4`);
  assert(ex.rt_script_duration(sh) === 0, "Single-keyframe snapshot duration must be 0");
  assert(ex.rt_script_bounces(sh) === 6, "CameraScript bounces mismatch");
  report.cameraRoundTripMaxErr = Number(camErr.toExponential(2));
  ex.rt_free(out);
  ex.rt_script_destroy(sh);
  ex.rt_free(jp);
  ex.rt_free(pp);
  ex.rt_free(np);
  ex.rt_free(pBuf);

  // Test 2: Full Taipei RTP1 load + street LOD rebuild + 3-ring ground detail
  if (!flagQuick && fs.existsSync(rtpPath)) {
    const rtp = fs.readFileSync(rtpPath);
    const rp = ex.rt_alloc(rtp.length);
    new Uint8Array(ex.memory.buffer).set(rtp, rp);
    const tl0 = performance.now();
    const h = ex.rt_load_rtp(rp, rtp.length, 1024, 1050000);
    ex.rt_free(rp);
    const loadMs = performance.now() - tl0;
    if (!h) {
      const ep = ex.rt_last_error(), el = ex.rt_last_error_len();
      throw new Error(`rt_load_rtp failed: ${dec.decode(new Uint8Array(ex.memory.buffer, ep, el))}`);
    }
    const ovTris = ex.rt_scene_tri_count(h);
    const ovBvh = ex.rt_scene_bvh_count(h);
    const ovMemMB = ex.memory.buffer.byteLength / 1048576;
    assert(ovTris > 900000, `Expected >900k overview tris, got ${ovTris}`);
    assert(ovBvh > 500000, `Expected >500k overview BVH nodes, got ${ovBvh}`);
    assert(ex.rt_scene_tri_geom_ptr(h) !== 0 && ex.rt_scene_tri_shade_ptr(h) !== 0, "Split TriGeom/TriShade pointers must be non-null");

    ex.rt_scene_set_camera(h, 16.1, 0.25, 11.4, -0.5, 0.06, 1.2, 45.0);
    const ts0 = performance.now();
    const lodChanged = ex.rt_scene_step_lod(h, 1050000, 1);
    const lodMs = performance.now() - ts0;
    const stTris = ex.rt_scene_tri_count(h);
    const stMemMB = ex.memory.buffer.byteLength / 1048576;
    const rebuildDeltaMB = stMemMB - ovMemMB;
    assert(lodChanged === 1, "Forced street LOD rebuild must report changed=1");
    assert(stTris > 900000, `Expected >900k street tris, got ${stTris}`);
    assert(stMemMB < 950.0, `Peak memory too high: ${stMemMB.toFixed(1)} MB (>= 950 MB)`);
    assert(rebuildDeltaMB <= 32.0, `LOD rebuild memory grew by ${rebuildDeltaMB.toFixed(1)} MB (> 32 MB)`);

    const tg0 = performance.now();
    const gndChanged = ex.rt_scene_step_ground_detail(h, 0, 2048, 1);
    const gndMs = performance.now() - tg0;
    const tier = ex.rt_scene_detail_lod_tier(h);
    const res = ex.rt_scene_detail_res_current(h);
    const finalMemMB = ex.memory.buffer.byteLength / 1048576;
    assert(gndChanged === 1, "3-ring street ground detail must report changed=1");
    assert(tier === 0 && res === 2048, `Expected finest ring T0 2048px, got T${tier} ${res}px`);
    assert(finalMemMB < 950.0, `Final memory too high: ${finalMemMB.toFixed(1)} MB (>= 950 MB)`);

    report.rtp = {
      loadMs: Number(loadMs.toFixed(1)),
      overviewTris: ovTris,
      overviewBvh: ovBvh,
      lodMs: Number(lodMs.toFixed(1)),
      streetTris: stTris,
      ground3RingMs: Number(gndMs.toFixed(1)),
      detailTier: tier,
      detailRes: res,
      ovMemMB: Number(ovMemMB.toFixed(1)),
      finalMemMB: Number(finalMemMB.toFixed(1)),
      rebuildDeltaMB: Number(rebuildDeltaMB.toFixed(1)),
    };
    ex.rt_scene_destroy(h);
  }

  // Test 3: Wasm SSOT Navigation Overlay (road_labels.json v2, TWD97->WGS84, tilted labels, highlight segments)
  const labelsPath = path.resolve("assets/taipei/road_labels.json");
  if (fs.existsSync(labelsPath)) {
    const lb = fs.readFileSync(labelsPath);
    const lp = ex.rt_alloc(lb.length);
    new Uint8Array(ex.memory.buffer).set(lb, lp);
    const tn0 = performance.now();
    const anchorCount = ex.rt_nav_load_json(lp, lb.length);
    const navLoadMs = performance.now() - tn0;
    ex.rt_free(lp);
    assert(anchorCount > 10000, `Expected >10000 nav anchors, got ${anchorCount}`);

    const qPtr = ex.rt_alloc(12 * 8);
    ex.rt_nav_query_pose(0.0, 0.5, -1.0, 0.0, 0.0, 1.0, 45.0, 1, qPtr);
    const q0 = new Float64Array(ex.memory.buffer, qPtr, 12);
    assert(Math.abs(q0[6] - 25.0478) < 1e-4 && Math.abs(q0[7] - 121.5170) < 1e-4, `Taipei origin mismatch: ${q0[6]}, ${q0[7]}`);
    assert(q0[2] === 0, `Expected heading cardinal 0 (N), got ${q0[2]}`);

    ex.rt_nav_query_pose(16.1, 0.25, 11.4, -0.5, 0.06, 1.2, 45.0, 1, qPtr);
    const q1 = new Float64Array(ex.memory.buffer, qPtr, 12);
    const pNid = Math.round(q1[9]);
    assert(pNid >= 0 && q1[10] < 150.0, `Expected nearest road near Daan, got nid=${pNid} dist=${q1[10]}`);
    const pPtr = ex.rt_nav_name_primary_ptr(pNid >>> 0);
    const pLen = ex.rt_nav_name_primary_len(pNid >>> 0);
    const pName = dec.decode(new Uint8Array(ex.memory.buffer, pPtr, pLen));
    assert(pName.length > 0, "Nearest road primary name must be non-empty UTF-8");
    ex.rt_free(qPtr);

    // Live world-space road highlight decals + SSOT hover-pick resolver
    const hwPtr = ex.rt_alloc(4);
    const nTileHl = ex.rt_nav_tile_highlight(pNid >>> 0, 14.6, 9.9, 17.6, 12.9, 2048, hwPtr);
    const hwPx = new Float32Array(ex.memory.buffer, hwPtr, 1)[0];
    ex.rt_free(hwPtr);
    assert(nTileHl > 0 && hwPx >= 2.5, `Expected tile highlight segs > 0 & hwPx >= 2.5, got ${nTileHl} / ${hwPx}`);

    const outPtr = ex.rt_alloc(13 * 4);
    const hitRoad = ex.rt_nav_resolve_hover_pick(1, 1, 0, 0, 16.1, 11.4, 0.8, 0, outPtr);
    const hpRoad = new Float32Array(ex.memory.buffer, outPtr, 13);
    const pickedNid = Math.round(hpRoad[0]);
    ex.rt_free(outPtr);
    assert(hitRoad === 1 && pickedNid >= 0, `Expected rt_nav_resolve_hover_pick road hit near Daan, got ${pickedNid}`);

    report.nav = {
      loadMs: Number(navLoadMs.toFixed(1)),
      anchors: anchorCount,
      tileHlSegs: nTileHl,
      pickedNid,
      near: pName,
    };
  }

  // Test 4: Wasm SSOT PlaceIndex (taipei_places.bin RTPL v1)
  const placesPath = path.resolve("assets/taipei/taipei_places.bin");
  if (fs.existsSync(placesPath) && typeof ex.rt_nav_load_places === "function") {
    const pb = fs.readFileSync(placesPath);
    const pp = ex.rt_alloc(pb.length);
    new Uint8Array(ex.memory.buffer).set(pb, pp);
    const tp0 = performance.now();
    const pCount = ex.rt_nav_load_places(pp, pb.length);
    const pLoadMs = performance.now() - tp0;
    ex.rt_free(pp);
    assert(pCount > 50000, `Expected >50000 places in taipei_places.bin, got ${pCount}`);
    const [qp, ql] = allocStr("7-Eleven");
    const nHits = ex.rt_nav_search_places(qp, ql, 8);
    ex.rt_free(qp);
    assert(nHits > 0, `Expected rt_nav_search_places('7-Eleven') > 0, got ${nHits}`);
    const firstPid = new Uint32Array(ex.memory.buffer, ex.rt_nav_search_ids_ptr(), nHits)[0];
    const sp = ex.rt_nav_place_store_ptr(firstPid);
    const sl = ex.rt_nav_place_store_len(firstPid);
    const sName = sl > 0 ? dec.decode(new Uint8Array(ex.memory.buffer, sp, sl)) : "";
    const ap = ex.rt_nav_place_addr_ptr(firstPid);
    const al = ex.rt_nav_place_addr_len(firstPid);
    const aName = al > 0 ? dec.decode(new Uint8Array(ex.memory.buffer, ap, al)) : "";
    const cp = ex.rt_alloc(12);
    assert(ex.rt_nav_place_center(firstPid, cp) === 1, "rt_nav_place_center failed");
    const cv = new Float32Array(ex.memory.buffer, cp, 3);
    const pickPid = ex.rt_nav_pick_place_xz(cv[0], cv[1], 0.25);
    const hitX = cv[0], hitZ = cv[1];
    ex.rt_free(cp);
    assert(pickPid >= 0, `Expected rt_nav_pick_place_xz hit, got ${pickPid}`);
    const op = ex.rt_alloc(13 * 4);
    const okPick = ex.rt_nav_resolve_hover_pick(1, 0, 0, 0, hitX, hitZ, 1.0, 0, op);
    const hp = new Float32Array(ex.memory.buffer, op, 13);
    const pidOut = Math.round(hp[1]), bldEn = hp[2], hx = hp[7], hz = hp[8], ca = hp[9], sa = hp[10];
    ex.rt_free(op);
    assert(okPick === 1 && pidOut >= 0 && bldEn === 1, `Expected rt_nav_resolve_hover_pick building hit, got ${okPick}/${pidOut}/${bldEn}`);
    assert(hx > 0 && hz > 0, `Expected positive OBB half-extents, got ${hx}, ${hz}`);
    assert(Math.abs(Math.hypot(ca, sa) - 1.0) < 1e-4, `Expected unit rotation, got ${ca}, ${sa}`);
    report.places = { loadMs: Number(pLoadMs.toFixed(1)), count: pCount, sampleAddr: aName, sampleStore: sName };
  }

  // 5) 3D Vehicle physics SSOT test on loaded Taipei RTP1 scene
  if (report.rtp && typeof ex.rt_drive_init === "function") {
    // Re-load RTP1 cleanly for physics test (previous scene was destroyed)
    const rtpBuf = fs.readFileSync(rtpPath);
    const pRtp = ex.rt_alloc(rtpBuf.length);
    new Uint8Array(ex.memory.buffer, pRtp, rtpBuf.length).set(rtpBuf);
    const dh = ex.rt_load_rtp(pRtp, rtpBuf.length, 1024, 1050000, 0, 0, 0, 0, 0, 0);
    ex.rt_free(pRtp);
    assert(dh > 0, "Expected valid scene handle for drive test");
    const okInit = ex.rt_drive_init(dh, 0.01, 44.20, 11.20, -1.5707963);
    assert(okInit === 1, "rt_drive_init failed");
    // Verify street-level adaptive LOD & 3-ring ground detail work from Drive Mode camera
    const initTel = new Float32Array(ex.memory.buffer, ex.rt_drive_telemetry_ptr() >>> 0, 32);
    const dtx = initTel[28], dty = initTel[29], dtz = initTel[30];
    const dex = initTel[25], dey = initTel[26], dez = initTel[27];
    const ddx = dex - dtx, ddy = dey - dty, ddz = dez - dtz;
    const dDist = Math.max(0.05, Math.hypot(ddx, ddy, ddz));
    ex.rt_scene_set_camera(dh, dtx, dty, dtz, Math.atan2(ddx, ddz), Math.asin(Math.max(-0.98, Math.min(0.98, ddy / dDist))), dDist, initTel[31] || 56.0);
    const lodChanged = ex.rt_scene_step_lod(dh, 1050000, 0);
    assert(lodChanged === 1, `Expected rt_scene_step_lod to rebuild street LOD in Drive Mode, got ${lodChanged}`);
    const gndChanged = ex.rt_scene_step_ground_detail(dh, 0, 2048, 1);
    assert(gndChanged === 1, `Expected rt_scene_step_ground_detail to update rings in Drive Mode, got ${gndChanged}`);
    const dTier = ex.rt_scene_detail_lod_tier(dh);
    const dRes = ex.rt_scene_detail_res_current(dh);
    assert(dTier === 0 && dRes === 2048, `Expected Drive Mode ground detail T0 2048px, got T${dTier} ${dRes}px`);

    for (let i = 0; i < 60; i++) {
      const okStep = ex.rt_drive_step(dh, 1 / 60, 1.0, 0.0, 0.15, 0, 0, 0.0, 0.24);
      assert(okStep === 1, `rt_drive_step failed at step ${i}`);
    }
    const telPtr = ex.rt_drive_telemetry_ptr() >>> 0;
    const tel = new Float32Array(ex.memory.buffer, telPtr, 32);
    for (let i = 0; i < 32; i++) assert(Number.isFinite(tel[i]), `Non-finite drive telemetry at ${i}`);
    const triC = ex.rt_drive_dyn_tri_count() >>> 0;
    const bvhC = ex.rt_drive_dyn_bvh_count() >>> 0;
    const matC = ex.rt_drive_dyn_mat_count() >>> 0;
    assert(tel[0] > 15.0, `Expected speed > 15 km/h after 1s throttle, got ${tel[0]}`);
    assert(tel[12] >= 3, `Expected >= 3 grounded wheels, got ${tel[12]}`);
    assert(triC > 300 && bvhC > 100 && matC === 8, `Unexpected drive mesh counts: ${triC}/${bvhC}/${matC}`);
    const fwdSpeed = Number(tel[0].toFixed(1));
    const fwdGear = Math.round(tel[3]);
    const grounded = Math.round(tel[12]);

    // Flip upright check: preserves horizontal position in place
    const posBeforeFlip = [tel[21], tel[23]];
    const okFlip = ex.rt_drive_flip(dh, 0, 0.0, 0.24);
    assert(okFlip === 1, "rt_drive_flip failed");
    const fTel = new Float32Array(ex.memory.buffer, ex.rt_drive_telemetry_ptr() >>> 0, 32);
    assert(Number.isFinite(fTel[0]), "Non-finite telemetry after rt_drive_flip");
    const flipDist = Math.hypot(fTel[21] - posBeforeFlip[0], fTel[23] - posBeforeFlip[1]);
    assert(flipDist < 0.05, `Expected flip_upright to stay in place (<0.05), moved ${flipDist}`);

    // Reverse regression check: reset car, hold brake/reverse for 1.5s
    const okReset = ex.rt_drive_init(dh, 0.01, 44.20, 11.20, -1.5707963);
    assert(okReset === 1, "rt_drive_init reset for reverse test failed");
    for (let i = 0; i < 90; i++) {
      const okStep = ex.rt_drive_step(dh, 1 / 60, 0.0, 1.0, 0.0, 0, 0, 0.0, 0.24);
      assert(okStep === 1, `rt_drive_step reverse failed at step ${i}`);
    }
    const rTel = new Float32Array(ex.memory.buffer, ex.rt_drive_telemetry_ptr() >>> 0, 32);
    const revSpeed = Number(rTel[0].toFixed(1));
    const revGear = Math.round(rTel[3]);
    assert(revGear === -1, `Expected reverse gear -1, got ${revGear}`);
    assert(revSpeed < -15.0, `Expected reverse speed < -15 km/h after 1.5s brake/reverse, got ${revSpeed}`);

    report.drive = { speedKmh: fwdSpeed, gear: fwdGear, revSpeedKmh: revSpeed, revGear, grounded, triC, bvhC };

    // 6) C++23 Wasm SSOT OBJ parser & Hero RTH1 streaming API
    const heroObjPath = path.resolve("assets/taipei/heroes/models/taipei_101.obj");
    const heroRthPath = path.resolve("assets/taipei/heroes/taipei_101.rth");
    if (fs.existsSync(heroObjPath) && typeof ex.rt_obj_parse === "function") {
      const ob = fs.readFileSync(heroObjPath);
      const op = ex.rt_alloc(ob.length);
      new Uint8Array(ex.memory.buffer, op, ob.length).set(ob);
      const objTris = ex.rt_obj_parse(op, ob.length) >>> 0;
      ex.rt_free(op);
      const mtlCnt = ex.rt_obj_mtl_count() >>> 0;
      const bbox = Array.from(new Float32Array(ex.memory.buffer, ex.rt_obj_bbox_ptr() >>> 0, 6));
      assert(objTris >= 100 && mtlCnt >= 3, `Expected taipei_101.obj >=100 tris & >=3 mtls, got ${objTris}/${mtlCnt}`);
      assert(bbox[4] > 4.0, `Expected Taipei 101 height > 4.0 world units, got ${bbox[4]}`);
      assert(ex.rt_obj_pos_ptr() !== 0 && ex.rt_obj_nrm_ptr() !== 0 && ex.rt_obj_uv_ptr() !== 0 && ex.rt_obj_mat_ids_ptr() !== 0,
             "OBJ parser output pointers must be non-null");
      let heroUploaded = 0;
      if (fs.existsSync(heroRthPath) && typeof ex.rt_scene_hero_upload_rth === "function") {
        const rb = fs.readFileSync(heroRthPath);
        const rp = ex.rt_alloc(rb.length);
        new Uint8Array(ex.memory.buffer, rp, rb.length).set(rb);
        const upOk = ex.rt_scene_hero_upload_rth(dh, 1, rp, rb.length);
        ex.rt_free(rp);
        assert(upOk === 1, "rt_scene_hero_upload_rth failed on taipei_101.rth");
        heroUploaded = ex.rt_scene_hero_resident_count(dh) >>> 0;
        assert(heroUploaded === 1, `Expected resident hero count 1, got ${heroUploaded}`);
      }
      report.heroes = { objTris, mtlCnt, rthResident: heroUploaded };
    }

    ex.rt_scene_destroy(dh);
  }

  report.ok = true;
  if (flagJson) {
    console.log(JSON.stringify(report));
  } else {
    console.log(`[test_wasm] OK compile=${report.compileInitMs}ms initMem=${report.initMemMB}MB imports=${report.imports.length} exports=${report.exportCount} camErr=${report.cameraRoundTripMaxErr}`);
    if (report.nav) {
      const n = report.nav;
      console.log(`[test_wasm] NAV load=${n.loadMs}ms anchors=${n.anchors} tileHlSegs=${n.tileHlSegs} pickedNid=${n.pickedNid} near='${n.near}'`);
    }
    if (report.places) {
      const p = report.places;
      console.log(`[test_wasm] PLACES load=${p.loadMs}ms count=${p.count} sample='${p.sampleAddr}' store='${p.sampleStore}'`);
    }
    if (report.rtp) {
      const r = report.rtp;
      console.log(`[test_wasm] RTP load=${r.loadMs}ms (${r.overviewTris} tri) | lod=${r.lodMs}ms (${r.streetTris} tri, dMem=${r.rebuildDeltaMB}MB) | gnd3=${r.ground3RingMs}ms (T${r.detailTier} ${r.detailRes}px) | peakMem=${r.finalMemMB}MB`);
    }
    if (report.drive) {
      const d = report.drive;
      console.log(`[test_wasm] DRIVE speed=${d.speedKmh}km/h gear=${d.gear} rev=${d.revSpeedKmh}km/h(R=${d.revGear}) grounded=${d.grounded} tris=${d.triC} bvh=${d.bvhC}`);
    }
    if (report.heroes) {
      const h = report.heroes;
      console.log(`[test_wasm] HEROES objTris=${h.objTris} mtls=${h.mtlCnt} rthResident=${h.rthResident}`);
    }
  }
}

main().catch((err) => {
  console.error(`[test_wasm] FAILED: ${err.message || err}`);
  process.exit(1);
});
