#version 440
// Settings → Look → Effects → Background Effect's Stardust, and a part of the
// Demo: a great cloud of glowing dust turning in space, hot pink all through,
// white where a fold of it is seen edge on, its rim torn into grains that
// blow away.
//
// In the Demo it bursts out of the one light the cubes left (bg-cubes.frag),
// and goes at the end as an old tube's picture does when it is turned off:
// into a line, the line into a dot, and the dot out.

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    vec2 size;
    vec2 origin;
    vec2 stage;
    float time;
    // In the Demo: the seconds into its part, and how many it lasts (0 out of it).
    float clock;
    float span;
};

const int STEPS = 30;

float grain(vec2 p)
{
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

void main()
{
    vec2 p = floor(qt_TexCoord0 * size) + origin + 0.5;
    vec2 at = (p - 0.5 * stage) / (0.5 * stage.y) * vec2(1.0, -1.0);
    // The tube turned off: how high the picture still is, and how wide.
    float high = 1.0, wide = 1.0;
    vec2 seat = at;
    if (span > 0.0) {
        high = 1.0 - 0.994 * smoothstep(span - 1.5, span - 0.85, clock);
        wide = 1.0 - smoothstep(span - 0.9, span - 0.35, clock);
        at.y /= high;
    }
    // Every pixel looks a hair to the side of where it is: the grains.
    float speck = grain(p + floor(time * 12.0) * 7.0) - 0.5;
    vec3 ray = normalize(vec3(at * (1.0 + 0.05 * speck), 1.35));
    // The axis it turns round wanders.
    float a = time * 0.36, b = 0.8 * sin(time * 0.17), c = time * 0.13;
    mat3 turn = mat3(cos(a), 0.0, -sin(a), 0.0, 1.0, 0.0, sin(a), 0.0, cos(a))
              * mat3(1.0, 0.0, 0.0, 0.0, cos(b), sin(b), 0.0, -sin(b), cos(b))
              * mat3(cos(c), sin(c), 0.0, -sin(c), cos(c), 0.0, 0.0, 0.0, 1.0);
    vec3 eye = turn * vec3(0.0, 0.0, -3.0);
    ray = turn * ray;

    vec3 light = mix(vec3(0.20, 0.07, 0.27), vec3(0.045, 0.16, 0.17), smoothstep(-1.2, 1.2, at.x + 0.25 * at.y));
    // How big the cloud is.
    float round_ = 1.55 * (span > 0.0 ? 0.12 + 0.88 * smoothstep(0.0, 2.6, clock) : 1.0);
    float z = 0.9 + 0.10 * speck;
    vec3 dust = vec3(0.0);
    for (int i = 0; i < STEPS; ++i) {
        vec3 q = eye + ray * z;
        // Folded over and over, each fold finer.
        vec3 w = q * 0.92;
        w += 0.80 * sin(w.yzx * 1.15 + time * 0.23 + vec3(0.0, 2.0, 4.0));
        w += 0.42 * sin(w.zxy * 2.40 - time * 0.31);
        w += 0.23 * sin(w.yzx * 4.90 + time * 0.27);
        w += 0.12 * sin(w.zxy * 9.70 - time * 0.45);
        // A sheet of it, in a ball that has no hard edge.
        float sheet = abs(w.y);
        float ball = max(0.0, length(q) - round_);
        float thin = 0.030 + 0.42 * sheet + 0.95 * ball;
        vec3 colour = mix(vec3(1.0, 0.02, 0.60), vec3(0.48, 0.06, 1.0), smoothstep(0.10, 0.75, sheet + 0.35 * sin(w.x * 1.3)));
        dust += colour / thin * exp(-ball * 2.6);
        // On by as much as there is nothing.
        z += 0.050 + 0.16 * thin;
    }
    dust *= 0.0056;
    // Too bright for its colour, it goes white.
    float bright = dust.r + dust.b * 0.5;
    light += dust + vec3(1.0) * smoothstep(1.7, 4.2, bright + 0.5 * speck);
    light *= 1.0 + 0.55 * speck * smoothstep(0.9, 0.15, bright);
    float cover = 0.70;
    if (span > 0.0) {
        light = mix(vec3(0.80, 0.26, 0.60), light, smoothstep(0.0, 1.1, clock));
        float off = smoothstep(span - 1.5, span - 0.85, clock);
        light = mix(light, vec3(0.92, 0.96, 1.0), off * off);
        // Past the picture's edge, the dark glass.
        float edge = max(abs(seat.y) - high - 0.004, abs(seat.x) - wide * stage.x / stage.y - 0.006 * step(0.001, wide));
        light *= step(edge, 0.0) * step(clock, span - 0.36);
        cover = mix(0.70, 0.55, off);
    }
    light = min(light, 1.0);
    fragColor = vec4(light * cover, cover) * qt_Opacity;
}
