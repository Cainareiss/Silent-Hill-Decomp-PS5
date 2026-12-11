#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#include "ps5_trace.h"
const char ps5_trace_build_id[]="0123456789abcdef0123456789abcdef";
static int fail_map,fail_rotate,short_write;
FILE *__real_fopen(const char *p,const char *m) { return fopen(p,m); }
int sceKernelOpen(const char*p,int f,unsigned short m){return open(p,f,m);}
int sceKernelClose(int f){return close(f);}
int sceKernelRename(const char*a,const char*b){return fail_rotate?-1:rename(a,b);}
ssize_t sceKernelWrite(int fd,const void *p,size_t n){return write(fd,p,short_write&&n>7?7:n);}
ssize_t sceKernelPwrite(int fd,const void *p,size_t n,off_t at){return pwrite(fd,p,n,at);}
int sceKernelFsync(int fd){return fsync(fd);}
int sceKernelUsleep(unsigned n){return usleep(n);}
void __real_abort(void){abort();}
void *__real_mmap(void *,size_t,int,int,int,off_t);
void *__wrap_mmap(void *p,size_t n,int prot,int flags,int fd,off_t off) {
    if(fail_map) { errno=ENODEV;return MAP_FAILED; }
    return __real_mmap(p,n,prot,flags,fd,off);
}
static char *read_all(const char *path) {
    FILE*f=fopen(path,"rb");assert(f);fseek(f,0,SEEK_END);long n=ftell(f);rewind(f);
    char*p=malloc(n+1);assert(p);assert(fread(p,1,n,f)==(size_t)n);p[n]=0;fclose(f);return p;
}
static void run(const char *root,int mode) {
    int pipefd[2];assert(pipe(pipefd)==0);pid_t child=fork();assert(child>=0);
    if(!child) {
        close(pipefd[0]);fail_map=mode==3;fail_rotate=mode==4;short_write=mode==5;
        assert(ps5_trace_begin(root));ps5_trace_start();
        puts("STDOUT-DRIVER-SENTINEL");fputs("STDERR-DRIVER-SENTINEL\n",stderr);
        int steps[]={2,0,0};ps5_trace_world(1,2,300,400,500);ps5_trace_frame(11,steps,0,1);
        for(int i=0;i<300;++i) ps5_trace_gpu("test-draw",1,i,i+1,0);
        ps5_trace_gpu("test-swap",0,3840,2160,1);
        if(mode==1) raise(SIGABRT);
        if(mode==2) { assert(write(pipefd[1],"!",1)==1);for(;;) pause(); }
        ps5_trace_gpu("test-swap",1,3840,2160,1);
        ps5_trace_finish("test",0);_exit(0);
    }
    close(pipefd[1]);if(mode==2) {char c;assert(read(pipefd[0],&c,1)==1);kill(child,SIGKILL);}
    close(pipefd[0]);int status;assert(waitpid(child,&status,0)==child);
    if(mode==1 || mode==2) assert(WIFSIGNALED(status) && WTERMSIG(status)==(mode==1?SIGABRT:SIGKILL));
    else assert(WIFEXITED(status) && WEXITSTATUS(status)==0);
    char path[512];snprintf(path,sizeof(path),"%sboot.log",root);char *txt=read_all(path);
    assert(strstr(txt,"STDOUT-DRIVER-SENTINEL") && strstr(txt,"STDERR-DRIVER-SENTINEL"));
    assert(strstr(txt,"[SESSAO]"));
    if(mode==1) assert(strstr(txt,"[CRASH] SIGABRT"));
    if(mode==2) { assert(!strstr(txt,"[CRASH]"));assert(strstr(txt,"op=test-swap result=BEGIN"));assert(!strstr(txt,"[SAIDA]")); }
    if(mode==3) {assert(strstr(txt,"mmap indisponivel"));assert(strstr(txt,"op=test-swap result=RETURN"));assert(!strstr(txt,"op=test-draw"));}
    if(mode==4) assert(strstr(txt,"Sessao anterior mantida acima"));
    if(mode==5) assert(strstr(txt,"[IO] Escrita nativa"));
    snprintf(path,sizeof(path),"%scase%d.log",root,mode);
    FILE *copy=fopen(path,"wb");assert(copy);assert(fwrite(txt,1,strlen(txt),copy)==strlen(txt));fclose(copy);
    free(txt);
}
int main(int argc,char **argv) {
    assert(argc==2);char root[512];snprintf(root,sizeof(root),"%s/",argv[1]);
    for(int mode=0;mode<6;++mode) run(root,mode);
    puts("Recorder: stdout/stderr, SIGABRT, SIGKILL, mmap fallback, failed rotation, partial writes passed");
}
