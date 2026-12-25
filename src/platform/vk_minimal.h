/* Minimal Vulkan 1.0 + VK_EXT_debug_utils C ABI definitions for dynamic loading.
 * Avoids requiring a compile-time Vulkan SDK installation on PC hosts. */
#pragma once

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32)
#define VKAPI_CALL __stdcall
#else
#define VKAPI_CALL
#endif

typedef uint32_t VkFlags;
typedef uint32_t VkBool32;
typedef uint64_t VkDeviceSize;
typedef uint32_t VkSampleMask;

#define VK_TRUE  1u
#define VK_FALSE 0u
#define VK_NULL_HANDLE 0
#define VK_WHOLE_SIZE (~0ULL)
#define VK_QUEUE_FAMILY_IGNORED (~0u)
#define VK_MAKE_VERSION(maj, min, pat) (((uint32_t)(maj) << 22) | ((uint32_t)(min) << 12) | (uint32_t)(pat))

/* Dispatchable handles (pointers) */
typedef struct VkInstance_T       *VkInstance;
typedef struct VkPhysicalDevice_T *VkPhysicalDevice;
typedef struct VkDevice_T         *VkDevice;
typedef struct VkQueue_T          *VkQueue;
typedef struct VkCommandBuffer_T  *VkCommandBuffer;

/* Non-dispatchable handles (always 64-bit) */
typedef uint64_t VkDeviceMemory;
typedef uint64_t VkBuffer;
typedef uint64_t VkImage;
typedef uint64_t VkImageView;
typedef uint64_t VkSampler;
typedef uint64_t VkShaderModule;
typedef uint64_t VkPipelineCache;
typedef uint64_t VkPipelineLayout;
typedef uint64_t VkPipeline;
typedef uint64_t VkRenderPass;
typedef uint64_t VkFramebuffer;
typedef uint64_t VkDescriptorSetLayout;
typedef uint64_t VkDescriptorPool;
typedef uint64_t VkDescriptorSet;
typedef uint64_t VkCommandPool;
typedef uint64_t VkFence;
typedef uint64_t VkSemaphore;
typedef uint64_t VkDebugUtilsMessengerEXT;

typedef int32_t VkResult;
#define VK_SUCCESS 0

typedef int32_t VkStructureType;
#define VK_STRUCTURE_TYPE_APPLICATION_INFO                         0
#define VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO                     1
#define VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO                 2
#define VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO                       3
#define VK_STRUCTURE_TYPE_SUBMIT_INFO                              4
#define VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO                     5
#define VK_STRUCTURE_TYPE_FENCE_CREATE_INFO                        8
#define VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO                       12
#define VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO                        14
#define VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO                   15
#define VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO                16
#define VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO        18
#define VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO  19
#define VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO 20
#define VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO      22
#define VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO 23
#define VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO   24
#define VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO 25
#define VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO   26
#define VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO       27
#define VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO            28
#define VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO              30
#define VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO                      31
#define VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO        32
#define VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO              33
#define VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO             34
#define VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET                     35
#define VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO                  37
#define VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO                  38
#define VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO                 39
#define VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO             40
#define VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO                42
#define VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO                   43
#define VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER                     45
#define VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT    1000128004

typedef int32_t VkFormat;
#define VK_FORMAT_B8G8R8A8_UNORM     44
#define VK_FORMAT_R32G32_SFLOAT      103
#define VK_FORMAT_R32G32B32A32_SFLOAT 109
#define VK_FORMAT_D32_SFLOAT         126
#define VK_FORMAT_D24_UNORM_S8_UINT  129

typedef int32_t VkImageType;
#define VK_IMAGE_TYPE_2D 1

typedef int32_t VkImageViewType;
#define VK_IMAGE_VIEW_TYPE_2D 1

typedef int32_t VkImageTiling;
#define VK_IMAGE_TILING_OPTIMAL 0

typedef int32_t VkImageLayout;
#define VK_IMAGE_LAYOUT_UNDEFINED                        0
#define VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL         2
#define VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL 3
#define VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL         5
#define VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL             6
#define VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL             7

typedef int32_t VkSharingMode;
#define VK_SHARING_MODE_EXCLUSIVE 0

typedef int32_t VkAttachmentLoadOp;
#define VK_ATTACHMENT_LOAD_OP_LOAD      0
#define VK_ATTACHMENT_LOAD_OP_CLEAR     1
#define VK_ATTACHMENT_LOAD_OP_DONT_CARE 2

typedef int32_t VkAttachmentStoreOp;
#define VK_ATTACHMENT_STORE_OP_STORE     0
#define VK_ATTACHMENT_STORE_OP_DONT_CARE 1

typedef int32_t VkPipelineBindPoint;
#define VK_PIPELINE_BIND_POINT_GRAPHICS 0

typedef int32_t VkSubpassContents;
#define VK_SUBPASS_CONTENTS_INLINE 0

typedef int32_t VkCommandBufferLevel;
#define VK_COMMAND_BUFFER_LEVEL_PRIMARY 0

typedef int32_t VkVertexInputRate;
#define VK_VERTEX_INPUT_RATE_VERTEX 0

typedef int32_t VkPrimitiveTopology;
#define VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST 3

typedef int32_t VkPolygonMode;
#define VK_POLYGON_MODE_FILL 0

typedef int32_t VkFrontFace;
#define VK_FRONT_FACE_COUNTER_CLOCKWISE 0
#define VK_FRONT_FACE_CLOCKWISE         1

typedef int32_t VkCompareOp;
#define VK_COMPARE_OP_NEVER            0
#define VK_COMPARE_OP_LESS             1
#define VK_COMPARE_OP_EQUAL            2
#define VK_COMPARE_OP_LESS_OR_EQUAL    3
#define VK_COMPARE_OP_GREATER          4
#define VK_COMPARE_OP_NOT_EQUAL        5
#define VK_COMPARE_OP_GREATER_OR_EQUAL 6
#define VK_COMPARE_OP_ALWAYS           7

typedef int32_t VkStencilOp;
#define VK_STENCIL_OP_KEEP 0

typedef int32_t VkLogicOp;
#define VK_LOGIC_OP_COPY 3

typedef int32_t VkBlendFactor;
#define VK_BLEND_FACTOR_ZERO                     0
#define VK_BLEND_FACTOR_ONE                      1
#define VK_BLEND_FACTOR_SRC_COLOR                2
#define VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR      3
#define VK_BLEND_FACTOR_DST_COLOR                4
#define VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR      5
#define VK_BLEND_FACTOR_SRC_ALPHA                6
#define VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA      7
#define VK_BLEND_FACTOR_DST_ALPHA                8
#define VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA      9
#define VK_BLEND_FACTOR_CONSTANT_COLOR           10
#define VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR 11
#define VK_BLEND_FACTOR_CONSTANT_ALPHA           12
#define VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA 13
#define VK_BLEND_FACTOR_SRC_ALPHA_SATURATE       14

typedef int32_t VkBlendOp;
#define VK_BLEND_OP_ADD              0
#define VK_BLEND_OP_SUBTRACT         1
#define VK_BLEND_OP_REVERSE_SUBTRACT 2
#define VK_BLEND_OP_MIN              3
#define VK_BLEND_OP_MAX              4

typedef int32_t VkDynamicState;
#define VK_DYNAMIC_STATE_VIEWPORT        0
#define VK_DYNAMIC_STATE_SCISSOR         1
#define VK_DYNAMIC_STATE_BLEND_CONSTANTS 4

typedef int32_t VkDescriptorType;
#define VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER 1

typedef int32_t VkFilter;
#define VK_FILTER_NEAREST 0
#define VK_FILTER_LINEAR  1

typedef int32_t VkSamplerMipmapMode;
#define VK_SAMPLER_MIPMAP_MODE_NEAREST 0

typedef int32_t VkSamplerAddressMode;
#define VK_SAMPLER_ADDRESS_MODE_REPEAT          0
#define VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT 1
#define VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE   2

typedef int32_t VkBorderColor;
#define VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK 0

typedef int32_t VkComponentSwizzle;
#define VK_COMPONENT_SWIZZLE_IDENTITY 0

typedef int32_t VkPhysicalDeviceType;
#define VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU 2

/* Bitmasks */
#define VK_QUEUE_GRAPHICS_BIT 0x00000001u
#define VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT  0x00000001u
#define VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT  0x00000002u
#define VK_MEMORY_PROPERTY_HOST_COHERENT_BIT 0x00000004u
#define VK_BUFFER_USAGE_TRANSFER_SRC_BIT     0x00000001u
#define VK_BUFFER_USAGE_TRANSFER_DST_BIT     0x00000002u
#define VK_BUFFER_USAGE_VERTEX_BUFFER_BIT    0x00000080u
#define VK_IMAGE_USAGE_TRANSFER_SRC_BIT      0x00000001u
#define VK_IMAGE_USAGE_TRANSFER_DST_BIT      0x00000002u
#define VK_IMAGE_USAGE_SAMPLED_BIT           0x00000004u
#define VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT  0x00000010u
#define VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT 0x00000020u
#define VK_IMAGE_ASPECT_COLOR_BIT            0x00000001u
#define VK_IMAGE_ASPECT_DEPTH_BIT            0x00000002u
#define VK_SAMPLE_COUNT_1_BIT                0x00000001u
#define VK_SHADER_STAGE_VERTEX_BIT           0x00000001u
#define VK_SHADER_STAGE_FRAGMENT_BIT         0x00000010u
#define VK_CULL_MODE_NONE                    0x00000000u
#define VK_CULL_MODE_FRONT_BIT               0x00000001u
#define VK_CULL_MODE_BACK_BIT                0x00000002u
#define VK_COLOR_COMPONENT_R_BIT             0x00000001u
#define VK_COLOR_COMPONENT_G_BIT             0x00000002u
#define VK_COLOR_COMPONENT_B_BIT             0x00000004u
#define VK_COLOR_COMPONENT_A_BIT             0x00000008u
#define VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT 0x00000002u
#define VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT     0x00000001u
#define VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT               0x00000001u
#define VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT           0x00000080u
#define VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT   0x00000400u
#define VK_PIPELINE_STAGE_TRANSFER_BIT                  0x00001000u
#define VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT            0x00002000u
#define VK_PIPELINE_STAGE_ALL_COMMANDS_BIT              0x00010000u
#define VK_ACCESS_SHADER_READ_BIT                       0x00000020u
#define VK_ACCESS_COLOR_ATTACHMENT_READ_BIT             0x00000080u
#define VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT            0x00000100u
#define VK_ACCESS_TRANSFER_READ_BIT                     0x00000800u
#define VK_ACCESS_TRANSFER_WRITE_BIT                    0x00001000u
#define VK_ACCESS_HOST_READ_BIT                         0x00002000u
#define VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT 0x00000100u
#define VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT   0x00001000u
#define VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT     0x00000001u
#define VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT  0x00000002u
#define VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT 0x00000004u

/* Structs */
typedef struct {
    VkStructureType sType;
    const void     *pNext;
    const char     *pApplicationName;
    uint32_t        applicationVersion;
    const char     *pEngineName;
    uint32_t        engineVersion;
    uint32_t        apiVersion;
} VkApplicationInfo;

typedef struct {
    VkStructureType         sType;
    const void             *pNext;
    VkFlags                 flags;
    const VkApplicationInfo *pApplicationInfo;
    uint32_t                enabledLayerCount;
    const char *const      *ppEnabledLayerNames;
    uint32_t                enabledExtensionCount;
    const char *const      *ppEnabledExtensionNames;
} VkInstanceCreateInfo;

typedef struct {
    char     layerName[256];
    uint32_t specVersion;
    uint32_t implementationVersion;
    char     description[256];
} VkLayerProperties;

typedef struct {
    char     extensionName[256];
    uint32_t specVersion;
} VkExtensionProperties;

typedef struct {
    uint32_t             apiVersion;
    uint32_t             driverVersion;
    uint32_t             vendorID;
    uint32_t             deviceID;
    VkPhysicalDeviceType deviceType;
    char                 deviceName[256];
    uint8_t              pipelineCacheUUID[16];
    uint8_t              limits_and_sparse[544]; /* opaque padding >= VkPhysicalDeviceLimits + Sparse */
} VkPhysicalDeviceProperties;

typedef struct {
    VkFlags  queueFlags;
    uint32_t queueCount;
    uint32_t timestampValidBits;
    struct { uint32_t width, height, depth; } minImageTransferGranularity;
} VkQueueFamilyProperties;

typedef struct {
    VkFlags  propertyFlags;
    uint32_t heapIndex;
} VkMemoryType;

typedef struct {
    VkDeviceSize size;
    VkFlags      flags;
} VkMemoryHeap;

typedef struct {
    uint32_t     memoryTypeCount;
    VkMemoryType memoryTypes[32];
    uint32_t     memoryHeapCount;
    VkMemoryHeap memoryHeaps[16];
} VkPhysicalDeviceMemoryProperties;

typedef struct {
    VkStructureType sType;
    const void     *pNext;
    VkFlags         flags;
    uint32_t        queueFamilyIndex;
    uint32_t        queueCount;
    const float    *pQueuePriorities;
} VkDeviceQueueCreateInfo;

typedef struct {
    VkStructureType                sType;
    const void                    *pNext;
    VkFlags                        flags;
    uint32_t                       queueCreateInfoCount;
    const VkDeviceQueueCreateInfo *pQueueCreateInfos;
    uint32_t                       enabledLayerCount;
    const char *const             *ppEnabledLayerNames;
    uint32_t                       enabledExtensionCount;
    const char *const             *ppEnabledExtensionNames;
    const void                    *pEnabledFeatures;
} VkDeviceCreateInfo;

typedef struct {
    VkDeviceSize size;
    VkDeviceSize alignment;
    uint32_t     memoryTypeBits;
} VkMemoryRequirements;

typedef struct {
    VkStructureType sType;
    const void     *pNext;
    VkDeviceSize    allocationSize;
    uint32_t        memoryTypeIndex;
} VkMemoryAllocateInfo;

typedef struct {
    VkStructureType sType;
    const void     *pNext;
    VkFlags         flags;
    VkDeviceSize    size;
    VkFlags         usage;
    VkSharingMode   sharingMode;
    uint32_t        queueFamilyIndexCount;
    const uint32_t *pQueueFamilyIndices;
} VkBufferCreateInfo;

typedef struct {
    uint32_t width, height, depth;
} VkExtent3D;

typedef struct {
    int32_t x, y, z;
} VkOffset3D;

typedef struct {
    uint32_t width, height;
} VkExtent2D;

typedef struct {
    int32_t x, y;
} VkOffset2D;

typedef struct {
    VkOffset2D offset;
    VkExtent2D extent;
} VkRect2D;

typedef struct {
    float x, y, width, height, minDepth, maxDepth;
} VkViewport;

typedef struct {
    VkStructureType sType;
    const void     *pNext;
    VkFlags         flags;
    VkImageType     imageType;
    VkFormat        format;
    VkExtent3D      extent;
    uint32_t        mipLevels;
    uint32_t        arrayLayers;
    VkFlags         samples;
    VkImageTiling   tiling;
    VkFlags         usage;
    VkSharingMode   sharingMode;
    uint32_t        queueFamilyIndexCount;
    const uint32_t *pQueueFamilyIndices;
    VkImageLayout   initialLayout;
} VkImageCreateInfo;

typedef struct {
    VkComponentSwizzle r, g, b, a;
} VkComponentMapping;

typedef struct {
    VkFlags  aspectMask;
    uint32_t baseMipLevel;
    uint32_t levelCount;
    uint32_t baseArrayLayer;
    uint32_t layerCount;
} VkImageSubresourceRange;

typedef struct {
    VkFlags  aspectMask;
    uint32_t mipLevel;
    uint32_t baseArrayLayer;
    uint32_t layerCount;
} VkImageSubresourceLayers;

typedef struct {
    VkStructureType         sType;
    const void             *pNext;
    VkFlags                 flags;
    VkImage                 image;
    VkImageViewType         viewType;
    VkFormat                format;
    VkComponentMapping      components;
    VkImageSubresourceRange subresourceRange;
} VkImageViewCreateInfo;

typedef struct {
    VkStructureType      sType;
    const void          *pNext;
    VkFlags              flags;
    VkFilter             magFilter;
    VkFilter             minFilter;
    VkSamplerMipmapMode  mipmapMode;
    VkSamplerAddressMode addressModeU;
    VkSamplerAddressMode addressModeV;
    VkSamplerAddressMode addressModeW;
    float                mipLodBias;
    VkBool32             anisotropyEnable;
    float                maxAnisotropy;
    VkBool32             compareEnable;
    VkCompareOp          compareOp;
    float                minLod;
    float                maxLod;
    VkBorderColor        borderColor;
    VkBool32             unnormalizedCoordinates;
} VkSamplerCreateInfo;

typedef struct {
    VkStructureType sType;
    const void     *pNext;
    VkFlags         flags;
    size_t          codeSize;
    const uint32_t *pCode;
} VkShaderModuleCreateInfo;

typedef struct {
    uint32_t         binding;
    VkDescriptorType descriptorType;
    uint32_t         descriptorCount;
    VkFlags          stageFlags;
    const VkSampler *pImmutableSamplers;
} VkDescriptorSetLayoutBinding;

typedef struct {
    VkStructureType                     sType;
    const void                         *pNext;
    VkFlags                             flags;
    uint32_t                            bindingCount;
    const VkDescriptorSetLayoutBinding *pBindings;
} VkDescriptorSetLayoutCreateInfo;

typedef struct {
    VkDescriptorType type;
    uint32_t         descriptorCount;
} VkDescriptorPoolSize;

typedef struct {
    VkStructureType             sType;
    const void                 *pNext;
    VkFlags                     flags;
    uint32_t                    maxSets;
    uint32_t                    poolSizeCount;
    const VkDescriptorPoolSize *pPoolSizes;
} VkDescriptorPoolCreateInfo;

typedef struct {
    VkStructureType              sType;
    const void                  *pNext;
    VkDescriptorPool             descriptorPool;
    uint32_t                     descriptorSetCount;
    const VkDescriptorSetLayout *pSetLayouts;
} VkDescriptorSetAllocateInfo;

typedef struct {
    VkSampler     sampler;
    VkImageView   imageView;
    VkImageLayout imageLayout;
} VkDescriptorImageInfo;

typedef struct {
    VkStructureType              sType;
    const void                  *pNext;
    VkDescriptorSet              dstSet;
    uint32_t                     dstBinding;
    uint32_t                     dstArrayElement;
    uint32_t                     descriptorCount;
    VkDescriptorType             descriptorType;
    const VkDescriptorImageInfo *pImageInfo;
    const void                  *pBufferInfo;
    const void                  *pTexelBufferView;
} VkWriteDescriptorSet;

typedef struct {
    VkFlags  stageFlags;
    uint32_t offset;
    uint32_t size;
} VkPushConstantRange;

typedef struct {
    VkStructureType              sType;
    const void                  *pNext;
    VkFlags                      flags;
    uint32_t                     setLayoutCount;
    const VkDescriptorSetLayout *pSetLayouts;
    uint32_t                     pushConstantRangeCount;
    const VkPushConstantRange   *pPushConstantRanges;
} VkPipelineLayoutCreateInfo;

typedef struct {
    VkFlags             flags;
    VkFormat            format;
    VkFlags             samples;
    VkAttachmentLoadOp  loadOp;
    VkAttachmentStoreOp storeOp;
    VkAttachmentLoadOp  stencilLoadOp;
    VkAttachmentStoreOp stencilStoreOp;
    VkImageLayout       initialLayout;
    VkImageLayout       finalLayout;
} VkAttachmentDescription;

typedef struct {
    uint32_t      attachment;
    VkImageLayout layout;
} VkAttachmentReference;

typedef struct {
    VkFlags                      flags;
    VkPipelineBindPoint          pipelineBindPoint;
    uint32_t                     inputAttachmentCount;
    const VkAttachmentReference *pInputAttachments;
    uint32_t                     colorAttachmentCount;
    const VkAttachmentReference *pColorAttachments;
    const VkAttachmentReference *pResolveAttachments;
    const VkAttachmentReference *pDepthStencilAttachment;
    uint32_t                     preserveAttachmentCount;
    const uint32_t              *pPreserveAttachments;
} VkSubpassDescription;

typedef struct {
    VkStructureType                sType;
    const void                    *pNext;
    VkFlags                        flags;
    uint32_t                       attachmentCount;
    const VkAttachmentDescription *pAttachments;
    uint32_t                       subpassCount;
    const VkSubpassDescription    *pSubpasses;
    uint32_t                       dependencyCount;
    const void                    *pDependencies;
} VkRenderPassCreateInfo;

typedef struct {
    VkStructureType    sType;
    const void        *pNext;
    VkFlags            flags;
    VkRenderPass       renderPass;
    uint32_t           attachmentCount;
    const VkImageView *pAttachments;
    uint32_t           width;
    uint32_t           height;
    uint32_t           layers;
} VkFramebufferCreateInfo;

typedef struct {
    VkStructureType sType;
    const void     *pNext;
    VkFlags         flags;
    VkFlags         stage;
    VkShaderModule  module;
    const char     *pName;
    const void     *pSpecializationInfo;
} VkPipelineShaderStageCreateInfo;

typedef struct {
    uint32_t          binding;
    uint32_t          stride;
    VkVertexInputRate inputRate;
} VkVertexInputBindingDescription;

typedef struct {
    uint32_t location;
    uint32_t binding;
    VkFormat format;
    uint32_t offset;
} VkVertexInputAttributeDescription;

typedef struct {
    VkStructureType                          sType;
    const void                              *pNext;
    VkFlags                                  flags;
    uint32_t                                 vertexBindingDescriptionCount;
    const VkVertexInputBindingDescription   *pVertexBindingDescriptions;
    uint32_t                                 vertexAttributeDescriptionCount;
    const VkVertexInputAttributeDescription *pVertexAttributeDescriptions;
} VkPipelineVertexInputStateCreateInfo;

typedef struct {
    VkStructureType     sType;
    const void         *pNext;
    VkFlags             flags;
    VkPrimitiveTopology topology;
    VkBool32            primitiveRestartEnable;
} VkPipelineInputAssemblyStateCreateInfo;

typedef struct {
    VkStructureType   sType;
    const void       *pNext;
    VkFlags           flags;
    uint32_t          viewportCount;
    const VkViewport *pViewports;
    uint32_t          scissorCount;
    const VkRect2D   *pScissors;
} VkPipelineViewportStateCreateInfo;

typedef struct {
    VkStructureType sType;
    const void     *pNext;
    VkFlags         flags;
    VkBool32        depthClampEnable;
    VkBool32        rasterizerDiscardEnable;
    VkPolygonMode   polygonMode;
    VkFlags         cullMode;
    VkFrontFace     frontFace;
    VkBool32        depthBiasEnable;
    float           depthBiasConstantFactor;
    float           depthBiasClamp;
    float           depthBiasSlopeFactor;
    float           lineWidth;
} VkPipelineRasterizationStateCreateInfo;

typedef struct {
    VkStructureType     sType;
    const void         *pNext;
    VkFlags             flags;
    VkFlags             rasterizationSamples;
    VkBool32            sampleShadingEnable;
    float               minSampleShading;
    const VkSampleMask *pSampleMask;
    VkBool32            alphaToCoverageEnable;
    VkBool32            alphaToOneEnable;
} VkPipelineMultisampleStateCreateInfo;

typedef struct {
    VkStencilOp failOp;
    VkStencilOp passOp;
    VkStencilOp depthFailOp;
    VkCompareOp compareOp;
    uint32_t    compareMask;
    uint32_t    writeMask;
    uint32_t    reference;
} VkStencilOpState;

typedef struct {
    VkStructureType  sType;
    const void      *pNext;
    VkFlags          flags;
    VkBool32         depthTestEnable;
    VkBool32         depthWriteEnable;
    VkCompareOp      depthCompareOp;
    VkBool32         depthBoundsTestEnable;
    VkBool32         stencilTestEnable;
    VkStencilOpState front;
    VkStencilOpState back;
    float            minDepthBounds;
    float            maxDepthBounds;
} VkPipelineDepthStencilStateCreateInfo;

typedef struct {
    VkBool32      blendEnable;
    VkBlendFactor srcColorBlendFactor;
    VkBlendFactor dstColorBlendFactor;
    VkBlendOp     colorBlendOp;
    VkBlendFactor srcAlphaBlendFactor;
    VkBlendFactor dstAlphaBlendFactor;
    VkBlendOp     alphaBlendOp;
    VkFlags       colorWriteMask;
} VkPipelineColorBlendAttachmentState;

typedef struct {
    VkStructureType                            sType;
    const void                                *pNext;
    VkFlags                                    flags;
    VkBool32                                   logicOpEnable;
    VkLogicOp                                  logicOp;
    uint32_t                                   attachmentCount;
    const VkPipelineColorBlendAttachmentState *pAttachments;
    float                                      blendConstants[4];
} VkPipelineColorBlendStateCreateInfo;

typedef struct {
    VkStructureType       sType;
    const void           *pNext;
    VkFlags               flags;
    uint32_t              dynamicStateCount;
    const VkDynamicState *pDynamicStates;
} VkPipelineDynamicStateCreateInfo;

typedef struct {
    VkStructureType                               sType;
    const void                                   *pNext;
    VkFlags                                       flags;
    uint32_t                                      stageCount;
    const VkPipelineShaderStageCreateInfo        *pStages;
    const VkPipelineVertexInputStateCreateInfo   *pVertexInputState;
    const VkPipelineInputAssemblyStateCreateInfo *pInputAssemblyState;
    const void                                   *pTessellationState;
    const VkPipelineViewportStateCreateInfo      *pViewportState;
    const VkPipelineRasterizationStateCreateInfo *pRasterizationState;
    const VkPipelineMultisampleStateCreateInfo   *pMultisampleState;
    const VkPipelineDepthStencilStateCreateInfo  *pDepthStencilState;
    const VkPipelineColorBlendStateCreateInfo    *pColorBlendState;
    const VkPipelineDynamicStateCreateInfo       *pDynamicState;
    VkPipelineLayout                              layout;
    VkRenderPass                                  renderPass;
    uint32_t                                      subpass;
    VkPipeline                                    basePipelineHandle;
    int32_t                                       basePipelineIndex;
} VkGraphicsPipelineCreateInfo;

typedef struct {
    VkStructureType sType;
    const void     *pNext;
    VkFlags         flags;
    uint32_t        queueFamilyIndex;
} VkCommandPoolCreateInfo;

typedef struct {
    VkStructureType      sType;
    const void          *pNext;
    VkCommandPool        commandPool;
    VkCommandBufferLevel level;
    uint32_t             commandBufferCount;
} VkCommandBufferAllocateInfo;

typedef struct {
    VkStructureType sType;
    const void     *pNext;
    VkFlags         flags;
    const void     *pInheritanceInfo;
} VkCommandBufferBeginInfo;

typedef struct {
    VkStructureType sType;
    const void     *pNext;
    VkFlags         flags;
} VkFenceCreateInfo;

typedef struct {
    VkStructureType        sType;
    const void            *pNext;
    uint32_t               waitSemaphoreCount;
    const VkSemaphore     *pWaitSemaphores;
    const VkFlags         *pWaitDstStageMask;
    uint32_t               commandBufferCount;
    const VkCommandBuffer *pCommandBuffers;
    uint32_t               signalSemaphoreCount;
    const VkSemaphore     *pSignalSemaphores;
} VkSubmitInfo;

typedef union {
    float    float32[4];
    int32_t  int32[4];
    uint32_t uint32[4];
} VkClearColorValue;

typedef struct {
    float    depth;
    uint32_t stencil;
} VkClearDepthStencilValue;

typedef union {
    VkClearColorValue        color;
    VkClearDepthStencilValue depthStencil;
} VkClearValue;

typedef struct {
    VkStructureType     sType;
    const void         *pNext;
    VkRenderPass        renderPass;
    VkFramebuffer       framebuffer;
    VkRect2D            renderArea;
    uint32_t            clearValueCount;
    const VkClearValue *pClearValues;
} VkRenderPassBeginInfo;

typedef struct {
    VkStructureType         sType;
    const void             *pNext;
    VkFlags                 srcAccessMask;
    VkFlags                 dstAccessMask;
    VkImageLayout           oldLayout;
    VkImageLayout           newLayout;
    uint32_t                srcQueueFamilyIndex;
    uint32_t                dstQueueFamilyIndex;
    VkImage                 image;
    VkImageSubresourceRange subresourceRange;
} VkImageMemoryBarrier;

typedef struct {
    VkDeviceSize             bufferOffset;
    uint32_t                 bufferRowLength;
    uint32_t                 bufferImageHeight;
    VkImageSubresourceLayers imageSubresource;
    VkOffset3D               imageOffset;
    VkExtent3D               imageExtent;
} VkBufferImageCopy;

typedef struct {
    VkStructureType sType;
    const void     *pNext;
    VkFlags         flags;
    const char     *pMessageIdName;
    int32_t         messageIdNumber;
    const char     *pMessage;
    uint32_t        queueLabelCount;
    const void     *pQueueLabels;
    uint32_t        cmdBufLabelCount;
    const void     *pCmdBufLabels;
    uint32_t        objectCount;
    const void     *pObjects;
} VkDebugUtilsMessengerCallbackDataEXT;

typedef VkBool32 (VKAPI_CALL *PFN_vkDebugUtilsMessengerCallbackEXT)(
    VkFlags messageSeverity,
    VkFlags messageTypes,
    const VkDebugUtilsMessengerCallbackDataEXT *pCallbackData,
    void *pUserData);

typedef struct {
    VkStructureType                      sType;
    const void                          *pNext;
    VkFlags                              flags;
    VkFlags                              messageSeverity;
    VkFlags                              messageType;
    PFN_vkDebugUtilsMessengerCallbackEXT pfnUserCallback;
    void                                *pUserData;
} VkDebugUtilsMessengerCreateInfoEXT;

typedef void (VKAPI_CALL *PFN_vkVoidFunction)(void);
typedef PFN_vkVoidFunction (VKAPI_CALL *PFN_vkGetInstanceProcAddr)(VkInstance, const char *);
