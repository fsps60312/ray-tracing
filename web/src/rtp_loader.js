  // RTP1 Parametric Blueprint Loader, C++-Parity Procedural Multi-LOD Generators & Flat SAH BVH/TLAS
  // Zero per-triangle / per-building JS objects so 125,952+ buildings rebuild fast with minimal GC.

  function createTriSink(initCapTris = 4096) {
    return {
      data: new Float32Array(Math.max(64, initCapTris) * 28),
      count: 0,
      ensure(extraTris) {
        const need = (this.count + extraTris) * 28;
        if (need <= this.data.length) return;
        let next = this.data.length * 2;
        while (next < need) next *= 2;
        const n = new Float32Array(next);
        n.set(this.data.subarray(0, this.count * 28));
        this.data = n;
      },
      pushTri(matIdx, x0, y0, z0, x1, y1, z1, x2, y2, z2, u0, v0, u1, v1, u2, v2) {
        const e1x = x1 - x0, e1y = y1 - y0, e1z = z1 - z0;
        const e2x = x2 - x0, e2y = y2 - y0, e2z = z2 - z0;
        const cx = e1y * e2z - e1z * e2y;
        const cy = e1z * e2x - e1x * e2z;
        const cz = e1x * e2y - e1y * e2x;
        const len = Math.sqrt(cx * cx + cy * cy + cz * cz);
        if (len < 1e-10) return;
        this.ensure(1);
        const inv = 1.0 / len;
        const nx = cx * inv, ny = cy * inv, nz = cz * inv;
        const d = this.data;
        const o = this.count * 28;
        d[o+0]=x0; d[o+1]=y0; d[o+2]=z0; d[o+3]=u0;
        d[o+4]=e1x; d[o+5]=e1y; d[o+6]=e1z; d[o+7]=v0;
        d[o+8]=e2x; d[o+9]=e2y; d[o+10]=e2z; d[o+11]=u1;
        d[o+12]=nx; d[o+13]=ny; d[o+14]=nz; d[o+15]=v1;
        d[o+16]=nx; d[o+17]=ny; d[o+18]=nz; d[o+19]=u2;
        d[o+20]=nx; d[o+21]=ny; d[o+22]=nz; d[o+23]=v2;
        d[o+24]=matIdx; d[o+25]=0; d[o+26]=0; d[o+27]=0;
        this.count++;
      },
      pushQuad(matIdx, x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3, u0, v0, u1, v1, u2, v2, u3, v3) {
        this.pushTri(matIdx, x0, y0, z0, x1, y1, z1, x2, y2, z2, u0, v0, u1, v1, u2, v2);
        this.pushTri(matIdx, x0, y0, z0, x2, y2, z2, x3, y3, z3, u0, v0, u2, v2, u3, v3);
      },
      appendRaw(arr, cnt) {
        if (cnt <= 0) return;
        this.ensure(cnt);
        this.data.set(arr.subarray(0, cnt * 28), this.count * 28);
        this.count += cnt;
      },
      finish() {
        return this.data.subarray(0, this.count * 28);
      }
    };
  }

  // Zero-allocation iterative 8-bin SAH BVH builder matching src/scene/bvh.cpp 1:1
  function buildFlatBvh(count, bminX, bminY, bminZ, bmaxX, bmaxY, bmaxZ, cx, cy, cz, perm, maxLeaf = 4, maxDepth = 48) {
    if (count <= 0) return { nodes: new Float32Array(0), nodeCount: 0 };
    const K_BINS = 8;
    let nodes = new Float32Array(Math.max(64, count * 2) * 8);
    let nodeCount = 1;
    const growNodes = (need) => {
      if (need * 8 <= nodes.length) return;
      let next = nodes.length * 2;
      while (next < need * 8) next *= 2;
      const nn = new Float32Array(next);
      nn.set(nodes.subarray(0, nodeCount * 8));
      nodes = nn;
    };

    const binMinX = new Float32Array(K_BINS), binMinY = new Float32Array(K_BINS), binMinZ = new Float32Array(K_BINS);
    const binMaxX = new Float32Array(K_BINS), binMaxY = new Float32Array(K_BINS), binMaxZ = new Float32Array(K_BINS);
    const binCnt = new Int32Array(K_BINS);
    const lArea = new Float32Array(K_BINS - 1), lCnt = new Int32Array(K_BINS - 1);

    const stNode = new Int32Array(128);
    const stBeg = new Int32Array(128);
    const stEnd = new Int32Array(128);
    const stDep = new Int32Array(128);
    let sp = 1;
    stNode[0] = 0; stBeg[0] = 0; stEnd[0] = count; stDep[0] = 0;

    while (sp > 0) {
      sp--;
      const ni = stNode[sp], beg = stBeg[sp], end = stEnd[sp], dep = stDep[sp];
      let bx0 = 1e30, by0 = 1e30, bz0 = 1e30, bx1 = -1e30, by1 = -1e30, bz1 = -1e30;
      let cx0 = 1e30, cy0 = 1e30, cz0 = 1e30, cx1 = -1e30, cy1 = -1e30, cz1 = -1e30;
      for (let i = beg; i < end; i++) {
        const pi = perm[i];
        const mnX = bminX[pi], mnY = bminY[pi], mnZ = bminZ[pi];
        const mxX = bmaxX[pi], mxY = bmaxY[pi], mxZ = bmaxZ[pi];
        if (mnX < bx0) bx0 = mnX; if (mnY < by0) by0 = mnY; if (mnZ < bz0) bz0 = mnZ;
        if (mxX > bx1) bx1 = mxX; if (mxY > by1) by1 = mxY; if (mxZ > bz1) bz1 = mxZ;
        const pcx = cx[pi], pcy = cy[pi], pcz = cz[pi];
        if (pcx < cx0) cx0 = pcx; if (pcy < cy0) cy0 = pcy; if (pcz < cz0) cz0 = pcz;
        if (pcx > cx1) cx1 = pcx; if (pcy > cy1) cy1 = pcy; if (pcz > cz1) cz1 = pcz;
      }
      const pad = 1e-4;
      const cnt = end - beg;
      const no = ni * 8;
      nodes[no+0] = bx0 - pad; nodes[no+1] = by0 - pad; nodes[no+2] = bz0 - pad;
      nodes[no+4] = bx1 + pad; nodes[no+5] = by1 + pad; nodes[no+6] = bz1 + pad;
      if (cnt <= maxLeaf || dep >= maxDepth) {
        nodes[no+3] = beg;
        nodes[no+7] = cnt;
        continue;
      }

      let bestAxis = -1, bestSplit = 0, bestCost = 1e30;
      if (cnt > 16) {
        for (let axis = 0; axis < 3; axis++) {
          const cArr = axis === 0 ? cx : (axis === 1 ? cy : cz);
          const cmin = axis === 0 ? cx0 : (axis === 1 ? cy0 : cz0);
          const cmax = axis === 0 ? cx1 : (axis === 1 ? cy1 : cz1);
          const span = cmax - cmin;
          if (span < 1e-6) continue;
          for (let b = 0; b < K_BINS; b++) {
            binMinX[b] = 1e30; binMinY[b] = 1e30; binMinZ[b] = 1e30;
            binMaxX[b] = -1e30; binMaxY[b] = -1e30; binMaxZ[b] = -1e30;
            binCnt[b] = 0;
          }
          const scale = K_BINS / span;
          for (let i = beg; i < end; i++) {
            const pi = perm[i];
            let bi = ((cArr[pi] - cmin) * scale) | 0;
            if (bi < 0) bi = 0; else if (bi >= K_BINS) bi = K_BINS - 1;
            if (bminX[pi] < binMinX[bi]) binMinX[bi] = bminX[pi];
            if (bminY[pi] < binMinY[bi]) binMinY[bi] = bminY[pi];
            if (bminZ[pi] < binMinZ[bi]) binMinZ[bi] = bminZ[pi];
            if (bmaxX[pi] > binMaxX[bi]) binMaxX[bi] = bmaxX[pi];
            if (bmaxY[pi] > binMaxY[bi]) binMaxY[bi] = bmaxY[pi];
            if (bmaxZ[pi] > binMaxZ[bi]) binMaxZ[bi] = bmaxZ[pi];
            binCnt[bi]++;
          }
          let lbx0 = 1e30, lby0 = 1e30, lbz0 = 1e30, lbx1 = -1e30, lby1 = -1e30, lbz1 = -1e30, ls = 0;
          for (let b = 0; b < K_BINS - 1; b++) {
            if (binCnt[b] > 0) {
              if (binMinX[b] < lbx0) lbx0 = binMinX[b];
              if (binMinY[b] < lby0) lby0 = binMinY[b];
              if (binMinZ[b] < lbz0) lbz0 = binMinZ[b];
              if (binMaxX[b] > lbx1) lbx1 = binMaxX[b];
              if (binMaxY[b] > lby1) lby1 = binMaxY[b];
              if (binMaxZ[b] > lbz1) lbz1 = binMaxZ[b];
              ls += binCnt[b];
            }
            lCnt[b] = ls;
            if (ls > 0) {
              const ex = lbx1 - lbx0, ey = lby1 - lby0, ez = lbz1 - lbz0;
              lArea[b] = ex * ey + ey * ez + ez * ex;
            } else {
              lArea[b] = 0;
            }
          }
          let rbx0 = 1e30, rby0 = 1e30, rbz0 = 1e30, rbx1 = -1e30, rby1 = -1e30, rbz1 = -1e30, rs = 0;
          for (let b = K_BINS - 1; b > 0; b--) {
            if (binCnt[b] > 0) {
              if (binMinX[b] < rbx0) rbx0 = binMinX[b];
              if (binMinY[b] < rby0) rby0 = binMinY[b];
              if (binMinZ[b] < rbz0) rbz0 = binMinZ[b];
              if (binMaxX[b] > rbx1) rbx1 = binMaxX[b];
              if (binMaxY[b] > rby1) rby1 = binMaxY[b];
              if (binMaxZ[b] > rbz1) rbz1 = binMaxZ[b];
              rs += binCnt[b];
            }
            const lc = lCnt[b - 1];
            if (lc === 0 || rs === 0) continue;
            const ex = rbx1 - rbx0, ey = rby1 - rby0, ez = rbz1 - rbz0;
            const cost = lc * lArea[b - 1] + rs * (ex * ey + ey * ez + ez * ex);
            if (cost < bestCost) {
              bestCost = cost; bestAxis = axis;
              bestSplit = cmin + (b / K_BINS) * span;
            }
          }
        }
      }

      let axis = bestAxis, split = bestSplit;
      if (axis < 0) {
        const ex = cx1 - cx0, ey = cy1 - cy0, ez = cz1 - cz0;
        axis = (ey > ex && ey >= ez) ? 1 : ((ez > ex && ez > ey) ? 2 : 0);
        split = axis === 0 ? 0.5 * (cx0 + cx1) : (axis === 1 ? 0.5 * (cy0 + cy1) : 0.5 * (cz0 + cz1));
      }
      const cArr = axis === 0 ? cx : (axis === 1 ? cy : cz);
      let mid = beg;
      for (let i = beg; i < end; i++) {
        if (cArr[perm[i]] < split) {
          const tmp = perm[mid]; perm[mid] = perm[i]; perm[i] = tmp;
          mid++;
        }
      }
      if (mid === beg || mid === end) {
        const sub = perm.subarray(beg, end);
        sub.sort((a, b) => cArr[a] - cArr[b]);
        mid = beg + (cnt >> 1);
      }
      const li = nodeCount;
      growNodes(nodeCount + 2);
      nodeCount += 2;
      nodes[no+3] = li;
      nodes[no+7] = 0;
      stNode[sp] = li + 1; stBeg[sp] = mid; stEnd[sp] = end; stDep[sp] = dep + 1; sp++;
      stNode[sp] = li;     stBeg[sp] = beg; stEnd[sp] = mid; stDep[sp] = dep + 1; sp++;
    }
    return { nodes: nodes.subarray(0, nodeCount * 8), nodeCount };
  }

  function buildTriBvhArrays(tris, triCount) {
    const bminX = new Float32Array(triCount), bminY = new Float32Array(triCount), bminZ = new Float32Array(triCount);
    const bmaxX = new Float32Array(triCount), bmaxY = new Float32Array(triCount), bmaxZ = new Float32Array(triCount);
    const cx = new Float32Array(triCount), cy = new Float32Array(triCount), cz = new Float32Array(triCount);
    const perm = new Int32Array(triCount);
    for (let i = 0; i < triCount; i++) {
      perm[i] = i;
      const o = i * 28;
      const x0 = tris[o+0], y0 = tris[o+1], z0 = tris[o+2];
      const x1 = x0 + tris[o+4], y1 = y0 + tris[o+5], z1 = z0 + tris[o+6];
      const x2 = x0 + tris[o+8], y2 = y0 + tris[o+9], z2 = z0 + tris[o+10];
      bminX[i] = x0 < x1 ? (x0 < x2 ? x0 : x2) : (x1 < x2 ? x1 : x2);
      bminY[i] = y0 < y1 ? (y0 < y2 ? y0 : y2) : (y1 < y2 ? y1 : y2);
      bminZ[i] = z0 < z1 ? (z0 < z2 ? z0 : z2) : (z1 < z2 ? z1 : z2);
      bmaxX[i] = x0 > x1 ? (x0 > x2 ? x0 : x2) : (x1 > x2 ? x1 : x2);
      bmaxY[i] = y0 > y1 ? (y0 > y2 ? y0 : y2) : (y1 > y2 ? y1 : y2);
      bmaxZ[i] = z0 > z1 ? (z0 > z2 ? z0 : z2) : (z1 > z2 ? z1 : z2);
      cx[i] = (x0 + x1 + x2) * 0.33333334;
      cy[i] = (y0 + y1 + y2) * 0.33333334;
      cz[i] = (z0 + z1 + z2) * 0.33333334;
    }
    const res = buildFlatBvh(triCount, bminX, bminY, bminZ, bmaxX, bmaxY, bmaxZ, cx, cy, cz, perm, 4, 48);
    return { ...res, perm };
  }

  function rtpBuildAcceleration(staticTris, staticTriCount, blasMeshes, instBuf) {
    // 1. Static BVH
    const sRes = staticTriCount > 0 ? buildTriBvhArrays(staticTris, staticTriCount) : { nodes: new Float32Array(0), nodeCount: 0, perm: new Int32Array(0) };

    // 2. Count total triangles & BVH nodes across static + BLAS meshes
    let totalTris = staticTriCount;
    const blasRes = new Array(blasMeshes.length);
    for (let bi = 0; bi < blasMeshes.length; bi++) {
      const bm = blasMeshes[bi];
      const tc = bm.triCount;
      if (tc > 0) {
        blasRes[bi] = buildTriBvhArrays(bm.tris, tc);
        totalTris += tc;
      } else {
        blasRes[bi] = null;
      }
    }

    const outTris = new Float32Array(Math.max(1, totalTris) * 28);
    for (let i = 0; i < staticTriCount; i++) {
      const src = sRes.perm[i] * 28, dst = i * 28;
      for (let k = 0; k < 28; k++) outTris[dst + k] = staticTris[src + k];
    }

    // Reserve node array
    let totalNodes = sRes.nodeCount;
    for (let bi = 0; bi < blasRes.length; bi++) {
      if (blasRes[bi]) totalNodes += blasRes[bi].nodeCount;
    }

    const blasRoots = new Int32Array(blasMeshes.length);
    blasRoots.fill(-1);
    let triOff = staticTriCount;
    let nodeOff = sRes.nodeCount;

    // Temporary array before adding TLAS nodes
    const staticAndBlasNodes = new Float32Array(Math.max(1, totalNodes) * 8);
    if (sRes.nodeCount > 0) staticAndBlasNodes.set(sRes.nodes.subarray(0, sRes.nodeCount * 8), 0);

    for (let bi = 0; bi < blasMeshes.length; bi++) {
      const br = blasRes[bi];
      if (!br) continue;
      const bm = blasMeshes[bi];
      for (let i = 0; i < bm.triCount; i++) {
        const src = br.perm[i] * 28, dst = (triOff + i) * 28;
        for (let k = 0; k < 28; k++) outTris[dst + k] = bm.tris[src + k];
      }
      for (let i = 0; i < br.nodeCount; i++) {
        const so = i * 8, dno = (nodeOff + i) * 8;
        staticAndBlasNodes[dno+0] = br.nodes[so+0];
        staticAndBlasNodes[dno+1] = br.nodes[so+1];
        staticAndBlasNodes[dno+2] = br.nodes[so+2];
        staticAndBlasNodes[dno+4] = br.nodes[so+4];
        staticAndBlasNodes[dno+5] = br.nodes[so+5];
        staticAndBlasNodes[dno+6] = br.nodes[so+6];
        const cnt = (br.nodes[so+7] + 0.5) | 0;
        staticAndBlasNodes[dno+7] = br.nodes[so+7];
        staticAndBlasNodes[dno+3] = br.nodes[so+3] + (cnt > 0 ? triOff : nodeOff);
      }
      blasRoots[bi] = nodeOff;
      triOff += bm.triCount;
      nodeOff += br.nodeCount;
    }

    // 3. Build TLAS over instances
    const nInst = instBuf.count;
    let outInst = new Float32Array(Math.max(1, nInst) * 8);
    let tlasRoot = -1;
    let outBvh = staticAndBlasNodes;
    let outBvhCount = totalNodes;

    if (nInst > 0) {
      const bminX = new Float32Array(nInst), bminY = new Float32Array(nInst), bminZ = new Float32Array(nInst);
      const bmaxX = new Float32Array(nInst), bmaxY = new Float32Array(nInst), bmaxZ = new Float32Array(nInst);
      const cx = new Float32Array(nInst), cy = new Float32Array(nInst), cz = new Float32Array(nInst);
      const perm = new Int32Array(nInst);
      const rawInst = new Float32Array(nInst * 8);
      let valid = 0;

      for (let i = 0; i < nInst; i++) {
        const bi = instBuf.blasIdx[i];
        if (bi < 0 || bi >= blasRoots.length) continue;
        const root = blasRoots[bi];
        if (root < 0) continue;
        const rad = instBuf.rotY[i] * (Math.PI / 180.0);
        const c = Math.cos(rad), s = Math.sin(rad);
        const sc = instBuf.scale[i];
        const px = instBuf.x[i], py = instBuf.y[i], pz = instBuf.z[i];
        const ro = valid * 8;
        rawInst[ro+0] = px; rawInst[ro+1] = py; rawInst[ro+2] = pz; rawInst[ro+3] = sc;
        rawInst[ro+4] = c;  rawInst[ro+5] = s;  rawInst[ro+6] = root; rawInst[ro+7] = instBuf.matOv[i];

        const bm = blasMeshes[bi];
        let wx0 = 1e30, wy0 = 1e30, wz0 = 1e30, wx1 = -1e30, wy1 = -1e30, wz1 = -1e30;
        const xs0 = bm.bmin[0] * sc, xs1 = bm.bmax[0] * sc;
        const ys0 = bm.bmin[1] * sc, ys1 = bm.bmax[1] * sc;
        const zs0 = bm.bmin[2] * sc, zs1 = bm.bmax[2] * sc;
        for (let ix = 0; ix < 2; ix++) {
          const lx = ix === 0 ? xs0 : xs1;
          for (let iy = 0; iy < 2; iy++) {
            const ly = iy === 0 ? ys0 : ys1;
            const wy = py + ly;
            if (wy < wy0) wy0 = wy; if (wy > wy1) wy1 = wy;
            for (let iz = 0; iz < 2; iz++) {
              const lz = iz === 0 ? zs0 : zs1;
              const wx = px + lx * c + lz * s;
              const wz = pz - lx * s + lz * c;
              if (wx < wx0) wx0 = wx; if (wx > wx1) wx1 = wx;
              if (wz < wz0) wz0 = wz; if (wz > wz1) wz1 = wz;
            }
          }
        }
        bminX[valid] = wx0; bminY[valid] = wy0; bminZ[valid] = wz0;
        bmaxX[valid] = wx1; bmaxY[valid] = wy1; bmaxZ[valid] = wz1;
        cx[valid] = 0.5 * (wx0 + wx1); cy[valid] = 0.5 * (wy0 + wy1); cz[valid] = 0.5 * (wz0 + wz1);
        perm[valid] = valid;
        valid++;
      }

      if (valid > 0) {
        const tRes = buildFlatBvh(valid, bminX, bminY, bminZ, bmaxX, bmaxY, bmaxZ, cx, cy, cz, perm.subarray(0, valid), 4, 48);
        outInst = new Float32Array(valid * 8);
        for (let i = 0; i < valid; i++) {
          const src = perm[i] * 8, dst = i * 8;
          for (let k = 0; k < 8; k++) outInst[dst + k] = rawInst[src + k];
        }
        tlasRoot = totalNodes;
        outBvhCount = totalNodes + tRes.nodeCount;
        outBvh = new Float32Array(outBvhCount * 8);
        if (totalNodes > 0) outBvh.set(staticAndBlasNodes.subarray(0, totalNodes * 8), 0);
        for (let i = 0; i < tRes.nodeCount; i++) {
          const so = i * 8, dno = (tlasRoot + i) * 8;
          outBvh[dno+0] = tRes.nodes[so+0];
          outBvh[dno+1] = tRes.nodes[so+1];
          outBvh[dno+2] = tRes.nodes[so+2];
          outBvh[dno+4] = tRes.nodes[so+4];
          outBvh[dno+5] = tRes.nodes[so+5];
          outBvh[dno+6] = tRes.nodes[so+6];
          const cnt = (tRes.nodes[so+7] + 0.5) | 0;
          outBvh[dno+7] = tRes.nodes[so+7];
          outBvh[dno+3] = cnt > 0 ? tRes.nodes[so+3] : (tRes.nodes[so+3] + tlasRoot);
        }
        return { tris: outTris, triCount: totalTris, bvh: outBvh, bvhCount: outBvhCount, instances: outInst, instCount: valid, tlasRoot };
      }
    }
    return { tris: outTris, triCount: totalTris, bvh: outBvh, bvhCount: Math.max(1, outBvhCount), instances: new Float32Array(8), instCount: 0, tlasRoot: -1 };
  }

  // ---------- Geometry helpers (1:1 port of src/io/proc_mesh.cpp) ----------
  const RTP_UV_MIN = 0.008, RTP_UV_MAX = 0.992;

  function rtpEmitBoxLocal(sink, mat, x0, x1, y0, y1, z0, z1) {
    const u = Math.max(0.25, (x1 - x0) * 18.0);
    const w = Math.max(0.25, (z1 - z0) * 18.0);
    const v = Math.max(0.25, (y1 - y0) * 18.0);
    sink.pushQuad(mat, x0,y0,z1, x1,y0,z1, x1,y1,z1, x0,y1,z1, 0,0, u,0, u,v, 0,v);
    sink.pushQuad(mat, x1,y0,z0, x0,y0,z0, x0,y1,z0, x1,y1,z0, 0,0, u,0, u,v, 0,v);
    sink.pushQuad(mat, x1,y0,z1, x1,y0,z0, x1,y1,z0, x1,y1,z1, 0,0, w,0, w,v, 0,v);
    sink.pushQuad(mat, x0,y0,z0, x0,y0,z1, x0,y1,z1, x0,y1,z0, 0,0, w,0, w,v, 0,v);
    sink.pushQuad(mat, x0,y1,z1, x1,y1,z1, x1,y1,z0, x0,y1,z0, 0,0, u,0, u,w, 0,w);
    sink.pushQuad(mat, x0,y0,z0, x1,y0,z0, x1,y0,z1, x0,y0,z1, 0,0, u,0, u,w, 0,w);
  }

  function rtpEmitPrismLocal(sink, mat, cx, cz, y0, y1, r0, r1, segs, capTop, capBot) {
    const vs = Math.max(0.25, (y1 - y0) * 18.0);
    for (let i = 0; i < segs; i++) {
      const a0 = (2.0 * Math.PI * i) / segs;
      const a1 = (2.0 * Math.PI * (i + 1)) / segs;
      const c0 = Math.cos(a0), s0 = Math.sin(a0), c1 = Math.cos(a1), s1 = Math.sin(a1);
      const p0x = cx + r0 * c0, p0z = cz + r0 * s0;
      const p1x = cx + r0 * c1, p1z = cz + r0 * s1;
      const p2x = cx + r1 * c1, p2z = cz + r1 * s1;
      const p3x = cx + r1 * c0, p3z = cz + r1 * s0;
      sink.pushQuad(mat, p1x,y0,p1z, p0x,y0,p0z, p3x,y1,p3z, p2x,y1,p2z, 0,0, 1,0, 1,vs, 0,vs);
      if (capTop) sink.pushTri(mat, cx,y1,cz, p2x,y1,p2z, p3x,y1,p3z, 0.5,0.5, 0.5+0.5*c1,0.5+0.5*s1, 0.5+0.5*c0,0.5+0.5*s0);
      if (capBot) sink.pushTri(mat, cx,y0,cz, p0x,y0,p0z, p1x,y0,p1z, 0.5,0.5, 0.5+0.5*c0,0.5+0.5*s0, 0.5+0.5*c1,0.5+0.5*s1);
    }
  }

  function rtpComputeLocalBbox(tris, cnt) {
    let x0 = 1e30, y0 = 1e30, z0 = 1e30, x1 = -1e30, y1 = -1e30, z1 = -1e30;
    for (let i = 0; i < cnt; i++) {
      const o = i * 28;
      const ax = tris[o+0], ay = tris[o+1], az = tris[o+2];
      const bx = ax + tris[o+4], by = ay + tris[o+5], bz = az + tris[o+6];
      const cx = ax + tris[o+8], cy = ay + tris[o+9], cz = az + tris[o+10];
      if (ax < x0) x0 = ax; if (ax > x1) x1 = ax; if (ay < y0) y0 = ay; if (ay > y1) y1 = ay; if (az < z0) z0 = az; if (az > z1) z1 = az;
      if (bx < x0) x0 = bx; if (bx > x1) x1 = bx; if (by < y0) y0 = by; if (by > y1) y1 = by; if (bz < z0) z0 = bz; if (bz > z1) z1 = bz;
      if (cx < x0) x0 = cx; if (cx > x1) x1 = cx; if (cy < y0) y0 = cy; if (cy > y1) y1 = cy; if (cz < z0) z0 = cz; if (cz > z1) z1 = cz;
    }
    return { bmin: [x0, y0, z0], bmax: [x1, y1, z1] };
  }

  function rtpSubdivideSmooth3D(rawPts, targetDeg, maxSubdiv) {
    const nRaw = (rawPts.length / 3) | 0;
    const tmp = [];
    for (let i = 0; i < nRaw; i++) {
      const x = rawPts[i*3], y = rawPts[i*3+1], z = rawPts[i*3+2];
      if (tmp.length === 0) { tmp.push(x, y, z); continue; }
      const dx = x - tmp[tmp.length - 3], dy = y - tmp[tmp.length - 2], dz = z - tmp[tmp.length - 1];
      if (dx * dx + dy * dy + dz * dz >= 1e-6) tmp.push(x, y, z);
    }
    const n = (tmp.length / 3) | 0;
    if (n < 3 || maxSubdiv <= 1 || targetDeg <= 0.1) return new Float32Array(tmp);
    const bend = new Float32Array(n);
    const brk = new Uint8Array(n);
    brk[0] = 1; brk[n - 1] = 1;
    for (let i = 1; i + 1 < n; i++) {
      const dx0 = tmp[i*3] - tmp[(i-1)*3], dz0 = tmp[i*3+2] - tmp[(i-1)*3+2];
      const dx1 = tmp[(i+1)*3] - tmp[i*3], dz1 = tmp[(i+1)*3+2] - tmp[i*3+2];
      const l0 = Math.hypot(dx0, dz0), l1 = Math.hypot(dx1, dz1);
      if (l0 < 1e-5 || l1 < 1e-5) { brk[i] = 1; continue; }
      const c = Math.max(-1, Math.min(1, (dx0 * dx1 + dz0 * dz1) / (l0 * l1)));
      if (c < 0.31) brk[i] = 1;
      else bend[i] = Math.acos(c) * (180.0 / Math.PI);
    }
    const out = [tmp[0], tmp[1], tmp[2]];
    const lv = (ax,ay,az, bx,by,bz, ta, tb, tv) => {
      const d = tb - ta;
      if (d < 1e-6) return [ax, ay, az];
      const u = (tv - ta) / d;
      return [ax + (bx - ax) * u, ay + (by - ay) * u, az + (bz - az) * u];
    };
    for (let i = 0; i + 1 < n; i++) {
      const turn = Math.max(brk[i] ? 0 : bend[i], brk[i+1] ? 0 : bend[i+1]);
      if (turn < 1.5) { out.push(tmp[(i+1)*3], tmp[(i+1)*3+1], tmp[(i+1)*3+2]); continue; }
      const steps = Math.max(2, Math.min(maxSubdiv, Math.ceil(turn / targetDeg)));
      const p1x = tmp[i*3], p1y = tmp[i*3+1], p1z = tmp[i*3+2];
      const p2x = tmp[(i+1)*3], p2y = tmp[(i+1)*3+1], p2z = tmp[(i+1)*3+2];
      const mp = (i === 0 || brk[i] !== 0), mn = (i + 2 >= n || brk[i+1] !== 0);
      const p0x = mp ? (p1x - (p2x - p1x)) : tmp[(i-1)*3];
      const p0y = mp ? (p1y - (p2y - p1y)) : tmp[(i-1)*3+1];
      const p0z = mp ? (p1z - (p2z - p1z)) : tmp[(i-1)*3+2];
      const p3x = mn ? (p2x + (p2x - p1x)) : tmp[(i+2)*3];
      const p3y = mn ? (p2y + (p2y - p1y)) : tmp[(i+2)*3+1];
      const p3z = mn ? (p2z + (p2z - p1z)) : tmp[(i+2)*3+2];
      const d1 = Math.max(1e-4, Math.hypot(p2x - p1x, p2z - p1z));
      const d0 = mp ? d1 : Math.max(1e-4, Math.hypot(p1x - p0x, p1z - p0z));
      const d2 = mn ? d1 : Math.max(1e-4, Math.hypot(p3x - p2x, p3z - p2z));
      const t0 = 0, t1 = Math.sqrt(d0), t2 = t1 + Math.sqrt(d1), t3 = t2 + Math.sqrt(d2);
      const ymin = Math.min(p1y, p2y) - 0.004, ymax = Math.max(p1y, p2y) + 0.004;
      for (let k = 1; k < steps; k++) {
        const tv = t1 + (t2 - t1) * (k / steps);
        const a1 = lv(p0x,p0y,p0z, p1x,p1y,p1z, t0,t1,tv);
        const a2 = lv(p1x,p1y,p1z, p2x,p2y,p2z, t1,t2,tv);
        const a3 = lv(p2x,p2y,p2z, p3x,p3y,p3z, t2,t3,tv);
        const b1 = lv(a1[0],a1[1],a1[2], a2[0],a2[1],a2[2], t0,t2,tv);
        const b2 = lv(a2[0],a2[1],a2[2], a3[0],a3[1],a3[2], t1,t3,tv);
        const q = lv(b1[0],b1[1],b1[2], b2[0],b2[1],b2[2], t1,t2,tv);
        out.push(q[0], Math.max(ymin, Math.min(ymax, q[1])), q[2]);
      }
      out.push(p2x, p2y, p2z);
    }
    return new Float32Array(out);
  }

  function rtpSimplifyStride3D(pts, stride) {
    const n = (pts.length / 3) | 0;
    if (stride <= 1 || n <= 2) return pts;
    const out = [];
    for (let i = 0; i < n; i += stride) out.push(pts[i*3], pts[i*3+1], pts[i*3+2]);
    const lx = pts[(n-1)*3], ly = pts[(n-1)*3+1], lz = pts[(n-1)*3+2];
    if (out[out.length-3] !== lx || out[out.length-1] !== lz) out.push(lx, ly, lz);
    return new Float32Array(out);
  }

  function rtpComputeMiterAndS(pts) {
    const n = (pts.length / 3) | 0;
    const mx = new Float32Array(n), mz = new Float32Array(n), sCum = new Float32Array(n);
    for (let i = 0; i + 1 < n; i++) {
      const dx = pts[(i+1)*3] - pts[i*3], dz = pts[(i+1)*3+2] - pts[i*3+2];
      sCum[i+1] = sCum[i] + Math.sqrt(dx*dx + dz*dz);
    }
    const segR = (i) => {
      const dx = pts[(i+1)*3] - pts[i*3], dz = pts[(i+1)*3+2] - pts[i*3+2];
      const l = Math.sqrt(dx*dx + dz*dz);
      return l < 1e-6 ? [1, 0] : [-dz / l, dx / l];
    };
    for (let i = 0; i < n; i++) {
      if (i === 0) { const r = segR(0); mx[i] = r[0]; mz[i] = r[1]; }
      else if (i + 1 === n) { const r = segR(n - 2); mx[i] = r[0]; mz[i] = r[1]; }
      else {
        const n0 = segR(i - 1), n1 = segR(i);
        const bx = n0[0] + n1[0], bz = n0[1] + n1[1], bl = Math.sqrt(bx*bx + bz*bz);
        if (bl < 1e-4) { mx[i] = n1[0]; mz[i] = n1[1]; }
        else {
          const ux = bx / bl, uz = bz / bl;
          const sc = Math.min(1.8, 1.0 / Math.max(0.55, ux * n1[0] + uz * n1[1]));
          mx[i] = ux * sc; mz[i] = uz * sc;
        }
      }
    }
    return { n, mx, mz, sCum };
  }

  function rtpEmitRibbonOff(sink, mat, pts, m, offL, yL, offR, yR, u0, u1, vScale, flip) {
    for (let i = 0; i + 1 < m.n; i++) {
      const p0x = pts[i*3], p0y = pts[i*3+1], p0z = pts[i*3+2];
      const p1x = pts[(i+1)*3], p1y = pts[(i+1)*3+1], p1z = pts[(i+1)*3+2];
      const m0x = m.mx[i], m0z = m.mz[i], m1x = m.mx[i+1], m1z = m.mz[i+1];
      const l0x = p0x + m0x * offL, l0y = p0y + yL, l0z = p0z + m0z * offL;
      const r0x = p0x + m0x * offR, r0y = p0y + yR, r0z = p0z + m0z * offR;
      const l1x = p1x + m1x * offL, l1y = p1y + yL, l1z = p1z + m1z * offL;
      const r1x = p1x + m1x * offR, r1y = p1y + yR, r1z = p1z + m1z * offR;
      const v0 = m.sCum[i] * vScale, v1 = m.sCum[i+1] * vScale;
      if (!flip) sink.pushQuad(mat, l0x,l0y,l0z, r0x,r0y,r0z, r1x,r1y,r1z, l1x,l1y,l1z, u0,v0, u1,v0, u1,v1, u0,v1);
      else sink.pushQuad(mat, r0x,r0y,r0z, l0x,l0y,l0z, l1x,l1y,l1z, r1x,r1y,r1z, u1,v0, u0,v0, u0,v1, u1,v1);
    }
  }

  function rtpEmitCurbStrip(sink, mat, pts, m, offL, offR, yBot, yTop, vScale, capEnds) {
    const us = Math.max(0.15, Math.abs(offR - offL) * 20.0);
    rtpEmitRibbonOff(sink, mat, pts, m, offL, yTop, offR, yTop, 0, us, vScale, false);
    rtpEmitRibbonOff(sink, mat, pts, m, offL, yBot, offL, yTop, 0, 1, vScale, false);
    rtpEmitRibbonOff(sink, mat, pts, m, offR, yTop, offR, yBot, 0, 1, vScale, false);
    if (capEnds && m.n >= 2) {
      const e = m.n - 1;
      for (const [idx, fl] of [[0, true], [e, false]]) {
        const px = pts[idx*3], py = pts[idx*3+1], pz = pts[idx*3+2];
        const mx = m.mx[idx], mz = m.mz[idx];
        const lbx = px+mx*offL, lbz = pz+mz*offL, rbx = px+mx*offR, rbz = pz+mz*offR;
        if (fl) sink.pushQuad(mat, rbx,py+yBot,rbz, lbx,py+yBot,lbz, lbx,py+yTop,lbz, rbx,py+yTop,rbz, 0,0, us,0, us,1, 0,1);
        else sink.pushQuad(mat, lbx,py+yBot,lbz, rbx,py+yBot,rbz, rbx,py+yTop,rbz, lbx,py+yTop,lbz, 0,0, us,0, us,1, 0,1);
      }
    }
  }

  function rtpEmitChamferedGirder(sink, mat, pts, m, hw, depth, inset) {
    const hwb = Math.max(0.008, hw * (1.0 - inset));
    rtpEmitRibbonOff(sink, mat, pts, m, -hwb, -depth, -hw, 0, 0, 1, 4.0, false);
    rtpEmitRibbonOff(sink, mat, pts, m, hw, 0, hwb, -depth, 0, 1, 4.0, false);
    rtpEmitRibbonOff(sink, mat, pts, m, -hwb, -depth, hwb, -depth, 0, 1, 3.0, true);
  }

  function rtpEmitDoublePanel(sink, mat, pts, m, off, yBot, yTop, vScale) {
    for (let i = 0; i + 1 < m.n; i++) {
      const p0x = pts[i*3], p0y = pts[i*3+1], p0z = pts[i*3+2];
      const p1x = pts[(i+1)*3], p1y = pts[(i+1)*3+1], p1z = pts[(i+1)*3+2];
      const ax = p0x + m.mx[i]*off, az = p0z + m.mz[i]*off;
      const bx = p1x + m.mx[i+1]*off, bz = p1z + m.mz[i+1]*off;
      const u0 = m.sCum[i] * vScale, u1 = m.sCum[i+1] * vScale;
      sink.pushQuad(mat, ax,p0y+yBot,az, bx,p1y+yBot,bz, bx,p1y+yTop,bz, ax,p0y+yTop,az, u0,RTP_UV_MIN, u1,RTP_UV_MIN, u1,RTP_UV_MAX, u0,RTP_UV_MAX);
      sink.pushQuad(mat, bx,p1y+yBot,bz, ax,p0y+yBot,az, ax,p0y+yTop,az, bx,p1y+yTop,bz, u1,RTP_UV_MIN, u0,RTP_UV_MIN, u0,RTP_UV_MAX, u1,RTP_UV_MAX);
    }
  }

  function rtpEmitSweepLod(sink, sw, lod) {
    const pts = lod <= 0
      ? rtpSubdivideSmooth3D(sw.pts, sw.profile === 2 ? 4.0 : 2.8, sw.profile === 2 ? 6 : 10)
      : (lod === 1 ? rtpSubdivideSmooth3D(sw.pts, 6.5, 4) : rtpSimplifyStride3D(sw.pts, 4));
    const n = (pts.length / 3) | 0;
    if (n < 2 || sw.width <= 1e-4) return;
    const m = rtpComputeMiterAndS(pts);
    if (m.sCum[n - 1] < 0.005) return;
    const hw = sw.width * 0.5;
    if (lod >= 1) {
      const d = Math.max(0.006, sw.depth);
      const topOff = sw.profile === 3 ? sw.wallH : 0.0;
      const sideMat = sw.profile === 4 ? sw.matParapet : sw.matSide;
      rtpEmitRibbonOff(sink, sw.matTop, pts, m, -hw, topOff, hw, topOff, RTP_UV_MIN, RTP_UV_MAX, sw.uvV, false);
      rtpEmitRibbonOff(sink, sideMat, pts, m, -hw, -d, -hw, topOff, 0, 1, 4.0, false);
      rtpEmitRibbonOff(sink, sideMat, pts, m, hw, topOff, hw, -d, 0, 1, 4.0, false);
      if (lod === 1 && sw.profile !== 3) {
        rtpEmitRibbonOff(sink, sideMat, pts, m, -hw, -d, hw, -d, 0, 1, 3.0, true);
      }
      return;
    }

    if (sw.profile === 0) { // BoxDeck
      rtpEmitRibbonOff(sink, sw.matTop, pts, m, -hw, 0, hw, 0, RTP_UV_MIN, RTP_UV_MAX, sw.uvV, false);
      rtpEmitChamferedGirder(sink, sw.matSide, pts, m, hw, Math.max(0.008, sw.depth), 0.16);
      const pw = Math.min(0.0038, sw.width * 0.08), ph = Math.max(0.006, sw.wallH), po = hw + pw * 0.25;
      rtpEmitCurbStrip(sink, sw.matParapet, pts, m, -po, -po + pw, -0.002, ph, 8.0, true);
      rtpEmitCurbStrip(sink, sw.matParapet, pts, m, po - pw, po, -0.002, ph, 8.0, true);
      if (sw.barrierH > 0.001) {
        rtpEmitDoublePanel(sink, sw.matGlass, pts, m, -po, ph, ph + sw.barrierH, 22.0);
        rtpEmitDoublePanel(sink, sw.matGlass, pts, m, po, ph, ph + sw.barrierH, 22.0);
      }
    } else if (sw.profile === 1) { // UGuideway
      rtpEmitRibbonOff(sink, sw.matTop, pts, m, -hw, 0, hw, 0, 0, 1, 4.0, false);
      rtpEmitChamferedGirder(sink, sw.matSide, pts, m, hw, Math.max(0.012, sw.depth), 0.18);
      const ww = Math.min(0.0046, sw.width * 0.10), wh = Math.max(0.010, sw.wallH);
      rtpEmitCurbStrip(sink, sw.matParapet, pts, m, -hw, -hw + ww, -0.003, wh, 8.0, true);
      rtpEmitCurbStrip(sink, sw.matParapet, pts, m, hw - ww, hw, -0.003, wh, 8.0, true);
      const rw = 0.0028, ry = 0.0022;
      if (sw.width >= 0.068) {
        const co = hw * 0.44, g = Math.min(0.010, hw * 0.24);
        for (const side of [-1, 1]) {
          const tc = side * co;
          rtpEmitRibbonOff(sink, sw.matRail, pts, m, tc - g - rw * 0.5, ry, tc - g + rw * 0.5, ry, 0, 1, 6.0, false);
          rtpEmitRibbonOff(sink, sw.matRail, pts, m, tc + g - rw * 0.5, ry, tc + g + rw * 0.5, ry, 0, 1, 6.0, false);
        }
        rtpEmitCurbStrip(sink, sw.matParapet, pts, m, -0.0024, 0.0024, 0, wh * 0.45, 4.0, false);
      } else {
        const g = Math.min(0.010, hw * 0.35);
        rtpEmitRibbonOff(sink, sw.matRail, pts, m, -g - rw * 0.5, ry, -g + rw * 0.5, ry, 0, 1, 6.0, false);
        rtpEmitRibbonOff(sink, sw.matRail, pts, m, g - rw * 0.5, ry, g + rw * 0.5, ry, 0, 1, 6.0, false);
      }
    } else if (sw.profile === 2) { // Skybridge
      rtpEmitRibbonOff(sink, sw.matTop, pts, m, -hw, 0, hw, 0, 0, Math.max(1.0, sw.width * 35.0), 14.0, false);
      rtpEmitChamferedGirder(sink, sw.matSide, pts, m, hw, Math.max(0.0045, sw.depth), 0.08);
      if (sw.roofH > 0.005) {
        rtpEmitDoublePanel(sink, sw.matGlass, pts, m, -hw, 0, sw.roofH, 8.0);
        rtpEmitDoublePanel(sink, sw.matGlass, pts, m, hw, 0, sw.roofH, 8.0);
        const rhw = hw + 0.004;
        rtpEmitRibbonOff(sink, sw.matRoof, pts, m, -rhw, sw.roofH + 0.0025, rhw, sw.roofH + 0.0025, 0, 1, 6.0, false);
        rtpEmitRibbonOff(sink, sw.matSide, pts, m, -rhw, sw.roofH, rhw, sw.roofH, 0, 1, 6.0, true);
        rtpEmitRibbonOff(sink, sw.matRail, pts, m, -rhw, sw.roofH, -rhw, sw.roofH + 0.0025, 0, 1, 6.0, false);
        rtpEmitRibbonOff(sink, sw.matRail, pts, m, rhw, sw.roofH + 0.0025, rhw, sw.roofH, 0, 1, 6.0, false);
      } else {
        const rh = Math.max(0.010, sw.wallH);
        rtpEmitDoublePanel(sink, sw.matGlass, pts, m, -hw, 0, rh, 8.0);
        rtpEmitDoublePanel(sink, sw.matGlass, pts, m, hw, 0, rh, 8.0);
        rtpEmitRibbonOff(sink, sw.matRail, pts, m, -hw - 0.0012, rh + 0.0005, -hw + 0.0012, rh + 0.0005, 0, 1, 6.0, false);
        rtpEmitRibbonOff(sink, sw.matRail, pts, m, hw - 0.0012, rh + 0.0005, hw + 0.0012, rh + 0.0005, 0, 1, 6.0, false);
      }
    } else if (sw.profile === 3) { // Wall
      const tw = sw.topWidth > 1e-4 ? sw.topWidth : sw.width * 0.45;
      const hwt = tw * 0.5;
      rtpEmitRibbonOff(sink, sw.matSide, pts, m, -hw, -sw.depth, -hwt, sw.wallH, 0, 1, 4.0, false);
      rtpEmitRibbonOff(sink, sw.matSide, pts, m, hwt, sw.wallH, hw, -sw.depth, 0, 1, 4.0, false);
      rtpEmitRibbonOff(sink, sw.matTop, pts, m, -hwt, sw.wallH, hwt, sw.wallH, 0, 1, 4.0, false);
    } else if (sw.profile === 4) { // Sidewalk
      const swH = sw.wallH > 1e-4 ? sw.wallH : 0.0015;
      const embed = Math.max(0.0020, sw.depth);
      const totLen = m.sCum[n - 1];
      const rampL = Math.min(0.018, totLen * 0.25);
      const us = Math.max(0.5, sw.width * 41.7);
      for (let i = 0; i + 1 < n; i++) {
        const s0 = m.sCum[i], s1 = m.sCum[i+1];
        const f0 = rampL > 1e-4 ? Math.min(1, s0 / rampL, (totLen - s0) / rampL) : 1;
        const f1 = rampL > 1e-4 ? Math.min(1, s1 / rampL, (totLen - s1) / rampL) : 1;
        const yt0 = pts[i*3+1] + swH * f0, yb0 = pts[i*3+1] - embed;
        const yt1 = pts[(i+1)*3+1] + swH * f1, yb1 = pts[(i+1)*3+1] - embed;
        const l0x = pts[i*3] - m.mx[i]*hw, l0z = pts[i*3+2] - m.mz[i]*hw;
        const r0x = pts[i*3] + m.mx[i]*hw, r0z = pts[i*3+2] + m.mz[i]*hw;
        const l1x = pts[(i+1)*3] - m.mx[i+1]*hw, l1z = pts[(i+1)*3+2] - m.mz[i+1]*hw;
        const r1x = pts[(i+1)*3] + m.mx[i+1]*hw, r1z = pts[(i+1)*3+2] + m.mz[i+1]*hw;
        sink.pushQuad(sw.matTop, l0x,yt0,l0z, r0x,yt0,r0z, r1x,yt1,r1z, l1x,yt1,l1z, 0,s0*41.7, us,s0*41.7, us,s1*41.7, 0,s1*41.7);
        sink.pushQuad(sw.matParapet, l0x,yb0,l0z, l0x,yt0,l0z, l1x,yt1,l1z, l1x,yb1,l1z, 0,s0*31.2, 1,s0*31.2, 1,s1*31.2, 0,s1*31.2);
        sink.pushQuad(sw.matSide, r0x,yt0,r0z, r0x,yb0,r0z, r1x,yb1,r1z, r1x,yt1,r1z, 0,s0*20.0, 1,s0*20.0, 1,s1*20.0, 0,s1*20.0);
      }
    }
  }

  function rtpBuildPillarBlas(style, height, capW, matMain, matTrim, lod) {
    const sink = createTriSink(128);
    if (lod > 0) {
      const hQ = Math.max(0.020, Math.min(0.28, Math.round(height / 0.020) * 0.020));
      const wQ = Math.max(0.020, Math.min(0.26, Math.round(capW / 0.030) * 0.030));
      const hw = wQ * 0.5, sw = Math.max(0.004, Math.min(0.013, wQ * 0.14));
      rtpEmitBoxLocal(sink, matMain, -hw, hw, -0.010, 0, -0.010, 0.010);
      if (style === 1) {
        for (const s of [-1, 1]) {
          const cx = s * wQ * 0.38;
          rtpEmitBoxLocal(sink, matMain, cx - sw, cx + sw, -hQ, -0.010, -sw, sw);
        }
      } else {
        rtpEmitBoxLocal(sink, matMain, -sw, sw, -hQ, -0.010, -sw, sw);
      }
    } else {
      const hQ = Math.max(0.020, Math.min(0.28, Math.round(height / 0.010) * 0.010));
      const wQ = Math.max(0.020, Math.min(0.26, Math.round(capW / 0.020) * 0.020));
      const hw = wQ * 0.5;
      if (style === 0) {
        const r = Math.max(0.0085, Math.min(0.0135, wQ * 0.14));
        rtpEmitBoxLocal(sink, matMain, -hw, hw, -0.009, 0, -0.0105, 0.0105);
        rtpEmitPrismLocal(sink, matMain, 0, 0, -0.016, -0.009, r * 1.12, Math.min(hw * 0.85, r * 2.0), 8, false, false);
        rtpEmitPrismLocal(sink, matTrim, 0, 0, -0.020, -0.016, r * 1.05, r * 1.12, 8, false, false);
        if (-hQ < -0.020) rtpEmitPrismLocal(sink, matMain, 0, 0, -hQ, -0.020, r, r, 8, false, true);
        const py1 = Math.min(-0.020, -hQ + 0.008);
        if (py1 > -hQ + 0.001) rtpEmitBoxLocal(sink, matTrim, -r * 1.25, r * 1.25, -hQ, py1, -r * 1.25, r * 1.25);
      } else if (style === 1) {
        const bhw = wQ * 0.52, colX = wQ * 0.40, r = Math.max(0.0075, Math.min(0.0125, wQ * 0.068));
        rtpEmitBoxLocal(sink, matMain, -bhw, bhw, -0.011, 0, -0.0095, 0.0095);
        for (const s of [-1, 1]) {
          const cx = s * colX;
          rtpEmitPrismLocal(sink, matTrim, cx, 0, -0.015, -0.011, r * 1.08, r * 1.18, 8, false, false);
          if (-hQ < -0.015) rtpEmitPrismLocal(sink, matMain, cx, 0, -hQ, -0.015, r, r, 8, false, true);
        }
      } else {
        const r = Math.max(0.0022, Math.min(0.0060, wQ * 0.08));
        const shw = Math.max(r * 1.4, Math.min(0.018, wQ * 0.32));
        rtpEmitBoxLocal(sink, matTrim, -shw, shw, -0.003, 0, -r * 1.6, r * 1.6);
        rtpEmitPrismLocal(sink, matMain, 0, 0, -hQ, -0.003, r, r, 8, false, true);
        const by1 = Math.min(-0.003, -hQ + 0.004);
        if (by1 > -hQ + 0.001) rtpEmitPrismLocal(sink, matTrim, 0, 0, -hQ, by1, r * 1.45, r * 1.45, 8, true, false);
      }
    }
    const tris = sink.finish();
    const bb = rtpComputeLocalBbox(tris, sink.count);
    return { tris, triCount: sink.count, bmin: bb.bmin, bmax: bb.bmax };
  }

  function rtpBuildStationBlas(deckH, len, wid, ms, mt, mg, mr, mrl, ma, lod) {
    const lenQ = Math.max(0.60, Math.min(1.20, Math.round(len / 0.20) * 0.20));
    const widQ = Math.max(0.18, Math.min(0.28, Math.round(wid / 0.04) * 0.04));
    const dhQ = Math.max(0.08, Math.min(0.16, Math.round(deckH / 0.02) * 0.02));
    const hl = lenQ * 0.5, hw = widQ * 0.5;
    const concY = Math.max(0.040, dhQ - 0.042), platY = dhQ, roofY = platY + 0.056;
    const sink = createTriSink(256);
    if (lod > 0) {
      for (const zf of [-0.32, 0.32]) rtpEmitBoxLocal(sink, ms, -hw * 0.45, hw * 0.45, -0.025, concY, lenQ * zf - 0.015, lenQ * zf + 0.015);
      rtpEmitBoxLocal(sink, mg, -hw * 0.94, hw * 0.94, concY, roofY, -hl * 0.96, hl * 0.96);
      rtpEmitBoxLocal(sink, mr, -hw - 0.016, hw + 0.016, roofY, roofY + 0.006, -hl - 0.012, hl + 0.012);
      rtpEmitBoxLocal(sink, ma, -hw - 0.018, hw + 0.018, roofY - 0.002, roofY + 0.005, -hl - 0.013, hl + 0.013);
    } else {
      const concHw = hw * 0.86, trackHw = hw * 0.48;
      for (const zf of [-0.34, 0.0, 0.34]) {
        const pz = lenQ * zf;
        rtpEmitBoxLocal(sink, ms, -hw * 0.72, hw * 0.72, concY - 0.012, concY, pz - 0.010, pz + 0.010);
        for (const sx of [-1, 1]) {
          const cx = sx * hw * 0.44;
          rtpEmitPrismLocal(sink, ms, cx, pz, -0.025, concY - 0.012, 0.011, 0.011, 8, false, true);
          rtpEmitPrismLocal(sink, mt, cx, pz, -0.025, -0.012, 0.013, 0.013, 8, true, false);
        }
      }
      rtpEmitBoxLocal(sink, ms, -concHw, concHw, concY, concY + 0.009, -hl * 0.90, hl * 0.90);
      rtpEmitBoxLocal(sink, ms, -hw, hw, platY - 0.009, platY - 0.001, -hl, hl);
      for (const sx of [-1, 1]) {
        const px0 = sx < 0 ? -hw : trackHw, px1 = sx < 0 ? -trackHw : hw;
        rtpEmitBoxLocal(sink, mr, px0, px1, platY - 0.001, platY + 0.011, -hl * 0.96, hl * 0.96);
        const ex = sx * trackHw;
        rtpEmitBoxLocal(sink, ma, sx < 0 ? ex - 0.003 : ex, sx < 0 ? ex : ex + 0.003, platY + 0.011, platY + 0.012, -hl * 0.96, hl * 0.96);
        const gxC = sx * (concHw - 0.002), gxP = sx * (hw - 0.002);
        rtpEmitBoxLocal(sink, mg, gxC - 0.0018, gxC + 0.0018, concY + 0.009, platY - 0.009, -hl * 0.88, hl * 0.88);
        rtpEmitBoxLocal(sink, mr, gxP - 0.0018, gxP + 0.0018, platY + 0.011, platY + 0.022, -hl * 0.96, hl * 0.96);
        rtpEmitBoxLocal(sink, mrl, gxP - 0.0024, gxP + 0.0024, platY + 0.022, platY + 0.0245, -hl * 0.96, hl * 0.96);
      }
      const nRibs = Math.max(4, Math.round(lenQ / 0.14));
      for (let i = 0; i <= nRibs; i++) {
        const rz = -hl * 0.94 + (hl * 1.88) * (i / nRibs);
        rtpEmitBoxLocal(sink, mrl, -hw - 0.004, -hw + 0.002, concY + 0.009, roofY, rz - 0.003, rz + 0.003);
        rtpEmitBoxLocal(sink, mrl, hw - 0.002, hw + 0.004, concY + 0.009, roofY, rz - 0.003, rz + 0.003);
        rtpEmitBoxLocal(sink, mrl, -hw - 0.014, hw + 0.014, roofY - 0.004, roofY + 0.001, rz - 0.003, rz + 0.003);
      }
      const rhw = hw + 0.018;
      rtpEmitBoxLocal(sink, mr, -rhw, rhw, roofY, roofY + 0.006, -hl - 0.012, hl + 0.012);
      for (const sx of [-1, 1]) {
        const fx = sx * (rhw + 0.001);
        rtpEmitBoxLocal(sink, ma, fx - 0.0015, fx + 0.0015, roofY - 0.002, roofY + 0.005, -hl - 0.013, hl + 0.013);
        const ex = sx * (hw + 0.016), ez = sx * (hl * 0.42);
        rtpEmitBoxLocal(sink, mg, ex - 0.014, ex + 0.014, 0, concY + 0.018, ez - 0.032, ez + 0.032);
        rtpEmitBoxLocal(sink, mrl, ex - 0.016, ex + 0.016, concY + 0.018, concY + 0.023, ez - 0.034, ez + 0.034);
        rtpEmitBoxLocal(sink, ma, ex - 0.017, ex + 0.017, 0.026, 0.030, ez - 0.035, ez + 0.035);
      }
      for (const sz of [-1, 1]) {
        const fz = sz * (hl + 0.013);
        rtpEmitBoxLocal(sink, ma, -rhw, rhw, roofY - 0.002, roofY + 0.005, fz - 0.0015, fz + 0.0015);
      }
    }
    const tris = sink.finish();
    const bb = rtpComputeLocalBbox(tris, sink.count);
    return { tris, triCount: sink.count, bmin: bb.bmin, bmax: bb.bmax };
  }

  function rtpPtInTriXZ(px, pz, ax, az, bx, bz, cx, cz) {
    const d1 = (px - bx) * (az - bz) - (ax - bx) * (pz - bz);
    const d2 = (px - cx) * (bz - cz) - (bx - cx) * (pz - cz);
    const d3 = (px - ax) * (cz - az) - (cx - ax) * (pz - az);
    return !(((d1 < -1e-9) || (d2 < -1e-9) || (d3 < -1e-9)) && ((d1 > 1e-9) || (d2 > 1e-9) || (d3 > 1e-9)));
  }

  function rtpTriangulateCcwXZ(pts, off, cnt, outTris) {
    outTris.length = 0;
    if (cnt < 3) return;
    if (cnt === 3) { outTris.push(0, 1, 2); return; }
    if (cnt === 4) { outTris.push(0, 1, 2, 0, 2, 3); return; }
    const idx = [];
    for (let i = 0; i < cnt; i++) idx.push(i);
    let guard = cnt * cnt + 8;
    while (idx.length > 3 && guard-- > 0) {
      const m = idx.length;
      let clipped = false;
      for (let i = 0; i < m; i++) {
        const ia = idx[(i + m - 1) % m], ib = idx[i], ic = idx[(i + 1) % m];
        const ax = pts[(off+ia)*2], az = pts[(off+ia)*2+1];
        const bx = pts[(off+ib)*2], bz = pts[(off+ib)*2+1];
        const cx = pts[(off+ic)*2], cz = pts[(off+ic)*2+1];
        if ((bx - ax) * (cz - az) - (bz - az) * (cx - ax) >= -1e-9) continue;
        let inside = false;
        for (let j = 0; j < m; j++) {
          const id = idx[j];
          if (id === ia || id === ib || id === ic) continue;
          if (rtpPtInTriXZ(pts[(off+id)*2], pts[(off+id)*2+1], ax, az, bx, bz, cx, cz)) { inside = true; break; }
        }
        if (!inside) { outTris.push(ia, ib, ic); idx.splice(i, 1); clipped = true; break; }
      }
      if (!clipped) break;
    }
    if (idx.length === 3) outTris.push(idx[0], idx[1], idx[2]);
    else if (outTris.length === 0) { for (let i = 1; i + 1 < cnt; i++) outTris.push(0, i, i + 1); }
  }

  function rtpEmitBuilding(sink, bld, i, lod, earBuf) {
    const yb = bld.yBase[i], yt = bld.yTop[i], h = yt - yb;
    if (h <= 0.005) return;
    const wm = bld.wallMat[i], rm = bld.roofMat[i];
    const fl = bld.flags[i], rs = bld.roofShape[i];
    const uvs = Math.max(0.05, bld.uvU[i]);
    const sv = Math.max(0.35, h / Math.max(0.05, bld.uvV[i]));
    const pCnt = bld.polyCnt[i], pOff = bld.polyOff[i];
    const oo = i * 8, obb = bld.obb;

    if (lod >= 2 || (lod === 1 && h < 0.24) || pCnt < 3) {
      for (let k = 0; k < 4; k++) {
        const k1 = (k + 1) & 3;
        const ax = obb[oo + k*2], az = obb[oo + k*2 + 1];
        const cx = obb[oo + k1*2], cz = obb[oo + k1*2 + 1];
        const elen = Math.hypot(cx - ax, cz - az);
        if (elen < 1e-4) continue;
        const su = Math.max(0.25, elen / uvs);
        sink.pushQuad(wm, ax,yb,az, cx,yb,cz, cx,yt,cz, ax,yt,az, 0,0, su,0, su,sv, 0,sv);
      }
      sink.pushQuad(rm, obb[oo+0],yt,obb[oo+1], obb[oo+2],yt,obb[oo+3], obb[oo+4],yt,obb[oo+5], obb[oo+6],yt,obb[oo+7], 0,0, 1,0, 1,1, 0,1);
      if ((fl & 2) !== 0) {
        sink.pushQuad(rm, obb[oo+6],yb,obb[oo+7], obb[oo+4],yb,obb[oo+5], obb[oo+2],yb,obb[oo+3], obb[oo+0],yb,obb[oo+1], 0,0, 1,0, 1,1, 0,1);
      }
      return;
    }

    const pts = bld.polyPts;
    for (let k = 0; k < pCnt; k++) {
      const k1 = (k + 1) % pCnt;
      const ax = pts[(pOff + k)*2], az = pts[(pOff + k)*2 + 1];
      const cx = pts[(pOff + k1)*2], cz = pts[(pOff + k1)*2 + 1];
      const elen = Math.hypot(cx - ax, cz - az);
      if (elen < 1e-4) continue;
      const su = Math.max(0.25, elen / uvs);
      sink.pushQuad(wm, ax,yb,az, cx,yb,cz, cx,yt,cz, ax,yt,az, 0,0, su,0, su,sv, 0,sv);
    }

    if (lod === 0 && rs !== 0) {
      const peakH = rs === 3 ? Math.min(h * 0.35, 0.22) : Math.min(h * 0.25, 0.14);
      const axC = bld.cx[i], azC = bld.cz[i], ay = yt + peakH;
      for (let k = 0; k < pCnt; k++) {
        const k1 = (k + 1) % pCnt;
        sink.pushTri(rm, pts[(pOff+k)*2],yt,pts[(pOff+k)*2+1], pts[(pOff+k1)*2],yt,pts[(pOff+k1)*2+1], axC,ay,azC, 0,0, 1,0, 0.5,1);
      }
    } else {
      rtpTriangulateCcwXZ(pts, pOff, pCnt, earBuf);
      for (let k = 0; k + 2 < earBuf.length; k += 3) {
        const a = pOff + earBuf[k], c = pOff + earBuf[k+1], d = pOff + earBuf[k+2];
        const ax = pts[a*2], az = pts[a*2+1], cx = pts[c*2], cz = pts[c*2+1], dx = pts[d*2], dz = pts[d*2+1];
        sink.pushTri(rm, ax,yt,az, cx,yt,cz, dx,yt,dz, ax*0.25,az*0.25, cx*0.25,cz*0.25, dx*0.25,dz*0.25);
        if ((fl & 2) !== 0) {
          sink.pushTri(rm, ax,yb,az, dx,yb,dz, cx,yb,cz, ax*0.25,az*0.25, dx*0.25,dz*0.25, cx*0.25,cz*0.25);
        }
      }
    }

    if (lod === 0 && rs === 0 && h >= 0.08) {
      const yPar = yt + 0.0095;
      for (let k = 0; k < pCnt; k++) {
        const k1 = (k + 1) % pCnt;
        const ax = pts[(pOff+k)*2], az = pts[(pOff+k)*2+1];
        const cx = pts[(pOff+k1)*2], cz = pts[(pOff+k1)*2+1];
        const elen = Math.hypot(cx - ax, cz - az);
        if (elen < 1e-4) continue;
        const pu = Math.max(0.25, elen / uvs);
        sink.pushQuad(wm, ax,yt,az, cx,yt,cz, cx,yPar,cz, ax,yPar,az, 0,0.005, pu,0.005, pu,0.035, 0,0.035);
      }
    }
    if (lod === 0 && (fl & 1) !== 0 && h >= 0.26 && pCnt >= 4) {
      const e0x = obb[oo+2] - obb[oo+0], e0z = obb[oo+3] - obb[oo+1];
      const e1x = obb[oo+6] - obb[oo+0], e1z = obb[oo+7] - obb[oo+1];
      const l0 = Math.hypot(e0x, e0z), l1 = Math.hypot(e1x, e1z);
      let pa2 = 0;
      for (let k = 0; k < pCnt; k++) {
        const k1 = (k + 1) % pCnt;
        pa2 += pts[(pOff+k)*2] * pts[(pOff+k1)*2+1] - pts[(pOff+k1)*2] * pts[(pOff+k)*2+1];
      }
      const obbA = l0 * l1;
      if (l0 >= 0.18 && l1 >= 0.18 && obbA > 1e-5 && 0.5 * Math.abs(pa2) >= 0.72 * obbA) {
        const u0x = e0x / l0, u0z = e0z / l0;
        let u1x = e1x / l1, u1z = e1z / l1;
        if (u0x * u1z - u0z * u1x > 0) { u1x = -u1x; u1z = -u1z; }
        const ocx = 0.5 * (obb[oo+0] + obb[oo+4]), ocz = 0.5 * (obb[oo+1] + obb[oo+5]);
        const h0 = Math.min(0.22, l0 * 0.22), h1 = Math.min(0.22, l1 * 0.22), ch = Math.min(0.045, h * 0.08);
        const c0x = ocx - u0x*h0 - u1x*h1, c0z = ocz - u0z*h0 - u1z*h1;
        const c1x = ocx + u0x*h0 - u1x*h1, c1z = ocz + u0z*h0 - u1z*h1;
        const c2x = ocx + u0x*h0 + u1x*h1, c2z = ocz + u0z*h0 + u1z*h1;
        const c3x = ocx - u0x*h0 + u1x*h1, c3z = ocz - u0z*h0 + u1z*h1;
        const cy = yt + ch;
        const su = Math.max(0.25, h0 * 36.0), sw = Math.max(0.25, h1 * 36.0), csv = Math.max(0.25, ch * 18.0);
        sink.pushQuad(rm, c0x,yt,c0z, c1x,yt,c1z, c1x,cy,c1z, c0x,cy,c0z, 0,0, su,0, su,csv, 0,csv);
        sink.pushQuad(rm, c1x,yt,c1z, c2x,yt,c2z, c2x,cy,c2z, c1x,cy,c1z, 0,0, sw,0, sw,csv, 0,csv);
        sink.pushQuad(rm, c2x,yt,c2z, c3x,yt,c3z, c3x,cy,c3z, c2x,cy,c2z, 0,0, su,0, su,csv, 0,csv);
        sink.pushQuad(rm, c3x,yt,c3z, c0x,yt,c0z, c0x,cy,c0z, c3x,cy,c3z, 0,0, sw,0, sw,csv, 0,csv);
        sink.pushQuad(rm, c0x,cy,c0z, c1x,cy,c1z, c2x,cy,c2z, c3x,cy,c3z, 0,0, su,0, su,sw, 0,sw);
      }
    }
  }

  function rtpWarpAxis(t, camT, str) {
    const c = Math.max(0, Math.min(1, camT));
    const d = t - c;
    let w = c;
    if (d >= 0) {
      const span = Math.max(1e-5, 1 - c);
      w = c + span * Math.pow(Math.max(0, Math.min(1, d / span)), 1.65);
    } else {
      const span = Math.max(1e-5, c);
      w = c - span * Math.pow(Math.max(0, Math.min(1, -d / span)), 1.65);
    }
    return Math.max(0, Math.min(1, t + (w - t) * str));
  }

  function rtpEmitTerrainDem(sink, td, decoded, gMat, camX, camZ) {
    if (!td.enabled || !decoded || decoded.dnx < 2 || decoded.dnz < 2) return;
    const nx = Math.max(16, Math.min(256, td.nx | 0));
    const nz = Math.max(16, Math.min(256, td.nz | 0));
    const matIdx = td.groundMat >= 0 ? td.groundMat : Math.max(0, gMat);
    const spanX = decoded.x1 - decoded.x0, spanZ = decoded.z1 - decoded.z0;
    const camTx = (camX - decoded.x0) / spanX, camTz = (camZ - decoded.z0) / spanZ;
    const fxs = new Float32Array(nx + 1), fzs = new Float32Array(nz + 1);
    const xs = new Float32Array(nx + 1), zs = new Float32Array(nz + 1);
    for (let ix = 0; ix <= nx; ix++) { fxs[ix] = rtpWarpAxis(ix / nx, camTx, 0.55); xs[ix] = decoded.x0 + spanX * fxs[ix]; }
    for (let iz = 0; iz <= nz; iz++) { fzs[iz] = rtpWarpAxis(iz / nz, camTz, 0.55); zs[iz] = decoded.z0 + spanZ * fzs[iz]; }
    const stride = nx + 1;
    const hs = new Float32Array((nz + 1) * stride);
    for (let iz = 0; iz <= nz; iz++) {
      for (let ix = 0; ix <= nx; ix++) hs[iz * stride + ix] = sampleRtgDemY(decoded, xs[ix], zs[iz]);
    }
    for (let iz = 0; iz < nz; iz++) {
      const z0 = zs[iz], z1 = zs[iz + 1];
      const v0 = 0.999 - 0.998 * fzs[iz], v1 = 0.999 - 0.998 * fzs[iz + 1];
      for (let ix = 0; ix < nx; ix++) {
        const x0 = xs[ix], x1 = xs[ix + 1];
        const u0 = 0.001 + 0.998 * fxs[ix], u1 = 0.001 + 0.998 * fxs[ix + 1];
        const h00 = hs[iz * stride + ix], h10 = hs[iz * stride + ix + 1];
        const h01 = hs[(iz + 1) * stride + ix], h11 = hs[(iz + 1) * stride + ix + 1];
        sink.pushQuad(matIdx, x0,h01,z1, x1,h11,z1, x1,h10,z0, x0,h00,z0, u0,v1, u1,v1, u1,v0, u0,v0);
      }
    }
  }

  function rtpEstSweepTris(sw, lod) {
    const rawSegs = sw.ptCount >= 2 ? sw.ptCount - 1 : 0;
    if (rawSegs === 0) return 0;
    const segs = (lod <= 1 && sw.ptCount >= 3) ? (rawSegs + ((rawSegs / 3) | 0)) : rawSegs;
    if (lod === 0) {
      if (sw.profile === 0) return segs * (sw.barrierH > 0.001 ? 28 : 20);
      if (sw.profile === 1) return segs * 34;
      if (sw.profile === 2) return segs * (sw.roofH > 0.005 ? 30 : 20);
      if (sw.profile === 3) return segs * 6 + 4;
      return segs * 6;
    }
    if (lod === 1) return segs * 8;
    return (((rawSegs + 3) >> 2) * 6);
  }

  function rebuildBlueprintScene(bp, camState, triBudget, groundRtgDecoded, groundMatIndex) {
    const cp = Math.cos(camState.pitch);
    const ex = camState.target[0] + Math.sin(camState.yaw) * cp * camState.distance;
    const ey = camState.target[1] + Math.sin(camState.pitch) * camState.distance;
    const ez = camState.target[2] + Math.cos(camState.yaw) * cp * camState.distance;
    const fdx = camState.target[0] - ex, fdy = camState.target[1] - ey, fdz = camState.target[2] - ez;
    const flen = Math.hypot(fdx, fdy, fdz) || 1;
    const fx = fdx / flen, fz = fdz / flen;
    const fhz = Math.hypot(fx, fz);
    const hasFwd = fhz > 0.08;
    const fwdX = hasFwd ? fx / fhz : 0, fwdZ = hasFwd ? fz / fhz : -1;
    const budget = Math.max(2000, triBudget | 0);

    const bld = bp.buildings;
    const nb = bld.count;
    const bDist = new Float32Array(nb);
    const bH = new Float32Array(nb);
    const bBehind = new Uint8Array(nb);
    for (let i = 0; i < nb; i++) {
      const dx = bld.cx[i] - ex, dz = bld.cz[i] - ez;
      const d = Math.hypot(dx, dz);
      bDist[i] = d;
      bH[i] = bld.yTop[i] - bld.yBase[i];
      const dotF = hasFwd ? ((dx * fwdX + dz * fwdZ) / Math.max(d, 1e-4)) : 1.0;
      bBehind[i] = (hasFwd && dotF < -0.22) ? 1 : 0;
    }

    const bldLodFor = (i, q) => {
      const d = bDist[i];
      if (d <= 4.5 * q) return 0;
      if (bBehind[i]) return d <= 14.0 ? 2 : -1;
      if (d <= 5.5 * q) return 0;
      if (d <= 20.0 * q) return 1;
      if (d <= 125.0 * q) return 2;
      return (bH[i] / Math.max(d, 0.01) >= 0.0008 / q) ? 2 : -1;
    };

    const estBldTris = (i, l) => {
      if (l < 0) return 0;
      if (l >= 2 || (l === 1 && bH[i] < 0.24)) return ((bld.flags[i] & 2) !== 0) ? 12 : 10;
      const n = Math.max(3, bld.polyCnt[i]);
      let t = n * 2 + (n - 2);
      if (l === 0 && bld.roofShape[i] === 0 && bH[i] >= 0.08) t += n * 2;
      if (l === 0 && (bld.flags[i] & 1) !== 0 && bH[i] >= 0.26) t += 10;
      if ((bld.flags[i] & 2) !== 0) t += (n - 2);
      return t;
    };

    const sweeps = bp.sweeps;
    const ns = sweeps.length;
    const swDist = new Float32Array(ns);
    for (let i = 0; i < ns; i++) {
      swDist[i] = Math.max(0, Math.hypot(sweeps[i].cx - ex, sweeps[i].cz - ez) - sweeps[i].boundR);
    }
    const sweepLodFor = (i, q) => {
      const sw = sweeps[i], d = swDist[i];
      if (sw.profile === 4 || (sw.profile === 3 && sw.wallH <= 0.006)) return d <= 3.4 ? 0 : -1;
      if (sw.profile === 2 && sw.width < 0.045 && d > 20.0 * q) return -1;
      if (d <= 6.5 * q) return 0;
      if (d <= 26.0 * q) return 1;
      return 2;
    };

    let baseOverhead = bp.baseTriCount + (bp.terrainDem.enabled ? bp.terrainDem.nx * bp.terrainDem.nz * 2 : 0) + 6000;
    for (let i = 0; i < bp.baseBlasMeshes.length; i++) baseOverhead += bp.baseBlasMeshes[i].triCount;

    const estTotal = (q) => {
      let tot = baseOverhead;
      for (let i = 0; i < nb; i++) tot += estBldTris(i, bldLodFor(i, q));
      for (let i = 0; i < ns; i++) { const l = sweepLodFor(i, q); if (l >= 0) tot += rtpEstSweepTris(sweeps[i], l); }
      return tot;
    };

    let lo = 0.15, hi = 3.0;
    for (let it = 0; it < 8; it++) {
      const mid = 0.5 * (lo + hi);
      if (estTotal(mid) <= budget) lo = mid; else hi = mid;
    }
    const q = lo;

    // Emit static triangles
    const sink = createTriSink(Math.min(budget + 16384, 2200000));
    sink.appendRaw(bp.baseTris, bp.baseTriCount);
    if (bp.terrainDem.enabled) rtpEmitTerrainDem(sink, bp.terrainDem, groundRtgDecoded, groundMatIndex, ex, ez);
    const earBuf = [];
    for (let i = 0; i < nb; i++) {
      const l = bldLodFor(i, q);
      if (l >= 0) rtpEmitBuilding(sink, bld, i, l, earBuf);
    }
    for (let i = 0; i < ns; i++) {
      const l = sweepLodFor(i, q);
      if (l >= 0) rtpEmitSweepLod(sink, sweeps[i], l);
    }

    // Clone base BLAS mesh list and add quantized procedural pillar/station BLASes
    const blasMeshes = bp.baseBlasMeshes.slice();
    const pillarCache = new Map();
    const stationCache = new Map();
    const instCap = Math.min(bp.props.count + bp.pillars.count + bp.stations.count, 32768);
    let instN = 0;
    let iBlas = new Int32Array(Math.max(256, instCap));
    let iMatOv = new Int32Array(Math.max(256, instCap));
    let iX = new Float32Array(Math.max(256, instCap));
    let iY = new Float32Array(Math.max(256, instCap));
    let iZ = new Float32Array(Math.max(256, instCap));
    let iSc = new Float32Array(Math.max(256, instCap));
    let iRY = new Float32Array(Math.max(256, instCap));
    const pushInst = (bi, mo, px, py, pz, sc, ry) => {
      if (instN >= iBlas.length) {
        const cap = iBlas.length * 2;
        const gI = (a) => { const n = new Int32Array(cap); n.set(a); return n; };
        const gF = (a) => { const n = new Float32Array(cap); n.set(a); return n; };
        iBlas = gI(iBlas); iMatOv = gI(iMatOv);
        iX = gF(iX); iY = gF(iY); iZ = gF(iZ); iSc = gF(iSc); iRY = gF(iRY);
      }
      iBlas[instN] = bi; iMatOv[instN] = mo;
      iX[instN] = px; iY[instN] = py; iZ[instN] = pz; iSc[instN] = sc; iRY[instN] = ry;
      instN++;
    };

    const pl = bp.pillars;
    for (let i = 0; i < pl.count; i++) {
      const dx = pl.x[i] - ex, dz = pl.z[i] - ez, d = Math.hypot(dx, dz);
      if (hasFwd && d > 10.0 && (dx * fwdX + dz * fwdZ) / d < -0.25) continue;
      if (pl.style[i] === 2 && d > 14.0 * q) continue;
      if (d > 48.0 * q) continue;
      const plod = d <= 6.5 * q ? 0 : 1;
      const hStep = plod > 0 ? 0.020 : 0.010, wStep = plod > 0 ? 0.030 : 0.020;
      const hMm = Math.round(Math.max(0.020, Math.min(0.28, Math.round(pl.height[i] / hStep) * hStep)) * 1000);
      const wMm = Math.round(Math.max(0.020, Math.min(0.26, Math.round(pl.capW[i] / wStep) * wStep)) * 1000);
      const key = `${plod}|${pl.style[i]}|${hMm}|${wMm}|${pl.matMain[i]}|${pl.matTrim[i]}`;
      let bi = pillarCache.get(key);
      if (bi === undefined) {
        const bm = rtpBuildPillarBlas(pl.style[i], pl.height[i], pl.capW[i], pl.matMain[i], pl.matTrim[i], plod);
        bi = blasMeshes.length; blasMeshes.push(bm); pillarCache.set(key, bi);
      }
      pushInst(bi, -1, pl.x[i], pl.y[i], pl.z[i], 1.0, pl.rotY[i]);
    }

    const stn = bp.stations;
    for (let i = 0; i < stn.count; i++) {
      const d = Math.hypot(stn.x[i] - ex, stn.z[i] - ez);
      const slod = d <= 12.0 * q ? 0 : 1;
      const lC = Math.round(Math.max(0.60, Math.min(1.20, Math.round(stn.len[i] / 0.20) * 0.20)) * 100);
      const wC = Math.round(Math.max(0.18, Math.min(0.28, Math.round(stn.wid[i] / 0.04) * 0.04)) * 100);
      const dC = Math.round(Math.max(0.08, Math.min(0.16, Math.round(stn.deckH[i] / 0.02) * 0.02)) * 100);
      const key = `${slod}|${lC}|${wC}|${dC}|${stn.mSide[i]}|${stn.mTrim[i]}|${stn.mGlass[i]}|${stn.mRoof[i]}|${stn.mRail[i]}|${stn.mAcc[i]}`;
      let bi = stationCache.get(key);
      if (bi === undefined) {
        const bm = rtpBuildStationBlas(stn.deckH[i], stn.len[i], stn.wid[i], stn.mSide[i], stn.mTrim[i], stn.mGlass[i], stn.mRoof[i], stn.mRail[i], stn.mAcc[i], slod);
        bi = blasMeshes.length; blasMeshes.push(bm); stationCache.set(key, bi);
      }
      pushInst(bi, -1, stn.x[i], stn.y[i], stn.z[i], 1.0, stn.rotY[i]);
    }

    // Angular-size + view-cone culling on reusable OBJ prop instances
    const nBaseBlas = bp.baseBlasMeshes.length;
    const blasDiag = new Float32Array(nBaseBlas);
    for (let i = 0; i < nBaseBlas; i++) blasDiag[i] = bp.baseBlasMeshes[i].diag;
    const qInst = Math.max(0.35, Math.min(1.10, q));
    const angThresh = 0.0052 / qInst;
    const pr = bp.props;
    for (let i = 0; i < pr.count; i++) {
      const bi = pr.blasIdx[i];
      if (bi < 0 || bi >= nBaseBlas) continue;
      const dx = pr.x[i] - ex, dy = pr.y[i] - ey, dz = pr.z[i] - ez;
      const d = Math.max(0.01, Math.hypot(dx, dy, dz));
      if (hasFwd && d > 1.8) {
        const dxz = Math.hypot(dx, dz);
        if (dxz > 1e-4) {
          const dotF = (dx * fwdX + dz * fwdZ) / dxz;
          if (dotF < -0.15 || (d > 3.8 && dotF < 0.25)) continue;
        }
      }
      const diag = blasDiag[bi] * pr.scale[i];
      if ((diag < 0.032 && d > 2.2) || (d > 12.0 && diag < 0.10)) continue;
      if (diag / d < angThresh) continue;
      pushInst(bi, pr.matOv[i], pr.x[i], pr.y[i], pr.z[i], pr.scale[i], pr.rotY[i]);
    }

    const built = rtpBuildAcceleration(sink.data, sink.count, blasMeshes, {
      count: instN, blasIdx: iBlas, matOv: iMatOv, x: iX, y: iY, z: iZ, scale: iSc, rotY: iRY
    });
    return { ...built, qualityScale: q, centerXZ: [ex, ez], fwdXZ: [fwdX, fwdZ], eyePos: [ex, ey, ez] };
  }

  function rtpComputePolyObb(pts, off, cnt, outObb, oo) {
    let sx = 0, sz = 0;
    for (let i = 0; i < cnt; i++) { sx += pts[(off+i)*2]; sz += pts[(off+i)*2+1]; }
    const cx = sx / cnt, cz = sz / cnt;
    let bestArea = 1e30;
    const step = Math.max(1, (cnt / 12) | 0);
    for (let i = 0; i < cnt; i += step) {
      const i1 = (i + 1) % cnt;
      const ex = pts[(off+i1)*2] - pts[(off+i)*2], ez = pts[(off+i1)*2+1] - pts[(off+i)*2+1];
      const elen = Math.hypot(ex, ez);
      if (elen < 1e-5) continue;
      const ux = ex / elen, uz = ez / elen, vx = -uz, vz = ux;
      let mnu = 1e30, mxu = -1e30, mnv = 1e30, mxv = -1e30;
      for (let j = 0; j < cnt; j++) {
        const px = pts[(off+j)*2], pz = pts[(off+j)*2+1];
        const du = px * ux + pz * uz, dv = px * vx + pz * vz;
        if (du < mnu) mnu = du; if (du > mxu) mxu = du;
        if (dv < mnv) mnv = dv; if (dv > mxv) mxv = dv;
      }
      const area = (mxu - mnu) * (mxv - mnv);
      if (area < bestArea) {
        bestArea = area;
        outObb[oo+0] = mnu*ux + mnv*vx; outObb[oo+1] = mnu*uz + mnv*vz;
        outObb[oo+2] = mxu*ux + mnv*vx; outObb[oo+3] = mxu*uz + mnv*vz;
        outObb[oo+4] = mxu*ux + mxv*vx; outObb[oo+5] = mxu*uz + mxv*vz;
        outObb[oo+6] = mnu*ux + mxv*vx; outObb[oo+7] = mnu*uz + mxv*vz;
      }
    }
    if (bestArea >= 1e29) {
      let mnx = 1e30, mxx = -1e30, mnz = 1e30, mxz = -1e30;
      for (let j = 0; j < cnt; j++) {
        const px = pts[(off+j)*2], pz = pts[(off+j)*2+1];
        if (px < mnx) mnx = px; if (px > mxx) mxx = px;
        if (pz < mnz) mnz = pz; if (pz > mxz) mxz = pz;
      }
      outObb[oo+0] = mnx; outObb[oo+1] = mnz; outObb[oo+2] = mxx; outObb[oo+3] = mnz;
      outObb[oo+4] = mxx; outObb[oo+5] = mxz; outObb[oo+6] = mnx; outObb[oo+7] = mxz;
    }
    let obbA = 0;
    for (let k = 0; k < 4; k++) {
      const k1 = (k + 1) & 3;
      obbA += outObb[oo+k*2] * outObb[oo+k1*2+1] - outObb[oo+k1*2] * outObb[oo+k*2+1];
    }
    if (obbA > 0) {
      const tx = outObb[oo+2], tz = outObb[oo+3];
      outObb[oo+2] = outObb[oo+6]; outObb[oo+3] = outObb[oo+7];
      outObb[oo+6] = tx; outObb[oo+7] = tz;
    }
    return [cx, cz];
  }

  async function parseRtpArrayBuffer(buf, name = "RTP Scene", groundRes = 1024, triBudget = 1050000) {
    if (buf.byteLength < 144) throw new Error("RTP file too small");
    const dv = new DataView(buf);
    const magic = String.fromCharCode(dv.getUint8(0), dv.getUint8(1), dv.getUint8(2), dv.getUint8(3));
    if (magic !== "RTP1") throw new Error("Invalid RTP magic: " + magic);
    const version = dv.getUint32(4, true);
    if (version !== 1) throw new Error("Unsupported RTP version: " + version);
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
    const baseTriCount = dv.getUint32(80, true);
    const baseBlasCount = dv.getUint32(84, true);
    const propInstCount = dv.getUint32(88, true);
    const buildingCount = dv.getUint32(92, true);
    const sweepCount = dv.getUint32(96, true);
    const pillarCount = dv.getUint32(100, true);
    const stationCount = dv.getUint32(104, true);
    const atlasW = dv.getUint32(108, true);
    const atlasH = dv.getUint32(112, true);
    const atlasPngSize = dv.getUint32(116, true);
    const groundRtgSize = dv.getUint32(120, true);
    const rawGMat = dv.getUint32(124, true);
    const groundMatIdx = rawGMat === 0xFFFFFFFF ? -1 : rawGMat;
    const terrainEnabled = dv.getUint32(128, true) !== 0;
    const terrainNx = dv.getUint32(132, true);
    const terrainNz = dv.getUint32(136, true);
    const terrainMat = dv.getInt32(140, true);

    let off = 144;
    let atlas = { w: 1, h: 1, data: new Uint8Array([255, 255, 255, 255]) };
    if (compressed) {
      if (atlasPngSize > 0) atlas = await decodePngBlob(new Blob([new Uint8Array(buf, off, atlasPngSize)], { type: "image/png" }));
      off += atlasPngSize;
    } else if (atlasW > 0 && atlasH > 0) {
      const n = atlasW * atlasH * 4;
      atlas = { w: atlasW, h: atlasH, data: new Uint8Array(buf.slice(off, off + n)) };
      off += n;
    }
    let groundRtgBuf = null;
    if (groundRtgSize > 0) { groundRtgBuf = buf.slice(off, off + groundRtgSize); off += groundRtgSize; }

    let payloadBuf;
    if (compressed) {
      if (typeof DecompressionStream === "undefined") throw new Error("DecompressionStream unavailable");
      const ds = new DecompressionStream("deflate");
      payloadBuf = await new Response(new Blob([new Uint8Array(buf, off)]).stream().pipeThrough(ds)).arrayBuffer();
    } else {
      payloadBuf = buf.slice(off, off + payloadRawSize);
    }

    const pdv = new DataView(payloadBuf);
    const u8 = new Uint8Array(payloadBuf);
    let po = 0;

    const spheres = new Float32Array(Math.max(1, sphereCount) * 12);
    if (sphereCount > 0) { spheres.set(new Float32Array(payloadBuf, po, sphereCount * 12)); po += sphereCount * 48; }
    const mats = new Float32Array(Math.max(1, matCount) * 16);
    if (matCount > 0) { mats.set(new Float32Array(payloadBuf, po, matCount * 16)); po += matCount * 64; }

    const baseTris = new Float32Array(Math.max(1, baseTriCount) * 28);
    if (baseTriCount > 0) {
      const bBytes = baseTriCount * 112;
      baseTris.set(new Float32Array(u8.buffer, u8.byteOffset + po, baseTriCount * 28));
      po += bBytes;
    }

    const baseBlasMeshes = new Array(baseBlasCount);
    for (let i = 0; i < baseBlasCount; i++) {
      const tc = pdv.getUint32(po, true); po += 4;
      const bmin = [pdv.getFloat32(po, true), pdv.getFloat32(po + 4, true), pdv.getFloat32(po + 8, true)]; po += 12;
      const bmax = [pdv.getFloat32(po, true), pdv.getFloat32(po + 4, true), pdv.getFloat32(po + 8, true)]; po += 12;
      const tBytes = tc * 112;
      const tris = new Float32Array(tc * 28);
      if (tc > 0) tris.set(new Float32Array(u8.buffer, u8.byteOffset + po, tc * 28));
      po += tBytes;
      const diag = Math.max(0.01, Math.hypot(bmax[0] - bmin[0], bmax[1] - bmin[1], bmax[2] - bmin[2]));
      baseBlasMeshes[i] = { tris, triCount: tc, bmin, bmax, diag };
    }

    const props = {
      count: propInstCount,
      blasIdx: new Int32Array(propInstCount),
      matOv: new Int32Array(propInstCount),
      x: new Float32Array(propInstCount),
      y: new Float32Array(propInstCount),
      z: new Float32Array(propInstCount),
      scale: new Float32Array(propInstCount),
      rotY: new Float32Array(propInstCount)
    };
    for (let i = 0; i < propInstCount; i++) {
      props.blasIdx[i] = pdv.getInt32(po + 0, true);
      props.matOv[i] = pdv.getInt32(po + 4, true);
      props.x[i] = pdv.getFloat32(po + 8, true);
      props.y[i] = pdv.getFloat32(po + 12, true);
      props.z[i] = pdv.getFloat32(po + 16, true);
      props.scale[i] = pdv.getFloat32(po + 20, true);
      props.rotY[i] = pdv.getFloat32(po + 24, true);
      po += 28;
    }

    // First pass over buildings: count total polygon vertices? Growable Float32Array avoids double scan!
    const bYBase = new Float32Array(buildingCount), bYTop = new Float32Array(buildingCount);
    const bUvU = new Float32Array(buildingCount), bUvV = new Float32Array(buildingCount);
    const bWMat = new Int32Array(buildingCount), bRMat = new Int32Array(buildingCount);
    const bRShape = new Uint8Array(buildingCount), bFlags = new Uint8Array(buildingCount);
    const bPolyOff = new Uint32Array(buildingCount), bPolyCnt = new Uint16Array(buildingCount);
    const bObb = new Float32Array(buildingCount * 8);
    const bCx = new Float32Array(buildingCount), bCz = new Float32Array(buildingCount);
    let polyPts = new Float32Array(Math.max(1024, buildingCount * 10));
    let polyLen = 0;
    const tmpP = [];
    for (let i = 0; i < buildingCount; i++) {
      bYBase[i] = pdv.getFloat32(po + 0, true);
      bYTop[i] = pdv.getFloat32(po + 4, true);
      bUvU[i] = pdv.getFloat32(po + 8, true);
      bUvV[i] = pdv.getFloat32(po + 12, true);
      bWMat[i] = pdv.getInt32(po + 16, true);
      bRMat[i] = pdv.getInt32(po + 20, true);
      bRShape[i] = pdv.getUint8(po + 24);
      bFlags[i] = pdv.getUint8(po + 25);
      const pc = pdv.getUint16(po + 26, true);
      po += 28;
      // Clean polygon: drop short edges (<0.004) and enforce CCW winding (signedArea < 0)
      tmpP.length = 0;
      for (let k = 0; k < pc; k++) {
        const px = pdv.getFloat32(po, true), pz = pdv.getFloat32(po + 4, true); po += 8;
        if (tmpP.length === 0 || Math.hypot(px - tmpP[tmpP.length - 2], pz - tmpP[tmpP.length - 1]) >= 0.004) {
          tmpP.push(px, pz);
        }
      }
      if (tmpP.length >= 4 && Math.hypot(tmpP[0] - tmpP[tmpP.length - 2], tmpP[1] - tmpP[tmpP.length - 1]) < 0.004) {
        tmpP.length -= 2;
      }
      const nClean = (tmpP.length >> 1);
      bPolyOff[i] = polyLen;
      if (nClean >= 3) {
        let sa = 0;
        for (let k = 0; k < nClean; k++) {
          const k1 = (k + 1) % nClean;
          sa += tmpP[k*2] * tmpP[k1*2+1] - tmpP[k1*2] * tmpP[k*2+1];
        }
        if ((polyLen + nClean) * 2 > polyPts.length) {
          const np = new Float32Array(polyPts.length * 2);
          np.set(polyPts.subarray(0, polyLen * 2));
          polyPts = np;
        }
        if (sa > 0) {
          for (let k = 0; k < nClean; k++) {
            const rk = nClean - 1 - k;
            polyPts[(polyLen + k)*2] = tmpP[rk*2];
            polyPts[(polyLen + k)*2 + 1] = tmpP[rk*2 + 1];
          }
        } else {
          for (let k = 0; k < nClean; k++) {
            polyPts[(polyLen + k)*2] = tmpP[k*2];
            polyPts[(polyLen + k)*2 + 1] = tmpP[k*2 + 1];
          }
        }
        bPolyCnt[i] = nClean;
        const cc = rtpComputePolyObb(polyPts, polyLen, nClean, bObb, i * 8);
        bCx[i] = cc[0]; bCz[i] = cc[1];
        polyLen += nClean;
      } else {
        bPolyCnt[i] = 0;
      }
    }
    const buildings = {
      count: buildingCount,
      polyPts: polyPts.subarray(0, polyLen * 2),
      polyOff: bPolyOff, polyCnt: bPolyCnt, obb: bObb, cx: bCx, cz: bCz,
      yBase: bYBase, yTop: bYTop, uvU: bUvU, uvV: bUvV,
      wallMat: bWMat, roofMat: bRMat, roofShape: bRShape, flags: bFlags
    };

    const sweeps = new Array(sweepCount);
    for (let i = 0; i < sweepCount; i++) {
      const profile = pdv.getUint8(po + 0);
      const width = pdv.getFloat32(po + 4, true), topWidth = pdv.getFloat32(po + 8, true);
      const depth = pdv.getFloat32(po + 12, true), wallH = pdv.getFloat32(po + 16, true);
      const barrierH = pdv.getFloat32(po + 20, true), roofH = pdv.getFloat32(po + 24, true);
      const uvV = pdv.getFloat32(po + 28, true);
      const matTop = pdv.getInt32(po + 32, true), matSide = pdv.getInt32(po + 36, true);
      const matParapet = pdv.getInt32(po + 40, true), matRail = pdv.getInt32(po + 44, true);
      const matGlass = pdv.getInt32(po + 48, true), matRoof = pdv.getInt32(po + 52, true);
      const ptCount = pdv.getUint32(po + 56, true);
      po += 60;
      const pts = new Float32Array(ptCount * 3);
      let mnx = 1e30, mxx = -1e30, mnz = 1e30, mxz = -1e30;
      for (let k = 0; k < ptCount; k++) {
        const px = pdv.getFloat32(po, true), py = pdv.getFloat32(po + 4, true), pz = pdv.getFloat32(po + 8, true);
        po += 12;
        pts[k*3] = px; pts[k*3+1] = py; pts[k*3+2] = pz;
        if (px < mnx) mnx = px; if (px > mxx) mxx = px;
        if (pz < mnz) mnz = pz; if (pz > mxz) mxz = pz;
      }
      sweeps[i] = {
        profile, width, topWidth, depth, wallH, barrierH, roofH, uvV,
        matTop, matSide, matParapet, matRail, matGlass, matRoof,
        pts, ptCount,
        cx: ptCount > 0 ? 0.5 * (mnx + mxx) : 0,
        cz: ptCount > 0 ? 0.5 * (mnz + mxz) : 0,
        boundR: ptCount > 0 ? 0.5 * Math.hypot(mxx - mnx, mxz - mnz) + width * 0.5 : 0
      };
    }

    const pillars = {
      count: pillarCount,
      style: new Uint8Array(pillarCount),
      x: new Float32Array(pillarCount), y: new Float32Array(pillarCount), z: new Float32Array(pillarCount),
      height: new Float32Array(pillarCount), capW: new Float32Array(pillarCount), rotY: new Float32Array(pillarCount),
      matMain: new Int32Array(pillarCount), matTrim: new Int32Array(pillarCount)
    };
    for (let i = 0; i < pillarCount; i++) {
      pillars.style[i] = Math.min(2, pdv.getUint8(po + 0));
      pillars.x[i] = pdv.getFloat32(po + 4, true);
      pillars.y[i] = pdv.getFloat32(po + 8, true);
      pillars.z[i] = pdv.getFloat32(po + 12, true);
      pillars.height[i] = pdv.getFloat32(po + 16, true);
      pillars.capW[i] = pdv.getFloat32(po + 20, true);
      pillars.rotY[i] = pdv.getFloat32(po + 24, true);
      pillars.matMain[i] = pdv.getInt32(po + 28, true);
      pillars.matTrim[i] = pdv.getInt32(po + 32, true);
      po += 36;
    }

    const stations = {
      count: stationCount,
      x: new Float32Array(stationCount), y: new Float32Array(stationCount), z: new Float32Array(stationCount),
      deckH: new Float32Array(stationCount), len: new Float32Array(stationCount), wid: new Float32Array(stationCount), rotY: new Float32Array(stationCount),
      mSide: new Int32Array(stationCount), mTrim: new Int32Array(stationCount), mGlass: new Int32Array(stationCount),
      mRoof: new Int32Array(stationCount), mRail: new Int32Array(stationCount), mAcc: new Int32Array(stationCount)
    };
    for (let i = 0; i < stationCount; i++) {
      stations.x[i] = pdv.getFloat32(po + 0, true);
      stations.y[i] = pdv.getFloat32(po + 4, true);
      stations.z[i] = pdv.getFloat32(po + 8, true);
      stations.deckH[i] = pdv.getFloat32(po + 12, true);
      stations.len[i] = pdv.getFloat32(po + 16, true);
      stations.wid[i] = pdv.getFloat32(po + 20, true);
      stations.rotY[i] = pdv.getFloat32(po + 24, true);
      stations.mSide[i] = pdv.getInt32(po + 28, true);
      stations.mTrim[i] = pdv.getInt32(po + 32, true);
      stations.mGlass[i] = pdv.getInt32(po + 36, true);
      stations.mRoof[i] = pdv.getInt32(po + 40, true);
      stations.mRail[i] = pdv.getInt32(po + 44, true);
      stations.mAcc[i] = pdv.getInt32(po + 48, true);
      po += 52;
    }

    // Re-rasterize embedded RTG1 ground texture into reserved atlas slot (or splice larger if requested)
    let decodedRtg = null;
    if (groundRtgBuf && groundMatIdx >= 0 && groundMatIdx < matCount) {
      decodedRtg = await decodeRtgArrayBuffer(groundRtgBuf);
      const mo = groundMatIdx * 16;
      const x0 = Math.round(mats[mo + 8] * atlas.w - 0.5);
      const y0 = Math.round(mats[mo + 9] * atlas.h - 0.5);
      const tw = Math.round(mats[mo + 10] * atlas.w) + 1;
      const th = Math.round(mats[mo + 11] * atlas.h) + 1;
      const wantInPlace = (groundRes <= Math.max(tw, th)) && tw === th && x0 >= 0 && y0 >= 0 && x0 + tw <= atlas.w && y0 + th <= atlas.h;
      if (wantInPlace) {
        const gImg = rasterizeRtgRegion(decodedRtg, tw, decodedRtg.x0, decodedRtg.x1, decodedRtg.z0, decodedRtg.z1);
        for (let y = 0; y < gImg.h; y++) {
          atlas.data.set(gImg.data.subarray(y * gImg.w * 4, (y + 1) * gImg.w * 4), ((y0 + y) * atlas.w + x0) * 4);
        }
      } else {
        const gImg = rasterizeRtgRegion(decodedRtg, groundRes, decodedRtg.x0, decodedRtg.x1, decodedRtg.z0, decodedRtg.z1);
        const gw = gImg.w, gh = gImg.h, sw = atlas.w, sh = atlas.h;
        const cw = Math.max(gw + 2, sw), ch = gh + sh + 4, smallY0 = gh + 3;
        const comb = new Uint8Array(cw * ch * 4);
        comb.fill(255);
        for (let y = 0; y < gh; y++) comb.set(gImg.data.subarray(y * gw * 4, (y + 1) * gw * 4), ((y + 1) * cw + 1) * 4);
        for (let y = 0; y < sh; y++) comb.set(atlas.data.subarray(y * sw * 4, (y + 1) * sw * 4), (smallY0 + y) * cw * 4);
        for (let m = 0; m < matCount; m++) {
          const moff = m * 16, fl = (mats[moff + 7] + 0.5) | 0;
          if (m === groundMatIdx) {
            mats[moff + 7] = fl | 1;
            mats[moff + 8] = 1.5 / cw; mats[moff + 9] = 1.5 / ch;
            mats[moff + 10] = Math.max(gw - 1, 1) / cw; mats[moff + 11] = Math.max(gh - 1, 1) / ch;
          } else {
            if ((fl & 1) !== 0) {
              mats[moff + 8] = (mats[moff + 8] * sw) / cw;
              mats[moff + 9] = (smallY0 + mats[moff + 9] * sh) / ch;
              mats[moff + 10] = (mats[moff + 10] * sw) / cw;
              mats[moff + 11] = (mats[moff + 11] * sh) / ch;
            }
            if ((fl & 2) !== 0) {
              mats[moff + 12] = (mats[moff + 12] * sw) / cw;
              mats[moff + 13] = (smallY0 + mats[moff + 13] * sh) / ch;
              mats[moff + 14] = (mats[moff + 14] * sw) / cw;
              mats[moff + 15] = (mats[moff + 15] * sh) / ch;
            }
          }
        }
        atlas = { w: cw, h: ch, data: comb };
      }
    }

    const blueprint = {
      baseTris, baseTriCount, baseBlasMeshes, props, buildings, sweeps, pillars, stations,
      terrainDem: { enabled: terrainEnabled, nx: terrainNx, nz: terrainNz, groundMat: terrainMat }
    };
    const initial = rebuildBlueprintScene(blueprint, cam, triBudget, decodedRtg, groundMatIdx);
    return {
      name, cam, sky, roughness, sun, haze, sunDirect,
      rtpBuf: groundRtgBuf ? buf : null,
      groundRtgDecoded: decodedRtg,
      groundMatIndex: decodedRtg ? groundMatIdx : -1,
      blueprint,
      lodCenterXZ: initial.centerXZ,
      lodFwdXZ: initial.fwdXZ,
      lodEyePos: initial.eyePos,
      lodQualityScale: initial.qualityScale,
      prepacked: {
        spheres, sphereCount,
        tris: initial.tris, triCount: initial.triCount,
        bvh: initial.bvh, bvhCount: initial.bvhCount,
        mats, matCount,
        instances: initial.instances, instCount: initial.instCount,
        tlasRoot: initial.tlasRoot,
        atlas
      }
    };
  }

  function stepBlueprintLod(st, navigating, idleMs) {
    if (!st.blueprint || navigating || idleMs < 250) return false;
    const cp = Math.cos(st.pitch);
    const ex = st.target[0] + Math.sin(st.yaw) * cp * st.distance;
    const ey = st.target[1] + Math.sin(st.pitch) * st.distance;
    const ez = st.target[2] + Math.cos(st.yaw) * cp * st.distance;
    const dx = ex - st.lodCenterXZ[0], dz = ez - st.lodCenterXZ[1];
    const moved = Math.hypot(dx, dz) >= 1.5;
    const fdx = st.target[0] - ex, fdz = st.target[2] - ez;
    const fhz = Math.hypot(fdx, fdz);
    let turned = false;
    if (fhz > 0.08) {
      const nfx = fdx / fhz, nfz = fdz / fhz;
      const dot = nfx * st.lodFwdXZ[0] + nfz * st.lodFwdXZ[1];
      if (dot < 0.78) turned = true;
    }
    if (!moved && !turned) return false;
    const rebuilt = rebuildBlueprintScene(st.blueprint, st, st.triBudget || 1050000, st.groundRtgDecoded, st.groundMatIndex);
    st.tris = rebuilt.tris; st.triCount = rebuilt.triCount;
    st.bvh = rebuilt.bvh; st.bvhCount = rebuilt.bvhCount;
    st.instances = rebuilt.instances; st.instCount = rebuilt.instCount;
    st.tlasRoot = rebuilt.tlasRoot;
    st.lodCenterXZ = rebuilt.centerXZ;
    st.lodFwdXZ = rebuilt.fwdXZ;
    st.lodEyePos = rebuilt.eyePos;
    st.lodQualityScale = rebuilt.qualityScale;
    st.geoDirty = true;
    st.frame = 0;
    st.sceneResetSeq++;
    return true;
  }
