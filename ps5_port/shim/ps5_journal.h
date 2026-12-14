#ifndef SH_PS5_JOURNAL_H
#define SH_PS5_JOURNAL_H
#include <stddef.h>
#include <stdint.h>
enum { SH_JOURNAL_START=16384, SH_JOURNAL_SLOT=512, SH_JOURNAL_COUNT=256,
       SH_JOURNAL_END=SH_JOURNAL_START+SH_JOURNAL_SLOT*SH_JOURNAL_COUNT };
/* Plain text ring in the SAME boot.log. Checksum rejects a torn record.
 * Sole producer: the title/render thread. No signal-handler entry. */
/* Write one complete presentation boundary, using a non-append descriptor.
 * Return zero on any error so the caller can disable just this stream. */
int ps5_journal_record(int fd, const char *text);
#endif
