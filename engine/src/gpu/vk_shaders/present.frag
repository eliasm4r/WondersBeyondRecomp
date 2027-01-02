#version 450

layout(set = 0, binding = 0) uniform sampler2D frame;

layout(push_constant) uniform Adjust {
    vec4 adjust;
};

// How the picture is brought to the size of the screen, chosen by present_image() in gx_render_vk.cpp.
layout(constant_id = 0) const uint kTapsX = 4u; // reads per pixel when it gets smaller; 1 along a side that does not
layout(constant_id = 1) const uint kTapsY = 4u;
layout(constant_id = 2) const bool kSharp = false; // when it gets larger: the curve through the pixels, not a straight line

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 color;

vec3 adjusted(vec3 c) {
    if (adjust == vec4(1.0)) {
        return c;
    }
    c = ((c - 0.5) * adjust.y + 0.5) * adjust.x;
    float luma = dot(c, vec3(0.2126, 0.7152, 0.0722));
    c = clamp(luma + (c - luma) * adjust.z, 0.0, 1.0);
    return pow(c, vec3(adjust.w));
}

#ifndef WP_SMOOTH
// Catmull-Rom from five reads that each blend neighbours; the four corners, which hardly weigh anything, are left out.
vec3 sharp() {
    vec2 size = vec2(textureSize(frame, 0));
    vec2 place = uv * size;
    vec2 middle = floor(place - 0.5) + 0.5;
    vec2 f = place - middle;
    vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    vec2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    vec2 w3 = f * f * (-0.5 + 0.5 * f);
    vec2 w12 = w1 + w2;
    vec2 near = (middle + w2 / w12) / size;
    vec2 before = (middle - 1.0) / size;
    vec2 after = (middle + 2.0) / size;
    vec4 sum = vec4(textureLod(frame, near, 0.0).rgb, 1.0) * (w12.x * w12.y);
    sum += vec4(textureLod(frame, vec2(before.x, near.y), 0.0).rgb, 1.0) * (w0.x * w12.y);
    sum += vec4(textureLod(frame, vec2(after.x, near.y), 0.0).rgb, 1.0) * (w3.x * w12.y);
    sum += vec4(textureLod(frame, vec2(near.x, before.y), 0.0).rgb, 1.0) * (w12.x * w0.y);
    sum += vec4(textureLod(frame, vec2(near.x, after.y), 0.0).rgb, 1.0) * (w12.x * w3.y);
    return clamp(sum.rgb / sum.a, 0.0, 1.0);
}
#endif

void main() {
#ifdef WP_SMOOTH
    vec2 dx = dFdx(uv);
    vec2 dy = dFdy(uv);
    vec3 sum = vec3(0.0);
    for (uint y = 0u; y < kTapsY; y++) {
        for (uint x = 0u; x < kTapsX; x++) {
            sum += textureLod(frame, uv + dx * ((float(x) + 0.5) / float(kTapsX) - 0.5) + dy * ((float(y) + 0.5) / float(kTapsY) - 0.5), 0.0).rgb;
        }
    }
    color = vec4(adjusted(sum / float(kTapsX * kTapsY)), 1.0);
#else
    color = vec4(adjusted(kSharp ? sharp() : textureLod(frame, uv, 0.0).rgb), 1.0);
#endif
}
