  const MAT_DIFFUSE = 0, MAT_METAL = 1, MAT_EMISSIVE = 2, MAT_DIELECTRIC = 3;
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

  // BVH builder (matches src/scene/bvh.cpp; max depth 28, leaf <= 4)
  function buildBvh(tris) {
    const nodes = [];
    if (tris.length === 0) return nodes;
    const cent = t => [
      t.v0[0] + (t.e1[0] + t.e2[0]) / 3,
      t.v0[1] + (t.e1[1] + t.e2[1]) / 3,
      t.v0[2] + (t.e1[2] + t.e2[2]) / 3
    ];
    function rec(nodeIdx, begin, end, depth) {
      let bx0 = 1e30, by0 = 1e30, bz0 = 1e30, bx1 = -1e30, by1 = -1e30, bz1 = -1e30;
      let cx0 = 1e30, cy0 = 1e30, cz0 = 1e30, cx1 = -1e30, cy1 = -1e30, cz1 = -1e30;
      for (let i = begin; i < end; i++) {
        const t = tris[i];
        const v0 = t.v0, v1 = vAdd(v0, t.e1), v2 = vAdd(v0, t.e2);
        for (const p of [v0, v1, v2]) {
          if (p[0] < bx0) bx0 = p[0]; if (p[1] < by0) by0 = p[1]; if (p[2] < bz0) bz0 = p[2];
          if (p[0] > bx1) bx1 = p[0]; if (p[1] > by1) by1 = p[1]; if (p[2] > bz1) bz1 = p[2];
        }
        const c = cent(t);
        if (c[0] < cx0) cx0 = c[0]; if (c[1] < cy0) cy0 = c[1]; if (c[2] < cz0) cz0 = c[2];
        if (c[0] > cx1) cx1 = c[0]; if (c[1] > cy1) cy1 = c[1]; if (c[2] > cz1) cz1 = c[2];
      }
      const pad = 1e-4;
      const count = end - begin;
      if (count <= 4 || depth >= 28) {
        nodes[nodeIdx] = { bmin: [bx0-pad, by0-pad, bz0-pad], left: begin, bmax: [bx1+pad, by1+pad, bz1+pad], count };
        return;
      }
      const ex = cx1 - cx0, ey = cy1 - cy0, ez = cz1 - cz0;
      const axis = (ey > ex && ey >= ez) ? 1 : ((ez > ex && ez > ey) ? 2 : 0);
      const split = 0.5 * ([cx0, cy0, cz0][axis] + [cx1, cy1, cz1][axis]);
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
      nodes[nodeIdx] = { bmin: [bx0-pad, by0-pad, bz0-pad], left: leftIdx, bmax: [bx1+pad, by1+pad, bz1+pad], count: 0 };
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
    while (aw < target && aw < 2048) aw *= 2;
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
      if (m.texIdx >= 0 && m.texIdx < pls.length) {
        const p = pls[m.texIdx];
        m.texRect = [(p.x + 0.5) / aw, (p.y + 0.5) / ah, Math.max(p.w - 1, 1) / aw, Math.max(p.h - 1, 1) / ah];
        m.hasTex = 1;
      } else {
        m.hasTex = 0;
      }
    }
    return { w: aw, h: ah, data };
  }
