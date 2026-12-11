#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <assert.h>
#include <unistd.h>
#include <sys/stat.h>
static const char *s_configPath="config.cfg";
#include "config_save.inc"
static void check(const char *expected) {
    char data[1024]={0};FILE*f=fopen(s_configPath,"r");assert(f);
    size_t n=fread(data,1,sizeof(data)-1,f);assert(!ferror(f));fclose(f);
    assert(n==strlen(expected) && !strcmp(data,expected));
}
int main(void) {
    char root[]="/tmp/sh-config-XXXXXX";assert(mkdtemp(root));assert(!chdir(root));
    const char *keys[]={"width","height"},*vals[]={"3840","2160"};
    PcConfig_SaveKeyValues(keys,vals,2);check("width = 3840\nheight = 2160\n");
    FILE*f=fopen(s_configPath,"w");fputs("# user comment\nwidth=1920\nwidth=640\nlast=7",f);fclose(f);
    PcConfig_SaveKeyValues(keys,vals,2);
    check("# user comment\nwidth = 3840\nwidth = 3840\nlast=7\nheight = 2160\n");
    unlink(s_configPath);assert(!mkdir(s_configPath,0700));
    int n=-1;char** lines=PcConfig_ReadLines(&n);assert(!lines&&n==0); // EISDIR is not an empty config.
    PcConfig_SaveKeyValues(keys,vals,2);struct stat st;assert(!stat(s_configPath,&st)&&S_ISDIR(st.st_mode));
    rmdir(s_configPath);
    f=fopen(s_configPath,"w");for(int i=0;i<2000;++i)fputs("# untouched line\n",f);fclose(f);
    PcConfig_SaveKeyValues(keys,vals,2);lines=PcConfig_ReadLines(&n);assert(lines&&n==2002);PcConfig_FreeLines(lines,n);
    unlink(s_configPath);chdir("/");rmdir(root);
    puts("config: absent file creation, duplicate keys, comments, no final newline, read failure, 2000 lines passed");
}
