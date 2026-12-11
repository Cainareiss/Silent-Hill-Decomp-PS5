#include <assert.h>
#include <stdlib.h>
#include <errno.h>
#include "../src/ps5_display.c"
const char *g_Ps5Root;
static char hint[64];
static int fail_write,fail_sync,fail_rename,partial;
int sceKernelOpen(const char*p,int f,unsigned short m){return open(p,f,m);}
ssize_t sceKernelRead(int f,void*b,size_t n){return read(f,b,n);}
ssize_t sceKernelWrite(int f,const void*b,size_t n){return fail_write?-1:write(f,b,partial&&n>2?2:n);}
int sceKernelClose(int f){return close(f);}
int sceKernelFsync(int f){return fail_sync?-1:fsync(f);}
int sceKernelRename(const char*a,const char*b){return fail_rename?-1:rename(a,b);}
int sceKernelUnlink(const char*p){return unlink(p);}
int SDL_PS5SelectedDisplayVersion(void){return 1;}
SDL_bool SDL_SetHintWithPriority(const char*n,const char*v,SDL_HintPriority p){assert(!strcmp(n,"SH_PS5_DISPLAY_MODE"));assert(p==SDL_HINT_OVERRIDE);snprintf(hint,sizeof(hint),"%s",v);return SDL_TRUE;}
void ps5_trace_checkpoint(const char*s,int a,int b){(void)s;(void)a;(void)b;}
int main(void) {
    char root[]="/tmp/sh-display-XXXXXX",path[1024],folder[1024];
    assert(mkdtemp(root));snprintf(folder,sizeof(folder),"%s/",root);g_Ps5Root=folder;
    snprintf(path,sizeof(path),"%sdisplay.cfg",folder);
    int w,h,hz;ps5_display_init(&w,&h,&hz);assert(w==1920&&h==1080&&hz==120);
    assert(!strcmp(hint,"1920x1080@120"));
    for(int i=0;i<6;++i) {
        int before=active;assert(ps5_display_adjust(1));
        assert(active==before && strstr(ps5_display_label(),"Reabrir"));
        int pending=selected;ps5_display_init(&w,&h,&hz);
        assert(active==pending && !strstr(ps5_display_label(),"Reabrir"));
        assert(w==modes[pending].w&&h==modes[pending].h&&hz==modes[pending].hz);
    }
    assert(ps5_display_adjust(-1));ps5_display_init(&w,&h,&hz);assert(hz==60&&w==1920);
    for(int *faults[]={&fail_write,&fail_sync,&fail_rename},i=0;i<3;++i) {
        *faults[i]=1;assert(!ps5_display_adjust(1));assert(!strcmp(ps5_display_label(),"Save_failed"));
        *faults[i]=0;ps5_display_init(&w,&h,&hz);assert(hz==60&&w==1920);
    }
    partial=1;assert(ps5_display_adjust(1));ps5_display_init(&w,&h,&hz);assert(hz==120);
    FILE*f=fopen(path,"w");fputs("9999 9999 144\n",f);fclose(f);
    ps5_display_init(&w,&h,&hz);assert(w==1920&&h==1080&&hz==120);
    unlink(path);rmdir(root);
    puts("display: six modes, restart semantics, reverse cycle, invalid mode, partial writes and failure preservation passed");
}
