#ifndef SH_PS5_JOURNAL_H
#define SH_PS5_JOURNAL_H
#include <stddef.h>
#include <stdint.h>
enum { SH_JOURNAL_START=16384, SH_JOURNAL_SLOT=512, SH_JOURNAL_COUNT=256,
       SH_JOURNAL_END=SH_JOURNAL_START+SH_JOURNAL_SLOT*SH_JOURNAL_COUNT };
/* Plain text ring in the SAME boot.log. Checksum rejects a torn record.
 * Sole producer: the title/render thread. No signal-handler entry. */
int ps5_journal_open(int fd);
void ps5_journal_record(const char *text, int critical);
int ps5_journal_sync(void);
void ps5_journal_close(void);
#endif
