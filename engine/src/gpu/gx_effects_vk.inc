#include "gx_effects_world.inc"

// Direct3D draws a batch again into its other pictures right away. Here those draws are kept and made in one go for each
// picture when the world is finished: changing the picture that is drawn into is what costs the most on Vulkan.

void copy_image(Image& from, Image& to);

struct EffectsImage {
    Image* image = nullptr;
    VkImageView target = VK_NULL_HANDLE;
    uint32_t width = 0;
    uint32_t height = 0;
};

constexpr VkFormat kFxColor = VK_FORMAT_R8G8B8A8_UNORM;
constexpr VkFormat kFxDepth = VK_FORMAT_R32_SFLOAT;
constexpr VkFormat kFxLight = VK_FORMAT_R16G16B16A16_SFLOAT;
constexpr VkFormat kFxGlow = VK_FORMAT_B10G11R11_UFLOAT_PACK32;
constexpr VkFormat kFxHeight = VK_FORMAT_R16_SFLOAT;
constexpr VkFormat kFxAmount = VK_FORMAT_R8_UNORM;
constexpr uint32_t kFxSamplers = 32;
constexpr uint32_t kFxConstants = 40;
constexpr uint32_t kFxWholeTurn = kRingSegments - 2;

EffectsImage g_effects_color, g_effects_behind, g_effects_behind_depth, g_effects_shade[2], g_effects_air[2], g_effects_cloud, g_effects_bounce[2], g_effects_plants;
EffectsImage g_effects_far_depth, g_effects_far_light, g_effects_open, g_ground, g_relief, g_heights, g_effects_flat_depth, g_effects_relief, g_effects_exposure;
EffectsImage g_effects_scene, g_effects_down[kGlowLevels], g_effects_up[kGlowLevels], g_effects_water, g_effects_falls, g_effects_falls_depth;
EffectsImage g_sun_map, g_ground_depth, g_relief_depth;
VkImageView g_sun_map_target[2] = {};

struct EffectsPipe {
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkRenderPass pass = VK_NULL_HANDLE;
};

EffectsPipe g_effects_pipes[kHighGraphics + 1][kEffectsPasses];
VkShaderModule g_leaf_module[kHighGraphics + 1] = {};
VkShaderModule g_measure_module = VK_NULL_HANDLE;
VkShaderModule g_solid_falls_module = VK_NULL_HANDLE;
VkShaderModule g_sun_vertex[2] = {};
VkDescriptorSetLayout g_effects_layout = VK_NULL_HANDLE;
VkPipelineLayout g_effects_pipeline_layout = VK_NULL_HANDLE;
VkPipelineLayout g_leaf_pipeline_layout = VK_NULL_HANDLE;
VkSampler g_effects_sampler = VK_NULL_HANDLE;
VkSampler g_sun_sampler = VK_NULL_HANDLE;
std::map<std::array<uint64_t, 5>, VkRenderPass> g_effects_passes;
std::map<std::array<VkImageView, 4>, VkFramebuffer> g_effects_framebuffers;
Matrix g_sun_matrix[4];
uint32_t g_effects_uniform = 0;
uint32_t g_leaf_uniform = 0;
VkDescriptorSet g_leaf_set = VK_NULL_HANDLE;
uint64_t g_leaf_serial = 0;
int g_effects_shader_level = 0;
std::atomic<int> g_effects_built[kHighGraphics + 1] = {}; // 0 not started, 1 on its way, 2 ready, 3 refused

struct ExtraDraw {
    int pass = kNoExtra;
    DrawClass drawing = kGameClass;
    size_t state = 0;
    size_t run = 0;
    size_t runs = 0;
    uint32_t vertex_start = 0;
    uint32_t index_start = 0;
    uint32_t first_row = 0;
    uint32_t uniform = 0;
    uint32_t vertices = 0;
    DrawConstants constants{};
    int source = 0;
};

std::vector<ExtraDraw> g_extras;
std::vector<BatchState> g_extra_states;
std::vector<RunDraw> g_extra_runs;
bool g_extra_clear[kExtraPasses] = {};
Ring* const g_extra_rings[] = {&g_device.screen, &g_device.run_vertices, &g_device.run_indices, &g_device.run_rows, &g_device.uniforms, &g_device.moved};
uint32_t g_extra_marks[std::size(g_extra_rings)] = {};

bool generating() {
    return false;
}

void keep_world(const EffectsCamera&) {
}

void motes_over(const EffectsCamera&) {
}

VkShaderModule effects_module(const char* name, int level) {
#ifdef WP_VK_EFFECTS
    for (const EffectsCode& code : kEffectsCode) {
        if (std::strcmp(code.name, name) == 0) {
            const ShaderCode& chosen = code.level[level == kHighGraphics ? 1 : 0];
            return make_module(chosen.code, chosen.bytes);
        }
    }
#endif
    return VK_NULL_HANDLE;
}

/// A render pass with one or two colors, or none. What the picture held is kept unless it is cleared.
bool drawn_and_read(VkFormat format, bool shrunk) {
    VkFormatFeatureFlags needed = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    if (shrunk) {
        needed |= VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT;
    }
    VkFormatProperties properties{};
    vkGetPhysicalDeviceFormatProperties(g_vk.physical, format, &properties);
    return (properties.optimalTilingFeatures & needed) == needed;
}

/// The small format of the glow is the only one that Vulkan does not promise: a larger one stands in for it.
VkFormat usable(VkFormat format) {
    static const bool glow = drawn_and_read(kFxGlow, true);
    return format == kFxGlow && !glow ? kFxLight : format;
}

VkRenderPass effects_render_pass(std::initializer_list<VkFormat> colors, bool depth, bool clear) {
    std::array<uint64_t, 5> key{colors.size(), 0, 0, depth, clear};
    std::transform(colors.begin(), colors.end(), key.begin() + 1, usable);
    VkRenderPass& pass = g_effects_passes[key];
    if (pass) {
        return pass;
    }
    VkAttachmentDescription attachments[3]{};
    VkAttachmentReference references[3]{};
    uint32_t count = 0;
    auto attach = [&](VkFormat format, VkImageLayout layout) {
        attachments[count].format = format;
        attachments[count].samples = VK_SAMPLE_COUNT_1_BIT;
        attachments[count].loadOp = clear ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        attachments[count].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        attachments[count].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        attachments[count].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        attachments[count].initialLayout = attachments[count].finalLayout = layout;
        references[count] = {count, layout};
        count++;
    };
    for (VkFormat format : colors) {
        attach(usable(format), VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    }
    if (depth) {
        attach(g_vk.depth_format, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
    }
    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = static_cast<uint32_t>(colors.size());
    subpass.pColorAttachments = references;
    subpass.pDepthStencilAttachment = depth ? &references[colors.size()] : nullptr;
    const VkPipelineStageFlags stages = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    const VkAccessFlags writes = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    const VkAccessFlags reads = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
    VkSubpassDependency dependencies[2] = {{VK_SUBPASS_EXTERNAL, 0, stages, stages, writes, writes | reads, 0}, {0, VK_SUBPASS_EXTERNAL, stages, stages, writes, writes | reads, 0}};
    VkRenderPassCreateInfo info{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    info.attachmentCount = count;
    info.pAttachments = attachments;
    info.subpassCount = 1;
    info.pSubpasses = &subpass;
    info.dependencyCount = 2;
    info.pDependencies = dependencies;
    if (vkCreateRenderPass(device(), &info, nullptr, &pass) != VK_SUCCESS) {
        pass = VK_NULL_HANDLE;
    }
    return pass;
}

void drop_effects_framebuffers() {
    for (const auto& [views, framebuffer] : g_effects_framebuffers) {
        retire([kept = framebuffer] { vkDestroyFramebuffer(device(), kept, nullptr); });
    }
    g_effects_framebuffers.clear();
}

void release_effects_image(EffectsImage& image) {
    if (image.image) {
        drop_effects_framebuffers();
        if (image.target != image.image->view) {
            retire([view = image.target] { vkDestroyImageView(device(), view, nullptr); });
        }
        retire_image(image.image);
    }
    image = EffectsImage{};
}

VkImageView effects_view(const Image& image, uint32_t layer) {
    VkImageViewCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    info.image = image.image;
    info.viewType = VK_IMAGE_VIEW_TYPE_2D;
    info.format = image.format;
    info.subresourceRange = {image.aspect, 0, 1, layer, 1};
    VkImageView view = VK_NULL_HANDLE;
    vkCreateImageView(device(), &info, nullptr, &view);
    return view;
}

bool effects_image(EffectsImage& image, uint32_t width, uint32_t height, VkFormat format, bool smaller = false) {
    format = usable(format);
    width = std::max(width, 1u);
    height = std::max(height, 1u);
    if (image.image && image.width == width && image.height == height) {
        return true;
    }
    release_effects_image(image);
    uint32_t levels = 1;
    while (smaller && (std::max(width, height) >> levels) != 0) {
        levels++;
    }
    VkImageUsageFlags attachment = format == g_vk.depth_format ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    image.image = make_image(width, height, levels, format, attachment | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
    if (!image.image) {
        return false;
    }
    image.target = levels > 1 ? effects_view(*image.image, 0) : image.image->view;
    image.width = width;
    image.height = height;
    return image.target != VK_NULL_HANDLE;
}

/// The formats that the effects need, drawn into and read between their pixels.
bool effects_possible() {
#ifdef WP_VK_EFFECTS
    VkFormatProperties depth{};
    vkGetPhysicalDeviceFormatProperties(g_vk.physical, g_vk.depth_format, &depth);
    const VkPhysicalDeviceLimits& limits = g_vk.properties.limits;
    const std::pair<const char*, bool> needs[] = {
        {"blending of its own for each picture", g_vk.independent_blend},
        {"copies of its depth", g_vk.depth_copies},
        {"enough pictures in one shader", limits.maxPerStageDescriptorSampledImages >= kEffectsSources},
        {"large enough pictures", limits.maxImageDimension2D >= kSunMapSize},
        {"color pictures", drawn_and_read(kFxColor, true)},
        {"depth values in pictures", drawn_and_read(kFxDepth, true)},
        {"glow pictures", drawn_and_read(usable(kFxGlow), true)},
        {"height pictures", drawn_and_read(kFxHeight, true)},
        {"light pictures", drawn_and_read(kFxLight, false)},
        {"amount pictures", drawn_and_read(kFxAmount, false)},
        {"soft reads of its depth", (depth.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) != 0},
    };
    bool all = true;
    for (const auto& [name, there] : needs) {
        if (!there) {
            log::write("video", "the better graphics need something this graphics card lacks: %s", name);
            all = false;
        }
    }
    return all;
#else
    return false;
#endif
}

bool create_effects_objects() {
    VkSamplerCreateInfo sampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sampler.magFilter = sampler.minFilter = VK_FILTER_LINEAR;
    sampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    sampler.addressModeU = sampler.addressModeV = sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler.maxLod = 1000.0f;
    bool ok = vkCreateSampler(device(), &sampler, nullptr, &g_effects_sampler) == VK_SUCCESS;
    sampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sampler.addressModeU = sampler.addressModeV = sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    sampler.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
    sampler.compareEnable = VK_TRUE;
    sampler.compareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    sampler.maxLod = 0.0f;
    ok = ok && vkCreateSampler(device(), &sampler, nullptr, &g_sun_sampler) == VK_SUCCESS;
    const VkShaderStageFlags stages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | (g_vk.geometry_shader ? VK_SHADER_STAGE_GEOMETRY_BIT : 0);
    VkDescriptorSetLayoutBinding bindings[kEffectsSources + 3];
    for (uint32_t i = 0; i < kEffectsSources; i++) {
        bindings[i] = {i, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, stages, nullptr};
    }
    bindings[kEffectsSources] = {kFxSamplers, VK_DESCRIPTOR_TYPE_SAMPLER, 1, stages, &g_effects_sampler};
    bindings[kEffectsSources + 1] = {kFxSamplers + 1, VK_DESCRIPTOR_TYPE_SAMPLER, 1, stages, &g_sun_sampler};
    bindings[kEffectsSources + 2] = {kFxConstants, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, stages, nullptr};
    VkDescriptorSetLayoutCreateInfo set{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    set.bindingCount = kEffectsSources + 3;
    set.pBindings = bindings;
    ok = ok && vkCreateDescriptorSetLayout(device(), &set, nullptr, &g_effects_layout) == VK_SUCCESS;
    VkPipelineLayoutCreateInfo layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layout.setLayoutCount = 1;
    layout.pSetLayouts = &g_effects_layout;
    ok = ok && vkCreatePipelineLayout(device(), &layout, nullptr, &g_effects_pipeline_layout) == VK_SUCCESS;
    const VkDescriptorSetLayout sets[3] = {g_device.draw_layout, g_device.maps_layout, g_effects_layout};
    const VkPushConstantRange push{VK_SHADER_STAGE_VERTEX_BIT, 0, kDrawPushBytes};
    layout.setLayoutCount = 3;
    layout.pSetLayouts = sets;
    layout.pushConstantRangeCount = 1;
    layout.pPushConstantRanges = &push;
    ok = ok && vkCreatePipelineLayout(device(), &layout, nullptr, &g_leaf_pipeline_layout) == VK_SUCCESS;
    g_measure_module = effects_module("water_main", 1);
    g_solid_falls_module = effects_module("solid_falls_main", 1);
#ifdef WP_VK_EFFECTS
    g_sun_vertex[0] = make_module(kTevSunVertexCode, sizeof kTevSunVertexCode);
    g_sun_vertex[1] = make_module(kRunSunVertexCode, sizeof kRunSunVertexCode);
#endif
    ok = ok && g_measure_module && g_solid_falls_module && g_sun_vertex[0] && g_sun_vertex[1];
    const VkImageUsageFlags usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    g_sun_map.image = ok ? make_image(kSunMapSize, kSunMapSize, 1, g_vk.depth_format, usage, 2) : nullptr;
    ok = ok && g_sun_map.image && effects_image(g_ground_depth, kGroundMapSize, kGroundMapSize, g_vk.depth_format) && effects_image(g_relief_depth, kReliefMapSize, kReliefMapSize, g_vk.depth_format);
    if (!ok) {
        return false;
    }
    g_sun_map.width = g_sun_map.height = kSunMapSize;
    for (uint32_t i = 0; i < 2; i++) {
        g_sun_map_target[i] = effects_view(*g_sun_map.image, i);
    }
    g_sun_map.image->vertex_reads = g_ground_depth.image->vertex_reads = true;
    // The pipelines are made on other threads, which find every pass already there.
    effects_render_pass({}, true, false);
    effects_render_pass({kFxColor}, true, false);
    effects_render_pass({kFxDepth}, true, false);
    return g_sun_map_target[0] && g_sun_map_target[1];
}

enum EffectsBlend { kReplace, kKeepAlpha, kGlowing, kPaced };

struct EffectsShape {
    EffectsPass pass;
    const char* vertex;
    VkFormat colors[2];
    bool depth;
    VkCompareOp compare;
    EffectsBlend blend;
};

constexpr VkFormat kNoFormat = VK_FORMAT_UNDEFINED;
constexpr EffectsShape kEffectsShapes[] = {
    {kDepthPass, nullptr, {kFxDepth, kNoFormat}, false, VK_COMPARE_OP_ALWAYS, kReplace},
    {kLightPass, nullptr, {kFxGlow, kNoFormat}, false, VK_COMPARE_OP_ALWAYS, kReplace},
    {kOpenPass, nullptr, {kFxAmount, kNoFormat}, false, VK_COMPARE_OP_ALWAYS, kReplace},
    {kExposurePass, nullptr, {kFxHeight, kNoFormat}, false, VK_COMPARE_OP_ALWAYS, kPaced},
    {kStonePass, "stone_vertex", {kFxColor, kFxColor}, true, VK_COMPARE_OP_LESS_OR_EQUAL, kKeepAlpha},
    {kHeightPass, nullptr, {kFxHeight, kNoFormat}, false, VK_COMPARE_OP_ALWAYS, kReplace},
    {kReliefPass, nullptr, {kFxColor, kFxColor}, true, VK_COMPARE_OP_ALWAYS, kKeepAlpha},
    {kBouncePass, nullptr, {kFxLight, kNoFormat}, false, VK_COMPARE_OP_ALWAYS, kReplace},
    {kBounceSoftenPass, nullptr, {kFxLight, kNoFormat}, false, VK_COMPARE_OP_ALWAYS, kReplace},
    {kGrassPass, "grass_vertex", {kFxColor, kFxAmount}, true, VK_COMPARE_OP_LESS_OR_EQUAL, kKeepAlpha},
    {kMotePass, "mote_vertex", {kFxLight, kNoFormat}, false, VK_COMPARE_OP_ALWAYS, kGlowing},
    {kShadePass, nullptr, {kFxColor, kNoFormat}, false, VK_COMPARE_OP_ALWAYS, kReplace},
    {kSoftenPass, nullptr, {kFxColor, kNoFormat}, false, VK_COMPARE_OP_ALWAYS, kReplace},
    {kAirPass, nullptr, {kFxLight, kNoFormat}, false, VK_COMPARE_OP_ALWAYS, kReplace},
    {kAirSoftenPass, nullptr, {kFxLight, kNoFormat}, false, VK_COMPARE_OP_ALWAYS, kReplace},
    {kCloudPass, nullptr, {kFxLight, kNoFormat}, false, VK_COMPARE_OP_ALWAYS, kReplace},
    {kScenePass, nullptr, {kFxLight, kNoFormat}, false, VK_COMPARE_OP_ALWAYS, kReplace},
    {kDownPass, nullptr, {kFxGlow, kNoFormat}, false, VK_COMPARE_OP_ALWAYS, kReplace},
    {kUpPass, nullptr, {kFxGlow, kNoFormat}, false, VK_COMPARE_OP_ALWAYS, kReplace},
    {kFinalPass, nullptr, {kFxColor, kNoFormat}, false, VK_COMPARE_OP_ALWAYS, kKeepAlpha},
    {kBehindPass, nullptr, {kFxColor, kFxDepth}, false, VK_COMPARE_OP_ALWAYS, kReplace},
};

constexpr VkColorComponentFlags kRgb = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT;
const VkPipelineColorBlendAttachmentState kFallsBlend = {VK_TRUE, VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, VK_BLEND_OP_ADD, VK_BLEND_FACTOR_ONE,
                                                         VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, VK_BLEND_OP_ADD, 0xF};

VkPipeline build_effect(const EffectsShape& from, int level, VkRenderPass pass) {
    PipelineShape shape;
    VkShaderModule vertex = from.vertex ? effects_module(from.vertex, level) : VK_NULL_HANDLE;
    VkShaderModule fragment = effects_module(kEffectsEntries[from.pass], level);
    shape.vertex = from.vertex ? vertex : g_device.fullscreen_vertex;
    shape.vertex_entry = from.vertex ? from.vertex : "main";
    shape.fragment = fragment;
    shape.fragment_entry = kEffectsEntries[from.pass];
    shape.layout = g_effects_pipeline_layout;
    shape.pass = pass;
    shape.colors = from.colors[1] != kNoFormat ? 2 : 1;
    shape.blend = shape.second_blend = kOpaque;
    if (from.blend == kKeepAlpha) {
        shape.blend.colorWriteMask = kRgb;
    } else if (from.blend == kGlowing) {
        shape.blend = {VK_TRUE, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, VK_BLEND_OP_ADD, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, VK_BLEND_OP_ADD, kRgb};
    } else if (from.blend == kPaced) {
        shape.blend = {VK_TRUE, VK_BLEND_FACTOR_CONSTANT_COLOR, VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR, VK_BLEND_OP_ADD, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ZERO, VK_BLEND_OP_ADD, 0xF};
        shape.paced = true;
    }
    shape.depth_attachment = shape.depth_test = shape.depth_write = from.depth;
    shape.depth_compare = from.compare;
    shape.clamp = false;
    VkPipeline pipeline = shape.vertex && fragment ? build_pipeline(shape) : VK_NULL_HANDLE;
    for (VkShaderModule module : {vertex, fragment}) {
        if (module) {
            vkDestroyShaderModule(device(), module, nullptr);
        }
    }
    return pipeline;
}

/// Building takes seconds the first time: it is done beside the game, which goes on with the level it had.
bool effects_compiled(int level) {
    if (level == 0 || g_effects_built[level] == 2) {
        return true;
    }
    if (g_effects_built[level] == 3) {
        g_effects_failed = true;
        return false;
    }
    if (g_effects_built[level] == 0) {
        static const bool objects = has_effects() && create_effects_objects();
        if (!objects) {
            log::write("video", "the better graphics are off: the graphics card %s", has_effects() ? "refused them" : "cannot draw them");
            g_effects_failed = true;
            return false;
        }
        for (const EffectsShape& shape : kEffectsShapes) {
            g_effects_pipes[level][shape.pass].pass = shape.colors[1] != kNoFormat ? effects_render_pass({shape.colors[0], shape.colors[1]}, shape.depth, false)
                                                                                     : effects_render_pass({shape.colors[0]}, shape.depth, false);
        }
        g_effects_built[level] = 1;
        std::thread([level] {
            bool ok = true;
            for (const EffectsShape& shape : kEffectsShapes) {
                EffectsPipe& pipe = g_effects_pipes[level][shape.pass];
                pipe.pipeline = build_effect(shape, level, pipe.pass);
                if (!pipe.pipeline) {
                    log::write("video", "the better graphics: %s does not build", kEffectsEntries[shape.pass]);
                    ok = false;
                }
            }
            g_leaf_module[level] = g_vk.geometry_shader ? effects_module("leaf_grow", level) : VK_NULL_HANDLE;
            g_effects_built[level] = ok ? 2 : 3;
        }).detach();
    }
    return false;
}

int effects_level() {
    static const settings::LiveNumber wanted("video.effects", "WP_EFFECTS");
    int level = g_effects_failed ? 0 : std::clamp(static_cast<int>(wanted()), 0, kHighGraphics);
    return effects_compiled(level) ? level : g_effects_failed ? 0 : g_effects_shader_level;
}

bool effects_wanted() {
    return effects_level() != 0;
}

bool prepare_effects() {
    static uint32_t made_width = 0;
    static uint32_t made_height = 0;
    static int made_level = 0;
    int level = effects_level();
    uint32_t width = static_cast<uint32_t>(scaled(canvas_width()));
    uint32_t height = static_cast<uint32_t>(scaled(canvas_height()));
    if (level == 0) {
        return false;
    }
    g_effects_shader_level = level;
    if (made_width == width && made_height == height && made_level == level) {
        return true;
    }
    bool ok = effects_image(g_effects_color, width, height, kFxColor) && effects_image(g_effects_behind, width, height, kFxColor) && effects_image(g_effects_behind_depth, width, height, kFxDepth) &&
              effects_image(g_effects_water, width, height, kFxDepth) && effects_image(g_effects_falls, width, height, kFxColor, true) && effects_image(g_effects_falls_depth, width, height, kFxDepth) &&
              effects_image(g_effects_scene, width, height, kFxLight) && effects_image(g_effects_exposure, 1, 1, kFxHeight) && effects_image(g_effects_plants, width, height, kFxAmount) &&
              effects_image(g_effects_far_depth, width / 2, height / 2, kFxDepth, true) && effects_image(g_effects_open, width / 2, height / 2, kFxAmount) &&
              effects_image(g_ground, kGroundMapSize, kGroundMapSize, kFxColor) && effects_image(g_effects_flat_depth, width, height, g_vk.depth_format) &&
              effects_image(g_effects_relief, width, height, kFxColor) && effects_image(g_relief, kReliefMapSize, kReliefMapSize, kFxColor, true) &&
              effects_image(g_heights, kHeightMapSize, kHeightMapSize, kFxHeight, true) && effects_image(g_effects_cloud, width / 2, height / 2, kFxLight);
    for (int i = 0; i < 2; i++) {
        ok = ok && effects_image(g_effects_shade[i], width, height, kFxColor) && effects_image(g_effects_air[i], width / 2, height / 2, kFxLight);
    }
    if (level == kHighGraphics) {
        ok = ok && effects_image(g_effects_far_light, width / 2, height / 2, kFxGlow, true) && effects_image(g_effects_bounce[0], width / 2, height / 2, kFxLight) &&
             effects_image(g_effects_bounce[1], width / 2, height / 2, kFxLight);
    }
    for (int i = 0; i < kGlowLevels; i++) {
        ok = ok && effects_image(g_effects_down[i], width >> (i + 1), height >> (i + 1), kFxGlow) && effects_image(g_effects_up[i], width >> (i + 1), height >> (i + 1), kFxGlow);
    }
    if (!ok) {
        log::write("video", "the better graphics are off: no room left on the graphics card");
        g_effects_failed = true;
        return false;
    }
    g_ground.image->vertex_reads = true;
    made_width = width;
    made_height = height;
    made_level = level;
    return true;
}

void clear_sun() {
    g_extra_clear[kExtraSunNear] = true;
    g_extra_clear[kExtraSunFar] = g_extra_clear[kExtraSunFar] || g_refresh_far;
    g_extra_clear[kExtraGround] = g_extra_clear[kExtraGround] || g_refresh_ground;
    g_extra_clear[kExtraRelief] = g_extra_clear[kExtraRelief] || g_refresh_relief;
}

void clear_falls() {
    g_extra_clear[kExtraFalls] = g_extra_clear[kExtraFallsDepth] = true;
}

void clear_water() {
    g_extra_clear[kExtraWater] = true;
}

bool leaves_ready() {
    return g_leaf_module[g_effects_shader_level] != VK_NULL_HANDLE;
}

void set_sun_matrix(int map, const Matrix& matrix) {
    g_sun_matrix[map] = matrix;
}

void set_leaf_camera(const EffectsCamera& camera) {
    upload(g_device.uniforms, &camera, sizeof camera, static_cast<uint32_t>(g_vk.uniform_alignment), g_leaf_uniform);
}

VkImageLayout read_layout(const Image& image) {
    return image.aspect == VK_IMAGE_ASPECT_DEPTH_BIT ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
}

VkDescriptorSet effects_set(Image* const* sources) {
    VkDescriptorSet set = allocate_set(g_effects_layout);
    if (!set) {
        return VK_NULL_HANDLE;
    }
    VkDescriptorImageInfo images[kEffectsSources];
    VkWriteDescriptorSet writes[2]{};
    VkDescriptorBufferInfo constants{g_device.uniforms.buffer.buffer, 0, sizeof(EffectsCamera)};
    writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[0].dstSet = set;
    writes[0].dstBinding = kFxConstants;
    writes[0].descriptorCount = 1;
    writes[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    writes[0].pBufferInfo = &constants;
    if (sources) {
        for (uint32_t i = 0; i < kEffectsSources; i++) {
            const Image& image = sources[i] ? *sources[i] : *g_device.empty;
            images[i] = {VK_NULL_HANDLE, image.view, read_layout(image)};
        }
        writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[1].dstSet = set;
        writes[1].descriptorCount = kEffectsSources;
        writes[1].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        writes[1].pImageInfo = images;
    }
    vkUpdateDescriptorSets(device(), sources ? 2 : 1, writes, 0, nullptr);
    return set;
}

void shape_class(PipelineShape& shape, DrawClass drawing, int kind, bool keeps_all) {
    auto pass = [](std::initializer_list<uint64_t> colors) {
        std::array<uint64_t, 5> key{colors.size(), 0, 0, 1, 0};
        std::copy(colors.begin(), colors.end(), key.begin() + 1);
        return g_effects_passes.at(key);
    };
    if (drawing == kShadowClass || drawing == kMapClass || drawing == kDecalClass) {
        shape.vertex = g_sun_vertex[kind];
        shape.cull = VK_CULL_MODE_NONE;
        shape.clamp = false;
        shape.depth_test = true;
        shape.depth_write = drawing != kDecalClass;
        shape.depth_compare = VK_COMPARE_OP_LESS_OR_EQUAL;
        shape.slope_bias = drawing == kDecalClass ? 0.0f : 1.5f;
        shape.bias = drawing == kDecalClass ? static_cast<float>(kDecalBias) : 0.0f;
        shape.blend = drawing == kDecalClass ? shape.blend : kOpaque;
        shape.colors = drawing == kShadowClass ? 0 : 1;
        shape.pass = drawing == kShadowClass ? pass({}) : pass({kFxColor});
        if (drawing == kShadowClass && keeps_all) {
            shape.fragment = VK_NULL_HANDLE;
            shape.specialization = nullptr;
        }
        return;
    }
    if (drawing == kLeavesClass) {
        shape.geometry = g_leaf_module[g_effects_shader_level];
        shape.geometry_entry = "leaf_grow";
        shape.layout = g_leaf_pipeline_layout;
        return;
    }
    shape.pass = drawing == kMeasureClass ? pass({kFxDepth}) : pass({kFxColor});
    shape.blend = drawing == kMeasureClass ? kOpaque : kFallsBlend;
    if (drawing != kFallsClass) {
        shape.fragment = drawing == kMeasureClass ? g_measure_module : g_solid_falls_module;
        shape.fragment_entry = drawing == kMeasureClass ? "water_main" : "solid_falls_main";
        shape.specialization = nullptr;
    }
}

VkFramebuffer effects_framebuffer(VkRenderPass pass, std::initializer_list<VkImageView> views, uint32_t width, uint32_t height) {
    std::array<VkImageView, 4> key{};
    std::copy(views.begin(), views.end(), key.begin());
    VkFramebuffer& framebuffer = g_effects_framebuffers[key];
    if (!framebuffer && !make_framebuffer(pass, views.begin(), static_cast<uint32_t>(views.size()), width, height, framebuffer)) {
        framebuffer = VK_NULL_HANDLE;
    }
    return framebuffer;
}

void begin_effects_pass(VkRenderPass pass, std::initializer_list<VkImageView> views, uint32_t width, uint32_t height, bool clear) {
    VkClearValue values[3]{};
    // Only a picture without colors, or the last one, can be a depth.
    values[views.size() - 1].depthStencil = {1.0f, 0};
    begin_render_pass(pass, effects_framebuffer(pass, views, width, height), width, height, clear ? static_cast<uint32_t>(views.size()) : 0, values);
    g_pass = Pass::Target;
    set_viewport(0, 0, static_cast<float>(width), static_cast<float>(height));
    set_scissor(0, 0, static_cast<int>(width), static_cast<int>(height));
}

/// Draws one pass over the whole picture, or what its vertex shader places.
void effects_draw(EffectsPass pass, std::initializer_list<const EffectsImage*> targets, bool depth, Image* color, Image* more, uint32_t vertices = 3, uint32_t instances = 1,
                  const float* pace = nullptr) {
    end_pass();
    VkCommandBuffer cb = command();
    auto read = [&](const EffectsImage& image) -> Image* {
        bool drawn = std::any_of(targets.begin(), targets.end(), [&](const EffectsImage* target) { return target->image == image.image; });
        return drawn ? nullptr : image.image;
    };
    Image* sources[kEffectsSources] = {color,
                                       depth ? nullptr : g_device.efb_depth,
                                       read(g_effects_shade[0]),
                                       more,
                                       read(g_effects_water),
                                       read(g_effects_behind),
                                       read(g_effects_behind_depth),
                                       g_sun_map.image,
                                       read(g_effects_air[0]),
                                       read(g_effects_cloud),
                                       read(g_effects_bounce[0]),
                                       read(g_effects_plants),
                                       read(g_ground),
                                       g_ground_depth.image,
                                       read(g_relief),
                                       read(g_heights),
                                       g_relief_depth.image,
                                       read(g_effects_flat_depth),
                                       read(g_effects_relief),
                                       read(g_effects_exposure),
                                       read(g_effects_color),
                                       read(g_effects_far_depth),
                                       read(g_effects_far_light),
                                       read(g_effects_open),
                                       read(g_effects_falls),
                                       read(g_effects_falls_depth)};
    for (Image* source : sources) {
        if (source) {
            transition(cb, *source, read_layout(*source));
        }
    }
    const EffectsPipe& pipe = g_effects_pipes[g_effects_shader_level][pass];
    VkDescriptorSet set = effects_set(sources);
    if (!set || !pipe.pipeline) {
        return;
    }
    VkImageView views[3] = {};
    uint32_t count = 0;
    for (const EffectsImage* target : targets) {
        transition(cb, *target->image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        views[count++] = target->target;
    }
    if (depth) {
        transition(cb, *g_device.efb_depth, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
        views[count++] = g_device.efb_depth->view;
    }
    const EffectsImage& first = **targets.begin();
    if (count == 3) {
        begin_effects_pass(pipe.pass, {views[0], views[1], views[2]}, first.width, first.height, false);
    } else if (count == 2) {
        begin_effects_pass(pipe.pass, {views[0], views[1]}, first.width, first.height, false);
    } else {
        begin_effects_pass(pipe.pass, {views[0]}, first.width, first.height, false);
    }
    bind_pipeline(pipe.pipeline);
    if (pace) {
        vkCmdSetBlendConstants(cb, pace);
    }
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g_effects_pipeline_layout, 0, 1, &set, 1, &g_effects_uniform);
    vkCmdDraw(cb, vertices, instances, 0, 0);
    end_pass();
}

/// Makes the smaller sizes of a picture out of its full one.
void shrink(EffectsImage& target) {
    end_pass();
    VkCommandBuffer cb = command();
    Image& image = *target.image;
    transition(cb, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image.image;
    for (uint32_t level = 0; level < image.levels; level++) {
        if (level > 0) {
            VkImageBlit blit{};
            blit.srcSubresource = {image.aspect, level - 1, 0, 1};
            blit.dstSubresource = {image.aspect, level, 0, 1};
            auto size = [&](uint32_t at) { return VkOffset3D{static_cast<int32_t>(std::max(image.width >> at, 1u)), static_cast<int32_t>(std::max(image.height >> at, 1u)), 1}; };
            blit.srcOffsets[1] = size(level - 1);
            blit.dstOffsets[1] = size(level);
            vkCmdBlitImage(cb, image.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
        }
        barrier.subresourceRange = {image.aspect, level, 1, 0, 1};
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
    }
    image.layout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    transition(cb, image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

void clear_effects_image(EffectsImage& image) {
    end_pass();
    VkCommandBuffer cb = command();
    transition(cb, *image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    const VkClearColorValue none{};
    const VkImageSubresourceRange whole{image.image->aspect, 0, image.image->levels, 0, 1};
    vkCmdClearColorImage(cb, image.image->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &none, 1, &whole);
}

EffectsImage efb_target() {
    return {g_device.efb_color, g_device.efb_color->view, g_device.efb_color->width, g_device.efb_color->height};
}

DrawClass class_of(int pass, const BatchState& batch) {
    switch (pass) {
    case kExtraWater:
    case kExtraFallsDepth: return kMeasureClass;
    case kExtraFalls: return (batch.blend & 1) == 0 ? kSolidFallsClass : kFallsClass;
    case kExtraLeaves: return kLeavesClass;
    case kExtraGround: return kMapClass;
    case kExtraRelief: return g_extra_decal ? kDecalClass : kMapClass;
    default: return kShadowClass;
    }
}

void issue_extra(const ExtraDraw& draw, const BatchState& state) {
    g_draw_class = draw.drawing;
    if (draw.runs) {
        issue_runs(g_extra_runs.data() + draw.run, draw.runs, draw.vertex_start, draw.index_start, draw.first_row, draw.uniform, state);
    } else if (VkPipeline pipeline = tev_pipeline(state, 0, 0)) {
        VkCommandBuffer cb = g_current->draw;
        bind_pipeline(pipeline);
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g_device.tev_layout, 0, 1, &g_device.draw_sets[draw.source], 1, &draw.uniform);
        g_bound_draw_set = g_device.draw_sets[draw.source];
        g_bound_uniform = draw.uniform;
        vkCmdPushConstants(cb, g_device.tev_layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof draw.constants, &draw.constants);
        vkCmdDraw(cb, draw.vertices, 1, 0, 0);
    }
    g_draw_class = kGameClass;
}

/// Makes the draws that were kept for the pictures of the sun, the ground and the water.
void draw_extras() {
    bool any = !g_extras.empty() || std::find(std::begin(g_extra_clear), std::end(g_extra_clear), true) != std::end(g_extra_clear);
    if (!any || !g_sun_map.image || !g_effects_water.image) {
        return;
    }
    settle_efb();
    for (const BatchState& state : g_extra_states) {
        prepare_views(state);
    }
    for (int pass = kNoExtra + 1; pass < kExtraPasses; pass++) {
        bool drawn = std::any_of(g_extras.begin(), g_extras.end(), [pass](const ExtraDraw& draw) { return draw.pass == pass; });
        bool clear = std::exchange(g_extra_clear[pass], false);
        if (pass == kExtraLeaves || (!drawn && !clear)) {
            continue;
        }
        VkCommandBuffer cb = command();
        bool from_sun = pass >= kExtraSunNear;
        if (from_sun) {
            bool shadow = pass == kExtraSunNear || pass == kExtraSunFar;
            EffectsImage& depth = shadow ? g_sun_map : pass == kExtraGround ? g_ground_depth : g_relief_depth;
            transition(cb, *depth.image, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
            if (shadow) {
                begin_effects_pass(effects_render_pass({}, true, clear), {g_sun_map_target[pass - kExtraSunNear]}, kSunMapSize, kSunMapSize, clear);
            } else {
                EffectsImage& color = pass == kExtraGround ? g_ground : g_relief;
                transition(cb, *color.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
                begin_effects_pass(effects_render_pass({kFxColor}, true, clear), {color.target, depth.target}, color.width, color.height, clear);
            }
            vkCmdPushConstants(cb, g_device.tev_layout, VK_SHADER_STAGE_VERTEX_BIT, 16, sizeof(Matrix), g_sun_matrix[pass - kExtraSunNear].data());
        } else {
            // These are hidden by what stands before them, so the depth of the world stays and only their own color is cleared.
            EffectsImage& color = pass == kExtraWater ? g_effects_water : pass == kExtraFalls ? g_effects_falls : g_effects_falls_depth;
            if (clear) {
                clear_effects_image(color);
            }
            if (!drawn) {
                continue;
            }
            transition(cb, *color.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            transition(cb, *g_device.efb_depth, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
            begin_effects_pass(effects_render_pass({pass == kExtraFalls ? kFxColor : kFxDepth}, true, false), {color.target, g_device.efb_depth->view}, color.width, color.height, false);
        }
        for (const ExtraDraw& draw : g_extras) {
            if (draw.pass != pass) {
                continue;
            }
            const BatchState& state = g_extra_states[draw.state];
            VkRect2D rect{};
            VkDescriptorSet maps = maps_set(state);
            if (!maps || (!from_sun && !batch_scissor(state, rect))) {
                continue;
            }
            if (!from_sun) {
                vkCmdSetScissor(cb, 0, 1, &rect);
            }
            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g_device.tev_layout, 1, 1, &maps, 0, nullptr);
            issue_extra(draw, state);
        }
        end_pass();
    }
    for (size_t i = 0; i < std::size(g_extra_rings); i++) {
        Ring& ring = *g_extra_rings[i];
        for (uint32_t back = 1; back <= std::min(ring.switches - g_extra_marks[i], kRingSegments - 1); back++) {
            uint64_t& used = ring.used_by[(ring.segment + kRingSegments - back) % kRingSegments];
            used = std::max(used, current_serial());
        }
    }
    g_extras.clear();
    g_extra_states.clear();
    g_extra_runs.clear();
    g_extras_wait = false;
}

/// Keeps a draw that the effects need, and grows its leaves right away: they stand in the same picture.
void note_extra(const BatchState& batch, ExtraDraw draw, const RunDraw* runs, size_t count) {
    bool kept = false;
    size_t first = g_extra_runs.size();
    for (int pass = kNoExtra + 1; pass < kExtraPasses; pass++) {
        if (!extra_wanted(batch, pass)) {
            continue;
        }
        if (!kept) {
            if (g_extras.empty()) {
                for (size_t i = 0; i < std::size(g_extra_rings); i++) {
                    g_extra_marks[i] = g_extra_rings[i]->switches;
                }
            }
            kept = true;
            g_extras_wait = true;
            g_extra_states.push_back(batch);
            g_extra_runs.insert(g_extra_runs.end(), runs, runs + count);
        }
        draw.pass = pass;
        draw.drawing = class_of(pass, batch);
        draw.state = g_extra_states.size() - 1;
        draw.run = first;
        draw.runs = count;
        if (pass != kExtraLeaves) {
            g_extras.push_back(draw);
            continue;
        }
        if (g_leaf_serial != current_serial() || !g_leaf_set) {
            g_leaf_set = effects_set(nullptr);
            g_leaf_serial = current_serial();
        }
        if (g_leaf_set && g_pass == Pass::Efb) {
            vkCmdBindDescriptorSets(g_current->draw, VK_PIPELINE_BIND_POINT_GRAPHICS, g_leaf_pipeline_layout, 2, 1, &g_leaf_set, 1, &g_leaf_uniform);
            issue_extra(draw, batch);
        }
    }
    for (size_t i = 0; kept && i < std::size(g_extra_rings); i++) {
        if (g_extra_rings[i]->switches - g_extra_marks[i] >= kFxWholeTurn) {
            draw_extras(); // The memory of their vertices is about to be used again.
            return;
        }
    }
}

void note_runs(const BatchState& batch, const RunDraw* draws, size_t count, uint32_t vertex_start, uint32_t index_start, uint32_t first_row, uint32_t uniform) {
    if (!g_effects_world && !batch.water && !batch.casts && !batch.falls && !batch.decal) {
        return;
    }
    ExtraDraw draw;
    draw.vertex_start = vertex_start;
    draw.index_start = index_start;
    draw.first_row = first_row;
    draw.uniform = uniform;
    note_extra(batch, draw, draws, count);
}

void note_vertices(const BatchState& batch, const DrawConstants& constants, uint32_t count, uint32_t uniform, int source) {
    if (!g_effects_world && !batch.water && !batch.casts && !batch.falls && !batch.decal) {
        return;
    }
    ExtraDraw draw;
    draw.constants = constants;
    draw.vertices = count;
    draw.uniform = uniform;
    draw.source = source;
    note_extra(batch, draw, nullptr, 0);
}

void effects_state(const EffectsCamera& camera) {
    EffectsCamera constants = camera;
    constants.size[0] = static_cast<float>(g_effects_color.width);
    constants.size[1] = static_cast<float>(g_effects_color.height);
    constants.size[2] = 1.0f / constants.size[0];
    constants.size[3] = 1.0f / constants.size[1];
    constants.switches[0] = g_effects_water_seen ? 1.0f : 0.0f;
    constants.switches[1] = g_effects_falls_seen ? 1.0f : 0.0f;
    upload(g_device.uniforms, &constants, sizeof constants, static_cast<uint32_t>(g_vk.uniform_alignment), g_effects_uniform);
}

void keep_behind_water(const BatchState& batch) {
    if (g_effects_done) {
        return;
    }
    g_behind_stale = g_behind_stale || batch.casts;
    if (!batch.water || !(g_effects_parts & settings::kFxWater) || (g_effects_behind_kept && !g_behind_stale) || !effects_wanted() || !prepare_effects()) {
        return;
    }
    g_behind_stale = false;
    settle_efb();
    // Another pond, whose bed was drawn since: the beds under the water already there stay as they were kept.
    if (g_effects_behind_kept) {
        draw_extras();
    } else {
        clear_effects_image(g_effects_water);
        g_extra_clear[kExtraWater] = false;
        g_effects_water_clean = true;
    }
    effects_state(g_effects_camera);
    effects_draw(kBehindPass, {&g_effects_behind, &g_effects_behind_depth}, false, g_device.efb_color, nullptr);
    g_effects_behind_kept = true;
}

void carve_ground(const EffectsImage& shown) {
    copy_image(*g_device.efb_depth, *g_effects_flat_depth.image);
    if (g_refresh_relief) {
        shrink(g_relief);
        effects_draw(kHeightPass, {&g_heights}, false, g_effects_color.image, nullptr);
        shrink(g_heights);
    }
    clear_effects_image(g_effects_relief);
    if (!(g_effects_parts & settings::kFxGround)) {
        return;
    }
    effects_draw(kReliefPass, {&shown, &g_effects_relief}, true, g_effects_color.image, nullptr);
    if (effects_level() == kHighGraphics) {
        effects_draw(kStonePass, {&shown, &g_effects_relief}, true, g_effects_color.image, nullptr, 6, kStones);
    }
}

void grow_grass(const EffectsImage& shown) {
    clear_effects_image(g_effects_plants);
    if (g_effects_parts & (settings::kFxGrass | settings::kFxFlowers)) {
        effects_draw(kGrassPass, {&shown, &g_effects_plants}, true, g_effects_color.image, nullptr, kBladeCorners, effects_level() == kHighGraphics ? kBlades : kShortBlades);
    }
}

void run_effects(const EffectsCamera& camera, bool between) {
    draw_extras();
    if (!prepare_effects() || !g_device.efb_color) {
        return;
    }
    settle_efb();
    effects_state(camera);
    bool high = effects_level() == kHighGraphics;
    const EffectsImage shown = efb_target();
    if (g_effects_falls_seen) {
        shrink(g_effects_falls);
    }
    if (g_sun_ready) {
        copy_image(*g_device.efb_color, *g_effects_color.image);
        carve_ground(shown);
        grow_grass(shown);
    }
    copy_image(*g_device.efb_color, *g_effects_color.image);
    Image* picture = g_effects_color.image;
    effects_draw(kDepthPass, {&g_effects_far_depth}, false, picture, nullptr);
    shrink(g_effects_far_depth);
    effects_draw(kOpenPass, {&g_effects_open}, false, picture, nullptr);
    effects_draw(kShadePass, {&g_effects_shade[1]}, false, picture, nullptr);
    effects_draw(kSoftenPass, {&g_effects_shade[0]}, false, picture, g_effects_shade[1].image);
    if (high) {
        effects_draw(kLightPass, {&g_effects_far_light}, false, picture, nullptr);
        shrink(g_effects_far_light);
        effects_draw(kBouncePass, {&g_effects_bounce[1]}, false, picture, nullptr);
        effects_draw(kBounceSoftenPass, {&g_effects_bounce[0]}, false, picture, g_effects_bounce[1].image);
    }
    effects_draw(kAirPass, {&g_effects_air[1]}, false, picture, nullptr);
    effects_draw(kAirSoftenPass, {&g_effects_air[0]}, false, picture, g_effects_air[1].image);
    effects_draw(kCloudPass, {&g_effects_cloud}, false, picture, nullptr);
    effects_draw(kScenePass, {&g_effects_scene}, false, picture, nullptr);
    if (g_sun_ready && (g_effects_parts & settings::kFxLife)) {
        effects_draw(kMotePass, {&g_effects_scene}, false, nullptr, nullptr, 6, kMotes);
    }
    const EffectsImage* from = &g_effects_scene;
    for (int i = 0; i < kGlowLevels; i++) {
        effects_draw(kDownPass, {&g_effects_down[i]}, false, from->image, nullptr);
        from = &g_effects_down[i];
    }
    for (int i = kGlowLevels - 2; i >= 0; i--) {
        effects_draw(kUpPass, {&g_effects_up[i]}, false, from->image, g_effects_down[i].image);
        from = &g_effects_up[i];
    }
    if (!between) {
        bool sudden = g_exposure_frame == 0 || g_frame > g_exposure_frame + 2;
        if (g_exposure_frame == 0 || g_effects_exposure.image->layout == VK_IMAGE_LAYOUT_UNDEFINED) {
            clear_effects_image(g_effects_exposure);
        }
        g_exposure_frame = g_frame;
        float speed = sudden ? 1.0f : kAdaptation;
        const float pace[4] = {speed, speed, speed, speed};
        effects_draw(kExposurePass, {&g_effects_exposure}, false, g_effects_scene.image, from->image, 3, 1, pace);
    }
    effects_draw(kFinalPass, {&shown}, false, g_effects_scene.image, from->image);
}
