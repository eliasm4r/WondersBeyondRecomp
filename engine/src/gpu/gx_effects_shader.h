#pragma once

namespace wp::gx::render {

inline const char* const kEffectsShaderSource = R"HLSL(
cbuffer Effects : register(b0) {
    float4 lens;
    float4 screen;
    float4 range;
    float4 size;
    float4 sun;
    float4 switches;
    row_major float4x4 world_from_eye;
    row_major float4x4 sun_from_world[2];
    float4 eye_place;
    float4 ground;
    float4 relief;
    uint4 parts;
    float4 hour;
    float4 weather;
    float4 star;
};

static const uint fx_grass = 1, fx_flowers = 2, fx_leaves = 4, fx_shadows = 8, fx_sky = 64, fx_haze = 128;

Texture2D color_source : register(t0);
Texture2D<float> depth_source : register(t1);
Texture2D shade_source : register(t2);
Texture2D more_source : register(t3);
Texture2D<float> water_source : register(t4);
Texture2D behind_source : register(t5);
Texture2D<float> behind_depth_source : register(t6);
Texture2DArray<float> sun_map : register(t7);
Texture2D air_source : register(t8);
Texture2D cloud_source : register(t9);
Texture2D bounce_source : register(t10);
Texture2D<float> plants_source : register(t11);
Texture2D ground_source : register(t12);
Texture2D<float> ground_height : register(t13);
Texture2D relief_source : register(t14);
Texture2D<float> heights : register(t15);
Texture2D<float> relief_depth : register(t16);
Texture2D<float> flat_depth : register(t17);
Texture2D carved_source : register(t18);
Texture2D<float> exposure_source : register(t19);
Texture2D plain_source : register(t20);
Texture2D<float> far_depth : register(t21);
Texture2D far_light : register(t22);
Texture2D<float> open_source : register(t23);
Texture2D falls_source : register(t24);
Texture2D<float> falls_depth : register(t25);
SamplerState linear_clamp : register(s0);
SamplerComparisonState sun_compare : register(s1);

static const float unit = 8;
static const float pi = 3.14159265;
static const float sky_distance = int(switches.z + 0.5) == 9003 ? 300 : 2600;

// Vulkan keeps the depth the other way around, and its screen goes down.
#ifdef VULKAN
static const float screen_up = -1;
float scene_depth(float depth) {
    return 1 - depth;
}
#else
static const float screen_up = 1;
float scene_depth(float depth) {
    return depth;
}
#endif

struct Input {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

struct Mood {
    float3 sun;
    float3 shade;
    float3 zenith;
    float3 horizon;
    float3 deep;
    float haze;
    float shafts;
    float clouds;
    float keep_sky;
    float exposure;
    float fire;
    float water;
    float wet;
    float rough;
    float life;
    float dream;
    float sky;
    float cover;
    float3 cloud;
    float3 star;
    float outside;
};

// What fills the sky, by world.
static const float tropics = 1;
static const float spring = 2;
static const float desert = 3;
static const float winter = 4;
static const float dusk = 5;
static const float peaks = 6;

float luma_of(float3 c) {
    return dot(c, float3(0.2126, 0.7152, 0.0722));
}

// The light of another hour, in place of the one that the zone was made with.
void at_this_hour(inout Mood m) {
    if (m.sky == dusk) {
        m.sun = float3(2.4, 2.0, 1.5);
        m.shade = float3(0.40, 0.52, 0.76);
        m.zenith = float3(0.030, 0.150, 0.58);
        m.horizon = float3(0.24, 0.52, 0.92);
        m.cloud = 1;
        m.sky = spring;
    }
    float night = hour.x;
    float golden = hour.y;
    m.sun = lerp(lerp(m.sun, float3(3.0, 1.42, 0.62), golden), float3(0.34, 0.52, 0.98), night);
    m.shade = lerp(lerp(m.shade, m.shade * float3(1.06, 0.80, 0.92), golden), float3(0.175, 0.255, 0.50), night);
    m.zenith = lerp(lerp(m.zenith, float3(0.060, 0.085, 0.330), golden), float3(0.0040, 0.0085, 0.040), night);
    m.horizon = lerp(lerp(m.horizon, float3(1.25, 0.50, 0.24), golden), float3(0.024, 0.050, 0.145), night);
    m.cloud = lerp(lerp(m.cloud, float3(0.78, 0.38, 0.36), golden), float3(0.040, 0.060, 0.125), night);
    m.deep *= lerp(1, 0.30, night);
    m.haze *= 1 + golden * 0.6;
}

void under_this_weather(inout Mood m) {
    float grey = max(weather.x, weather.y * 0.85);
    float veiled = max(grey, weather.z * 0.9);
    if (veiled <= 0) {
        return;
    }
    float3 dull = min(luma_of(m.zenith) * 0.5 + luma_of(m.horizon) * 0.5, 0.34) * float3(0.95, 1.00, 1.06);
    m.zenith = lerp(m.zenith, dull * 0.62, veiled * 0.92);
    m.horizon = lerp(m.horizon, dull * 0.95, veiled * 0.95);
    m.cloud = lerp(m.cloud, luma_of(m.cloud) * float3(0.50, 0.54, 0.60) * (1 + 0.6 * weather.y), grey);
    m.star = lerp(m.star, luma_of(m.star) * 0.10, veiled);
    m.sun = lerp(m.sun, luma_of(m.sun), veiled * 0.85) * lerp(1, 0.16, grey) * lerp(1, 0.45, weather.z);
    m.shade = lerp(m.shade, luma_of(m.shade) * float3(1.08, 1.18, 1.30), veiled * 0.85);
    m.cover -= 0.20 * grey;
    m.haze += 0.00016 * grey + 0.00060 * weather.z;
    m.wet = max(m.wet, 0.85 * weather.x);
    m.life = weather.y > 0.3 ? 2 : weather.x > 0.3 ? 0 : m.life;
}

Mood mood_here() {
    int zone = int(switches.z + 0.5);
    int place = zone >= 1000 ? zone / 1000 : zone / 100;
    // By default: indoors or under a painted sky, keep the colours of the game.
    Mood m;
    m.sun = float3(1.45, 1.38, 1.26);
    m.shade = float3(0.62, 0.66, 0.74);
    m.zenith = float3(0.05, 0.06, 0.09);
    m.horizon = float3(0.10, 0.11, 0.14);
    m.deep = float3(0.010, 0.085, 0.115);
    m.haze = 0.00002;
    m.shafts = 0.8;
    m.clouds = 0;
    m.keep_sky = 1;
    m.exposure = 1;
    m.fire = 0;
    m.water = 0;
    m.wet = 0;
    m.rough = 0.25;
    m.life = 0;
    m.dream = 0;
    m.sky = 0;
    m.cover = 0.645;
    m.cloud = 1;
    m.star = 1;
    m.outside = 0;
    if (zone == 101 || zone == 102 || zone == 1111 || zone == 301 || zone == 302 || zone == 303 || zone == 401 || zone == 402) {
        m.sun = float3(2.55, 2.10, 1.50);
        m.shade = float3(0.36, 0.50, 0.74);
        m.zenith = float3(0.030, 0.155, 0.62);
        m.horizon = float3(0.20, 0.50, 0.95);
        m.haze = 0.00007;
        m.shafts = 1.0;
        m.clouds = 1;
        m.keep_sky = 0;
        m.water = place == 4 ? 0 : 1;
        m.rough = 0.38;
        m.life = 1;
        m.sky = spring;
    }
    if (place == 3) {
        m.haze = 0.000034;
        m.shafts = 2.4;
    }
    if (place == 1) {
        m.deep = float3(0.012, 0.21, 0.30);
        m.sky = tropics;
        m.zenith = float3(0.012, 0.130, 0.50);
        m.horizon = float3(0.30, 0.72, 0.98);
        m.cover = 0.615;
        m.rough = 0.75;
        m.sun = float3(1.75, 1.36, 0.88);
        m.shade = float3(0.34, 0.46, 0.66);
    }
    if (zone == 1111) {
        m.life = 0;
        m.clouds = 0;
    }
    if (zone == 102) {
        m.rough = 0.30;
        m.shade = float3(0.62, 0.70, 0.84);
    }
    if (zone == 302) {
        m.shade = float3(0.80, 0.95, 1.05);
        m.haze = 0.00010;
    }
    if (zone == 401) {
        m.life = 3;
        m.sky = desert;
        m.zenith = float3(0.050, 0.170, 0.44);
        m.horizon = float3(1.05, 0.66, 0.36);
        m.cloud = float3(1.05, 0.82, 0.68);
        m.cover = 0.69;
        m.shade = float3(0.50, 0.56, 0.70);
    }
    if (zone == 402) {
        m.life = 2;
        m.sky = winter;
        m.zenith = float3(0.060, 0.170, 0.50);
        m.horizon = float3(0.62, 0.72, 1.00);
        m.cover = 0.67;
    }
    if (zone == 501) {
        m.sun = float3(3.3, 1.95, 1.0);
        m.shade = float3(0.46, 0.50, 0.78);
        m.zenith = float3(0.16, 0.20, 0.42);
        m.horizon = float3(1.15, 0.52, 0.22);
        m.haze = HIGH ? 0.00011 : 0.00020;
        m.shafts = 0.95;
        m.wet = 1;
        m.rough = 0.60;
        m.life = 4;
        m.keep_sky = 0;
        m.clouds = 1;
        m.sky = dusk;
        m.zenith = float3(0.045, 0.050, 0.230);
        m.horizon = float3(1.25, 0.44, 0.20);
        m.cloud = float3(0.62, 0.34, 0.52);
        m.cover = 0.625;
    }
    if (zone == 502 || zone == 503 || zone == 5311) {
        m.wet = 0.35;
        m.life = 4;
    }
    if (zone == 701 || zone == 4201) {
        m.sun = float3(1.9, 1.30, 0.80);
        m.shade = float3(0.85, 0.66, 0.55);
        m.fire = zone == 701;
        m.life = 4;
    }
    if (zone == 702) {
        m.life = 2;
    }
    if (zone == 801) {
        m.sun = float3(1.7, 1.75, 1.6);
        m.shade = float3(0.70, 0.84, 0.95);
        m.shafts = 1.6;
        m.rough = 0.40;
        m.life = 5;
        m.keep_sky = 0;
        m.clouds = 1;
        m.sky = peaks;
        m.zenith = float3(0.020, 0.120, 0.50);
        m.horizon = float3(0.32, 0.70, 1.00);
        m.cover = 0.70;
        m.exposure = 0.55;
    }
    if (place == 6) {
        m.sun = float3(0.9, 1.15, 1.9);
        m.shade = float3(1.5, 1.3, 1.35);
        m.zenith = float3(0.01, 0.02, 0.06);
        m.horizon = float3(0.10, 0.10, 0.20);
        m.haze = 0.00008;
        m.fire = 1;
        m.wet = 0.8;
        m.shafts = 0.7;
        m.life = 5;
        m.dream = zone == 601 || zone == 6101 || zone == 6103 || zone == 6104;
    }
    if (zone == 9002) {
        m.sun = float3(1.5, 1.2, 1.6);
        m.shade = float3(1.75, 1.6, 1.9);
        m.haze = 0.00005;
        m.fire = 1;
        m.wet = 0.8;
        m.life = 5;
    }
    if (zone == 9003) {
        m.sun = float3(1.45, 1.42, 1.38);
        m.shade = float3(0.85, 0.87, 0.92);
        m.life = 4;
        m.keep_sky = 0;
        m.clouds = 1;
        m.sky = spring;
        m.zenith = float3(0.030, 0.155, 0.62);
        m.horizon = float3(0.13, 0.38, 0.86);
        m.cover = 0.70;
        m.exposure = 0.55;
    }
    if (zone == 9004) {
        m.sun = float3(0.95, 0.92, 0.90);
        m.shade = float3(0.80, 0.82, 0.92);
        m.haze = 0;
    }
    if (zone == 605) {
        m.shade = float3(3.2, 2.5, 2.3);
        m.haze = 0.0004;
    }
    if (zone == 6101 || zone == 6103) {
        m.sun = float3(1.9, 1.75, 1.5);
        m.shade = float3(0.62, 0.66, 0.85);
        m.haze = 0.00003;
        m.wet = 0;
        m.fire = 0;
        m.rough = 0.35;
    }
    m.outside = m.keep_sky == 0 && zone < 9000;
    if (m.outside > 0 && hour.w > 0) {
        at_this_hour(m);
    }
    m.star = m.sun;
    if (m.outside > 0) {
        m.sun *= hour.z;
        under_this_weather(m);
    }
    if (!(parts.x & fx_sky)) {
        m.keep_sky = 1;
        m.dream = 0;
        m.clouds = 0;
    }
    if (!(parts.x & fx_haze)) {
        m.haze = 0;
        m.shafts = 0;
    }
    return m;
}

float eye_depth(float depth) {
    return range.y * range.z / max(depth - range.w - range.x * range.z, 1e-9);
}

float2 inside(float2 uv) {
    float bottom = 0.5 - 0.5 * (screen.w - abs(screen.z));
    return float2(saturate(uv.x), clamp(uv.y, 0, bottom - 2 * size.w));
}

float3 eye_with(float2 uv, float z) {
    float2 ndc = float2(uv.x * 2 - 1, 1 - uv.y * 2);
    float2 slope = (ndc - screen.yw) / screen.xz * -z;
    return float3((slope.x - lens.y * z) / lens.x, (slope.y - lens.w * z) / lens.z, z);
}

float3 eye_at(float2 uv, float depth) {
    return eye_with(uv, max(eye_depth(depth), -40000));
}

// The further a sample is from its pixel, the coarser the depth it needs: reading the full one all over the screen is slow.
float coarseness(float2 away) {
    return clamp(log2(max(length(away * size.xy), 1) / 24), 0, 5);
}

float3 far_eye(float2 uv, float2 away) {
    return eye_with(uv, far_depth.SampleLevel(linear_clamp, uv, coarseness(away)));
}

float2 uv_of(float3 eye) {
    float2 clip = float2(lens.x * eye.x + lens.y * eye.z, lens.z * eye.y + lens.w * eye.z) / -eye.z;
    float2 ndc = clip * screen.xz + screen.yw;
    return float2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
}

float2 centered(float2 uv) {
    return (floor(uv * size.xy + 0.25) + 0.5) * size.zw;
}

float depth_at(float2 uv) {
    return scene_depth(depth_source.SampleLevel(linear_clamp, centered(uv), 0));
}

float3 eye_here(float2 uv) {
    return eye_at(uv, depth_at(uv));
}

float3 to_world(float3 eye) {
    return mul(world_from_eye, float4(eye, 1)).xyz;
}

float3 turn_to_world(float3 eye) {
    return mul((float3x3)world_from_eye, eye);
}

float3 turn_to_eye(float3 world) {
    return mul(world, (float3x3)world_from_eye);
}

float dither(float2 pixel) {
    return frac(52.9829189 * frac(dot(pixel, float2(0.06711056, 0.00583715))));
}

float hash2(float2 p) {
    float3 q = frac(float3(p.xyx) * 0.1031);
    q += dot(q, q.yzx + 33.33);
    return frac((q.x + q.y) * q.z);
}

float hash3(float3 p) {
    p = frac(p * 0.1031);
    p += dot(p, p.zyx + 31.32);
    return frac((p.x + p.y) * p.z);
}

float noise2(float2 p) {
    float2 i = floor(p);
    float2 f = frac(p);
    f = f * f * f * (f * (f * 6 - 15) + 10);
    return lerp(lerp(hash2(i), hash2(i + float2(1, 0)), f.x), lerp(hash2(i + float2(0, 1)), hash2(i + 1), f.x), f.y);
}

float noise3(float3 p) {
    float3 i = floor(p);
    float3 f = frac(p);
    f = f * f * (3 - 2 * f);
    float a = lerp(lerp(hash3(i), hash3(i + float3(1, 0, 0)), f.x), lerp(hash3(i + float3(0, 1, 0)), hash3(i + float3(1, 1, 0)), f.x), f.y);
    float b = lerp(lerp(hash3(i + float3(0, 0, 1)), hash3(i + float3(1, 0, 1)), f.x), lerp(hash3(i + float3(0, 1, 1)), hash3(i + 1), f.x), f.y);
    return lerp(a, b, f.z);
}

float3 to_light(float3 c) {
    return pow(max(c, 0), 2.2);
}

float3 normal_here(float2 uv, float3 eye, float reach) {
    float2 step = size.zw * reach;
    float3 right = eye_here(uv + float2(step.x, 0)) - eye;
    float3 left = eye - eye_here(uv - float2(step.x, 0));
    float3 down = eye_here(uv + float2(0, step.y)) - eye;
    float3 up = eye - eye_here(uv - float2(0, step.y));
    float3 across = abs(right.z) < abs(left.z) ? right : left;
    // Below the picture lies what an older one left.
    bool last = uv.y + step.y > inside(uv + step).y;
    float3 along = !last && abs(down.z) < abs(up.z) ? down : up;
    return normalize(cross(along, across) + float3(0, 0, 1e-7));
}

float sun_tap(float3 world, int map) {
    float3 at = mul(sun_from_world[map], float4(world, 1)).xyz;
    return sun_map.SampleCmpLevelZero(sun_compare, float3(at.x * 0.5 + 0.5, 0.5 - at.y * 0.5, map), at.z);
}

int sun_map_for(float3 world) {
    float2 at = abs(mul(sun_from_world[0], float4(world, 1)).xy);
    return max(at.x, at.y) < 0.97 ? 0 : 1;
}

static const float2 near_disc[12] = {float2(0.2041, 0.0000), float2(-0.2607, 0.2388), float2(0.0399, -0.4547), float2(0.3286, 0.4286), float2(-0.6030, -0.1067), float2(0.5712, -0.3634), float2(-0.1911, 0.7107), float2(-0.3644, -0.7016), float2(0.7906, 0.2887), float2(-0.8224, 0.3395), float2(0.3965, -0.8472), float2(0.2930, 0.9341)};
// The first eight are spread over the whole disc: alone, they tell full light and full shadow.
static const float2 soft_disc[24] = {float2(-0.1843, 0.1689), float2(-0.4264, -0.0754), float2(-0.2577, -0.4961), float2(0.2803, -0.5991), float2(0.7325, -0.1610), float2(0.6340, 0.5343), float2(-0.0416, 0.9004), float2(-0.7948, 0.5530), float2(0.1443, 0.0000), float2(0.0282, -0.3215), float2(0.2324, 0.3031), float2(0.4039, -0.2569), float2(-0.1351, 0.5026), float2(0.5590, 0.2041), float2(-0.5816, 0.2401), float2(0.2072, 0.6605), float2(-0.6244, -0.3619), float2(-0.4470, 0.6359), float2(-0.1033, -0.7970), float2(-0.8532, 0.0353), float2(0.6223, -0.6193), float2(-0.5922, -0.7096), float2(0.9380, 0.1262), float2(0.2172, -0.9654)};

float sunlight(float3 world, float3 normal, float2 pixel) {
    int map = sun_map_for(world);
    float reach = map == 0 ? 450 : 2600;
    float texel = 2 * reach / 4096;
    world += normal * texel * 2.2 + sun.xyz * texel * 1.5;
    float3 at = mul(sun_from_world[map], float4(world, 1)).xyz;
    if (any(abs(at.xy) > 0.995)) {
        return 1;
    }
    float2 uv = float2(at.x * 0.5 + 0.5, 0.5 - at.y * 0.5);
    float2 turn;
    sincos(dither(pixel) * 2 * pi, turn.y, turn.x);
    float2x2 turned = float2x2(turn.x, -turn.y, turn.y, turn.x);
    float gap = 0;
    float found = 0;
    float search = 9 * unit / (2 * reach) * 0.5;
    for (int i = 0; i < 12; i++) {
        float2 to = uv + mul(turned, near_disc[i]) * search;
        float blocker = sun_map.SampleLevel(linear_clamp, float3(to, map), 0);
        if (blocker < at.z) {
            gap += at.z - blocker;
            found++;
        }
    }
    if (found == 0) {
        return 1;
    }
    if (found == 12 && gap / found * 6000 > 1.5 * unit) {
        return 0;
    }
    float soft = clamp(gap / found * 6000 * 0.030, 0.10 * unit, 2.2 * unit) / (2 * reach);
    soft = max(soft, 1.5 / 4096);
    float lit = 0;
    for (int k = 0; k < 8; k++) {
        lit += sun_map.SampleCmpLevelZero(sun_compare, float3(uv + mul(turned, soft_disc[k]) * soft, map), at.z);
    }
    if (lit == 0 || lit == 8) {
        return lit / 8;
    }
    for (int m = 8; m < 24; m++) {
        lit += sun_map.SampleCmpLevelZero(sun_compare, float3(uv + mul(turned, soft_disc[m]) * soft, map), at.z);
    }
    return lit / 24;
}

float2 relief_uv(float2 place) {
    float2 at = (place - relief.xy) / relief.z;
    return float2(at.x * 0.5 + 0.5, 0.5 - at.y * 0.5);
}

float relief_value(float2 uv, float mip) {
    float3 c = relief_source.SampleLevel(linear_clamp, uv, mip).rgb;
    return dot(c, float3(0.35, 0.50, 0.15)) + saturate((c.g - max(c.r, c.b)) * 6) * 0.30 + saturate((c.r - c.b) / max(c.r, 0.05) - 0.32) * 0.7;
}

float sand_height(float2 p) {
    float bend = noise2(p * 0.11) * 9 + noise2(p * 0.37) * 2.2;
    float ripple = 0.5 + 0.5 * sin(dot(p, float2(0.8, 0.6)) * 2.1 + bend);
    float dune = noise2(p * 0.16 + 7);
    return 0.05 + 0.40 * dune + 0.42 * pow(ripple, 1.4) * smoothstep(0.25, 0.65, noise2(p * 0.05 + 3)) + 0.12 * noise2(p * 1.9) + 0.05 * noise2(p * 5.3);
}

float height_main(Input input) : SV_Target {
    float2 uv = input.uv;
    float3 smooth_part = relief_source.SampleLevel(linear_clamp, uv, 3).rgb;
    float wood = smoothstep(0.34, 0.42, (smooth_part.r - smooth_part.b) / max(smooth_part.r, 0.05));
    float fine = relief_value(uv, lerp(1, 3, wood)) * lerp(1, 0.5, wood) + relief_value(uv, 5.5) * 0.5 * wood - relief_value(uv, 5.5);
    float wide = relief_value(uv, 3) - relief_value(uv, 7.5);
    float h = 0.45 + fine * 3.0 + wide * 3.6;
    float3 tint = relief_source.SampleLevel(linear_clamp, uv, 2).rgb;
    float green = saturate((tint.g - max(tint.r, tint.b)) * 9);
    h = lerp(h, 0.66 + fine * 0.5, green);
    int zone = int(switches.z + 0.5) / 100;
    if (zone == 1 || zone == 3 || zone == 4) {
        float3 c = relief_source.SampleLevel(linear_clamp, uv, 2).rgb;
        float sandy = smoothstep(0.34, 0.48, luma_of(c)) * saturate((c.r - c.b) * 6) * (1 - saturate((c.g - c.r) * 12 + 0.3));
        float2 place = relief.xy + float2(uv.x * 2 - 1, 1 - uv.y * 2) * relief.z;
        h = lerp(h, sand_height(place) + fine * 0.8, sandy);
    }
    return saturate(h);
}

struct Carved {
    float4 color : SV_Target0;
    float4 relief : SV_Target1;
    float depth : SV_Depth;
};

Carved relief_main(Input input) {
    Carved result;
    float depth = scene_depth(flat_depth.SampleLevel(linear_clamp, centered(input.uv), 0));
    float3 world = to_world(eye_at(input.uv, depth));
    float2 at = (world.xz - relief.xy) / relief.z;
    float edge = max(abs(at.x), abs(at.y));
    float2 uv = relief_uv(world.xz);
    float base = relief_depth.SampleLevel(linear_clamp, uv, 0) * 1200 + relief.w;
    float away = length(world - eye_place.xyz);
    bool covered = switches.x > 0 && water_source.SampleLevel(linear_clamp, input.uv, 0) >= depth;
    if (edge > 0.98 || covered || abs(base - world.y) > 0.05 + away * 0.002) {
        discard;
    }
    const float e = 0.6;
    float2 slope = (float2(relief_depth.SampleLevel(linear_clamp, relief_uv(world.xz + float2(e, 0)), 0) - relief_depth.SampleLevel(linear_clamp, relief_uv(world.xz - float2(e, 0)), 0),
                           relief_depth.SampleLevel(linear_clamp, relief_uv(world.xz + float2(0, e)), 0) - relief_depth.SampleLevel(linear_clamp, relief_uv(world.xz - float2(0, e)), 0)) * 1200) / (2 * e);
    if (dot(slope, slope) > 0.8) {
        discard;
    }
    float3 plane = normalize(float3(-slope.x, 1, -slope.y));
    float tall = mood_here().rough * smoothstep(0.98, 0.70, edge);
    float texel = 2 * relief.z / 2048;
    float lod = max(log2(away * size.w * 2 / (lens.z * texel)), 0);
    float3 view = (world - eye_place.xyz) / away;
    float sink = max(-dot(view, plane), 0.10);
    float3 start = world - view * (0.25 * tall / sink);
    float3 whole = view * (tall / sink);
    int steps = int(lerp(36, 14, saturate(sink * 1.4)));
    float before = 0;
    float before_gap = 1;
    float t = 1;
    for (int i = 1; i <= steps; i++) {
        float here = float(i) / steps;
        float gap = 1 - here - heights.SampleLevel(linear_clamp, relief_uv(start.xz + whole.xz * here), lod);
        if (gap <= 0) {
            t = lerp(before, here, before_gap / max(before_gap - gap, 1e-4));
            break;
        }
        before = here;
        before_gap = gap;
    }
    float3 hit = start + whole * t;
    float h = 1 - t;
    float3 top = hit + plane * ((0.75 - h) * tall);
    float3 top_eye = turn_to_eye(top - eye_place.xyz);
    float2 from = uv_of(top_eye);
    float3 seen = eye_at(from, scene_depth(flat_depth.SampleLevel(linear_clamp, centered(from), 0)));
    bool found = all(from > 0) && all(from < 1) && abs(to_world(seen).y - top.y) < 0.05 + away * 0.002 && abs(seen.z - top_eye.z) < 0.5 + away * 0.02;
    float3 c = found ? color_source.SampleLevel(linear_clamp, from, 0).rgb : relief_source.SampleLevel(linear_clamp, relief_uv(top.xz), lod).rgb;

    float reach = texel * max(exp2(lod), 1);
    float2 place = hit.xz;
    float2 tilt = float2(heights.SampleLevel(linear_clamp, relief_uv(place + float2(reach, 0)), lod) - heights.SampleLevel(linear_clamp, relief_uv(place - float2(reach, 0)), lod),
                         heights.SampleLevel(linear_clamp, relief_uv(place + float2(0, reach)), lod) - heights.SampleLevel(linear_clamp, relief_uv(place - float2(0, reach)), lod)) * tall / (2 * reach);
    float3 normal = normalize(float3(-slope.x - tilt.x, 1, -slope.y - tilt.y));
    float2 toward = sun.xz / max(sun.y, 0.25) * (1 - h) * tall;
    float hidden = 0;
    for (int k = 1; k <= 10; k++) {
        float part = k / 10.0;
        hidden = max(hidden, (heights.SampleLevel(linear_clamp, relief_uv(place + toward * part), lod) - (h + (1 - h) * part)) * (1.2 - part));
    }
    float cavity = smoothstep(-0.30, 0.06, h - heights.SampleLevel(linear_clamp, relief_uv(place), lod + 3.5));
    result.color = float4(c * lerp(0.58, 1, cavity), 1);
    result.relief = float4(normal.xz * 0.5 + 0.5, 1 - saturate(hidden * 5), 0.5 + 0.5 * h);
    float z = min(turn_to_eye(hit - eye_place.xyz).z, -0.01);
    result.depth = scene_depth(range.w + range.x * range.z + range.y * range.z / z);
    return result;
}

float depth_main(Input input) : SV_Target {
    return eye_here(input.uv).z;
}

float4 shade_main(Input input) : SV_Target {
    float2 uv = input.uv;
    float3 eye = eye_here(uv);
    if (-eye.z > sky_distance) {
        return float4(1, 1, 0.5, 1);
    }
    float3 normal = normal_here(uv, eye, 1.5);
    float3 world_normal = turn_to_world(normal);
    bool plant = plants_source.SampleLevel(linear_clamp, uv, 0) > 0.5;
    if (plant) {
        world_normal = float3(0, 1, 0);
        normal = turn_to_eye(world_normal);
    }
    bool shadows = sun.w > 0 && (parts.x & fx_shadows);
    float lit = shadows ? sunlight(to_world(eye), world_normal, input.position.xy) : 1;
    // Farther away this small shadow would be thinner than two pixels.
    if (shadows && lit > 0 && 0.9 * unit * lens.z * 0.5 * size.y > -eye.z * 2) {
        float3 way = turn_to_eye(sun.xyz);
        float start = dither(input.position.xy + 17);
        for (int s = 0; s < 10; s++) {
            float travel = (s + start) / 10;
            float3 at = eye + normal * 0.03 * unit + way * travel * 0.9 * unit;
            float2 to = uv_of(at);
            float gap = eye_here(to).z - at.z;
            if (gap > 0.04 * unit && gap < 0.5 * unit) {
                lit *= travel * 0.6;
                break;
            }
        }
    }
    if (mood_here().clouds > 0) {
        float3 world = to_world(eye);
        float2 drift = world.xz - sun.xz / sun.y * world.y - switches.w * float2(9, 6);
        lit *= 1 - 0.62 * smoothstep(0.52, 0.72, noise2(drift * 0.0052) * 0.72 + noise2(drift * 0.019) * 0.28);
    }
    return float4(lit, 1, dot(world_normal, sun.xyz) * 0.5 + 0.5, world_normal.y * 0.5 + 0.5);
}

// How much of the sky a point sees: soft enough for half the size.
float open_main(Input input) : SV_Target {
    float2 uv = input.uv;
    float3 eye = eye_here(uv);
    if (-eye.z > sky_distance) {
        return 1;
    }
    float3 normal = plants_source.SampleLevel(linear_clamp, uv, 0) > 0.5 ? turn_to_eye(float3(0, 1, 0)) : normal_here(uv, eye, 1.5);
    float turn = dither(input.position.xy + 5) * 2 * pi;
    float near_sum = 0;
    float far_sum = 0;
    const int kTaps = 14;
    float scale = lens.z / -eye.z * 0.5;
    float2 shape = float2(lens.x / lens.z * screen.x, screen.z);
    for (int i = 0; i < kTaps; i++) {
        float part = (i + 0.5) / kTaps;
        float angle = turn + i * 2.3999632;
        float2 way = float2(cos(angle), sin(angle)) * shape;
        float2 close = way * min(0.7 * unit * sqrt(part) * scale, 0.12);
        float3 a = far_eye(uv + close, close) - eye;
        float2 wide = way * min(5.0 * unit * sqrt(part) * scale, 0.25);
        float3 b = far_eye(uv + wide, wide) - eye;
        float a_length = length(a) + 1e-4;
        float b_length = length(b) + 1e-4;
        near_sum += saturate(dot(normal, a) / a_length - 0.15) * saturate(1 - a_length / (1.4 * unit));
        far_sum += saturate(dot(normal, b) / b_length - 0.2) * saturate(1 - b_length / (9.0 * unit));
    }
    return saturate(1 - near_sum * 2.4 / kTaps) * saturate(1 - far_sum * 2.6 / kTaps);
}

float4 soften_main(Input input) : SV_Target {
    float z = eye_here(input.uv).z;
    float4 sum = 0;
    float4 total = 0;
    float reach = clamp(lens.z * 0.5 * size.y * 0.16 * unit / -z / 3, 1.5, 14);
    for (int y = -2; y <= 2; y++) {
        for (int x = -2 + (y & 1); x <= 2; x += 2) {
            float2 fine = inside(input.uv + float2(x, y) * 1.4 * size.zw);
            float2 wide = inside(input.uv + float2(x, y) * 1.4 * size.zw * reach);
            float round = (x * x + y * y) * 1.96;
            float2 weight = float2(exp(-round * 0.22) * exp(-abs(eye_here(fine).z - z) * 8 / max(unit, -z * 0.1)),
                                   exp(-round * 0.10) * exp(-abs(eye_here(wide).z - z) * 8 / max(unit, -z * 0.1)));
            sum.rg += float2(more_source.SampleLevel(linear_clamp, fine, 0).r, open_source.SampleLevel(linear_clamp, fine, 0)) * weight.x;
            sum.ba += more_source.SampleLevel(linear_clamp, wide, 0).ba * weight.y;
            total += weight.xxyy;
        }
    }
    return sum / max(total, 1e-4);
}

float phase(float angle, float g) {
    return (1 - g * g) / (4 * pi * pow(max(1 + g * g - 2 * g * angle, 1e-4), 1.5));
}

float4 air_main(Input input) : SV_Target {
    Mood mood = mood_here();
    float3 eye = eye_here(input.uv);
    float3 way = turn_to_world(eye);
    float distance = length(way);
    way /= distance;
    float reach = min(distance, 260 * unit);
    const int kSteps = 40;
    float start = dither(input.position.xy);
    float facing = dot(way, sun.xyz);
    float glow = phase(facing, 0.72) * 1.6 + phase(facing, 0.2) * 0.8;
    float3 sum = 0;
    float clear = 1;
    float before = 0;
    for (int i = 0; i < kSteps; i++) {
        float part = (i + start) / kSteps;
        float travel = reach * part * part;
        float pace = travel - before;
        before = travel;
        float3 at = eye_place.xyz + way * travel;
        float thick = mood.haze * 2.2 * exp(-max(at.y - eye_place.y + 4 * unit, 0) / (38 * unit));
        float lit = sun.w > 0 ? sun_tap(at, sun_map_for(at)) : 0;
        float lost = exp(-thick * pace);
        float3 source = mood.sun * lit * glow * mood.shafts * 2.2 + mood.horizon * 0.11;
        sum += source * clear * (1 - lost) * 2.4;
        clear *= lost;
    }
    return float4(sum, clear);
}

float4 air_soften_main(Input input) : SV_Target {
    float z = eye_here(input.uv).z;
    float4 sum = 0;
    float total = 0;
    for (int y = -3; y <= 3; y++) {
        for (int x = -3; x <= 3; x++) {
            float2 uv = inside(input.uv + float2(x, y) * size.zw * 2);
            float weight = exp(-(x * x + y * y) * 0.10) * exp(-abs(eye_here(uv).z - z) * 3 / max(unit, -z * 0.2));
            sum += more_source.SampleLevel(linear_clamp, uv, 0) * weight;
            total += weight;
        }
    }
    return sum / max(total, 1e-4);
}

float3 sky_color(float3 way, Mood mood) {
    float up = saturate(way.y);
    float3 c = lerp(mood.horizon, mood.zenith, 1 - pow(1 - up, 3.2));
    float facing = saturate(dot(way, star.xyz));
    c += mood.star * (pow(facing, 6) * 0.035 + pow(facing, 80) * 0.16);
    return c;
}

static const float cloud_floor = 158 * unit;
static const float cloud_depth = 130 * unit;

// Flat below, round on top: the thicker the cloud, the higher it climbs.
float cloud_thickness(float3 at, float fine) {
    float height = (at.y - eye_place.y - cloud_floor) / cloud_depth;
    if (height < 0 || height > 1) {
        return 0;
    }
    float3 p = at / (62 * unit) + float3(switches.w * 0.010, 0, switches.w * 0.005);
    float shape = noise2(p.xz * 0.27) * 0.50 + noise2(p.xz * 0.71 + 7) * 0.32 + noise2(p.xz * 1.63 + 3) * 0.18;
    float heap = saturate((shape - mood_here().cover + 0.06) * 4.2);
    float body = saturate((pow(heap, 0.75) - height) * 2.6) * saturate(height * 10);
    if (body <= 0) {
        return 0;
    }
    float carve = abs(noise3(p * 2.1) * 2 - 1) * 0.42 + abs(noise3(p * 4.7) * 2 - 1) * 0.30;
    if (fine > 0) {
        carve += abs(noise3(p * 10.3) * 2 - 1) * 0.18 + noise3(p * 23) * 0.10;
    }
    return saturate(body - carve * (0.50 + 0.25 * height)) * 2.6;
}

float4 cloud_main(Input input) : SV_Target {
    Mood mood = mood_here();
    float3 eye = eye_here(input.uv);
    float3 way = normalize(turn_to_world(eye));
    if (-eye.z < sky_distance || mood.keep_sky > 0 || way.y < 0.03) {
        return float4(0, 0, 0, 1);
    }
    float low = cloud_floor;
    float high = low + cloud_depth;
    float from = low / way.y;
    float to = min(high / way.y, from + 560 * unit);
    const int kSteps = HIGH ? 52 : 34;
    float pace = (to - from) / kSteps;
    float start = dither(input.position.xy);
    float facing = dot(way, star.xyz);
    float glow = lerp(phase(facing, -0.15), phase(facing, 0.75), 0.45) * 4 * pi;
    float3 sum = 0;
    float clear = 1;
    for (int i = 0; i < kSteps && clear > 0.02; i++) {
        float3 at = eye_place.xyz + way * (from + (i + start) * pace);
        float thick = cloud_thickness(at, 1);
        if (thick <= 0) {
            continue;
        }
        float above = 0;
        for (int k = 1; k <= 4; k++) {
            above += cloud_thickness(at + star.xyz * k * k * 4 * unit, 0) * k;
        }
        float lit = exp(-above * 0.34) * 0.95 + exp(-above * 0.08) * 0.36;
        float height = saturate((at.y - eye_place.y - low) / (high - low));
        float3 color = mood.star * (1 - 0.45 * hour.x) * lit * (glow * 0.34 + 0.30) + lerp(lerp(mood.zenith, mood.horizon, 0.6) * 0.75 + 0.12 * mood.cloud, mood.cloud * 0.95, saturate(height * 1.3)) * 0.72;
        float lost = exp(-thick * pace * 0.020);
        sum += color * clear * (1 - lost);
        clear *= lost;
    }
    float far = smoothstep(0.07, 0.20, way.y);
    return float4(sum * far, lerp(1, clear, far));
}

float2 noise_slope(float2 p) {
    float2 i = floor(p);
    float2 f = frac(p);
    float2 u = f * f * f * (f * (f * 6 - 15) + 10);
    float2 du = 30 * f * f * (f * (f - 2) + 1);
    float a = hash2(i);
    float b = hash2(i + float2(1, 0));
    float c = hash2(i + float2(0, 1));
    float d = hash2(i + 1);
    return du * (float2(b - a, c - a) + (a - b - c + d) * u.yx);
}

float2 wave_slope(float2 p, float time, int octaves) {
    float2 slope = 0;
    p *= 0.20 / unit;
    float tall = 0.55;
    float2 drift = float2(0.5, 0.32) * time;
    for (int i = 0; i < octaves; i++) {
        slope += noise_slope(p + drift) * tall;
        slope += noise_slope(p * 1.13 - drift.yx * 0.8 + 31) * tall;
        p = float2(p.x * 1.5 - p.y * 1.1, p.x * 1.1 + p.y * 1.5);
        drift = drift.yx * float2(-1.25, 1.25);
        tall *= 0.72;
    }
    return slope * 0.5;
}

// Rings that the drops leave on still water.
float2 rings(float2 p) {
    float2 slope = 0;
    for (int i = 0; i < 2; i++) {
        float2 q = p * (1 + 0.6 * i) + 13.7 * i;
        float2 cell = floor(q);
        float clock = switches.w * 1.6 + hash2(cell + 7.1 * i) * 9;
        float2 spot = 0.3 + 0.4 * float2(hash2(cell + floor(clock) * 3.7), hash2(cell + floor(clock) * 5.3 + 41));
        float2 off = frac(q) - spot;
        float away = length(off);
        float part = frac(clock);
        slope += off / max(away, 0.02) * sin((away - part * 0.42) * 46) * exp(-pow((away - part * 0.42) * 16, 2)) * (1 - part);
    }
    return slope * weather.x;
}

float caustic(float2 p, float time) {
    p /= 2.4 * unit;
    float2 q = p;
    float bright = 0;
    for (int i = 0; i < 4; i++) {
        float t = time * (0.55 + 0.1 * i);
        q = p + float2(cos(t - q.x) + sin(t + q.y), sin(t - q.y) + cos(t + q.x)) * 0.9;
        bright += 1 / max(length(float2(sin(q.x + t), cos(q.y + t)) * 3.0), 0.12);
    }
    return pow(saturate(bright / 11), 2.2) * 3.2;
}

float water_here(float2 uv) {
    return water_source.SampleLevel(linear_clamp, centered(uv), 0);
}

float3 water_eye(float2 uv, float3 other) {
    float depth = water_here(uv);
    return depth > 0 ? eye_at(uv, depth) : other;
}

float3 sunlit(float3 c, float3 normal, float lit, float open, float facing, float even, Mood mood) {
    facing = lerp(facing, sun.y * 0.5 + 0.5, smoothstep(0.5, 0.8, normal.y) * even);
    float3 warm = mood.sun * lit * (0.12 + 0.98 * smoothstep(0.40, 0.98, facing));
    float3 cool = mood.shade * open * (0.72 + 0.38 * normal.y);
    float3 bounce = float3(0.10, 0.09, 0.05) * open * saturate(0.6 - normal.y * 0.5);
    return c * (warm + cool + bounce);
}

float4 reflected(float3 eye, float3 way, float2 pixel) {
    float travel = (0.3 + 0.2 * dither(pixel)) * unit;
    float before = 0;
    for (int i = 0; i < 64; i++) {
        float3 at = eye + way * travel;
        float2 to = uv_of(at);
        if (at.z > -0.1 * unit || any(to < 0) || any(to > 1)) {
            break;
        }
        float seen = eye_here(to).z;
        float gap = seen - at.z;
        if (gap > 0 && gap < 1.2 * unit + travel * 0.30) {
            float low = before;
            float high = travel;
            for (int r = 0; r < 6; r++) {
                float middle = (low + high) * 0.5;
                float3 probe = eye + way * middle;
                if (eye_here(uv_of(probe)).z > probe.z) {
                    high = middle;
                } else {
                    low = middle;
                }
            }
            to = uv_of(eye + way * high);
            float2 edge = saturate(min(to, 1 - to) * 9);
            float z = eye_here(to).z;
            if (-z > sky_distance) {
                break;
            }
            Mood mood = mood_here();
            float4 shade = shade_source.SampleLevel(linear_clamp, to, 0);
            float3 c = to_light(color_source.SampleLevel(linear_clamp, inside(to), 0).rgb);
            return float4(sunlit(c, float3(0, shade.a * 2 - 1, 0), shade.r, shade.g, shade.b, 0.85, mood), edge.x * edge.y);
        }
        before = travel;
        travel = travel * 1.10 + 0.08 * unit;
    }
    return 0;
}

float3 water_color(float2 uv, float depth, float2 pixel, Mood mood, out float level) {
    float3 eye = eye_at(uv, depth);
    float2 step = size.zw * 5;
    float3 across = water_eye(uv + float2(step.x, 0), eye) - water_eye(uv - float2(step.x, 0), eye);
    float3 along = water_eye(uv + float2(0, step.y), eye) - water_eye(uv - float2(0, step.y), eye);
    float3 flat_normal = cross(along, across);
    flat_normal = turn_to_world(flat_normal / max(length(flat_normal), 1e-6));
    bool whole = min(min(water_here(uv + float2(step.x, 0)), water_here(uv - float2(step.x, 0))), min(water_here(uv + float2(0, step.y)), water_here(uv - float2(0, step.y)))) > 0;
    level = smoothstep(0.90, 0.97, flat_normal.y);
    if (!whole && level < 1) {
        level = flat_normal.y > 0.4 ? 1 : 0;
    }
    float3 world = to_world(eye);
    float3 view = normalize(world - eye_place.xyz);
    float distance = length(world - eye_place.xyz);
    float calm = saturate(1 - distance / (420 * unit));
    float2 slope = wave_slope(world.xz, switches.w, 6) * lerp(0.05, 0.22, calm);
    float churn = 0;
    if (switches.y > 0) {
        // Where falling water lands the surface boils.
        float reach = lens.z * unit / max(-eye.z, 1);
        for (int i = 0; i < 3; i++) {
            churn += falls_source.SampleLevel(linear_clamp, centered(uv - float2(0, 0.10 * i * reach)), clamp(log2(reach * size.y * 0.16), 1, 7)).a * 0.4;
        }
        slope += (float2(noise2(world.xz * 0.9 + switches.w * 4), noise2(world.xz * 0.9 + 37 - switches.w * 4)) - 0.5) * 0.7 * saturate(churn * 2);
    }
    if (weather.x > 0 && distance < 60 * unit) {
        slope += rings(world.xz * 0.45) * 0.30 * saturate(1 - distance / (60 * unit));
    }
    float3 normal = normalize(float3(-slope.x, 1, -slope.y));

    float2 bent = inside(uv + slope * float2(0.35, 0.5) * saturate(6 * unit / distance));
    float behind_depth = behind_depth_source.SampleLevel(linear_clamp, centered(bent), 0);
    if (behind_depth > depth) {
        bent = uv;
        behind_depth = behind_depth_source.SampleLevel(linear_clamp, centered(uv), 0);
    }
    float3 bed = to_world(eye_at(bent, behind_depth));
    float thick = min(length(bed - world), 300 * unit);
    float drop = max(world.y - bed.y, 0);
    float lit = sunlight(world, float3(0, 1, 0), pixel);
    float3 below = to_light(behind_source.SampleLevel(linear_clamp, inside(bent), 0).rgb);
    float glitter = caustic(bed.xz + sun.xz / max(sun.y, 0.2) * drop, switches.w);
    below *= mood.sun * lit * (0.55 + glitter * exp(-drop / (5 * unit))) + mood.shade;
    float3 clear = exp(-thick / unit * float3(0.42, 0.105, 0.085));
    float3 body = mood.deep * (mood.sun * (0.35 + 0.65 * lit) + mood.shade) * 1.15;
    float crest = saturate(dot(slope, normalize(sun.xz + 1e-4)) * 4 + 0.3);
    body += float3(0.0, 0.11, 0.10) * crest * lit * luma_of(mood.sun) * pow(saturate(1 + dot(view, normal)), 2);
    float3 inner = below * clear + body * (1 - clear);

    float3 way = reflect(view, normal);
    way.y = abs(way.y);
    float3 sky = sky_color(way, mood);
    float4 cast = reflected(eye, turn_to_eye(way), pixel);
    float3 mirror = lerp(sky, cast.rgb, cast.a);
    float fresnel = 0.03 + 0.97 * pow(1 - saturate(dot(-view, normal)), 5);
    fresnel = lerp(fresnel, 1, 0.06);
    float3 color = lerp(inner, mirror, fresnel);

    float3 middle = normalize(sun.xyz - view);
    float shine = saturate(dot(middle, normal));
    color += mood.sun * lit * (pow(shine, 1400) * 22 + pow(shine, 260) * 0.35);

    float edge = drop / (0.75 * unit);
    float froth = noise2(world.xz / (0.20 * unit) + slope * 3 + switches.w * 0.25) * 0.6 + noise2(world.xz / (0.08 * unit) - switches.w * 0.4) * 0.4;
    float band = saturate(1 - edge) * (0.65 + 0.35 * sin(edge * 9 - switches.w * 1.6));
    float foam = smoothstep(0.38, 0.88, froth * 0.55 + band * 0.62) * saturate(1.15 - edge) * saturate(drop * 2);
    if (churn > 0.02) {
        float boil = noise2(world.xz / (0.16 * unit) + float2(switches.w * 1.7, -switches.w * 1.3)) * 0.6 + froth * 0.5;
        foam = max(foam, smoothstep(0.55, 0.85, boil * 0.7 + churn * 1.1) * saturate(churn * 4));
    }
    color = lerp(color, 0.72 * (mood.sun * lit * 0.55 + mood.shade), foam * 0.85);
    return color;
}

float3 falls_eye(float2 uv, float3 other) {
    float depth = falls_depth.SampleLevel(linear_clamp, centered(uv), 0);
    return depth > 0 ? eye_at(uv, depth) : other;
}

// Falling water: strands that stretch as they fall, white where they break, with the rock behind seen bent through the clear parts.
float4 falls_color(float2 uv, float depth, float2 pixel, Mood mood, float cover, float soft, float steep) {
    float3 eye = eye_at(uv, depth);
    float3 world = to_world(eye);
    float3 right = normalize(turn_to_world(float3(1, 0, 0)) * float3(1, 0, 1));
    float3 view = normalize(world - eye_place.xyz);
    float time = switches.w;
    float3 spot = world / unit;
    float2 bend = float2(noise3(float3(spot.xz * 1.1, spot.y * 0.5 + time * 0.9)), noise3(float3(spot.zx * 1.1 + 9, spot.y * 0.5 + time * 0.9))) - 0.5;
    float2 place = spot.xz + bend * 0.35;
    float strands = noise3(float3(place * 5.5, spot.y * 0.55 + time * 2.0));
    float beside = noise3(float3((place + right.xz * 0.05) * 5.5, spot.y * 0.55 + time * 2.0));
    float fine = noise3(float3(place * 16, spot.y * 1.6 + time * 4.2));
    float thread = noise3(float3(place * 38, spot.y * 3.4 + time * 8.0));
    float drops = noise3(float3(spot.xz * 34, spot.y * 9.0 + time * 15.0));
    float gusts = noise3(float3(spot.xz * 1.8, spot.y * 1.3 + time * 3.4));
    float sheet = strands * 0.40 + fine * 0.34 + thread * 0.26;
    float slope = (beside - strands) * 3 + (fine - thread) * 1.0;
    float white = smoothstep(0.42, 0.74, sheet + (soft - 0.6) * 0.16 + (gusts - 0.5) * 0.30) * steep * 0.92;

    float lit = sunlight(world, normalize(-view * float3(1, 0, 1) + float3(0, 0.3, 0)), pixel);
    float3 light = mood.sun * lit * 0.75 + mood.shade * 1.25;
    float2 bent = inside(uv + float2(slope * 0.022, slope * 0.008) * saturate(8 * unit / max(-eye.z, 1)));
    float3 behind = to_light(color_source.SampleLevel(linear_clamp, bent, 0).rgb) * (mood.sun * lit * 0.5 + mood.shade) * float3(0.55, 0.82, 0.92);
    float3 body = behind * 0.75 + mood.deep * light * 0.55;
    float3 normal = normalize(-view * float3(1, 0, 1) + right * slope * 1.6 + float3(0, 0.35, 0));
    float3 mirror = sky_color(reflect(view, normal), mood);
    body = lerp(body, mirror, 0.06 + 0.5 * pow(1 - saturate(dot(-view, normal)), 4));
    float through = pow(saturate(dot(view, sun.xyz)), 3) * lit;
    float3 color = lerp(body, 0.80 * light + mood.sun * through * 0.5, white);
    color += mood.sun * lit * pow(saturate(dot(normalize(sun.xyz - view), normal)), 90) * 2.5;
    color += mood.sun * lit * step(0.93, drops) * white * 1.2;
    float ragged = smoothstep(0.06, 0.24, cover * (0.1 + 1.5 * sheet));
    return float4(color, ragged * lerp(0.62, 0.96, white) * lerp(0.45, 1, steep));
}

float cloudy(float3 p, int octaves) {
    float sum = 0;
    float tall = 0.5;
    for (int i = 0; i < octaves; i++) {
        sum += noise3(p) * tall;
        p = float3(p.y * 1.7 + p.z * 1.1, p.z * 1.7 - p.x * 1.1, p.x * 1.9 + p.y * 0.6) + 5.3;
        tall *= 0.52;
    }
    return sum;
}

float3 stars(float3 way, float fineness, float rare, float size_of) {
    float3 p = way * fineness;
    float3 cell = floor(p);
    float seed = hash3(cell);
    if (seed < rare) {
        return 0;
    }
    float3 spot = cell + 0.5 + (float3(hash3(cell + 3.1), hash3(cell + 7.7), hash3(cell + 11.9)) - 0.5) * 0.5;
    float3 off = p - normalize(spot) * fineness;
    float away = length(off);
    float warm = hash3(cell + 19.3);
    float big = pow(hash3(cell + 23.9), 6);
    float twinkle = 0.65 + 0.35 * sin(switches.w * (1.5 + 4 * warm) + seed * 900);
    float3 color = lerp(float3(0.55, 0.72, 1.35), float3(1.35, 0.85, 0.60), warm * warm);
    float3 side = normalize(cross(way, float3(0, 1, 0.01)));
    float3 over = cross(side, way);
    float a = abs(dot(off, side));
    float b = abs(dot(off, over));
    float cross_light = big * (exp(-a * 60) * exp(-b * 7) + exp(-b * 60) * exp(-a * 7));
    return color * twinkle * (exp(-away * away / (size_of * (0.4 + 2.5 * big))) * (0.8 + 7 * big) + cross_light * 3);
}

float fold(float x) {
    return abs(frac(x) - 0.5);
}

float curtain(float2 p, float time) {
    float stretch = 1.8;
    float sum = 0;
    float weight = 2.5;
    float2 q = p;
    for (int i = 0; i < 4; i++) {
        float2 bend = float2(fold(q.x + fold(q.y)), fold(q.y + fold(q.x)));
        float s, k;
        sincos(time * 0.10 + i, s, k);
        bend = float2(bend.x * k - bend.y * s, bend.x * s + bend.y * k);
        p -= bend / weight;
        q = float2(q.x * 0.95 - q.y * 0.30, q.x * 0.30 + q.y * 0.95) * 1.35;
        weight *= 0.45 + 0.01 * i;
        stretch *= 1.45;
        sum += fold(p.x + fold(p.y)) / stretch * 2.2;
        p = float2(-p.x * 0.95 + p.y * 0.3, -p.x * 0.3 - p.y * 0.95);
    }
    return clamp(1 / pow(max(sum * 29, 1e-3), 1.3), 0, 0.55);
}

// A clear night: a river of stars, a shooting one now and then, the moon, and curtains of light over the coldest places.
float3 night_sky(float3 way, Mood mood) {
    float time = switches.w;
    float up = max(way.y, 0);
    float open = smoothstep(0.01, 0.16, up);
    float3 pole = normalize(float3(0.62, 0.42, -0.50));
    float warp = cloudy(way * 2.1, 3);
    float across = dot(way, pole) + (warp - 0.45) * 0.16;
    float band = exp(-across * across * 24);
    float dust = smoothstep(0.36, 0.66, cloudy(way * 6.5 + warp * 2, 5));
    float3 c = band * lerp(float3(0.060, 0.085, 0.210), float3(0.210, 0.130, 0.170), smoothstep(0.35, 0.60, warp)) * (1 - dust * 0.85);
    c += stars(way, 34, 0.80, 0.0035) * 1.3 + stars(way, 90, 0.80, 0.009) * 0.5 + stars(way, 170, 0.90 - band * 0.45, 0.020) * 0.35;
    float clock = time * 0.11;
    float turn = floor(clock);
    float part = frac(clock) * 8;
    if (part < 1) {
        float3 from = normalize(float3(hash2(float2(turn, 1)) - 0.5, 0.35 + 0.4 * hash2(float2(turn, 5)), hash2(float2(turn, 9)) - 0.5));
        float3 along = normalize(cross(from, float3(hash2(float2(turn, 13)) - 0.5, 0.9, hash2(float2(turn, 17)) - 0.5)));
        along = along.y > 0 ? -along : along;
        float3 rest = way - from;
        float run = dot(rest, along);
        float head = part * 0.75;
        float tail = saturate(1 - (head - run) / 0.28) * (run < head);
        c += float3(0.9, 1.0, 1.3) * 3 * tail * tail * exp(-length(rest - along * run) * 420) * sin(part * pi) * (dot(way, from) > 0);
    }
    if (mood.sky == winter || mood.sky == peaks) {
        float3 glow = 0;
        for (int i = 0; i < 18; i++) {
            float level = i * 50.0 / 18;
            float2 at = (way * ((0.8 + pow(level, 1.4) * 0.002) / (up * 2 + 0.4))).zx;
            glow += (sin(1 - float3(2.15, -0.5, 1.2) + level * 0.043) * 0.5 + 0.5) * curtain(at * 1.15 + 3, time) * exp2(-level * 0.065 - 2.5) * smoothstep(0, 5, level) * 50.0 / 18;
        }
        c += glow * 0.85 * smoothstep(0.04, 0.16, up);
    }
    c *= open;

    float toward = dot(way, star.xyz);
    float3 side = normalize(cross(star.xyz, float3(0, 1, 0)));
    float2 disc = float2(dot(way, side), dot(way, cross(side, star.xyz))) / 0.052;
    float far = dot(disc, disc);
    if (toward > 0 && hour.x > 0.98) {
        c += float3(0.45, 0.60, 0.95) * (0.20 * exp(-max(sqrt(far) - 1, 0) * 1.1) + 0.05 * exp(-max(sqrt(far) - 1, 0) * 0.22));
        if (far < 1.05) {
            float3 ball = float3(disc, sqrt(saturate(1 - far)));
            float seas = smoothstep(0.40, 0.54, cloudy(ball * 1.9 + 8, 4));
            float3 rock = lerp(float3(1.25, 1.22, 1.12), float3(0.62, 0.66, 0.76), seas) * (0.55 + 0.9 * cloudy(ball * 3.4 + 3, 5));
            c = lerp(c, rock * 1.25, smoothstep(1.05, 0.96, far));
        }
    }
    return c;
}

// The sky of every other place: silver veils, far banks of clouds, a real sun, and what belongs to each world.
float3 grand_sky(float3 way, Mood mood) {
    float time = switches.w;
    float up = max(way.y, 0);
    float facing = dot(way, star.xyz);
    float3 c = sky_color(way, mood);
    float low = exp(-up * 7);
    c += mood.star * low * pow(saturate(facing * 0.5 + 0.5), 5) * lerp(mood.sky == dusk ? 0.55 : mood.sky == desert ? 0.30 : 0.12, 0.55, hour.y);
    c += mood.star * (exp(-acos(clamp(facing, -1, 1)) * 9) * 0.55 + exp(-acos(clamp(facing, -1, 1)) * 32) * 1.3);

    float clear = 1 - max(max(weather.x, weather.y), weather.z);
    float evening = max(mood.sky == dusk, hour.y) * clear;
    if (evening > 0) {
        c = lerp(c, float3(0.62, 0.16, 0.36), exp(-pow((up - 0.24) * 6.5, 2)) * 0.50 * evening);
        c += (stars(way, 34, 0.84, 0.0035) + stars(way, 90, 0.86, 0.009) * 0.4) * smoothstep(0.28, 0.70, up) * 0.9 * evening;
    }
    if (hour.x * clear > 0) {
        c += night_sky(way, mood) * hour.x * clear;
    }

    // High veils, combed by the wind.
    float2 veil = way.xz / (up + 0.10);
    veil = float2(veil.x * 0.8 + veil.y * 0.6, veil.y * 0.8 - veil.x * 0.6);
    float bend = cloudy(float3(veil * 0.5, 3), 3);
    float comb = cloudy(float3(veil.x * 0.55 + time * 0.004 + bend, veil.y * 2.6 + bend * 2.2, 7), 5);
    float wisp = smoothstep(0.46, 0.86, comb) * smoothstep(0.03, 0.25, up);
    float silver = 0.55 + 1.5 * pow(saturate(facing), 10);
    c = lerp(c, (mood.star * 0.34 * silver + mood.cloud * 0.35), wisp * 0.62 * (1 - 0.65 * hour.x));

    // Banks of clouds standing far away.
    float2 around = normalize(way.xz);
    float3 spot = float3(around * 3.2, 0);
    float tall = 0.03 + 0.36 * pow(saturate(cloudy(spot * 0.9 + float3(time * 0.002, 0, 4), 3) * 1.5 - 0.28), 1.5);
    float3 puff = float3(around * 15, up * 24) + float3(time * 0.004, 0, 11);
    float body = cloudy(puff, 6);
    float lit_side = cloudy(puff + float3(star.xz * 0.35, star.y * 0.55), 5);
    float bank = smoothstep(0.0, 0.012, tall + (body - 0.45) * 0.20 - up);
    float shine = saturate((body - lit_side) * 4.5 + 0.42 + up * 1.4);
    float3 bank_color = lerp(lerp(mood.horizon, mood.cloud, 0.45) * 0.78, mood.cloud * 0.55 + mood.star * 0.36, shine);
    bank_color += mood.star * pow(saturate(facing), 12) * 0.35 * (1 - bank * 0.6);
    c = lerp(c, lerp(bank_color, mood.horizon, low * 0.30), bank * 0.94 * smoothstep(-0.04, 0.03, way.y));

    float away = acos(clamp(facing, -1, 1));
    float day = (1 - hour.x) * (1 - hour.y) * clear;
    if (mood.sky == winter && day > 0) {
        float3 plain = c;
        // Ice in the air: a ring round the sun and its two mock suns.
        float ring = away - 0.384;
        c += float3(1.00, 0.86, 0.72) * exp(-pow((ring + 0.006) * 80, 2)) * 0.26 + float3(0.62, 0.80, 1.05) * exp(-pow(max(ring, 0) * 16, 2)) * step(0, ring) * 0.10;
        float level = exp(-pow((way.y - star.y) * 22, 2));
        c += float3(1.15, 0.88, 0.62) * level * exp(-pow(ring * 30, 2)) * 1.1;
        c = lerp(plain, c, day);
    }
    if (mood.sky == spring || mood.sky == tropics) {
        float3 shower = normalize(float3(-star.x, -0.22, -star.z));
        float angle = degrees(acos(clamp(dot(way, shower), -1, 1)));
        float first = (angle - 40.2) / 2.4;
        float second = (53.6 - angle) / 3.4;
        float3 bow = saturate(1 - abs(first - float3(0.88, 0.50, 0.14)) * float3(2.6, 2.8, 2.8)) * step(0, first) * step(first, 1.3);
        bow += saturate(1 - abs(second - float3(0.88, 0.50, 0.14)) * 2.6) * 0.30 * step(0, second) * step(second, 1.3);
        c += bow * smoothstep(0.0, 0.08, way.y) * smoothstep(0.62, 0.20, way.y) * (mood.sky == spring ? 0.42 : 0.22) * day;
    }
    if (mood.sky == desert || mood.sky == peaks || mood.sky == dusk) {
        // A pale moon in the daylight.
        float3 moon = normalize(float3(-star.x * 0.9 + star.z * 0.5, mood.sky == dusk ? 0.55 : 0.48, -star.z * 0.9 - star.x * 0.5));
        float3 side = normalize(cross(moon, float3(0, 1, 0)));
        float2 disc = float2(dot(way, side), dot(way, cross(side, moon))) / 0.062;
        float far = dot(disc, disc);
        if (dot(way, moon) > 0 && far < 1) {
            float3 ball = float3(disc, sqrt(1 - far));
            float light = saturate(dot(ball, normalize(float3(0.7, 0.3, 0.45))) * 1.3) * (0.55 + 0.7 * cloudy(ball * 3 + 3, 4));
            c += float3(0.85, 0.88, 1.0) * light * 0.55 * smoothstep(1, 0.90, far) * (1 - hour.x) * clear;
        }
    }
    return c;
}

// The sky of the dream world: nebulas, a galaxy, twinkling and falling stars, a great moon, aurora curtains and a sea of glowing clouds.
float3 dream_sky(float3 way, float2 pixel, int steps) {
    float time = switches.w;
    float up = way.y;
    float3 c = lerp(float3(0.42, 0.11, 0.40), float3(0.075, 0.030, 0.240), smoothstep(-0.05, 0.14, up));
    c = lerp(c, float3(0.004, 0.007, 0.050), smoothstep(0.08, 0.60, up));
    c += float3(1.1, 0.38, 0.26) * 0.42 * exp(-max(up, 0) * 20);

    float3 drift = float3(time * 0.004, 0, time * 0.003);
    float warp = cloudy(way * 2.1 + drift, 3);
    float gas = cloudy(way * 3.2 + warp * 2.2 + 9, 5);
    float veil = cloudy(way * 4.5 - warp * 1.6 + 21, 4);
    float open = smoothstep(-0.02, 0.14, up);
    c += float3(0.95, 0.16, 0.62) * pow(saturate(gas * 2.3 - 1.02), 2) * 1.6 * open;
    c += float3(0.06, 0.48, 0.95) * pow(saturate(veil * 2.4 - 1.10), 2) * 1.5 * open;

    float3 pole = normalize(float3(0.62, 0.42, -0.50));
    float across = dot(way, pole) + (warp - 0.45) * 0.14;
    float band = exp(-across * across * 26);
    float dust = smoothstep(0.38, 0.66, cloudy(way * 6.5 + warp * 2, 5));
    float heart = pow(saturate(dot(way, normalize(float3(-0.55, 0.45, 0.10)))), 5);
    c += band * (float3(0.42, 0.40, 0.95) * 0.50 + float3(1.5, 0.85, 0.75) * heart * 0.9) * (1 - dust * 0.80) * open;

    float clear = smoothstep(0.02, 0.14, up);
    c += (stars(way, 34, 0.80, 0.0035) * 1.8 + stars(way, 90, 0.80, 0.009) * 0.55 + stars(way, 170, 0.90 - band * 0.45, 0.020) * 0.35) * clear;

    for (int n = 0; n < 3; n++) {
        float clock = time * 0.17 + n * 0.37;
        float turn = floor(clock);
        float part = frac(clock) * 5;
        if (part < 1) {
            float3 from = normalize(float3(hash2(float2(turn, n)) - 0.5, 0.35 + 0.4 * hash2(float2(turn, n + 5)), hash2(float2(turn, n + 9)) - 0.5));
            float3 along = normalize(cross(from, float3(hash2(float2(turn, n + 13)) - 0.5, 0.9, hash2(float2(turn, n + 17)) - 0.5)));
            along = along.y > 0 ? -along : along;
            float3 rest = way - from;
            float run = dot(rest, along);
            float head = part * 0.75;
            float aside = length(rest - along * run);
            float tail = saturate(1 - (head - run) / 0.28) * (run < head);
            c += float3(0.9, 1.0, 1.3) * 5 * tail * tail * exp(-aside * 420) * sin(part * pi) * (dot(way, from) > 0);
        }
    }

    float3 moon = normalize(float3(-0.42, 0.21, -0.72));
    float toward = dot(way, moon);
    float3 m_side = normalize(cross(moon, float3(0, 1, 0)));
    float3 m_up = cross(m_side, moon);
    const float radius = 0.15;
    float2 disc = float2(dot(way, m_side), dot(way, m_up)) / radius;
    float far = dot(disc, disc);
    c += toward > 0 ? float3(0.75, 0.62, 1.05) * (0.55 * exp(-max(sqrt(far) - 1, 0) * 1.9) + 0.14 * exp(-max(sqrt(far) - 1, 0) * 0.45)) : 0;
    if (toward > 0 && far < 1.02) {
        float3 ball = float3(disc, sqrt(saturate(1 - far)));
        float pits = cloudy(ball * 3.4 + 3, 5);
        float seas = smoothstep(0.40, 0.54, cloudy(ball * 1.9 + 8, 4));
        float light = saturate(dot(ball, normalize(float3(0.55, 0.35, 0.72))) * 1.25 + 0.06);
        float3 ground_color = lerp(float3(1.10, 0.95, 1.00), float3(0.42, 0.36, 0.72), seas) * (0.25 + 1.3 * pits);
        c = lerp(c, ground_color * light * 1.35 + float3(0.10, 0.07, 0.22), smoothstep(1.02, 0.96, far));
    }

    if (up > 0.02) {
        float3 glow = 0;
        float3 mean = 0;
        float start = dither(pixel);
        float pace = 50.0 / steps;
        for (int i = 0; i < steps; i++) {
            float level = (i + start) * pace;
            float height = 0.8 + pow(level, 1.4) * 0.002;
            float2 at = (way * (height / (up * 2 + 0.4))).zx;
            float light = curtain(at * 1.15 + 3, time);
            float3 color = (sin(1 - float3(2.15, -0.5, 1.2) + level * 0.043) * 0.5 + 0.5) * light;
            color = lerp(color, float3(0.85, 0.25, 1.0) * light, smoothstep(18, 44, level) * 0.75);
            mean = lerp(mean, color, 1 - pow(0.5, pace));
            glow += mean * exp2(-level * 0.065 - 2.5) * smoothstep(0, 5, level) * pace;
        }
        c += glow * 1.75 * smoothstep(0.02, 0.12, up);
    }

    float sea = smoothstep(0.17, 0.0, up + 0.01);
    if (sea > 0) {
        float3 at = way / (up > -0.05 ? up + 0.16 : 0.06 - up);
        float puff = cloudy(float3(at.x * 1.3 + time * 0.012, 2.0, at.z * 1.3), 5);
        float above = cloudy(float3(at.x * 1.3 + time * 0.012 + moon.x * 0.25, 2.0, at.z * 1.3 + moon.z * 0.25), 4);
        float thick = smoothstep(0.62 - sea * 0.42, 0.90 - sea * 0.35, puff);
        float rim = saturate((puff - above) * 4 + 0.35);
        float3 fluff = lerp(float3(0.30, 0.14, 0.46), float3(1.35, 0.72, 0.98), rim) + float3(0.25, 0.30, 0.75) * pow(saturate(toward), 4);
        c = lerp(c, fluff * 0.85, thick * 0.9);
    }
    return pow(c, 1.28) * 0.92;
}

// The gold of the evening, then drops and flakes between the eye and what it sees: curtains at a few distances, the nearest first.
float3 falling(float3 c, float3 way, float far, Mood mood) {
    c *= lerp(1, float3(1.16, 0.98, 0.80), hour.y * hour.w * (1 - max(weather.x, weather.y)));
    float most = max(weather.x, weather.y);
    if (most <= 0) {
        return c;
    }
    bool snows = weather.y > weather.x;
    float rise = way.y / max(length(way.xz), 0.12);
    float around = atan2(way.x, way.z) / (2 * pi) + 0.5;
    float time = switches.w;
    float wet = 0;
    for (int i = 0; i < 6; i++) {
        float away = snows ? 15 * pow(1.75, i) : 24 * pow(1.6, i);
        if (far < away) {
            break;
        }
        float columns = floor(away * (snows ? 3.2 : 12));
        float fall = snows ? 1.7 : 0.10 * away + 7;
        float y = (rise * away + eye_place.y) / fall + time * (snows ? 4.2 : 46) / fall;
        float x = frac(around + rise * 0.006 + (snows ? sin(time * 0.7 + i) * 0.35 / away : 0)) * columns;
        float id = floor(x);
        float seed = hash2(float2(id, i * 17.0 + 3));
        y += seed * 61;
        float row = floor(y);
        float chance = hash2(float2(id * 1.3 + row * 7.1, row + i * 31.0));
        float part = frac(y);
        if (snows) {
            float2 off = float2(frac(x) - 0.3 - 0.4 * hash2(float2(id, row)), part - 0.3 - 0.4 * seed) * float2(away * 2 * pi / columns, fall);
            wet += step(chance, 0.30 * most) * smoothstep(0.26, 0.10, length(off) * (1 + seed)) * (1.5 - i * 0.14);
        } else {
            float thin = (frac(x) - 0.3 - 0.4 * hash2(float2(id, row))) * 8;
            wet += exp(-thin * thin) * smoothstep(0, 0.08, part) * smoothstep(0.62, 0.12, part) * step(chance, 0.34 * most) * (0.45 + 0.55 * seed) * (1 - i * 0.10);
        }
    }
    return c + (mood.horizon * 0.35 + mood.shade * 0.30 + 0.02) * saturate(wet) * (snows ? 1.3 : 0.30);
}

float4 scene_main(Input input) : SV_Target {
    float2 uv = input.uv;
    Mood mood = mood_here();
    float4 original = color_source.SampleLevel(linear_clamp, uv, 0);
    float depth = depth_at(uv);
    float3 eye = eye_at(uv, depth);
    float leafy = saturate((original.g - max(original.r, original.b) * 1.02) * 9) * (1 - plants_source.SampleLevel(linear_clamp, uv, 0));
    if (leafy > 0 && (parts.x & fx_leaves) && mood.life == 1 && -eye.z < 600 && carved_source.SampleLevel(linear_clamp, uv, 0).a < 0.4) {
        float3 spot = to_world(eye);
        float wind = 0.6 + 0.8 * noise2(spot.xz * 0.02 - switches.w * float2(0.5, 0.35));
        float2 sway = float2(sin(switches.w * 1.5 + spot.x * 0.16 + spot.y * 0.10) + 0.6 * sin(switches.w * 3.4 + spot.z * 0.45 + spot.y * 0.5),
                             0.6 * sin(switches.w * 2.1 + spot.z * 0.21 + spot.x * 0.3));
        float2 to = uv + sway * wind * 0.20 * lens.z * 0.5 / -eye.z * float2(lens.x / lens.z * screen.x, screen.z);
        float4 moved = color_source.SampleLevel(linear_clamp, to, 0);
        float alike = saturate((moved.g - max(moved.r, moved.b) * 1.02) * 9) * (abs(eye_here(to).z - eye.z) < 9);
        original = lerp(original, moved, alike);
    }
    float4 shade = shade_source.SampleLevel(linear_clamp, uv, 0);
    float4 air = air_source.SampleLevel(linear_clamp, uv, 0);
    float3 c = to_light(original.rgb);
    float3 way = normalize(turn_to_world(eye));
    float water_depth = switches.x > 0 ? water_here(uv) : 0;
    bool water = water_depth > 0 && water_depth >= depth - 1e-7;
    if (-eye.z > sky_distance && !water) {
        if (mood.dream > 0) {
            return float4(dream_sky(way, input.position.xy, HIGH ? 40 : 24), 1);
        }
        if (mood.keep_sky > 0) {
            c = c * 1.35 * (mood.outside > 0 ? lerp(1, float3(0.05, 0.08, 0.17), hour.x) : 1) + mood.sun * pow(saturate(dot(way, sun.xyz)), 24) * 0.25;
        } else {
            float4 cloud = cloud_source.SampleLevel(linear_clamp, uv, 0);
            c = grand_sky(way, mood);
            c += mood.star * 14 * smoothstep(0.99975, 0.99985, dot(way, star.xyz)) * (1 - hour.x) * step(0, way.y);
            c = c * cloud.a + cloud.rgb;
        }
        if (mood.outside > 0) {
            c = lerp(c, mood.horizon * 0.62, weather.z * exp(-max(way.y, 0) * 2.2));
            c = falling(c, way, 1e5, mood);
        }
        return float4(c * mood.exposure + air.rgb * 0.35 * (1 - mood.keep_sky), 1);
    }
    if (mood.outside > 0) {
        // Hills and far walls are painted with the light of their own hour: a part of it is taken off.
        bool evening_place = int(switches.z + 0.5) == 501;
        float other = max(max(max(weather.x, weather.y), weather.z), hour.w * max(hour.x, evening_place * (1 - hour.y)));
        c = lerp(c, luma_of(c) * float3(0.96, 1.00, 1.05), other * (evening_place ? 0.80 : 0.35));
    }
    float3 normal = float3(0, shade.a * 2 - 1, 0);
    float4 carved = carved_source.SampleLevel(linear_clamp, uv, 0);
    carved.a *= 1 - plants_source.SampleLevel(linear_clamp, uv, 0);
    bool rough_ground = carved.a > 0.4;
    float high_part = saturate(carved.a * 2 - 1);
    if (rough_ground) {
        normal.xz = carved.xy * 2 - 1;
        normal.y = sqrt(saturate(1 - dot(normal.xz, normal.xz)));
        shade.r *= carved.b;
        shade.b = dot(normal, sun.xyz) * 0.5 + 0.5;
    }
    float3 view_normal = normal_here(uv, eye, 1.0);
    float near = saturate(1 - -eye.z / (90 * unit));
    float2 step = size.zw * 1.25;
    float3 weights = float3(0.3, 0.6, 0.1);
    float right = dot(color_source.SampleLevel(linear_clamp, uv + float2(step.x, 0), 0).rgb, weights);
    float left = dot(color_source.SampleLevel(linear_clamp, uv - float2(step.x, 0), 0).rgb, weights);
    float up = dot(color_source.SampleLevel(linear_clamp, uv - float2(0, step.y), 0).rgb, weights);
    float down = dot(color_source.SampleLevel(linear_clamp, uv + float2(0, step.y), 0).rgb, weights);
    float here = dot(original.rgb, weights);
    float rough = here * 4 - right - left - up - down;
    float2 broad = size.zw * 4;
    float2 slow = float2(dot(color_source.SampleLevel(linear_clamp, uv - float2(broad.x, 0), 0).rgb - color_source.SampleLevel(linear_clamp, uv + float2(broad.x, 0), 0).rgb, weights),
                         dot(color_source.SampleLevel(linear_clamp, uv + float2(0, broad.y), 0).rgb - color_source.SampleLevel(linear_clamp, uv - float2(0, broad.y), 0).rgb, weights));
    float3 tilt = (float3(left - right, down - up, 0) * 3.5 + float3(slow, 0) * 2.2) * near;
    float3 bumped = normalize(view_normal + tilt);
    float3 sun_eye = turn_to_eye(sun.xyz);
    float relief = dot(bumped, sun_eye) - dot(view_normal, sun_eye);
    c *= 1 + mood.fire * pow(luma_of(original.rgb), 3) * 5;
    c *= 1 + clamp(rough * 1.6, -0.35, 0.45) * near;
    float3 world = to_world(eye);
    float far = -eye.z;
    float2 flat_place = normal.y > 0.6 ? world.xz : float2(world.x + world.z, world.y);
    float grain = 0;
    float2 place = flat_place * 1.1;
    float tall = 0.5;
    for (int i = 0; i < 5; i++) {
        float seen = saturate(1.6 - far * size.w * 1.6 * (1.1 * exp2(i)) * 0.9);
        grain += (noise2(place) - 0.5) * tall * seen;
        place = float2(place.x * 1.6 - place.y * 1.2, place.x * 1.2 + place.y * 1.6) + 11;
        tall *= 0.8;
    }
    float ground_part = smoothstep(0.55, 0.8, normal.y) + 0.5 * (1 - smoothstep(0.55, 0.8, normal.y));
    float saturated = saturate((max(original.r, max(original.g, original.b)) - min(original.r, min(original.g, original.b))) * 5);
    saturated *= 1 - plants_source.SampleLevel(linear_clamp, uv, 0);
    c *= 1 + grain * 0.55 * ground_part * saturated;
    if (mood.outside > 0 && weather.y > 0) {
        float plant = plants_source.SampleLevel(linear_clamp, uv, 0);
        float lies = smoothstep(0.52, 0.86, lerp(shade.a * 2 - 1, 0.74, plant) + (noise2(world.xz * 0.11) - 0.5) * 0.5 + (noise2(world.xz * 0.9) - 0.5) * 0.16);
        // It does not stay on those who walk.
        float2 from_above = (world.xz - ground.xy) / ground.z;
        float over = all(abs(from_above) < 0.98) ? world.y - ground.w - ground_height.SampleLevel(linear_clamp, float2(from_above.x * 0.5 + 0.5, 0.5 - from_above.y * 0.5), 0) * 1200 : 0;
        lies *= 1 - smoothstep(0.6, 1.2, over) * smoothstep(10, 8, over) * (1 - plant);
        c = lerp(c, float3(0.80, 0.85, 0.94) * (0.92 + 0.10 * noise2(world.xz * 2.3)), lies * weather.y * 0.94);
    }
    float3 lighted = sunlit(c, normal, shade.r, shade.g, saturate(shade.b + relief * (rough_ground ? 0.2 : 0.8)), rough_ground ? 0 : 0.85, mood);
    if (int(switches.z + 0.5) == 701) {
        // The far walls carry one painted sky: lit on their own sides, their corners would show.
        lighted = lerp(lighted, c * 1.15, smoothstep(150, 300, length(eye)));
    }
    float green = saturate((original.g - max(original.r, original.b)) * 5);
    lighted += c * mood.sun * green * shade.r * pow(saturate(dot(way, sun.xyz)), 3) * 0.9;
#if HIGH
    lighted += c * bounce_source.SampleLevel(linear_clamp, uv, 0).rgb;
    float flat_part = smoothstep(0.90, 0.985, rough_ground ? 1 : normal.y) * (world.y < eye_place.y - 2);
    float shore = 0;
    if (switches.x > 0 && mood.water > 0 && normal.y > 0.7 && !water) {
        float spin = dither(input.position.xy + 31) * 2 * pi / 10;
        float2 shape = float2(lens.x / lens.z * screen.x, screen.z * 0.5) * min(5.5 * lens.z * 0.5 / far, 0.3);
        for (int ring = 1; ring <= 4; ring++) {
            for (int a = 0; a < 10; a++) {
                float angle = spin + a * 2 * pi / 10;
                float2 to = uv + float2(cos(angle), sin(angle)) * shape * ring / 4.0;
                float there = water_here(to);
                if (there > 0 && abs(eye_depth(there) - eye.z) < 9) {
                    shore = max(shore, 1.15 - ring / 4.0);
                }
            }
        }
        shore = smoothstep(0, 0.9, shore);
        flat_part = max(flat_part, shore > 0);
    }
    if ((mood.wet > 0 || shore > 0) && flat_part > 0 && !water) {
        float pool = noise2(world.xz * 0.042 + 3.7) * 0.7 + noise2(world.xz * 0.15) * 0.3;
        float level = smoothstep(0.47, 0.55, pool + (0.45 - high_part) * (rough_ground ? 0.45 : 0)) * flat_part;
        level = max(level, mood.fire * flat_part);
        float damp = max(level, smoothstep(0.36, 0.52, pool) * 0.5 * flat_part) * mood.wet;
        level = mood.wet > 0 ? level : shore * 0.7;
        damp = max(damp, saturate(shore * 1.2));
        // Rain gathers on stone and earth, not on grass.
        float dry = weather.x > 0 && shore <= 0 ? max(saturate(green * 2), plants_source.SampleLevel(linear_clamp, uv, 0)) : 0;
        level *= 1 - dry;
        damp *= 1 - 0.85 * dry;
        float2 ripple = wave_slope(world.xz * 0.5, switches.w * 0.5, 2) * 0.012;
        if (weather.x > 0 && mood.outside > 0) {
            ripple += rings(world.xz * 0.45) * 0.14 * near;
        }
        float3 smooth_normal = normalize(float3(-ripple.x, 1, -ripple.y));
        float3 stone_normal = normalize(turn_to_world(bumped) + float3(0, 1, 0));
        float3 top = normalize(lerp(stone_normal, smooth_normal, level));
        float3 back = reflect(way, top);
        back.y = max(back.y, 0.02);
        float4 seen = reflected(eye + turn_to_eye(float3(0, 0.3, 0)), turn_to_eye(back), input.position.xy);
        float3 above = mood.dream > 0 ? dream_sky(back, input.position.xy, 10) * 0.5 : mood.keep_sky > 0 ? lerp(mood.horizon * 0.7, mood.zenith, saturate(back.y * 2.2)) * 0.75 : sky_color(back, mood);
        float3 mirror = lerp(above, seen.rgb, seen.a);
        float edge = 0.10 + 0.90 * pow(1 - saturate(dot(-way, top)), 3.5);
        float glint = pow(saturate(dot(back, sun.xyz)), lerp(40, 500, level)) * lerp(0.5, 5, level) * shade.r;
        lighted *= 1 - 0.50 * damp;
        mirror *= mood.wet > 0 ? 1 : 0.30;
        lighted += (mirror * edge * lerp(0.35, 1.5, level) + mood.sun * glint * edge) * damp;
    }
#endif
    c = lighted;
    if (water) {
        float level;
        float3 wet = water_color(uv, water_depth, input.position.xy, mood, level);
        if (level < 1) {
            c = lerp(c, falls_color(uv, water_depth, input.position.xy, mood, 1, 0.55, 1).rgb, 0.95 * mood.water);
        }
        c = lerp(c, wet, level * mood.water);
    }
    if (switches.y > 0) {
        float fall = falls_depth.SampleLevel(linear_clamp, centered(uv), 0);
        if (fall > 0 && fall >= depth - 1e-7) {
            // Where it still runs level, over the edge, the water is clear.
            float2 wide = size.zw * 3;
            float3 there = eye_at(uv, fall);
            float3 facing = turn_to_world(cross(falls_eye(uv + float2(wide.x, 0), there) - falls_eye(uv - float2(wide.x, 0), there), falls_eye(uv + float2(0, wide.y), there) - falls_eye(uv - float2(0, wide.y), there)));
            float steep = smoothstep(0.15, 0.6, 1 - abs(facing.y) / max(length(facing), 1e-6));
            float4 falling = falls_color(uv, fall, input.position.xy, mood, falls_source.SampleLevel(linear_clamp, centered(uv), 0).a, falls_source.SampleLevel(linear_clamp, centered(uv), 2).a, steep);
            c = lerp(c, falling.rgb, falling.a);
        }
        // Spray hangs around the water, thicker under it.
        float spray = 0;
        float near = lens.z / max(-eye.z, 1) * unit;
        float broad = clamp(log2(near * size.y * 0.14), 1, 7);
        for (int i = 0; i < 4; i++) {
            spray += falls_source.SampleLevel(linear_clamp, centered(uv - float2(0, (i - 0.5) * 0.12 * near)), broad).a * 0.25;
        }
        float3 spot = to_world(eye) / unit;
        spray *= 0.35 + 0.65 * noise2(float2(dot(spot.xz, 0.9) + switches.w * 0.25, spot.y * 0.8 - switches.w * 0.35));
        c = lerp(c, mood.sun * 0.35 + mood.shade * 1.1, saturate(spray * 0.45));
    }
    c = c * air.a + air.rgb;
    if (mood.outside > 0) {
        c = falling(c, way, far, mood);
    }
    return float4(c * mood.exposure, 1);
}

float4 down_main(Input input) : SV_Target {
    float width, height;
    color_source.GetDimensions(width, height);
    float2 step = 1 / float2(width, height);
    float3 sum = color_source.SampleLevel(linear_clamp, inside(input.uv), 0).rgb * 0.25;
    for (int y = -1; y <= 1; y += 2) {
        for (int x = -1; x <= 1; x += 2) {
            sum += color_source.SampleLevel(linear_clamp, inside(input.uv + float2(x, y) * step), 0).rgb * 0.125;
            sum += color_source.SampleLevel(linear_clamp, inside(input.uv + float2(x + y, y - x) * step), 0).rgb * 0.0625;
        }
    }
    return float4(min(sum, 40), 1);
}

float4 up_main(Input input) : SV_Target {
    float width, height;
    color_source.GetDimensions(width, height);
    float2 step = 1 / float2(width, height);
    float3 sum = 0;
    for (int y = -1; y <= 1; y++) {
        for (int x = -1; x <= 1; x++) {
            sum += color_source.SampleLevel(linear_clamp, inside(input.uv + float2(x, y) * step), 0).rgb * (2 - abs(x)) * (2 - abs(y)) / 16;
        }
    }
    return float4(lerp(more_source.SampleLevel(linear_clamp, input.uv, 0).rgb, sum, 0.62), 1);
}

float3 filmic(float3 c) {
    c = mul(float3x3(0.59719, 0.35458, 0.04823, 0.07600, 0.90834, 0.01566, 0.02840, 0.13383, 0.83777), c);
    c = (c * (c + 0.0245786) - 0.000090537) / (c * (0.983729 * c + 0.4329510) + 0.238081);
    return saturate(mul(float3x3(1.60475, -0.53108, -0.07367, -0.10208, 1.10813, -0.00605, -0.00327, -0.07276, 1.07602), c));
}

float3 toned(float3 c) {
    float luma = luma_of(c);
    c = max(luma + (c - luma) * 1.10, 0);
    float3 shown = pow(filmic(c * 1.05), 1 / 2.2);
    return lerp(shown, shown * shown * (3 - 2 * shown), 0.12);
}

float3 graded(float2 uv, float gain) {
    float3 c = color_source.SampleLevel(linear_clamp, uv, 0).rgb;
    float3 soft = more_source.SampleLevel(linear_clamp, uv, 0).rgb;
    c = lerp(c, soft, 0.10) + max(soft - 0.9, 0) * 0.10;
    return toned(c * gain);
}

// The picture stays about as bright as the game meant it, whatever the place.
float exposure_main(Input input) : SV_Target {
    float now = 0;
    float meant = 0;
    for (int y = 0; y < 12; y++) {
        for (int x = 0; x < 16; x++) {
            float2 uv = (float2(x, y) + 0.5) / float2(16, 12);
            now += luma_of(graded(uv, 1));
            meant += luma_of(plain_source.SampleLevel(linear_clamp, uv, 0).rgb);
        }
    }
    // Except that a night stays a night, and a grey day a little darker.
    float dim = mood_here().outside > 0 ? lerp(lerp(1, 0.74, hour.y), 0.57, hour.x) * lerp(1, 0.76, max(weather.x, weather.y * 0.3)) : 1;
    return clamp(pow((meant * 1.08 * dim + 2) / (now + 2), 1.7), 0.72 * dim, 2.6 / mood_here().exposure);
}

float4 final_main(Input input) : SV_Target {
    float2 uv = input.uv;
    float gain = exposure_source.Load(int3(0, 0, 0));
    float3 shown = graded(uv, gain);
#if HIGH
    float2 step = size.zw;
    float3 a = graded(uv + float2(-0.5, -0.5) * step, gain);
    float3 b = graded(uv + float2(0.5, -0.5) * step, gain);
    float3 c = graded(uv + float2(-0.5, 0.5) * step, gain);
    float3 d = graded(uv + float2(0.5, 0.5) * step, gain);
    float4 corners = float4(luma_of(a), luma_of(b), luma_of(c), luma_of(d));
    float here = luma_of(shown);
    float low = min(here, min(min(corners.x, corners.y), min(corners.z, corners.w)));
    float high = max(here, max(max(corners.x, corners.y), max(corners.z, corners.w)));
    if (high - low > max(0.03, high * 0.10)) {
        float2 way = float2(corners.z + corners.w - corners.x - corners.y, corners.x + corners.z - corners.y - corners.w);
        way = clamp(way / (min(abs(way.x), abs(way.y)) + 0.02), -6, 6) * step;
        float3 close = 0.5 * (graded(uv - way / 6, gain) + graded(uv + way / 6, gain));
        float3 wide = close * 0.5 + 0.25 * (graded(uv - way / 2, gain) + graded(uv + way / 2, gain));
        float luma = luma_of(wide);
        shown = luma < low || luma > high ? close : wide;
    }
#endif
    return float4(shown + (dither(input.position.xy) - 0.5) / 255, 1);
}

float4 light_main(Input input) : SV_Target {
    Mood mood = mood_here();
    float lit = shade_source.SampleLevel(linear_clamp, input.uv, 0).r;
    return float4(to_light(color_source.SampleLevel(linear_clamp, input.uv, 0).rgb) * (mood.sun * lit + mood.shade * 0.5), 1);
}

float4 bounce_main(Input input) : SV_Target {
    float2 uv = input.uv;
    Mood mood = mood_here();
    float3 eye = eye_here(uv);
    if (-eye.z > sky_distance) {
        return 0;
    }
    float3 normal = normal_here(uv, eye, 2);
    if (plants_source.SampleLevel(linear_clamp, uv, 0) > 0.5) {
        normal = turn_to_eye(float3(0, 1, 0));
    }
    float turn = dither(input.position.xy + 9) * 2 * pi;
    float scale = lens.z / -eye.z * 0.5;
    float2 shape = float2(lens.x / lens.z * screen.x, screen.z);
    float3 sum = 0;
    const int kTaps = 24;
    for (int i = 0; i < kTaps; i++) {
        float part = (i + 0.5) / kTaps;
        float angle = turn + i * 2.3999632;
        float2 to = inside(uv + float2(cos(angle), sin(angle)) * shape * min(60 * part * scale, 0.35));
        float3 away = far_eye(to, to - uv) - eye;
        float apart = length(away) + 1e-3;
        float weight = saturate(dot(normal, away) / apart) * saturate(1 - apart / 90);
        sum += far_light.SampleLevel(linear_clamp, to, coarseness(to - uv)).rgb * weight;
    }
    return float4(sum / kTaps * 3.2, 1);
}

struct Blade {
    float4 position : SV_Position;
    float3 color : COLOR0;
    float3 petal : TEXCOORD0;
};

static const uint kSide = HIGH ? 260 : 200;

float ground_at(float2 place) {
    float2 uv = (place - ground.xy) / ground.z;
    return ground_height.SampleLevel(linear_clamp, float2(uv.x * 0.5 + 0.5, 0.5 - uv.y * 0.5), 0);
}

float4 to_screen(float3 world) {
    float3 eye = turn_to_eye(world - eye_place.xyz);
    float w = -eye.z;
    float depth = range.w + range.x * range.z + range.y * range.z / min(eye.z, -0.01);
    return float4((lens.x * eye.x + lens.y * eye.z) * screen.x + w * screen.y, ((lens.z * eye.y + lens.w * eye.z) * screen.z + w * screen.w) * screen_up, scene_depth(depth) * w, w);
}

Blade grass_vertex(uint corner : SV_VertexID, uint id : SV_InstanceID) {
    Blade blade;
    blade.position = float4(0, 0, -1, 1);
    blade.color = 0;
    blade.petal = 0;
    int zone = int(switches.z + 0.5);
    int region = zone >= 1000 ? zone / 1000 : zone / 100;
    if (region >= 5 && region <= 7) {
        return blade;
    }
    uint ring = id / (kSide * kSide);
    uint order = id % (kSide * kSide);
    float spacing = 0.50 * pow(2.15, ring);
    float reach = spacing * kSide * 0.5;
    float2 cell = floor(eye_place.xz / spacing) + float2(order % kSide, order / kSide) - kSide * 0.5;
    float a = hash2(cell + ring * 57);
    float b = hash2(cell + ring * 57 + 113.7);
    float c = hash2(cell + ring * 57 + 271.3);
    float2 place = (cell + float2(a, b)) * spacing;
    float away = distance(place, eye_place.xz);
    float inner = ring == 0 ? 0 : reach / 2.15;
    if (away > reach * (0.80 + 0.18 * c) || away < inner * (0.80 + 0.18 * c) || away < 3) {
        return blade;
    }
    float3 middle = float3(place.x, eye_place.y, place.y);
    float4 first = to_screen(middle);
    if (first.w < 1 || abs(first.x) > first.w * 1.25 + 12) {
        return blade;
    }
    float2 uv = (place - ground.xy) / ground.z;
    if (any(abs(uv) > 0.99)) {
        return blade;
    }
    uv = float2(uv.x * 0.5 + 0.5, 0.5 - uv.y * 0.5);
    float height = ground_height.SampleLevel(linear_clamp, uv, 0);
    if (height >= 0.9999) {
        return blade;
    }
    float near_x = ground_at(place + float2(1.5, 0));
    float near_z = ground_at(place + float2(0, 1.5));
    float2 slope = (float2(near_x, near_z) - height) * 1200 / 1.5;
    if (dot(slope, slope) > 1.2) {
        return blade;
    }
    float3 soil = ground_source.SampleLevel(linear_clamp, uv, 0).rgb;
    float green = saturate(min(soil.g / max(soil.r, 0.01) - 1.10, soil.g / max(soil.b, 0.01) - 1.18) * 5);
    if (green < 0.15 + 0.5 * c) {
        return blade;
    }
    float3 root = float3(place.x, height * 1200 + ground.w, place.y);
    float patch = noise2(place * 0.035);
    float tall = (0.95 + 1.05 * b) * (0.60 + 0.8 * patch) * (1 + ring * 0.16) * (0.5 + 0.5 * green) * (HIGH ? 1 : 0.55);
    float wide = spacing * (0.17 + 0.10 * a) + 0.02;
    bool flower = HIGH && ring < 3 && hash2(cell + 991.1) > 0.9975 - 0.020 * smoothstep(0.52, 0.80, noise2(place * 0.05 + 40)) * (1 + ring);
    if (!(parts.x & (flower ? fx_flowers : fx_grass))) {
        return blade;
    }
    if (flower) {
        tall = tall * 0.9 + 0.7;
    }

    static const float2 shape[15] = {float2(-1, 0), float2(1, 0), float2(-0.85, 0.4), float2(-0.85, 0.4), float2(1, 0), float2(0.85, 0.4), float2(-0.85, 0.4), float2(0.85, 0.4),
                                     float2(-0.55, 0.75), float2(-0.55, 0.75), float2(0.85, 0.4), float2(0.55, 0.75), float2(-0.55, 0.75), float2(0.55, 0.75), float2(0, 1)};
    float2 at = shape[corner];
    float angle = a * 2 * pi;
    float2 look = normalize(place - eye_place.xz);
    float2 side = normalize(float2(cos(angle), sin(angle)) * 0.8 + float2(-look.y, look.x) * (cos(angle) > 0 ? 1 : -1));
    float time = switches.w;
    float gust = noise2(place * 0.022 - time * float2(0.75, 0.55));
    float flutter = sin(time * 3.1 + b * 6.28 + place.x * 0.25) * 0.10;
    float2 lean = float2(0.8, 0.6) * (gust * 1.25 - 0.20 + flutter) + float2(cos(angle * 3), sin(angle * 3)) * 0.35;
    float bend = at.y * at.y;
    float3 world = root;
    float width = wide * at.x;
    bool bloom = flower && corner >= 9;
    if (flower) {
        width = corner < 6 ? width * 0.35 : 0;
        at.y = bloom ? 1 : at.y * 2.5;
        bend = at.y * at.y;
    }
    world.xz += side * width + lean * bend * tall * 0.55;
    world.y += at.y * tall * (1 - 0.22 * bend * dot(lean, lean));
    blade.position = to_screen(world);
    if (bloom) {
        static const float2 petals[6] = {float2(-1, -1), float2(1, -1), float2(-1, 1), float2(-1, 1), float2(1, -1), float2(1, 1)};
        float2 spread = petals[corner - 9];
        float3 back = normalize(eye_place.xyz - world);
        float3 up = normalize(float3(0, 1, 0) * 0.75 + back * 0.65 + float3(lean.x, 0, lean.y) * 0.3);
        float3 right = normalize(cross(float3(0, 1, 0), back));
        float3 over = normalize(cross(up, right));
        world += (right * spread.x + over * spread.y) * (0.30 + 0.22 * b) * (1 + ring * 0.25);
        blade.position = to_screen(world);
        blade.petal = float3(spread, 1 + floor(a * 4.99));
    }

    float3 base = soil * (0.90 + 0.25 * (c - 0.5));
    float3 tint = lerp(float3(0.92, 1.0, 0.80), float3(1.16, 1.06, 0.66), patch * 0.7 + 0.3 * b);
    blade.color = base * lerp(0.52, 1, smoothstep(0, 0.5, at.y)) * lerp(1, tint * 1.28, at.y);
    if (bloom) {
        float kind = frac(c * 7.3);
        blade.color = kind < 0.35 ? float3(1, 0.97, 0.92) : kind < 0.65 ? float3(1, 0.82, 0.20) : kind < 0.85 ? float3(0.98, 0.50, 0.68) : float3(0.62, 0.52, 0.98);
    }
    return blade;
}

struct Painted {
    float4 color : SV_Target0;
    float plant : SV_Target1;
};

Painted grass_main(Blade blade) {
    Painted painted;
    if (blade.petal.z > 0) {
        float far = length(blade.petal.xy);
        float angle = atan2(blade.petal.y, blade.petal.x) + blade.petal.z;
        clip(0.62 + 0.34 * abs(cos(angle * 2.5)) - far);
        blade.color *= 0.72 + 0.34 * smoothstep(0.1, 0.9, far);
        blade.color = far < 0.24 ? float3(0.98, 0.74, 0.14) : blade.color;
    }
    painted.color = float4(saturate(blade.color), 1);
    painted.plant = 1;
    return painted;
}

struct Stone {
    float4 position : SV_Position;
    float3 world : TEXCOORD0;
    nointerpolation float4 middle : TEXCOORD1;
    nointerpolation float4 shape : TEXCOORD2;
    nointerpolation float4 color : COLOR0;
};

Stone stone_vertex(uint corner : SV_VertexID, uint id : SV_InstanceID) {
    Stone stone;
    stone.position = float4(0, 0, -1, 1);
    stone.world = 0;
    stone.middle = 0;
    stone.shape = 1;
    stone.color = 0;
    const uint side = 150;
    uint ring = id / (side * side);
    uint order = id % (side * side);
    float spacing = ring == 0 ? 0.9 : 2.3;
    float2 cell = floor(eye_place.xz / spacing) + float2(order % side, order / side) - side * 0.5;
    float a = hash2(cell + 17.3 + ring * 91);
    float b = hash2(cell + 71.9 + ring * 91);
    float c = hash2(cell + 131.1 + ring * 91);
    float2 place = (cell + float2(a, b)) * spacing;
    Mood mood = mood_here();
    float crowd = smoothstep(0.45, 0.85, noise2(place * 0.10 + 5)) * 0.35 + 0.035;
    if (mood.wet > weather.x || weather.y > 0.5 || c > crowd || distance(place, eye_place.xz) > spacing * side * 0.48) {
        return stone;
    }
    float2 uv = (place - ground.xy) / ground.z;
    if (any(abs(uv) > 0.98)) {
        return stone;
    }
    uv = float2(uv.x * 0.5 + 0.5, 0.5 - uv.y * 0.5);
    float height = ground_height.SampleLevel(linear_clamp, uv, 0);
    float2 slope = (float2(ground_at(place + float2(1.2, 0)), ground_at(place + float2(0, 1.2))) - height) * 1000;
    float3 soil = ground_source.SampleLevel(linear_clamp, uv, 0).rgb;
    float sandy = smoothstep(0.30, 0.42, luma_of(soil)) * saturate((soil.r - soil.b) * 6) * (1 - saturate((soil.g - soil.r) * 12 + 0.3));
    if (height >= 0.9999 || dot(slope, slope) > 0.5 || sandy < 0.4) {
        return stone;
    }
    float kind = hash2(cell + 211.7);
    float wide = (ring == 0 ? 0.07 : 0.14) * (1 + 2.6 * pow(hash2(cell + 307.1), 4) + b);
    float turn = a * 2 * pi;
    stone.shape = float4(wide * (0.75 + 0.5 * c / crowd), wide * (0.45 + 0.25 * b), wide, turn);
    stone.middle = float4(place.x, height * 1200 + ground.w + stone.shape.y * 0.15, place.y, 0);
    float3 grey = lerp(float3(0.55, 0.52, 0.49), soil, 0.45) * (0.65 + 0.55 * hash2(cell + 401.3));
    stone.color = float4(grey, 0);
    if (int(switches.z + 0.5) / 100 == 1 && kind > 0.62) {
        stone.color = float4(kind < 0.75 ? float3(0.97, 0.93, 0.88) : kind < 0.86 ? float3(0.97, 0.70, 0.62) : kind < 0.94 ? float3(0.96, 0.62, 0.34) : float3(0.72, 0.66, 0.88), 1);
        stone.shape.xyz *= 1.25;
    }
    static const float2 corners[6] = {float2(-1, -1), float2(1, -1), float2(-1, 1), float2(-1, 1), float2(1, -1), float2(1, 1)};
    float3 back = normalize(eye_place.xyz - stone.middle.xyz);
    float3 right = normalize(cross(float3(0, 1, 0), back));
    float3 up = cross(back, right);
    float most = max(stone.shape.x, stone.shape.z) * 1.15;
    stone.world = stone.middle.xyz + (right * corners[corner].x + up * corners[corner].y) * most;
    stone.position = to_screen(stone.world);
    return stone;
}

Carved stone_main(Stone stone) {
    Carved result;
    float s, k;
    sincos(stone.shape.w, s, k);
    float3 way = normalize(stone.world - eye_place.xyz);
    float3 from = eye_place.xyz - stone.middle.xyz;
    float3 o = float3(from.x * k + from.z * s, from.y, from.z * k - from.x * s) / stone.shape.xyz;
    float3 d = float3(way.x * k + way.z * s, way.y, way.z * k - way.x * s) / stone.shape.xyz;
    float aa = dot(d, d);
    float bb = dot(o, d);
    float root = bb * bb - aa * (dot(o, o) - 1);
    if (root < 0) {
        discard;
    }
    float t = (-bb - sqrt(root)) / aa;
    float3 on = o + d * t;
    float3 normal = normalize(on / stone.shape.xyz);
    normal = float3(normal.x * k - normal.z * s, normal.y, normal.z * k + normal.x * s);
    float3 world = eye_place.xyz + way * t;
    float z = turn_to_eye(world - eye_place.xyz).z;
    float depth = range.w + range.x * range.z + range.y * range.z / min(z, -0.01);
    float water = switches.x > 0 ? water_source.Load(int3(stone.position.xy, 0)) : 0;
    if (water >= depth || normal.y < 0) {
        discard;
    }
    float ridge = stone.color.a > 0 ? 0.82 + 0.18 * sin(atan2(on.z, on.x + 1.1) * 22) : 0.85 + 0.3 * noise2(on.xz * 4 + stone.shape.w * 9);
    result.color = float4(saturate(stone.color.rgb * ridge * (0.55 + 0.45 * saturate(on.y * 1.6))), 1);
    result.relief = float4(normal.xz * 0.5 + 0.5, 1, 1);
    result.depth = scene_depth(depth);
    return result;
}

struct Mote {
    float4 position : SV_Position;
    float2 place : TEXCOORD0;
    float4 light : TEXCOORD1;
    nointerpolation float kind : TEXCOORD2;
};

static const float glowing = 0;
static const float leaf = 1;
static const float wing = 2;
static const float flake = 3;
static const float feather = 4;

// The caves of the open zones have no ceiling, the game paints them dark: there the ground is dark all around.
bool in_a_cave(float3 world) {
    static const float2 around[5] = {float2(0, 0), float2(7, 0), float2(-7, 0), float2(0, 7), float2(0, -7)};
    float brightest = 0;
    for (int i = 0; i < 5; i++) {
        float2 uv = (world.xz + around[i] - ground.xy) / ground.z;
        brightest = max(brightest, dot(ground_source.SampleLevel(linear_clamp, float2(uv.x * 0.5 + 0.5, 0.5 - uv.y * 0.5), 0).rgb, float3(0.30, 0.59, 0.11)));
    }
    return brightest < 0.40;
}

// One crowd, by number: 0 to 2599 drift in the air, then 600 leaves, 70 butterflies and 30 birds.
Mote mote_vertex(uint corner : SV_VertexID, uint id : SV_InstanceID) {
    Mote mote;
    mote.position = float4(0, 0, -1, 1);
    mote.place = 0;
    mote.light = 0;
    mote.kind = glowing;
    Mood mood = mood_here();
    int life = int(mood.life + 0.5);
    float time = switches.w;
    float3 seed = float3(hash2(float2(id, 1.3)), hash2(float2(id, 7.7)), hash2(float2(id, 13.1)));
    static const float2 shape[6] = {float2(-1, -1), float2(1, -1), float2(-1, 1), float2(-1, 1), float2(1, -1), float2(1, 1)};
    mote.place = shape[corner];

    if (id < 2600) {
        if (life == 0 && id % 8 != 0 || (!HIGH && id % 3 != 0)) {
            return mote;
        }
        float box = life == 2 ? 130 : 190;
        float3 drift = float3(time * 0.9 + sin(time * 0.6 + seed.x * 40) * 1.5, sin(time * 0.45 + seed.y * 40) * 2.2 - time * 0.15, time * 0.5 + cos(time * 0.5 + seed.z * 40) * 1.5);
        float wide = 0.13 + 0.16 * seed.y * seed.z;
        float3 color = mood.sun;
        float shine = 0.8;
        if (life == 2) {
            drift = float3(time * (3 + 3 * seed.x) + sin(time * 0.9 + seed.y * 40) * 2, -time * (5 + 5 * seed.z), time * 2 + cos(time * 0.8 + seed.x * 40) * 2);
            wide = 0.10 + 0.16 * seed.x * seed.x;
            mote.kind = flake;
        } else if (life == 3) {
            drift = float3(time * (9 + 8 * seed.x), sin(time * 0.7 + seed.y * 40) * 1.6, time * (5 + 4 * seed.z));
            color = float3(1.5, 1.05, 0.62);
        } else if (life == 4) {
            drift = float3(time * 1.5 + sin(time * 1.3 + seed.x * 40) * 2, time * (1.5 + 3 * seed.y), time + cos(time * 1.1 + seed.z * 40) * 2);
            color = id % 3 == 0 ? float3(7, 2.3, 0.5) * (0.5 + 0.5 * sin(time * (3 + 4 * seed.x) + seed.y * 40)) : mood.sun;
        }
        float3 world = eye_place.xyz + (frac(seed + (drift - eye_place.xyz) / box) - 0.5) * box;
        bool firefly = life == 5 && id % 12 == 0 || life == 1 && hour.x > 0.6 && id % 14 == 0;
        float lit = sun.w > 0 ? sun_tap(world, sun_map_for(world)) : 0;
        if (firefly) {
            lit = 1;
            wide = 0.30;
            float blink = saturate(sin(time * (0.8 + seed.x) + seed.y * 40) * 1.5);
            color = (seed.z < 0.6 ? float3(2.6, 3.4, 0.8) : float3(0.8, 2.2, 3.6)) * blink;
            shine = 1.6;
        }
        float4 at = to_screen(world);
        bool own = life == 2 || life == 4 && id % 3 == 0;
        if ((lit < 0.3 && !own) || at.w < 5 || (life == 2 && in_a_cave(world))) {
            return mote;
        }
        float3 way = normalize(world - eye_place.xyz);
        float glow = 0.35 + 1.7 * pow(saturate(dot(way, sun.xyz)), 4);
        float seen = saturate((at.w - 5) / 15) * saturate((box * 0.5 - at.w) / (box * 0.2));
        if (life == 2) {
            color = (mood.sun * lit * 0.5 + mood.shade) * 1.5;
            glow = 1;
            wide *= seen;
            seen = 1;
        }
        if (firefly || own) {
            glow = 1;
        }
        at.xy += mote.place * wide * float2(lens.x * screen.x, lens.z * screen.z);
        mote.position = at;
        mote.light = float4(color * (own ? 1 : lit) * glow * seen * shine, at.w);
        return mote;
    }

    if (life != 1 || sun.w == 0 || id >= 3200 && hour.x > 0.5) {
        return mote;
    }
    float3 world;
    float3 right;
    float3 up;
    float3 color;
    if (id < 3200) {
        if (!HIGH && id % 2 != 0) {
            return mote;
        }
        const float box = 110;
        float3 drift = float3(time * (3 + 2 * seed.x) + sin(time * 1.1 + seed.y * 40) * 3, -time * (2.2 + 1.6 * seed.z), time * 1.8 + cos(time * 0.9 + seed.x * 40) * 3);
        world = eye_place.xyz + (frac(seed + (drift - eye_place.xyz) / box) - 0.5) * box;
        float spin = time * (1.5 + 2 * seed.y) + seed.x * 40;
        float rock = sin(time * (1.7 + seed.z) + seed.y * 40);
        right = float3(cos(spin), rock * 0.6, sin(spin));
        up = normalize(cross(right, float3(sin(spin * 0.7), 1.2, cos(spin * 0.6))));
        float wide = 0.20 + 0.16 * seed.z;
        right *= wide;
        up *= wide;
        color = seed.x < 0.55 ? float3(0.20, 0.42, 0.07) : seed.x < 0.8 ? float3(0.55, 0.42, 0.06) : float3(0.72, 0.24, 0.05);
        if (int(switches.z + 0.5) / 100 == 1) {
            color = seed.x < 0.5 ? float3(0.95, 0.50, 0.62) : float3(0.98, 0.86, 0.88);
        }
        mote.kind = leaf;
        if (to_screen(world).w < 8 || in_a_cave(world)) {
            return mote;
        }
        world += right * mote.place.x + up * mote.place.y;
    } else {
        // A wing is one triangle: the body, then the two tips.
        bool bird = id >= 3270;
        float side = corner < 3 ? 1 : -1;
        uint tip = corner % 3;
        float beat = sin(time * (bird ? 5 + 2 * seed.x : 13 + 5 * seed.x) + seed.y * 40);
        float3 middle;
        float3 ahead;
        float wide;
        if (bird) {
            float flock = floor((id - 3270) / 10.0);
            float turn = time * (0.05 + 0.012 * flock) + flock * 2.3;
            float2 round = float2(cos(turn), sin(turn));
            middle = float3(0, 0, 0);
            middle.xz = eye_place.xz + float2(150, -90) * (flock - 1) + round * (330 + 60 * flock);
            middle.y = eye_place.y + 105 + 28 * flock;
            float2 along = float2(-round.y, round.x);
            float row = id % 10;
            middle.xz += -along * ceil(row / 2) * 11 + round * (row % 2 == 0 ? 1 : -1) * ceil(row / 2) * 9;
            middle.y += sin(time * 0.7 + seed.x * 20) * 3;
            ahead = float3(along.x, 0, along.y);
            wide = 4.5;
            color = float3(0.10, 0.11, 0.14);
            beat = lerp(beat * 0.75, 0.25, smoothstep(0.1, 0.5, sin(time * 0.35 + flock * 2)));
        } else {
            const float box = 130;
            float2 home = eye_place.xz + (frac(seed.xy - eye_place.xz / box) - 0.5) * box;
            float turn = time * (0.5 + 0.5 * seed.z) + seed.x * 40;
            middle = float3(0, 0, 0);
            middle.xz = home + float2(sin(turn) + 0.5 * sin(turn * 2.3), cos(turn * 0.8) + 0.5 * cos(turn * 1.9)) * 5;
            float height = ground_at(middle.xz);
            if (height >= 0.9999) {
                return mote;
            }
            middle.y = height * 1200 + ground.w + 3.2 + 2.5 * seed.y + sin(time * 2.1 + seed.z * 40) * 1.1;
            ahead = normalize(float3(cos(turn), 0.15, -sin(turn * 0.8)));
            wide = 1.0 + 0.4 * seed.y;
            color = seed.z < 0.3 ? float3(0.95, 0.90, 0.80) : seed.z < 0.55 ? float3(0.98, 0.55, 0.08) : seed.z < 0.8 ? float3(0.16, 0.42, 0.95) : float3(0.92, 0.32, 0.62);
        }
        float3 out_way = normalize(cross(float3(0, 1, 0), ahead)) * side;
        float3 lift = float3(0, 1, 0) * beat;
        float3 spread = normalize(out_way + lift * (bird ? 0.8 : 1.5)) * wide;
        world = middle + (tip == 0 ? 0 : tip == 1 ? spread + ahead * wide * (bird ? -0.15 : 0.55) : spread * (bird ? 0.1 : 0.75) - ahead * wide * (bird ? 0.55 : 0.65));
        mote.place = float2(tip == 0 ? 0 : 1, tip == 1 ? 1 : -1);
        mote.kind = bird ? feather : wing;
        if (distance(middle, eye_place.xyz) < 22 || to_screen(middle).w < 12 || (!bird && in_a_cave(middle))) {
            return mote;
        }
    }
    float4 at = to_screen(world);
    float lit = sun_tap(world, sun_map_for(world));
    mote.position = at;
    mote.light = float4(color * (mood.sun * lit * 0.85 + mood.shade * 0.9), at.w);
    return mote;
}

float4 mote_main(Mote mote) : SV_Target {
    float2 uv = mote.position.xy * size.zw;
    clip(-eye_here(uv).z - mote.light.w);
    if (mote.kind == leaf) {
        clip(0.62 * (1 - mote.place.y * mote.place.y) - abs(mote.place.x));
        return float4(mote.light.rgb * (0.75 + 0.35 * smoothstep(0.02, 0.12, abs(mote.place.x))), 1);
    }
    if (mote.kind == wing) {
        float fore = length((mote.place - float2(0.56, 0.24)) / float2(0.44, 0.27));
        float hind = length((mote.place - float2(0.46, -0.20)) / float2(0.34, 0.22));
        float edge = min(fore, hind);
        clip(1 - edge);
        return float4(mote.light.rgb * (1 - 0.85 * smoothstep(0.70, 0.82, edge)), 1);
    }
    float round = saturate(1 - dot(mote.place, mote.place));
    if (mote.kind == flake) {
        return float4(mote.light.rgb, 1) * smoothstep(0, 0.5, round);
    }
    return float4(mote.light.rgb * round * round, 0);
}

// The same crowd over the finished picture, for the images of frame generation.
float4 mote_shown_main(Mote mote) : SV_Target {
    float4 c = mote_main(mote);
    return float4(toned(c.rgb * exposure_source.Load(int3(0, 0, 0))), c.a);
}


struct Drawn {
    float4 position : SV_Position;
    float4 c0 : COLOR0;
    float4 c1 : COLOR1;
    float3 uv[8] : TEXCOORD0;
};

float3 world_of(float4 position) {
    float3 eye;
    eye.z = -position.w;
    eye.x = ((position.x - position.w * screen.y) / screen.x - lens.y * eye.z) / lens.x;
    eye.y = ((position.y * screen_up - position.w * screen.w) / screen.z - lens.w * eye.z) / lens.z;
    return to_world(eye);
}

// Leaves stand out of the painted crowns and bushes: each takes the color of the place where it grows.
[instance(8)]
[maxvertexcount(24)]
void leaf_grow(triangle Drawn corners[3], uint turn : SV_GSInstanceID, inout TriangleStream<Drawn> leaves) {
    float3 a = world_of(corners[0].position);
    float3 b = world_of(corners[1].position);
    float3 c = world_of(corners[2].position);
    float3 over = cross(b - a, c - a);
    float area = length(over) * 0.5;
    float3 middle = (a + b + c) / 3;
    float away = distance(middle, eye_place.xyz);
    if (area < 0.01 || away > 420 || min(corners[0].position.w, min(corners[1].position.w, corners[2].position.w)) < 1) {
        return;
    }
    float3 normal = over / (2 * area);
    normal *= dot(normal, eye_place.xyz - middle) < 0 ? -1 : 1;
    float near = saturate(1 - away / 420);
    float wanted = min(area * (HIGH ? 0.55 : 0.28) * near * near, 48);
    float reach_along = sqrt(clamp(area / max(wanted, 1), 1.2, 9)) * 1.25;
    float2 key = frac((corners[0].uv[0].xy + corners[1].uv[0].xy * 1.7 + corners[2].uv[0].xy * 2.3) * 7.31) * 91;
    float time = switches.w;
    for (int i = 0; i < 6; i++) {
        uint id = turn + i * 8;
        if (id + hash2(key + 5.5) >= wanted) {
            break;
        }
        float2 place = frac(float2(hash2(key), hash2(key + 3.1)) + float2(0.7548777, 0.5698403) * id);
        place = place.x + place.y > 1 ? 1 - place : place;
        float3 part = float3(1 - place.x - place.y, place);
        float3 seed = float3(hash2(key + id * 1.37), hash2(key + id * 2.11 + 9), hash2(key + id * 0.73 + 21));
        float3 root = a * part.x + b * part.y + c * part.z;
        float wind = 0.6 + 0.8 * noise2(root.xz * 0.02 - time * float2(0.5, 0.35));
        float3 sway = float3(sin(time * 2.1 + root.x * 0.2 + seed.x * 5), 0.5 * sin(time * 2.9 + seed.y * 20), sin(time * 1.7 + root.z * 0.2 + seed.z * 5)) * 0.16 * wind;
        float3 way = normalize(normal * (0.55 + 0.7 * seed.x) + float3(0, -0.55, 0) + (seed - 0.5) * 1.3 + sway);
        float3 side = normalize(cross(way, normalize(normal + (seed.zxy - 0.5) * 1.1)));
        float size = reach_along * (0.7 + 0.6 * seed.y);
        float3 spots[4] = {root - normal * size * 0.15, root + way * size * 0.42 + side * size * 0.24, root + way * size * 0.42 - side * size * 0.24, root + way * size};
        static const float shades[4] = {0.62, 1.0, 0.92, 1.22};
        Drawn leaf;
        leaf.c0 = corners[0].c0 * part.x + corners[1].c0 * part.y + corners[2].c0 * part.z;
        leaf.c1 = corners[0].c1 * part.x + corners[1].c1 * part.y + corners[2].c1 * part.z;
        for (int t = 0; t < 8; t++) {
            leaf.uv[t] = corners[0].uv[t] * part.x + corners[1].uv[t] * part.y + corners[2].uv[t] * part.z;
        }
        float3 base = leaf.c0.rgb;
        for (int k = 0; k < 4; k++) {
            leaf.position = to_screen(spots[k]);
            leaf.c0.rgb = base * shades[k] * (0.85 + 0.3 * seed.z);
            leaves.Append(leaf);
        }
        leaves.RestartStrip();
    }
}

float water_main(float4 position : SV_Position) : SV_Target {
    return scene_depth(position.z);
}

struct Behind {
    float4 color : SV_Target0;
    float depth : SV_Target1;
};

Behind behind_main(float4 position : SV_Position) {
    int3 at = int3(position.xy, 0);
    Behind behind;
    behind.color = color_source.Load(at);
    behind.depth = scene_depth(depth_source.Load(at));
    float water = water_source.Load(at);
    clip(water > 0 && water >= behind.depth ? -1 : 1);
    return behind;
}

float4 solid_falls_main(float4 position : SV_Position) : SV_Target {
    return 1;
}
)HLSL";

}
