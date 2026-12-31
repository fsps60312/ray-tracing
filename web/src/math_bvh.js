  const MAT_DIFFUSE = 0, MAT_METAL = 1, MAT_EMISSIVE = 2, MAT_DIELECTRIC = 3, MAT_COAT = 4;
  const DEFAULT_SUN_DIR = [-0.460179, 0.664703, 0.562441];
  const DATA_TEX_W = 1024;

  function vSub(a, b) { return [a[0]-b[0], a[1]-b[1], a[2]-b[2]]; }
  function vAdd(a, b) { return [a[0]+b[0], a[1]+b[1], a[2]+b[2]]; }
  function vCross(a, b) { return [a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0]]; }
  function vNorm(a) {
    const l = Math.hypot(a[0], a[1], a[2]);
    return l > 1e-8 ? [a[0]/l, a[1]/l, a[2]/l] : [0, 1, 0];
  }
  function makeRotXYZ(rxDeg, ryDeg, rzDeg) {
    const d = Math.PI / 180;
    const cx = Math.cos(rxDeg*d), sx = Math.sin(rxDeg*d);
    const cy = Math.cos(ryDeg*d), sy = Math.sin(ryDeg*d);
    const cz = Math.cos(rzDeg*d), sz = Math.sin(rzDeg*d);
    return [
      [cz*cy, cz*sy*sx - sz*cx, cz*sy*cx + sz*sx],
      [sz*cy, sz*sy*sx + cz*cx, sz*sy*cx - cz*sx],
      [-sy,   cy*sx,            cy*cx]
    ];
  }
  function mulRot(r, v) {
    return [
      r[0][0]*v[0] + r[0][1]*v[1] + r[0][2]*v[2],
      r[1][0]*v[0] + r[1][1]*v[1] + r[1][2]*v[2],
      r[2][0]*v[0] + r[2][1]*v[1] + r[2][2]*v[2]
    ];
  }

  // BVH builder (matches src/scene/bvh.cpp; 8-bin SAH, max depth 48, leaf <= 4)
  function buildBvh(tris) {
    const nodes = [];
    if (tris.length === 0) return nodes;
    const K_BINS = 8;
    const cent = t => [
      t.v0[0] + (t.e1[0] + t.e2[0]) / 3,
      t.v0[1] + (t.e1[1] + t.e2[1]) / 3,
      t.v0[2] + (t.e1[2] + t.e2[2]) / 3
    ];
    const halfArea = b => {
      if (b[0] > b[3]) return 0;
      const ex = b[3] - b[0], ey = b[4] - b[1], ez = b[5] - b[2];
      return ex * ey + ey * ez + ez * ex;
    };
    const growTri = (b, t) => {
      const x0 = t.v0[0], y0 = t.v0[1], z0 = t.v0[2];
      const x1 = x0 + t.e1[0], y1 = y0 + t.e1[1], z1 = z0 + t.e1[2];
      const x2 = x0 + t.e2[0], y2 = y0 + t.e2[1], z2 = z0 + t.e2[2];
      if (x0 < b[0]) b[0] = x0; if (y0 < b[1]) b[1] = y0; if (z0 < b[2]) b[2] = z0;
      if (x0 > b[3]) b[3] = x0; if (y0 > b[4]) b[4] = y0; if (z0 > b[5]) b[5] = z0;
      if (x1 < b[0]) b[0] = x1; if (y1 < b[1]) b[1] = y1; if (z1 < b[2]) b[2] = z1;
      if (x1 > b[3]) b[3] = x1; if (y1 > b[4]) b[4] = y1; if (z1 > b[5]) b[5] = z1;
      if (x2 < b[0]) b[0] = x2; if (y2 < b[1]) b[1] = y2; if (z2 < b[2]) b[2] = z2;
      if (x2 > b[3]) b[3] = x2; if (y2 > b[4]) b[4] = y2; if (z2 > b[5]) b[5] = z2;
    };
    const growBox = (dst, src) => {
      if (src[0] > src[3]) return;
      if (src[0] < dst[0]) dst[0] = src[0]; if (src[1] < dst[1]) dst[1] = src[1]; if (src[2] < dst[2]) dst[2] = src[2];
      if (src[3] > dst[3]) dst[3] = src[3]; if (src[4] > dst[4]) dst[4] = src[4]; if (src[5] > dst[5]) dst[5] = src[5];
    };
    function rec(nodeIdx, begin, end, depth) {
      const box = [1e30, 1e30, 1e30, -1e30, -1e30, -1e30];
      let cx0 = 1e30, cy0 = 1e30, cz0 = 1e30, cx1 = -1e30, cy1 = -1e30, cz1 = -1e30;
      for (let i = begin; i < end; i++) {
        const t = tris[i];
        growTri(box, t);
        const c = cent(t);
        if (c[0] < cx0) cx0 = c[0]; if (c[1] < cy0) cy0 = c[1]; if (c[2] < cz0) cz0 = c[2];
        if (c[0] > cx1) cx1 = c[0]; if (c[1] > cy1) cy1 = c[1]; if (c[2] > cz1) cz1 = c[2];
      }
      const pad = 1e-4;
      const count = end - begin;
      if (count <= 4 || depth >= 48) {
        nodes[nodeIdx] = { bmin: [box[0]-pad, box[1]-pad, box[2]-pad], left: begin, bmax: [box[3]+pad, box[4]+pad, box[5]+pad], count };
        return;
      }

      let bestAxis = -1, bestSplit = 0, bestCost = Infinity;
      if (count > 16) {
        const cmins = [cx0, cy0, cz0], cmaxs = [cx1, cy1, cz1];
        for (let axis = 0; axis < 3; axis++) {
          const cmin = cmins[axis], span = cmaxs[axis] - cmin;
          if (span < 1e-6) continue;
          const bins = Array.from({ length: K_BINS }, () => ({ b: [1e30, 1e30, 1e30, -1e30, -1e30, -1e30], n: 0 }));
          const scale = K_BINS / span;
          for (let i = begin; i < end; i++) {
            const c = cent(tris[i])[axis];
            const bi = Math.max(0, Math.min(K_BINS - 1, ((c - cmin) * scale) | 0));
            growTri(bins[bi].b, tris[i]);
            bins[bi].n++;
          }
          const lArea = new Float64Array(K_BINS - 1), lCnt = new Int32Array(K_BINS - 1);
          const lb = [1e30, 1e30, 1e30, -1e30, -1e30, -1e30];
          let ls = 0;
          for (let i = 0; i < K_BINS - 1; i++) {
            growBox(lb, bins[i].b); ls += bins[i].n;
            lArea[i] = halfArea(lb); lCnt[i] = ls;
          }
          const rb = [1e30, 1e30, 1e30, -1e30, -1e30, -1e30];
          let rs = 0;
          for (let i = K_BINS - 1; i > 0; i--) {
            growBox(rb, bins[i].b); rs += bins[i].n;
            const lc = lCnt[i - 1];
            if (lc === 0 || rs === 0) continue;
            const cost = lc * lArea[i - 1] + rs * halfArea(rb);
            if (cost < bestCost) {
              bestCost = cost; bestAxis = axis;
              bestSplit = cmin + (i / K_BINS) * span;
            }
          }
        }
      }

      let axis = bestAxis, split = bestSplit;
      if (axis < 0) {
        const ex = cx1 - cx0, ey = cy1 - cy0, ez = cz1 - cz0;
        axis = (ey > ex && ey >= ez) ? 1 : ((ez > ex && ez > ey) ? 2 : 0);
        split = 0.5 * ([cx0, cy0, cz0][axis] + [cx1, cy1, cz1][axis]);
      }

      let mid = begin;
      for (let i = begin; i < end; i++) {
        if (cent(tris[i])[axis] < split) {
          const tmp = tris[mid]; tris[mid] = tris[i]; tris[i] = tmp;
          mid++;
        }
      }
      if (mid === begin || mid === end) {
        const slice = tris.slice(begin, end).sort((a, b) => cent(a)[axis] - cent(b)[axis]);
        for (let i = 0; i < slice.length; i++) tris[begin + i] = slice[i];
        mid = begin + ((count / 2) | 0);
      }
      const leftIdx = nodes.length;
      nodes.push(null, null);
      nodes[nodeIdx] = { bmin: [box[0]-pad, box[1]-pad, box[2]-pad], left: leftIdx, bmax: [box[3]+pad, box[4]+pad, box[5]+pad], count: 0 };
      rec(leftIdx, begin, mid, depth + 1);
      rec(leftIdx + 1, mid, end, depth + 1);
    }
    nodes.push(null);
    rec(0, 0, tris.length, 0);
    return nodes;
  }

  // Shelf-pack ImageData/RGBA textures into a single RGBA8 atlas
  function packAtlas(textures, materials) {
    if (!textures || textures.length === 0) {
      return { w: 1, h: 1, data: new Uint8Array([255, 255, 255, 255]) };
    }
    const pad = 2;
    let maxW = 0, area = 0;
    for (const t of textures) {
      maxW = Math.max(maxW, t.w + pad);
      area += (t.w + pad) * (t.h + pad);
    }
    let aw = 64;
    const target = Math.max(maxW, Math.ceil(Math.sqrt(area)));
    while (aw < target && aw < 4096) aw *= 2;
    let cx = 1, cy = 1, sh = 0;
    const pls = textures.map(t => {
      if (cx + t.w + pad > aw && cx > 1) { cx = 1; cy += sh + pad; sh = 0; }
      const p = { x: cx, y: cy, w: t.w, h: t.h };
      cx += t.w + pad; sh = Math.max(sh, t.h);
      return p;
    });
    const ah = Math.max(1, cy + sh + pad);
    const data = new Uint8Array(aw * ah * 4);
    data.fill(255);
    for (let i = 0; i < textures.length; i++) {
      const t = textures[i], p = pls[i];
      for (let y = 0; y < t.h; y++) {
        const src = y * t.w * 4;
        const dst = ((p.y + y) * aw + p.x) * 4;
        data.set(t.data.subarray(src, src + t.w * 4), dst);
      }
    }
    for (const m of materials) {
      let flags = 0;
      if (m.texIdx >= 0 && m.texIdx < pls.length) {
        const p = pls[m.texIdx];
        m.texRect = [(p.x + 0.5) / aw, (p.y + 0.5) / ah, Math.max(p.w - 1, 1) / aw, Math.max(p.h - 1, 1) / ah];
        flags |= 1;
      }
      if (m.emTexIdx >= 0 && m.emTexIdx < pls.length) {
        const p = pls[m.emTexIdx];
        m.emissiveRect = [(p.x + 0.5) / aw, (p.y + 0.5) / ah, Math.max(p.w - 1, 1) / aw, Math.max(p.h - 1, 1) / ah];
        flags |= 2;
      } else if (!m.emissiveRect) {
        m.emissiveRect = [0, 0, 1, 1];
      }
      m.hasTex = flags;
    }
    return { w: aw, h: ah, data };
  }
