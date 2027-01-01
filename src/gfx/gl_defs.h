#pragma once

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <GL/gl.h>
#else
#include <GL/gl.h>
#endif

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <span>
#include <string_view>
#include <vector>

#ifndef APIENTRY
#define APIENTRY
#endif

// Portable GL 1.2 - 4.3 typedefs (safe without <GL/glext.h>)
typedef char GLchar;
typedef ptrdiff_t GLintptr;
typedef ptrdiff_t GLsizeiptr;

// Constants guarded with #ifndef so both Windows (GL 1.1 header) and Linux Mesa compile cleanly.
#ifndef GL_ARRAY_BUFFER
#define GL_ARRAY_BUFFER 0x8892
#endif
#ifndef GL_SHADER_STORAGE_BUFFER
#define GL_SHADER_STORAGE_BUFFER 0x90D2
#endif
#ifndef GL_STATIC_DRAW
#define GL_STATIC_DRAW 0x88E4
#endif
#ifndef GL_DYNAMIC_DRAW
#define GL_DYNAMIC_DRAW 0x88E8
#endif
#ifndef GL_STREAM_DRAW
#define GL_STREAM_DRAW 0x88E0
#endif
#ifndef GL_FRAGMENT_SHADER
#define GL_FRAGMENT_SHADER 0x8B30
#endif
#ifndef GL_VERTEX_SHADER
#define GL_VERTEX_SHADER 0x8B31
#endif
#ifndef GL_COMPUTE_SHADER
#define GL_COMPUTE_SHADER 0x91B9
#endif
#ifndef GL_COMPILE_STATUS
#define GL_COMPILE_STATUS 0x8B81
#endif
#ifndef GL_LINK_STATUS
#define GL_LINK_STATUS 0x8B82
#endif
#ifndef GL_INFO_LOG_LENGTH
#define GL_INFO_LOG_LENGTH 0x8B84
#endif
#ifndef GL_RGBA32F
#define GL_RGBA32F 0x8814
#endif
#ifndef GL_R8
#define GL_R8 0x8229
#endif
#ifndef GL_RED
#define GL_RED 0x1903
#endif
#ifndef GL_READ_WRITE
#define GL_READ_WRITE 0x88BA
#endif
#ifndef GL_READ_ONLY
#define GL_READ_ONLY 0x88B8
#endif
#ifndef GL_WRITE_ONLY
#define GL_WRITE_ONLY 0x88B9
#endif
#ifndef GL_SHADER_IMAGE_ACCESS_BARRIER_BIT
#define GL_SHADER_IMAGE_ACCESS_BARRIER_BIT 0x00000020
#endif
#ifndef GL_SHADER_STORAGE_BARRIER_BIT
#define GL_SHADER_STORAGE_BARRIER_BIT 0x00002000
#endif
#ifndef GL_TEXTURE_FETCH_BARRIER_BIT
#define GL_TEXTURE_FETCH_BARRIER_BIT 0x00000008
#endif
#ifndef GL_TEXTURE0
#define GL_TEXTURE0 0x84C0
#endif
#ifndef GL_TEXTURE1
#define GL_TEXTURE1 0x84C1
#endif
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif
#ifndef GL_FRAMEBUFFER
#define GL_FRAMEBUFFER 0x8D40
#endif
#ifndef GL_COLOR_ATTACHMENT0
#define GL_COLOR_ATTACHMENT0 0x8CE0
#endif
#ifndef GL_FRAMEBUFFER_COMPLETE
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#endif

// Shared X-macro OpenGL function lists (reused by gl_loader.h and tools/render_egl.cpp)
#define RT_GL_SHADER_FUNCS(X) \
    X(GLuint, glCreateShader,      (GLenum type)) \
    X(void,   glDeleteShader,      (GLuint shader)) \
    X(void,   glShaderSource,      (GLuint shader, GLsizei count, const GLchar* const* string, const GLint* length)) \
    X(void,   glCompileShader,     (GLuint shader)) \
    X(void,   glGetShaderiv,       (GLuint shader, GLenum pname, GLint* params)) \
    X(void,   glGetShaderInfoLog,  (GLuint shader, GLsizei bufSize, GLsizei* length, GLchar* infoLog)) \
    X(GLuint, glCreateProgram,     (void)) \
    X(void,   glDeleteProgram,     (GLuint program)) \
    X(void,   glAttachShader,      (GLuint program, GLuint shader)) \
    X(void,   glLinkProgram,       (GLuint program)) \
    X(void,   glGetProgramiv,      (GLuint program, GLenum pname, GLint* params)) \
    X(void,   glGetProgramInfoLog, (GLuint program, GLsizei bufSize, GLsizei* length, GLchar* infoLog))

#define RT_GL_COMMON_FUNCS(X) \
    RT_GL_SHADER_FUNCS(X) \
    X(void,   glUseProgram,         (GLuint program)) \
    X(GLint,  glGetUniformLocation, (GLuint program, const GLchar* name)) \
    X(void,   glUniform1i,          (GLint location, GLint v0)) \
    X(void,   glUniform1f,          (GLint location, GLfloat v0)) \
    X(void,   glUniform2f,          (GLint location, GLfloat v0, GLfloat v1)) \
    X(void,   glUniform4f,          (GLint location, GLfloat v0, GLfloat v1, GLfloat v2, GLfloat v3)) \
    X(void,   glActiveTexture,      (GLenum texture)) \
    X(void,   glGenVertexArrays,    (GLsizei n, GLuint* arrays)) \
    X(void,   glDeleteVertexArrays, (GLsizei n, const GLuint* arrays)) \
    X(void,   glBindVertexArray,    (GLuint array))

#define RT_GL_COMPUTE_FUNCS(X) \
    X(void,   glGenBuffers,       (GLsizei n, GLuint* buffers)) \
    X(void,   glDeleteBuffers,    (GLsizei n, const GLuint* buffers)) \
    X(void,   glBindBuffer,       (GLenum target, GLuint buffer)) \
    X(void,   glBindBufferBase,   (GLenum target, GLuint index, GLuint buffer)) \
    X(void,   glBufferData,       (GLenum target, GLsizeiptr size, const void* data, GLenum usage)) \
    X(void,   glBindImageTexture, (GLuint unit, GLuint texture, GLint level, GLboolean layered, GLint layer, GLenum access, GLenum format)) \
    X(void,   glDispatchCompute,  (GLuint num_groups_x, GLuint num_groups_y, GLuint num_groups_z)) \
    X(void,   glMemoryBarrier,    (GLbitfield barriers))

#define RT_GL_FBO_FUNCS(X) \
    X(void,   glGenFramebuffers,        (GLsizei n, GLuint* framebuffers)) \
    X(void,   glDeleteFramebuffers,     (GLsizei n, const GLuint* framebuffers)) \
    X(void,   glBindFramebuffer,        (GLenum target, GLuint framebuffer)) \
    X(void,   glFramebufferTexture2D,   (GLenum target, GLenum attachment, GLenum textarget, GLuint texture, GLint level)) \
    X(GLenum, glCheckFramebufferStatus, (GLenum target))

#define RT_GL_UI_FUNCS(X) \
    X(void,   glBufferSubData,           (GLenum target, GLintptr offset, GLsizeiptr size, const void* data)) \
    X(void,   glEnableVertexAttribArray, (GLuint index)) \
    X(void,   glVertexAttribPointer,     (GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride, const void* pointer))

namespace rt::gl_util {

template <typename GlApi>
[[nodiscard]] inline GLuint compile_shader(const GlApi& gl, GLenum type, std::string_view src, const char* tag) {
    const GLuint shader = gl.glCreateShader(type);
    const char* data = src.data();
    const auto len = static_cast<GLint>(src.size());
    gl.glShaderSource(shader, 1, &data, &len);
    gl.glCompileShader(shader);

    GLint ok = 0;
    gl.glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        GLint log_len = 0;
        gl.glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &log_len);
        std::vector<char> log(static_cast<size_t>(log_len > 1 ? log_len : 1));
        gl.glGetShaderInfoLog(shader, static_cast<GLsizei>(log.size()), nullptr, log.data());
        std::fprintf(stderr, "[%s] Shader compile error:\n%s\n", tag, log.data());
        gl.glDeleteShader(shader);
        return 0;
    }
    return shader;
}

template <typename GlApi>
[[nodiscard]] inline GLuint link_program(const GlApi& gl, GLuint s0, GLuint s1, const char* tag) {
    const GLuint prog = gl.glCreateProgram();
    gl.glAttachShader(prog, s0);
    if (s1) gl.glAttachShader(prog, s1);
    gl.glLinkProgram(prog);

    GLint ok = 0;
    gl.glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        GLint log_len = 0;
        gl.glGetProgramiv(prog, GL_INFO_LOG_LENGTH, &log_len);
        std::vector<char> log(static_cast<size_t>(log_len > 1 ? log_len : 1));
        gl.glGetProgramInfoLog(prog, static_cast<GLsizei>(log.size()), nullptr, log.data());
        std::fprintf(stderr, "[%s] Program link error:\n%s\n", tag, log.data());
        gl.glDeleteProgram(prog);
        return 0;
    }
    return prog;
}

[[nodiscard]] inline GLuint create_rgba8_texture(int width, int height, std::span<const uint8_t> rgba) {
    if (width <= 0 || height <= 0 ||
        rgba.size() < static_cast<size_t>(width) * static_cast<size_t>(height) * 4u) {
        return 0;
    }
    GLuint tex = 0;
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    glBindTexture(GL_TEXTURE_2D, 0);
    return tex;
}

} // namespace rt::gl_util
