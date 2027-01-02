#pragma once

// Frame generation: the world of an image between two frames, made from the pictures and depths of both. The idea of the
// motion search (seen from halfway, coarse to fine) and its costs come from AgeOfCalamityRecomp, by the same author.
inline constexpr const char* kFramegenShaderSource = R"HLSL(
Texture2D picture_before : register(t0);
Texture2D picture_now : register(t1);
Texture2D<float> depth_before : register(t2);
Texture2D<float> depth_now : register(t3);
Texture2D flow : register(t4);
Texture2D earlier : register(t5);
SamplerState linear_sampler : register(s0);

static const int kBefore = 0;
static const int kNow = 1;
static const int kBetween = 2;

cbuffer Framegen : register(b0) {
    float4 lens[3];
    float4 screen[3];
    float4 range[3];
    row_major float4x4 world_from_eye[3];
    row_major float4x4 eye_from_world[3];
    float4 size;
    float texel;
    float top;
    float t;
    float cell;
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
    return eye_depth(camera, camera == kNow ? depth_now.Load(at) : depth_before.Load(at));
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
    return float3((ndc.x * 0.5 + 0.5) * size.x, (0.5 - ndc.y * 0.5) * size.y, eye.z);
}

float2 still_motion(float2 p) {
    return p - seen_from(kBefore, world_at(kNow, p)).xy;
}

float4 luma_main(float4 position : SV_Position) : SV_Target {
    uint2 from;
    picture_now.GetDimensions(from.x, from.y);
    float2 at = position.xy * texel;
    float off = texel * 0.25;
    float3 sum = 0;
    for (int i = 0; i < 4; i++) {
        sum += picture_now.SampleLevel(linear_sampler, (at + float2(i & 1 ? off : -off, i & 2 ? off : -off)) / from, 0).rgb;
    }
    return top > 0 ? dot(sum, float3(0.299, 0.587, 0.114)) * 0.25 : sum.r * 0.25;
}

float search_cost(float2 centre, float2 v, float2 inverse) {
    float sum = 0;
    for (int y = 0; y < 4; y++) {
        for (int x = 0; x < 4; x++) {
            float2 q = centre + (float2(x, y) - 1.5) * 2;
            sum += abs(picture_before.SampleLevel(linear_sampler, (q - 0.5 * v) * inverse, 0).r - picture_now.SampleLevel(linear_sampler, (q + 0.5 * v) * inverse, 0).r);
        }
    }
    return sum / 16;
}

// For each cell of 4x4 texels, the motion (in pixels of the picture) for which the two frames agree best, seen from halfway.
float4 flow_main(float4 position : SV_Position) : SV_Target {
    uint2 level;
    picture_before.GetDimensions(level.x, level.y);
    float2 inverse = 1.0 / level;
    int2 g = int2(position.xy);
    float2 centre = g * 4 + 2.0;
    float2 best = 0;
    float2 mean = 0;
    float least = search_cost(centre, best, inverse) - 0.0006;
    if (least <= 0) {
        return float4(0, 0, 0, length(still_motion(centre * texel)) < 0.5 ? 1 : 0);
    }
    [branch] if (top > 0) {
        for (int y = -4; y <= 4; y++) {
            for (int x = -4; x <= 4; x++) {
                float2 v = float2(x, y);
                float cost = search_cost(centre, v, inverse) + 0.0003 * length(v);
                if (cost < least) {
                    least = cost;
                    best = v;
                }
            }
        }
        mean = best;
    } else {
        uint2 cells;
        flow.GetDimensions(cells.x, cells.y);
        mean = flow.SampleLevel(linear_sampler, (g + 0.5) * 0.5 / cells, 0).xy / texel;
        float cost = search_cost(centre, mean, inverse);
        if (cost < least) {
            least = cost;
            best = mean;
        }
        for (int i = 0; i < 9; i++) {
            float2 v = flow.Load(int3(clamp(g / 2 + int2(i % 3 - 1, i / 3 - 1), 0, int2(cells) - 1), 0)).xy / texel;
            cost = search_cost(centre, v, inverse) + 0.0006 * min(length(v - mean), 4);
            if (cost < least) {
                least = cost;
                best = v;
            }
        }
    }
    float2 uv = centre * inverse;
    float2 last = earlier.SampleLevel(linear_sampler, uv, 0).xy;
    float2 pixel = centre * texel;
    float2 still = still_motion(pixel);
    still = still_motion(pixel + 0.5 * still);
    float still_cost = search_cost(centre, still / texel, inverse);
    float2 tries[3] = {last, earlier.SampleLevel(linear_sampler, uv - last * size.zw, 0).xy, still};
    for (int i = 0; i < 3; i++) {
        float2 v = tries[i] / texel;
        float cost = search_cost(centre, v, inverse) + (i == 2 ? 0 : top > 0 ? 0.0003 * length(v) : 0.0006 * min(length(v - mean), 4));
        if (cost < least) {
            least = cost;
            best = v;
        }
    }
    for (float reach = 1; reach > 0.12; reach *= 0.5) {
        float2 middle = best;
        for (int i = 0; i < 9; i++) {
            float2 v = middle + reach * float2(i % 3 - 1, i / 3 - 1);
            float cost = search_cost(centre, v, inverse) + (top > 0 ? 0.0003 * length(v) : 0.0006 * min(length(v - mean), 4));
            if (i != 4 && cost < least) {
                least = cost;
                best = v;
            }
        }
    }
    // Grass in the wind and the light on water never agree fully: the world at rest wins unless another motion is clearly better.
    if (still_cost < least * 1.25 + 0.004) {
        return float4(still, still_cost, 1);
    }
    return float4(best * texel, max(least, 0), 0);
}

float4 median_main(float4 position : SV_Position) : SV_Target {
    uint2 cells;
    flow.GetDimensions(cells.x, cells.y);
    float4 near[9];
    for (int i = 0; i < 9; i++) {
        near[i] = flow.Load(int3(clamp(int2(position.xy) + int2(i % 3 - 1, i / 3 - 1), 0, int2(cells) - 1), 0));
    }
    float least = 1e30;
    float4 middle = near[4];
    for (int j = 0; j < 9; j++) {
        float sum = j == 4 ? -0.5 : 0;
        for (int k = 0; k < 9; k++) {
            sum += length(near[j].xy - near[k].xy);
        }
        if (sum < least) {
            least = sum;
            middle = near[j];
        }
    }
    return middle;
}

float gap(float3 a, float3 b) {
    return dot(abs(a - b), 1);
}

float picture_cost(float2 before, float2 now) {
    const float2 taps[5] = {float2(0, 0), float2(1.5, 0.5), float2(-0.5, 1.5), float2(-1.5, -0.5), float2(0.5, -1.5)};
    float sum = 0;
    for (int i = 0; i < 5; i++) {
        sum += gap(picture_before.SampleLevel(linear_sampler, inside(before + taps[i]) * size.zw, 0).rgb, picture_now.SampleLevel(linear_sampler, inside(now + taps[i]) * size.zw, 0).rgb);
    }
    return sum / 5;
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

struct Still {
    bool valid;
    bool both;
    float2 own;
    float2 other;
    float depth;
};

float3 along_ray(float2 p, float z) {
    float2 ndc = float2(p.x * size.z * 2 - 1, 1 - p.y * size.w * 2);
    float2 slope = (ndc - screen[kBetween].yw) / screen[kBetween].xz * -z;
    float3 eye = float3((slope.x - lens[kBetween].y * z) / lens[kBetween].x, (slope.y - lens[kBetween].w * z) / lens[kBetween].z, z);
    return mul(world_from_eye[kBetween], float4(eye, 1)).xyz;
}

// The point of a world at rest that stands at p now: the ray of p is followed through the depth of one frame, pixel by
// pixel, so that a blade of grass hides what is behind it. Then whether the other frame saw that point too.
Still still_from(int camera, float2 p, out bool plain) {
    float nearest = 0;
    float furthest = 1;
    for (int i = 0; i < 9; i++) {
        float closeness = -1 / depth_at(camera, p + float2(i % 3 - 1, i / 3 - 1) * 20);
        nearest = max(nearest, closeness);
        furthest = min(furthest, closeness);
    }
    // A plain surface needs no search: the few steps of the end find it.
    plain = nearest < furthest * 1.12;
    nearest *= 1.06;
    furthest *= 0.94;
    float2 from = seen_from(camera, along_ray(p, -1 / nearest)).xy;
    float2 to = seen_from(camera, along_ray(p, -1 / furthest)).xy;
    int steps = plain ? -1 : int(clamp(length(to - from), 1, 32));
    float2 q = lerp(from, to, 0.5);
    float gap = 1e9;
    [loop] for (int s = 0; s <= steps; s++) {
        float closeness = lerp(nearest, furthest, float(s) / steps);
        float3 seen = seen_from(camera, along_ray(p, -1 / closeness));
        float off = -1 / depth_at(camera, seen.xy) - closeness;
        float stride = (nearest - furthest) / steps;
        if (off >= 0 && off <= stride * 1.5 + closeness * 0.004) {
            q = seen.xy;
            break;
        }
        if (abs(off) < gap) {
            gap = abs(off);
            q = seen.xy;
        }
    }
    float3 world;
    float3 here;
    for (int k = 0; k < 4; k++) {
        world = world_at(camera, q);
        here = seen_from(kBetween, world);
        if (k == 3 || length(here.xy - p) < 0.1) {
            break;
        }
        q += p - here.xy;
    }
    float3 there = seen_from(1 - camera, world);
    Still result;
    result.valid = on_screen(q) && length(here.xy - p) < 1 && here.z < 0;
    result.own = q;
    result.other = there.xy;
    result.depth = here.z;
    float miss = 1e9;
    for (int n = 0; n < 4; n++) {
        miss = min(miss, abs(depth_at(1 - camera, there.xy - 0.5 + float2(n & 1, n >> 1)) - there.z));
    }
    result.both = result.valid && on_screen(there.xy) && miss < 0.3 + 0.01 * abs(there.z);
    return result;
}

// The fine detail comes from the nearer frame alone: two of them never lie on each other to the pixel.
float3 agreed(float2 before, float2 now) {
    float3 a = blurred(picture_before, before);
    float3 b = blurred(picture_now, now);
    return saturate(lerp(a, b, t) + (t < 0.5 ? sharp(picture_before, before) - a : sharp(picture_now, now) - b));
}

float3 still_color(Still own, int camera) {
    if (own.both) {
        return camera == kNow ? agreed(own.other, own.own) : agreed(own.own, own.other);
    }
    return camera == kNow ? sharp(picture_now, own.own) : sharp(picture_before, own.own);
}

float4 between_main(float4 position : SV_Position) : SV_Target {
    float2 p = position.xy;
    uint2 cells;
    flow.GetDimensions(cells.x, cells.y);
    float4 middle = flow.SampleLevel(linear_sampler, p / cell / cells, 0);
    middle = flow.SampleLevel(linear_sampler, (p + (0.5 - t) * middle.xy) / cell / cells, 0);
    float alpha = picture_now.Load(int3(inside(p), 0)).a;
    bool plain;
    Still from_now = (Still)0;
    Still from_before = (Still)0;
    [branch] if (t < 0.5) {
        from_before = still_from(kBefore, p, plain);
        [branch] if (plain && from_before.both && middle.w > 0.99) {
            return float4(agreed(from_before.own, from_before.other), alpha);
        }
        from_now = still_from(kNow, p, plain);
    } else {
        from_now = still_from(kNow, p, plain);
        [branch] if (plain && from_now.both && middle.w > 0.99) {
            return float4(agreed(from_now.other, from_now.own), alpha);
        }
        from_before = still_from(kBefore, p, plain);
    }
    // The nearer surface hides the other one.
    bool use_now = from_now.valid && (!from_before.valid || (abs(from_now.depth - from_before.depth) < 0.01 * abs(from_now.depth) ? t >= 0.5 : from_now.depth > from_before.depth));
    Still still = from_before;
    if (use_now) {
        still = from_now;
    }
    float2 before = use_now ? still.other : still.own;
    float2 now = use_now ? still.own : still.other;
    float still_cost = still.both ? picture_cost(before, now) : 9;
    if (still.valid && (middle.w > 0.99 || still_cost < 0.004)) {
        return float4(still_color(still, use_now ? kNow : kBefore), alpha);
    }

    // Something moves around here: the motion for which the two frames agree best.
    float least = still_cost;
    float2 home = (p + (0.5 - t) * middle.xy) / cell;
    for (int i = 0; i < 10; i++) {
        float2 v = i == 0 ? middle.xy : flow.Load(int3(clamp(int2(home) + int2((i - 1) % 3 - 1, (i - 1) / 3 - 1), 0, int2(cells) - 1), 0)).xy;
        float cost = picture_cost(p - t * v, p + (1 - t) * v) + 0.004;
        if (!on_screen(p - t * v) || !on_screen(p + (1 - t) * v)) {
            cost += 0.1;
        }
        if (cost < least) {
            least = cost;
            before = p - t * v;
            now = p + (1 - t) * v;
        }
    }
    float doubt = smoothstep(0.02, 0.05, least);
    float3 color = agreed(before, now);
    [branch] if (doubt > 0) {
        color = lerp(color, lerp(sharp(picture_before, before), sharp(picture_now, now), t), doubt);
    }
    // Nothing agrees: what one frame alone saw, behind a thing that moved away from it or is about to cover it.
    bool only_now = from_now.valid && !from_now.both;
    bool only_before = from_before.valid && !from_before.both;
    if (only_now && only_before) {
        only_now = from_now.depth <= from_before.depth;
        only_before = !only_now;
    }
    if (only_now || only_before) {
        float3 alone = only_now ? sharp(picture_now, from_now.own) : sharp(picture_before, from_before.own);
        color = lerp(color, alone, smoothstep(0.06, 0.14, least));
    }
    return float4(color, alpha);
}
)HLSL";
