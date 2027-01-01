  // WebGL 2 Fallback Backend — reuses GLSL extracted verbatim from src/tracer/shader_sources.h
  function initWebGL2() {
    const gl = canvas.getContext("webgl2", { antialias: false }); if (!gl) return null;
    const hasF32 = !!gl.getExtension("EXT_color_buffer_float");
    const hasF16 = hasF32 ? false : !!gl.getExtension("EXT_color_buffer_half_float");
    const intFmt = hasF32 ? gl.RGBA32F : (hasF16 ? gl.RGBA16F : gl.RGBA8);
    const pixType = hasF32 ? gl.FLOAT : (hasF16 ? gl.HALF_FLOAT : gl.UNSIGNED_BYTE);
    const canAccum = hasF32 || hasF16;

    const VS = "#version 300 es\nvoid main() {\n" + GLSL_FULLSCREEN_VERT_BODY + "}\n";
    const FS_TRACE =
      "#version 300 es\n" +
      "precision highp float;\nprecision highp int;\n" +
      "out vec4 frag_color;\n" +
      "uniform sampler2D u_prev;\n" +
      "uniform vec2 u_res;\n" +
      "uniform int u_frame;\n" +
      GLSL_SCENE_UNIFORMS +
      GLSL_TEXEL_STORAGE +
      GLSL_PATHTRACE_CORE +
      "void main() {\n" +
      "  ivec2 px = ivec2(gl_FragCoord.xy);\n" +
      "  uint rng = rt_init_rng(px, u_frame);\n" +
      "  vec2 uv = (vec2(px) + rt_subpixel_jitter(px, u_frame)) / u_res;\n" +
      "  vec3 col = trace_ray(u_cam_origin_fov.xyz, rt_primary_ray_dir(uv), rng);\n" +
      "  if (u_frame > 0) col = mix(texelFetch(u_prev, px, 0).rgb, col, 1.0 / float(u_frame + 1));\n" +
      "  frag_color = vec4(col, 1.0);\n" +
      "}\n";
    const FS_DISP =
      "#version 300 es\n" +
      "precision highp float;\n" +
      "out vec4 frag_color;\n" +
      "uniform sampler2D u_tex;\n" +
      "uniform float u_exposure;\n" +
      "uniform float u_scale;\n" +
      "uniform ivec2 u_src_res;\n" +
      GLSL_ACES_TONEMAP +
      "void main() {\n" +
      "  ivec2 px = clamp(ivec2(gl_FragCoord.xy / max(u_scale, 1.0)), ivec2(0), u_src_res - 1);\n" +
      "  vec3 c = texelFetch(u_tex, px, 0).rgb;\n" +
      "  frag_color = vec4(tonemap_linear_to_srgb(c, u_exposure), 1.0);\n" +
      "}\n";

    const comp = (t, s) => { const h=gl.createShader(t); gl.shaderSource(h,s); gl.compileShader(h); if (!gl.getShaderParameter(h,gl.COMPILE_STATUS)) throw new Error(gl.getShaderInfoLog(h)); return h; };
    const lnk = (vs, fs) => { const p=gl.createProgram(); const a=comp(gl.VERTEX_SHADER,vs), b=comp(gl.FRAGMENT_SHADER,fs); gl.attachShader(p,a); gl.attachShader(p,b); gl.linkProgram(p); gl.deleteShader(a); gl.deleteShader(b); if (!gl.getProgramParameter(p,gl.LINK_STATUS)) throw new Error(gl.getProgramInfoLog(p)); return p; };
    const traceProg = lnk(VS, FS_TRACE), dispProg = lnk(VS, FS_DISP), vao = gl.createVertexArray();
    const w = canvas.width, h = canvas.height;
    const mkRT = () => {
      const tex = gl.createTexture(); gl.bindTexture(gl.TEXTURE_2D, tex);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.NEAREST); gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.NEAREST);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE); gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
      gl.texImage2D(gl.TEXTURE_2D, 0, intFmt, w, h, 0, gl.RGBA, pixType, null);
      const fbo = gl.createFramebuffer(); gl.bindFramebuffer(gl.FRAMEBUFFER, fbo);
      gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, tex, 0);
      return { tex, fbo };
    };
    const targets = [mkRT(), mkRT()]; gl.bindFramebuffer(gl.FRAMEBUFFER, null); let ping = 0;

    const mkDataTex = (arr) => {
      const v4 = Math.max(1, Math.ceil(arr.length / 4));
      const th = Math.max(1, Math.ceil(v4 / DATA_TEX_W));
      const pad = new Float32Array(DATA_TEX_W * th * 4);
      pad.set(arr);
      const t = gl.createTexture(); gl.bindTexture(gl.TEXTURE_2D, t);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.NEAREST); gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.NEAREST);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE); gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
      gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA32F, DATA_TEX_W, th, 0, gl.RGBA, gl.FLOAT, pad);
      return t;
    };
    const mkAtlasTex = (a) => {
      const t = gl.createTexture(); gl.bindTexture(gl.TEXTURE_2D, t);
      gl.pixelStorei(gl.UNPACK_ALIGNMENT, 1);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR); gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.LINEAR);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE); gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
      gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, a.w, a.h, 0, gl.RGBA, gl.UNSIGNED_BYTE, a.data);
      return t;
    };
    const detailTex = [null, null, null];
    const detailW = [0, 0, 0], detailH = [0, 0, 0];
    const syncDetailRings = (forceAll) => {
      for (let r = 0; r < DETAIL_RING_COUNT; r++) {
        const ring = state.detailRings[r];
        if (!detailTex[r] || forceAll || ring.dirty) {
          if (detailTex[r] && ring.w === detailW[r] && ring.h === detailH[r]) {
            gl.bindTexture(gl.TEXTURE_2D, detailTex[r]);
            gl.pixelStorei(gl.UNPACK_ALIGNMENT, 1);
            gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, detailW[r], detailH[r], gl.RGBA, gl.UNSIGNED_BYTE, ring.data);
          } else {
            if (detailTex[r]) gl.deleteTexture(detailTex[r]);
            detailTex[r] = mkAtlasTex(ring);
            detailW[r] = ring.w; detailH[r] = ring.h;
          }
          ring.dirty = false;
        }
      }
    };
    let sphT = null, triT = null, bvhT = null, matT = null, instT = null, atlasT = null;
    const rebuildGeo = () => {
      if (sphT) gl.deleteTexture(sphT); if (triT) gl.deleteTexture(triT); if (bvhT) gl.deleteTexture(bvhT); if (matT) gl.deleteTexture(matT); if (instT) gl.deleteTexture(instT); if (atlasT) gl.deleteTexture(atlasT);
      sphT = mkDataTex(state.spheres); triT = mkDataTex(state.tris); bvhT = mkDataTex(state.bvh); matT = mkDataTex(state.mats); instT = mkDataTex(state.instances); atlasT = mkAtlasTex(state.atlas);
      syncDetailRings(true);
      state.geoDirty = false;
    };

    return {
      label: canAccum ? "WebGL2 Fallback" : "WebGL2 (8-bit)", isFallback: true,
      render(navigating) {
        if (state.geoDirty || !sphT) rebuildGeo();
        else syncDetailRings(false);
        const sc = navigating ? 2 : 1;
        const rw = Math.max(1, Math.ceil(w / sc));
        const rh = Math.max(1, Math.ceil(h / sc));
        const rT = targets[ping], wT = targets[1 - ping];
        const cam = computeCamera(rw / rh);
        gl.bindVertexArray(vao); gl.viewport(0, 0, rw, rh);
        gl.bindFramebuffer(gl.FRAMEBUFFER, wT.fbo); gl.useProgram(traceProg);
        const bind = (u, n, t) => { gl.activeTexture(gl.TEXTURE0+n); gl.bindTexture(gl.TEXTURE_2D, t); gl.uniform1i(gl.getUniformLocation(traceProg, u), n); };
        bind("u_prev", 0, rT.tex); bind("u_tex_atlas", 1, atlasT); bind("u_sphere_tex", 2, sphT); bind("u_tri_tex", 3, triT); bind("u_bvh_tex", 4, bvhT); bind("u_mat_tex", 5, matT); bind("u_inst_tex", 6, instT); bind("u_detail_tex", 7, detailTex[0]); bind("u_detail_tex1", 8, detailTex[1]); bind("u_detail_tex2", 9, detailTex[2]);
        const r0 = state.detailRings[0].uvRect, r1 = state.detailRings[1].uvRect, r2 = state.detailRings[2].uvRect;
        gl.uniform4f(gl.getUniformLocation(traceProg, "u_detail_rect"), r0[0], r0[1], r0[2], r0[3]);
        gl.uniform4f(gl.getUniformLocation(traceProg, "u_detail_rect1"), r1[0], r1[1], r1[2], r1[3]);
        gl.uniform4f(gl.getUniformLocation(traceProg, "u_detail_rect2"), r2[0], r2[1], r2[2], r2[3]);
        gl.uniform1i(gl.getUniformLocation(traceProg, "u_detail_mat"), state.detailMatIndex);
        gl.uniform2f(gl.getUniformLocation(traceProg, "u_res"), rw, rh);
        gl.uniform1i(gl.getUniformLocation(traceProg, "u_frame"), (canAccum && !navigating) ? state.frame : 0);
        gl.uniform1i(gl.getUniformLocation(traceProg, "u_max_bounces"), navigating ? Math.min(state.bounces, 2) : state.bounces);
        gl.uniform1i(gl.getUniformLocation(traceProg, "u_sphere_count"), state.sphereCount);
        gl.uniform1i(gl.getUniformLocation(traceProg, "u_bvh_node_count"), state.bvhCount);
        gl.uniform1i(gl.getUniformLocation(traceProg, "u_material_count"), state.matCount);
        gl.uniform1i(gl.getUniformLocation(traceProg, "u_tlas_root"), state.tlasRoot);
        gl.uniform1f(gl.getUniformLocation(traceProg, "u_sky_intensity"), state.sky);
        gl.uniform4f(gl.getUniformLocation(traceProg, "u_sun_dir_haze"), state.sunDir[0], state.sunDir[1], state.sunDir[2], state.haze);
        gl.uniform1f(gl.getUniformLocation(traceProg, "u_sun_direct"), state.sunDirect);
        gl.uniform4fv(gl.getUniformLocation(traceProg, "u_cam_origin_fov"), cam.origin_fov);
        gl.uniform4fv(gl.getUniformLocation(traceProg, "u_cam_forward_aspect"), cam.forward_aspect);
        gl.uniform4fv(gl.getUniformLocation(traceProg, "u_cam_right"), cam.right);
        gl.uniform4fv(gl.getUniformLocation(traceProg, "u_cam_up"), cam.up);
        gl.drawArrays(gl.TRIANGLES, 0, 3);
        gl.bindFramebuffer(gl.FRAMEBUFFER, null); gl.viewport(0, 0, w, h); gl.useProgram(dispProg);
        gl.activeTexture(gl.TEXTURE0); gl.bindTexture(gl.TEXTURE_2D, wT.tex);
        gl.uniform1i(gl.getUniformLocation(dispProg, "u_tex"), 0);
        gl.uniform1f(gl.getUniformLocation(dispProg, "u_exposure"), state.exposure);
        gl.uniform1f(gl.getUniformLocation(dispProg, "u_scale"), sc);
        gl.uniform2i(gl.getUniformLocation(dispProg, "u_src_res"), rw, rh);
        gl.drawArrays(gl.TRIANGLES, 0, 3);
        ping = 1 - ping; if (!navigating) state.frame++;
      }
    };
  }
