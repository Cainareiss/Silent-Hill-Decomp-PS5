/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "ps5_journal.h"
#include <sys/mman.h>
#include <sys/types.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

extern ssize_t sceKernelPwrite(int, const void *, size_t, off_t);
static char *mapping;
static int journal_fd=-1;
static unsigned sequence;

int ps5_journal_open(int fd)
{
    journal_fd=fd;
    sequence=0;
    void *p=mmap(NULL,SH_JOURNAL_END,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
    mapping=p==MAP_FAILED?NULL:p;
    /* The title/sample lengths need not align to 512. Every slot must start
     * on a text line even before the ring has wrapped for the first time. */
    if(mapping) {
        mapping[SH_JOURNAL_START-1]='\n';
        memset(mapping+SH_JOURNAL_START,' ',SH_JOURNAL_END-SH_JOURNAL_START);
        for(int i=0;i<SH_JOURNAL_COUNT;++i)
            mapping[SH_JOURNAL_START+(i+1)*SH_JOURNAL_SLOT-1]='\n';
    } else {
        char blank[SH_JOURNAL_SLOT];memset(blank,' ',sizeof(blank));blank[sizeof(blank)-1]='\n';
        sceKernelPwrite(fd,"\n",1,SH_JOURNAL_START-1);
        for(int i=0;i<SH_JOURNAL_COUNT;++i)
            sceKernelPwrite(fd,blank,sizeof(blank),SH_JOURNAL_START+i*SH_JOURNAL_SLOT);
    }
    return mapping?1:0;
}

void ps5_journal_record(const char *text, int critical)
{
    if(journal_fd<0 || (!mapping && !critical)) return;
    char row[SH_JOURNAL_SLOT], body[448];
    unsigned seq=++sequence;
    snprintf(body,sizeof(body),"seq=%u %s end=%u",seq,text,seq);
    uint32_t crc=2166136261u;
    for(const unsigned char *p=(const unsigned char*)body;*p;++p) crc=(crc^*p)*16777619u;
    memset(row,' ',sizeof(row));
    int n=snprintf(row,sizeof(row),"[CAIXA %08x] %s",crc,body);
    if(n<0 || n>=(int)sizeof(row)) return;
    row[n]=' ';
    row[sizeof(row)-1]='\n';
    size_t offset=SH_JOURNAL_START+(seq%SH_JOURNAL_COUNT)*SH_JOURNAL_SLOT;
    if(mapping) {
        /* Invalid prefix first, publish it last. A checksum also detects
         * mixed old/new payload after kill or an FTP read during update. */
        memcpy(mapping+offset,"[WAIT ",6);
        __atomic_thread_fence(__ATOMIC_RELEASE);
        memcpy(mapping+offset+16,row+16,sizeof(row)-16);
        __atomic_thread_fence(__ATOMIC_RELEASE);
        memcpy(mapping+offset,row,16);
    } else {
        /* If file mapping is unavailable, retain only frame/swap boundaries.
         * Never turn thousands of GL calls into thousands of disk syscalls. */
        size_t done=0;
        while(done<sizeof(row)) {
            ssize_t n=sceKernelPwrite(journal_fd,row+done,sizeof(row)-done,offset+done);
            if(n<=0 || (size_t)n>sizeof(row)-done) break;
            done+=(size_t)n;
        }
    }
}

int ps5_journal_sync(void)
{
    return mapping?msync(mapping,SH_JOURNAL_END,MS_ASYNC):0;
}

void ps5_journal_close(void)
{
    if(mapping) { msync(mapping,SH_JOURNAL_END,MS_SYNC);munmap(mapping,SH_JOURNAL_END); }
    mapping=NULL;
    journal_fd=-1;
}
