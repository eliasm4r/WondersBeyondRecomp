#pragma once

// The images between two finished frames: the game's own objects are drawn where they stand at that moment, then each pixel
// takes the light that the two frames gave to the same point of the same object. Nothing is guessed from the pictures.
inline constexpr const char* kFramegenShaderSource = R"HLSL(
Texture2D picture_before : register(t0);
Texture2D picture_now : register(t1);
Texture2D<float> depth_before : register(t2);
Texture2D<float> depth_now : register(t3);
Texture2D<float> depth_here : register(t4);
Texture2D motion_places : register(t5);
Texture2D<float2> motion_depths : register(t6);
Texture2D<float> water_depth : register(t7);
Texture2D<float> falls_depth : register(t8);
SamplerState linear_sampler : register(s0);

static const int kBefore = 0;
static const int kNow = 1;
static const int kBetween = 2;

cbuffer Framegen : register(b3) {
    float4 lens[3];
    float4 screen[3];
    float4 range[3];
    row_major float4x4 world_from_eye[3];
    row_major float4x4 eye_from_world[3];
    float4 size;
    float t;
};

float eye_depth(int camera, float depth) {
    return max(range[camera].y * range[camera].z / max(depth - range[camera].w - range[camera].x * range[camera].z, 1e-9), -40000);
}

// The game's picture stops before the bottom of the texture.
float2 corner() {
    return float2(size.x, (0.5 - 0.5 * (screen[kNow].w - abs(screen[kNow].z))) * size.y);
}

bool on_screen(float2 p) {
    return all(p >= 0) && all(p <= corner());
}

float2 inside(float2 p) {
    return clamp(p, 0.5, corner() - 0.5);
}

float depth_at(int camera, float2 p) {
    int3 at = int3(inside(p), 0);
    return eye_depth(camera, camera == kBetween ? max(depth_here.Load(at), max(water_depth.Load(at), falls_depth.Load(at))) : camera == kNow ? depth_now.Load(at) : depth_before.Load(at));
}

float3 world_at(int camera, float2 p) {
    float z = depth_at(camera, p);
    float2 ndc = float2(p.x * size.z * 2 - 1, 1 - p.y * size.w * 2);
    float2 slope = (ndc - screen[camera].yw) / screen[camera].xz * -z;
    float3 eye = float3((slope.x - lens[camera].y * z) / lens[camera].x, (slope.y - lens[camera].w * z) / lens[camera].z, z);
    return mul(world_from_eye[camera], float4(eye, 1)).xyz;
}

float3 seen_from(int camera, float3 world) {
    float3 eye = mul(eye_from_world[camera], float4(world, 1)).xyz;
    float z = min(eye.z, -1e-3);
    float2 ndc = (lens[camera].xz * eye.xy + lens[camera].yw * z) / -z * screen[camera].xz + screen[camera].yw;
    return float3((ndc.x * 0.5 + 0.5) * size.x, (0.5 - ndc.y * 0.5) * size.y, -eye.z);
}

// The game draws water without a depth of its own: what it covers moves with its surface.
float surface_main(float4 position : SV_Position) : SV_Target {
    int3 at = int3(position.xy, 0);
    return max(depth_here.Load(at), max(water_depth.Load(at), falls_depth.Load(at)));
}

struct Moving {
    float4 position : SV_Position;
    float4 before : TEXCOORD0;
    float4 now : TEXCOORD1;
};

struct Places {
    float4 places : SV_Target0;
    float2 depths : SV_Target1;
};

float2 pixel_of(float3 clip) {
    return float2((clip.x / clip.z * 0.5 + 0.5) * size.x, (0.5 - clip.y / clip.z * 0.5) * size.y);
}

// Where the point seen at this pixel was in the frame before and is in the one after.
Places motion_main(Moving moving) {
    float away = moving.now.w;
    if (moving.before.w < 0.999 || moving.before.z <= 0 || moving.now.z <= 0 || abs(-depth_at(kBetween, moving.position.xy) - away) > 0.02 + away * 0.002) {
        discard;
    }
    Places result;
    result.places = float4(pixel_of(moving.before.xyz) - moving.position.xy, pixel_of(moving.now.xyz) - moving.position.xy);
    result.depths = float2(moving.before.z, moving.now.z);
    return result;
}

float3 sharp(Texture2D picture, float2 p) {
    p = inside(p);
    float2 c = floor(p - 0.5) + 0.5;
    float2 f = p - c;
    float2 w0 = f * (-0.5 + f * (1 - 0.5 * f));
    float2 w1 = 1 + f * f * (-2.5 + 1.5 * f);
    float2 w2 = f * (0.5 + f * (2 - 1.5 * f));
    float2 w3 = f * f * (-0.5 + 0.5 * f);
    float2 w = w1 + w2;
    float2 m = (c + w2 / w) * size.zw;
    float2 l = (c - 1) * size.zw;
    float2 h = inside(c + 2) * size.zw;
    float4 sum = float4(picture.SampleLevel(linear_sampler, float2(m.x, l.y), 0).rgb, 1) * w.x * w0.y + float4(picture.SampleLevel(linear_sampler, float2(l.x, m.y), 0).rgb, 1) * w0.x * w.y +
                 float4(picture.SampleLevel(linear_sampler, m, 0).rgb, 1) * w.x * w.y + float4(picture.SampleLevel(linear_sampler, float2(h.x, m.y), 0).rgb, 1) * w3.x * w.y +
                 float4(picture.SampleLevel(linear_sampler, float2(m.x, h.y), 0).rgb, 1) * w.x * w3.y;
    int2 i = int2(c - 0.5);
    float3 low = 1;
    float3 high = 0;
    for (int k = 0; k < 4; k++) {
        float3 x = picture.Load(int3(inside(i + 0.5 + float2(k & 1, k >> 1)), 0)).rgb;
        low = min(low, x);
        high = max(high, x);
    }
    return clamp(sum.rgb / sum.a, low, high);
}

float3 blurred(Texture2D picture, float2 p) {
    float3 sum = 0;
    for (int i = 0; i < 4; i++) {
        sum += picture.SampleLevel(linear_sampler, inside(p + float2(i & 1 ? 0.75 : -0.75, i & 2 ? 0.75 : -0.75)) * size.zw, 0).rgb;
    }
    return sum * 0.25;
}

// The fine detail comes from the nearer frame alone: two of them never lie on each other to the pixel. Where the two do not
// agree (sparks, smoke, things without a place of their own) only that frame is shown: a mix would show them twice.
float3 agreed(float2 before, float2 now) {
    float3 a = blurred(picture_before, before);
    float3 b = blurred(picture_now, now);
    float doubt = smoothstep(0.10, 0.25, dot(abs(a - b), 1));
    return saturate(lerp(a, b, lerp(t, t < 0.5 ? 0 : 1, doubt)) + (t < 0.5 ? sharp(picture_before, before) - a : sharp(picture_now, now) - b));
}

// Whether that frame saw the point, and not something in front of it.
bool was_seen(int camera, float3 seen) {
    if (seen.z <= 0 || !on_screen(seen.xy)) {
        return false;
    }
    float miss = 1e9;
    for (int n = 0; n < 4; n++) {
        miss = min(miss, abs(-depth_at(camera, seen.xy - 0.5 + float2(n & 1, n >> 1)) - seen.z));
    }
    return miss < 0.3 + 0.008 * seen.z;
}

float4 between_main(float4 position : SV_Position) : SV_Target {
    float2 p = position.xy;
    float2 depths = motion_depths.Load(int3(p, 0));
    float3 before;
    float3 now;
    if (depths.x > 0) {
        float4 places = motion_places.Load(int3(p, 0));
        before = float3(p + places.xy, depths.x);
        now = float3(p + places.zw, depths.y);
    } else {
        float3 world = world_at(kBetween, p);
        before = seen_from(kBefore, world);
        now = seen_from(kNow, world);
    }
    bool in_before = was_seen(kBefore, before);
    bool in_now = was_seen(kNow, now);
    if (!in_before && !in_now) {
        in_before = on_screen(before.xy);
        in_now = on_screen(now.xy);
    }
    if (in_before == in_now) {
        return float4(agreed(before.xy, now.xy), 1);
    }
    return float4(in_now ? sharp(picture_now, now.xy) : sharp(picture_before, before.xy), 1);
}
)HLSL";

// The vertex shaders of the moving things: where each vertex stands in the image, in the frame before and in the one after.
inline constexpr const char* kMovingOutput = R"HLSL(
struct Moving {
    float4 position : SV_Position;
    float4 before : TEXCOORD0;
    float4 now : TEXCOORD1;
};
)HLSL";

inline constexpr const char* kMovingScreenSource = R"HLSL(
cbuffer MotionBefore : register(b2) {
    row_major float4x4 motion_before[8];
};

Moving moving_main(VertexInput input, float4 moved : MOVED0, float4 moved_c0 : MOVED1, float4 moved_c1 : MOVED2, float4 started : BEFORE0) {
    Moving output;
    output.position = vertex_moved(input, moved, moved_c0, moved_c1).position;
    float4 before = started.w < -1.5e30 ? mul(motion_before[uint(started.x)], input.position) : started;
    output.before = float4(before.xyw, started.w < -1.5e30 || started.w > -1e29 ? 1 : 0);
    output.now = float4(input.position.xyw, output.position.w);
    return output;
}
)HLSL";

// The rows of the frame before, then those of the one after, lie just in front of the ones the vertex is drawn with.
inline constexpr const char* kMovingRunSource = R"HLSL(
Moving moving_main(RunInput input) {
    int run = int(input.run.x);
    float3 eye;
    Moving output;
    output.position = placed(run, input, eye);
    output.before = float4(placed(run - 14, input, eye).xyw, 1);
    output.now = float4(placed(run - 7, input, eye).xyw, output.position.w);
    return output;
}
)HLSL";
