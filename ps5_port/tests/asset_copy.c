// Native handle substitution makes PS1 symbol collisions observable on a host.
#include <assert.h>
#include <sys/stat.h>
#include <unistd.h>
static int deny_links, fail_read, fail_write, fail_sync, partial_write;
static int test_link(const char*,const char*);
#define link test_link
#include "../src/ps5_paths.c"
#undef link
int __real_lstat(const char*p,struct stat*s){return lstat(p,s);}
int __real_unlink(const char*p){return unlink(p);}
int __real_open(const char*p,int f,...){(void)p;(void)f;assert(!"PS1 open was called");return -1;}
int __real_rename(const char*a,const char*b){(void)a;(void)b;assert(!"PS1 rename was called");return -1;}
int sceKernelOpen(const char*p,int f,unsigned short m){return open(p,f,m);}
ssize_t sceKernelRead(int f,void*b,size_t n){return fail_read?-1:read(f,b,n);}
ssize_t sceKernelWrite(int f,const void*b,size_t n){return fail_write?-1:write(f,b,partial_write && n>3?3:n);}
int sceKernelClose(int f){return close(f);}
int sceKernelFsync(int f){return fail_sync?-1:fsync(f);}
int sceKernelRename(const char*a,const char*b){return rename(a,b);}
static int test_link(const char*a,const char*b){if(deny_links){errno=EPERM;return -1;}return link(a,b);}
static void check_file(const char*p,const char*text){char b[80]={0};FILE*f=fopen(p,"rb");assert(f);assert(fread(b,1,sizeof(b),f)==strlen(text));fclose(f);assert(!strcmp(b,text));}
int main(void){
    char root[]="/tmp/sh-assets-XXXXXX";assert(mkdtemp(root));assert(!chdir(root));
    FILE*f=fopen("source","wb");assert(f);fputs("A complete font atlas fixture",f);fclose(f);
    assert(copy_missing("source","dest"));check_file("dest","A complete font atlas fixture");
    f=fopen("dest","wb");fputs("user override",f);fclose(f);
    assert(copy_missing("source","dest"));check_file("dest","user override");unlink("dest");
    deny_links=partial_write=1;
    assert(copy_missing("source","dest"));check_file("dest","A complete font atlas fixture");unlink("dest");
    fail_read=1;assert(!copy_missing("source","dest"));fail_read=0;
    fail_write=1;assert(!copy_missing("source","dest"));fail_write=0;
    fail_sync=1;assert(!copy_missing("source","dest"));fail_sync=0;
    assert(!copy_missing("absent","dest"));assert(access("dest",F_OK));
    DIR*d=opendir(".");struct dirent*e;int count=0;while((e=readdir(d)))if(e->d_name[0]!='.'){assert(!strcmp(e->d_name,"source"));++count;}closedir(d);assert(count==1);
    unlink("source");assert(!chdir("/"));assert(!rmdir(root));
    puts("asset copy: native IO, partial writes, existing overrides and failure cleanup passed");
}
