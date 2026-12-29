// Host-side check of the Switch controller code against a model of libnx's pad API; this does not replace a hardware test.
// Also covers the settings upgrade, the save backup copy and the replacing rename of the Switch builds.
#include <switch.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cerrno>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <sys/stat.h>

#include "wp/control_names.h"
#include "wp/function_table.h"
#include "wp/game.h"
#include "wp/gamepad.h"
#include "wp/input.h"
#include "wp/modules.h"
#include "wp/padmap.h"
#include "wp/save_backup.h"
#include "wp/settings.h"

namespace wp {
const FunctionEntry g_function_table[1] = {};
const size_t g_function_count = 0;
const FunctionEntry g_resume_table[1] = {};
const size_t g_resume_count = 0;
const ModuleDescriptor* const g_module_table[1] = {nullptr};
const size_t g_module_count = 0;
const NameEntry g_name_table[1] = {};
const size_t g_name_count = 0;
namespace game {
const Description& description() {
    static const Description kDescription = {"Test", "Test", "test", "", "", "", "", true, "", ""};
    return kDescription;
}
HleFunction replacement(const char*) { return nullptr; }
HookFunction hook(const char*) { return nullptr; }
}
}

// The Switch file system: a rename never replaces, and permissions cannot be changed.
extern "C" int __real_rename(const char* from, const char* to);
extern "C" int __wrap_rename(const char* from, const char* to);
extern "C" int switch_like_rename(const char* from, const char* to) {
    struct stat info;
    if (stat(to, &info) == 0) {
        errno = EEXIST;
        return -1;
    }
    return __real_rename(from, to);
}

FakePad g_fake[4];
static int g_failed = 0;
static int g_checked = 0;

static void expect(bool good, const std::string& what) {
    g_checked++;
    if (!good) {
        g_failed++;
        std::printf("WRONG: %s\n", what.c_str());
    }
}

static wp::gamepad::State poll(int slot, u32 style, u64 buttons, int lx = 0, int ly = 0, int rx = 0, int ry = 0) {
    g_fake[slot] = FakePad{style, buttons, {{lx, ly}, {rx, ry}}};
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    return wp::gamepad::poll(static_cast<uint32_t>(slot), true);
}

static std::string contents(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

int main(int, char** argv) {
    using namespace wp;
    namespace fs = std::filesystem;
    fs::path root = argv[1];
    fs::remove_all(root);
    fs::create_directories(root);

    // Settings written by the builds without controllers, with one button the player changed.
    std::ofstream(root / "settings.ini") << "[input]\nbindings_version=2\n[pad]\ntwo=south\none=east,west\nhome=guide\nb=north\n";
    settings::load((root / "settings.ini").string());
    input::upgrade_bindings();
    auto text = [](const char* key) { return settings::text(key, nullptr); };
    expect(text("pad.two") == "east" && text("pad.one") == "south,west" && text("pad.home") == "back+left_shoulder", "upgraded buttons " + text("pad.two") + " / " + text("pad.one") + " / " + text("pad.home"));
    expect(text("pad.b") == "north", "a changed button is kept");
    expect(contents(root / "settings.ini").find("two=east") != std::string::npos, "the settings file itself was replaced");
    expect(!fs::exists(root / "settings.ini.replaced") && !fs::exists(root / "settings.ini.tmp"), "no leftovers");
    settings::store("pad.two", "south");
    input::upgrade_bindings();
    expect(text("pad.two") == "south", "a later choice of the PC button stays");
    settings::store("pad.two", "east");
    settings::store("pad.b", "right_trigger");
    expect(input::gamepad_in_use() && gamepad::shown_family() == padmap::Family::Switch, "prompts start with controller buttons");
    expect(control_names::pad_binding(padmap::current_mapping()[3], padmap::Family::Switch) == "A", "button 2 is shown as A");

    using namespace input;
    constexpr u32 kPro = HidNpadStyleTag_NpadFullKey, kPair = HidNpadStyleTag_NpadJoyDual, kHandheld = HidNpadStyleTag_NpadHandheld;
    expect(!poll(0, 0, HidNpadButton_A).connected, "nothing connected");
    struct Case { u64 button; uint32_t wanted; const char* name; };
    const Case full[] = {
        {HidNpadButton_A, kButtonTwo, "A = 2"}, {HidNpadButton_B, kButtonOne, "B = 1"}, {HidNpadButton_Y, kButtonOne, "Y = 1"}, {HidNpadButton_X, kButtonA, "X = A"},
        {HidNpadButton_ZR, kButtonB, "ZR = B"}, {HidNpadButton_Plus, kButtonPlus, "+"}, {HidNpadButton_Minus, kButtonMinus, "-"}, {HidNpadButton_ZL, kMotionShake, "ZL = shake"},
        {HidNpadButton_L, kMotionShakeLeft, "L"}, {HidNpadButton_L | HidNpadButton_Minus, kButtonHome, "L and - = HOME"},
        {HidNpadButton_Up, kButtonRight, "up"}, {HidNpadButton_Down, kButtonLeft, "down"}, {HidNpadButton_Left, kButtonUp, "left"}, {HidNpadButton_Right, kButtonDown, "right"},
        {HidNpadButton_L | HidNpadButton_Up, kMotionSwingUp, "L and up = swing"}, {HidNpadButton_A | HidNpadButton_Right, kButtonTwo | kButtonDown, "A and right"},
    };
    for (u32 style : {kPro, kPair, kHandheld}) {
        for (const Case& c : full) {
            gamepad::State state = poll(0, style, c.button);
            char line[160];
            std::snprintf(line, sizeof line, "style %u, %s: got %x, wanted %x", style, c.name, state.buttons, c.wanted);
            expect(state.connected && state.buttons == c.wanted, line);
        }
        gamepad::State state = poll(0, style, HidNpadButton_R);
        expect((state.buttons & kButtonA) && (state.buttons & kMotionShakeRight), "R = A and shake right, as on PC");
        expect(poll(0, style, 0).buttons == 0, "nothing held");
    }
    struct Stick { int x, y; uint32_t wanted; float sx, sy; };
    const Stick sticks[] = {{0, 32767, kButtonRight, 0, -1}, {0, -32767, kButtonLeft, 0, 1}, {-32767, 0, kButtonUp, -1, 0}, {32767, 0, kButtonDown, 1, 0}, {9000, 9000, 0, .275f, -.275f}};
    for (const Stick& s : sticks) {
        gamepad::State state = poll(0, kPro, 0, s.x, s.y);
        expect(state.buttons == s.wanted && std::fabs(state.stick_x - s.sx) < .01f && std::fabs(state.stick_y - s.sy) < .01f, "left stick " + std::to_string(s.x) + "," + std::to_string(s.y));
    }

    // Single Joy-Con, rail up. In the player's view: right = right, and the button at the right is A.
    const Case left[] = {{HidNpadButton_Down, kButtonTwo, "left Joy-Con, right-hand button"}, {HidNpadButton_Left, kButtonOne, "lower"}, {HidNpadButton_Up, kButtonOne, "left-hand"},
                         {HidNpadButton_Right, kButtonA, "upper"}, {HidNpadButton_Minus, kButtonPlus, "- = pause"}, {HidNpadButton_ZL, kMotionShake, "ZL"}, {HidNpadButton_LeftSL, kMotionShakeLeft, "SL"}};
    const Case right[] = {{HidNpadButton_X, kButtonTwo, "right Joy-Con, right-hand button"}, {HidNpadButton_A, kButtonOne, "lower"}, {HidNpadButton_B, kButtonOne, "left-hand"},
                          {HidNpadButton_Y, kButtonA, "upper"}, {HidNpadButton_Plus, kButtonPlus, "+ = pause"}, {HidNpadButton_ZR, kMotionShake, "ZR"}, {HidNpadButton_RightSL, kMotionShakeLeft, "SL"}};
    for (const Case& c : left) {
        expect(poll(1, HidNpadStyleTag_NpadJoyLeft, c.button).buttons == c.wanted, std::string("left Joy-Con ") + c.name);
    }
    for (const Case& c : right) {
        expect(poll(2, HidNpadStyleTag_NpadJoyRight, c.button).buttons == c.wanted, std::string("right Joy-Con ") + c.name);
    }
    // Left Joy-Con turned a quarter to the left: pushing towards its old "down" is now "right". The right one turns the other way.
    expect(poll(1, HidNpadStyleTag_NpadJoyLeft, 0, 0, -32767).stick_x > .99f, "left Joy-Con stick right");
    expect(poll(1, HidNpadStyleTag_NpadJoyLeft, 0, 32767, 0).stick_y < -.99f, "left Joy-Con stick up");
    expect(poll(2, HidNpadStyleTag_NpadJoyRight, 0, 0, 0, 0, 32767).stick_x > .99f, "right Joy-Con stick right");
    expect(poll(2, HidNpadStyleTag_NpadJoyRight, 0, 0, 0, -32767, 0).stick_y < -.99f, "right Joy-Con stick up");
    expect(gamepad::connected(1) && gamepad::connected(2) && !gamepad::connected(3), "players 2 and 3 connected, 4 not");
    expect((input::sample(1).buttons & kMotionSideways) != 0, "player 2 holds the remote sideways");

    // Pointer: hold the left stick in, move with the right stick.
    poll(0, kPro, HidNpadButton_StickL);
    gamepad::State aim;
    for (int i = 0; i < 40; i++) {
        aim = poll(0, kPro, HidNpadButton_StickL, 0, 0, 32767, 0);
    }
    expect(aim.pointer_valid && aim.pointer_x > .2f && aim.pointer_x < .8f, "pointer moves right: " + std::to_string(aim.pointer_x));
    expect(!poll(0, kPro, 0).pointer_valid, "pointer off after release");
    poll(0, 0, 0);
    expect(!gamepad::connected(0) && gamepad::poll(0, true).buttons == 0, "disconnected controller releases everything");

    // Save backup, twice, with a changed save in between.
    fs::path relative = fs::path("title") / "00010000" / "53324c50";
    fs::path save = root / "nand" / relative / "data";
    fs::create_directories(save / "sub");
    std::string big(200000, 'x');
    big[131072] = 'y';
    std::ofstream(save / "GD0", std::ios::binary) << big;
    std::ofstream(save / "sub" / "empty", std::ios::binary);
    if (std::getenv("SAVE_FOLDER")) {
        fs::copy(std::getenv("SAVE_FOLDER"), save, fs::copy_options::recursive | fs::copy_options::overwrite_existing);
    }
    saves::Outcome outcome = saves::back_up(root / "nand", relative, root / "backups", 5, 1700000000);
    std::printf("backup: result %d, %s\n", static_cast<int>(outcome.result), outcome.message.c_str());
    if (outcome.result == saves::Result::Created) {
        expect(contents(outcome.backup / relative / "data" / "GD0") == contents(save / "GD0") && fs::exists(outcome.backup / relative / "data" / "sub" / "empty"), "backup matches the save");
    } else {
        expect(false, "backup created");
    }

    // Replacing rename.
    std::ofstream(root / "old") << "old";
    std::ofstream(root / "new") << "new";
    std::error_code error;
    fs::rename(root / "new", root / "old", error);
    expect(!error && contents(root / "old") == "new" && !fs::exists(root / "new") && !fs::exists(root / "old.replaced"), "rename replaces a file");
    fs::rename(root / "missing", root / "old", error);
    expect(error && contents(root / "old") == "new", "a failed rename leaves the target");
    std::printf("%d checks, %d wrong\n", g_checked, g_failed);
    return g_failed ? 1 : 0;
}
