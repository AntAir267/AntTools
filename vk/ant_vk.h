/* AntTools Vulkan: the parts every toolkit writes the same way.
 *
 *   ant_vk.c        bring-up: the loader (SDL's, or libvulkan itself when headless), the instance
 *                   (the window's surface extensions, the validation layer on request), a device
 *                   (scored, or picked by name), its queue, and the swapchain: made again on resize,
 *                   on out-of-date or suboptimal, and kept quiet while the surface is lost.
 *   ant_vk_cache.c  the pipeline cache on disk: used only when it is this device's and driver's,
 *                   saved through a temporary file with fsync and rename, so a crash or two copies
 *                   of the game at once never leave a broken cache. Usable alone, with any device.
 *
 * What stays the toolkit's: features and extensions it needs (it passes them in), memory, frames
 * in flight, render passes, pipelines and what it draws. The core calls Vulkan through its own
 * function table, so a toolkit can link libvulkan, use SDL's loader or load its own pointers
 * (ant_vk_gipa): the handles are the same.
 *
 * Lessons kept (AntiStatic's runtime/vk9/vk_core.c, with its [verified] notes):
 *   - Wayland reports no resize: the window's pixel size is compared at every present.
 *   - A minimised window (0x0) keeps its swapchain.
 *   - A surface that answers no formats (the compositor gone) is not presented to, and is tried
 *     again every 30th frame, instead of making a swapchain of an undefined format.
 *   - The image is acquired with a 250 ms limit (NVIDIA's Wayland driver once never returned).
 *   - Saving the cache asks for room to spare (pipelines added between the size and the data).
 * From AntiStatic (vk_core.c), AntStation (psp/runtime/vk.c, runtime/video.c, ps1/runtime/video.c,
 * ps1/runtime/gpu_vk.c), Ant2DS (runtime/vk.c) and AntBox (nv2a_vk_core.c). Unlicense. */
#pragma once
#include <vulkan/vulkan.h>   /* (with or without prototypes: the toolkit's choice; ant_vk's .c files use none) */
#include <stddef.h>
#include <stdint.h>

void ant_vk_log(void (*fn)(const char *line));          /* where it logs ("vulkan: ..."); default stderr */

/* ------------------------------------------------------------------ bring-up */
typedef struct SDL_Window SDL_Window;

typedef struct {
    const char *app_name;                /* the game, for drivers' profiles */
    uint32_t api_version;                /* the lowest Vulkan the toolkit needs (default 1.3) */
    SDL_Window *window;                  /* NULL: headless (no surface, no swapchain) */
    int validation;                      /* the Khronos validation layer, if installed; also
                                            <env_prefix>_VK_VALIDATE=1 */
    const char *env_prefix;              /* e.g. "MCLR": MCLR_VK_VALIDATE, MCLR_VK_DEVICE (a name part) */
    const char *const *instance_ext;     /* more instance extensions, all required */
    uint32_t instance_ext_count;
    const char *const *device_ext;       /* required device extensions (the swapchain's is added) */
    uint32_t device_ext_count;
    const char *const *optional_ext;     /* enabled where the device has them: ant_vk_has_ext says */
    uint32_t optional_ext_count;
    /* the features to enable: a VkPhysicalDeviceFeatures2 chain the toolkit filled (NULL: none).
       The device must have every feature set in it, or it isn't picked. */
    const VkPhysicalDeviceFeatures2 *features;
    /* the toolkit's own say on a device (0: not this one), after the checks above */
    int (*accept)(VkPhysicalDevice phys, void *ctx);
    void *accept_ctx;
} AntVkDesc;

typedef struct {
    PFN_vkGetInstanceProcAddr gipa;      /* to load the toolkit's own pointers, if it wants */
    VkInstance instance;
    VkPhysicalDevice phys;
    VkDevice device;
    VkQueue queue;                       /* graphics, and presents when there is a window */
    uint32_t queue_family;
    VkSurfaceKHR surface;                /* VK_NULL_HANDLE headless */
    VkPhysicalDeviceProperties props;
    VkPhysicalDeviceMemoryProperties mem;
    int validation;                      /* the layer is on */
} AntVk;

/* 0 and a logged reason if there is no usable device */
int ant_vk_init(const AntVkDesc *desc, AntVk *out);
int ant_vk_has_ext(const char *name);                    /* an optional extension was enabled */
void ant_vk_shutdown(void);                              /* waits idle, destroys what ant_vk made */

/* ------------------------------------------------------------------ the swapchain */
typedef struct {
    VkSwapchainKHR swapchain;            /* VK_NULL_HANDLE: nothing to present to right now */
    VkFormat format;                     /* B8G8R8A8_UNORM where offered */
    VkFormat srgb_format;                /* the sRGB twin when views_srgb exist, else UNDEFINED */
    VkColorSpaceKHR color_space;
    VkPresentModeKHR mode;
    uint32_t width, height, count;
    VkImage images[8];
    VkImageView views[8];
    VkImageView views_srgb[8];           /* (want_srgb and the device lets the images have both) */
    VkSemaphore ready[8];                /* per image: signal it when the image is drawn, present waits */
    int readable;                        /* the images allow TRANSFER_SRC (screenshots) */
    unsigned generation;                 /* bumps each time it is made again */
} AntVkSwapchain;

/* present: how frames reach the screen (FIFO is always there, so every choice falls back to it)
     ANT_VK_LOWEST_LATENCY (0)     mailbox, else immediate (may tear), else FIFO
     ANT_VK_FIFO (1)               FIFO: vsync
     ANT_VK_MAILBOX_ELSE_FIFO (2)  mailbox, else FIFO: never tears, low latency where it can
   usage: more image usage (COLOR_ATTACHMENT and TRANSFER_DST always). want_srgb: sRGB views too
   (VK_KHR_swapchain_mutable_format, passed in optional_ext). Made at the window's pixel size. */
enum { ANT_VK_LOWEST_LATENCY, ANT_VK_FIFO, ANT_VK_MAILBOX_ELSE_FIFO };
int ant_vk_swapchain(int present, VkImageUsageFlags usage, int want_srgb);
const AntVkSwapchain *ant_vk_sc(void);
/* the next image; signals `acquired` when it may be drawn. 0: no image this frame (none in
   250 ms, out of date, lost, minimised): don't draw to the screen, call ant_vk_present anyway
   with UINT32_MAX so the swapchain is made again when it can be. */
int ant_vk_acquire(VkSemaphore acquired, uint32_t *index);
/* presents `index` (waiting on ready[index]) and checks the window's size: the swapchain is made
   again here when needed (after a vkDeviceWaitIdle). index UINT32_MAX: only the check. Returns 1
   if the swapchain changed (the toolkit remakes what depends on its size or images). */
int ant_vk_present(uint32_t index);

/* ------------------------------------------------------------------ the pipeline cache */
typedef struct AntVkCache AntVkCache;
/* path: the file (its folders are made). Loads it if it is this device's and driver's (the
   header's vendor, device and pipelineCacheUUID), else starts empty. gdpa: any loader's
   vkGetDeviceProcAddr (ant_vk's own when NULL, after ant_vk_init). */
AntVkCache *ant_vk_cache_open(VkDevice dev, const VkPhysicalDeviceProperties *props, const char *path,
                              PFN_vkGetDeviceProcAddr gdpa);
VkPipelineCache ant_vk_cache_handle(const AntVkCache *c);
size_t ant_vk_cache_loaded(const AntVkCache *c);        /* bytes taken from disk (0: started empty) */
/* writes it out (temporary file, fsync, rename); safe from another thread than the one making
   pipelines. 1 written, 0 nothing to write or failed (logged). */
int ant_vk_cache_save(AntVkCache *c);
void ant_vk_cache_close(AntVkCache *c, int save);        /* destroys the VkPipelineCache */
/* the check alone: is `data` a cache this device would take? */
int ant_vk_cache_fits(const void *data, size_t len, const VkPhysicalDeviceProperties *props);
