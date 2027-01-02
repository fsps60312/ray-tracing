  // WebAssembly SSOT Bridge (main-thread CameraScript + Blob Web Worker scene/LOD/ground engine)
  const DETAIL_RING_COUNT = 3;

  function createEmptyDetailRings() {
    const rings = [];
    for (let i = 0; i < DETAIL_RING_COUNT; i++) {
      rings.push({
        w: 1, h: 1,
        data: new Uint8Array([255, 255, 255, 255]),
        uvRect: [0, 0, 0, 0],
        worldRect: [0, 0, 0, 0],
        resCurrent: 0,
        centerXZ: [1e9, 1e9],
        baseVersion: 0,
        dirty: true
      });
    }
    return rings;
  }

  function createEmptyDecalRings() {
    const rings = [];
    for (let i = 0; i < DETAIL_RING_COUNT; i++) {
      rings.push({
        w: 1, h: 1,
        worldRect: [0, 0, 0, 0],
        canvasSource: null,
        dirty: true
      });
    }
    return rings;
  }

  // Self-contained WASI preview1 shim + command handlers shared cleanly by the Blob Worker.
  function rtWasmWorkerMain() {
    const dec = new TextDecoder();
    let inst = null;
    let ex = null;

    const u8 = () => new Uint8Array(ex.memory.buffer);
    const dv = () => new DataView(ex.memory.buffer);

    const makeWasi = () => ({
      wasi_snapshot_preview1: {
        fd_write: (fd, iovs, iovsLen, nwrittenPtr) => {
          if (!ex) return 0;
          const v = dv();
          const mem = u8();
          let total = 0;
          let txt = "";
          for (let i = 0; i < iovsLen; i++) {
            const p = v.getUint32(iovs + i * 8, true);
            const l = v.getUint32(iovs + i * 8 + 4, true);
            txt += dec.decode(mem.subarray(p, p + l));
            total += l;
          }
          v.setUint32(nwrittenPtr, total, true);
          if (txt.trim()) {
            if (fd === 2) console.warn("[wasm]", txt.trim());
            else console.log("[wasm]", txt.trim());
          }
          return 0;
        },
        fd_close: () => 0,
        fd_seek: (_fd, _off, _whence, np) => { if (ex && np) dv().setBigUint64(np, 0n, true); return 0; },
        fd_fdstat_get: (_fd, ptr) => { if (ex && ptr) u8().fill(0, ptr, ptr + 24); return 0; },
        fd_prestat_get: () => 8,
        fd_prestat_dir_name: () => 8,
        environ_sizes_get: (c, s) => { if (ex) { const v = dv(); v.setUint32(c, 0, true); v.setUint32(s, 0, true); } return 0; },
        environ_get: () => 0,
        args_sizes_get: (c, s) => { if (ex) { const v = dv(); v.setUint32(c, 0, true); v.setUint32(s, 0, true); } return 0; },
        args_get: () => 0,
        clock_time_get: (_id, _prec, ptr) => { if (ex && ptr) dv().setBigUint64(ptr, BigInt(Math.round(performance.now() * 1e6)), true); return 0; },
        random_get: (ptr, len) => {
          if (ex && len > 0) crypto.getRandomValues(u8().subarray(ptr, ptr + len));
          return 0;
        },
        proc_exit: (code) => { throw new Error("WASM proc_exit(" + code + ")"); }
      }
    });

    const readErr = () => {
      const p = ex.rt_last_error();
      const l = ex.rt_last_error_len();
      return l > 0 ? dec.decode(u8().subarray(p, p + l)) : "Unknown WASM error";
    };

    const copyF32 = (ptr, floatCount, minFloats) => {
      const len = Math.max(minFloats, floatCount);
      const out = new Float32Array(len);
      if (ptr && floatCount > 0) out.set(new Float32Array(ex.memory.buffer, ptr, floatCount));
      return out;
    };

    const copyU8 = (ptr, byteCount) => {
      if (!ptr || byteCount <= 0) return new Uint8Array([255, 255, 255, 255]);
      return new Uint8Array(ex.memory.buffer, ptr, byteCount).slice();
    };

    const readDetailRings = (h, forceAll) => {
      const tmp = ex.rt_alloc(32);
      const rings = [];
      const xfer = [];
      for (let r = 0; r < 3; r++) {
        const dirty = ex.rt_scene_detail_dirty(h, r) !== 0;
        if (!forceAll && !dirty) continue;
        ex.rt_scene_detail_uv_rect(h, r, tmp);
        ex.rt_scene_detail_world_rect(h, r, tmp + 16);
        const uv = Array.from(new Float32Array(ex.memory.buffer, tmp, 4));
        const wr = Array.from(new Float32Array(ex.memory.buffer, tmp + 16, 4));
        const w = Math.max(1, ex.rt_scene_detail_w(h, r));
        const hh = Math.max(1, ex.rt_scene_detail_h(h, r));
        const dp = ex.rt_scene_detail_ptr(h, r);
        const data = (dp && uv[2] > 0) ? copyU8(dp, w * hh * 4) : new Uint8Array([255, 255, 255, 255]);
        ex.rt_scene_clear_detail_dirty(h, r);
        rings.push({ idx: r, w: uv[2] > 0 ? w : 1, h: uv[2] > 0 ? hh : 1, data, uvRect: uv, worldRect: wr });
        xfer.push(data.buffer);
      }
      ex.rt_free(tmp);
      return {
        rings,
        xfer,
        detailMatIndex: ex.rt_scene_detail_mat_index(h),
        detailLodTier: ex.rt_scene_detail_lod_tier(h),
        detailResCurrent: ex.rt_scene_detail_res_current(h)
      };
    };

    const packSceneResult = (h, xfer) => {
      const mp = ex.rt_alloc(80);
      ex.rt_scene_get_meta(h, mp);
      const m = Array.from(new Float32Array(ex.memory.buffer, mp, 20));
      ex.rt_free(mp);

      const sphereCount = ex.rt_scene_sphere_count(h);
      const matCount = ex.rt_scene_mat_count(h);
      const triCount = ex.rt_scene_tri_count(h);
      const bvhCount = ex.rt_scene_bvh_count(h);
      const instCount = ex.rt_scene_inst_count(h);
      const tlasRoot = ex.rt_scene_tlas_root(h);
      const aw = Math.max(1, ex.rt_scene_atlas_w(h));
      const ah = Math.max(1, ex.rt_scene_atlas_h(h));

      const spheres = copyF32(ex.rt_scene_spheres_ptr(h), sphereCount * 12, 12);
      const mats = copyF32(ex.rt_scene_mats_ptr(h), matCount * 16, 16);
      const bvh = copyF32(ex.rt_scene_bvh_ptr(h), bvhCount * 8, 8);
      const instances = copyF32(ex.rt_scene_insts_ptr(h), instCount * 8, 8);
      const atlasData = copyU8(ex.rt_scene_atlas_ptr(h), aw * ah * 4);
      const triGeom = copyF32(ex.rt_scene_tri_geom_ptr(h), triCount * 12, 12);
      const triShade = copyF32(ex.rt_scene_tri_shade_ptr(h), triCount * 16, 16);
      xfer.push(spheres.buffer, mats.buffer, bvh.buffer, instances.buffer, atlasData.buffer, triGeom.buffer, triShade.buffer);

      const det = readDetailRings(h, true);
      xfer.push(...det.xfer);

      return {
        wasmHandle: h,
        cam: { target: [m[0], m[1], m[2]], yaw: m[3], pitch: m[4], distance: m[5], fov: m[6] },
        sky: m[7],
        roughness: m[8],
        sun: [m[9], m[10], m[11]],
        haze: m[12],
        sunDirect: m[13],
        groundMatIndex: Math.round(m[14]),
        hasBlueprint: m[19] > 0.5,
        signAtlasY0: ex.rt_scene_sign_atlas_y0(h),
        signMatBase: ex.rt_scene_sign_mat_base(h),
        signCantileverRoot: ex.rt_scene_sign_cantilever_root(h),
        signPoleRoot: ex.rt_scene_sign_pole_root(h),
        detailMatIndex: det.detailMatIndex,
        detailLodTier: det.detailLodTier,
        detailResCurrent: det.detailResCurrent,
        detailUpdates: det.rings,
        prepacked: {
          spheres, sphereCount,
          triGeom, triShade, triCount,
          bvh, bvhCount,
          mats, matCount,
          instances, instCount,
          tlasRoot,
          atlas: { w: aw, h: ah, data: atlasData }
        }
      };
    };

    const packGeometryUpdate = (h, xfer) => {
      const triCount = ex.rt_scene_tri_count(h);
      const bvhCount = ex.rt_scene_bvh_count(h);
      const instCount = ex.rt_scene_inst_count(h);
      const tlasRoot = ex.rt_scene_tlas_root(h);
      const bvh = copyF32(ex.rt_scene_bvh_ptr(h), bvhCount * 8, 8);
      const instances = copyF32(ex.rt_scene_insts_ptr(h), instCount * 8, 8);
      const triGeom = copyF32(ex.rt_scene_tri_geom_ptr(h), triCount * 12, 12);
      const triShade = copyF32(ex.rt_scene_tri_shade_ptr(h), triCount * 16, 16);
      xfer.push(bvh.buffer, instances.buffer, triGeom.buffer, triShade.buffer);
      return {
        wasmHandle: h, changed: true, triGeom, triShade, triCount, bvh, bvhCount, instances, instCount, tlasRoot,
        signCantileverRoot: ex.rt_scene_sign_cantilever_root(h),
        signPoleRoot: ex.rt_scene_sign_pole_root(h)
      };
    };

    self.onmessage = async (ev) => {
      const msg = ev.data;
      const { id, cmd } = msg;
      try {
        if (cmd === "init") {
          inst = await WebAssembly.instantiate(msg.module, makeWasi());
          ex = inst.exports;
          if (ex._initialize) ex._initialize();
          self.postMessage({ id, ok: true });
          return;
        }
        if (cmd === "loadRtp" || cmd === "loadRtb") {
          const t0 = performance.now();
          const bytes = new Uint8Array(msg.buf);
          const p = ex.rt_alloc(bytes.length);
          u8().set(bytes, p);
          const h = (cmd === "loadRtp")
            ? ex.rt_load_rtp(p, bytes.length, msg.groundRes | 0, msg.triBudget | 0)
            : ex.rt_load_rtb(p, bytes.length, msg.groundRes | 0);
          ex.rt_free(p);
          if (!h) throw new Error(readErr());
          const xfer = [];
          const res = packSceneResult(h, xfer);
          res.elapsedMs = performance.now() - t0;
          self.postMessage({ id, ok: true, result: res }, xfer);
          return;
        }
        if (cmd === "stepLod") {
          const h = msg.handle | 0;
          ex.rt_scene_set_camera(h, msg.tx, msg.ty, msg.tz, msg.yaw, msg.pitch, msg.dist, msg.fov);
          const t0 = performance.now();
          const changed = ex.rt_scene_step_lod(h, msg.triBudget | 0, msg.force ? 1 : 0);
          if (!changed) {
            self.postMessage({ id, ok: true, result: { wasmHandle: h, changed: false, elapsedMs: 0 } });
            return;
          }
          const xfer = [];
          const res = packGeometryUpdate(h, xfer);
          res.elapsedMs = performance.now() - t0;
          self.postMessage({ id, ok: true, result: res }, xfer);
          return;
        }
        if (cmd === "stepGround") {
          const h = msg.handle | 0;
          ex.rt_scene_set_camera(h, msg.tx, msg.ty, msg.tz, msg.yaw, msg.pitch, msg.dist, msg.fov);
          const t0 = performance.now();
          const changed = ex.rt_scene_step_ground_detail(h, msg.draftOnly ? 1 : 0, msg.maxRes | 0, msg.allRings ? 1 : 0);
          if (!changed) {
            self.postMessage({ id, ok: true, result: { wasmHandle: h, changed: false, elapsedMs: 0 } });
            return;
          }
          const det = readDetailRings(h, false);
          self.postMessage({
            id, ok: true,
            result: {
              wasmHandle: h, changed: true, elapsedMs: performance.now() - t0,
              detailMatIndex: det.detailMatIndex,
              detailLodTier: det.detailLodTier,
              detailResCurrent: det.detailResCurrent,
              detailUpdates: det.rings
            }
          }, det.xfer);
          return;
        }
        if (cmd === "pickRay") {
          const p = ex.rt_alloc(28);
          const ok = ex.rt_scene_pick_ray(
            msg.handle | 0, msg.sx, msg.sy,
            msg.tx, msg.ty, msg.tz, msg.yaw, msg.pitch, msg.dist, msg.fov,
            msg.vpLeft, msg.vpTop, msg.vpW, msg.vpH, p
          );
          const out = new Float32Array(ex.memory.buffer, p, 7);
          const res = {
            hit: ok > 0, isGround: ok === 1 && out[0] > 0.5,
            x: out[1], y: out[2], z: out[3], t: out[4],
            objId: Math.round(out[5]) >>> 0, isInst: out[6] > 0.5, obb: null
          };
          ex.rt_free(p);
          if (ok === 2 && res.objId > 0 && ex.rt_scene_building_obb_by_id) {
            const op = ex.rt_alloc(32);
            if (op) {
              if (ex.rt_scene_building_obb_by_id(msg.handle | 0, res.objId >>> 0, op)) {
                const ov = new Float32Array(ex.memory.buffer, op, 8);
                res.obb = [ov[0], ov[1], ov[2], ov[3], ov[4], ov[5], ov[6], ov[7]];
              }
              ex.rt_free(op);
            }
          }
          self.postMessage({ id, ok: true, result: res });
          return;
        }
        const packDriveResult = () => {
          const triCount = ex.rt_drive_dyn_tri_count() >>> 0;
          const bvhCount = ex.rt_drive_dyn_bvh_count() >>> 0;
          const matCount = ex.rt_drive_dyn_mat_count() >>> 0;
          const telPtr = ex.rt_drive_telemetry_ptr() >>> 0;
          const geomPtr = ex.rt_drive_dyn_geom_ptr() >>> 0;
          const shadePtr = ex.rt_drive_dyn_shade_ptr() >>> 0;
          const bvhPtr = ex.rt_drive_dyn_bvh_ptr() >>> 0;
          const matsPtr = ex.rt_drive_dyn_mats_ptr() >>> 0;
          const telemetry = new Float32Array(ex.memory.buffer.slice(telPtr, telPtr + 32 * 4));
          const geom = new Float32Array(ex.memory.buffer.slice(geomPtr, geomPtr + triCount * 48));
          const shade = new Float32Array(ex.memory.buffer.slice(shadePtr, shadePtr + triCount * 64));
          const bvh = new Float32Array(ex.memory.buffer.slice(bvhPtr, bvhPtr + bvhCount * 32));
          const mats = new Float32Array(ex.memory.buffer.slice(matsPtr, matsPtr + matCount * 64));
          return {
            result: { triCount, bvhCount, matCount, telemetry, geom, shade, bvh, mats },
            xfer: [telemetry.buffer, geom.buffer, shade.buffer, bvh.buffer, mats.buffer]
          };
        };
        if (cmd === "driveInit") {
          const ok = ex.rt_drive_init(msg.handle | 0, msg.worldScale, msg.x, msg.z, msg.yaw);
          if (!ok) { self.postMessage({ id, ok: true, result: null }); return; }
          const pk = packDriveResult();
          self.postMessage({ id, ok: true, result: pk.result }, pk.xfer);
          return;
        }
        if (cmd === "driveReset") {
          const ok = ex.rt_drive_reset(msg.handle | 0, msg.x, msg.z, msg.yaw);
          if (!ok) { self.postMessage({ id, ok: true, result: null }); return; }
          const pk = packDriveResult();
          self.postMessage({ id, ok: true, result: pk.result }, pk.xfer);
          return;
        }
        if (cmd === "driveFlip") {
          const ok = ex.rt_drive_flip(msg.handle | 0, msg.camMode | 0, msg.orbitYaw || 0, msg.orbitPitch || 0.24);
          if (!ok) { self.postMessage({ id, ok: true, result: null }); return; }
          const pk = packDriveResult();
          self.postMessage({ id, ok: true, result: pk.result }, pk.xfer);
          return;
        }
        if (cmd === "driveStep") {
          const ok = ex.rt_drive_step(
            msg.handle | 0, msg.dt, msg.throttle, msg.brake, msg.steer,
            msg.handbrake ? 1 : 0, msg.camMode | 0, msg.orbitYaw || 0, msg.orbitPitch || 0.24
          );
          if (!ok) { self.postMessage({ id, ok: true, result: null }); return; }
          const pk = packDriveResult();
          self.postMessage({ id, ok: true, result: pk.result }, pk.xfer);
          return;
        }
        if (cmd === "setRoughness") {
          ex.rt_scene_set_roughness(msg.handle | 0, msg.roughness);
          self.postMessage({ id, ok: true });
          return;
        }
        if (cmd === "destroy") {
          ex.rt_scene_destroy(msg.handle | 0);
          self.postMessage({ id, ok: true });
          return;
        }
        throw new Error("Unknown WASM worker cmd: " + cmd);
      } catch (err) {
        self.postMessage({ id, ok: false, error: (err && err.message) ? err.message : String(err) });
      }
    };
  }

  const rtTextEnc = new TextEncoder();
  const rtTextDec = new TextDecoder();

  let rtWasmInitPromise = null;
  let rtWasmExports = null;
  let rtWasmWorker = null;
  let rtWasmWorkerSeq = 1;
  const rtWasmWorkerPending = new Map();
  let rtLodInFlight = false;
  let rtGroundInFlight = false;
  let rtWasmStats = { compileMs: 0, workerInitMs: 0, lastLoadMs: 0, lastLodMs: 0, lastGroundMs: 0, workerActive: false };

  function makeMainWasi(getEx) {
    return {
      wasi_snapshot_preview1: {
        fd_write: (fd, iovs, iovsLen, nwrittenPtr) => {
          const ex = getEx();
          if (!ex) return 0;
          const v = new DataView(ex.memory.buffer);
          const mem = new Uint8Array(ex.memory.buffer);
          let total = 0, txt = "";
          for (let i = 0; i < iovsLen; i++) {
            const p = v.getUint32(iovs + i * 8, true);
            const l = v.getUint32(iovs + i * 8 + 4, true);
            txt += rtTextDec.decode(mem.subarray(p, p + l));
            total += l;
          }
          v.setUint32(nwrittenPtr, total, true);
          if (txt.trim()) {
            if (fd === 2) console.warn("[wasm-main]", txt.trim());
            else console.log("[wasm-main]", txt.trim());
          }
          return 0;
        },
        fd_close: () => 0,
        fd_seek: (_fd, _off, _whence, np) => { const ex = getEx(); if (ex && np) new DataView(ex.memory.buffer).setBigUint64(np, 0n, true); return 0; },
        fd_fdstat_get: (_fd, ptr) => { const ex = getEx(); if (ex && ptr) new Uint8Array(ex.memory.buffer).fill(0, ptr, ptr + 24); return 0; },
        fd_prestat_get: () => 8,
        fd_prestat_dir_name: () => 8,
        environ_sizes_get: (c, s) => { const ex = getEx(); if (ex) { const v = new DataView(ex.memory.buffer); v.setUint32(c, 0, true); v.setUint32(s, 0, true); } return 0; },
        environ_get: () => 0,
        args_sizes_get: (c, s) => { const ex = getEx(); if (ex) { const v = new DataView(ex.memory.buffer); v.setUint32(c, 0, true); v.setUint32(s, 0, true); } return 0; },
        args_get: () => 0,
        clock_time_get: (_id, _prec, ptr) => { const ex = getEx(); if (ex && ptr) new DataView(ex.memory.buffer).setBigUint64(ptr, BigInt(Math.round(performance.now() * 1e6)), true); return 0; },
        random_get: (ptr, len) => { const ex = getEx(); if (ex && len > 0) crypto.getRandomValues(new Uint8Array(ex.memory.buffer, ptr, len)); return 0; },
        proc_exit: (code) => { throw new Error("WASM proc_exit(" + code + ")"); }
      }
    };
  }

  function decodeB64ToBytes(b64) {
    const bin = atob(b64);
    const out = new Uint8Array(bin.length);
    for (let i = 0; i < bin.length; i++) out[i] = bin.charCodeAt(i);
    return out;
  }

  function workerCall(cmd, payload, xfer) {
    return new Promise((resolve, reject) => {
      const id = rtWasmWorkerSeq++;
      rtWasmWorkerPending.set(id, { resolve, reject });
      rtWasmWorker.postMessage(Object.assign({ id, cmd }, payload), xfer || []);
    });
  }

  function applyDetailUpdatesToArray(rings, updates) {
    if (!updates) return;
    for (const u of updates) {
      const ring = rings[u.idx];
      if (!ring) continue;
      ring.w = u.w;
      ring.h = u.h;
      ring.data = u.data;
      ring.uvRect = u.uvRect.slice();
      ring.worldRect = u.worldRect ? u.worldRect.slice() : [0, 0, 0, 0];
      ring.resCurrent = u.uvRect[2] > 0 ? u.w : 0;
      ring.baseVersion = (ring.baseVersion || 0) + 1;
      ring.canvasSource = null;
      ring.dirty = true;
    }
  }

  function execLocalWasmScene(cmd, msg) {
    const ex = rtWasmExports;
    const u8 = () => new Uint8Array(ex.memory.buffer);
    const readErr = () => {
      const p = ex.rt_last_error(), l = ex.rt_last_error_len();
      return l > 0 ? rtTextDec.decode(u8().subarray(p, p + l)) : "Unknown WASM error";
    };
    const copyF32 = (ptr, count, min) => {
      const out = new Float32Array(Math.max(min, count));
      if (ptr && count > 0) out.set(new Float32Array(ex.memory.buffer, ptr, count));
      return out;
    };
    const copyU8 = (ptr, n) => (!ptr || n <= 0) ? new Uint8Array([255, 255, 255, 255]) : new Uint8Array(ex.memory.buffer, ptr, n).slice();
    const readDet = (h, forceAll) => {
      const tmp = ex.rt_alloc(32);
      const rings = [];
      for (let r = 0; r < DETAIL_RING_COUNT; r++) {
        if (!forceAll && ex.rt_scene_detail_dirty(h, r) === 0) continue;
        ex.rt_scene_detail_uv_rect(h, r, tmp);
        ex.rt_scene_detail_world_rect(h, r, tmp + 16);
        const uv = Array.from(new Float32Array(ex.memory.buffer, tmp, 4));
        const wr = Array.from(new Float32Array(ex.memory.buffer, tmp + 16, 4));
        const w = Math.max(1, ex.rt_scene_detail_w(h, r));
        const hh = Math.max(1, ex.rt_scene_detail_h(h, r));
        const dp = ex.rt_scene_detail_ptr(h, r);
        const data = (dp && uv[2] > 0) ? copyU8(dp, w * hh * 4) : new Uint8Array([255, 255, 255, 255]);
        ex.rt_scene_clear_detail_dirty(h, r);
        rings.push({ idx: r, w: uv[2] > 0 ? w : 1, h: uv[2] > 0 ? hh : 1, data, uvRect: uv, worldRect: wr });
      }
      ex.rt_free(tmp);
      return {
        rings,
        detailMatIndex: ex.rt_scene_detail_mat_index(h),
        detailLodTier: ex.rt_scene_detail_lod_tier(h),
        detailResCurrent: ex.rt_scene_detail_res_current(h)
      };
    };

    if (cmd === "loadRtp" || cmd === "loadRtb") {
      const t0 = performance.now();
      const bytes = new Uint8Array(msg.buf);
      const p = ex.rt_alloc(bytes.length);
      u8().set(bytes, p);
      const h = (cmd === "loadRtp")
        ? ex.rt_load_rtp(p, bytes.length, msg.groundRes | 0, msg.triBudget | 0)
        : ex.rt_load_rtb(p, bytes.length, msg.groundRes | 0);
      ex.rt_free(p);
      if (!h) throw new Error(readErr());
      const mp = ex.rt_alloc(80);
      ex.rt_scene_get_meta(h, mp);
      const m = Array.from(new Float32Array(ex.memory.buffer, mp, 20));
      ex.rt_free(mp);
      const sphereCount = ex.rt_scene_sphere_count(h), matCount = ex.rt_scene_mat_count(h);
      const triCount = ex.rt_scene_tri_count(h), bvhCount = ex.rt_scene_bvh_count(h), instCount = ex.rt_scene_inst_count(h);
      const aw = Math.max(1, ex.rt_scene_atlas_w(h)), ah = Math.max(1, ex.rt_scene_atlas_h(h));
      const det = readDet(h, true);
      return {
        wasmHandle: h, elapsedMs: performance.now() - t0,
        cam: { target: [m[0], m[1], m[2]], yaw: m[3], pitch: m[4], distance: m[5], fov: m[6] },
        sky: m[7], roughness: m[8], sun: [m[9], m[10], m[11]], haze: m[12], sunDirect: m[13],
        groundMatIndex: Math.round(m[14]), hasBlueprint: m[19] > 0.5,
        signAtlasY0: ex.rt_scene_sign_atlas_y0(h),
        signMatBase: ex.rt_scene_sign_mat_base(h),
        signCantileverRoot: ex.rt_scene_sign_cantilever_root(h),
        signPoleRoot: ex.rt_scene_sign_pole_root(h),
        detailMatIndex: det.detailMatIndex, detailLodTier: det.detailLodTier, detailResCurrent: det.detailResCurrent,
        detailUpdates: det.rings,
        prepacked: {
          spheres: copyF32(ex.rt_scene_spheres_ptr(h), sphereCount * 12, 12), sphereCount,
          triGeom: copyF32(ex.rt_scene_tri_geom_ptr(h), triCount * 12, 12),
          triShade: copyF32(ex.rt_scene_tri_shade_ptr(h), triCount * 16, 16),
          triCount,
          bvh: copyF32(ex.rt_scene_bvh_ptr(h), bvhCount * 8, 8), bvhCount,
          mats: copyF32(ex.rt_scene_mats_ptr(h), matCount * 16, 16), matCount,
          instances: copyF32(ex.rt_scene_insts_ptr(h), instCount * 8, 8), instCount,
          tlasRoot: ex.rt_scene_tlas_root(h),
          atlas: { w: aw, h: ah, data: copyU8(ex.rt_scene_atlas_ptr(h), aw * ah * 4) }
        }
      };
    }
    if (cmd === "stepLod") {
      const h = msg.handle | 0;
      ex.rt_scene_set_camera(h, msg.tx, msg.ty, msg.tz, msg.yaw, msg.pitch, msg.dist, msg.fov);
      const t0 = performance.now();
      const changed = ex.rt_scene_step_lod(h, msg.triBudget | 0, msg.force ? 1 : 0);
      if (!changed) return { wasmHandle: h, changed: false, elapsedMs: 0 };
      const triCount = ex.rt_scene_tri_count(h), bvhCount = ex.rt_scene_bvh_count(h), instCount = ex.rt_scene_inst_count(h);
      return {
        wasmHandle: h, changed: true, elapsedMs: performance.now() - t0,
        triGeom: copyF32(ex.rt_scene_tri_geom_ptr(h), triCount * 12, 12),
        triShade: copyF32(ex.rt_scene_tri_shade_ptr(h), triCount * 16, 16),
        triCount,
        bvh: copyF32(ex.rt_scene_bvh_ptr(h), bvhCount * 8, 8), bvhCount,
        instances: copyF32(ex.rt_scene_insts_ptr(h), instCount * 8, 8), instCount,
        tlasRoot: ex.rt_scene_tlas_root(h),
        signCantileverRoot: ex.rt_scene_sign_cantilever_root(h),
        signPoleRoot: ex.rt_scene_sign_pole_root(h)
      };
    }
    if (cmd === "stepGround") {
      const h = msg.handle | 0;
      ex.rt_scene_set_camera(h, msg.tx, msg.ty, msg.tz, msg.yaw, msg.pitch, msg.dist, msg.fov);
      const t0 = performance.now();
      const changed = ex.rt_scene_step_ground_detail(h, msg.draftOnly ? 1 : 0, msg.maxRes | 0, msg.allRings ? 1 : 0);
      if (!changed) return { wasmHandle: h, changed: false, elapsedMs: 0 };
      const det = readDet(h, false);
      return {
        wasmHandle: h, changed: true, elapsedMs: performance.now() - t0,
        detailMatIndex: det.detailMatIndex, detailLodTier: det.detailLodTier, detailResCurrent: det.detailResCurrent,
        detailUpdates: det.rings
      };
    }
    if (cmd === "pickRay") {
      const p = ex.rt_alloc(28);
      const ok = ex.rt_scene_pick_ray(
        msg.handle | 0, msg.sx, msg.sy,
        msg.tx, msg.ty, msg.tz, msg.yaw, msg.pitch, msg.dist, msg.fov,
        msg.vpLeft, msg.vpTop, msg.vpW, msg.vpH, p
      );
      const out = new Float32Array(ex.memory.buffer, p, 7);
      const res = {
        hit: ok > 0, isGround: ok === 1 && out[0] > 0.5,
        x: out[1], y: out[2], z: out[3], t: out[4],
        objId: Math.round(out[5]) >>> 0, isInst: out[6] > 0.5, obb: null
      };
      ex.rt_free(p);
      if (ok === 2 && res.objId > 0 && ex.rt_scene_building_obb_by_id) {
        const op = ex.rt_alloc(32);
        if (op) {
          if (ex.rt_scene_building_obb_by_id(msg.handle | 0, res.objId >>> 0, op)) {
            const ov = new Float32Array(ex.memory.buffer, op, 8);
            res.obb = [ov[0], ov[1], ov[2], ov[3], ov[4], ov[5], ov[6], ov[7]];
          }
          ex.rt_free(op);
        }
      }
      return res;
    }
    if (cmd === "driveFlip") {
      const ok = ex.rt_drive_flip(msg.handle | 0, msg.camMode | 0, msg.orbitYaw || 0, msg.orbitPitch || 0.24);
      if (!ok) return null;
      const triCount = ex.rt_drive_dyn_tri_count() >>> 0;
      const bvhCount = ex.rt_drive_dyn_bvh_count() >>> 0;
      const matCount = ex.rt_drive_dyn_mat_count() >>> 0;
      const telPtr = ex.rt_drive_telemetry_ptr() >>> 0;
      return {
        triCount, bvhCount, matCount,
        telemetry: new Float32Array(ex.memory.buffer.slice(telPtr, telPtr + 32 * 4)),
        geom: new Float32Array(ex.memory.buffer.slice(ex.rt_drive_dyn_geom_ptr() >>> 0, (ex.rt_drive_dyn_geom_ptr() >>> 0) + triCount * 48)),
        shade: new Float32Array(ex.memory.buffer.slice(ex.rt_drive_dyn_shade_ptr() >>> 0, (ex.rt_drive_dyn_shade_ptr() >>> 0) + triCount * 64)),
        bvh: new Float32Array(ex.memory.buffer.slice(ex.rt_drive_dyn_bvh_ptr() >>> 0, (ex.rt_drive_dyn_bvh_ptr() >>> 0) + bvhCount * 32)),
        mats: new Float32Array(ex.memory.buffer.slice(ex.rt_drive_dyn_mats_ptr() >>> 0, (ex.rt_drive_dyn_mats_ptr() >>> 0) + matCount * 64))
      };
    }
    if (cmd === "setRoughness") { ex.rt_scene_set_roughness(msg.handle | 0, msg.roughness); return true; }
    if (cmd === "destroy") { ex.rt_scene_destroy(msg.handle | 0); return true; }
    return null;
  }

  async function initWasmCore() {
    if (rtWasmInitPromise) return rtWasmInitPromise;
    rtWasmInitPromise = (async () => {
      const t0 = performance.now();
      const compressed = decodeB64ToBytes(RT_WASM_ZLIB_B64);
      let rawBuf;
      if (typeof DecompressionStream !== "undefined") {
        const ds = new DecompressionStream("deflate");
        const stream = new Blob([compressed]).stream().pipeThrough(ds);
        rawBuf = await new Response(stream).arrayBuffer();
      } else {
        throw new Error("DecompressionStream unavailable for WASM bootstrap");
      }
      const mod = await WebAssembly.compile(rawBuf);
      const inst = await WebAssembly.instantiate(mod, makeMainWasi(() => rtWasmExports));
      rtWasmExports = inst.exports;
      if (rtWasmExports._initialize) rtWasmExports._initialize();
      rtWasmStats.compileMs = performance.now() - t0;

      if (typeof Worker !== "undefined" && typeof Blob !== "undefined") {
        try {
          const wt0 = performance.now();
          const workerCode = `(${rtWasmWorkerMain.toString()})();`;
          const blobUrl = URL.createObjectURL(new Blob([workerCode], { type: "application/javascript" }));
          const worker = new Worker(blobUrl);
          worker.onmessage = (ev) => {
            const { id, ok, result, error } = ev.data;
            const p = rtWasmWorkerPending.get(id);
            if (!p) return;
            rtWasmWorkerPending.delete(id);
            if (ok) p.resolve(result);
            else p.reject(new Error(error || "WASM worker error"));
          };
          worker.onerror = (err) => {
            console.warn("[wasm-worker] fallback to main thread:", err.message || err);
            rtWasmStats.workerActive = false;
          };
          rtWasmWorker = worker;
          await workerCall("init", { module: mod });
          URL.revokeObjectURL(blobUrl);
          rtWasmStats.workerActive = true;
          rtWasmStats.workerInitMs = performance.now() - wt0;
        } catch (err) {
          console.warn("[wasm] Worker init skipped, using main thread:", err);
          rtWasmWorker = null;
          rtWasmStats.workerActive = false;
        }
      }
      return rtWasmStats;
    })();
    return rtWasmInitPromise;
  }

  async function wasmDispatchScene(cmd, msg, xfer) {
    await initWasmCore();
    if (rtWasmWorker && rtWasmStats.workerActive) return workerCall(cmd, msg, xfer);
    return execLocalWasmScene(cmd, msg);
  }

  function formatWasmSceneObject(res, name, sourceKind, sourceBuf) {
    const rings = createEmptyDetailRings();
    applyDetailUpdatesToArray(rings, res.detailUpdates);
    const out = {
      name,
      cam: res.cam,
      sky: res.sky,
      roughness: res.roughness,
      sun: res.sun,
      haze: res.haze,
      sunDirect: res.sunDirect,
      wasmHandle: res.wasmHandle,
      hasBlueprint: !!res.hasBlueprint,
      groundMatIndex: res.groundMatIndex,
      signAtlasY0: (typeof res.signAtlasY0 === "number") ? res.signAtlasY0 : -1,
      signMatBase: (typeof res.signMatBase === "number") ? res.signMatBase : -1,
      signCantileverRoot: (typeof res.signCantileverRoot === "number") ? res.signCantileverRoot : -1,
      signPoleRoot: (typeof res.signPoleRoot === "number") ? res.signPoleRoot : -1,
      detailMatIndex: res.detailMatIndex,
      detailLodTier: res.detailLodTier,
      detailResCurrent: res.detailResCurrent,
      detailRings: rings,
      prepacked: res.prepacked
    };
    if (sourceKind === "rtp") out.rtpBuf = sourceBuf;
    else if (sourceKind === "rtb") out.rtbBuf = sourceBuf;
    return out;
  }

  async function wasmLoadRtp(arrayBuf, name = "RTP Scene", groundRes = 1024, triBudget = 1050000) {
    const copyForWorker = arrayBuf.slice(0);
    const res = await wasmDispatchScene(
      "loadRtp",
      { buf: copyForWorker, groundRes, triBudget },
      rtWasmStats.workerActive ? [copyForWorker] : []
    );
    rtWasmStats.lastLoadMs = res.elapsedMs || 0;
    return formatWasmSceneObject(res, name, "rtp", arrayBuf);
  }

  async function wasmLoadRtb(arrayBuf, name = "RTB Scene", groundRes = 2048) {
    const copyForWorker = arrayBuf.slice(0);
    const res = await wasmDispatchScene(
      "loadRtb",
      { buf: copyForWorker, groundRes },
      rtWasmStats.workerActive ? [copyForWorker] : []
    );
    rtWasmStats.lastLoadMs = res.elapsedMs || 0;
    return formatWasmSceneObject(res, name, "rtb", arrayBuf);
  }

  function wasmStepLod(st, navigating, idleMs, force = false) {
    if (!st.wasmHandle || !st.hasBlueprint || rtLodInFlight) return null;
    if (!force && (navigating || idleMs < 250)) return null;
    const handle = st.wasmHandle;
    rtLodInFlight = true;
    return wasmDispatchScene("stepLod", {
      handle,
      tx: st.target[0], ty: st.target[1], tz: st.target[2],
      yaw: st.yaw, pitch: st.pitch, dist: st.distance, fov: st.fov,
      triBudget: st.triBudget || 1050000,
      force: !!force
    }).then((res) => {
      if (!res || !res.changed || st.wasmHandle !== handle) return false;
      rtWasmStats.lastLodMs = res.elapsedMs || 0;
      st.triGeom = res.triGeom;
      st.triShade = res.triShade;
      st.tris = new Float32Array(28);
      st.triCount = res.triCount;
      st.bvh = res.bvh;
      st.bvhCount = res.bvhCount;
      st.instances = res.instances;
      st.instCount = res.instCount;
      st.tlasRoot = res.tlasRoot;
      if (typeof res.signCantileverRoot === "number") st.signCantileverRoot = res.signCantileverRoot;
      if (typeof res.signPoleRoot === "number") st.signPoleRoot = res.signPoleRoot;
      if (typeof rtUpdateStreetSigns === "function") rtUpdateStreetSigns();
      st.geoDirty = true;
      st.frame = 0;
      st.sceneResetSeq++;
      st.lodRebuildCount = (st.lodRebuildCount || 0) + 1;
      return true;
    }).catch((err) => {
      console.warn("[wasm] stepLod failed:", err);
      return false;
    }).finally(() => {
      rtLodInFlight = false;
    });
  }

  function isWasmLodBusy() { return rtLodInFlight; }
  function isWasmGroundBusy() { return rtGroundInFlight; }

  function wasmStepGroundDetail(st, navigating, idleMs, allRings = false) {
    if (!st.wasmHandle || st.groundMatIndex < 0 || rtGroundInFlight) return null;
    const wantDraft = !allRings && (navigating || st.detailMatIndex < 0);
    if (!allRings && !wantDraft && idleMs < 180) return null;
    const handle = st.wasmHandle;
    rtGroundInFlight = true;
    return wasmDispatchScene("stepGround", {
      handle,
      tx: st.target[0], ty: st.target[1], tz: st.target[2],
      yaw: st.yaw, pitch: st.pitch, dist: st.distance, fov: st.fov,
      draftOnly: wantDraft,
      maxRes: 2048,
      allRings: !!allRings
    }).then((res) => {
      if (!res || !res.changed || st.wasmHandle !== handle) return false;
      rtWasmStats.lastGroundMs = res.elapsedMs || 0;
      applyDetailUpdatesToArray(st.detailRings, res.detailUpdates);
      st.detailMatIndex = res.detailMatIndex;
      st.detailLodTier = res.detailLodTier;
      st.detailResCurrent = res.detailResCurrent;
      if (typeof rtSyncRoadTextureOverlay === "function") rtSyncRoadTextureOverlay(false);
      st.frame = 0;
      return true;
    }).catch((err) => {
      console.warn("[wasm] stepGroundDetail failed:", err);
      return false;
    }).finally(() => {
      rtGroundInFlight = false;
    });
  }

  function wasmPickRay(st, sx, sy, rect) {
    if (!st.wasmHandle) return Promise.resolve({ hit: false, isGround: false, x: 0, y: 0, z: 0, t: 0, objId: 0, isInst: false, obb: null });
    return wasmDispatchScene("pickRay", {
      handle: st.wasmHandle,
      sx, sy,
      tx: st.target[0], ty: st.target[1], tz: st.target[2],
      yaw: st.yaw, pitch: st.pitch, dist: st.distance, fov: st.fov,
      vpLeft: rect.left, vpTop: rect.top, vpW: rect.width, vpH: rect.height
    });
  }

  function wasmSetRoughness(handle, roughness) {
    if (!handle) return;
    wasmDispatchScene("setRoughness", { handle, roughness }).catch(() => {});
  }

  function wasmDestroyScene(handle) {
    if (!handle) return;
    wasmDispatchScene("destroy", { handle }).catch(() => {});
  }

  function wasmDriveInit(st, worldScale, x, z, yaw) {
    if (!st.wasmHandle) return Promise.resolve(null);
    return wasmDispatchScene("driveInit", { handle: st.wasmHandle, worldScale, x, z, yaw });
  }

  function wasmDriveReset(st, x, z, yaw) {
    if (!st.wasmHandle) return Promise.resolve(null);
    return wasmDispatchScene("driveReset", { handle: st.wasmHandle, x, z, yaw });
  }

  function wasmDriveFlip(st, camMode, orbitYaw, orbitPitch) {
    if (!st.wasmHandle) return Promise.resolve(null);
    return wasmDispatchScene("driveFlip", {
      handle: st.wasmHandle,
      camMode: camMode | 0,
      orbitYaw: orbitYaw || 0,
      orbitPitch: orbitPitch || 0.24
    });
  }

  function wasmDriveStep(st, dt, inp, camMode, orbitYaw, orbitPitch) {
    if (!st.wasmHandle) return Promise.resolve(null);
    return wasmDispatchScene("driveStep", {
      handle: st.wasmHandle,
      dt,
      throttle: inp.throttle,
      brake: inp.brake,
      steer: inp.steer,
      handbrake: !!inp.handbrake,
      camMode: camMode | 0,
      orbitYaw: orbitYaw || 0,
      orbitPitch: orbitPitch || 0.24
    });
  }
