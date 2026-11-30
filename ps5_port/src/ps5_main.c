#include <pthread.h>
#include <stddef.h>
#include <stdio.h>

/* Override ps5-opengl's weak 128 MiB allocator default. Silent Hill keeps map,
 * audio and texture resources alive across transitions; 1 GiB leaves room for
 * the 4K profiles while the allocator can still fall back to the system heap. */
const size_t ps5_opengl_heap_size = 1024u * 1024u * 1024u;

int sh_game_main(int argc, char** argv);
void ps5_install_assets(void);
void ps5_select_writable_root(void);

void ps5_boot_stage(const char* mode, const char* stage)
{
    FILE* file = fopen("boot.log", mode);
    if (file)
    {
        fprintf(file, "%s\n", stage);
        fclose(file);
    }
}

struct main_args
{
    int argc;
    char** argv;
    int result;
};

static void* thread_entry(void* p)
{
    struct main_args* a = (struct main_args*)p;

    a->result = sh_game_main(a->argc, a->argv);
    return NULL;
}

int main(int argc, char** argv)
{
    struct main_args a;
    pthread_attr_t attr;
    pthread_t thread;

    ps5_select_writable_root();
    ps5_boot_stage("w", "Silent Hill: main entered");
    ps5_install_assets();
    ps5_boot_stage("a", "Assets checked; starting game");

    a.argc = argc;
    a.argv = argv;
    a.result = 0;
    pthread_attr_init(&attr);
    /* The game does not place large map data on the C stack.  A 32 MiB stack
     * leaves ample headroom while avoiding a needless 128 MiB reservation. */
    pthread_attr_setstacksize(&attr, 32u * 1024u * 1024u);
    if (pthread_create(&thread, &attr, thread_entry, &a) != 0)
    {
        pthread_attr_destroy(&attr);
        return sh_game_main(argc, argv);
    }
    pthread_attr_destroy(&attr);
    pthread_join(thread, NULL);
    return a.result;
}
