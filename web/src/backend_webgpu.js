  // WebGPU Compute Backend (Hot/Cold Tri split + Adaptive 60 FPS Sparse Pull-Push + Temporal Reprojection + 3-ring clipmap)
  const WGSL_COMPUTE = /* wgsl */`
struct Sphere { cr: vec4<f32>, at: vec4<f32>, pr: vec4<f32> };
struct TriGeom { v0: vec4<f32>, e1: vec4<f32>, e2: vec4<f32> };
struct TriShade { n0: vec4<f32>, n1: vec4<f32>, n2: vec4<f32>, mp: vec4<f32> };
struct Node { bmin_l: vec4<f32>, bmax_c: vec4<f32> };
struct Mat { at: vec4<f32>, pr: vec4<f32>, tr: vec4<f32>, er: vec4<f32> };
struct Inst { ps: vec4<f32>, rb: vec4<f32> };
struct U {
  cam_o: vec4<f32>, cam_f: vec4<f32>, cam_r: vec4<f32>, cam_u: vec4<f32>,
  dims: vec4<u32>, counts: vec4<u32>, misc: vec4<f32>, sun_haze: vec4<f32>,
  detail_rect0: vec4<f32>, detail_rect1: vec4<f32>, detail_rect2: vec4<f32>,
  grid: vec4<u32>, dyn: vec4<u32>
};
@group(0) @binding(0) var<uniform> u : U;
@group(0) @binding(1) var<storage, read> spheres : array<Sphere>;
@group(0) @binding(2) var<storage, read> tri_geom : array<TriGeom>;
@group(0) @binding(3) var<storage, read> bvh : array<Node>;
@group(0) @binding(4) var<storage, read> mats : array<Mat>;
@group(0) @binding(5) var atlas : texture_2d<f32>;
@group(0) @binding(6) var samp : sampler;
@group(0) @binding(7) var<storage, read_write> accum : array<atomic<u32>>;
@group(0) @binding(8) var<storage, read> insts : array<Inst>;
@group(0) @binding(9) var detail_tex0 : texture_2d<f32>;
@group(0) @binding(10) var detail_tex1 : texture_2d<f32>;
@group(0) @binding(11) var detail_tex2 : texture_2d<f32>;
@group(0) @binding(12) var<storage, read> tri_shade : array<TriShade>;
@group(0) @binding(13) var<storage, read_write> depth_buf : array<atomic<u32>>;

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
fn hit_aabb_t(bmin: vec3<f32>, bmax: vec3<f32>, ro: vec3<f32>, inv_rd: vec3<f32>, max_t: f32) -> f32 {
  let t0 = (bmin - ro) * inv_rd; let t1 = (bmax - ro) * inv_rd;
  let mn = min(t0, t1); let mx = max(t0, t1);
  let enter = max(max(mn.x, mn.y), max(mn.z, 0.0001));
  let exit_t = min(min(mx.x, mx.y), min(mx.z, max_t));
  return select(1e30, enter, exit_t >= enter);
}
fn is_occluded(ro: vec3<f32>, rd: vec3<f32>) -> bool {
  if (u.dims.z > 0u) {
    for (var i = 0u; i < u.dims.z; i++) {
      let c = spheres[i].cr.xyz; let r = spheres[i].cr.w;
      let oc = ro - c; let bb = dot(oc, rd); let disc = bb * bb - (dot(oc, oc) - r * r);
      if (disc > 0.0) {
        let sd = sqrt(disc); var t = -bb - sd; if (t < 0.001) { t = -bb + sd; }
        if (t >= 0.001) { return true; }
      }
    }
  }
  let tlas_root = i32(u.counts.z) - 1;
  let has_static = (u.counts.x > 0u && tlas_root != 0 && bvh[0].bmin_l.x <= bvh[0].bmax_c.x);
  let has_tlas = (tlas_root >= 0 && u32(tlas_root) < u.counts.x);
  let has_dyn = (u.dyn.x > 0u && u.dyn.x < u.counts.x);
  if (!has_static && !has_tlas && !has_dyn) { return false; }
  let inv_rd = vec3<f32>(
    select(select(-1e30, 1e30, rd.x >= 0.0), 1.0 / rd.x, abs(rd.x) > 1e-8),
    select(select(-1e30, 1e30, rd.y >= 0.0), 1.0 / rd.y, abs(rd.y) > 1e-8),
    select(select(-1e30, 1e30, rd.z >= 0.0), 1.0 / rd.z, abs(rd.z) > 1e-8)
  );
  var st : array<i32, 40>;
  if (has_static) {
    var sp = 0;
    if (hit_aabb_t(bvh[0].bmin_l.xyz, bvh[0].bmax_c.xyz, ro, inv_rd, 1e30) < 1e29) {
      st[sp] = 0; sp++;
    }
    var iters = 0;
    while (sp > 0 && iters < 1024) {
      iters++; sp--; let nd = bvh[st[sp]];
      let cnt = i32(nd.bmax_c.w + 0.5); let off = i32(nd.bmin_l.w + 0.5);
      if (cnt > 0) {
        for (var k = 0; k < cnt; k++) {
          let tr = tri_geom[off + k];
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
        let tl = hit_aabb_t(bvh[off].bmin_l.xyz, bvh[off].bmax_c.xyz, ro, inv_rd, 1e30);
        let tr_d = hit_aabb_t(bvh[off + 1].bmin_l.xyz, bvh[off + 1].bmax_c.xyz, ro, inv_rd, 1e30);
        if (tl < 1e29 && tr_d < 1e29) {
          if (sp + 2 <= 40) {
            if (tl < tr_d) { st[sp] = off + 1; sp++; st[sp] = off; sp++; }
            else { st[sp] = off; sp++; st[sp] = off + 1; sp++; }
          }
        } else if (tl < 1e29) {
          if (sp + 1 <= 40) { st[sp] = off; sp++; }
        } else if (tr_d < 1e29) {
          if (sp + 1 <= 40) { st[sp] = off + 1; sp++; }
        }
      }
    }
  }
  if (has_tlas) {
    var sp = 0;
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
          if (hit_aabb_t(bvh[br].bmin_l.xyz, bvh[br].bmax_c.xyz, lro, linv, 1e30) < 1e29 && sp < 40) { st[sp] = br; sp++; }
          var bi = 0;
          while (sp > bsp && bi < 512) {
            bi++; sp--; let bn = bvh[st[sp]];
            let bc = i32(bn.bmax_c.w + 0.5); let bo = i32(bn.bmin_l.w + 0.5);
            if (bc > 0) {
              for (var m = 0; m < bc; m++) {
                let tr = tri_geom[bo + m];
                let pv = cross(lrd, tr.e2.xyz); let det = dot(tr.e1.xyz, pv);
                if (abs(det) < 1e-7) { continue; }
                let inv_d = 1.0 / det; let tv = lro - tr.v0.xyz;
                let bu = dot(tv, pv) * inv_d; if (bu < 0.0 || bu > 1.0) { continue; }
                let qv = cross(tv, tr.e1.xyz); let bv = dot(lrd, qv) * inv_d;
                if (bv < 0.0 || bu + bv > 1.0) { continue; }
                if (dot(tr.e2.xyz, qv) * inv_d * sc >= 0.001) { return true; }
              }
            } else {
              let tl = hit_aabb_t(bvh[bo].bmin_l.xyz, bvh[bo].bmax_c.xyz, lro, linv, 1e30);
              let tr_d = hit_aabb_t(bvh[bo + 1].bmin_l.xyz, bvh[bo + 1].bmax_c.xyz, lro, linv, 1e30);
              if (tl < 1e29 && tr_d < 1e29) {
                if (sp + 2 <= 40) {
                  if (tl < tr_d) { st[sp] = bo + 1; sp++; st[sp] = bo; sp++; }
                  else { st[sp] = bo; sp++; st[sp] = bo + 1; sp++; }
                }
              } else if (tl < 1e29) {
                if (sp + 1 <= 40) { st[sp] = bo; sp++; }
              } else if (tr_d < 1e29) {
                if (sp + 1 <= 40) { st[sp] = bo + 1; sp++; }
              }
            }
          }
        }
      } else {
        let tl = hit_aabb_t(bvh[off].bmin_l.xyz, bvh[off].bmax_c.xyz, ro, inv_rd, 1e30);
        let tr_d = hit_aabb_t(bvh[off + 1].bmin_l.xyz, bvh[off + 1].bmax_c.xyz, ro, inv_rd, 1e30);
        if (tl < 1e29 && tr_d < 1e29) {
          if (sp + 2 <= 40) {
            if (tl < tr_d) { st[sp] = off + 1; sp++; st[sp] = off; sp++; }
            else { st[sp] = off; sp++; st[sp] = off + 1; sp++; }
          }
        } else if (tl < 1e29) {
          if (sp + 1 <= 40) { st[sp] = off; sp++; }
        } else if (tr_d < 1e29) {
          if (sp + 1 <= 40) { st[sp] = off + 1; sp++; }
        }
      }
    }
  }
  if (has_dyn) {
    let dr = i32(u.dyn.x);
    var sp = 0;
    if (hit_aabb_t(bvh[dr].bmin_l.xyz, bvh[dr].bmax_c.xyz, ro, inv_rd, 1e30) < 1e29) {
      st[sp] = dr; sp++;
    }
    var iters = 0;
    while (sp > 0 && iters < 512) {
      iters++; sp--; let nd = bvh[st[sp]];
      let cnt = i32(nd.bmax_c.w + 0.5); let off = i32(nd.bmin_l.w + 0.5);
      if (cnt > 0) {
        for (var k = 0; k < cnt; k++) {
          let tr = tri_geom[off + k];
          let pv = cross(rd, tr.e2.xyz); let det = dot(tr.e1.xyz, pv);
          if (abs(det) < 1e-7) { continue; }
          let inv_d = 1.0 / det; let tv = ro - tr.v0.xyz;
          let bu = dot(tv, pv) * inv_d; if (bu < 0.0 || bu > 1.0) { continue; }
          let qv = cross(tv, tr.e1.xyz); let bv = dot(rd, qv) * inv_d;
          if (bv < 0.0 || bu + bv > 1.0) { continue; }
          if (dot(tr.e2.xyz, qv) * inv_d >= 0.0001) { return true; }
        }
      } else {
        let tl = hit_aabb_t(bvh[off].bmin_l.xyz, bvh[off].bmax_c.xyz, ro, inv_rd, 1e30);
        let tr_d = hit_aabb_t(bvh[off + 1].bmin_l.xyz, bvh[off + 1].bmax_c.xyz, ro, inv_rd, 1e30);
        if (tl < 1e29 && tr_d < 1e29) {
          if (sp + 2 <= 40) {
            if (tl < tr_d) { st[sp] = off + 1; sp++; st[sp] = off; sp++; }
            else { st[sp] = off; sp++; st[sp] = off + 1; sp++; }
          }
        } else if (tl < 1e29) {
          if (sp + 1 <= 40) { st[sp] = off; sp++; }
        } else if (tr_d < 1e29) {
          if (sp + 1 <= 40) { st[sp] = off + 1; sp++; }
        }
      }
    }
  }
  return false;
}
@compute @workgroup_size(8, 8)
fn main(@builtin(global_invocation_id) gid: vec3<u32>) {
  let w = u.dims.x; let h = u.dims.y;
  let sparse = (u.grid.z == 1u);
  let frame = u.dims.w;
  var rng : u32;
  var uv : vec2<f32>;
  var out_px : u32;
  var out_py : u32;
  if (sparse) {
    let gw = u.grid.x; let gh = u.grid.y;
    if (gid.x >= gw || gid.y >= gh) { return; }
    let seed_f = rt_hash_u32(u.grid.w * 747796405u + 2891336453u);
    rng = rt_hash_u32((gid.x * 1973u) ^ (gid.y * 9277u) ^ seed_f);
    uv = (vec2<f32>(f32(gid.x), f32(gid.y)) + vec2<f32>(rand01(&rng), rand01(&rng))) / vec2<f32>(f32(gw), f32(gh));
    out_px = min(u32(clamp(uv.x, 0.0, 0.999999) * f32(w)), w - 1u);
    out_py = min(u32(clamp(1.0 - uv.y, 0.0, 0.999999) * f32(h)), h - 1u);
  } else {
    if (gid.x >= w || gid.y >= h) { return; }
    let py_bl = h - 1u - gid.y;
    rng = rt_init_rng(gid.x, py_bl, frame);
    let jit = rt_subpixel_jitter(gid.x, py_bl, frame);
    uv = vec2<f32>((f32(gid.x) + jit.x) / f32(w), 1.0 - (f32(gid.y) + jit.y) / f32(h));
    out_px = gid.x;
    out_py = gid.y;
  }
  let ndc = uv * 2.0 - 1.0;
  let hh = tan(u.cam_o.w * (3.14159265359 / 360.0));
  let hw = hh * u.cam_f.w;
  var ro = u.cam_o.xyz;
  var rd = normalize(u.cam_f.xyz + u.cam_r.xyz * (ndc.x * hw) + u.cam_u.xyz * (ndc.y * hh));
  var tp = vec3<f32>(1.0); var rad = vec3<f32>(0.0);
  var allow_sun = true;
  var first_hit_t = 1e20;
  var first_hit_is_decal = false;
  var first_hit_obj_id = 0u;
  let sun_dir_n = normalize(u.sun_haze.xyz);
  let sun_col = eval_sun_col(sun_dir_n);
  let max_b = i32(u.misc.x);
  for (var b = 0; b < max_b; b++) {
    var best_t = 1e30; var is_tri = false; var idx = -1;
    var best_ti = -1; var best_u = 0.0; var best_v = 0.0;
    var best_is_inst = false; var best_cy = 1.0; var best_sy = 0.0; var best_mat_ov = -1;
    var hit_obj_id = 0u;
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
    let has_static = (u.counts.x > 0u && tlas_r != 0 && bvh[0].bmin_l.x <= bvh[0].bmax_c.x);
    let has_tlas = (tlas_r >= 0 && u32(tlas_r) < u.counts.x);
    let has_dyn = (u.dyn.x > 0u && u.dyn.x < u.counts.x);
    if (has_static || has_tlas || has_dyn) {
      let inv_rd = vec3<f32>(
        select(select(-1e30, 1e30, rd.x >= 0.0), 1.0 / rd.x, abs(rd.x) > 1e-8),
        select(select(-1e30, 1e30, rd.y >= 0.0), 1.0 / rd.y, abs(rd.y) > 1e-8),
        select(select(-1e30, 1e30, rd.z >= 0.0), 1.0 / rd.z, abs(rd.z) > 1e-8)
      );
      var st : array<i32, 48>;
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
              let tr = tri_geom[ti];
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
              if (sp + 2 <= 48) {
                if (tl < tr_d) { st[sp] = off + 1; sp++; st[sp] = off; sp++; }
                else { st[sp] = off; sp++; st[sp] = off + 1; sp++; }
              }
            } else if (tl < best_t) {
              if (sp + 1 <= 48) { st[sp] = off; sp++; }
            } else if (tr_d < best_t) {
              if (sp + 1 <= 48) { st[sp] = off + 1; sp++; }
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
              if (hit_aabb_t(bvh[br].bmin_l.xyz, bvh[br].bmax_c.xyz, lro, linv, max_lt) < max_lt && sp < 48) {
                st[sp] = br; sp++;
              }
              var bi = 0;
              while (sp > bsp && bi < 1024) {
                bi++; sp--; let bn = bvh[st[sp]];
                let bc = i32(bn.bmax_c.w + 0.5); let bo = i32(bn.bmin_l.w + 0.5);
                if (bc > 0) {
                  for (var m = 0; m < bc; m++) {
                    let ti = bo + m;
                    let tr = tri_geom[ti];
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
                    if (sp + 2 <= 48) {
                      if (tl < tr_d) { st[sp] = bo + 1; sp++; st[sp] = bo; sp++; }
                      else { st[sp] = bo; sp++; st[sp] = bo + 1; sp++; }
                    }
                  } else if (tl < max_lt) {
                    if (sp + 1 <= 48) { st[sp] = bo; sp++; }
                  } else if (tr_d < max_lt) {
                    if (sp + 1 <= 48) { st[sp] = bo + 1; sp++; }
                  }
                }
              }
            }
          } else {
            let tl = hit_aabb_t(bvh[off].bmin_l.xyz, bvh[off].bmax_c.xyz, ro, inv_rd, best_t);
            let tr_d = hit_aabb_t(bvh[off + 1].bmin_l.xyz, bvh[off + 1].bmax_c.xyz, ro, inv_rd, best_t);
            if (tl < best_t && tr_d < best_t) {
              if (sp + 2 <= 48) {
                if (tl < tr_d) { st[sp] = off + 1; sp++; st[sp] = off; sp++; }
                else { st[sp] = off; sp++; st[sp] = off + 1; sp++; }
              }
            } else if (tl < best_t) {
              if (sp + 1 <= 48) { st[sp] = off; sp++; }
            } else if (tr_d < best_t) {
              if (sp + 1 <= 48) { st[sp] = off + 1; sp++; }
            }
          }
        }
      }
      if (u.dyn.x > 0u && u.dyn.x < u.counts.x) {
        let dr = i32(u.dyn.x);
        var sp = 0;
        if (hit_aabb_t(bvh[dr].bmin_l.xyz, bvh[dr].bmax_c.xyz, ro, inv_rd, best_t) < best_t) {
          st[sp] = dr; sp++;
        }
        var iters = 0;
        while (sp > 0 && iters < 512) {
          iters++; sp--; let nd = bvh[st[sp]];
          let cnt = i32(nd.bmax_c.w + 0.5); let off = i32(nd.bmin_l.w + 0.5);
          if (cnt > 0) {
            for (var k = 0; k < cnt; k++) {
              let ti = off + k;
              let tr = tri_geom[ti];
              let pv = cross(rd, tr.e2.xyz); let det = dot(tr.e1.xyz, pv);
              if (abs(det) < 1e-7) { continue; }
              let inv_d = 1.0 / det; let tv = ro - tr.v0.xyz;
              let bu = dot(tv, pv) * inv_d; if (bu < 0.0 || bu > 1.0) { continue; }
              let qv = cross(tv, tr.e1.xyz); let bv = dot(rd, qv) * inv_d;
              if (bv < 0.0 || bu + bv > 1.0) { continue; }
              let t = dot(tr.e2.xyz, qv) * inv_d;
              if (t >= 0.0001 && t < best_t) {
                best_t = t; best_ti = ti; best_u = bu; best_v = bv;
                best_is_inst = false; best_mat_ov = -1; is_tri = true;
              }
            }
          } else {
            let tl = hit_aabb_t(bvh[off].bmin_l.xyz, bvh[off].bmax_c.xyz, ro, inv_rd, best_t);
            let tr_d = hit_aabb_t(bvh[off + 1].bmin_l.xyz, bvh[off + 1].bmax_c.xyz, ro, inv_rd, best_t);
            if (tl < best_t && tr_d < best_t) {
              if (sp + 2 <= 48) {
                if (tl < tr_d) { st[sp] = off + 1; sp++; st[sp] = off; sp++; }
                else { st[sp] = off; sp++; st[sp] = off + 1; sp++; }
              }
            } else if (tl < best_t) {
              if (sp + 1 <= 48) { st[sp] = off; sp++; }
            } else if (tr_d < best_t) {
              if (sp + 1 <= 48) { st[sp] = off + 1; sp++; }
            }
          }
        }
      }
    }
    if (best_ti >= 0) {
      let tg = tri_geom[best_ti];
      let ts = tri_shade[best_ti];
      let bw = 1.0 - best_u - best_v;
      var on = ts.n0.xyz * bw + ts.n1.xyz * best_u + ts.n2.xyz * best_v;
      if (best_is_inst) {
        on = vec3<f32>(on.x * best_cy + on.z * best_sy, on.y, -on.x * best_sy + on.z * best_cy);
      }
      on = normalize(on);
      idx = select(i32(ts.mp.x + 0.5), best_mat_ov, best_is_inst && best_mat_ov >= 0);
      let raw_oid = select(0u, u32(ts.mp.y + 0.5), ts.mp.y > 0.5);
      hit_obj_id = select(0u, raw_oid, !best_is_inst || raw_oid >= 262144u);
      hp = ro + rd * best_t;
      front = dot(rd, on) < 0.0;
      hn = select(-on, on, front);
      huv = vec2<f32>(tg.v0.w, tg.e1.w) * bw + vec2<f32>(tg.e2.w, ts.n0.w) * best_u + vec2<f32>(ts.n1.w, ts.n2.w) * best_v;
    }
    if (b == 0) {
      first_hit_t = select(1e20, best_t, best_t < 1e29);
      let dm0 = i32(u.counts.w) - 1;
      first_hit_is_decal = is_tri && dm0 >= 0 && idx == dm0 && best_t < 1e15;
      first_hit_obj_id = select(0u, hit_obj_id, is_tri && best_t < 1e15);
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
        let detail_mat = i32(u.counts.w) - 1;
        var tc = vec3<f32>(0.0);
        if (idx == detail_mat) {
          var w_rem = 1.0;
          if (u.detail_rect0.z > 0.0) {
            let duv = (wuv - u.detail_rect0.xy) / u.detail_rect0.zw;
            if (duv.x >= 0.0 && duv.x <= 1.0 && duv.y >= 0.0 && duv.y <= 1.0) {
              let e = min(min(duv.x, 1.0 - duv.x), min(duv.y, 1.0 - duv.y));
              let a = smoothstep(0.0, 0.06, e);
              tc += textureSampleLevel(detail_tex0, samp, duv, 0.0).rgb * (w_rem * a);
              w_rem *= (1.0 - a);
            }
          }
          if (w_rem > 0.001 && u.detail_rect1.z > 0.0) {
            let duv = (wuv - u.detail_rect1.xy) / u.detail_rect1.zw;
            if (duv.x >= 0.0 && duv.x <= 1.0 && duv.y >= 0.0 && duv.y <= 1.0) {
              let e = min(min(duv.x, 1.0 - duv.x), min(duv.y, 1.0 - duv.y));
              let a = smoothstep(0.0, 0.06, e);
              tc += textureSampleLevel(detail_tex1, samp, duv, 0.0).rgb * (w_rem * a);
              w_rem *= (1.0 - a);
            }
          }
          if (w_rem > 0.001 && u.detail_rect2.z > 0.0) {
            let duv = (wuv - u.detail_rect2.xy) / u.detail_rect2.zw;
            if (duv.x >= 0.0 && duv.x <= 1.0 && duv.y >= 0.0 && duv.y <= 1.0) {
              let e = min(min(duv.x, 1.0 - duv.x), min(duv.y, 1.0 - duv.y));
              let a = smoothstep(0.0, 0.06, e);
              tc += textureSampleLevel(detail_tex2, samp, duv, 0.0).rgb * (w_rem * a);
              w_rem *= (1.0 - a);
            }
          }
          if (w_rem > 0.001) {
            tc += textureSampleLevel(atlas, samp, m.tr.xy + wuv * m.tr.zw, 0.0).rgb * w_rem;
          }
        } else {
          tc = textureSampleLevel(atlas, samp, m.tr.xy + wuv * m.tr.zw, 0.0).rgb;
        }
        alb *= pow(max(tc, vec3<f32>(0.0)), vec3<f32>(2.2));
      }
      if ((tflags & 2) != 0) {
        let wuv = vec2<f32>(fract(huv.x), 1.0 - fract(huv.y));
        let ec = textureSampleLevel(atlas, samp, m.er.xy + wuv * m.er.zw, 0.0).rgb;
        let em_add = tp * pow(max(ec, vec3<f32>(0.0)), vec3<f32>(2.2)) * em;
        rad += select(min(em_add, vec3<f32>(5.5)), em_add, b == 0);
      }
    }
    var do_diff = false;
    if (mt == 2) { rad += tp * alb * em; break; }
    else if (mt == 0) { do_diff = true; }
    else if (mt == 1) {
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
      } else { do_diff = true; }
    } else { break; }
    if (do_diff) {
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
    if (b >= 2 && b + 1 < max_b) {
      let p = clamp(max(tp.x, max(tp.y, tp.z)), 0.10, 0.95);
      if (rand01(&rng) > p) { break; }
      tp *= (1.0 / p);
    }
  }
  if (any(rad != rad) || any(abs(rad) > vec3<f32>(1e30))) { rad = vec3<f32>(0.0); }
  rad = clamp(rad, vec3<f32>(0.0), vec3<f32>(20.0));
  let qr = u32(rad.r * 4096.0 + 0.5);
  let qg = u32(rad.g * 4096.0 + 0.5);
  let qb = u32(rad.b * 4096.0 + 0.5);
  let pi = out_py * w + out_px;
  let base = pi * 4u;
  let d_packed = (bitcast<u32>(first_hit_t) & 0xFFFFFFFEu) | select(0u, 1u, first_hit_is_decal);
  if (sparse) {
    let old_d = atomicMin(&depth_buf[pi * 2u], d_packed);
    if (d_packed <= old_d) {
      atomicStore(&depth_buf[pi * 2u + 1u], first_hit_obj_id);
    }
    atomicAdd(&accum[base + 0u], qr);
    atomicAdd(&accum[base + 1u], qg);
    atomicAdd(&accum[base + 2u], qb);
    atomicAdd(&accum[base + 3u], 1u);
  } else if (frame == 0u) {
    atomicStore(&accum[base + 0u], qr);
    atomicStore(&accum[base + 1u], qg);
    atomicStore(&accum[base + 2u], qb);
    atomicStore(&accum[base + 3u], 1u);
    atomicStore(&depth_buf[pi * 2u], d_packed);
    atomicStore(&depth_buf[pi * 2u + 1u], first_hit_obj_id);
  } else {
    atomicAdd(&accum[base + 0u], qr);
    atomicAdd(&accum[base + 1u], qg);
    atomicAdd(&accum[base + 2u], qb);
    atomicAdd(&accum[base + 3u], 1u);
  }
}
`;

  const WGSL_SPARSE_CLEAR = /* wgsl */`
struct CU { w: u32, h: u32, p0: u32, p1: u32 };
@group(0) @binding(0) var<uniform> c : CU;
@group(0) @binding(1) var<storage, read_write> accum_px : array<u32>;
@group(0) @binding(2) var<storage, read_write> depth_buf : array<u32>;
@compute @workgroup_size(8, 8)
fn main(@builtin(global_invocation_id) gid: vec3<u32>) {
  if (gid.x >= c.w || gid.y >= c.h) { return; }
  let pi = gid.y * c.w + gid.x;
  let base = pi * 4u;
  accum_px[base + 0u] = 0u;
  accum_px[base + 1u] = 0u;
  accum_px[base + 2u] = 0u;
  accum_px[base + 3u] = 0u;
  depth_buf[pi * 2u + 0u] = 0x7F800000u;
  depth_buf[pi * 2u + 1u] = 0u;
}
`;

  const WGSL_SPARSE_REPROJECT = /* wgsl */`
struct RU {
  prev_o: vec4<f32>, prev_f: vec4<f32>, prev_r: vec4<f32>, prev_u: vec4<f32>,
  cur_o: vec4<f32>, cur_f: vec4<f32>, cur_r: vec4<f32>, cur_u: vec4<f32>,
  dims: vec4<u32>
};
@group(0) @binding(0) var<uniform> r : RU;
@group(0) @binding(1) var<storage, read> prev_accum : array<vec4<u32>>;
@group(0) @binding(2) var<storage, read> prev_depth : array<vec2<u32>>;
@group(0) @binding(3) var<storage, read_write> cur_accum : array<atomic<u32>>;
@group(0) @binding(4) var<storage, read_write> cur_depth : array<atomic<u32>>;
fn rt_hash_u32(v: u32) -> u32 {
  var x = v;
  x = x ^ (x >> 16u); x = x * 0x7feb352du;
  x = x ^ (x >> 15u); x = x * 0x846ca68bu;
  x = x ^ (x >> 16u);
  return x;
}
@compute @workgroup_size(8, 8)
fn main(@builtin(global_invocation_id) gid: vec3<u32>) {
  let w = r.dims.x; let h = r.dims.y;
  if (gid.x >= w || gid.y >= h) { return; }
  let pi = gid.y * w + gid.x;
  let pv = prev_accum[pi];
  let cnt = pv.w;
  if (cnt == 0u) { return; }
  let pd = prev_depth[pi];
  let d_bits = pd.x;
  let prev_oid = pd.y;
  if (d_bits == 0x7F800000u) { return; }
  // Retain ~75% of previous color history to age out stale shading, while keeping 100% of reprojected depth.
  let hh = rt_hash_u32((gid.x * 1973u) ^ (gid.y * 9277u) ^ (r.dims.z * 26699u));
  let keep_color = (hh & 3u) != 0u;
  let is_decal = (d_bits & 1u) != 0u;
  let d = bitcast<f32>(d_bits & 0xFFFFFFFEu);
  let prev_uv = vec2<f32>((f32(gid.x) + 0.5) / f32(w), 1.0 - (f32(gid.y) + 0.5) / f32(h));
  let pndc = prev_uv * 2.0 - 1.0;
  let p_hh = tan(r.prev_o.w * (3.14159265359 / 360.0));
  let p_hw = p_hh * r.prev_f.w;
  let prev_rd = normalize(r.prev_f.xyz + r.prev_r.xyz * (pndc.x * p_hw) + r.prev_u.xyz * (pndc.y * p_hh));
  let is_sky = (d >= 1e15);
  var dir_cur : vec3<f32>;
  var new_d : f32;
  if (is_sky) {
    dir_cur = prev_rd;
    new_d = 1e20;
  } else {
    let wp = r.prev_o.xyz + prev_rd * d;
    let rel = wp - r.cur_o.xyz;
    new_d = length(rel);
    if (new_d < 1e-4) { return; }
    dir_cur = rel / new_d;
  }
  let z = dot(dir_cur, r.cur_f.xyz);
  if (z <= 1e-4) { return; }
  let c_hh = tan(r.cur_o.w * (3.14159265359 / 360.0));
  let c_hw = c_hh * r.cur_f.w;
  let ndc_x = dot(dir_cur, r.cur_r.xyz) / (z * c_hw);
  let ndc_y = dot(dir_cur, r.cur_u.xyz) / (z * c_hh);
  let cur_uv = vec2<f32>(ndc_x, ndc_y) * 0.5 + 0.5;
  if (cur_uv.x < 0.0 || cur_uv.x >= 1.0 || cur_uv.y < 0.0 || cur_uv.y >= 1.0) { return; }
  let nx = u32(cur_uv.x * f32(w));
  let ny = u32((1.0 - cur_uv.y) * f32(h));
  if (nx >= w || ny >= h) { return; }
  let new_d_bits = (bitcast<u32>(select(new_d, 1e20, is_sky)) & 0xFFFFFFFEu) | select(0u, 1u, is_decal && !is_sky);
  let npi = ny * w + nx;
  let old_d_bits = atomicMin(&cur_depth[npi * 2u], new_d_bits);
  if (new_d_bits > old_d_bits) { return; }
  atomicStore(&cur_depth[npi * 2u + 1u], prev_oid);
  if (!keep_color) { return; }
  let inv_c = 1.0 / f32(cnt);
  let dst = npi * 4u;
  atomicStore(&cur_accum[dst + 0u], u32(f32(pv.x) * inv_c + 0.5));
  atomicStore(&cur_accum[dst + 1u], u32(f32(pv.y) * inv_c + 0.5));
  atomicStore(&cur_accum[dst + 2u], u32(f32(pv.z) * inv_c + 0.5));
  atomicStore(&cur_accum[dst + 3u], 1u);
}
`;

  const WGSL_PULL_SSBO = /* wgsl */`
struct PU { src_w: u32, src_h: u32, dst_w: u32, dst_h: u32 };
@group(0) @binding(0) var<uniform> p : PU;
@group(0) @binding(1) var<storage, read> accum_px : array<vec4<u32>>;
@group(0) @binding(2) var dst_tex : texture_storage_2d<rgba16float, write>;
@compute @workgroup_size(8, 8)
fn main(@builtin(global_invocation_id) gid: vec3<u32>) {
  if (gid.x >= p.dst_w || gid.y >= p.dst_h) { return; }
  let bx = gid.x * 2u; let by = gid.y * 2u;
  var sum_rgb = vec3<f32>(0.0);
  var cnt = 0;
  for (var dy = 0u; dy < 2u; dy++) {
    let sy = by + dy;
    if (sy >= p.src_h) { continue; }
    let row = sy * p.src_w;
    for (var dx = 0u; dx < 2u; dx++) {
      let sx = bx + dx;
      if (sx >= p.src_w) { continue; }
      let v = accum_px[row + sx];
      if (v.w > 0u) {
        let inv = 1.0 / (4096.0 * f32(v.w));
        sum_rgb += vec3<f32>(f32(v.x), f32(v.y), f32(v.z)) * inv;
        cnt += 1;
      }
    }
  }
  if (cnt > 0) {
    let out_a = f32(cnt) * 0.25;
    let mean_rgb = sum_rgb / f32(cnt);
    textureStore(dst_tex, vec2<i32>(i32(gid.x), i32(gid.y)), vec4<f32>(mean_rgb * out_a, out_a));
  } else {
    textureStore(dst_tex, vec2<i32>(i32(gid.x), i32(gid.y)), vec4<f32>(0.0));
  }
}
`;

  const WGSL_PULL = /* wgsl */`
struct PU { src_w: u32, src_h: u32, dst_w: u32, dst_h: u32 };
@group(0) @binding(0) var<uniform> p : PU;
@group(0) @binding(1) var src_tex : texture_2d<f32>;
@group(0) @binding(2) var samp : sampler;
@group(0) @binding(3) var dst_tex : texture_storage_2d<rgba16float, write>;
@compute @workgroup_size(8, 8)
fn main(@builtin(global_invocation_id) gid: vec3<u32>) {
  if (gid.x >= p.dst_w || gid.y >= p.dst_h) { return; }
  let inv_s = vec2<f32>(1.0 / f32(p.src_w), 1.0 / f32(p.src_h));
  let b = vec2<f32>(f32(gid.x * 2u), f32(gid.y * 2u));
  let acc = textureSampleLevel(src_tex, samp, (b + vec2<f32>(0.25, 0.25)) * inv_s, 0.0)
          + textureSampleLevel(src_tex, samp, (b + vec2<f32>(1.75, 0.25)) * inv_s, 0.0)
          + textureSampleLevel(src_tex, samp, (b + vec2<f32>(0.25, 1.75)) * inv_s, 0.0)
          + textureSampleLevel(src_tex, samp, (b + vec2<f32>(1.75, 1.75)) * inv_s, 0.0);
  if (acc.a > 1e-6) {
    let out_a = min(acc.a, 1.0);
    let mean_rgb = acc.rgb / acc.a;
    textureStore(dst_tex, vec2<i32>(i32(gid.x), i32(gid.y)), vec4<f32>(mean_rgb * out_a, out_a));
  } else {
    textureStore(dst_tex, vec2<i32>(i32(gid.x), i32(gid.y)), vec4<f32>(0.0));
  }
}
`;

  const WGSL_PYR_BOTTOM = /* wgsl */`
struct BU { w: u32, h: u32, p0: u32, p1: u32 };
@group(0) @binding(0) var<uniform> b : BU;
@group(0) @binding(1) var src_tex : texture_2d<f32>;
@group(0) @binding(2) var dst_tex : texture_storage_2d<rgba16float, write>;
// Pack RGBA into vec2<u32> (f16x4 = 8 B/entry) => 10,920 B total (< 16,384 B WebGPU baseline limit).
var<workgroup> s0 : array<vec2<u32>, 1024>;
var<workgroup> s1 : array<vec2<u32>, 256>;
var<workgroup> s2 : array<vec2<u32>, 64>;
var<workgroup> s3 : array<vec2<u32>, 16>;
var<workgroup> s4 : array<vec2<u32>, 4>;
var<workgroup> s5 : vec2<u32>;
fn pk(v: vec4<f32>) -> vec2<u32> {
  return vec2<u32>(pack2x16float(v.xy), pack2x16float(v.zw));
}
fn upk(p: vec2<u32>) -> vec4<f32> {
  return vec4<f32>(unpack2x16float(p.x), unpack2x16float(p.y));
}
fn pull4(a: vec2<u32>, bv: vec2<u32>, c: vec2<u32>, d: vec2<u32>) -> vec2<u32> {
  let acc = upk(a) + upk(bv) + upk(c) + upk(d);
  if (acc.a > 1e-6) {
    let out_a = min(acc.a, 1.0);
    return pk(vec4<f32>((acc.rgb / acc.a) * out_a, out_a));
  }
  return vec2<u32>(0u, 0u);
}
fn push1(fine_p: vec2<u32>, coarse_p: vec2<u32>) -> vec2<u32> {
  let fine = upk(fine_p);
  let coarse = upk(coarse_p);
  let c_rgb = select(vec3<f32>(0.0), coarse.rgb / coarse.a, coarse.a > 1e-5);
  let m_rgb = c_rgb * (1.0 - fine.a) + fine.rgb;
  let out_a = max(fine.a, coarse.a);
  return pk(vec4<f32>(m_rgb * out_a, out_a));
}
@compute @workgroup_size(16, 16)
fn main(@builtin(local_invocation_id) lid: vec3<u32>) {
  let lx = lid.x; let ly = lid.y;
  let x0 = lx * 2u; let y0 = ly * 2u;
  let zero = vec2<u32>(0u, 0u);
  s0[(y0 + 0u) * 32u + x0 + 0u] = select(zero, pk(textureLoad(src_tex, vec2<i32>(i32(x0 + 0u), i32(y0 + 0u)), 0)), (x0 + 0u < b.w) && (y0 + 0u < b.h));
  s0[(y0 + 0u) * 32u + x0 + 1u] = select(zero, pk(textureLoad(src_tex, vec2<i32>(i32(x0 + 1u), i32(y0 + 0u)), 0)), (x0 + 1u < b.w) && (y0 + 0u < b.h));
  s0[(y0 + 1u) * 32u + x0 + 0u] = select(zero, pk(textureLoad(src_tex, vec2<i32>(i32(x0 + 0u), i32(y0 + 1u)), 0)), (x0 + 0u < b.w) && (y0 + 1u < b.h));
  s0[(y0 + 1u) * 32u + x0 + 1u] = select(zero, pk(textureLoad(src_tex, vec2<i32>(i32(x0 + 1u), i32(y0 + 1u)), 0)), (x0 + 1u < b.w) && (y0 + 1u < b.h));
  workgroupBarrier();
  s1[ly * 16u + lx] = pull4(s0[(y0 + 0u) * 32u + x0 + 0u], s0[(y0 + 0u) * 32u + x0 + 1u], s0[(y0 + 1u) * 32u + x0 + 0u], s0[(y0 + 1u) * 32u + x0 + 1u]);
  workgroupBarrier();
  if (lx < 8u && ly < 8u) {
    s2[ly * 8u + lx] = pull4(s1[(y0 + 0u) * 16u + x0 + 0u], s1[(y0 + 0u) * 16u + x0 + 1u], s1[(y0 + 1u) * 16u + x0 + 0u], s1[(y0 + 1u) * 16u + x0 + 1u]);
  }
  workgroupBarrier();
  if (lx < 4u && ly < 4u) {
    s3[ly * 4u + lx] = pull4(s2[(y0 + 0u) * 8u + x0 + 0u], s2[(y0 + 0u) * 8u + x0 + 1u], s2[(y0 + 1u) * 8u + x0 + 0u], s2[(y0 + 1u) * 8u + x0 + 1u]);
  }
  workgroupBarrier();
  if (lx < 2u && ly < 2u) {
    s4[ly * 2u + lx] = pull4(s3[(y0 + 0u) * 4u + x0 + 0u], s3[(y0 + 0u) * 4u + x0 + 1u], s3[(y0 + 1u) * 4u + x0 + 0u], s3[(y0 + 1u) * 4u + x0 + 1u]);
  }
  workgroupBarrier();
  if (lx == 0u && ly == 0u) {
    s5 = pull4(s4[0u], s4[1u], s4[2u], s4[3u]);
  }
  workgroupBarrier();
  if (lx < 2u && ly < 2u) { s4[ly * 2u + lx] = push1(s4[ly * 2u + lx], s5); }
  workgroupBarrier();
  if (lx < 4u && ly < 4u) { s3[ly * 4u + lx] = push1(s3[ly * 4u + lx], s4[(ly >> 1u) * 2u + (lx >> 1u)]); }
  workgroupBarrier();
  if (lx < 8u && ly < 8u) { s2[ly * 8u + lx] = push1(s2[ly * 8u + lx], s3[(ly >> 1u) * 4u + (lx >> 1u)]); }
  workgroupBarrier();
  s1[ly * 16u + lx] = push1(s1[ly * 16u + lx], s2[(ly >> 1u) * 8u + (lx >> 1u)]);
  workgroupBarrier();
  let c = s1[ly * 16u + lx];
  if ((x0 + 0u < b.w) && (y0 + 0u < b.h)) { textureStore(dst_tex, vec2<i32>(i32(x0 + 0u), i32(y0 + 0u)), upk(push1(s0[(y0 + 0u) * 32u + x0 + 0u], c))); }
  if ((x0 + 1u < b.w) && (y0 + 0u < b.h)) { textureStore(dst_tex, vec2<i32>(i32(x0 + 1u), i32(y0 + 0u)), upk(push1(s0[(y0 + 0u) * 32u + x0 + 1u], c))); }
  if ((x0 + 0u < b.w) && (y0 + 1u < b.h)) { textureStore(dst_tex, vec2<i32>(i32(x0 + 0u), i32(y0 + 1u)), upk(push1(s0[(y0 + 1u) * 32u + x0 + 0u], c))); }
  if ((x0 + 1u < b.w) && (y0 + 1u < b.h)) { textureStore(dst_tex, vec2<i32>(i32(x0 + 1u), i32(y0 + 1u)), upk(push1(s0[(y0 + 1u) * 32u + x0 + 1u], c))); }
}
`;

  const WGSL_PUSH = /* wgsl */`
struct PSHU { dst_w: u32, dst_h: u32, p0: u32, p1: u32 };
@group(0) @binding(0) var<uniform> p : PSHU;
@group(0) @binding(1) var fine_tex : texture_2d<f32>;
@group(0) @binding(2) var coarse_tex : texture_2d<f32>;
@group(0) @binding(3) var samp : sampler;
@group(0) @binding(4) var dst_tex : texture_storage_2d<rgba16float, write>;
@compute @workgroup_size(8, 8)
fn main(@builtin(global_invocation_id) gid: vec3<u32>) {
  if (gid.x >= p.dst_w || gid.y >= p.dst_h) { return; }
  let uv = (vec2<f32>(f32(gid.x), f32(gid.y)) + 0.5) / vec2<f32>(f32(p.dst_w), f32(p.dst_h));
  let c_raw = textureSampleLevel(coarse_tex, samp, uv, 0.0);
  let coarse_rgb = select(vec3<f32>(0.0), c_raw.rgb / c_raw.a, c_raw.a > 1e-5);
  let cur = textureLoad(fine_tex, vec2<i32>(i32(gid.x), i32(gid.y)), 0);
  let mean_rgb = coarse_rgb * (1.0 - cur.a) + cur.rgb;
  let out_a = max(cur.a, c_raw.a);
  textureStore(dst_tex, vec2<i32>(i32(gid.x), i32(gid.y)), vec4<f32>(mean_rgb * out_a, out_a));
}
`;

  const WGSL_DISP = /* wgsl */`
struct DU {
  w: u32, h: u32, exp: f32, use_coarse: u32,
  cam_o: vec4<f32>, cam_f: vec4<f32>, cam_r: vec4<f32>, cam_u: vec4<f32>,
  decal_r0: vec4<f32>, decal_r1: vec4<f32>, decal_r2: vec4<f32>,
  decal_flags: vec4<u32>,
  hover_bld_box: vec4<f32>, hover_bld_rot: vec4<f32>, hover_bld_y: vec4<f32>
};
@group(0) @binding(0) var<uniform> d : DU;
@group(0) @binding(1) var<storage, read> accum_px : array<vec4<u32>>;
@group(0) @binding(2) var coarse_tex : texture_2d<f32>;
@group(0) @binding(3) var samp : sampler;
@group(0) @binding(4) var<storage, read> depth_buf : array<vec2<u32>>;
@group(0) @binding(5) var decal_tex0 : texture_2d<f32>;
@group(0) @binding(6) var decal_tex1 : texture_2d<f32>;
@group(0) @binding(7) var decal_tex2 : texture_2d<f32>;
@vertex fn vs(@builtin(vertex_index) vid: u32) -> @builtin(position) vec4<f32> {
  let pos = array<vec2<f32>, 3>(vec2<f32>(-1.0,-1.0), vec2<f32>(3.0,-1.0), vec2<f32>(-1.0,3.0));
  return vec4<f32>(pos[vid], 0.0, 1.0);
}
fn cam_ray_dir(cx: u32, cy: u32) -> vec3<f32> {
  let uv_cam = vec2<f32>((f32(cx) + 0.5) / f32(d.w), 1.0 - (f32(cy) + 0.5) / f32(d.h));
  let ndc = uv_cam * 2.0 - 1.0;
  let hh = tan(d.cam_o.w * (3.14159265359 / 360.0));
  let hw = hh * d.cam_f.w;
  return normalize(d.cam_f.xyz + d.cam_r.xyz * (ndc.x * hw) + d.cam_u.xyz * (ndc.y * hh));
}
fn ray_hover_obb(ro: vec3<f32>, rd: vec3<f32>, extra_y_hi: f32, pad_min: f32) -> vec3<f32> {
  let rel = ro.xz - d.hover_bld_box.xy;
  let ca = d.hover_bld_rot.x;
  let sa = d.hover_bld_rot.y;
  let pad = max(d.hover_bld_rot.z, pad_min);
  let lo = vec3<f32>(rel.x * ca + rel.y * sa, ro.y, -rel.x * sa + rel.y * ca);
  let ld = vec3<f32>(rd.x * ca + rd.z * sa, rd.y, -rd.x * sa + rd.z * ca);
  let has_y = d.hover_bld_y.y > d.hover_bld_y.x;
  let y_lo = select(-0.2, d.hover_bld_y.x - 0.02, has_y);
  let y_hi = select(6.0, d.hover_bld_y.y + extra_y_hi, has_y);
  let bmin = vec3<f32>(-(d.hover_bld_box.z + pad), y_lo, -(d.hover_bld_box.w + pad));
  let bmax = vec3<f32>( (d.hover_bld_box.z + pad), y_hi,  (d.hover_bld_box.w + pad));
  var tmin = 0.0;
  var tmax = 1e20;
  if (abs(ld.x) < 1e-6) { if (lo.x < bmin.x || lo.x > bmax.x) { return vec3<f32>(0.0, 0.0, 0.0); } }
  else { let inv = 1.0 / ld.x; var t0 = (bmin.x - lo.x) * inv; var t1 = (bmax.x - lo.x) * inv; if (t0 > t1) { let tmp = t0; t0 = t1; t1 = tmp; } tmin = max(tmin, t0); tmax = min(tmax, t1); if (tmin > tmax) { return vec3<f32>(0.0, 0.0, 0.0); } }
  if (abs(ld.y) < 1e-6) { if (lo.y < bmin.y || lo.y > bmax.y) { return vec3<f32>(0.0, 0.0, 0.0); } }
  else { let inv = 1.0 / ld.y; var t0 = (bmin.y - lo.y) * inv; var t1 = (bmax.y - lo.y) * inv; if (t0 > t1) { let tmp = t0; t0 = t1; t1 = tmp; } tmin = max(tmin, t0); tmax = min(tmax, t1); if (tmin > tmax) { return vec3<f32>(0.0, 0.0, 0.0); } }
  if (abs(ld.z) < 1e-6) { if (lo.z < bmin.z || lo.z > bmax.z) { return vec3<f32>(0.0, 0.0, 0.0); } }
  else { let inv = 1.0 / ld.z; var t0 = (bmin.z - lo.z) * inv; var t1 = (bmax.z - lo.z) * inv; if (t0 > t1) { let tmp = t0; t0 = t1; t1 = tmp; } tmin = max(tmin, t0); tmax = min(tmax, t1); if (tmin > tmax) { return vec3<f32>(0.0, 0.0, 0.0); } }
  if (tmax <= 0.0) { return vec3<f32>(0.0, 0.0, 0.0); }
  return vec3<f32>(1.0, tmin, tmax);
}
// Why: Single predicate classifying traced pixels for both Mode A (exact procedural building ID)
//      and Mode B (non-blueprint hero landmark fallback), so sky/ground/other buildings always vote negative.
// Depends on: depth_buf [depth_bits, obj_id], d.hover_bld_* uniforms.
// Used by: in_hover_bld() (parity with src/tracer/shader_sources.h).
fn is_traced_in_hover(cx: u32, cy: u32, db: u32, oid: u32, target_oid: u32) -> bool {
  if (target_oid > 0u) {
    return oid == target_oid;
  }
  if ((db & 1u) != 0u || oid != 0u) { return false; }
  let hit_t = bitcast<f32>(db & 0xFFFFFFFEu);
  if (hit_t >= 1e15) { return false; } // sky NEVER belongs to a hovered landmark
  let wp = d.cam_o.xyz + cam_ray_dir(cx, cy) * hit_t;
  let d_xz = wp.xz - d.hover_bld_box.xy;
  let lx = d_xz.x * d.hover_bld_rot.x + d_xz.y * d.hover_bld_rot.y;
  let lz = -d_xz.x * d.hover_bld_rot.y + d_xz.y * d.hover_bld_rot.x;
  let pad = d.hover_bld_rot.z;
  if (abs(lx) > d.hover_bld_box.z + pad || abs(lz) > d.hover_bld_box.w + pad) { return false; }
  if (d.hover_bld_y.y > d.hover_bld_y.x && (wp.y < d.hover_bld_y.x - 0.02 || wp.y > d.hover_bld_y.y + 0.04)) { return false; }
  return true;
}
fn in_hover_bld(qx: i32, qy: i32) -> bool {
  let iw = i32(d.w) - 1;
  let ih = i32(d.h) - 1;
  let cx = u32(clamp(qx, 0, iw));
  let cy = u32(clamp(qy, 0, ih));
  let dp = depth_buf[cy * d.w + cx];
  let db = dp.x;
  let oid = dp.y;
  let target_oid = d.decal_flags.z;
  if (db != 0x7F800000u) {
    return is_traced_in_hover(cx, cy, db, oid, target_oid);
  }
  // Why: Unified neighbor vote for untraced sparse pixels in BOTH Mode A and Mode B prevents
  //      the 600 m landmark OBB from lighting up empty sky (sky neighbors vote negative).
  if (d.hover_bld_box.z > 0.0) {
    let ro = d.cam_o.xyz;
    let rd = cam_ray_dir(cx, cy);
    let extra_y = select(0.04, 0.25, target_oid > 0u);
    let pad_min = select(0.0, 0.015, target_oid > 0u);
    let rh = ray_hover_obb(ro, rd, extra_y, pad_min);
    if (rh.x < 0.5) { return false; }
  }
  let icx = i32(cx); let icy = i32(cy);
  var score = 0.0;
  for (var dy = -2; dy <= 2; dy++) {
    let sy = u32(clamp(icy + dy, 0, ih));
    let row = sy * d.w;
    for (var dx = -2; dx <= 2; dx++) {
      if ((dx == 0 && dy == 0) || (abs(dx) + abs(dy) > 3)) { continue; }
      let sx = u32(clamp(icx + dx, 0, iw));
      let nb = depth_buf[row + sx];
      if (nb.x == 0x7F800000u) { continue; }
      let wt = 1.0 / f32(dx * dx + dy * dy);
      score += select(-wt, wt, is_traced_in_hover(sx, sy, nb.x, nb.y, target_oid));
    }
  }
  return score > 0.0;
}
@fragment fn fs(@builtin(position) p: vec4<f32>) -> @location(0) vec4<f32> {
  let px = min(u32(max(p.x, 0.0)), d.w - 1u);
  let py = min(u32(max(p.y, 0.0)), d.h - 1u);
  let cur = accum_px[py * d.w + px];
  var out_rgb = vec3<f32>(0.0);
  if (cur.w > 0u) {
    let inv = 1.0 / (4096.0 * f32(cur.w));
    out_rgb = vec3<f32>(f32(cur.x), f32(cur.y), f32(cur.z)) * inv;
  } else if (d.use_coarse != 0u) {
    let uv = vec2<f32>(p.x / f32(d.w), p.y / f32(d.h));
    let c_raw = textureSampleLevel(coarse_tex, samp, uv, 0.0);
    let coarse_rgb = select(vec3<f32>(0.0), c_raw.rgb / c_raw.a, c_raw.a > 1e-5);
    var idw_rgb = vec3<f32>(0.0);
    var w_sum = 0.0;
    let ix = i32(px); let iy = i32(py);
    let iw = i32(d.w) - 1; let ih = i32(d.h) - 1;
    for (var dy = -1; dy <= 1; dy++) {
      let sy = u32(clamp(iy + dy, 0, ih));
      let row = sy * d.w;
      for (var dx = -1; dx <= 1; dx++) {
        if (dx == 0 && dy == 0) { continue; }
        let sx = u32(clamp(ix + dx, 0, iw));
        let sv = accum_px[row + sx];
        if (sv.w > 0u) {
          let sinv = 1.0 / (4096.0 * f32(sv.w));
          let wt = select(0.5, 1.0, dx == 0 || dy == 0);
          idw_rgb += vec3<f32>(f32(sv.x), f32(sv.y), f32(sv.z)) * (sinv * wt);
          w_sum += wt;
        }
      }
    }
    out_rgb = coarse_rgb;
    if (w_sum > 1e-6) {
      out_rgb = mix(coarse_rgb, idw_rgb / w_sum, clamp(w_sum * 0.65, 0.0, 1.0));
    }
  } else {
    var idw_rgb = vec3<f32>(0.0);
    var w_sum = 0.0;
    let ix = i32(px); let iy = i32(py);
    let iw = i32(d.w) - 1; let ih = i32(d.h) - 1;
    for (var dy = -2; dy <= 2; dy++) {
      let sy = u32(clamp(iy + dy, 0, ih));
      let row = sy * d.w;
      for (var dx = -2; dx <= 2; dx++) {
        if (dx == 0 && dy == 0) { continue; }
        let sx = u32(clamp(ix + dx, 0, iw));
        let sv = accum_px[row + sx];
        if (sv.w > 0u) {
          let sinv = 1.0 / (4096.0 * f32(sv.w));
          let wt = 1.0 / f32(dx * dx + dy * dy);
          idw_rgb += vec3<f32>(f32(sv.x), f32(sv.y), f32(sv.z)) * (sinv * wt);
          w_sum += wt;
        }
      }
    }
    if (w_sum > 1e-6) { out_rgb = idw_rgb / w_sum; }
  }
  var c = max(out_rgb, vec3<f32>(0.0)) * d.exp;
  c = clamp((c*(2.51*c+0.03))/(c*(2.43*c+0.59)+0.14), vec3<f32>(0.0), vec3<f32>(1.0));
  var srgb = pow(c, vec3<f32>(1.0/2.2));
  if (d.decal_flags.x != 0u) {
    let ro = d.cam_o.xyz;
    let rd = cam_ray_dir(px, py);
    let db = depth_buf[py * d.w + px].x;
    var has_wp = false;
    var wp = vec3<f32>(0.0);
    if (db != 0x7F800000u) {
      if ((db & 1u) != 0u) {
        wp = ro + rd * bitcast<f32>(db & 0xFFFFFFFEu);
        has_wp = true;
      }
    } else {
      let ix = i32(px); let iy = i32(py);
      let iw = i32(d.w) - 1; let ih = i32(d.h) - 1;
      var min_gnd_t = 1e30;
      var gnd_wp = vec3<f32>(0.0);
      var min_occ_t = 1e30;
      for (var dy = -1; dy <= 1; dy++) {
        let sy = u32(clamp(iy + dy, 0, ih));
        let row = sy * d.w;
        for (var dx = -1; dx <= 1; dx++) {
          if (dx == 0 && dy == 0) { continue; }
          let sx = u32(clamp(ix + dx, 0, iw));
          let nb = depth_buf[row + sx].x;
          if (nb == 0x7F800000u) { continue; }
          let nbt = bitcast<f32>(nb & 0xFFFFFFFEu);
          if ((nb & 1u) != 0u) {
            if (nbt < min_gnd_t) { min_gnd_t = nbt; gnd_wp = ro + cam_ray_dir(sx, sy) * nbt; }
          } else if (nbt < min_occ_t) { min_occ_t = nbt; }
        }
      }
      if (min_gnd_t > 1e29) {
        let taps = array<vec2<i32>, 16>(
          vec2<i32>(-2,0), vec2<i32>(2,0), vec2<i32>(0,-2), vec2<i32>(0,2),
          vec2<i32>(-2,-2), vec2<i32>(2,-2), vec2<i32>(-2,2), vec2<i32>(2,2),
          vec2<i32>(-4,0), vec2<i32>(4,0), vec2<i32>(0,-4), vec2<i32>(0,4),
          vec2<i32>(-4,-4), vec2<i32>(4,-4), vec2<i32>(-4,4), vec2<i32>(4,4)
        );
        for (var ti = 0u; ti < 16u; ti++) {
          let sx = u32(clamp(ix + taps[ti].x, 0, iw));
          let sy = u32(clamp(iy + taps[ti].y, 0, ih));
          let nb = depth_buf[sy * d.w + sx].x;
          if (nb == 0x7F800000u) { continue; }
          let nbt = bitcast<f32>(nb & 0xFFFFFFFEu);
          if ((nb & 1u) != 0u) {
            if (nbt < min_gnd_t) { min_gnd_t = nbt; gnd_wp = ro + cam_ray_dir(sx, sy) * nbt; }
          } else if (nbt < min_occ_t) { min_occ_t = nbt; }
        }
      }
      if (min_gnd_t < 1e29 && rd.y < -1e-4) {
        let t_plane = (gnd_wp.y - ro.y) / rd.y;
        if (t_plane > 0.0 && t_plane < 1e4 && min_occ_t >= t_plane - 0.02) {
          wp = ro + rd * t_plane;
          has_wp = true;
        }
      }
    }
    if (has_wp) {
      var dec = vec4<f32>(0.0);
      var w_rem = 1.0;
      if (d.decal_r0.z > 0.0) {
        let duv = (wp.xz - d.decal_r0.xy) * d.decal_r0.zw;
        if (duv.x >= 0.0 && duv.x <= 1.0 && duv.y >= 0.0 && duv.y <= 1.0) {
          let e = min(min(duv.x, 1.0 - duv.x), min(duv.y, 1.0 - duv.y));
          let fade = smoothstep(0.0, 0.06, e);
          let s0 = textureSampleLevel(decal_tex0, samp, duv, 0.0);
          dec += s0 * (w_rem * fade);
          w_rem *= (1.0 - fade);
        }
      }
      if (w_rem > 0.004 && d.decal_r1.z > 0.0) {
        let duv = (wp.xz - d.decal_r1.xy) * d.decal_r1.zw;
        if (duv.x >= 0.0 && duv.x <= 1.0 && duv.y >= 0.0 && duv.y <= 1.0) {
          let e = min(min(duv.x, 1.0 - duv.x), min(duv.y, 1.0 - duv.y));
          let fade = smoothstep(0.0, 0.06, e);
          let s1 = textureSampleLevel(decal_tex1, samp, duv, 0.0);
          dec += s1 * (w_rem * fade);
          w_rem *= (1.0 - fade);
        }
      }
      if (w_rem > 0.004 && d.decal_r2.z > 0.0) {
        let duv = (wp.xz - d.decal_r2.xy) * d.decal_r2.zw;
        if (duv.x >= 0.0 && duv.x <= 1.0 && duv.y >= 0.0 && duv.y <= 1.0) {
          let e = min(min(duv.x, 1.0 - duv.x), min(duv.y, 1.0 - duv.y));
          let fade = smoothstep(0.0, 0.06, e);
          let s2 = textureSampleLevel(decal_tex2, samp, duv, 0.0);
          dec += s2 * (w_rem * fade);
        }
      }
      if (dec.a > 0.004) {
        let lum = dot(srgb, vec3<f32>(0.299, 0.587, 0.114));
        let shade = clamp(0.48 + lum * 1.40, 0.48, 1.15);
        srgb = srgb * (1.0 - clamp(dec.a, 0.0, 1.0)) + clamp(dec.rgb * shade, vec3<f32>(0.0), vec3<f32>(1.0));
      }
    }
  }
  if (d.decal_flags.y != 0u) {
    let ipx = i32(px);
    let ipy = i32(py);
    if (in_hover_bld(ipx, ipy)) {
      let is_edge = !in_hover_bld(ipx - 2, ipy) || !in_hover_bld(ipx + 2, ipy) ||
                    !in_hover_bld(ipx, ipy - 2) || !in_hover_bld(ipx, ipy + 2);
      let tint = vec3<f32>(1.0, 0.84, 0.30);
      srgb = clamp(mix(srgb, tint, 0.24) + tint * 0.06, vec3<f32>(0.0), vec3<f32>(1.0));
      if (is_edge) {
        srgb = mix(srgb, vec3<f32>(1.0, 0.94, 0.48), 0.82);
      }
    }
  }
  return vec4<f32>(srgb, 1.0);
}
`;

  async function initWebGPU() {
    if (!navigator.gpu) return null;
    const adapter = await navigator.gpu.requestAdapter({ powerPreference: "high-performance" });
    if (!adapter) return null;
    const reqLimits = {
      maxBufferSize: Math.min(adapter.limits.maxBufferSize, 512 * 1024 * 1024),
      maxStorageBufferBindingSize: Math.min(adapter.limits.maxStorageBufferBindingSize, 512 * 1024 * 1024)
    };
    const device = await adapter.requestDevice({ requiredLimits: reqLimits });
    const ctx = canvas.getContext("webgpu"); if (!ctx) return null;
    const format = navigator.gpu.getPreferredCanvasFormat();
    ctx.configure({ device, format, alphaMode: "opaque" });

    const w = canvas.width, h = canvas.height;
    const totalPx = w * h;
    const uBuf = device.createBuffer({ size: 208, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST });
    const clearUBuf = device.createBuffer({ size: 16, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST });
    const reprojUBuf = device.createBuffer({ size: 144, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST });
    const dBuf = device.createBuffer({ size: 192, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST });

    const accumBuf = [
      device.createBuffer({ size: totalPx * 16, usage: GPUBufferUsage.STORAGE }),
      device.createBuffer({ size: totalPx * 16, usage: GPUBufferUsage.STORAGE })
    ];
    // Why: Interleaved [depth_bits, obj_id] stays within WebGPU baseline maxStorageBuffersPerShaderStage=8 (no 9th buffer).
    // Depends on: tri_shade.mp.y stamped by src/io/proc_mesh.cpp.
    // Used by: WGSL_COMPUTE, WGSL_SPARSE_CLEAR, WGSL_SPARSE_REPROJECT, WGSL_DISP.
    const depthBuf = [
      device.createBuffer({ size: totalPx * 8, usage: GPUBufferUsage.STORAGE }),
      device.createBuffer({ size: totalPx * 8, usage: GPUBufferUsage.STORAGE })
    ];
    const samp = device.createSampler({ magFilter: "linear", minFilter: "linear" });
    const pyrSamp = device.createSampler({
      magFilter: "linear", minFilter: "linear",
      addressModeU: "clamp-to-edge", addressModeV: "clamp-to-edge"
    });

    const mkPipe = (code) => device.createComputePipeline({
      layout: "auto",
      compute: { module: device.createShaderModule({ code }), entryPoint: "main" }
    });
    const compPipe = mkPipe(WGSL_COMPUTE);
    const clearPipe = mkPipe(WGSL_SPARSE_CLEAR);
    const reprojPipe = mkPipe(WGSL_SPARSE_REPROJECT);
    const pullSsboPipe = mkPipe(WGSL_PULL_SSBO);
    const pullPipe = mkPipe(WGSL_PULL);
    const pyrBottomPipe = mkPipe(WGSL_PYR_BOTTOM);
    const pushPipe = mkPipe(WGSL_PUSH);
    const dMod = device.createShaderModule({ code: WGSL_DISP });
    const renPipe = device.createRenderPipeline({
      layout: "auto",
      vertex: { module: dMod, entryPoint: "vs" },
      fragment: { module: dMod, entryPoint: "fs", targets: [{ format }] },
      primitive: { topology: "triangle-list" }
    });

    // Clear uniforms are constant for viewport size
    device.queue.writeBuffer(clearUBuf, 0, new Uint32Array([w, h, 0, 0]));
    const clearBG = [0, 1].map((i) => device.createBindGroup({
      layout: clearPipe.getBindGroupLayout(0),
      entries: [
        { binding: 0, resource: { buffer: clearUBuf } },
        { binding: 1, resource: { buffer: accumBuf[i] } },
        { binding: 2, resource: { buffer: depthBuf[i] } }
      ]
    }));
    // reprojBG[cur]: reads from prev = 1 - cur, writes to cur
    const reprojBG = [0, 1].map((cur) => {
      const prev = 1 - cur;
      return device.createBindGroup({
        layout: reprojPipe.getBindGroupLayout(0),
        entries: [
          { binding: 0, resource: { buffer: reprojUBuf } },
          { binding: 1, resource: { buffer: accumBuf[prev] } },
          { binding: 2, resource: { buffer: depthBuf[prev] } },
          { binding: 3, resource: { buffer: accumBuf[cur] } },
          { binding: 4, resource: { buffer: depthBuf[cur] } }
        ]
      });
    });

    // Build Pull-Push pyramid levels down to <= 32x32 (separate read/write rgba16float textures)
    const pyrLevels = [];
    let lw = w, lh = h;
    while (true) {
      lw = Math.max(1, (lw + 1) >> 1);
      lh = Math.max(1, (lh + 1) >> 1);
      const pullTex = device.createTexture({
        size: [lw, lh], format: "rgba16float",
        usage: GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.STORAGE_BINDING
      });
      const pushTex = device.createTexture({
        size: [lw, lh], format: "rgba16float",
        usage: GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.STORAGE_BINDING
      });
      const u = device.createBuffer({ size: 16, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST });
      pyrLevels.push({ w: lw, h: lh, pullTex, pushTex, pullView: pullTex.createView(), pushView: pushTex.createView(), u });
      if (lw <= 32 && lh <= 32) break;
    }
    const pullSsboBG = [0, 1].map((cur) => {
      const l0 = pyrLevels[0];
      return device.createBindGroup({
        layout: pullSsboPipe.getBindGroupLayout(0),
        entries: [
          { binding: 0, resource: { buffer: l0.u } },
          { binding: 1, resource: { buffer: accumBuf[cur] } },
          { binding: 2, resource: l0.pullView }
        ]
      });
    });
    device.queue.writeBuffer(pyrLevels[0].u, 0, new Uint32Array([w, h, pyrLevels[0].w, pyrLevels[0].h]));

    const pullBGs = [];
    for (let i = 1; i < pyrLevels.length; i++) {
      const prev = pyrLevels[i - 1], lv = pyrLevels[i];
      device.queue.writeBuffer(lv.u, 0, new Uint32Array([prev.w, prev.h, lv.w, lv.h]));
      pullBGs.push(device.createBindGroup({
        layout: pullPipe.getBindGroupLayout(0),
        entries: [
          { binding: 0, resource: { buffer: lv.u } },
          { binding: 1, resource: prev.pullView },
          { binding: 2, resource: pyrSamp },
          { binding: 3, resource: lv.pullView }
        ]
      }));
    }
    const topIdx = pyrLevels.length - 1;
    const botUBuf = device.createBuffer({ size: 16, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST });
    device.queue.writeBuffer(botUBuf, 0, new Uint32Array([pyrLevels[topIdx].w, pyrLevels[topIdx].h, 0, 0]));
    const botBG = device.createBindGroup({
      layout: pyrBottomPipe.getBindGroupLayout(0),
      entries: [
        { binding: 0, resource: { buffer: botUBuf } },
        { binding: 1, resource: pyrLevels[topIdx].pullView },
        { binding: 2, resource: pyrLevels[topIdx].pushView }
      ]
    });
    const pushBGs = [];
    for (let i = topIdx - 1; i >= 0; i--) {
      const fine = pyrLevels[i], coarse = pyrLevels[i + 1];
      const pu = device.createBuffer({ size: 16, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST });
      device.queue.writeBuffer(pu, 0, new Uint32Array([fine.w, fine.h, 0, 0]));
      pushBGs.push({
        w: fine.w, h: fine.h,
        bg: device.createBindGroup({
          layout: pushPipe.getBindGroupLayout(0),
          entries: [
            { binding: 0, resource: { buffer: pu } },
            { binding: 1, resource: fine.pullView },
            { binding: 2, resource: coarse.pushView },
            { binding: 3, resource: pyrSamp },
            { binding: 4, resource: fine.pushView }
          ]
        })
      });
    }
    const decalTex = [0, 1, 2].map(() => {
      const t = device.createTexture({
        size: [1, 1], format: "rgba8unorm",
        usage: GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.COPY_DST | GPUTextureUsage.RENDER_ATTACHMENT
      });
      device.queue.writeTexture({ texture: t }, new Uint8Array([0, 0, 0, 0]), { bytesPerRow: 4 }, [1, 1]);
      return t;
    });
    const decalW = [1, 1, 1], decalH = [1, 1, 1];
    let renBG = [];
    const rebuildRenBG = () => {
      renBG = [0, 1].map((cur) => device.createBindGroup({
        layout: renPipe.getBindGroupLayout(0),
        entries: [
          { binding: 0, resource: { buffer: dBuf } },
          { binding: 1, resource: { buffer: accumBuf[cur] } },
          { binding: 2, resource: pyrLevels[0].pushView },
          { binding: 3, resource: pyrSamp },
          { binding: 4, resource: { buffer: depthBuf[cur] } },
          { binding: 5, resource: decalTex[0].createView() },
          { binding: 6, resource: decalTex[1].createView() },
          { binding: 7, resource: decalTex[2].createView() }
        ]
      }));
    };
    rebuildRenBG();

    const uploadRgbaTex = (tex, tw, th, data) => {
      const rawBpr = tw * 4;
      if (th <= 1 || (rawBpr % 256) === 0) {
        device.queue.writeTexture({ texture: tex }, data, { bytesPerRow: rawBpr }, [tw, th]);
        return;
      }
      const alignedBpr = Math.ceil(rawBpr / 256) * 256;
      const padded = new Uint8Array(alignedBpr * th);
      for (let y = 0; y < th; y++) padded.set(data.subarray(y * rawBpr, (y + 1) * rawBpr), y * alignedBpr);
      device.queue.writeTexture({ texture: tex }, padded, { bytesPerRow: alignedBpr }, [tw, th]);
    };

    let sphBuf = null, triGeomBuf = null, triShadeBuf = null, bvhBuf = null, matBuf = null, instBuf = null, atlasTex = null;
    let dynTriBase = 0, dynBvhBase = 0, dynMatBase = 0, totalBvhCap = 0, totalMatCap = 0, hasDyn = false;
    let lastDyn = null;
    const MAX_DYN_TRIS = 1024, MAX_DYN_BVH = 1024, MAX_DYN_MATS = 16;

    const uploadDynamicMesh = (d) => {
      if (!d || !triGeomBuf || !triShadeBuf || !bvhBuf || !matBuf || !d.triCount || !d.bvhCount) {
        hasDyn = false;
        return;
      }
      const nT = Math.min(d.triCount, MAX_DYN_TRIS);
      const nB = Math.min(d.bvhCount, MAX_DYN_BVH);
      const nM = Math.min(d.matCount || 0, MAX_DYN_MATS);
      device.queue.writeBuffer(triGeomBuf, dynTriBase * 48, d.geom.subarray(0, nT * 12));
      const sCopy = new Float32Array(nT * 16);
      sCopy.set(d.shade.subarray(0, nT * 16));
      for (let i = 0; i < nT; i++) sCopy[i * 16 + 12] += dynMatBase;
      device.queue.writeBuffer(triShadeBuf, dynTriBase * 64, sCopy);
      const bCopy = new Float32Array(nB * 8);
      bCopy.set(d.bvh.subarray(0, nB * 8));
      for (let i = 0; i < nB; i++) {
        const isLeaf = bCopy[i * 8 + 7] > 0.5;
        bCopy[i * 8 + 3] += isLeaf ? dynTriBase : dynBvhBase;
      }
      device.queue.writeBuffer(bvhBuf, dynBvhBase * 32, bCopy);
      if (nM > 0 && d.mats) {
        device.queue.writeBuffer(matBuf, dynMatBase * 64, d.mats.subarray(0, nM * 16));
      }
      hasDyn = true;
    };
    let compBG = [null, null];
    const detailTex = [null, null, null];
    const detailW = [0, 0, 0], detailH = [0, 0, 0];

    const rebuildBindGroups = () => {
      compBG = [0, 1].map((cur) => device.createBindGroup({
        layout: compPipe.getBindGroupLayout(0),
        entries: [
          { binding: 0, resource: { buffer: uBuf } }, { binding: 1, resource: { buffer: sphBuf } },
          { binding: 2, resource: { buffer: triGeomBuf } }, { binding: 3, resource: { buffer: bvhBuf } },
          { binding: 4, resource: { buffer: matBuf } }, { binding: 5, resource: atlasTex.createView() },
          { binding: 6, resource: samp }, { binding: 7, resource: { buffer: accumBuf[cur] } },
          { binding: 8, resource: { buffer: instBuf } },
          { binding: 9, resource: detailTex[0].createView() },
          { binding: 10, resource: detailTex[1].createView() },
          { binding: 11, resource: detailTex[2].createView() },
          { binding: 12, resource: { buffer: triShadeBuf } },
          { binding: 13, resource: { buffer: depthBuf[cur] } }
        ]
      }));
    };

    const syncDetailRings = (forceAll) => {
      let needBG = false;
      let anyUpdated = false;
      for (let r = 0; r < DETAIL_RING_COUNT; r++) {
        const ring = state.detailRings[r];
        if (!detailTex[r] || forceAll || ring.dirty) {
          anyUpdated = true;
          if (detailTex[r] && ring.w === detailW[r] && ring.h === detailH[r]) {
            uploadRgbaTex(detailTex[r], ring.w, ring.h, ring.data);
          } else {
            if (detailTex[r]) detailTex[r].destroy();
            detailTex[r] = device.createTexture({
              size: [ring.w, ring.h], format: "rgba8unorm",
              usage: GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.COPY_DST
            });
            uploadRgbaTex(detailTex[r], ring.w, ring.h, ring.data);
            detailW[r] = ring.w; detailH[r] = ring.h;
            needBG = true;
          }
          ring.dirty = false;
        }
      }
      return { needBG, anyUpdated };
    };

    const syncDecalRings = () => {
      if (!state.decalRings) return;
      let needRenBG = false;
      for (let r = 0; r < DETAIL_RING_COUNT; r++) {
        const ring = state.decalRings[r];
        if (!ring || !ring.dirty) continue;
        const tw = ring.canvasSource ? Math.max(1, ring.w | 0) : 1;
        const th = ring.canvasSource ? Math.max(1, ring.h | 0) : 1;
        if (tw !== decalW[r] || th !== decalH[r]) {
          decalTex[r].destroy();
          decalTex[r] = device.createTexture({
            size: [tw, th], format: "rgba8unorm",
            usage: GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.COPY_DST | GPUTextureUsage.RENDER_ATTACHMENT
          });
          decalW[r] = tw; decalH[r] = th;
          needRenBG = true;
        }
        if (ring.canvasSource) {
          device.queue.copyExternalImageToTexture(
            { source: ring.canvasSource },
            { texture: decalTex[r], premultipliedAlpha: true },
            [tw, th]
          );
        } else {
          device.queue.writeTexture({ texture: decalTex[r] }, new Uint8Array([0, 0, 0, 0]), { bytesPerRow: 4 }, [1, 1]);
        }
        ring.dirty = false;
      }
      if (needRenBG) rebuildRenBG();
    };

    const rebuildGeo = () => {
      if (sphBuf) sphBuf.destroy(); if (triGeomBuf) triGeomBuf.destroy(); if (triShadeBuf) triShadeBuf.destroy();
      if (bvhBuf) bvhBuf.destroy(); if (matBuf) matBuf.destroy(); if (instBuf) instBuf.destroy(); if (atlasTex) atlasTex.destroy();
      const mk = (arr, extraBytes = 0) => {
        const b = device.createBuffer({ size: Math.max(16, arr.byteLength + extraBytes), usage: GPUBufferUsage.STORAGE | GPUBufferUsage.COPY_DST });
        if (arr.byteLength > 0) device.queue.writeBuffer(b, 0, arr);
        return b;
      };
      // Hot/cold triangle split: use zero-JS C++ SIMD split from Wasm when available
      const nTriBase = Math.max(1, state.triCount);
      dynTriBase = nTriBase;
      dynBvhBase = Math.max(1, state.bvhCount);
      dynMatBase = Math.max(1, state.matCount);
      totalBvhCap = dynBvhBase + MAX_DYN_BVH;
      totalMatCap = dynMatBase + MAX_DYN_MATS;
      hasDyn = false;
      if (state.triGeom && state.triShade) {
        const padG = Math.max(0, dynTriBase * 48 - state.triGeom.byteLength) + MAX_DYN_TRIS * 48;
        const padS = Math.max(0, dynTriBase * 64 - state.triShade.byteLength) + MAX_DYN_TRIS * 64;
        triGeomBuf = mk(state.triGeom, padG);
        triShadeBuf = mk(state.triShade, padS);
      } else {
        const triGeom = new Float32Array(nTriBase * 12);
        const triShade = new Float32Array(nTriBase * 16);
        for (let i = 0; i < state.triCount; i++) {
          const o = i * 28, g = i * 12, s = i * 16;
          for (let k = 0; k < 12; k++) triGeom[g + k] = state.tris[o + k];
          for (let k = 0; k < 16; k++) triShade[s + k] = state.tris[o + 12 + k];
        }
        triGeomBuf = mk(triGeom, MAX_DYN_TRIS * 48);
        triShadeBuf = mk(triShade, MAX_DYN_TRIS * 64);
      }
      sphBuf = mk(state.spheres);
      const bvhSrc = state.bvhCount > 0 ? state.bvh : new Float32Array([1e30, 1e30, 1e30, 0, -1e30, -1e30, -1e30, 0]);
      const bvhPad = Math.max(0, dynBvhBase * 32 - bvhSrc.byteLength) + MAX_DYN_BVH * 32;
      const matPad = Math.max(0, dynMatBase * 64 - state.mats.byteLength) + MAX_DYN_MATS * 64;
      bvhBuf = mk(bvhSrc, bvhPad); matBuf = mk(state.mats, matPad); instBuf = mk(state.instances);
      atlasTex = device.createTexture({ size: [state.atlas.w, state.atlas.h], format: "rgba8unorm", usage: GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.COPY_DST });
      uploadRgbaTex(atlasTex, state.atlas.w, state.atlas.h, state.atlas.data);
      syncDetailRings(true);
      rebuildBindGroups();
      if (lastDyn) uploadDynamicMesh(lastDyn);
      state.geoDirty = false;
    };

    const uF = new Float32Array(52), uU = new Uint32Array(uF.buffer);
    const reprojF = new Float32Array(36), reprojU = new Uint32Array(reprojF.buffer);
    const dA = new ArrayBuffer(192), dU = new Uint32Array(dA), dF = new Float32Array(dA);

    // Adaptive 60 FPS state + ping-pong + GPU queue backpressure
    let curIdx = 0;
    let hasPrev = false;
    let prevCam = null;
    let lastResetSeq = -1;
    let accumRays = 0;
    let sparseSeed = 1;
    let rayBudget = Math.min(totalPx, 147456);
    let lastRaysPerFrame = rayBudget;
    let emaMs = 0.0;
    let inFlight = 0;
    let lastDoneAt = 0.0;
    const pendingTimes = [];

    const camDiffers = (a, b) => {
      if (!a || !b) return true;
      for (let i = 0; i < 4; i++) {
        if (Math.abs(a.origin_fov[i] - b.origin_fov[i]) > 1e-5) return true;
        if (Math.abs(a.forward_aspect[i] - b.forward_aspect[i]) > 1e-5) return true;
        if (Math.abs(a.right[i] - b.right[i]) > 1e-5) return true;
        if (Math.abs(a.up[i] - b.up[i]) > 1e-5) return true;
      }
      return false;
    };

    const updateAdaptiveBudget = (sampleMs) => {
      const targetMs = 16.67;
      if (sampleMs <= 0.1) return;
      if (emaMs < 14.5 || emaMs > 18.5) {
        const ratio = Math.max(0.72, Math.min(1.35, targetMs / Math.max(emaMs, 0.5)));
        const damped = 1.0 + (ratio - 1.0) * 0.45;
        rayBudget = Math.round(Math.max(16384, Math.min(totalPx, rayBudget * damped)));
      }
    };

    const computeSparseGrid = (budget) => {
      const gw = Math.max(64, Math.min(w, Math.round(Math.sqrt(budget * (w / h)))));
      const gh = Math.max(36, Math.min(h, Math.round(budget / gw)));
      return [gw, gh];
    };

    return {
      label: "WebGPU Compute",
      supportsAdaptive: true,
      canRender: () => inFlight < 2,
      updateDynamicMesh(geom, shade, bvh, mats, triCount, bvhCount, matCount) {
        if (!triCount || !bvhCount) {
          lastDyn = null;
          hasDyn = false;
          return;
        }
        lastDyn = { geom, shade, bvh, mats, triCount, bvhCount, matCount };
        uploadDynamicMesh(lastDyn);
      },
      clearDynamicMesh() {
        lastDyn = null;
        hasDyn = false;
      },
      getStats: () => ({
        raysPerFrame: lastRaysPerFrame,
        avgSpp: accumRays / totalPx,
        gpuMs: emaMs,
        sparse: !!state.adaptive60,
        inFlight
      }),
      render(navigating, opts) {
        const forceDense = opts && opts.forceDense === true;
        const useSparse = !!state.adaptive60 && !forceDense;
        let fullReset = false;
        if (state.geoDirty || !compBG[0]) {
          rebuildGeo();
          fullReset = true;
          rayBudget = state.triCount > 50000 ? Math.min(totalPx, 147456) : totalPx;
        } else {
          const ds = syncDetailRings(false);
          if (ds.needBG) rebuildBindGroups();
          if (ds.anyUpdated) fullReset = true;
        }
        if (state.sceneResetSeq !== lastResetSeq) {
          fullReset = true;
          lastResetSeq = state.sceneResetSeq;
        }

        const cam = computeCamera(w / h);
        const camMoved = camDiffers(cam, prevCam);
        const isFresh = fullReset || !hasPrev;
        let doClear = false;
        let doReproject = false;

        if (useSparse) {
          if (isFresh) {
            doClear = true;
            hasPrev = false;
            accumRays = 0;
          } else if (camMoved) {
            if (state.temporalReproject !== false) {
              curIdx = 1 - curIdx;
              doClear = true;
              doReproject = true;
            } else {
              doClear = true;
              doReproject = false;
            }
            accumRays = 0;
          }
        } else {
          if (isFresh || camMoved) {
            state.frame = 0;
            accumRays = 0;
          }
        }

        const [gw, gh] = useSparse ? computeSparseGrid(rayBudget) : [w, h];
        const raysThisFrame = useSparse ? (gw * gh) : totalPx;
        const frameIdx = useSparse ? 0 : state.frame;
        sparseSeed = (sparseSeed + 1) >>> 0;
        lastRaysPerFrame = raysThisFrame;

        uF.set(cam.origin_fov, 0); uF.set(cam.forward_aspect, 4); uF.set(cam.right, 8); uF.set(cam.up, 12);
        uU[16]=w; uU[17]=h; uU[18]=state.sphereCount; uU[19]=frameIdx;
        uU[20]=hasDyn ? totalBvhCap : state.bvhCount; uU[21]=hasDyn ? totalMatCap : state.matCount; uU[22]=Math.max(0, state.tlasRoot + 1); uU[23]=Math.max(0, state.detailMatIndex + 1);
        uF[24]=state.bounces; uF[25]=state.sky; uF[26]=state.sunDirect; uF[27]=0;
        uF[28]=state.sunDir[0]; uF[29]=state.sunDir[1]; uF[30]=state.sunDir[2]; uF[31]=state.haze;
        uF.set(state.detailRings[0].uvRect, 32);
        uF.set(state.detailRings[1].uvRect, 36);
        uF.set(state.detailRings[2].uvRect, 40);
        uU[44]=gw; uU[45]=gh; uU[46]=useSparse ? 1 : 0; uU[47]=sparseSeed;
        uU[48]=hasDyn ? dynBvhBase : 0; uU[49]=0; uU[50]=0; uU[51]=0;
        device.queue.writeBuffer(uBuf, 0, uF);

        if (doReproject && prevCam) {
          reprojF.set(prevCam.origin_fov, 0); reprojF.set(prevCam.forward_aspect, 4);
          reprojF.set(prevCam.right, 8); reprojF.set(prevCam.up, 12);
          reprojF.set(cam.origin_fov, 16); reprojF.set(cam.forward_aspect, 20);
          reprojF.set(cam.right, 24); reprojF.set(cam.up, 28);
          reprojU[32]=w; reprojU[33]=h; reprojU[34]=sparseSeed; reprojU[35]=0;
          device.queue.writeBuffer(reprojUBuf, 0, reprojF);
        }

        // Sync deferred world-space hover highlight decals WITHOUT resetting path-tracer accumulation!
        if (state.signAtlasDirtyTiles && state.signAtlasDirtyTiles.length > 0 && atlasTex) {
          for (let ti = 0; ti < state.signAtlasDirtyTiles.length; ti++) {
            const t = state.signAtlasDirtyTiles[ti];
            device.queue.writeTexture(
              { texture: atlasTex, origin: [t.col * 256, state.signAtlasY0 + t.row * 64, 0] },
              t.rgba,
              { bytesPerRow: 256 * 4 },
              [256, 64]
            );
          }
          state.signAtlasDirtyTiles.length = 0;
        }
        if (state.instBufDirty && instBuf) {
          device.queue.writeBuffer(instBuf, 0, state.instances);
          state.instBufDirty = false;
          fullReset = true;
        }
        syncDecalRings();
        // Stationary Direct Bypass: skip Pull-Push once >= 4.0 avg SPP accumulated on a still camera
        const nextAccumRays = accumRays + raysThisFrame;
        const useCoarse = useSparse && (camMoved || (nextAccumRays < totalPx * 4));
        dU[0]=w; dU[1]=h; dF[2]=state.exposure; dU[3]=useCoarse ? 1 : 0;
        dF.set(cam.origin_fov, 4); dF.set(cam.forward_aspect, 8); dF.set(cam.right, 12); dF.set(cam.up, 16);
        for (let r = 0; r < DETAIL_RING_COUNT; r++) {
          const dr = state.decalRings && state.decalRings[r];
          const base = 20 + r * 4;
          if (state.decalsEnabled && dr && dr.worldRect && dr.worldRect[2] > dr.worldRect[0] && dr.worldRect[3] > dr.worldRect[1]) {
            dF[base + 0] = dr.worldRect[0];
            dF[base + 1] = dr.worldRect[1];
            dF[base + 2] = 1.0 / (dr.worldRect[2] - dr.worldRect[0]);
            dF[base + 3] = 1.0 / (dr.worldRect[3] - dr.worldRect[1]);
          } else {
            dF[base + 0] = 0; dF[base + 1] = 0; dF[base + 2] = 0; dF[base + 3] = 0;
          }
        }
        dU[32] = state.decalsEnabled ? 1 : 0;
        dU[33] = state.hoverBldEnabled ? 1 : 0;
        dU[34] = (state.hoverBldObjId >>> 0) || 0;
        dU[35] = 0;
        const hb = state.hoverBldBox || [0, 0, 0, 0];
        const hr = state.hoverBldRot || [1, 0, 0.010, 0];
        const hy = state.hoverBldY || [0, 0, 0, 0];
        dF[36] = hb[0]; dF[37] = hb[1]; dF[38] = hb[2]; dF[39] = hb[3];
        dF[40] = hr[0]; dF[41] = hr[1]; dF[42] = hr[2]; dF[43] = hr[3];
        dF[44] = hy[0]; dF[45] = hy[1]; dF[46] = hy[2]; dF[47] = hy[3];
        device.queue.writeBuffer(dBuf, 0, dA);

        const enc = device.createCommandEncoder();
        if (doClear) {
          const cp = enc.beginComputePass();
          cp.setPipeline(clearPipe); cp.setBindGroup(0, clearBG[curIdx]);
          cp.dispatchWorkgroups(Math.ceil(w / 8), Math.ceil(h / 8));
          cp.end();
        }
        if (doReproject && prevCam) {
          const cp = enc.beginComputePass();
          cp.setPipeline(reprojPipe); cp.setBindGroup(0, reprojBG[curIdx]);
          cp.dispatchWorkgroups(Math.ceil(w / 8), Math.ceil(h / 8));
          cp.end();
        }
        {
          const cp = enc.beginComputePass();
          cp.setPipeline(compPipe); cp.setBindGroup(0, compBG[curIdx]);
          cp.dispatchWorkgroups(Math.ceil(gw / 8), Math.ceil(gh / 8));
          cp.end();
        }
        if (useCoarse) {
          const l0 = pyrLevels[0];
          const cp0 = enc.beginComputePass();
          cp0.setPipeline(pullSsboPipe); cp0.setBindGroup(0, pullSsboBG[curIdx]);
          cp0.dispatchWorkgroups(Math.ceil(l0.w / 8), Math.ceil(l0.h / 8));
          cp0.end();
          for (let i = 1; i < pyrLevels.length; i++) {
            const lv = pyrLevels[i];
            const cp = enc.beginComputePass();
            cp.setPipeline(pullPipe); cp.setBindGroup(0, pullBGs[i - 1]);
            cp.dispatchWorkgroups(Math.ceil(lv.w / 8), Math.ceil(lv.h / 8));
            cp.end();
          }
          const cpb = enc.beginComputePass();
          cpb.setPipeline(pyrBottomPipe); cpb.setBindGroup(0, botBG);
          cpb.dispatchWorkgroups(1, 1);
          cpb.end();
          for (const p of pushBGs) {
            const cp = enc.beginComputePass();
            cp.setPipeline(pushPipe); cp.setBindGroup(0, p.bg);
            cp.dispatchWorkgroups(Math.ceil(p.w / 8), Math.ceil(p.h / 8));
            cp.end();
          }
        }
        if (!(opts && opts.skipPresent)) {
          const rp = enc.beginRenderPass({ colorAttachments: [{ view: ctx.getCurrentTexture().createView(), loadOp: "clear", storeOp: "store", clearValue: {r:0,g:0,b:0,a:1} }] });
          rp.setPipeline(renPipe); rp.setBindGroup(0, renBG[curIdx]); rp.draw(3); rp.end();
        }

        const submitAt = performance.now();
        inFlight++;
        pendingTimes.push(submitAt);
        device.queue.submit([enc.finish()]);
        const trackedSparse = useSparse;
        const doneP = device.queue.onSubmittedWorkDone().then(() => {
          inFlight = Math.max(0, inFlight - 1);
          const tDone = performance.now();
          const tSub = pendingTimes.shift() || tDone;
          const dur = Math.max(0.1, tDone - Math.max(tSub, lastDoneAt));
          lastDoneAt = tDone;
          emaMs = emaMs <= 0 ? dur : (emaMs * 0.75 + dur * 0.25);
          if (trackedSparse) updateAdaptiveBudget(dur);
        }).catch(() => {
          inFlight = Math.max(0, inFlight - 1);
          pendingTimes.shift();
        });

        accumRays = nextAccumRays;
        prevCam = {
          origin_fov: cam.origin_fov.slice(),
          forward_aspect: cam.forward_aspect.slice(),
          right: cam.right.slice(),
          up: cam.up.slice()
        };
        hasPrev = true;
        if (!useSparse) state.frame++;
        else state.frame = Math.floor(accumRays / totalPx);
        return doneP;
      }
    };
  }
