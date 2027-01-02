#include "wp/auto_setup.h"

#include <algorithm>
#include <atomic>
#include <mutex>

#include "wp/achievements.h"
#include "wp/disc.h"
#include "wp/frame_pacing.h"
#include "wp/gx_render.h"
#include "wp/hint.h"
#include "wp/log.h"
#include "wp/settings.h"
#include "wp/ui_text.h"

namespace wp::auto_setup {

namespace {

#ifdef _WIN32
constexpr bool kFrameGeneration = true;
#else
constexpr bool kFrameGeneration = false;
#endif
constexpr int kSettleSeconds = 2;
constexpr int kMeasureSeconds = 2;
constexpr int kLongestWait = 60;
constexpr double kBusiestCard = 80.0;
constexpr double kBusiestWithImages = 92.0;

enum class Stage { Idle, Settings, Images };

std::mutex g_mutex;
std::atomic<bool> g_running{false};
Stage g_stage = Stage::Idle;
std::vector<Choice> g_choices;
std::vector<int> g_rates;
size_t g_tried = 0;
int g_seconds = 0;
int g_waited = 0;
double g_busy = 0.0;
double g_shown = 0.0;
double g_game = 0.0;
std::string g_kept[4];
// Set while a heavier picture shows whether a busy card still has strength left: the choice's own scale.
std::string g_scale_before;
constexpr const char* kTouched[4] = {"video.effects", "video.scale", "video.fps", "video.frame_gen"};

void apply(const Choice& choice) {
    settings::store("video.effects", std::to_string(choice.effects));
    settings::store("video.scale", std::to_string(choice.scale));
}

void apply_rate(int rate) {
    if (kFrameGeneration) {
        settings::store("video.frame_gen", rate <= 60 ? "0" : rate == pacing::highest_hz() ? "1" : std::to_string(rate));
    } else {
        settings::store("video.fps", std::to_string(rate));
    }
}

void begin_measure() {
    g_seconds = 0;
    g_busy = g_shown = g_game = 0.0;
}

void finish(const perf::Sample& sample) {
    g_stage = Stage::Idle;
    g_running = false;
    hint::clear_tip();
    int effects = settings::number("video.effects", nullptr);
    std::string text = ui::label("video.auto.done");
    if (gx::render::has_effects()) {
        text += std::string(" ") + ui::label("section.graphics") + " " + (effects == 0 ? ui::text().menu_off : ui::label(effects == 1 ? "menu.effects.normal" : "menu.effects.high")) + ",";
    }
    int rate = g_rates.empty() ? 60 : g_rates[std::min(g_tried, g_rates.size() - 1)];
    text += " " + std::to_string(sample.scale) + "x, " + std::to_string(rate) + " " + ui::label("video.auto.images");
    log::write("video", "automatic setting: effects %d, %dx, %d images a second", effects, sample.scale, rate);
    hint::player("", text, 0xFFFFFF, -1, false);
}

void cancel() {
    for (size_t i = 0; i < std::size(kTouched); i++) {
        settings::store(kTouched[i], g_kept[i]);
    }
    g_stage = Stage::Idle;
    g_running = false;
    hint::clear_tip();
    hint::player("", ui::label("video.auto.stopped"), 0xFFFFFF, -1, false);
}

}

std::vector<Choice> choices(bool effects, int automatic_scale) {
    std::vector<Choice> list;
    for (int level = effects ? 2 : 0; level >= 0; level--) {
        // High already takes one step less than the others.
        int top = std::max(level == 2 ? automatic_scale - 1 : automatic_scale, 1);
        list.push_back({level, 0});
        for (int scale = top - 1; scale >= (level > 0 ? std::max(top - 1, 2) : 1); scale--) {
            list.push_back({level, scale});
        }
    }
    return list;
}

bool held(const perf::Sample& sample, double rate) {
    return sample.game_fps >= 58.0 && sample.fps >= rate * 0.96;
}

bool smooth(const perf::Sample& sample, double rate) {
    return held(sample, rate) && sample.gpu_percent <= (rate > 60.0 ? kBusiestWithImages : kBusiestCard);
}

bool available() {
    return achievements::playing() && disc::current_field() != 0;
}

bool running() {
    return g_running;
}

void start() {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_stage != Stage::Idle || !available()) {
        return;
    }
    for (size_t i = 0; i < std::size(kTouched); i++) {
        g_kept[i] = settings::text(kTouched[i], nullptr);
    }
    settings::store("video.fps", "60");
    settings::store("video.frame_gen", "0");
    g_choices = choices(gx::render::has_effects(), gx::render::auto_scale());
    g_rates.clear();
    int screen = pacing::highest_hz();
    for (int rate : {screen, 165, 144, 120, 90}) {
        if (rate >= 90 && rate <= screen && (g_rates.empty() || rate < g_rates.back())) {
            g_rates.push_back(rate);
        }
    }
    g_rates.push_back(60);
    g_tried = 0;
    g_waited = 0;
    g_scale_before.clear();
    g_stage = Stage::Settings;
    g_running = true;
    begin_measure();
    apply(g_choices.front());
    hint::tip("video.auto.working", "", true);
}

// Called once a second with what that second gave.
void step(const perf::Sample& sample) {
    if (!g_running) {
        return;
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_stage == Stage::Idle) {
        return;
    }
    if (!available()) {
        cancel();
        return;
    }
    // The shaders of a level can take a while to get ready the first time.
    bool ready = g_stage != Stage::Settings || perf::effects_shown() == g_choices[g_tried].effects;
    if (!ready && g_waited++ < kLongestWait) {
        begin_measure();
        return;
    }
    if (++g_seconds <= kSettleSeconds) {
        return;
    }
    g_busy += sample.gpu_percent;
    g_shown += sample.fps;
    g_game += sample.game_fps;
    if (g_seconds < kSettleSeconds + kMeasureSeconds) {
        return;
    }
    perf::Sample shown = sample;
    perf::Sample mean = sample;
    mean.gpu_percent = g_busy / kMeasureSeconds;
    mean.fps = g_shown / kMeasureSeconds;
    mean.game_fps = g_game / kMeasureSeconds;
    double rate = g_stage == Stage::Settings ? 60.0 : g_rates[g_tried];
    bool good = ready && (g_scale_before.empty() ? smooth(mean, rate) : held(mean, rate));
    log::write("video", "automatic setting: effects %d, %dx, %.0f wanted: %.0f shown, %.0f in the game, card %.0f%%: %s", perf::effects_shown(), sample.scale, rate, mean.fps, mean.game_fps,
               mean.gpu_percent, good ? "smooth" : "too heavy");
    begin_measure();
    g_waited = 0;
    if (!g_scale_before.empty()) {
        settings::store("video.scale", g_scale_before);
        g_scale_before.clear();
        shown.scale--;
    } else if (!good && ready && held(mean, rate)) {
        // With little to do a card slows its clock down and looks busy.
        g_scale_before = settings::text("video.scale", nullptr);
        settings::store("video.scale", std::to_string(sample.scale + 1));
        return;
    }
    if (g_stage == Stage::Settings) {
        if (!good && g_tried + 1 < g_choices.size()) {
            apply(g_choices[++g_tried]);
            return;
        }
        g_tried = 0;
        if (g_rates.front() == 60) {
            finish(shown);
            return;
        }
        g_stage = Stage::Images;
        apply_rate(g_rates.front());
        return;
    }
    if (good || g_tried + 1 == g_rates.size()) {
        finish(shown);
        return;
    }
    apply_rate(g_rates[++g_tried]);
    if (g_rates[g_tried] == 60) {
        finish(shown);
    }
}

}
