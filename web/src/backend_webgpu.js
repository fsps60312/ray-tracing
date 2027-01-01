  // WebGPU Compute Backend (Spheres + BVH Triangles + RGBA8 Atlas)
  const WGSL_COMPUTE = /* wgsl */`
struct Sphere { cr: vec4<f32>, at: vec4<f32>, pr: vec4<f32> };
struct Tri { v0: vec4<f32>, e1: vec4<f32>, e2: vec4<f32>, n0: vec4<f32>, n1: vec4<f32>, n2: vec4<f32>, mp: vec4<f32> };
struct Node { bmin_l: vec4<f32>, bmax_c: vec4<f32> };
struct Mat { at: vec4<f32>, pr: vec4<f32>, tr: vec4<f32>, er: vec4<f32> };
struct Inst { ps: vec4<f32>, rb: vec4<f32> };
struct U {
  cam_o: vec4<f32>, cam_f: vec4<f32>, cam_r: vec4<f32>, cam_u: vec4<f32>,
  dims: vec4<u32>, counts: vec4<u32>, misc: vec4<f32>, sun_haze: vec4<f32>
};
@group(0) @binding(0) var<uniform> u : U;
@group(0) @binding(1) var<storage, read> spheres : array<Sphere>;
@group(0) @binding(2) var<storage, read> tris : array<Tri>;
@group(0) @binding(3) var<storage, read> bvh : array<Node>;
@group(0) @binding(4) var<storage, read> mats : array<Mat>;
@group(0) @binding(5) var atlas : texture_2d<f32>;
@group(0) @binding(6) var samp : sampler;
@group(0) @binding(7) var<storage, read_write> accum : array<vec4<f32>>;
@group(0) @binding(8) var<storage, read> insts : array<Inst>;

const TWO_PI : f32 = 6.28318530718;
fn rt_hash_u32(v: u32) -> u32 {
  var x = v;
  x = x ^ (x >> 16u);
  x = x * 0x7feb352du;
  x = x ^ (x >> 15u);
  x = x * 0x846ca68bu;
  x = x ^ (x >> 16u);
  return x;
}
fn rt_init_rng(px: u32, py: u32, sidx: u32) -> u32 {
  return rt_hash_u32((px * 1973u) ^ (py * 9277u) ^ ((sidx + 1u) * 26699u));
}
fn rt_subpixel_jitter(px: u32, py: u32, sidx: u32) -> vec2<f32> {
  let h = rt_hash_u32((px * 0x27d4eb2du) ^ (py * 0x165667b1u) ^ 0x9e3779b9u);
  let shift = vec2<f32>(f32(h & 0xffffu), f32(h >> 16u)) * (1.0 / 65536.0);
  return fract(shift + f32(sidx) * vec2<f32>(0.7548776662, 0.5698402910));
}
fn pcg_next(s: ptr<function, u32>) -> u32 {
  *s = (*s) * 747796405u + 2891336453u;
  let x = *s;
  let w = ((x >> ((x >> 28u) + 4u)) ^ x) * 277803737u;
  return (w >> 22u) ^ w;
}
fn rand01(s: ptr<function, u32>) -> f32 { return f32(pcg_next(s)) * (1.0 / 4294967296.0); }
fn rand_unit(s: ptr<function, u32>) -> vec3<f32> {
  let z = rand01(s) * 2.0 - 1.0; let a = rand01(s) * TWO_PI; let r = sqrt(max(0.0, 1.0 - z * z));
  return vec3<f32>(r * cos(a), r * sin(a), z);
}
fn schlick(ct: f32, ri: f32) -> f32 {
  var r0 = (1.0 - ri) / (1.0 + ri); r0 *= r0;
  let m = 1.0 - ct; let m2 = m * m;
  return r0 + (1.0 - r0) * (m2 * m2 * m);
}
fn eval_sun_col(sun_dir: vec3<f32>) -> vec3<f32> {
  let warm = clamp((0.55 - sun_dir.y) / 0.35, 0.0, 1.0);
  return mix(vec3<f32>(1.0, 0.93, 0.82), vec3<f32>(1.0, 0.78, 0.50), warm);
}
fn sky(rd: vec3<f32>, si: f32, sun_dir: vec3<f32>, sun_direct: f32, allow_sun: bool) -> vec3<f32> {
  let warm = clamp((0.55 - sun_dir.y) / 0.35, 0.0, 1.0);
  let twilight = clamp((0.24 - sun_dir.y) / 0.18, 0.0, 1.0);
  let t_def = clamp(0.5 * (rd.y + 1.0), 0.0, 1.0);
  let t_warm = pow(clamp(rd.y * 3.2, 0.0, 1.0), 0.65);
  let t = mix(t_def, t_warm, max(warm, twilight));
  var horizon = mix(vec3<f32>(0.82, 0.88, 0.96), vec3<f32>(0.92, 0.72, 0.52), warm);
  horizon = mix(horizon, vec3<f32>(0.95, 0.50, 0.32), twilight * 0.78);
  var zenith  = mix(vec3<f32>(0.22, 0.42, 0.78), vec3<f32>(0.10, 0.28, 0.68), warm);
  zenith = mix(zenith, vec3<f32>(0.04, 0.10, 0.28), twilight);
  let sd = max(dot(rd, sun_dir), 0.0);
  let sd2 = sd * sd;
  let sd4 = sd2 * sd2;
  let sd16 = sd4 * sd4 * sd4 * sd4;
  let sd32 = sd16 * sd16;
  let sd64 = sd32 * sd32;
  var s = mix(horizon, zenith, t) * si;
  if (twilight > 0.0) {
    let band = exp(-abs(rd.y) * 9.0) * (0.28 + 0.72 * (sd2 * sd));
    s += vec3<f32>(1.0, 0.48, 0.26) * (band * twilight * 0.55 * si);
  }
  let sun = select(0.0, (sd64 * sd64) * 6.0 * si, allow_sun || sun_direct <= 0.0);
  let halo = sd16 * 0.26 * warm * si;
  return s + eval_sun_col(sun_dir) * (sun + halo);
}
fn is_occluded(ro: vec3<f32>, rd: vec3<f32>) -> bool {
  for (var i = 0u; i < u.dims.z; i++) {
    let c = spheres[i].cr.xyz; let r = spheres[i].cr.w;
    let oc = ro - c; let bb = dot(oc, rd); let disc = bb * bb - (dot(oc, oc) - r * r);
    if (disc > 0.0) {
      let sd = sqrt(disc); var t = -bb - sd; if (t < 0.001) { t = -bb + sd; }
      if (t >= 0.001) { return true; }
    }
  }
  let tlas_root = i32(u.counts.z) - 1;
  let has_static = (u.counts.x > 0u && tlas_root != 0);
  let has_tlas = (tlas_root >= 0 && u32(tlas_root) < u.counts.x);
  if (!has_static && !has_tlas) { return false; }
  let inv_rd = vec3<f32>(
    select(select(-1e30, 1e30, rd.x >= 0.0), 1.0 / rd.x, abs(rd.x) > 1e-8),
    select(select(-1e30, 1e30, rd.y >= 0.0), 1.0 / rd.y, abs(rd.y) > 1e-8),
    select(select(-1e30, 1e30, rd.z >= 0.0), 1.0 / rd.z, abs(rd.z) > 1e-8)
  );
  if (has_static) {
    var st : array<i32, 64>; var sp = 0;
    if (hit_aabb_t(bvh[0].bmin_l.xyz, bvh[0].bmax_c.xyz, ro, inv_rd, 1e30) < 1e29) {
      st[sp] = 0; sp++;
    }
    var iters = 0;
    while (sp > 0 && iters < 1024) {
      iters++; sp--; let nd = bvh[st[sp]];
      let cnt = i32(nd.bmax_c.w + 0.5); let off = i32(nd.bmin_l.w + 0.5);
      if (cnt > 0) {
        for (var k = 0; k < cnt; k++) {
          let tr = tris[off + k];
          let pv = cross(rd, tr.e2.xyz); let det = dot(tr.e1.xyz, pv);
          if (abs(det) < 1e-7) { continue; }
          let inv_d = 1.0 / det; let tv = ro - tr.v0.xyz;
          let bu = dot(tv, pv) * inv_d; if (bu < 0.0 || bu > 1.0) { continue; }
          let qv = cross(tv, tr.e1.xyz); let bv = dot(rd, qv) * inv_d;
          if (bv < 0.0 || bu + bv > 1.0) { continue; }
          let t = dot(tr.e2.xyz, qv) * inv_d;
          if (t >= 0.001) { return true; }
        }
      } else {
        if (hit_aabb_t(bvh[off].bmin_l.xyz, bvh[off].bmax_c.xyz, ro, inv_rd, 1e30) < 1e29 && sp + 1 <= 64) { st[sp] = off; sp++; }
        if (hit_aabb_t(bvh[off + 1].bmin_l.xyz, bvh[off + 1].bmax_c.xyz, ro, inv_rd, 1e30) < 1e29 && sp + 1 <= 64) { st[sp] = off + 1; sp++; }
      }
    }
  }
  if (has_tlas) {
    var st : array<i32, 64>; var sp = 0;
    if (hit_aabb_t(bvh[tlas_root].bmin_l.xyz, bvh[tlas_root].bmax_c.xyz, ro, inv_rd, 1e30) < 1e29) {
      st[sp] = tlas_root; sp++;
    }
    var iters = 0;
    while (sp > 0 && iters < 512) {
      iters++; sp--; let nd = bvh[st[sp]];
      let cnt = i32(nd.bmax_c.w + 0.5); let off = i32(nd.bmin_l.w + 0.5);
      if (cnt > 0) {
        for (var k = 0; k < cnt; k++) {
          let ins = insts[off + k];
          let sc = ins.ps.w; let inv_s = 1.0 / max(sc, 1e-5);
          let d = (ro - ins.ps.xyz) * inv_s;
          let cy = ins.rb.x; let sy = ins.rb.y;
          let lro = vec3<f32>(d.x * cy - d.z * sy, d.y, d.x * sy + d.z * cy);
          let lrd = vec3<f32>(rd.x * cy - rd.z * sy, rd.y, rd.x * sy + rd.z * cy);
          let linv = vec3<f32>(
            select(select(-1e30, 1e30, lrd.x >= 0.0), 1.0 / lrd.x, abs(lrd.x) > 1e-8),
            select(select(-1e30, 1e30, lrd.y >= 0.0), 1.0 / lrd.y, abs(lrd.y) > 1e-8),
            select(select(-1e30, 1e30, lrd.z >= 0.0), 1.0 / lrd.z, abs(lrd.z) > 1e-8)
          );
          let br = i32(ins.rb.z + 0.5);
          let bsp = sp;
          if (hit_aabb_t(bvh[br].bmin_l.xyz, bvh[br].bmax_c.xyz, lro, linv, 1e30) < 1e29 && sp < 64) { st[sp] = br; sp++; }
          var bi = 0;
          while (sp > bsp && bi < 512) {
            bi++; sp--; let bn = bvh[st[sp]];
            let bc = i32(bn.bmax_c.w + 0.5); let bo = i32(bn.bmin_l.w + 0.5);
            if (bc > 0) {
              for (var m = 0; m < bc; m++) {
                let tr = tris[bo + m];
                let pv = cross(lrd, tr.e2.xyz); let det = dot(tr.e1.xyz, pv);
                if (abs(det) < 1e-7) { continue; }
                let inv_d = 1.0 / det; let tv = lro - tr.v0.xyz;
                let bu = dot(tv, pv) * inv_d; if (bu < 0.0 || bu > 1.0) { continue; }
                let qv = cross(tv, tr.e1.xyz); let bv = dot(lrd, qv) * inv_d;
                if (bv < 0.0 || bu + bv > 1.0) { continue; }
                if (dot(tr.e2.xyz, qv) * inv_d * sc >= 0.001) { return true; }
              }
            } else {
              if (hit_aabb_t(bvh[bo].bmin_l.xyz, bvh[bo].bmax_c.xyz, lro, linv, 1e30) < 1e29 && sp < 64) { st[sp] = bo; sp++; }
              if (hit_aabb_t(bvh[bo + 1].bmin_l.xyz, bvh[bo + 1].bmax_c.xyz, lro, linv, 1e30) < 1e29 && sp < 64) { st[sp] = bo + 1; sp++; }
            }
          }
        }
      } else {
        if (hit_aabb_t(bvh[off].bmin_l.xyz, bvh[off].bmax_c.xyz, ro, inv_rd, 1e30) < 1e29 && sp < 64) { st[sp] = off; sp++; }
        if (hit_aabb_t(bvh[off + 1].bmin_l.xyz, bvh[off + 1].bmax_c.xyz, ro, inv_rd, 1e30) < 1e29 && sp < 64) { st[sp] = off + 1; sp++; }
      }
    }
  }
  return false;
}
fn hit_aabb_t(bmin: vec3<f32>, bmax: vec3<f32>, ro: vec3<f32>, inv_rd: vec3<f32>, max_t: f32) -> f32 {
  let t0 = (bmin - ro) * inv_rd; let t1 = (bmax - ro) * inv_rd;
  let mn = min(t0, t1); let mx = max(t0, t1);
  let enter = max(max(mn.x, mn.y), max(mn.z, 0.0001));
  let exit_t = min(min(mx.x, mx.y), min(mx.z, max_t));
  return select(1e30, enter, exit_t >= enter);
}
@compute @workgroup_size(8, 8)
fn main(@builtin(global_invocation_id) gid: vec3<u32>) {
  let w = u.dims.x; let h = u.dims.y;
  if (gid.x >= w || gid.y >= h) { return; }
  let frame = u.dims.w;
  let py_bl = h - 1u - gid.y;
  var rng = rt_init_rng(gid.x, py_bl, frame);
  let jit = rt_subpixel_jitter(gid.x, py_bl, frame);
  let uv = vec2<f32>((f32(gid.x) + jit.x) / f32(w), 1.0 - (f32(gid.y) + jit.y) / f32(h));
  let ndc = uv * 2.0 - 1.0;
  let hh = tan(u.cam_o.w * (3.14159265359 / 360.0));
  let hw = hh * u.cam_f.w;
  var ro = u.cam_o.xyz;
  var rd = normalize(u.cam_f.xyz + u.cam_r.xyz * (ndc.x * hw) + u.cam_u.xyz * (ndc.y * hh));
  var tp = vec3<f32>(1.0); var rad = vec3<f32>(0.0);
  var allow_sun = true;
  let sun_dir_n = normalize(u.sun_haze.xyz);
  let sun_col = eval_sun_col(sun_dir_n);
  let max_b = i32(u.misc.x);
  for (var b = 0; b < max_b; b++) {
    var best_t = 1e30; var is_tri = false; var idx = -1;
    var best_ti = -1; var best_u = 0.0; var best_v = 0.0;
    var best_is_inst = false; var best_cy = 1.0; var best_sy = 0.0; var best_mat_ov = -1;
    var hp = vec3<f32>(0.0); var hn = vec3<f32>(0.0,1.0,0.0); var huv = vec2<f32>(0.0); var front = true;
    for (var i = 0u; i < u.dims.z; i++) {
      let c = spheres[i].cr.xyz; let r = spheres[i].cr.w;
      let oc = ro - c; let bb = dot(oc, rd); let disc = bb * bb - (dot(oc, oc) - r * r);
      if (disc > 0.0) {
        let sd = sqrt(disc); var t = -bb - sd; if (t < 0.001) { t = -bb + sd; }
        if (t >= 0.001 && t < best_t) {
          best_t = t; is_tri = false; idx = i32(i); best_ti = -1; hp = ro + rd * t;
          let on = (hp - c) / r; front = dot(rd, on) < 0.0; hn = select(-on, on, front);
        }
      }
    }
    let tlas_r = i32(u.counts.z) - 1;
    let has_static = (u.counts.x > 0u && tlas_r != 0);
    let has_tlas = (tlas_r >= 0 && u32(tlas_r) < u.counts.x);
    if (has_static || has_tlas) {
      let inv_rd = vec3<f32>(
        select(select(-1e30, 1e30, rd.x >= 0.0), 1.0 / rd.x, abs(rd.x) > 1e-8),
        select(select(-1e30, 1e30, rd.y >= 0.0), 1.0 / rd.y, abs(rd.y) > 1e-8),
        select(select(-1e30, 1e30, rd.z >= 0.0), 1.0 / rd.z, abs(rd.z) > 1e-8)
      );
      var st : array<i32, 64>;
      if (has_static) {
        var sp = 0;
        if (hit_aabb_t(bvh[0].bmin_l.xyz, bvh[0].bmax_c.xyz, ro, inv_rd, best_t) < best_t) {
          st[sp] = 0; sp++;
        }
        while (sp > 0) {
          sp--; let nd = bvh[st[sp]];
          let cnt = i32(nd.bmax_c.w + 0.5); let off = i32(nd.bmin_l.w + 0.5);
          if (cnt > 0) {
            for (var k = 0; k < cnt; k++) {
              let ti = off + k;
              let tr = tris[ti];
              let pv = cross(rd, tr.e2.xyz); let det = dot(tr.e1.xyz, pv);
              if (abs(det) < 1e-7) { continue; }
              let inv_d = 1.0 / det; let tv = ro - tr.v0.xyz;
              let bu = dot(tv, pv) * inv_d; if (bu < 0.0 || bu > 1.0) { continue; }
              let qv = cross(tv, tr.e1.xyz); let bv = dot(rd, qv) * inv_d;
              if (bv < 0.0 || bu + bv > 1.0) { continue; }
              let t = dot(tr.e2.xyz, qv) * inv_d;
              if (t >= 0.001 && t < best_t) {
                best_t = t; best_ti = ti; best_u = bu; best_v = bv; best_is_inst = false; is_tri = true;
              }
            }
          } else {
            let tl = hit_aabb_t(bvh[off].bmin_l.xyz, bvh[off].bmax_c.xyz, ro, inv_rd, best_t);
            let tr_d = hit_aabb_t(bvh[off + 1].bmin_l.xyz, bvh[off + 1].bmax_c.xyz, ro, inv_rd, best_t);
            if (tl < best_t && tr_d < best_t) {
              if (sp + 2 <= 64) {
                if (tl < tr_d) { st[sp] = off + 1; sp++; st[sp] = off; sp++; }
                else { st[sp] = off; sp++; st[sp] = off + 1; sp++; }
              }
            } else if (tl < best_t) {
              if (sp + 1 <= 64) { st[sp] = off; sp++; }
            } else if (tr_d < best_t) {
              if (sp + 1 <= 64) { st[sp] = off + 1; sp++; }
            }
          }
        }
      }
      if (has_tlas) {
        var sp = 0;
        if (hit_aabb_t(bvh[tlas_r].bmin_l.xyz, bvh[tlas_r].bmax_c.xyz, ro, inv_rd, best_t) < best_t) {
          st[sp] = tlas_r; sp++;
        }
        var iters = 0;
        while (sp > 0 && iters < 1024) {
          iters++; sp--; let nd = bvh[st[sp]];
          let cnt = i32(nd.bmax_c.w + 0.5); let off = i32(nd.bmin_l.w + 0.5);
          if (cnt > 0) {
            for (var k = 0; k < cnt; k++) {
              let ins = insts[off + k];
              let sc = ins.ps.w; let inv_s = 1.0 / max(sc, 1e-5);
              let d = (ro - ins.ps.xyz) * inv_s;
              let cy = ins.rb.x; let sy = ins.rb.y;
              let lro = vec3<f32>(d.x * cy - d.z * sy, d.y, d.x * sy + d.z * cy);
              let lrd = vec3<f32>(rd.x * cy - rd.z * sy, rd.y, rd.x * sy + rd.z * cy);
              let linv = vec3<f32>(
                select(select(-1e30, 1e30, lrd.x >= 0.0), 1.0 / lrd.x, abs(lrd.x) > 1e-8),
                select(select(-1e30, 1e30, lrd.y >= 0.0), 1.0 / lrd.y, abs(lrd.y) > 1e-8),
                select(select(-1e30, 1e30, lrd.z >= 0.0), 1.0 / lrd.z, abs(lrd.z) > 1e-8)
              );
              let br = i32(ins.rb.z + 0.5);
              let mat_ov = select(-1, i32(ins.rb.w + 0.5), ins.rb.w >= -0.5);
              let bsp = sp;
              var max_lt = best_t * inv_s;
              if (hit_aabb_t(bvh[br].bmin_l.xyz, bvh[br].bmax_c.xyz, lro, linv, max_lt) < max_lt && sp < 64) {
                st[sp] = br; sp++;
              }
              var bi = 0;
              while (sp > bsp && bi < 1024) {
                bi++; sp--; let bn = bvh[st[sp]];
                let bc = i32(bn.bmax_c.w + 0.5); let bo = i32(bn.bmin_l.w + 0.5);
                if (bc > 0) {
                  for (var m = 0; m < bc; m++) {
                    let ti = bo + m;
                    let tr = tris[ti];
                    let pv = cross(lrd, tr.e2.xyz); let det = dot(tr.e1.xyz, pv);
                    if (abs(det) < 1e-7) { continue; }
                    let inv_d = 1.0 / det; let tv = lro - tr.v0.xyz;
                    let bu = dot(tv, pv) * inv_d; if (bu < 0.0 || bu > 1.0) { continue; }
                    let qv = cross(tv, tr.e1.xyz); let bv = dot(lrd, qv) * inv_d;
                    if (bv < 0.0 || bu + bv > 1.0) { continue; }
                    let t = dot(tr.e2.xyz, qv) * inv_d * sc;
                    if (t >= 0.001 && t < best_t) {
                      best_t = t; best_ti = ti; best_u = bu; best_v = bv;
                      best_is_inst = true; best_cy = cy; best_sy = sy; best_mat_ov = mat_ov; is_tri = true;
                    }
                  }
                } else {
                  max_lt = best_t * inv_s;
                  let tl = hit_aabb_t(bvh[bo].bmin_l.xyz, bvh[bo].bmax_c.xyz, lro, linv, max_lt);
                  let tr_d = hit_aabb_t(bvh[bo + 1].bmin_l.xyz, bvh[bo + 1].bmax_c.xyz, lro, linv, max_lt);
                  if (tl < max_lt && tr_d < max_lt) {
                    if (sp + 2 <= 64) {
                      if (tl < tr_d) { st[sp] = bo + 1; sp++; st[sp] = bo; sp++; }
                      else { st[sp] = bo; sp++; st[sp] = bo + 1; sp++; }
                    }
                  } else if (tl < max_lt) {
                    if (sp + 1 <= 64) { st[sp] = bo; sp++; }
                  } else if (tr_d < max_lt) {
                    if (sp + 1 <= 64) { st[sp] = bo + 1; sp++; }
                  }
                }
              }
            }
          } else {
            let tl = hit_aabb_t(bvh[off].bmin_l.xyz, bvh[off].bmax_c.xyz, ro, inv_rd, best_t);
            let tr_d = hit_aabb_t(bvh[off + 1].bmin_l.xyz, bvh[off + 1].bmax_c.xyz, ro, inv_rd, best_t);
            if (tl < best_t && tr_d < best_t) {
              if (sp + 2 <= 64) {
                if (tl < tr_d) { st[sp] = off + 1; sp++; st[sp] = off; sp++; }
                else { st[sp] = off; sp++; st[sp] = off + 1; sp++; }
              }
            } else if (tl < best_t) {
              if (sp + 1 <= 64) { st[sp] = off; sp++; }
            } else if (tr_d < best_t) {
              if (sp + 1 <= 64) { st[sp] = off + 1; sp++; }
            }
          }
        }
      }
    }
    if (best_ti >= 0) {
      let tr = tris[best_ti];
      let bw = 1.0 - best_u - best_v;
      var on = tr.n0.xyz * bw + tr.n1.xyz * best_u + tr.n2.xyz * best_v;
      if (best_is_inst) {
        on = vec3<f32>(on.x * best_cy + on.z * best_sy, on.y, -on.x * best_sy + on.z * best_cy);
      }
      on = normalize(on);
      idx = select(i32(tr.mp.x + 0.5), best_mat_ov, best_is_inst && best_mat_ov >= 0);
      hp = ro + rd * best_t;
      front = dot(rd, on) < 0.0;
      hn = select(-on, on, front);
      huv = vec2<f32>(tr.v0.w, tr.e1.w) * bw + vec2<f32>(tr.e2.w, tr.n0.w) * best_u + vec2<f32>(tr.n1.w, tr.n2.w) * best_v;
    }
    if (idx < 0) { rad += tp * sky(rd, u.misc.y, sun_dir_n, u.misc.z, allow_sun); break; }
    if (u.sun_haze.w > 0.0) {
      let trans = exp(-best_t * u.sun_haze.w);
      let warm = clamp((0.55 - sun_dir_n.y) / 0.35, 0.0, 1.0);
      let fog_base = mix(vec3<f32>(0.54, 0.66, 0.82), vec3<f32>(0.68, 0.64, 0.66), warm * 0.65);
      let hs = max(dot(rd, sun_dir_n), 0.0);
      let hs2 = hs * hs; let hs4 = hs2 * hs2;
      let sun_glow = (hs4 * hs4 * hs2) * (0.18 + 0.22 * warm);
      let fog_col = (fog_base + vec3<f32>(1.0, 0.78, 0.52) * sun_glow) * u.misc.y;
      rad += tp * (1.0 - trans) * fog_col;
      tp *= trans;
    }
    var alb = vec3<f32>(0.8); var mt = 0; var rgh = 0.05; var ior = 1.5; var em = 0.0;
    if (!is_tri) {
      let s = spheres[idx]; alb = s.at.xyz; mt = i32(s.at.w + 0.5); rgh = s.pr.x; ior = s.pr.y; em = s.pr.z;
    } else if (idx < i32(u.counts.y)) {
      let m = mats[idx]; alb = m.at.xyz; mt = i32(m.at.w + 0.5); rgh = m.pr.x; ior = m.pr.y; em = m.pr.z;
      let tflags = i32(m.pr.w + 0.5);
      if ((tflags & 1) != 0) {
        let wuv = vec2<f32>(fract(huv.x), 1.0 - fract(huv.y));
        let tc = textureSampleLevel(atlas, samp, m.tr.xy + wuv * m.tr.zw, 0.0).rgb;
        alb *= pow(max(tc, vec3<f32>(0.0)), vec3<f32>(2.2));
      }
      if ((tflags & 2) != 0) {
        let wuv = vec2<f32>(fract(huv.x), 1.0 - fract(huv.y));
        let ec = textureSampleLevel(atlas, samp, m.er.xy + wuv * m.er.zw, 0.0).rgb;
        rad += tp * pow(max(ec, vec3<f32>(0.0)), vec3<f32>(2.2)) * em;
      }
    }
    if (mt == 2) { rad += tp * alb * em; break; }
    else if (mt == 0) {
      if (u.misc.z > 0.0) {
        let ldir = normalize(sun_dir_n + rand_unit(&rng) * 0.012);
        let ndotl = dot(hn, ldir);
        if (ndotl > 0.0 && !is_occluded(hp + hn * 0.0025, ldir)) {
          rad += tp * alb * (ndotl * 0.318309886) * sun_col * u.misc.z;
        }
      }
      var sc = hn + rand_unit(&rng); if (dot(sc, sc) < 1e-6) { sc = hn; }
      ro = hp + hn * 0.0015; rd = normalize(sc); tp *= alb;
      allow_sun = false;
    } else if (mt == 1) {
      let rf = reflect(rd, hn) + rand_unit(&rng) * rgh; if (dot(rf, hn) <= 0.0) { break; }
      ro = hp + hn * 0.0015; rd = normalize(rf); tp *= alb;
    } else if (mt == 3) {
      let rt = select(ior, 1.0 / ior, front); let ct = min(dot(-rd, hn), 1.0);
      let st2 = sqrt(max(0.0, 1.0 - ct * ct));
      if (rt * st2 > 1.0 || schlick(ct, rt) > rand01(&rng)) { rd = normalize(reflect(rd, hn)); ro = hp + hn * 0.0015; }
      else { rd = normalize(refract(rd, hn, rt)); ro = hp - hn * 0.0015; }
      tp *= alb;
    } else if (mt == 4) {
      let ct = min(dot(-rd, hn), 1.0);
      let f = schlick(ct, 1.0 / max(ior, 1.01));
      let rprob = clamp(f, 0.04, 0.96);
      if (rand01(&rng) < rprob) {
        var rf = reflect(rd, hn) + rand_unit(&rng) * rgh;
        if (dot(rf, hn) <= 0.0) { rf = reflect(rd, hn); }
        ro = hp + hn * 0.0015; rd = normalize(rf);
        tp *= mix(vec3<f32>(1.0), alb, 0.18);
      } else {
        if (u.misc.z > 0.0) {
          let ldir = normalize(sun_dir_n + rand_unit(&rng) * 0.012);
          let ndotl = dot(hn, ldir);
          if (ndotl > 0.0 && !is_occluded(hp + hn * 0.0025, ldir)) {
            rad += tp * alb * (ndotl * 0.318309886) * sun_col * u.misc.z;
          }
        }
        var sc = hn + rand_unit(&rng); if (dot(sc, sc) < 1e-6) { sc = hn; }
        ro = hp + hn * 0.0015; rd = normalize(sc); tp *= alb;
        allow_sun = false;
      }
    } else { break; }
    if (b >= 3 && b + 1 < max_b) {
      let p = clamp(max(tp.x, max(tp.y, tp.z)), 0.05, 0.95);
      if (rand01(&rng) > p) { break; }
      tp *= (1.0 / p);
    }
  }
  rad = clamp(rad, vec3<f32>(0.0), vec3<f32>(20.0));
  let pi = gid.y * w + gid.x;
  var col = rad;
  if (frame > 0u) { col = mix(accum[pi].rgb, rad, 1.0 / f32(frame + 1u)); }
  accum[pi] = vec4<f32>(col, 1.0);
}
`;
  const WGSL_DISP = /* wgsl */`
struct DU { w: u32, h: u32, exp: f32, p: f32 };
@group(0) @binding(0) var<uniform> d : DU;
@group(0) @binding(1) var<storage, read> accum : array<vec4<f32>>;
@vertex fn vs(@builtin(vertex_index) vid: u32) -> @builtin(position) vec4<f32> {
  let pos = array<vec2<f32>, 3>(vec2<f32>(-1.0,-1.0), vec2<f32>(3.0,-1.0), vec2<f32>(-1.0,3.0));
  return vec4<f32>(pos[vid], 0.0, 1.0);
}
@fragment fn fs(@builtin(position) p: vec4<f32>) -> @location(0) vec4<f32> {
  let inv_s = 1.0 / max(d.p, 1.0);
  let sx = min(u32(p.x * inv_s), d.w - 1u);
  let sy = min(u32(p.y * inv_s), d.h - 1u);
  var c = max(accum[sy * d.w + sx].rgb, vec3<f32>(0.0)) * d.exp;
  c = clamp((c*(2.51*c+0.03))/(c*(2.43*c+0.59)+0.14), vec3<f32>(0.0), vec3<f32>(1.0));
  return vec4<f32>(pow(c, vec3<f32>(1.0/2.2)), 1.0);
}
`;

  async function initWebGPU() {
    if (!navigator.gpu) return null;
    const adapter = await navigator.gpu.requestAdapter(); if (!adapter) return null;
    const device = await adapter.requestDevice();
    const ctx = canvas.getContext("webgpu"); if (!ctx) return null;
    const format = navigator.gpu.getPreferredCanvasFormat();
    ctx.configure({ device, format, alphaMode: "opaque" });

    const w = canvas.width, h = canvas.height;
    const uBuf = device.createBuffer({ size: 128, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST });
    const dBuf = device.createBuffer({ size: 16, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST });
    const accumBuf = device.createBuffer({ size: w * h * 16, usage: GPUBufferUsage.STORAGE });
    const samp = device.createSampler({ magFilter: "linear", minFilter: "linear" });

    const compPipe = device.createComputePipeline({ layout: "auto", compute: { module: device.createShaderModule({ code: WGSL_COMPUTE }), entryPoint: "main" } });
    const dMod = device.createShaderModule({ code: WGSL_DISP });
    const renPipe = device.createRenderPipeline({ layout: "auto", vertex: { module: dMod, entryPoint: "vs" }, fragment: { module: dMod, entryPoint: "fs", targets: [{ format }] }, primitive: { topology: "triangle-list" } });
    const renBG = device.createBindGroup({ layout: renPipe.getBindGroupLayout(0), entries: [{ binding: 0, resource: { buffer: dBuf } }, { binding: 1, resource: { buffer: accumBuf } }] });

    let sphBuf = null, triBuf = null, bvhBuf = null, matBuf = null, instBuf = null, atlasTex = null, compBG = null;
    const rebuildGeo = () => {
      if (sphBuf) sphBuf.destroy(); if (triBuf) triBuf.destroy(); if (bvhBuf) bvhBuf.destroy(); if (matBuf) matBuf.destroy(); if (instBuf) instBuf.destroy(); if (atlasTex) atlasTex.destroy();
      const mk = (arr) => {
        const b = device.createBuffer({ size: Math.max(16, arr.byteLength), usage: GPUBufferUsage.STORAGE | GPUBufferUsage.COPY_DST });
        device.queue.writeBuffer(b, 0, arr);
        return b;
      };
      sphBuf = mk(state.spheres); triBuf = mk(state.tris); bvhBuf = mk(state.bvh); matBuf = mk(state.mats); instBuf = mk(state.instances);
      atlasTex = device.createTexture({ size: [state.atlas.w, state.atlas.h], format: "rgba8unorm", usage: GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.COPY_DST });
      device.queue.writeTexture({ texture: atlasTex }, state.atlas.data, { bytesPerRow: state.atlas.w * 4 }, [state.atlas.w, state.atlas.h]);
      compBG = device.createBindGroup({
        layout: compPipe.getBindGroupLayout(0),
        entries: [
          { binding: 0, resource: { buffer: uBuf } }, { binding: 1, resource: { buffer: sphBuf } },
          { binding: 2, resource: { buffer: triBuf } }, { binding: 3, resource: { buffer: bvhBuf } },
          { binding: 4, resource: { buffer: matBuf } }, { binding: 5, resource: atlasTex.createView() },
          { binding: 6, resource: samp }, { binding: 7, resource: { buffer: accumBuf } },
          { binding: 8, resource: { buffer: instBuf } }
        ]
      });
      state.geoDirty = false;
    };

    const uF = new Float32Array(32), uU = new Uint32Array(uF.buffer);
    const dA = new ArrayBuffer(16), dU = new Uint32Array(dA), dF = new Float32Array(dA);

    return {
      label: "WebGPU Compute", isFallback: false,
      render(navigating) {
        if (state.geoDirty || !compBG) rebuildGeo();
        const sc = navigating ? 2 : 1;
        const rw = Math.max(1, Math.ceil(w / sc));
        const rh = Math.max(1, Math.ceil(h / sc));
        const frameIdx = navigating ? 0 : state.frame;
        const bounces = navigating ? Math.min(state.bounces, 2) : state.bounces;
        const cam = computeCamera(rw / rh);
        uF.set(cam.origin_fov, 0); uF.set(cam.forward_aspect, 4); uF.set(cam.right, 8); uF.set(cam.up, 12);
        uU[16]=rw; uU[17]=rh; uU[18]=state.sphereCount; uU[19]=frameIdx;
        uU[20]=state.bvhCount; uU[21]=state.matCount; uU[22]=Math.max(0, state.tlasRoot + 1); uU[23]=0;
        uF[24]=bounces; uF[25]=state.sky; uF[26]=state.sunDirect; uF[27]=0;
        uF[28]=state.sunDir[0]; uF[29]=state.sunDir[1]; uF[30]=state.sunDir[2]; uF[31]=state.haze;
        device.queue.writeBuffer(uBuf, 0, uF);
        dU[0]=rw; dU[1]=rh; dF[2]=state.exposure; dF[3]=sc;
        device.queue.writeBuffer(dBuf, 0, dA);
        const enc = device.createCommandEncoder();
        const cp = enc.beginComputePass(); cp.setPipeline(compPipe); cp.setBindGroup(0, compBG); cp.dispatchWorkgroups(Math.ceil(rw/8), Math.ceil(rh/8)); cp.end();
        const rp = enc.beginRenderPass({ colorAttachments: [{ view: ctx.getCurrentTexture().createView(), loadOp: "clear", storeOp: "store", clearValue: {r:0,g:0,b:0,a:1} }] });
        rp.setPipeline(renPipe); rp.setBindGroup(0, renBG); rp.draw(3); rp.end();
        device.queue.submit([enc.finish()]);
        if (!navigating) state.frame++;
      }
    };
  }
