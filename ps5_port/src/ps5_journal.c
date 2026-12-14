/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "ps5_journal.h"
#include <sys/types.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

extern ssize_t sceKernelPwrite(int, const void *, size_t, off_t);

int ps5_journal_record(int fd, const char *text)
{
    static unsigned sequence;
    if (fd < 0) return 0;
    char row[SH_JOURNAL_SLOT], body[448];
    unsigned seq=++sequence;
    int length=snprintf(body,sizeof(body),"seq=%u %s end=%u",seq,text,seq);
    if (length < 0 || (size_t)length >= sizeof(body)) return 0;
    uint32_t crc=2166136261u;
    for(const unsigned char *p=(const unsigned char*)body;*p;++p) crc=(crc^*p)*16777619u;
    memset(row,' ',sizeof(row));
    int n=snprintf(row,sizeof(row),"[CAIXA %08x] %s",crc,body);
    if(n<0 || n>=(int)sizeof(row)) return 0;
    row[n]=' ';
    row[sizeof(row)-1]='\n';
    size_t offset=SH_JOURNAL_START+(seq%SH_JOURNAL_COUNT)*SH_JOURNAL_SLOT;
    size_t done=0;
    while (done < sizeof(row)) {
        ssize_t sent=sceKernelPwrite(fd,row+done,sizeof(row)-done,offset+done);
        if (sent<=0 || (size_t)sent>sizeof(row)-done) return 0;
        done+=(size_t)sent;
    }
    return 1;
}
