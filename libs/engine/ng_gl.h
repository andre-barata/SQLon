/*
  ng_gl.h : custom, self-maintained OpenGL 3.3 core function loader (single header).

  No link-time dependency on opengl32/libGL/EGL: every GL entry point is resolved at
  run-time through one resolver callback from the platform layer (RGFW on Windows/
  desktop, eglGetProcAddress in the headless harness). Adding a GL call = one line
  in NG_GL_LIST; the struct and loader expand from it. Never include <GL/gl.h>: the
  system 1.x typedefs collide with the 3.3 core typedefs here.

  Usage: #define NG_GL_IMPL, include once, then
  ng_gl gl; ng_gl_load(&gl, RGFW_getProcAddress_OpenGL); gl.Clear(...);

  License: zlib/libpng. (c) 2026 André Barata.
*/
#ifndef NG_GL_H
#define NG_GL_H

#include <stdint.h>
#include <stddef.h>

/* ------------------------------------------------------------------ types --- */
typedef uint32_t   ngGLenum;
typedef uint32_t   ngGLuint;
typedef int32_t    ngGLint;
typedef uint32_t   ngGLbitfield;
typedef int32_t    ngGLsizei;
typedef int32_t    ngGLintptr;
typedef int32_t    ngGLsizeiptr;
typedef char       ngGLchar;
typedef float      ngGLfloat;
typedef unsigned char ngGLboolean;

/* ------------------------------------------------------------------ enums --- */
#define NG_GL_FALSE                    0x0000
#define NG_GL_TRUE                     0x0001
#define NG_GL_TRIANGLES                0x0004
#define NG_GL_COLOR_BUFFER_BIT         0x00004000
#define NG_GL_TEXTURE_2D               0x0DE1
#define NG_GL_NEAREST                  0x2600
#define NG_GL_TEXTURE_MIN_FILTER       0x2801
#define NG_GL_TEXTURE_MAG_FILTER       0x2800
#define NG_GL_TEXTURE_WRAP_S           0x2802
#define NG_GL_TEXTURE_WRAP_T           0x2803
#define NG_GL_CLAMP_TO_EDGE            0x812F
#define NG_GL_RGB                      0x1907
#define NG_GL_RGBA                     0x1908
#define NG_GL_RGBA8                    0x8058
#define NG_GL_RED                      0x1903
#define NG_GL_R8                       0x8229
#define NG_GL_RGB8                     0x8051
#define NG_GL_UNSIGNED_BYTE            0x1401
#define NG_GL_FLOAT                    0x1406
#define NG_GL_RENDERER                 0x1F01
#define NG_GL_ARRAY_BUFFER             0x8892
#define NG_GL_DYNAMIC_DRAW             0x88E8
#define NG_GL_FRAGMENT_SHADER          0x8B30
#define NG_GL_VERTEX_SHADER            0x8B31
#define NG_GL_COMPILE_STATUS           0x8B81
#define NG_GL_LINK_STATUS              0x8B82
#define NG_GL_FRAMEBUFFER              0x8D40
#define NG_GL_READ_FRAMEBUFFER         0x8CA8
#define NG_GL_DRAW_FRAMEBUFFER         0x8CA9
#define NG_GL_COLOR_ATTACHMENT0        0x8CE0
#define NG_GL_FRAMEBUFFER_COMPLETE     0x8CD5
#define NG_GL_TEXTURE0                 0x84C0
#define NG_GL_BLEND                    0x0BE2
#define NG_GL_SCISSOR_TEST             0x0C11
#define NG_GL_ZERO                     0x0000
#define NG_GL_ONE                      0x0001
#define NG_GL_SRC_ALPHA                0x0302
#define NG_GL_ONE_MINUS_SRC_ALPHA      0x0303
#define NG_GL_SRC_COLOR                0x0300
#define NG_GL_UNPACK_ALIGNMENT         0x0CF5

/* ------------------------------------------------- function pointer types --- */
typedef void                (*pfn_glEnable)(ngGLenum);
typedef void                (*pfn_glDisable)(ngGLenum);
typedef const unsigned char*(*pfn_glGetString)(ngGLenum);
typedef void                (*pfn_glViewport)(ngGLint, ngGLint, ngGLsizei, ngGLsizei);
typedef void                (*pfn_glScissor)(ngGLint, ngGLint, ngGLsizei, ngGLsizei);
typedef void                (*pfn_glClearColor)(ngGLfloat, ngGLfloat, ngGLfloat, ngGLfloat);
typedef void                (*pfn_glClear)(ngGLbitfield);
typedef void                (*pfn_glBlendFunc)(ngGLenum, ngGLenum);
typedef void                (*pfn_glDrawArrays)(ngGLenum, ngGLint, ngGLsizei);
typedef void                (*pfn_glFinish)(void);
typedef void                (*pfn_glReadPixels)(ngGLint, ngGLint, ngGLsizei, ngGLsizei, ngGLenum, ngGLenum, void*);
typedef void                (*pfn_glPixelStorei)(ngGLenum, ngGLint);
typedef void                (*pfn_glGenBuffers)(ngGLsizei, ngGLuint*);
typedef void                (*pfn_glBindBuffer)(ngGLenum, ngGLuint);
typedef void                (*pfn_glBufferData)(ngGLenum, ngGLsizeiptr, const void*, ngGLenum);
typedef void                (*pfn_glBufferSubData)(ngGLenum, ngGLintptr, ngGLsizeiptr, const void*);
typedef void                (*pfn_glDeleteBuffers)(ngGLsizei, const ngGLuint*);
typedef void                (*pfn_glGenVertexArrays)(ngGLsizei, ngGLuint*);
typedef void                (*pfn_glBindVertexArray)(ngGLuint);
typedef void                (*pfn_glDeleteVertexArrays)(ngGLsizei, const ngGLuint*);
typedef void                (*pfn_glVertexAttribPointer)(ngGLuint, ngGLint, ngGLenum, ngGLboolean, ngGLsizei, const void*);
typedef void                (*pfn_glEnableVertexAttribArray)(ngGLuint);
typedef ngGLuint          (*pfn_glCreateShader)(ngGLenum);
typedef void                (*pfn_glShaderSource)(ngGLuint, ngGLsizei, const ngGLchar* const*, const ngGLint*);
typedef void                (*pfn_glCompileShader)(ngGLuint);
typedef void                (*pfn_glGetShaderiv)(ngGLuint, ngGLenum, ngGLint*);
typedef void                (*pfn_glGetShaderInfoLog)(ngGLuint, ngGLsizei, ngGLsizei*, ngGLchar*);
typedef ngGLuint          (*pfn_glCreateProgram)(void);
typedef void                (*pfn_glAttachShader)(ngGLuint, ngGLuint);
typedef void                (*pfn_glLinkProgram)(ngGLuint);
typedef void                (*pfn_glGetProgramiv)(ngGLuint, ngGLenum, ngGLint*);
typedef void                (*pfn_glGetProgramInfoLog)(ngGLuint, ngGLsizei, ngGLsizei*, ngGLchar*);
typedef void                (*pfn_glUseProgram)(ngGLuint);
typedef void                (*pfn_glDeleteShader)(ngGLuint);
typedef void                (*pfn_glDeleteProgram)(ngGLuint);
typedef ngGLint           (*pfn_glGetUniformLocation)(ngGLuint, const ngGLchar*);
typedef void                (*pfn_glUniform1i)(ngGLint, ngGLint);
typedef void                (*pfn_glUniform1f)(ngGLint, ngGLfloat);
typedef void                (*pfn_glUniform2f)(ngGLint, ngGLfloat, ngGLfloat);
typedef void                (*pfn_glUniform4f)(ngGLint, ngGLfloat, ngGLfloat, ngGLfloat, ngGLfloat);
typedef void                (*pfn_glGenTextures)(ngGLsizei, ngGLuint*);
typedef void                (*pfn_glBindTexture)(ngGLenum, ngGLuint);
typedef void                (*pfn_glDeleteTextures)(ngGLsizei, const ngGLuint*);
typedef void                (*pfn_glTexImage2D)(ngGLenum, ngGLint, ngGLint, ngGLsizei, ngGLsizei, ngGLint, ngGLenum, ngGLenum, const void*);
typedef void                (*pfn_glTexSubImage2D)(ngGLenum, ngGLint, ngGLint, ngGLint, ngGLsizei, ngGLsizei, ngGLenum, ngGLenum, const void*);
typedef void                (*pfn_glTexParameteri)(ngGLenum, ngGLenum, ngGLint);
typedef void                (*pfn_glActiveTexture)(ngGLenum);
typedef void                (*pfn_glGenFramebuffers)(ngGLsizei, ngGLuint*);
typedef void                (*pfn_glBindFramebuffer)(ngGLenum, ngGLuint);
typedef void                (*pfn_glFramebufferTexture2D)(ngGLenum, ngGLenum, ngGLenum, ngGLuint, ngGLint);
typedef ngGLenum          (*pfn_glCheckFramebufferStatus)(ngGLenum);
typedef void                (*pfn_glDeleteFramebuffers)(ngGLsizei, const ngGLuint*);
typedef void                (*pfn_glBlitFramebuffer)(ngGLint, ngGLint, ngGLint, ngGLint,
                                                     ngGLint, ngGLint, ngGLint, ngGLint,
                                                     ngGLbitfield, ngGLenum);

/* The complete list of entry points SQLon uses: adding a GL call = one line here;
   the struct and the loader expand from this list. */
#define NG_GL_LIST(X)                                                   \
    X(GetString,          glGetString,          pfn_glGetString)          \
    X(Enable,             glEnable,             pfn_glEnable)             \
    X(Disable,            glDisable,            pfn_glDisable)            \
    X(Viewport,           glViewport,           pfn_glViewport)           \
    X(Scissor,            glScissor,            pfn_glScissor)            \
    X(ClearColor,         glClearColor,         pfn_glClearColor)         \
    X(Clear,              glClear,              pfn_glClear)              \
    X(BlendFunc,          glBlendFunc,          pfn_glBlendFunc)          \
    X(DrawArrays,         glDrawArrays,         pfn_glDrawArrays)         \
    X(Finish,             glFinish,             pfn_glFinish)             \
    X(ReadPixels,         glReadPixels,         pfn_glReadPixels)         \
    X(PixelStorei,        glPixelStorei,        pfn_glPixelStorei)        \
    X(GenBuffers,         glGenBuffers,         pfn_glGenBuffers)         \
    X(BindBuffer,         glBindBuffer,         pfn_glBindBuffer)         \
    X(BufferData,         glBufferData,         pfn_glBufferData)         \
    X(BufferSubData,      glBufferSubData,      pfn_glBufferSubData)      \
    X(DeleteBuffers,      glDeleteBuffers,      pfn_glDeleteBuffers)      \
    X(GenVertexArrays,    glGenVertexArrays,    pfn_glGenVertexArrays)    \
    X(BindVertexArray,    glBindVertexArray,    pfn_glBindVertexArray)    \
    X(DeleteVertexArrays, glDeleteVertexArrays, pfn_glDeleteVertexArrays) \
    X(VertexAttribPointer,glVertexAttribPointer,pfn_glVertexAttribPointer)\
    X(EnableVertexAttribArray, glEnableVertexAttribArray, pfn_glEnableVertexAttribArray) \
    X(CreateShader,       glCreateShader,       pfn_glCreateShader)       \
    X(ShaderSource,       glShaderSource,       pfn_glShaderSource)       \
    X(CompileShader,      glCompileShader,      pfn_glCompileShader)      \
    X(GetShaderiv,        glGetShaderiv,        pfn_glGetShaderiv)        \
    X(GetShaderInfoLog,   glGetShaderInfoLog,   pfn_glGetShaderInfoLog)   \
    X(CreateProgram,      glCreateProgram,      pfn_glCreateProgram)      \
    X(AttachShader,       glAttachShader,       pfn_glAttachShader)       \
    X(LinkProgram,        glLinkProgram,        pfn_glLinkProgram)        \
    X(GetProgramiv,       glGetProgramiv,       pfn_glGetProgramiv)       \
    X(GetProgramInfoLog,  glGetProgramInfoLog,  pfn_glGetProgramInfoLog)  \
    X(UseProgram,         glUseProgram,         pfn_glUseProgram)         \
    X(DeleteShader,       glDeleteShader,       pfn_glDeleteShader)       \
    X(DeleteProgram,      glDeleteProgram,      pfn_glDeleteProgram)      \
    X(GetUniformLocation, glGetUniformLocation, pfn_glGetUniformLocation) \
    X(Uniform1i,          glUniform1i,          pfn_glUniform1i)          \
    X(Uniform1f,          glUniform1f,          pfn_glUniform1f)          \
    X(Uniform2f,          glUniform2f,          pfn_glUniform2f)          \
    X(Uniform4f,          glUniform4f,          pfn_glUniform4f)          \
    X(GenTextures,        glGenTextures,        pfn_glGenTextures)        \
    X(BindTexture,        glBindTexture,        pfn_glBindTexture)        \
    X(DeleteTextures,     glDeleteTextures,     pfn_glDeleteTextures)     \
    X(TexImage2D,         glTexImage2D,         pfn_glTexImage2D)         \
    X(TexSubImage2D,      glTexSubImage2D,      pfn_glTexSubImage2D)      \
    X(TexParameteri,      glTexParameteri,      pfn_glTexParameteri)      \
    X(ActiveTexture,      glActiveTexture,      pfn_glActiveTexture)      \
    X(GenFramebuffers,    glGenFramebuffers,    pfn_glGenFramebuffers)    \
    X(BindFramebuffer,    glBindFramebuffer,    pfn_glBindFramebuffer)    \
    X(FramebufferTexture2D, glFramebufferTexture2D, pfn_glFramebufferTexture2D) \
    X(CheckFramebufferStatus, glCheckFramebufferStatus, pfn_glCheckFramebufferStatus) \
    X(DeleteFramebuffers, glDeleteFramebuffers, pfn_glDeleteFramebuffers) \
    X(BlitFramebuffer,    glBlitFramebuffer,    pfn_glBlitFramebuffer)

/* ------------------------------------------ loaded function pointer table --- */
typedef struct ng_gl {
#define X(field, cname, type)  type field;
    NG_GL_LIST(X)
#undef X
} ng_gl;

/* resolver: returns a proc address or NULL */
typedef void* (*ng_gl_getproc)(const char* name);

/* Loads every entry point. Returns 0 on success, else the number of missing
   procedures (missing names are reported to stderr when NG_GL_REPORT is on). */
int ng_gl_load(ng_gl* gl, ng_gl_getproc getproc);

#endif /* NG_GL_H */

/* -------------------------------------------------------------- interface --- */
#ifdef NG_GL_IMPL
#ifndef NG_GL_IMPL_DONE
#define NG_GL_IMPL_DONE
#include <stdio.h>

int ng_gl_load(ng_gl* gl, ng_gl_getproc getproc) {
    int missing = 0;
#define X(field, cname, type)                                          \
    gl->field = (type) getproc(#cname);                                \
    if (!gl->field) { fprintf(stderr, "SQLon: GL proc missing: %s\n", #cname); missing++; }
    NG_GL_LIST(X)
#undef X
    return missing;
}
#endif
#endif
