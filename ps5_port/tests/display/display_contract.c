/* Real upstream SDL2 + actual adapter + EGL boundary double (no GPU).
 * Copyright (C) 2026 BlackBearReloaded; SPDX-License-Identifier: GPL-3.0-or-later */
#include <SDL.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/glcorearb.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "ps5g19_display.h"
static int mode_w, mode_h, mode_hz;

static int display_token, config_token, surface_token, context_token;
#define DISPLAY ((EGLDisplay)&display_token)
#define CONFIG ((EGLConfig)&config_token)
#define SURFACE ((EGLSurface)&surface_token)
#define CONTEXT ((EGLContext)&context_token)
static int initialized, surface_live, context_live, current, swaps, creates, destroys;
static unsigned reads, clears;
static EGLint context_version, context_profile;
static GLfloat color[4];
static const char *failure;
static EGLint error_code;
void (*g42_frame)(void);
void g42_fail(const char *name) { failure = name; }
extern void g42_contract(void);
static int fail(const char *name)
{
    if (!failure || strcmp(name, failure)) return 0;
    failure = NULL; error_code = EGL_BAD_ALLOC; return 1;
}
EGLDisplay eglGetDisplay(EGLNativeDisplayType id)
{ assert(id == EGL_DEFAULT_DISPLAY); return fail("display") ? EGL_NO_DISPLAY : DISPLAY; }
EGLBoolean eglInitialize(EGLDisplay d, EGLint *major, EGLint *minor)
{
    assert(d == DISPLAY && !initialized);
    if (fail("initialize")) return EGL_FALSE;
    initialized = 1;
    if (major) *major = 1;
    if (minor) *minor = 4;
    return EGL_TRUE;
}
EGLBoolean eglTerminate(EGLDisplay d)
{
    assert(d == DISPLAY && initialized && !surface_live && !context_live && !current);
    initialized = 0; return EGL_TRUE;
}
EGLint eglGetError(void) { EGLint e = error_code; error_code = EGL_SUCCESS; return e; }
EGLBoolean eglChooseConfig(EGLDisplay d, const EGLint *a, EGLConfig *c, EGLint size, EGLint *n)
{
    assert(d == DISPLAY && initialized && size == 1);
    assert(a[0] == EGL_SURFACE_TYPE && a[1] == EGL_WINDOW_BIT);
    assert(a[2] == EGL_RENDERABLE_TYPE && a[3] == EGL_OPENGL_BIT);
    if (fail("config")) return EGL_FALSE;
    *c = CONFIG; *n = fail("no-config") ? 0 : 1; return EGL_TRUE;
}
EGLSurface eglCreateWindowSurface(EGLDisplay d, EGLConfig c, EGLNativeWindowType w, const EGLint *a)
{
    assert(d == DISPLAY && c == CONFIG && !w && !a && !surface_live);
    if (fail("surface")) return EGL_NO_SURFACE;
    surface_live = 1; ++creates; return SURFACE;
}
EGLBoolean eglQuerySurface(EGLDisplay d, EGLSurface s, EGLint a, EGLint *v)
{
    assert(d == DISPLAY && s == SURFACE && surface_live);
    if (fail("query")) return EGL_FALSE;
    assert(a == EGL_WIDTH || a == EGL_HEIGHT);
    *v = a == EGL_WIDTH ? mode_w : mode_h;
    if ((a == EGL_WIDTH && fail("width")) || (a == EGL_HEIGHT && fail("height"))) *v -= 1;
    return EGL_TRUE;
}
EGLBoolean eglBindAPI(EGLenum api)
{ assert(api == EGL_OPENGL_API); return !fail("bind"); }
EGLContext eglCreateContext(EGLDisplay d, EGLConfig c, EGLContext share, const EGLint *a)
{
    assert(d == DISPLAY && c == CONFIG && !share && !context_live);
    assert(a[0] == EGL_CONTEXT_MAJOR_VERSION_KHR && a[2] == EGL_CONTEXT_MINOR_VERSION_KHR);
    assert(a[4] == EGL_CONTEXT_OPENGL_PROFILE_MASK_KHR && a[6] == EGL_NONE);
    assert(a[5] == EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT_KHR ||
           a[5] == EGL_CONTEXT_OPENGL_COMPATIBILITY_PROFILE_BIT_KHR);
    if (fail("context")) return EGL_NO_CONTEXT;
    context_version = a[1] * 10 + a[3]; context_profile = a[5];
    context_live = 1; clears = 0; return CONTEXT;
}
EGLBoolean eglMakeCurrent(EGLDisplay d, EGLSurface draw, EGLSurface read, EGLContext c)
{
    assert(d == DISPLAY && initialized);
    if (fail("current")) return EGL_FALSE;
    if (c) assert(c == CONTEXT && context_live && surface_live && draw == SURFACE && read == SURFACE);
    else assert(!draw && !read);
    current = c != EGL_NO_CONTEXT; return EGL_TRUE;
}
EGLBoolean eglDestroyContext(EGLDisplay d, EGLContext c)
{
    assert(d == DISPLAY && c == CONTEXT && context_live);
    if (current) { error_code = EGL_BAD_ACCESS; return EGL_FALSE; }
    context_live = 0; return EGL_TRUE;
}
EGLBoolean eglDestroySurface(EGLDisplay d, EGLSurface s)
{ assert(d == DISPLAY && s == SURFACE && surface_live && !current); surface_live = 0; ++destroys; return EGL_TRUE; }
EGLBoolean eglSwapInterval(EGLDisplay d, EGLint i)
{ assert(d == DISPLAY && current && (i == 0 || i == 1)); return !fail("interval"); }
EGLBoolean eglSwapBuffers(EGLDisplay d, EGLSurface s)
{ assert(d == DISPLAY && s == SURFACE && current); if (fail("swap")) return EGL_FALSE; ++swaps; if (g42_frame) g42_frame(); return EGL_TRUE; }

static void APIENTRY mock_integer(GLenum name, GLint *v)
{ assert(current); *v = name == GL_MAJOR_VERSION ? 3 : name == GL_MINOR_VERSION ? 3 : 0; }
static const GLubyte *APIENTRY mock_string(GLenum name)
{
    (void)name; assert(current);
    if (fail("quit")) { SDL_Event event; SDL_zero(event); event.type = SDL_QUIT; assert(SDL_PushEvent(&event) == 1); }
    return (const GLubyte *)"3.3 host contract double";
}
static void APIENTRY mock_viewport(GLint x, GLint y, GLsizei w, GLsizei h)
{ assert(current && x == 0 && y == 0 && w == PS5_OPENGL_NATIVE_WIDTH && h == PS5_OPENGL_NATIVE_HEIGHT); }
static void APIENTRY mock_color(GLfloat r, GLfloat g, GLfloat b, GLfloat a)
{ assert(current); color[0] = r; color[1] = g; color[2] = b; color[3] = a; }
static void APIENTRY mock_clear(GLbitfield bits)
{ assert(current && bits == GL_COLOR_BUFFER_BIT); ++clears; }
static void APIENTRY mock_read(GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, void *data)
{
    GLubyte *pixel = data;
    assert(current && x == PS5_OPENGL_NATIVE_WIDTH / 2 && y == PS5_OPENGL_NATIVE_HEIGHT / 2 && w == 1 && h == 1);
    assert(format == GL_RGBA && type == GL_UNSIGNED_BYTE && data);
    assert(clears == 1 || clears == 180); ++reads;
    for (unsigned channel = 0; channel < 4; ++channel)
        pixel[channel] = (GLubyte)(color[channel] * 255.0f + 0.5f);
    if (fail("tolerance")) ++pixel[2];
    if ((clears == 1 && fail("pixel0")) || (clears == 180 && fail("pixel179"))) pixel[2] += 2;
}
static GLenum APIENTRY mock_error(void) { assert(current); return GL_NO_ERROR; }
__eglMustCastToProperFunctionPointerType eglGetProcAddress(const char *name)
{
    if (fail("proc")) return NULL;
#define PROC(n, f) if (!strcmp(name, n)) return (__eglMustCastToProperFunctionPointerType)f
    PROC("glGetIntegerv", mock_integer); PROC("glGetString", mock_string);
    PROC("glViewport", mock_viewport); PROC("glClearColor", mock_color);
    PROC("glClear", mock_clear); PROC("glGetError", mock_error);
    PROC("glReadPixels", mock_read);
#undef PROC
    return NULL;
}

static void request(int major, int minor, int profile)
{
    assert(SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, major) == 0);
    assert(SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, minor) == 0);
    assert(SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, profile) == 0);
}
static void attributes(void) { request(3, 3, SDL_GL_CONTEXT_PROFILE_CORE); }
/* The bridge forwards exactly the requested version and profile to EGL. */
static void accepted(SDL_Window *w, int major, int minor, int profile, EGLint egl_profile)
{
    SDL_GLContext c;
    request(major, minor, profile);
    c = SDL_GL_CreateContext(w); assert(c && current);
    assert(context_version == major * 10 + minor && context_profile == egl_profile);
    SDL_GL_DeleteContext(c); assert(!context_live && !current);
}
static void rejected(SDL_Window *w, int major, int minor, int profile)
{
    request(major, minor, profile);
    assert(!SDL_GL_CreateContext(w) && !context_live);
    assert(strstr(SDL_GetError(), "3.3 to 4.6 Core, or Compatibility up to 4.6"));
}
static SDL_Window *window(void)
{ return SDL_CreateWindow("contract", 0, 0, PS5_OPENGL_NATIVE_WIDTH, PS5_OPENGL_NATIVE_HEIGHT, SDL_WINDOW_OPENGL); }
static void clean(void)
{ assert(!initialized && !surface_live && !context_live && !current && creates == destroys); }

static int other_thread(void *data)
{
    assert(SDL_GL_MakeCurrent(data, CONTEXT) < 0);
    return 0;
}

extern int g19_example_main(int argc, char **argv);

EGLBoolean eglSetDisplayModePS5(EGLDisplay d, EGLint w, EGLint h) {
    assert(d==DISPLAY && !initialized && !surface_live);
    mode_w=w; mode_h=h; return EGL_TRUE;
}
EGLBoolean eglSetDisplayRefreshPS5(EGLDisplay d, EGLint hz) {
    assert(d==DISPLAY && !initialized && !surface_live);
    mode_hz=hz; return EGL_TRUE;
}
int main(void) {
    const int sizes[][3]={{1920,1080,60},{1920,1080,120},{2560,1440,60},
        {2560,1440,120},{3840,2160,60},{3840,2160,120}};
    SDL_SetMainReady(); SDL_setenv("SDL_VIDEODRIVER","ps5-g19",1);
    for(int i=0;i<7;++i) {
        char hint[64];
        int w=i<6?sizes[i][0]:SH_PS5_DISPLAY_WIDTH;
        int h=i<6?sizes[i][1]:SH_PS5_DISPLAY_HEIGHT;
        int hz=i<6?sizes[i][2]:SH_PS5_DISPLAY_FPS;
        snprintf(hint,sizeof(hint),"%dx%d@%d",w,h,hz);
        SDL_SetHint("SH_PS5_DISPLAY_MODE",i<6?hint:"bad-mode");
        assert(!SDL_Init(SDL_INIT_VIDEO));
        assert(mode_w==w && mode_h==h && mode_hz==hz);
        SDL_DisplayMode dm;assert(!SDL_GetDesktopDisplayMode(0,&dm));
        assert(dm.w==w&&dm.h==h&&dm.refresh_rate==hz);
        attributes();
        SDL_Window *win=SDL_CreateWindow("profile",0,0,w,h,SDL_WINDOW_OPENGL);
        assert(win);SDL_GLContext ctx=SDL_GL_CreateContext(win);assert(ctx);
        int dw,dh;SDL_GL_GetDrawableSize(win,&dw,&dh);assert(dw==w&&dh==h);
        SDL_SetHint("SH_PS5_DISPLAY_MODE","1920x1080@60");
        SDL_SetWindowSize(win,640,480);SDL_GetWindowSize(win,&dw,&dh);
        assert(dw==w&&dh==h); // No live EGL resize/context destruction.
        SDL_GL_DeleteContext(ctx);SDL_DestroyWindow(win);SDL_Quit();clean();
    }
    puts("SDL/EGL: all six startup modes and invalid hint fallback passed; no live resizing");
}
