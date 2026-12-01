/* Tests for vk/: make -C tests vk  (needs a Vulkan driver; the windowed part needs a display or
   SDL's offscreen driver with Vulkan). VK_TEST_DIR: where cache files go (default ../work/tests). */
#define _GNU_SOURCE
#define VK_NO_PROTOTYPES
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#include "../vk/ant_vk.h"

static int fails, vk_errors;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static void logline(const char *s)
{
    printf("  | %s\n", s);
    if (strstr(s, "vulkan ERROR"))
        vk_errors++;
}

static char dir[512];
static void path(char *out, size_t n, const char *name) { snprintf(out, n, "%s/%s", dir, name); }

static void fits(void)
{
    VkPhysicalDeviceProperties p = {0};
    p.vendorID = 0x1002, p.deviceID = 0x150e;
    memset(p.pipelineCacheUUID, 7, VK_UUID_SIZE);
    uint8_t h[64] = {0};
    uint32_t v[4] = {32, VK_PIPELINE_CACHE_HEADER_VERSION_ONE, 0x1002, 0x150e};
    memcpy(h, v, 16);
    memset(h + 16, 7, VK_UUID_SIZE);
    CHECK(ant_vk_cache_fits(h, sizeof h, &p));
    CHECK(!ant_vk_cache_fits(h, 20, &p));          /* too short */
    h[20] ^= 1;
    CHECK(!ant_vk_cache_fits(h, sizeof h, &p));    /* another driver */
    h[20] ^= 1;
    p.deviceID++;
    CHECK(!ant_vk_cache_fits(h, sizeof h, &p));    /* another device */
}

static void cache(const AntVk *vk)
{
    char file[600];
    path(file, sizeof file, "sub/dir/cache.bin");
    unlink(file);
    AntVkCache *c = ant_vk_cache_open(vk->device, &vk->props, file, NULL);
    CHECK(c && ant_vk_cache_handle(c) && ant_vk_cache_loaded(c) == 0);
    CHECK(ant_vk_cache_save(c));                   /* folders made, header written */
    ant_vk_cache_close(c, 0);
    c = ant_vk_cache_open(vk->device, &vk->props, file, NULL);
    CHECK(c && ant_vk_cache_loaded(c) >= 32);      /* this device's: taken */
    ant_vk_cache_close(c, 0);
    /* another device's (UUID changed): starts empty */
    FILE *f = fopen(file, "r+b");
    CHECK(f != NULL);
    if (f) { fseek(f, 20, SEEK_SET); fputc(0x5a, f); fclose(f); }
    c = ant_vk_cache_open(vk->device, &vk->props, file, NULL);
    CHECK(c && ant_vk_cache_loaded(c) == 0);
    /* two copies of a game saving at once, many times: the file is always a whole cache */
    pid_t kid = fork();
    if (kid == 0) {
        for (int i = 0; i < 200; i++) ant_vk_cache_save(c);
        _exit(0);
    }
    int torn = 0;
    for (int i = 0; i < 200; i++) {
        ant_vk_cache_save(c);
        FILE *g = fopen(file, "rb");
        uint8_t buf[4096];
        size_t n = g ? fread(buf, 1, sizeof buf, g) : 0;
        if (g) fclose(g);
        torn += !ant_vk_cache_fits(buf, n, &vk->props);
    }
    int st = 0;
    waitpid(kid, &st, 0);
    CHECK(torn == 0);
    ant_vk_cache_close(c, 1);
    char leftover[700];
    snprintf(leftover, sizeof leftover, "%s.%ld.new", file, (long)getpid());
    CHECK(access(leftover, F_OK) != 0);            /* no temporary left behind */
}

static AntVkDesc desc(SDL_Window *w)
{
    static VkPhysicalDeviceVulkan13Features f13 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    static VkPhysicalDeviceFeatures2 f2 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &f13};
    f13.synchronization2 = VK_TRUE;
    static const char *const opt[] = {VK_KHR_SWAPCHAIN_MUTABLE_FORMAT_EXTENSION_NAME, "VK_NOT_A_REAL_extension"};
    AntVkDesc d = {0};
    d.app_name = "anttools-vk-test";
    d.window = w;
    d.validation = 1;
    d.env_prefix = "ANTTOOLS";
    d.features = &f2;
    d.optional_ext = opt;
    d.optional_ext_count = 2;
    return d;
}

static void headless(void)
{
    AntVkDesc d = desc(NULL);
    AntVk vk;
    if (!ant_vk_init(&d, &vk)) {
        printf("FAIL: no Vulkan device headless\n");
        fails++;
        return;
    }
    CHECK(vk.device && vk.queue && !vk.surface && vk.gipa);
    CHECK(!ant_vk_has_ext("VK_NOT_A_REAL_extension"));
    CHECK(ant_vk_swapchain(1, 0, 0) == 0 && ant_vk_present(UINT32_MAX) == 0);   /* headless: none */
    cache(&vk);
    ant_vk_shutdown();
    AntVk again;
    CHECK(ant_vk_init(&d, &again) && again.device);   /* up again after a shutdown */
    ant_vk_shutdown();
}

/* a few frames: each swapchain image cleared and presented, then a resize */
#define DEV_FNS(X) X(CreateCommandPool) X(DestroyCommandPool) X(AllocateCommandBuffers) X(BeginCommandBuffer) \
    X(EndCommandBuffer) X(CmdPipelineBarrier2) X(CmdClearColorImage) X(QueueSubmit2) X(CreateFence) X(DestroyFence) \
    X(WaitForFences) X(ResetFences) X(CreateSemaphore) X(DestroySemaphore) X(ResetCommandBuffer) X(DeviceWaitIdle)
#define DEF(n) static PFN_vk##n v##n;
DEV_FNS(DEF)
#undef DEF

static void barrier(VkCommandBuffer cb, VkImage im, VkImageLayout from, VkImageLayout to)
{
    VkImageMemoryBarrier2 b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2, NULL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
        VK_ACCESS_2_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT,
        from, to, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, im, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    VkDependencyInfo di = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO, NULL, 0, 0, NULL, 0, NULL, 1, &b};
    vCmdPipelineBarrier2(cb, &di);
}

static int frames(const AntVk *vk, VkCommandBuffer cb, VkFence fence, VkSemaphore acq, int n)
{
    int shown = 0;
    for (int i = 0; i < n; i++) {
        uint32_t idx;
        if (!ant_vk_acquire(acq, &idx)) {
            ant_vk_present(UINT32_MAX);
            continue;
        }
        const AntVkSwapchain *s = ant_vk_sc();
        vResetCommandBuffer(cb, 0);
        VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, NULL, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, NULL};
        vBeginCommandBuffer(cb, &bi);
        barrier(cb, s->images[idx], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkClearColorValue col = {{0.1f * (float)(i % 10), 0.3f, 0.6f, 1}};
        VkImageSubresourceRange r = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vCmdClearColorImage(cb, s->images[idx], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &col, 1, &r);
        barrier(cb, s->images[idx], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
        vEndCommandBuffer(cb);
        VkSemaphoreSubmitInfo wait = {VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO, NULL, acq, 0, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0};
        VkSemaphoreSubmitInfo sig = {VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO, NULL, s->ready[idx], 0, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0};
        VkCommandBufferSubmitInfo cbi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, NULL, cb, 0};
        VkSubmitInfo2 si = {VK_STRUCTURE_TYPE_SUBMIT_INFO_2, NULL, 0, 1, &wait, 1, &cbi, 1, &sig};
        vQueueSubmit2(vk->queue, 1, &si, fence);
        vWaitForFences(vk->device, 1, &fence, VK_TRUE, UINT64_MAX);
        vResetFences(vk->device, 1, &fence);
        ant_vk_present(idx);
        shown++;
    }
    vDeviceWaitIdle(vk->device);
    return shown;
}

static void windowed(void)
{
    if (!SDL_Init(SDL_INIT_VIDEO)) {              /* no display: SDL's offscreen driver (Vulkan through VK_EXT_headless_surface) */
        printf("no display (%s): trying SDL's offscreen driver\n", SDL_GetError());
        SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
        if (!SDL_Init(SDL_INIT_VIDEO)) {
            printf("skip: no SDL video (%s)\n", SDL_GetError());
            return;
        }
    }
    printf("SDL video driver: %s\n", SDL_GetCurrentVideoDriver());
    SDL_Window *w = SDL_CreateWindow("anttools vk test", 640, 360, SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE);
    if (!w) {
        printf("skip: no Vulkan window (%s)\n", SDL_GetError());
        SDL_Quit();
        return;
    }
    AntVkDesc d = desc(w);
    AntVk vk;
    if (!ant_vk_init(&d, &vk)) {
        printf("FAIL: no Vulkan device with a window\n");
        fails++;
        SDL_DestroyWindow(w);
        SDL_Quit();
        return;
    }
    CHECK(vk.surface != VK_NULL_HANDLE);
    PFN_vkGetDeviceProcAddr gdpa = (PFN_vkGetDeviceProcAddr)vk.gipa(vk.instance, "vkGetDeviceProcAddr");
#define LOAD(n) v##n = (PFN_vk##n)gdpa(vk.device, "vk" #n);
    DEV_FNS(LOAD)
#undef LOAD
    CHECK(ant_vk_swapchain(1, 0, 1));
    const AntVkSwapchain *s = ant_vk_sc();
    printf("swapchain %ux%u, %u images, srgb views %s\n", s->width, s->height, s->count, s->srgb_format ? "yes" : "no");
    CHECK(s->swapchain && s->count >= 2 && s->views[0]);
    VkCommandPoolCreateInfo pi = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, NULL, VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, vk.queue_family};
    VkCommandPool pool;
    vCreateCommandPool(vk.device, &pi, NULL, &pool);
    VkCommandBufferAllocateInfo ai = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, NULL, pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
    VkCommandBuffer cb;
    vAllocateCommandBuffers(vk.device, &ai, &cb);
    VkFenceCreateInfo fi = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, NULL, 0};
    VkFence fence;
    vCreateFence(vk.device, &fi, NULL, &fence);
    VkSemaphoreCreateInfo si = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, NULL, 0};
    VkSemaphore acq;
    vCreateSemaphore(vk.device, &si, NULL, &acq);
    CHECK(frames(&vk, cb, fence, acq, 20) >= 15);
    unsigned gen = s->generation;
    SDL_SetWindowSize(w, 800, 450);               /* a resize: made again at a present */
    SDL_SyncWindow(w);
    SDL_PumpEvents();
    int shown = frames(&vk, cb, fence, acq, 20);
    int pw = 0, ph = 0;
    SDL_GetWindowSizeInPixels(w, &pw, &ph);
    printf("after resize: window %dx%d, swapchain %ux%u, generation %u -> %u, %d frames shown\n", pw, ph,
           s->width, s->height, gen, s->generation, shown);
    if (pw != 640 || ph != 360) {                 /* (a window manager may refuse a size) */
        CHECK(s->generation != gen && s->width == (uint32_t)pw && s->height == (uint32_t)ph);
    }
    CHECK(shown >= 15);
    /* the present modes: FIFO is FIFO; mailbox-else-FIFO never tears (no immediate) */
    CHECK(ant_vk_swapchain(ANT_VK_FIFO, 0, 0) && s->mode == VK_PRESENT_MODE_FIFO_KHR);
    CHECK(ant_vk_swapchain(ANT_VK_MAILBOX_ELSE_FIFO, 0, 0) &&
          (s->mode == VK_PRESENT_MODE_MAILBOX_KHR || s->mode == VK_PRESENT_MODE_FIFO_KHR));
    printf("mailbox-else-FIFO chose present mode %d\n", s->mode);
    CHECK(frames(&vk, cb, fence, acq, 5) >= 4);
    CHECK(ant_vk_swapchain(ANT_VK_LOWEST_LATENCY, 0, 0));
    printf("lowest latency chose present mode %d\n", s->mode);
    CHECK(frames(&vk, cb, fence, acq, 5) >= 4);
    vDestroySemaphore(vk.device, acq, NULL);
    vDestroyFence(vk.device, fence, NULL);
    vDestroyCommandPool(vk.device, pool, NULL);
    ant_vk_shutdown();
    SDL_DestroyWindow(w);
    SDL_Quit();
}

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    ant_vk_log(logline);
    const char *e = getenv("VK_TEST_DIR");
    snprintf(dir, sizeof dir, "%s", e && *e ? e : "../work/tests");
    fits();
    headless();
    windowed();
    CHECK(vk_errors == 0);
    printf("%s (%d failed, %d validation errors)\n", fails ? "FAIL" : "ok", fails, vk_errors);
    return fails != 0;
}
