#include <stddef.h>
#include <stdio.h>
#include "ps5_boot_trace.h"
#include "ps5_trace.h"
#include "ps5_revision.h"
#include "ps5_startup_screen.h"

/* Override ps5-opengl's weak 128 MiB allocator default. Silent Hill keeps map,
 * audio and texture resources alive across transitions; 1 GiB leaves room for
 * the 4K profiles while the allocator can still fall back to the system heap. */
const size_t ps5_opengl_heap_size = 1024u * 1024u * 1024u;

int sh_game_main(int argc, char** argv);
void ps5_install_assets(void);
int ps5_select_writable_root(void);
extern const char* g_Ps5Root;

int main(int argc, char** argv)
{
    char launch[160];
    int writable = ps5_select_writable_root();
    if (writable) {
        snprintf(launch, sizeof(launch), SH_PS5_BUILD_LABEL " - Log: %sboot.log", g_Ps5Root);
    } else {
        snprintf(launch, sizeof(launch), SH_PS5_BUILD_LABEL " - Falha ao gravar boot.log em /data/SilentHill e /download0");
    }
    /* The small session header is already closed. Notify before any optional
     * diagnostics so a recorder failure cannot hide this milestone. */
    int notification = ps5_notify(launch);
    if (writable) {
        ps5_trace_start();
        if (notification) ps5_trace_problem("notificacao inicial", notification, 0);
        ps5_boot_stage("a", "[BOOT] diagnostico concluido; preparando recursos");
    }
    SH_MARK("instalacao de recursos");
    ps5_install_assets();
    ps5_boot_stage("a", "Assets checked; starting game on title entry thread");
    SH_MARK("entrada do aplicativo");
    int result = sh_game_main(argc, argv);
    ps5_trace_finish("retorno da funcao principal", result);
    return result;
}
