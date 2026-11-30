/* AntTools Vulkan: the pipeline cache on disk (ant_vk.h). */
#define _GNU_SOURCE
#define VK_NO_PROTOTYPES
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef _WIN32
#include <io.h>
#include <windows.h>
#define fsync _commit
#define mkdir(p, m) mkdir(p)
/* (rename doesn't replace an existing file on Windows) */
#define rename(a, b) (MoveFileExA(a, b, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) ? 0 : -1)
#ifndef O_CLOEXEC
#define O_CLOEXEC 0
#endif
#endif
#include "ant_vk.h"

void ant_vk__log(const char *fmt, ...);
PFN_vkGetDeviceProcAddr ant_vk__gdpa(void);

#define MAX_BYTES (256u << 20)

struct AntVkCache {
    VkDevice dev;
    VkPipelineCache cache;
    PFN_vkCreatePipelineCache create;
    PFN_vkDestroyPipelineCache destroy;
    PFN_vkGetPipelineCacheData get;
    size_t loaded;
    char path[1024];
};

int ant_vk_cache_fits(const void *data, size_t len, const VkPhysicalDeviceProperties *props)
{
    /* VkPipelineCacheHeaderVersionOne: size, version, vendor, device, pipelineCacheUUID */
    if (!data || len < 16 + VK_UUID_SIZE)
        return 0;
    const uint8_t *h = data;
    uint32_t hsize, ver, vendor, device;
    memcpy(&hsize, h, 4), memcpy(&ver, h + 4, 4), memcpy(&vendor, h + 8, 4), memcpy(&device, h + 12, 4);
    return hsize >= 16 + VK_UUID_SIZE && hsize <= len && ver == VK_PIPELINE_CACHE_HEADER_VERSION_ONE &&
           vendor == props->vendorID && device == props->deviceID &&
           !memcmp(h + 16, props->pipelineCacheUUID, VK_UUID_SIZE);
}

static void mkdirs(const char *path)
{
    char p[1024];
    snprintf(p, sizeof p, "%s", path);
    for (char *s = p + 1; *s; s++)
        if (*s == '/') {
            *s = 0;
            mkdir(p, 0755);
            *s = '/';
        }
}

static void *read_file(const char *path, size_t *len)
{
    *len = 0;
    FILE *f = fopen(path, "rb");
    if (!f)
        return NULL;
    void *data = NULL;
    if (fseek(f, 0, SEEK_END) == 0) {
        long n = ftell(f);
        if (n > 0 && (unsigned long)n < MAX_BYTES && fseek(f, 0, SEEK_SET) == 0 && (data = malloc((size_t)n))) {
            if (fread(data, 1, (size_t)n, f) == (size_t)n)
                *len = (size_t)n;
            else {
                free(data);
                data = NULL;
            }
        }
    }
    fclose(f);
    return data;
}

AntVkCache *ant_vk_cache_open(VkDevice dev, const VkPhysicalDeviceProperties *props, const char *path,
                              PFN_vkGetDeviceProcAddr gdpa)
{
    if (!gdpa)
        gdpa = ant_vk__gdpa();
    if (!dev || !props || !gdpa)
        return NULL;
    AntVkCache *c = calloc(1, sizeof *c);
    if (!c)
        return NULL;
    c->dev = dev;
    c->create = (PFN_vkCreatePipelineCache)gdpa(dev, "vkCreatePipelineCache");
    c->destroy = (PFN_vkDestroyPipelineCache)gdpa(dev, "vkDestroyPipelineCache");
    c->get = (PFN_vkGetPipelineCacheData)gdpa(dev, "vkGetPipelineCacheData");
    snprintf(c->path, sizeof c->path, "%s", path ? path : "");
    size_t len = 0;
    void *data = c->path[0] ? read_file(c->path, &len) : NULL;
    if (len && !ant_vk_cache_fits(data, len, props)) {
        ant_vk__log("vulkan: the pipeline cache %s is another device's or driver's: starting empty", c->path);
        len = 0;
    }
    VkPipelineCacheCreateInfo ci = {VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO, NULL, 0, len, len ? data : NULL};
    if (c->create(dev, &ci, NULL, &c->cache) != VK_SUCCESS && len) {
        ant_vk__log("vulkan: the driver refused the pipeline cache %s: starting empty", c->path);
        ci.initialDataSize = 0, ci.pInitialData = NULL;
        len = 0;
        if (c->create(dev, &ci, NULL, &c->cache) != VK_SUCCESS)
            c->cache = VK_NULL_HANDLE;
    }
    free(data);
    c->loaded = len;
    if (len)
        ant_vk__log("vulkan: pipeline cache of %zu bytes from %s", len, c->path);
    if (!c->cache) {
        free(c);
        return NULL;
    }
    return c;
}

VkPipelineCache ant_vk_cache_handle(const AntVkCache *c) { return c ? c->cache : VK_NULL_HANDLE; }
size_t ant_vk_cache_loaded(const AntVkCache *c) { return c ? c->loaded : 0; }

int ant_vk_cache_save(AntVkCache *c)
{
    if (!c || !c->cache || !c->path[0])
        return 0;
    size_t len = 0;
    if (c->get(c->dev, c->cache, &len, NULL) != VK_SUCCESS || !len)
        return 0;
    /* room to spare: another thread may add pipelines between the size and the data */
    size_t cap = len + len / 2 + (1u << 20);
    void *data = malloc(cap);
    len = cap;
    VkResult r = data ? c->get(c->dev, c->cache, &len, data) : VK_ERROR_OUT_OF_HOST_MEMORY;
    if (r != VK_SUCCESS) {          /* (VK_INCOMPLETE: still short; the next save has it) */
        free(data);
        return 0;
    }
    mkdirs(c->path);
    /* a temporary name of this process's own (two copies of a game saving at once), synced, then
       renamed over: the file is always a whole cache, the old one or the new one */
    char tmp[1100];
    snprintf(tmp, sizeof tmp, "%s.%ld.new", c->path, (long)getpid());
    int ok = 0, fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC
#ifdef _WIN32
                                         | O_BINARY
#endif
                                         , 0644);
    if (fd >= 0) {
        size_t done = 0;
        while (done < len) {
            ssize_t w = write(fd, (const char *)data + done, len - done);
            if (w < 0 && errno == EINTR)
                continue;
            if (w <= 0)
                break;
            done += (size_t)w;
        }
        ok = done == len && fsync(fd) == 0;
        ok = close(fd) == 0 && ok;
        ok = ok && rename(tmp, c->path) == 0;
        if (!ok)
            unlink(tmp);
    }
    if (!ok)
        ant_vk__log("vulkan: the pipeline cache %s could not be written (%s)", c->path, strerror(errno));
    free(data);
    return ok;
}

void ant_vk_cache_close(AntVkCache *c, int save)
{
    if (!c)
        return;
    if (save)
        ant_vk_cache_save(c);
    if (c->cache)
        c->destroy(c->dev, c->cache, NULL);
    free(c);
}
