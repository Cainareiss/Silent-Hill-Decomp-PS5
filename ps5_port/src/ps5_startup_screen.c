/* SPDX-License-Identifier: GPL-3.0-or-later
 * VideoOut layout and direct-memory setup adapted from ps5-native-app-boilerplate,
 * src/demo_renderer.cpp, Copyright (C) 2026 BlackBearReloaded.
 * The diagnostic is independent of OpenGL, the SDL video driver and disc assets.
 */
#include "ps5_startup_screen.h"
#include "pc_font8x8.h"
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

void ps5_boot_stage(const char* mode, const char* stage);

struct VideoBuffer { void* pixels; void* metadata; void* reserved[2]; };
struct VideoAttribute { uint64_t reserved[10]; };
struct Notification { unsigned char reserved[45]; char message[3075]; };

int sceSystemServiceHideSplashScreen(void);
int sceVideoOutOpen(int user, int bus, int index, const void* param);
int sceVideoOutSetFlipRate(int handle, int rate);
void sceVideoOutSetBufferAttribute2(struct VideoAttribute* attribute, uint64_t format,
    unsigned tiling, unsigned width, unsigned height, uint64_t option,
    unsigned dcc_control, uint64_t dcc_clear_color);
int sceVideoOutRegisterBuffers2(int handle, int set, int start, struct VideoBuffer* buffers,
    int count, struct VideoAttribute* attribute, int category, void* option);
int sceVideoOutSubmitFlip(int handle, int buffer, unsigned mode, int64_t argument);
int sceVideoOutWaitVblank(int handle);
int sceVideoOutGetFlipStatus(int handle, void* status);
size_t sceKernelGetDirectMemorySize(void);
int sceKernelAllocateDirectMemory(int64_t first, int64_t last, size_t length, size_t alignment,
    int memory_type, int64_t* physical);
int sceKernelMapDirectMemory(void** address, size_t length, int protection, int flags,
    int64_t physical, size_t alignment);
int sceKernelSendNotificationRequest(unsigned device, void* request, size_t size, int blocking);
int sceKernelUsleep(unsigned microseconds);

enum { Width = 1920, Height = 1080, FrameBytes = 16 * 1024 * 1024,
       BufferCount = 2, TotalBytes = BufferCount * FrameBytes, Alignment = 2 * 1024 * 1024 };

static size_t pixel_index(unsigned x, unsigned y)
{
    /* A native tiled RGBA8 scanout groups pixels in 128x128 blocks. */
    unsigned offset = ((y << 4) & 0x70u) ^ ((y << 5) & 0xf00u) ^ ((y << 9) & 0x1000u) ^
        ((y << 8) & 0x4000u) ^ ((x << 2) & 0xcu) ^ ((x << 5) & 0x380u) ^
        ((x << 4) & 0x400u) ^ ((x << 6) & 0x800u) ^ ((x << 9) & 0xa000u);
    unsigned block = (y >> 7) * ((Width + 127) >> 7) + (x >> 7);
    return ((size_t)block * 0x10000u + offset) / sizeof(uint32_t);
}

static void line(uint32_t* pixels, unsigned y, unsigned scale, const char* text)
{
    unsigned x = 140;
    for (; *text && x + 8 * scale <= Width; ++text, x += 8 * scale) {
        const unsigned char* glyph = pc_font8x8[(unsigned char)*text & 127];
        for (unsigned row = 0; row < 8; ++row)
            for (unsigned col = 0; col < 8; ++col)
                if (glyph[row] & (1u << col))
                    for (unsigned dy = 0; dy < scale; ++dy)
                        for (unsigned dx = 0; dx < scale; ++dx)
                            pixels[pixel_index(x + col * scale + dx, y + row * scale + dy)] = 0xffffffffu;
    }
}

static void draw(uint32_t* pixels, enum Ps5StartupIssue issue)
{
    memset(pixels, 0, FrameBytes);
    line(pixels, 190, 8, "SILENT HILL");
    if (issue == PS5_STARTUP_NO_DISC) {
        line(pixels, 400, 4, "Imagem do disco nao encontrada.");
        line(pixels, 520, 3, "Copie o arquivo .bin do seu disco para a pasta");
        line(pixels, 585, 3, "gamedata ao lado de eboot.bin e abra o jogo de novo.");
        line(pixels, 650, 3, "Exemplo: gamedata/Silent Hill (USA).bin");
    } else if (issue == PS5_STARTUP_DISC_OPEN_FAILURE) {
        line(pixels, 400, 4, "Falha ao abrir a imagem do disco.");
        line(pixels, 520, 3, "Confira o caminho da BIN em boot.log e se o arquivo");
        line(pixels, 585, 3, "continua acessivel. Depois, abra o jogo de novo.");
    } else {
        line(pixels, 400, 4, "Falha ao iniciar o video do jogo.");
        line(pixels, 520, 3, "Consulte a ultima etapa gravada em boot.log.");
    }
    line(pixels, 850, 3, "Para sair, use Fechar jogo no menu do PS5.");
}

static void log_result(const char* operation, int result)
{
    char text[128];
    snprintf(text, sizeof(text), "Diagnostic VideoOut: %s = 0x%08x", operation, (unsigned)result);
    ps5_boot_stage("a", text);
}

/* The PS5 renderer's VideoOut status record has the submitted flip argument
 * at offset 24. Use its 128-byte buffer, and compare our own unique marker. */
static const int64_t frame_marker = INT64_C(0x53480006);

static void check_flip(int handle)
{
    uint64_t status[16] = {0};
    for (unsigned frame = 0; frame < 8; ++frame) {
        int blank = sceVideoOutWaitVblank(handle);
        if (frame == 0 || blank != 0)
            log_result("wait vblank", blank);
        int result = sceVideoOutGetFlipStatus(handle, status);
        if (result != 0) {
            log_result("flip status unavailable", result);
            return;
        }
        if (status[3] == (uint64_t)frame_marker) {
            ps5_boot_stage("a", "Native diagnostic flip confirmed by VideoOut");
            return;
        }
        if (blank != 0)
            break;
    }
    ps5_boot_stage("a", "Native diagnostic flip unconfirmed; retaining buffers");
}

static void present(enum Ps5StartupIssue issue)
{
    /* VideoOut owns the registration until the shell closes this title. Keep
     * the API descriptors and the mapped scanout memory alive together. */
    static struct VideoAttribute attribute;
    static struct VideoBuffer buffers[BufferCount];
    void* mapped = NULL;
    int64_t physical = 0;

    sceSystemServiceHideSplashScreen();
    int video = sceVideoOutOpen(0xff, 0, 0, NULL);
    if (video < 0) { log_result("open", video); return; }
    size_t pool = sceKernelGetDirectMemorySize();
    if (pool < TotalBytes) { ps5_boot_stage("a", "Diagnostic: insufficient display memory"); return; }
    int result = sceKernelAllocateDirectMemory(0, (int64_t)pool, TotalBytes, Alignment, 3, &physical);
    if (result < 0) { log_result("allocate", result); return; }
    result = sceKernelMapDirectMemory(&mapped, TotalBytes, 0x33, 0, physical, Alignment);
    if (result < 0 || !mapped) { log_result("map", result); return; }

    buffers[0].pixels = mapped;
    buffers[1].pixels = (unsigned char*)mapped + FrameBytes;
    draw(buffers[0].pixels, issue);
    memcpy(buffers[1].pixels, buffers[0].pixels, FrameBytes);
    for (size_t i = 0; i < TotalBytes; i += 64)
        __asm__ volatile("clflush (%0)" : : "r"((char*)mapped + i) : "memory");
    __asm__ volatile("mfence" ::: "memory");

    sceVideoOutSetFlipRate(video, 0);
    sceVideoOutSetBufferAttribute2(&attribute, UINT64_C(0x8000000022000000), 0, Width, Height, 0, 0, 0);
    result = sceVideoOutRegisterBuffers2(video, 0, 0, buffers, BufferCount, &attribute, 0, NULL);
    if (result < 0) { log_result("register buffers", result); return; }
    result = sceVideoOutSubmitFlip(video, 0, 1, frame_marker);
    if (result < 0) { log_result("flip", result); return; }
    ps5_boot_stage("a", "Native diagnostic frame submitted; waiting for vblank");
    check_flip(video);
}

static _Noreturn void wait_for_close(void)
{
    const struct timespec delay = {0, 250000000};
    int use_kernel_sleep = 0;
    int first_wake = 1;
    ps5_boot_stage("a", "Entering diagnostic idle; waiting for Close Game");
    for (;;) {
        if (!use_kernel_sleep) {
            if (nanosleep(&delay, NULL) < 0) {
                int error = errno;
                if (error == EINTR)
                    continue;
                log_result("nanosleep errno", error);
                use_kernel_sleep = 1;
                continue;
            }
        } else {
            int result = sceKernelUsleep(250000);
            if (result != 0) {
                log_result("fallback sleep", result);
                break;
            }
        }
        if (first_wake) {
            ps5_boot_stage("a", "Diagnostic idle: first wake completed; waiting for Close Game");
            first_wake = 0;
        }
    }

    /* Both timers failed. Sleep on a never-signalled condition: the PS menu
     * can still terminate the process. No frame resubmissions are required. */
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    static pthread_cond_t idle = PTHREAD_COND_INITIALIZER;
    ps5_boot_stage("a", "Diagnostic idle: timers unavailable; awaiting Close Game");
    pthread_mutex_lock(&lock);
    for (;;)
        pthread_cond_wait(&idle, &lock);
}

int ps5_notify(const char* message)
{
    struct Notification request = {{0}, {0}};
    snprintf(request.message, sizeof(request.message), "%s", message);
    return sceKernelSendNotificationRequest(0, &request, sizeof(request), 0);
}

_Noreturn void ps5_show_startup_screen(enum Ps5StartupIssue issue)
{
    /* The system overlay can show the reason even if the title's video call
     * never returns or the television stays black during a mode switch. */
    const char* message = "Silent Hill: falha de video. Consulte boot.log e use Fechar jogo no menu do PS5.";
    if (issue == PS5_STARTUP_NO_DISC)
        message = "Silent Hill: coloque seu disco .bin em gamedata ao lado de eboot.bin. Use Fechar jogo no menu do PS5.";
    else if (issue == PS5_STARTUP_DISC_OPEN_FAILURE)
        message = "Silent Hill: falha ao abrir o disco. Confira o caminho da BIN em boot.log.";
    int result = ps5_notify(message);
    log_result("system notification", result);
    ps5_boot_stage("a", "Opening native diagnostic video");
    present(issue);
    wait_for_close();
}
