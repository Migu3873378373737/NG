/*
 * ng_nexus_gpu_vulkan.c — aceleracao GPU via Vulkan (runtime dlopen).
 *
 * Camada de renderizador GPU ORTOGONAL ao backend de saida:
 *   - loader Vulkan carregado em runtime (libvulkan; sem dependencia em
 *     tempo de build e sem headers Vulkan — declaracoes minimas proprias);
 *   - rasterizacao 3D real na GPU: shaders SPIR-V (MVP+normal+cor no
 *     vertex; Lambert/Toon/Emissivo no fragment), VBO por malha (upload
 *     unico), render pass com cor RGBA8 + profundidade D32_SFLOAT, fila de
 *     desenhos acumulada no quadro e flush com readback (cor + depth) para
 *     o framebuffer/z-buffer CPU;
 *   - passe fullscreen de render-to-texture preservado (ng_vk_process)
 *     para o framebuffer final antes da apresentacao pelo backend de saida
 *     (terminal/null/X11/Win32/...).
 *   - dispositivo preferido: GPU dedicada > integrada > virtual > CPU
 *     (ex.: llvmpipe/Lavapipe quando nenhum hardware esta acessivel).
 *
 * Fallback honesto: loader/dispositivo/filas/pipeline indisponiveis
 * fazem ng_vk_init devolver false e o motor tenta OpenGL ES e entao o
 * renderizador CPU (software; ver ng_nexus_abrir).
 *
 * Windows: loader nao e carregado aqui (stub); uma
 * biblioteca padrao pode prover backend acelerado proprio.
 */

#include "ng_nexus_internal.h"

#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#ifdef _WIN32

bool ng_vk_init(int w, int h) { (void)w; (void)h; return false; }
bool ng_vk_ready(void) { return false; }
void ng_vk_shutdown(void) {}
bool ng_vk_process(const uint32_t* src, int w, int h, uint32_t* dst) {
    (void)src; (void)w; (void)h; (void)dst; return false;
}
const char* ng_vk_info(void) { return ""; }
bool ng_vk_raster_ativo(void) { return false; }
const char* ng_vk_raster_motivo(void) { return "Vulkan indisponivel no Windows"; }
bool ng_vk_raster_malha(int malha_id, const NGNexusVertice3D* verts, size_t n_verts,
                        uintptr_t* out_vbo, size_t* out_n) {
    (void)malha_id; (void)verts; (void)n_verts; (void)out_vbo; (void)out_n;
    return false;
}
bool ng_vk_raster_enfileirar(const NGNexusGpuRasterCmd* cmd) { (void)cmd; return false; }
bool ng_vk_raster_flush(NGNexusCtx* ctx) { (void)ctx; return false; }
bool ng_vk_raster_pendente(void) { return false; }
void ng_vk_raster_limpar_fila(void) {}
void ng_vk_raster_limpar_profundidade(void) {}
void ng_vk_raster_invalidar_malha(int malha_id) { (void)malha_id; }

#else /* !_WIN32 */

#include <dlfcn.h>
#include <stdint.h>

/* ---------- Vulkan minimal (subconjunto usado; layouts do vulkan_core.h) ---------- */
typedef void* VkInstance;
typedef void* VkPhysicalDevice;
typedef void* VkDevice;
typedef void* VkQueue;
typedef void* VkBuffer;
typedef void* VkDeviceMemory;
typedef void* VkImage;
typedef void* VkImageView;
typedef void* VkSampler;
typedef void* VkDescriptorSetLayout;
typedef void* VkDescriptorPool;
typedef void* VkDescriptorSet;
typedef void* VkPipelineLayout;
typedef void* VkShaderModule;
typedef void* VkRenderPass;
typedef void* VkFramebuffer;
typedef void* VkPipeline;
typedef void* VkCommandPool;
typedef void* VkCommandBuffer;
typedef void* VkFence;
typedef int VkResult;
typedef unsigned int VkBool32;
typedef unsigned long long VkDeviceSize;

#define VK_SUCCESS_I 0
#define VK_NULL_HANDLE_I NULL
#define VK_QUEUE_FAMILY_IGNORED_I 0xFFFFFFFFu
#define VK_SUBPASS_EXTERNAL_I 0xFFFFFFFFu
#define VK_API_1_0_I (1u << 22)

#define ST_APPLICATION_INFO 0u
#define ST_INSTANCE_CREATE_INFO 1u
#define ST_DEVICE_QUEUE_CREATE_INFO 2u
#define ST_DEVICE_CREATE_INFO 3u
#define ST_SUBMIT_INFO 4u
#define ST_MEMORY_ALLOCATE_INFO 5u
#define ST_FENCE_CREATE_INFO 8u
#define ST_BUFFER_CREATE_INFO 12u
#define ST_IMAGE_CREATE_INFO 14u
#define ST_IMAGE_VIEW_CREATE_INFO 15u
#define ST_SHADER_MODULE_CREATE_INFO 16u
#define ST_PIPELINE_SHADER_STAGE_CREATE_INFO 18u
#define ST_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO 19u
#define ST_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO 20u
#define ST_PIPELINE_VIEWPORT_STATE_CREATE_INFO 22u
#define ST_PIPELINE_RASTERIZATION_STATE_CREATE_INFO 23u
#define ST_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO 24u
#define ST_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO 26u
#define ST_GRAPHICS_PIPELINE_CREATE_INFO 28u
#define ST_PIPELINE_LAYOUT_CREATE_INFO 30u
#define ST_SAMPLER_CREATE_INFO 31u
#define ST_DESCRIPTOR_SET_LAYOUT_CREATE_INFO 32u
#define ST_DESCRIPTOR_POOL_CREATE_INFO 33u
#define ST_DESCRIPTOR_SET_ALLOCATE_INFO 34u
#define ST_WRITE_DESCRIPTOR_SET 35u
#define ST_FRAMEBUFFER_CREATE_INFO 37u
#define ST_RENDER_PASS_CREATE_INFO 38u
#define ST_COMMAND_POOL_CREATE_INFO 39u
#define ST_COMMAND_BUFFER_ALLOCATE_INFO 40u
#define ST_COMMAND_BUFFER_BEGIN_INFO 42u
#define ST_RENDER_PASS_BEGIN_INFO 43u
#define ST_IMAGE_MEMORY_BARRIER 45u

#define VKF_QUEUE_GRAPHICS 0x00000001u
#define VKF_BUFFER_TRANSFER_SRC 0x00000001u
#define VKF_BUFFER_TRANSFER_DST 0x00000002u
#define VKF_IMAGE_TRANSFER_SRC 0x00000001u
#define VKF_IMAGE_TRANSFER_DST 0x00000002u
#define VKF_IMAGE_SAMPLED 0x00000004u
#define VKF_IMAGE_COLOR_ATTACHMENT 0x00000010u
#define VKF_MEM_DEVICE_LOCAL 0x00000001u
#define VKF_MEM_HOST_VISIBLE 0x00000002u
#define VKF_MEM_HOST_COHERENT 0x00000004u
#define VKF_ACCESS_SHADER_READ 0x00000020u
#define VKF_ACCESS_COLOR_ATTACHMENT_WRITE 0x00000100u
#define VKF_ACCESS_TRANSFER_READ 0x00000800u
#define VKF_ACCESS_TRANSFER_WRITE 0x00001000u
#define VKF_STAGE_TOP_OF_PIPE 0x00000001u
#define VKF_STAGE_FRAGMENT_SHADER 0x00000080u
#define VKF_STAGE_COLOR_ATTACHMENT_OUTPUT 0x00000400u
#define VKF_STAGE_TRANSFER 0x00001000u
#define VKF_IMAGE_ASPECT_COLOR 0x00000001u
#define VKF_SAMPLE_COUNT_1 0x00000001u
#define VKF_COLOR_COMPONENT_RGBA 0x0000000Fu
#define VKF_CMD_POOL_RESET 0x00000002u
#define VKF_CMD_ONE_TIME_SUBMIT 0x00000001u
#define VKF_DESC_POOL_FREE_SET 0x00000001u

#define VK_FORMAT_RGBA8 37u
#define VK_IMAGE_TYPE_2D_I 1u
#define VK_IMAGE_TILING_OPTIMAL_I 0u
#define VK_IMAGE_VIEW_TYPE_2D_I 1u
#define VK_LAYOUT_UNDEFINED_I 0u
#define VK_LAYOUT_COLOR_ATTACHMENT_I 2u
#define VK_LAYOUT_SHADER_READ_ONLY_I 5u
#define VK_LAYOUT_TRANSFER_SRC_I 6u
#define VK_LAYOUT_TRANSFER_DST_I 7u
#define VK_FILTER_NEAREST_I 0u
#define VK_MIPMAP_NEAREST_I 0u
#define VK_ADDRESS_CLAMP_TO_EDGE_I 2u
#define VK_DESC_COMBINED_IMAGE_SAMPLER_I 1u
#define VK_STAGE_VERTEX_I 0x00000001u
#define VK_STAGE_FRAGMENT_I 0x00000010u
#define VK_TOPOLOGY_TRIANGLE_LIST_I 3u
#define VK_POLYGON_FILL_I 0u
#define VK_CULL_NONE_I 0u
#define VK_FRONT_CCW_I 0u
#define VK_FRONT_CW_I 1u
#define VK_BLEND_ZERO_I 0u
#define VK_BLEND_ONE_I 1u
#define VK_BLEND_OP_ADD_I 0u
#define VK_LOGIC_OP_COPY_I 3u
#define VK_ATTACH_LOAD_CLEAR_I 1u
#define VK_ATTACH_LOAD_DONT_CARE_I 2u
#define VK_ATTACH_STORE_STORE_I 0u
#define VK_ATTACH_STORE_DONT_CARE_I 1u
#define VK_BIND_POINT_GRAPHICS_I 0u
#define VK_CMD_LEVEL_PRIMARY_I 0u

/* extensoes da rasterizacao 3D (geometria) */
#define ST_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO 25u
#define ST_PIPELINE_DYNAMIC_STATE_CREATE_INFO 27u
#define VKF_BUFFER_UNIFORM 0x00000010u
#define VKF_BUFFER_VERTEX 0x00000020u
#define VKF_IMAGE_DEPTH_STENCIL_ATTACHMENT 0x00000020u
#define VKF_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ 0x00000200u
#define VKF_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE 0x00000400u
#define VKF_STAGE_EARLY_FRAGMENT_TESTS 0x00000100u
#define VKF_STAGE_LATE_FRAGMENT_TESTS 0x00000200u
#define VKF_IMAGE_ASPECT_DEPTH 0x00000002u
#define VK_FORMAT_RGBA8_I 37u
#define VK_FORMAT_R32G32B32_SFLOAT_I 106u
#define VK_FORMAT_D32_SFLOAT_I 126u
#define VK_LAYOUT_DEPTH_STENCIL_ATTACHMENT_I 3u
#define VK_ATTACH_LOAD_LOAD_I 0u
#define VK_STORE_OP_STORE_I 0u
#define VK_ATTACH_STORE_DONT_CARE2_I 1u
#define VK_CULL_MODE_BACK_I 2u
#define VK_COMPARE_OP_LESS_I 1u
#define VK_DYNAMIC_VIEWPORT_I 0u
#define VK_DYNAMIC_SCISSOR_I 1u
#define VK_DESC_UNIFORM_BUFFER_DYNAMIC_I 8u
#define VK_RASTER_UBO_SIZE 256u
#define VK_RASTER_UBO_STRIDE 256u

typedef struct { uint32_t width, height; } VkExtent2D_I;
typedef struct { uint32_t width, height, depth; } VkExtent3D_I;
typedef struct { int32_t x, y; } VkOffset2D_I;
typedef struct { int32_t x, y, z; } VkOffset3D_I;
typedef struct { VkOffset2D_I offset; VkExtent2D_I extent; } VkRect2D_I;
typedef struct { float x, y, width, height, minDepth, maxDepth; } VkViewport_I;
typedef struct { uint32_t r, g, b, a; } VkComponentMapping_I;
typedef struct { uint32_t aspectMask, baseMipLevel, levelCount, baseArrayLayer, layerCount; } VkImageSubresourceRange_I;
typedef struct { uint32_t aspectMask, mipLevel, baseArrayLayer, layerCount; } VkImageSubresourceLayers_I;

typedef struct {
    uint32_t sType; const void* pNext; const char* pApplicationName;
    uint32_t applicationVersion; const char* pEngineName;
    uint32_t engineVersion; uint32_t apiVersion;
} VkApplicationInfo_I;
typedef struct {
    uint32_t sType; const void* pNext; uint32_t flags;
    const VkApplicationInfo_I* pApplicationInfo;
    uint32_t enabledLayerCount; const char* const* ppEnabledLayerNames;
    uint32_t enabledExtensionCount; const char* const* ppEnabledExtensionNames;
} VkInstanceCreateInfo_I;
typedef struct {
    uint32_t sType; const void* pNext; uint32_t flags;
    uint32_t queueFamilyIndex; uint32_t queueCount; const float* pQueuePriorities;
} VkDeviceQueueCreateInfo_I;
typedef struct {
    uint32_t sType; const void* pNext; uint32_t flags;
    uint32_t queueCreateInfoCount; const VkDeviceQueueCreateInfo_I* pQueueCreateInfos;
    uint32_t enabledLayerCount; const char* const* ppEnabledLayerNames;
    uint32_t enabledExtensionCount; const char* const* ppEnabledExtensionNames;
    const void* pEnabledFeatures;
} VkDeviceCreateInfo_I;
typedef struct { uint64_t size, alignment; uint32_t memoryTypeBits; } VkMemoryRequirements_I;
typedef struct { uint32_t sType; const void* pNext; uint64_t allocationSize; uint32_t memoryTypeIndex; } VkMemoryAllocateInfo_I;
typedef struct {
    uint32_t sType; const void* pNext; uint32_t flags; uint64_t size; uint32_t usage;
    uint32_t sharingMode; uint32_t queueFamilyIndexCount; const uint32_t* pQueueFamilyIndices;
} VkBufferCreateInfo_I;
typedef struct {
    uint32_t sType; const void* pNext; uint32_t flags; uint32_t imageType; uint32_t format;
    VkExtent3D_I extent; uint32_t mipLevels; uint32_t arrayLayers; uint32_t samples;
    uint32_t tiling; uint32_t usage; uint32_t sharingMode;
    uint32_t queueFamilyIndexCount; const uint32_t* pQueueFamilyIndices; uint32_t initialLayout;
} VkImageCreateInfo_I;
typedef struct {
    uint32_t sType; const void* pNext; uint32_t flags; VkImage image;
    uint32_t viewType; uint32_t format; VkComponentMapping_I components;
    VkImageSubresourceRange_I subresourceRange;
} VkImageViewCreateInfo_I;
typedef struct {
    uint32_t sType; const void* pNext; uint32_t flags;
    uint32_t magFilter, minFilter, mipmapMode, addressModeU, addressModeV, addressModeW;
    float mipLodBias; VkBool32 anisotropyEnable; float maxAnisotropy;
    VkBool32 compareEnable; uint32_t compareOp; float minLod, maxLod;
    uint32_t borderColor; VkBool32 unnormalizedCoordinates;
} VkSamplerCreateInfo_I;
typedef struct {
    uint32_t binding; uint32_t descriptorType; uint32_t descriptorCount;
    uint32_t stageFlags; const void* pImmutableSamplers;
} VkDescriptorSetLayoutBinding_I;
typedef struct {
    uint32_t sType; const void* pNext; uint32_t flags;
    uint32_t bindingCount; const VkDescriptorSetLayoutBinding_I* pBindings;
} VkDescriptorSetLayoutCreateInfo_I;
typedef struct { uint32_t type; uint32_t descriptorCount; } VkDescriptorPoolSize_I;
typedef struct {
    uint32_t sType; const void* pNext; uint32_t flags;
    uint32_t maxSets; uint32_t poolSizeCount; const VkDescriptorPoolSize_I* pPoolSizes;
} VkDescriptorPoolCreateInfo_I;
typedef struct {
    uint32_t sType; const void* pNext; VkDescriptorPool descriptorPool;
    uint32_t descriptorSetCount; const VkDescriptorSetLayout* pSetLayouts;
} VkDescriptorSetAllocateInfo_I;
typedef struct { VkSampler sampler; VkImageView imageView; uint32_t imageLayout; } VkDescriptorImageInfo_I;
typedef struct {
    uint32_t sType; const void* pNext; VkDescriptorSet dstSet;
    uint32_t dstBinding; uint32_t dstArrayElement; uint32_t descriptorCount;
    uint32_t descriptorType; const VkDescriptorImageInfo_I* pImageInfo;
    const void* pBufferInfo; const void* pTexelBufferView;
} VkWriteDescriptorSet_I;
typedef struct {
    uint32_t sType; const void* pNext; uint32_t flags;
    uint32_t setLayoutCount; const VkDescriptorSetLayout* pSetLayouts;
    uint32_t pushConstantRangeCount; const void* pPushConstantRanges;
} VkPipelineLayoutCreateInfo_I;
typedef struct {
    uint32_t sType; const void* pNext; uint32_t flags;
    size_t codeSize; const uint32_t* pCode;
} VkShaderModuleCreateInfo_I;
typedef struct {
    uint32_t flags, format, samples, loadOp, storeOp, stencilLoadOp, stencilStoreOp;
    uint32_t initialLayout, finalLayout;
} VkAttachmentDescription_I;
typedef struct { uint32_t attachment, layout; } VkAttachmentReference_I;
typedef struct {
    uint32_t flags; uint32_t pipelineBindPoint;
    uint32_t inputAttachmentCount; const void* pInputAttachments;
    uint32_t colorAttachmentCount; const VkAttachmentReference_I* pColorAttachments;
    const void* pResolveAttachments; const void* pDepthStencilAttachment;
    uint32_t preserveAttachmentCount; const uint32_t* pPreserveAttachments;
} VkSubpassDescription_I;
typedef struct {
    uint32_t srcSubpass, dstSubpass, srcStageMask, dstStageMask;
    uint32_t srcAccessMask, dstAccessMask, dependencyFlags;
} VkSubpassDependency_I;
typedef struct {
    uint32_t sType; const void* pNext; uint32_t flags;
    uint32_t attachmentCount; const VkAttachmentDescription_I* pAttachments;
    uint32_t subpassCount; const VkSubpassDescription_I* pSubpasses;
    uint32_t dependencyCount; const VkSubpassDependency_I* pDependencies;
} VkRenderPassCreateInfo_I;
typedef struct {
    uint32_t sType; const void* pNext; uint32_t flags; VkRenderPass renderPass;
    uint32_t attachmentCount; const VkImageView* pAttachments;
    uint32_t width, height, layers;
} VkFramebufferCreateInfo_I;
typedef struct {
    uint32_t sType; const void* pNext; uint32_t flags; uint32_t stage;
    VkShaderModule module; const char* pName; const void* pSpecializationInfo;
} VkPipelineShaderStageCreateInfo_I;
typedef struct {
    uint32_t binding; uint32_t stride; uint32_t inputRate;
} VkVertexInputBindingDescription_I;
typedef struct {
    uint32_t location; uint32_t binding; uint32_t format; uint32_t offset;
} VkVertexInputAttributeDescription_I;
typedef struct { VkBuffer buffer; uint64_t offset; uint64_t range; } VkDescriptorBufferInfo_I;
typedef struct {
    uint32_t stencilFailOp, stencilPassOp, stencilDepthFailOp, compareOp;
    uint32_t compareMask, writeMask, reference;
} VkStencilOpState_I;
typedef struct {
    uint32_t sType; const void* pNext; uint32_t flags;
    VkBool32 depthTestEnable; VkBool32 depthWriteEnable;
    uint32_t depthCompareOp; VkBool32 depthBoundsTestEnable; VkBool32 stencilTestEnable;
    VkStencilOpState_I front; VkStencilOpState_I back;
    float minDepthBounds; float maxDepthBounds;
} VkPipelineDepthStencilStateCreateInfo_I;
typedef struct {
    uint32_t sType; const void* pNext; uint32_t flags;
    uint32_t dynamicStateCount; const uint32_t* pDynamicStates;
} VkPipelineDynamicStateCreateInfo_I;
typedef struct {
    uint32_t sType; const void* pNext; uint32_t flags;
    uint32_t vertexBindingDescriptionCount; const void* pVertexBindingDescriptions;
    uint32_t vertexAttributeDescriptionCount; const void* pVertexAttributeDescriptions;
} VkPipelineVertexInputStateCreateInfo_I;
typedef struct {
    uint32_t sType; const void* pNext; uint32_t flags;
    uint32_t topology; VkBool32 primitiveRestartEnable;
} VkPipelineInputAssemblyStateCreateInfo_I;
typedef struct {
    uint32_t sType; const void* pNext; uint32_t flags;
    uint32_t viewportCount; const VkViewport_I* pViewports;
    uint32_t scissorCount; const VkRect2D_I* pScissors;
} VkPipelineViewportStateCreateInfo_I;
typedef struct {
    uint32_t sType; const void* pNext; uint32_t flags;
    VkBool32 depthClampEnable; VkBool32 rasterizerDiscardEnable;
    uint32_t polygonMode; uint32_t cullMode; uint32_t frontFace;
    VkBool32 depthBiasEnable; float depthBiasConstantFactor, depthBiasClamp, depthBiasSlopeFactor;
    float lineWidth;
} VkPipelineRasterizationStateCreateInfo_I;
typedef struct {
    uint32_t sType; const void* pNext; uint32_t flags;
    uint32_t rasterizationSamples; VkBool32 sampleShadingEnable;
    const void* pSampleMask; float minSampleShading;
    VkBool32 alphaToCoverageEnable; VkBool32 alphaToOneEnable;
} VkPipelineMultisampleStateCreateInfo_I;
typedef struct {
    VkBool32 blendEnable;
    uint32_t srcColorBlendFactor, dstColorBlendFactor, colorBlendOp;
    uint32_t srcAlphaBlendFactor, dstAlphaBlendFactor, alphaBlendOp;
    uint32_t colorWriteMask;
} VkPipelineColorBlendAttachmentState_I;
typedef struct {
    uint32_t sType; const void* pNext; uint32_t flags;
    VkBool32 logicOpEnable; uint32_t logicOp;
    uint32_t attachmentCount; const VkPipelineColorBlendAttachmentState_I* pAttachments;
    float blendConstants[4];
} VkPipelineColorBlendStateCreateInfo_I;
typedef struct {
    uint32_t sType; const void* pNext; uint32_t flags;
    uint32_t stageCount; const VkPipelineShaderStageCreateInfo_I* pStages;
    const VkPipelineVertexInputStateCreateInfo_I* pVertexInputState;
    const VkPipelineInputAssemblyStateCreateInfo_I* pInputAssemblyState;
    const void* pTessellationState;
    const VkPipelineViewportStateCreateInfo_I* pViewportState;
    const VkPipelineRasterizationStateCreateInfo_I* pRasterizationState;
    const VkPipelineMultisampleStateCreateInfo_I* pMultisampleState;
    const void* pDepthStencilState;
    const VkPipelineColorBlendStateCreateInfo_I* pColorBlendState;
    const void* pDynamicState;
    VkPipelineLayout layout; VkRenderPass renderPass; uint32_t subpass;
    VkPipeline basePipelineHandle; int32_t basePipelineIndex;
} VkGraphicsPipelineCreateInfo_I;
typedef struct {
    uint32_t sType; const void* pNext; uint32_t flags; uint32_t queueFamilyIndex;
} VkCommandPoolCreateInfo_I;
typedef struct {
    uint32_t sType; const void* pNext; VkCommandPool commandPool;
    uint32_t level; uint32_t commandBufferCount;
} VkCommandBufferAllocateInfo_I;
typedef struct {
    uint32_t sType; const void* pNext; uint32_t flags; const void* pInheritanceInfo;
} VkCommandBufferBeginInfo_I;
typedef struct {
    uint32_t sType; const void* pNext;
    uint32_t waitSemaphoreCount; const void* pWaitSemaphores;
    const uint32_t* pWaitDstStageMask;
    uint32_t commandBufferCount; const VkCommandBuffer* pCommandBuffers;
    uint32_t signalSemaphoreCount; const void* pSignalSemaphores;
} VkSubmitInfo_I;
typedef struct { uint32_t sType; const void* pNext; uint32_t flags; } VkFenceCreateInfo_I;
typedef struct {
    uint64_t bufferOffset; uint32_t bufferRowLength; uint32_t bufferImageHeight;
    VkImageSubresourceLayers_I imageSubresource;
    VkOffset3D_I imageOffset; VkExtent3D_I imageExtent;
} VkBufferImageCopy_I;
typedef struct {
    uint32_t sType; const void* pNext;
    uint32_t srcAccessMask, dstAccessMask, oldLayout, newLayout;
    uint32_t srcQueueFamilyIndex, dstQueueFamilyIndex;
    VkImage image; VkImageSubresourceRange_I subresourceRange;
} VkImageMemoryBarrier_I;
typedef union {
    struct { float float32[4]; } color;
    struct { float depth; uint32_t stencil; } depthStencil;
} VkClearValue_I;
typedef struct {
    uint32_t sType; const void* pNext; VkRenderPass renderPass; VkFramebuffer framebuffer;
    VkRect2D_I renderArea; uint32_t clearValueCount; const VkClearValue_I* pClearValues;
} VkRenderPassBeginInfo_I;
typedef struct {
    uint32_t apiVersion, driverVersion, vendorID, deviceID, deviceType;
    char deviceName[256];
    unsigned char pipelineCacheUUID[16];
    /* VkPhysicalDeviceLimits + sparseProperties: o loader escreve a struct
       inteira; nunca chamamos esta funcao com buffer menor que ela. */
    unsigned char _limits[1024];
} VkPhysicalDeviceProperties_I;
typedef struct { uint32_t propertyFlags, heapIndex; } VkMemoryType_I;
typedef struct { uint64_t size; uint32_t flags; } VkMemoryHeap_I;
typedef struct {
    uint32_t memoryTypeCount; VkMemoryType_I memoryTypes[32];
    uint32_t memoryHeapCount; VkMemoryHeap_I memoryHeaps[32];
} VkPhysicalDeviceMemoryProperties_I;
typedef struct {
    uint32_t queueFlags, queueCount, timestampValidBits;
    VkExtent3D_I minImageTransferGranularity;
} VkQueueFamilyProperties_I;

/* ---------- ponteiros de funcao ---------- */
void ng_vk_shutdown(void);
typedef void* (*PFN_vkGetInstanceProcAddr_I)(VkInstance, const char*);
typedef void* (*PFN_vkGetDeviceProcAddr_I)(VkDevice, const char*);
typedef struct {
    VkResult (*vkCreateInstance)(const VkInstanceCreateInfo_I*, const void*, VkInstance*);
    VkResult (*vkEnumeratePhysicalDevices)(VkInstance, uint32_t*, VkPhysicalDevice*);
    void (*vkGetPhysicalDeviceProperties)(VkPhysicalDevice, VkPhysicalDeviceProperties_I*);
    void (*vkGetPhysicalDeviceQueueFamilyProperties)(VkPhysicalDevice, uint32_t*, VkQueueFamilyProperties_I*);
    void (*vkGetPhysicalDeviceMemoryProperties)(VkPhysicalDevice, VkPhysicalDeviceMemoryProperties_I*);
    VkResult (*vkCreateDevice)(VkPhysicalDevice, const VkDeviceCreateInfo_I*, const void*, VkDevice*);
    void (*vkDestroyInstance)(VkInstance, const void*);
    void (*vkDestroyDevice)(VkDevice, const void*);
    void (*vkGetDeviceQueue)(VkDevice, uint32_t, uint32_t, VkQueue*);
    VkResult (*vkCreateBuffer)(VkDevice, const VkBufferCreateInfo_I*, const void*, VkBuffer*);
    void (*vkDestroyBuffer)(VkDevice, VkBuffer, const void*);
    void (*vkGetBufferMemoryRequirements)(VkDevice, VkBuffer, VkMemoryRequirements_I*);
    VkResult (*vkAllocateMemory)(VkDevice, const VkMemoryAllocateInfo_I*, const void*, VkDeviceMemory*);
    void (*vkFreeMemory)(VkDevice, VkDeviceMemory, const void*);
    VkResult (*vkBindBufferMemory)(VkDevice, VkBuffer, VkDeviceMemory, uint64_t);
    VkResult (*vkMapMemory)(VkDevice, VkDeviceMemory, uint64_t, uint64_t, uint32_t, void**);
    void (*vkUnmapMemory)(VkDevice, VkDeviceMemory);
    VkResult (*vkCreateImage)(VkDevice, const VkImageCreateInfo_I*, const void*, VkImage*);
    void (*vkDestroyImage)(VkDevice, VkImage, const void*);
    void (*vkGetImageMemoryRequirements)(VkDevice, VkImage, VkMemoryRequirements_I*);
    VkResult (*vkBindImageMemory)(VkDevice, VkImage, VkDeviceMemory, uint64_t);
    VkResult (*vkCreateImageView)(VkDevice, const VkImageViewCreateInfo_I*, const void*, VkImageView*);
    void (*vkDestroyImageView)(VkDevice, VkImageView, const void*);
    VkResult (*vkCreateSampler)(VkDevice, const VkSamplerCreateInfo_I*, const void*, VkSampler*);
    void (*vkDestroySampler)(VkDevice, VkSampler, const void*);
    VkResult (*vkCreateDescriptorSetLayout)(VkDevice, const VkDescriptorSetLayoutCreateInfo_I*, const void*, VkDescriptorSetLayout*);
    void (*vkDestroyDescriptorSetLayout)(VkDevice, VkDescriptorSetLayout, const void*);
    VkResult (*vkCreateDescriptorPool)(VkDevice, const VkDescriptorPoolCreateInfo_I*, const void*, VkDescriptorPool*);
    void (*vkDestroyDescriptorPool)(VkDevice, VkDescriptorPool, const void*);
    VkResult (*vkAllocateDescriptorSets)(VkDevice, const VkDescriptorSetAllocateInfo_I*, VkDescriptorSet*);
    void (*vkUpdateDescriptorSets)(VkDevice, uint32_t, const VkWriteDescriptorSet_I*, uint32_t, const void*);
    VkResult (*vkCreatePipelineLayout)(VkDevice, const VkPipelineLayoutCreateInfo_I*, const void*, VkPipelineLayout*);
    void (*vkDestroyPipelineLayout)(VkDevice, VkPipelineLayout, const void*);
    VkResult (*vkCreateShaderModule)(VkDevice, const VkShaderModuleCreateInfo_I*, const void*, VkShaderModule*);
    void (*vkDestroyShaderModule)(VkDevice, VkShaderModule, const void*);
    VkResult (*vkCreateRenderPass)(VkDevice, const VkRenderPassCreateInfo_I*, const void*, VkRenderPass*);
    void (*vkDestroyRenderPass)(VkDevice, VkRenderPass, const void*);
    VkResult (*vkCreateFramebuffer)(VkDevice, const VkFramebufferCreateInfo_I*, const void*, VkFramebuffer*);
    void (*vkDestroyFramebuffer)(VkDevice, VkFramebuffer, const void*);
    VkResult (*vkCreateGraphicsPipelines)(VkDevice, void*, uint32_t, const VkGraphicsPipelineCreateInfo_I*, const void*, VkPipeline*);
    void (*vkDestroyPipeline)(VkDevice, VkPipeline, const void*);
    VkResult (*vkCreateCommandPool)(VkDevice, const VkCommandPoolCreateInfo_I*, const void*, VkCommandPool*);
    void (*vkDestroyCommandPool)(VkDevice, VkCommandPool, const void*);
    VkResult (*vkAllocateCommandBuffers)(VkDevice, const VkCommandBufferAllocateInfo_I*, VkCommandBuffer*);
    VkResult (*vkBeginCommandBuffer)(VkCommandBuffer, const VkCommandBufferBeginInfo_I*);
    VkResult (*vkEndCommandBuffer)(VkCommandBuffer);
    VkResult (*vkResetCommandBuffer)(VkCommandBuffer, uint32_t);
    void (*vkCmdPipelineBarrier)(VkCommandBuffer, uint32_t, uint32_t, uint32_t, uint32_t, const void*, uint32_t, const void*, uint32_t, const VkImageMemoryBarrier_I*);
    void (*vkCmdCopyBufferToImage)(VkCommandBuffer, VkBuffer, VkImage, uint32_t, uint32_t, const VkBufferImageCopy_I*);
    void (*vkCmdCopyImageToBuffer)(VkCommandBuffer, VkImage, uint32_t, VkBuffer, uint32_t, const VkBufferImageCopy_I*);
    void (*vkCmdBeginRenderPass)(VkCommandBuffer, const VkRenderPassBeginInfo_I*, uint32_t);
    void (*vkCmdEndRenderPass)(VkCommandBuffer);
    void (*vkCmdBindPipeline)(VkCommandBuffer, uint32_t, VkPipeline);
    void (*vkCmdBindDescriptorSets)(VkCommandBuffer, uint32_t, VkPipelineLayout, uint32_t, uint32_t, const VkDescriptorSet*, uint32_t, const void*);
    void (*vkCmdBindVertexBuffers)(VkCommandBuffer, uint32_t, uint32_t, const VkBuffer*, const VkDeviceSize*);
    void (*vkCmdSetViewport)(VkCommandBuffer, uint32_t, uint32_t, const VkViewport_I*);
    void (*vkCmdSetScissor)(VkCommandBuffer, uint32_t, uint32_t, const VkRect2D_I*);
    void (*vkCmdDraw)(VkCommandBuffer, uint32_t, uint32_t, uint32_t, uint32_t);
    VkResult (*vkQueueSubmit)(VkQueue, uint32_t, const VkSubmitInfo_I*, VkFence);
    VkResult (*vkCreateFence)(VkDevice, const VkFenceCreateInfo_I*, const void*, VkFence*);
    void (*vkDestroyFence)(VkDevice, VkFence, const void*);
    VkResult (*vkWaitForFences)(VkDevice, uint32_t, const VkFence*, VkBool32, uint64_t);
    VkResult (*vkDeviceWaitIdle)(VkDevice);
} VKFns;

static VKFns G;
static void* g_vk_lib = NULL;
static PFN_vkGetInstanceProcAddr_I g_get_inst = NULL;
static PFN_vkGetDeviceProcAddr_I g_get_dev = NULL;
static VkInstance g_inst = NULL;
static VkPhysicalDevice g_pd = NULL;
static VkDevice g_dev = NULL;
static VkQueue g_queue = NULL;
static uint32_t g_qfamily = 0xFFFFFFFFu;
static bool g_ready = false;
/* persistentes (criados no init) */
static VkSampler g_sampler = NULL;
static VkDescriptorSetLayout g_dsl = NULL;
static VkDescriptorPool g_dpool = NULL;
static VkDescriptorSet g_dset = NULL;
static VkPipelineLayout g_playout = NULL;
static VkRenderPass g_rpass = NULL;
static VkShaderModule g_sh_v = NULL, g_sh_f = NULL;
static VkCommandPool g_cpool = NULL;
static VkCommandBuffer g_cmd = NULL;
/* por-tamanho (recriados no alloc_target) */
static VkBuffer g_buf_in = NULL, g_buf_out = NULL;
static VkDeviceMemory g_mem_in = NULL, g_mem_out = NULL;
static VkImage g_img_src = NULL, g_img_dst = NULL;
static VkDeviceMemory g_mem_src = NULL, g_mem_dst = NULL;
static VkImageView g_view_src = NULL, g_view_dst = NULL;
static VkFramebuffer g_fb = NULL;
static VkPipeline g_pipe = NULL;
static int g_w = 0, g_h = 0;
static unsigned char* g_up = NULL;      /* RGBA8 upload */
static unsigned char* g_down = NULL;    /* RGBA8 readback */
static char g_info[256] = {0};

/* ---------- estado da rasterizacao 3D (geometria) ---------- */
typedef struct {
    int malha_id;
    VkBuffer buf;
    VkDeviceMemory mem;
    size_t n_verts;
} VkRasterVbo;

typedef struct {
    float mvp[16];
    float model[16];
    float eye[4];
    float luz_dir[4];
    float luz_cor[4];
    float amb[4];
    float base[4];
    float p0[4];
    float spec_rgb[4];
    float emis[4];
} VkRasterUbo;
_Static_assert(sizeof(VkRasterUbo) == VK_RASTER_UBO_SIZE, "UBO da rasterizacao deve ter 256 bytes");

static VkDescriptorSetLayout g_rdsl = NULL;
static VkDescriptorPool g_rpool = NULL;
static VkDescriptorSet g_rdset = NULL;
static VkPipelineLayout g_rplayout = NULL;
static VkRenderPass g_rrpass = NULL;
static VkShaderModule g_rsh_v = NULL, g_rsh_f[3] = {0};
static VkPipeline g_rpipe[6] = {0}; /* [shader*2 + culling] */
static VkBuffer g_rubo = NULL;
static VkDeviceMemory g_rmem_ubo = NULL;
static size_t g_rubo_cap = 0;
/* alvo por tamanho */
static VkImage g_rimg_c = NULL, g_rimg_d = NULL;
static VkDeviceMemory g_rmem_ic = NULL, g_rmem_id = NULL;
static VkImageView g_rview_c = NULL, g_rview_d = NULL;
static VkFramebuffer g_rfb = NULL;
static VkBuffer g_rbuf_cu = NULL, g_rbuf_cd = NULL, g_rbuf_du = NULL, g_rbuf_dd = NULL;
static VkDeviceMemory g_rmem_cu = NULL, g_rmem_cd = NULL, g_rmem_du = NULL, g_rmem_dd = NULL;
static int g_rw = 0, g_rh = 0;
/* fila e cache de VBOs */
static NGNexusGpuRasterCmd* g_rq = NULL;
static size_t g_rq_n = 0, g_rq_cap = 0;
static VkRasterVbo* g_rvbos = NULL;
static size_t g_rvbos_n = 0, g_rvbos_cap = 0;
static bool g_vk_raster_tried = false, g_vk_raster_ok = false, g_vk_raster_failed = false;
static char g_vk_raster_msg[192] = "nao inicializado";

#include "ng_nexus_gpu_vulkan_spv.h"

static void* sym(void* lib, const char* name) {
    return dlsym(lib, name);
}

static bool load_lib(void) {
    if (g_vk_lib) return true;
    const char* names[] = {"libvulkan.so.1", "libvulkan.so",
                           "/system/lib64/libvulkan.so", "/system/lib/libvulkan.so", NULL};
    for (int i = 0; names[i] && !g_vk_lib; i++)
        g_vk_lib = dlopen(names[i], RTLD_NOW | RTLD_GLOBAL);
    if (!g_vk_lib) return false;
    g_get_inst = (PFN_vkGetInstanceProcAddr_I)sym(g_vk_lib, "vkGetInstanceProcAddr");
    return g_get_inst != NULL;
}

static void* isym(const char* name) { return g_get_inst(g_inst, name); }
static void* dsym(const char* name) { return g_get_dev(g_dev, name); }

static bool load_syms_instance(void) {
    G.vkCreateInstance = (void*)sym(g_vk_lib, "vkCreateInstance");
    G.vkEnumeratePhysicalDevices = (void*)isym("vkEnumeratePhysicalDevices");
    G.vkGetPhysicalDeviceProperties = (void*)isym("vkGetPhysicalDeviceProperties");
    G.vkGetPhysicalDeviceQueueFamilyProperties = (void*)isym("vkGetPhysicalDeviceQueueFamilyProperties");
    G.vkGetPhysicalDeviceMemoryProperties = (void*)isym("vkGetPhysicalDeviceMemoryProperties");
    G.vkDestroyInstance = (void*)isym("vkDestroyInstance");
    G.vkCreateDevice = (void*)isym("vkCreateDevice");
    g_get_dev = (PFN_vkGetDeviceProcAddr_I)isym("vkGetDeviceProcAddr");
    return G.vkCreateInstance && G.vkEnumeratePhysicalDevices &&
           G.vkGetPhysicalDeviceProperties && G.vkGetPhysicalDeviceQueueFamilyProperties &&
           G.vkGetPhysicalDeviceMemoryProperties && G.vkDestroyInstance &&
           G.vkCreateDevice && g_get_dev;
}

static bool load_syms_device(void) {
    G.vkDestroyDevice = (void*)dsym("vkDestroyDevice");
    G.vkGetDeviceQueue = (void*)dsym("vkGetDeviceQueue");
    G.vkCreateBuffer = (void*)dsym("vkCreateBuffer");
    G.vkDestroyBuffer = (void*)dsym("vkDestroyBuffer");
    G.vkGetBufferMemoryRequirements = (void*)dsym("vkGetBufferMemoryRequirements");
    G.vkAllocateMemory = (void*)dsym("vkAllocateMemory");
    G.vkFreeMemory = (void*)dsym("vkFreeMemory");
    G.vkBindBufferMemory = (void*)dsym("vkBindBufferMemory");
    G.vkMapMemory = (void*)dsym("vkMapMemory");
    G.vkUnmapMemory = (void*)dsym("vkUnmapMemory");
    G.vkCreateImage = (void*)dsym("vkCreateImage");
    G.vkDestroyImage = (void*)dsym("vkDestroyImage");
    G.vkGetImageMemoryRequirements = (void*)dsym("vkGetImageMemoryRequirements");
    G.vkBindImageMemory = (void*)dsym("vkBindImageMemory");
    G.vkCreateImageView = (void*)dsym("vkCreateImageView");
    G.vkDestroyImageView = (void*)dsym("vkDestroyImageView");
    G.vkCreateSampler = (void*)dsym("vkCreateSampler");
    G.vkDestroySampler = (void*)dsym("vkDestroySampler");
    G.vkCreateDescriptorSetLayout = (void*)dsym("vkCreateDescriptorSetLayout");
    G.vkDestroyDescriptorSetLayout = (void*)dsym("vkDestroyDescriptorSetLayout");
    G.vkCreateDescriptorPool = (void*)dsym("vkCreateDescriptorPool");
    G.vkDestroyDescriptorPool = (void*)dsym("vkDestroyDescriptorPool");
    G.vkAllocateDescriptorSets = (void*)dsym("vkAllocateDescriptorSets");
    G.vkUpdateDescriptorSets = (void*)dsym("vkUpdateDescriptorSets");
    G.vkCreatePipelineLayout = (void*)dsym("vkCreatePipelineLayout");
    G.vkDestroyPipelineLayout = (void*)dsym("vkDestroyPipelineLayout");
    G.vkCreateShaderModule = (void*)dsym("vkCreateShaderModule");
    G.vkDestroyShaderModule = (void*)dsym("vkDestroyShaderModule");
    G.vkCreateRenderPass = (void*)dsym("vkCreateRenderPass");
    G.vkDestroyRenderPass = (void*)dsym("vkDestroyRenderPass");
    G.vkCreateFramebuffer = (void*)dsym("vkCreateFramebuffer");
    G.vkDestroyFramebuffer = (void*)dsym("vkDestroyFramebuffer");
    G.vkCreateGraphicsPipelines = (void*)dsym("vkCreateGraphicsPipelines");
    G.vkDestroyPipeline = (void*)dsym("vkDestroyPipeline");
    G.vkCreateCommandPool = (void*)dsym("vkCreateCommandPool");
    G.vkDestroyCommandPool = (void*)dsym("vkDestroyCommandPool");
    G.vkAllocateCommandBuffers = (void*)dsym("vkAllocateCommandBuffers");
    G.vkBeginCommandBuffer = (void*)dsym("vkBeginCommandBuffer");
    G.vkEndCommandBuffer = (void*)dsym("vkEndCommandBuffer");
    G.vkResetCommandBuffer = (void*)dsym("vkResetCommandBuffer");
    G.vkCmdPipelineBarrier = (void*)dsym("vkCmdPipelineBarrier");
    G.vkCmdCopyBufferToImage = (void*)dsym("vkCmdCopyBufferToImage");
    G.vkCmdCopyImageToBuffer = (void*)dsym("vkCmdCopyImageToBuffer");
    G.vkCmdBeginRenderPass = (void*)dsym("vkCmdBeginRenderPass");
    G.vkCmdEndRenderPass = (void*)dsym("vkCmdEndRenderPass");
    G.vkCmdBindPipeline = (void*)dsym("vkCmdBindPipeline");
    G.vkCmdBindDescriptorSets = (void*)dsym("vkCmdBindDescriptorSets");
    G.vkCmdBindVertexBuffers = (void*)dsym("vkCmdBindVertexBuffers");
    G.vkCmdSetViewport = (void*)dsym("vkCmdSetViewport");
    G.vkCmdSetScissor = (void*)dsym("vkCmdSetScissor");
    G.vkCmdDraw = (void*)dsym("vkCmdDraw");
    G.vkQueueSubmit = (void*)dsym("vkQueueSubmit");
    G.vkCreateFence = (void*)dsym("vkCreateFence");
    G.vkDestroyFence = (void*)dsym("vkDestroyFence");
    G.vkWaitForFences = (void*)dsym("vkWaitForFences");
    G.vkDeviceWaitIdle = (void*)dsym("vkDeviceWaitIdle");
    return G.vkDestroyDevice && G.vkGetDeviceQueue && G.vkCreateBuffer &&
           G.vkAllocateMemory && G.vkMapMemory && G.vkCreateImage &&
           G.vkCreateImageView && G.vkCreateSampler &&
           G.vkCreateDescriptorSetLayout && G.vkCreateDescriptorPool &&
           G.vkAllocateDescriptorSets && G.vkUpdateDescriptorSets &&
           G.vkCreatePipelineLayout && G.vkCreateShaderModule &&
           G.vkCreateRenderPass && G.vkCreateFramebuffer &&
           G.vkCreateGraphicsPipelines && G.vkCreateCommandPool &&
           G.vkAllocateCommandBuffers && G.vkBeginCommandBuffer &&
           G.vkEndCommandBuffer && G.vkCmdPipelineBarrier &&
           G.vkCmdCopyBufferToImage && G.vkCmdCopyImageToBuffer &&
           G.vkCmdBeginRenderPass && G.vkCmdEndRenderPass &&
           G.vkCmdBindPipeline && G.vkCmdBindDescriptorSets && G.vkCmdDraw &&
           G.vkQueueSubmit && G.vkCreateFence && G.vkWaitForFences;
}

static uint32_t find_mem_type(VkPhysicalDevice pd, uint32_t bits, uint32_t props) {
    VkPhysicalDeviceMemoryProperties_I mp;
    memset(&mp, 0, sizeof(mp));
    G.vkGetPhysicalDeviceMemoryProperties(pd, &mp);
    for (uint32_t i = 0; i < mp.memoryTypeCount && i < 32; i++)
        if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & props) == props) return i;
    return 0xFFFFFFFFu;
}

static VkResult alloc_bind(VkMemoryRequirements_I rq, uint32_t props, VkDeviceMemory* mem) {
    uint32_t t = find_mem_type(g_pd, rq.memoryTypeBits, props);
    if (t == 0xFFFFFFFFu) return -9; /* VK_ERROR_FEATURE_NOT_PRESENT */
    VkMemoryAllocateInfo_I ai;
    memset(&ai, 0, sizeof(ai));
    ai.sType = ST_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = rq.size;
    ai.memoryTypeIndex = t;
    return G.vkAllocateMemory(g_dev, &ai, NULL, mem);
}

static void destroy_target(void) {
    if (g_fb && G.vkDestroyFramebuffer) { G.vkDestroyFramebuffer(g_dev, g_fb, NULL); g_fb = NULL; }
    if (g_pipe && G.vkDestroyPipeline) { G.vkDestroyPipeline(g_dev, g_pipe, NULL); g_pipe = NULL; }
    if (g_view_src && G.vkDestroyImageView) { G.vkDestroyImageView(g_dev, g_view_src, NULL); g_view_src = NULL; }
    if (g_view_dst && G.vkDestroyImageView) { G.vkDestroyImageView(g_dev, g_view_dst, NULL); g_view_dst = NULL; }
    if (g_img_src && G.vkDestroyImage) { G.vkDestroyImage(g_dev, g_img_src, NULL); g_img_src = NULL; }
    if (g_img_dst && G.vkDestroyImage) { G.vkDestroyImage(g_dev, g_img_dst, NULL); g_img_dst = NULL; }
    if (g_mem_src && G.vkFreeMemory) { G.vkFreeMemory(g_dev, g_mem_src, NULL); g_mem_src = NULL; }
    if (g_mem_dst && G.vkFreeMemory) { G.vkFreeMemory(g_dev, g_mem_dst, NULL); g_mem_dst = NULL; }
    if (g_buf_in && G.vkDestroyBuffer) { G.vkDestroyBuffer(g_dev, g_buf_in, NULL); g_buf_in = NULL; }
    if (g_buf_out && G.vkDestroyBuffer) { G.vkDestroyBuffer(g_dev, g_buf_out, NULL); g_buf_out = NULL; }
    if (g_mem_in && G.vkFreeMemory) { G.vkFreeMemory(g_dev, g_mem_in, NULL); g_mem_in = NULL; }
    if (g_mem_out && G.vkFreeMemory) { G.vkFreeMemory(g_dev, g_mem_out, NULL); g_mem_out = NULL; }
    free(g_up); g_up = NULL;
    free(g_down); g_down = NULL;
    g_w = g_h = 0;
}

static bool make_image_fmt(int w, int h, uint32_t format, uint32_t usage, uint32_t aspect,
                           VkImage* img, VkDeviceMemory* mem, VkImageView* view) {
    *img = NULL; *mem = NULL; *view = NULL;
    VkImageCreateInfo_I ii;
    memset(&ii, 0, sizeof(ii));
    ii.sType = ST_IMAGE_CREATE_INFO;
    ii.imageType = VK_IMAGE_TYPE_2D_I;
    ii.format = format;
    ii.extent.width = (uint32_t)w; ii.extent.height = (uint32_t)h; ii.extent.depth = 1;
    ii.mipLevels = 1; ii.arrayLayers = 1;
    ii.samples = VKF_SAMPLE_COUNT_1;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL_I;
    ii.usage = usage;
    ii.sharingMode = 0; /* EXCLUSIVE */
    ii.initialLayout = VK_LAYOUT_UNDEFINED_I;
    if (G.vkCreateImage(g_dev, &ii, NULL, img) != VK_SUCCESS_I) goto fail;
    VkMemoryRequirements_I rq;
    G.vkGetImageMemoryRequirements(g_dev, *img, &rq);
    if (alloc_bind(rq, VKF_MEM_DEVICE_LOCAL, mem) != VK_SUCCESS_I) goto fail;
    if (G.vkBindImageMemory(g_dev, *img, *mem, 0) != VK_SUCCESS_I) goto fail;
    VkImageViewCreateInfo_I vi;
    memset(&vi, 0, sizeof(vi));
    vi.sType = ST_IMAGE_VIEW_CREATE_INFO;
    vi.image = *img;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D_I;
    vi.format = format;
    vi.components.r = vi.components.g = vi.components.b = vi.components.a = 0; /* IDENTITY */
    vi.subresourceRange.aspectMask = aspect;
    vi.subresourceRange.baseMipLevel = 0; vi.subresourceRange.levelCount = 1;
    vi.subresourceRange.baseArrayLayer = 0; vi.subresourceRange.layerCount = 1;
    if (G.vkCreateImageView(g_dev, &vi, NULL, view) != VK_SUCCESS_I) goto fail;
    return true;
fail:
    if (*view && G.vkDestroyImageView) { G.vkDestroyImageView(g_dev, *view, NULL); *view = NULL; }
    if (*img && G.vkDestroyImage) { G.vkDestroyImage(g_dev, *img, NULL); *img = NULL; }
    if (*mem && G.vkFreeMemory) { G.vkFreeMemory(g_dev, *mem, NULL); *mem = NULL; }
    return false;
}

static bool make_image(int w, int h, uint32_t usage,
                       VkImage* img, VkDeviceMemory* mem, VkImageView* view) {
    return make_image_fmt(w, h, VK_FORMAT_RGBA8, usage, VKF_IMAGE_ASPECT_COLOR, img, mem, view);
}

static bool make_buffer_usage(uint64_t bytes, uint32_t usage, VkBuffer* buf, VkDeviceMemory* mem) {
    *buf = NULL; *mem = NULL;
    VkBufferCreateInfo_I bi;
    memset(&bi, 0, sizeof(bi));
    bi.sType = ST_BUFFER_CREATE_INFO;
    bi.size = bytes;
    bi.usage = usage;
    bi.sharingMode = 0; /* EXCLUSIVE */
    if (G.vkCreateBuffer(g_dev, &bi, NULL, buf) != VK_SUCCESS_I) goto fail;
    VkMemoryRequirements_I rq;
    G.vkGetBufferMemoryRequirements(g_dev, *buf, &rq);
    if (alloc_bind(rq, VKF_MEM_HOST_VISIBLE | VKF_MEM_HOST_COHERENT, mem) != VK_SUCCESS_I) goto fail;
    if (G.vkBindBufferMemory(g_dev, *buf, *mem, 0) != VK_SUCCESS_I) goto fail;
    return true;
fail:
    if (*buf && G.vkDestroyBuffer) { G.vkDestroyBuffer(g_dev, *buf, NULL); *buf = NULL; }
    if (*mem && G.vkFreeMemory) { G.vkFreeMemory(g_dev, *mem, NULL); *mem = NULL; }
    return false;
}

static bool make_buffer(uint64_t bytes, VkBuffer* buf, VkDeviceMemory* mem) {
    return make_buffer_usage(bytes, VKF_BUFFER_TRANSFER_SRC | VKF_BUFFER_TRANSFER_DST, buf, mem);
}

static bool make_pipeline(int w, int h) {
    VkPipelineShaderStageCreateInfo_I stages[2];
    memset(stages, 0, sizeof(stages));
    stages[0].sType = ST_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_STAGE_VERTEX_I;
    stages[0].module = g_sh_v;
    stages[0].pName = "main";
    stages[1].sType = ST_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_STAGE_FRAGMENT_I;
    stages[1].module = g_sh_f;
    stages[1].pName = "main";

    VkPipelineVertexInputStateCreateInfo_I vi;
    memset(&vi, 0, sizeof(vi));
    vi.sType = ST_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;

    VkPipelineInputAssemblyStateCreateInfo_I ia;
    memset(&ia, 0, sizeof(ia));
    ia.sType = ST_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = VK_TOPOLOGY_TRIANGLE_LIST_I;

    /* viewport/scissor fixos no pipeline (por tamanho; ver gpu_alloc_target) */
    VkViewport_I viewport = { 0.0f, 0.0f, (float)w, (float)h, 0.0f, 1.0f };
    VkRect2D_I scissor;
    memset(&scissor, 0, sizeof(scissor));
    scissor.extent.width = (uint32_t)w; scissor.extent.height = (uint32_t)h;
    VkPipelineViewportStateCreateInfo_I vp;
    memset(&vp, 0, sizeof(vp));
    vp.sType = ST_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vp.viewportCount = 1; vp.pViewports = &viewport;
    vp.scissorCount = 1; vp.pScissors = &scissor;

    VkPipelineRasterizationStateCreateInfo_I rs;
    memset(&rs, 0, sizeof(rs));
    rs.sType = ST_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rs.polygonMode = VK_POLYGON_FILL_I;
    rs.cullMode = VK_CULL_NONE_I;
    rs.frontFace = VK_FRONT_CCW_I;
    rs.lineWidth = 1.0f;

    VkPipelineMultisampleStateCreateInfo_I ms;
    memset(&ms, 0, sizeof(ms));
    ms.sType = ST_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples = VKF_SAMPLE_COUNT_1;

    VkPipelineColorBlendAttachmentState_I cb;
    memset(&cb, 0, sizeof(cb));
    cb.blendEnable = 0; /* VK_FALSE */
    cb.srcColorBlendFactor = VK_BLEND_ONE_I;
    cb.dstColorBlendFactor = VK_BLEND_ZERO_I;
    cb.colorBlendOp = VK_BLEND_OP_ADD_I;
    cb.srcAlphaBlendFactor = VK_BLEND_ONE_I;
    cb.dstAlphaBlendFactor = VK_BLEND_ZERO_I;
    cb.alphaBlendOp = VK_BLEND_OP_ADD_I;
    cb.colorWriteMask = VKF_COLOR_COMPONENT_RGBA;

    VkPipelineColorBlendStateCreateInfo_I cbs;
    memset(&cbs, 0, sizeof(cbs));
    cbs.sType = ST_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cbs.logicOp = VK_LOGIC_OP_COPY_I;
    cbs.attachmentCount = 1; cbs.pAttachments = &cb;

    VkGraphicsPipelineCreateInfo_I gi;
    memset(&gi, 0, sizeof(gi));
    gi.sType = ST_GRAPHICS_PIPELINE_CREATE_INFO;
    gi.stageCount = 2; gi.pStages = stages;
    gi.pVertexInputState = &vi;
    gi.pInputAssemblyState = &ia;
    gi.pViewportState = &vp;
    gi.pRasterizationState = &rs;
    gi.pMultisampleState = &ms;
    gi.pColorBlendState = &cbs;
    gi.layout = g_playout;
    gi.renderPass = g_rpass;
    gi.subpass = 0;
    gi.basePipelineHandle = NULL;
    gi.basePipelineIndex = -1;
    return G.vkCreateGraphicsPipelines(g_dev, NULL, 1, &gi, NULL, &g_pipe) == VK_SUCCESS_I;
}

static bool gpu_alloc_target(int w, int h) {
    if (w == g_w && h == g_h && g_img_src && g_img_dst && g_pipe && g_fb) return true;
    if (g_dev) destroy_target();

    uint64_t bytes = (uint64_t)w * (uint64_t)h * 4u;
    if (!make_buffer(bytes, &g_buf_in, &g_mem_in)) goto fail;
    if (!make_buffer(bytes, &g_buf_out, &g_mem_out)) goto fail;
    if (!make_image(w, h, VKF_IMAGE_SAMPLED | VKF_IMAGE_TRANSFER_DST, &g_img_src, &g_mem_src, &g_view_src)) goto fail;
    if (!make_image(w, h, VKF_IMAGE_COLOR_ATTACHMENT | VKF_IMAGE_TRANSFER_SRC, &g_img_dst, &g_mem_dst, &g_view_dst)) goto fail;

    /* descritor do passe aponta para a imagem de entrada atual */
    {
        VkDescriptorImageInfo_I di;
        memset(&di, 0, sizeof(di));
        di.sampler = g_sampler;
        di.imageView = g_view_src;
        di.imageLayout = VK_LAYOUT_SHADER_READ_ONLY_I;
        VkWriteDescriptorSet_I wr;
        memset(&wr, 0, sizeof(wr));
        wr.sType = ST_WRITE_DESCRIPTOR_SET;
        wr.dstSet = g_dset;
        wr.dstBinding = 0; wr.dstArrayElement = 0; wr.descriptorCount = 1;
        wr.descriptorType = VK_DESC_COMBINED_IMAGE_SAMPLER_I;
        wr.pImageInfo = &di;
        G.vkUpdateDescriptorSets(g_dev, 1, &wr, 0, NULL);
    }

    if (!make_pipeline(w, h)) goto fail;

    {
        VkFramebufferCreateInfo_I fi;
        memset(&fi, 0, sizeof(fi));
        fi.sType = ST_FRAMEBUFFER_CREATE_INFO;
        fi.renderPass = g_rpass;
        fi.attachmentCount = 1; fi.pAttachments = &g_view_dst;
        fi.width = (uint32_t)w; fi.height = (uint32_t)h; fi.layers = 1;
        if (G.vkCreateFramebuffer(g_dev, &fi, NULL, &g_fb) != VK_SUCCESS_I) goto fail;
    }

    free(g_up); g_up = NULL;
    free(g_down); g_down = NULL;
    g_up = (unsigned char*)malloc((size_t)bytes);
    g_down = (unsigned char*)malloc((size_t)bytes);
    if (!g_up || !g_down) goto fail;

    g_w = w; g_h = h;
    return true;
fail:
    destroy_target();
    return false;
}

static bool gpu_setup_persistent(void) {
    /* sampler (NEAREST: passe 1:1 exato, sem sangrar a borda) */
    {
        VkSamplerCreateInfo_I si;
        memset(&si, 0, sizeof(si));
        si.sType = ST_SAMPLER_CREATE_INFO;
        si.magFilter = VK_FILTER_NEAREST_I;
        si.minFilter = VK_FILTER_NEAREST_I;
        si.mipmapMode = VK_MIPMAP_NEAREST_I;
        si.addressModeU = VK_ADDRESS_CLAMP_TO_EDGE_I;
        si.addressModeV = VK_ADDRESS_CLAMP_TO_EDGE_I;
        si.addressModeW = VK_ADDRESS_CLAMP_TO_EDGE_I;
        si.maxAnisotropy = 1.0f;
        si.borderColor = 0; /* FLOAT_TRANSPARENT_BLACK */
        if (G.vkCreateSampler(g_dev, &si, NULL, &g_sampler) != VK_SUCCESS_I) return false;
    }
    /* descriptor set: binding 0 = imagem amostrada do fragment shader */
    {
        VkDescriptorSetLayoutBinding_I b;
        memset(&b, 0, sizeof(b));
        b.binding = 0;
        b.descriptorType = VK_DESC_COMBINED_IMAGE_SAMPLER_I;
        b.descriptorCount = 1;
        b.stageFlags = VK_STAGE_FRAGMENT_I;
        VkDescriptorSetLayoutCreateInfo_I li;
        memset(&li, 0, sizeof(li));
        li.sType = ST_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        li.bindingCount = 1; li.pBindings = &b;
        if (G.vkCreateDescriptorSetLayout(g_dev, &li, NULL, &g_dsl) != VK_SUCCESS_I) return false;

        VkDescriptorPoolSize_I ps = { VK_DESC_COMBINED_IMAGE_SAMPLER_I, 1 };
        VkDescriptorPoolCreateInfo_I pi;
        memset(&pi, 0, sizeof(pi));
        pi.sType = ST_DESCRIPTOR_POOL_CREATE_INFO;
        pi.flags = VKF_DESC_POOL_FREE_SET;
        pi.maxSets = 1; pi.poolSizeCount = 1; pi.pPoolSizes = &ps;
        if (G.vkCreateDescriptorPool(g_dev, &pi, NULL, &g_dpool) != VK_SUCCESS_I) return false;

        VkDescriptorSetAllocateInfo_I ai;
        memset(&ai, 0, sizeof(ai));
        ai.sType = ST_DESCRIPTOR_SET_ALLOCATE_INFO;
        ai.descriptorPool = g_dpool;
        ai.descriptorSetCount = 1; ai.pSetLayouts = &g_dsl;
        if (G.vkAllocateDescriptorSets(g_dev, &ai, &g_dset) != VK_SUCCESS_I) return false;
    }
    /* pipeline layout */
    {
        VkPipelineLayoutCreateInfo_I li;
        memset(&li, 0, sizeof(li));
        li.sType = ST_PIPELINE_LAYOUT_CREATE_INFO;
        li.setLayoutCount = 1; li.pSetLayouts = &g_dsl;
        if (G.vkCreatePipelineLayout(g_dev, &li, NULL, &g_playout) != VK_SUCCESS_I) return false;
    }
    /* shaders SPIR-V (fullscreen triangle gerado por gl_VertexIndex) */
    {
        VkShaderModuleCreateInfo_I ci;
        memset(&ci, 0, sizeof(ci));
        ci.sType = ST_SHADER_MODULE_CREATE_INFO;
        ci.codeSize = VK_SPIRV_VERT_LEN;
        ci.pCode = (const uint32_t*)VK_SPIRV_VERT;
        if (G.vkCreateShaderModule(g_dev, &ci, NULL, &g_sh_v) != VK_SUCCESS_I) return false;
        ci.codeSize = VK_SPIRV_FRAG_LEN;
        ci.pCode = (const uint32_t*)VK_SPIRV_FRAG;
        if (G.vkCreateShaderModule(g_dev, &ci, NULL, &g_sh_f) != VK_SUCCESS_I) return false;
    }
    /* render pass: limpa, desenha, termina em TRANSFER_SRC para a copia de volta */
    {
        VkAttachmentDescription_I at;
        memset(&at, 0, sizeof(at));
        at.format = VK_FORMAT_RGBA8;
        at.samples = VKF_SAMPLE_COUNT_1;
        at.loadOp = VK_ATTACH_LOAD_CLEAR_I;
        at.storeOp = VK_ATTACH_STORE_STORE_I;
        at.stencilLoadOp = VK_ATTACH_LOAD_DONT_CARE_I;
        at.stencilStoreOp = VK_ATTACH_STORE_DONT_CARE_I;
        at.initialLayout = VK_LAYOUT_UNDEFINED_I;
        at.finalLayout = VK_LAYOUT_TRANSFER_SRC_I;
        VkAttachmentReference_I ref = { 0, VK_LAYOUT_COLOR_ATTACHMENT_I };
        VkSubpassDescription_I sub;
        memset(&sub, 0, sizeof(sub));
        sub.pipelineBindPoint = VK_BIND_POINT_GRAPHICS_I;
        sub.colorAttachmentCount = 1; sub.pColorAttachments = &ref;
        VkSubpassDependency_I dep;
        memset(&dep, 0, sizeof(dep));
        dep.srcSubpass = 0; dep.dstSubpass = VK_SUBPASS_EXTERNAL_I;
        dep.srcStageMask = VKF_STAGE_COLOR_ATTACHMENT_OUTPUT;
        dep.dstStageMask = VKF_STAGE_TRANSFER;
        dep.srcAccessMask = VKF_ACCESS_COLOR_ATTACHMENT_WRITE;
        dep.dstAccessMask = VKF_ACCESS_TRANSFER_READ;
        VkRenderPassCreateInfo_I ri;
        memset(&ri, 0, sizeof(ri));
        ri.sType = ST_RENDER_PASS_CREATE_INFO;
        ri.attachmentCount = 1; ri.pAttachments = &at;
        ri.subpassCount = 1; ri.pSubpasses = &sub;
        ri.dependencyCount = 1; ri.pDependencies = &dep;
        if (G.vkCreateRenderPass(g_dev, &ri, NULL, &g_rpass) != VK_SUCCESS_I) return false;
    }
    /* command pool + buffer */
    {
        VkCommandPoolCreateInfo_I pi;
        memset(&pi, 0, sizeof(pi));
        /* queueFamilyIndex preenchido pelo chamador via global temporario */
        pi.sType = ST_COMMAND_POOL_CREATE_INFO;
        pi.flags = VKF_CMD_POOL_RESET;
        pi.queueFamilyIndex = g_qfamily; /* definido em ng_vk_init antes desta chamada */
        if (G.vkCreateCommandPool(g_dev, &pi, NULL, &g_cpool) != VK_SUCCESS_I) return false;
        VkCommandBufferAllocateInfo_I ai;
        memset(&ai, 0, sizeof(ai));
        ai.sType = ST_COMMAND_BUFFER_ALLOCATE_INFO;
        ai.commandPool = g_cpool;
        ai.level = VK_CMD_LEVEL_PRIMARY_I;
        ai.commandBufferCount = 1;
        if (G.vkAllocateCommandBuffers(g_dev, &ai, &g_cmd) != VK_SUCCESS_I) return false;
    }
    return true;
}

/* ================================================================== */
/* Rasterizacao 3D na GPU (Vulkan): pipeline grafico + depth + UBO     */
/* ================================================================== */

static void vk_raster_destroy_target(void) {
    if (g_rfb && G.vkDestroyFramebuffer) { G.vkDestroyFramebuffer(g_dev, g_rfb, NULL); g_rfb = NULL; }
    if (g_rview_c && G.vkDestroyImageView) { G.vkDestroyImageView(g_dev, g_rview_c, NULL); g_rview_c = NULL; }
    if (g_rview_d && G.vkDestroyImageView) { G.vkDestroyImageView(g_dev, g_rview_d, NULL); g_rview_d = NULL; }
    if (g_rimg_c && G.vkDestroyImage) { G.vkDestroyImage(g_dev, g_rimg_c, NULL); g_rimg_c = NULL; }
    if (g_rimg_d && G.vkDestroyImage) { G.vkDestroyImage(g_dev, g_rimg_d, NULL); g_rimg_d = NULL; }
    if (g_rmem_ic && G.vkFreeMemory) { G.vkFreeMemory(g_dev, g_rmem_ic, NULL); g_rmem_ic = NULL; }
    if (g_rmem_id && G.vkFreeMemory) { G.vkFreeMemory(g_dev, g_rmem_id, NULL); g_rmem_id = NULL; }
    VkBuffer* bufs[4] = { &g_rbuf_cu, &g_rbuf_cd, &g_rbuf_du, &g_rbuf_dd };
    VkDeviceMemory* mems[4] = { &g_rmem_cu, &g_rmem_cd, &g_rmem_du, &g_rmem_dd };
    for (int i = 0; i < 4; i++) {
        if (*bufs[i] && G.vkDestroyBuffer) { G.vkDestroyBuffer(g_dev, *bufs[i], NULL); *bufs[i] = NULL; }
        if (*mems[i] && G.vkFreeMemory) { G.vkFreeMemory(g_dev, *mems[i], NULL); *mems[i] = NULL; }
    }
    g_rw = g_rh = 0;
}

static void vk_raster_destroy_vbos(void) {
    if (g_rvbos && g_dev) {
        for (size_t i = 0; i < g_rvbos_n; i++) {
            if (g_rvbos[i].buf && G.vkDestroyBuffer) G.vkDestroyBuffer(g_dev, g_rvbos[i].buf, NULL);
            if (g_rvbos[i].mem && G.vkFreeMemory) G.vkFreeMemory(g_dev, g_rvbos[i].mem, NULL);
        }
    }
    free(g_rvbos); g_rvbos = NULL;
    g_rvbos_n = g_rvbos_cap = 0;
}

static void vk_raster_cleanup(void) {
    if (g_dev) {
        vk_raster_destroy_target();
        vk_raster_destroy_vbos();
        for (int i = 0; i < 6; i++) {
            if (g_rpipe[i] && G.vkDestroyPipeline) { G.vkDestroyPipeline(g_dev, g_rpipe[i], NULL); g_rpipe[i] = NULL; }
        }
        for (int i = 0; i < 3; i++) {
            if (g_rsh_f[i] && G.vkDestroyShaderModule) { G.vkDestroyShaderModule(g_dev, g_rsh_f[i], NULL); g_rsh_f[i] = NULL; }
        }
        if (g_rsh_v && G.vkDestroyShaderModule) { G.vkDestroyShaderModule(g_dev, g_rsh_v, NULL); g_rsh_v = NULL; }
        if (g_rrpass && G.vkDestroyRenderPass) { G.vkDestroyRenderPass(g_dev, g_rrpass, NULL); g_rrpass = NULL; }
        if (g_rplayout && G.vkDestroyPipelineLayout) { G.vkDestroyPipelineLayout(g_dev, g_rplayout, NULL); g_rplayout = NULL; }
        if (g_rpool && G.vkDestroyDescriptorPool) { G.vkDestroyDescriptorPool(g_dev, g_rpool, NULL); g_rpool = NULL; }
        g_rdset = NULL;
        if (g_rdsl && G.vkDestroyDescriptorSetLayout) { G.vkDestroyDescriptorSetLayout(g_dev, g_rdsl, NULL); g_rdsl = NULL; }
        if (g_rubo && G.vkDestroyBuffer) { G.vkDestroyBuffer(g_dev, g_rubo, NULL); g_rubo = NULL; }
        if (g_rmem_ubo && G.vkFreeMemory) { G.vkFreeMemory(g_dev, g_rmem_ubo, NULL); g_rmem_ubo = NULL; }
    } else {
        free(g_rvbos); g_rvbos = NULL;
        g_rvbos_n = g_rvbos_cap = 0;
    }
    free(g_rq); g_rq = NULL;
    g_rq_n = g_rq_cap = 0;
    g_rubo_cap = 0;
    g_vk_raster_tried = false;
    g_vk_raster_ok = false;
    g_vk_raster_failed = false;
    snprintf(g_vk_raster_msg, sizeof(g_vk_raster_msg), "nao inicializado");
}

static bool vk_raster_shader(VkShaderModule* mod, const unsigned char* code, unsigned int len) {
    VkShaderModuleCreateInfo_I ci;
    memset(&ci, 0, sizeof(ci));
    ci.sType = ST_SHADER_MODULE_CREATE_INFO;
    ci.codeSize = (size_t)len;
    ci.pCode = (const uint32_t*)code;
    return G.vkCreateShaderModule(g_dev, &ci, NULL, mod) == VK_SUCCESS_I;
}

static bool vk_raster_make_pipes(void) {
    VkVertexInputBindingDescription_I bind;
    bind.binding = 0; bind.stride = (uint32_t)sizeof(NGNexusVertice3D);
    bind.inputRate = 0; /* VERTEX */
    VkVertexInputAttributeDescription_I attr[3];
    memset(attr, 0, sizeof(attr));
    attr[0].location = 0; attr[0].binding = 0;
    attr[0].format = VK_FORMAT_R32G32B32_SFLOAT_I;
    attr[0].offset = (uint32_t)offsetof(NGNexusVertice3D, x);
    attr[1].location = 1; attr[1].binding = 0;
    attr[1].format = VK_FORMAT_R32G32B32_SFLOAT_I;
    attr[1].offset = (uint32_t)offsetof(NGNexusVertice3D, nx);
    attr[2].location = 2; attr[2].binding = 0;
    attr[2].format = VK_FORMAT_RGBA8_I;
    attr[2].offset = (uint32_t)offsetof(NGNexusVertice3D, r);

    VkPipelineVertexInputStateCreateInfo_I vi;
    memset(&vi, 0, sizeof(vi));
    vi.sType = ST_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vi.vertexBindingDescriptionCount = 1; vi.pVertexBindingDescriptions = &bind;
    vi.vertexAttributeDescriptionCount = 3; vi.pVertexAttributeDescriptions = attr;

    VkPipelineInputAssemblyStateCreateInfo_I ia;
    memset(&ia, 0, sizeof(ia));
    ia.sType = ST_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = VK_TOPOLOGY_TRIANGLE_LIST_I;

    VkViewport_I dummyvp = { 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 1.0f };
    VkRect2D_I dummysc; memset(&dummysc, 0, sizeof(dummysc));
    dummysc.extent.width = 1; dummysc.extent.height = 1;
    VkPipelineViewportStateCreateInfo_I vp;
    memset(&vp, 0, sizeof(vp));
    vp.sType = ST_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vp.viewportCount = 1; vp.pViewports = &dummyvp;
    vp.scissorCount = 1; vp.pScissors = &dummysc;

    uint32_t dyn[2] = { VK_DYNAMIC_VIEWPORT_I, VK_DYNAMIC_SCISSOR_I };
    VkPipelineDynamicStateCreateInfo_I ds;
    memset(&ds, 0, sizeof(ds));
    ds.sType = ST_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    ds.dynamicStateCount = 2; ds.pDynamicStates = dyn;

    VkPipelineRasterizationStateCreateInfo_I rs;
    memset(&rs, 0, sizeof(rs));
    rs.sType = ST_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rs.polygonMode = VK_POLYGON_FILL_I;
    rs.cullMode = VK_CULL_NONE_I;
    /* O shader inverte Y (clip do CPU/OpenGL -> clip do Vulkan). O Vulkan
       define a frente em coordenadas de framebuffer (Y para baixo), o que
       compensa a inversao: frente CCW continua CCW. */
    rs.frontFace = VK_FRONT_CCW_I;
    rs.lineWidth = 1.0f;

    VkPipelineMultisampleStateCreateInfo_I ms;
    memset(&ms, 0, sizeof(ms));
    ms.sType = ST_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples = VKF_SAMPLE_COUNT_1;

    VkPipelineDepthStencilStateCreateInfo_I dss;
    memset(&dss, 0, sizeof(dss));
    dss.sType = ST_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    dss.depthTestEnable = 1;
    dss.depthWriteEnable = 1;
    dss.depthCompareOp = VK_COMPARE_OP_LESS_I;
    dss.depthBoundsTestEnable = 0;
    dss.stencilTestEnable = 0;
    dss.minDepthBounds = 0.0f; dss.maxDepthBounds = 1.0f;

    VkPipelineColorBlendAttachmentState_I cb;
    memset(&cb, 0, sizeof(cb));
    cb.blendEnable = 0;
    cb.srcColorBlendFactor = VK_BLEND_ONE_I;
    cb.dstColorBlendFactor = VK_BLEND_ZERO_I;
    cb.colorBlendOp = VK_BLEND_OP_ADD_I;
    cb.srcAlphaBlendFactor = VK_BLEND_ONE_I;
    cb.dstAlphaBlendFactor = VK_BLEND_ZERO_I;
    cb.alphaBlendOp = VK_BLEND_OP_ADD_I;
    cb.colorWriteMask = VKF_COLOR_COMPONENT_RGBA;
    VkPipelineColorBlendStateCreateInfo_I cbs;
    memset(&cbs, 0, sizeof(cbs));
    cbs.sType = ST_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cbs.logicOp = VK_LOGIC_OP_COPY_I;
    cbs.attachmentCount = 1; cbs.pAttachments = &cb;

    for (int sh = 0; sh < 3; sh++) {
        for (int cu = 0; cu < 2; cu++) {
            VkPipelineShaderStageCreateInfo_I st[2];
            memset(st, 0, sizeof(st));
            st[0].sType = ST_PIPELINE_SHADER_STAGE_CREATE_INFO;
            st[0].stage = VK_STAGE_VERTEX_I;
            st[0].module = g_rsh_v; st[0].pName = "main";
            st[1].sType = ST_PIPELINE_SHADER_STAGE_CREATE_INFO;
            st[1].stage = VK_STAGE_FRAGMENT_I;
            st[1].module = g_rsh_f[sh]; st[1].pName = "main";
            VkPipelineRasterizationStateCreateInfo_I rsi = rs;
            rsi.cullMode = cu ? VK_CULL_MODE_BACK_I : VK_CULL_NONE_I;
            VkGraphicsPipelineCreateInfo_I gi;
            memset(&gi, 0, sizeof(gi));
            gi.sType = ST_GRAPHICS_PIPELINE_CREATE_INFO;
            gi.stageCount = 2; gi.pStages = st;
            gi.pVertexInputState = &vi;
            gi.pInputAssemblyState = &ia;
            gi.pViewportState = &vp;
            gi.pRasterizationState = &rsi;
            gi.pMultisampleState = &ms;
            gi.pDepthStencilState = &dss;
            gi.pColorBlendState = &cbs;
            gi.pDynamicState = &ds;
            gi.layout = g_rplayout;
            gi.renderPass = g_rrpass;
            gi.subpass = 0;
            gi.basePipelineHandle = NULL;
            gi.basePipelineIndex = -1;
            int idx = sh * 2 + cu;
            if (G.vkCreateGraphicsPipelines(g_dev, NULL, 1, &gi, NULL, &g_rpipe[idx]) != VK_SUCCESS_I)
                return false;
        }
    }
    return true;
}

static bool vk_raster_setup_persistent(void) {
    if (g_vk_raster_tried) return g_vk_raster_ok;
    g_vk_raster_tried = true;
    if (!G.vkCmdBindVertexBuffers || !G.vkCmdSetViewport || !G.vkCmdSetScissor) {
        snprintf(g_vk_raster_msg, sizeof(g_vk_raster_msg), "funcoes Vulkan de rasterizacao ausentes no loader");
        return false;
    }
    VkDescriptorSetLayoutBinding_I b;
    memset(&b, 0, sizeof(b));
    b.binding = 0;
    b.descriptorType = VK_DESC_UNIFORM_BUFFER_DYNAMIC_I;
    b.descriptorCount = 1;
    b.stageFlags = VK_STAGE_VERTEX_I | VK_STAGE_FRAGMENT_I;
    VkDescriptorSetLayoutCreateInfo_I dli;
    memset(&dli, 0, sizeof(dli));
    dli.sType = ST_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    dli.bindingCount = 1; dli.pBindings = &b;
    if (G.vkCreateDescriptorSetLayout(g_dev, &dli, NULL, &g_rdsl) != VK_SUCCESS_I) goto fail;

    VkDescriptorPoolSize_I ps = { VK_DESC_UNIFORM_BUFFER_DYNAMIC_I, 1 };
    VkDescriptorPoolCreateInfo_I dpi;
    memset(&dpi, 0, sizeof(dpi));
    dpi.sType = ST_DESCRIPTOR_POOL_CREATE_INFO;
    dpi.maxSets = 1; dpi.poolSizeCount = 1; dpi.pPoolSizes = &ps;
    if (G.vkCreateDescriptorPool(g_dev, &dpi, NULL, &g_rpool) != VK_SUCCESS_I) goto fail;

    VkDescriptorSetAllocateInfo_I dai;
    memset(&dai, 0, sizeof(dai));
    dai.sType = ST_DESCRIPTOR_SET_ALLOCATE_INFO;
    dai.descriptorPool = g_rpool;
    dai.descriptorSetCount = 1; dai.pSetLayouts = &g_rdsl;
    if (G.vkAllocateDescriptorSets(g_dev, &dai, &g_rdset) != VK_SUCCESS_I) goto fail;

    VkPipelineLayoutCreateInfo_I pli;
    memset(&pli, 0, sizeof(pli));
    pli.sType = ST_PIPELINE_LAYOUT_CREATE_INFO;
    pli.setLayoutCount = 1; pli.pSetLayouts = &g_rdsl;
    if (G.vkCreatePipelineLayout(g_dev, &pli, NULL, &g_rplayout) != VK_SUCCESS_I) goto fail;

    if (!vk_raster_shader(&g_rsh_v, VK_SPIRV_RASTER_VERT, VK_SPIRV_RASTER_VERT_LEN)) goto fail;
    if (!vk_raster_shader(&g_rsh_f[0], VK_SPIRV_RASTER_LAMBERT, VK_SPIRV_RASTER_LAMBERT_LEN)) goto fail;
    if (!vk_raster_shader(&g_rsh_f[1], VK_SPIRV_RASTER_TOON, VK_SPIRV_RASTER_TOON_LEN)) goto fail;
    if (!vk_raster_shader(&g_rsh_f[2], VK_SPIRV_RASTER_EMISSIVE, VK_SPIRV_RASTER_EMISSIVE_LEN)) goto fail;

    {
        VkAttachmentDescription_I at[2];
        memset(at, 0, sizeof(at));
        at[0].format = VK_FORMAT_RGBA8_I;
        at[0].samples = VKF_SAMPLE_COUNT_1;
        at[0].loadOp = VK_ATTACH_LOAD_LOAD_I;
        at[0].storeOp = VK_ATTACH_STORE_STORE_I;
        at[0].stencilLoadOp = VK_ATTACH_LOAD_DONT_CARE_I;
        at[0].stencilStoreOp = VK_ATTACH_STORE_DONT_CARE_I;
        at[0].initialLayout = VK_LAYOUT_COLOR_ATTACHMENT_I;
        at[0].finalLayout = VK_LAYOUT_TRANSFER_SRC_I;
        at[1].format = VK_FORMAT_D32_SFLOAT_I;
        at[1].samples = VKF_SAMPLE_COUNT_1;
        at[1].loadOp = VK_ATTACH_LOAD_LOAD_I;
        at[1].storeOp = VK_ATTACH_STORE_STORE_I;
        at[1].stencilLoadOp = VK_ATTACH_LOAD_DONT_CARE_I;
        at[1].stencilStoreOp = VK_ATTACH_STORE_DONT_CARE_I;
        at[1].initialLayout = VK_LAYOUT_DEPTH_STENCIL_ATTACHMENT_I;
        at[1].finalLayout = VK_LAYOUT_TRANSFER_SRC_I;

        VkAttachmentReference_I cref = { 0, VK_LAYOUT_COLOR_ATTACHMENT_I };
        VkAttachmentReference_I dref = { 1, VK_LAYOUT_DEPTH_STENCIL_ATTACHMENT_I };
        VkSubpassDescription_I sub;
        memset(&sub, 0, sizeof(sub));
        sub.pipelineBindPoint = VK_BIND_POINT_GRAPHICS_I;
        sub.colorAttachmentCount = 1; sub.pColorAttachments = &cref;
        sub.pDepthStencilAttachment = &dref;

        VkSubpassDependency_I dep;
        memset(&dep, 0, sizeof(dep));
        dep.srcSubpass = 0; dep.dstSubpass = VK_SUBPASS_EXTERNAL_I;
        dep.srcStageMask = VKF_STAGE_COLOR_ATTACHMENT_OUTPUT |
                           VKF_STAGE_EARLY_FRAGMENT_TESTS |
                           VKF_STAGE_LATE_FRAGMENT_TESTS;
        dep.dstStageMask = VKF_STAGE_TRANSFER;
        dep.srcAccessMask = VKF_ACCESS_COLOR_ATTACHMENT_WRITE |
                            VKF_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE;
        dep.dstAccessMask = VKF_ACCESS_TRANSFER_READ;

        VkRenderPassCreateInfo_I ri;
        memset(&ri, 0, sizeof(ri));
        ri.sType = ST_RENDER_PASS_CREATE_INFO;
        ri.attachmentCount = 2; ri.pAttachments = at;
        ri.subpassCount = 1; ri.pSubpasses = &sub;
        ri.dependencyCount = 1; ri.pDependencies = &dep;
        if (G.vkCreateRenderPass(g_dev, &ri, NULL, &g_rrpass) != VK_SUCCESS_I) goto fail;
    }

    if (!vk_raster_make_pipes()) goto fail;
    g_vk_raster_ok = true;
    snprintf(g_vk_raster_msg, sizeof(g_vk_raster_msg), "ok");
    return true;
fail:
    vk_raster_cleanup();
    g_vk_raster_tried = true;
    snprintf(g_vk_raster_msg, sizeof(g_vk_raster_msg), "falha ao criar pipeline de rasterizacao Vulkan");
    return false;
}

const char* ng_vk_raster_motivo(void) { return g_vk_raster_msg; }

bool ng_vk_raster_ativo(void) {
    if (!g_ready) return false;
    if (!g_vk_raster_tried) vk_raster_setup_persistent();
    return g_vk_raster_ok && !g_vk_raster_failed;
}

bool ng_vk_raster_pendente(void) { return g_rq_n > 0; }
void ng_vk_raster_limpar_fila(void) { g_rq_n = 0; }
void ng_vk_raster_limpar_profundidade(void) { /* alvo re-sincronizado a cada flush */ }

void ng_vk_raster_invalidar_malha(int malha_id) {
    for (size_t i = 0; i < g_rvbos_n; i++) {
        if (g_rvbos[i].malha_id == malha_id) {
            if (g_rvbos[i].buf && g_dev && G.vkDestroyBuffer) G.vkDestroyBuffer(g_dev, g_rvbos[i].buf, NULL);
            if (g_rvbos[i].mem && g_dev && G.vkFreeMemory) G.vkFreeMemory(g_dev, g_rvbos[i].mem, NULL);
            g_rvbos[i] = g_rvbos[g_rvbos_n - 1];
            g_rvbos_n--;
            return;
        }
    }
}

bool ng_vk_raster_malha(int malha_id, const NGNexusVertice3D* verts, size_t n_verts,
                        uintptr_t* out_vbo, size_t* out_n) {
    if (!ng_vk_raster_ativo() || !verts || n_verts < 3 || malha_id <= 0 || !out_vbo || !out_n)
        return false;
    for (size_t i = 0; i < g_rvbos_n; i++) {
        if (g_rvbos[i].malha_id == malha_id) {
            if (g_rvbos[i].buf && g_rvbos[i].n_verts == n_verts) {
                *out_vbo = (uintptr_t)g_rvbos[i].buf;
                *out_n = n_verts;
                return true;
            }
            if (g_rvbos[i].buf && G.vkDestroyBuffer) G.vkDestroyBuffer(g_dev, g_rvbos[i].buf, NULL);
            if (g_rvbos[i].mem && G.vkFreeMemory) G.vkFreeMemory(g_dev, g_rvbos[i].mem, NULL);
            g_rvbos[i].buf = NULL; g_rvbos[i].mem = NULL;
            break;
        }
    }
    size_t bytes = n_verts * sizeof(NGNexusVertice3D);
    VkBuffer buf = NULL; VkDeviceMemory mem = NULL;
    if (!make_buffer_usage((uint64_t)bytes, VKF_BUFFER_VERTEX, &buf, &mem)) return false;
    void* mapped = NULL;
    if (G.vkMapMemory(g_dev, mem, 0, (uint64_t)bytes, 0, &mapped) != VK_SUCCESS_I || !mapped) {
        if (G.vkDestroyBuffer) G.vkDestroyBuffer(g_dev, buf, NULL);
        if (G.vkFreeMemory) G.vkFreeMemory(g_dev, mem, NULL);
        return false;
    }
    memcpy(mapped, verts, bytes);
    G.vkUnmapMemory(g_dev, mem);
    for (size_t i = 0; i < g_rvbos_n; i++) {
        if (g_rvbos[i].malha_id == malha_id) {
            g_rvbos[i].buf = buf; g_rvbos[i].mem = mem; g_rvbos[i].n_verts = n_verts;
            *out_vbo = (uintptr_t)buf; *out_n = n_verts;
            return true;
        }
    }
    if (g_rvbos_n == g_rvbos_cap) {
        size_t nc = g_rvbos_cap ? g_rvbos_cap * 2 : 16;
        VkRasterVbo* p = (VkRasterVbo*)realloc(g_rvbos, nc * sizeof(VkRasterVbo));
        if (!p) {
            if (G.vkDestroyBuffer) G.vkDestroyBuffer(g_dev, buf, NULL);
            if (G.vkFreeMemory) G.vkFreeMemory(g_dev, mem, NULL);
            return false;
        }
        g_rvbos = p; g_rvbos_cap = nc;
    }
    g_rvbos[g_rvbos_n].malha_id = malha_id;
    g_rvbos[g_rvbos_n].buf = buf;
    g_rvbos[g_rvbos_n].mem = mem;
    g_rvbos[g_rvbos_n].n_verts = n_verts;
    g_rvbos_n++;
    *out_vbo = (uintptr_t)buf; *out_n = n_verts;
    return true;
}

bool ng_vk_raster_enfileirar(const NGNexusGpuRasterCmd* cmd) {
    if (!cmd || !ng_vk_raster_ativo()) return false;
    if (g_rq_n == g_rq_cap) {
        size_t nc = g_rq_cap ? g_rq_cap * 2 : 32;
        NGNexusGpuRasterCmd* p = (NGNexusGpuRasterCmd*)realloc(g_rq, nc * sizeof(NGNexusGpuRasterCmd));
        if (!p) return false;
        g_rq = p; g_rq_cap = nc;
    }
    g_rq[g_rq_n++] = *cmd;
    return true;
}

static bool vk_raster_ensure_ubo(size_t n) {
    if (n == 0) n = 1;
    if (!g_rubo || g_rubo_cap < n) {
        if (g_rubo && G.vkDestroyBuffer) { G.vkDestroyBuffer(g_dev, g_rubo, NULL); g_rubo = NULL; }
        if (g_rmem_ubo && G.vkFreeMemory) { G.vkFreeMemory(g_dev, g_rmem_ubo, NULL); g_rmem_ubo = NULL; }
        uint64_t bytes = (uint64_t)n * VK_RASTER_UBO_STRIDE;
        if (!make_buffer_usage(bytes, VKF_BUFFER_UNIFORM, &g_rubo, &g_rmem_ubo)) return false;
        g_rubo_cap = n;
        VkDescriptorBufferInfo_I bi;
        bi.buffer = g_rubo; bi.offset = 0; bi.range = VK_RASTER_UBO_SIZE;
        VkWriteDescriptorSet_I wr;
        memset(&wr, 0, sizeof(wr));
        wr.sType = ST_WRITE_DESCRIPTOR_SET;
        wr.dstSet = g_rdset;
        wr.dstBinding = 0; wr.dstArrayElement = 0; wr.descriptorCount = 1;
        wr.descriptorType = VK_DESC_UNIFORM_BUFFER_DYNAMIC_I;
        wr.pBufferInfo = &bi;
        G.vkUpdateDescriptorSets(g_dev, 1, &wr, 0, NULL);
    }
    return true;
}

static bool vk_raster_ensure_target(int w, int h) {
    if (g_rfb && g_rw == w && g_rh == h && g_rimg_c && g_rimg_d && g_rbuf_cu && g_rbuf_cd &&
        g_rbuf_du && g_rbuf_dd)
        return true;
    vk_raster_destroy_target();
    uint64_t bytes = (uint64_t)w * (uint64_t)h * 4u;
    uint32_t cusage = VKF_IMAGE_COLOR_ATTACHMENT | VKF_IMAGE_TRANSFER_SRC | VKF_IMAGE_TRANSFER_DST;
    uint32_t dusage = VKF_IMAGE_DEPTH_STENCIL_ATTACHMENT | VKF_IMAGE_TRANSFER_SRC | VKF_IMAGE_TRANSFER_DST;
    if (!make_image_fmt(w, h, VK_FORMAT_RGBA8_I, cusage, VKF_IMAGE_ASPECT_COLOR,
                        &g_rimg_c, &g_rmem_ic, &g_rview_c)) goto fail;
    if (!make_image_fmt(w, h, VK_FORMAT_D32_SFLOAT_I, dusage, VKF_IMAGE_ASPECT_DEPTH,
                        &g_rimg_d, &g_rmem_id, &g_rview_d)) goto fail;
    if (!make_buffer(bytes, &g_rbuf_cu, &g_rmem_cu)) goto fail;
    if (!make_buffer(bytes, &g_rbuf_cd, &g_rmem_cd)) goto fail;
    if (!make_buffer(bytes, &g_rbuf_du, &g_rmem_du)) goto fail;
    if (!make_buffer(bytes, &g_rbuf_dd, &g_rmem_dd)) goto fail;
    {
        VkImageView views[2] = { g_rview_c, g_rview_d };
        VkFramebufferCreateInfo_I fi;
        memset(&fi, 0, sizeof(fi));
        fi.sType = ST_FRAMEBUFFER_CREATE_INFO;
        fi.renderPass = g_rrpass;
        fi.attachmentCount = 2; fi.pAttachments = views;
        fi.width = (uint32_t)w; fi.height = (uint32_t)h; fi.layers = 1;
        if (G.vkCreateFramebuffer(g_dev, &fi, NULL, &g_rfb) != VK_SUCCESS_I) goto fail;
    }
    g_rw = w; g_rh = h;
    return true;
fail:
    vk_raster_destroy_target();
    return false;
}

static void vk_raster_barrier(VkCommandBuffer cmd, VkImage image, uint32_t aspect,
                              uint32_t oldLayout, uint32_t newLayout,
                              uint32_t srcStage, uint32_t dstStage,
                              uint32_t srcAccess, uint32_t dstAccess) {
    VkImageMemoryBarrier_I b;
    memset(&b, 0, sizeof(b));
    b.sType = ST_IMAGE_MEMORY_BARRIER;
    b.srcAccessMask = srcAccess;
    b.dstAccessMask = dstAccess;
    b.oldLayout = oldLayout;
    b.newLayout = newLayout;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED_I;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED_I;
    b.image = image;
    b.subresourceRange.aspectMask = aspect;
    b.subresourceRange.baseMipLevel = 0; b.subresourceRange.levelCount = 1;
    b.subresourceRange.baseArrayLayer = 0; b.subresourceRange.layerCount = 1;
    G.vkCmdPipelineBarrier(cmd, srcStage, dstStage, 0, 0, NULL, 0, NULL, 1, &b);
}

static void vk_raster_fill_ubo(VkRasterUbo* u, const NGNexusGpuRasterCmd* c) {
    memset(u, 0, sizeof(*u));
    memcpy(u->mvp, c->mvp.m, sizeof(u->mvp));
    memcpy(u->model, c->modelo.m, sizeof(u->model));
    u->eye[0] = c->eye.x; u->eye[1] = c->eye.y; u->eye[2] = c->eye.z; u->eye[3] = 1.0f;
    u->luz_dir[0] = c->luz_dir.x; u->luz_dir[1] = c->luz_dir.y; u->luz_dir[2] = c->luz_dir.z; u->luz_dir[3] = 1.0f;
    u->luz_cor[0] = c->luz_cor.r / 255.0f; u->luz_cor[1] = c->luz_cor.g / 255.0f;
    u->luz_cor[2] = c->luz_cor.b / 255.0f; u->luz_cor[3] = c->luz_intensidade;
    u->amb[0] = c->ambiente.r / 255.0f; u->amb[1] = c->ambiente.g / 255.0f;
    u->amb[2] = c->ambiente.b / 255.0f; u->amb[3] = c->ambiente_intensidade;
    u->base[0] = c->mat_cor.r / 255.0f; u->base[1] = c->mat_cor.g / 255.0f;
    u->base[2] = c->mat_cor.b / 255.0f; u->base[3] = c->mat_ativo ? 1.0f : 0.0f;
    u->p0[0] = c->difusa; u->p0[1] = c->spec_k;
    u->p0[2] = c->shininess > 0.0f ? c->shininess : 1.0f; u->p0[3] = c->rim;
    u->spec_rgb[0] = c->spec_r; u->spec_rgb[1] = c->spec_g; u->spec_rgb[2] = c->spec_b;
    u->emis[0] = c->emis_r; u->emis[1] = c->emis_g; u->emis[2] = c->emis_b;
}

bool ng_vk_raster_flush(NGNexusCtx* ctx) {
    if (g_rq_n == 0) return true;
    if (!ctx || !ctx->fb || ctx->fb_l <= 0 || ctx->fb_a <= 0) {
        g_rq_n = 0;
        return false;
    }
    if (!g_vk_raster_ok || g_vk_raster_failed || !g_ready) {
        g_rq_n = 0;
        return false;
    }
    const int w = ctx->fb_l, h = ctx->fb_a;
    const size_t npix = (size_t)w * (size_t)h;
    const uint64_t bytes = (uint64_t)npix * 4u;
    if (!vk_raster_ensure_target(w, h)) {
        snprintf(g_vk_raster_msg, sizeof(g_vk_raster_msg), "alvo Vulkan indisponivel %dx%d", w, h);
        g_vk_raster_failed = true;
        g_rq_n = 0;
        return false;
    }
    if (!vk_raster_ensure_ubo(g_rq_n)) {
        snprintf(g_vk_raster_msg, sizeof(g_vk_raster_msg), "UBO Vulkan indisponivel");
        g_vk_raster_failed = true;
        g_rq_n = 0;
        return false;
    }

    /* 1. Preenche o UBO (um bloco alinhado por comando) e os buffers de upload. */
    void* umap = NULL;
    if (G.vkMapMemory(g_dev, g_rmem_ubo, 0, (uint64_t)g_rubo_cap * VK_RASTER_UBO_STRIDE, 0, &umap) != VK_SUCCESS_I || !umap) {
        snprintf(g_vk_raster_msg, sizeof(g_vk_raster_msg), "falha ao mapear UBO Vulkan");
        g_vk_raster_failed = true;
        g_rq_n = 0;
        return false;
    }
    for (size_t i = 0; i < g_rq_n; i++)
        vk_raster_fill_ubo((VkRasterUbo*)((unsigned char*)umap + i * VK_RASTER_UBO_STRIDE), &g_rq[i]);
    G.vkUnmapMemory(g_dev, g_rmem_ubo);

    unsigned char* cmap = NULL;
    if (G.vkMapMemory(g_dev, g_rmem_cu, 0, bytes, 0, (void**)&cmap) != VK_SUCCESS_I || !cmap) {
        snprintf(g_vk_raster_msg, sizeof(g_vk_raster_msg), "falha ao mapear cores Vulkan");
        g_vk_raster_failed = true;
        g_rq_n = 0;
        return false;
    }
    for (size_t i = 0; i < npix; i++) {
        uint32_t p = ctx->fb[i];
        cmap[i * 4 + 0] = (unsigned char)((p >> 16) & 0xFF);
        cmap[i * 4 + 1] = (unsigned char)((p >> 8) & 0xFF);
        cmap[i * 4 + 2] = (unsigned char)(p & 0xFF);
        cmap[i * 4 + 3] = (unsigned char)((p >> 24) & 0xFF);
    }
    G.vkUnmapMemory(g_dev, g_rmem_cu);

    float* dmap = NULL;
    if (G.vkMapMemory(g_dev, g_rmem_du, 0, bytes, 0, (void**)&dmap) != VK_SUCCESS_I || !dmap) {
        snprintf(g_vk_raster_msg, sizeof(g_vk_raster_msg), "falha ao mapear profundidade Vulkan");
        g_vk_raster_failed = true;
        g_rq_n = 0;
        return false;
    }
    bool zdim = ctx->zbuf && ctx->zbuf_l == w && ctx->zbuf_a == h;
    for (size_t i = 0; i < npix; i++) {
        float z = zdim ? ctx->zbuf[i] : 1.0e30f;
        float d = (z > 1.0f) ? 1.0f : ((z + 1.0f) * 0.5f);
        if (d < 0.0f) d = 0.0f;
        if (d > 1.0f) d = 1.0f;
        dmap[i] = d;
    }
    G.vkUnmapMemory(g_dev, g_rmem_du);

    /* 2. Grava comandos. */
    if (!G.vkResetCommandBuffer || G.vkResetCommandBuffer(g_cmd, 0) != VK_SUCCESS_I) return false;
    VkCommandBufferBeginInfo_I bi;
    memset(&bi, 0, sizeof(bi));
    bi.sType = ST_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VKF_CMD_ONE_TIME_SUBMIT;
    if (G.vkBeginCommandBuffer(g_cmd, &bi) != VK_SUCCESS_I) return false;

    vk_raster_barrier(g_cmd, g_rimg_c, VKF_IMAGE_ASPECT_COLOR, VK_LAYOUT_UNDEFINED_I,
                      VK_LAYOUT_TRANSFER_DST_I, VKF_STAGE_TOP_OF_PIPE, VKF_STAGE_TRANSFER,
                      0, VKF_ACCESS_TRANSFER_WRITE);
    vk_raster_barrier(g_cmd, g_rimg_d, VKF_IMAGE_ASPECT_DEPTH, VK_LAYOUT_UNDEFINED_I,
                      VK_LAYOUT_TRANSFER_DST_I, VKF_STAGE_TOP_OF_PIPE, VKF_STAGE_TRANSFER,
                      0, VKF_ACCESS_TRANSFER_WRITE);

    VkBufferImageCopy_I copyc;
    memset(&copyc, 0, sizeof(copyc));
    copyc.imageSubresource.aspectMask = VKF_IMAGE_ASPECT_COLOR;
    copyc.imageSubresource.layerCount = 1;
    copyc.imageExtent.width = (uint32_t)w; copyc.imageExtent.height = (uint32_t)h; copyc.imageExtent.depth = 1;
    VkBufferImageCopy_I copyd = copyc;
    copyd.imageSubresource.aspectMask = VKF_IMAGE_ASPECT_DEPTH;
    G.vkCmdCopyBufferToImage(g_cmd, g_rbuf_cu, g_rimg_c, VK_LAYOUT_TRANSFER_DST_I, 1, &copyc);
    G.vkCmdCopyBufferToImage(g_cmd, g_rbuf_du, g_rimg_d, VK_LAYOUT_TRANSFER_DST_I, 1, &copyd);

    vk_raster_barrier(g_cmd, g_rimg_c, VKF_IMAGE_ASPECT_COLOR, VK_LAYOUT_TRANSFER_DST_I,
                      VK_LAYOUT_COLOR_ATTACHMENT_I, VKF_STAGE_TRANSFER,
                      VKF_STAGE_COLOR_ATTACHMENT_OUTPUT, VKF_ACCESS_TRANSFER_WRITE,
                      VKF_ACCESS_COLOR_ATTACHMENT_WRITE);
    vk_raster_barrier(g_cmd, g_rimg_d, VKF_IMAGE_ASPECT_DEPTH, VK_LAYOUT_TRANSFER_DST_I,
                      VK_LAYOUT_DEPTH_STENCIL_ATTACHMENT_I, VKF_STAGE_TRANSFER,
                      VKF_STAGE_EARLY_FRAGMENT_TESTS | VKF_STAGE_LATE_FRAGMENT_TESTS,
                      VKF_ACCESS_TRANSFER_WRITE,
                      VKF_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ | VKF_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE);

    VkClearValue_I clears[2];
    memset(clears, 0, sizeof(clears));
    VkRenderPassBeginInfo_I rbi;
    memset(&rbi, 0, sizeof(rbi));
    rbi.sType = ST_RENDER_PASS_BEGIN_INFO;
    rbi.renderPass = g_rrpass;
    rbi.framebuffer = g_rfb;
    rbi.renderArea.extent.width = (uint32_t)w;
    rbi.renderArea.extent.height = (uint32_t)h;
    rbi.clearValueCount = 2; rbi.pClearValues = clears;
    G.vkCmdBeginRenderPass(g_cmd, &rbi, 0);

    for (size_t ci = 0; ci < g_rq_n; ci++) {
        const NGNexusGpuRasterCmd* c = &g_rq[ci];
        if (!c->vbo || c->n_verts < 3 || c->clip_l <= 0 || c->clip_a <= 0) continue;
        int x0 = c->clip_x, y0 = c->clip_y;
        int x1 = x0 + c->clip_l, y1 = y0 + c->clip_a;
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > w) x1 = w;
        if (y1 > h) y1 = h;
        if (x0 >= x1 || y0 >= y1) continue;
        VkViewport_I vp;
        vp.x = (float)x0; vp.y = (float)y0;
        vp.width = (float)(x1 - x0); vp.height = (float)(y1 - y0);
        vp.minDepth = 0.0f; vp.maxDepth = 1.0f;
        VkRect2D_I sc;
        sc.offset.x = x0; sc.offset.y = y0;
        sc.extent.width = (uint32_t)(x1 - x0); sc.extent.height = (uint32_t)(y1 - y0);
        int si = c->mat_shader;
        if (si < 0 || si > 2) si = 0;
        int pi = si * 2 + (c->culling ? 1 : 0);
        uint32_t off = (uint32_t)(ci * VK_RASTER_UBO_STRIDE);
        VkBuffer vb = (VkBuffer)c->vbo;
        VkDeviceSize voff = 0;
        G.vkCmdBindPipeline(g_cmd, VK_BIND_POINT_GRAPHICS_I, g_rpipe[pi]);
        G.vkCmdSetViewport(g_cmd, 0, 1, &vp);
        G.vkCmdSetScissor(g_cmd, 0, 1, &sc);
        G.vkCmdBindDescriptorSets(g_cmd, VK_BIND_POINT_GRAPHICS_I, g_rplayout, 0, 1, &g_rdset, 1, &off);
        G.vkCmdBindVertexBuffers(g_cmd, 0, 1, &vb, &voff);
        G.vkCmdDraw(g_cmd, (uint32_t)c->n_verts, 1, 0, 0);
    }
    G.vkCmdEndRenderPass(g_cmd);

    G.vkCmdCopyImageToBuffer(g_cmd, g_rimg_c, VK_LAYOUT_TRANSFER_SRC_I, g_rbuf_cd, 1, &copyc);
    G.vkCmdCopyImageToBuffer(g_cmd, g_rimg_d, VK_LAYOUT_TRANSFER_SRC_I, g_rbuf_dd, 1, &copyd);

    if (G.vkEndCommandBuffer(g_cmd) != VK_SUCCESS_I) {
        snprintf(g_vk_raster_msg, sizeof(g_vk_raster_msg), "falha ao gravar command buffer Vulkan");
        g_vk_raster_failed = true;
        g_rq_n = 0;
        return false;
    }
    VkFence fence = NULL;
    VkFenceCreateInfo_I fi;
    memset(&fi, 0, sizeof(fi));
    fi.sType = ST_FENCE_CREATE_INFO;
    if (G.vkCreateFence(g_dev, &fi, NULL, &fence) != VK_SUCCESS_I) {
        snprintf(g_vk_raster_msg, sizeof(g_vk_raster_msg), "falha ao criar fence Vulkan");
        g_vk_raster_failed = true;
        g_rq_n = 0;
        return false;
    }
    VkSubmitInfo_I si;
    memset(&si, 0, sizeof(si));
    si.sType = ST_SUBMIT_INFO;
    si.commandBufferCount = 1; si.pCommandBuffers = &g_cmd;
    VkResult sr = G.vkQueueSubmit(g_queue, 1, &si, fence);
    if (sr == VK_SUCCESS_I) sr = G.vkWaitForFences(g_dev, 1, &fence, 1, ~0ULL);
    G.vkDestroyFence(g_dev, fence, NULL);
    if (sr != VK_SUCCESS_I) {
        snprintf(g_vk_raster_msg, sizeof(g_vk_raster_msg), "falha na submissao Vulkan");
        g_vk_raster_failed = true;
        g_rq_n = 0;
        return false;
    }

    /* 3. Readback: copia de volta para fb/zbuf CPU (orientacao ja corrigida no shader). */
    unsigned char* rcmap = NULL;
    float* rdmap = NULL;
    if (G.vkMapMemory(g_dev, g_rmem_cd, 0, bytes, 0, (void**)&rcmap) != VK_SUCCESS_I || !rcmap) {
        snprintf(g_vk_raster_msg, sizeof(g_vk_raster_msg), "falha ao ler cores Vulkan");
        g_vk_raster_failed = true;
        g_rq_n = 0;
        return false;
    }
    for (size_t i = 0; i < npix; i++) {
        unsigned char r = rcmap[i * 4 + 0], g = rcmap[i * 4 + 1];
        unsigned char b = rcmap[i * 4 + 2], a = rcmap[i * 4 + 3];
        ctx->fb[i] = ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
    }
    G.vkUnmapMemory(g_dev, g_rmem_cd);
    if (zdim && G.vkMapMemory(g_dev, g_rmem_dd, 0, bytes, 0, (void**)&rdmap) == VK_SUCCESS_I && rdmap) {
        for (size_t i = 0; i < npix; i++) {
            float d = rdmap[i];
            ctx->zbuf[i] = (d >= 1.0f) ? 1.0e30f : (d * 2.0f - 1.0f);
        }
        G.vkUnmapMemory(g_dev, g_rmem_dd);
    }
    g_rq_n = 0;
    return true;
}


bool ng_vk_init(int w, int h) {
    if (g_ready) return true;
    if (!load_lib()) return false;

    VkApplicationInfo_I app;
    memset(&app, 0, sizeof(app));
    app.sType = ST_APPLICATION_INFO;
    app.pApplicationName = "NG Nexus Core";
    app.applicationVersion = VK_API_1_0_I;
    app.pEngineName = "NG Nexus Core";
    app.engineVersion = VK_API_1_0_I;
    app.apiVersion = VK_API_1_0_I;
    VkInstanceCreateInfo_I ici;
    memset(&ici, 0, sizeof(ici));
    ici.sType = ST_INSTANCE_CREATE_INFO;
    ici.pApplicationInfo = &app;
    if (sym(g_vk_lib, "vkCreateInstance")) {
        G.vkCreateInstance = (void*)sym(g_vk_lib, "vkCreateInstance");
    } else return false;
    if (G.vkCreateInstance(&ici, NULL, &g_inst) != VK_SUCCESS_I || !g_inst) return false;
    if (!load_syms_instance()) { ng_vk_shutdown(); return false; }

    uint32_t ndev = 0;
    if (G.vkEnumeratePhysicalDevices(g_inst, &ndev, NULL) != VK_SUCCESS_I || ndev == 0) {
        ng_vk_shutdown(); return false;
    }
    VkPhysicalDevice* pds = (VkPhysicalDevice*)calloc(ndev, sizeof(*pds));
    if (!pds) { ng_vk_shutdown(); return false; }
    if (G.vkEnumeratePhysicalDevices(g_inst, &ndev, pds) != VK_SUCCESS_I) {
        free(pds); ng_vk_shutdown(); return false;
    }
    /* preferencia: dedicada(2) > integrada(1) > virtual(3) > cpu(4) > outra(0) */
    VkPhysicalDeviceProperties_I props;
    memset(&props, 0, sizeof(props));
    int best = 99;
    for (uint32_t i = 0; i < ndev; i++) {
        VkPhysicalDeviceProperties_I p;
        memset(&p, 0, sizeof(p));
        G.vkGetPhysicalDeviceProperties(pds[i], &p);
        int score = p.deviceType == 2 ? 0 : p.deviceType == 1 ? 1 :
                    p.deviceType == 3 ? 2 : p.deviceType == 4 ? 3 : 4;
        if (score < best) { best = score; g_pd = pds[i]; props = p; }
    }
    free(pds);
    if (!g_pd) { ng_vk_shutdown(); return false; }

    uint32_t nqf = 0;
    G.vkGetPhysicalDeviceQueueFamilyProperties(g_pd, &nqf, NULL);
    VkQueueFamilyProperties_I* qfs =
        (VkQueueFamilyProperties_I*)calloc(nqf ? nqf : 1, sizeof(*qfs));
    if (!qfs) { ng_vk_shutdown(); return false; }
    G.vkGetPhysicalDeviceQueueFamilyProperties(g_pd, &nqf, qfs);
    g_qfamily = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < nqf; i++)
        if (qfs[i].queueFlags & VKF_QUEUE_GRAPHICS) { g_qfamily = i; break; }
    free(qfs);
    if (g_qfamily == 0xFFFFFFFFu) { ng_vk_shutdown(); return false; }

    float prio = 1.0f;
    VkDeviceQueueCreateInfo_I qci;
    memset(&qci, 0, sizeof(qci));
    qci.sType = ST_DEVICE_QUEUE_CREATE_INFO;
    qci.queueFamilyIndex = g_qfamily;
    qci.queueCount = 1;
    qci.pQueuePriorities = &prio;
    VkDeviceCreateInfo_I dci;
    memset(&dci, 0, sizeof(dci));
    dci.sType = ST_DEVICE_CREATE_INFO;
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    if (G.vkCreateDevice(g_pd, &dci, NULL, &g_dev) != VK_SUCCESS_I || !g_dev) {
        ng_vk_shutdown(); return false;
    }
    if (!load_syms_device()) { ng_vk_shutdown(); return false; }
    G.vkGetDeviceQueue(g_dev, g_qfamily, 0, &g_queue);
    if (!g_queue) { ng_vk_shutdown(); return false; }

    snprintf(g_info, sizeof(g_info), "Vulkan: %s | API %u.%u.%u",
             props.deviceName[0] ? props.deviceName : "?",
             (props.apiVersion >> 22) & 0x3FFu, (props.apiVersion >> 12) & 0x3FFu,
             props.apiVersion & 0xFFFu);

    if (!gpu_setup_persistent()) { ng_vk_shutdown(); return false; }
    if (w > 0 && h > 0 && !gpu_alloc_target(w, h)) { /* retentaremos no process */ }

    g_ready = true;
    return true;
}

bool ng_vk_ready(void) { return g_ready; }
const char* ng_vk_info(void) { return g_info; }

void ng_vk_shutdown(void) {
    if (g_dev && G.vkDeviceWaitIdle) G.vkDeviceWaitIdle(g_dev);
    vk_raster_cleanup();
    if (g_ready || g_dev) destroy_target();
    if (g_cpool && G.vkDestroyCommandPool) { G.vkDestroyCommandPool(g_dev, g_cpool, NULL); g_cpool = NULL; }
    g_cmd = NULL;
    if (g_sh_v && G.vkDestroyShaderModule) { G.vkDestroyShaderModule(g_dev, g_sh_v, NULL); g_sh_v = NULL; }
    if (g_sh_f && G.vkDestroyShaderModule) { G.vkDestroyShaderModule(g_dev, g_sh_f, NULL); g_sh_f = NULL; }
    if (g_rpass && G.vkDestroyRenderPass) { G.vkDestroyRenderPass(g_dev, g_rpass, NULL); g_rpass = NULL; }
    if (g_playout && G.vkDestroyPipelineLayout) { G.vkDestroyPipelineLayout(g_dev, g_playout, NULL); g_playout = NULL; }
    if (g_dpool && G.vkDestroyDescriptorPool) { G.vkDestroyDescriptorPool(g_dev, g_dpool, NULL); g_dpool = NULL; }
    g_dset = NULL;
    if (g_dsl && G.vkDestroyDescriptorSetLayout) { G.vkDestroyDescriptorSetLayout(g_dev, g_dsl, NULL); g_dsl = NULL; }
    if (g_sampler && G.vkDestroySampler) { G.vkDestroySampler(g_dev, g_sampler, NULL); g_sampler = NULL; }
    if (g_dev && G.vkDestroyDevice) { G.vkDestroyDevice(g_dev, NULL); g_dev = NULL; }
    g_queue = NULL;
    g_pd = NULL;
    if (g_inst && G.vkDestroyInstance) { G.vkDestroyInstance(g_inst, NULL); g_inst = NULL; }
    g_ready = false;
}

bool ng_vk_process(const uint32_t* src, int w, int h, uint32_t* dst) {
    if (!g_ready || !src || !dst || w <= 0 || h <= 0) return false;
    if (!gpu_alloc_target(w, h)) return false;

    size_t n = (size_t)w * (size_t)h;
    /* 0xAARRGGBB -> RGBA8 (memoria)/volume */
    for (size_t i = 0; i < n; i++) {
        uint32_t p = src[i];
        g_up[i * 4 + 0] = (unsigned char)((p >> 16) & 0xFF);  /* R */
        g_up[i * 4 + 1] = (unsigned char)((p >> 8) & 0xFF);   /* G */
        g_up[i * 4 + 2] = (unsigned char)(p & 0xFF);          /* B */
        g_up[i * 4 + 3] = (unsigned char)((p >> 24) & 0xFF);  /* A */
    }
    uint64_t bytes = (uint64_t)n * 4u;
    unsigned char* mapped = NULL;
    if (G.vkMapMemory(g_dev, g_mem_in, 0, bytes, 0, (void**)&mapped) != VK_SUCCESS_I || !mapped)
        return false;
    memcpy(mapped, g_up, (size_t)bytes);
    G.vkUnmapMemory(g_dev, g_mem_in);

    if (G.vkResetCommandBuffer && G.vkResetCommandBuffer(g_cmd, 0) != VK_SUCCESS_I) return false;
    VkCommandBufferBeginInfo_I bi;
    memset(&bi, 0, sizeof(bi));
    bi.sType = ST_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VKF_CMD_ONE_TIME_SUBMIT;
    if (G.vkBeginCommandBuffer(g_cmd, &bi) != VK_SUCCESS_I) return false;

    VkImageSubresourceRange_I range;
    memset(&range, 0, sizeof(range));
    range.aspectMask = VKF_IMAGE_ASPECT_COLOR;
    range.levelCount = 1; range.layerCount = 1;

    VkImageMemoryBarrier_I b1;
    memset(&b1, 0, sizeof(b1));
    b1.sType = ST_IMAGE_MEMORY_BARRIER;
    b1.srcAccessMask = 0;
    b1.dstAccessMask = VKF_ACCESS_TRANSFER_WRITE;
    b1.oldLayout = VK_LAYOUT_UNDEFINED_I;
    b1.newLayout = VK_LAYOUT_TRANSFER_DST_I;
    b1.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED_I;
    b1.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED_I;
    b1.image = g_img_src;
    b1.subresourceRange = range;
    G.vkCmdPipelineBarrier(g_cmd, VKF_STAGE_TOP_OF_PIPE, VKF_STAGE_TRANSFER,
                           0, 0, NULL, 0, NULL, 1, &b1);

    VkBufferImageCopy_I copy;
    memset(&copy, 0, sizeof(copy));
    copy.imageSubresource.aspectMask = VKF_IMAGE_ASPECT_COLOR;
    copy.imageSubresource.layerCount = 1;
    copy.imageExtent.width = (uint32_t)w; copy.imageExtent.height = (uint32_t)h; copy.imageExtent.depth = 1;
    G.vkCmdCopyBufferToImage(g_cmd, g_buf_in, g_img_src, VK_LAYOUT_TRANSFER_DST_I, 1, &copy);

    VkImageMemoryBarrier_I b2;
    memset(&b2, 0, sizeof(b2));
    b2.sType = ST_IMAGE_MEMORY_BARRIER;
    b2.srcAccessMask = VKF_ACCESS_TRANSFER_WRITE;
    b2.dstAccessMask = VKF_ACCESS_SHADER_READ;
    b2.oldLayout = VK_LAYOUT_TRANSFER_DST_I;
    b2.newLayout = VK_LAYOUT_SHADER_READ_ONLY_I;
    b2.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED_I;
    b2.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED_I;
    b2.image = g_img_src;
    b2.subresourceRange = range;
    G.vkCmdPipelineBarrier(g_cmd, VKF_STAGE_TRANSFER, VKF_STAGE_FRAGMENT_SHADER,
                           0, 0, NULL, 0, NULL, 1, &b2);

    VkClearValue_I clear;
    memset(&clear, 0, sizeof(clear));
    clear.color.float32[0] = 0.0f; clear.color.float32[1] = 0.0f;
    clear.color.float32[2] = 0.0f; clear.color.float32[3] = 1.0f;
    VkRenderPassBeginInfo_I rbi;
    memset(&rbi, 0, sizeof(rbi));
    rbi.sType = ST_RENDER_PASS_BEGIN_INFO;
    rbi.renderPass = g_rpass;
    rbi.framebuffer = g_fb;
    rbi.renderArea.extent.width = (uint32_t)w;
    rbi.renderArea.extent.height = (uint32_t)h;
    rbi.clearValueCount = 1;
    rbi.pClearValues = &clear;
    G.vkCmdBeginRenderPass(g_cmd, &rbi, 0); /* INLINE */
    G.vkCmdBindPipeline(g_cmd, VK_BIND_POINT_GRAPHICS_I, g_pipe);
    G.vkCmdBindDescriptorSets(g_cmd, VK_BIND_POINT_GRAPHICS_I, g_playout, 0, 1, &g_dset, 0, NULL);
    G.vkCmdDraw(g_cmd, 3, 1, 0, 0);
    G.vkCmdEndRenderPass(g_cmd);
    G.vkCmdCopyImageToBuffer(g_cmd, g_img_dst, VK_LAYOUT_TRANSFER_SRC_I, g_buf_out, 1, &copy);

    if (G.vkEndCommandBuffer(g_cmd) != VK_SUCCESS_I) return false;

    VkFence fence = NULL;
    VkFenceCreateInfo_I fi;
    memset(&fi, 0, sizeof(fi));
    fi.sType = ST_FENCE_CREATE_INFO;
    if (G.vkCreateFence(g_dev, &fi, NULL, &fence) != VK_SUCCESS_I) return false;
    VkSubmitInfo_I si;
    memset(&si, 0, sizeof(si));
    si.sType = ST_SUBMIT_INFO;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &g_cmd;
    VkResult sr = G.vkQueueSubmit(g_queue, 1, &si, fence);
    if (sr == VK_SUCCESS_I) sr = G.vkWaitForFences(g_dev, 1, &fence, 1, ~0ULL);
    if (G.vkDestroyFence) G.vkDestroyFence(g_dev, fence, NULL);
    if (sr != VK_SUCCESS_I) return false;

    mapped = NULL;
    if (G.vkMapMemory(g_dev, g_mem_out, 0, bytes, 0, (void**)&mapped) != VK_SUCCESS_I || !mapped)
        return false;
    memcpy(g_down, mapped, (size_t)bytes);
    G.vkUnmapMemory(g_dev, g_mem_out);

    /* RGBA8 -> 0xAARRGGBB (o pipeline GPU preserva a orientacao da fonte) */
    for (size_t i = 0; i < n; i++) {
        unsigned char r = g_down[i * 4 + 0], g = g_down[i * 4 + 1],
                      b = g_down[i * 4 + 2], a = g_down[i * 4 + 3];
        dst[i] = ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
    }
    return true;
}

#endif /* !_WIN32 */
