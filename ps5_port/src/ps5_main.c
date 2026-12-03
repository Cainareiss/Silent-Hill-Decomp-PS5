#include <stddef.h>
#include <stdio.h>
#include <time.h>
#include "ps5_revision.h"
#include "ps5_startup_screen.h"

/* Override ps5-opengl's weak 128 MiB allocator default. Silent Hill keeps map,
 * audio and texture resources alive across transitions; 1 GiB leaves room for
 * the 4K profiles while the allocator can still fall back to the system heap. */
const size_t ps5_opengl_heap_size = 1024u * 1024u * 1024u;

int sh_game_main(int argc, char** argv);
void ps5_install_assets(void);
void ps5_select_writable_root(void);
extern const char* g_Ps5Root;

void ps5_boot_stage(const char* mode, const char* stage)
{
    FILE* file = fopen("boot.log", mode);
    if (file)
    {
        fprintf(file, "%s\n", stage);
        fclose(file);
    }
}

int main(int argc, char** argv)
{
    char launch[160];
    ps5_select_writable_root();
    ps5_boot_stage("w", SH_PS5_BUILD_LABEL ": main entered");
    snprintf(launch, sizeof(launch), "Launch time=%lld log=%sboot.log",
             (long long)time(NULL), g_Ps5Root);
    ps5_boot_stage("a", launch);
    snprintf(launch, sizeof(launch), SH_PS5_BUILD_LABEL " - Log: %sboot.log", g_Ps5Root);
    ps5_notify(launch);
    ps5_install_assets();
    ps5_boot_stage("a", "Assets checked; starting game on title entry thread");
    return sh_game_main(argc, argv);
}
