#include "gl_deko.h"

#include "deko_source.h"

#include <GL/glcorearb.h>

#include <switch.h>

#include <deko3d.h>
#include <uam_api.h>

#include <algorithm>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>

#include "wp/big_stack.h"
#include "wp/log.h"
#include "wp/switch_diagnostics.h"

// Compiled shaders that come with the program, see tools in switch/README.md.
#ifdef WP_DEKO_SHADERS
__asm__(".section .rodata\n.balign 16\n.global wp_deko_shaders\nwp_deko_shaders:\n.incbin \"" WP_DEKO_SHADERS "\"\n"
        ".global wp_deko_shaders_end\nwp_deko_shaders_end:\n.byte 0\n.previous\n");
extern "C" const uint8_t wp_deko_shaders[];
extern "C" const uint8_t wp_deko_shaders_end[];
#endif

namespace wp::gl_deko {
std::string about_address(uint64_t address);
}

// What the graphics chip did not like. deko3d asks for it when its queue stops, but only its checking library says so.
extern "C" Result __real_nvGpuChannelGetErrorNotification(NvGpuChannel* channel, NvNotification* notification);
extern "C" Result __wrap_nvGpuChannelGetErrorNotification(NvGpuChannel* channel, NvNotification* notification) {
    const Result result = __real_nvGpuChannelGetErrorNotification(channel, notification);
    static bool said = false;
    if (R_SUCCEEDED(result) && notification->status && !said) {
        said = true;
        NvError error{};
        const Result asked = nvGpuChannelGetErrorInfo(channel, &error);
        char text[320];
        if (R_FAILED(asked)) {
            std::snprintf(text, sizeof text, "kind %u, no details (0x%x)", notification->info32, asked);
        } else if (error.type == 1) {
            std::snprintf(text, sizeof text, "kind %u, address 0x%02x%08x is not there, %s, info 0x%08x", notification->info32, error.info[1], error.info[2],
                          error.info[3] == 2 ? "writing" : "reading", error.info[0]);
            wp::log::write("video", "deko3d: %s", wp::gl_deko::about_address(static_cast<uint64_t>(error.info[1]) << 32 | error.info[2]).c_str());
        } else if (error.type == 2) {
            std::snprintf(text, sizeof text, "kind %u, command 0x%04x of class %04x with 0x%08x, irq 0x%08x, more 0x%08x 0x%08x", notification->info32,
                          error.info[1] & 0xFFFF, error.info[4], error.info[3], error.info[0], error.info[2], error.info[1] >> 16);
        } else {
            std::snprintf(text, sizeof text, "kind %u, type %u (3 = commands refused, 4 = took too long), info 0x%08x 0x%08x 0x%08x 0x%08x", notification->info32,
                          error.type, error.info[0], error.info[1], error.info[2], error.info[3]);
        }
        wp::log::write("video", "deko3d: the graphics chip reports: %s", text);
        WP_SWITCH_MARK("deko3d: the graphics chip reports: %s", text);
        wp::log::flush();
    }
    return result;
}

namespace wp::gl_deko {

namespace {

constexpr uint32_t kWindowWidth = 1280;
constexpr uint32_t kWindowHeight = 720;
constexpr uint32_t kWindowImages = 3;
constexpr uint32_t kSubmissions = 64;
// Handing over a submission costs the processor as much as recording a dozen draws. Only the first of a picture is a small
// one: it gives the graphics chip something to do right away, and that keeps it busy until the next arrives.
constexpr uint32_t kFirstDraws = 48;
constexpr uint32_t kDrawsPerSubmission = 192;
constexpr uint32_t kCommandRegion = 64u << 10;
constexpr uint32_t kTransientChunk = 4u << 20;
constexpr uint32_t kImageBlock = 16u << 20;
constexpr uint32_t kCodeBytes = 8u << 20;
constexpr uint32_t kConstantBytes = 4u << 20;
constexpr uint32_t kImageSlots = 16384;
constexpr uint32_t kSamplerSlots = 1024;
constexpr uint32_t kUnits = 16;
constexpr uint32_t kAttributes = 16;
constexpr uint32_t kQueries = 4096;
// Memory for the arrays of a group of 32 pixels or vertices. The general shaders need 18 KB, the others none.
constexpr uint32_t kScratch = 48 * DK_PER_WARP_SCRATCH_MEM_ALIGNMENT;
constexpr size_t kCompilerStack = size_t{8} << 20;

constexpr uint32_t kUncached = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;

uint32_t round_up(uint32_t value, uint32_t to) {
    return (value + to - 1) / to * to;
}

struct Memory {
    DkMemBlock block = nullptr;
    uint8_t* cpu = nullptr;
    DkGpuAddr gpu = 0;
    uint32_t size = 0;
};

struct Slice {
    uint8_t* cpu = nullptr;
    DkGpuAddr gpu = 0;
};

/// Memory for one image within a larger block, or a block of its own.
struct Place {
    int block = -1;
    uint32_t offset = 0;
    uint32_t size = 0;
    Memory own;
};

struct Texture {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t levels = 0;
    uint32_t next_levels = 0;
    bool generate = false;
    bool compress = false;
    bool target = false;
    bool depth = false;
    bool ready = false;
    bool swap_red_blue = false;
    DkImage image{};
    Place place;
    uint32_t slot = 0;
    uint64_t written = 0; // The barrier count when it was last drawn to, and when it was last read.
    uint64_t sampled = 0;
    uint32_t buffer = 0;
};

struct Buffer {
    Memory memory;
    Slice slice;
    uint32_t size = 0;
    bool reading = false;
};

struct Sampler {
    GLint min_filter = GL_LINEAR;
    GLint mag_filter = GL_LINEAR;
    GLint wrap[2] = {GL_REPEAT, GL_REPEAT};
    float lod[3] = {0.0f, 1000.0f, 0.0f};
    float anisotropy = 1.0f;
    uint32_t slot = 0;
};

struct Framebuffer {
    uint32_t color = 0;
    uint32_t depth = 0;
};

struct Attribute {
    bool enabled = false;
    bool integer = false;
    bool normalized = false;
    GLint size = 4;
    GLenum type = GL_FLOAT;
    GLsizei stride = 0;
    uint32_t buffer = 0;
    uint32_t offset = 0;
};

struct Layout {
    Attribute attributes[kAttributes];
};

/// One compiled shader. Those with the same text share it.
struct Code {
    enum State { kWaiting, kDone, kFailed };
    bool vertex = false;
    Source source;
    uint64_t hash = 0;
    State state = kWaiting; // Changed by the compiler's thread, under its lock.
    std::vector<uint8_t> bytes;
    std::string log;
    bool loaded = false;
    DkShader shader{};
};

/// A stage of a program: the shader and the values of its constants.
struct Stage {
    std::shared_ptr<Code> code;
    DkGpuAddr constants = 0;
    std::vector<uint32_t> offsets; // Of each of the source's blocks, within the constants.
    std::vector<uint32_t> values;
};

struct Shader {
    bool vertex = false;
    std::string text;
    std::shared_ptr<Code> code;
};

struct Program {
    std::unique_ptr<Stage> stages[2]; // Vertex, fragment.
    std::shared_ptr<Code> attached[2];
};

struct Pipeline {
    uint32_t programs[2] = {};
    uint32_t active = 0; // Which program Uniform1i() and its like are for while the pipeline is in use.
};

/// Objects by the names OpenGL gives out.
template <typename T>
struct Names {
    std::vector<std::unique_ptr<T>> items{1};
    std::vector<uint32_t> spare;

    uint32_t add() {
        if (!spare.empty()) {
            uint32_t name = spare.back();
            spare.pop_back();
            items[name] = std::make_unique<T>();
            return name;
        }
        items.push_back(std::make_unique<T>());
        return static_cast<uint32_t>(items.size() - 1);
    }

    T* find(uint32_t name) { return name < items.size() ? items[name].get() : nullptr; }

    void remove(uint32_t name) {
        if (name != 0 && name < items.size() && items[name]) {
            items[name].reset();
            spare.push_back(name);
        }
    }
};

enum class Barrier { kNone, kFragments, kFull };

struct Chunk {
    Memory memory;
    uint32_t used = 0;
    uint64_t serial = 0;
};

struct ImageBlock {
    Memory memory;
    std::map<uint32_t, uint32_t> free; // Sizes by offset.
};

struct State {
    bool blend = false;
    bool depth_test = false;
    bool scissor_test = false;
    bool cull = false;
    bool depth_clamp = false;
    bool depth_write = true;
    GLenum depth_function = GL_LESS;
    GLenum cull_face = GL_BACK;
    GLenum factors[4] = {GL_ONE, GL_ZERO, GL_ONE, GL_ZERO};
    GLenum equations[2] = {GL_FUNC_ADD, GL_FUNC_ADD};
    uint32_t color_mask = 15;
    GLint viewport[4] = {};
    GLint scissor[4] = {};
    float clear_color[4] = {};
    float clear_depth = 1.0f;
};

enum Dirty : uint32_t {
    kDirtyTarget = 1,
    kDirtyRasterizer = 2,
    kDirtyBlend = 4,
    kDirtyMask = 8,
    kDirtyDepth = 16,
    kDirtyViewport = 32,
    kDirtyScissor = 64,
    kDirtyProgram = 128,
    kDirtyLayout = 256,
    kDirtyAll = 511,
};

struct Context {
    DkDevice device = nullptr;
    DkQueue queue = nullptr;
    DkCmdBuf commands = nullptr;
    DkSwapchain swapchain = nullptr;
    Memory window_memory;
    DkImage window_images[kWindowImages]{};
    int window_slot = -1;

    // Everything recorded since the last submission belongs to the one numbered `open`.
    DkFence fences[kSubmissions]{};
    uint64_t open = 1;
    uint64_t done = 0;
    uint32_t draws = 0;
    bool first_of_picture = true;
    bool recorded = false;
    bool broken = false;
    std::vector<Chunk> command_regions;
    std::vector<Memory> command_blocks;
    std::vector<Chunk> chunks;
    int chunk = -1;
    std::vector<Memory> spare_images; // of pictures that are gone
    std::deque<std::pair<uint64_t, std::function<void()>>> retired;

    std::vector<ImageBlock> image_blocks;
    Memory descriptors;
    uint32_t next_image_slot = 1;
    std::vector<uint32_t> spare_image_slots;
    uint32_t next_sampler_slot = 1;
    Memory code;
    uint32_t code_used = 0;
    Memory constants;
    uint32_t constants_used = 0;
    Memory zeros;
    Memory queries;
    uint64_t query_serials[kQueries] = {};
    uint32_t next_query = 1;
    std::vector<std::pair<uint64_t, Memory>> spare_buffers;

    Barrier barrier = Barrier::kNone;
    uint32_t invalidate = 0;
    uint64_t barriers = 1;

    Names<Texture> textures;
    Names<Buffer> buffers;
    Names<Sampler> samplers;
    Names<Framebuffer> framebuffers;
    Names<Layout> layouts;
    Names<Shader> shaders;
    Names<Program> programs;
    Names<Pipeline> pipelines;

    uint32_t unit = 0;
    uint32_t units[kUnits] = {};
    uint32_t buffer_units[kUnits] = {};
    uint32_t unit_samplers[kUnits] = {};
    uint32_t array_buffer = 0;
    uint32_t index_buffer = 0;
    uint32_t uniform_buffer = 0;
    uint32_t pack_buffer = 0;
    DkBufExtents uniform_blocks[kUniformBuffers] = {};
    uint32_t framebuffer = 0;
    uint32_t layout = 0;
    uint32_t program = 0;
    uint32_t pipeline = 0;
    State state;

    // What the graphics chip was told last.
    uint32_t dirty = kDirtyAll;
    Stage* bound[2] = {};
    DkResHandle handles[kUnits] = {};
    DkBufExtents sent_blocks[kUniformBuffers] = {};
    DkBufExtents sent_rows = {};
    DkVtxAttribState sent_attributes[kAttributes] = {};
    uint32_t sent_attribute_count = 0;
    uint32_t sent_stride = ~0u;
    DkBufExtents sent_vertices = {};
    DkGpuAddr sent_indices = 0;
};

Context g;
Counts g_counts;

struct Compiler {
    std::mutex lock;
    std::condition_variable wake;
    std::condition_variable finished;
    std::deque<std::shared_ptr<Code>> jobs;
    bool started = false;
    std::string path;
    std::unordered_map<uint64_t, std::vector<uint8_t>> kept;
    std::unordered_map<uint64_t, std::weak_ptr<Code>> known;
};

Compiler g_compiler;

// ---- Memory and submissions ----

#ifdef WP_SWITCH_DIAGNOSTICS
/// WP_DEKO_RECORD=N writes the commands of the first N submissions, and which memory there is, to a file. An emulator
/// passes over commands the real graphics chip stops at, so they are compared with NVIDIA's list of registers on a PC.
struct Recorder {
    uint64_t wanted = 0;
    std::FILE* file = nullptr;
    std::vector<std::pair<uint32_t*, uint32_t>> regions;

    Recorder() {
        if (const char* value = std::getenv("WP_DEKO_RECORD")) {
            wanted = std::strtoull(value, nullptr, 10);
            file = wanted ? std::fopen("captures/deko_commands.bin", "wb") : nullptr;
        }
    }

    void write(uint32_t kind, uint64_t first, uint64_t second) {
        if (file) {
            const uint64_t words[3] = {kind, first, second};
            std::fwrite(words, 1, sizeof words, file);
        }
    }

    void begin(const Chunk& region) {
        if (file) {
            uint32_t* words = reinterpret_cast<uint32_t*>(region.memory.cpu + region.used);
            std::memset(words, 0xFF, region.memory.size);
            regions.emplace_back(words, region.memory.size / 4);
        }
    }

    void submit(uint64_t serial) {
        if (!file) {
            return;
        }
        for (const auto& [words, count] : regions) {
            uint32_t used = count;
            while (used && words[used - 1] == ~0u) {
                used--;
            }
            write(1, serial, used);
            std::fwrite(words, 4, used, file);
        }
        regions.clear();
        if (serial >= wanted) {
            std::fclose(file);
            file = nullptr;
            log::write("video", "deko3d: commands of %llu submissions written", static_cast<unsigned long long>(serial));
        }
    }
};

Recorder& recorder() {
    static Recorder recorder;
    return recorder;
}
#define WP_DEKO_NOTE(...) recorder().write(__VA_ARGS__)
#else
#define WP_DEKO_NOTE(...) ((void)0)
#endif

/// Every piece of memory the graphics chip was given, to tell what an address belonged to when it stops.
struct KnownMemory {
    DkGpuAddr gpu;
    uint32_t size;
    const char* what;
    uint64_t made;
    uint64_t dropped; // 0 while it is there
};
std::vector<KnownMemory> g_known;

Memory make_memory(uint32_t size, uint32_t flags, const char* what) {
    Memory memory;
    DkMemBlockMaker maker;
    dkMemBlockMakerDefaults(&maker, g.device, round_up(size, DK_MEMBLOCK_ALIGNMENT));
    maker.flags = flags;
    memory.block = dkMemBlockCreate(&maker);
    if (!memory.block) {
        log::write("video", "deko3d: no memory for %u bytes", size);
        return memory;
    }
    memory.size = maker.size;
    memory.gpu = dkMemBlockGetGpuAddr(memory.block);
    WP_DEKO_NOTE(2, memory.gpu, memory.size);
    constexpr size_t kMostKnown = 4096;
    if (g_known.size() >= kMostKnown) {
        auto old = std::find_if(g_known.begin(), g_known.end(), [](const KnownMemory& known) { return known.dropped != 0; });
        g_known.erase(old == g_known.end() ? g_known.begin() : old);
    }
    g_known.push_back({memory.gpu, memory.size, what, g.open, 0});
    memory.cpu = flags & DkMemBlockFlags_CpuAccessMask ? static_cast<uint8_t*>(dkMemBlockGetCpuAddr(memory.block)) : nullptr;
    return memory;
}

void destroy_memory(const Memory& memory) {
    WP_DEKO_NOTE(3, memory.gpu, memory.size);
    for (auto known = g_known.rbegin(); known != g_known.rend(); ++known) {
        if (known->gpu == memory.gpu && known->dropped == 0) {
            known->dropped = g.open;
            break;
        }
    }
    dkMemBlockDestroy(memory.block);
}

void check_queue() {
    if (!g.broken && dkQueueIsInErrorState(g.queue)) {
        g.broken = true;
        WP_SWITCH_MARK("deko3d: the graphics chip stopped with a fault");
        log::write("video", "deko3d: the graphics chip stopped with a fault");
        log::flush();
    }
}

/// Whether the graphics chip is done with everything up to this submission. `wait`: nanoseconds, -1 for as long as it takes.
bool finished(uint64_t serial, int64_t wait) {
    if (serial <= g.done) {
        return true;
    }
    if (serial >= g.open) {
        return false;
    }
    // Waiting without end would hide that the graphics chip stopped.
    constexpr int64_t kLook = 1000000000;
    while (dkFenceWait(&g.fences[serial % kSubmissions], wait < 0 ? kLook : wait) != DkResult_Success) {
        check_queue();
        if (g.broken || wait >= 0) {
            return g.broken;
        }
    }
    g.done = serial;
    return true;
}

void retire(std::function<void()> work) {
    g.retired.emplace_back(g.open, std::move(work));
}

void release_retired() {
    while (!g.retired.empty() && g.retired.front().first <= g.done) {
        g.retired.front().second();
        g.retired.pop_front();
    }
}

Chunk& command_region(uint32_t size) {
    for (Chunk& region : g.command_regions) {
        if (region.serial <= g.done && region.memory.size >= size) {
            region.serial = g.open;
            return region;
        }
    }
    const uint32_t each = std::max(kCommandRegion, round_up(size, DK_MEMBLOCK_ALIGNMENT));
    constexpr uint32_t kAtOnce = 8;
    Memory block = make_memory(each * kAtOnce, kUncached, "commands");
    g.command_blocks.push_back(block);
    const size_t first = g.command_regions.size();
    for (uint32_t i = 0; i < kAtOnce; i++) {
        Chunk region;
        region.memory = block;
        region.used = i * each;
        region.memory.size = each;
        g.command_regions.push_back(region);
    }
    g.command_regions[first].serial = g.open;
    return g.command_regions[first];
}

void add_commands(void*, DkCmdBuf commands, size_t size) {
    const Chunk& region = command_region(static_cast<uint32_t>(size));
    dkCmdBufAddMemory(commands, region.memory.block, region.used, region.memory.size);
#ifdef WP_SWITCH_DIAGNOSTICS
    recorder().begin(region);
#endif
}

void begin_commands() {
    const Chunk& region = command_region(kCommandRegion);
    dkCmdBufAddMemory(g.commands, region.memory.block, region.used, region.memory.size);
#ifdef WP_SWITCH_DIAGNOSTICS
    recorder().begin(region);
#endif
    // The processor writes shaders, descriptions and data past the chip's caches, into memory that may have been in use before.
    // Whatever the chip still keeps of that is dropped here, before it reads anything of this submission.
    dkCmdBufBarrier(g.commands, DkBarrier_Full,
                    g.invalidate | DkInvalidateFlags_Image | DkInvalidateFlags_Shader | DkInvalidateFlags_Descriptors | DkInvalidateFlags_L2Cache);
    g.barriers++;
    g.barrier = Barrier::kNone;
    g.invalidate = 0;
    g.recorded = false;
    g.draws = 0;
}

/// Hands everything recorded so far to the graphics chip.
void submit() {
    if (!g.recorded) {
        return;
    }
    DkCmdList list = dkCmdBufFinishList(g.commands);
#ifdef WP_SWITCH_DIAGNOSTICS
    recorder().submit(g.open);
#endif
    dkQueueSubmitCommands(g.queue, list);
    if (g.open - g.done >= kSubmissions - 1) {
        finished(g.open - (kSubmissions - 1) + 1, -1);
    }
    dkQueueSignalFence(g.queue, &g.fences[g.open % kSubmissions], true);
    dkQueueFlush(g.queue);
    check_queue();
    g_counts.submissions++;
    g_counts.draws += g.draws;
    g.first_of_picture = false;
    g.open++;
    while (g.done + 1 < g.open && finished(g.done + 1, 0)) {
    }
    release_retired();
    dkCmdBufClear(g.commands);
    begin_commands();
}

/// Memory that is written once now, read by the graphics chip in this submission, and free after it.
Slice transient(uint32_t size, uint32_t alignment) {
    if (g.chunk >= 0) {
        Chunk& chunk = g.chunks[static_cast<size_t>(g.chunk)];
        const uint32_t at = round_up(chunk.used, alignment);
        if (at + size <= chunk.memory.size) {
            chunk.used = at + size;
            chunk.serial = g.open;
            return {chunk.memory.cpu + at, chunk.memory.gpu + at};
        }
    }
    g.chunk = -1;
    for (size_t i = 0; i < g.chunks.size(); i++) {
        if (g.chunks[i].serial <= g.done && g.chunks[i].memory.size >= size) {
            g.chunk = static_cast<int>(i);
            break;
        }
    }
    if (g.chunk < 0) {
        Chunk chunk;
        chunk.memory = make_memory(std::max(size, kTransientChunk), kUncached, "passing data");
        g.chunks.push_back(chunk);
        g.chunk = static_cast<int>(g.chunks.size() - 1);
    }
    Chunk& chunk = g.chunks[static_cast<size_t>(g.chunk)];
    chunk.used = size;
    chunk.serial = g.open;
    return {chunk.memory.cpu, chunk.memory.gpu};
}

void want_barrier(Barrier kind, uint32_t invalidate) {
    g.barrier = std::max(g.barrier, kind);
    g.invalidate |= invalidate;
}

void send_barrier() {
    if (g.barrier == Barrier::kNone && g.invalidate == 0) {
        return;
    }
    dkCmdBufBarrier(g.commands, g.barrier == Barrier::kFull ? DkBarrier_Full : g.barrier == Barrier::kFragments ? DkBarrier_Fragments : DkBarrier_None, g.invalidate);
    if (g.barrier != Barrier::kNone) {
        g.barriers++;
    }
    g.barrier = Barrier::kNone;
    g.invalidate = 0;
    g.recorded = true;
}

// ---- Images ----

Place place_image(uint32_t size, uint32_t alignment, bool alone) {
    Place place;
    place.size = size;
    if (alone || size > kImageBlock) {
        const uint32_t whole = round_up(size, DK_MEMBLOCK_ALIGNMENT);
        for (auto spare = g.spare_images.begin(); spare != g.spare_images.end(); ++spare) {
            if (spare->size == whole) {
                place.own = *spare;
                g.spare_images.erase(spare);
                return place;
            }
        }
        place.own = make_memory(size, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image, "a picture");
        return place;
    }
    for (int turn = 0; turn < 2; turn++) {
        for (size_t i = 0; i < g.image_blocks.size(); i++) {
            for (auto& [offset, room] : g.image_blocks[i].free) {
                const uint32_t at = round_up(offset, alignment);
                if (at + size > offset + room) {
                    continue;
                }
                const uint32_t end = offset + room;
                const uint32_t start = offset;
                auto& free = g.image_blocks[i].free;
                free.erase(start);
                if (at > start) {
                    free[start] = at - start;
                }
                if (end > at + size) {
                    free[at + size] = end - at - size;
                }
                place.block = static_cast<int>(i);
                place.offset = at;
                return place;
            }
        }
        ImageBlock block;
        block.memory = make_memory(kImageBlock, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image, "textures");
        block.free[0] = kImageBlock;
        g.image_blocks.push_back(std::move(block));
    }
    return place;
}

void free_place(const Place& place) {
    if (place.own.block) {
        // Pictures of a few sizes come and go. Memory that stays is there even if something still reads it.
        constexpr size_t kMostSpare = 32u << 20;
        g.spare_images.push_back(place.own);
        size_t spare = 0;
        for (const Memory& memory : g.spare_images) {
            spare += memory.size;
        }
        while (spare > kMostSpare) {
            spare -= g.spare_images.front().size;
            destroy_memory(g.spare_images.front());
            g.spare_images.erase(g.spare_images.begin());
        }
        return;
    }
    if (place.block < 0) {
        return;
    }
    auto& free = g.image_blocks[static_cast<size_t>(place.block)].free;
    auto here = free.emplace(place.offset, place.size).first;
    auto next = std::next(here);
    if (next != free.end() && here->first + here->second == next->first) {
        here->second += next->second;
        free.erase(next);
    }
    if (here != free.begin()) {
        auto before = std::prev(here);
        if (before->first + before->second == here->first) {
            before->second += here->second;
            free.erase(here);
        }
    }
}

/// deko3d 0.5.0 lays out images whose height is six to eight times 8 lines differently from what it tells the graphics chip.
/// Found by the SwitchWakerHD port.
void fix_tile_size(DkImageLayoutMaker& maker, uint32_t lines) {
    const uint32_t blocks = (lines + lines / 2 + 7) / 8;
    const uint32_t tile = blocks >= 16 ? 4 : blocks >= 8 ? 3 : blocks >= 4 ? 2 : blocks >= 2 ? 1 : 0;
    uint32_t smaller = tile;
    while (smaller && (8u << (smaller - 1)) >= lines) {
        smaller--;
    }
    if (smaller != tile) {
        maker.flags |= DkImageFlags_CustomTileSize;
        maker.tileSize = static_cast<DkTileSize>(smaller);
    }
}

uint32_t take_image_slot() {
    if (!g.spare_image_slots.empty()) {
        const uint32_t slot = g.spare_image_slots.back();
        g.spare_image_slots.pop_back();
        return slot;
    }
    if (g.next_image_slot >= kImageSlots) {
        static bool said = false;
        if (!said) {
            said = true;
            log::write("video", "deko3d: more than %u textures", kImageSlots);
        }
        return 0;
    }
    return g.next_image_slot++;
}

void write_descriptor(const Texture& texture) {
    DkImageView view;
    dkImageViewDefaults(&view, &texture.image);
    if (texture.swap_red_blue) {
        view.swizzle[0] = DkImageSwizzle_Blue;
        view.swizzle[2] = DkImageSwizzle_Red;
    }
    DkImageDescriptor descriptor;
    dkImageDescriptorInitialize(&descriptor, &view, false, false);
    std::memcpy(g.descriptors.cpu + texture.slot * sizeof descriptor, &descriptor, sizeof descriptor);
    want_barrier(Barrier::kNone, DkInvalidateFlags_Descriptors);
}

/// Without a free slot the texture reads as if there was none.
void describe(Texture& texture) {
    texture.slot = take_image_slot();
    if (texture.slot != 0) {
        write_descriptor(texture);
    }
}

void drop_slot(Texture& texture) {
    if (texture.slot != 0) {
        retire([slot = texture.slot] { g.spare_image_slots.push_back(slot); });
        texture.slot = 0;
    }
}

void drop_image(Texture& texture) {
    if (!texture.ready) {
        return;
    }
    drop_slot(texture);
    retire([place = texture.place] { free_place(place); });
    texture.ready = false;
}

void make_image(Texture& texture, uint32_t width, uint32_t height, bool target, bool depth) {
    drop_image(texture);
    if (target) {
        g.dirty |= kDirtyTarget; // It may be bound as one, and is somewhere else now.
    }
    texture.width = width;
    texture.height = height;
    texture.levels = std::max(1u, texture.next_levels);
    texture.next_levels = 0;
    texture.target = target;
    texture.depth = depth;
    DkImageLayoutMaker maker;
    dkImageLayoutMakerDefaults(&maker, g.device);
    maker.format = depth ? DkImageFormat_ZF32 : DkImageFormat_RGBA8_Unorm;
    maker.dimensions[0] = width;
    maker.dimensions[1] = height;
    maker.mipLevels = texture.levels;
    if (target) {
        maker.flags = DkImageFlags_UsageRender | (texture.compress ? DkImageFlags_HwCompression : 0);
    } else if (texture.generate) {
        maker.flags = DkImageFlags_Usage2DEngine;
    }
    fix_tile_size(maker, height);
    DkImageLayout layout;
    dkImageLayoutInitialize(&layout, &maker);
    texture.place = place_image(static_cast<uint32_t>(dkImageLayoutGetSize(&layout)), dkImageLayoutGetAlignment(&layout), target);
    const DkMemBlock block = texture.place.own.block ? texture.place.own.block
                             : texture.place.block >= 0 ? g.image_blocks[static_cast<size_t>(texture.place.block)].memory.block
                                                        : nullptr;
    if (!block) {
        return;
    }
    dkImageInitialize(&texture.image, &layout, block, texture.place.offset);
    WP_DEKO_NOTE(4, dkImageGetGpuAddr(&texture.image), dkImageLayoutGetSize(&layout));
    texture.ready = true;
    texture.written = texture.sampled = 0;
    describe(texture);
    if (depth) {
        want_barrier(Barrier::kNone, DkInvalidateFlags_Zcull);
    }
}

void fill_level(Texture& texture, uint32_t level, uint32_t width, uint32_t height, const void* pixels) {
    if (!texture.ready || level >= texture.levels) {
        return;
    }
    const uint32_t bytes = width * height * 4;
    const Slice slice = transient(bytes, 256);
    if (!slice.cpu) {
        return;
    }
    std::memcpy(slice.cpu, pixels, bytes);
    DkImageView view;
    dkImageViewDefaults(&view, &texture.image);
    view.mipLevelOffset = static_cast<uint8_t>(level);
    view.mipLevelCount = 1;
    const DkCopyBuf from = {slice.gpu, 0, 0};
    const DkImageRect rect = {0, 0, 0, width, height, 1};
    dkCmdBufCopyBufferToImage(g.commands, &from, &view, &rect, 0);
    g.recorded = true;
    want_barrier(Barrier::kFull, DkInvalidateFlags_Image | DkInvalidateFlags_L2Cache);
}

// ---- Shaders ----

struct ShaderFileEntry {
    uint64_t hash;
    uint32_t size;
    uint32_t unused;
};

// The number changes with every change to the compiler or this file that makes older results useless.
constexpr char kShaderFile[] = "WPDEKO01";

size_t read_shaders(const uint8_t* data, size_t size) {
    size_t count = 0;
    size_t at = sizeof kShaderFile - 1;
    if (size < at || std::memcmp(data, kShaderFile, at) != 0) {
        return 0;
    }
    while (size - at >= sizeof(ShaderFileEntry)) {
        ShaderFileEntry entry;
        std::memcpy(&entry, data + at, sizeof entry);
        at += sizeof entry;
        if (entry.size > size - at) {
            break;
        }
        g_compiler.kept[entry.hash].assign(data + at, data + at + entry.size);
        at += entry.size;
        count++;
    }
    return count;
}

/// The thread that builds shaders. uam works for one thread only and needs a large stack.
void build_shaders() {
    uam::init(true);
    Compiler& compiler = g_compiler;
    for (;;) {
        std::shared_ptr<Code> code;
        {
            std::unique_lock<std::mutex> hold(compiler.lock);
            compiler.wake.wait(hold, [&compiler] { return !compiler.jobs.empty(); });
            code = compiler.jobs.front();
            compiler.jobs.pop_front();
        }
        const uint64_t started = armGetSystemTick();
        uam::Result result = uam::compile(code->vertex ? uam::Stage::Vertex : uam::Stage::Fragment, code->source.text.c_str());
        const double ms = static_cast<double>(armTicksToNs(armGetSystemTick() - started)) / 1e6;
        log::write("video", "deko3d: %s shader %016llx built in %.0f ms%s", code->vertex ? "vertex" : "pixel", static_cast<unsigned long long>(code->hash), ms,
                   result.ok ? "" : ", refused");
        if (result.ok) {
            if (std::FILE* file = compiler.path.empty() ? nullptr : std::fopen(compiler.path.c_str(), "ab")) {
                const ShaderFileEntry entry = {code->hash, static_cast<uint32_t>(result.dksh.size()), 0};
                std::fwrite(&entry, 1, sizeof entry, file);
                std::fwrite(result.dksh.data(), 1, result.dksh.size(), file);
                std::fclose(file);
            }
        }
        {
            std::lock_guard<std::mutex> hold(compiler.lock);
            code->bytes = std::move(result.dksh);
            code->log = std::move(result.log);
            code->state = result.ok ? Code::kDone : Code::kFailed;
        }
        compiler.finished.notify_all();
    }
}

std::shared_ptr<Code> code_for(bool vertex, const std::string& glsl) {
    Compiler& compiler = g_compiler;
    auto code = std::make_shared<Code>();
    code->vertex = vertex;
    code->source = adapt(vertex, glsl);
    code->hash = source_hash(vertex, code->source.text);
    std::weak_ptr<Code>& known = compiler.known[code->hash];
    if (std::shared_ptr<Code> same = known.lock()) {
        return same;
    }
    known = code;
    auto kept = compiler.kept.find(code->hash);
    if (kept != compiler.kept.end()) {
        code->bytes = std::move(kept->second);
        compiler.kept.erase(kept);
        code->state = Code::kDone;
        return code;
    }
    if (!compiler.started) {
        compiler.started = true;
        start_with_stack(kCompilerStack, build_shaders);
    }
    {
        std::lock_guard<std::mutex> hold(compiler.lock);
        compiler.jobs.push_back(code);
    }
    compiler.wake.notify_one();
    return code;
}

Code::State state_of(const Code& code, bool wait) {
    std::unique_lock<std::mutex> hold(g_compiler.lock);
    if (wait) {
        g_compiler.finished.wait(hold, [&code] { return code.state != Code::kWaiting; });
    }
    return code.state;
}

/// Puts a built shader where the graphics chip runs it.
bool load(Code& code) {
    if (code.loaded) {
        return true;
    }
    if (state_of(code, true) != Code::kDone) {
        return false;
    }
    struct Header {
        uint32_t magic;
        uint32_t header_size;
        uint32_t control_size;
        uint32_t code_size;
        uint32_t programs;
        uint32_t count;
    } header;
    if (code.bytes.size() < sizeof header) {
        return false;
    }
    std::memcpy(&header, code.bytes.data(), sizeof header);
    constexpr uint32_t kScratchPlace = 20; // Within the description of a program, see dksh.h of uam.
    uint32_t scratch = 0;
    if (static_cast<size_t>(header.programs) + kScratchPlace + sizeof scratch > code.bytes.size()) {
        return false;
    }
    std::memcpy(&scratch, code.bytes.data() + header.programs + kScratchPlace, sizeof scratch);
    if (scratch > kScratch) {
        log::write("video", "deko3d: a shader needs %u bytes for its arrays, there are %u", scratch, kScratch);
        return false;
    }
    const uint32_t at = round_up(g.code_used, DK_SHADER_CODE_ALIGNMENT);
    if (static_cast<uint64_t>(header.control_size) + header.code_size > code.bytes.size() || at + header.code_size > kCodeBytes - DK_SHADER_CODE_UNUSABLE_SIZE) {
        log::write("video", "deko3d: no room for another shader");
        return false;
    }
    std::memcpy(g.code.cpu + at, code.bytes.data() + header.control_size, header.code_size);
    g.code_used = at + header.code_size;
    DkShaderMaker maker;
    dkShaderMakerDefaults(&maker, g.code.block, at);
    maker.control = code.bytes.data();
    dkShaderInitialize(&code.shader, &maker);
    code.loaded = true;
    std::vector<uint8_t>().swap(code.bytes);
    want_barrier(Barrier::kNone, DkInvalidateFlags_Shader);
    return true;
}

std::unique_ptr<Stage> make_stage(const std::shared_ptr<Code>& code) {
    auto stage = std::make_unique<Stage>();
    stage->code = code;
    uint32_t size = 0;
    for (const Block& block : code->source.blocks) {
        stage->offsets.push_back(size);
        size += round_up(block.size, DK_UNIFORM_BUF_ALIGNMENT);
    }
    if (size != 0) {
        if (g.constants_used + size > g.constants.size) {
            g.constants = make_memory(kConstantBytes, kUncached, "constants");
            g.constants_used = 0;
        }
        stage->constants = g.constants.gpu + g.constants_used;
        std::memset(g.constants.cpu + g.constants_used, 0, size);
        g.constants_used += size;
        stage->values.resize(size / 4);
    }
    return stage;
}

/// Sends the values that differ from those the stage has, along with the drawing commands.
void set_values(Stage& stage, const Uniform& uniform, const void* values, uint32_t bytes) {
    size_t block = 0;
    while (block < stage.offsets.size() && stage.code->source.blocks[block].binding != uniform.binding) {
        block++;
    }
    if (block == stage.offsets.size()) {
        return;
    }
    constexpr uint32_t kGap = 8; // Starting anew costs about as much as sending this many values too many.
    const uint32_t count = std::min(bytes, uniform.size) / 4;
    const uint32_t* wanted = static_cast<const uint32_t*>(values);
    uint32_t* have = stage.values.data() + (stage.offsets[block] + uniform.offset) / 4;
    const DkGpuAddr address = stage.constants + stage.offsets[block];
    const uint32_t size = round_up(stage.code->source.blocks[block].size, DK_UNIFORM_BUF_ALIGNMENT);
    auto send = [&](uint32_t from, uint32_t to) {
        std::memcpy(have + from, wanted + from, (to - from) * 4);
        dkCmdBufPushConstants(g.commands, address, size, uniform.offset + from * 4, (to - from) * 4, wanted + from);
        g.recorded = true;
    };
    // Nearly everything comes in rows of four values.
    constexpr uint32_t kRow = 4;
    auto same_row = [&](uint32_t at) {
        uint64_t old[2];
        uint64_t next[2];
        std::memcpy(old, have + at, sizeof old);
        std::memcpy(next, wanted + at, sizeof next);
        return ((old[0] ^ next[0]) | (old[1] ^ next[1])) == 0;
    };
    const uint32_t rows = count / kRow * kRow;
    uint32_t i = 0;
    while (i < rows) {
        if (same_row(i)) {
            i += kRow;
            continue;
        }
        uint32_t end = i + kRow;
        for (uint32_t k = end; k < rows && k <= end + kGap; k += kRow) {
            if (!same_row(k)) {
                end = k + kRow;
            }
        }
        send(i, end);
        i = end;
    }
    if (rows < count && std::memcmp(have + rows, wanted + rows, (count - rows) * 4) != 0) {
        send(rows, count);
    }
}

// ---- Drawing ----

DkBlendFactor blend_factor(GLenum factor) {
    switch (factor) {
    case GL_ZERO: return DkBlendFactor_Zero;
    case GL_SRC_COLOR: return DkBlendFactor_SrcColor;
    case GL_ONE_MINUS_SRC_COLOR: return DkBlendFactor_InvSrcColor;
    case GL_SRC_ALPHA: return DkBlendFactor_SrcAlpha;
    case GL_ONE_MINUS_SRC_ALPHA: return DkBlendFactor_InvSrcAlpha;
    case GL_DST_COLOR: return DkBlendFactor_DstColor;
    case GL_ONE_MINUS_DST_COLOR: return DkBlendFactor_InvDstColor;
    case GL_DST_ALPHA: return DkBlendFactor_DstAlpha;
    case GL_ONE_MINUS_DST_ALPHA: return DkBlendFactor_InvDstAlpha;
    case GL_SRC1_COLOR: return DkBlendFactor_Src1Color;
    case GL_SRC1_ALPHA: return DkBlendFactor_Src1Alpha;
    case GL_ONE_MINUS_SRC1_ALPHA: return DkBlendFactor_InvSrc1Alpha;
    default: return DkBlendFactor_One;
    }
}

DkBlendOp blend_operation(GLenum equation) {
    return equation == GL_FUNC_SUBTRACT ? DkBlendOp_Sub : equation == GL_FUNC_REVERSE_SUBTRACT ? DkBlendOp_RevSub : DkBlendOp_Add;
}

struct TargetSize {
    uint32_t width = 0;
    uint32_t height = 0;
};

/// Selects what is drawn to. False if there is nothing to draw to.
bool bind_target(TargetSize& size) {
    if (g.framebuffer == 0) {
        size = {kWindowWidth, kWindowHeight};
        if (g.window_slot < 0) {
            // The graphics chip may have to wait for the screen to let go of this picture. What came before need not.
            submit();
            const uint64_t started = armGetSystemTick();
            g.window_slot = dkQueueAcquireImage(g.queue, g.swapchain);
            const double ms = static_cast<double>(armTicksToNs(armGetSystemTick() - started)) / 1e6;
            g_counts.pictures++;
            g_counts.wait_ms += ms;
            g_counts.longest_ms = std::max(g_counts.longest_ms, ms);
            g.dirty |= kDirtyTarget;
        }
        if (g.dirty & kDirtyTarget) {
            DkImageView view;
            dkImageViewDefaults(&view, &g.window_images[g.window_slot]);
            dkCmdBufBindRenderTarget(g.commands, &view, nullptr);
        }
    } else {
        Framebuffer* framebuffer = g.framebuffers.find(g.framebuffer);
        Texture* color = framebuffer ? g.textures.find(framebuffer->color) : nullptr;
        Texture* depth = framebuffer && framebuffer->depth ? g.textures.find(framebuffer->depth) : nullptr;
        if (!color || !color->ready || (depth && !depth->ready)) {
            return false;
        }
        size = {color->width, color->height};
        // Earlier commands may still read what is drawn over now.
        if (color->sampled == g.barriers || (depth && depth->sampled == g.barriers)) {
            want_barrier(Barrier::kFragments, 0);
        }
        if (g.dirty & kDirtyTarget) {
            DkImageView view;
            DkImageView depth_view;
            dkImageViewDefaults(&view, &color->image);
            if (depth) {
                dkImageViewDefaults(&depth_view, &depth->image);
            }
            dkCmdBufBindRenderTarget(g.commands, &view, depth ? &depth_view : nullptr);
        }
    }
    if (g.dirty & kDirtyTarget) {
        g.dirty = (g.dirty & ~kDirtyTarget) | kDirtyViewport | kDirtyScissor;
        g.recorded = true;
    }
    return true;
}

void note_written() {
    if (g.framebuffer == 0) {
        return;
    }
    const Framebuffer* framebuffer = g.framebuffers.find(g.framebuffer);
    if (Texture* color = g.textures.find(framebuffer->color)) {
        color->written = g.barriers;
    }
    if (Texture* depth = framebuffer->depth ? g.textures.find(framebuffer->depth) : nullptr) {
        depth->written = g.barriers;
    }
}

/// Lines are counted from the top. The renderer counts those of the window from the bottom, as OpenGL does.
uint32_t top_line(GLint y, GLint height, const TargetSize& size) {
    return static_cast<uint32_t>(std::max(0, g.framebuffer == 0 ? static_cast<GLint>(size.height) - y - height : y));
}

void send_scissor(const TargetSize& size) {
    DkScissor scissor = {0, 0, size.width, size.height};
    if (g.state.scissor_test) {
        const GLint* box = g.state.scissor;
        scissor.x = static_cast<uint32_t>(std::max(0, box[0]));
        scissor.y = top_line(box[1], box[3], size);
        scissor.width = static_cast<uint32_t>(std::max(0, box[2]));
        scissor.height = static_cast<uint32_t>(std::max(0, box[3]));
    }
    dkCmdBufSetScissors(g.commands, 0, &scissor, 1);
}

void send_state(const TargetSize& size) {
    const State& state = g.state;
    if (g.dirty & kDirtyViewport) {
        const DkViewport viewport = {static_cast<float>(state.viewport[0]), static_cast<float>(top_line(state.viewport[1], state.viewport[3], size)),
                                     static_cast<float>(state.viewport[2]), static_cast<float>(state.viewport[3]), 0.0f, 1.0f};
        dkCmdBufSetViewports(g.commands, 0, &viewport, 1);
    }
    if (g.dirty & kDirtyScissor) {
        send_scissor(size);
    }
    if (g.dirty & kDirtyRasterizer) {
        DkRasterizerState rasterizer;
        dkRasterizerStateDefaults(&rasterizer);
        rasterizer.depthClampEnable = state.depth_clamp;
        rasterizer.cullMode = !state.cull ? DkFace_None : state.cull_face == GL_FRONT ? DkFace_Front : DkFace_Back;
        // Only models are culled, and those stand on their heads with OpenGL.
        rasterizer.frontFace = DkFrontFace_CW;
        dkCmdBufBindRasterizerState(g.commands, &rasterizer);
    }
    if (g.dirty & kDirtyBlend) {
        DkColorState color;
        dkColorStateDefaults(&color);
        dkColorStateSetBlendEnable(&color, 0, state.blend);
        dkCmdBufBindColorState(g.commands, &color);
        if (state.blend) {
            // What dkCmdBufBindBlendStates sends, but with the destination's factor for alpha in the last place. The first
            // value says that alpha has a rule of its own, which deko3d leaves to whatever it was.
            const uint32_t words[8] = {0x20070780u, 1,
                                       static_cast<uint32_t>(blend_operation(state.equations[0])),
                                       static_cast<uint32_t>(blend_factor(state.factors[0])),
                                       static_cast<uint32_t>(blend_factor(state.factors[1])),
                                       static_cast<uint32_t>(blend_operation(state.equations[1])),
                                       static_cast<uint32_t>(blend_factor(state.factors[2])),
                                       static_cast<uint32_t>(blend_factor(state.factors[3]))};
            dkCmdBufReplayCmds(g.commands, words, 8);
        }
    }
    if (g.dirty & kDirtyMask) {
        DkColorWriteState mask;
        dkColorWriteStateDefaults(&mask);
        dkColorWriteStateSetMask(&mask, 0, state.color_mask);
        dkCmdBufBindColorWriteState(g.commands, &mask);
    }
    if (g.dirty & kDirtyDepth) {
        DkDepthStencilState depth;
        dkDepthStencilStateDefaults(&depth);
        depth.depthTestEnable = state.depth_test;
        depth.depthWriteEnable = state.depth_test && state.depth_write;
        depth.depthCompareOp = static_cast<DkCompareOp>(DkCompareOp_Never + (state.depth_function - GL_NEVER));
        dkCmdBufBindDepthStencilState(g.commands, &depth);
    }
    g.dirty &= kDirtyProgram | kDirtyLayout;
}

bool bind_program() {
    if (!(g.dirty & kDirtyProgram)) {
        return true;
    }
    Stage* wanted[2] = {};
    for (int i = 0; i < 2; i++) {
        uint32_t name = g.program;
        if (name == 0) {
            const Pipeline* pipeline = g.pipelines.find(g.pipeline);
            name = pipeline ? pipeline->programs[i] : 0;
        }
        Program* program = g.programs.find(name);
        wanted[i] = program ? program->stages[i].get() : nullptr;
        if (!wanted[i] || !load(*wanted[i]->code)) {
            return false;
        }
    }
    const DkShader* shaders[2] = {};
    uint32_t mask = 0;
    uint32_t count = 0;
    for (int i = 0; i < 2; i++) {
        Stage* stage = wanted[i];
        if (g.bound[i] == stage) {
            continue;
        }
        if (!g.bound[i] || g.bound[i]->code != stage->code) {
            shaders[count++] = &stage->code->shader;
            mask |= i == 0 ? DkStageFlag_Vertex : DkStageFlag_Fragment;
        }
        for (size_t k = 0; k < stage->offsets.size(); k++) {
            const Block& block = stage->code->source.blocks[k];
            dkCmdBufBindUniformBuffer(g.commands, i == 0 ? DkStage_Vertex : DkStage_Fragment, block.binding, stage->constants + stage->offsets[k],
                                      round_up(block.size, DK_UNIFORM_BUF_ALIGNMENT));
        }
        g.bound[i] = stage;
    }
    if (count != 0) {
        dkCmdBufBindShaders(g.commands, mask, shaders, count);
    }
    g.dirty &= ~kDirtyProgram;
    return true;
}

bool same(const DkBufExtents& a, const DkBufExtents& b) {
    return a.addr == b.addr && a.size == b.size;
}

/// Hands over the textures and buffers that the shaders read. May ask for a barrier.
void bind_resources() {
    const Source& fragment = g.bound[1]->code->source;
    DkResHandle handles[kUnits];
    uint32_t first = kUnits;
    uint32_t last = 0;
    for (uint32_t unit = 0; unit < kUnits; unit++) {
        handles[unit] = g.handles[unit];
        if (!(fragment.textures & (1u << unit))) {
            continue;
        }
        Texture* texture = g.textures.find(g.units[unit]);
        const Sampler* sampler = g.samplers.find(g.unit_samplers[unit]);
        if (texture && texture->ready) {
            if (texture->written == g.barriers) {
                want_barrier(Barrier::kFragments, DkInvalidateFlags_Image);
            }
        } else {
            texture = nullptr;
        }
        handles[unit] = dkMakeTextureHandle(texture ? texture->slot : 0, sampler ? sampler->slot : 0);
        if (handles[unit] != g.handles[unit]) {
            first = std::min(first, unit);
            last = unit;
        }
    }
    if (first < kUnits) {
        dkCmdBufBindTextures(g.commands, DkStage_Fragment, first, handles + first, last - first + 1);
        std::memcpy(g.handles, handles, sizeof handles);
    }
    for (uint32_t i = 0; i < kUniformBuffers; i++) {
        if ((fragment.buffers & (1u << i)) && !same(g.sent_blocks[i], g.uniform_blocks[i])) {
            g.sent_blocks[i] = g.uniform_blocks[i];
            dkCmdBufBindUniformBuffers(g.commands, DkStage_Fragment, kBufferBinding + i, &g.sent_blocks[i], 1);
        }
    }
    if (g.bound[0]->code->source.rows) {
        for (uint32_t unit = 0; unit < kUnits; unit++) {
            const Texture* texture = g.textures.find(g.buffer_units[unit]);
            const Buffer* buffer = texture ? g.buffers.find(texture->buffer) : nullptr;
            if (buffer) {
                const DkBufExtents rows = {buffer->slice.gpu, buffer->size};
                if (!same(g.sent_rows, rows)) {
                    g.sent_rows = rows;
                    dkCmdBufBindStorageBuffers(g.commands, DkStage_Vertex, 0, &rows, 1);
                }
                break;
            }
        }
    }
}

/// After the barrier, so that the marks count from it on.
void note_sampled() {
    const uint32_t used = g.bound[1]->code->source.textures;
    for (uint32_t unit = 0; unit < kUnits; unit++) {
        if (used & (1u << unit)) {
            if (Texture* texture = g.textures.find(g.units[unit]); texture && texture->target) {
                texture->sampled = g.barriers;
            }
        }
    }
}

DkVtxAttribState attribute_state(const Attribute& attribute, uint32_t base) {
    DkVtxAttribState state{};
    if (!attribute.enabled) {
        // Zeros from a buffer of its own, which does not move on from one vertex to the next.
        state.bufferId = 1;
        state.size = DkVtxAttribSize_4x32;
        state.type = attribute.integer ? DkVtxAttribType_Uint : DkVtxAttribType_Float;
        return state;
    }
    state.bufferId = 0;
    state.offset = attribute.offset - base;
    if (attribute.type == GL_FLOAT) {
        constexpr DkVtxAttribSize kSizes[4] = {DkVtxAttribSize_1x32, DkVtxAttribSize_2x32, DkVtxAttribSize_3x32, DkVtxAttribSize_4x32};
        state.size = kSizes[std::clamp(attribute.size, 1, 4) - 1];
        state.type = DkVtxAttribType_Float;
    } else {
        state.size = DkVtxAttribSize_4x8;
        state.type = attribute.integer ? DkVtxAttribType_Uint : attribute.normalized ? DkVtxAttribType_Unorm : DkVtxAttribType_Uscaled;
    }
    return state;
}

void bind_vertices() {
    const Layout* layout = g.layouts.find(g.layout);
    if (!layout || !layout->attributes[0].enabled) {
        return; // The shader makes its vertices up.
    }
    const Attribute& first = layout->attributes[0];
    if (g.dirty & kDirtyLayout) {
        DkVtxAttribState states[kAttributes];
        for (uint32_t i = 0; i < kAttributes; i++) {
            states[i] = attribute_state(layout->attributes[i], first.offset);
        }
        if (g.sent_attribute_count != kAttributes || std::memcmp(states, g.sent_attributes, sizeof states) != 0) {
            std::memcpy(g.sent_attributes, states, sizeof states);
            g.sent_attribute_count = kAttributes;
            dkCmdBufBindVtxAttribState(g.commands, states, kAttributes);
        }
        if (g.sent_stride != static_cast<uint32_t>(first.stride)) {
            const bool fresh = g.sent_stride == ~0u;
            g.sent_stride = static_cast<uint32_t>(first.stride);
            const DkVtxBufferState buffers[2] = {{g.sent_stride, 0}, {0, 0}};
            dkCmdBufBindVtxBufferState(g.commands, buffers, 2);
            if (fresh) {
                dkCmdBufBindVtxBuffer(g.commands, 1, g.zeros.gpu, 256);
            }
        }
        g.dirty &= ~kDirtyLayout;
    }
    const Buffer* buffer = g.buffers.find(first.buffer);
    if (!buffer) {
        return;
    }
    const DkBufExtents vertices = {buffer->slice.gpu + first.offset, buffer->size - first.offset};
    if (!same(vertices, g.sent_vertices)) {
        g.sent_vertices = vertices;
        dkCmdBufBindVtxBuffers(g.commands, 0, &vertices, 1);
    }
}

bool prepare_draw() {
    TargetSize size;
    if (!bind_target(size) || !bind_program()) {
        return false;
    }
    bind_resources();
    send_barrier();
    send_state(size);
    bind_vertices();
    note_sampled();
    g.recorded = true;
    return true;
}

void finish_draw() {
    note_written();
    if (++g.draws >= (g.first_of_picture ? kFirstDraws : kDrawsPerSubmission)) {
        submit();
    }
}

// ---- The functions ----

void APIENTRY ActiveTexture(GLenum unit) { g.unit = std::min(unit - GL_TEXTURE0, kUnits - 1); }

void APIENTRY BindTexture(GLenum target, GLuint texture) { (target == GL_TEXTURE_BUFFER ? g.buffer_units : g.units)[g.unit] = texture; }

void APIENTRY GenTextures(GLsizei count, GLuint* names) {
    for (GLsizei i = 0; i < count; i++) {
        names[i] = g.textures.add();
    }
}

void APIENTRY DeleteTextures(GLsizei count, const GLuint* names) {
    for (GLsizei i = 0; i < count; i++) {
        if (Texture* texture = g.textures.find(names[i])) {
            drop_image(*texture);
            g.textures.remove(names[i]);
        }
    }
}

void APIENTRY TexParameteri(GLenum, GLenum name, GLint value) {
    Texture* texture = g.textures.find(g.units[g.unit]);
    if (texture && name == GL_TEXTURE_SWIZZLE_R && texture->swap_red_blue != (value == GL_BLUE)) {
        texture->swap_red_blue = value == GL_BLUE;
        if (texture->ready) {
            drop_slot(*texture);
            describe(*texture);
        }
    }
}

void APIENTRY TexImage2D(GLenum, GLint level, GLint inner, GLsizei width, GLsizei height, GLint, GLenum, GLenum, const void* pixels) {
    Texture* texture = g.textures.find(g.units[g.unit]);
    if (!texture || width <= 0 || height <= 0) {
        return;
    }
    if (level == 0) {
        make_image(*texture, static_cast<uint32_t>(width), static_cast<uint32_t>(height), pixels == nullptr, inner == GL_DEPTH_COMPONENT32F);
    }
    if (pixels) {
        fill_level(*texture, static_cast<uint32_t>(level), static_cast<uint32_t>(width), static_cast<uint32_t>(height), pixels);
    }
}

void APIENTRY TexSubImage2D(GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void*) {}

void APIENTRY GenerateMipmap(GLenum) {
    Texture* texture = g.textures.find(g.units[g.unit]);
    if (!texture || !texture->ready) {
        return;
    }
    for (uint32_t level = 1; level < texture->levels; level++) {
        send_barrier();
        DkImageView from;
        dkImageViewDefaults(&from, &texture->image);
        from.mipLevelOffset = static_cast<uint8_t>(level - 1);
        from.mipLevelCount = 1;
        DkImageView to = from;
        to.mipLevelOffset = static_cast<uint8_t>(level);
        const DkImageRect from_rect = {0, 0, 0, std::max(1u, texture->width >> (level - 1)), std::max(1u, texture->height >> (level - 1)), 1};
        const DkImageRect to_rect = {0, 0, 0, std::max(1u, texture->width >> level), std::max(1u, texture->height >> level), 1};
        dkCmdBufBlitImage(g.commands, &from, &from_rect, &to, &to_rect, DkBlitFlag_FilterLinear, 0);
        g.recorded = true;
        want_barrier(Barrier::kFull, DkInvalidateFlags_Image | DkInvalidateFlags_L2Cache);
    }
}

void APIENTRY PixelStorei(GLenum, GLint) {}

void APIENTRY GenSamplers(GLsizei count, GLuint* names) {
    for (GLsizei i = 0; i < count; i++) {
        names[i] = g.samplers.add();
    }
}

void describe_sampler(Sampler& sampler) {
    DkSampler wanted;
    dkSamplerDefaults(&wanted);
    auto linear = [](GLint filter) { return filter == GL_LINEAR || filter == GL_LINEAR_MIPMAP_LINEAR || filter == GL_LINEAR_MIPMAP_NEAREST; };
    auto wrap = [](GLint mode) { return mode == GL_REPEAT ? DkWrapMode_Repeat : mode == GL_MIRRORED_REPEAT ? DkWrapMode_MirroredRepeat : DkWrapMode_ClampToEdge; };
    wanted.minFilter = linear(sampler.min_filter) ? DkFilter_Linear : DkFilter_Nearest;
    wanted.magFilter = linear(sampler.mag_filter) ? DkFilter_Linear : DkFilter_Nearest;
    wanted.mipFilter = sampler.min_filter == GL_LINEAR || sampler.min_filter == GL_NEAREST ? DkMipFilter_None
                       : sampler.min_filter == GL_LINEAR_MIPMAP_LINEAR || sampler.min_filter == GL_NEAREST_MIPMAP_LINEAR ? DkMipFilter_Linear
                                                                                                                         : DkMipFilter_Nearest;
    wanted.wrapMode[0] = wrap(sampler.wrap[0]);
    wanted.wrapMode[1] = wrap(sampler.wrap[1]);
    wanted.wrapMode[2] = DkWrapMode_ClampToEdge;
    wanted.lodClampMin = sampler.lod[0];
    wanted.lodClampMax = sampler.lod[1];
    wanted.lodBias = sampler.lod[2];
    wanted.maxAnisotropy = sampler.anisotropy;
    DkSamplerDescriptor descriptor;
    dkSamplerDescriptorInitialize(&descriptor, &wanted);
    std::memcpy(g.descriptors.cpu + kImageSlots * sizeof(DkImageDescriptor) + sampler.slot * sizeof descriptor, &descriptor, sizeof descriptor);
    want_barrier(Barrier::kNone, DkInvalidateFlags_Descriptors);
}

Sampler* changed_sampler(GLuint name) {
    Sampler* sampler = g.samplers.find(name);
    if (sampler && sampler->slot == 0) {
        // Few settings are ever used, so a slot is never given back but starts over at the end.
        sampler->slot = g.next_sampler_slot;
        g.next_sampler_slot = g.next_sampler_slot + 1 < kSamplerSlots ? g.next_sampler_slot + 1 : 1;
    }
    return sampler;
}

void APIENTRY SamplerParameterf(GLuint name, GLenum what, GLfloat value) {
    Sampler* sampler = changed_sampler(name);
    if (!sampler) {
        return;
    }
    switch (what) {
    case GL_TEXTURE_MIN_LOD: sampler->lod[0] = value; break;
    case GL_TEXTURE_MAX_LOD: sampler->lod[1] = value; break;
    case GL_TEXTURE_LOD_BIAS: sampler->lod[2] = value; break;
    case GL_TEXTURE_MAX_ANISOTROPY: sampler->anisotropy = value; break;
    default: break;
    }
    describe_sampler(*sampler);
}

void APIENTRY SamplerParameteri(GLuint name, GLenum what, GLint value) {
    Sampler* sampler = changed_sampler(name);
    if (!sampler) {
        return;
    }
    switch (what) {
    case GL_TEXTURE_MIN_FILTER: sampler->min_filter = value; break;
    case GL_TEXTURE_MAG_FILTER: sampler->mag_filter = value; break;
    case GL_TEXTURE_WRAP_S: sampler->wrap[0] = value; break;
    case GL_TEXTURE_WRAP_T: sampler->wrap[1] = value; break;
    default: break;
    }
    describe_sampler(*sampler);
}

void APIENTRY BindSampler(GLuint unit, GLuint sampler) {
    if (unit < kUnits) {
        g.unit_samplers[unit] = sampler;
    }
}

void APIENTRY DeleteSamplers(GLsizei count, const GLuint* names) {
    for (GLsizei i = 0; i < count; i++) {
        g.samplers.remove(names[i]);
    }
}

// Buffers.

GLuint& buffer_binding(GLenum target) {
    switch (target) {
    case GL_ELEMENT_ARRAY_BUFFER: return g.index_buffer;
    case GL_UNIFORM_BUFFER: return g.uniform_buffer;
    case GL_PIXEL_PACK_BUFFER: return g.pack_buffer;
    default: return g.array_buffer;
    }
}

void APIENTRY GenBuffers(GLsizei count, GLuint* names) {
    for (GLsizei i = 0; i < count; i++) {
        names[i] = g.buffers.add();
    }
}

void APIENTRY BindBuffer(GLenum target, GLuint buffer) { buffer_binding(target) = buffer; }

void drop_memory(Buffer& buffer) {
    if (buffer.memory.block) {
        if (buffer.reading) {
            retire([memory = buffer.memory] { destroy_memory(memory); });
        } else {
            g.spare_buffers.emplace_back(g.open, buffer.memory);
        }
    }
    buffer.memory = Memory{};
    buffer.slice = Slice{};
}

/// Only takes memory when something is about to be written.
bool have_memory(Buffer& buffer) {
    if (buffer.slice.cpu) {
        return true;
    }
    for (size_t i = 0; !buffer.reading && i < g.spare_buffers.size(); i++) {
        if (g.spare_buffers[i].second.size == round_up(buffer.size, DK_MEMBLOCK_ALIGNMENT) && finished(g.spare_buffers[i].first, 0)) {
            buffer.memory = g.spare_buffers[i].second;
            g.spare_buffers.erase(g.spare_buffers.begin() + static_cast<std::ptrdiff_t>(i));
            break;
        }
    }
    if (!buffer.memory.block) {
        buffer.memory = make_memory(buffer.size, buffer.reading ? DkMemBlockFlags_CpuCached | DkMemBlockFlags_GpuUncached : kUncached, "a buffer");
    }
    buffer.slice = {buffer.memory.cpu, buffer.memory.gpu};
    return buffer.slice.cpu != nullptr;
}

void APIENTRY BufferData(GLenum target, GLsizeiptr size, const void* data, GLenum usage) {
    Buffer* buffer = g.buffers.find(buffer_binding(target));
    if (!buffer) {
        return;
    }
    drop_memory(*buffer);
    buffer->size = static_cast<uint32_t>(size);
    buffer->reading = usage == GL_STREAM_READ;
    if (data) {
        buffer->slice = transient(round_up(buffer->size, 256), 256);
        std::memcpy(buffer->slice.cpu, data, buffer->size);
    }
}

void APIENTRY BufferStorage(GLenum target, GLsizeiptr size, const void*, GLbitfield) { BufferData(target, size, nullptr, GL_STATIC_DRAW); }

void APIENTRY BufferSubData(GLenum target, GLintptr offset, GLsizeiptr size, const void* data) {
    Buffer* buffer = g.buffers.find(buffer_binding(target));
    if (buffer && have_memory(*buffer)) {
        std::memcpy(buffer->slice.cpu + offset, data, static_cast<size_t>(size));
    }
}

void* APIENTRY MapBufferRange(GLenum target, GLintptr offset, GLsizeiptr size, GLbitfield access) {
    Buffer* buffer = g.buffers.find(buffer_binding(target));
    if (!buffer || !have_memory(*buffer)) {
        return nullptr;
    }
    if ((access & GL_MAP_READ_BIT) && buffer->reading) {
        dkMemBlockFlushCpuCache(buffer->memory.block, static_cast<uint32_t>(offset), static_cast<uint32_t>(size));
    }
    return buffer->slice.cpu + offset;
}

GLboolean APIENTRY UnmapBuffer(GLenum) { return GL_TRUE; }

void APIENTRY DeleteBuffers(GLsizei count, const GLuint* names) {
    for (GLsizei i = 0; i < count; i++) {
        if (Buffer* buffer = g.buffers.find(names[i])) {
            drop_memory(*buffer);
            g.buffers.remove(names[i]);
        }
    }
}

void APIENTRY BindBufferRange(GLenum, GLuint index, GLuint name, GLintptr offset, GLsizeiptr size) {
    Buffer* buffer = g.buffers.find(name);
    if (buffer && index < kUniformBuffers && have_memory(*buffer)) {
        g.uniform_blocks[index] = {buffer->slice.gpu + static_cast<uint64_t>(offset), round_up(static_cast<uint32_t>(size), DK_UNIFORM_BUF_ALIGNMENT)};
    }
}

void APIENTRY BindBufferBase(GLenum target, GLuint index, GLuint name) {
    if (const Buffer* buffer = g.buffers.find(name)) {
        BindBufferRange(target, index, name, 0, buffer->size);
    }
}

void APIENTRY TexBuffer(GLenum, GLenum, GLuint buffer) {
    if (Texture* texture = g.textures.find(g.buffer_units[g.unit])) {
        texture->buffer = buffer;
    }
}

// Framebuffers.

void APIENTRY GenFramebuffers(GLsizei count, GLuint* names) {
    for (GLsizei i = 0; i < count; i++) {
        names[i] = g.framebuffers.add();
    }
}

void APIENTRY BindFramebuffer(GLenum, GLuint framebuffer) {
    if (g.framebuffer != framebuffer) {
        g.framebuffer = framebuffer;
        g.dirty |= kDirtyTarget;
    }
}

void APIENTRY DeleteFramebuffers(GLsizei count, const GLuint* names) {
    for (GLsizei i = 0; i < count; i++) {
        g.framebuffers.remove(names[i]);
        g.dirty |= kDirtyTarget;
    }
}

void APIENTRY FramebufferTexture2D(GLenum, GLenum attachment, GLenum, GLuint texture, GLint) {
    if (Framebuffer* framebuffer = g.framebuffers.find(g.framebuffer)) {
        (attachment == GL_DEPTH_ATTACHMENT ? framebuffer->depth : framebuffer->color) = texture;
        g.dirty |= kDirtyTarget;
    }
}

GLenum APIENTRY CheckFramebufferStatus(GLenum) {
    const Framebuffer* framebuffer = g.framebuffers.find(g.framebuffer);
    const Texture* color = framebuffer ? g.textures.find(framebuffer->color) : nullptr;
    const Texture* depth = framebuffer && framebuffer->depth ? g.textures.find(framebuffer->depth) : nullptr;
    const bool complete = color && color->ready && (!framebuffer->depth || (depth && depth->ready));
    return complete || g.framebuffer == 0 ? GL_FRAMEBUFFER_COMPLETE : GL_FRAMEBUFFER_UNSUPPORTED;
}

void APIENTRY ReadPixels(GLint x, GLint y, GLsizei width, GLsizei height, GLenum, GLenum, void* pixels) {
    const Framebuffer* framebuffer = g.framebuffers.find(g.framebuffer);
    Texture* color = framebuffer ? g.textures.find(framebuffer->color) : nullptr;
    const uint32_t bytes = static_cast<uint32_t>(width) * static_cast<uint32_t>(height) * 4;
    Buffer* buffer = g.buffers.find(g.pack_buffer);
    Memory memory;
    DkGpuAddr to = 0;
    if (buffer) {
        if (!have_memory(*buffer)) {
            return;
        }
        // Nothing of an earlier use may come out of the processor's cache afterwards and overwrite the new picture.
        dkMemBlockFlushCpuCache(buffer->memory.block, 0, bytes);
        to = buffer->slice.gpu + reinterpret_cast<uintptr_t>(pixels);
    } else {
        memory = make_memory(bytes, DkMemBlockFlags_CpuCached | DkMemBlockFlags_GpuUncached, "a picture read back");
        to = memory.gpu;
    }
    if (color && color->ready && to != 0) {
        want_barrier(Barrier::kFull, 0);
        send_barrier();
        DkImageView view;
        dkImageViewDefaults(&view, &color->image);
        const DkImageRect rect = {static_cast<uint32_t>(x), static_cast<uint32_t>(y), 0, static_cast<uint32_t>(width), static_cast<uint32_t>(height), 1};
        const DkCopyBuf target = {to, 0, 0};
        dkCmdBufCopyImageToBuffer(g.commands, &view, &rect, &target, 0);
        want_barrier(Barrier::kFull, DkInvalidateFlags_L2Cache);
        send_barrier();
    }
    if (memory.block) {
        const uint64_t serial = g.open;
        submit();
        finished(serial, -1);
        dkMemBlockFlushCpuCache(memory.block, 0, bytes);
        std::memcpy(pixels, memory.cpu, bytes);
        destroy_memory(memory);
    }
}

// State.

template <typename T>
void change(T& value, T wanted, uint32_t dirty) {
    if (value != wanted) {
        value = wanted;
        g.dirty |= dirty;
    }
}

void switch_state(GLenum what, bool on) {
    switch (what) {
    case GL_BLEND: change(g.state.blend, on, kDirtyBlend); break;
    case GL_DEPTH_TEST: change(g.state.depth_test, on, kDirtyDepth); break;
    case GL_SCISSOR_TEST: change(g.state.scissor_test, on, kDirtyScissor); break;
    case GL_CULL_FACE: change(g.state.cull, on, kDirtyRasterizer); break;
    case GL_DEPTH_CLAMP: change(g.state.depth_clamp, on, kDirtyRasterizer); break;
    default: break;
    }
}

void APIENTRY Enable(GLenum what) { switch_state(what, true); }
void APIENTRY Disable(GLenum what) { switch_state(what, false); }
void APIENTRY DepthFunc(GLenum function) { change(g.state.depth_function, function, kDirtyDepth); }
void APIENTRY DepthMask(GLboolean write) { change(g.state.depth_write, write != 0, kDirtyDepth); }
void APIENTRY CullFace(GLenum face) { change(g.state.cull_face, face, kDirtyRasterizer); }

void APIENTRY BlendFuncSeparate(GLenum source, GLenum destination, GLenum source_alpha, GLenum destination_alpha) {
    change(g.state.factors[0], source, kDirtyBlend);
    change(g.state.factors[1], destination, kDirtyBlend);
    change(g.state.factors[2], source_alpha, kDirtyBlend);
    change(g.state.factors[3], destination_alpha, kDirtyBlend);
}

void APIENTRY BlendEquationSeparate(GLenum color, GLenum alpha) {
    change(g.state.equations[0], color, kDirtyBlend);
    change(g.state.equations[1], alpha, kDirtyBlend);
}

void APIENTRY ColorMask(GLboolean red, GLboolean green, GLboolean blue, GLboolean alpha) {
    change(g.state.color_mask, (red ? 1u : 0u) | (green ? 2u : 0u) | (blue ? 4u : 0u) | (alpha ? 8u : 0u), kDirtyMask);
}

void APIENTRY Viewport(GLint x, GLint y, GLsizei width, GLsizei height) {
    const GLint box[4] = {x, y, width, height};
    if (std::memcmp(box, g.state.viewport, sizeof box) != 0) {
        std::memcpy(g.state.viewport, box, sizeof box);
        g.dirty |= kDirtyViewport;
    }
}

void APIENTRY Scissor(GLint x, GLint y, GLsizei width, GLsizei height) {
    const GLint box[4] = {x, y, width, height};
    if (std::memcmp(box, g.state.scissor, sizeof box) != 0) {
        std::memcpy(g.state.scissor, box, sizeof box);
        g.dirty |= kDirtyScissor;
    }
}

void APIENTRY ClipControl(GLenum, GLenum) {}

void APIENTRY ClearColor(GLfloat red, GLfloat green, GLfloat blue, GLfloat alpha) {
    const float color[4] = {red, green, blue, alpha};
    std::memcpy(g.state.clear_color, color, sizeof color);
}

void APIENTRY ClearDepthf(GLfloat depth) { g.state.clear_depth = depth; }

void APIENTRY Clear(GLbitfield what) {
    TargetSize size;
    if (!bind_target(size)) {
        return;
    }
    send_barrier();
    if (g.dirty & kDirtyScissor) {
        send_scissor(size);
        g.dirty &= ~kDirtyScissor;
    }
    if ((what & GL_COLOR_BUFFER_BIT) && g.state.color_mask != 0) {
        dkCmdBufClearColor(g.commands, 0, g.state.color_mask, g.state.clear_color);
    }
    if ((what & GL_DEPTH_BUFFER_BIT) && g.state.depth_write && g.framebuffer != 0) {
        dkCmdBufClearDepthStencil(g.commands, true, g.state.clear_depth, 0, 0);
    }
    g.recorded = true;
    note_written();
}

// Vertices.

void APIENTRY GenVertexArrays(GLsizei count, GLuint* names) {
    for (GLsizei i = 0; i < count; i++) {
        names[i] = g.layouts.add();
    }
}

void APIENTRY BindVertexArray(GLuint layout) {
    if (g.layout != layout) {
        g.layout = layout;
        g.dirty |= kDirtyLayout;
    }
}

Attribute* attribute_at(GLuint index) {
    Layout* layout = g.layouts.find(g.layout);
    g.dirty |= kDirtyLayout;
    return layout && index < kAttributes ? &layout->attributes[index] : nullptr;
}

void APIENTRY EnableVertexAttribArray(GLuint index) {
    if (Attribute* attribute = attribute_at(index)) {
        attribute->enabled = true;
    }
}

void APIENTRY DisableVertexAttribArray(GLuint index) {
    if (Attribute* attribute = attribute_at(index)) {
        attribute->enabled = false;
    }
}

void point_attribute(GLuint index, GLint size, GLenum type, bool normalized, bool integer, GLsizei stride, const void* offset) {
    if (Attribute* attribute = attribute_at(index)) {
        attribute->size = size;
        attribute->type = type;
        attribute->normalized = normalized;
        attribute->integer = integer;
        attribute->stride = stride;
        attribute->buffer = g.array_buffer;
        attribute->offset = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(offset));
    }
}

void APIENTRY VertexAttribPointer(GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride, const void* offset) {
    point_attribute(index, size, type, normalized != 0, false, stride, offset);
}

void APIENTRY VertexAttribIPointer(GLuint index, GLint size, GLenum type, GLsizei stride, const void* offset) {
    point_attribute(index, size, type, false, true, stride, offset);
}

// The renderer only ever sets these to zero.
void APIENTRY VertexAttrib4f(GLuint index, GLfloat, GLfloat, GLfloat, GLfloat) {
    if (Attribute* attribute = attribute_at(index)) {
        attribute->integer = false;
    }
}

void APIENTRY VertexAttribI4ui(GLuint index, GLuint, GLuint, GLuint, GLuint) {
    if (Attribute* attribute = attribute_at(index)) {
        attribute->integer = true;
    }
}

void APIENTRY DrawArrays(GLenum, GLint first, GLsizei count) {
    if (prepare_draw()) {
        dkCmdBufDraw(g.commands, DkPrimitive_Triangles, static_cast<uint32_t>(count), 1, static_cast<uint32_t>(first), 0);
        finish_draw();
    }
}

void APIENTRY DrawElementsBaseVertex(GLenum, GLsizei count, GLenum, const void* offset, GLint base) {
    const Buffer* indices = g.buffers.find(g.index_buffer);
    if (!indices || !prepare_draw()) {
        return;
    }
    if (g.sent_indices != indices->slice.gpu) {
        g.sent_indices = indices->slice.gpu;
        dkCmdBufBindIdxBuffer(g.commands, DkIdxFormat_Uint16, g.sent_indices);
    }
    dkCmdBufDrawIndexed(g.commands, DkPrimitive_Triangles, static_cast<uint32_t>(count), 1, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(offset) / 2), base, 0);
    finish_draw();
}

// Shaders and programs.

GLuint APIENTRY CreateShader(GLenum type) {
    const uint32_t name = g.shaders.add();
    g.shaders.find(name)->vertex = type == GL_VERTEX_SHADER;
    return name;
}

void APIENTRY ShaderSource(GLuint name, GLsizei, const GLchar* const* text, const GLint*) {
    if (Shader* shader = g.shaders.find(name)) {
        shader->text = text[0];
    }
}

void APIENTRY CompileShader(GLuint name) {
    if (Shader* shader = g.shaders.find(name)) {
        shader->code = code_for(shader->vertex, shader->text);
    }
}

// A shader that is still being built counts as good. The program says how it went.
void APIENTRY GetShaderiv(GLuint name, GLenum, GLint* value) {
    const Shader* shader = g.shaders.find(name);
    *value = shader && shader->code ? GL_TRUE : GL_FALSE;
}

void APIENTRY GetShaderInfoLog(GLuint, GLsizei size, GLsizei*, GLchar* text) {
    if (size > 0) {
        text[0] = 0;
    }
}

void APIENTRY DeleteShader(GLuint name) { g.shaders.remove(name); }
GLuint APIENTRY CreateProgram() { return g.programs.add(); }

void APIENTRY AttachShader(GLuint name, GLuint shader_name) {
    Program* program = g.programs.find(name);
    const Shader* shader = g.shaders.find(shader_name);
    if (program && shader) {
        program->attached[shader->vertex ? 0 : 1] = shader->code;
    }
}

void APIENTRY LinkProgram(GLuint name) {
    if (Program* program = g.programs.find(name)) {
        for (int i = 0; i < 2; i++) {
            if (program->attached[i]) {
                program->stages[i] = make_stage(program->attached[i]);
            }
        }
    }
}

void APIENTRY GetProgramiv(GLuint name, GLenum what, GLint* value) {
    *value = GL_FALSE;
    const Program* program = g.programs.find(name);
    if (!program || what != GL_LINK_STATUS) {
        return;
    }
    *value = GL_TRUE;
    for (const auto& stage : program->stages) {
        if (stage && state_of(*stage->code, true) == Code::kFailed) {
            *value = GL_FALSE;
        }
    }
}

void APIENTRY GetProgramInfoLog(GLuint name, GLsizei size, GLsizei*, GLchar* text) {
    std::string log;
    if (const Program* program = g.programs.find(name)) {
        for (const auto& stage : program->stages) {
            if (stage) {
                log += stage->code->log;
            }
        }
    }
    std::snprintf(text, static_cast<size_t>(size), "%s", log.c_str());
}

void APIENTRY DeleteProgram(GLuint name) {
    if (Program* program = g.programs.find(name)) {
        for (int i = 0; i < 2; i++) {
            if (program->stages[i] && g.bound[i] == program->stages[i].get()) {
                g.bound[i] = nullptr;
                g.dirty |= kDirtyProgram;
            }
        }
        g.programs.remove(name);
    }
}

void APIENTRY UseProgram(GLuint program) {
    if (g.program != program) {
        g.program = program;
        g.dirty |= kDirtyProgram;
    }
}

// Places of constants: which stage they are in and which of its uniforms they are.
GLint APIENTRY GetUniformLocation(GLuint name, const GLchar* wanted) {
    if (const Program* program = g.programs.find(name)) {
        for (int i = 0; i < 2; i++) {
            if (!program->stages[i]) {
                continue;
            }
            const std::vector<Uniform>& uniforms = program->stages[i]->code->source.uniforms;
            for (size_t k = 0; k < uniforms.size(); k++) {
                if (uniforms[k].name == wanted) {
                    return static_cast<GLint>(i * 256 + static_cast<int>(k));
                }
            }
        }
    }
    return -1;
}

void set_uniform(GLuint name, GLint location, const void* values, uint32_t bytes) {
    Program* program = location < 0 ? nullptr : g.programs.find(name);
    Stage* stage = program && location < 512 ? program->stages[location / 256].get() : nullptr;
    if (stage && static_cast<size_t>(location % 256) < stage->code->source.uniforms.size()) {
        set_values(*stage, stage->code->source.uniforms[static_cast<size_t>(location % 256)], values, bytes);
    }
}

/// The program in use, or the one that ActiveShaderProgram() named for the pipeline in use.
uint32_t active_program() {
    if (g.program != 0) {
        return g.program;
    }
    const Pipeline* pipeline = g.pipelines.find(g.pipeline);
    return pipeline ? pipeline->active : 0;
}

void APIENTRY Uniform1i(GLint location, GLint value) { set_uniform(active_program(), location, &value, 4); }
void APIENTRY Uniform1f(GLint location, GLfloat value) { set_uniform(active_program(), location, &value, 4); }

void APIENTRY Uniform4f(GLint location, GLfloat x, GLfloat y, GLfloat z, GLfloat w) {
    const float values[4] = {x, y, z, w};
    set_uniform(active_program(), location, values, sizeof values);
}

void APIENTRY ProgramUniform4fv(GLuint program, GLint location, GLsizei count, const GLfloat* values) {
    set_uniform(program, location, values, static_cast<uint32_t>(count) * 16);
}

GLuint APIENTRY GetUniformBlockIndex(GLuint, const GLchar*) { return 0; }
void APIENTRY UniformBlockBinding(GLuint, GLuint, GLuint) {}
void APIENTRY ProgramParameteri(GLuint, GLenum, GLint) {}

void APIENTRY GenProgramPipelines(GLsizei count, GLuint* names) {
    for (GLsizei i = 0; i < count; i++) {
        names[i] = g.pipelines.add();
    }
}

void APIENTRY DeleteProgramPipelines(GLsizei count, const GLuint* names) {
    for (GLsizei i = 0; i < count; i++) {
        g.pipelines.remove(names[i]);
    }
}

void APIENTRY BindProgramPipeline(GLuint pipeline) {
    g.pipeline = pipeline;
    g.dirty |= kDirtyProgram;
}

void APIENTRY UseProgramStages(GLuint name, GLbitfield stages, GLuint program) {
    if (Pipeline* pipeline = g.pipelines.find(name)) {
        pipeline->programs[stages & GL_VERTEX_SHADER_BIT ? 0 : 1] = program;
        g.dirty |= kDirtyProgram;
    }
}

void APIENTRY ActiveShaderProgram(GLuint name, GLuint program) {
    if (Pipeline* pipeline = g.pipelines.find(name)) {
        pipeline->active = program;
    }
}

void APIENTRY ValidateProgramPipeline(GLuint) {}
void APIENTRY GetProgramPipelineiv(GLuint, GLenum, GLint* value) { *value = GL_TRUE; }

void APIENTRY GetProgramPipelineInfoLog(GLuint, GLsizei size, GLsizei*, GLchar* text) {
    if (size > 0) {
        text[0] = 0;
    }
}

// Waiting. A fence is the number of the submission it is part of.

GLsync APIENTRY FenceSync(GLenum, GLbitfield) { return reinterpret_cast<GLsync>(static_cast<uintptr_t>(g.recorded ? g.open : g.open - 1)); }
void APIENTRY DeleteSync(GLsync) {}

GLenum APIENTRY ClientWaitSync(GLsync sync, GLbitfield, GLuint64 timeout) {
    const uint64_t serial = reinterpret_cast<uintptr_t>(sync);
    if (serial >= g.open) {
        submit();
    }
    return finished(serial, timeout > 0x7FFFFFFFFFFFFFFFull ? -1 : static_cast<int64_t>(timeout)) ? GL_ALREADY_SIGNALED : GL_TIMEOUT_EXPIRED;
}

void APIENTRY Flush() { submit(); }

void APIENTRY Finish() {
    submit();
    dkQueueWaitIdle(g.queue);
}

// Times.

void APIENTRY GenQueries(GLsizei count, GLuint* names) {
    for (GLsizei i = 0; i < count; i++) {
        names[i] = g.next_query < kQueries ? g.next_query++ : 0;
    }
}

void APIENTRY QueryCounter(GLuint query, GLenum) {
    if (query != 0 && query < kQueries) {
        g.query_serials[query] = g.open;
        dkCmdBufReportCounter(g.commands, DkCounter_Timestamp, g.queries.gpu + query * 16);
        g.recorded = true;
    }
}

void APIENTRY GetQueryObjectuiv(GLuint query, GLenum, GLuint* value) { *value = query < kQueries && finished(g.query_serials[query], 0); }

void APIENTRY GetQueryObjectui64v(GLuint query, GLenum, GLuint64* value) {
    *value = 0;
    if (query < kQueries) {
        std::memcpy(value, g.queries.cpu + query * 16 + 8, sizeof *value);
    }
}

// Questions.

constexpr const char* kExtensions[] = {"GL_EXT_blend_func_extended", "GL_EXT_clip_control", "GL_EXT_buffer_storage", "GL_EXT_depth_clamp",
                                       "GL_EXT_texture_filter_anisotropic"};

GLenum APIENTRY GetError() { return GL_NO_ERROR; }

const GLubyte* APIENTRY GetString(GLenum name) {
    const char* text = name == GL_VENDOR ? "devkitPro" : name == GL_VERSION ? "OpenGL ES 3.2 calls on deko3d" : name == GL_RENDERER ? "deko3d" : "";
    return reinterpret_cast<const GLubyte*>(text);
}

const GLubyte* APIENTRY GetStringi(GLenum, GLuint index) { return reinterpret_cast<const GLubyte*>(index < std::size(kExtensions) ? kExtensions[index] : ""); }

void APIENTRY GetIntegerv(GLenum name, GLint* value) {
    switch (name) {
    case GL_NUM_EXTENSIONS: *value = static_cast<GLint>(std::size(kExtensions)); break;
    case GL_MAJOR_VERSION: *value = 3; break;
    case GL_MINOR_VERSION: *value = 2; break;
    case GL_MAX_TEXTURE_BUFFER_SIZE: *value = 1 << 27; break;
    case GL_MAX_VERTEX_ATTRIBS: *value = static_cast<GLint>(kAttributes); break;
    case GL_SCISSOR_BOX: std::memcpy(value, g.state.scissor, sizeof g.state.scissor); break;
    default: *value = 0; break;
    }
}

void APIENTRY GetFloatv(GLenum, GLfloat* value) { *value = 16.0f; }

struct Entry {
    const char* name;
    void* address;
};

#define WP_DEKO_ENTRY(name) {"gl" #name, reinterpret_cast<void*>(name)}
const Entry kFunctions[] = {
    WP_DEKO_ENTRY(ActiveTexture), WP_DEKO_ENTRY(ActiveShaderProgram), WP_DEKO_ENTRY(AttachShader), WP_DEKO_ENTRY(BindBuffer), WP_DEKO_ENTRY(BindBufferBase),
    WP_DEKO_ENTRY(BindBufferRange), WP_DEKO_ENTRY(BindFramebuffer), WP_DEKO_ENTRY(BindProgramPipeline), WP_DEKO_ENTRY(BindSampler), WP_DEKO_ENTRY(BindTexture),
    WP_DEKO_ENTRY(BindVertexArray), WP_DEKO_ENTRY(BlendEquationSeparate), WP_DEKO_ENTRY(BlendFuncSeparate), WP_DEKO_ENTRY(BufferData), WP_DEKO_ENTRY(BufferSubData),
    WP_DEKO_ENTRY(CheckFramebufferStatus), WP_DEKO_ENTRY(Clear), WP_DEKO_ENTRY(ClearColor), WP_DEKO_ENTRY(ClearDepthf), WP_DEKO_ENTRY(ClientWaitSync),
    WP_DEKO_ENTRY(ColorMask), WP_DEKO_ENTRY(CompileShader), WP_DEKO_ENTRY(CreateProgram), WP_DEKO_ENTRY(CreateShader), WP_DEKO_ENTRY(CullFace),
    WP_DEKO_ENTRY(DeleteBuffers), WP_DEKO_ENTRY(DeleteFramebuffers), WP_DEKO_ENTRY(DeleteProgram), WP_DEKO_ENTRY(DeleteProgramPipelines), WP_DEKO_ENTRY(DeleteSamplers),
    WP_DEKO_ENTRY(DeleteShader), WP_DEKO_ENTRY(DeleteSync), WP_DEKO_ENTRY(DeleteTextures), WP_DEKO_ENTRY(DepthFunc), WP_DEKO_ENTRY(DepthMask), WP_DEKO_ENTRY(Disable),
    WP_DEKO_ENTRY(DisableVertexAttribArray), WP_DEKO_ENTRY(DrawArrays), WP_DEKO_ENTRY(DrawElementsBaseVertex), WP_DEKO_ENTRY(Enable), WP_DEKO_ENTRY(EnableVertexAttribArray),
    WP_DEKO_ENTRY(FenceSync), WP_DEKO_ENTRY(Finish), WP_DEKO_ENTRY(Flush), WP_DEKO_ENTRY(FramebufferTexture2D), WP_DEKO_ENTRY(GenBuffers), WP_DEKO_ENTRY(GenFramebuffers),
    WP_DEKO_ENTRY(GenProgramPipelines), WP_DEKO_ENTRY(GenQueries), WP_DEKO_ENTRY(GenSamplers), WP_DEKO_ENTRY(GenTextures), WP_DEKO_ENTRY(GenVertexArrays),
    WP_DEKO_ENTRY(GenerateMipmap), WP_DEKO_ENTRY(GetError), WP_DEKO_ENTRY(GetFloatv), WP_DEKO_ENTRY(GetIntegerv), WP_DEKO_ENTRY(GetProgramInfoLog),
    WP_DEKO_ENTRY(GetProgramPipelineInfoLog), WP_DEKO_ENTRY(GetProgramPipelineiv), WP_DEKO_ENTRY(GetProgramiv), WP_DEKO_ENTRY(GetQueryObjectuiv),
    WP_DEKO_ENTRY(GetShaderInfoLog), WP_DEKO_ENTRY(GetShaderiv), WP_DEKO_ENTRY(GetString), WP_DEKO_ENTRY(GetStringi), WP_DEKO_ENTRY(GetUniformBlockIndex),
    WP_DEKO_ENTRY(GetUniformLocation), WP_DEKO_ENTRY(LinkProgram), WP_DEKO_ENTRY(MapBufferRange), WP_DEKO_ENTRY(PixelStorei), WP_DEKO_ENTRY(ProgramParameteri),
    WP_DEKO_ENTRY(ProgramUniform4fv), WP_DEKO_ENTRY(ReadPixels), WP_DEKO_ENTRY(SamplerParameterf), WP_DEKO_ENTRY(SamplerParameteri), WP_DEKO_ENTRY(Scissor),
    WP_DEKO_ENTRY(ShaderSource), WP_DEKO_ENTRY(TexBuffer), WP_DEKO_ENTRY(TexImage2D), WP_DEKO_ENTRY(TexParameteri), WP_DEKO_ENTRY(TexSubImage2D), WP_DEKO_ENTRY(Uniform1f),
    WP_DEKO_ENTRY(Uniform1i), WP_DEKO_ENTRY(Uniform4f), WP_DEKO_ENTRY(UniformBlockBinding), WP_DEKO_ENTRY(UnmapBuffer), WP_DEKO_ENTRY(UseProgram),
    WP_DEKO_ENTRY(UseProgramStages), WP_DEKO_ENTRY(ValidateProgramPipeline), WP_DEKO_ENTRY(VertexAttrib4f), WP_DEKO_ENTRY(VertexAttribI4ui),
    WP_DEKO_ENTRY(VertexAttribIPointer), WP_DEKO_ENTRY(VertexAttribPointer), WP_DEKO_ENTRY(Viewport),
    {"glBufferStorageEXT", reinterpret_cast<void*>(BufferStorage)}, {"glClipControlEXT", reinterpret_cast<void*>(ClipControl)},
    {"glQueryCounterEXT", reinterpret_cast<void*>(QueryCounter)}, {"glGetQueryObjectui64vEXT", reinterpret_cast<void*>(GetQueryObjectui64v)},
};
#undef WP_DEKO_ENTRY

void report(void*, const char* context, DkResult result, const char* message) {
    log::write("video", "deko3d: %s, result %d: %s", context ? context : "?", static_cast<int>(result), message ? message : "");
    WP_SWITCH_MARK("deko3d: %s, result %d: %s", context ? context : "?", static_cast<int>(result), message ? message : "");
    if (result != DkResult_Success) {
        log::flush();
    }
}

bool open_window() {
    NWindow* window = nwindowGetDefault();
    nwindowReleaseBuffers(window);
    nwindowSetDimensions(window, kWindowWidth, kWindowHeight);
    DkImageLayoutMaker maker;
    dkImageLayoutMakerDefaults(&maker, g.device);
    maker.flags = DkImageFlags_UsageRender | DkImageFlags_UsagePresent | DkImageFlags_HwCompression;
    maker.format = DkImageFormat_RGBA8_Unorm;
    maker.dimensions[0] = kWindowWidth;
    maker.dimensions[1] = kWindowHeight;
    DkImageLayout layout;
    dkImageLayoutInitialize(&layout, &maker);
    const uint32_t each = round_up(static_cast<uint32_t>(dkImageLayoutGetSize(&layout)), dkImageLayoutGetAlignment(&layout));
    g.window_memory = make_memory(each * kWindowImages, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image, "the screen");
    if (!g.window_memory.block) {
        return false;
    }
    const DkImage* images[kWindowImages];
    for (uint32_t i = 0; i < kWindowImages; i++) {
        dkImageInitialize(&g.window_images[i], &layout, g.window_memory.block, i * each);
        WP_DEKO_NOTE(4, dkImageGetGpuAddr(&g.window_images[i]), dkImageLayoutGetSize(&layout));
        images[i] = &g.window_images[i];
    }
    DkSwapchainMaker swapchain;
    dkSwapchainMakerDefaults(&swapchain, g.device, window, images, kWindowImages);
    g.swapchain = dkSwapchainCreate(&swapchain);
    if (g.swapchain) {
        dkSwapchainSetSwapInterval(g.swapchain, 1);
    }
    return g.swapchain != nullptr;
}

}

void* function(const char* name) {
    for (const Entry& entry : kFunctions) {
        if (std::strcmp(entry.name, name) == 0) {
            return entry.address;
        }
    }
    return nullptr;
}

void use_shader_file(const std::string& path) {
    size_t ready = 0;
#ifdef WP_DEKO_SHADERS
    ready = read_shaders(wp_deko_shaders, static_cast<size_t>(wp_deko_shaders_end - wp_deko_shaders));
#endif
    size_t built = 0;
    std::vector<uint8_t> bytes;
    if (std::FILE* file = std::fopen(path.c_str(), "rb")) {
        std::fseek(file, 0, SEEK_END);
        bytes.resize(static_cast<size_t>(std::max(0l, std::ftell(file))));
        std::fseek(file, 0, SEEK_SET);
        bytes.resize(std::fread(bytes.data(), 1, bytes.size(), file));
        std::fclose(file);
    }
    const size_t head = sizeof kShaderFile - 1;
    if (bytes.size() >= head && std::memcmp(bytes.data(), kShaderFile, head) == 0) {
        built = read_shaders(bytes.data(), bytes.size());
    } else if (std::FILE* file = std::fopen(path.c_str(), "wb")) {
        std::fwrite(kShaderFile, 1, head, file);
        std::fclose(file);
    }
    g_compiler.path = path;
    log::write("video", "deko3d: %zu shaders came with the program, %zu were built here before", ready, built);
}

bool program_done(uint32_t name) {
    const Program* program = g.programs.find(name);
    if (!program) {
        return true;
    }
    for (const auto& stage : program->stages) {
        if (stage && state_of(*stage->code, false) == Code::kWaiting) {
            return false;
        }
    }
    return true;
}

void reserve_levels(uint32_t name, uint32_t levels, bool generate) {
    if (Texture* texture = g.textures.find(name)) {
        texture->next_levels = levels;
        texture->generate = generate;
    }
}

void compress_target(uint32_t name) {
    if (Texture* texture = g.textures.find(name)) {
        texture->compress = true;
    }
}

Counts take_counts() {
    return std::exchange(g_counts, Counts{});
}

/// For the log: which memory an address belongs to, or belonged to, or what is next to it, and the textures made last.
std::string about_address(uint64_t address) {
    char text[200];
    std::string all;
    const KnownMemory* inside = nullptr;
    const KnownMemory* below = nullptr;
    const KnownMemory* above = nullptr;
    for (const KnownMemory& known : g_known) {
        if (address >= known.gpu && address < known.gpu + known.size) {
            inside = &known; // The last one made there.
        } else if (known.gpu + known.size <= address && (!below || known.gpu > below->gpu)) {
            below = &known;
        } else if (known.gpu > address && (!above || known.gpu < above->gpu)) {
            above = &known;
        }
    }
    auto add = [&](const char* where, const KnownMemory* known) {
        if (known) {
            std::snprintf(text, sizeof text, "%s %s, 0x%010llx with %u bytes, made at %llu, dropped at %llu; ", where, known->what, static_cast<unsigned long long>(known->gpu), known->size,
                          static_cast<unsigned long long>(known->made), static_cast<unsigned long long>(known->dropped));
            all += text;
        }
    };
    std::snprintf(text, sizeof text, "submission %llu, done %llu, %zu pieces of memory known; ", static_cast<unsigned long long>(g.open), static_cast<unsigned long long>(g.done), g_known.size());
    all += text;
    add("the address is in", inside);
    add("before it:", below);
    add("after it:", above);
    return all;
}

bool Window::open() {
    DkDeviceMaker device;
    dkDeviceMakerDefaults(&device);
    device.cbDebug = report;
    g.device = dkDeviceCreate(&device);
    if (!g.device) {
        failed_step_ = "create device";
        return false;
    }
    DkQueueMaker queue;
    dkQueueMakerDefaults(&queue, g.device);
    // With WP_DEKO_ZCULL=1 the chip rejects hidden pixels in whole tiles before they are worked out. Off until it is certain
    // that it had nothing to do with the stop of 0.4.
    const char* zcull = std::getenv("WP_DEKO_ZCULL");
    const bool with_zcull = zcull && *zcull == '1';
    queue.flags = DkQueueFlags_Graphics | (with_zcull ? DkQueueFlags_EnableZcull : DkQueueFlags_DisableZcull);
    log::write("video", "deko3d: hidden pixels are %s", with_zcull ? "skipped early (zcull)" : "not skipped early (no zcull)");
    queue.perWarpScratchMemorySize = kScratch;
    g.queue = dkQueueCreate(&queue);
    DkCmdBufMaker commands;
    dkCmdBufMakerDefaults(&commands, g.device);
    commands.cbAddMem = add_commands;
    g.commands = dkCmdBufCreate(&commands);
    if (!g.queue || !g.commands) {
        failed_step_ = "create queue";
        return false;
    }
    g.descriptors = make_memory(kImageSlots * sizeof(DkImageDescriptor) + kSamplerSlots * sizeof(DkSamplerDescriptor), kUncached, "descriptions of textures");
    g.code = make_memory(kCodeBytes, kUncached | DkMemBlockFlags_Code, "shaders");
    g.constants = make_memory(kConstantBytes, kUncached, "constants");
    g.zeros = make_memory(DK_MEMBLOCK_ALIGNMENT, kUncached, "zeros");
    g.queries = make_memory(kQueries * 16, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuUncached, "time stamps");
    if (!g.descriptors.cpu || !g.code.cpu || !g.constants.cpu || !g.zeros.cpu || !g.queries.cpu) {
        failed_step_ = "reserve memory";
        return false;
    }
    std::memset(g.descriptors.cpu, 0, g.descriptors.size);
    std::memset(g.zeros.cpu, 0, g.zeros.size);
    std::memset(g.queries.cpu, 0, g.queries.size);
    if (!open_window()) {
        failed_step_ = "create swapchain";
        return false;
    }
    begin_commands();
    dkCmdBufBindImageDescriptorSet(g.commands, g.descriptors.gpu, kImageSlots);
    dkCmdBufBindSamplerDescriptorSet(g.commands, g.descriptors.gpu + kImageSlots * sizeof(DkImageDescriptor), kSamplerSlots);
    DkMultisampleState samples;
    dkMultisampleStateDefaults(&samples);
    dkCmdBufBindMultisampleState(g.commands, &samples);
    // What a texture unit without a texture reads, in slot 0: black, as with OpenGL.
    Texture none;
    const uint32_t black = 0xFF000000u;
    make_image(none, 1, 1, false, false);
    fill_level(none, 0, 1, 1, &black);
    none.slot = 0;
    write_descriptor(none);
    Sampler plain;
    describe_sampler(plain);
    g.recorded = true;
    std::fill(std::begin(g.handles), std::end(g.handles), ~0u);
    return true;
}

bool Window::swap() {
    if (g.window_slot < 0) {
        return !g.broken;
    }
    submit();
    dkQueuePresentImage(g.queue, g.swapchain, g.window_slot);
    g.window_slot = -1;
    g.first_of_picture = true;
    g.dirty |= kDirtyTarget;
    check_queue();
    return !g.broken;
}

bool Window::size(int& width, int& height) {
    width = static_cast<int>(kWindowWidth);
    height = static_cast<int>(kWindowHeight);
    return true;
}

}
