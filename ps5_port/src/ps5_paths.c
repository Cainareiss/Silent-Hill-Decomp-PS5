#include <dirent.h>
#include <stdlib.h>
#include <errno.h>
#include "sh_log.h"
#include "ps5_trace.h"
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const char k_DataRoot[] = "/data/SilentHill/";
static const char k_DownloadRoot[] = "/download0/";
const char* g_Ps5Root = k_DataRoot;
/* The shipped assets (pc_port/assets) travel inside the title folder. */
static const char* const k_Ps5AssetRoot = "/app0/assets/";

FILE* __real_fopen(const char* path, const char* mode);
int __real_open(const char* path, int flags, ...);
int __real_stat(const char* path, struct stat* st);
int __real_lstat(const char* path, struct stat* st);
int __real_access(const char* path, int mode);
DIR* __real_opendir(const char* path);
struct dirent* __real_readdir(DIR* dir);
int __real_closedir(DIR* dir);
int __real_mkdir(const char* path, mode_t mode);
int __real_remove(const char* path);
int __real_unlink(const char* path);
int __real_rmdir(const char* path);
int __real_rename(const char* from, const char* to);

/* Prefer the existing installation when writable. The shell's ordinary writable
 * mount also supports a title which can only read its packaged disc. */
int ps5_select_writable_root(void)
{
    __real_mkdir("/data/SilentHill", 0777);
    if (ps5_trace_begin(k_DataRoot))
        return 1;
    g_Ps5Root = k_DownloadRoot;
    return ps5_trace_begin(k_DownloadRoot);
}

static const char* fix(const char* path, char* buf, size_t size)
{
    if (!path || path[0] == '/')
        return path;
    while (path[0] == '.' && path[1] == '/')
        path += 2;
    snprintf(buf, size, "%s%s", g_Ps5Root, path);
    return buf;
}

/* The active writable copy wins. Preserve overrides and saves from an older
 * installation when the current mount is different. */
static const char* other_root(void)
{
    return g_Ps5Root == k_DataRoot ? k_DownloadRoot : k_DataRoot;
}

static const char* find_file(const char* root, const char* relative, char* buf, size_t size)
{
    struct stat st;
    int n = snprintf(buf, size, "%s%s", root, relative);
    return n >= 0 && (size_t)n < size && __real_stat(buf, &st) == 0 ? buf : NULL;
}

static const char* fix_ro(const char* path, char* buf, size_t size)
{
    if (!path || path[0] == '/')
        return path;
    while (path[0] == '.' && path[1] == '/')
        path += 2;
    if (find_file(g_Ps5Root, path, buf, size) ||
        find_file(other_root(), path, buf, size) ||
        find_file(k_Ps5AssetRoot, path, buf, size))
        return buf;
    return fix(path, buf, size);
}

/* PsyCross owns the POSIX open/read/write/close/rename symbols for PS1
 * memory cards. Asset staging must use kernel file handles throughout. */
extern int sceKernelOpen(const char*, int, unsigned short);
extern ssize_t sceKernelRead(int, void*, size_t);
extern ssize_t sceKernelWrite(int, const void*, size_t);
extern int sceKernelClose(int);
extern int sceKernelFsync(int);
extern int sceKernelRename(const char*, const char*);

/* Stage copies under a unique sibling name. Publish only complete, synced
 * copies; never truncate a user's existing asset or memory card. */
static int copy_missing(const char* src, const char* dst)
{
    static pthread_mutex_t publish_lock = PTHREAD_MUTEX_INITIALIZER;
    static unsigned serial;
    char tmp[1040], block[16384];
    struct stat st;
    ssize_t got = -1;
    int out = -1, ok = 0;
    if (__real_lstat(dst, &st) == 0) return 1;
    if (errno != ENOENT) return 0;
    int in = sceKernelOpen(src, O_RDONLY, 0);
    if (in < 0) return 0;
    for (int attempt = 0; attempt < 8 && out < 0; ++attempt)
    {
        unsigned id = __atomic_add_fetch(&serial, 1, __ATOMIC_RELAXED);
        int n = snprintf(tmp, sizeof(tmp), "%s.sh-%ld-%u", dst, (long)getpid(), id);
        if (n < 0 || (size_t)n >= sizeof(tmp)) break;
        out = sceKernelOpen(tmp, O_WRONLY | O_CREAT | O_EXCL, 0600);
    }
    if (out >= 0)
    {
        while ((got = sceKernelRead(in, block, sizeof(block))) > 0)
        {
            if ((size_t)got > sizeof(block)) break;
            ssize_t pos = 0;
            while (pos < got)
            {
                ssize_t written = sceKernelWrite(out, block + pos, (size_t)(got - pos));
                if (written <= 0 || written > got - pos) break;
                pos += written;
            }
            if (pos != got) break;
        }
        ok = got == 0 && sceKernelFsync(out) == 0;
        if (sceKernelClose(out) != 0) ok = 0;
        if (ok && link(tmp, dst) != 0)
        {
            /* Some title mounts deny hard links. Serialize the fallback and
             * preserve a destination that appeared while the copy ran. */
            pthread_mutex_lock(&publish_lock);
            ok = __real_lstat(dst, &st) == 0;
            if (!ok && errno == ENOENT) ok = sceKernelRename(tmp, dst) == 0;
            pthread_mutex_unlock(&publish_lock);
        }
        __real_unlink(tmp);
    }
    sceKernelClose(in);
    return ok;
}

/* Memory-card writes open an existing card with rb+. Materialize its prior
 * contents in the writable mount before the first such update. */
static int prepare_update(const char* relative, const char* dst)
{
    struct stat st;
    char old[1024];
    if (!relative || relative[0] == '/' || __real_lstat(dst, &st) == 0 || errno != ENOENT)
        return 1;
    while (relative[0] == '.' && relative[1] == '/')
        relative += 2;
    return !find_file(other_root(), relative, old, sizeof(old)) || copy_missing(old, dst);
}

#define FIX(p) char p##_buf[1024]; p = fix(p, p##_buf, sizeof(p##_buf))
#define FIX_RO(p) char p##_buf[1024]; p = fix_ro(p, p##_buf, sizeof(p##_buf))

FILE* __wrap_fopen(const char* path, const char* mode)
{
    if (mode && mode[0] == 'r' && !strchr(mode, '+'))
    {
        FIX_RO(path);
        return __real_fopen(path, mode);
    }
    const char* relative = path;
    FIX(path);
    if (mode && (mode[0] == 'a' || mode[0] == 'r') && !prepare_update(relative, path))
        return NULL;
    return __real_fopen(path, mode);
}

int __wrap_open(const char* path, int flags, ...)
{
    mode_t mode = 0;

    if ((flags & O_ACCMODE) == O_RDONLY && !(flags & O_CREAT))
    {
        FIX_RO(path);
        return __real_open(path, flags, mode);
    }
    const char* relative = path;
    FIX(path);
    if (!(flags & (O_TRUNC | O_EXCL)) && !prepare_update(relative, path))
        return -1;
    if (flags & O_CREAT)
    {
        va_list ap;
        va_start(ap, flags);
        mode = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    return __real_open(path, flags, mode);
}

int __wrap_stat(const char* path, struct stat* st)
{
    FIX_RO(path);
    return __real_stat(path, st);
}

int __wrap_lstat(const char* path, struct stat* st)
{
    FIX_RO(path);
    return __real_lstat(path, st);
}

int __wrap_access(const char* path, int mode)
{
    if (mode & W_OK)
    {
        FIX(path);
        return __real_access(path, mode);
    }
    FIX_RO(path);
    return __real_access(path, mode);
}

/* The libc opendir goes through the raw getdirentries system call, which the sandbox refuses
 * (EPERM) even for ordinary folders under /data. The kernel library's own calls are allowed,
 * so directories are listed through those. */
int sceKernelOpen(const char* path, int flags, unsigned short mode);
int sceKernelClose(int fd);
int sceKernelGetdents(int fd, char* buf, int nbytes);

typedef struct Ps5Dir
{
    DIR* real; /* set when the libc opendir worked (an unlocked process) */
    int fd;
    int len;
    int pos;
    int size_idx;
    char buf[8192] __attribute__((aligned(16)));
} Ps5Dir;

/* The kernel refuses a read buffer size it dislikes with EINVAL, so smaller ones are tried. */
static const int k_Ps5DentSizes[] = { 8192, 4096, 2048, 1024, 512 };
#define PS5_EINVAL ((int)0x80020016)

DIR* __wrap_opendir(const char* path)
{
    Ps5Dir* d;
    int     fd;

    FIX_RO(path);
    {
        DIR* real = __real_opendir(path);

        if (real)
        {
            d = (Ps5Dir*)calloc(1, sizeof(Ps5Dir));
            if (!d)
            {
                __real_closedir(real);
                errno = ENOMEM;
                return NULL;
            }
            d->real = real;
            d->fd = -1;
            return (DIR*)d;
        }
    }
    fd = sceKernelOpen(path, O_RDONLY | O_DIRECTORY, 0);
    {
        static int s_logged = 0;
        if (s_logged < 12)
        {
            s_logged++;
            SH_DBG("[PATHS] opendir %s -> %s (%d)", path, fd >= 0 ? "ok" : "FAIL", fd);
        }
    }
    if (fd < 0)
    {
        errno = ENOENT;
        return NULL;
    }
    d = (Ps5Dir*)calloc(1, sizeof(Ps5Dir));
    if (!d)
    {
        sceKernelClose(fd);
        errno = ENOMEM;
        return NULL;
    }
    d->fd = fd;
    return (DIR*)d;
}

struct dirent* __wrap_readdir(DIR* dir)
{
    Ps5Dir* d = (Ps5Dir*)dir;

    if (!d)
        return NULL;
    if (d->real)
        return __real_readdir(d->real);
    for (;;)
    {
        struct dirent* e;

        if (d->pos >= d->len)
        {
            int n = -1;

            while (d->size_idx < (int)(sizeof(k_Ps5DentSizes) / sizeof(k_Ps5DentSizes[0])))
            {
                n = sceKernelGetdents(d->fd, d->buf, k_Ps5DentSizes[d->size_idx]);
                {
                    static int s_logged = 0;
                    if (s_logged < 8)
                    {
                        s_logged++;
                        SH_DBG("[PATHS] getdents fd %d size %d -> 0x%x", d->fd, k_Ps5DentSizes[d->size_idx], (unsigned)n);
                    }
                }
                if (n != PS5_EINVAL)
                    break;
                d->size_idx++;
            }
            if (n <= 0)
                return NULL;
            d->len = n;
            d->pos = 0;
        }
        e = (struct dirent*)(d->buf + d->pos);
        if (e->d_reclen == 0)
            return NULL;
        d->pos += e->d_reclen;
        if (e->d_fileno != 0)
            return e;
    }
}

int __wrap_closedir(DIR* dir)
{
    Ps5Dir* d = (Ps5Dir*)dir;

    if (!d)
        return -1;
    if (d->real)
        __real_closedir(d->real);
    else
        sceKernelClose(d->fd);
    free(d);
    return 0;
}

int __wrap_mkdir(const char* path, mode_t mode)
{
    FIX(path);
    return __real_mkdir(path, mode);
}

int __wrap_remove(const char* path)
{
    FIX(path);
    return __real_remove(path);
}

int __wrap_unlink(const char* path)
{
    FIX(path);
    return __real_unlink(path);
}

int __wrap_rmdir(const char* path)
{
    FIX(path);
    return __real_rmdir(path);
}

int __wrap_rename(const char* from, const char* to)
{
    char to_buf[1024];
    FIX(from);
    to = fix(to, to_buf, sizeof(to_buf));
    return __real_rename(from, to);
}

/* Some mounts permit reading a known /app0 file but refuse directory
 * enumeration. Materialize the packaged manifest into the writable root so
 * the engine can discover languages and other shipped resources. */
void ps5_install_assets(void)
{
    char  line[512];
    FILE* manifest;

    if (__real_access(g_Ps5Root, W_OK) != 0)
        return;
    manifest = __real_fopen("/app0/assets/manifest.txt", "r");
    if (!manifest)
        return;

    while (fgets(line, sizeof(line), manifest))
    {
        char        src[640], legacy[640], dst[640];
        struct stat st;
        size_t      len = strlen(line);
        char*       slash;

        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
            line[--len] = '\0';
        if (len == 0 || line[0] == '/' || strstr(line, ".."))
            continue;

        snprintf(src, sizeof(src), "%s%s", k_Ps5AssetRoot, line);
        snprintf(dst, sizeof(dst), "%s%s", g_Ps5Root, line);
        if (__real_stat(dst, &st) == 0)
            continue;

        for (slash = strchr(dst + strlen(g_Ps5Root), '/'); slash; slash = strchr(slash + 1, '/'))
        {
            *slash = '\0';
            __real_mkdir(dst, 0777);
            *slash = '/';
        }

        /* A previous installation may contain the user's modified edition
         * of a shipped file. Keep that version when populating this mount. */
        const char* prior = find_file(other_root(), line, legacy, sizeof(legacy));
        copy_missing(prior ? prior : src, dst);
    }
    fclose(manifest);
}

char* __wrap_getcwd(char* buf, size_t size)
{
    size_t len = strlen(g_Ps5Root);

    if (!buf || size <= len)
        return NULL;
    memcpy(buf, g_Ps5Root, len + 1);
    if (len > 1)
        buf[len - 1] = '\0';
    return buf;
}
