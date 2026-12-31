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
#include <GL/glx.h>
#endif

#include <cstddef>
#include <cstdint>
#include <cstdio>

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
#ifndef GL_WRITE_ONLY
#define GL_WRITE_ONLY 0x88B9
#endif
#ifndef GL_SHADER_IMAGE_ACCESS_BARRIER_BIT
#define GL_SHADER_IMAGE_ACCESS_BARRIER_BIT 0x00000020
#endif
#ifndef GL_TEXTURE_FETCH_BARRIER_BIT
#define GL_TEXTURE_FETCH_BARRIER_BIT 0x00000008
#endif
#ifndef GL_TEXTURE0
#define GL_TEXTURE0 0x84C0
#endif
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif

// X-macro list of all OpenGL 4.3 functions required by gfx_gl.cpp
#define RT_GL_FUNCTIONS(X) \
    X(void,     glGenBuffers,             (GLsizei n, GLuint* buffers)) \
    X(void,     glDeleteBuffers,          (GLsizei n, const GLuint* buffers)) \
    X(void,     glBindBuffer,             (GLenum target, GLuint buffer)) \
    X(void,     glBindBufferBase,         (GLenum target, GLuint index, GLuint buffer)) \
    X(void,     glBufferData,             (GLenum target, GLsizeiptr size, const void* data, GLenum usage)) \
    X(void,     glBufferSubData,          (GLenum target, GLintptr offset, GLsizeiptr size, const void* data)) \
    X(void,     glGenVertexArrays,        (GLsizei n, GLuint* arrays)) \
    X(void,     glDeleteVertexArrays,     (GLsizei n, const GLuint* arrays)) \
    X(void,     glBindVertexArray,        (GLuint array)) \
    X(void,     glEnableVertexAttribArray,(GLuint index)) \
    X(void,     glVertexAttribPointer,    (GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride, const void* pointer)) \
    X(GLuint,   glCreateShader,           (GLenum type)) \
    X(void,     glDeleteShader,           (GLuint shader)) \
    X(void,     glShaderSource,           (GLuint shader, GLsizei count, const GLchar* const* string, const GLint* length)) \
    X(void,     glCompileShader,          (GLuint shader)) \
    X(void,     glGetShaderiv,            (GLuint shader, GLenum pname, GLint* params)) \
    X(void,     glGetShaderInfoLog,       (GLuint shader, GLsizei bufSize, GLsizei* length, GLchar* infoLog)) \
    X(GLuint,   glCreateProgram,          (void)) \
    X(void,     glDeleteProgram,          (GLuint program)) \
    X(void,     glAttachShader,           (GLuint program, GLuint shader)) \
    X(void,     glLinkProgram,            (GLuint program)) \
    X(void,     glGetProgramiv,           (GLuint program, GLenum pname, GLint* params)) \
    X(void,     glGetProgramInfoLog,      (GLuint program, GLsizei bufSize, GLsizei* length, GLchar* infoLog)) \
    X(void,     glUseProgram,             (GLuint program)) \
    X(GLint,    glGetUniformLocation,     (GLuint program, const GLchar* name)) \
    X(void,     glUniform1i,              (GLint location, GLint v0)) \
    X(void,     glUniform1f,              (GLint location, GLfloat v0)) \
    X(void,     glUniform2f,              (GLint location, GLfloat v0, GLfloat v1)) \
    X(void,     glUniform4f,              (GLint location, GLfloat v0, GLfloat v1, GLfloat v2, GLfloat v3)) \
    X(void,     glActiveTexture,          (GLenum texture)) \
    X(void,     glBindImageTexture,       (GLuint unit, GLuint texture, GLint level, GLboolean layered, GLint layer, GLenum access, GLenum format)) \
    X(void,     glDispatchCompute,        (GLuint num_groups_x, GLuint num_groups_y, GLuint num_groups_z)) \
    X(void,     glMemoryBarrier,          (GLbitfield barriers))

namespace rt_gl {

#define RT_GL_DECLARE_PFN(ret, name, args) \
    typedef ret (APIENTRY *PFN_##name) args; \
    extern PFN_##name name;

RT_GL_FUNCTIONS(RT_GL_DECLARE_PFN)
#undef RT_GL_DECLARE_PFN

[[nodiscard]] bool load_functions() noexcept;

} // namespace rt_gl
