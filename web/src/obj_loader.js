  // Client-side Wavefront .OBJ / .MTL / .PNG loader (drag-drop & on-demand HTTP fetch)
  async function decodePngBlob(blob) {
    const bmp = await createImageBitmap(blob);
    const c = document.createElement("canvas");
    c.width = bmp.width; c.height = bmp.height;
    const g = c.getContext("2d");
    g.drawImage(bmp, 0, 0);
    const id = g.getImageData(0, 0, bmp.width, bmp.height);
    if (bmp.close) bmp.close();
    return { w: id.width, h: id.height, data: new Uint8Array(id.data.buffer) };
  }

  function parseMtlText(text, outMap, mtlDirUrl = "") {
    let cur = null;
    for (const raw of text.split(/\r?\n/)) {
      const line = raw.trim();
      if (!line || line.startsWith("#")) continue;
      const parts = line.split(/\s+/);
      const key = parts[0];
      if (key === "newmtl") {
        cur = { kd: [0.78,0.78,0.78], ke: [0,0,0], ks: [0,0,0], ns: 0, pr: -1, pm: -1, ni: 1.5, d: 1, illum: 2, mapKd: "", mapKdRaw: "", mapKe: "", mapKeRaw: "", mtlDirUrl };
        outMap.set(line.slice(6).trim(), cur);
      } else if (cur) {
        if (key === "Kd") cur.kd = [+parts[1]||0, +parts[2]||0, +parts[3]||0];
        else if (key === "Ke") cur.ke = [+parts[1]||0, +parts[2]||0, +parts[3]||0];
        else if (key === "Ks") cur.ks = [+parts[1]||0, +parts[2]||0, +parts[3]||0];
        else if (key === "Ns") cur.ns = +parts[1]||0;
        else if (key === "Pr") cur.pr = +parts[1];
        else if (key === "Pm") cur.pm = +parts[1];
        else if (key === "Ni") cur.ni = +parts[1]||1.5;
        else if (key === "d") cur.d = +parts[1];
        else if (key === "Tr") cur.d = 1 - (+parts[1]||0);
        else if (key === "illum") cur.illum = (+parts[1])|0;
        else if (key === "map_Kd") {
          const rawPath = line.slice(6).trim().replace(/\\/g, "/");
          cur.mapKdRaw = rawPath;
          cur.mapKd = rawPath.split("/").pop().toLowerCase();
        } else if (key === "map_Ke") {
          const rawPath = line.slice(6).trim().replace(/\\/g, "/");
          cur.mapKeRaw = rawPath;
          cur.mapKe = rawPath.split("/").pop().toLowerCase();
        }
      }
    }
  }

  function assembleObjScene({ name, objTexts, mtlMap, texByKey, textures, manifestMeta }) {
    const materials = [];
    const matCache = new Map();
    const getMat = (mtlName) => {
      if (matCache.has(mtlName)) return matCache.get(mtlName);
      const d = mtlMap.get(mtlName) || { kd:[0.78,0.78,0.78], ke:[0,0,0], ks:[0,0,0], ns:0, pr:-1, pm:-1, ni:1.5, d:1, illum:2, mapKd:"", mapKdRaw:"", mapKe:"", mapKeRaw:"", mtlDirUrl:"" };
      let type = MAT_DIFFUSE, albedo = d.kd.slice(), emis = 0;
      const keMax = Math.max(d.ke[0], d.ke[1], d.ke[2]);
      const hasEmMap = !!d.mapKe;
      if (!hasEmMap && keMax > 1e-4) { type = MAT_EMISSIVE; emis = keMax; albedo = d.ke.map(x => x / keMax); }
      else {
        if (hasEmMap) emis = keMax > 1e-4 ? keMax : 1.0;
        if (d.d < 0.85 || d.illum === 4 || d.illum === 6 || d.illum === 7) type = MAT_DIELECTRIC;
        else if (d.pm >= 0.5 || d.illum === 3 || d.illum === 5) type = MAT_METAL;
        else if (Math.max(d.ks[0], d.ks[1], d.ks[2]) > 0.5) type = MAT_COAT;
      }
      const rough = d.pr >= 0 ? Math.max(0, Math.min(1, d.pr)) : Math.max(0, Math.min(1, Math.sqrt(2 / (Math.max(d.ns,0)+2))));
      let texIdx = -1;
      if (d.mapKdRaw && texByKey.has(d.mapKdRaw)) texIdx = texByKey.get(d.mapKdRaw);
      else if (d.mapKd && texByKey.has(d.mapKd)) texIdx = texByKey.get(d.mapKd);
      let emTexIdx = -1;
      if (d.mapKeRaw && texByKey.has(d.mapKeRaw)) emTexIdx = texByKey.get(d.mapKeRaw);
      else if (d.mapKe && texByKey.has(d.mapKe)) emTexIdx = texByKey.get(d.mapKe);
      const flags = (texIdx >= 0 ? 1 : 0) | (emTexIdx >= 0 ? 2 : 0);
      const idx = materials.length;
      materials.push({ albedo, type, rough, ior: Math.max(1, Math.min(2.5, d.ni)), emis, texIdx, emTexIdx, hasTex: flags, texRect: [0,0,1,1], emissiveRect: [0,0,1,1] });
      matCache.set(mtlName, idx);
      return idx;
    };

    const tris = [];
    let bx0=1e30,by0=1e30,bz0=1e30,bx1=-1e30,by1=-1e30,bz1=-1e30;
    for (const text of objTexts) {
      const pos = [], uvs = [], nrm = [];
      let activeMat = "";
      for (const raw of text.split(/\r?\n/)) {
        const line = raw.trim();
        if (!line || line.startsWith("#")) continue;
        const p = line.split(/\s+/);
        if (p[0] === "v") {
          const v = [+p[1]||0, +p[2]||0, +p[3]||0];
          pos.push(v);
          if (v[0]<bx0)bx0=v[0]; if (v[1]<by0)by0=v[1]; if (v[2]<bz0)bz0=v[2];
          if (v[0]>bx1)bx1=v[0]; if (v[1]>by1)by1=v[1]; if (v[2]>bz1)bz1=v[2];
        } else if (p[0] === "vt") {
          uvs.push([+p[1]||0, +p[2]||0]);
        } else if (p[0] === "vn") {
          nrm.push(vNorm([+p[1]||0, +p[2]||0, +p[3]||0]));
        } else if (p[0] === "usemtl") {
          activeMat = line.slice(6).trim();
        } else if (p[0] === "f" && p.length >= 4) {
          const fv = [];
          for (let i = 1; i < p.length; i++) {
            const sp = p[i].split("/");
            const ri = parseInt(sp[0], 10);
            const vi = ri < 0 ? pos.length + ri : ri - 1;
            if (isNaN(vi) || vi < 0 || vi >= pos.length) continue;
            const rt = sp[1] ? parseInt(sp[1], 10) : NaN;
            const rn = sp[2] ? parseInt(sp[2], 10) : NaN;
            fv.push({
              v: vi,
              vt: isNaN(rt) ? -1 : (rt < 0 ? uvs.length + rt : rt - 1),
              vn: isNaN(rn) ? -1 : (rn < 0 ? nrm.length + rn : rn - 1)
            });
          }
          const matIdx = getMat(activeMat);
          for (let i = 1; i + 1 < fv.length; i++) {
            const f0 = fv[0], f1 = fv[i], f2 = fv[i+1];
            const e1 = vSub(pos[f1.v], pos[f0.v]), e2 = vSub(pos[f2.v], pos[f0.v]);
            const fc = vCross(e1, e2);
            if (Math.hypot(fc[0], fc[1], fc[2]) < 1e-8) continue;
            const fn = vNorm(fc);
            tris.push({
              v0: pos[f0.v], e1, e2,
              n0: (f0.vn>=0 && nrm[f0.vn]) ? nrm[f0.vn] : fn,
              n1: (f1.vn>=0 && nrm[f1.vn]) ? nrm[f1.vn] : fn,
              n2: (f2.vn>=0 && nrm[f2.vn]) ? nrm[f2.vn] : fn,
              uv0: (f0.vt>=0 && uvs[f0.vt]) ? uvs[f0.vt] : [0,0],
              uv1: (f1.vt>=0 && uvs[f1.vt]) ? uvs[f1.vt] : [0,0],
              uv2: (f2.vt>=0 && uvs[f2.vt]) ? uvs[f2.vt] : [0,0],
              matIdx
            });
          }
        }
      }
    }
    if (tris.length === 0) return null;

    if (manifestMeta) {
      return {
        name,
        cam: manifestMeta.cam,
        sky: manifestMeta.sky,
        roughness: manifestMeta.roughness,
        sun: manifestMeta.sun,
        haze: manifestMeta.haze,
        sunDirect: manifestMeta.sunDirect || 0.0,
        spheres: [],
        materials,
        tris,
        textures
      };
    }

    const cx = (bx0+bx1)*0.5, cy = (by0+by1)*0.5, cz = (bz0+bz1)*0.5;
    const rad = Math.max(0.25, 0.5*Math.hypot(bx1-bx0, by1-by0, bz1-bz0));
    return {
      name,
      cam: { target: [cx, cy, cz], yaw: 0.45, pitch: 0.3, distance: Math.max(1.5, Math.min(350, rad*2.8)), fov: 45 },
      sky: 1.0, roughness: 0.08,
      sun: DEFAULT_SUN_DIR.slice(), haze: 0.0,
      spheres: [
        [cx, by0 - 80, cz, 80, 0.45, 0.47, 0.52, MAT_DIFFUSE, 0, 1, 0, 0],
        [cx - rad*1.4, cy + rad*2.6, cz + rad*1.6, rad*0.7, 1.0, 0.9, 0.74, MAT_EMISSIVE, 0, 1, 6.0, 0]
      ],
      materials, tris, textures
    };
  }

  async function rasterizeRtgArrayBuffer(rtgBuf, size = 2048) {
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

    // Pass 1: Render 256x256 DEM + slope + NW hillshade + forest canopy noise, upscale smoothly
    const demCanvas = document.createElement("canvas");
    demCanvas.width = dnx; demCanvas.height = dnz;
    const dg = demCanvas.getContext("2d");
    const idata = dg.createImageData(dnx, dnz);
    const out = idata.data;
    const spanX = x1 - x0, spanZ = z1 - z0;
    const sstep = (e0, e1, v) => { const t = Math.max(0, Math.min(1, (v - e0) / (e1 - e0))); return t * t * (3 - 2 * t); };
    const sampleHm = (ix, iz) => demDm[Math.max(0, Math.min(dnz - 1, iz)) * dnx + Math.max(0, Math.min(dnx - 1, ix))] * 0.1;

    for (let j = 0; j < dnz; j++) {
      const z = z0 + (j / (dnz - 1)) * spanZ;
      for (let i = 0; i < dnx; i++) {
        const x = x0 + (i / (dnx - 1)) * spanX;
        const hM = sampleHm(i, j);
        const hx = sampleHm(i + 1, j) - sampleHm(i - 1, j);
        const hz = sampleHm(i, j + 1) - sampleHm(i, j - 1);
        const slope = Math.hypot(hx, hz) * 0.01;
        const nx = -hx * 0.015, ny = 1.0, nz = -hz * 0.015;
        const nl = Math.sqrt(nx * nx + ny * ny + nz * nz);
        const shade = 0.80 + 0.28 * Math.max(0, (nx * -0.5 + ny * 0.72 + nz * 0.48) / nl);
        const tVeg = Math.max(sstep(18, 48, hM), sstep(0.08, 0.28, slope) * 0.92);
        const tMtn = sstep(55, 180, hM);
        const tPeak = sstep(420, 980, hM);
        let r = 144 + (80 - 144) * tVeg;
        let g = 142 + (110 - 142) * tVeg;
        let b = 137 + (66 - 137) * tVeg;
        r += (46 - r) * tMtn; g += (82 - g) * tMtn; b += (44 - b) * tMtn;
        r += (64 - r) * (tPeak * 0.55); g += (94 - g) * (tPeak * 0.55); b += (56 - b) * (tPeak * 0.55);
        if (tVeg > 0.15) {
          const can = 1 + tVeg * (0.11 * Math.sin(x * 1.9 + z * 1.3 + Math.cos(x * 0.7 - z * 0.9) * 1.8) + 0.06 * Math.sin(x * 5.3 - z * 4.7));
          r *= can; g *= can * 1.02; b *= can * 0.96;
        }
        const o = (j * dnx + i) * 4;
        out[o] = Math.max(0, Math.min(255, r * shade));
        out[o+1] = Math.max(0, Math.min(255, g * shade));
        out[o+2] = Math.max(0, Math.min(255, b * shade));
        out[o+3] = 255;
      }
    }
    dg.putImageData(idata, 0, 0);

    const sz = Math.max(256, Math.min(4096, size | 0));
    const canvas = document.createElement("canvas");
    canvas.width = sz; canvas.height = sz;
    const ctx = canvas.getContext("2d");
    ctx.imageSmoothingEnabled = true;
    ctx.imageSmoothingQuality = "high";
    ctx.drawImage(demCanvas, 0, 0, sz, sz);

    const qToPx = sz / 65535.0;
    const pxPerM = sz / (spanX * 100.0);
    const tracePath = (ptOff, ptCnt, close = false) => {
      ctx.beginPath();
      ctx.moveTo(ptsQ[ptOff * 2] * qToPx, ptsQ[ptOff * 2 + 1] * qToPx);
      for (let i = 1; i < ptCnt; i++) ctx.lineTo(ptsQ[(ptOff + i) * 2] * qToPx, ptsQ[(ptOff + i) * 2 + 1] * qToPx);
      if (close) ctx.closePath();
    };

    // Pass 2: Riverside parks (organic lawns) & OSM parks; fallback continuous bikeway only if no hw_class=8 ways
    let hasOsmBikeways = false;
    for (let i = 0; i < roadCount; i++) {
      if (pdv.getUint8(roadsOff + i * 12 + 6) === 8) { hasOsmBikeways = true; break; }
    }
    const wToPx = sz / spanX;
    ctx.lineCap = "round"; ctx.lineJoin = "round";
    for (let i = 0; i < riverCount; i++) {
      const o = riversOff + i * 12;
      const pOff = pdv.getUint32(o, true), pCnt = pdv.getUint32(o + 4, true), hw = pdv.getFloat32(o + 8, true);
      if (pCnt < 2) continue;
      ctx.strokeStyle = "rgb(60, 90, 50)";
      ctx.lineWidth = (hw + 0.55) * 2 * wToPx;
      tracePath(pOff, pCnt, false);
      ctx.stroke();

      if (!hasOsmBikeways) {
        const bikeOffPx = (hw + 0.48) * wToPx;
        const bikeLw = Math.max(1.5, 0.038 * wToPx);
        for (const side of [-1, 1]) {
          ctx.beginPath();
          for (let k = 0; k < pCnt; k++) {
            const k0 = Math.max(0, k - 1), k1 = Math.min(pCnt - 1, k + 1);
            const dx = (ptsQ[(pOff + k1) * 2] - ptsQ[(pOff + k0) * 2]) * qToPx;
            const dy = (ptsQ[(pOff + k1) * 2 + 1] - ptsQ[(pOff + k0) * 2 + 1]) * qToPx;
            const len = Math.hypot(dx, dy) || 1;
            const px = ptsQ[(pOff + k) * 2] * qToPx + (-dy / len) * bikeOffPx * side;
            const py = ptsQ[(pOff + k) * 2 + 1] * qToPx + (dx / len) * bikeOffPx * side;
            if (k === 0) ctx.moveTo(px, py); else ctx.lineTo(px, py);
          }
          ctx.strokeStyle = "rgba(138, 66, 56, 0.92)";
          ctx.lineWidth = bikeLw;
          ctx.stroke();
        }
      }
    }
    ctx.fillStyle = "rgb(60, 90, 50)";
    for (let i = 0; i < parkCount; i++) {
      const o = parksOff + i * 8;
      const pOff = pdv.getUint32(o, true), pCnt = pdv.getUint32(o + 4, true);
      if (pCnt < 3) continue;
      tracePath(pOff, pCnt, true);
      ctx.fill();
    }

    // Pass 3: Detailed layered OSM roads (curbs/guardrails -> asphalt -> medians/markings -> bikeways)
    const roadCols = ["#82807c", "#787774", "#6c6c6c", "#606164", "#56585c", "#505256", "#585652", "#4e5054", "#8a4238"];
    for (let cls = 0; cls <= 8; cls++) {
      if (cls === 8) {
        for (let pass = 0; pass < 2; pass++) {
          for (let i = 0; i < roadCount; i++) {
            const o = roadsOff + i * 12;
            if (pdv.getUint8(o + 6) !== 8) continue;
            const pOff = pdv.getUint32(o, true), pCnt = pdv.getUint16(o + 4, true);
            const fl = pdv.getUint8(o + 7);
            const isUrbanRed = (fl & 8) !== 0;
            const wM = Math.max(3.0, Math.min(4.8, pdv.getFloat32(o + 8, true)));
            if (pCnt < 2) continue;
            const lw = Math.max(0.9, wM * pxPerM);
            if (pass === 0) {
              ctx.strokeStyle = "rgba(162,162,156,0.86)";
              ctx.lineWidth = lw + Math.max(0.7, 0.70 * pxPerM);
            } else {
              ctx.strokeStyle = isUrbanRed ? "rgba(138,66,56,0.94)" : "rgba(78,82,86,0.94)";
              ctx.lineWidth = lw;
            }
            tracePath(pOff, pCnt, false);
            ctx.stroke();
            if (pass === 1 && lw >= 3.0) {
              ctx.setLineDash([Math.max(1.5, 2.0 * pxPerM), Math.max(2.0, 3.0 * pxPerM)]);
              ctx.strokeStyle = isUrbanRed ? "rgba(232,232,226,0.92)" : "rgba(228,184,52,0.92)";
              ctx.lineWidth = Math.max(0.5, 0.11 * pxPerM);
              tracePath(pOff, pCnt, false); ctx.stroke();
              ctx.setLineDash([]);
            }
          }
        }
        continue;
      }
      if (cls >= 2 && cls <= 6) {
        for (let i = 0; i < roadCount; i++) {
          const o = roadsOff + i * 12;
          if (pdv.getUint8(o + 6) !== cls) continue;
          const pOff = pdv.getUint32(o, true), pCnt = pdv.getUint16(o + 4, true);
          const fl = pdv.getUint8(o + 7), wM = pdv.getFloat32(o + 8, true);
          const lw = Math.max(1.1, wM * pxPerM);
          if (lw < 2.3 || pCnt < 2) continue;
          ctx.strokeStyle = (fl & 1) ? "rgba(186,184,178,0.88)" : "rgba(172,170,164,0.88)";
          ctx.lineWidth = lw + ((fl & 1) ? 1.7 : 1.3);
          tracePath(pOff, pCnt, false);
          ctx.stroke();
        }
      }
      ctx.strokeStyle = roadCols[cls];
      ctx.globalAlpha = cls <= 1 ? 0.72 : 0.96;
      for (let i = 0; i < roadCount; i++) {
        const o = roadsOff + i * 12;
        if (pdv.getUint8(o + 6) !== cls) continue;
        const pOff = pdv.getUint32(o, true), pCnt = pdv.getUint16(o + 4, true);
        const wM = pdv.getFloat32(o + 8, true);
        if (pCnt < 2) continue;
        ctx.lineWidth = Math.max(cls <= 1 ? 0.75 : 1.1, wM * pxPerM);
        tracePath(pOff, pCnt, false);
        ctx.stroke();
      }
      ctx.globalAlpha = 1.0;
      if (cls >= 3) {
        for (let i = 0; i < roadCount; i++) {
          const o = roadsOff + i * 12;
          if (pdv.getUint8(o + 6) !== cls) continue;
          const pOff = pdv.getUint32(o, true), pCnt = pdv.getUint16(o + 4, true);
          const fl = pdv.getUint8(o + 7), wM = pdv.getFloat32(o + 8, true);
          const lw = Math.max(1.1, wM * pxPerM);
          if (pCnt < 2) continue;
          if (cls === 7) {
            ctx.setLineDash([Math.max(4, 16 * pxPerM), Math.max(3, 14 * pxPerM)]);
            ctx.strokeStyle = "rgba(236,236,230,0.95)";
            ctx.lineWidth = Math.max(1.1, 1.8 * pxPerM);
            tracePath(pOff, pCnt, false); ctx.stroke();
            ctx.setLineDash([]);
          } else if ((fl & 4) && lw >= 4.4) {
            ctx.strokeStyle = "rgba(76,126,66,0.92)";
            ctx.lineWidth = Math.max(1.3, lw * 0.16);
            tracePath(pOff, pCnt, false); ctx.stroke();
          } else if (lw >= 3.2) {
            ctx.setLineDash([Math.max(2.5, 6 * pxPerM), Math.max(2.5, 7 * pxPerM)]);
            ctx.strokeStyle = (cls >= 4 && !(fl & 2)) ? "rgba(216,190,98,0.80)" : "rgba(226,226,222,0.78)";
            ctx.lineWidth = 0.85;
            tracePath(pOff, pCnt, false); ctx.stroke();
            ctx.setLineDash([]);
          }
        }
      }
    }

    const finalData = ctx.getImageData(0, 0, sz, sz);
    return { w: sz, h: sz, data: new Uint8Array(finalData.data.buffer) };
  }

  async function parseRtbArrayBuffer(buf, name = "RTB Scene", groundRes = 2048) {
    if (buf.byteLength < 112) throw new Error("RTB file too small");
    const dv = new DataView(buf);
    const magic = String.fromCharCode(dv.getUint8(0), dv.getUint8(1), dv.getUint8(2), dv.getUint8(3));
    if (magic !== "RTB1") throw new Error("Invalid RTB magic: " + magic);
    const version = dv.getUint32(4, true);
    if (version !== 1 && version !== 2 && version !== 3) throw new Error("Unsupported RTB version: " + version);
    if (version >= 3 && buf.byteLength < 120) throw new Error("RTB v3 file too small");
    const flags = dv.getUint32(8, true);
    const compressed = (flags & 1) !== 0;
    const payloadRawSize = dv.getUint32(12, true);

    const cam = {
      target: [dv.getFloat32(16, true), dv.getFloat32(20, true), dv.getFloat32(24, true)],
      yaw: dv.getFloat32(28, true), pitch: dv.getFloat32(32, true),
      distance: dv.getFloat32(36, true), fov: dv.getFloat32(40, true)
    };
    const sky = dv.getFloat32(44, true);
    const roughness = dv.getFloat32(48, true);
    const sun = vNorm([dv.getFloat32(52, true), dv.getFloat32(56, true), dv.getFloat32(60, true)]);
    const haze = dv.getFloat32(64, true);
    const sunDirect = dv.getFloat32(68, true);

    const sphereCount = dv.getUint32(72, true);
    const matCount = dv.getUint32(76, true);
    const vertCount = dv.getUint32(80, true);
    const triCount = dv.getUint32(84, true);
    const bvhCount = dv.getUint32(88, true);
    const atlasW = dv.getUint32(92, true);
    const atlasH = dv.getUint32(96, true);
    const atlasPngSize = dv.getUint32(100, true);
    const groundRtgSize = dv.getUint32(104, true);
    const groundMatIdx = dv.getUint32(108, true);
    const instCount = version >= 3 ? dv.getUint32(112, true) : 0;
    const tlasRoot = version >= 3 ? dv.getInt32(116, true) : -1;

    let off = version >= 3 ? 120 : 112;
    let atlas = { w: 1, h: 1, data: new Uint8Array([255, 255, 255, 255]) };
    if (compressed) {
      if (atlasPngSize > 0) {
        const pngBytes = new Uint8Array(buf, off, atlasPngSize);
        atlas = await decodePngBlob(new Blob([pngBytes], { type: "image/png" }));
      }
      off += atlasPngSize;
    } else if (atlasW > 0 && atlasH > 0) {
      const n = atlasW * atlasH * 4;
      atlas = { w: atlasW, h: atlasH, data: new Uint8Array(buf.slice(off, off + n)) };
      off += n;
    }

    let groundRtgBuf = null;
    if (groundRtgSize > 0) {
      groundRtgBuf = buf.slice(off, off + groundRtgSize);
      off += groundRtgSize;
    }

    let payloadBuf;
    if (compressed) {
      if (typeof DecompressionStream === "undefined") {
        throw new Error("DecompressionStream unavailable in this browser");
      }
      const ds = new DecompressionStream("deflate");
      const stream = new Blob([new Uint8Array(buf, off)]).stream().pipeThrough(ds);
      payloadBuf = await new Response(stream).arrayBuffer();
    } else {
      payloadBuf = buf.slice(off, off + payloadRawSize);
    }

    let po = 0;
    const spheres = new Float32Array(Math.max(1, sphereCount) * 12);
    if (sphereCount > 0) {
      spheres.set(new Float32Array(payloadBuf, po, sphereCount * 12));
      po += sphereCount * 48;
    }
    const mats = new Float32Array(Math.max(1, matCount) * 16);
    if (matCount > 0) {
      if (version >= 2) {
        mats.set(new Float32Array(payloadBuf, po, matCount * 16));
        po += matCount * 64;
      } else {
        const oldM = new Float32Array(payloadBuf, po, matCount * 12);
        for (let m = 0; m < matCount; m++) mats.set(oldM.subarray(m * 12, m * 12 + 12), m * 16);
        po += matCount * 48;
      }
    }
    const vertsF = new Float32Array(payloadBuf, po, vertCount * 8);
    po += vertCount * 32;
    const idxsU = new Uint32Array(payloadBuf, po, triCount * 4);
    po += triCount * 16;
    const bvh = new Float32Array(Math.max(1, bvhCount) * 8);
    if (bvhCount > 0) {
      bvh.set(new Float32Array(payloadBuf, po, bvhCount * 8));
      po += bvhCount * 32;
    }
    const instances = new Float32Array(Math.max(1, instCount) * 8);
    if (instCount > 0) {
      instances.set(new Float32Array(payloadBuf, po, instCount * 8));
      po += instCount * 32;
    }

    const tris = new Float32Array(Math.max(1, triCount) * 28);
    for (let ti = 0; ti < triCount; ti++) {
      const ii = ti * 4;
      const i0 = idxsU[ii] * 8, i1 = idxsU[ii + 1] * 8, i2 = idxsU[ii + 2] * 8;
      const o = ti * 28;
      const x0 = vertsF[i0], y0 = vertsF[i0 + 1], z0 = vertsF[i0 + 2];
      tris[o+0]=x0; tris[o+1]=y0; tris[o+2]=z0; tris[o+3]=vertsF[i0+6];
      tris[o+4]=vertsF[i1]-x0; tris[o+5]=vertsF[i1+1]-y0; tris[o+6]=vertsF[i1+2]-z0; tris[o+7]=vertsF[i0+7];
      tris[o+8]=vertsF[i2]-x0; tris[o+9]=vertsF[i2+1]-y0; tris[o+10]=vertsF[i2+2]-z0; tris[o+11]=vertsF[i1+6];
      tris[o+12]=vertsF[i0+3]; tris[o+13]=vertsF[i0+4]; tris[o+14]=vertsF[i0+5]; tris[o+15]=vertsF[i1+7];
      tris[o+16]=vertsF[i1+3]; tris[o+17]=vertsF[i1+4]; tris[o+18]=vertsF[i1+5]; tris[o+19]=vertsF[i2+6];
      tris[o+20]=vertsF[i2+3]; tris[o+21]=vertsF[i2+4]; tris[o+22]=vertsF[i2+5]; tris[o+23]=vertsF[i2+7];
      tris[o+24]=idxsU[ii + 3];
    }

    if (groundRtgBuf) {
      const gImg = await rasterizeRtgArrayBuffer(groundRtgBuf, groundRes);
      const gw = gImg.w, gh = gImg.h, sw = atlas.w, sh = atlas.h;
      const cw = Math.max(gw + 2, sw), ch = gh + sh + 4, smallY0 = gh + 3;
      const comb = new Uint8Array(cw * ch * 4);
      comb.fill(255);
      for (let y = 0; y < gh; y++) {
        comb.set(gImg.data.subarray(y * gw * 4, (y + 1) * gw * 4), ((y + 1) * cw + 1) * 4);
      }
      for (let y = 0; y < sh; y++) {
        comb.set(atlas.data.subarray(y * sw * 4, (y + 1) * sw * 4), (smallY0 + y) * cw * 4);
      }
      for (let m = 0; m < matCount; m++) {
        const mo = m * 16;
        const fl = (mats[mo + 7] + 0.5) | 0;
        if (m === groundMatIdx) {
          mats[mo + 7] = fl | 1;
          mats[mo + 8] = 1.5 / cw; mats[mo + 9] = 1.5 / ch;
          mats[mo + 10] = Math.max(gw - 1, 1) / cw; mats[mo + 11] = Math.max(gh - 1, 1) / ch;
        } else {
          if ((fl & 1) !== 0) {
            mats[mo + 8] = (mats[mo + 8] * sw) / cw;
            mats[mo + 9] = (smallY0 + mats[mo + 9] * sh) / ch;
            mats[mo + 10] = (mats[mo + 10] * sw) / cw;
            mats[mo + 11] = (mats[mo + 11] * sh) / ch;
          }
          if ((fl & 2) !== 0) {
            mats[mo + 12] = (mats[mo + 12] * sw) / cw;
            mats[mo + 13] = (smallY0 + mats[mo + 13] * sh) / ch;
            mats[mo + 14] = (mats[mo + 14] * sw) / cw;
            mats[mo + 15] = (mats[mo + 15] * sh) / ch;
          }
        }
      }
      atlas = { w: cw, h: ch, data: comb };
    }

    return {
      name, cam, sky, roughness, sun, haze, sunDirect,
      rtbBuf: groundRtgBuf ? buf : null,
      prepacked: { spheres, sphereCount, tris, triCount, bvh, bvhCount, mats, matCount, instances, instCount, tlasRoot, atlas }
    };
  }

  async function loadUserFiles(fileList) {
    const files = Array.from(fileList);
    const jsonFile = files.find(f => f.name.toLowerCase().endsWith(".json"));
    if (jsonFile && files.length === 1) {
      try {
        const parsed = parseCameraScript(JSON.parse(await jsonFile.text()));
        state.cameraScript = parsed;
        state.scriptTime = 0;
        state.scriptPlaying = true;
        applyCameraScriptToState(parsed, 0);
        state.frame = 0;
        syncSliders();
        updateTourButton();
        statsEl.textContent = `Loaded script: ${parsed.name}`;
      } catch (err) {
        console.error("Camera script load failed:", err);
        statsEl.textContent = `Script error: ${err.message || err}`;
      }
      return;
    }
    const rtbFile = files.find(f => f.name.toLowerCase().endsWith(".rtb"));
    if (rtbFile) {
      statsEl.textContent = `Loading ${rtbFile.name}...`;
      try {
        const gRes = groundResSel ? (parseInt(groundResSel.value, 10) || 2048) : 2048;
        const built = await parseRtbArrayBuffer(await rtbFile.arrayBuffer(), rtbFile.name, gRes);
        customSceneObj = built;
        let opt = sceneSel.querySelector('option[value="__custom"]');
        if (!opt) {
          opt = document.createElement("option");
          opt.value = "__custom";
          sceneSel.appendChild(opt);
        }
        opt.textContent = "RTB: " + rtbFile.name;
        sceneSel.value = "__custom";
        loadScene("__custom");
      } catch (err) {
        console.error("RTB load failed:", err);
        statsEl.textContent = `RTB load failed: ${err.message || err}`;
      }
      return;
    }

    const objFiles = files.filter(f => f.name.toLowerCase().endsWith(".obj"));
    if (objFiles.length === 0) return;

    const mtlMap = new Map();
    for (const f of files.filter(f => f.name.toLowerCase().endsWith(".mtl"))) {
      parseMtlText(await f.text(), mtlMap);
    }
    const texByKey = new Map();
    const textures = [];
    for (const f of files.filter(f => f.name.toLowerCase().endsWith(".png"))) {
      try {
        const img = await decodePngBlob(f);
        texByKey.set(f.name.toLowerCase(), textures.length);
        textures.push(img);
      } catch (err) { console.warn("PNG decode failed:", f.name, err); }
    }
    const objTexts = await Promise.all(objFiles.map(f => f.text()));
    const built = assembleObjScene({ name: objFiles[0].name, objTexts, mtlMap, texByKey, textures, manifestMeta: null });
    if (!built) return;
    customSceneObj = built;
    let opt = sceneSel.querySelector('option[value="__custom"]');
    if (!opt) {
      opt = document.createElement("option");
      opt.value = "__custom";
      sceneSel.appendChild(opt);
    }
    opt.textContent = "Custom: " + objFiles[0].name;
    sceneSel.value = "__custom";
    loadScene("__custom");
  }

  function resolveRepoAssetsBase() {
    let p = window.location.pathname;
    if (p.endsWith("/index.html")) p = p.slice(0, -"/index.html".length);
    if (p.endsWith("/")) p = p.slice(0, -1);
    const idx = p.lastIndexOf("/web");
    const rootPath = idx >= 0 ? p.slice(0, idx) : p.replace(/\/[^/]*$/, "");
    return window.location.origin + rootPath + "/assets/";
  }

  function parseManifestMetaAndMeshes(text) {
    const meta = {
      cam: { target: [35.0, 1.6, 8.0], yaw: 0.44, pitch: 0.19, distance: 36.0, fov: 42.0 },
      sky: 0.65, roughness: 0.22, sun: DEFAULT_SUN_DIR.slice(), haze: 0.0, sunDirect: 0.0
    };
    const meshes = [];
    for (const raw of text.split(/\r?\n/)) {
      const line = raw.split("#", 1)[0].trim();
      if (!line) continue;
      const t = line.split(/\s+/);
      if (t[0] === "sky") meta.sky = +t[1];
      else if (t[0] === "metal_roughness") meta.roughness = +t[1];
      else if (t[0] === "haze") meta.haze = Math.max(0, +t[1] || 0);
      else if (t[0] === "sun_direct") meta.sunDirect = Math.max(0, +t[1] || 0);
      else if (t[0] === "sun" && t.length >= 4) meta.sun = vNorm([+t[1]||0, +t[2]||0, +t[3]||0]);
      else if (t[0] === "camera") {
        for (let i = 1; i < t.length; i++) {
          if (t[i] === "target") { meta.cam.target = [+t[i+1], +t[i+2], +t[i+3]]; i += 3; }
          else if (t[i] === "yaw" || t[i] === "pitch" || t[i] === "distance" || t[i] === "fov") { meta.cam[t[i]] = +t[i+1]; i += 1; }
        }
      } else if (t[0] === "mesh" && t[1]) {
        meshes.push(t[1]);
      }
    }
    return { meta, meshes };
  }

  async function loadRealTaipeiCity() {
    if (!canFetchAssets || realTaipeiLoading) return;
    if (realTaipeiSceneObj) {
      sceneSel.value = "__real_taipei";
      loadScene("__real_taipei");
      return;
    }
    realTaipeiLoading = true;
    const prevLabel = btnRealTaipei ? btnRealTaipei.textContent : "";
    if (btnRealTaipei) { btnRealTaipei.disabled = true; btnRealTaipei.textContent = "Loading..."; }
    try {
      const assetsBase = resolveRepoAssetsBase();
      // Fast path: fetch compact prebuilt-BVH RTB1 binary in a single request
      if (typeof DecompressionStream !== "undefined") {
        try {
          const rtbUrl = new URL("taipei/taipei_city.rtb", assetsBase).href;
          statsEl.textContent = "Fetching taipei_city.rtb...";
          const rtbResp = await fetch(rtbUrl);
          if (rtbResp.ok) {
            const buf = await rtbResp.arrayBuffer();
            const gRes = groundResSel ? (parseInt(groundResSel.value, 10) || 2048) : 2048;
            statsEl.textContent = `Synthesizing ${gRes}px roads & SAH BVH...`;
            const builtRtb = await parseRtbArrayBuffer(buf, "Taipei City (Real OSM)", gRes);
            realTaipeiSceneObj = builtRtb;
            let opt = sceneSel.querySelector('option[value="__real_taipei"]');
            if (!opt) {
              opt = document.createElement("option");
              opt.value = "__real_taipei";
              sceneSel.appendChild(opt);
            }
            opt.textContent = "Taipei City (Real OSM)";
            sceneSel.value = "__real_taipei";
            loadScene("__real_taipei");
            return;
          }
        } catch (rtbErr) {
          console.warn("RTB fast path skipped, falling back to OBJ:", rtbErr);
        }
      }
      const sceneUrl = new URL("scenes/taipei_city.scene", assetsBase).href;
      statsEl.textContent = "Fetching taipei_city.scene...";
      const sceneResp = await fetch(sceneUrl);
      if (!sceneResp.ok) throw new Error(`HTTP ${sceneResp.status} for taipei_city.scene`);
      const { meta, meshes } = parseManifestMetaAndMeshes(await sceneResp.text());
      if (meshes.length === 0) throw new Error("No mesh entries in manifest");

      let done = 0;
      const objUrls = meshes.map(rel => new URL(rel, sceneUrl).href);
      const objTexts = await Promise.all(objUrls.map(async (u) => {
        const r = await fetch(u);
        if (!r.ok) throw new Error(`HTTP ${r.status} for ${u.split("/").pop()}`);
        const txt = await r.text();
        done++;
        statsEl.textContent = `Fetching OBJ (${done}/${objUrls.length})...`;
        return txt;
      }));

      const mtlUrlSet = new Set();
      for (let i = 0; i < objTexts.length; i++) {
        for (const raw of objTexts[i].split(/\r?\n/)) {
          const line = raw.trim();
          if (line.startsWith("mtllib ")) {
            const rel = line.slice(7).trim();
            if (rel) mtlUrlSet.add(new URL(rel, objUrls[i]).href);
          }
        }
      }
      const mtlMap = new Map();
      statsEl.textContent = `Fetching ${mtlUrlSet.size} MTL...`;
      await Promise.all(Array.from(mtlUrlSet).map(async (mu) => {
        const r = await fetch(mu);
        if (!r.ok) throw new Error(`HTTP ${r.status} for ${mu.split("/").pop()}`);
        parseMtlText(await r.text(), mtlMap, mu);
      }));

      const texUrlMap = new Map(); // resolvedUrl -> rawKey
      for (const m of mtlMap.values()) {
        if (m.mapKdRaw && m.mtlDirUrl) {
          const tu = new URL(m.mapKdRaw, m.mtlDirUrl).href;
          if (!texUrlMap.has(tu)) texUrlMap.set(tu, m.mapKdRaw);
        }
      }
      const texByKey = new Map();
      const textures = [];
      let td = 0;
      statsEl.textContent = `Fetching textures (0/${texUrlMap.size})...`;
      await Promise.all(Array.from(texUrlMap.entries()).map(async ([tu, rawKey]) => {
        const r = await fetch(tu);
        if (!r.ok) return;
        const img = await decodePngBlob(await r.blob());
        const idx = textures.length;
        textures.push(img);
        texByKey.set(rawKey, idx);
        texByKey.set(rawKey.split("/").pop().toLowerCase(), idx);
        td++;
        statsEl.textContent = `Fetching textures (${td}/${texUrlMap.size})...`;
      }));

      statsEl.textContent = "Building SAH BVH...";
      await new Promise(res => setTimeout(res, 16));
      const built = assembleObjScene({ name: "Taipei City (Real OSM)", objTexts, mtlMap, texByKey, textures, manifestMeta: meta });
      if (!built) throw new Error("Failed to assemble triangles");

      realTaipeiSceneObj = built;
      let opt = sceneSel.querySelector('option[value="__real_taipei"]');
      if (!opt) {
        opt = document.createElement("option");
        opt.value = "__real_taipei";
        sceneSel.appendChild(opt);
      }
      opt.textContent = "Taipei City (Real OSM)";
      sceneSel.value = "__real_taipei";
      loadScene("__real_taipei");
    } catch (err) {
      console.error("Real Taipei OSM load failed:", err);
      statsEl.textContent = `OSM fetch failed: ${err.message || err}`;
      if (btnRealTaipei) btnRealTaipei.textContent = prevLabel || "Load Real OSM";
    } finally {
      realTaipeiLoading = false;
      if (btnRealTaipei) btnRealTaipei.disabled = false;
    }
  }
