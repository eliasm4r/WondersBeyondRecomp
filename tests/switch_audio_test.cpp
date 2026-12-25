// The Switch sound output against a model of the console's audout service that plays in real time.
// g++ -std=c++20 -D__SWITCH__ -Itests/switch_audio_fake -Iengine/include tests/switch_audio_test.cpp tests/switch_audio_fake/stubs.cpp -lpthread
#include "../engine/src/audio/audio.cpp"

#include <random>

using namespace wp;

static int g_failures = 0;
static void expect(bool ok, const char* what) { std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what); g_failures += !ok; }

int main(int argc, char**) {
    using namespace std::chrono;
    if (argc > 1) {
        g_audout.open_result = 0x1234;
        audio::start_output();
        std::vector<int16_t> block(192 * 2, 100);
        for (int i = 0; i < 100; i++) { audio::push(block.data(), 96, 32000); std::this_thread::sleep_for(milliseconds(3)); }
        std::this_thread::sleep_for(milliseconds(300));
        std::lock_guard<std::mutex> hold(audio::g_queue_mutex);
        expect(audio::g_queue.size() < 6500, "without a sound output the queue does not grow forever");
        std::fflush(stdout);
        std::_Exit(g_failures != 0);
    }
    // A 440 Hz tone the way the game makes it: 3 ms at a time, but from a thread that is often busy for a while.
    std::mt19937 random(5);
    audio::start_output();
    auto start = steady_clock::now();
    uint64_t made = 0;
    double next_pause = 0.0;
    bool stalled = false;
    while (true) {
        double t = duration<double>(steady_clock::now() - start).count();
        if (t > 8.0) break;
        if (t > 4.0 && !stalled) {
            stalled = true;
            std::this_thread::sleep_for(milliseconds(400));
            made = static_cast<uint64_t>(duration<double>(steady_clock::now() - start).count() * 32000);
            { std::lock_guard<std::mutex> hold(g_audout.lock); g_audout.refuse = 3; }
            continue;
        }
        while (made < t * 32000) {
            int16_t block[192];
            for (int i = 0; i < 96; i++, made++) block[2 * i] = block[2 * i + 1] = static_cast<int16_t>(30000 * std::sin(2 * M_PI * 440 * made / 32000.0));
            audio::push(block, 96, 32000);
        }
        if (t > next_pause) { std::this_thread::sleep_for(milliseconds(random() % 34)); next_pause = t + 0.02; }
        std::this_thread::sleep_for(microseconds(500));
    }
    audio::stop_output();
    expect(!g_audout.started && g_audout.opened == 0, "closes the sound output when the program ends");
    expect(g_audout.wrong == 0, "blocks are aligned, queued once and left alone while they play");
    std::vector<int16_t>& r = g_audout.recording;
    size_t frames = r.size() / 2;
    std::printf("      %.2f s played, %d late blocks\n", frames / 48000.0, g_audout.late);
    expect(frames > 7.5 * 48000 && frames < 8.3 * 48000, "plays at the right speed");
    // A third of the game's level at the default volume, and a tone has no steps larger than its own slope.
    auto check = [&](double from, double to, const char* what) {
        int peak = 0, step = 0, crossings = 0;
        size_t a = from * 48000, b = std::min<size_t>(to * 48000, frames);
        for (size_t i = a + 1; i < b; i++) {
            peak = std::max<int>(peak, std::abs(r[2 * i]));
            // A PC that pauses this program makes a block late; the console gives the sound thread a high priority.
            bool late = std::find_if(g_audout.gaps.begin(), g_audout.gaps.end(), [i](size_t at) { return at + 1 >= i && at <= i + 1; }) != g_audout.gaps.end();
            step = std::max<int>(step, late ? 0 : std::abs(r[2 * i] - r[2 * i - 2]));
            crossings += (r[2 * i] >= 0) != (r[2 * i - 2] >= 0);
        }
        double hz = crossings / 2.0 / (to - from);
        std::printf("      peak %d, largest step %d, %.1f Hz\n", peak, step, hz);
        expect(peak > 9500 && peak < 10500 && step < 640 && std::abs(hz - 440) < 12, what);
    };
    check(0.5, 3.9, "clean tone although the game thread pauses up to 33 ms");
    check(5.0, 7.8, "clean tone again after a 0.4 s stall and refused blocks");
    std::fflush(stdout);
    std::_Exit(g_failures != 0);
}
