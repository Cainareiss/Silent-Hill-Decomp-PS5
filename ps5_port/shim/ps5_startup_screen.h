#ifndef SH_PS5_STARTUP_SCREEN_H
#define SH_PS5_STARTUP_SCREEN_H

enum Ps5StartupIssue {
    PS5_STARTUP_NO_DISC,
    PS5_STARTUP_RENDERER_FAILURE,
    PS5_STARTUP_DISC_OPEN_FAILURE
};

int ps5_notify(const char* message);

/* Keeps the diagnostic visible until the user closes the title in the PS menu. */
_Noreturn void ps5_show_startup_screen(enum Ps5StartupIssue issue);

#endif
