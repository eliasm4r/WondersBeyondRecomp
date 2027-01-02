constexpr float kMaxStep = 0.5f;

bool close_enough(const std::array<float, 4>& a, const std::array<float, 4>& b) {
    if (std::isnan(a[0]) || std::isnan(b[0]) || a[3] <= 0.0f || b[3] <= 0.0f) {
        return true;
    }
    return std::fabs(b[0] / b[3] - a[0] / a[3]) <= kMaxStep && std::fabs(b[1] / b[3] - a[1] / a[3]) <= kMaxStep;
}

constexpr uint32_t kUnmatched = ~0u;
constexpr uint32_t kRejected = ~0u - 1;
constexpr uint32_t kByCamera = 0xFFFFFF00u;

constexpr double kStillScreen = 2e-3;

struct CameraMotion {
    uint32_t id = 0;
    bool claimed = false;
    bool known = false;
    float back[4][4] = {};
    size_t second = kMaxCameras;
    bool is_second = false;
    float reach = 0.0f;
    std::vector<std::array<float, 4>> from;
    std::vector<std::array<float, 4>> to;
};

CameraMotion g_cameras[kMaxCameras];

double g_time_pairing = 0.0;
double g_time_filling = 0.0;
double g_time_sending = 0.0;

std::vector<uint8_t> g_world_camera;
std::vector<uint8_t> g_world_moving;
std::vector<std::array<float, 2>> g_decal_shift;
double g_forward[kMaxCameras][4][4];

bool invert(const float (&in)[4][4], double (&out)[4][4]) {
    double m[4][8];
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            m[r][c] = in[r][c];
            m[r][4 + c] = r == c ? 1.0 : 0.0;
        }
    }
    for (int column = 0; column < 4; column++) {
        int pivot = column;
        for (int r = column + 1; r < 4; r++) {
            if (std::fabs(m[r][column]) > std::fabs(m[pivot][column])) {
                pivot = r;
            }
        }
        if (std::fabs(m[pivot][column]) < 1e-300) {
            return false;
        }
        std::swap(m[column], m[pivot]);
        double scale = 1.0 / m[column][column];
        for (double& value : m[column]) {
            value *= scale;
        }
        for (int r = 0; r < 4; r++) {
            if (r != column && m[r][column] != 0.0) {
                double factor = m[r][column];
                for (int c = 0; c < 8; c++) {
                    m[r][c] -= factor * m[column][c];
                }
            }
        }
    }
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            out[r][c] = m[r][4 + c];
        }
    }
    return true;
}

enum Stillness : uint8_t { kUntested, kStill, kMoved };

Stillness stillness(const std::array<float, 4>& a, const std::array<float, 4>& b, const CameraMotion& camera) {
    constexpr double kScreen = kStillScreen;
    constexpr double kDepth = 2e-5;
    if (std::isnan(a[0]) || std::isnan(b[0]) || a[3] <= 0.0f || b[3] <= 0.0f || std::fabs(b[0]) > 1.5f * b[3] || std::fabs(b[1]) > 1.5f * b[3]) {
        return kUntested;
    }
    double p[4];
    for (int r = 0; r < 4; r++) {
        p[r] = static_cast<double>(camera.back[r][0]) * b[0] + static_cast<double>(camera.back[r][1]) * b[1] + static_cast<double>(camera.back[r][2]) * b[2] +
               static_cast<double>(camera.back[r][3]) * b[3];
    }
    bool moved = p[3] <= 0.0 || std::fabs(p[0] / p[3] - a[0] / a[3]) > kScreen || std::fabs(p[1] / p[3] - a[1] / a[3]) > kScreen ||
                 std::fabs(p[2] / p[3] - a[2] / a[3]) > kDepth;
    return moved ? kMoved : kStill;
}

bool moves_in_world(const RecordedDraw& draw, const RecordedDraw& before, const CameraMotion& camera) {
    for (uint32_t i = 0; i < draw.positions; i++) {
        if (stillness(g_previous.positions[before.first_position + i], g_record.positions[draw.first_position + i], camera) == kMoved) {
            return true;
        }
    }
    return false;
}

using Row = std::array<float, 4>;

struct RunCamera {
    bool valid = false;
    float move[3][4] = {};
    bool known = false;
    uint32_t id = 0;
    uint32_t mover = 0;
    float back[4][4] = {};
};

RunCamera g_run_camera;

bool close_draw(const RecordedDraw& before, const RecordedDraw& draw) {
    uint32_t step = std::max(1u, draw.positions / 8);
    bool raw = true;
    for (uint32_t i = 0; i < draw.positions && raw; i += step) {
        raw = close_enough(g_previous.positions[before.first_position + i], g_record.positions[draw.first_position + i]);
    }
    if (raw || !g_run_camera.known || draw.camera != g_run_camera.id || before.camera != g_run_camera.id) {
        return raw;
    }
    for (uint32_t i = 0; i < draw.positions; i += step) {
        const std::array<float, 4>& b = g_record.positions[draw.first_position + i];
        std::array<float, 4> back = b;
        if (!std::isnan(b[0])) {
            for (int r = 0; r < 4; r++) {
                back[r] = g_run_camera.back[r][0] * b[0] + g_run_camera.back[r][1] * b[1] + g_run_camera.back[r][2] * b[2] + g_run_camera.back[r][3] * b[3];
            }
        }
        if (!close_enough(g_previous.positions[before.first_position + i], back)) {
            return false;
        }
    }
    return true;
}
bool g_run_cut = false;
std::array<std::string, 256> g_pair_notes;
bool g_pair_notes_wanted = false;
std::string g_copy_notes;

template <typename... Values>
void note_copy(const char* format, Values... values) {
    if (!g_pair_notes_wanted || g_copy_notes.size() > 4000) {
        return;
    }
    char part[200];
    std::snprintf(part, sizeof part, format, values...);
    g_copy_notes += part;
}
uint32_t g_run_counts[6] = {};
std::vector<Row> g_replay_rows;
std::vector<RunDraw> g_replay_draws;

enum MatrixChange : uint8_t { kSameMatrix, kNearMatrix, kOtherMatrix };

MatrixChange matrix_change(const Row* a, const Row* b) {
    float scale = 0.0f;
    float turn = 0.0f;
    float step = 0.0f;
    float length = 0.0f;
    bool same = true;
    bool turned = false;
    for (int i = 0; i < 3; i++) {
        float row_scale = 0.0f;
        float row_turn = 0.0f;
        for (int j = 0; j < 4; j++) {
            float x = a[i][j];
            float y = b[i][j];
            if (!std::isfinite(x) || !std::isfinite(y)) {
                return kOtherMatrix;
            }
            same = same && x == y;
            if (j == 3) {
                step += (y - x) * (y - x);
                length += y * y;
            } else {
                scale = std::max(scale, std::fabs(y));
                turn = std::max(turn, std::fabs(y - x));
                row_scale = std::max({row_scale, std::fabs(x), std::fabs(y)});
                row_turn = std::max(row_turn, std::fabs(y - x));
            }
        }
        turned = turned || row_turn > 0.5f * row_scale;
    }
    if (same) {
        return kSameMatrix;
    }
    return turned || turn > 0.3f * scale || std::sqrt(step) > 0.5f * std::sqrt(length) + 200.0f ? kOtherMatrix : kNearMatrix;
}

void lerp_rows(Row* out, const Row* a, const Row* b, uint32_t count, float t) {
    for (uint32_t i = 0; i < count; i++) {
        for (int j = 0; j < 4; j++) {
            float x = a[i][j];
            float y = b[i][j];
            if (x != y && std::isfinite(x) && std::isfinite(y)) {
                out[i][j] = x + (y - x) * t;
            }
        }
    }
}

void blend_matrix(Row* out, const Row* a, const Row* b, float t) {
    MatrixChange change = matrix_change(a, b);
    if (change == kNearMatrix) {
        lerp_rows(out, a, b, 3, t);
    } else if (change == kOtherMatrix && t < 0.5f) {
        std::copy(a, a + 3, out);
    }
}

constexpr float kFirstTexCoordSource = 5.0f;
constexpr float kLastTexCoordSource = 12.0f;
constexpr float kTextureJump = 0.05f;

bool texture_jumped(const Row* a, const Row* b) {
    for (int i = 0; i < 2; i++) {
        if (std::fabs(b[i][3] - a[i][3]) > kTextureJump) {
            return true;
        }
    }
    return false;
}

constexpr float kTextureSlide = 1e-4f;

bool texture_slid(const Row* a, const Row* b) {
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            if (a[i][j] != b[i][j]) {
                return false;
            }
        }
    }
    return std::fabs(b[0][3] - a[0][3]) > kTextureSlide || std::fabs(b[1][3] - a[1][3]) > kTextureSlide;
}

struct TextureScroll {
    uint64_t frame = 0;
    float now[2] = {};
    float before[2] = {};
};

std::unordered_map<uint64_t, TextureScroll> g_scrolls;

float unwrapped(float step) {
    return step - std::round(step);
}

bool scrolls_steadily(uint64_t key, const Row* a, const Row* b) {
    if (g_scrolls.size() > 8192) {
        g_scrolls.clear();
    }
    TextureScroll& scroll = g_scrolls[key];
    if (scroll.frame != g_frame) {
        for (int i = 0; i < 2; i++) {
            scroll.before[i] = scroll.frame + 1 == g_frame ? scroll.now[i] : NAN;
            scroll.now[i] = unwrapped(b[i][3] - a[i][3]);
        }
        scroll.frame = g_frame;
    }
    for (int i = 0; i < 2; i++) {
        if (!(std::fabs(scroll.now[i] - scroll.before[i]) < 2e-3f) || std::fabs(scroll.now[i]) >= 0.45f) {
            return false;
        }
    }
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            if (a[i][j] != b[i][j]) {
                return false;
            }
        }
    }
    return true;
}

void blend_texture_matrix(Row* out, const Row* a, const Row* b, float t, bool from_coordinates, uint64_t key) {
    bool steady = from_coordinates && scrolls_steadily(key, a, b);
    if (steady && texture_jumped(a, b)) {
        for (int i = 0; i < 2; i++) {
            out[i][3] = b[i][3] - unwrapped(b[i][3] - a[i][3]) * (1.0f - t);
        }
        return;
    }
    MatrixChange change = from_coordinates && (texture_jumped(a, b) || (!steady && texture_slid(a, b))) ? kOtherMatrix : matrix_change(a, b);
    if (change == kNearMatrix) {
        lerp_rows(out, a, b, 3, t);
    } else if (change == kOtherMatrix && t < 0.5f) {
        std::copy(a, a + 3, out);
    }
    g_run_counts[3] += change == kOtherMatrix;
}

bool same_shape(const RunDraw& before, const RunDraw& now, const Row* a, const Row* b) {
    if (before.rows != now.rows || a[1][2] != b[1][2] || a[1][3] != b[1][3] || a[3][3] != b[3][3] || (before.palette == kNoPalette) != (now.palette == kNoPalette)) {
        return false;
    }
    uint32_t setup = static_cast<uint32_t>(b[3][3]);
    uint32_t units = std::min(setup & 15u, 8u);
    bool lit = (setup & 32u) != 0;
    uint32_t light = kRunHeaderRows + kRunUnitRows * units;
    if (light + (lit ? kRunLightRows : 0) > now.rows) {
        return false;
    }
    for (uint32_t i = 0; i < units; i++) {
        if (a[kRunHeaderRows + kRunUnitRows * i] != b[kRunHeaderRows + kRunUnitRows * i]) {
            return false;
        }
    }
    return !lit || a[light] == b[light];
}

bool blend_turn(Row* out, const Row* a, const Row* b, float t);

bool turns_wanted() {
    static const settings::LiveFlag turns("video.between_turns", "WP_BETWEEN_TURNS");
    return turns();
}

void blend_run(Row* out, const Row* a, const Row* b, float t, uint64_t key, bool skinned, bool sure) {
    lerp_rows(out, a, b, 2, t);
    bool own = b[1][3] != 0.0f;
    if (own) {
        MatrixChange change = matrix_change(a + 4, b + 4);
        bool turn = turns_wanted() && change != kSameMatrix && (skinned || (change == kOtherMatrix && sure));
        if (!turn || !blend_turn(out + 4, a + 4, b + 4, t)) {
            blend_matrix(out + 4, a + 4, b + 4, t);
        }
    }
    uint32_t setup = static_cast<uint32_t>(b[3][3]);
    uint32_t units = std::min(setup & 15u, 8u);
    for (uint32_t i = 0; i < units; i++) {
        uint32_t at = kRunHeaderRows + kRunUnitRows * i;
        bool from_coordinates = b[at][0] >= kFirstTexCoordSource && b[at][0] <= kLastTexCoordSource;
        if (b[at][2] != 0.0f) {
            blend_texture_matrix(out + at + 1, a + at + 1, b + at + 1, t, from_coordinates, key * 31 + i * 2);
        }
        blend_texture_matrix(out + at + 4, a + at + 4, b + at + 4, t, from_coordinates, key * 31 + i * 2 + 1);
    }
    if (setup & 32u) {
        uint32_t light = kRunHeaderRows + kRunUnitRows * units;
        if (own) {
            lerp_rows(out + light + 5, a + light + 5, b + light + 5, 3, t);
        }
        for (uint32_t n = 0; n < 8; n++) {
            lerp_rows(out + light + 9 + n * 4, a + light + 9 + n * 4, b + light + 9 + n * 4, 3, t);
        }
    }
}

bool polar_split(const Row* m, float (&q)[4], float (&stretch)[3][3]) {
    double r[3][3];
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            r[i][j] = m[i][j];
            if (!std::isfinite(m[i][j])) {
                return false;
            }
        }
    }
    for (int round = 0; round < 30; round++) {
        double c[3][3];
        for (int i = 0; i < 3; i++) {
            for (int j = 0; j < 3; j++) {
                int i1 = (i + 1) % 3, i2 = (i + 2) % 3, j1 = (j + 1) % 3, j2 = (j + 2) % 3;
                c[i][j] = r[i1][j1] * r[i2][j2] - r[i1][j2] * r[i2][j1];
            }
        }
        double det = r[0][0] * c[0][0] + r[0][1] * c[0][1] + r[0][2] * c[0][2];
        if (!(det > 1e-12)) {
            return false;
        }
        double change = 0.0;
        for (int i = 0; i < 3; i++) {
            for (int j = 0; j < 3; j++) {
                double next = 0.5 * (r[i][j] + c[i][j] / det);
                change = std::max(change, std::fabs(next - r[i][j]));
                r[i][j] = next;
            }
        }
        if (change < 1e-7) {
            break;
        }
    }
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            stretch[i][j] = static_cast<float>(r[0][i] * m[0][j] + r[1][i] * m[1][j] + r[2][i] * m[2][j]);
        }
    }
    double w = std::sqrt(std::max(0.0, 1.0 + r[0][0] + r[1][1] + r[2][2])) / 2;
    double x = std::copysign(std::sqrt(std::max(0.0, 1.0 + r[0][0] - r[1][1] - r[2][2])) / 2, r[2][1] - r[1][2]);
    double y = std::copysign(std::sqrt(std::max(0.0, 1.0 - r[0][0] + r[1][1] - r[2][2])) / 2, r[0][2] - r[2][0]);
    double z = std::copysign(std::sqrt(std::max(0.0, 1.0 - r[0][0] - r[1][1] + r[2][2])) / 2, r[1][0] - r[0][1]);
    double length = std::sqrt(w * w + x * x + y * y + z * z);
    q[0] = static_cast<float>(w / length);
    q[1] = static_cast<float>(x / length);
    q[2] = static_cast<float>(y / length);
    q[3] = static_cast<float>(z / length);
    return true;
}

constexpr float kLargestBoneTurn = 1.6f;

struct TurnSplit {
    std::array<Row, 3> a{};
    std::array<Row, 3> b{};
    bool ok = false;
    float qa[4] = {};
    float qb[4] = {};
    float sa[3][3] = {};
    float sb[3][3] = {};
    float sign = 1.0f;
    float angle = 0.0f;
    float inverse_sin = 0.0f;
};

uint64_t rows_key(const Row* a, const Row* b) {
    uint64_t key = 1469598103934665603ull;
    for (const Row* rows : {a, b}) {
        for (int i = 0; i < 3; i++) {
            uint32_t bits[4];
            std::memcpy(bits, rows[i].data(), sizeof bits);
            for (uint32_t word : bits) {
                key = (key ^ word) * 1099511628211ull;
            }
        }
    }
    return key;
}

bool same_rows(const std::array<Row, 3>& kept, const Row* rows) {
    return std::memcmp(kept.data(), rows, sizeof kept) == 0;
}

const TurnSplit& turn_split(const Row* a, const Row* b) {
    static std::unordered_map<uint64_t, TurnSplit> splits;
    static uint64_t splits_frame = ~0ull;
    if (splits_frame != g_frame) {
        splits_frame = g_frame;
        splits.clear();
    }
    auto [found, added] = splits.try_emplace(rows_key(a, b));
    TurnSplit& split = found->second;
    if (!added && same_rows(split.a, a) && same_rows(split.b, b)) {
        return split;
    }
    split = TurnSplit{};
    std::memcpy(split.a.data(), a, sizeof split.a);
    std::memcpy(split.b.data(), b, sizeof split.b);
    if (!polar_split(a, split.qa, split.sa) || !polar_split(b, split.qb, split.sb)) {
        return split;
    }
    float step = 0.0f;
    float length = 0.0f;
    for (int i = 0; i < 3; i++) {
        step += (b[i][3] - a[i][3]) * (b[i][3] - a[i][3]);
        length += b[i][3] * b[i][3];
    }
    if (std::sqrt(step) > 0.5f * std::sqrt(length) + 200.0f) {
        return split;
    }
    float dot = split.qa[0] * split.qb[0] + split.qa[1] * split.qb[1] + split.qa[2] * split.qb[2] + split.qa[3] * split.qb[3];
    split.sign = dot < 0.0f ? -1.0f : 1.0f;
    split.angle = std::acos(std::min(1.0f, std::fabs(dot)));
    if (2 * split.angle > kLargestBoneTurn) {
        return split;
    }
    split.inverse_sin = split.angle > 1e-4f ? 1.0f / std::sin(split.angle) : 0.0f;
    split.ok = true;
    return split;
}

float small_sin(float x) {
    float x2 = x * x;
    return x * (1.0f - x2 / 6.0f * (1.0f - x2 / 20.0f * (1.0f - x2 / 42.0f * (1.0f - x2 / 72.0f))));
}

bool blend_turn(Row* out, const Row* a, const Row* b, float t) {
    const TurnSplit& split = turn_split(a, b);
    if (!split.ok) {
        return false;
    }
    float wa = 1.0f - t;
    float wb = t;
    if (split.angle > 1e-4f) {
        wa = small_sin((1.0f - t) * split.angle) * split.inverse_sin;
        wb = small_sin(t * split.angle) * split.inverse_sin;
    }
    float q[4];
    for (int i = 0; i < 4; i++) {
        q[i] = wa * split.qa[i] + wb * split.sign * split.qb[i];
    }
    float w = q[0], x = q[1], y = q[2], z = q[3];
    float r[3][3] = {{1 - 2 * (y * y + z * z), 2 * (x * y - w * z), 2 * (x * z + w * y)},
                     {2 * (x * y + w * z), 1 - 2 * (x * x + z * z), 2 * (y * z - w * x)},
                     {2 * (x * z - w * y), 2 * (y * z + w * x), 1 - 2 * (x * x + y * y)}};
    float stretch[3][3];
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            stretch[i][j] = split.sa[i][j] + (split.sb[i][j] - split.sa[i][j]) * t;
        }
    }
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            out[i][j] = r[i][0] * stretch[0][j] + r[i][1] * stretch[1][j] + r[i][2] * stretch[2][j];
        }
        out[i][3] = a[i][3] + (b[i][3] - a[i][3]) * t;
    }
    return true;
}

void blend_palette(Row* out, const Row* a, const Row* b, float t) {
    for (uint32_t m = 0; m + 3 <= 64; m += 3) {
        if (matrix_change(a + m, b + m) == kSameMatrix || !turns_wanted() || !blend_turn(out + m, a + m, b + m, t)) {
            blend_matrix(out + m, a + m, b + m, t);
        }
    }
    lerp_rows(out + kPaletteRows, a + kPaletteRows, b + kPaletteRows, kNormalRows, t);
}

bool run_perspective(const FrameRecord& record, const RecordedRun& run) {
    return record.rows[run.draw.row + 1][2] == 0.0f;
}

bool load_matrix(const Row* rows, float (&out)[3][4]) {
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 4; j++) {
            float value = rows[i][j];
            if (!std::isfinite(value) || std::fabs(value) > 1e7f) {
                return false;
            }
            out[i][j] = value;
        }
    }
    return true;
}

bool invert_affine(const float (&m)[3][4], float (&out)[3][4]) {
    float c[3][3];
    c[0][0] = m[1][1] * m[2][2] - m[1][2] * m[2][1];
    c[0][1] = m[0][2] * m[2][1] - m[0][1] * m[2][2];
    c[0][2] = m[0][1] * m[1][2] - m[0][2] * m[1][1];
    c[1][0] = m[1][2] * m[2][0] - m[1][0] * m[2][2];
    c[1][1] = m[0][0] * m[2][2] - m[0][2] * m[2][0];
    c[1][2] = m[0][2] * m[1][0] - m[0][0] * m[1][2];
    c[2][0] = m[1][0] * m[2][1] - m[1][1] * m[2][0];
    c[2][1] = m[0][1] * m[2][0] - m[0][0] * m[2][1];
    c[2][2] = m[0][0] * m[1][1] - m[0][1] * m[1][0];
    float det = m[0][0] * c[0][0] + m[0][1] * c[1][0] + m[0][2] * c[2][0];
    if (std::fabs(det) < 1e-12f) {
        return false;
    }
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            out[i][j] = c[i][j] / det;
        }
        out[i][3] = -(out[i][0] * m[0][3] + out[i][1] * m[1][3] + out[i][2] * m[2][3]);
    }
    return true;
}

bool close_motion(const float (&a)[3][4], const float (&b)[3][4]) {
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            if (std::fabs(a[i][j] - b[i][j]) > 0.02f) {
                return false;
            }
        }
        if (std::fabs(a[i][3] - b[i][3]) > 2.0f + 0.02f * std::fabs(b[i][3])) {
            return false;
        }
    }
    return true;
}

bool clip_matrix(const FrameRecord& record, const RecordedRun& run, float (&out)[4][4]) {
    const Row* h = &record.rows[run.draw.row];
    const Row* m = &record.rows[run.draw.matrix];
    double x[4] = {h[0][0], 0.0, 0.0, 0.0};
    double y[4] = {0.0, h[0][2], 0.0, 0.0};
    double z[4] = {0.0, 0.0, h[1][0], h[1][1]};
    double w[4] = {0.0, 0.0, 0.0, 0.0};
    if (h[1][2] != 0.0f) {
        x[3] = h[0][1];
        y[3] = h[0][3];
        w[3] = 1.0;
    } else {
        x[2] = h[0][1];
        y[2] = h[0][3];
        w[2] = -1.0;
    }
    double clip[4][4];
    for (int j = 0; j < 4; j++) {
        clip[0][j] = x[j] * h[2][0] + w[j] * h[2][1];
        clip[1][j] = y[j] * h[2][2] + w[j] * h[2][3];
        clip[2][j] = (w[j] * h[3][1] - z[j] * h[3][0]) / 16777215.0;
        clip[3][j] = w[j];
    }
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            double sum = c == 3 ? clip[r][3] : 0.0;
            for (int k = 0; k < 3; k++) {
                sum += clip[r][k] * m[k][c];
            }
            if (!std::isfinite(sum)) {
                return false;
            }
            out[r][c] = static_cast<float>(sum);
        }
    }
    return true;
}

void find_run_camera(const std::vector<uint32_t>& unique) {
    constexpr size_t kSamples = 48;
    static float moves[kSamples][3][4];
    static uint32_t sampled[kSamples];
    size_t total = 0;
    for (uint32_t before : unique) {
        total += before != kUnmatched;
    }
    size_t step = total / kSamples + 1;
    size_t count = 0;
    size_t seen = 0;
    for (size_t i = 0; i < unique.size() && count < kSamples; i++) {
        if (unique[i] == kUnmatched || seen++ % step != 0) {
            continue;
        }
        const RecordedRun& run = g_record.runs[i];
        const RecordedRun& before = g_previous.runs[unique[i]];
        float now[3][4];
        float then[3][4];
        float back[3][4];
        if (!run_perspective(g_record, run) || !run_perspective(g_previous, before) || !load_matrix(&g_record.rows[run.draw.matrix], now) ||
            !load_matrix(&g_previous.rows[before.draw.matrix], then) || !invert_affine(then, back)) {
            continue;
        }
        for (int r = 0; r < 3; r++) {
            for (int c = 0; c < 4; c++) {
                moves[count][r][c] = now[r][0] * back[0][c] + now[r][1] * back[1][c] + now[r][2] * back[2][c] + (c == 3 ? now[r][3] : 0.0f);
            }
        }
        sampled[count++] = static_cast<uint32_t>(i);
    }
    size_t best = 0;
    size_t best_votes = 0;
    for (size_t i = 0; i < count; i++) {
        size_t votes = 0;
        for (size_t k = 0; k < count; k++) {
            votes += close_motion(moves[i], moves[k]);
        }
        if (votes > best_votes) {
            best_votes = votes;
            best = i;
        }
    }
    g_run_camera.valid = best_votes >= 3 && best_votes * 3 >= count;
    g_run_camera.known = false;
    if (!g_run_camera.valid) {
        return;
    }
    std::memcpy(g_run_camera.move, moves[best], sizeof g_run_camera.move);
    const RecordedRun& run = g_record.runs[sampled[best]];
    g_run_camera.mover = run.draw.camera;
    const RecordedRun& before = g_previous.runs[unique[sampled[best]]];
    float now[4][4];
    float then[4][4];
    double inverse[4][4];
    if (run.draw.camera == before.draw.camera && clip_matrix(g_record, run, now) && clip_matrix(g_previous, before, then) && invert(now, inverse)) {
        g_run_camera.known = true;
        g_run_camera.id = run.draw.camera;
        for (int r = 0; r < 4; r++) {
            for (int c = 0; c < 4; c++) {
                double sum = 0.0;
                for (int k = 0; k < 4; k++) {
                    sum += then[r][k] * inverse[k][c];
                }
                g_run_camera.back[r][c] = static_cast<float>(sum);
                g_run_camera.known = g_run_camera.known && std::isfinite(sum);
            }
        }
    }
}

struct CameraTurn {
    bool ready = false;
    float inverse[3][4] = {};
    float axis[3] = {};
    float angle = 0.0f;
    float pivot[3] = {};
    float slide = 0.0f;
    float at = -1.0f;
    float now[3][4] = {};
};

CameraTurn g_turn;

void compose_affine(const float (&a)[3][4], const float (&b)[3][4], float (&out)[3][4]) {
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 4; c++) {
            out[r][c] = a[r][0] * b[0][c] + a[r][1] * b[1][c] + a[r][2] * b[2][c] + (c == 3 ? a[r][3] : 0.0f);
        }
    }
}

constexpr float kSmallestTurn = 0.1f;
constexpr float kTurnMiss = 0.01f;

const float (&turn_at(float t))[3][4];

void prepare_turn() {
    g_turn.ready = false;
    g_turn.at = -1.0f;
    if (!g_run_camera.valid) {
        return;
    }
    const float (&m)[3][4] = g_run_camera.move;
    for (int j = 0; j < 3; j++) {
        float length = std::sqrt(m[0][j] * m[0][j] + m[1][j] * m[1][j] + m[2][j] * m[2][j]);
        if (!std::isfinite(length) || std::fabs(length - 1.0f) > 0.02f) {
            return;
        }
    }
    if (!invert_affine(m, g_turn.inverse)) {
        return;
    }
    float x = m[2][1] - m[1][2];
    float y = m[0][2] - m[2][0];
    float z = m[1][0] - m[0][1];
    float sine = std::sqrt(x * x + y * y + z * z);
    float shift[3] = {m[0][3], m[1][3], m[2][3]};
    g_turn.angle = std::atan2(sine, m[0][0] + m[1][1] + m[2][2] - 1.0f);
    if (!std::isfinite(g_turn.angle) || g_turn.angle > 3.0f) {
        return;
    }
    if (g_turn.angle < kSmallestTurn) {
        return;
    }
    float u[3] = {x / sine, y / sine, z / sine};
    float slide = u[0] * shift[0] + u[1] * shift[1] + u[2] * shift[2];
    float flat[3] = {shift[0] - slide * u[0], shift[1] - slide * u[1], shift[2] - slide * u[2]};
    float cross[3] = {u[1] * flat[2] - u[2] * flat[1], u[2] * flat[0] - u[0] * flat[2], u[0] * flat[1] - u[1] * flat[0]};
    float cotangent = 1.0f / std::tan(g_turn.angle / 2.0f);
    for (int i = 0; i < 3; i++) {
        g_turn.axis[i] = u[i];
        g_turn.pivot[i] = 0.5f * (flat[i] + cotangent * cross[i]);
    }
    g_turn.slide = slide;
    g_turn.ready = std::isfinite(g_turn.pivot[0]) && std::isfinite(g_turn.pivot[1]) && std::isfinite(g_turn.pivot[2]);
    if (!g_turn.ready) {
        return;
    }
    const float (&whole)[3][4] = turn_at(1.0f);
    float reach = std::max(1.0f, std::sqrt(shift[0] * shift[0] + shift[1] * shift[1] + shift[2] * shift[2]));
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 4; c++) {
            float off = std::fabs(whole[r][c] - (r == c ? 1.0f : 0.0f));
            if (!(off <= (c == 3 ? kTurnMiss * reach : kTurnMiss))) {
                g_turn.ready = false;
            }
        }
    }
    g_turn.at = -1.0f;
}

const float (&turn_at(float t))[3][4] {
    if (t == g_turn.at) {
        return g_turn.now;
    }
    float moved[3][4];
    const float* u = g_turn.axis;
    float angle = g_turn.angle * t;
    float cosine = std::cos(angle);
    float sine = std::sin(angle);
    float rest = 1.0f - cosine;
    float r[3][3] = {{cosine + u[0] * u[0] * rest, u[0] * u[1] * rest - u[2] * sine, u[0] * u[2] * rest + u[1] * sine},
                     {u[1] * u[0] * rest + u[2] * sine, cosine + u[1] * u[1] * rest, u[1] * u[2] * rest - u[0] * sine},
                     {u[2] * u[0] * rest - u[1] * sine, u[2] * u[1] * rest + u[0] * sine, cosine + u[2] * u[2] * rest}};
    const float* c = g_turn.pivot;
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            moved[i][j] = r[i][j];
        }
        moved[i][3] = c[i] - (r[i][0] * c[0] + r[i][1] * c[1] + r[i][2] * c[2]) + t * g_turn.slide * u[i];
    }
    compose_affine(moved, g_turn.inverse, g_turn.now);
    g_turn.at = t;
    return g_turn.now;
}

constexpr uint32_t kLastPositionMatrix = 27;

void move_matrix(const float (&m)[3][4], Row* rows) {
    float a[3][4];
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 4; c++) {
            a[r][c] = rows[r][c];
        }
    }
    float out[3][4];
    compose_affine(m, a, out);
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 4; c++) {
            rows[r][c] = out[r][c];
        }
    }
}

void turn_normal(const float (&m)[3][4], float* n) {
    float out[9];
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            out[i * 3 + j] = m[i][0] * n[j] + m[i][1] * n[3 + j] + m[i][2] * n[6 + j];
        }
    }
    std::copy(out, out + 9, n);
}

void move_point(const float (&m)[3][4], float* x, float* y, float* z, bool direction) {
    float p[3] = {*x, *y, *z};
    float q[3];
    for (int i = 0; i < 3; i++) {
        q[i] = m[i][0] * p[0] + m[i][1] * p[1] + m[i][2] * p[2] + (direction ? 0.0f : m[i][3]);
    }
    *x = q[0];
    *y = q[1];
    *z = q[2];
}

void move_run(const float (&m)[3][4], Row* rows) {
    bool own = rows[1][3] != 0.0f;
    uint32_t setup = static_cast<uint32_t>(rows[3][3]);
    uint32_t units = std::min(setup & 15u, 8u);
    if (own) {
        move_matrix(m, rows + 4);
    }
    if ((setup & 32u) == 0) {
        return;
    }
    Row* light = rows + kRunHeaderRows + kRunUnitRows * units;
    if (own) {
        turn_normal(m, light[5].data());
    }
    for (uint32_t n = 0; n < 8; n++) {
        Row* at = light + 9 + n * 4;
        move_point(m, &at[1][2], &at[1][3], &at[2][0], false);
        move_point(m, &at[2][1], &at[2][2], &at[2][3], true);
    }
}

void move_palette(const float (&m)[3][4], Row* palette) {
    for (uint32_t row = 0; row <= kLastPositionMatrix; row += 3) {
        move_matrix(m, palette + row);
        turn_normal(m, palette[kPaletteRows].data() + row * 3);
    }
}

bool turn_scores(const RecordedRun& before, const RecordedRun& run, float& still, float& turned) {
    if (!g_turn.ready || before.draw.camera != g_run_camera.mover || run.draw.camera != g_run_camera.mover || !run_perspective(g_previous, before) ||
        !run_perspective(g_record, run)) {
        return false;
    }
    if ((run.draw.palette != kNoPalette && run.draw.matrix - run.draw.palette > kLastPositionMatrix) ||
        (before.draw.palette != kNoPalette && before.draw.matrix - before.draw.palette > kLastPositionMatrix)) {
        return false;
    }
    const Row* a = &g_previous.rows[before.draw.matrix];
    const Row* b = &g_record.rows[run.draw.matrix];
    const float (&m)[3][4] = g_run_camera.move;
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 4; c++) {
            float moved = m[r][0] * a[0][c] + m[r][1] * a[1][c] + m[r][2] * a[2][c] + (c == 3 ? m[r][3] : 0.0f);
            still += std::fabs(b[r][c] - a[r][c]);
            turned += std::fabs(b[r][c] - moved);
        }
    }
    return true;
}

bool turn_applies(const RecordedRun& before, const RecordedRun& run) {
    float still = 0.0f;
    float turned = 0.0f;
    return turn_scores(before, run, still, turned) && turned < still;
}

std::vector<uint8_t> g_run_turns;

constexpr float kSameObject = 0.15f;
constexpr float kOrderSlack = 0.05f;
constexpr float kTwinsApart = 0.1f;
constexpr float kOrderShare = 0.5f;

bool same_object(const RecordedRun& first, const RecordedRun& run) {
    if (first.draw.camera != run.draw.camera) {
        return false;
    }
    const Row* a = &g_record.rows[first.draw.matrix];
    const Row* b = &g_record.rows[run.draw.matrix];
    float dx = a[0][3] - b[0][3];
    float dy = a[1][3] - b[1][3];
    float dz = a[2][3] - b[2][3];
    float reach = kSameObject * std::max(std::fabs(a[2][3]), std::fabs(b[2][3]));
    return dx * dx + dy * dy + dz * dz <= reach * reach;
}

void decide_turns() {
    const std::vector<RecordedRun>& runs = g_record.runs;
    g_run_turns.assign(runs.size(), 0);
    if (!g_turn.ready) {
        return;
    }
    uint32_t explained = 0;
    uint32_t unexplained = 0;
    size_t start = 0;
    while (start < runs.size()) {
        size_t end = start + 1;
        while (end < runs.size() && same_object(runs[start], runs[end])) {
            end++;
        }
        float still = 0.0f;
        float turned = 0.0f;
        bool scored = false;
        for (size_t i = start; i < end; i++) {
            if (runs[i].match != kUnmatched && turn_scores(g_previous.runs[runs[i].match], runs[i], still, turned)) {
                scored = true;
            }
        }
        if (scored && turned < still) {
            explained++;
            for (size_t i = start; i < end; i++) {
                g_run_turns[i] = 1;
            }
        } else if (scored) {
            unexplained++;
        }
        start = end;
    }
    if (explained < 2 || explained <= unexplained) {
        std::fill(g_run_turns.begin(), g_run_turns.end(), 0);
    }
}

constexpr float kStillShare = 1e-4f;

bool turns_with_camera(size_t index, const RecordedRun& before, const RecordedRun& run) {
    float still = 0.0f;
    float turned = 0.0f;
    if (index >= g_run_turns.size() || !g_run_turns[index] || !turn_scores(before, run, still, turned)) {
        return false;
    }
    const Row* a = &g_previous.rows[before.draw.matrix];
    float size = 0.0f;
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 4; c++) {
            size += std::fabs(a[r][c]);
        }
    }
    return still > kStillShare * size;
}

bool run_rejected(const RecordedRun& before, const RecordedRun& run) {
    const Row* a = &g_previous.rows[before.draw.matrix];
    const Row* b = &g_record.rows[run.draw.matrix];
    if (!turn_applies(before, run)) {
        return matrix_change(a, b) == kOtherMatrix;
    }
    Row moved[3] = {a[0], a[1], a[2]};
    move_matrix(g_run_camera.move, moved);
    return matrix_change(moved, b) == kOtherMatrix;
}

constexpr float kFarthestStep = 0.1f;
constexpr float kTeleportStep = 0.75f;
constexpr uint32_t kMostCopies = 4;

constexpr uint32_t kShiftCopies = 16;
constexpr uint32_t kShiftGroups = 4;
constexpr uint32_t kOrderCopies = 64;
constexpr float kSameShift = 1e-3f;
constexpr float kStillCopy = 1e-5f;
constexpr float kOnShift = 2e-4f;
constexpr float kRunShiftShare = 0.25f;

bool screen_point(const std::array<float, 4>& p, float* out) {
    if (std::isnan(p[0]) || !(p[3] > 0.0f)) {
        return false;
    }
    out[0] = p[0] / p[3];
    out[1] = p[1] / p[3];
    return true;
}

template <typename NowOf, typename BeforeOf>
bool shared_shift(uint32_t now_count, NowOf now_at, uint32_t before_count, BeforeOf before_at, float tolerance, int axes, float (&shift)[3]) {
    float now[kShiftCopies][3];
    float before[kShiftCopies][3];
    uint32_t n = 0;
    uint32_t m = 0;
    for (uint32_t i = 0; i < now_count && n < kShiftCopies; i++) {
        n += now_at(i, now[n]);
    }
    for (uint32_t i = 0; i < before_count && m < kShiftCopies; i++) {
        m += before_at(i, before[m]);
    }
    if (n < 2 || m < 2) {
        return false;
    }
    uint32_t best = 0;
    for (uint32_t i = 0; i < n; i++) {
        for (uint32_t j = 0; j < m; j++) {
            float delta[3] = {};
            for (int a = 0; a < axes; a++) {
                delta[a] = now[i][a] - before[j][a];
            }
            uint32_t support = 0;
            for (uint32_t k = 0; k < n; k++) {
                for (uint32_t l = 0; l < m; l++) {
                    bool fits = true;
                    for (int a = 0; a < axes && fits; a++) {
                        fits = std::fabs(now[k][a] - before[l][a] - delta[a]) <= tolerance;
                    }
                    if (fits) {
                        support++;
                        break;
                    }
                }
            }
            if (support > best) {
                best = support;
                std::copy(delta, delta + 3, shift);
            }
        }
    }
    return best >= 2 && best * 2 > std::min(n, m);
}

std::vector<std::array<float, 3>> g_run_shift;
std::vector<uint8_t> g_run_sure;
constexpr float kSurePairShare = 0.5f;

float run_distance(const RecordedRun& before, const RecordedRun& run, bool with_camera = true) {
    const Row* a = &g_previous.rows[before.draw.matrix];
    const Row* b = &g_record.rows[run.draw.matrix];
    float distance = 0.0f;
    if (with_camera && g_run_camera.valid && run_perspective(g_previous, before) && run_perspective(g_record, run)) {
        for (int i = 0; i < 3; i++) {
            const float* r = g_run_camera.move[i];
            distance += std::fabs(r[0] * a[0][3] + r[1] * a[1][3] + r[2] * a[2][3] + r[3] - b[i][3]);
        }
    } else {
        size_t index = static_cast<size_t>(&run - g_record.runs.data());
        const float* shift = with_camera && index < g_run_shift.size() ? g_run_shift[index].data() : nullptr;
        for (int i = 0; i < 3; i++) {
            distance += std::fabs(b[i][3] - a[i][3] - (shift ? shift[i] : 0.0f));
        }
    }
    return std::isfinite(distance) ? distance : 1e30f;
}

bool same_object(const RecordedRun& before, const RecordedRun& run, float distance, float step) {
    if (!run_perspective(g_previous, before) || !run_perspective(g_record, run)) {
        return true;
    }
    const Row* b = &g_record.rows[run.draw.matrix];
    float away = std::sqrt(b[0][3] * b[0][3] + b[1][3] * b[1][3] + b[2][3] * b[2][3]);
    return distance <= step * away;
}

float copy_distance(const RecordedRun& before, const RecordedRun& run) {
    return std::min(run_distance(before, run), run_distance(before, run, false));
}

struct Twin {
    uint32_t now[2];
    uint32_t then[2];
};

constexpr float kTwinGroup = 0.2f;

float run_away(const RecordedRun& run) {
    const Row* b = &g_record.rows[run.draw.matrix];
    return std::sqrt(b[0][3] * b[0][3] + b[1][3] * b[1][3] + b[2][3] * b[2][3]);
}

float now_apart(const RecordedRun& x, const RecordedRun& y) {
    const Row* a = &g_record.rows[x.draw.matrix];
    const Row* b = &g_record.rows[y.draw.matrix];
    return std::fabs(a[0][3] - b[0][3]) + std::fabs(a[1][3] - b[1][3]) + std::fabs(a[2][3] - b[2][3]);
}

void pair_twins(const Twin* twins, size_t count, std::vector<RecordedRun>& runs, const std::vector<RecordedRun>& before, uint32_t& paired, uint32_t& rejected) {
    static std::vector<uint32_t> group;
    group.resize(count);
    for (size_t i = 0; i < count; i++) {
        group[i] = static_cast<uint32_t>(i);
    }
    auto root = [&](uint32_t k) {
        while (group[k] != k) {
            group[k] = group[group[k]];
            k = group[k];
        }
        return k;
    };
    for (size_t i = 0; i < count; i++) {
        float reach = kTwinGroup * run_away(runs[twins[i].now[0]]);
        for (size_t j = i + 1; j < count; j++) {
            bool touching = false;
            for (int a = 0; a < 2 && !touching; a++) {
                for (int b = 0; b < 2 && !touching; b++) {
                    touching = now_apart(runs[twins[i].now[a]], runs[twins[j].now[b]]) <= reach;
                }
            }
            if (touching && root(static_cast<uint32_t>(i)) != root(static_cast<uint32_t>(j))) {
                group[root(static_cast<uint32_t>(i))] = root(static_cast<uint32_t>(j));
            }
        }
    }
    static std::vector<float> straight;
    static std::vector<float> crossed;
    static std::vector<uint8_t> close;
    straight.assign(count, 0.0f);
    crossed.assign(count, 0.0f);
    close.assign(count, 1);
    for (size_t i = 0; i < count; i++) {
        const Twin& twin = twins[i];
        uint32_t r = root(static_cast<uint32_t>(i));
        float s = run_distance(before[twin.then[0]], runs[twin.now[0]]) + run_distance(before[twin.then[1]], runs[twin.now[1]]);
        float c = run_distance(before[twin.then[1]], runs[twin.now[0]]) + run_distance(before[twin.then[0]], runs[twin.now[1]]);
        float away = run_away(runs[twin.now[0]]);
        straight[r] += s;
        crossed[r] += c;
        float apart = now_apart(runs[twin.now[0]], runs[twin.now[1]]);
        bool twins_close = apart <= kTwinsApart * away && s - std::min(s, c) <= std::min(kOrderSlack * away * 2.0f, kOrderShare * apart);
        close[r] = close[r] && twins_close;
    }
    for (size_t i = 0; i < count; i++) {
        const Twin& twin = twins[i];
        uint32_t r = root(static_cast<uint32_t>(i));
        bool swap = !close[r] && crossed[r] < straight[r];
        if (crossed[r] < straight[r] || swap) {
            const Row* x = &g_record.rows[runs[twin.now[0]].draw.matrix];
            note_copy(" | twins %04x at %.1f %.1f %.1f apart %.1f straight %.1f crossed %.1f %s", static_cast<unsigned>(runs[twin.now[0]].draw.key & 0xFFFF), x[0][3], x[1][3], x[2][3],
                      now_apart(runs[twin.now[0]], runs[twin.now[1]]), straight[r], crossed[r], swap ? "swapped" : "kept");
        }
        for (int k = 0; k < 2; k++) {
            RecordedRun& run = runs[twin.now[k]];
            uint32_t then = twin.then[swap ? 1 - k : k];
            if (!same_object(before[then], run, copy_distance(before[then], run), kFarthestStep)) {
                g_run_counts[4]++;
                continue;
            }
            run.match = then;
            paired++;
            rejected += run_rejected(before[then], run);
        }
    }
}

void pair_runs() {
    auto started = std::chrono::steady_clock::now();
    std::vector<RecordedRun>& runs = g_record.runs;
    const std::vector<RecordedRun>& before = g_previous.runs;
    g_run_cut = false;
    g_run_camera.valid = false;
    g_run_camera.known = false;
    g_turn.ready = false;
    g_run_turns.clear();
    for (RecordedRun& run : runs) {
        run.match = kUnmatched;
    }
    if (runs.empty() || before.empty()) {
        return;
    }
    constexpr uint32_t kCandidates = 48;
    static std::vector<uint64_t> keys;
    static std::vector<uint32_t> head;
    static std::vector<uint32_t> next;
    static std::vector<uint32_t> unique;
    size_t size = 64;
    while (size < before.size() * 2) {
        size *= 2;
    }
    keys.assign(size, 0);
    head.assign(size, kUnmatched);
    next.assign(before.size(), kUnmatched);
    auto slot_of = [size](uint64_t key) {
        size_t slot = static_cast<size_t>(key ^ (key >> 29)) & (size - 1);
        while (keys[slot] != 0 && keys[slot] != key) {
            slot = (slot + 1) & (size - 1);
        }
        return slot;
    };
    for (size_t i = before.size(); i-- > 0;) {
        uint64_t key = before[i].draw.key;
        if (key == 0) {
            continue;
        }
        size_t slot = slot_of(key);
        keys[slot] = key;
        next[i] = head[slot];
        head[slot] = static_cast<uint32_t>(i);
    }
    static std::vector<uint32_t> first_copy;
    static std::vector<uint32_t> next_copy;
    first_copy = head;
    next_copy = next;
    unique.assign(runs.size(), kUnmatched);
    static std::vector<uint32_t> last;
    static std::vector<uint32_t> later;
    last.assign(size, kUnmatched);
    later.assign(runs.size(), kUnmatched);
    for (size_t i = runs.size(); i-- > 0;) {
        uint64_t key = runs[i].draw.key;
        size_t slot = key != 0 ? slot_of(key) : 0;
        if (key != 0 && keys[slot] == key) {
            later[i] = last[slot];
            last[slot] = static_cast<uint32_t>(i);
        }
    }
    for (size_t i = 0; i < runs.size(); i++) {
        uint64_t key = runs[i].draw.key;
        size_t slot = key != 0 ? slot_of(key) : 0;
        if (key != 0 && keys[slot] == key && head[slot] != kUnmatched && next[head[slot]] == kUnmatched) {
            unique[i] = head[slot];
        }
    }
    g_copy_notes.clear();
    find_run_camera(unique);
    prepare_turn();
    g_run_shift.assign(runs.size(), {0.0f, 0.0f, 0.0f});
    for (size_t i = 0; i < runs.size(); i++) {
        uint64_t key = runs[i].draw.key;
        size_t slot = key != 0 ? slot_of(key) : 0;
        if (key == 0 || keys[slot] != key || last[slot] != i || later[i] == kUnmatched || head[slot] == kUnmatched || next[head[slot]] == kUnmatched) {
            continue;
        }
        if (g_run_camera.valid && run_perspective(g_record, runs[i])) {
            continue;
        }
        uint32_t nows[kShiftCopies];
        uint32_t thens[kShiftCopies];
        uint32_t n = 0;
        uint32_t m = 0;
        for (uint32_t k = static_cast<uint32_t>(i); k != kUnmatched && n < kShiftCopies; k = later[k]) {
            nows[n++] = k;
        }
        for (uint32_t k = head[slot]; k != kUnmatched && m < kShiftCopies; k = next[k]) {
            thens[m++] = k;
        }
        float spacing = 1e30f;
        for (uint32_t a = 0; a < n; a++) {
            for (uint32_t b = a + 1; b < n; b++) {
                spacing = std::min(spacing, now_apart(runs[nows[a]], runs[nows[b]]));
            }
        }
        auto place = [](const FrameRecord& record, const RecordedRun& run, float (&out)[3]) {
            const Row* r = &record.rows[run.draw.matrix];
            for (int a = 0; a < 3; a++) {
                out[a] = r[a][3];
            }
            return std::isfinite(out[0]) && std::isfinite(out[1]) && std::isfinite(out[2]);
        };
        float found[3] = {};
        if (spacing > 0.0f && shared_shift(
                                  n, [&](uint32_t k, float (&out)[3]) { return place(g_record, runs[nows[k]], out); }, m,
                                  [&](uint32_t k, float (&out)[3]) { return place(g_previous, before[thens[k]], out); }, kRunShiftShare * spacing, 3, found)) {
            for (uint32_t k = 0; k < n; k++) {
                g_run_shift[nows[k]] = {found[0], found[1], found[2]};
            }
        }
    }
    uint32_t paired = 0;
    uint32_t rejected = 0;
    static std::vector<uint8_t> settled;
    settled.assign(runs.size(), 0);
    static std::vector<Twin> twins;
    twins.clear();
    for (size_t i = 0; i < runs.size(); i++) {
        uint64_t key = runs[i].draw.key;
        size_t slot = key != 0 ? slot_of(key) : 0;
        if (key == 0 || keys[slot] != key || last[slot] != i || later[i] == kUnmatched) {
            continue;
        }
        std::array<uint32_t, kMostCopies> now_copies{};
        std::array<uint32_t, kMostCopies> then_copies{};
        uint32_t count = 0;
        uint32_t then_count = 0;
        for (uint32_t k = static_cast<uint32_t>(i); k != kUnmatched && count <= kMostCopies; k = later[k]) {
            if (count < kMostCopies) {
                now_copies[count] = k;
            }
            count++;
        }
        for (uint32_t k = head[slot]; k != kUnmatched && then_count <= kMostCopies; k = next[k]) {
            if (then_count < kMostCopies) {
                then_copies[then_count] = k;
            }
            then_count++;
        }
        if (count != then_count || count > kMostCopies) {
            continue;
        }
        if (count == 2) {
            twins.push_back({{now_copies[0], now_copies[1]}, {then_copies[0], then_copies[1]}});
            settled[now_copies[0]] = 1;
            settled[now_copies[1]] = 1;
            head[slot] = kUnmatched;
            continue;
        }
        std::array<uint32_t, kMostCopies> order{};
        std::array<uint32_t, kMostCopies> best_order{};
        for (uint32_t k = 0; k < count; k++) {
            order[k] = k;
        }
        float best_total = -1.0f;
        float drawn_total = 0.0f;
        do {
            float total = 0.0f;
            for (uint32_t k = 0; k < count; k++) {
                total += run_distance(before[then_copies[order[k]]], runs[now_copies[k]]);
            }
            if (best_total < 0.0f) {
                drawn_total = total;
            }
            if (best_total < 0.0f || total < best_total) {
                best_total = total;
                best_order = order;
            }
        } while (std::next_permutation(order.begin(), order.begin() + count));
        const Row* first_rows = &g_record.rows[runs[now_copies[0]].draw.matrix];
        float away = std::sqrt(first_rows[0][3] * first_rows[0][3] + first_rows[1][3] * first_rows[1][3] + first_rows[2][3] * first_rows[2][3]);
        float apart = 1e30f;
        for (uint32_t a = 0; a < count; a++) {
            for (uint32_t b = a + 1; b < count; b++) {
                const Row* x = &g_record.rows[runs[now_copies[a]].draw.matrix];
                const Row* y = &g_record.rows[runs[now_copies[b]].draw.matrix];
                apart = std::min(apart, std::fabs(x[0][3] - y[0][3]) + std::fabs(x[1][3] - y[1][3]) + std::fabs(x[2][3] - y[2][3]));
            }
        }
        bool keep_order = apart <= kTwinsApart * away && drawn_total - best_total <= std::min(kOrderSlack * away * static_cast<float>(count), kOrderShare * apart);
        if (drawn_total > best_total) {
            note_copy(" | %u copies %04x apart %.1f drawn %.1f best %.1f %s", count, static_cast<unsigned>(key & 0xFFFF), apart, drawn_total, best_total, keep_order ? "kept" : "reordered");
        }
        if (keep_order) {
            for (uint32_t k = 0; k < count; k++) {
                best_order[k] = k;
            }
        }
        for (uint32_t k = 0; k < count; k++) {
            RecordedRun& run = runs[now_copies[k]];
            uint32_t then = then_copies[best_order[k]];
            settled[now_copies[k]] = 1;
            if (!same_object(before[then], run, copy_distance(before[then], run), kFarthestStep)) {
                g_run_counts[4]++;
                continue;
            }
            run.match = then;
            paired++;
            rejected += run_rejected(before[then], run);
        }
        head[slot] = kUnmatched;
    }
    pair_twins(twins.data(), twins.size(), runs, before, paired, rejected);
    for (size_t i = 0; i < runs.size(); i++) {
        RecordedRun& run = runs[i];
        uint64_t key = run.draw.key;
        if (key == 0 || settled[i]) {
            continue;
        }
        size_t slot = slot_of(key);
        if (keys[slot] != key || head[slot] == kUnmatched) {
            continue;
        }
        uint32_t* link = &head[slot];
        uint32_t* best = link;
        float best_distance = next[*link] == kUnmatched && later[i] == kUnmatched ? 0.0f : run_distance(before[*link], run);
        link = &next[*link];
        for (uint32_t n = 1; n < kCandidates && *link != kUnmatched && best_distance > 0.0f; n++, link = &next[*link]) {
            float distance = run_distance(before[*link], run);
            if (distance < best_distance) {
                best_distance = distance;
                best = link;
            }
        }
        bool taken = false;
        for (uint32_t n = 0, other = later[i]; n < kCandidates && other != kUnmatched && !taken && best_distance > 0.0f; n++, other = later[other]) {
            taken = run_distance(before[*best], runs[other]) < best_distance;
        }
        if (taken) {
            continue;
        }
        bool alone = best_distance == 0.0f;
        if (!same_object(before[*best], run, alone ? run_distance(before[*best], run) : best_distance, alone ? kTeleportStep : kFarthestStep)) {
            g_run_counts[alone ? 5 : 4]++;
            continue;
        }
        run.match = *best;
        *best = next[*best];
        paired++;
        rejected += run_rejected(before[run.match], run);
    }
    static std::vector<uint8_t> used;
    static std::vector<uint32_t> left;
    used.assign(before.size(), 0);
    for (const RecordedRun& run : runs) {
        if (run.match != kUnmatched) {
            used[run.match] = 1;
        }
    }
    left.clear();
    for (uint32_t k = 0; k < before.size(); k++) {
        if (!used[k] && before[k].draw.shape != 0) {
            left.push_back(k);
        }
    }
    for (size_t i = 0; i < runs.size() && !left.empty(); i++) {
        RecordedRun& run = runs[i];
        if (run.match != kUnmatched || run.draw.shape == 0) {
            continue;
        }
        size_t best = left.size();
        float best_distance = 0.0f;
        for (size_t k = 0; k < left.size(); k++) {
            const RecordedRun& other = before[left[k]];
            if (other.draw.shape != run.draw.shape || other.draw.camera != run.draw.camera) {
                continue;
            }
            float distance = run_distance(other, run);
            if (best == left.size() || distance < best_distance) {
                best = k;
                best_distance = distance;
            }
        }
        if (best == left.size() || !same_object(before[left[best]], run, copy_distance(before[left[best]], run), kFarthestStep)) {
            continue;
        }
        run.match = left[best];
        left[best] = left.back();
        left.pop_back();
        paired++;
    }
    static std::vector<uint8_t> viewed;
    viewed.assign(runs.size(), 0);
    for (size_t i = 0; i < runs.size(); i++) {
        uint64_t key = runs[i].draw.key;
        size_t slot = key != 0 ? slot_of(key) : 0;
        if (key == 0 || keys[slot] != key || last[slot] != i || later[i] == kUnmatched || run_perspective(g_record, runs[i])) {
            continue;
        }
        constexpr uint32_t kViewCopies = 32;
        uint32_t nows[kViewCopies];
        uint32_t thens[kViewCopies];
        float now_m[kViewCopies][3][4];
        float then_m[kViewCopies][3][4];
        float then_inverse[kViewCopies][3][4];
        uint32_t n = 0;
        uint32_t m = 0;
        uint32_t jumped = 0;
        bool loaded = true;
        for (uint32_t k = static_cast<uint32_t>(i); k != kUnmatched && n < kViewCopies && loaded; k = later[k]) {
            jumped += runs[k].match != kUnmatched && run_rejected(before[runs[k].match], runs[k]);
            loaded = load_matrix(&g_record.rows[runs[k].draw.matrix], now_m[n]);
            nows[n++] = k;
        }
        for (uint32_t k = first_copy[slot]; k != kUnmatched && m < kViewCopies && loaded; k = next_copy[k]) {
            loaded = load_matrix(&g_previous.rows[before[k].draw.matrix], then_m[m]) && invert_affine(then_m[m], then_inverse[m]);
            thens[m++] = k;
        }
        if (!loaded || n < 3 || m < 3 || jumped * 2 <= n) {
            continue;
        }
        auto support_of = [&](const float (&view)[3][4]) {
            uint32_t support = 0;
            for (uint32_t k = 0; k < n; k++) {
                for (uint32_t l = 0; l < m; l++) {
                    float motion[3][4];
                    compose_affine(now_m[k], then_inverse[l], motion);
                    if (close_motion(motion, view)) {
                        support++;
                        break;
                    }
                }
            }
            return support;
        };
        uint32_t best = 0;
        float view[3][4] = {};
        for (uint32_t anchor = 0; anchor < 2; anchor++) {
            for (uint32_t l = 0; l < m; l++) {
                float motion[3][4];
                compose_affine(now_m[anchor], then_inverse[l], motion);
                uint32_t support = support_of(motion);
                if (support > best) {
                    best = support;
                    std::memcpy(view, motion, sizeof view);
                }
            }
        }
        if (best < 3 || best * 2 <= n) {
            continue;
        }
        bool used[kViewCopies] = {};
        for (uint32_t k = 0; k < n; k++) {
            runs[nows[k]].match = kUnmatched;
        }
        for (uint32_t k = 0; k < n; k++) {
            for (uint32_t l = 0; l < m; l++) {
                float motion[3][4];
                compose_affine(now_m[k], then_inverse[l], motion);
                if (!used[l] && close_motion(motion, view)) {
                    used[l] = true;
                    runs[nows[k]].match = thens[l];
                    viewed[nows[k]] = 1;
                    break;
                }
            }
        }
        auto size_of = [](const float (&x)[3][4]) { return std::sqrt(x[0][0] * x[0][0] + x[1][0] * x[1][0] + x[2][0] * x[2][0]); };
        for (uint32_t k = 0; k < n; k++) {
            if (runs[nows[k]].match != kUnmatched) {
                continue;
            }
            float size = size_of(now_m[k]);
            float reach = 2.0f + 0.05f * std::sqrt(now_m[k][0][3] * now_m[k][0][3] + now_m[k][1][3] * now_m[k][1][3] + now_m[k][2][3] * now_m[k][2][3]);
            uint32_t closest = kViewCopies;
            for (uint32_t l = 0; l < m; l++) {
                if (used[l] || std::fabs(size_of(then_m[l]) - size) > 0.05f * size) {
                    continue;
                }
                float gap = 0.0f;
                for (int r = 0; r < 3; r++) {
                    float at = view[r][0] * then_m[l][0][3] + view[r][1] * then_m[l][1][3] + view[r][2] * then_m[l][2][3] + view[r][3];
                    gap += (at - now_m[k][r][3]) * (at - now_m[k][r][3]);
                }
                if (std::sqrt(gap) < reach) {
                    reach = std::sqrt(gap);
                    closest = l;
                }
            }
            if (closest < kViewCopies) {
                used[closest] = true;
                runs[nows[k]].match = thens[closest];
                viewed[nows[k]] = 1;
            }
        }
    }
    g_run_sure.assign(runs.size(), 0);
    for (size_t i = 0; i < runs.size(); i++) {
        const RecordedRun& run = runs[i];
        if (run.match == kUnmatched || run.draw.palette != kNoPalette || viewed[i]) {
            continue;
        }
        float mine = run_distance(before[run.match], run);
        float other = 1e30f;
        uint32_t looked = 0;
        for (uint32_t k = first_copy[slot_of(run.draw.key)]; k != kUnmatched; k = next_copy[k]) {
            if (++looked > kCandidates) {
                other = 0.0f;
                break;
            }
            if (k != run.match) {
                other = std::min(other, run_distance(before[k], run));
            }
        }
        g_run_sure[i] = mine < kSurePairShare * other;
    }
    g_run_cut = rejected > 8 && rejected * 3 > paired;
    if (g_pair_notes_wanted) {
        std::string& note = g_pair_notes[g_frame % g_pair_notes.size()];
        char part[160];
        std::snprintf(part, sizeof part, "frame %llu runs %zu paired %u far %u cut %d:", static_cast<unsigned long long>(g_frame), runs.size(), paired, rejected, g_run_cut);
        note = part;
        note += g_copy_notes;
        for (size_t i = 0; i < runs.size() && note.size() < 6000; i++) {
            uint64_t key = runs[i].draw.key;
            size_t slot = key != 0 ? slot_of(key) : 0;
            uint32_t copies = 0;
            for (uint32_t other = key != 0 && keys[slot] == key ? last[slot] : kUnmatched; other != kUnmatched && copies < 4; other = later[other]) {
                copies++;
            }
            if (copies < 4) {
                continue;
            }
            const Row* b = &g_record.rows[runs[i].draw.matrix];
            float size = std::max({std::fabs(b[0][0]), std::fabs(b[0][1]), std::fabs(b[0][2])});
            if (runs[i].match == kUnmatched) {
                std::snprintf(part, sizeof part, " | %zu new %04x at %.1f %.1f %.1f size %.2f", i, static_cast<unsigned>(key & 0xFFFF), b[0][3], b[1][3], b[2][3], size);
            } else {
                const Row* a = &g_previous.rows[before[runs[i].match].draw.matrix];
                std::snprintf(part, sizeof part, " | %zu<-%u %04x kind %d from %.1f %.1f %.1f to %.1f %.1f %.1f size %.2f<-%.2f", i, runs[i].match, static_cast<unsigned>(key & 0xFFFF),
                              static_cast<int>(matrix_change(a, b)), a[0][3], a[1][3], a[2][3], b[0][3], b[1][3], b[2][3], size,
                              std::max({std::fabs(a[0][0]), std::fabs(a[0][1]), std::fabs(a[0][2])}));
            }
            note += part;
        }
    }
    decide_turns();
    g_run_counts[0] += static_cast<uint32_t>(runs.size());
    g_run_counts[1] += paired;
    g_run_counts[2] += rejected;
    g_time_pairing += std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
}

void adopt_run_camera() {
    if (!g_run_camera.known) {
        return;
    }
    CameraMotion* chosen = nullptr;
    for (CameraMotion& camera : g_cameras) {
        if (camera.claimed && camera.id == g_run_camera.id && !camera.is_second) {
            chosen = camera.known ? nullptr : &camera;
            break;
        }
        if (!camera.claimed && !chosen) {
            chosen = &camera;
        }
    }
    if (chosen) {
        chosen->claimed = true;
        chosen->known = true;
        chosen->id = g_run_camera.id;
        std::memcpy(chosen->back, g_run_camera.back, sizeof chosen->back);
    }
}

struct PaletteBlend {
    uint32_t before = kNoPalette;
    bool turning = false;
};

std::unordered_map<uint32_t, PaletteBlend> g_palette_blends;
uint64_t g_palette_blends_frame = ~0ull;

const PaletteBlend* palette_blend(uint32_t palette) {
    if (g_palette_blends_frame != g_frame) {
        g_palette_blends_frame = g_frame;
        g_palette_blends.clear();
        for (size_t i = 0; i < g_record.runs.size(); i++) {
            const RecordedRun& run = g_record.runs[i];
            if (run.draw.palette == kNoPalette || run.match == kUnmatched) {
                continue;
            }
            const RecordedRun& before = g_previous.runs[run.match];
            if (before.draw.palette == kNoPalette || !same_shape(before.draw, run.draw, &g_previous.rows[before.draw.row], &g_record.rows[run.draw.row])) {
                continue;
            }
            auto entry = g_palette_blends.try_emplace(run.draw.palette, PaletteBlend{before.draw.palette, false}).first;
            if (entry->second.before == before.draw.palette) {
                entry->second.turning = entry->second.turning || turns_with_camera(i, before, run);
            }
        }
    }
    auto found = g_palette_blends.find(palette);
    return found == g_palette_blends.end() ? nullptr : &found->second;
}

bool replay_runs(const RecordedCommand& command, float t) {
    uint32_t palette_at = kNoPalette;
    uint32_t palette_now = kNoPalette;
    uint32_t palette_before = kNoPalette;
    bool palette_turned = false;
    static std::vector<Row> moved;
    // The shader that follows the motion also needs the places of the two frames: their rows go in front of each run.
    bool following = g_extra_pass == kExtraMotion;
    constexpr uint32_t kPlaceRows = 7;
    constexpr uint32_t kWholePalette = kPaletteRows + kNormalRows;
    for (size_t i = command.begin; i < command.end; i++) {
        const RecordedRun& run = g_record.runs[i];
        const Row* now = &g_record.rows[run.draw.row];
        const RecordedRun* before = run.match != kUnmatched ? &g_previous.runs[run.match] : nullptr;
        const Row* then = before ? &g_previous.rows[before->draw.row] : nullptr;
        if (before && !same_shape(before->draw, run.draw, then, now)) {
            before = nullptr;
        }
        if (following && !before) {
            continue;
        }
        bool turning = before && turns_with_camera(i, *before, run);
        bool sure = i < g_run_sure.size() && g_run_sure[i];
        if (g_replay_rows.size() + run.draw.rows + 3 * kWholePalette + 2 * kPlaceRows > kRunRowBatch) {
            if (!send_replayed()) {
                return false;
            }
            palette_at = kNoPalette;
        }
        if (run.draw.palette != kNoPalette) {
            uint32_t other = before ? before->draw.palette : kNoPalette;
            bool palette_turning = turning;
            if (const PaletteBlend* shared = palette_blend(run.draw.palette)) {
                other = shared->before;
                palette_turning = shared->turning;
            }
            if (palette_at == kNoPalette || palette_now != run.draw.palette || palette_before != other || palette_turned != palette_turning) {
                palette_at = static_cast<uint32_t>(g_replay_rows.size());
                palette_now = run.draw.palette;
                palette_before = other;
                palette_turned = palette_turning;
                const Row* palette = &g_record.rows[run.draw.palette];
                g_replay_rows.insert(g_replay_rows.end(), palette, palette + kPaletteRows + kNormalRows);
                if (other != kNoPalette && palette_turning) {
                    moved.assign(&g_previous.rows[other], &g_previous.rows[other] + kPaletteRows + kNormalRows);
                    move_palette(g_run_camera.move, moved.data());
                    blend_palette(&g_replay_rows[palette_at], moved.data(), palette, t);
                    move_palette(turn_at(t), &g_replay_rows[palette_at]);
                } else if (other != kNoPalette) {
                    blend_palette(&g_replay_rows[palette_at], &g_previous.rows[other], palette, t);
                }
                if (following) {
                    const Row* start = other != kNoPalette ? &g_previous.rows[other] : palette;
                    g_replay_rows.insert(g_replay_rows.end(), start, start + kWholePalette);
                    g_replay_rows.insert(g_replay_rows.end(), palette, palette + kWholePalette);
                }
            }
        }
        for (uint32_t end = 1; following && end <= 2; end++) {
            const Row* place = end == 1 ? then : now;
            uint32_t at = static_cast<uint32_t>(g_replay_rows.size());
            g_replay_rows.insert(g_replay_rows.end(), place, place + kPlaceRows);
            if (run.draw.palette != kNoPalette) {
                g_replay_rows[at + 3][2] = static_cast<float>(static_cast<int>(palette_at + end * kWholePalette) - static_cast<int>(at));
            }
        }
        uint32_t at = static_cast<uint32_t>(g_replay_rows.size());
        g_replay_rows.insert(g_replay_rows.end(), now, now + run.draw.rows);
        Row* out = &g_replay_rows[at];
        if (turning) {
            moved.assign(then, then + run.draw.rows);
            move_run(g_run_camera.move, moved.data());
            blend_run(out, moved.data(), now, t, run.draw.key, run.draw.palette != kNoPalette, sure);
            move_run(turn_at(t), out);
        } else if (before) {
            blend_run(out, then, now, t, run.draw.key, run.draw.palette != kNoPalette, sure);
        }
        if (run.draw.palette != kNoPalette) {
            out[3][2] = static_cast<float>(static_cast<int>(palette_at) - static_cast<int>(at));
        }
        RunDraw draw = run.draw;
        draw.row = at;
        g_replay_draws.push_back(draw);
    }
    return send_replayed();
}

enum PairKind : uint8_t { kNoPair, kCountChanged, kSameCount, kOnly };

template <typename Body>
void parallel_for(size_t count, const Body& body) {
    struct Pool {
        std::mutex mutex;
        std::condition_variable wake;
        std::condition_variable done;
        const std::function<void(size_t)>* job = nullptr;
        size_t count = 0;
        std::atomic<size_t> next{0};
        uint64_t generation = 0;
        size_t working = 0;
        size_t helpers = 0;
    };
    constexpr size_t kChunk = 64;
    static Pool* pool = [] {
        Pool* made = new Pool;
#ifdef __SWITCH2__
        size_t cores = 6; // The system does not tell.
#else
        size_t cores = std::thread::hardware_concurrency();
#endif
        made->helpers = cores > 4 ? std::min<size_t>(3, cores - 3) : 0;
        for (size_t h = 0; h < made->helpers; h++) {
            std::thread([made] {
                uint64_t seen = 0;
                std::unique_lock<std::mutex> lock(made->mutex);
                while (true) {
                    made->wake.wait(lock, [&] { return made->generation != seen; });
                    seen = made->generation;
                    const std::function<void(size_t)>* job = made->job;
                    size_t count = made->count;
                    lock.unlock();
                    for (size_t i = made->next.fetch_add(kChunk); i < count; i = made->next.fetch_add(kChunk)) {
                        for (size_t j = i; j < std::min(count, i + kChunk); j++) {
                            (*job)(j);
                        }
                    }
                    lock.lock();
                    if (--made->working == 0) {
                        made->done.notify_all();
                    }
                }
            }).detach();
        }
        return made;
    }();
    std::function<void(size_t)> job = body;
    if (pool->helpers == 0 || count < 256) {
        for (size_t i = 0; i < count; i++) {
            job(i);
        }
        return;
    }
    {
        std::lock_guard<std::mutex> lock(pool->mutex);
        pool->job = &job;
        pool->count = count;
        pool->next = 0;
        pool->working = pool->helpers;
        pool->generation++;
    }
    pool->wake.notify_all();
    for (size_t i = pool->next.fetch_add(kChunk); i < count; i = pool->next.fetch_add(kChunk)) {
        for (size_t j = i; j < std::min(count, i + kChunk); j++) {
            job(j);
        }
    }
    std::unique_lock<std::mutex> lock(pool->mutex);
    pool->done.wait(lock, [&] { return pool->working == 0; });
}

constexpr uint32_t kCopyCandidates = 8;

float draw_gap(const RecordedDraw& before, const RecordedDraw& draw, const float (&move)[4] = {1.0f, 1.0f, 0.0f, 0.0f}) {
    if (before.positions != draw.positions || draw.positions == 0) {
        return 1e30f;
    }
    float gap = 0.0f;
    uint32_t samples[3] = {0, draw.positions / 2, draw.positions - 1};
    for (uint32_t i : samples) {
        const std::array<float, 4>& a = g_previous.positions[before.first_position + i];
        const std::array<float, 4>& b = g_record.positions[draw.first_position + i];
        if (std::isnan(a[0]) || std::isnan(b[0]) || a[3] <= 0.0f || b[3] <= 0.0f) {
            return 1e29f;
        }
        gap += std::fabs(a[0] / a[3] * move[0] + move[2] - b[0] / b[3]) + std::fabs(a[1] / a[3] * move[1] + move[3] - b[1] / b[3]);
    }
    return gap;
}

float point_gap(const RecordedDraw& before, const RecordedDraw& draw, const float (&move)[4]) {
    float a[3];
    float b[3];
    if (before.positions == 0 || before.positions != draw.positions || !screen_point(g_previous.positions[before.first_position], a) ||
        !screen_point(g_record.positions[draw.first_position], b)) {
        return 1e30f;
    }
    return std::max(std::fabs(a[0] * move[0] + move[2] - b[0]), std::fabs(a[1] * move[1] + move[3] - b[1]));
}

bool follows_neighbor(const RecordedDraw& neighbor_before, const RecordedDraw& neighbor, const RecordedDraw& before, const RecordedDraw& draw) {
    constexpr float kSlack = 2e-3f;
    constexpr float kSpacingShare = 0.5f;
    constexpr float kMostStep = 0.01f;
    float a[3];
    float b[3];
    float c[3];
    float e[3];
    if (before.positions != draw.positions || draw.positions == 0 || neighbor_before.positions == 0 || neighbor.positions == 0 ||
        !screen_point(g_previous.positions[neighbor_before.first_position], a) || !screen_point(g_record.positions[neighbor.first_position], b) ||
        !screen_point(g_previous.positions[before.first_position], c) || !screen_point(g_record.positions[draw.first_position], e)) {
        return false;
    }
    for (int k = 0; k < 2; k++) {
        if (std::fabs(e[k] - c[k] - (b[k] - a[k])) > std::min(kMostStep, kSlack + kSpacingShare * std::fabs(e[k] - b[k]))) {
            return false;
        }
    }
    return true;
}

bool order_move(const float (*now)[3], const float (*then)[3], uint32_t n, float (&move)[4]) {
    constexpr double kFlat = 1e-6;
    constexpr double kLeastScale = 0.5;
    constexpr double kMostScale = 2.0;
    double now_mean[2] = {};
    double then_mean[2] = {};
    for (uint32_t i = 0; i < n; i++) {
        for (int a = 0; a < 2; a++) {
            now_mean[a] += now[i][a] / static_cast<double>(n);
            then_mean[a] += then[i][a] / static_cast<double>(n);
        }
    }
    double spread[2] = {};
    double along[2] = {};
    for (uint32_t i = 0; i < n; i++) {
        for (int a = 0; a < 2; a++) {
            spread[a] += (then[i][a] - then_mean[a]) * (then[i][a] - then_mean[a]);
            along[a] += (then[i][a] - then_mean[a]) * (now[i][a] - now_mean[a]);
        }
    }
    bool flat[2] = {spread[0] < kFlat, spread[1] < kFlat};
    if (flat[0] && flat[1]) {
        return false;
    }
    double scale[2] = {flat[0] ? 0.0 : along[0] / spread[0], flat[1] ? 0.0 : along[1] / spread[1]};
    scale[0] = flat[0] ? scale[1] : scale[0];
    scale[1] = flat[1] ? scale[0] : scale[1];
    constexpr double kUnevenScale = 0.1;
    if (n < 3 && std::fabs(scale[0] - scale[1]) > kUnevenScale * std::fabs(scale[1])) {
        return false;
    }
    for (int a = 0; a < 2; a++) {
        if (!(scale[a] > kLeastScale && scale[a] < kMostScale)) {
            return false;
        }
        move[a] = static_cast<float>(scale[a]);
        move[2 + a] = static_cast<float>(now_mean[a] - scale[a] * then_mean[a]);
    }
    for (uint32_t i = 0; i < n; i++) {
        for (int a = 0; a < 2; a++) {
            if (std::fabs(then[i][a] * move[a] + move[2 + a] - now[i][a]) > kOnShift) {
                return false;
            }
        }
    }
    return true;
}

void match_by(uint64_t RecordedDraw::*key, std::vector<uint32_t>& partner, std::vector<uint8_t>& taken, std::vector<uint8_t>& kind,
              uint32_t& moved_too_far) {
    static std::vector<std::pair<uint32_t, uint32_t>> candidates;
    static std::vector<uint8_t> close;
    candidates.clear();
    struct Slot {
        uint64_t key = 0;
        uint32_t next = ~0u;
        uint32_t before = 0;
        uint32_t now = 0;
        uint32_t first_now = ~0u;
        bool looked = false;
        uint32_t shift_count = 0;
        float shifts[kShiftGroups][4] = {};
    };
    static std::vector<Slot> table;
    static std::vector<uint32_t> next_now;
    next_now.assign(g_record.draws.size(), ~0u);
    static std::vector<uint32_t> next_same;
    size_t size = 1;
    while (size < (g_previous.draws.size() + g_record.draws.size()) * 2) {
        size <<= 1;
    }
    table.assign(size, Slot{});
    auto slot = [&](uint64_t value) -> Slot& {
        size_t i = (value * 0x9E3779B97F4A7C15ull) >> 20 & (size - 1);
        while (table[i].key != 0 && table[i].key != value) {
            i = (i + 1) & (size - 1);
        }
        table[i].key = value;
        return table[i];
    };
    next_same.assign(g_previous.draws.size(), ~0u);
    static std::vector<uint8_t> claimed;
    claimed.assign(g_previous.draws.size(), 0);
    static std::vector<uint32_t> chosen;
    chosen.assign(g_record.draws.size(), kUnmatched);
    for (size_t i = g_previous.draws.size(); i-- > 0;) {
        uint64_t value = g_previous.draws[i].*key;
        if (value == 0 || taken[i]) {
            continue;
        }
        Slot& entry = slot(value);
        next_same[i] = entry.next;
        entry.next = static_cast<uint32_t>(i);
        entry.before++;
    }
    for (size_t d = g_record.draws.size(); d-- > 0;) {
        if (partner[d] == kUnmatched && g_record.draws[d].*key != 0) {
            Slot& entry = slot(g_record.draws[d].*key);
            entry.now++;
            next_now[d] = entry.first_now;
            entry.first_now = static_cast<uint32_t>(d);
        }
    }
    auto copy_by_neighbors = [&](size_t d, uint32_t first) -> uint32_t {
        constexpr size_t kLookBack = 16;
        constexpr float kApart = 0.02f;
        constexpr float kFits = 3e-3f;
        constexpr float kClearShare = 3.0f;
        const RecordedDraw& draw = g_record.draws[d];
        float now[2][3];
        float then[2][3];
        uint32_t anchors = 0;
        for (size_t k = d; k-- > 0 && d - k <= kLookBack && anchors < 2;) {
            uint32_t q = partner[k] < kRejected ? partner[k] : chosen[k];
            const RecordedDraw& other = g_record.draws[k];
            if (kind[k] != kOnly || q >= g_previous.draws.size() || other.camera != draw.camera || other.positions == 0 || g_previous.draws[q].positions == 0 ||
                !screen_point(g_record.positions[other.first_position], now[anchors]) || !screen_point(g_previous.positions[g_previous.draws[q].first_position], then[anchors])) {
                continue;
            }
            anchors += anchors == 0 || std::hypot(now[1][0] - now[0][0], now[1][1] - now[0][1]) > kApart;
        }
        float spot[3];
        if (anchors < 2 || draw.positions == 0 || !screen_point(g_record.positions[draw.first_position], spot)) {
            return kUnmatched;
        }
        float span = std::hypot(then[1][0] - then[0][0], then[1][1] - then[0][1]);
        float scale = std::hypot(now[1][0] - now[0][0], now[1][1] - now[0][1]) / span;
        if (!(span > kApart) || !(scale > 0.5f && scale < 2.0f)) {
            return kUnmatched;
        }
        float seen[2];
        for (int a = 0; a < 2; a++) {
            if (std::fabs(now[1][a] - now[0][a] - scale * (then[1][a] - then[0][a])) > kFits) {
                return kUnmatched;
            }
            seen[a] = then[0][a] + (spot[a] - now[0][a]) / scale;
        }
        uint32_t best = kUnmatched;
        float best_gap = 1e30f;
        float second_gap = 1e30f;
        uint32_t looked = 0;
        for (uint32_t other = first; other != ~0u && looked < kOrderCopies; other = next_same[other]) {
            float at[3];
            if (claimed[other] || g_previous.draws[other].positions != draw.positions || !screen_point(g_previous.positions[g_previous.draws[other].first_position], at)) {
                continue;
            }
            looked++;
            float gap = std::max(std::fabs(at[0] - seen[0]), std::fabs(at[1] - seen[1]));
            second_gap = gap < best_gap ? best_gap : std::min(second_gap, gap);
            best = gap < best_gap ? other : best;
            best_gap = std::min(best_gap, gap);
        }
        return best_gap <= kFits && second_gap > kClearShare * std::max(best_gap, kFits) ? best : kUnmatched;
    };
    for (size_t d = 0; d < g_record.draws.size(); d++) {
        const RecordedDraw& draw = g_record.draws[d];
        if (partner[d] != kUnmatched || draw.*key == 0) {
            continue;
        }
        Slot& entry = slot(draw.*key);
        while (entry.next != ~0u && claimed[entry.next]) {
            entry.next = next_same[entry.next];
        }
        uint32_t p = entry.next;
        if (p == ~0u) {
            continue;
        }
        if ((entry.before > 1 || entry.now > 1) && !entry.looked) {
            entry.looked = true;
            uint32_t nows[kOrderCopies];
            uint32_t thens[kOrderCopies];
            uint32_t n = 0;
            uint32_t m = 0;
            for (uint32_t other = entry.first_now; other != ~0u && n < kOrderCopies; other = next_now[other]) {
                nows[n++] = other;
            }
            for (uint32_t other = p; other != ~0u && m < kOrderCopies; other = next_same[other]) {
                if (!claimed[other]) {
                    thens[m++] = other;
                }
            }
            bool now_used[kOrderCopies] = {};
            bool then_used[kOrderCopies] = {};
            auto now_point = [&](uint32_t i, float (&out)[3]) {
                return !now_used[i] && g_record.draws[nows[i]].positions != 0 && screen_point(g_record.positions[g_record.draws[nows[i]].first_position], out);
            };
            auto then_point = [&](uint32_t i, float (&out)[3]) {
                return !then_used[i] && g_previous.draws[thens[i]].positions != 0 && screen_point(g_previous.positions[g_previous.draws[thens[i]].first_position], out);
            };
            auto pair_up = [&](float x, float y, float tolerance) {
                bool any = false;
                for (uint32_t i = 0; i < n; i++) {
                    float a[3];
                    if (!now_point(i, a)) {
                        continue;
                    }
                    for (uint32_t j = 0; j < m; j++) {
                        float b[3];
                        if (then_point(j, b) && std::fabs(a[0] - b[0] - x) <= tolerance && std::fabs(a[1] - b[1] - y) <= tolerance) {
                            now_used[i] = true;
                            then_used[j] = true;
                            any = true;
                            break;
                        }
                    }
                }
                return any;
            };
            if (pair_up(0.0f, 0.0f, kStillCopy)) {
                float* move = entry.shifts[entry.shift_count++];
                move[0] = 1.0f;
                move[1] = 1.0f;
                move[2] = 0.0f;
                move[3] = 0.0f;
            }
            bool ordered = false;
            if (n == entry.now && m == entry.before) {
                float now_at[kOrderCopies][3];
                float then_at[kOrderCopies][3];
                uint32_t rest_now = 0;
                uint32_t rest_then = 0;
                bool valid = true;
                for (uint32_t i = 0; i < n && valid; i++) {
                    valid = now_used[i] || now_point(i, now_at[rest_now++]);
                }
                for (uint32_t j = 0; j < m && valid; j++) {
                    valid = then_used[j] || then_point(j, then_at[rest_then++]);
                }
                float (&move)[4] = entry.shifts[entry.shift_count];
                if (valid && rest_now == 1 && rest_then == 1) {
                    move[0] = 1.0f;
                    move[1] = 1.0f;
                    move[2] = now_at[0][0] - then_at[0][0];
                    move[3] = now_at[0][1] - then_at[0][1];
                    ordered = true;
                } else {
                    ordered = valid && rest_now >= 2 && rest_now == rest_then && order_move(now_at, then_at, rest_now, move);
                }
                entry.shift_count += ordered;
            }
            float found[3] = {};
            while (!ordered && entry.shift_count < kShiftGroups && shared_shift(n, now_point, m, then_point, kSameShift, 2, found)) {
                float* move = entry.shifts[entry.shift_count++];
                move[0] = 1.0f;
                move[1] = 1.0f;
                move[2] = found[0];
                move[3] = found[1];
                pair_up(found[0], found[1], kSameShift);
            }
        }
        auto shifted_gap = [&entry](const RecordedDraw& before, const RecordedDraw& now) {
            if (entry.shift_count == 0) {
                return draw_gap(before, now);
            }
            float best = 1e30f;
            for (uint32_t c = 0; c < entry.shift_count; c++) {
                best = std::min(best, draw_gap(before, now, entry.shifts[c]));
            }
            return best;
        };
        uint32_t follow = d > 0 && kind[d - 1] == kOnly ? (partner[d - 1] < kRejected ? partner[d - 1] : chosen[d - 1]) : kUnmatched;
        bool follows = follow != kUnmatched && follow + 1 < g_previous.draws.size() && !claimed[follow + 1] && !taken[follow + 1] &&
                       g_previous.draws[follow + 1].*key == draw.*key && follows_neighbor(g_previous.draws[follow], g_record.draws[d - 1], g_previous.draws[follow + 1], draw);
        if (follows) {
            p = follow + 1;
        }
        if (!follows && (entry.before > 1 || entry.now > 1)) {
            uint32_t fitted = copy_by_neighbors(d, p);
            follows = fitted != kUnmatched;
            p = follows ? fitted : p;
        }
        if (!follows && (entry.before > 1 || entry.now > 1)) {
            float best = shifted_gap(g_previous.draws[p], draw);
            uint32_t looked = 1;
            for (uint32_t other = next_same[p]; other != ~0u && looked < kCopyCandidates && best > 0.0f; other = next_same[other]) {
                if (claimed[other]) {
                    continue;
                }
                looked++;
                float gap = shifted_gap(g_previous.draws[other], draw);
                if (gap < best) {
                    best = gap;
                    p = other;
                }
            }
        }
        if (!follows && entry.now > 1) {
            float mine = shifted_gap(g_previous.draws[p], draw);
            bool closer = false;
            uint32_t looked = 0;
            for (uint32_t other = entry.first_now; other != ~0u && !closer && looked < kCopyCandidates; other = next_now[other]) {
                if (other == d || partner[other] != kUnmatched) {
                    continue;
                }
                looked++;
                closer = shifted_gap(g_previous.draws[p], g_record.draws[other]) < mine;
            }
            if (closer) {
                note_copy(" | free %04x left alone, gap %.3f", static_cast<unsigned>(draw.*key & 0xFFFF), mine);
                continue;
            }
        }
        if (p != entry.next) {
            note_copy(" | free %04x took copy %u over %u, gap %.3f instead of %.3f", static_cast<unsigned>(draw.*key & 0xFFFF), p, entry.next, draw_gap(g_previous.draws[p], draw),
                      draw_gap(g_previous.draws[entry.next], draw));
        }
        claimed[p] = 1;
        chosen[d] = p;
        bool on_shift = false;
        for (uint32_t c = 0; c < entry.shift_count && !on_shift; c++) {
            on_shift = point_gap(g_previous.draws[p], draw, entry.shifts[c]) <= kOnShift;
        }
        kind[d] = (entry.now == 1 && entry.before == 1) || on_shift || follows ? kOnly : entry.before != entry.now ? kCountChanged : kSameCount;
        const RecordedDraw& before = g_previous.draws[p];
        if (before.positions != draw.positions || draw.vertices == 0) {
            continue;
        }
        candidates.emplace_back(static_cast<uint32_t>(d), p);
    }
    close.assign(candidates.size(), 0);
    parallel_for(candidates.size(), [](size_t i) {
        close[i] = close_draw(g_previous.draws[candidates[i].second], g_record.draws[candidates[i].first]);
    });
    for (size_t i = 0; i < candidates.size(); i++) {
        auto [d, p] = candidates[i];
        if (!close[i]) {
            moved_too_far++;
            partner[d] = kRejected;
            continue;
        }
        partner[d] = p;
        taken[p] = 1;
        if (kind[d] != kCountChanged) {
            g_color_partner[d] = p;
        }
    }
}

uint32_t g_match[6] = {};

void find_cameras(const std::vector<uint32_t>& partner, const std::vector<uint8_t>& kind) {
    for (CameraMotion& camera : g_cameras) {
        camera.claimed = false;
        camera.known = false;
        camera.second = kMaxCameras;
        camera.is_second = false;
        camera.reach = 0.0f;
        camera.from.clear();
        camera.to.clear();
    }
    constexpr size_t kMaxSamples = 8192;
    constexpr size_t kThreePoints = 2048;
    for (size_t d = 0; d < partner.size(); d++) {
        if (partner[d] >= kRejected || kind[d] != kOnly) {
            continue;
        }
        const RecordedDraw& draw = g_record.draws[d];
        const RecordedDraw& before = g_previous.draws[partner[d]];
        CameraMotion* camera = nullptr;
        for (CameraMotion& candidate : g_cameras) {
            if (!candidate.claimed) {
                candidate.claimed = true;
                candidate.id = draw.camera;
            }
            if (candidate.id == draw.camera) {
                camera = &candidate;
                break;
            }
        }
        if (!camera || camera->from.size() >= kMaxSamples || draw.positions == 0) {
            continue;
        }
        bool three = camera->from.size() < kThreePoints;
        for (uint32_t i : {draw.positions / 2, 0u, draw.positions - 1}) {
            const std::array<float, 4>& a = g_previous.positions[before.first_position + i];
            const std::array<float, 4>& b = g_record.positions[draw.first_position + i];
            if (!std::isnan(a[0]) && !std::isnan(b[0])) {
                camera->from.push_back(b);
                camera->to.push_back(a);
            }
            if (!three) {
                break;
            }
        }
    }
    for (CameraMotion& camera : g_cameras) {
        for (size_t i = 0; i < camera.from.size(); i++) {
            const std::array<float, 4>& b = camera.from[i];
            const std::array<float, 4>& a = camera.to[i];
            if (a[3] > 0.0f && b[3] > 0.0f) {
                camera.reach = std::max(camera.reach, std::max(std::fabs(a[0] / a[3] - b[0] / b[3]), std::fabs(a[1] / a[3] - b[1] / b[3])));
            }
        }
        camera.known = camera.claimed && gx::fit_motion(reinterpret_cast<const float(*)[4]>(camera.from.data()), reinterpret_cast<const float(*)[4]>(camera.to.data()),
                                                        camera.from.size(), camera.back);
    }
    static std::vector<std::array<float, 4>> rest_from;
    static std::vector<std::array<float, 4>> rest_to;
    for (size_t k = 0; k < kMaxCameras; k++) {
        CameraMotion& camera = g_cameras[k];
        if (!camera.known || camera.is_second) {
            continue;
        }
        size_t free = kMaxCameras;
        for (size_t j = 0; j < kMaxCameras; j++) {
            if (!g_cameras[j].claimed) {
                free = j;
                break;
            }
        }
        if (free == kMaxCameras) {
            break;
        }
        rest_from.clear();
        rest_to.clear();
        for (size_t i = 0; i < camera.from.size(); i++) {
            const std::array<float, 4>& b = camera.from[i];
            const std::array<float, 4>& a = camera.to[i];
            if (a[3] <= 0.0f || b[3] <= 0.0f) {
                continue;
            }
            double p[4];
            for (int r = 0; r < 4; r++) {
                p[r] = static_cast<double>(camera.back[r][0]) * b[0] + static_cast<double>(camera.back[r][1]) * b[1] + static_cast<double>(camera.back[r][2]) * b[2] +
                       static_cast<double>(camera.back[r][3]) * b[3];
            }
            if (p[3] <= 0.0 || std::max(std::fabs(p[0] / p[3] - a[0] / a[3]), std::fabs(p[1] / p[3] - a[1] / a[3])) > kStillScreen) {
                rest_from.push_back(b);
                rest_to.push_back(a);
            }
        }
        constexpr size_t kMinimumRest = 96;
        CameraMotion& other = g_cameras[free];
        if (rest_from.size() < kMinimumRest ||
            !gx::fit_motion(reinterpret_cast<const float(*)[4]>(rest_from.data()), reinterpret_cast<const float(*)[4]>(rest_to.data()), rest_from.size(), other.back)) {
            continue;
        }
        other.claimed = true;
        other.known = true;
        other.is_second = true;
        other.id = camera.id;
        other.reach = camera.reach;
        camera.second = free;
    }
}

size_t camera_of(uint32_t id) {
    for (size_t k = 0; k < kMaxCameras; k++) {
        if (g_cameras[k].known && g_cameras[k].id == id) {
            return k;
        }
    }
    return kMaxCameras;
}

bool near_camera_path(const RecordedDraw& draw, const RecordedDraw& before, const CameraMotion& camera) {
    if (before.positions != draw.positions || draw.positions == 0) {
        return false;
    }
    constexpr float kNear = 0.05f;
    constexpr float kFarCorner = 0.1f;
    uint32_t samples[3] = {0, draw.positions / 2, draw.positions - 1};
    for (uint32_t i : samples) {
        const std::array<float, 4>& a = g_previous.positions[before.first_position + i];
        const std::array<float, 4>& b = g_record.positions[draw.first_position + i];
        if (std::isnan(a[0]) || std::isnan(b[0])) {
            if (i == 0) {
                return false;
            }
            continue;
        }
        float p[4];
        for (int r = 0; r < 4; r++) {
            p[r] = camera.back[r][0] * b[0] + camera.back[r][1] * b[1] + camera.back[r][2] * b[2] + camera.back[r][3] * b[3];
        }
        bool seen = p[3] > 0.0f && a[3] > 0.0f;
        if (i == 0 && !seen) {
            return false;
        }
        float reach = i == 0 ? kNear : kFarCorner;
        if (seen && (std::fabs(p[0] / p[3] - a[0] / a[3]) > reach || std::fabs(p[1] / p[3] - a[1] / a[3]) > reach)) {
            return false;
        }
    }
    return true;
}

bool camera_moves_sanely(const RecordedDraw& draw, const CameraMotion& camera, float least = 0.04f) {
    constexpr uint32_t kChecked = 9;
    constexpr float kParallax = 4.0f;
    constexpr float kDepthSlack = 0.25f;
    constexpr float kDepthFloor = 1e-5f;
    const float limit = std::min(kMaxStep, std::max(least, kParallax * camera.reach));
    uint32_t step = std::max(1u, draw.positions / kChecked);
    for (uint32_t i = 0; i < draw.positions; i += step) {
        const std::array<float, 4>& b = g_record.positions[draw.first_position + i];
        if (std::isnan(b[0]) || b[3] <= 0.0f) {
            continue;
        }
        float p[4];
        for (int r = 0; r < 4; r++) {
            p[r] = camera.back[r][0] * b[0] + camera.back[r][1] * b[1] + camera.back[r][2] * b[2] + camera.back[r][3] * b[3];
        }
        if (!(p[3] > 0.0f) || std::fabs(p[0] / p[3] - b[0] / b[3]) > limit || std::fabs(p[1] / p[3] - b[1] / b[3]) > limit) {
            return false;
        }
        float gap = (1.0f - b[2] / b[3]) * b[3] / p[3];
        if (gap > 0.0f && std::fabs(1.0f - p[2] / p[3] - gap) > kDepthSlack * gap + kDepthFloor) {
            return false;
        }
    }
    return true;
}

float center_gap(const RecordedDraw& draw, const RecordedDraw& before) {
    if (draw.positions == 0 || draw.positions != before.positions) {
        return 1e30f;
    }
    double gap[2] = {};
    for (uint32_t i = 0; i < draw.positions; i++) {
        const std::array<float, 4>& a = g_previous.positions[before.first_position + i];
        const std::array<float, 4>& b = g_record.positions[draw.first_position + i];
        if (!(a[3] > 0.0f) || !(b[3] > 0.0f)) {
            return 1e30f;
        }
        gap[0] += b[0] / b[3] - a[0] / a[3];
        gap[1] += b[1] / b[3] - a[1] / a[3];
    }
    return static_cast<float>(std::max(std::fabs(gap[0]), std::fabs(gap[1])) / draw.positions);
}

float corner_gap(const RecordedDraw& draw, const RecordedDraw& before) {
    if (draw.positions == 0 || draw.positions != before.positions) {
        return 1e30f;
    }
    float gap = 0.0f;
    for (uint32_t i = 0; i < draw.positions; i++) {
        const std::array<float, 4>& a = g_previous.positions[before.first_position + i];
        const std::array<float, 4>& b = g_record.positions[draw.first_position + i];
        if (!(a[3] > 0.0f) || !(b[3] > 0.0f)) {
            return 1e30f;
        }
        gap = std::max({gap, std::fabs(b[0] / b[3] - a[0] / a[3]), std::fabs(b[1] / b[3] - a[1] / a[3])});
    }
    return gap;
}

float shape_gap(const RecordedDraw& draw, const RecordedDraw& before) {
    float center = center_gap(draw, before);
    if (center >= 1e30f) {
        return 1e30f;
    }
    double shift[2] = {};
    for (uint32_t i = 0; i < draw.positions; i++) {
        const std::array<float, 4>& a = g_previous.positions[before.first_position + i];
        const std::array<float, 4>& b = g_record.positions[draw.first_position + i];
        shift[0] += b[0] / b[3] - a[0] / a[3];
        shift[1] += b[1] / b[3] - a[1] / a[3];
    }
    shift[0] /= draw.positions;
    shift[1] /= draw.positions;
    double gap = 0.0;
    for (uint32_t i = 0; i < draw.positions; i++) {
        const std::array<float, 4>& a = g_previous.positions[before.first_position + i];
        const std::array<float, 4>& b = g_record.positions[draw.first_position + i];
        gap = std::max({gap, std::fabs(b[0] / b[3] - a[0] / a[3] - shift[0]), std::fabs(b[1] / b[3] - a[1] / a[3] - shift[1])});
    }
    return static_cast<float>(gap);
}

std::vector<uint32_t> g_earlier;

bool lands_on_copy(const RecordedDraw& draw, const CameraMotion& camera) {
    constexpr float kNear = 0.05f;
    auto first = std::lower_bound(g_earlier.begin(), g_earlier.end(), draw.key, [](uint32_t i, uint64_t key) { return g_previous.draws[i].key < key; });
    if (first == g_earlier.end() || g_previous.draws[*first].key != draw.key || draw.positions == 0) {
        return true;
    }
    const std::array<float, 4>& b = g_record.positions[draw.first_position];
    float p[4];
    for (int r = 0; r < 4; r++) {
        p[r] = camera.back[r][0] * b[0] + camera.back[r][1] * b[1] + camera.back[r][2] * b[2] + camera.back[r][3] * b[3];
    }
    if (!(p[3] > 0.0f)) {
        return false;
    }
    for (auto it = first; it != g_earlier.end() && g_previous.draws[*it].key == draw.key; ++it) {
        const RecordedDraw& before = g_previous.draws[*it];
        const std::array<float, 4>& a = g_previous.positions[before.first_position];
        if (before.positions > 0 && a[3] > 0.0f && std::fabs(a[0] / a[3] - p[0] / p[3]) <= kNear && std::fabs(a[1] / a[3] - p[1] / p[3]) <= kNear) {
            return true;
        }
    }
    return false;
}

bool fixed_on_screen(const RecordedDraw& draw, const RecordedDraw& before) {
    return draw.positions != 0 && draw.positions == before.positions &&
           std::memcmp(&g_record.positions[draw.first_position], &g_previous.positions[before.first_position], draw.positions * sizeof(std::array<float, 4>)) == 0;
}

std::vector<std::pair<uint32_t, uint32_t>> g_matches;
bool g_camera_cut = false;

void follow_decals(const std::vector<uint32_t>& partner, const std::vector<uint8_t>& kind, const std::vector<uint8_t>& column, std::vector<uint32_t>& target) {
    constexpr size_t kMaxGroup = 24;
    constexpr float kSame = 1e-3f;
    constexpr float kMaxMove = 0.1f;
    g_decal_shift.assign(partner.size(), {0.0f, 0.0f});
    static std::vector<uint8_t> grouped;
    static std::vector<uint32_t> group;
    static std::vector<std::array<float, 2>> before;
    static std::vector<std::array<float, 2>> now;
    grouped.assign(partner.size(), 0);
    auto candidate = [&](size_t d) { return !grouped[d] && column[d] == 2 && kind[d] == kSameCount && partner[d] < kRejected; };
    for (size_t first = 0; first < partner.size(); first++) {
        if (!candidate(first)) {
            continue;
        }
        uint32_t id = g_record.draws[first].camera;
        group.clear();
        before.clear();
        now.clear();
        bool flat = true;
        for (size_t d = first; d < partner.size(); d++) {
            if (!candidate(d) || g_record.draws[d].camera != id) {
                continue;
            }
            grouped[d] = 1;
            group.push_back(static_cast<uint32_t>(d));
            const std::array<float, 4>& a = g_previous.positions[g_previous.draws[partner[d]].first_position];
            const std::array<float, 4>& b = g_record.positions[g_record.draws[d].first_position];
            flat = flat && a[3] == 1.0f && b[3] == 1.0f && !std::isnan(a[0]) && !std::isnan(b[0]);
            before.push_back({a[0], a[1]});
            now.push_back({b[0], b[1]});
        }
        size_t count = group.size();
        if (!flat || count < 2 || count > kMaxGroup) {
            continue;
        }
        auto rests = [&](size_t k, float x, float y) {
            for (size_t l = 0; l < count; l++) {
                if (std::fabs(now[k][0] - before[l][0] - x) < kSame && std::fabs(now[k][1] - before[l][1] - y) < kSame) {
                    return true;
                }
            }
            return false;
        };
        size_t best = 0;
        float shift[2] = {};
        for (size_t i = 0; i < count; i++) {
            for (size_t j = 0; j < count; j++) {
                float x = now[i][0] - before[j][0];
                float y = now[i][1] - before[j][1];
                size_t support = 0;
                for (size_t k = 0; k < count; k++) {
                    support += rests(k, x, y);
                }
                if (support > best) {
                    best = support;
                    shift[0] = x;
                    shift[1] = y;
                }
            }
        }
        if (best * 2 < count) {
            continue;
        }
        for (size_t k = 0; k < count; k++) {
            if (rests(k, shift[0], shift[1]) || std::fabs(now[k][0] - before[k][0] - shift[0]) > kMaxMove || std::fabs(now[k][1] - before[k][1] - shift[1]) > kMaxMove) {
                continue;
            }
            target[group[k]] = partner[group[k]];
            g_decal_shift[group[k]] = {shift[0], shift[1]};
        }
    }
}

void pair_frame() {
    auto started = std::chrono::steady_clock::now();
    static std::vector<uint32_t> partner;
    static std::vector<uint8_t> taken;
    partner.assign(g_record.draws.size(), kUnmatched);
    g_color_partner.assign(g_record.draws.size(), kUnmatched);
    taken.assign(g_previous.draws.size(), 0);
    uint32_t moved_too_far = 0;
    static std::vector<uint8_t> kind;
    kind.assign(g_record.draws.size(), kNoPair);
    g_copy_notes.clear();
    match_by(&RecordedDraw::exact, partner, taken, kind, moved_too_far);
    match_by(&RecordedDraw::key, partner, taken, kind, moved_too_far);
    if (g_pair_notes_wanted && !g_copy_notes.empty()) {
        g_pair_notes[g_frame % g_pair_notes.size()] += g_copy_notes;
    }
    find_cameras(partner, kind);
    adopt_run_camera();
    static bool forward[kMaxCameras];
    for (size_t k = 0; k < kMaxCameras; k++) {
        forward[k] = g_cameras[k].known && invert(g_cameras[k].back, g_forward[k]);
    }
    g_world_camera.assign(g_record.draws.size(), static_cast<uint8_t>(kMaxCameras));
    g_world_moving.assign(g_record.draws.size(), 0);
    constexpr uint8_t kNoDraw = 255;
    static std::vector<uint32_t> target;
    static std::vector<uint8_t> column;
    target.assign(partner.size(), kUnmatched);
    column.assign(partner.size(), 0);
    constexpr float kStillPair = 0.01f;
    constexpr float kShortPair = 0.05f;
    constexpr float kSameShape = 0.02f;
    static std::vector<uint64_t> missed;
    missed.clear();
    for (size_t d = 0; d < partner.size(); d++) {
        const RecordedDraw& draw = g_record.draws[d];
        size_t camera = camera_of(draw.camera);
        if (partner[d] < kRejected && camera < kMaxCameras && (kind[d] == kSameCount || kind[d] == kCountChanged) &&
            center_gap(draw, g_previous.draws[partner[d]]) <= kStillPair && !near_camera_path(draw, g_previous.draws[partner[d]], g_cameras[camera])) {
            missed.push_back(draw.key);
        }
    }
    std::sort(missed.begin(), missed.end());
    g_earlier.resize(g_previous.draws.size());
    for (uint32_t i = 0; i < g_earlier.size(); i++) {
        g_earlier[i] = i;
    }
    std::sort(g_earlier.begin(), g_earlier.end(), [](uint32_t x, uint32_t y) { return g_previous.draws[x].key < g_previous.draws[y].key; });
    parallel_for(partner.size(), [](size_t d) {
        const RecordedDraw& draw = g_record.draws[d];
        if (draw.vertices == 0) {
            column[d] = kNoDraw;
            return;
        }
        bool pair = partner[d] < kRejected;
        size_t camera = camera_of(draw.camera);
        if (pair && camera < kMaxCameras && forward[camera] && camera_moves_sanely(draw, g_cameras[camera])) {
            g_world_camera[d] = static_cast<uint8_t>(camera);
            g_world_moving[d] = moves_in_world(draw, g_previous.draws[partner[d]], g_cameras[camera]);
        }
        if (pair && camera < kMaxCameras && kind[d] != kOnly && fixed_on_screen(draw, g_previous.draws[partner[d]])) {
            target[d] = partner[d];
            column[d] = 1;
        } else if (camera < kMaxCameras && kind[d] != kOnly && std::binary_search(missed.begin(), missed.end(), draw.key)) {
            bool close = pair && corner_gap(draw, g_previous.draws[partner[d]]) <= kShortPair && shape_gap(draw, g_previous.draws[partner[d]]) <= kSameShape;
            target[d] = close ? partner[d] : kUnmatched;
            column[d] = close ? 1 : 2;
            g_world_camera[d] = static_cast<uint8_t>(kMaxCameras);
        } else if (camera < kMaxCameras && !(pair && (kind[d] == kOnly || (kind[d] == kSameCount && near_camera_path(draw, g_previous.draws[partner[d]], g_cameras[camera]) && shape_gap(draw, g_previous.draws[partner[d]]) <= kSameShape)))) {
            constexpr float kLeastForNewDraw = 0.004f;
            bool sane = camera_moves_sanely(draw, g_cameras[camera], kLeastForNewDraw);
            if (sane && kind[d] != kOnly && !lands_on_copy(draw, g_cameras[camera])) {
                bool close = pair && corner_gap(draw, g_previous.draws[partner[d]]) <= kShortPair && shape_gap(draw, g_previous.draws[partner[d]]) <= kSameShape;
                target[d] = close ? partner[d] : kUnmatched;
                column[d] = close ? 1 : 2;
                g_world_camera[d] = static_cast<uint8_t>(kMaxCameras);
                return;
            }
            target[d] = sane ? kByCamera + static_cast<uint32_t>(camera) : kUnmatched;
            column[d] = sane ? 5 : 2;
        } else if (pair && camera == kMaxCameras && kind[d] != kOnly) {
            column[d] = 2;
        } else if (pair) {
            target[d] = partner[d];
            column[d] = kind[d] == kOnly ? 0 : 1;
        } else {
            column[d] = partner[d] == kRejected ? 2 : (draw.exact != 0 ? 3 : 4);
        }
    });
    follow_decals(partner, kind, column, target);
    if (g_pair_notes_wanted) {
        std::string& note = g_pair_notes[g_frame % g_pair_notes.size()];
        char part[200];
        for (size_t k = 0; k < kMaxCameras; k++) {
            const CameraMotion& camera = g_cameras[k];
            if (camera.known) {
                std::snprintf(part, sizeof part, " | camera %zu id %u reach %.4f second %d moves %.4f %.4f", k, camera.id, camera.reach, camera.is_second, camera.back[0][3], camera.back[1][3]);
                note += part;
            }
        }
        for (size_t d = 0; d < partner.size() && note.size() < 14000; d++) {
            const RecordedDraw& draw = g_record.draws[d];
            if (draw.positions != 4) {
                continue;
            }
            const std::array<float, 4>& b = g_record.positions[draw.first_position];
            if (!(b[3] > 0.0f) || std::fabs(b[0] / b[3]) > 1.2f || std::fabs(b[1] / b[3]) > 1.2f) {
                continue;
            }
            float ax = NAN;
            float ay = NAN;
            if (partner[d] < kRejected) {
                const std::array<float, 4>& a = g_previous.positions[g_previous.draws[partner[d]].first_position];
                ax = a[0] / a[3];
                ay = a[1] / a[3];
                if (ax == b[0] / b[3] && ay == b[1] / b[3]) {
                    continue;
                }
            }
            std::snprintf(part, sizeof part, " | quad %zu %04x cam %u kind %u partner %d column %u world %u moving %u at %.3f %.3f from %.3f %.3f", d, static_cast<unsigned>(draw.key & 0xFFFF),
                          draw.camera, kind[d], partner[d] < kRejected ? static_cast<int>(partner[d]) : -1, column[d], g_world_camera[d], g_world_moving[d], b[0] / b[3], b[1] / b[3], ax, ay);
            note += part;
        }
    }
    g_matches.clear();
    for (size_t d = 0; d < partner.size(); d++) {
        if (column[d] == kNoDraw) {
            continue;
        }
        g_match[column[d]]++;
        if (target[d] != kUnmatched) {
            g_matches.emplace_back(static_cast<uint32_t>(d), target[d]);
        }
    }
    g_camera_cut = moved_too_far > 8 && moved_too_far * 3 > g_matches.size();
    g_time_pairing += std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
}

bool g_paired = false;

bool can_pair() {
    return g_recording && !g_record_broken && ((!g_previous.draws.empty() && !g_record.draws.empty()) || (!g_previous.runs.empty() && !g_record.runs.empty()));
}

constexpr std::array<float, 4> kOwnColor = {0.0f, 0.0f, 0.0f, -1.0f};
constexpr MovedVertex kKeep = {{0.0f, 0.0f, 0.0f, -1e30f}, {kOwnColor, kOwnColor}};

void motion_matrices(float t, float (&motion)[kMaxCameras][4][4]) {
    for (size_t k = 0; k < kMaxCameras; k++) {
        for (int r = 0; r < 4; r++) {
            for (int c = 0; c < 4; c++) {
                motion[k][r][c] = g_cameras[k].back[r][c] * (1.0f - t) + (r == c ? t : 0.0f);
            }
        }
    }
}

bool between_ends(const std::array<float, 4>& a, const std::array<float, 4>& b, const double (&p)[4]) {
    constexpr double kSlack = 0.02;
    if (!(a[3] > 0.0f) || !(b[3] > 0.0f)) {
        return true;
    }
    if (!(p[3] > 0.0)) {
        return false;
    }
    for (int i = 0; i < 2; i++) {
        double from = a[i] / a[3];
        double to = b[i] / b[3];
        double room = 0.5 * std::fabs(to - from) + kSlack;
        double at = p[i] / p[3];
        if (!(at >= std::min(from, to) - room && at <= std::max(from, to) + room)) {
            return false;
        }
    }
    double room = 0.5 * std::fabs(b[3] - a[3]) + kSlack * std::max(a[3], b[3]);
    return p[3] >= std::min(a[3], b[3]) - room && p[3] <= std::max(a[3], b[3]) + room;
}

void fill_moved(MovedVertex* moved, const std::vector<std::pair<uint32_t, uint32_t>>& matches, float t, const float (&motion)[kMaxCameras][4][4]) {
    size_t written = 0;
    for (const auto& [d, p] : matches) {
        const RecordedDraw& draw = g_record.draws[d];
        std::fill(moved + written, moved + draw.first_vertex, kKeep);
        size_t camera = p >= kByCamera ? p - kByCamera : g_world_camera[d];
        if (p >= kByCamera || (camera < kMaxCameras && !g_world_moving[d])) {
            written = draw.first_vertex + draw.vertices;
            std::fill(moved + draw.first_vertex, moved + written, MovedVertex{{static_cast<float>(camera), 0.0f, 0.0f, -2e30f}, {kOwnColor, kOwnColor}});
            continue;
        }
        const RecordedDraw& before = g_previous.draws[p];
        if (camera < kMaxCameras) {
            const double (*forward)[4] = g_forward[camera];
            const float (*now)[4] = motion[camera];
            size_t second = g_cameras[camera].second;
            for (uint32_t v = 0; v < draw.vertices; v++) {
                size_t index = draw.first_vertex + v;
                uint16_t source = g_record.source_of[index];
                const std::array<float, 4>* a = source == kNoSource ? nullptr : &g_previous.positions[before.first_position + source];
                const std::array<float, 4>* b = source == kNoSource ? nullptr : &g_record.positions[draw.first_position + source];
                if (!a || std::isnan((*a)[0]) || std::isnan((*b)[0])) {
                    moved[index] = kKeep;
                    continue;
                }
                size_t follow = stillness(*a, *b, g_cameras[camera]) != kMoved ? camera
                                : second < kMaxCameras && stillness(*a, *b, g_cameras[second]) == kStill ? second : kMaxCameras;
                if (follow < kMaxCameras) {
                    moved[index] = {{static_cast<float>(follow), 0.0f, 0.0f, -2e30f}, {kOwnColor, kOwnColor}};
                    continue;
                }
                double world[4];
                for (int r = 0; r < 4; r++) {
                    double seen = forward[r][0] * (*a)[0] + forward[r][1] * (*a)[1] + forward[r][2] * (*a)[2] + forward[r][3] * (*a)[3];
                    world[r] = seen + ((*b)[r] - seen) * t;
                }
                double out[4];
                for (int r = 0; r < 4; r++) {
                    out[r] = now[r][0] * world[0] + now[r][1] * world[1] + now[r][2] * world[2] + now[r][3] * world[3];
                }
                bool kept = between_ends(*a, *b, out);
                moved[index].color[0] = kOwnColor;
                moved[index].color[1] = kOwnColor;
                for (int r = 0; r < 4; r++) {
                    moved[index].position[r] = kept ? static_cast<float>(out[r]) : (*a)[r] + ((*b)[r] - (*a)[r]) * t;
                }
            }
            written = draw.first_vertex + draw.vertices;
            continue;
        }
        for (uint32_t v = 0; v < draw.vertices; v++) {
            size_t index = draw.first_vertex + v;
            uint16_t source = g_record.source_of[index];
            const std::array<float, 4>* a = source == kNoSource ? nullptr : &g_previous.positions[before.first_position + source];
            const std::array<float, 4>* b = source == kNoSource ? nullptr : &g_record.positions[draw.first_position + source];
            if (!a || std::isnan((*a)[0]) || std::isnan((*b)[0])) {
                moved[index] = kKeep;
                continue;
            }
            float ax = (*a)[0] + g_decal_shift[d][0];
            float ay = (*a)[1] + g_decal_shift[d][1];
            moved[index] = {{ax + ((*b)[0] - ax) * t, ay + ((*b)[1] - ay) * t, (*a)[2] + ((*b)[2] - (*a)[2]) * t, (*a)[3] + ((*b)[3] - (*a)[3]) * t}, {kOwnColor, kOwnColor}};
        }
        written = draw.first_vertex + draw.vertices;
    }
    std::fill(moved + written, moved + g_frame_vertices, kKeep);
    for (size_t d = 0; d < g_record.draws.size() && d < g_color_partner.size(); d++) {
        const RecordedDraw& draw = g_record.draws[d];
        uint32_t p = g_color_partner[d];
        if (p >= kRejected || p >= g_previous.draws.size() || g_previous.draws[p].positions != draw.positions || draw.positions == 0 ||
            g_previous.draws[p].material != draw.material) {
            continue;
        }
        const RecordedDraw& before = g_previous.draws[p];
        for (uint32_t v = 0; v < draw.vertices && draw.first_vertex + v < g_frame_vertices; v++) {
            size_t index = draw.first_vertex + v;
            uint16_t source = g_record.source_of[index];
            if (source == kNoSource) {
                continue;
            }
            const auto& a = g_previous.colors[before.first_position + source];
            const auto& b = g_record.colors[draw.first_position + source];
            if (a == b) {
                continue;
            }
            for (int c = 0; c < 2; c++) {
                float alpha = a[c][3] + (b[c][3] - a[c][3]) * t;
                for (int k = 0; k < 3; k++) {
                    moved[index].color[c][k] = alpha > 0.0f ? (a[c][k] * a[c][3] + (b[c][k] * b[c][3] - a[c][k] * a[c][3]) * t) / alpha : b[c][k];
                }
                moved[index].color[c][3] = alpha;
            }
        }
    }
}

const std::vector<uint32_t>& command_partners() {
    static std::vector<uint32_t> command_partner;
    static uint64_t partnered_frame = ~0ull;
    if (partnered_frame != g_frame) {
        partnered_frame = g_frame;
        command_partner.assign(g_record.commands.size(), ~0u);
        static std::vector<uint32_t> lists[2];
        lists[0].clear();
        lists[1].clear();
        for (uint32_t i = 0; i < g_previous_colors.size(); i++) {
            lists[g_previous_colors[i].runs].push_back(i);
        }
        auto previous_command = [](bool runs, size_t at) {
            const std::vector<uint32_t>& list = lists[runs];
            auto found = std::upper_bound(list.begin(), list.end(), at, [](size_t value, uint32_t i) { return value < g_previous_colors[i].begin; });
            if (found == list.begin()) {
                return ~0u;
            }
            uint32_t i = *(found - 1);
            return at < g_previous_colors[i].end ? i : ~0u;
        };
        size_t d = 0;
        for (size_t c = 0; c < g_record.commands.size(); c++) {
            const RecordedCommand& command = g_record.commands[c];
            if (command.kind == RecordedCommand::kRuns) {
                for (size_t r = command.begin; r < command.end; r++) {
                    if (g_record.runs[r].match != kUnmatched) {
                        command_partner[c] = previous_command(true, g_record.runs[r].match);
                        break;
                    }
                }
            } else if (command.kind == RecordedCommand::kBatch) {
                while (d < g_record.draws.size() && g_record.draws[d].first_vertex < command.begin) {
                    d++;
                }
                for (size_t e = d; e < g_record.draws.size() && g_record.draws[e].first_vertex < command.end; e++) {
                    uint32_t p = e < g_color_partner.size() ? g_color_partner[e] : kUnmatched;
                    if (p < kRejected && p < g_previous.draws.size() && g_previous.draws[p].material == g_record.draws[e].material) {
                        command_partner[c] = previous_command(false, g_previous.draws[p].first_vertex);
                        break;
                    }
                }
            }
        }
    }
    return command_partner;
}

const BatchState* blend_colors(const RecordedCommand& command, uint32_t partner, float t, BatchState& blended) {
    const BatchState* state = &command.batch;
    if (partner != ~0u) {
        const CommandColors& before = g_previous_colors[partner];
        const Constants& now = command.batch.constants;
        if ((std::memcmp(before.initial, now.initial, sizeof before.initial) != 0 || std::memcmp(before.konst, now.konst, sizeof before.konst) != 0) &&
            before.shape == command_shape(command.batch)) {
            blended = command.batch;
            for (int i = 0; i < 4; i++) {
                for (int k = 0; k < 4; k++) {
                    blended.constants.initial[i][k] = before.initial[i][k] + (now.initial[i][k] - before.initial[i][k]) * t;
                    blended.constants.konst[i][k] = before.konst[i][k] + (now.konst[i][k] - before.konst[i][k]) * t;
                }
            }
            state = &blended;
        }
    }
    return state;
}

void keep_colors() {
    for (const RecordedCommand& command : g_record.commands) {
        if (command.kind == RecordedCommand::kBatch || command.kind == RecordedCommand::kRuns) {
            CommandColors colors;
            colors.runs = command.kind == RecordedCommand::kRuns;
            colors.begin = command.begin;
            colors.end = command.end;
            colors.shape = command_shape(command.batch);
            std::memcpy(colors.initial, command.batch.constants.initial, sizeof colors.initial);
            std::memcpy(colors.konst, command.batch.constants.konst, sizeof colors.konst);
            g_previous_colors.push_back(colors);
        }
    }
}
