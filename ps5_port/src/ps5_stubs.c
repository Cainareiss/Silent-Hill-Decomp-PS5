#include <stddef.h>

int Pc_Ra_PreviewFirst(void) { return 0; }

int Pc_Ra_Why(const char* filter)
{
    (void)filter;
    return 0;
}

/* The console's system language, as the code of the language pack that fits it, or NULL when
 * the game should keep following the disc (English, or a language the game has no text for).
 * Ids are SCE_SYSTEM_PARAM_LANG_*; Spain and Latin America share Spanish, and so on. */
int sceSystemServiceParamGetInt(int id, int* value);

int g_Ps5SystemLangId = -1;

const char* ps5_system_language_code(void)
{
    int lang = -1;

    if (sceSystemServiceParamGetInt(1, &lang) != 0)
        return NULL;
    g_Ps5SystemLangId = lang;
    switch (lang)
    {
    case 0:  return "ja";
    case 2:  case 22: return "fr"; /* French, Canadian French */
    case 3:  case 20: return "es"; /* Spanish, Latin American Spanish */
    case 4:  return "de";
    case 5:  return "it";
    case 7:  case 17: return "pt"; /* Portuguese, Brazilian Portuguese */
    case 8:  return "ru";
    case 10: case 11: return "zh"; /* Traditional, Simplified Chinese */
    case 16: return "pl";
    case 18: return "en_pal";      /* UK English */
    default: return NULL;          /* US English and everything else: the disc's own */
    }
}

/* libc++abi treats this as an optional weak platform hook. The native-title
 * linker cannot leave weak imports unresolved, so retain the destructors in
 * the process-wide atexit list when the public SDK has no TLS-specific hook. */
int __cxa_atexit(void (*destructor)(void*), void* object, void* dso_handle);

int __cxa_thread_atexit_impl(void (*destructor)(void*), void* object, void* dso_handle)
{
    return __cxa_atexit(destructor, object, dso_handle);
}

/* FreeBSD libc++ exposes these loader hooks as optional weak imports. Native
 * PS5 titles do not use the host's dlopen ABI; gameplay plugins are disabled
 * on this target, so a null result is the correct unsupported-path behavior. */
void* __dlopen(const char* path, int mode)
{
    (void)path;
    (void)mode;
    return NULL;
}

int __dlclose(void* handle)
{
    (void)handle;
    return 0;
}

char* __dlerror(void)
{
    return NULL;
}

void* __dlsym(void* handle, const char* symbol)
{
    (void)handle;
    (void)symbol;
    return NULL;
}

int __dladdr(const void* address, void* info)
{
    (void)address;
    (void)info;
    return 0;
}

/* Optional diagnostics/elevation hooks referenced weakly by public libraries.
 * The port has its own elevation path, and failure is preferable to pretending
 * that an arbitrary remote process mapping was changed. */
int kernel_mprotect(int pid, long address, size_t size, int protection)
{
    (void)pid;
    (void)address;
    (void)size;
    (void)protection;
    return -1;
}

int sceKernelDebugOutText(int channel, const char* text)
{
    (void)channel;
    (void)text;
    return 0;
}
