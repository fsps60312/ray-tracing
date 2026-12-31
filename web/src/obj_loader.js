  // Client-side Wavefront .OBJ / .MTL / .PNG loader
  async function decodePngFile(file) {
    const bmp = await createImageBitmap(file);
    const c = document.createElement("canvas");
    c.width = bmp.width; c.height = bmp.height;
    const g = c.getContext("2d");
    g.drawImage(bmp, 0, 0);
    const id = g.getImageData(0, 0, bmp.width, bmp.height);
    if (bmp.close) bmp.close();
    return { w: id.width, h: id.height, data: new Uint8Array(id.data.buffer) };
  }

  function parseMtlText(text, outMap) {
    let cur = null;
    for (const raw of text.split(/\r?\n/)) {
      const line = raw.trim();
      if (!line || line.startsWith("#")) continue;
      const parts = line.split(/\s+/);
      const key = parts[0];
      if (key === "newmtl") {
        cur = { kd: [0.78,0.78,0.78], ke: [0,0,0], ks: [0,0,0], ns: 0, pr: -1, pm: -1, ni: 1.5, d: 1, illum: 2, mapKd: "" };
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
        else if (key === "map_Kd") cur.mapKd = line.slice(6).trim().split(/[\\/]/).pop().toLowerCase();
      }
    }
  }

  async function loadUserFiles(fileList) {
    const files = Array.from(fileList);
    const objFiles = files.filter(f => f.name.toLowerCase().endsWith(".obj"));
    if (objFiles.length === 0) return;

    const mtlMap = new Map();
    for (const f of files.filter(f => f.name.toLowerCase().endsWith(".mtl"))) {
      parseMtlText(await f.text(), mtlMap);
    }
    const texByName = new Map();
    const textures = [];
    for (const f of files.filter(f => f.name.toLowerCase().endsWith(".png"))) {
      try {
        const img = await decodePngFile(f);
        texByName.set(f.name.toLowerCase(), textures.length);
        textures.push(img);
      } catch (err) { console.warn("PNG decode failed:", f.name, err); }
    }

    const materials = [];
    const matCache = new Map();
    const getMat = (name) => {
      if (matCache.has(name)) return matCache.get(name);
      const d = mtlMap.get(name) || { kd:[0.78,0.78,0.78], ke:[0,0,0], ks:[0,0,0], ns:0, pr:-1, pm:-1, ni:1.5, d:1, illum:2, mapKd:"" };
      let type = MAT_DIFFUSE, albedo = d.kd.slice(), emis = 0;
      const keMax = Math.max(d.ke[0], d.ke[1], d.ke[2]);
      if (keMax > 1e-4) { type = MAT_EMISSIVE; emis = keMax; albedo = d.ke.map(x => x / keMax); }
      else if (d.d < 0.85 || d.illum === 4 || d.illum === 6 || d.illum === 7) type = MAT_DIELECTRIC;
      else if (d.pm >= 0.5 || d.illum === 3 || d.illum === 5 || Math.max(d.ks[0],d.ks[1],d.ks[2]) > 0.5) type = MAT_METAL;
      const rough = d.pr >= 0 ? Math.max(0, Math.min(1, d.pr)) : Math.max(0, Math.min(1, Math.sqrt(2 / (Math.max(d.ns,0)+2))));
      const texIdx = (d.mapKd && texByName.has(d.mapKd)) ? texByName.get(d.mapKd) : -1;
      const idx = materials.length;
      materials.push({ albedo, type, rough, ior: Math.max(1, Math.min(2.5, d.ni)), emis, texIdx, hasTex: texIdx >= 0 ? 1 : 0, texRect: [0,0,1,1] });
      matCache.set(name, idx);
      return idx;
    };

    const tris = [];
    let bx0=1e30,by0=1e30,bz0=1e30,bx1=-1e30,by1=-1e30,bz1=-1e30;
    for (const objFile of objFiles) {
      const text = await objFile.text();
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
    if (tris.length === 0) return;

    const cx = (bx0+bx1)*0.5, cy = (by0+by1)*0.5, cz = (bz0+bz1)*0.5;
    const rad = Math.max(0.25, 0.5*Math.hypot(bx1-bx0, by1-by0, bz1-bz0));
    customSceneObj = {
      name: objFiles[0].name,
      cam: { target: [cx, cy, cz], yaw: 0.45, pitch: 0.3, distance: Math.max(1.5, Math.min(350, rad*2.8)), fov: 45 },
      sky: 1.0, roughness: 0.08,
      spheres: [
        [cx, by0 - 80, cz, 80, 0.45, 0.47, 0.52, MAT_DIFFUSE, 0, 1, 0, 0],
        [cx - rad*1.4, cy + rad*2.6, cz + rad*1.6, rad*0.7, 1.0, 0.9, 0.74, MAT_EMISSIVE, 0, 1, 6.0, 0]
      ],
      materials, tris, textures
    };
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
