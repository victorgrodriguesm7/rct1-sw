/*
 * Vulkan NV2A render backend for rct1-sw (M3).
 *
 * Implements Nv2aBackend (clear, draw, flip) + present_sync readback on top of
 * xboxrecomp's NV2A pushbuffer executor (nv2a_pb_exec.c). Dynamically loads
 * vulkan-1.dll / libvulkan.so.1 so no compile-time Vulkan SDK is required.
 */
#define _CRT_SECURE_NO_WARNINGS
#include "vk_nv2a.h"
#include "vk_minimal.h"
#include "vk_nv2a_shaders.h"
#include "enhancements.h"
#include "joycon_preview.h"

#include <nv2a_backend.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <windows.h>
typedef HMODULE VkLibHandle;
static VkLibHandle vk_open_lib(void) { return LoadLibraryA("vulkan-1.dll"); }
static void *vk_sym(VkLibHandle h, const char *n) { return (void *)GetProcAddress(h, n); }
static void vk_close_lib(VkLibHandle h) { if (h) FreeLibrary(h); }
#elif defined(__SWITCH__)
typedef void *VkLibHandle;
static VkLibHandle vk_open_lib(void) { return NULL; }
static void *vk_sym(VkLibHandle h, const char *n) { (void)h; (void)n; return NULL; }
static void vk_close_lib(VkLibHandle h) { (void)h; }
#else
#include <dlfcn.h>
typedef void *VkLibHandle;
static VkLibHandle vk_open_lib(void) {
    VkLibHandle h = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
    return h ? h : dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
}
static void *vk_sym(VkLibHandle h, const char *n) { return dlsym(h, n); }
static void vk_close_lib(VkLibHandle h) { if (h) dlclose(h); }
#endif

extern ptrdiff_t xbox_GetMemoryOffset(void);

/* ---- Function pointers -------------------------------------------------- */
#define VK_FN(name, ret, args) typedef ret (VKAPI_CALL *PFN_##name) args; static PFN_##name pfn_##name

VK_FN(vkEnumerateInstanceLayerProperties, VkResult, (uint32_t *, VkLayerProperties *));
VK_FN(vkEnumerateInstanceExtensionProperties, VkResult, (const char *, uint32_t *, VkExtensionProperties *));
VK_FN(vkCreateInstance, VkResult, (const VkInstanceCreateInfo *, const void *, VkInstance *));
VK_FN(vkDestroyInstance, void, (VkInstance, const void *));
VK_FN(vkEnumeratePhysicalDevices, VkResult, (VkInstance, uint32_t *, VkPhysicalDevice *));
VK_FN(vkGetPhysicalDeviceProperties, void, (VkPhysicalDevice, VkPhysicalDeviceProperties *));
VK_FN(vkGetPhysicalDeviceQueueFamilyProperties, void, (VkPhysicalDevice, uint32_t *, VkQueueFamilyProperties *));
VK_FN(vkGetPhysicalDeviceMemoryProperties, void, (VkPhysicalDevice, VkPhysicalDeviceMemoryProperties *));
VK_FN(vkCreateDevice, VkResult, (VkPhysicalDevice, const VkDeviceCreateInfo *, const void *, VkDevice *));
VK_FN(vkDestroyDevice, void, (VkDevice, const void *));
VK_FN(vkGetDeviceQueue, void, (VkDevice, uint32_t, uint32_t, VkQueue *));
VK_FN(vkDeviceWaitIdle, VkResult, (VkDevice));
VK_FN(vkAllocateMemory, VkResult, (VkDevice, const VkMemoryAllocateInfo *, const void *, VkDeviceMemory *));
VK_FN(vkFreeMemory, void, (VkDevice, VkDeviceMemory, const void *));
VK_FN(vkMapMemory, VkResult, (VkDevice, VkDeviceMemory, VkDeviceSize, VkDeviceSize, VkFlags, void **));
VK_FN(vkUnmapMemory, void, (VkDevice, VkDeviceMemory));
VK_FN(vkCreateBuffer, VkResult, (VkDevice, const VkBufferCreateInfo *, const void *, VkBuffer *));
VK_FN(vkDestroyBuffer, void, (VkDevice, VkBuffer, const void *));
VK_FN(vkGetBufferMemoryRequirements, void, (VkDevice, VkBuffer, VkMemoryRequirements *));
VK_FN(vkBindBufferMemory, VkResult, (VkDevice, VkBuffer, VkDeviceMemory, VkDeviceSize));
VK_FN(vkCreateImage, VkResult, (VkDevice, const VkImageCreateInfo *, const void *, VkImage *));
VK_FN(vkDestroyImage, void, (VkDevice, VkImage, const void *));
VK_FN(vkGetImageMemoryRequirements, void, (VkDevice, VkImage, VkMemoryRequirements *));
VK_FN(vkBindImageMemory, VkResult, (VkDevice, VkImage, VkDeviceMemory, VkDeviceSize));
VK_FN(vkCreateImageView, VkResult, (VkDevice, const VkImageViewCreateInfo *, const void *, VkImageView *));
VK_FN(vkDestroyImageView, void, (VkDevice, VkImageView, const void *));
VK_FN(vkCreateSampler, VkResult, (VkDevice, const VkSamplerCreateInfo *, const void *, VkSampler *));
VK_FN(vkDestroySampler, void, (VkDevice, VkSampler, const void *));
VK_FN(vkCreateShaderModule, VkResult, (VkDevice, const VkShaderModuleCreateInfo *, const void *, VkShaderModule *));
VK_FN(vkDestroyShaderModule, void, (VkDevice, VkShaderModule, const void *));
VK_FN(vkCreateDescriptorSetLayout, VkResult, (VkDevice, const VkDescriptorSetLayoutCreateInfo *, const void *, VkDescriptorSetLayout *));
VK_FN(vkDestroyDescriptorSetLayout, void, (VkDevice, VkDescriptorSetLayout, const void *));
VK_FN(vkCreateDescriptorPool, VkResult, (VkDevice, const VkDescriptorPoolCreateInfo *, const void *, VkDescriptorPool *));
VK_FN(vkDestroyDescriptorPool, void, (VkDevice, VkDescriptorPool, const void *));
VK_FN(vkResetDescriptorPool, VkResult, (VkDevice, VkDescriptorPool, VkFlags));
VK_FN(vkAllocateDescriptorSets, VkResult, (VkDevice, const VkDescriptorSetAllocateInfo *, VkDescriptorSet *));
VK_FN(vkUpdateDescriptorSets, void, (VkDevice, uint32_t, const VkWriteDescriptorSet *, uint32_t, const void *));
VK_FN(vkCreatePipelineLayout, VkResult, (VkDevice, const VkPipelineLayoutCreateInfo *, const void *, VkPipelineLayout *));
VK_FN(vkDestroyPipelineLayout, void, (VkDevice, VkPipelineLayout, const void *));
VK_FN(vkCreateRenderPass, VkResult, (VkDevice, const VkRenderPassCreateInfo *, const void *, VkRenderPass *));
VK_FN(vkDestroyRenderPass, void, (VkDevice, VkRenderPass, const void *));
VK_FN(vkCreateFramebuffer, VkResult, (VkDevice, const VkFramebufferCreateInfo *, const void *, VkFramebuffer *));
VK_FN(vkDestroyFramebuffer, void, (VkDevice, VkFramebuffer, const void *));
VK_FN(vkCreateGraphicsPipelines, VkResult, (VkDevice, VkPipelineCache, uint32_t, const VkGraphicsPipelineCreateInfo *, const void *, VkPipeline *));
VK_FN(vkDestroyPipeline, void, (VkDevice, VkPipeline, const void *));
VK_FN(vkCreateCommandPool, VkResult, (VkDevice, const VkCommandPoolCreateInfo *, const void *, VkCommandPool *));
VK_FN(vkDestroyCommandPool, void, (VkDevice, VkCommandPool, const void *));
VK_FN(vkAllocateCommandBuffers, VkResult, (VkDevice, const VkCommandBufferAllocateInfo *, VkCommandBuffer *));
VK_FN(vkResetCommandBuffer, VkResult, (VkCommandBuffer, VkFlags));
VK_FN(vkBeginCommandBuffer, VkResult, (VkCommandBuffer, const VkCommandBufferBeginInfo *));
VK_FN(vkEndCommandBuffer, VkResult, (VkCommandBuffer));
VK_FN(vkCreateFence, VkResult, (VkDevice, const VkFenceCreateInfo *, const void *, VkFence *));
VK_FN(vkDestroyFence, void, (VkDevice, VkFence, const void *));
VK_FN(vkResetFences, VkResult, (VkDevice, uint32_t, const VkFence *));
VK_FN(vkWaitForFences, VkResult, (VkDevice, uint32_t, const VkFence *, VkBool32, uint64_t));
VK_FN(vkQueueSubmit, VkResult, (VkQueue, uint32_t, const VkSubmitInfo *, VkFence));
VK_FN(vkCmdPipelineBarrier, void, (VkCommandBuffer, VkFlags, VkFlags, VkFlags, uint32_t, const void *, uint32_t, const void *, uint32_t, const VkImageMemoryBarrier *));
VK_FN(vkCmdClearColorImage, void, (VkCommandBuffer, VkImage, VkImageLayout, const VkClearColorValue *, uint32_t, const VkImageSubresourceRange *));
VK_FN(vkCmdClearDepthStencilImage, void, (VkCommandBuffer, VkImage, VkImageLayout, const VkClearDepthStencilValue *, uint32_t, const VkImageSubresourceRange *));
VK_FN(vkCmdCopyBufferToImage, void, (VkCommandBuffer, VkBuffer, VkImage, VkImageLayout, uint32_t, const VkBufferImageCopy *));
VK_FN(vkCmdCopyImageToBuffer, void, (VkCommandBuffer, VkImage, VkImageLayout, VkBuffer, uint32_t, const VkBufferImageCopy *));
VK_FN(vkCmdBeginRenderPass, void, (VkCommandBuffer, const VkRenderPassBeginInfo *, VkSubpassContents));
VK_FN(vkCmdEndRenderPass, void, (VkCommandBuffer));
VK_FN(vkCmdBindPipeline, void, (VkCommandBuffer, VkPipelineBindPoint, VkPipeline));
VK_FN(vkCmdSetViewport, void, (VkCommandBuffer, uint32_t, uint32_t, const VkViewport *));
VK_FN(vkCmdSetScissor, void, (VkCommandBuffer, uint32_t, uint32_t, const VkRect2D *));
VK_FN(vkCmdSetBlendConstants, void, (VkCommandBuffer, const float[4]));
VK_FN(vkCmdBindDescriptorSets, void, (VkCommandBuffer, VkPipelineBindPoint, VkPipelineLayout, uint32_t, uint32_t, const VkDescriptorSet *, uint32_t, const uint32_t *));
VK_FN(vkCmdPushConstants, void, (VkCommandBuffer, VkPipelineLayout, VkFlags, uint32_t, uint32_t, const void *));
VK_FN(vkCmdBindVertexBuffers, void, (VkCommandBuffer, uint32_t, uint32_t, const VkBuffer *, const VkDeviceSize *));
VK_FN(vkCmdDraw, void, (VkCommandBuffer, uint32_t, uint32_t, uint32_t, uint32_t));
VK_FN(vkCreateDebugUtilsMessengerEXT, VkResult, (VkInstance, const VkDebugUtilsMessengerCreateInfoEXT *, const void *, VkDebugUtilsMessengerEXT *));
VK_FN(vkDestroyDebugUtilsMessengerEXT, void, (VkInstance, VkDebugUtilsMessengerEXT, const void *));

/* ---- Data structures ---------------------------------------------------- */
typedef struct {
    float pos[4];
    float col[4];
    float uv[2];
} VkNv2aVert;

typedef struct {
    uint32_t alpha_enable;
    uint32_t alpha_func;
    float    alpha_ref;
    uint32_t pad;
} VkNv2aPush;

typedef struct {
    uint32_t blend_enable, blend_src, blend_dst, blend_eq;
    uint32_t depth_test, depth_write, depth_func;
    uint32_t color_mask;
    uint32_t cull_enable, cull_face, front_face;
} PipelineKey;

typedef struct {
    PipelineKey key;
    VkPipeline  pipeline;
} PipelineEntry;

typedef struct {
    uint32_t       offset, width, height, pitch, color;
    uint64_t       hash;
    uint64_t       last_used;
    uint64_t       submit_gen;
    float          vert_dx;
    float          vert_dy;
    VkImage        image;
    VkDeviceMemory memory;
    VkImageView    view;
} TexEntry;

#define MAX_PIPELINES     64
#define MAX_TEXTURES      64
#define MAX_DESC_SETS     4096
#define VBUF_SIZE         (8u * 1024u * 1024u)
#define UPLOAD_BUF_SIZE   (16u * 1024u * 1024u)

static struct {
    int                          active;
    int                          validation_layer_on;
    uint32_t                     validation_errors;
    uint32_t                     draws, clears, flips;
    char                         device_name[256];

    VkLibHandle                  lib;
    PFN_vkGetInstanceProcAddr    get_proc;
    VkInstance                   instance;
    VkDebugUtilsMessengerEXT     messenger;
    VkPhysicalDevice             phys;
    VkPhysicalDeviceMemoryProperties mem_props;
    uint32_t                     queue_family;
    VkDevice                     device;
    VkQueue                      queue;
    VkCommandPool                cmd_pool;
    VkCommandBuffer              cmd;
    VkFence                      fence;
    int                          cmd_recording;
    int                          in_render_pass;
    int                          surface_dirty;
    uint64_t                     submit_gen;
    uint64_t                     use_clock;

    VkShaderModule               vs_mod, fs_mod;
    VkDescriptorSetLayout        ds_layout;
    VkDescriptorPool             ds_pool;
    uint32_t                     ds_used;
    VkPipelineLayout             pipe_layout;
    VkRenderPass                 render_pass;

    /* Offscreen color + depth target */
    uint32_t                     rt_w, rt_h;
    VkImage                      color_img, depth_img;
    VkDeviceMemory               color_mem, depth_mem;
    VkImageView                  color_view, depth_view;
    VkFramebuffer                fb;
    VkBuffer                     readback_buf;
    VkDeviceMemory               readback_mem;
    void                        *readback_ptr;
    VkDeviceSize                 readback_size;
    Nv2aSurface                  last_surf;

    /* Vertex + staging upload buffers */
    VkBuffer                     vbuf;
    VkDeviceMemory               vbuf_mem;
    uint8_t                     *vbuf_ptr;
    VkDeviceSize                 vbuf_off;

    VkBuffer                     upload_buf;
    VkDeviceMemory               upload_mem;
    uint8_t                     *upload_ptr;
    VkDeviceSize                 upload_off;

    /* 1x1 opaque white dummy texture */
    VkImage                      white_img;
    VkDeviceMemory               white_mem;
    VkImageView                  white_view;

    /* Samplers: bit0=linear, bit1=clamp_u, bit2=clamp_v */
    VkSampler                    samplers[8];

    PipelineEntry                pipelines[MAX_PIPELINES];
    uint32_t                     pipeline_count;

    TexEntry                     textures[MAX_TEXTURES];
    uint32_t                    *decode_buf;
    size_t                       decode_cap;
} s_vk;

/* ---- Helpers ------------------------------------------------------------ */
static VkBool32 VKAPI_CALL debug_callback(
    VkFlags severity, VkFlags types,
    const VkDebugUtilsMessengerCallbackDataEXT *data, void *user)
{
    (void)types; (void)user;
    if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) {
        s_vk.validation_errors++;
        if (s_vk.validation_errors <= 16) {
            fprintf(stderr, "[VK-VAL ERROR] %s\n", data && data->pMessage ? data->pMessage : "(null)");
        }
    } else if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) {
        fprintf(stderr, "[VK-VAL WARN] %s\n", data && data->pMessage ? data->pMessage : "(null)");
    }
    return VK_FALSE;
}

static void vk_check(VkResult r, const char *what)
{
    if (r != VK_SUCCESS) {
        s_vk.validation_errors++;
        fprintf(stderr, "[VK ERROR] %s failed (VkResult=%d)\n", what, (int)r);
    }
}

static uint32_t find_mem_type(uint32_t type_bits, VkFlags required)
{
    for (uint32_t i = 0; i < s_vk.mem_props.memoryTypeCount; ++i) {
        if ((type_bits & (1u << i)) &&
            (s_vk.mem_props.memoryTypes[i].propertyFlags & required) == required)
            return i;
    }
    return UINT32_MAX;
}

static int create_buffer(VkDeviceSize size, VkFlags usage, VkFlags mem_flags,
                         VkBuffer *buf, VkDeviceMemory *mem, void **mapped)
{
    VkBufferCreateInfo ci;
    memset(&ci, 0, sizeof ci);
    ci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    ci.size = size;
    ci.usage = usage;
    ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (pfn_vkCreateBuffer(s_vk.device, &ci, NULL, buf) != VK_SUCCESS)
        return 0;

    VkMemoryRequirements req;
    pfn_vkGetBufferMemoryRequirements(s_vk.device, *buf, &req);
    uint32_t mt = find_mem_type(req.memoryTypeBits, mem_flags);
    if (mt == UINT32_MAX) {
        pfn_vkDestroyBuffer(s_vk.device, *buf, NULL);
        *buf = VK_NULL_HANDLE;
        return 0;
    }

    VkMemoryAllocateInfo ai;
    memset(&ai, 0, sizeof ai);
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = mt;
    if (pfn_vkAllocateMemory(s_vk.device, &ai, NULL, mem) != VK_SUCCESS ||
        pfn_vkBindBufferMemory(s_vk.device, *buf, *mem, 0) != VK_SUCCESS) {
        pfn_vkDestroyBuffer(s_vk.device, *buf, NULL);
        *buf = VK_NULL_HANDLE;
        return 0;
    }
    if (mapped) {
        if (pfn_vkMapMemory(s_vk.device, *mem, 0, size, 0, mapped) != VK_SUCCESS)
            return 0;
    }
    return 1;
}

static int create_image(uint32_t w, uint32_t h, VkFormat fmt, VkFlags usage,
                        VkFlags aspect, VkImage *img, VkDeviceMemory *mem, VkImageView *view)
{
    VkImageCreateInfo ci;
    memset(&ci, 0, sizeof ci);
    ci.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = fmt;
    ci.extent.width = w;
    ci.extent.height = h;
    ci.extent.depth = 1;
    ci.mipLevels = 1;
    ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = usage;
    ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (pfn_vkCreateImage(s_vk.device, &ci, NULL, img) != VK_SUCCESS)
        return 0;

    VkMemoryRequirements req;
    pfn_vkGetImageMemoryRequirements(s_vk.device, *img, &req);
    uint32_t mt = find_mem_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (mt == UINT32_MAX)
        mt = find_mem_type(req.memoryTypeBits, 0);
    if (mt == UINT32_MAX)
        return 0;

    VkMemoryAllocateInfo ai;
    memset(&ai, 0, sizeof ai);
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = mt;
    if (pfn_vkAllocateMemory(s_vk.device, &ai, NULL, mem) != VK_SUCCESS ||
        pfn_vkBindImageMemory(s_vk.device, *img, *mem, 0) != VK_SUCCESS)
        return 0;

    VkImageViewCreateInfo vi;
    memset(&vi, 0, sizeof vi);
    vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vi.image = *img;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = fmt;
    vi.subresourceRange.aspectMask = aspect;
    vi.subresourceRange.levelCount = 1;
    vi.subresourceRange.layerCount = 1;
    if (pfn_vkCreateImageView(s_vk.device, &vi, NULL, view) != VK_SUCCESS)
        return 0;
    return 1;
}

static void cmd_barrier(VkImage img, VkFlags aspect,
                        VkImageLayout old_l, VkImageLayout new_l,
                        VkFlags src_access, VkFlags dst_access,
                        VkFlags src_stage, VkFlags dst_stage)
{
    VkImageMemoryBarrier b;
    memset(&b, 0, sizeof b);
    b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b.srcAccessMask = src_access;
    b.dstAccessMask = dst_access;
    b.oldLayout = old_l;
    b.newLayout = new_l;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = img;
    b.subresourceRange.aspectMask = aspect;
    b.subresourceRange.levelCount = 1;
    b.subresourceRange.layerCount = 1;
    pfn_vkCmdPipelineBarrier(s_vk.cmd, src_stage, dst_stage, 0, 0, NULL, 0, NULL, 1, &b);
}

static void ensure_cmd_begin(void)
{
    if (s_vk.cmd_recording)
        return;
    VkCommandBufferBeginInfo bi;
    memset(&bi, 0, sizeof bi);
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vk_check(pfn_vkBeginCommandBuffer(s_vk.cmd, &bi), "vkBeginCommandBuffer");
    s_vk.cmd_recording = 1;
}

static void end_render_pass_if_open(void)
{
    if (s_vk.in_render_pass) {
        pfn_vkCmdEndRenderPass(s_vk.cmd);
        s_vk.in_render_pass = 0;
    }
}

static void flush_and_wait(void)
{
    if (!s_vk.cmd_recording)
        return;
    end_render_pass_if_open();
    vk_check(pfn_vkEndCommandBuffer(s_vk.cmd), "vkEndCommandBuffer");
    s_vk.cmd_recording = 0;

    VkSubmitInfo si;
    memset(&si, 0, sizeof si);
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &s_vk.cmd;
    vk_check(pfn_vkResetFences(s_vk.device, 1, &s_vk.fence), "vkResetFences");
    vk_check(pfn_vkQueueSubmit(s_vk.queue, 1, &si, s_vk.fence), "vkQueueSubmit");
    vk_check(pfn_vkWaitForFences(s_vk.device, 1, &s_vk.fence, VK_TRUE, ~0ULL), "vkWaitForFences");
    vk_check(pfn_vkResetCommandBuffer(s_vk.cmd, 0), "vkResetCommandBuffer");
    vk_check(pfn_vkResetDescriptorPool(s_vk.device, s_vk.ds_pool, 0), "vkResetDescriptorPool");
    s_vk.ds_used = 0;
    s_vk.vbuf_off = 0;
    s_vk.upload_off = 0;
    s_vk.submit_gen++;
}

static void destroy_render_target(void)
{
    if (s_vk.fb) { pfn_vkDestroyFramebuffer(s_vk.device, s_vk.fb, NULL); s_vk.fb = 0; }
    if (s_vk.color_view) { pfn_vkDestroyImageView(s_vk.device, s_vk.color_view, NULL); s_vk.color_view = 0; }
    if (s_vk.color_img) { pfn_vkDestroyImage(s_vk.device, s_vk.color_img, NULL); s_vk.color_img = 0; }
    if (s_vk.color_mem) { pfn_vkFreeMemory(s_vk.device, s_vk.color_mem, NULL); s_vk.color_mem = 0; }
    if (s_vk.depth_view) { pfn_vkDestroyImageView(s_vk.device, s_vk.depth_view, NULL); s_vk.depth_view = 0; }
    if (s_vk.depth_img) { pfn_vkDestroyImage(s_vk.device, s_vk.depth_img, NULL); s_vk.depth_img = 0; }
    if (s_vk.depth_mem) { pfn_vkFreeMemory(s_vk.device, s_vk.depth_mem, NULL); s_vk.depth_mem = 0; }
    if (s_vk.readback_ptr) { pfn_vkUnmapMemory(s_vk.device, s_vk.readback_mem); s_vk.readback_ptr = NULL; }
    if (s_vk.readback_buf) { pfn_vkDestroyBuffer(s_vk.device, s_vk.readback_buf, NULL); s_vk.readback_buf = 0; }
    if (s_vk.readback_mem) { pfn_vkFreeMemory(s_vk.device, s_vk.readback_mem, NULL); s_vk.readback_mem = 0; }
    s_vk.rt_w = s_vk.rt_h = 0;
}

static int ensure_render_target(uint32_t w, uint32_t h)
{
    if (!w || !h) return 0;
    if (s_vk.rt_w == w && s_vk.rt_h == h && s_vk.fb)
        return 1;
    flush_and_wait();
    destroy_render_target();

    if (!create_image(w, h, VK_FORMAT_B8G8R8A8_UNORM,
                      VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                      VK_IMAGE_ASPECT_COLOR_BIT, &s_vk.color_img, &s_vk.color_mem, &s_vk.color_view))
        return 0;
    if (!create_image(w, h, VK_FORMAT_D32_SFLOAT,
                      VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                      VK_IMAGE_ASPECT_DEPTH_BIT, &s_vk.depth_img, &s_vk.depth_mem, &s_vk.depth_view))
        return 0;

    VkImageView atts[2] = { s_vk.color_view, s_vk.depth_view };
    VkFramebufferCreateInfo fci;
    memset(&fci, 0, sizeof fci);
    fci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    fci.renderPass = s_vk.render_pass;
    fci.attachmentCount = 2;
    fci.pAttachments = atts;
    fci.width = w;
    fci.height = h;
    fci.layers = 1;
    if (pfn_vkCreateFramebuffer(s_vk.device, &fci, NULL, &s_vk.fb) != VK_SUCCESS)
        return 0;

    s_vk.readback_size = (VkDeviceSize)w * h * 4u;
    if (!create_buffer(s_vk.readback_size, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                       VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                       &s_vk.readback_buf, &s_vk.readback_mem, &s_vk.readback_ptr))
        return 0;

    s_vk.rt_w = w;
    s_vk.rt_h = h;

    /* Transition newly created images to attachment layouts and clear once. */
    ensure_cmd_begin();
    cmd_barrier(s_vk.color_img, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                0, VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    VkClearColorValue cc;
    memset(&cc, 0, sizeof cc);
    VkImageSubresourceRange cr = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    pfn_vkCmdClearColorImage(s_vk.cmd, s_vk.color_img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &cc, 1, &cr);
    cmd_barrier(s_vk.color_img, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);

    cmd_barrier(s_vk.depth_img, VK_IMAGE_ASPECT_DEPTH_BIT,
                VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                0, 0, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
    flush_and_wait();
    return 1;
}

/* ---- GL -> Vulkan enum maps -------------------------------------------- */
static VkBlendFactor map_blend_factor(uint32_t gl)
{
    switch (gl) {
    case 0:      return VK_BLEND_FACTOR_ZERO;
    case 1:      return VK_BLEND_FACTOR_ONE;
    case 0x0300: return VK_BLEND_FACTOR_SRC_COLOR;
    case 0x0301: return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
    case 0x0302: return VK_BLEND_FACTOR_SRC_ALPHA;
    case 0x0303: return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    case 0x0304: return VK_BLEND_FACTOR_DST_ALPHA;
    case 0x0305: return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
    case 0x0306: return VK_BLEND_FACTOR_DST_COLOR;
    case 0x0307: return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
    case 0x0308: return VK_BLEND_FACTOR_SRC_ALPHA_SATURATE;
    case 0x8001: return VK_BLEND_FACTOR_CONSTANT_COLOR;
    case 0x8002: return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR;
    case 0x8003: return VK_BLEND_FACTOR_CONSTANT_ALPHA;
    case 0x8004: return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA;
    default:     return VK_BLEND_FACTOR_ONE;
    }
}

static VkBlendOp map_blend_op(uint32_t gl)
{
    switch (gl) {
    case 0x8006: return VK_BLEND_OP_ADD;
    case 0x8007: return VK_BLEND_OP_MIN;
    case 0x8008: return VK_BLEND_OP_MAX;
    case 0x800A: return VK_BLEND_OP_SUBTRACT;
    case 0x800B: return VK_BLEND_OP_REVERSE_SUBTRACT;
    default:     return VK_BLEND_OP_ADD;
    }
}

static VkCompareOp map_compare_op(uint32_t gl)
{
    if (gl >= 0x0200 && gl <= 0x0207)
        return (VkCompareOp)(gl - 0x0200);
    return VK_COMPARE_OP_ALWAYS;
}

static VkPipeline get_pipeline(const Nv2aRenderState *rs)
{
    PipelineKey k;
    memset(&k, 0, sizeof k);
    k.blend_enable = rs->blend_enable ? 1u : 0u;
    k.blend_src = rs->blend_src;
    k.blend_dst = rs->blend_dst;
    k.blend_eq = rs->blend_eq;
    k.depth_test = rs->depth_test_enable ? 1u : 0u;
    k.depth_write = rs->depth_write ? 1u : 0u;
    k.depth_func = rs->depth_func;
    k.color_mask = rs->color_mask;
    k.cull_enable = rs->cull_enable ? 1u : 0u;
    k.cull_face = rs->cull_face;
    k.front_face = rs->front_face;

    for (uint32_t i = 0; i < s_vk.pipeline_count; ++i) {
        if (memcmp(&s_vk.pipelines[i].key, &k, sizeof k) == 0)
            return s_vk.pipelines[i].pipeline;
    }

    VkPipelineShaderStageCreateInfo stages[2];
    memset(stages, 0, sizeof stages);
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = s_vk.vs_mod;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = s_vk.fs_mod;
    stages[1].pName = "main";

    VkVertexInputBindingDescription vbind = { 0, sizeof(VkNv2aVert), VK_VERTEX_INPUT_RATE_VERTEX };
    VkVertexInputAttributeDescription vattr[3] = {
        { 0, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 0 },
        { 1, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 16 },
        { 2, 0, VK_FORMAT_R32G32_SFLOAT,       32 },
    };
    VkPipelineVertexInputStateCreateInfo vi;
    memset(&vi, 0, sizeof vi);
    vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vi.vertexBindingDescriptionCount = 1;
    vi.pVertexBindingDescriptions = &vbind;
    vi.vertexAttributeDescriptionCount = 3;
    vi.pVertexAttributeDescriptions = vattr;

    VkPipelineInputAssemblyStateCreateInfo ia;
    memset(&ia, 0, sizeof ia);
    ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo vp;
    memset(&vp, 0, sizeof vp);
    vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vp.viewportCount = 1;
    vp.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rast;
    memset(&rast, 0, sizeof rast);
    rast.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rast.polygonMode = VK_POLYGON_MODE_FILL;
    rast.cullMode = VK_CULL_MODE_NONE;
    if (k.cull_enable) {
        if (k.cull_face == 0x0404) rast.cullMode = VK_CULL_MODE_FRONT_BIT;
        else if (k.cull_face == 0x0405) rast.cullMode = VK_CULL_MODE_BACK_BIT;
    }
    rast.frontFace = (k.front_face == 0x0900) ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rast.lineWidth = 1.0f;

    VkPipelineMultisampleStateCreateInfo ms;
    memset(&ms, 0, sizeof ms);
    ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineDepthStencilStateCreateInfo ds;
    memset(&ds, 0, sizeof ds);
    ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    ds.depthTestEnable = k.depth_test ? VK_TRUE : VK_FALSE;
    ds.depthWriteEnable = (k.depth_test && k.depth_write) ? VK_TRUE : VK_FALSE;
    ds.depthCompareOp = map_compare_op(k.depth_func);

    VkPipelineColorBlendAttachmentState ba;
    memset(&ba, 0, sizeof ba);
    ba.blendEnable = k.blend_enable ? VK_TRUE : VK_FALSE;
    ba.srcColorBlendFactor = map_blend_factor(k.blend_src);
    ba.dstColorBlendFactor = map_blend_factor(k.blend_dst);
    ba.colorBlendOp = map_blend_op(k.blend_eq);
    ba.srcAlphaBlendFactor = ba.srcColorBlendFactor;
    ba.dstAlphaBlendFactor = ba.dstColorBlendFactor;
    ba.alphaBlendOp = ba.colorBlendOp;
    /* NV2A color_mask: A=0x01000000 R=0x00010000 G=0x0100 B=0x01 */
    VkFlags cwm = 0;
    if (k.color_mask == 0) {
        cwm = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    } else {
        if (k.color_mask & 0x00010000u) cwm |= VK_COLOR_COMPONENT_R_BIT;
        if (k.color_mask & 0x00000100u) cwm |= VK_COLOR_COMPONENT_G_BIT;
        if (k.color_mask & 0x00000001u) cwm |= VK_COLOR_COMPONENT_B_BIT;
        if (k.color_mask & 0x01000000u) cwm |= VK_COLOR_COMPONENT_A_BIT;
    }
    ba.colorWriteMask = cwm;

    VkPipelineColorBlendStateCreateInfo cb;
    memset(&cb, 0, sizeof cb);
    cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cb.logicOp = VK_LOGIC_OP_COPY;
    cb.attachmentCount = 1;
    cb.pAttachments = &ba;

    VkDynamicState dyn_states[3] = {
        VK_DYNAMIC_STATE_VIEWPORT,
        VK_DYNAMIC_STATE_SCISSOR,
        VK_DYNAMIC_STATE_BLEND_CONSTANTS,
    };
    VkPipelineDynamicStateCreateInfo dyn;
    memset(&dyn, 0, sizeof dyn);
    dyn.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dyn.dynamicStateCount = 3;
    dyn.pDynamicStates = dyn_states;

    VkGraphicsPipelineCreateInfo pci;
    memset(&pci, 0, sizeof pci);
    pci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pci.stageCount = 2;
    pci.pStages = stages;
    pci.pVertexInputState = &vi;
    pci.pInputAssemblyState = &ia;
    pci.pViewportState = &vp;
    pci.pRasterizationState = &rast;
    pci.pMultisampleState = &ms;
    pci.pDepthStencilState = &ds;
    pci.pColorBlendState = &cb;
    pci.pDynamicState = &dyn;
    pci.layout = s_vk.pipe_layout;
    pci.renderPass = s_vk.render_pass;
    pci.basePipelineIndex = -1;

    VkPipeline pipe = VK_NULL_HANDLE;
    vk_check(pfn_vkCreateGraphicsPipelines(s_vk.device, VK_NULL_HANDLE, 1, &pci, NULL, &pipe),
             "vkCreateGraphicsPipelines");
    if (pipe && s_vk.pipeline_count < MAX_PIPELINES) {
        s_vk.pipelines[s_vk.pipeline_count].key = k;
        s_vk.pipelines[s_vk.pipeline_count].pipeline = pipe;
        s_vk.pipeline_count++;
    }
    return pipe;
}

/* ---- Texture cache ------------------------------------------------------ */
static uint64_t hash_u32_buf(const uint32_t *p, size_t count)
{
    uint64_t h = 14695981039346656037ULL;
    const uint64_t *p64 = (const uint64_t *)p;
    size_t n64 = count / 2u;
    for (size_t i = 0; i < n64; ++i) {
        h ^= p64[i];
        h *= 1099511628211ULL;
    }
    if (count & 1u) {
        h ^= p[count - 1u];
        h *= 1099511628211ULL;
    }
    return h;
}

static VkImageView get_texture_view(const Nv2aTexture *tex, float *out_dx, float *out_dy)
{
    if (out_dx) *out_dx = 0.0f;
    if (out_dy) *out_dy = 0.0f;
    if (!tex || !tex->width || !tex->height || tex->width > 4096 || tex->height > 4096)
        return s_vk.white_view;

    size_t pixels = (size_t)tex->width * tex->height;
    if (pixels > s_vk.decode_cap) {
        uint32_t *nb = (uint32_t *)realloc(s_vk.decode_buf, pixels * 4u);
        if (!nb) return s_vk.white_view;
        s_vk.decode_buf = nb;
        s_vk.decode_cap = pixels;
    }
    if (!nv2a_backend_decode_texture(tex, s_vk.decode_buf))
        return s_vk.white_view;

    float vdx = 0.0f, vdy = 0.0f;
    if (rct1sw_enhancements_get()->joycon_preview) {
        uint32_t nbytes = rct1sw_joycon_candidate_bytes(tex->width, tex->height, tex->color);
        if (nbytes) {
            uint32_t va = tex->offset;
            uint32_t low = va & 0x03FFFFFFu;
            if (((va >= 0x80000000u && va < 0x84000000u) || va < 0x04000000u) &&
                low + nbytes <= 0x04000000u) {
                const uint8_t *raw = (const uint8_t *)((uintptr_t)va + (uintptr_t)xbox_GetMemoryOffset());
                rct1sw_joycon_maybe_replace_tex(tex->width, tex->height, tex->color, raw,
                                                s_vk.decode_buf, &vdx, &vdy);
            }
        }
    }
    if (out_dx) *out_dx = vdx;
    if (out_dy) *out_dy = vdy;

    uint64_t h = hash_u32_buf(s_vk.decode_buf, pixels);
    int slot = -1;
    int empty = -1;
    int lru = 0;
    for (int i = 0; i < MAX_TEXTURES; ++i) {
        TexEntry *e = &s_vk.textures[i];
        if (e->image && e->offset == tex->offset &&
            e->width == tex->width && e->height == tex->height) {
            slot = i;
            break;
        }
        if (!e->image && empty < 0) empty = i;
        if (e->last_used < s_vk.textures[lru].last_used) lru = i;
    }

    if (slot >= 0 && s_vk.textures[slot].hash == h) {
        s_vk.textures[slot].last_used = ++s_vk.use_clock;
        s_vk.textures[slot].submit_gen = s_vk.submit_gen;
        if (out_dx) *out_dx = s_vk.textures[slot].vert_dx;
        if (out_dy) *out_dy = s_vk.textures[slot].vert_dy;
        return s_vk.textures[slot].view;
    }

    /* Need upload: ensure we are outside any render pass and have staging space. */
    VkDeviceSize bytes = (VkDeviceSize)pixels * 4u;
    if (bytes > UPLOAD_BUF_SIZE)
        return s_vk.white_view;

    int recreate = 0;
    if (slot < 0) {
        slot = (empty >= 0) ? empty : lru;
        recreate = 1;
    }
    TexEntry *e = &s_vk.textures[slot];
    if ((recreate && e->image && e->submit_gen == s_vk.submit_gen) ||
        (s_vk.upload_off + bytes > UPLOAD_BUF_SIZE)) {
        flush_and_wait();
    }

    end_render_pass_if_open();
    ensure_cmd_begin();

    if (recreate) {
        if (e->view) pfn_vkDestroyImageView(s_vk.device, e->view, NULL);
        if (e->image) pfn_vkDestroyImage(s_vk.device, e->image, NULL);
        if (e->memory) pfn_vkFreeMemory(s_vk.device, e->memory, NULL);
        memset(e, 0, sizeof *e);
        if (!create_image(tex->width, tex->height, VK_FORMAT_B8G8R8A8_UNORM,
                          VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                          VK_IMAGE_ASPECT_COLOR_BIT, &e->image, &e->memory, &e->view))
            return s_vk.white_view;
        e->offset = tex->offset;
        e->width = tex->width;
        e->height = tex->height;
    }
    e->pitch = tex->pitch;
    e->color = tex->color;
    e->hash = h;
    e->last_used = ++s_vk.use_clock;
    e->submit_gen = s_vk.submit_gen;
    e->vert_dx = vdx;
    e->vert_dy = vdy;

    VkDeviceSize off = (s_vk.upload_off + 15u) & ~(VkDeviceSize)15u;
    if (off + bytes > UPLOAD_BUF_SIZE) {
        flush_and_wait();
        ensure_cmd_begin();
        off = 0;
    }
    memcpy(s_vk.upload_ptr + off, s_vk.decode_buf, (size_t)bytes);
    s_vk.upload_off = off + bytes;

    cmd_barrier(e->image, VK_IMAGE_ASPECT_COLOR_BIT,
                recreate ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                recreate ? 0 : VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                recreate ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT : VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT);

    VkBufferImageCopy region;
    memset(&region, 0, sizeof region);
    region.bufferOffset = off;
    region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.imageSubresource.layerCount = 1;
    region.imageExtent.width = tex->width;
    region.imageExtent.height = tex->height;
    region.imageExtent.depth = 1;
    pfn_vkCmdCopyBufferToImage(s_vk.cmd, s_vk.upload_buf, e->image,
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

    cmd_barrier(e->image, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    return e->view;
}

/* ---- Nv2aBackend callbacks ---------------------------------------------- */
static void vk_clear(const Nv2aSurface *s, const Nv2aRenderState *rs,
                     uint32_t flags, uint32_t argb, uint32_t zstencil)
{
    (void)rs;
    if (!s_vk.active || !s || !s->width || !s->height)
        return;
    if (!ensure_render_target(s->width, s->height))
        return;
    s_vk.last_surf = *s;
    end_render_pass_if_open();
    ensure_cmd_begin();

    if (flags & 0xF0u) {
        cmd_barrier(s_vk.color_img, VK_IMAGE_ASPECT_COLOR_BIT,
                    VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                    VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        VkClearColorValue cc;
        cc.float32[0] = (float)((argb >> 16) & 0xFFu) / 255.0f;
        cc.float32[1] = (float)((argb >>  8) & 0xFFu) / 255.0f;
        cc.float32[2] = (float)( argb        & 0xFFu) / 255.0f;
        cc.float32[3] = (float)((argb >> 24) & 0xFFu) / 255.0f;
        VkImageSubresourceRange cr = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        pfn_vkCmdClearColorImage(s_vk.cmd, s_vk.color_img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &cc, 1, &cr);
        cmd_barrier(s_vk.color_img, VK_IMAGE_ASPECT_COLOR_BIT,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                    VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                    VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
        s_vk.surface_dirty = 1;
    }
    if (flags & 0x01u) {
        cmd_barrier(s_vk.depth_img, VK_IMAGE_ASPECT_DEPTH_BIT,
                    VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    0, VK_ACCESS_TRANSFER_WRITE_BIT,
                    VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        VkClearDepthStencilValue cd;
        cd.depth = (float)(zstencil >> 8) / 16777215.0f;
        cd.stencil = zstencil & 0xFFu;
        VkImageSubresourceRange dr = { VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1 };
        pfn_vkCmdClearDepthStencilImage(s_vk.cmd, s_vk.depth_img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &cd, 1, &dr);
        cmd_barrier(s_vk.depth_img, VK_IMAGE_ASPECT_DEPTH_BIT,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                    VK_ACCESS_TRANSFER_WRITE_BIT, 0,
                    VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
    }
    s_vk.clears++;
}

static void vk_draw(const Nv2aSurface *s, const Nv2aBatch *b)
{
    if (!s_vk.active || !s || !b || !b->count || !b->vertices || !b->state)
        return;
    if (!ensure_render_target(s->width, s->height))
        return;
    s_vk.last_surf = *s;

    VkDeviceSize vbytes = (VkDeviceSize)b->count * sizeof(VkNv2aVert);
    if (vbytes > VBUF_SIZE)
        return;
    if (s_vk.vbuf_off + vbytes > VBUF_SIZE || s_vk.ds_used >= MAX_DESC_SETS - 16)
        flush_and_wait();

    float tex_dx = 0.0f, tex_dy = 0.0f;
    VkImageView tex_view = get_texture_view(b->texture, &tex_dx, &tex_dy);

    VkPipeline pipe = get_pipeline(b->state);
    if (!pipe)
        return;

    /* Sampler index: bit0=linear, bit1=clamp_u, bit2=clamp_v */
    int samp_idx = 0;
    if (b->texture) {
        uint32_t mag = (b->texture->filter >> 24) & 0x0Fu;
        if (mag == 2u) samp_idx |= 1;
        if (b->texture->addr_u == 3u) samp_idx |= 2;
        if (b->texture->addr_v == 3u) samp_idx |= 4;
    }

    VkDescriptorSet ds = VK_NULL_HANDLE;
    VkDescriptorSetAllocateInfo dsai;
    memset(&dsai, 0, sizeof dsai);
    dsai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    dsai.descriptorPool = s_vk.ds_pool;
    dsai.descriptorSetCount = 1;
    dsai.pSetLayouts = &s_vk.ds_layout;
    if (pfn_vkAllocateDescriptorSets(s_vk.device, &dsai, &ds) != VK_SUCCESS) {
        flush_and_wait();
        if (pfn_vkAllocateDescriptorSets(s_vk.device, &dsai, &ds) != VK_SUCCESS)
            return;
    }
    s_vk.ds_used++;

    VkDescriptorImageInfo dii = { s_vk.samplers[samp_idx], tex_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkWriteDescriptorSet wds;
    memset(&wds, 0, sizeof wds);
    wds.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    wds.dstSet = ds;
    wds.dstBinding = 0;
    wds.descriptorCount = 1;
    wds.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    wds.pImageInfo = &dii;
    pfn_vkUpdateDescriptorSets(s_vk.device, 1, &wds, 0, NULL);

    /* Convert vertices to Vulkan NDC */
    VkDeviceSize voff = s_vk.vbuf_off;
    VkNv2aVert *dst = (VkNv2aVert *)(s_vk.vbuf_ptr + voff);
    float inv_w = 2.0f / (float)s->width;
    float inv_h = 2.0f / (float)s->height;
    float inv_tw = (b->texture && b->texture->width) ? (1.0f / (float)b->texture->width) : 0.0f;
    float inv_th = (b->texture && b->texture->height) ? (1.0f / (float)b->texture->height) : 0.0f;
    float z_scale = (b->state->depth_max > 1.0f) ? (1.0f / b->state->depth_max) : 1.0f;

    for (uint32_t i = 0; i < b->count; ++i) {
        const Nv2aVertex *v = &b->vertices[i];
        float z = v->z * z_scale;
        if (z < 0.0f) z = 0.0f;
        if (z > 1.0f) z = 1.0f;
        dst[i].pos[0] = (v->x + tex_dx) * inv_w - 1.0f;
        dst[i].pos[1] = (v->y + tex_dy) * inv_h - 1.0f;
        dst[i].pos[2] = z;
        dst[i].pos[3] = 1.0f;
        uint32_t d = v->diffuse;
        dst[i].col[0] = (float)((d >> 16) & 0xFFu) / 255.0f;
        dst[i].col[1] = (float)((d >>  8) & 0xFFu) / 255.0f;
        dst[i].col[2] = (float)( d        & 0xFFu) / 255.0f;
        dst[i].col[3] = (float)((d >> 24) & 0xFFu) / 255.0f;
        dst[i].uv[0]  = v->u * inv_tw;
        dst[i].uv[1]  = v->v * inv_th;
    }
    s_vk.vbuf_off += vbytes;

    ensure_cmd_begin();
    if (!s_vk.in_render_pass) {
        VkRenderPassBeginInfo rpbi;
        memset(&rpbi, 0, sizeof rpbi);
        rpbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        rpbi.renderPass = s_vk.render_pass;
        rpbi.framebuffer = s_vk.fb;
        rpbi.renderArea.extent.width = s_vk.rt_w;
        rpbi.renderArea.extent.height = s_vk.rt_h;
        pfn_vkCmdBeginRenderPass(s_vk.cmd, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
        s_vk.in_render_pass = 1;
    }

    VkViewport vp = { 0.0f, 0.0f, (float)s_vk.rt_w, (float)s_vk.rt_h, 0.0f, 1.0f };
    VkRect2D sc = { { 0, 0 }, { s_vk.rt_w, s_vk.rt_h } };
    float bc[4] = {
        (float)((b->state->blend_color >> 16) & 0xFFu) / 255.0f,
        (float)((b->state->blend_color >>  8) & 0xFFu) / 255.0f,
        (float)( b->state->blend_color        & 0xFFu) / 255.0f,
        (float)((b->state->blend_color >> 24) & 0xFFu) / 255.0f,
    };
    VkNv2aPush pc;
    pc.alpha_enable = b->state->alpha_test_enable ? 1u : 0u;
    pc.alpha_func = (b->state->alpha_func >= 0x200u && b->state->alpha_func <= 0x207u)
                    ? (b->state->alpha_func - 0x200u) : 7u;
    pc.alpha_ref = (float)(b->state->alpha_ref & 0xFFu) / 255.0f;
    pc.pad = 0;

    pfn_vkCmdBindPipeline(s_vk.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    pfn_vkCmdSetViewport(s_vk.cmd, 0, 1, &vp);
    pfn_vkCmdSetScissor(s_vk.cmd, 0, 1, &sc);
    pfn_vkCmdSetBlendConstants(s_vk.cmd, bc);
    pfn_vkCmdBindDescriptorSets(s_vk.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s_vk.pipe_layout, 0, 1, &ds, 0, NULL);
    pfn_vkCmdPushConstants(s_vk.cmd, s_vk.pipe_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
    pfn_vkCmdBindVertexBuffers(s_vk.cmd, 0, 1, &s_vk.vbuf, &voff);
    pfn_vkCmdDraw(s_vk.cmd, b->count, 1, 0, 0);

    s_vk.surface_dirty = 1;
    s_vk.draws++;
}

static void vk_present_sync(void)
{
    if (!s_vk.active || !s_vk.color_img || !s_vk.surface_dirty || !s_vk.last_surf.color_va)
        return;

    end_render_pass_if_open();
    ensure_cmd_begin();

    cmd_barrier(s_vk.color_img, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);

    VkBufferImageCopy region;
    memset(&region, 0, sizeof region);
    region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.imageSubresource.layerCount = 1;
    region.imageExtent.width = s_vk.rt_w;
    region.imageExtent.height = s_vk.rt_h;
    region.imageExtent.depth = 1;
    pfn_vkCmdCopyImageToBuffer(s_vk.cmd, s_vk.color_img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                               s_vk.readback_buf, 1, &region);

    cmd_barrier(s_vk.color_img, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);

    flush_and_wait();

    /* Copy BGRA8 pixels back into guest surface memory for window present / PPM capture. */
    uint8_t *dst_base = (uint8_t *)((uintptr_t)s_vk.last_surf.color_va + (uintptr_t)xbox_GetMemoryOffset());
    const uint32_t *src = (const uint32_t *)s_vk.readback_ptr;
    uint32_t w = s_vk.rt_w, h = s_vk.rt_h;
    uint32_t pitch = s_vk.last_surf.pitch;
    uint32_t bpp = s_vk.last_surf.bytes_per_pixel;

    for (uint32_t y = 0; y < h; ++y) {
        uint8_t *row = dst_base + (size_t)y * pitch;
        const uint32_t *srow = src + (size_t)y * w;
        if (bpp == 4) {
            memcpy(row, srow, (size_t)w * 4u);
        } else if (bpp == 2) {
            uint16_t *d16 = (uint16_t *)row;
            for (uint32_t x = 0; x < w; ++x) {
                uint32_t v = srow[x];
                uint16_t r = (uint16_t)((v >> 19) & 0x1Fu);
                uint16_t g = (uint16_t)((v >> 10) & 0x3Fu);
                uint16_t b = (uint16_t)((v >>  3) & 0x1Fu);
                d16[x] = (uint16_t)((r << 11) | (g << 5) | b);
            }
        }
    }
    s_vk.surface_dirty = 0;
}

static void vk_flip(void)
{
    s_vk.flips++;
}

static const Nv2aBackend s_vk_backend = {
    vk_clear,
    vk_draw,
    vk_flip,
};

/* ---- Init / Shutdown ---------------------------------------------------- */
#define LOAD_GLOBAL(fn) do { pfn_##fn = (PFN_##fn)s_vk.get_proc(NULL, #fn); if (!pfn_##fn) return 0; } while (0)
#define LOAD_INST(fn)   do { pfn_##fn = (PFN_##fn)s_vk.get_proc(s_vk.instance, #fn); if (!pfn_##fn) return 0; } while (0)

int vk_nv2a_init(int enable_validation)
{
    if (s_vk.active)
        return 1;
    memset(&s_vk, 0, sizeof s_vk);

    s_vk.lib = vk_open_lib();
    if (!s_vk.lib) {
        fprintf(stderr, "[VK] vulkan-1 library not found\n");
        return 0;
    }
    s_vk.get_proc = (PFN_vkGetInstanceProcAddr)vk_sym(s_vk.lib, "vkGetInstanceProcAddr");
    if (!s_vk.get_proc) {
        vk_close_lib(s_vk.lib);
        return 0;
    }

    LOAD_GLOBAL(vkEnumerateInstanceLayerProperties);
    LOAD_GLOBAL(vkEnumerateInstanceExtensionProperties);
    LOAD_GLOBAL(vkCreateInstance);

    const char *layers[1];
    uint32_t layer_count = 0;
    const char *exts[1];
    uint32_t ext_count = 0;

    if (enable_validation) {
        uint32_t n = 0;
        if (pfn_vkEnumerateInstanceLayerProperties(&n, NULL) == VK_SUCCESS && n > 0) {
            VkLayerProperties *props = (VkLayerProperties *)calloc(n, sizeof *props);
            if (props && pfn_vkEnumerateInstanceLayerProperties(&n, props) == VK_SUCCESS) {
                for (uint32_t i = 0; i < n; ++i) {
                    if (strcmp(props[i].layerName, "VK_LAYER_KHRONOS_validation") == 0) {
                        layers[layer_count++] = "VK_LAYER_KHRONOS_validation";
                        s_vk.validation_layer_on = 1;
                        break;
                    }
                }
            }
            free(props);
        }
        uint32_t en = 0;
        if (pfn_vkEnumerateInstanceExtensionProperties(NULL, &en, NULL) == VK_SUCCESS && en > 0) {
            VkExtensionProperties *eprops = (VkExtensionProperties *)calloc(en, sizeof *eprops);
            if (eprops && pfn_vkEnumerateInstanceExtensionProperties(NULL, &en, eprops) == VK_SUCCESS) {
                for (uint32_t i = 0; i < en; ++i) {
                    if (strcmp(eprops[i].extensionName, "VK_EXT_debug_utils") == 0) {
                        exts[ext_count++] = "VK_EXT_debug_utils";
                        break;
                    }
                }
            }
            free(eprops);
        }
    }

    VkApplicationInfo app;
    memset(&app, 0, sizeof app);
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "rct1-sw";
    app.applicationVersion = VK_MAKE_VERSION(0, 3, 0);
    app.pEngineName = "xboxrecomp-nv2a-vk";
    app.engineVersion = VK_MAKE_VERSION(0, 3, 0);
    app.apiVersion = VK_MAKE_VERSION(1, 0, 0);

    VkInstanceCreateInfo ici;
    memset(&ici, 0, sizeof ici);
    ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ici.pApplicationInfo = &app;
    ici.enabledLayerCount = layer_count;
    ici.ppEnabledLayerNames = layer_count ? layers : NULL;
    ici.enabledExtensionCount = ext_count;
    ici.ppEnabledExtensionNames = ext_count ? exts : NULL;

    if (pfn_vkCreateInstance(&ici, NULL, &s_vk.instance) != VK_SUCCESS) {
        fprintf(stderr, "[VK] vkCreateInstance failed\n");
        vk_nv2a_shutdown();
        return 0;
    }

    LOAD_INST(vkDestroyInstance);
    LOAD_INST(vkEnumeratePhysicalDevices);
    LOAD_INST(vkGetPhysicalDeviceProperties);
    LOAD_INST(vkGetPhysicalDeviceQueueFamilyProperties);
    LOAD_INST(vkGetPhysicalDeviceMemoryProperties);
    LOAD_INST(vkCreateDevice);
    LOAD_INST(vkDestroyDevice);
    LOAD_INST(vkGetDeviceQueue);
    LOAD_INST(vkDeviceWaitIdle);
    LOAD_INST(vkAllocateMemory);
    LOAD_INST(vkFreeMemory);
    LOAD_INST(vkMapMemory);
    LOAD_INST(vkUnmapMemory);
    LOAD_INST(vkCreateBuffer);
    LOAD_INST(vkDestroyBuffer);
    LOAD_INST(vkGetBufferMemoryRequirements);
    LOAD_INST(vkBindBufferMemory);
    LOAD_INST(vkCreateImage);
    LOAD_INST(vkDestroyImage);
    LOAD_INST(vkGetImageMemoryRequirements);
    LOAD_INST(vkBindImageMemory);
    LOAD_INST(vkCreateImageView);
    LOAD_INST(vkDestroyImageView);
    LOAD_INST(vkCreateSampler);
    LOAD_INST(vkDestroySampler);
    LOAD_INST(vkCreateShaderModule);
    LOAD_INST(vkDestroyShaderModule);
    LOAD_INST(vkCreateDescriptorSetLayout);
    LOAD_INST(vkDestroyDescriptorSetLayout);
    LOAD_INST(vkCreateDescriptorPool);
    LOAD_INST(vkDestroyDescriptorPool);
    LOAD_INST(vkResetDescriptorPool);
    LOAD_INST(vkAllocateDescriptorSets);
    LOAD_INST(vkUpdateDescriptorSets);
    LOAD_INST(vkCreatePipelineLayout);
    LOAD_INST(vkDestroyPipelineLayout);
    LOAD_INST(vkCreateRenderPass);
    LOAD_INST(vkDestroyRenderPass);
    LOAD_INST(vkCreateFramebuffer);
    LOAD_INST(vkDestroyFramebuffer);
    LOAD_INST(vkCreateGraphicsPipelines);
    LOAD_INST(vkDestroyPipeline);
    LOAD_INST(vkCreateCommandPool);
    LOAD_INST(vkDestroyCommandPool);
    LOAD_INST(vkAllocateCommandBuffers);
    LOAD_INST(vkResetCommandBuffer);
    LOAD_INST(vkBeginCommandBuffer);
    LOAD_INST(vkEndCommandBuffer);
    LOAD_INST(vkCreateFence);
    LOAD_INST(vkDestroyFence);
    LOAD_INST(vkResetFences);
    LOAD_INST(vkWaitForFences);
    LOAD_INST(vkQueueSubmit);
    LOAD_INST(vkCmdPipelineBarrier);
    LOAD_INST(vkCmdClearColorImage);
    LOAD_INST(vkCmdClearDepthStencilImage);
    LOAD_INST(vkCmdCopyBufferToImage);
    LOAD_INST(vkCmdCopyImageToBuffer);
    LOAD_INST(vkCmdBeginRenderPass);
    LOAD_INST(vkCmdEndRenderPass);
    LOAD_INST(vkCmdBindPipeline);
    LOAD_INST(vkCmdSetViewport);
    LOAD_INST(vkCmdSetScissor);
    LOAD_INST(vkCmdSetBlendConstants);
    LOAD_INST(vkCmdBindDescriptorSets);
    LOAD_INST(vkCmdPushConstants);
    LOAD_INST(vkCmdBindVertexBuffers);
    LOAD_INST(vkCmdDraw);

    if (ext_count > 0) {
        pfn_vkCreateDebugUtilsMessengerEXT = (PFN_vkCreateDebugUtilsMessengerEXT)
            s_vk.get_proc(s_vk.instance, "vkCreateDebugUtilsMessengerEXT");
        pfn_vkDestroyDebugUtilsMessengerEXT = (PFN_vkDestroyDebugUtilsMessengerEXT)
            s_vk.get_proc(s_vk.instance, "vkDestroyDebugUtilsMessengerEXT");
        if (pfn_vkCreateDebugUtilsMessengerEXT) {
            VkDebugUtilsMessengerCreateInfoEXT dci;
            memset(&dci, 0, sizeof dci);
            dci.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
            dci.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT |
                                  VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT;
            dci.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                              VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                              VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
            dci.pfnUserCallback = debug_callback;
            pfn_vkCreateDebugUtilsMessengerEXT(s_vk.instance, &dci, NULL, &s_vk.messenger);
        }
    }

    uint32_t dev_count = 0;
    pfn_vkEnumeratePhysicalDevices(s_vk.instance, &dev_count, NULL);
    if (!dev_count) {
        fprintf(stderr, "[VK] No Vulkan physical devices found\n");
        vk_nv2a_shutdown();
        return 0;
    }
    VkPhysicalDevice devs[16];
    if (dev_count > 16) dev_count = 16;
    pfn_vkEnumeratePhysicalDevices(s_vk.instance, &dev_count, devs);

    s_vk.phys = devs[0];
    VkPhysicalDeviceProperties chosen_props;
    pfn_vkGetPhysicalDeviceProperties(devs[0], &chosen_props);
    for (uint32_t i = 0; i < dev_count; ++i) {
        VkPhysicalDeviceProperties p;
        pfn_vkGetPhysicalDeviceProperties(devs[i], &p);
        if (p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) {
            s_vk.phys = devs[i];
            chosen_props = p;
            break;
        }
    }
    snprintf(s_vk.device_name, sizeof s_vk.device_name, "%s", chosen_props.deviceName);
    pfn_vkGetPhysicalDeviceMemoryProperties(s_vk.phys, &s_vk.mem_props);

    uint32_t qf_count = 0;
    pfn_vkGetPhysicalDeviceQueueFamilyProperties(s_vk.phys, &qf_count, NULL);
    VkQueueFamilyProperties qfs[32];
    if (qf_count > 32) qf_count = 32;
    pfn_vkGetPhysicalDeviceQueueFamilyProperties(s_vk.phys, &qf_count, qfs);
    s_vk.queue_family = UINT32_MAX;
    for (uint32_t i = 0; i < qf_count; ++i) {
        if (qfs[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
            s_vk.queue_family = i;
            break;
        }
    }
    if (s_vk.queue_family == UINT32_MAX) {
        vk_nv2a_shutdown();
        return 0;
    }

    float qprio = 1.0f;
    VkDeviceQueueCreateInfo qci;
    memset(&qci, 0, sizeof qci);
    qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    qci.queueFamilyIndex = s_vk.queue_family;
    qci.queueCount = 1;
    qci.pQueuePriorities = &qprio;

    VkDeviceCreateInfo dci;
    memset(&dci, 0, sizeof dci);
    dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    if (pfn_vkCreateDevice(s_vk.phys, &dci, NULL, &s_vk.device) != VK_SUCCESS) {
        vk_nv2a_shutdown();
        return 0;
    }
    pfn_vkGetDeviceQueue(s_vk.device, s_vk.queue_family, 0, &s_vk.queue);

    /* Command pool + command buffer + fence */
    VkCommandPoolCreateInfo cpci;
    memset(&cpci, 0, sizeof cpci);
    cpci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    cpci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    cpci.queueFamilyIndex = s_vk.queue_family;
    if (pfn_vkCreateCommandPool(s_vk.device, &cpci, NULL, &s_vk.cmd_pool) != VK_SUCCESS) {
        vk_nv2a_shutdown();
        return 0;
    }

    VkCommandBufferAllocateInfo cbai;
    memset(&cbai, 0, sizeof cbai);
    cbai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cbai.commandPool = s_vk.cmd_pool;
    cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cbai.commandBufferCount = 1;
    if (pfn_vkAllocateCommandBuffers(s_vk.device, &cbai, &s_vk.cmd) != VK_SUCCESS) {
        vk_nv2a_shutdown();
        return 0;
    }

    VkFenceCreateInfo fci;
    memset(&fci, 0, sizeof fci);
    fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    if (pfn_vkCreateFence(s_vk.device, &fci, NULL, &s_vk.fence) != VK_SUCCESS) {
        vk_nv2a_shutdown();
        return 0;
    }

    /* Shader modules */
    VkShaderModuleCreateInfo smci;
    memset(&smci, 0, sizeof smci);
    smci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    smci.codeSize = sizeof(vk_nv2a_vs_spv);
    smci.pCode = vk_nv2a_vs_spv;
    if (pfn_vkCreateShaderModule(s_vk.device, &smci, NULL, &s_vk.vs_mod) != VK_SUCCESS) {
        vk_nv2a_shutdown();
        return 0;
    }
    smci.codeSize = sizeof(vk_nv2a_fs_spv);
    smci.pCode = vk_nv2a_fs_spv;
    if (pfn_vkCreateShaderModule(s_vk.device, &smci, NULL, &s_vk.fs_mod) != VK_SUCCESS) {
        vk_nv2a_shutdown();
        return 0;
    }

    /* Descriptor set layout + pool + pipeline layout */
    VkDescriptorSetLayoutBinding dsb = { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL };
    VkDescriptorSetLayoutCreateInfo dslci;
    memset(&dslci, 0, sizeof dslci);
    dslci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    dslci.bindingCount = 1;
    dslci.pBindings = &dsb;
    if (pfn_vkCreateDescriptorSetLayout(s_vk.device, &dslci, NULL, &s_vk.ds_layout) != VK_SUCCESS) {
        vk_nv2a_shutdown();
        return 0;
    }

    VkDescriptorPoolSize dps = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, MAX_DESC_SETS };
    VkDescriptorPoolCreateInfo dpci;
    memset(&dpci, 0, sizeof dpci);
    dpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    dpci.maxSets = MAX_DESC_SETS;
    dpci.poolSizeCount = 1;
    dpci.pPoolSizes = &dps;
    if (pfn_vkCreateDescriptorPool(s_vk.device, &dpci, NULL, &s_vk.ds_pool) != VK_SUCCESS) {
        vk_nv2a_shutdown();
        return 0;
    }

    VkPushConstantRange pcr = { VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(VkNv2aPush) };
    VkPipelineLayoutCreateInfo plci;
    memset(&plci, 0, sizeof plci);
    plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    plci.setLayoutCount = 1;
    plci.pSetLayouts = &s_vk.ds_layout;
    plci.pushConstantRangeCount = 1;
    plci.pPushConstantRanges = &pcr;
    if (pfn_vkCreatePipelineLayout(s_vk.device, &plci, NULL, &s_vk.pipe_layout) != VK_SUCCESS) {
        vk_nv2a_shutdown();
        return 0;
    }

    /* Render pass (LOAD_OP_LOAD, color + depth) */
    VkAttachmentDescription atts[2];
    memset(atts, 0, sizeof atts);
    atts[0].format = VK_FORMAT_B8G8R8A8_UNORM;
    atts[0].samples = VK_SAMPLE_COUNT_1_BIT;
    atts[0].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    atts[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    atts[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    atts[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    atts[0].initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    atts[0].finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    atts[1].format = VK_FORMAT_D32_SFLOAT;
    atts[1].samples = VK_SAMPLE_COUNT_1_BIT;
    atts[1].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    atts[1].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    atts[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    atts[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    atts[1].initialLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    atts[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

    VkAttachmentReference cref = { 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
    VkAttachmentReference dref = { 1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };
    VkSubpassDescription sub;
    memset(&sub, 0, sizeof sub);
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 1;
    sub.pColorAttachments = &cref;
    sub.pDepthStencilAttachment = &dref;

    VkRenderPassCreateInfo rpci;
    memset(&rpci, 0, sizeof rpci);
    rpci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    rpci.attachmentCount = 2;
    rpci.pAttachments = atts;
    rpci.subpassCount = 1;
    rpci.pSubpasses = &sub;
    if (pfn_vkCreateRenderPass(s_vk.device, &rpci, NULL, &s_vk.render_pass) != VK_SUCCESS) {
        vk_nv2a_shutdown();
        return 0;
    }

    /* Vertex + upload staging buffers */
    if (!create_buffer(VBUF_SIZE, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                       VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                       &s_vk.vbuf, &s_vk.vbuf_mem, (void **)&s_vk.vbuf_ptr) ||
        !create_buffer(UPLOAD_BUF_SIZE, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                       VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                       &s_vk.upload_buf, &s_vk.upload_mem, (void **)&s_vk.upload_ptr)) {
        vk_nv2a_shutdown();
        return 0;
    }

    /* 8 sampler variants */
    for (int i = 0; i < 8; ++i) {
        VkSamplerCreateInfo sci;
        memset(&sci, 0, sizeof sci);
        sci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        sci.magFilter = (i & 1) ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
        sci.minFilter = (i & 1) ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
        sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        sci.addressModeU = (i & 2) ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE : VK_SAMPLER_ADDRESS_MODE_REPEAT;
        sci.addressModeV = (i & 4) ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE : VK_SAMPLER_ADDRESS_MODE_REPEAT;
        sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sci.borderColor = VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
        if (pfn_vkCreateSampler(s_vk.device, &sci, NULL, &s_vk.samplers[i]) != VK_SUCCESS) {
            vk_nv2a_shutdown();
            return 0;
        }
    }

    /* 1x1 opaque white texture */
    if (!create_image(1, 1, VK_FORMAT_B8G8R8A8_UNORM,
                      VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                      VK_IMAGE_ASPECT_COLOR_BIT, &s_vk.white_img, &s_vk.white_mem, &s_vk.white_view)) {
        vk_nv2a_shutdown();
        return 0;
    }
    *(uint32_t *)s_vk.upload_ptr = 0xFFFFFFFFu;
    ensure_cmd_begin();
    cmd_barrier(s_vk.white_img, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                0, VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    VkBufferImageCopy wr;
    memset(&wr, 0, sizeof wr);
    wr.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    wr.imageSubresource.layerCount = 1;
    wr.imageExtent.width = 1;
    wr.imageExtent.height = 1;
    wr.imageExtent.depth = 1;
    pfn_vkCmdCopyBufferToImage(s_vk.cmd, s_vk.upload_buf, s_vk.white_img,
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &wr);
    cmd_barrier(s_vk.white_img, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    flush_and_wait();

    s_vk.active = 1;
    nv2a_backend_register_with_present_sync(&s_vk_backend, vk_present_sync);
    printf("[VK] Initialized NV2A Vulkan backend on '%s' (validation_layer=%s)\n",
           s_vk.device_name, s_vk.validation_layer_on ? "on" : "unavailable");
    return 1;
}

void vk_nv2a_print_summary(void)
{
    if (!s_vk.active)
        return;
    printf("[VK] Summary: device='%s' draws=%u clears=%u flips=%u validation_layer=%s validation_errors=%u\n",
           s_vk.device_name, s_vk.draws, s_vk.clears, s_vk.flips,
           s_vk.validation_layer_on ? "on" : "unavailable", s_vk.validation_errors);
    fflush(stdout);
}

void vk_nv2a_shutdown(void)
{
    if (s_vk.active) {
        nv2a_backend_register(NULL);
        vk_nv2a_print_summary();
    }
    if (s_vk.device) {
        pfn_vkDeviceWaitIdle(s_vk.device);
        destroy_render_target();
        for (uint32_t i = 0; i < s_vk.pipeline_count; ++i)
            if (s_vk.pipelines[i].pipeline) pfn_vkDestroyPipeline(s_vk.device, s_vk.pipelines[i].pipeline, NULL);
        for (int i = 0; i < MAX_TEXTURES; ++i) {
            if (s_vk.textures[i].view) pfn_vkDestroyImageView(s_vk.device, s_vk.textures[i].view, NULL);
            if (s_vk.textures[i].image) pfn_vkDestroyImage(s_vk.device, s_vk.textures[i].image, NULL);
            if (s_vk.textures[i].memory) pfn_vkFreeMemory(s_vk.device, s_vk.textures[i].memory, NULL);
        }
        if (s_vk.white_view) pfn_vkDestroyImageView(s_vk.device, s_vk.white_view, NULL);
        if (s_vk.white_img) pfn_vkDestroyImage(s_vk.device, s_vk.white_img, NULL);
        if (s_vk.white_mem) pfn_vkFreeMemory(s_vk.device, s_vk.white_mem, NULL);
        for (int i = 0; i < 8; ++i)
            if (s_vk.samplers[i]) pfn_vkDestroySampler(s_vk.device, s_vk.samplers[i], NULL);
        if (s_vk.vbuf_ptr) pfn_vkUnmapMemory(s_vk.device, s_vk.vbuf_mem);
        if (s_vk.vbuf) pfn_vkDestroyBuffer(s_vk.device, s_vk.vbuf, NULL);
        if (s_vk.vbuf_mem) pfn_vkFreeMemory(s_vk.device, s_vk.vbuf_mem, NULL);
        if (s_vk.upload_ptr) pfn_vkUnmapMemory(s_vk.device, s_vk.upload_mem);
        if (s_vk.upload_buf) pfn_vkDestroyBuffer(s_vk.device, s_vk.upload_buf, NULL);
        if (s_vk.upload_mem) pfn_vkFreeMemory(s_vk.device, s_vk.upload_mem, NULL);
        if (s_vk.render_pass) pfn_vkDestroyRenderPass(s_vk.device, s_vk.render_pass, NULL);
        if (s_vk.pipe_layout) pfn_vkDestroyPipelineLayout(s_vk.device, s_vk.pipe_layout, NULL);
        if (s_vk.ds_pool) pfn_vkDestroyDescriptorPool(s_vk.device, s_vk.ds_pool, NULL);
        if (s_vk.ds_layout) pfn_vkDestroyDescriptorSetLayout(s_vk.device, s_vk.ds_layout, NULL);
        if (s_vk.vs_mod) pfn_vkDestroyShaderModule(s_vk.device, s_vk.vs_mod, NULL);
        if (s_vk.fs_mod) pfn_vkDestroyShaderModule(s_vk.device, s_vk.fs_mod, NULL);
        if (s_vk.fence) pfn_vkDestroyFence(s_vk.device, s_vk.fence, NULL);
        if (s_vk.cmd_pool) pfn_vkDestroyCommandPool(s_vk.device, s_vk.cmd_pool, NULL);
        pfn_vkDestroyDevice(s_vk.device, NULL);
    }
    if (s_vk.messenger && pfn_vkDestroyDebugUtilsMessengerEXT)
        pfn_vkDestroyDebugUtilsMessengerEXT(s_vk.instance, s_vk.messenger, NULL);
    if (s_vk.instance && pfn_vkDestroyInstance)
        pfn_vkDestroyInstance(s_vk.instance, NULL);
    free(s_vk.decode_buf);
    vk_close_lib(s_vk.lib);
    memset(&s_vk, 0, sizeof s_vk);
}

int vk_nv2a_active(void) { return s_vk.active; }
uint32_t vk_nv2a_validation_errors(void) { return s_vk.validation_errors; }
uint32_t vk_nv2a_draw_count(void) { return s_vk.draws; }
uint32_t vk_nv2a_clear_count(void) { return s_vk.clears; }
uint32_t vk_nv2a_flip_count(void) { return s_vk.flips; }
const char *vk_nv2a_device_name(void) { return s_vk.device_name; }
