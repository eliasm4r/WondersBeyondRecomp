#include "wp/native_movie.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>

#include <3ds.h>

#define PL_MPEG_IMPLEMENTATION
#include "pl_mpeg.h"

#include "wp/log.h"

namespace wp::native_movie {

namespace {

constexpr int kChannel = 1;
constexpr int kWaves = 8;
constexpr int64_t kIdleMs = 250;

std::mutex g_mutex;
std::vector<uint8_t> g_pixels;
Planes g_planes{};
uint32_t g_sequence = 0;
std::atomic<int64_t> g_stepped{0};
plm_t* g_plm = nullptr;
std::string g_name;
int64_t g_last = 0;
bool g_sound = false;
bool g_silent = false;
int16_t* g_samples = nullptr;
ndspWaveBuf g_waves[kWaves] = {};

int64_t now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void on_video(plm_t*, plm_frame_t* frame, void*) {
    const plm_plane_t* source[3] = {&frame->y, &frame->cb, &frame->cr};
    std::lock_guard<std::mutex> lock(g_mutex);
    size_t total = 0;
    for (const plm_plane_t* plane : source) {
        total += static_cast<size_t>(plane->width) * plane->height;
    }
    g_pixels.resize(total);
    uint8_t* out = g_pixels.data();
    for (int p = 0; p < 3; p++) {
        size_t size = static_cast<size_t>(source[p]->width) * source[p]->height;
        std::memcpy(out, source[p]->data, size);
        g_planes.data[p] = out;
        g_planes.width[p] = p ? frame->width / 2 : frame->width;
        g_planes.height[p] = p ? frame->height / 2 : frame->height;
        g_planes.stride[p] = source[p]->width;
        out += size;
    }
    g_sequence++;
}

void on_audio(plm_t*, plm_samples_t* samples, void*) {
    if (!g_sound) {
        return;
    }
    for (int i = 0; i < kWaves; i++) {
        ndspWaveBuf& wave = g_waves[i];
        if (wave.status != NDSP_WBUF_DONE && wave.status != NDSP_WBUF_FREE) {
            continue;
        }
        for (unsigned s = 0; s < samples->count * 2; s++) {
            wave.data_pcm16[s] = static_cast<int16_t>(std::clamp(samples->interleaved[s], -1.0f, 1.0f) * 32767.0f);
        }
        wave.nsamples = samples->count;
        DSP_FlushDataCache(wave.data_pcm16, samples->count * 2 * sizeof(int16_t));
        ndspChnWaveBufAdd(kChannel, &wave);
        return;
    }
}

void start_sound(int rate) {
    if (!g_samples) {
        if (R_FAILED(ndspInit())) {
            return;
        }
        g_samples = static_cast<int16_t*>(linearAlloc(kWaves * PLM_AUDIO_SAMPLES_PER_FRAME * 2 * sizeof(int16_t)));
        if (!g_samples) {
            return;
        }
        for (int i = 0; i < kWaves; i++) {
            g_waves[i].data_pcm16 = g_samples + i * PLM_AUDIO_SAMPLES_PER_FRAME * 2;
            g_waves[i].status = NDSP_WBUF_FREE;
        }
    }
    ndspChnWaveBufClear(kChannel);
    ndspChnReset(kChannel);
    ndspChnSetInterp(kChannel, NDSP_INTERP_LINEAR);
    ndspChnSetRate(kChannel, static_cast<float>(rate));
    ndspChnSetFormat(kChannel, NDSP_FORMAT_STEREO_PCM16);
    g_sound = true;
}

void stop_sound() {
    if (g_sound) {
        ndspChnWaveBufClear(kChannel);
        g_sound = false;
    }
}

void close() {
    if (g_plm) {
        plm_destroy(g_plm);
        g_plm = nullptr;
    }
    stop_sound();
}

void advance(int64_t now) {
    plm_decode(g_plm, std::min(0.1, (now - g_last) / 1000.0));
    g_last = now;
    g_stepped.store(now, std::memory_order_relaxed);
}

}

bool step(const std::string& name) {
    int64_t now = now_ms();
    if (name != g_name) {
        close();
        g_name = name;
        std::string path = "game/movies/" + name + ".mpg";
        g_plm = plm_create_with_filename(path.c_str());
        if (!g_plm) {
            log::write("movie", "no native copy at %s, the game decodes it", path.c_str());
            return false;
        }
        plm_set_video_decode_callback(g_plm, on_video, nullptr);
        plm_set_audio_decode_callback(g_plm, on_audio, nullptr);
        plm_set_loop(g_plm, 1);
        plm_set_audio_lead_time(g_plm, 0.1);
        log::write("movie", "native copy %s: %dx%d, %.2f fps, sound %d Hz", path.c_str(), plm_get_width(g_plm), plm_get_height(g_plm),
                   plm_get_framerate(g_plm), plm_get_samplerate(g_plm));
        g_last = 0;
    }
    if (!g_plm) {
        return false;
    }
    if (now - g_last > 1000 || g_silent) {
        g_silent = false;
        plm_set_audio_enabled(g_plm, 1);
        plm_rewind(g_plm);
        if (plm_get_num_audio_streams(g_plm) > 0) {
            start_sound(plm_get_samplerate(g_plm));
        }
        g_last = now;
    }
    advance(now);
    return true;
}

void step_silently() {
    if (!g_plm) {
        return;
    }
    if (!g_silent) {
        g_silent = true;
        stop_sound();
        plm_set_audio_enabled(g_plm, 0);
    }
    advance(now_ms());
}

bool active() {
    return g_sequence != 0 && now_ms() - g_stepped.load(std::memory_order_relaxed) < kIdleMs;
}

void newest(uint32_t& sequence, const std::function<void(const Planes&)>& use) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (sequence != g_sequence) {
        sequence = g_sequence;
        use(g_planes);
    }
}

}
