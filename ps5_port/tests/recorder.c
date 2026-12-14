#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ps5_journal.h"
#include "ps5_revision.h"
#include <sys/wait.h>
#include <unistd.h>
#include "ps5_trace.h"
const char ps5_trace_build_id[]="0123456789abcdef0123456789abcdef";
static int scenario,fail_rotate,short_write,writes;
FILE *__real_fopen(const char *p,const char *m) { return fopen(p,m); }
int sceKernelOpen(const char*p,int f,unsigned short m){assert((f & O_ACCMODE)==O_WRONLY);return open(p,f,m);}
int sceKernelClose(int f){return close(f);}
int sceKernelRename(const char*a,const char*b){return fail_rotate?-1:rename(a,b);}
ssize_t sceKernelWrite(int fd,const void *p,size_t n){
    if (scenario==6 && n>SH_JOURNAL_SLOT) return -1;
    return write(fd,p,short_write&&n>7?7:n);
}
ssize_t sceKernelPwrite(int fd,const void *p,size_t n,off_t at){
    if (at >= SH_JOURNAL_START) {
        ++writes;
        if (scenario==3) return -1;
        if (scenario==5 && n>47) n=47;
    } else if (scenario==7) return -1;
    return pwrite(fd,p,n,at);
}
int sceKernelFsync(int fd){return fsync(fd);}
int sceKernelUsleep(unsigned n){return usleep(n);}
void __real_abort(void){abort();}
static char *read_all(const char *path) {
    FILE*f=fopen(path,"rb");assert(f);fseek(f,0,SEEK_END);long n=ftell(f);rewind(f);
    char*p=malloc(n+1);assert(p);assert(fread(p,1,n,f)==(size_t)n);p[n]=0;fclose(f);return p;
}
static void run(const char *root,int mode) {
    int pipefd[2];assert(pipe(pipefd)==0);pid_t child=fork();assert(child>=0);
    if(!child) {
        close(pipefd[0]);scenario=mode;fail_rotate=mode==4;short_write=mode==5;
        assert(ps5_trace_begin(root));ps5_trace_start();
        /* A separate SDK driver log must remain untouched. */
        assert(fcntl(STDOUT_FILENO,F_GETFD)>=0 && fcntl(STDERR_FILENO,F_GETFD)>=0);
        int steps[]={2,0,0};ps5_trace_world(1,2,300,400,500);ps5_trace_frame(11,steps,0,1);
        for(int i=0;i<300;++i) ps5_trace_gpu("test-draw",1,i,i+1,0);
        assert(!writes);
        for(int i=0;i<300;++i) ps5_trace_gpu("previous-swap",i%2,i,i+1,1);
        ps5_trace_gpu("test-swap",0,3840,2160,1);
        if(mode==1) raise(SIGABRT);
        if(mode==2) { assert(write(pipefd[1],"!",1)==1);for(;;) pause(); }
        ps5_trace_gpu("test-swap",1,3840,2160,1);
        if(mode==3) assert(writes==1);
        if(mode==4 || mode==6) assert(!writes);
        ps5_trace_finish("test",0);_exit(0);
    }
    close(pipefd[1]);if(mode==2) {char c;assert(read(pipefd[0],&c,1)==1);kill(child,SIGKILL);}
    close(pipefd[0]);int status;assert(waitpid(child,&status,0)==child);
    if(mode==1 || mode==2) assert(WIFSIGNALED(status) && WTERMSIG(status)==(mode==1?SIGABRT:SIGKILL));
    else assert(WIFEXITED(status) && WEXITSTATUS(status)==0);
    char path[512];snprintf(path,sizeof(path),"%sboot.log",root);char *txt=read_all(path);
    assert(!strncmp(txt,SH_PS5_BUILD_LABEL ": main entered\n",strlen(SH_PS5_BUILD_LABEL ": main entered\n")));
    assert(!strstr(txt,"op=test-draw"));
    assert(strstr(txt,"[SESSAO]"));
    if(mode==1) assert(strstr(txt,"[CRASH] SIGABRT"));
    if(mode==2) { assert(!strstr(txt,"[CRASH]"));assert(strstr(txt,"op=test-swap result=BEGIN"));assert(!strstr(txt,"[SAIDA]")); }
    if(mode==3) {assert(strstr(txt,"Falha de escrita"));assert(strstr(txt,"[SAIDA]"));}
    if(mode==4) assert(strstr(txt,"Sessao anterior mantida acima"));
    if(mode==5 || mode==7) assert(strstr(txt,"op=test-swap result=RETURN"));
    if(mode==6) assert(strstr(txt,"Reserva incompleta") && strstr(txt,"[SAIDA]"));
    if(mode==7) assert(strstr(txt,"Amostra periodica indisponivel"));
    snprintf(path,sizeof(path),"%scase%d.log",root,mode);
    FILE *copy=fopen(path,"wb");assert(copy);assert(fwrite(txt,1,strlen(txt),copy)==strlen(txt));fclose(copy);
    free(txt);
}
int main(int argc,char **argv) {
    assert(argc==2);char root[512];snprintf(root,sizeof(root),"%s/",argv[1]);
    for(int mode=0;mode<8;++mode) run(root,mode);
    puts("Recorder: SIGABRT, SIGKILL, rotation, short writes, failed reservation, journal and sample failures passed");
}
