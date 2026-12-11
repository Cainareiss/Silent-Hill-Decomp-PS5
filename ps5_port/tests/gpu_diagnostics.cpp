#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include "../src/ps5_gpu_diag.c"
static std::vector<std::string> notes,operations;
static const char *sdl_error="";
extern "C" {
void ps5_boot_stage(const char*,const char *s){notes.emplace_back(s);}
void ps5_trace_gpu(const char*s,int returned,int,int,int){operations.emplace_back(std::string(s)+(returned?":RETURN":":BEGIN"));}
void ps5_display_effective(int,int,int){}
void SDL_LogSetOutputFunction(SDL_LogOutputFunction,void*){}
void SDL_LogSetAllPriority(SDL_LogPriority){}
void SDL_ClearError(void){sdl_error="";}
const char *SDL_GetError(void){return sdl_error;}
SDL_Window *SDL_GL_GetCurrentWindow(void){return nullptr;}
void SDL_GL_GetDrawableSize(SDL_Window*,int*,int*){}
}
static bool has(const char *s){for(auto &n:notes)if(n.find(s)!=std::string::npos)return true;return false;}
int main(){
    setenv("EGL_PLATFORM","surfaceless",1);
    EGLDisplay display=eglGetDisplay(EGL_DEFAULT_DISPLAY);assert(eglInitialize(display,nullptr,nullptr));assert(eglBindAPI(EGL_OPENGL_API));
    EGLint attrs[]={EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_BIT,EGL_NONE};
    EGLConfig cfg;EGLint n;assert(eglChooseConfig(display,attrs,&cfg,1,&n)&&n==1);
    EGLint ca[]={EGL_CONTEXT_MAJOR_VERSION_KHR,3,EGL_CONTEXT_MINOR_VERSION_KHR,3,EGL_CONTEXT_OPENGL_PROFILE_MASK_KHR,EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT_KHR,EGL_NONE};
    EGLContext ctx=eglCreateContext(display,cfg,EGL_NO_CONTEXT,ca);assert(ctx!=EGL_NO_CONTEXT);
    EGLint pa[]={EGL_WIDTH,16,EGL_HEIGHT,16,EGL_NONE};EGLSurface surface=eglCreatePbufferSurface(display,cfg,pa);assert(surface!=EGL_NO_SURFACE);
    assert(eglMakeCurrent(display,surface,surface,ctx));assert(gladLoadGLLoader((GLADloadproc)eglGetProcAddress));
    ps5_gpu_diag_install();ps5_gpu_diag_install();
    glDrawArrays(GL_TRIANGLES,0,-1); // invalid count: an intentional real GL error
    ps5_gpu_present_begin(1920,1080,1920,1080);
    sdl_error="injected eglSwapBuffers failure";ps5_gpu_present_end();
    assert(has("[GPU-ERRO]") && has("[PRESENT-ERRO]") && has("[GPU-ESTADO]") && has("[VIDEO-REAL]"));
    if(GLAD_GL_KHR_debug)assert(has("[GPU-DRIVER]"));
    assert(operations.size()==4 && operations[0]=="glDrawArrays:BEGIN" && operations[1]=="glDrawArrays:RETURN" && operations[2]=="SDL_GL_SwapWindow:BEGIN" && operations[3]=="SDL_GL_SwapWindow:RETURN");
    puts("GPU diagnostics: real GL error + KHR_debug, swap failure, actual surface and paired call journal passed");
    eglMakeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);eglDestroySurface(display,surface);eglDestroyContext(display,ctx);eglTerminate(display);
}
