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
      spheres: p.spheres.map(s => s.slice()),
      materials,
      tris,
      textures
    };
  }

  function buildTaipeiCityScene() {
    const p = PRESET_DATA.taipei_city;
    const materials = [
      { albedo: [0.46, 0.47, 0.45], type: MAT_DIFFUSE, rough: 0, ior: 1.5, emis: 0, texIdx: -1, hasTex: 0, texRect: [0,0,1,1] }, // 0 basin
      { albedo: [0.19, 0.34, 0.19], type: MAT_DIFFUSE, rough: 0, ior: 1.5, emis: 0, texIdx: -1, hasTex: 0, texRect: [0,0,1,1] }, // 1 mountain
      { albedo: [0.19, 0.39, 0.52], type: MAT_METAL, rough: 0.14, ior: 1.33, emis: 0, texIdx: -1, hasTex: 0, texRect: [0,0,1,1] }, // 2 river
      { albedo: [0.22, 0.44, 0.22], type: MAT_DIFFUSE, rough: 0, ior: 1.5, emis: 0, texIdx: -1, hasTex: 0, texRect: [0,0,1,1] }, // 3 park
      { albedo: [0.50, 0.66, 0.80], type: MAT_METAL, rough: 0.22, ior: 1.5, emis: 0, texIdx: -1, hasTex: 0, texRect: [0,0,1,1] }, // 4 glass tower
      { albedo: [0.66, 0.65, 0.62], type: MAT_DIFFUSE, rough: 0, ior: 1.5, emis: 0, texIdx: -1, hasTex: 0, texRect: [0,0,1,1] }, // 5 commercial
      { albedo: [0.76, 0.72, 0.66], type: MAT_DIFFUSE, rough: 0, ior: 1.5, emis: 0, texIdx: -1, hasTex: 0, texRect: [0,0,1,1] }, // 6 residential
      { albedo: [0.42, 0.72, 0.68], type: MAT_METAL, rough: 0.16, ior: 1.5, emis: 0, texIdx: -1, hasTex: 0, texRect: [0,0,1,1] }, // 7 taipei 101
      { albedo: [0.88, 0.86, 0.82], type: MAT_DIFFUSE, rough: 0, ior: 1.5, emis: 0, texIdx: -1, hasTex: 0, texRect: [0,0,1,1] }, // 8 stone
      { albedo: [0.68, 0.16, 0.14], type: MAT_DIFFUSE, rough: 0, ior: 1.5, emis: 0, texIdx: -1, hasTex: 0, texRect: [0,0,1,1] }, // 9 crimson
      { albedo: [0.92, 0.74, 0.30], type: MAT_METAL, rough: 0.14, ior: 1.5, emis: 0, texIdx: -1, hasTex: 0, texRect: [0,0,1,1] }, // 10 gold
      { albedo: [0.14, 0.30, 0.62], type: MAT_DIFFUSE, rough: 0, ior: 1.5, emis: 0, texIdx: -1, hasTex: 0, texRect: [0,0,1,1] }  // 11 roof blue
    ];
    const tris = [];
    // Terrain heightfield (Taipei Basin + Yangmingshan/Nangang/Wenshan mountains)
    const hill = (x, z, cx, cz, rx, rz, a) => a * Math.exp(-(((x-cx)/rx)**2 + ((z-cz)/rz)**2));
    const groundY = (x, z) => {
      let h = 5 + hill(x,z,37,-136,56,44,1080) + hill(x,z,-2,-144,48,38,960) +
              hill(x,z,92,-108,58,42,560) + hill(x,z,62,28,22,16,170) +
              hill(x,z,108,36,46,38,380) + hill(x,z,58,86,64,38,440) + hill(x,z,9.2,-34.2,11,6.5,62);
      const d = Math.hypot((x-18)/56, (z+2)/40);
      if (d < 1) h = 5*(1-d*d) + h*d*d;
      return h / 100;
    };
    const nx = 22, nz = 26, x0 = -72, x1 = 152, z0 = -182, z1 = 102;
    const dx = (x1 - x0) / nx, dz = (z1 - z0) / nz;
    for (let iz = 0; iz < nz; iz++) {
      for (let ix = 0; ix < nx; ix++) {
        const ax = x0 + ix*dx, bx = ax + dx, az = z0 + iz*dz, bz = az + dz;
        const p0 = [ax, groundY(ax,bz), bz], p1 = [bx, groundY(bx,bz), bz];
        const p2 = [bx, groundY(bx,az), az], p3 = [ax, groundY(ax,az), az];
        const avgY = 0.25*(p0[1]+p1[1]+p2[1]+p3[1]);
        const mi = avgY > 0.35 ? 1 : 0;
        const n1 = vNorm(vCross(vSub(p1,p0), vSub(p2,p0)));
        const n2 = vNorm(vCross(vSub(p2,p0), vSub(p3,p0)));
        tris.push({ v0:p0, e1:vSub(p1,p0), e2:vSub(p2,p0), n0:n1, n1:n1, n2:n1, uv0:[0,0], uv1:[1,0], uv2:[1,1], matIdx:mi });
        tris.push({ v0:p0, e1:vSub(p2,p0), e2:vSub(p3,p0), n0:n2, n1:n2, n2:n2, uv0:[0,0], uv1:[1,1], uv2:[0,1], matIdx:mi });
      }
    }
    // Rivers (Tamsui, Keelung, Xindian)
    const addRibbon = (pts, hw) => {
      for (let i = 0; i < pts.length - 1; i++) {
        const [ax,az] = pts[i], [bx,bz] = pts[i+1];
        const ex = bx-ax, ez = bz-az, el = Math.hypot(ex,ez) || 1;
        const rx = -ez/el*hw, rz = ex/el*hw;
        const p0=[ax-rx,groundY(ax-rx,az-rz)+0.04,az-rz], p1=[ax+rx,groundY(ax+rx,az+rz)+0.04,az+rz];
        const p2=[bx+rx,groundY(bx+rx,bz+rz)+0.04,bz+rz], p3=[bx-rx,groundY(bx-rx,bz-rz)+0.04,bz-rz];
        const n=[0,1,0];
        tris.push({ v0:p0, e1:vSub(p1,p0), e2:vSub(p2,p0), n0:n, n1:n, n2:n, uv0:[0,0], uv1:[1,0], uv2:[1,1], matIdx:2 });
        tris.push({ v0:p0, e1:vSub(p2,p0), e2:vSub(p3,p0), n0:n, n1:n, n2:n, uv0:[0,0], uv1:[1,1], uv2:[0,1], matIdx:2 });
      }
    };
    addRibbon([[-53,-74],[-35,-52],[-17,-27],[-17,0],[-30,25]], 2.4);
    addRibbon([[-22,-64],[-2,-40],[18,-31],[47,-27],[68,-11],[106,-9]], 1.4);
    addRibbon([[-30,25],[-5,40],[15,57],[19,84]], 1.4);

    // Compact city-wide skyline blocks across all 12 districts (deterministic pseudo-random)
    const addB = (mi, cx, cz, hx, h, hz, yOff = 0) => addBoxTris(tris, mi, cx, groundY(cx,cz)+yOff+h*0.5, cz, hx, h*0.5, hz);
    let seed = 1337;
    const rnd = () => { seed = (seed * 1664525 + 1013904223) >>> 0; return seed / 4294967296; };
    const zones = [
      [48,15,10,9,18,1.8,4], [24,14,14,12,18,0.8,5], [2,2,12,12,16,0.75,5],
      [18,-18,14,12,16,0.8,5], [46,-6,12,10,14,0.75,5], [-10,16,9,10,12,0.5,6],
      [-5,-16,8,10,12,0.5,6], [66,-28,16,12,14,0.75,4], [94,6,14,10,12,0.8,4],
      [12,-58,14,12,12,0.45,6], [-18,-80,14,12,10,0.4,6], [36,52,16,12,12,0.5,6]
    ];
    for (const [cx, cz, rx, rz, cnt, maxH, mi] of zones) {
      for (let i = 0; i < cnt; i++) {
        const bx = cx + (rnd()*2 - 1)*rx, bz = cz + (rnd()*2 - 1)*rz;
        if (Math.hypot(bx - 47.8, bz - 15.3) < 2.4) continue;
        const h = 0.25 + rnd()*rnd()*maxH;
        const hw = 0.45 + rnd()*0.95;
        addB(h > 1.1 ? 4 : mi, bx, bz, hw, h, hw*(0.7+rnd()*0.6));
      }
    }
    // Iconic landmarks (Taipei 101, Nan Shan, Sky Tower, Fubon A25, Shin Kong, CKS, Grand Hotel)
    addB(7, 47.8, 15.3, 0.52, 1.13, 0.52);
    for (let i = 0; i < 8; i++) addB(7, 47.8, 15.3, 0.34, 0.34, 0.34, 1.13 + i*0.34);
    addB(8, 47.8, 15.3, 0.08, 1.25, 0.08, 3.85);
    addB(4, 50.8, 15.0, 0.32, 2.72, 0.28);
    addB(4, 48.7, 13.2, 0.28, 2.80, 0.25);
    addB(4, 52.9, 10.0, 0.32, 2.66, 0.26);
    addB(4, 49.9, 8.8, 0.30, 2.12, 0.25);
    addB(5, -2.0, 1.7, 0.28, 2.44, 0.24);
    addB(8, 4.8, 14.6, 0.52, 0.44, 0.52);
    addB(11, 4.8, 14.6, 0.46, 0.32, 0.46, 0.44);
    addB(9, 9.2, -34.2, 0.85, 0.48, 0.32);
    addB(10, 9.2, -34.2, 0.98, 0.26, 0.42, 0.48);

    return {
      name: "Taipei City",
      cam: { target: p.cam.target.slice(), yaw: p.cam.yaw, pitch: p.cam.pitch, distance: p.cam.distance, fov: p.cam.fov },
      sky: p.sky,
      roughness: p.roughness,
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
