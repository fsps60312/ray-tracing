  function makeMarbleTexture(size = 128) {
    const data = new Uint8Array(size * size * 4);
    for (let y = 0; y < size; y++) {
      const v = y / size, ty = Math.floor(v * 4), fv = (v * 4) % 1;
      for (let x = 0; x < size; x++) {
        const u = x / size, tx = Math.floor(u * 4), fu = (u * 4) % 1;
        const dark = ((tx + ty) & 1) === 1;
        const w1 = Math.sin(2*Math.PI*(u*2+v) + 1.4*Math.sin(2*Math.PI*(u*3-v*2)));
        const w2 = Math.sin(2*Math.PI*(u*5-v*3) + 0.8*Math.cos(2*Math.PI*(u*2+v*4)));
        const vein = Math.pow(Math.max(0, 1 - Math.abs(w1*0.7+w2*0.3)*3), 2);
        const edge = Math.min(fu, 1-fu, fv, 1-fv);
        let r = dark ? 0.20 : 0.85, g = dark ? 0.25 : 0.82, b = dark ? 0.33 : 0.76;
        const vr = dark ? 0.48 : 0.62, vg = dark ? 0.54 : 0.59, vb = dark ? 0.62 : 0.54;
        r = r*(1-vein*0.65) + vr*vein*0.65;
        g = g*(1-vein*0.65) + vg*vein*0.65;
        b = b*(1-vein*0.65) + vb*vein*0.65;
        if (edge < 0.018) { r = 0.14; g = 0.15; b = 0.17; }
        const i = (y * size + x) * 4;
        data[i] = Math.round(r*255); data[i+1] = Math.round(g*255); data[i+2] = Math.round(b*255); data[i+3] = 255;
      }
    }
    return { w: size, h: size, data };
  }

  function makeWoodTexture(size = 128) {
    const data = new Uint8Array(size * size * 4);
    for (let y = 0; y < size; y++) {
      const v = y / size;
      for (let x = 0; x < size; x++) {
        const u = x / size;
        const warp = 0.16*Math.sin(2*Math.PI*v*2) + 0.06*Math.cos(2*Math.PI*u*3);
        const grain = 0.78*(0.5+0.5*Math.sin(2*Math.PI*(u*7+warp))) + 0.22*(0.5+0.5*Math.sin(2*Math.PI*(u*29+v*3)));
        const i = (y * size + x) * 4;
        data[i] = Math.round((0.26+0.25*grain)*255);
        data[i+1] = Math.round((0.14+0.15*grain)*255);
        data[i+2] = Math.round((0.07+0.09*grain)*255);
        data[i+3] = 255;
      }
    }
    return { w: size, h: size, data };
  }

  function addBoxTris(tris, matIdx, cx, cy, cz, hx, hy, hz) {
    const faces = [
      [[0,0,1],  [[-hx,-hy,hz],[hx,-hy,hz],[hx,hy,hz],[-hx,hy,hz]]],
      [[0,0,-1], [[hx,-hy,-hz],[-hx,-hy,-hz],[-hx,hy,-hz],[hx,hy,-hz]]],
      [[1,0,0],  [[hx,-hy,hz],[hx,-hy,-hz],[hx,hy,-hz],[hx,hy,hz]]],
      [[-1,0,0], [[-hx,-hy,-hz],[-hx,-hy,hz],[-hx,hy,hz],[-hx,hy,-hz]]],
      [[0,1,0],  [[-hx,hy,hz],[hx,hy,hz],[hx,hy,-hz],[-hx,hy,-hz]]],
      [[0,-1,0], [[-hx,-hy,-hz],[hx,-hy,-hz],[hx,-hy,hz],[-hx,-hy,hz]]]
    ];
    const uvs = [[0,0],[1,0],[1,1],[0,1]];
    for (const [n, c] of faces) {
      const p = c.map(q => [cx+q[0], cy+q[1], cz+q[2]]);
      for (const [a,b,d] of [[0,1,2],[0,2,3]]) {
        tris.push({ v0: p[a], e1: vSub(p[b], p[a]), e2: vSub(p[d], p[a]), n0: n, n1: n, n2: n, uv0: uvs[a], uv1: uvs[b], uv2: uvs[d], matIdx });
      }
    }
  }

  function buildSpherePreset(id, name) {
    const p = PRESET_DATA[id];
    return {
      name,
      cam: { target: p.cam.target.slice(), yaw: p.cam.yaw, pitch: p.cam.pitch, distance: p.cam.distance, fov: p.cam.fov },
      sky: p.sky,
      roughness: p.roughness,
      sun: p.sun ? p.sun.slice() : DEFAULT_SUN_DIR.slice(),
      haze: p.haze || 0.0,
      sunDirect: p.sun_direct || 0.0,
      spheres: p.spheres.map(s => s.slice()),
      materials: [],
      tris: [],
      textures: []
    };
  }

  function buildCrystalShrineScene() {
    const p = PRESET_DATA.crystal_shrine;
    const textures = [makeMarbleTexture(128), makeWoodTexture(128)];
    const materials = [
      { albedo: [1,1,1], type: MAT_DIFFUSE, rough: 0, ior: 1.5, emis: 0, texIdx: 0, hasTex: 1, texRect: [0,0,1,1] },
      { albedo: [1,1,1], type: MAT_DIFFUSE, rough: 0, ior: 1.5, emis: 0, texIdx: 1, hasTex: 1, texRect: [0,0,1,1] },
      { albedo: [0.94,0.76,0.36], type: MAT_METAL, rough: 0.08, ior: 1.5, emis: 0, texIdx: -1, hasTex: 0, texRect: [0,0,1,1] },
      { albedo: [0.96,0.99,1.0], type: MAT_DIELECTRIC, rough: 0, ior: 1.52, emis: 0, texIdx: -1, hasTex: 0, texRect: [0,0,1,1] },
      { albedo: [0.78,0.77,0.74], type: MAT_DIFFUSE, rough: 0, ior: 1.5, emis: 0, texIdx: -1, hasTex: 0, texRect: [0,0,1,1] },
      { albedo: [0.78,0.29,0.23], type: MAT_DIFFUSE, rough: 0, ior: 1.5, emis: 0, texIdx: -1, hasTex: 0, texRect: [0,0,1,1] },
      { albedo: [0.18,0.56,0.54], type: MAT_DIFFUSE, rough: 0, ior: 1.5, emis: 0, texIdx: -1, hasTex: 0, texRect: [0,0,1,1] },
      { albedo: [1.0,0.90,0.72], type: MAT_EMISSIVE, rough: 0, ior: 1.0, emis: 9.5, texIdx: -1, hasTex: 0, texRect: [0,0,1,1] }
    ];
    const tris = [];
    addBoxTris(tris, 0, 0, -0.05, 0, 5.2, 0.05, 5.2);
    addBoxTris(tris, 1, 0, 0.14, 0, 1.35, 0.14, 1.35);
    addBoxTris(tris, 1, 0, 0.42, 0, 0.90, 0.14, 0.90);
    addBoxTris(tris, 4, -2.25, 1.85, -1.65, 0.32, 1.85, 0.32);
    addBoxTris(tris, 4,  2.25, 1.85, -1.65, 0.32, 1.85, 0.32);
    addBoxTris(tris, 4, 0, 3.88, -1.65, 2.75, 0.24, 0.38);
    addBoxTris(tris, 5, -1.15, 0.85, -2.15, 0.38, 0.85, 0.22);
    addBoxTris(tris, 6,  1.15, 0.68, -2.15, 0.38, 0.68, 0.22);
    addBoxTris(tris, 7, 0, 3.55, -1.35, 1.55, 0.08, 0.22);

    const rT = makeRotXYZ(18, -14, 8), posT = [0, 0.96, 0];
    const maj = 32, min = 14, R = 0.85, r = 0.22;
    const tv = [], tn = [];
    for (let i = 0; i < maj; i++) {
      const u = i / maj * 2 * Math.PI, cu = Math.cos(u), su = Math.sin(u);
      for (let j = 0; j < min; j++) {
        const v = j / min * 2 * Math.PI, cv = Math.cos(v), sv = Math.sin(v);
        tv.push(vAdd(mulRot(rT, [(R+r*cv)*cu, r*sv, (R+r*cv)*su]), posT));
        tn.push(vNorm(mulRot(rT, [cv*cu, sv, cv*su])));
      }
    }
    for (let i = 0; i < maj; i++) {
      const ni = (i + 1) % maj;
      for (let j = 0; j < min; j++) {
        const nj = (j + 1) % min;
        const a = i*min+j, b = ni*min+j, c = ni*min+nj, d = i*min+nj;
        tris.push({ v0: tv[a], e1: vSub(tv[b], tv[a]), e2: vSub(tv[c], tv[a]), n0: tn[a], n1: tn[b], n2: tn[c], uv0:[0,0], uv1:[0,0], uv2:[0,0], matIdx: 2 });
        tris.push({ v0: tv[a], e1: vSub(tv[c], tv[a]), e2: vSub(tv[d], tv[a]), n0: tn[a], n1: tn[c], n2: tn[d], uv0:[0,0], uv1:[0,0], uv2:[0,0], matIdx: 2 });
      }
    }

    const rG = makeRotXYZ(6, 18, 0), posG = [0, 1.98, 0], scG = 0.92;
    const xfG = q => vAdd(mulRot(rG, [q[0]*scG, q[1]*scG, q[2]*scG]), posG);
    const topV = xfG([0, 1.02, 0]), botV = xfG([0, -0.88, 0]);
    const ring = Array.from({length: 8}, (_, i) => xfG([0.62*Math.cos(i*Math.PI/4), 0.12, 0.62*Math.sin(i*Math.PI/4)]));
    const pushFlat = (a, b, c) => {
      const e1 = vSub(b, a), e2 = vSub(c, a), n = vNorm(vCross(e1, e2));
      tris.push({ v0: a, e1, e2, n0: n, n1: n, n2: n, uv0:[0,0], uv1:[0,0], uv2:[0,0], matIdx: 3 });
    };
    for (let i = 0; i < 8; i++) {
      const a = ring[i], b = ring[(i+1)%8];
      pushFlat(a, b, topV);
      pushFlat(b, a, botV);
    }

    return {
      name: "Crystal Shrine",
      cam: { target: p.cam.target.slice(), yaw: p.cam.yaw, pitch: p.cam.pitch, distance: p.cam.distance, fov: p.cam.fov },
      sky: p.sky,
      roughness: p.roughness,
      sun: p.sun ? p.sun.slice() : DEFAULT_SUN_DIR.slice(),
      haze: p.haze || 0.0,
      sunDirect: p.sun_direct || 0.0,
      spheres: p.spheres.map(s => s.slice()),
      materials,
      tris,
      textures
    };
  }

  function buildTaipeiCityScene() {
    const p = PRESET_DATA.taipei_city;
    const materials = [
      { albedo: [0.54, 0.54, 0.51], type: MAT_DIFFUSE, rough: 0, ior: 1.5, emis: 0, texIdx: -1, hasTex: 0, texRect: [0,0,1,1] }, // 0 basin
      { albedo: [0.20, 0.34, 0.19], type: MAT_DIFFUSE, rough: 0, ior: 1.5, emis: 0, texIdx: -1, hasTex: 0, texRect: [0,0,1,1] }, // 1 mountain
      { albedo: [0.19, 0.42, 0.58], type: MAT_COAT, rough: 0.06, ior: 1.33, emis: 0, texIdx: -1, hasTex: 0, texRect: [0,0,1,1] }, // 2 river
      { albedo: [0.24, 0.44, 0.23], type: MAT_DIFFUSE, rough: 0, ior: 1.5, emis: 0, texIdx: -1, hasTex: 0, texRect: [0,0,1,1] }, // 3 park/foothill
      { albedo: [0.62, 0.76, 0.88], type: MAT_COAT, rough: 0.10, ior: 1.52, emis: 0, texIdx: -1, hasTex: 0, texRect: [0,0,1,1] }, // 4 glass blue
      { albedo: [0.70, 0.64, 0.56], type: MAT_COAT, rough: 0.10, ior: 1.52, emis: 0, texIdx: -1, hasTex: 0, texRect: [0,0,1,1] }, // 5 glass bronze
      { albedo: [0.84, 0.84, 0.82], type: MAT_DIFFUSE, rough: 0, ior: 1.5, emis: 0, texIdx: -1, hasTex: 0, texRect: [0,0,1,1] }, // 6 modern white
      { albedo: [0.46, 0.74, 0.70], type: MAT_COAT, rough: 0.08, ior: 1.52, emis: 0, texIdx: -1, hasTex: 0, texRect: [0,0,1,1] }, // 7 taipei 101
      { albedo: [0.86, 0.84, 0.80], type: MAT_DIFFUSE, rough: 0, ior: 1.5, emis: 0, texIdx: -1, hasTex: 0, texRect: [0,0,1,1] }, // 8 stone
      { albedo: [0.68, 0.18, 0.15], type: MAT_DIFFUSE, rough: 0, ior: 1.5, emis: 0, texIdx: -1, hasTex: 0, texRect: [0,0,1,1] }, // 9 crimson
      { albedo: [0.92, 0.74, 0.30], type: MAT_METAL, rough: 0.14, ior: 1.5, emis: 0, texIdx: -1, hasTex: 0, texRect: [0,0,1,1] }, // 10 gold
      { albedo: [0.14, 0.30, 0.62], type: MAT_DIFFUSE, rough: 0, ior: 1.5, emis: 0, texIdx: -1, hasTex: 0, texRect: [0,0,1,1] }, // 11 roof blue
      { albedo: [0.84, 0.79, 0.71], type: MAT_DIFFUSE, rough: 0, ior: 1.5, emis: 0, texIdx: -1, hasTex: 0, texRect: [0,0,1,1] }, // 12 res cream
      { albedo: [0.74, 0.60, 0.50], type: MAT_DIFFUSE, rough: 0, ior: 1.5, emis: 0, texIdx: -1, hasTex: 0, texRect: [0,0,1,1] }, // 13 res warm
      { albedo: [0.62, 0.64, 0.67], type: MAT_DIFFUSE, rough: 0, ior: 1.5, emis: 0, texIdx: -1, hasTex: 0, texRect: [0,0,1,1] }, // 14 res slate
      { albedo: [0.42, 0.43, 0.46], type: MAT_DIFFUSE, rough: 0, ior: 1.5, emis: 0, texIdx: -1, hasTex: 0, texRect: [0,0,1,1] }  // 15 road/bridge
    ];
    const tris = [];
    // Real Mapzen/SRTM DEM bilinear sampler (injected by tools/build_web.py)
    const hill = (x, z, cx, cz, rx, rz, a) => a * Math.exp(-(((x-cx)/rx)**2 + ((z-cz)/rz)**2));
    const groundY = (x, z) => {
      if (TAIPEI_DEM_GRID && TAIPEI_DEM_GRID.heights_m) {
        const [bx0, bx1, bz0, bz1] = TAIPEI_DEM_GRID.bounds;
        const gnx = TAIPEI_DEM_GRID.nx, gnz = TAIPEI_DEM_GRID.nz;
        const fx = Math.max(0, Math.min(gnx - 1.001, (x - bx0) / (bx1 - bx0) * (gnx - 1)));
        const fz = Math.max(0, Math.min(gnz - 1.001, (z - bz0) / (bz1 - bz0) * (gnz - 1)));
        const i0 = fx | 0, j0 = fz | 0, tx = fx - i0, tz = fz - j0;
        const hs = TAIPEI_DEM_GRID.heights_m;
        const h00 = hs[j0*gnx + i0], h10 = hs[j0*gnx + i0 + 1];
        const h01 = hs[(j0+1)*gnx + i0], h11 = hs[(j0+1)*gnx + i0 + 1];
        return ((h00*(1-tx) + h10*tx)*(1-tz) + (h01*(1-tx) + h11*tx)*tz) / 100;
      }
      let h = 5 + hill(x,z,37,-136,56,44,1080) + hill(x,z,-2,-144,48,38,960) +
              hill(x,z,92,-108,58,42,560) + hill(x,z,62,28,22,16,170) +
              hill(x,z,108,36,46,38,380) + hill(x,z,58,86,64,38,440);
      return h / 100;
    };
    const nx = 30, nz = 34, x0 = -72, x1 = 152, z0 = -182, z1 = 102;
    const dx = (x1 - x0) / nx, dz = (z1 - z0) / nz;
    for (let iz = 0; iz < nz; iz++) {
      for (let ix = 0; ix < nx; ix++) {
        const ax = x0 + ix*dx, bx = ax + dx, az = z0 + iz*dz, bz = az + dz;
        const p0 = [ax, groundY(ax,bz), bz], p1 = [bx, groundY(bx,bz), bz];
        const p2 = [bx, groundY(bx,az), az], p3 = [ax, groundY(ax,az), az];
        const avgM = 0.25*(p0[1]+p1[1]+p2[1]+p3[1])*100;
        const mi = avgM > 95 ? 1 : (avgM > 32 ? 3 : 0);
        const n1 = vNorm(vCross(vSub(p1,p0), vSub(p2,p0)));
        const n2 = vNorm(vCross(vSub(p2,p0), vSub(p3,p0)));
        tris.push({ v0:p0, e1:vSub(p1,p0), e2:vSub(p2,p0), n0:n1, n1:n1, n2:n1, uv0:[0,0], uv1:[1,0], uv2:[1,1], matIdx:mi });
        tris.push({ v0:p0, e1:vSub(p2,p0), e2:vSub(p3,p0), n0:n2, n1:n2, n2:n2, uv0:[0,0], uv1:[1,1], uv2:[0,1], matIdx:mi });
      }
    }
    // Rivers (Tamsui, Keelung, Xindian) + Songshan Airport runway
    const addRibbon = (pts, hw, mi, yOff) => {
      for (let i = 0; i < pts.length - 1; i++) {
        const [ax,az] = pts[i], [bx,bz] = pts[i+1];
        const ex = bx-ax, ez = bz-az, el = Math.hypot(ex,ez) || 1;
        const rx = -ez/el*hw, rz = ex/el*hw;
        const y0l = Math.min(groundY(ax-rx,az-rz),0.14)+yOff, y0r = Math.min(groundY(ax+rx,az+rz),0.14)+yOff;
        const y1r = Math.min(groundY(bx+rx,bz+rz),0.14)+yOff, y1l = Math.min(groundY(bx-rx,bz-rz),0.14)+yOff;
        const p0=[ax-rx,y0l,az-rz], p1=[ax+rx,y0r,az+rz], p2=[bx+rx,y1r,bz+rz], p3=[bx-rx,y1l,bz-rz];
        const n=[0,1,0];
        tris.push({ v0:p0, e1:vSub(p1,p0), e2:vSub(p2,p0), n0:n, n1:n, n2:n, uv0:[0,0], uv1:[1,0], uv2:[1,1], matIdx:mi });
        tris.push({ v0:p0, e1:vSub(p2,p0), e2:vSub(p3,p0), n0:n, n1:n, n2:n, uv0:[0,0], uv1:[1,1], uv2:[0,1], matIdx:mi });
      }
    };
    addRibbon([[-53,-74],[-35,-52],[-17,-27],[-17,0],[-30,25]], 2.2, 2, 0.06);
    addRibbon([[-22,-64],[-2,-40],[18,-31],[47,-27],[68,-11],[106,-9]], 1.3, 2, 0.06);
    addRibbon([[-30,25],[-5,40],[15,57],[19,84]], 1.3, 2, 0.06);
    addRibbon([[22,-25],[48,-22]], 0.7, 15, 0.05); // Songshan runway

    // Dazhi Bridge (crimson arch) + Taipei & Zhongxiao bridges
    addRibbon([[28,-32],[27,-27]], 0.35, 15, 0.16);
    addBoxTris(tris, 9, 27.5, groundY(27.5,-29.5)+0.48, -29.5, 0.08, 0.36, 0.65);
    addRibbon([[-14,-17],[-19,-17]], 0.35, 15, 0.16);
    addRibbon([[-14,-3],[-19,-3]], 0.35, 15, 0.16);

    // Denser 12-district blocks with 7 facade palettes + rooftop penthouses
    const addB = (mi, cx, cz, hx, h, hz, yOff = 0, crown = false) => {
      const gy = groundY(cx, cz) + yOff;
      addBoxTris(tris, mi, cx, gy + h*0.5, cz, hx, h*0.5, hz);
      if (crown && h >= 0.45) addBoxTris(tris, 8, cx, gy + h + 0.04, cz, hx*0.5, 0.04, hz*0.5);
    };
    let seed = 1337;
    const rnd = () => { seed = (seed * 1664525 + 1013904223) >>> 0; return seed / 4294967296; };
    const zones = [
      [48,15,10,9,38,1.9], [24,14,14,12,38,0.85], [2,2,12,12,34,0.8],
      [18,-18,14,12,32,0.8], [46,-6,12,10,28,0.75], [-10,16,9,10,24,0.5],
      [-5,-16,8,10,24,0.5], [66,-28,16,12,26,0.78], [94,6,14,10,24,0.82],
      [12,-58,14,12,22,0.48], [-18,-80,14,12,18,0.42], [36,52,16,12,22,0.52]
    ];
    for (const [cx, cz, rx, rz, cnt, maxH] of zones) {
      for (let i = 0; i < cnt; i++) {
        const bx = cx + (rnd()*2 - 1)*rx, bz = cz + (rnd()*2 - 1)*rz;
        if (Math.hypot(bx - 47.8, bz - 15.3) < 2.4) continue;
        const h = 0.22 + rnd()*rnd()*maxH;
        const hw = 0.42 + rnd()*0.95;
        const mi = h > 1.0 ? (i%2===0 ? 4 : 5) : (h > 0.55 ? (i%2===0 ? 6 : 5) : [12,13,14][i%3]);
        addB(mi, bx, bz, hw, h, hw*(0.7+rnd()*0.6), 0, h > 0.65);
      }
    }
    // Iconic landmarks (Taipei 101, Nan Shan, Sky Tower, Fubon A25, Shin Kong, Dome, CKS, Grand Hotel, Presidential Office, TPAC, TMC)
    addB(7, 47.8, 15.3, 0.52, 1.13, 0.52);
    for (let i = 0; i < 8; i++) addB(7, 47.8, 15.3, 0.34, 0.34, 0.34, 1.13 + i*0.34);
    addB(8, 47.8, 15.3, 0.08, 1.25, 0.08, 3.85);
    addB(4, 50.8, 15.0, 0.32, 2.72, 0.28, 0, true);
    addB(5, 48.7, 13.2, 0.28, 2.80, 0.25, 0, true);
    addB(4, 52.9, 10.0, 0.32, 2.66, 0.26, 0, true);
    addB(6, 49.9, 8.8, 0.30, 2.12, 0.25, 0, true);
    addB(6, -2.0, 1.7, 0.28, 2.44, 0.24, 0, true);
    addB(8, 4.8, 14.6, 0.52, 0.44, 0.52);
    addB(11, 4.8, 14.6, 0.46, 0.32, 0.46, 0.44);
    addB(9, 9.2, -34.2, 0.85, 0.48, 0.32);
    addB(10, 9.2, -34.2, 0.98, 0.26, 0.42, 0.48);
    addB(9, -5.2, 8.6, 0.65, 0.26, 0.40);
    addB(9, -5.2, 8.6, 0.14, 0.32, 0.14, 0.26);
    addB(8, 0.0, 0.0, 0.78, 0.32, 0.56);
    addB(6, 8.0, -40.7, 0.36, 0.48, 0.34); // TPAC cube
    addB(8, 91.6, -5.3, 0.60, 0.38, 0.42); // TMC

    return {
      name: "Taipei City",
      cam: { target: p.cam.target.slice(), yaw: p.cam.yaw, pitch: p.cam.pitch, distance: p.cam.distance, fov: p.cam.fov },
      sky: p.sky,
      roughness: p.roughness,
      sun: p.sun ? p.sun.slice() : DEFAULT_SUN_DIR.slice(),
      haze: p.haze || 0.0,
      sunDirect: p.sun_direct || 0.0,
      spheres: p.spheres.map(s => s.slice()),
      materials,
      tris,
      textures: []
    };
  }

  const SCENES = {
    showcase: () => buildSpherePreset("showcase", "Studio Spheres"),
    cornell_orbs: () => buildSpherePreset("cornell_orbs", "Prism Atrium"),
    crystal_shrine: buildCrystalShrineScene,
    taipei_city: buildTaipeiCityScene
  };
