#ifndef SH_PS5_BOOT_TRACE_H
#define SH_PS5_BOOT_TRACE_H

#ifdef __cplusplus
extern "C" {
#endif
void ps5_boot_stage(const char* mode, const char* stage);
#ifdef __cplusplus
}
#endif

/* These startup sites run on the game thread. Log the first visit only. */
#define PS5_BOOT_ONCE(stage) do {               \
    static int reported;                        \
    if (!reported) {                            \
        reported = 1;                           \
        ps5_boot_stage("a", (stage));           \
    }                                           \
} while (0)

#endif
