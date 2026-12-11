/* Bounded diagnostics: KHR_debug + real EGL/SDL status, no glFinish per draw. */
#include <PsyX/common/glad.h>
#include <SDL.h>
#include <EGL/egl.h>
#include <stdio.h>
#include <string.h>
#include "ps5_gpu_diag.h"
#include "ps5_trace.h"
#include "ps5_boot_trace.h"
#include "ps5_display.h"

static PFNGLDRAWARRAYSPROC draw_arrays;
static PFNGLDRAWELEMENTSPROC draw_elements;
static PFNGLBUFFERDATAPROC buffer_data;
static PFNGLBUFFERSUBDATAPROC buffer_subdata;
static unsigned messages, swaps, errors;
static int rw,rh,pw,ph;
static void APIENTRY traced_arrays(GLenum mode,GLint first,GLsizei count) {
    ps5_trace_gpu("glDrawArrays",0,first,count,0);
    draw_arrays(mode,first,count);
    ps5_trace_gpu("glDrawArrays",1,first,count,0);
}
static void APIENTRY traced_elements(GLenum mode,GLsizei count,GLenum type,const void *idx) {
    ps5_trace_gpu("glDrawElements",0,count,type,0);
    draw_elements(mode,count,type,idx);
    ps5_trace_gpu("glDrawElements",1,count,type,0);
}
static void APIENTRY traced_buffer(GLenum target,GLsizeiptr size,const void *data,GLenum usage) {
    ps5_trace_gpu("glBufferData",0,target,(int)size,0);
    buffer_data(target,size,data,usage);
    ps5_trace_gpu("glBufferData",1,target,(int)size,0);
}
static void APIENTRY traced_subbuffer(GLenum target,GLintptr offset,GLsizeiptr size,const void *data) {
    ps5_trace_gpu("glBufferSubData",0,(int)offset,(int)size,0);
    buffer_subdata(target,offset,size,data);
    ps5_trace_gpu("glBufferSubData",1,(int)offset,(int)size,0);
}
static void APIENTRY driver_message(GLenum source,GLenum type,GLuint id,GLenum severity,
                                    GLsizei length,const GLchar *message,const void *user) {
    (void)source;(void)user;
    if(type!=GL_DEBUG_TYPE_ERROR && severity!=GL_DEBUG_SEVERITY_HIGH && severity!=GL_DEBUG_SEVERITY_MEDIUM) return;
    unsigned n=__atomic_add_fetch(&messages,1,__ATOMIC_RELAXED);
    if(n>128) return;
    char line[512];
    int count=length<0?0:length; if(count>360) count=360;
    snprintf(line,sizeof(line),"[GPU-DRIVER] id=%u type=0x%x severity=0x%x %.*s",id,type,severity,count,message?message:"");
    ps5_boot_stage("a",line);
    if(n==128) ps5_boot_stage("a","[GPU-DRIVER] Limite de 128 mensagens; stdout nativo permanece ativo");
}
static void sdl_message(void *user,int category,SDL_LogPriority priority,const char *message) {
    (void)user;
    char line[512];
    snprintf(line,sizeof(line),"[SDL] categoria=%d nivel=%d %.430s",category,priority,message?message:"");
    ps5_boot_stage("a",line);
}
void ps5_gpu_diag_install(void) {
    if(draw_arrays) return;
    draw_arrays=glad_glDrawArrays;glad_glDrawArrays=traced_arrays;
    draw_elements=glad_glDrawElements;glad_glDrawElements=traced_elements;
    buffer_data=glad_glBufferData;glad_glBufferData=traced_buffer;
    buffer_subdata=glad_glBufferSubData;glad_glBufferSubData=traced_subbuffer;
    SDL_LogSetOutputFunction(sdl_message,NULL);
    SDL_LogSetAllPriority(SDL_LOG_PRIORITY_WARN);
    if(GLAD_GL_KHR_debug && glad_glDebugMessageCallback) {
        glEnable(GL_DEBUG_OUTPUT);
        glDebugMessageCallback(driver_message,NULL);
        ps5_boot_stage("a","[GPU] KHR_debug ativo; erros nativos, chamadas e apresentacao no mesmo boot.log");
    } else ps5_boot_stage("a","[GPU] KHR_debug indisponivel; erros GL por quadro e stdout nativo ativos");
    char line[512];
    snprintf(line,sizeof(line),"[GPU] vendor=%.100s renderer=%.160s version=%.100s",
        (const char*)glGetString(GL_VENDOR),(const char*)glGetString(GL_RENDERER),(const char*)glGetString(GL_VERSION));
    ps5_boot_stage("a",line);
}
static void graphics_state(void) {
    GLint fbo=0,vao=0,vbo=0,program=0,viewport[4]={0},scissor[4]={0};
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&fbo);glGetIntegerv(GL_VERTEX_ARRAY_BINDING,&vao);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING,&vbo);glGetIntegerv(GL_CURRENT_PROGRAM,&program);
    glGetIntegerv(GL_VIEWPORT,viewport);glGetIntegerv(GL_SCISSOR_BOX,scissor);
    GLenum complete=glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER);
    char line[512];
    snprintf(line,sizeof(line),"[GPU-ESTADO] swap=%u fbo=%d status=0x%x vao=%d vbo=%d shader=%d viewport=%d,%d,%d,%d scissor=%d:%d,%d,%d,%d render=%dx%d present=%dx%d",
        swaps,fbo,complete,vao,vbo,program,viewport[0],viewport[1],viewport[2],viewport[3],
        glIsEnabled(GL_SCISSOR_TEST),scissor[0],scissor[1],scissor[2],scissor[3],rw,rh,pw,ph);
    ps5_boot_stage("a",line);
}
void ps5_gpu_present_begin(int render_w,int render_h,int present_w,int present_h) {
    rw=render_w;rh=render_h;pw=present_w;ph=present_h;
    if(swaps==0 || swaps%600==0) graphics_state();
    /* Once per presented frame, never once per triangle or upload chunk. */
    GLenum err=glGetError();
    if(err!=GL_NO_ERROR && errors++<64) {
        char line[128];snprintf(line,sizeof(line),"[GPU-ERRO] antes do swap=%u glGetError=0x%x",swaps,err);
        ps5_boot_stage("a",line);graphics_state();
    }
    SDL_ClearError();
    ps5_trace_gpu("SDL_GL_SwapWindow",0,pw,ph,1);
}
void ps5_gpu_present_end(void) {
    ps5_trace_gpu("SDL_GL_SwapWindow",1,pw,ph,1);
    const char *error=SDL_GetError();
    if(error && *error && errors++<64) {
        char line[512];snprintf(line,sizeof(line),"[PRESENT-ERRO] swap=%u %.430s",swaps,error);
        ps5_boot_stage("a",line);
    }
    if(swaps==0 || swaps%600==0) {
        typedef EGLBoolean (*GetMode)(EGLDisplay,EGLint*,EGLint*,EGLint*);
        GetMode mode=(GetMode)eglGetProcAddress("eglGetDisplayModePS5");
        EGLDisplay display=eglGetCurrentDisplay();EGLSurface surface=eglGetCurrentSurface(EGL_DRAW);
        EGLint ew=0,eh=0,mw=0,mh=0,hz=0;
        int valid=display!=EGL_NO_DISPLAY && surface!=EGL_NO_SURFACE;
        if(valid) valid=eglQuerySurface(display,surface,EGL_WIDTH,&ew) && eglQuerySurface(display,surface,EGL_HEIGHT,&eh);
        int got=mode && mode(display,&mw,&mh,&hz);
        int dw=0,dh=0;
        SDL_Window *window=SDL_GL_GetCurrentWindow();
        if(window) SDL_GL_GetDrawableSize(window,&dw,&dh);
        if(got && valid) ps5_display_effective(ew,eh,hz);
        char line[512];snprintf(line,sizeof(line),"[VIDEO-REAL] render=%dx%d present=%dx%d SDL=%dx%d EGL=%dx%d valido=%d SDK=%dx%d@%d confirmado=%d; nao mede o sinal HDMI",
            rw,rh,pw,ph,dw,dh,ew,eh,valid,mw,mh,hz,got);
        ps5_boot_stage("a",line);
    }
    ++swaps;
}
