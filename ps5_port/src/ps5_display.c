/* Select before EGL initialization; never resize a live PS5 drawable. */
#include "ps5_display.h"
#include "ps5_trace.h"
#include <SDL.h>
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>

extern const char *g_Ps5Root;
extern int sceKernelOpen(const char *, int, unsigned short);
extern ssize_t sceKernelRead(int, void *, size_t);
extern ssize_t sceKernelWrite(int, const void *, size_t);
extern int sceKernelClose(int);
extern int sceKernelFsync(int);
extern int sceKernelRename(const char *, const char *);
extern int sceKernelUnlink(const char *);
/* A link requirement: an older, fixed-mode SDL must not silently be shipped. */
extern int SDL_PS5SelectedDisplayVersion(void);

static const struct { int w, h, hz; } modes[] = {
    {1920,1080,60}, {1920,1080,120}, {2560,1440,60},
    {2560,1440,120}, {3840,2160,60}, {3840,2160,120}
};
static int active, selected, save_failed;
static int effective_w,effective_h,effective_hz;

void ps5_display_init(int *width, int *height, int *hz)
{
    char path[1024], buf[64], extra;
    int i, fd, w=0, h=0, rate=0;
    ssize_t size;
    for (i=0; i<6; ++i)
        if (modes[i].w==SH_PS5_DISPLAY_WIDTH && modes[i].h==SH_PS5_DISPLAY_HEIGHT &&
            modes[i].hz==SH_PS5_DISPLAY_FPS) active=i;
    snprintf(path,sizeof(path),"%sdisplay.cfg",g_Ps5Root);
    fd=sceKernelOpen(path,O_RDONLY,0);
    if(fd>=0) {
        size=sceKernelRead(fd,buf,sizeof(buf)-1);
        sceKernelClose(fd);
        if(size>0) {
            buf[size]=0;
            if(sscanf(buf,"%d %d %d %c",&w,&h,&rate,&extra)==3)
                for(i=0;i<6;++i)
                    if(modes[i].w==w && modes[i].h==h && modes[i].hz==rate) active=i;
        }
    }
    selected=active;
    save_failed=0;
    effective_w=effective_h=effective_hz=0;
    *width=modes[active].w; *height=modes[active].h; *hz=modes[active].hz;
    snprintf(buf,sizeof(buf),"%dx%d@%d",*width,*height,*hz);
    SDL_SetHintWithPriority("SH_PS5_DISPLAY_MODE",buf,SDL_HINT_OVERRIDE);
    ps5_trace_checkpoint("video: perfil solicitado (largura, Hz)",*width,*hz);
    ps5_trace_checkpoint("video: SDL com selecao ao iniciar",SDL_PS5SelectedDisplayVersion(),*height);
}

int ps5_display_adjust(int direction)
{
    char path[1024], temp[1040], buf[64];
    int next=(selected+(direction<0?5:1))%6, fd, ok=1;
    size_t done=0, len;
    snprintf(path,sizeof(path),"%sdisplay.cfg",g_Ps5Root);
    snprintf(temp,sizeof(temp),"%s.tmp",path);
    len=(size_t)snprintf(buf,sizeof(buf),"%d %d %d\n",modes[next].w,modes[next].h,modes[next].hz);
    fd=sceKernelOpen(temp,O_WRONLY|O_CREAT|O_TRUNC,0666);
    if(fd<0) ok=0;
    else {
        while(done<len) {
            ssize_t n=sceKernelWrite(fd,buf+done,len-done);
            if(n<=0 || (size_t)n>len-done) { ok=0; break; }
            done+=(size_t)n;
        }
        if(ok && sceKernelFsync(fd)<0) ok=0;
        if(sceKernelClose(fd)<0) ok=0;
        if(ok && sceKernelRename(temp,path)<0) ok=0;
    }
    if(!ok) sceKernelUnlink(temp);
    else selected=next;
    save_failed=!ok;
    ps5_trace_checkpoint("video: selecao salva; reabrir jogo",ok,selected);
    return ok;
}

const char *ps5_display_label(void)
{
    static char label[64];
    if(save_failed) return "Save_failed";
    snprintf(label,sizeof(label),"%dp_%dHz%s",modes[selected].h,modes[selected].hz,
             selected!=active?"_(Reabrir)":"");
    return label;
}

void ps5_display_effective(int width,int height,int hz)
{
    effective_w=width;effective_h=height;effective_hz=hz;
}

const char *ps5_display_status(void)
{
    static char line[128];
    if(effective_w>0 && effective_h>0 && effective_hz>0)
        snprintf(line,sizeof(line),"Ativo:_%dp_%dHz%s",effective_h,effective_hz,
                 selected!=active?"___Feche_e_reabra_para_aplicar":"");
    else snprintf(line,sizeof(line),"Solicitado:_%dp_%dHz___Aguardando_confirmacao",modes[active].h,modes[active].hz);
    return line;
}
