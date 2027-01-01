  // RTG1 Decoder, C++-Parity Sub-Window Road Rasterizer & 3-Ring Nested Ground-Detail Clipmap
  const DETAIL_RING_COUNT = 3;
  const DETAIL_RING_SPECS = [
    { maxAlt: 0.80, halfWin: 1.5, draftRes: 512, fineRes: 2048, moveThresh: 0.60 },  // R0: Street (150 m radius)
    { maxAlt: 3.50, halfWin: 6.0, draftRes: 512, fineRes: 1536, moveThresh: 2.20 },  // R1: Boulevard (600 m radius)
    { maxAlt: 12.0, halfWin: 22.0, draftRes: 512, fineRes: 1024, moveThresh: 7.50 }  // R2: District (2.2 km radius)
  ];

  function createEmptyDetailRings() {
    const rings = [];
    for (let i = 0; i < DETAIL_RING_COUNT; i++) {
      rings.push({
        w: 1, h: 1,
        data: new Uint8Array([255, 255, 255, 255]),
        uvRect: [0, 0, 0, 0],
        resCurrent: 0,
        centerXZ: [1e9, 1e9],
        dirty: true
      });
    }
    return rings;
  }

  async function decodeRtgArrayBuffer(rtgBuf) {
    if (rtgBuf.byteLength < 64) throw new Error("RTG buffer too small");
    const dv = new DataView(rtgBuf);
    const magic = String.fromCharCode(dv.getUint8(0), dv.getUint8(1), dv.getUint8(2), dv.getUint8(3));
    if (magic !== "RTG1") throw new Error("Invalid RTG magic: " + magic);
    const version = dv.getUint32(4, true);
    if (version !== 1) throw new Error("Unsupported RTG version: " + version);
    const flags = dv.getUint32(8, true);
    const x0 = dv.getFloat32(16, true), x1 = dv.getFloat32(20, true);
    const z0 = dv.getFloat32(24, true), z1 = dv.getFloat32(28, true);
    const dnx = dv.getUint32(32, true), dnz = dv.getUint32(36, true);
    const parkCount = dv.getUint32(40, true), riverCount = dv.getUint32(44, true);
    const roadCount = dv.getUint32(48, true), totalPts = dv.getUint32(52, true);

    let payloadBuf;
    if ((flags & 1) !== 0) {
      if (typeof DecompressionStream === "undefined") throw new Error("DecompressionStream unavailable");
      const ds = new DecompressionStream("deflate");
      const stream = new Blob([new Uint8Array(rtgBuf, 64)]).stream().pipeThrough(ds);
      payloadBuf = await new Response(stream).arrayBuffer();
    } else {
      payloadBuf = rtgBuf.slice(64);
    }

    const pdv = new DataView(payloadBuf);
    let po = 0;
    const demCells = dnx * dnz;
    const demDm = new Uint16Array(payloadBuf, po, demCells);
    po += demCells * 2;
    const parksOff = po; po += parkCount * 8;
    const riversOff = po; po += riverCount * 12;
    const roadsOff = po; po += roadCount * 12;
    const ptsQ = new Uint16Array(payloadBuf, po, totalPts * 2);

    let hasOsmBikeways = false;
    for (let i = 0; i < roadCount; i++) {
      if (pdv.getUint8(roadsOff + i * 12 + 6) === 8) { hasOsmBikeways = true; break; }
    }
    return {
      x0, x1, z0, z1, dnx, dnz,
      parkCount, riverCount, roadCount, totalPts,
      demDm, parksOff, riversOff, roadsOff, pdv, ptsQ,
      hasOsmBikeways
    };
  }

  function sampleRtgDemY(decoded, x, z) {
    if (!decoded || decoded.dnx < 2 || decoded.dnz < 2) return 0.0;
    const spanX = decoded.x1 - decoded.x0, spanZ = decoded.z1 - decoded.z0;
    if (spanX <= 0 || spanZ <= 0) return 0.0;
    const fx = Math.max(0, Math.min(1, (x - decoded.x0) / spanX)) * (decoded.dnx - 1);
    const fz = Math.max(0, Math.min(1, (z - decoded.z0) / spanZ)) * (decoded.dnz - 1);
    const i0 = Math.max(0, Math.min(decoded.dnx - 2, fx | 0));
    const j0 = Math.max(0, Math.min(decoded.dnz - 2, fz | 0));
    const tx = fx - i0, tz = fz - j0;
    const dnx = decoded.dnx, dm = decoded.demDm;
    const h00 = dm[j0 * dnx + i0] * 0.001;
    const h10 = dm[j0 * dnx + i0 + 1] * 0.001;
    const h01 = dm[(j0 + 1) * dnx + i0] * 0.001;
    const h11 = dm[(j0 + 1) * dnx + i0 + 1] * 0.001;
    return (h00 * (1 - tx) + h10 * tx) * (1 - tz) + (h01 * (1 - tx) + h11 * tx) * tz;
  }

  function rtgSmoothNoise2(x, y) {
    const hash2 = (ix, iy) => {
      let n = (Math.imul(ix, 374761393) + Math.imul(iy, 668265263)) >>> 0;
      n = Math.imul((n ^ (n >>> 13)) >>> 0, 1274126177) >>> 0;
      return ((n ^ (n >>> 16)) & 0xFFFF) / 65535.0;
    };
    const fx = Math.floor(x), fy = Math.floor(y);
    const tx = x - fx, ty = y - fy;
    const ux = tx * tx * (3 - 2 * tx), uy = ty * ty * (3 - 2 * ty);
    const a = hash2(fx, fy), b = hash2(fx + 1, fy);
    const c = hash2(fx, fy + 1), d = hash2(fx + 1, fy + 1);
    return (a * (1 - ux) + b * ux) * (1 - uy) + (c * (1 - ux) + d * ux) * uy;
  }

  function subdivideRoad2D(pts, targetDeg = 3.5, maxSubdiv = 6) {
    const n = pts.length;
    if (n < 3) return pts;
    const bend = new Float32Array(n);
    const brk = new Uint8Array(n);
    brk[0] = 1; brk[n - 1] = 1;
    for (let i = 1; i + 1 < n; i++) {
      const dx0 = pts[i][0] - pts[i - 1][0], dz0 = pts[i][1] - pts[i - 1][1];
      const dx1 = pts[i + 1][0] - pts[i][0], dz1 = pts[i + 1][1] - pts[i][1];
      const l0 = Math.hypot(dx0, dz0), l1 = Math.hypot(dx1, dz1);
      if (l0 < 1e-5 || l1 < 1e-5) { brk[i] = 1; continue; }
      const c = Math.max(-1, Math.min(1, (dx0 * dx1 + dz0 * dz1) / (l0 * l1)));
      if (c < 0.31) { brk[i] = 1; continue; }
      bend[i] = Math.acos(c) * (180.0 / Math.PI);
    }
    const lerpp = (a, b, ta, tb, tv) => {
      const d = tb - ta;
      if (d < 1e-6) return a;
      const u = (tv - ta) / d;
      return [a[0] + (b[0] - a[0]) * u, a[1] + (b[1] - a[1]) * u];
    };
    const out = [pts[0]];
    for (let i = 0; i + 1 < n; i++) {
      const segTurn = Math.max(brk[i] ? 0 : bend[i], brk[i + 1] ? 0 : bend[i + 1]);
      if (segTurn < 2.5) { out.push(pts[i + 1]); continue; }
      const steps = Math.max(2, Math.min(maxSubdiv, Math.ceil(segTurn / targetDeg)));
      const p1 = pts[i], p2 = pts[i + 1];
      const mp = (i === 0 || brk[i] !== 0);
      const mn = (i + 2 >= n || brk[i + 1] !== 0);
      const p0 = mp ? [p1[0] - (p2[0] - p1[0]), p1[1] - (p2[1] - p1[1])] : pts[i - 1];
      const p3 = mn ? [p2[0] + (p2[0] - p1[0]), p2[1] + (p2[1] - p1[1])] : pts[i + 2];
      const d1 = Math.max(1e-4, Math.hypot(p2[0] - p1[0], p2[1] - p1[1]));
      const d0 = mp ? d1 : Math.max(1e-4, Math.hypot(p1[0] - p0[0], p1[1] - p0[1]));
      const d2 = mn ? d1 : Math.max(1e-4, Math.hypot(p3[0] - p2[0], p3[1] - p2[1]));
      const t0 = 0, t1 = Math.sqrt(d0), t2 = t1 + Math.sqrt(d1), t3 = t2 + Math.sqrt(d2);
      for (let k = 1; k < steps; k++) {
        const tv = t1 + (t2 - t1) * (k / steps);
        const a1 = lerpp(p0, p1, t0, t1, tv);
        const a2 = lerpp(p1, p2, t1, t2, tv);
        const a3 = lerpp(p2, p3, t2, t3, tv);
        out.push(lerpp(lerpp(a1, a2, t0, t2, tv), lerpp(a2, a3, t1, t3, tv), t1, t2, tv));
      }
      out.push(p2);
    }
    return out;
  }

  function clusterLocalArms(arms) {
    const out = [];
    for (const a of arms) {
      let merged = false;
      for (const b of out) {
        let da = Math.abs(a.angle - b.angle);
        while (da > Math.PI) da = Math.abs(da - 2 * Math.PI);
        if (da < 0.42) {
          if (a.cls > b.cls || (a.cls === b.cls && a.widthM > b.widthM)) {
            b.angle = a.angle; b.cls = a.cls; b.widthM = a.widthM; b.oneway = a.oneway;
          }
          merged = true;
          break;
        }
      }
      if (!merged) out.push({ angle: a.angle, widthM: a.widthM, cls: a.cls, oneway: a.oneway });
    }
    return out;
  }

  function rasterizeRtgRegion(decoded, size, subX0, subX1, subZ0, subZ1) {
    const {
      x0: hx0, x1: hx1, z0: hz0, z1: hz1, dnx, dnz,
      parkCount, riverCount, roadCount, totalPts,
      demDm, parksOff, riversOff, roadsOff, pdv, ptsQ, hasOsmBikeways
    } = decoded;
    const sz = Math.max(256, Math.min(4096, size | 0));
    const hdrSpanX = hx1 - hx0, hdrSpanZ = hz1 - hz0;
    const subSpanX = Math.max(1e-4, subX1 - subX0), subSpanZ = Math.max(1e-4, subZ1 - subZ0);
    const pxPerWorldX = sz / subSpanX, pxPerWorldZ = sz / subSpanZ;
    const pxPerMeter = sz / (subSpanX * 100.0);
    const streetMode = pxPerMeter >= 0.45;
    const fineStreetMode = pxPerMeter >= 2.2;
    const minRoadCls = pxPerMeter >= 0.25 ? 0 : (pxPerMeter >= 0.14 ? 1 : 2);
    const invQ = 1.0 / 65535.0;

    const getWorld = (pi) => [
      hx0 + ptsQ[pi * 2] * invQ * hdrSpanX,
      hz0 + ptsQ[pi * 2 + 1] * invQ * hdrSpanZ
    ];
    const worldToPx = (wx, wz) => [
      (wx - subX0) * pxPerWorldX,
      (wz - subZ0) * pxPerWorldZ
    ];
    const segInView = (ax, az, bx, bz, pad) =>
      !(Math.max(ax, bx) < subX0 - pad || Math.min(ax, bx) > subX1 + pad ||
        Math.max(az, bz) < subZ0 - pad || Math.min(az, bz) > subZ1 + pad);

    // Pass 1: DEM terrain elevation/slope/NW hillshade + urban base on tight grid
    const gRes = Math.min(256, sz);
    const demCanvas = document.createElement("canvas");
    demCanvas.width = gRes; demCanvas.height = gRes;
    const dg = demCanvas.getContext("2d");
    const idata = dg.createImageData(gRes, gRes);
    const out = idata.data;
    const sstep = (e0, e1, v) => {
      const t = Math.max(0, Math.min(1, (v - e0) / Math.max(e1 - e0, 1e-6)));
      return t * t * (3 - 2 * t);
    };
    const sampleHm = (fx, fz) => {
      const u = Math.max(0, Math.min(1, fx)) * (dnx - 1);
      const v = Math.max(0, Math.min(1, fz)) * (dnz - 1);
      const i0 = Math.max(0, Math.min(dnx - 2, u | 0));
      const j0 = Math.max(0, Math.min(dnz - 2, v | 0));
      const tx = u - i0, tz = v - j0;
      const h00 = demDm[j0 * dnx + i0] * 0.1;
      const h10 = demDm[j0 * dnx + i0 + 1] * 0.1;
      const h01 = demDm[(j0 + 1) * dnx + i0] * 0.1;
      const h11 = demDm[(j0 + 1) * dnx + i0 + 1] * 0.1;
      return (h00 * (1 - tx) + h10 * tx) * (1 - tz) + (h01 * (1 - tx) + h11 * tx) * tz;
    };
    const eps = 1.0 / Math.max(dnx, 2);
    for (let j = 0; j < gRes; j++) {
      const z = subZ0 + ((j + 0.5) / gRes) * subSpanZ;
      const fz = (z - hz0) / hdrSpanZ;
      for (let i = 0; i < gRes; i++) {
        const x = subX0 + ((i + 0.5) / gRes) * subSpanX;
        const fx = (x - hx0) / hdrSpanX;
        const hM = sampleHm(fx, fz);
        const hx = sampleHm(fx + eps, fz) - sampleHm(fx - eps, fz);
        const hz = sampleHm(fx, fz + eps) - sampleHm(fx, fz - eps);
        const slope = Math.hypot(hx, hz) * 0.01;
        const nx = -hx * 0.015, ny = 1.0, nz = -hz * 0.015;
        const invNl = 1.0 / Math.sqrt(nx * nx + ny * ny + nz * nz);
        const shade = 0.80 + 0.28 * Math.max(0, (nx * -0.5 + ny * 0.72 + nz * 0.48) * invNl);

        let r = 146, g = 144, b = 139;
        if (fineStreetMode) {
          const n1 = (rtgSmoothNoise2(x * 75, z * 75) - 0.5) * 8;
          const n2 = (rtgSmoothNoise2(x * 260, z * 260) - 0.5) * 5;
          const jx = Math.abs(x * 50 - Math.floor(x * 50));
          const jz = Math.abs(z * 50 - Math.floor(z * 50));
          const jt = (jx < 0.025 || jz < 0.025) ? -7 : 0;
          const tone = 142 + n1 + n2 + jt;
          r = tone; g = tone - 1.5; b = tone - 5;
        } else if (pxPerMeter >= 0.45) {
          const tone = 142 + (rtgSmoothNoise2(x * 55, z * 55) - 0.5) * 6;
          r = tone; g = tone - 1.5; b = tone - 5;
        } else {
          const bx = x * 2.1 - Math.floor(x * 2.1);
          const bz = z * 2.1 - Math.floor(z * 2.1);
          if (Math.abs(bx - 0.5) > 0.44 || Math.abs(bz - 0.5) > 0.44) { r = 132; g = 131; b = 127; }
        }
        const tVeg = Math.max(sstep(18, 48, hM), sstep(0.08, 0.28, slope) * 0.92);
        const tMtn = sstep(55, 180, hM);
        const tPeak = sstep(420, 980, hM);
        r += (80 - r) * tVeg; g += (110 - g) * tVeg; b += (66 - b) * tVeg;
        r += (46 - r) * tMtn; g += (82 - g) * tMtn; b += (44 - b) * tMtn;
        r += (64 - r) * (tPeak * 0.55); g += (94 - g) * (tPeak * 0.55); b += (56 - b) * (tPeak * 0.55);
        if (tVeg > 0.15) {
          const can = 1 + tVeg * (0.11 * Math.sin(x * 1.9 + z * 1.3 + Math.cos(x * 0.7 - z * 0.9) * 1.8) + 0.06 * Math.sin(x * 5.3 - z * 4.7));
          r *= can; g *= can * 1.02; b *= can * 0.96;
        }
        const o = (j * gRes + i) * 4;
        out[o] = Math.max(0, Math.min(255, r * shade));
        out[o + 1] = Math.max(0, Math.min(255, g * shade));
        out[o + 2] = Math.max(0, Math.min(255, b * shade));
        out[o + 3] = 255;
      }
    }
    dg.putImageData(idata, 0, 0);

    const cv = document.createElement("canvas");
    cv.width = sz; cv.height = sz;
    const ctx = cv.getContext("2d");
    ctx.imageSmoothingEnabled = true;
    ctx.imageSmoothingQuality = "high";
    ctx.drawImage(demCanvas, 0, 0, sz, sz);
    ctx.lineCap = "round";
    ctx.lineJoin = "round";

    const tracePts = (pts, close = false) => {
      if (pts.length < 2) return;
      ctx.beginPath();
      const [fx, fy] = worldToPx(pts[0][0], pts[0][1]);
      ctx.moveTo(fx, fy);
      for (let i = 1; i < pts.length; i++) {
        const [px, py] = worldToPx(pts[i][0], pts[i][1]);
        ctx.lineTo(px, py);
      }
      if (close) ctx.closePath();
    };

    const drawOrientedRect = (mx, my, ux, uy, s0, s1, t0, t1, col) => {
      const nx = -uy, ny = ux;
      ctx.fillStyle = col;
      ctx.beginPath();
      ctx.moveTo(mx + ux * s0 + nx * t0, my + uy * s0 + ny * t0);
      ctx.lineTo(mx + ux * s1 + nx * t0, my + uy * s1 + ny * t0);
      ctx.lineTo(mx + ux * s1 + nx * t1, my + uy * s1 + ny * t1);
      ctx.lineTo(mx + ux * s0 + nx * t1, my + uy * s0 + ny * t1);
      ctx.closePath();
      ctx.fill();
    };

    // Pass 2a: Riverside park lawns
    for (let i = 0; i < riverCount; i++) {
      const o = riversOff + i * 12;
      const pOff = pdv.getUint32(o, true), pCnt = pdv.getUint32(o + 4, true), hw = pdv.getFloat32(o + 8, true);
      if (pCnt < 2 || pOff + pCnt > totalPts) continue;
      const pad = hw + 0.65;
      let any = false;
      const rpts = [];
      for (let k = 0; k < pCnt; k++) {
        const p = getWorld(pOff + k);
        rpts.push(p);
        if (k > 0 && segInView(rpts[k - 1][0], rpts[k - 1][1], p[0], p[1], pad)) any = true;
      }
      if (!any) continue;
      ctx.strokeStyle = "rgb(60, 90, 50)";
      ctx.lineWidth = (hw + 0.55) * 2 * pxPerWorldX;
      tracePts(rpts, false);
      ctx.stroke();

      if (!hasOsmBikeways) {
        const bikeOffPx = (hw + 0.48) * pxPerWorldX;
        const bikeLw = Math.max(1.5, 0.038 * pxPerWorldX);
        for (const side of [-1, 1]) {
          ctx.beginPath();
          for (let k = 0; k < rpts.length; k++) {
            const pA = rpts[Math.max(0, k - 1)], pB = rpts[Math.min(rpts.length - 1, k + 1)];
            const dx = (pB[0] - pA[0]) * pxPerWorldX, dy = (pB[1] - pA[1]) * pxPerWorldZ;
            const len = Math.hypot(dx, dy) || 1;
            const [cx, cy] = worldToPx(rpts[k][0], rpts[k][1]);
            const px = cx + (-dy / len) * bikeOffPx * side;
            const py = cy + (dx / len) * bikeOffPx * side;
            if (k === 0) ctx.moveTo(px, py); else ctx.lineTo(px, py);
          }
          ctx.strokeStyle = "rgba(138, 66, 56, 0.92)";
          ctx.lineWidth = bikeLw;
          ctx.stroke();
        }
      }
    }

    // Pass 2b: OSM park polygons culled to view
    ctx.fillStyle = "rgb(60, 90, 50)";
    for (let i = 0; i < parkCount; i++) {
      const o = parksOff + i * 8;
      const pOff = pdv.getUint32(o, true), pCnt = pdv.getUint32(o + 4, true);
      if (pCnt < 3 || pOff + pCnt > totalPts) continue;
      let bx0 = 1e9, bx1 = -1e9, bz0 = 1e9, bz1 = -1e9;
      const ppts = [];
      for (let k = 0; k < pCnt; k++) {
        const p = getWorld(pOff + k);
        ppts.push(p);
        if (p[0] < bx0) bx0 = p[0]; if (p[0] > bx1) bx1 = p[0];
        if (p[1] < bz0) bz0 = p[1]; if (p[1] > bz1) bz1 = p[1];
      }
      if (bx1 < subX0 || bx0 > subX1 || bz1 < subZ0 || bz0 > subZ1) continue;
      tracePts(ppts, true);
      ctx.fill();
    }

    // Gather visible roads by class (with Catmull-Rom smoothing in streetMode)
    const roadsByCls = Array.from({ length: 9 }, () => []);
    for (let i = 0; i < roadCount; i++) {
      const o = roadsOff + i * 12;
      const pOff = pdv.getUint32(o, true), pCnt = pdv.getUint16(o + 4, true);
      const cls = pdv.getUint8(o + 6), fl = pdv.getUint8(o + 7);
      const wM = pdv.getFloat32(o + 8, true);
      if (cls > 8 || pCnt < 2 || pOff + pCnt > totalPts) continue;
      if (cls < 7 && cls < minRoadCls) continue;
      if (streetMode && cls <= 6 && (fl & 1) !== 0) continue;
      const halfWM = cls === 8 ? Math.max(1.5, Math.min(2.4, wM * 0.5)) : Math.max(cls <= 1 ? 2.2 : 2.5, wM * 0.5);
      const swM = cls >= 4 ? 3.4 : (cls === 3 ? 2.4 : (cls === 2 ? 1.8 : 1.5));
      const padW = cls === 7 ? 2.6 : (halfWM + (fineStreetMode && cls >= 1 && cls <= 5 ? swM : 0) + 2.0) * 0.01;
      let any = false;
      const rawPts = [];
      for (let k = 0; k < pCnt; k++) {
        const p = getWorld(pOff + k);
        rawPts.push(p);
        if (k > 0 && segInView(rawPts[k - 1][0], rawPts[k - 1][1], p[0], p[1], padW)) any = true;
      }
      if (!any) continue;
      const usePts = (streetMode && cls !== 7 && rawPts.length >= 3) ? subdivideRoad2D(rawPts, 3.5, 6) : rawPts;
      const halfPx = Math.max(cls <= 1 ? 0.40 : (cls === 8 ? 0.45 : 0.55), halfWM * pxPerMeter);
      roadsByCls[cls].push({ pts: usePts, rawPts, halfWM, halfPx, swM, flags: fl, widthM: wM });
    }

    // Layer 3A0: Airport safety grass infield & parallel taxiway (cls == 7)
    for (const r of roadsByCls[7]) {
      for (let k = 0; k + 1 < r.pts.length; k++) {
        const [x0, y0] = worldToPx(r.pts[k][0], r.pts[k][1]);
        const [x1, y1] = worldToPx(r.pts[k + 1][0], r.pts[k + 1][1]);
        const dx = x1 - x0, dy = y1 - y0, len = Math.hypot(dx, dy);
        if (len < 1) continue;
        const ux = dx / len, uy = dy / len, mx = 0.5 * (x0 + x1), my = 0.5 * (y0 + y1), hs = 0.5 * len;
        drawOrientedRect(mx, my, ux, uy, -hs - 80 * pxPerMeter, hs + 80 * pxPerMeter, -165 * pxPerMeter, 165 * pxPerMeter, "rgba(66,102,54,0.96)");
        drawOrientedRect(mx, my, ux, uy, -hs, hs, 83 * pxPerMeter, 107 * pxPerMeter, "rgba(112,114,116,0.96)");
        drawOrientedRect(mx, my, ux, uy, -hs, hs, 94 * pxPerMeter, 96 * pxPerMeter, "rgba(224,180,46,0.92)");
      }
    }

    // Layer 3A1: Sidewalk paver aprons (fineStreetMode, cls 1..5)
    if (fineStreetMode) {
      ctx.strokeStyle = "rgb(156, 154, 148)";
      for (let cls = 1; cls <= 5; cls++) {
        for (const r of roadsByCls[cls]) {
          ctx.lineWidth = (r.halfPx + r.swM * pxPerMeter) * 2;
          tracePts(r.pts, false);
          ctx.stroke();
        }
      }
    }

    // Layer 3A2: Granite curb casing across non-bridge roads
    for (let cls = 1; cls <= 6; cls++) {
      if (!streetMode && cls === 1) continue;
      for (const r of roadsByCls[cls]) {
        if ((r.flags & 1) !== 0) continue;
        if (!streetMode && r.halfPx < 1.15) continue;
        if (streetMode && cls <= 5) {
          ctx.strokeStyle = "rgba(96, 96, 92, 0.96)";
          ctx.lineWidth = (r.halfPx + (cls === 1 ? 0.16 : 0.25) * pxPerMeter) * 2;
        } else {
          ctx.strokeStyle = "rgba(172, 170, 164, 0.88)";
          ctx.lineWidth = (r.halfPx + 0.65) * 2;
        }
        tracePts(r.pts, false);
        ctx.stroke();
      }
    }

    // Layer 3B: Asphalt carriageways (exact C++ kRoadRgb palette)
    const roadCols = [
      "rgb(126,124,120)", "rgb(116,115,112)", "rgb(104,104,105)", "rgb(94,95,98)",
      "rgb(88,90,94)", "rgb(84,86,90)", "rgb(86,84,80)", "rgb(74,77,82)"
    ];
    for (let cls = 0; cls <= 7; cls++) {
      ctx.strokeStyle = roadCols[cls];
      ctx.globalAlpha = (cls <= 1 && !streetMode) ? 0.72 : 0.98;
      for (const r of roadsByCls[cls]) {
        if (cls === 7) {
          for (let k = 0; k + 1 < r.pts.length; k++) {
            const [x0, y0] = worldToPx(r.pts[k][0], r.pts[k][1]);
            const [x1, y1] = worldToPx(r.pts[k + 1][0], r.pts[k + 1][1]);
            const dx = x1 - x0, dy = y1 - y0, len = Math.hypot(dx, dy);
            if (len < 1) continue;
            drawOrientedRect(0.5 * (x0 + x1), 0.5 * (y0 + y1), dx / len, dy / len, -0.5 * len, 0.5 * len, -r.halfPx, r.halfPx, roadCols[7]);
          }
        } else {
          ctx.lineWidth = Math.max(cls <= 1 ? 0.8 : 1.1, r.halfPx * 2);
          tracePts(r.pts, false);
          ctx.stroke();
        }
      }
    }
    ctx.globalAlpha = 1.0;

    // Helper: stroke offset parallel polyline
    const strokeOffset = (pts, offPx, widthPx, color, dash = null) => {
      if (pts.length < 2) return;
      ctx.strokeStyle = color;
      ctx.lineWidth = widthPx;
      if (dash) ctx.setLineDash(dash);
      ctx.beginPath();
      for (let k = 0; k < pts.length; k++) {
        const pA = pts[Math.max(0, k - 1)], pB = pts[Math.min(pts.length - 1, k + 1)];
        const dx = (pB[0] - pA[0]) * pxPerWorldX, dy = (pB[1] - pA[1]) * pxPerWorldZ;
        const len = Math.hypot(dx, dy) || 1;
        const [cx, cy] = worldToPx(pts[k][0], pts[k][1]);
        const px = cx + (-dy / len) * offPx, py = cy + (dx / len) * offPx;
        if (k === 0) ctx.moveTo(px, py); else ctx.lineTo(px, py);
      }
      ctx.stroke();
      if (dash) ctx.setLineDash([]);
    };

    // Layer 3C: Runway markings, red curbs, white shoulders, medians, double-yellow & dashed lane dividers
    for (let cls = 1; cls <= 7; cls++) {
      if (!streetMode && cls === 1) continue;
      for (const r of roadsByCls[cls]) {
        const hasMedian = (r.flags & 4) !== 0;
        const oneway = (r.flags & 2) !== 0;
        if (cls === 7) {
          for (let k = 0; k + 1 < r.pts.length; k++) {
            const [x0, y0] = worldToPx(r.pts[k][0], r.pts[k][1]);
            const [x1, y1] = worldToPx(r.pts[k + 1][0], r.pts[k + 1][1]);
            const dx = x1 - x0, dy = y1 - y0, len = Math.hypot(dx, dy);
            if (len < 1) continue;
            const ux = dx / len, uy = dy / len, mx = 0.5 * (x0 + x1), my = 0.5 * (y0 + y1), hs = 0.5 * len;
            const ew = Math.max(0.55, 0.65 * pxPerMeter);
            for (const side of [-1, 1]) {
              const et = side * (r.halfWM - 1.8) * pxPerMeter;
              drawOrientedRect(mx, my, ux, uy, -hs, hs, et - ew, et + ew, "rgba(238,238,232,0.95)");
            }
            const barHw = Math.max(0.45, 0.9 * pxPerMeter);
            for (const endS of [-1, 1]) {
              const sA = endS * (hs - 40 * pxPerMeter), sB = endS * (hs - 8 * pxPerMeter);
              for (let bi = 0; bi < 8; bi++) {
                const tc = (-0.78 + 1.56 * ((bi + 0.5) / 8)) * r.halfPx;
                drawOrientedRect(mx, my, ux, uy, Math.min(sA, sB), Math.max(sA, sB), tc - barHw, tc + barHw, "rgba(242,242,236,0.96)");
              }
              if (len > 700 * pxPerMeter) {
                const apA = endS * (hs - 305 * pxPerMeter), apB = endS * (hs - 255 * pxPerMeter);
                for (const side of [-1, 1]) {
                  const at = side * 11 * pxPerMeter;
                  drawOrientedRect(mx, my, ux, uy, Math.min(apA, apB), Math.max(apA, apB), at - 3 * pxPerMeter, at + 3 * pxPerMeter, "rgba(242,242,236,0.96)");
                }
              }
            }
            const trim = Math.min(hs * 0.25, 55 * pxPerMeter);
            ctx.setLineDash([Math.max(4, 24 * pxPerMeter), Math.max(3, 18 * pxPerMeter)]);
            ctx.strokeStyle = "rgba(238,238,232,0.95)";
            ctx.lineWidth = Math.max(1.1, 1.8 * pxPerMeter);
            ctx.beginPath();
            ctx.moveTo(x0 + ux * trim, y0 + uy * trim);
            ctx.lineTo(x1 - ux * trim, y1 - uy * trim);
            ctx.stroke();
            ctx.setLineDash([]);
          }
        } else if (streetMode) {
          const edgeW = Math.max(cls === 1 ? 1.0 : 1.1, (cls === 1 ? 0.15 : 0.18) * pxPerMeter);
          const edgeInset = cls === 1 ? 0.10 : 0.12;
          if (fineStreetMode || cls >= 2) {
            for (const side of [-1, 1]) {
              if (cls <= 5) {
                strokeOffset(r.pts, (r.halfWM - edgeInset) * pxPerMeter * side, edgeW, "rgba(196,44,40,0.90)");
              }
              if (fineStreetMode && cls >= 3) {
                strokeOffset(r.pts, (r.halfWM - 0.42) * pxPerMeter * side, Math.max(1.0, 0.14 * pxPerMeter), "rgba(232,232,226,0.88)");
              }
            }
          }
          if (cls === 1) continue;
          if (hasMedian && r.halfWM >= 8.5) {
            ctx.strokeStyle = "rgba(118,122,114,0.95)";
            ctx.lineWidth = Math.max(2.4, 1.3 * pxPerMeter);
            tracePts(r.pts, false); ctx.stroke();
            ctx.strokeStyle = "rgba(76,126,66,0.94)";
            ctx.lineWidth = Math.max(1.6, 0.84 * pxPerMeter);
            tracePts(r.pts, false); ctx.stroke();
          } else if (!oneway && cls >= 3) {
            const yOff = 0.14 * pxPerMeter, yW = Math.max(0.9, 0.12 * pxPerMeter);
            strokeOffset(r.pts, yOff, yW, "rgba(228,178,42,0.94)");
            strokeOffset(r.pts, -yOff, yW, "rgba(228,178,42,0.94)");
          }
          if (fineStreetMode) {
            const dash = [4.0 * pxPerMeter, 6.0 * pxPerMeter];
            const lw = Math.max(0.9, 0.13 * pxPerMeter);
            if (oneway && r.widthM >= 10.0) {
              for (const frac of [-0.33, 0.33]) strokeOffset(r.pts, r.halfWM * frac * pxPerMeter, lw, "rgba(232,232,226,0.88)", dash);
            } else if (!oneway && r.widthM >= 13.0) {
              for (const frac of [-0.5, 0.5]) strokeOffset(r.pts, r.halfWM * frac * pxPerMeter, lw, "rgba(232,232,226,0.88)", dash);
            }
          }
        } else if (cls >= 3) {
          if (hasMedian && r.halfPx >= 2.2) {
            ctx.strokeStyle = "rgba(76,126,66,0.92)";
            ctx.lineWidth = Math.max(1.3, r.halfPx * 0.32);
            tracePts(r.pts, false); ctx.stroke();
          } else if (r.halfPx >= 1.6) {
            ctx.setLineDash([Math.max(2.5, 6 * pxPerMeter), Math.max(2.5, 7 * pxPerMeter)]);
            ctx.strokeStyle = (cls >= 4 && !oneway) ? "rgba(216,190,98,0.80)" : "rgba(226,226,222,0.78)";
            ctx.lineWidth = 0.85;
            tracePts(r.pts, false); ctx.stroke();
            ctx.setLineDash([]);
          }
        }
      }
    }

    // Pass 3D (streetMode): Intersection asphalt clearing + emerald zebra crosswalks + stop bars + tactile tiles
    if (streetMode) {
      const kCell = 0.05, padJ = 0.65;
      const buckets = new Map();
      const pushArm = (wx, wz, dx, dz, cls, widthM, oneway) => {
        if (Math.hypot(dx, dz) < 0.025) return;
        const key = `${Math.round(wx / kCell)},${Math.round(wz / kCell)}`;
        let b = buckets.get(key);
        if (!b) { b = { sx: 0, sz: 0, cnt: 0, arms: [] }; buckets.set(key, b); }
        b.sx += wx; b.sz += wz; b.cnt++;
        b.arms.push({ angle: Math.atan2(dz, dx), widthM, cls, oneway });
      };
      for (let cls = 1; cls <= 5; cls++) {
        for (const r of roadsByCls[cls]) {
          const oneway = (r.flags & 2) !== 0;
          const pts = r.rawPts;
          for (let i = 0; i < pts.length; i++) {
            const [wx, wz] = pts[i];
            if (wx < subX0 - padJ || wx > subX1 + padJ || wz < subZ0 - padJ || wz > subZ1 + padJ) continue;
            if (i + 1 < pts.length) pushArm(wx, wz, pts[i + 1][0] - wx, pts[i + 1][1] - wz, cls, r.widthM, oneway);
            if (i > 0) pushArm(wx, wz, pts[i - 1][0] - wx, pts[i - 1][1] - wz, cls, r.widthM, oneway);
          }
        }
      }
      const raws = [];
      for (const b of buckets.values()) {
        if (b.arms.length < 2) continue;
        const cl = clusterLocalArms(b.arms);
        if (cl.length < 3) continue;
        let sc = 0;
        for (const a of cl) sc += a.cls * 10 + a.widthM;
        raws.push({ score: sc, wx: b.sx / b.cnt, wz: b.sz / b.cnt, arms: cl });
      }
      raws.sort((a, b) => b.score - a.score);
      const juncs = [];
      for (const rj of raws) {
        let merged = false;
        for (const ex of juncs) {
          if (Math.hypot(rj.wx - ex.wx, rj.wz - ex.wz) <= 0.34) {
            const w0 = Math.max(ex.score, 1), w1 = Math.max(rj.score, 1);
            ex.wx = (ex.wx * w0 + rj.wx * w1) / (w0 + w1);
            ex.wz = (ex.wz * w0 + rj.wz * w1) / (w0 + w1);
            ex.score += rj.score * 0.25;
            ex.arms.push(...rj.arms);
            merged = true;
            break;
          }
        }
        if (!merged) juncs.push(rj);
      }
      for (const jc of juncs) {
        const arms = clusterLocalArms(jc.arms);
        if (arms.length < 3) continue;
        let maxC = 0, maxHwM = 5.5;
        for (const a of arms) {
          maxC = Math.max(maxC, a.cls);
          maxHwM = Math.max(maxHwM, Math.max(5.5, a.widthM * 0.5));
        }
        if (maxC < 1) continue;
        const [cx, cy] = worldToPx(jc.wx, jc.wz);
        const apronM = maxC >= 3 ? (maxHwM + 5.6) : (maxC === 2 ? (maxHwM + 3.2) : (maxHwM + 1.8));
        ctx.fillStyle = "rgb(88, 90, 94)";
        ctx.beginPath();
        ctx.arc(cx, cy, apronM * pxPerMeter, 0, Math.PI * 2);
        ctx.fill();
        if (maxC < 3) continue;
        for (const a of arms) {
          const ux = Math.cos(a.angle), uy = Math.sin(a.angle);
          const hwM = Math.max(5.0, a.widthM * 0.5);
          const s0 = (apronM + 0.4) * pxPerMeter, s1 = (apronM + 4.4) * pxPerMeter;
          const hpx = hwM * pxPerMeter;
          drawOrientedRect(cx, cy, ux, uy, s0, s1, -hpx + 0.35 * pxPerMeter, hpx - 0.35 * pxPerMeter, "rgba(38,122,68,0.94)");
          const nBars = Math.max(4, Math.min(12, Math.floor((hwM * 2.0) / 1.35)));
          const barHw = 0.28 * pxPerMeter;
          for (let bi = 0; bi < nBars; bi++) {
            const tc = (-0.82 + 1.64 * ((bi + 0.5) / nBars)) * hpx;
            drawOrientedRect(cx, cy, ux, uy, s0 + 0.30 * pxPerMeter, s1 - 0.30 * pxPerMeter, tc - barHw, tc + barHw, "rgba(234,234,228,0.96)");
          }
          if (fineStreetMode) {
            const st0 = (apronM + 5.8) * pxPerMeter, st1 = (apronM + 6.3) * pxPerMeter;
            const tStEnd = a.oneway ? (hpx - 0.4 * pxPerMeter) : (-0.3 * pxPerMeter);
            drawOrientedRect(cx, cy, ux, uy, st0, st1, -hpx + 0.4 * pxPerMeter, tStEnd, "rgba(234,234,228,0.95)");
            for (const side of [-1, 1]) {
              const tw0 = side * (hwM + 0.55) * pxPerMeter, tw1 = side * (hwM + 1.15) * pxPerMeter;
              drawOrientedRect(cx, cy, ux, uy, s0 + 0.4 * pxPerMeter, s1 - 0.4 * pxPerMeter, Math.min(tw0, tw1), Math.max(tw0, tw1), "rgba(232,198,44,0.92)");
            }
          }
        }
      }
    }

    // Layer 3E: Dedicated real OSM bikeways (cls == 8)
    if (pxPerMeter >= 0.5) {
      ctx.strokeStyle = "rgba(162,162,156,0.86)";
      for (const r of roadsByCls[8]) {
        ctx.lineWidth = (r.halfPx + Math.max(0.35, 0.35 * pxPerMeter)) * 2;
        tracePts(r.pts, false); ctx.stroke();
      }
    }
    for (const r of roadsByCls[8]) {
      const isUrbanRed = (r.flags & 8) !== 0;
      ctx.strokeStyle = isUrbanRed ? "rgba(138,66,56,0.94)" : "rgba(78,82,86,0.94)";
      ctx.lineWidth = Math.max(0.9, r.halfPx * 2);
      tracePts(r.pts, false); ctx.stroke();
      if (r.halfPx >= 1.5) {
        const lineW = Math.max(0.7, 0.11 * pxPerMeter);
        const edgeOff = Math.max(0.8, (r.halfWM - 0.08) * pxPerMeter);
        strokeOffset(r.pts, edgeOff, lineW, "rgba(232,232,226,0.92)");
        strokeOffset(r.pts, -edgeOff, lineW, "rgba(232,232,226,0.92)");
        strokeOffset(r.pts, 0, lineW, isUrbanRed ? "rgba(232,232,226,0.92)" : "rgba(228,184,52,0.92)",
                     [Math.max(1.5, 2.0 * pxPerMeter), Math.max(2.0, 3.0 * pxPerMeter)]);
      }
    }

    const finalData = ctx.getImageData(0, 0, sz, sz);
    return { w: sz, h: sz, data: new Uint8Array(finalData.data.buffer) };
  }

  function planGroundDetailUpdate(st, draftOnly = false, maxRes = 2048) {
    const anyActive = st.detailRings.some(r => r.uvRect[2] > 0);
    if (st.groundMatIndex < 0 || !st.groundRtgDecoded) {
      if (st.detailMatIndex !== -1 || anyActive) return { tier: DETAIL_RING_COUNT, resolution: 0 };
      return null;
    }
    const hdr = st.groundRtgDecoded;
    if (hdr.x1 <= hdr.x0 || hdr.z1 <= hdr.z0) return null;

    const cp = Math.cos(st.pitch);
    const eyeX = st.target[0] + Math.sin(st.yaw) * cp * st.distance;
    const eyeY = st.target[1] + Math.sin(st.pitch) * st.distance;
    const eyeZ = st.target[2] + Math.cos(st.yaw) * cp * st.distance;
    const gy = sampleRtgDemY(hdr, eyeX, eyeZ);
    const alt = Math.max(0.0, eyeY - gy);

    if (alt >= DETAIL_RING_SPECS[DETAIL_RING_COUNT - 1].maxAlt) {
      if (st.detailMatIndex !== -1 || anyActive) return { tier: DETAIL_RING_COUNT, resolution: 0 };
      return null;
    }
    for (let r = 0; r < DETAIL_RING_COUNT; r++) {
      if (alt >= DETAIL_RING_SPECS[r].maxAlt && st.detailRings[r].uvRect[2] > 0) {
        return { tier: r, resolution: 0 };
      }
    }

    const spanX = hdr.x1 - hdr.x0, spanZ = hdr.z1 - hdr.z0;
    const invSX = 1.0 / spanX, invSZ = 1.0 / spanZ;
    for (let r = 0; r < DETAIL_RING_COUNT; r++) {
      const sp = DETAIL_RING_SPECS[r];
      if (alt >= sp.maxAlt) continue;
      const ring = st.detailRings[r];
      const targetRes = Math.max(512, Math.min(2048, draftOnly ? sp.draftRes : Math.min(maxRes, sp.fineRes)));
      const halfW = Math.min(sp.halfWin, 0.5 * Math.min(spanX, spanZ));
      const winSpan = halfW * 2.0;
      const focusX = (winSpan >= spanX) ? (0.5 * (hdr.x0 + hdr.x1)) : Math.max(hdr.x0 + halfW, Math.min(hdr.x1 - halfW, eyeX));
      const focusZ = (winSpan >= spanZ) ? (0.5 * (hdr.z0 + hdr.z1)) : Math.max(hdr.z0 + halfW, Math.min(hdr.z1 - halfW, eyeZ));
      if (st.detailMatIndex === st.groundMatIndex &&
          ring.uvRect[2] > 0 &&
          ring.resCurrent >= targetRes &&
          Math.hypot(focusX - ring.centerXZ[0], focusZ - ring.centerXZ[1]) < sp.moveThresh) {
        continue;
      }
      const wx0 = focusX - halfW, wz0 = focusZ - halfW;
      return {
        tier: r,
        resolution: targetRes,
        halfWin: halfW,
        focusX,
        focusZ,
        uvRect: [
          0.001 + 0.998 * ((wx0 - hdr.x0) * invSX),
          0.001 + 0.998 * ((wz0 - hdr.z0) * invSZ),
          0.998 * (winSpan * invSX),
          0.998 * (winSpan * invSZ)
        ]
      };
    }
    return null;
  }

  function applyGroundDetail(st, req, img) {
    if (req.tier >= DETAIL_RING_COUNT) {
      for (const ring of st.detailRings) {
        ring.uvRect = [0, 0, 0, 0];
        ring.resCurrent = 0;
        ring.dirty = true;
      }
    } else if (req.tier >= 0 && req.resolution <= 0) {
      const ring = st.detailRings[req.tier];
      ring.uvRect = [0, 0, 0, 0];
      ring.resCurrent = 0;
      ring.dirty = true;
    } else if (req.tier >= 0 && img) {
      const ring = st.detailRings[req.tier];
      ring.uvRect = req.uvRect.slice();
      ring.w = img.w;
      ring.h = img.h;
      ring.data = img.data;
      ring.resCurrent = req.resolution;
      ring.centerXZ = [req.focusX, req.focusZ];
      ring.dirty = true;
    }
    st.detailMatIndex = -1;
    st.detailLodTier = DETAIL_RING_COUNT;
    st.detailResCurrent = 0;
    for (let r = 0; r < DETAIL_RING_COUNT; r++) {
      if (st.detailRings[r].uvRect[2] > 0) {
        st.detailMatIndex = st.groundMatIndex;
        st.detailLodTier = r;
        st.detailResCurrent = st.detailRings[r].resCurrent;
        break;
      }
    }
  }

  function updateGroundDetailAll(st, draftOnly = false, maxRes = 2048) {
    if (!st.groundRtgDecoded || st.groundMatIndex < 0) return false;
    let changed = false;
    for (let iter = 0; iter < DETAIL_RING_COUNT * 2; iter++) {
      const req = planGroundDetailUpdate(st, draftOnly, maxRes);
      if (!req) break;
      if (req.tier >= DETAIL_RING_COUNT || req.resolution <= 0) {
        applyGroundDetail(st, req, null);
        changed = true;
        continue;
      }
      const img = rasterizeRtgRegion(
        st.groundRtgDecoded, req.resolution,
        req.focusX - req.halfWin, req.focusX + req.halfWin,
        req.focusZ - req.halfWin, req.focusZ + req.halfWin
      );
      applyGroundDetail(st, req, img);
      changed = true;
    }
    return changed;
  }

  function stepGroundDetail(st, navigating, idleMs) {
    if (!st.groundRtgDecoded || st.groundMatIndex < 0) return false;
    const wantDraft = navigating || st.detailMatIndex < 0;
    if (!wantDraft && idleMs < 180) return false;
    const req = planGroundDetailUpdate(st, wantDraft, 2048);
    if (!req) return false;
    if (req.tier >= DETAIL_RING_COUNT || req.resolution <= 0) {
      applyGroundDetail(st, req, null);
      st.frame = 0;
      return true;
    }
    const img = rasterizeRtgRegion(
      st.groundRtgDecoded, req.resolution,
      req.focusX - req.halfWin, req.focusX + req.halfWin,
      req.focusZ - req.halfWin, req.focusZ + req.halfWin
    );
    applyGroundDetail(st, req, img);
    st.frame = 0;
    return true;
  }
