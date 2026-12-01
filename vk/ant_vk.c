/* AntTools Vulkan: bring-up and the swapchain (ant_vk.h says what and why). */
#define _GNU_SOURCE
#define VK_NO_PROTOTYPES
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif
#include "ant_vk.h"

/* ------------------------------------------------------------------ its own function table */
#define GLOBAL_FNS(X) X(CreateInstance) X(EnumerateInstanceExtensionProperties) X(EnumerateInstanceLayerProperties)
#define INSTANCE_FNS(X) X(DestroyInstance) X(EnumeratePhysicalDevices) X(GetPhysicalDeviceProperties) \
    X(GetPhysicalDeviceMemoryProperties) X(GetPhysicalDeviceQueueFamilyProperties) X(EnumerateDeviceExtensionProperties) \
    X(CreateDevice) X(GetDeviceProcAddr) X(GetPhysicalDeviceSurfaceSupportKHR) X(GetPhysicalDeviceSurfaceCapabilitiesKHR) \
    X(GetPhysicalDeviceSurfaceFormatsKHR) X(GetPhysicalDeviceSurfacePresentModesKHR) X(DestroySurfaceKHR)
#define DEVICE_FNS(X) X(DestroyDevice) X(GetDeviceQueue) X(DeviceWaitIdle) X(CreateSwapchainKHR) X(DestroySwapchainKHR) \
    X(GetSwapchainImagesKHR) X(AcquireNextImageKHR) X(QueuePresentKHR) X(CreateImageView) X(DestroyImageView) \
    X(CreateSemaphore) X(DestroySemaphore)
#define DEF(n) static PFN_vk##n f##n;
GLOBAL_FNS(DEF) INSTANCE_FNS(DEF) DEVICE_FNS(DEF)
#undef DEF
static PFN_vkGetInstanceProcAddr gipa;
static PFN_vkCreateDebugUtilsMessengerEXT fCreateDebugUtilsMessengerEXT;
static PFN_vkDestroyDebugUtilsMessengerEXT fDestroyDebugUtilsMessengerEXT;

/* ------------------------------------------------------------------ log */
static void (*log_fn)(const char *);
void ant_vk_log(void (*fn)(const char *)) { log_fn = fn; }

void ant_vk__log(const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (log_fn)
        log_fn(buf);
    else
        fprintf(stderr, "%s\n", buf);
}

/* ------------------------------------------------------------------ state */
static AntVk V;
static SDL_Window *win;
static VkDebugUtilsMessengerEXT messenger;
static void *lib;                              /* libvulkan when headless (SDL's otherwise) */
static int sdl_loaded;
static char enabled_opt[32][VK_MAX_EXTENSION_NAME_SIZE];
static int nopt;
static AntVkSwapchain S;
static int sc_vsync, sc_srgb, sc_gone, sc_broken, sc_req_w, sc_req_h;
static VkImageUsageFlags sc_usage;

PFN_vkGetDeviceProcAddr ant_vk__gdpa(void) { return fGetDeviceProcAddr; }

static VKAPI_ATTR VkBool32 VKAPI_CALL debug_cb(VkDebugUtilsMessageSeverityFlagBitsEXT sev, VkDebugUtilsMessageTypeFlagsEXT type,
                                               const VkDebugUtilsMessengerCallbackDataEXT *d, void *user)
{
    (void)type, (void)user;
    static int n;
    if (n++ < 400)
        ant_vk__log("vulkan %s: %s", sev >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT ? "ERROR" : "warning", d->pMessage);
    return VK_FALSE;
}

static const char *env(const AntVkDesc *d, const char *name)
{
    if (!d->env_prefix || !*d->env_prefix)
        return NULL;
    char k[128];
    snprintf(k, sizeof k, "%s_%s", d->env_prefix, name);
    return getenv(k);
}

static int has(const VkExtensionProperties *e, uint32_t n, const char *name)
{
    for (uint32_t i = 0; i < n; i++)
        if (!strcmp(e[i].extensionName, name))
            return 1;
    return 0;
}

/* ------------------------------------------------------------------ the loader and instance */
static int load_loader(void)
{
    if (win) {
        if (!SDL_Vulkan_LoadLibrary(NULL)) {
            ant_vk__log("vulkan: SDL cannot load the Vulkan loader: %s", SDL_GetError());
            return 0;
        }
        sdl_loaded = 1;
        gipa = (PFN_vkGetInstanceProcAddr)SDL_Vulkan_GetVkGetInstanceProcAddr();
    } else {
#ifdef _WIN32
        lib = LoadLibraryA("vulkan-1.dll");
        gipa = lib ? (PFN_vkGetInstanceProcAddr)(void (*)(void))GetProcAddress(lib, "vkGetInstanceProcAddr") : NULL;
#else
        lib = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
        gipa = lib ? (PFN_vkGetInstanceProcAddr)dlsym(lib, "vkGetInstanceProcAddr") : NULL;
#endif
        if (!lib)
            ant_vk__log("vulkan: no Vulkan loader on this computer");
    }
    if (!gipa)
        return 0;
#define LOADG(n) f##n = (PFN_vk##n)gipa(NULL, "vk" #n);
    GLOBAL_FNS(LOADG)
#undef LOADG
    return fCreateInstance != NULL;
}

static int make_instance(const AntVkDesc *d)
{
    uint32_t navail = 0;
    fEnumerateInstanceExtensionProperties(NULL, &navail, NULL);
    VkExtensionProperties *avail = calloc(navail ? navail : 1, sizeof *avail);
    fEnumerateInstanceExtensionProperties(NULL, &navail, avail);
    const char *exts[48];
    uint32_t n = 0;
    if (win) {
        Uint32 ns = 0;
        const char *const *s = SDL_Vulkan_GetInstanceExtensions(&ns);
        for (Uint32 i = 0; s && i < ns && n < 32; i++)
            exts[n++] = s[i];
    }
    for (uint32_t i = 0; i < d->instance_ext_count && n < 44; i++)
        exts[n++] = d->instance_ext[i];
    const char *layers[1];
    uint32_t nl = 0;
    const char *v = env(d, "VK_VALIDATE");
    if (d->validation || (v && *v && *v != '0')) {
        uint32_t c = 0;
        fEnumerateInstanceLayerProperties(&c, NULL);
        VkLayerProperties *lp = calloc(c ? c : 1, sizeof *lp);
        fEnumerateInstanceLayerProperties(&c, lp);
        for (uint32_t i = 0; i < c; i++)
            if (!strcmp(lp[i].layerName, "VK_LAYER_KHRONOS_validation")) {
                layers[nl++] = "VK_LAYER_KHRONOS_validation";
                exts[n++] = VK_EXT_DEBUG_UTILS_EXTENSION_NAME;   /* (the layer brings it) */
                V.validation = 1;
                break;
            }
        free(lp);
        ant_vk__log("vulkan: validation layer %s", V.validation ? "on" : "asked for but not installed");
    }
    free(avail);
    uint32_t api = d->api_version ? d->api_version : VK_API_VERSION_1_3;
    VkApplicationInfo app = {VK_STRUCTURE_TYPE_APPLICATION_INFO, NULL, d->app_name ? d->app_name : "game", 1, "AntTools", 1, api};
    VkInstanceCreateInfo ci = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, NULL, 0, &app, nl, layers, n, exts};
    VkResult r = fCreateInstance(&ci, NULL, &V.instance);
    if (r != VK_SUCCESS) {
        ant_vk__log("vulkan: vkCreateInstance failed (%d)%s", r, r == VK_ERROR_INCOMPATIBLE_DRIVER ? ": no Vulkan driver" : "");
        return 0;
    }
#define LOADI(n) f##n = (PFN_vk##n)gipa(V.instance, "vk" #n);
    INSTANCE_FNS(LOADI)
#undef LOADI
    if (V.validation) {
        fCreateDebugUtilsMessengerEXT = (PFN_vkCreateDebugUtilsMessengerEXT)gipa(V.instance, "vkCreateDebugUtilsMessengerEXT");
        fDestroyDebugUtilsMessengerEXT = (PFN_vkDestroyDebugUtilsMessengerEXT)gipa(V.instance, "vkDestroyDebugUtilsMessengerEXT");
        VkDebugUtilsMessengerCreateInfoEXT mi = {VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT, NULL, 0,
            VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT,
            VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
            VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT, debug_cb, NULL};
        if (fCreateDebugUtilsMessengerEXT)
            fCreateDebugUtilsMessengerEXT(V.instance, &mi, NULL, &messenger);
    }
    V.gipa = gipa;
    return 1;
}

/* ------------------------------------------------------------------ the device */
static int score(const VkPhysicalDeviceProperties *p, const char *want)
{
    if (want && *want && strstr(p->deviceName, want))
        return 100;
    return p->deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 4 :
           p->deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 3 :
           p->deviceType == VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU ? 2 :
           p->deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU ? 0 : 1;
}

/* the device on its own: Vulkan version, extensions, a queue that draws (and presents), the
   toolkit's say; then vkCreateDevice, which refuses features it lacks. 1 made. */
static int try_device(const AntVkDesc *d, VkPhysicalDevice pd, const VkPhysicalDeviceProperties *p)
{
    uint32_t api = d->api_version ? d->api_version : VK_API_VERSION_1_3;
    if (p->apiVersion < api) {
        ant_vk__log("vulkan: %s: Vulkan %u.%u, needs %u.%u", p->deviceName, VK_API_VERSION_MAJOR(p->apiVersion),
                    VK_API_VERSION_MINOR(p->apiVersion), VK_API_VERSION_MAJOR(api), VK_API_VERSION_MINOR(api));
        return 0;
    }
    uint32_t ne = 0;
    fEnumerateDeviceExtensionProperties(pd, NULL, &ne, NULL);
    VkExtensionProperties *ep = calloc(ne ? ne : 1, sizeof *ep);
    fEnumerateDeviceExtensionProperties(pd, NULL, &ne, ep);
    const char *exts[64];
    uint32_t n = 0;
    int ok = 1;
    if (V.surface) {
        if (has(ep, ne, VK_KHR_SWAPCHAIN_EXTENSION_NAME))
            exts[n++] = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
        else
            ok = 0;
    }
    for (uint32_t i = 0; ok && i < d->device_ext_count && n < 48; i++) {
        if (!has(ep, ne, d->device_ext[i])) {
            ant_vk__log("vulkan: %s lacks %s", p->deviceName, d->device_ext[i]);
            ok = 0;
        } else if (strcmp(d->device_ext[i], VK_KHR_SWAPCHAIN_EXTENSION_NAME))
            exts[n++] = d->device_ext[i];
    }
    int nopt_here = 0;
    for (uint32_t i = 0; ok && i < d->optional_ext_count && n < 64 && nopt_here < 32; i++)
        /* (headless: no swapchain, so none of the extensions built on it: VK_KHR_swapchain_mutable_format...) */
        if (has(ep, ne, d->optional_ext[i]) &&
            (V.surface || (!strstr(d->optional_ext[i], "swapchain") && !strstr(d->optional_ext[i], "present")))) {
            exts[n++] = d->optional_ext[i];
            snprintf(enabled_opt[nopt_here++], VK_MAX_EXTENSION_NAME_SIZE, "%s", d->optional_ext[i]);
        }
    free(ep);
    if (!ok)
        return 0;
    uint32_t nq = 0;
    fGetPhysicalDeviceQueueFamilyProperties(pd, &nq, NULL);
    VkQueueFamilyProperties *qp = calloc(nq ? nq : 1, sizeof *qp);
    fGetPhysicalDeviceQueueFamilyProperties(pd, &nq, qp);
    uint32_t fam = UINT32_MAX;
    for (uint32_t i = 0; i < nq && fam == UINT32_MAX; i++) {
        if (!(qp[i].queueFlags & VK_QUEUE_GRAPHICS_BIT))
            continue;
        VkBool32 present = VK_TRUE;
        if (V.surface)
            fGetPhysicalDeviceSurfaceSupportKHR(pd, i, V.surface, &present);
        if (present)
            fam = i;
    }
    free(qp);
    if (fam == UINT32_MAX) {
        ant_vk__log("vulkan: %s has no queue that draws%s", p->deviceName, V.surface ? " and presents to the window" : "");
        return 0;
    }
    if (d->accept && !d->accept(pd, d->accept_ctx)) {
        ant_vk__log("vulkan: %s: not taken by the toolkit", p->deviceName);
        return 0;
    }
    float prio = 1;
    VkDeviceQueueCreateInfo qi = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, NULL, 0, fam, 1, &prio};
    VkDeviceCreateInfo di = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, d->features, 0, 1, &qi, 0, NULL, n, exts, NULL};
    VkResult r = fCreateDevice(pd, &di, NULL, &V.device);
    if (r != VK_SUCCESS) {
        ant_vk__log("vulkan: %s: vkCreateDevice failed (%d)%s", p->deviceName, r,
                    r == VK_ERROR_FEATURE_NOT_PRESENT ? ": a feature the toolkit needs is missing" : "");
        V.device = VK_NULL_HANDLE;
        return 0;
    }
    nopt = nopt_here;
    V.phys = pd;
    V.props = *p;
    V.queue_family = fam;
    return 1;
}

static int make_device(const AntVkDesc *d)
{
    uint32_t n = 0;
    fEnumeratePhysicalDevices(V.instance, &n, NULL);
    if (!n) {
        ant_vk__log("vulkan: no device");
        return 0;
    }
    VkPhysicalDevice *pd = calloc(n, sizeof *pd);
    VkPhysicalDeviceProperties *pp = calloc(n, sizeof *pp);
    int *sc = calloc(n, sizeof *sc);
    fEnumeratePhysicalDevices(V.instance, &n, pd);
    const char *want = env(d, "VK_DEVICE");
    for (uint32_t i = 0; i < n; i++) {
        fGetPhysicalDeviceProperties(pd[i], &pp[i]);
        sc[i] = score(&pp[i], want);
    }
    int made = 0;
    for (int tries = 0; tries < (int)n && !made; tries++) {      /* best first */
        int best = -1;
        for (uint32_t i = 0; i < n; i++)
            if (sc[i] >= 0 && (best < 0 || sc[i] > sc[best]))
                best = (int)i;
        if (best < 0)
            break;
        made = try_device(d, pd[best], &pp[best]);
        sc[best] = -1;
    }
    free(pd), free(pp), free(sc);
    if (!made) {
        ant_vk__log("vulkan: no device can run this");
        return 0;
    }
#define LOADD(n) f##n = (PFN_vk##n)fGetDeviceProcAddr(V.device, "vk" #n);
    DEVICE_FNS(LOADD)
#undef LOADD
    fGetDeviceQueue(V.device, V.queue_family, 0, &V.queue);
    fGetPhysicalDeviceMemoryProperties(V.phys, &V.mem);
    ant_vk__log("vulkan: %s (Vulkan %u.%u.%u, driver %u)", V.props.deviceName, VK_API_VERSION_MAJOR(V.props.apiVersion),
                VK_API_VERSION_MINOR(V.props.apiVersion), VK_API_VERSION_PATCH(V.props.apiVersion), V.props.driverVersion);
    return 1;
}

int ant_vk_has_ext(const char *name)
{
    for (int i = 0; i < nopt; i++)
        if (!strcmp(enabled_opt[i], name))
            return 1;
    return 0;
}

int ant_vk_init(const AntVkDesc *d, AntVk *out)
{
    if (V.device) {
        *out = V;
        return 1;
    }
    win = d->window;
    if (!load_loader() || !make_instance(d)) {
        ant_vk_shutdown();
        return 0;
    }
    if (win && !SDL_Vulkan_CreateSurface(win, V.instance, NULL, &V.surface)) {
        ant_vk__log("vulkan: no surface for the window (%s)", SDL_GetError());
        V.surface = VK_NULL_HANDLE;
        ant_vk_shutdown();
        return 0;
    }
    if (!make_device(d)) {
        ant_vk_shutdown();
        return 0;
    }
    *out = V;
    return 1;
}

/* ------------------------------------------------------------------ the swapchain */
static void sc_destroy_views(void)
{
    for (uint32_t i = 0; i < S.count; i++) {
        if (S.views[i]) fDestroyImageView(V.device, S.views[i], NULL);
        if (S.views_srgb[i]) fDestroyImageView(V.device, S.views_srgb[i], NULL);
        if (S.ready[i]) fDestroySemaphore(V.device, S.ready[i], NULL);
        S.views[i] = S.views_srgb[i] = VK_NULL_HANDLE;
        S.ready[i] = VK_NULL_HANDLE;
    }
}

static int sc_lost(void)
{
    if (!sc_gone++)
        ant_vk__log("vulkan: the window's surface answers no formats (lost?): frames not presented");
    sc_broken = 1;
    return 0;
}

static int make_swapchain(int w, int h)
{
    sc_req_w = w, sc_req_h = h;
    fDeviceWaitIdle(V.device);
    VkSurfaceCapabilitiesKHR caps;
    if (fGetPhysicalDeviceSurfaceCapabilitiesKHR(V.phys, V.surface, &caps) != VK_SUCCESS)
        return sc_lost();
    uint32_t nf = 0;
    VkSurfaceFormatKHR fmts[64];
    if (fGetPhysicalDeviceSurfaceFormatsKHR(V.phys, V.surface, &nf, NULL) < 0 || !nf)
        return sc_lost();
    if (nf > 64) nf = 64;
    if (fGetPhysicalDeviceSurfaceFormatsKHR(V.phys, V.surface, &nf, fmts) < 0 || !nf)
        return sc_lost();
    VkSurfaceFormatKHR sf = fmts[0];
    for (uint32_t i = 0; i < nf; i++)
        if (fmts[i].format == VK_FORMAT_B8G8R8A8_UNORM && fmts[i].colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            sf = fmts[i];
            break;
        }
    uint32_t nm = 16;
    VkPresentModeKHR modes[16];
    if (fGetPhysicalDeviceSurfacePresentModesKHR(V.phys, V.surface, &nm, modes) < 0)
        nm = 0;
    VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
    if (sc_vsync != ANT_VK_FIFO) {
        for (uint32_t i = 0; i < nm; i++) if (modes[i] == VK_PRESENT_MODE_MAILBOX_KHR) mode = modes[i];
        if (mode == VK_PRESENT_MODE_FIFO_KHR && sc_vsync == ANT_VK_LOWEST_LATENCY)
            for (uint32_t i = 0; i < nm; i++) if (modes[i] == VK_PRESENT_MODE_IMMEDIATE_KHR) mode = modes[i];
    }
    VkExtent2D ext = caps.currentExtent;
    if (ext.width == UINT32_MAX)
        ext = (VkExtent2D){(uint32_t)w, (uint32_t)h};
    if (ext.width < caps.minImageExtent.width) ext.width = caps.minImageExtent.width;
    if (ext.height < caps.minImageExtent.height) ext.height = caps.minImageExtent.height;
    if (caps.maxImageExtent.width && ext.width > caps.maxImageExtent.width) ext.width = caps.maxImageExtent.width;
    if (caps.maxImageExtent.height && ext.height > caps.maxImageExtent.height) ext.height = caps.maxImageExtent.height;
    if (!ext.width || !ext.height)
        return 0;                                   /* (minimised: kept as it was) */
    uint32_t count = caps.minImageCount + 1;
    if (caps.maxImageCount && count > caps.maxImageCount) count = caps.maxImageCount;
    if (count > 8) count = 8;
    VkFormat srgb = !sc_srgb ? VK_FORMAT_UNDEFINED : sf.format == VK_FORMAT_B8G8R8A8_UNORM ? VK_FORMAT_B8G8R8A8_SRGB :
                    sf.format == VK_FORMAT_R8G8B8A8_UNORM ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_UNDEFINED;
    VkFormat both[2] = {sf.format, srgb};
    VkImageFormatListCreateInfo fl = {VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO, NULL, 2, both};
    int readable = (caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0;
    VkImageUsageFlags usage = (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | sc_usage |
                               (readable ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0)) & caps.supportedUsageFlags;
    VkSwapchainKHR old = S.swapchain;
    VkSwapchainCreateInfoKHR ci = {VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR, NULL, 0, V.surface, count, sf.format,
        sf.colorSpace, ext, 1, usage, VK_SHARING_MODE_EXCLUSIVE, 0, NULL, caps.currentTransform,
        VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR, mode, VK_TRUE, old};
    if (!(caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR))
        ci.compositeAlpha = (VkCompositeAlphaFlagBitsKHR)(caps.supportedCompositeAlpha & -caps.supportedCompositeAlpha);
    if (srgb) {
        ci.flags |= VK_SWAPCHAIN_CREATE_MUTABLE_FORMAT_BIT_KHR;
        ci.pNext = &fl;
    }
    VkSwapchainKHR sc = VK_NULL_HANDLE;
    VkResult r = fCreateSwapchainKHR(V.device, &ci, NULL, &sc);
    if (r != VK_SUCCESS && srgb) {                  /* refused with the sRGB views: without them */
        srgb = VK_FORMAT_UNDEFINED;
        ci.flags &= ~(VkSwapchainCreateFlagsKHR)VK_SWAPCHAIN_CREATE_MUTABLE_FORMAT_BIT_KHR;
        ci.pNext = NULL;
        r = fCreateSwapchainKHR(V.device, &ci, NULL, &sc);
    }
    sc_destroy_views();
    if (old)
        fDestroySwapchainKHR(V.device, old, NULL);
    S.swapchain = VK_NULL_HANDLE;
    S.count = 0;
    if (r != VK_SUCCESS) {
        ant_vk__log("vulkan: swapchain failed (%d)", r);
        sc_broken = 1;
        return 0;
    }
    S.swapchain = sc;
    S.count = 8;
    fGetSwapchainImagesKHR(V.device, sc, &S.count, S.images);
    for (uint32_t i = 0; i < S.count; i++) {
        VkSemaphoreCreateInfo si = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, NULL, 0};
        fCreateSemaphore(V.device, &si, NULL, &S.ready[i]);
        VkImageViewCreateInfo vi = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, NULL, 0, S.images[i], VK_IMAGE_VIEW_TYPE_2D,
            sf.format, {0}, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
        if (fCreateImageView(V.device, &vi, NULL, &S.views[i]) != VK_SUCCESS)
            S.views[i] = VK_NULL_HANDLE;
        vi.format = srgb;
        if (srgb && fCreateImageView(V.device, &vi, NULL, &S.views_srgb[i]) != VK_SUCCESS)
            S.views_srgb[i] = VK_NULL_HANDLE;
    }
    S.format = sf.format;
    S.srgb_format = srgb && S.views_srgb[0] ? srgb : VK_FORMAT_UNDEFINED;
    S.color_space = sf.colorSpace;
    S.mode = mode;
    S.width = ext.width, S.height = ext.height;
    S.readable = (usage & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0;
    S.generation++;
    sc_broken = 0;
    sc_gone = 0;
    ant_vk__log("vulkan: swapchain %ux%u, %u images, format %d, present mode %d", ext.width, ext.height, S.count, sf.format, mode);
    return 1;
}

static void window_px(int *w, int *h)
{
    *w = *h = 0;
    if (win)
        SDL_GetWindowSizeInPixels(win, w, h);
}

int ant_vk_swapchain(int present, VkImageUsageFlags usage, int want_srgb)
{
    if (!V.surface)
        return 0;
    sc_vsync = present, sc_usage = usage, sc_srgb = want_srgb;
    int w, h;
    window_px(&w, &h);
    return make_swapchain(w, h);
}

const AntVkSwapchain *ant_vk_sc(void) { return &S; }

#define ACQUIRE_NS 250000000ull
int ant_vk_acquire(VkSemaphore acquired, uint32_t *index)
{
    if (!S.swapchain || sc_broken)
        return 0;
    VkResult r = fAcquireNextImageKHR(V.device, S.swapchain, ACQUIRE_NS, acquired, VK_NULL_HANDLE, index);
    if (r == VK_SUCCESS)
        return 1;
    if (r == VK_SUBOPTIMAL_KHR) {                   /* drawn and presented, then made again */
        sc_broken = 1;
        return 1;
    }
    static int said;
    if ((r == VK_TIMEOUT || r == VK_NOT_READY) && !said++)
        ant_vk__log("vulkan: no swapchain image in %llu ms: the frame not presented, the swapchain made again",
                    ACQUIRE_NS / 1000000);
    sc_broken = 1;
    return 0;
}

int ant_vk_present(uint32_t index)
{
    if (!V.surface)
        return 0;
    if (index != UINT32_MAX && S.swapchain && index < S.count) {
        VkPresentInfoKHR pi = {VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, NULL, 1, &S.ready[index], 1, &S.swapchain, &index, NULL};
        VkResult r = fQueuePresentKHR(V.queue, &pi);
        if (r != VK_SUCCESS)
            sc_broken = 1;                          /* (out of date, suboptimal, the surface lost...) */
    }
    /* Wayland tells nothing of a resize: the window's size against the swapchain's, every present.
       Minimised (0x0): kept. A lost surface: tried again every 30th frame. */
    int w, h;
    window_px(&w, &h);
    if (w > 0 && h > 0 && (w != sc_req_w || h != sc_req_h || !S.swapchain))
        sc_broken = 1;
    if (!sc_broken || w <= 0 || h <= 0)
        return 0;
    if (sc_gone && sc_gone++ % 30)
        return 0;
    unsigned gen = S.generation;
    make_swapchain(w, h);
    return S.generation != gen;
}

/* ------------------------------------------------------------------ the end */
void ant_vk_shutdown(void)
{
    if (V.device) {
        fDeviceWaitIdle(V.device);
        sc_destroy_views();
        if (S.swapchain)
            fDestroySwapchainKHR(V.device, S.swapchain, NULL);
        fDestroyDevice(V.device, NULL);
    }
    memset(&S, 0, sizeof S);
    if (V.surface)
        fDestroySurfaceKHR(V.instance, V.surface, NULL);
    if (messenger && fDestroyDebugUtilsMessengerEXT)
        fDestroyDebugUtilsMessengerEXT(V.instance, messenger, NULL);
    messenger = VK_NULL_HANDLE;
    if (V.instance)
        fDestroyInstance(V.instance, NULL);
    memset(&V, 0, sizeof V);
    nopt = 0;
    sc_gone = sc_broken = sc_req_w = sc_req_h = 0;
    if (sdl_loaded)
        SDL_Vulkan_UnloadLibrary();
    sdl_loaded = 0;
#ifdef _WIN32
    if (lib) FreeLibrary(lib);
#else
    if (lib) dlclose(lib);
#endif
    lib = NULL;
}
