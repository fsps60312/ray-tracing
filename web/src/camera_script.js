  // Generic JSON camera script engine (matches C++ src/scene/camera_script.cpp v1 schema).
  function rtWrapPi(a) {
    while (a > Math.PI) a -= Math.PI * 2;
    while (a < -Math.PI) a += Math.PI * 2;
    return a;
  }

  function rtApplyEase(u, ease) {
    const t = Math.max(0, Math.min(1, u));
    if (ease === "linear") return t;
    if (ease === "smoothstep" || ease === "ease_in_out") return t * t * (3 - 2 * t);
    if (ease === "ease_in") return t * t * t;
    if (ease === "ease_out") { const i = 1 - t; return 1 - i * i * i; }
    if (ease === "cut") return t >= 1 ? 1 : 0;
    return t * t * t * (t * (t * 6 - 15) + 10); // smootherstep
  }

  function rtCatmullScalar(p0, p1, p2, p3, t) {
    const t2 = t * t, t3 = t2 * t;
    return 0.5 * ((2 * p1) + (-p0 + p2) * t + (2 * p0 - 5 * p1 + 4 * p2 - p3) * t2 + (-p0 + 3 * p1 - 3 * p2 + p3) * t3);
  }

  function rtCatmullVec3(p0, p1, p2, p3, t) {
    return [
      rtCatmullScalar(p0[0], p1[0], p2[0], p3[0], t),
      rtCatmullScalar(p0[1], p1[1], p2[1], p3[1], t),
      rtCatmullScalar(p0[2], p1[2], p2[2], p3[2], t)
    ];
  }

  function rtLerpVec3(a, b, u) {
    return [a[0] + (b[0] - a[0]) * u, a[1] + (b[1] - a[1]) * u, a[2] + (b[2] - a[2]) * u];
  }

  function rtDistVec3(a, b) {
    return Math.hypot(b[0] - a[0], b[1] - a[1], b[2] - a[2]);
  }

  function rtCentripetalCatmullVec3(p0, p1, p2, p3, u) {
    const t0 = 0;
    const t1 = t0 + Math.max(Math.sqrt(rtDistVec3(p0, p1)), 1e-4);
    const t2 = t1 + Math.max(Math.sqrt(rtDistVec3(p1, p2)), 1e-4);
    const t3 = t2 + Math.max(Math.sqrt(rtDistVec3(p2, p3)), 1e-4);
    const uc = Math.max(0, Math.min(1, u));
    const t = t1 + (t2 - t1) * uc;
    const mix = (va, vb, ta, tb) => {
      const w0 = (tb - t) / (tb - ta), w1 = (t - ta) / (tb - ta);
      return [va[0] * w0 + vb[0] * w1, va[1] * w0 + vb[1] * w1, va[2] * w0 + vb[2] * w1];
    };
    const a1 = mix(p0, p1, t0, t1);
    const a2 = mix(p1, p2, t1, t2);
    const a3 = mix(p2, p3, t2, t3);
    const b1 = mix(a1, a2, t0, t2);
    const b2 = mix(a2, a3, t1, t3);
    return mix(b1, b2, t1, t2);
  }

  function rtEvalSplineVec3(p0, p1, p2, p3, u, mode) {
    if (mode === "linear") return rtLerpVec3(p1, p2, u);
    if (mode === "centripetal_catmull_rom") return rtCentripetalCatmullVec3(p0, p1, p2, p3, u);
    return rtCatmullVec3(p0, p1, p2, p3, u);
  }

  function rtEvalContinuousProgress(localT, moveDur, startEase, endEase) {
    if (moveDur <= 1e-6) return 1.0;
    const t = Math.max(0, Math.min(moveDur, localT));
    let ta = Math.max(0, startEase), tb = Math.max(0, endEase);
    if (ta + tb > moveDur) {
      const sc = moveDur / (ta + tb);
      ta *= sc; tb *= sc;
    }
    const totalInt = moveDur - 0.5 * ta - 0.5 * tb;
    if (totalInt <= 1e-6) return Math.max(0, Math.min(1, t / moveDur));
    let dist = 0;
    if (ta > 1e-6 && t < ta) {
      dist = 0.5 * t - (ta / (2 * Math.PI)) * Math.sin(Math.PI * t / ta);
    } else if (t <= moveDur - tb) {
      dist = 0.5 * ta + (t - ta);
    } else {
      const r = t - (moveDur - tb);
      dist = 0.5 * ta + (moveDur - ta - tb);
      if (tb > 1e-6) dist += 0.5 * r + (tb / (2 * Math.PI)) * Math.sin(Math.PI * r / tb);
    }
    return Math.max(0, Math.min(1, dist / totalInt));
  }

  function rtIsRunClosed(loop, runs, cps, run) {
    if (!loop || runs.length !== 1 || (run.cpEnd - run.cpStart) < 2) return false;
    return rtDistVec3(cps[run.cpStart].eye, cps[run.cpEnd].eye) < 1e-3;
  }

  function rtEvalRunEye(cps, run, segIdx, u, mode, closed) {
    const a = run.cpStart + segIdx, b = a + 1;
    const p1 = cps[a].eye, p2 = cps[b].eye;
    const p0 = (a === run.cpStart) ? (closed ? cps[run.cpEnd - 1].eye : [2 * p1[0] - p2[0], 2 * p1[1] - p2[1], 2 * p1[2] - p2[2]]) : cps[a - 1].eye;
    const p3 = (b === run.cpEnd) ? (closed ? cps[run.cpStart + 1].eye : [2 * p2[0] - p1[0], 2 * p2[1] - p1[1], 2 * p2[2]]) : cps[b + 1].eye;
    return rtEvalSplineVec3(p0, p1, p2, p3, u, mode);
  }

  function rtEvalRunTarget(cps, run, segIdx, u, mode, closed) {
    const a = run.cpStart + segIdx, b = a + 1;
    const p1 = cps[a].target, p2 = cps[b].target;
    let p0 = [2 * p1[0] - p2[0], 2 * p1[1] - p2[1], 2 * p1[2] - p2[2]];
    if (a > run.cpStart && cps[a - 1].hasTarget) p0 = cps[a - 1].target;
    else if (a === run.cpStart && closed && cps[run.cpEnd - 1].hasTarget) p0 = cps[run.cpEnd - 1].target;
    let p3 = [2 * p2[0] - p1[0], 2 * p2[1] - p1[1], 2 * p2[2] - p1[2]];
    if (b < run.cpEnd && cps[b + 1].hasTarget) p3 = cps[b + 1].target;
    else if (b === run.cpEnd && closed && cps[run.cpStart + 1].hasTarget) p3 = cps[run.cpStart + 1].target;
    return rtEvalSplineVec3(p0, p1, p2, p3, u, mode);
  }

  function rtSampleRunEyeAtS(run, targetS) {
    const smp = run.samples;
    if (!smp.length) return [0, 0, 0];
    if (smp.length === 1 || targetS <= 0) return smp[0].eye;
    if (targetS > run.totalS) {
      let dir = [0, 0, -1];
      for (let i = smp.length - 1; i >= 1; i--) {
        const dx = smp[i].eye[0] - smp[i - 1].eye[0];
        const dy = smp[i].eye[1] - smp[i - 1].eye[1];
        const dz = smp[i].eye[2] - smp[i - 1].eye[2];
        const len = Math.hypot(dx, dy, dz);
        if (len > 1e-4) { dir = [dx / len, dy / len, dz / len]; break; }
      }
      const rem = targetS - run.totalS;
      const last = smp[smp.length - 1].eye;
      return [last[0] + dir[0] * rem, last[1] + dir[1] * rem, last[2] + dir[2] * rem];
    }
    let lo = 0, hi = smp.length - 1;
    while (lo + 1 < hi) {
      const mid = (lo + hi) >> 1;
      if (smp[mid].s < targetS) lo = mid; else hi = mid;
    }
    const span = smp[hi].s - smp[lo].s;
    const alpha = span > 1e-6 ? Math.max(0, Math.min(1, (targetS - smp[lo].s) / span)) : 0;
    return rtLerpVec3(smp[lo].eye, smp[hi].eye, alpha);
  }

  function rtOrbitFromLookAt(eye, target, fov) {
    const dx = eye[0] - target[0], dy = eye[1] - target[1], dz = eye[2] - target[2];
    const dist = Math.max(0.05, Math.hypot(dx, dy, dz));
    return {
      target: target.slice(),
      yaw: Math.atan2(dx, dz),
      pitch: Math.asin(Math.max(-0.9999, Math.min(0.9999, dy / dist))),
      distance: dist,
      fov: Math.max(10, Math.min(120, fov))
    };
  }

  function rtEyeFromOrbit(target, yaw, pitch, dist) {
    const cp = Math.cos(pitch);
    return [
      target[0] + Math.sin(yaw) * cp * dist,
      target[1] + Math.sin(pitch) * dist,
      target[2] + Math.cos(yaw) * cp * dist
    ];
  }

  function parseCameraScript(obj) {
    if (!obj || typeof obj !== "object") {
      throw new Error("Camera script JSON must be an object.");
    }
    const presets = (obj.lighting_presets && typeof obj.lighting_presets === "object") ? obj.lighting_presets : {};
    const loop = obj.loop !== false;

    if (Array.isArray(obj.checkpoints)) {
      if (obj.checkpoints.length === 0) {
        throw new Error("Camera script 'checkpoints' must be a non-empty array.");
      }
      const interp = obj.interpolation === "linear" ? "linear"
        : (obj.interpolation === "catmull_rom" ? "catmull_rom" : "centripetal_catmull_rom");
      const pathDur = typeof obj.duration === "number" ? obj.duration : 0;
      const pathSpeed = typeof obj.speed === "number" ? obj.speed : 0;
      const startEase = Math.max(0, typeof obj.start_ease === "number" ? obj.start_ease : 0);
      const endEase = Math.max(0, typeof obj.end_ease === "number" ? obj.end_ease : 0);
      const defLookAhead = Math.max(0.1, typeof obj.look_ahead === "number" ? obj.look_ahead : 2.5);
      const defFov = Math.max(10, Math.min(120, typeof obj.fov === "number" ? obj.fov : 45));
      let defLookOff = [0, typeof obj.target_y_offset === "number" ? obj.target_y_offset : -0.05, 0];
      if (Array.isArray(obj.look_offset) && obj.look_offset.length >= 3) {
        defLookOff = [Number(obj.look_offset[0]), Number(obj.look_offset[1]), Number(obj.look_offset[2])];
      }

      const cps = [];
      let anyLighting = false;
      let prevSun = DEFAULT_SUN_DIR.slice(), prevSky = 1.0, prevSunDir = 0.0, prevHaze = 0.0, prevExp = 1.0;
      for (let i = 0; i < obj.checkpoints.length; i++) {
        const raw = obj.checkpoints[i];
        const rawEye = Array.isArray(raw && raw.eye) ? raw.eye : (Array.isArray(raw && raw.pos) ? raw.pos : null);
        if (!rawEye || rawEye.length < 3) {
          throw new Error(`Checkpoint ${i} requires eye (or pos) [x,y,z].`);
        }
        const eye = [Number(rawEye[0]), Number(rawEye[1]), Number(rawEye[2])];
        const hasTarget = Array.isArray(raw.target) && raw.target.length >= 3;
        const target = hasTarget ? [Number(raw.target[0]), Number(raw.target[1]), Number(raw.target[2])] : [0, 0, 0];
        const lookOffset = (Array.isArray(raw.look_offset) && raw.look_offset.length >= 3)
          ? [Number(raw.look_offset[0]), Number(raw.look_offset[1]), Number(raw.look_offset[2])]
          : defLookOff.slice();
        const lookAhead = Math.max(0.1, typeof raw.look_ahead === "number" ? raw.look_ahead : defLookAhead);
        const fov = Math.max(10, Math.min(120, typeof raw.fov === "number" ? raw.fov : defFov));
        const speedScale = Math.max(0.05, typeof raw.speed_scale === "number" ? raw.speed_scale : 1.0);
        const hold = Math.max(0, typeof raw.hold === "number" ? raw.hold : 0);
        const cut = Boolean(raw.cut);

        let cpLit = false;
        const lp = (typeof raw.lighting === "string" && presets[raw.lighting]) ? presets[raw.lighting] : null;
        if (lp) cpLit = true;
        const pick = (k, fallback) => (typeof raw[k] === "number") ? raw[k] : (lp && typeof lp[k] === "number" ? lp[k] : fallback);
        const rawSun = Array.isArray(raw.sun) ? raw.sun : (lp && Array.isArray(lp.sun) ? lp.sun : null);
        if (rawSun || typeof raw.sky === "number" || typeof raw.sun_direct === "number" || typeof raw.haze === "number" || typeof raw.exposure === "number") {
          cpLit = true;
        }
        let sun = prevSun, sky = prevSky, sunDirect = prevSunDir, haze = prevHaze, exposure = prevExp;
        if (cpLit || anyLighting) {
          anyLighting = true;
          if (rawSun) {
            const sv = [Number(rawSun[0]), Number(rawSun[1]), Number(rawSun[2])];
            const sl = Math.hypot(sv[0], sv[1], sv[2]);
            if (sl > 1e-8) sun = [sv[0] / sl, sv[1] / sl, sv[2] / sl];
          }
          sky = pick("sky", prevSky);
          sunDirect = pick("sun_direct", prevSunDir);
          haze = pick("haze", prevHaze);
          exposure = pick("exposure", prevExp);
          prevSun = sun; prevSky = sky; prevSunDir = sunDirect; prevHaze = haze; prevExp = exposure;
        }
        cps.push({ eye, hasTarget, target, lookOffset, lookAhead, fov, speedScale, hold, cut, hasLighting: cpLit || anyLighting, sun, sky, sunDirect, haze, exposure });
      }
      if (anyLighting) {
        const firstLit = cps.findIndex(k => k.hasLighting);
        if (firstLit > 0) {
          const ref = cps[firstLit];
          for (let i = 0; i < firstLit; i++) {
            cps[i].hasLighting = true;
            cps[i].sun = ref.sun.slice();
            cps[i].sky = ref.sky;
            cps[i].sunDirect = ref.sunDirect;
            cps[i].haze = ref.haze;
            cps[i].exposure = ref.exposure;
          }
        }
      }

      const runs = [];
      if (cps.length >= 2) {
        let rStart = 0;
        for (let i = 1; i < cps.length; i++) {
          if (cps[i].cut) {
            if (i - 1 > rStart) runs.push({ cpStart: rStart, cpEnd: i - 1, tStart: 0, tEnd: 0, startEase, endEase, totalS: 0, totalWS: 0, samples: [] });
            rStart = i;
          } else if (cps[i].hold > 0 && i + 1 < cps.length) {
            runs.push({ cpStart: rStart, cpEnd: i, tStart: 0, tEnd: 0, startEase, endEase, totalS: 0, totalWS: 0, samples: [] });
            rStart = i;
          }
        }
        if (cps.length - 1 > rStart) {
          runs.push({ cpStart: rStart, cpEnd: cps.length - 1, tStart: 0, tEnd: 0, startEase, endEase, totalS: 0, totalWS: 0, samples: [] });
        }
      }

      const kSteps = 32;
      let sumWS = 0;
      for (const run of runs) {
        const closed = rtIsRunClosed(loop, runs, cps, run);
        const nseg = run.cpEnd - run.cpStart;
        let accS = 0, accWS = 0;
        let prevEye = cps[run.cpStart].eye;
        run.samples.push({ s: 0, wS: 0, segIdx: 0, u: 0, eye: prevEye });
        for (let seg = 0; seg < nseg; seg++) {
          const sa = cps[run.cpStart + seg].speedScale, sb = cps[run.cpStart + seg + 1].speedScale;
          for (let k = 1; k <= kSteps; k++) {
            const u = k / kSteps, uMid = (k - 0.5) / kSteps;
            const curEye = rtEvalRunEye(cps, run, seg, u, interp, closed);
            const ds = rtDistVec3(prevEye, curEye);
            const vLoc = Math.max(0.05, sa + (sb - sa) * uMid);
            accS += ds;
            accWS += ds / vLoc;
            run.samples.push({ s: accS, wS: accWS, segIdx: seg, u, eye: curEye });
            prevEye = curEye;
          }
        }
        run.totalS = Math.max(accS, 1e-5);
        run.totalWS = Math.max(accWS, 1e-5);
        sumWS += run.totalWS;
      }

      const totalHolds = cps.reduce((acc, c) => acc + c.hold, 0);
      const moveBudget = pathDur > 0 ? Math.max(0.01, pathDur - totalHolds) : 0;
      const cruiseSpd = pathSpeed > 0 ? pathSpeed : 1.0;
      let tCursor = cps[0].hold;
      for (let ri = 0; ri < runs.length; ri++) {
        const run = runs[ri];
        if (ri > 0 && cps[run.cpStart].cut) tCursor += cps[run.cpStart].hold;
        const rDur = (moveBudget > 0 && sumWS > 1e-6)
          ? (moveBudget * (run.totalWS / sumWS))
          : (run.totalWS / cruiseSpd + 0.5 * (run.startEase + run.endEase));
        run.tStart = tCursor;
        run.tEnd = tCursor + Math.max(0.01, rDur);
        tCursor = run.tEnd + cps[run.cpEnd].hold;
      }
      const duration = runs.length ? (runs[runs.length - 1].tEnd + cps[runs[runs.length - 1].cpEnd].hold) : cps[0].hold;
      return {
        name: typeof obj.name === "string" ? obj.name : "Continuous Camera Tour",
        preset: typeof obj.preset === "string" ? obj.preset : "",
        bounces: typeof obj.bounces === "number" ? Math.max(1, Math.min(12, Math.round(obj.bounces))) : 0,
        loop,
        interpolation: interp,
        isCheckpointPath: true,
        duration,
        checkpoints: cps,
        runs
      };
    }

    if (!Array.isArray(obj.keyframes) || obj.keyframes.length === 0) {
      throw new Error("Camera script JSON requires a non-empty 'keyframes' or 'checkpoints' array.");
    }
    const kfs = [];
    let anyLighting = false;
    let prevSun = DEFAULT_SUN_DIR.slice(), prevSky = 1.0, prevSunDir = 0.0, prevHaze = 0.0, prevExp = 1.0;

    for (let i = 0; i < obj.keyframes.length; i++) {
      const raw = obj.keyframes[i];
      if (!raw || typeof raw !== "object" || !raw.camera) {
        throw new Error(`Keyframe ${i} missing 'camera' object.`);
      }
      let tArrive = 0;
      if (i === 0) {
        tArrive = (typeof raw.t === "number") ? Math.max(0, raw.t) : 0;
      } else {
        const prevDepart = kfs[kfs.length - 1].tDepart;
        if (typeof raw.t === "number") tArrive = Math.max(prevDepart, raw.t);
        else if (typeof raw.duration === "number") tArrive = prevDepart + Math.max(0, raw.duration);
        else tArrive = prevDepart + 1.0;
      }
      const hold = (typeof raw.hold === "number") ? Math.max(0, raw.hold) : 0;
      const tDepart = tArrive + hold;
      const ease = raw.cut ? "cut" : (typeof raw.ease === "string" ? raw.ease : "smootherstep");
      const c = raw.camera;
      const fov = Math.max(10, Math.min(120, typeof c.fov === "number" ? c.fov : 45));
      let mode = "orbit", eye, target, yaw, pitch, distance;
      if (c.mode === "look_at") {
        mode = "look_at";
        if (!Array.isArray(c.eye) || !Array.isArray(c.target)) {
          throw new Error(`Keyframe ${i} look_at requires eye and target arrays.`);
        }
        eye = [Number(c.eye[0]), Number(c.eye[1]), Number(c.eye[2])];
        target = [Number(c.target[0]), Number(c.target[1]), Number(c.target[2])];
        const o = rtOrbitFromLookAt(eye, target, fov);
        yaw = o.yaw; pitch = o.pitch; distance = o.distance;
      } else {
        if (!Array.isArray(c.target)) throw new Error(`Keyframe ${i} orbit requires target array.`);
        target = [Number(c.target[0]), Number(c.target[1]), Number(c.target[2])];
        yaw = Number(c.yaw || 0);
        pitch = Math.max(-1.45, Math.min(1.45, Number(c.pitch || 0)));
        distance = Math.max(0.05, Number(c.distance || 6));
        eye = rtEyeFromOrbit(target, yaw, pitch, distance);
      }

      let kfLit = false;
      const lp = (typeof raw.lighting === "string" && presets[raw.lighting]) ? presets[raw.lighting] : null;
      if (lp) kfLit = true;
      const pick = (k, fallback) => (typeof raw[k] === "number") ? raw[k] : (lp && typeof lp[k] === "number" ? lp[k] : fallback);
      const rawSun = Array.isArray(raw.sun) ? raw.sun : (lp && Array.isArray(lp.sun) ? lp.sun : null);
      if (rawSun || typeof raw.sky === "number" || typeof raw.sun_direct === "number" || typeof raw.haze === "number" || typeof raw.exposure === "number") {
        kfLit = true;
      }
      let sun = prevSun, sky = prevSky, sunDirect = prevSunDir, haze = prevHaze, exposure = prevExp;
      if (kfLit || anyLighting) {
        anyLighting = true;
        if (rawSun) {
          const sv = [Number(rawSun[0]), Number(rawSun[1]), Number(rawSun[2])];
          const sl = Math.hypot(sv[0], sv[1], sv[2]);
          if (sl > 1e-8) sun = [sv[0] / sl, sv[1] / sl, sv[2] / sl];
        }
        sky = pick("sky", prevSky);
        sunDirect = pick("sun_direct", prevSunDir);
        haze = pick("haze", prevHaze);
        exposure = pick("exposure", prevExp);
        prevSun = sun; prevSky = sky; prevSunDir = sunDirect; prevHaze = haze; prevExp = exposure;
      }

      kfs.push({ tArrive, tDepart, mode, eye, target, yaw, pitch, distance, fov, ease, hasLighting: kfLit || anyLighting, sun, sky, sunDirect, haze, exposure });
    }

    if (anyLighting) {
      const firstLit = kfs.findIndex(k => k.hasLighting);
      if (firstLit > 0) {
        const ref = kfs[firstLit];
        for (let i = 0; i < firstLit; i++) {
          kfs[i].hasLighting = true;
          kfs[i].sun = ref.sun.slice();
          kfs[i].sky = ref.sky;
          kfs[i].sunDirect = ref.sunDirect;
          kfs[i].haze = ref.haze;
          kfs[i].exposure = ref.exposure;
        }
      }
    }

    return {
      name: typeof obj.name === "string" ? obj.name : "Camera Tour",
      preset: typeof obj.preset === "string" ? obj.preset : "",
      bounces: typeof obj.bounces === "number" ? Math.max(1, Math.min(12, Math.round(obj.bounces))) : 0,
      loop,
      interpolation: obj.interpolation === "linear" ? "linear" : (obj.interpolation === "centripetal_catmull_rom" ? "centripetal_catmull_rom" : "catmull_rom"),
      duration: kfs[kfs.length - 1].tDepart,
      keyframes: kfs
    };
  }

  function evaluateCameraScript(script, timeSec) {
    if (script.isCheckpointPath) {
      const cps = script.checkpoints, runs = script.runs;
      if (!cps || cps.length === 0) return null;
      const dur = script.duration;
      let t = timeSec;
      if (dur <= 1e-6 || runs.length === 0) {
        const cp = cps[cps.length - 1];
        const tgt = cp.hasTarget ? cp.target : [cp.eye[0] + cp.lookOffset[0], cp.eye[1] + cp.lookOffset[1], cp.eye[2] - cp.lookAhead + cp.lookOffset[2]];
        return Object.assign(rtOrbitFromLookAt(cp.eye, tgt, cp.fov), { hasLighting: cp.hasLighting, sun: cp.sun, sky: cp.sky, sunDirect: cp.sunDirect, haze: cp.haze, exposure: cp.exposure });
      }
      if (script.loop) {
        t = t % dur;
        if (t < 0) t += dur;
      } else {
        t = Math.max(0, Math.min(dur, t));
      }
      const evalRunAt = (run, localT) => {
        const progress = rtEvalContinuousProgress(localT, run.tEnd - run.tStart, run.startEase, run.endEase);
        const targetWS = progress * run.totalWS;
        const smp = run.samples;
        let segIdx = 0, u = 0, curS = 0;
        if (smp.length >= 2) {
          let lo = 0, hi = smp.length - 1;
          while (lo + 1 < hi) {
            const mid = (lo + hi) >> 1;
            if (smp[mid].wS < targetWS) lo = mid; else hi = mid;
          }
          const span = smp[hi].wS - smp[lo].wS;
          const alpha = span > 1e-6 ? Math.max(0, Math.min(1, (targetWS - smp[lo].wS) / span)) : 0;
          curS = smp[lo].s + (smp[hi].s - smp[lo].s) * alpha;
          segIdx = smp[hi].segIdx;
          u = (smp[lo].segIdx === smp[hi].segIdx)
            ? (smp[lo].u + (smp[hi].u - smp[lo].u) * alpha)
            : (smp[hi].u * alpha);
        }
        const closed = rtIsRunClosed(script.loop, runs, cps, run);
        const eye = rtEvalRunEye(cps, run, segIdx, u, script.interpolation, closed);
        const cpa = cps[run.cpStart + segIdx], cpb = cps[run.cpStart + segIdx + 1];
        const fov = Math.max(10, Math.min(120, cpa.fov + (cpb.fov - cpa.fov) * u));
        const lookAhead = Math.max(0.1, cpa.lookAhead + (cpb.lookAhead - cpa.lookAhead) * u);
        const lookOff = rtLerpVec3(cpa.lookOffset, cpb.lookOffset, u);
        const ahead = rtSampleRunEyeAtS(run, curS + lookAhead);
        const autoTarget = [ahead[0] + lookOff[0], ahead[1] + lookOff[1], ahead[2] + lookOff[2]];
        let target = autoTarget;
        if (cpa.hasTarget && cpb.hasTarget) {
          target = rtEvalRunTarget(cps, run, segIdx, u, script.interpolation, closed);
        } else if (cpa.hasTarget || cpb.hasTarget) {
          const sm = u * u * (3 - 2 * u);
          target = cpa.hasTarget ? rtLerpVec3(cpa.target, autoTarget, sm) : rtLerpVec3(autoTarget, cpb.target, sm);
        }
        const out = rtOrbitFromLookAt(eye, target, fov);
        out.hasLighting = cpa.hasLighting || cpb.hasLighting;
        if (out.hasLighting) {
          const la = cpa.hasLighting ? cpa : cpb, lb = cpb.hasLighting ? cpb : cpa;
          const bs = rtLerpVec3(la.sun, lb.sun, u);
          const bl = Math.hypot(bs[0], bs[1], bs[2]);
          out.sun = bl > 1e-8 ? [bs[0] / bl, bs[1] / bl, bs[2] / bl] : la.sun.slice();
          out.sky = Math.max(0, la.sky + (lb.sky - la.sky) * u);
          out.sunDirect = Math.max(0, la.sunDirect + (lb.sunDirect - la.sunDirect) * u);
          out.haze = Math.max(0, la.haze + (lb.haze - la.haze) * u);
          out.exposure = Math.max(0.05, la.exposure + (lb.exposure - la.exposure) * u);
        }
        return out;
      };
      for (let ri = 0; ri < runs.length; ri++) {
        const run = runs[ri];
        if (t < run.tStart) return evalRunAt(run, 0);
        if (t <= run.tEnd) return evalRunAt(run, t - run.tStart);
        if (t <= run.tEnd + cps[run.cpEnd].hold) return evalRunAt(run, run.tEnd - run.tStart);
      }
      const last = runs[runs.length - 1];
      return evalRunAt(last, last.tEnd - last.tStart);
    }

    const kfs = script.keyframes;
    if (!kfs || kfs.length === 0) return null;
    if (kfs.length === 1) return kfs[0];
    const dur = script.duration;
    let t = timeSec;
    if (dur <= 1e-6) return kfs[kfs.length - 1];
    if (script.loop) {
      t = t % dur;
      if (t < 0) t += dur;
    } else {
      t = Math.max(0, Math.min(dur, t));
    }
    if (t <= kfs[0].tDepart) return kfs[0];
    const n = kfs.length;
    for (let i = 0; i + 1 < n; i++) {
      const a = kfs[i], b = kfs[i + 1];
      if (i + 2 < n && kfs[i + 2].ease === "cut" && kfs[i + 2].tArrive <= t + 1e-5) {
        continue;
      }
      if (t <= b.tArrive) {
        if (b.ease === "cut") return (t < b.tArrive - 1e-6) ? a : b;
        const seg = b.tArrive - a.tDepart;
        if (seg <= 1e-6) return b;
        const u = rtApplyEase((t - a.tDepart) / seg, b.ease);
        const useSpline = script.interpolation !== "linear";
        const aHold = (a.tDepart - a.tArrive) > 1e-4;
        const bHold = (b.tDepart - b.tArrive) > 1e-4;
        const isoPrev = !useSpline || i === 0 || a.ease === "cut" || aHold;
        const isoNext = !useSpline || (i + 2 >= n) || b.ease === "cut" || bHold || kfs[i + 2].ease === "cut";
        const p0 = isoPrev ? a : kfs[i - 1];
        const p3 = isoNext ? b : kfs[i + 2];

        let target, yaw, pitch, distance, fov;
        if (a.mode === "orbit" && b.mode === "orbit") {
          const y1 = a.yaw, y2 = y1 + rtWrapPi(b.yaw - y1);
          const y0 = isoPrev ? y1 : y1 + rtWrapPi(p0.yaw - y1);
          const y3 = isoNext ? y2 : y2 + rtWrapPi(p3.yaw - y2);
          if (useSpline) {
            target = rtEvalSplineVec3(p0.target, a.target, b.target, p3.target, u, script.interpolation);
            yaw = rtCatmullScalar(y0, y1, y2, y3, u);
            pitch = Math.max(-1.45, Math.min(1.45, rtCatmullScalar(p0.pitch, a.pitch, b.pitch, p3.pitch, u)));
            distance = Math.max(0.05, rtCatmullScalar(p0.distance, a.distance, b.distance, p3.distance, u));
            fov = Math.max(10, Math.min(120, rtCatmullScalar(p0.fov, a.fov, b.fov, p3.fov, u)));
          } else {
            target = [a.target[0] + (b.target[0] - a.target[0]) * u, a.target[1] + (b.target[1] - a.target[1]) * u, a.target[2] + (b.target[2] - a.target[2]) * u];
            yaw = y1 + (y2 - y1) * u;
            pitch = Math.max(-1.45, Math.min(1.45, a.pitch + (b.pitch - a.pitch) * u));
            distance = Math.max(0.05, a.distance + (b.distance - a.distance) * u);
            fov = Math.max(10, Math.min(120, a.fov + (b.fov - a.fov) * u));
          }
        } else {
          const eye = rtEvalSplineVec3(p0.eye, a.eye, b.eye, p3.eye, u, script.interpolation);
          const tgt = rtEvalSplineVec3(p0.target, a.target, b.target, p3.target, u, script.interpolation);
          fov = useSpline ? rtCatmullScalar(p0.fov, a.fov, b.fov, p3.fov, u) : a.fov + (b.fov - a.fov) * u;
          const o = rtOrbitFromLookAt(eye, tgt, fov);
          target = o.target; yaw = o.yaw; pitch = o.pitch; distance = o.distance; fov = o.fov;
        }
        const out = { target, yaw, pitch, distance, fov, hasLighting: a.hasLighting || b.hasLighting };
        if (out.hasLighting) {
          const la = a.hasLighting ? a : b, lb = b.hasLighting ? b : a;
          const bs = [la.sun[0] + (lb.sun[0] - la.sun[0]) * u, la.sun[1] + (lb.sun[1] - la.sun[1]) * u, la.sun[2] + (lb.sun[2] - la.sun[2]) * u];
          const bl = Math.hypot(bs[0], bs[1], bs[2]);
          out.sun = bl > 1e-8 ? [bs[0] / bl, bs[1] / bl, bs[2] / bl] : la.sun.slice();
          out.sky = Math.max(0, la.sky + (lb.sky - la.sky) * u);
          out.sunDirect = Math.max(0, la.sunDirect + (lb.sunDirect - la.sunDirect) * u);
          out.haze = Math.max(0, la.haze + (lb.haze - la.haze) * u);
          out.exposure = Math.max(0.05, la.exposure + (lb.exposure - la.exposure) * u);
        }
        return out;
      }
      if (t <= b.tDepart) return b;
    }
    return kfs[n - 1];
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
    const r = (v, d = 6) => Number(Number(v).toFixed(d));
    const presetMap = {
      showcase: "showcase",
      cornell_orbs: "cornell_orbs",
      crystal_shrine: "crystal_shrine",
      taipei_city: "taipei_city",
      __real_taipei: "taipei_city"
    };
    const presetId = presetMap[state.sceneId] || "";
    const sunLen = Math.hypot(state.sunDir[0], state.sunDir[1], state.sunDir[2]) || 1;
    const sun = [r(state.sunDir[0] / sunLen), r(state.sunDir[1] / sunLen), r(state.sunDir[2] / sunLen)];
    const out = {
      version: 1,
      name: (presetId ? presetId : "custom") + " Snapshot"
    };
    if (presetId) out.preset = presetId;
    if (presetId === "taipei_city") {
      out.scene_file = "assets/taipei/taipei_city.rtp";
      out.fallback_scene_file = "assets/taipei/taipei_city.rtb";
    }
    out.fps = 24;
    out.width = canvas.width;
    out.height = canvas.height;
    out.spp = 64;
    out.bounces = Math.max(1, Math.min(12, state.bounces | 0));
    out.ground_res = 2048;
    out.tri_budget = Math.max(2000, (state.triBudget || 1850000) | 0);
    out.loop = false;
    out.interpolation = "catmull_rom";
    out.keyframes = [
      {
        t: 0.0,
        hold: 0.0,
        sun,
        sky: r(state.sky, 4),
        sun_direct: r(state.sunDirect, 4),
        haze: r(state.haze, 6),
        exposure: r(state.exposure, 4),
        camera: {
          mode: "orbit",
          target: [r(state.target[0]), r(state.target[1]), r(state.target[2])],
          yaw: r(state.yaw),
          pitch: r(state.pitch),
          distance: r(state.distance),
          fov: r(state.fov, 3)
        }
      }
    ];
    return JSON.stringify(out, null, 2) + "\n";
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
