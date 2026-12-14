/* The optional recorder must not be able to hide entry into the application. */
#include <assert.h>
#include <string.h>
#include "ps5_revision.h"
#define main title_entry
#include "../src/ps5_main.c"
#undef main

const char *g_Ps5Root = "/data/SilentHill/";
static int writable, notified, started, ran;
int ps5_select_writable_root(void) { return writable; }
int ps5_notify(const char *msg) {
    assert(!started && !notified && strstr(msg, SH_PS5_BUILD_LABEL));
    assert(strstr(msg, writable ? "/data/SilentHill/boot.log" : "Falha"));
    notified = 1;
    return -1; /* Even a rejected overlay must not block launch. */
}
void ps5_trace_start(void) { assert(notified); started = 1; }
void ps5_trace_problem(const char *s, int a, int b) { (void)s; (void)b; assert(a == -1); }
void ps5_trace_mark(const char *s, int a, int b) { (void)s; (void)a; (void)b; }
void ps5_boot_stage(const char *m, const char *s) { (void)m; (void)s; }
void ps5_install_assets(void) { assert(notified && started == writable); }
int sh_game_main(int argc, char **argv) { (void)argc; (void)argv; ran++; return 17; }
void ps5_trace_finish(const char *s, int rc) { (void)s; assert(rc == 17); }
int main(void) {
    for (writable = 0; writable <= 1; ++writable) {
        notified = started = 0;
        assert(title_entry(0, NULL) == 17);
    }
    assert(ran == 2);
    return 0;
}
