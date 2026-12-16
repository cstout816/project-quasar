/* Standalone Vulkan fixture. It uses synthetic geometry and no game data. */
#include "nv2a_depth_tiles.h"
#include "volk.h"
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VK_CHECK(call) do { VkResult status = (call); if (status != VK_SUCCESS) { \
    fprintf(stderr, "%s returned %d\n", #call, status); exit(1); } } while (0)
enum { WIDTH = 512, HEIGHT = 512, STRIDE = 1024, COLS = WIDTH / 8,
       TILES = COLS * HEIGHT / 8, REFERENCES = TILES * 3, MAX_BATCHES = 16 };
static uint32_t offsets[MAX_BATCHES][TILES + 1], cursors[TILES];
static uint32_t indices[MAX_BATCHES][REFERENCES];
static float original[STRIDE * HEIGHT];
static float readback[STRIDE * HEIGHT];

static double host_ms(void)
{
    LARGE_INTEGER ticks, frequency;
    QueryPerformanceCounter(&ticks);
    QueryPerformanceFrequency(&frequency);
    return 1000.0 * (double)ticks.QuadPart / (double)frequency.QuadPart;
}
#define INVERSE_AREA 0.000003814697265625f /* 1 / (512 * 512) */
static const Nv2aDepthTriangle triangles[] = {
    {{0,0,16774000}, {512,0,16774000}, {0,512,16774000},
     INVERSE_AREA, {0}, {0,0,512,512}},
    {{0,0,16773900}, {0,512,16773900}, {512,512,16773900},
     -INVERSE_AREA, {0}, {16,16,510,510}},
    {{0,0,16774900}, {512,0,16774900}, {0,512,16774900},
     INVERSE_AREA, {0}, {0,0,512,512}},
};
static Nv2aDepthTriangle geometry[MAX_BATCHES][3];
static const uint32_t shader[] = {
#include "depth_tiles_words.inc"
};

static float expected_depth[STRIDE * HEIGHT];
#ifdef NV2A_TEXTURED_COLOR
#include "depth_tiles_color_fixture.h"
enum { BINDINGS = 8 };
enum { COUNTER_WORDS = 4 };
static uint32_t expected_color[STRIDE * HEIGHT];
static uint32_t color_readback[STRIDE * HEIGHT];
#else
enum { BINDINGS = 5 };
enum { COUNTER_WORDS = 1 };
#endif
int draw_depth_cpu_reference(const Nv2aDepthTriangle *, uint32_t, float *, uint32_t *);
int check_depth_guest_report(uint32_t gpu_count, uint32_t cpu_count);

static uint32_t read_zpass(const uint32_t *tiles)
{
    uint32_t sum = 0;
    for (unsigned i = 0; i < TILES; ++i)
        sum += tiles[i * COUNTER_WORDS];
    return sum;
}

static unsigned compare_depth(const float *actual, const float *expected)
{
    unsigned mismatches = 0;
    for (unsigned y = 0; y < HEIGHT; ++y) {
        for (unsigned x = 0; x < STRIDE; ++x) {
            size_t at = y * STRIDE + x;
            if (actual[at] != expected[at] && ++mismatches <= 5)
                fprintf(stderr, "%u,%u: %.0f expected %.0f\n", x, y, actual[at], expected[at]);
        }
    }
    return mismatches;
}

int main(int argc, char **argv)
{
    unsigned batches = 1;
    if (argc == 2) {
        char *end;
        unsigned long requested = strtoul(argv[1], &end, 10);
        if (*end || requested < 1 || requested > MAX_BATCHES) return 2;
        batches = (unsigned)requested;
    } else if (argc != 1) {
        return 2;
    }
    VkInstance instance;
    VkApplicationInfo app = {VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.apiVersion = VK_API_VERSION_1_1;
    VkInstanceCreateInfo instance_info = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    instance_info.pApplicationInfo = &app;
    VK_CHECK(volkInitialize());
    VK_CHECK(vkCreateInstance(&instance_info, NULL, &instance));
    volkLoadInstance(instance);
    uint32_t count = 0;
    VK_CHECK(vkEnumeratePhysicalDevices(instance, &count, NULL));
    VkPhysicalDevice *devices = calloc(count, sizeof(*devices));
    if (!count || !devices) return 2;
    VK_CHECK(vkEnumeratePhysicalDevices(instance, &count, devices));
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkPhysicalDeviceProperties properties;
    for (uint32_t i = 0; i < count; ++i) {
        vkGetPhysicalDeviceProperties(devices[i], &properties);
        if (properties.vendorID == 0x10de && properties.deviceID == 0x2783) {
            physical = devices[i];
            break;
        }
    }
    free(devices);
    if (!physical) return 2;
    vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, NULL);
    VkQueueFamilyProperties *families = calloc(count, sizeof(*families));
    if (!families) return 2;
    vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, families);
    uint32_t family = 0;
    while (family < count && !(families[family].queueFlags & VK_QUEUE_COMPUTE_BIT))
        ++family;
    uint32_t timestamp_bits = family < count ? families[family].timestampValidBits : 0;
    free(families);
    if (family == count || !timestamp_bits) return 2;
    float priority = 1.0f;
    VkDeviceQueueCreateInfo queue_info = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    queue_info.queueFamilyIndex = family;
    queue_info.queueCount = 1;
    queue_info.pQueuePriorities = &priority;
    VkDeviceCreateInfo device_info = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    device_info.queueCreateInfoCount = 1;
    device_info.pQueueCreateInfos = &queue_info;
    VkDevice device;
    VK_CHECK(vkCreateDevice(physical, &device_info, NULL, &device));
    volkLoadDevice(device);
    VkQueue queue;
    vkGetDeviceQueue(device, family, 0, &queue);

    for (unsigned i = 0; i < batches; ++i) {
        memcpy(geometry[i], triangles, sizeof(triangles));
        if (i) {
            for (unsigned j = 0; j < 3; ++j) {
                Nv2aDepthTriangle *triangle = &geometry[i][j];
                triangle->bounds[1] += i * 8;
                triangle->a[2] -= i * 256.0f;
                triangle->b[2] -= i * 256.0f;
                triangle->c[2] -= i * 256.0f;
            }
        }
    }
    for (size_t i = 0; i < STRIDE * HEIGHT; ++i)
        original[i] = i % STRIDE < WIDTH ? 16774500.0f : -32.0f;
    VkDeviceSize sizes[] = {sizeof(triangles), sizeof(offsets[0]),
                            sizeof(indices[0]), sizeof(original), TILES * COUNTER_WORDS * sizeof(uint32_t)
#ifdef NV2A_TEXTURED_COLOR
                            , sizeof(fixture_attributes), sizeof(fixture_texture), sizeof(expected_color)
#endif
    };
    VkDeviceSize align = properties.limits.minStorageBufferOffsetAlignment;
    VkDescriptorBufferInfo buffers[BINDINGS] = {0};
    VkDeviceSize batch_strides[3];
    VkDeviceSize bytes = 0;
    for (unsigned i = 0; i < BINDINGS; ++i) {
        bytes = (bytes + align - 1) / align * align;
        buffers[i].offset = bytes;
        buffers[i].range = sizes[i];
        if (i < 3) {
            batch_strides[i] = (sizes[i] + align - 1) / align * align;
            bytes += batch_strides[i] * batches;
        } else {
            bytes += sizes[i];
        }
    }
    VkBufferCreateInfo buffer_info = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    buffer_info.size = bytes;
    buffer_info.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    VkBuffer storage;
    VK_CHECK(vkCreateBuffer(device, &buffer_info, NULL, &storage));
    VkMemoryRequirements requirements;
    VkPhysicalDeviceMemoryProperties memories;
    vkGetBufferMemoryRequirements(device, storage, &requirements);
    vkGetPhysicalDeviceMemoryProperties(physical, &memories);
    uint32_t type = 0;
    VkMemoryPropertyFlags wanted = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                   VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    while (type < memories.memoryTypeCount &&
           (!(requirements.memoryTypeBits & (1u << type)) ||
            (memories.memoryTypes[type].propertyFlags & wanted) != wanted))
        ++type;
    if (type == memories.memoryTypeCount) return 2;
    if (!getenv("QUASAR_DEPTH_FIRST_COHERENT")) {
        VkMemoryPropertyFlags cached = wanted | VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
        for (uint32_t i = 0; i < memories.memoryTypeCount; ++i) {
            if ((requirements.memoryTypeBits & (1u << i)) &&
                (memories.memoryTypes[i].propertyFlags & cached) == cached) {
                type = i;
                break;
            }
        }
    }
    printf("Mapped memory flags: 0x%x\n", memories.memoryTypes[type].propertyFlags);
    VkMemoryAllocateInfo memory_info = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    memory_info.allocationSize = requirements.size;
    memory_info.memoryTypeIndex = type;
    VkDeviceMemory memory;
    VK_CHECK(vkAllocateMemory(device, &memory_info, NULL, &memory));
    VK_CHECK(vkBindBufferMemory(device, storage, memory, 0));
    void *mapped;
    VK_CHECK(vkMapMemory(device, memory, 0, VK_WHOLE_SIZE, 0, &mapped));
    VkDescriptorSetLayoutBinding bindings[BINDINGS] = {0};
    for (unsigned i = 0; i < BINDINGS; ++i) {
        buffers[i].buffer = storage;
        bindings[i].binding = i;
        bindings[i].descriptorType = i < 3 ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC
                                           : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        bindings[i].descriptorCount = 1;
        bindings[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    }
    VkDescriptorSetLayoutCreateInfo set_info = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    set_info.bindingCount = BINDINGS;
    set_info.pBindings = bindings;
    VkDescriptorSetLayout layout;
    VK_CHECK(vkCreateDescriptorSetLayout(device, &set_info, NULL, &layout));
    const uint32_t count_zpass = getenv("QUASAR_DEPTH_NO_ZPASS") == NULL;
#ifdef NV2A_TEXTURED_COLOR
    const uint32_t linear = getenv("QUASAR_DEPTH_COLOR_LINEAR") != NULL;
    const uint32_t dxt1 = getenv("QUASAR_DEPTH_COLOR_DXT1") != NULL;
    const char *fog_mode = getenv("QUASAR_DEPTH_COLOR_FOG");
    const uint32_t fog = !fog_mode ? 0u : strcmp(fog_mode, "2") == 0 ? 2u : 1u;
    const uint32_t push[] = {WIDTH, HEIGHT, STRIDE, COLS, count_zpass, STRIDE,
                            dxt1 ? 8u : 2u, dxt1 ? 4u : 2u, dxt1 ? 7u : 0u, linear, 1, 1,
                            fog, FIXTURE_FOG_FACTOR, FIXTURE_FOG_COLOR};
    memcpy((char *)mapped + buffers[5].offset, fixture_attributes, sizeof(fixture_attributes));
    memcpy((char *)mapped + buffers[6].offset, dxt1 ? fixture_dxt1 : fixture_texture, sizeof(fixture_texture));
    uint32_t *gpu_color = (uint32_t *)((char *)mapped + buffers[7].offset);
#else
    const uint32_t push[] = {WIDTH, HEIGHT, STRIDE, COLS, count_zpass};
#endif
    VkPushConstantRange range = {VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push)};
    VkPipelineLayoutCreateInfo pipeline_layout_info = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pipeline_layout_info.setLayoutCount = 1;
    pipeline_layout_info.pSetLayouts = &layout;
    pipeline_layout_info.pushConstantRangeCount = 1;
    pipeline_layout_info.pPushConstantRanges = &range;
    VkPipelineLayout pipeline_layout;
    VK_CHECK(vkCreatePipelineLayout(device, &pipeline_layout_info, NULL, &pipeline_layout));
    VkShaderModuleCreateInfo shader_info = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    shader_info.codeSize = sizeof(shader);
    shader_info.pCode = shader;
    VkShaderModule module;
    VK_CHECK(vkCreateShaderModule(device, &shader_info, NULL, &module));
    VkComputePipelineCreateInfo pipeline_info = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    pipeline_info.stage = (VkPipelineShaderStageCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    pipeline_info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    pipeline_info.stage.module = module;
    pipeline_info.stage.pName = "main";
    pipeline_info.layout = pipeline_layout;
    VkPipeline pipeline;
    VK_CHECK(vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &pipeline_info, NULL, &pipeline));
    VkDescriptorPoolSize pool_sizes[] = {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC, 3},
                                         {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, BINDINGS - 3}};
    VkDescriptorPoolCreateInfo pool_info = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pool_info.maxSets = 1;
    pool_info.poolSizeCount = 2;
    pool_info.pPoolSizes = pool_sizes;
    VkDescriptorPool pool;
    VK_CHECK(vkCreateDescriptorPool(device, &pool_info, NULL, &pool));
    VkDescriptorSetAllocateInfo set_alloc = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    set_alloc.descriptorPool = pool;
    set_alloc.descriptorSetCount = 1;
    set_alloc.pSetLayouts = &layout;
    VkDescriptorSet set;
    VK_CHECK(vkAllocateDescriptorSets(device, &set_alloc, &set));
    VkWriteDescriptorSet writes[BINDINGS] = {0};
    for (unsigned i = 0; i < BINDINGS; ++i) {
        writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstSet = set;
        writes[i].dstBinding = i;
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = bindings[i].descriptorType;
        writes[i].pBufferInfo = &buffers[i];
    }
    vkUpdateDescriptorSets(device, BINDINGS, writes, 0, NULL);
    VkCommandPoolCreateInfo cmd_pool_info = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    cmd_pool_info.queueFamilyIndex = family;
    VkCommandPool cmd_pool;
    VK_CHECK(vkCreateCommandPool(device, &cmd_pool_info, NULL, &cmd_pool));
    VkCommandBufferAllocateInfo cmd_alloc = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    cmd_alloc.commandPool = cmd_pool;
    cmd_alloc.commandBufferCount = 1;
    VkCommandBuffer cmd;
    VK_CHECK(vkAllocateCommandBuffers(device, &cmd_alloc, &cmd));
    VkQueryPoolCreateInfo query_info = {VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    query_info.queryType = VK_QUERY_TYPE_TIMESTAMP;
    query_info.queryCount = 2;
    VkQueryPool queries;
    VK_CHECK(vkCreateQueryPool(device, &query_info, NULL, &queries));
    VkCommandBufferBeginInfo begin = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    VK_CHECK(vkBeginCommandBuffer(cmd, &begin));
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
    vkCmdPushConstants(cmd, pipeline_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), push);
    vkCmdResetQueryPool(cmd, queries, 0, 2);
    vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, queries, 0);
    VkMemoryBarrier depth_dependency = {VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    depth_dependency.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    depth_dependency.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    for (unsigned i = 0; i < batches; ++i) {
        uint32_t dynamic_offsets[3];
        for (unsigned binding = 0; binding < 3; ++binding)
            dynamic_offsets[binding] = (uint32_t)(i * batch_strides[binding]);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline_layout,
                                0, 1, &set, 3, dynamic_offsets);
        if (i)
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                 VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                 0, 1, &depth_dependency, 0, NULL, 0, NULL);
        vkCmdDispatch(cmd, COLS, HEIGHT / 8, 1);
    }
    vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, queries, 1);
    VkMemoryBarrier barrier = {VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                         0, 1, &barrier, 0, NULL, 0, NULL);
    VK_CHECK(vkEndCommandBuffer(cmd));
    VkSubmitInfo submit = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &cmd;
    enum { WARMUP = 4, SAMPLES = 32 };
    uint32_t *gpu_zpass = (uint32_t *)((char *)mapped + buffers[4].offset);
    const uint32_t zpass_seed = UINT32_MAX - 7;
    double bin_ms = 0, copy_in_ms = 0, submit_wait_ms = 0, gpu_ms = 0, copy_out_ms = 0;
    uint64_t timestamp_mask = UINT64_MAX >> (64 - timestamp_bits);
    for (unsigned i = 0; i < WARMUP + SAMPLES; ++i) {
        double start = host_ms();
        for (unsigned j = 0; j < batches; ++j) {
            if (!nv2a_bin_depth_tiles(geometry[j], 3, WIDTH, HEIGHT, offsets[j],
                                     TILES + 1, cursors, indices[j], REFERENCES)) return 3;
        }
        double binned = host_ms();
        for (unsigned j = 0; j < batches; ++j) {
            const void *inputs[] = {geometry[j], offsets[j], indices[j]};
            size_t used[] = {sizeof(geometry[j]), sizeof(offsets[j]),
                             offsets[j][TILES] * sizeof(indices[j][0])};
            for (unsigned binding = 0; binding < 3; ++binding) {
                char *destination = (char *)mapped + buffers[binding].offset
                                  + j * batch_strides[binding];
                memcpy(destination, inputs[binding], used[binding]);
            }
        }
        memcpy((char *)mapped + buffers[3].offset, original, sizeof(original));
        memset(gpu_zpass, 0, TILES * COUNTER_WORDS * sizeof(*gpu_zpass));
        gpu_zpass[0] = zpass_seed;
#ifdef NV2A_TEXTURED_COLOR
        memset(gpu_color, 0x5A, sizeof(expected_color));
#endif
        double uploaded = host_ms();
        VK_CHECK(vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE));
        VK_CHECK(vkQueueWaitIdle(queue));
        double waited = host_ms();
        memcpy(readback, (char *)mapped + buffers[3].offset, sizeof(readback));
#ifdef NV2A_TEXTURED_COLOR
        memcpy(color_readback, gpu_color, sizeof(color_readback));
#endif
        double read = host_ms();
        uint64_t stamp[2];
        VK_CHECK(vkGetQueryPoolResults(device, queries, 0, 2, sizeof(stamp), stamp,
                                       sizeof(stamp[0]), VK_QUERY_RESULT_64_BIT));
        if (i >= WARMUP) {
            bin_ms += binned - start;
            copy_in_ms += uploaded - binned;
            submit_wait_ms += waited - uploaded;
            copy_out_ms += read - waited;
            gpu_ms += (double)((stamp[1] - stamp[0]) & timestamp_mask)
                    * properties.limits.timestampPeriod / 1000000.0;
        }
    }
    double cpu_ms = 0;
    uint32_t expected_zpass = zpass_seed;
#ifdef NV2A_TEXTURED_COLOR
    uint64_t cpu_pixels = 0, cpu_depth_fail = 0;
    uint32_t cpu_max_rgb = 0;
#endif
    for (unsigned i = 0; i < WARMUP + SAMPLES; ++i) {
        memcpy(expected_depth, original, sizeof(expected_depth));
        expected_zpass = zpass_seed;
#ifdef NV2A_TEXTURED_COLOR
        set_depth_color_fixture(expected_color, STRIDE, linear, dxt1, fog);
        memset(expected_color, 0x5A, sizeof(expected_color));
#endif
        double cpu_start = host_ms();
        for (unsigned j = 0; j < batches; ++j) {
            if (!draw_depth_cpu_reference(geometry[j], 3, expected_depth, count_zpass ? &expected_zpass : NULL)) {
                fputs("Eight-worker executor pool unavailable\n", stderr);
                return 3;
            }
        }
        if (i >= WARMUP)
            cpu_ms += host_ms() - cpu_start;
#ifdef NV2A_TEXTURED_COLOR
        get_depth_color_counts(&cpu_pixels, &cpu_depth_fail, &cpu_max_rgb);
#endif
    }
    unsigned mismatches = compare_depth(readback, expected_depth);
    int color_fail = 0;
#ifdef NV2A_TEXTURED_COLOR
    for (unsigned i = 0; i < STRIDE * HEIGHT; ++i) {
        if (expected_color[i] != color_readback[i]) {
            if (color_fail < 5)
                fprintf(stderr, "color %u,%u: %08X expected %08X\n",
                        i % STRIDE, i / STRIDE, color_readback[i], expected_color[i]);
            ++color_fail;
        }
    }
    printf("Textured color DXT1=%u linear=%u: %d mismatches in %u pixels\n",
           dxt1, linear, color_fail, STRIDE * HEIGHT);
    uint64_t gpu_pixels = 0, gpu_depth_fail = 0;
    uint32_t gpu_max_rgb = 0;
    for (unsigned i = 0; i < TILES; ++i) {
        const uint32_t *tile = gpu_zpass + i * COUNTER_WORDS;
        gpu_pixels += tile[1];
        gpu_depth_fail += tile[2];
        if (tile[3] > gpu_max_rgb)
            gpu_max_rgb = tile[3];
    }
    int match = gpu_pixels == cpu_pixels && gpu_depth_fail == cpu_depth_fail && gpu_max_rgb == cpu_max_rgb;
    printf("Textured counters GPU/CPU: writes %llu/%llu depth rejects %llu/%llu max RGB %06X/%06X\n",
           (unsigned long long)gpu_pixels, (unsigned long long)cpu_pixels,
           (unsigned long long)gpu_depth_fail, (unsigned long long)cpu_depth_fail,
           gpu_max_rgb, cpu_max_rgb);
    color_fail |= !match;
    set_depth_color_fixture(NULL, STRIDE, linear, dxt1, fog);
#endif
    uint32_t first_zpass = read_zpass(gpu_zpass);
    int count_mismatch = first_zpass != expected_zpass ||
                         (count_zpass && expected_zpass == zpass_seed);
    printf("Z-pass enabled=%u, GPU=%u CPU=%u\n", count_zpass, first_zpass, expected_zpass);
    printf("%s: %u mismatches in %u depth/stride samples\n",
           properties.deviceName, mismatches, STRIDE * HEIGHT);
    printf("%u batches per submit, %u warm samples, mean ms: bin %.3f copy-in %.3f submit/wait %.3f "
           "(GPU interval %.3f) copy-out %.3f\n", batches, SAMPLES, bin_ms / SAMPLES,
           copy_in_ms / SAMPLES, submit_wait_ms / SAMPLES, gpu_ms / SAMPLES, copy_out_ms / SAMPLES);
    printf("Executor eight-worker batch mean: %.3f ms (%u samples)\n", cpu_ms / SAMPLES, SAMPLES);

    /* A closer CPU-only triangle must remain visible after re-upload. The
     * following farther CPU triangle must see and respect the GPU depth. */
    Nv2aDepthTriangle fallback[] = {triangles[0], triangles[0]};
    fallback[0].bounds[0] = 32;
    fallback[0].bounds[2] = 96;
    fallback[0].a[2] = fallback[0].b[2] = fallback[0].c[2] = 16000000.0f;
    fallback[1].a[2] = fallback[1].b[2] = fallback[1].c[2] = 16774400.0f;
    const size_t near_probe = 20 * STRIDE + 40, far_probe = 4 * STRIDE + 4;
    float near_before = readback[near_probe], far_before = readback[far_probe];
    uint32_t fallback_zpass = 0;
    if (!draw_depth_cpu_reference(fallback, 2, readback, count_zpass ? &fallback_zpass : NULL) ||
        !draw_depth_cpu_reference(fallback, 2, expected_depth, count_zpass ? &expected_zpass : NULL))
        return 3;
    if (!(readback[near_probe] < near_before) || readback[far_probe] != far_before) {
        fputs("Fallback depth probes did not exercise both outcomes\n", stderr);
        return 3;
    }
    unsigned fallback_mismatches = compare_depth(readback, expected_depth);
    void *depth_mapping = (char *)mapped + buffers[3].offset;
    memcpy(depth_mapping, readback, sizeof(readback));
    VK_CHECK(vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE));
    VK_CHECK(vkQueueWaitIdle(queue));
    memcpy(readback, depth_mapping, sizeof(readback));
    for (unsigned j = 0; j < batches; ++j) {
        if (!draw_depth_cpu_reference(geometry[j], 3, expected_depth, count_zpass ? &expected_zpass : NULL)) return 3;
    }
    unsigned roundtrip_mismatches = compare_depth(readback, expected_depth);
    uint32_t combined_zpass = read_zpass(gpu_zpass) + fallback_zpass;
    count_mismatch |= combined_zpass != expected_zpass;
    printf("Round-trip Z-pass GPU+CPU=%u CPU=%u\n", combined_zpass, expected_zpass);
    int guest_report_ok = check_depth_guest_report(combined_zpass, expected_zpass);
    printf("Guest report count and clear: %s\n", guest_report_ok ? "PASS" : "FAIL");
    printf("GPU-to-CPU mismatches: %u, GPU-to-CPU-to-GPU mismatches: %u\n",
           fallback_mismatches, roundtrip_mismatches);
    vkDestroyCommandPool(device, cmd_pool, NULL);
    vkDestroyQueryPool(device, queries, NULL);
    vkDestroyDescriptorPool(device, pool, NULL);
    vkDestroyPipeline(device, pipeline, NULL);
    vkDestroyShaderModule(device, module, NULL);
    vkDestroyPipelineLayout(device, pipeline_layout, NULL);
    vkDestroyDescriptorSetLayout(device, layout, NULL);
    vkUnmapMemory(device, memory);
    vkDestroyBuffer(device, storage, NULL);
    vkFreeMemory(device, memory, NULL);
    vkDestroyDevice(device, NULL);
    vkDestroyInstance(instance, NULL);
    return color_fail || mismatches || fallback_mismatches || roundtrip_mismatches || count_mismatch || !guest_report_ok;
}
