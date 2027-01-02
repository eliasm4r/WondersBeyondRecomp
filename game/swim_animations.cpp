#include "swim_animations.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

#include "wp/disc.h"
#include "wp/log.h"
#include "wp/settings.h"

namespace wp::game::swim {

namespace {

using Bytes = std::vector<uint8_t>;
using Matrix = std::array<double, 9>;
using Angles = std::array<double, 3>;

constexpr const char* kDonor = "Pokemon/Mijumaru.brres";
constexpr std::array<const char*, 3> kHeroes = {"Pokemon/Pikachu.brres", "Pokemon/Pokabu.brres", "Pokemon/Tsutarja.brres"};
constexpr std::array<const char*, 8> kAnimations = {"AquaSwim0", "AquaIdle0", "AquaDash0", "AquaIn0", "AquaBrake0", "AquaBrake1", "AquaJump1_1", "AquaJump1_2"};
constexpr const char* kBellySwimmer = "Pokemon/Pokabu.brres";
constexpr double kWaistLift = 0.15;
constexpr double kBellySink = 0.65;
constexpr double kPi = 3.141592653589793;
constexpr double kFixedSpread = 1e-4;
constexpr uint32_t kHeaderSize = 0x2c;
constexpr uint32_t kBoneRecord = 8 + 4 * 6;
constexpr uint32_t kChr0Version = 5;
constexpr uint32_t kBoneFlags = 1 | 1 << 3 | 1 << 4 | 1 << 11 | 7 << 13 | 1 << 23 | 3u << 27 | 1 << 24 | 3u << 30;
constexpr uint32_t kScaleOne = 1 << 3;
constexpr uint32_t kHasScale = 1 << 22;
constexpr int kFixedRotation = 16;
constexpr int kFixedTranslation = 19;

bool g_built = false;
std::map<std::string, uint32_t> g_lengths;

const std::map<std::string, std::string> kSources = {
    {"Origin", "Origin"}, {"Waist", "Waist"},      {"LThigh", "LThigh"},       {"LHips", "LThigh"},        {"RThigh", "RThigh"},
    {"RHips", "RThigh"},  {"LFoot", "LFoot"},      {"RFoot", "RFoot"},         {"LToe", "LToe"},           {"RToe", "RToe"},
    {"Spine1", "Spine"},  {"Spine01", "Spine"},    {"Spine2", "Neck"},         {"Neck", "Neck"},           {"Head", "Head"},
    {"LShoulder", "LShoulder"}, {"RShoulder", "RShoulder"}, {"LArm", "LArm"}, {"RArm", "RArm"},          {"LForeArm", "LForeArm"},
    {"RForeArm", "RForeArm"}, {"Tail1", "Tail1"}, {"Tail01", "Tail1"},      {"Tail2", "Tail2"},         {"Tail02", "Tail2"},
};

uint32_t u32(const Bytes& d, size_t at) {
    return static_cast<uint32_t>(d.at(at)) << 24 | static_cast<uint32_t>(d.at(at + 1)) << 16 | static_cast<uint32_t>(d.at(at + 2)) << 8 | d.at(at + 3);
}

int32_t s32(const Bytes& d, size_t at) {
    return static_cast<int32_t>(u32(d, at));
}

uint32_t u16(const Bytes& d, size_t at) {
    return static_cast<uint32_t>(d.at(at)) << 8 | d.at(at + 1);
}

int32_t s16(const Bytes& d, size_t at) {
    return static_cast<int16_t>(u16(d, at));
}

float f32(const Bytes& d, size_t at) {
    uint32_t bits = u32(d, at);
    float value;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}

void put32(Bytes& d, size_t at, uint32_t value) {
    d.at(at) = static_cast<uint8_t>(value >> 24);
    d.at(at + 1) = static_cast<uint8_t>(value >> 16);
    d.at(at + 2) = static_cast<uint8_t>(value >> 8);
    d.at(at + 3) = static_cast<uint8_t>(value);
}

void add32(Bytes& d, uint32_t value) {
    d.resize(d.size() + 4);
    put32(d, d.size() - 4, value);
}

void add16(Bytes& d, uint32_t value) {
    d.push_back(static_cast<uint8_t>(value >> 8));
    d.push_back(static_cast<uint8_t>(value));
}

void addf(Bytes& d, double value) {
    float single = static_cast<float>(value);
    uint32_t bits;
    std::memcpy(&bits, &single, sizeof bits);
    add32(d, bits);
}

std::string name_at(const Bytes& d, size_t at) {
    std::string name;
    while (d.at(at)) {
        name.push_back(static_cast<char>(d[at++]));
    }
    return name;
}

std::vector<std::pair<std::string, size_t>> entries(const Bytes& d, size_t group) {
    std::vector<std::pair<std::string, size_t>> out;
    uint32_t count = u32(d, group + 4);
    for (uint32_t i = 1; i <= count; i++) {
        size_t entry = group + 8 + i * 16;
        out.push_back({name_at(d, group + s32(d, entry + 8)), group + s32(d, entry + 12)});
    }
    return out;
}

size_t root_group(const Bytes& d) {
    return u16(d, 0xc) + 8;
}

std::vector<std::pair<std::string, size_t>> folder(const Bytes& d, const std::string& kind) {
    for (const auto& [name, at] : entries(d, root_group(d))) {
        if (name == kind) {
            return entries(d, at);
        }
    }
    throw std::runtime_error("missing " + kind);
}

size_t find(const std::vector<std::pair<std::string, size_t>>& list, const std::string& name) {
    for (const auto& [entry, at] : list) {
        if (entry == name) {
            return at;
        }
    }
    throw std::runtime_error("missing " + name);
}

struct Bone {
    std::string name;
    int parent;
    Angles rotation;
    Angles translation;
};

std::vector<Bone> skeleton(const Bytes& d) {
    size_t model = folder(d, "3DModels(NW4R)").at(0).second;
    uint32_t version = u32(d, model + 8);
    size_t group = model + s32(d, model + 0x10 + 4 * 1);
    if (version < 10) {
        throw std::runtime_error("old model");
    }
    std::vector<Bone> bones;
    std::map<std::string, int> index;
    for (const auto& [name, at] : entries(d, group)) {
        Bone bone{name, -1, {}, {}};
        for (int i = 0; i < 3; i++) {
            bone.rotation[i] = f32(d, at + 0x2c + 4 * i);
            bone.translation[i] = f32(d, at + 0x38 + 4 * i);
        }
        if (int32_t parent = s32(d, at + 0x5c)) {
            bone.parent = index.at(name_at(d, at + parent + s32(d, at + parent + 8)));
        }
        index[name] = static_cast<int>(bones.size());
        bones.push_back(bone);
    }
    return bones;
}

double hermite(double t, double p0, double p1, double t0, double t1, double span) {
    double t2 = t * t;
    double t3 = t2 * t;
    return (2 * t3 - 3 * t2 + 1) * p0 + (t3 - 2 * t2 + t) * t0 * span + (-2 * t3 + 3 * t2) * p1 + (t3 - t2) * t1 * span;
}

struct Key {
    double frame;
    double value;
    double tangent;
};

double evaluate(const std::vector<Key>& keys, double frame) {
    if (frame <= keys.front().frame) {
        return keys.front().value;
    }
    if (frame >= keys.back().frame) {
        return keys.back().value;
    }
    for (size_t i = 0; i + 1 < keys.size(); i++) {
        const Key& a = keys[i];
        const Key& b = keys[i + 1];
        if (a.frame <= frame && frame <= b.frame) {
            double span = b.frame - a.frame;
            return span == 0 ? b.value : hermite((frame - a.frame) / span, a.value, b.value, a.tangent, b.tangent, span);
        }
    }
    return keys.back().value;
}

std::vector<double> read_track(const Bytes& d, size_t at, uint32_t format, int frames) {
    std::vector<double> values(frames);
    std::vector<Key> keys;
    if (format == 1 || format == 2) {
        uint32_t count = u16(d, at);
        double step = f32(d, at + 8);
        double base = f32(d, at + 12);
        for (uint32_t i = 0; i < count; i++) {
            if (format == 1) {
                uint32_t word = u32(d, at + 16 + 4 * i);
                int32_t tangent = static_cast<int32_t>(word & 0xfff);
                if (tangent & 0x800) {
                    tangent -= 0x1000;
                }
                keys.push_back({static_cast<double>(word >> 24), base + step * ((word >> 12) & 0xfff), tangent / 32.0});
            } else {
                size_t key = at + 16 + 8 * i;
                keys.push_back({u16(d, key) / 32.0, base + step * u16(d, key + 2), s16(d, key + 4) / 256.0});
            }
        }
    } else if (format == 3) {
        uint32_t count = u16(d, at);
        for (uint32_t i = 0; i < count; i++) {
            size_t key = at + 8 + 12 * i;
            keys.push_back({f32(d, key), f32(d, key + 4), f32(d, key + 8)});
        }
    } else {
        for (int f = 0; f < frames; f++) {
            if (format == 4) {
                values[f] = f32(d, at + 4) + static_cast<double>(f32(d, at)) * d.at(at + 8 + f);
            } else if (format == 5) {
                values[f] = f32(d, at + 4) + static_cast<double>(f32(d, at)) * u16(d, at + 8 + 2 * f);
            } else if (format == 6) {
                values[f] = f32(d, at + 4 * f);
            } else if (format == 7) {
                values[f] = d.at(at + f) * 1.40625;
            } else {
                throw std::runtime_error("unknown track format");
            }
        }
        return values;
    }
    if (keys.empty()) {
        throw std::runtime_error("empty track");
    }
    for (int f = 0; f < frames; f++) {
        values[f] = evaluate(keys, f);
    }
    return values;
}

struct Motion {
    bool rotated = false;
    bool moved = false;
    double size = 1.0;
    std::array<std::vector<double>, 3> rotation;
    std::array<std::vector<double>, 3> translation;
};

struct Animation {
    uint32_t frames;
    uint32_t loop;
    uint32_t scaling;
    std::map<std::string, Motion> bones;
};

Animation read_animation(const Bytes& d, size_t chr) {
    Animation animation{u16(d, chr + 0x20), u32(d, chr + 0x24), u32(d, chr + 0x28), {}};
    int frames = static_cast<int>(animation.frames) + 1;
    for (const auto& [name, bone] : entries(d, chr + s32(d, chr + 0x10))) {
        uint32_t flags = u32(d, bone + 4);
        size_t at = bone + 8;
        Motion motion;
        struct Part {
            int exists, format_bit, format_mask, fixed_bit, isotropic_bit;
            std::array<std::vector<double>, 3>* out;
            bool* present;
        };
        std::array<std::vector<double>, 3> scale;
        bool scaled = false;
        const Part parts[] = {{22, 25, 3, 13, 4, &scale, &scaled},
                              {23, 27, 7, 16, 5, &motion.rotation, &motion.rotated},
                              {24, 30, 3, 19, 6, &motion.translation, &motion.moved}};
        for (const Part& part : parts) {
            if (!(flags >> part.exists & 1)) {
                continue;
            }
            uint32_t format = flags >> part.format_bit & part.format_mask;
            bool isotropic = flags >> part.isotropic_bit & 1;
            for (int axis = 0; axis < (isotropic ? 1 : 3); axis++) {
                if (flags >> (part.fixed_bit + axis) & 1) {
                    (*part.out)[axis] = std::vector<double>(frames, f32(d, at));
                } else {
                    (*part.out)[axis] = read_track(d, bone + s32(d, at), format, frames);
                }
                at += 4;
            }
            if (isotropic) {
                (*part.out)[1] = (*part.out)[0];
                (*part.out)[2] = (*part.out)[0];
            }
            *part.present = true;
        }
        if (scaled) {
            motion.size = scale[0][0];
        }
        animation.bones[name] = motion;
    }
    return animation;
}

Matrix multiply(const Matrix& a, const Matrix& b) {
    Matrix out{};
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++) {
            out[r * 3 + c] = a[r * 3] * b[c] + a[r * 3 + 1] * b[3 + c] + a[r * 3 + 2] * b[6 + c];
        }
    }
    return out;
}

Matrix transpose(const Matrix& m) {
    return {m[0], m[3], m[6], m[1], m[4], m[7], m[2], m[5], m[8]};
}

Matrix identity() {
    return {1, 0, 0, 0, 1, 0, 0, 0, 1};
}

Matrix rotation(const Angles& degrees) {
    double x = degrees[0] * (kPi / 180.0);
    double y = degrees[1] * (kPi / 180.0);
    double z = degrees[2] * (kPi / 180.0);
    Matrix rx = {1, 0, 0, 0, std::cos(x), -std::sin(x), 0, std::sin(x), std::cos(x)};
    Matrix ry = {std::cos(y), 0, std::sin(y), 0, 1, 0, -std::sin(y), 0, std::cos(y)};
    Matrix rz = {std::cos(z), -std::sin(z), 0, std::sin(z), std::cos(z), 0, 0, 0, 1};
    return multiply(multiply(rz, ry), rx);
}

Angles angles(const Matrix& m) {
    double sy = std::clamp(-m[6], -1.0, 1.0);
    double y = std::asin(sy);
    double x;
    double z;
    if (std::fabs(sy) < 0.9999) {
        x = std::atan2(m[7], m[8]);
        z = std::atan2(m[3], m[0]);
    } else {
        x = std::atan2(-m[5], m[4]);
        z = 0.0;
    }
    return {x * (180.0 / kPi), y * (180.0 / kPi), z * (180.0 / kPi)};
}

std::vector<Matrix> bind_world(const std::vector<Bone>& bones) {
    std::vector<Matrix> world;
    for (const Bone& bone : bones) {
        Matrix local = rotation(bone.rotation);
        world.push_back(bone.parent < 0 ? local : multiply(world[bone.parent], local));
    }
    return world;
}

int index_of(const std::vector<Bone>& bones, const std::string& name) {
    for (size_t i = 0; i < bones.size(); i++) {
        if (bones[i].name == name) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

struct Pose {
    std::vector<std::vector<Angles>> rotation;
    std::vector<std::vector<Angles>> translation;
};

const std::map<std::string, std::string> kOwnJumps = {{"AquaJump1_1", "Jump0_1"}, {"AquaJump1_2", "Jump0_2"}};

Pose own_pose(const std::vector<Bone>& hero, const Animation& animation) {
    int frames = static_cast<int>(animation.frames) + 1;
    Pose pose{std::vector<std::vector<Angles>>(hero.size()), std::vector<std::vector<Angles>>(hero.size())};
    for (size_t i = 0; i < hero.size(); i++) {
        auto found = animation.bones.find(hero[i].name);
        const Motion* motion = found == animation.bones.end() ? nullptr : &found->second;
        for (int f = 0; f < frames; f++) {
            Angles degrees = hero[i].rotation;
            Angles place = hero[i].translation;
            for (int axis = 0; axis < 3; axis++) {
                if (motion && motion->rotated) {
                    degrees[axis] = motion->rotation[axis][f];
                }
                if (motion && motion->moved) {
                    place[axis] = motion->translation[axis][f];
                }
            }
            pose.rotation[i].push_back(degrees);
            pose.translation[i].push_back(place);
        }
    }
    return pose;
}

Pose retarget(const std::vector<Bone>& donor, const std::vector<Bone>& hero, const Animation& animation, double lift, const Matrix& turn = identity(), double sink = 0.0) {
    std::vector<Matrix> donor_bind = bind_world(donor);
    std::vector<Matrix> hero_bind = bind_world(hero);
    int frames = static_cast<int>(animation.frames) + 1;
    Pose pose{std::vector<std::vector<Angles>>(hero.size()), std::vector<std::vector<Angles>>(hero.size())};
    int donor_waist = index_of(donor, "Waist");
    for (int f = 0; f < frames; f++) {
        std::vector<Matrix> donor_world;
        for (const Bone& bone : donor) {
            auto motion = animation.bones.find(bone.name);
            Angles degrees = bone.rotation;
            if (motion != animation.bones.end() && motion->second.rotated) {
                degrees = {motion->second.rotation[0][f], motion->second.rotation[1][f], motion->second.rotation[2][f]};
            }
            Matrix local = rotation(degrees);
            donor_world.push_back(bone.parent < 0 ? local : multiply(donor_world[bone.parent], local));
        }
        std::vector<Matrix> hero_world;
        for (size_t i = 0; i < hero.size(); i++) {
            const Bone& bone = hero[i];
            auto source = kSources.find(bone.name);
            int from = source == kSources.end() ? -1 : index_of(donor, source->second);
            Matrix parent = bone.parent < 0 ? identity() : hero_world[bone.parent];
            Matrix world = from < 0 ? multiply(parent, rotation(bone.rotation))
                                    : multiply(multiply(donor_world[from], transpose(donor_bind[from])), hero_bind[i]);
            if (from >= 0 && bone.name != "Origin") {
                world = multiply(turn, world);
            }
            hero_world.push_back(world);
            Angles degrees = angles(multiply(transpose(parent), world));
            if (!pose.rotation[i].empty()) {
                const Angles& previous = pose.rotation[i].back();
                for (int axis = 0; axis < 3; axis++) {
                    degrees[axis] += 360.0 * std::nearbyint((previous[axis] - degrees[axis]) / 360.0);
                }
            }
            pose.rotation[i].push_back(degrees);
            Angles place = bone.translation;
            const Motion* motion = nullptr;
            if (from >= 0) {
                auto found = animation.bones.find(donor[from].name);
                motion = found == animation.bones.end() ? nullptr : &found->second;
            }
            if (motion && motion->moved && bone.name == "Origin") {
                place = {motion->translation[0][f], motion->translation[1][f], motion->translation[2][f]};
            }
            if (motion && motion->moved && bone.name == "Waist") {
                for (int axis = 0; axis < 3; axis++) {
                    place[axis] += (motion->translation[axis][f] - donor[donor_waist].translation[axis]) * lift;
                }
                place[1] -= sink;
            }
            pose.translation[i].push_back(place);
        }
    }
    return pose;
}

Bytes hermite_track(const std::vector<double>& values, uint32_t frames) {
    Bytes data;
    size_t count = values.size();
    add16(data, static_cast<uint32_t>(count));
    add16(data, 0);
    addf(data, 1.0 / std::max<uint32_t>(1, frames - 1));
    for (size_t i = 0; i < count; i++) {
        size_t before = i ? i - 1 : 0;
        size_t after = std::min(count - 1, i + 1);
        double tangent = count > 1 ? (values[after] - values[before]) / static_cast<double>(after - before) : 0.0;
        addf(data, static_cast<double>(i));
        addf(data, values[i]);
        addf(data, tangent);
    }
    return data;
}

struct Node {
    uint32_t reference;
    uint32_t left;
    uint32_t right;
    std::string name;
};

uint32_t name_bit(const std::string& name, uint32_t reference) {
    uint32_t at = reference >> 3;
    return at < name.size() ? static_cast<uint8_t>(name[at]) >> (reference & 7) & 1 : 0;
}

std::vector<Node> build_group(const std::vector<std::string>& names) {
    std::vector<Node> nodes = {{0xffff, 0, 0, ""}};
    for (const std::string& name : names) {
        uint32_t added = static_cast<uint32_t>(nodes.size());
        uint32_t current = 0;
        uint32_t next = nodes[0].left;
        while (nodes[current].reference > nodes[next].reference) {
            current = next;
            next = name_bit(name, nodes[next].reference) ? nodes[next].right : nodes[next].left;
        }
        const std::string& other = nodes[next].name;
        uint32_t differ = 0;
        bool found = false;
        for (int at = static_cast<int>(std::max(name.size(), other.size())) - 1; at >= 0 && !found; at--) {
            for (int bit = 7; bit >= 0; bit--) {
                uint32_t reference = static_cast<uint32_t>(at * 8 + bit);
                if (name_bit(name, reference) != name_bit(other, reference)) {
                    differ = reference;
                    found = true;
                    break;
                }
            }
        }
        current = 0;
        next = nodes[0].left;
        while (nodes[current].reference > nodes[next].reference && nodes[next].reference > differ) {
            current = next;
            next = name_bit(name, nodes[next].reference) ? nodes[next].right : nodes[next].left;
        }
        nodes.push_back(name_bit(name, differ) ? Node{differ, next, added, name} : Node{differ, added, next, name});
        if (current == 0 || !name_bit(name, nodes[current].reference)) {
            nodes[current].left = added;
        } else {
            nodes[current].right = added;
        }
    }
    return nodes;
}

class Strings {
public:
    explicit Strings(Bytes& data) : data_(data) {}
    uint32_t at(const std::string& text) {
        auto known = places_.find(text);
        if (known != places_.end()) {
            return known->second;
        }
        Bytes needle;
        add32(needle, static_cast<uint32_t>(text.size()));
        needle.insert(needle.end(), text.begin(), text.end());
        needle.push_back(0);
        auto hit = std::search(data_.begin(), data_.end(), needle.begin(), needle.end());
        uint32_t place;
        if (hit != data_.end()) {
            place = static_cast<uint32_t>(hit - data_.begin()) + 4;
        } else {
            while (data_.size() % 4) {
                data_.push_back(0);
            }
            place = static_cast<uint32_t>(data_.size()) + 4;
            data_.insert(data_.end(), needle.begin(), needle.end());
        }
        places_[text] = place;
        return place;
    }

private:
    Bytes& data_;
    std::map<std::string, uint32_t> places_;
};

void add_group(Bytes& out, const std::vector<Node>& nodes, Strings& strings, uint32_t group, const std::vector<uint32_t>& places) {
    add32(out, static_cast<uint32_t>(8 + 16 * nodes.size()));
    add32(out, static_cast<uint32_t>(nodes.size() - 1));
    for (size_t i = 0; i < nodes.size(); i++) {
        add16(out, nodes[i].reference);
        add16(out, 0);
        add16(out, nodes[i].left);
        add16(out, nodes[i].right);
        add32(out, nodes[i].name.empty() ? 0 : strings.at(nodes[i].name) - group);
        add32(out, i ? places[i - 1] - group : 0);
    }
}

void align(Bytes& d, size_t to) {
    while (d.size() % to) {
        d.push_back(0);
    }
}

}

std::vector<uint8_t> with_swim_animations(const std::vector<uint8_t>& donor, const std::vector<uint8_t>& hero, bool belly) {
    std::vector<Bone> donor_bones = skeleton(donor);
    std::vector<Bone> hero_bones = skeleton(hero);
    int hero_waist = index_of(hero_bones, "Waist");
    int donor_waist = index_of(donor_bones, "Waist");
    if (hero_waist < 0 || donor_waist < 0) {
        throw std::runtime_error("no waist");
    }
    double lift = kWaistLift * hero_bones[hero_waist].translation[1] / donor_bones[donor_waist].translation[1];
    std::vector<std::string> order;
    for (const Bone& bone : hero_bones) {
        order.push_back(bone.name);
    }
    auto donor_animations = folder(donor, "AnmChr(NW4R)");
    Animation idle = read_animation(hero, find(folder(hero, "AnmChr(NW4R)"), "NorIdle0"));
    std::vector<std::pair<Animation, Pose>> made;
    auto hero_animations = folder(hero, "AnmChr(NW4R)");
    Matrix turn = identity();
    if (belly) {
        Animation swim = read_animation(donor, find(donor_animations, "AquaSwim0"));
        Pose back = retarget(donor_bones, hero_bones, swim, lift);
        Matrix waist = identity();
        for (int i = hero_waist; i >= 0; i = hero_bones[i].parent) {
            waist = multiply(rotation(back.rotation[i][0]), waist);
        }
        turn = multiply(bind_world(hero_bones)[hero_waist], transpose(waist));
    }
    double sink = belly ? kBellySink * hero_bones[hero_waist].translation[1] : 0.0;
    for (const char* name : kAnimations) {
        Animation animation = read_animation(donor, find(donor_animations, name));
        g_lengths[name] = animation.frames;
        if (belly && kOwnJumps.count(name)) {
            Animation own = read_animation(hero, find(hero_animations, kOwnJumps.at(name)));
            made.push_back({own, own_pose(hero_bones, own)});
        } else {
            made.push_back({animation, retarget(donor_bones, hero_bones, animation, lift, turn, sink)});
        }
    }
    Bytes d = hero;
    Strings strings(d);
    for (const char* name : kAnimations) {
        strings.at(name);
    }
    for (size_t a = 0; a < made.size(); a++) {
        for (const std::string& bone : order) {
            strings.at(bone);
        }
    }
    std::vector<uint32_t> starts;
    for (size_t a = 0; a < made.size(); a++) {
        const Animation& animation = made[a].first;
        const Pose& pose = made[a].second;
        uint32_t frames = animation.frames + 1;
        align(d, 0x20);
        uint32_t start = static_cast<uint32_t>(d.size());
        uint32_t count = static_cast<uint32_t>(order.size());
        uint32_t group_size = 8 + 16 * (count + 1);
        uint32_t bone_area = kHeaderSize + group_size;
        std::vector<double> sizes;
        std::vector<uint32_t> bone_places;
        uint32_t data_start = bone_area;
        for (const std::string& bone : order) {
            auto own = idle.bones.find(bone);
            sizes.push_back(own == idle.bones.end() ? 1.0 : own->second.size);
            bone_places.push_back(data_start);
            data_start += kBoneRecord + (std::fabs(sizes.back() - 1.0) > kFixedSpread ? 4 : 0);
        }
        Bytes records;
        Bytes tracks;
        for (uint32_t b = 0; b < count; b++) {
            uint32_t record = bone_places[b];
            uint32_t flags = kBoneFlags;
            Bytes fields;
            if (std::fabs(sizes[b] - 1.0) > kFixedSpread) {
                flags = (flags & ~kScaleOne) | kHasScale;
                addf(fields, sizes[b]);
            }
            const std::vector<Angles>* parts[] = {&pose.rotation[b], &pose.translation[b]};
            const int fixed_bits[] = {kFixedRotation, kFixedTranslation};
            for (int p = 0; p < 2; p++) {
                for (int axis = 0; axis < 3; axis++) {
                    std::vector<double> values;
                    for (const Angles& frame : *parts[p]) {
                        values.push_back(frame[axis]);
                    }
                    auto [low, high] = std::minmax_element(values.begin(), values.end());
                    if (*high - *low < kFixedSpread) {
                        flags |= 1u << (fixed_bits[p] + axis);
                        addf(fields, values[0]);
                    } else {
                        add32(fields, data_start + static_cast<uint32_t>(tracks.size()) - record);
                        Bytes track = hermite_track(values, frames);
                        tracks.insert(tracks.end(), track.begin(), track.end());
                        align(tracks, 4);
                    }
                }
            }
            add32(records, 0);
            add32(records, flags);
            records.insert(records.end(), fields.begin(), fields.end());
        }
        Bytes chr;
        chr.insert(chr.end(), {'C', 'H', 'R', '0'});
        add32(chr, kHeaderSize + group_size + static_cast<uint32_t>(records.size() + tracks.size()));
        add32(chr, kChr0Version);
        add32(chr, static_cast<uint32_t>(-static_cast<int32_t>(start)));
        add32(chr, kHeaderSize);
        add32(chr, 0);
        add32(chr, strings.at(kAnimations[a]) - start);
        add32(chr, 0);
        add16(chr, animation.frames);
        add16(chr, count);
        add32(chr, animation.loop);
        add32(chr, animation.scaling);
        std::vector<uint32_t> absolute;
        for (uint32_t place : bone_places) {
            absolute.push_back(start + place);
        }
        add_group(chr, build_group(order), strings, start + kHeaderSize, absolute);
        for (uint32_t b = 0; b < count; b++) {
            put32(records, bone_places[b] - bone_area, strings.at(order[b]) - (start + bone_places[b]));
        }
        chr.insert(chr.end(), records.begin(), records.end());
        chr.insert(chr.end(), tracks.begin(), tracks.end());
        d.insert(d.end(), chr.begin(), chr.end());
        starts.push_back(start);
    }
    size_t root = root_group(d);
    auto root_entries = entries(d, root);
    size_t slot = 0;
    while (root_entries.at(slot).first != "AnmChr(NW4R)") {
        slot++;
    }
    std::vector<std::string> names;
    std::vector<uint32_t> places;
    for (const auto& [name, at] : entries(d, root_entries[slot].second)) {
        names.push_back(name);
        places.push_back(static_cast<uint32_t>(at));
    }
    for (size_t a = 0; a < made.size(); a++) {
        names.push_back(kAnimations[a]);
        places.push_back(starts[a]);
    }
    align(d, 4);
    uint32_t group = static_cast<uint32_t>(d.size());
    std::vector<Node> nodes = build_group(names);
    std::vector<uint32_t> ordered;
    for (size_t i = 1; i < nodes.size(); i++) {
        ordered.push_back(places[std::find(names.begin(), names.end(), nodes[i].name) - names.begin()]);
    }
    Bytes table;
    add_group(table, nodes, strings, group, ordered);
    d.insert(d.end(), table.begin(), table.end());
    put32(d, root + 8 + (slot + 1) * 16 + 12, group - static_cast<uint32_t>(root));
    align(d, 0x20);
    put32(d, 8, static_cast<uint32_t>(d.size()));
    return d;
}

bool build() {
    static const settings::LiveFlag on("game.all_swim", "WP_ALL_SWIM");
    if (!on()) {
        return false;
    }
    try {
        Bytes donor;
        if (!disc::read_disc_file(kDonor, donor)) {
            return false;
        }
        for (const char* path : kHeroes) {
            Bytes hero;
            if (!disc::read_disc_file(path, hero)) {
                return false;
            }
            Bytes changed = with_swim_animations(donor, hero, std::string(path) == kBellySwimmer);
            if (!disc::replace(path, std::move(changed))) {
                return false;
            }
        }
    } catch (const std::exception& problem) {
        log::write("swim", "no swim animations: %s", problem.what());
        return false;
    }
    g_built = true;
    return true;
}

bool built() {
    return g_built;
}

uint32_t length(const std::string& name) {
    auto found = g_lengths.find(name);
    return found == g_lengths.end() ? 0 : found->second;
}

}
