#version 440
// Settings → Look → Effects → Background Effect's Neon Road, and a part of
// the Demo: a stair of light bars, close on one another, that climbs away
// into the dark and comes on. It turns round itself as it goes, slowly, each
// bar a little further than the one before it and none quite as straight as
// the next. A bar is a line of light, white at its heart, and its colour
// fills the air round it, so there is nothing to march through: its distance
// to the pixel is all it takes.
//
// In the Demo it begins as what the rainbow bars leave (demo-bars.frag), the
// screen full of level lines, which draw in and fold into the stair; and they
// unfold again at its end, for the logo to be made of (demo-logo.frag).

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    vec2 size;
    vec2 origin;
    vec2 stage;
    float time;
    // The Demo's part: the seconds into it, and how many it lasts (0 out of it).
    float clock;
    float span;
};

const float BARS = 40.0;
const float GAP = 0.11;

float grain(vec2 p)
{
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

vec3 hue(float h)
{
    return clamp(0.52 + 0.60 * cos(6.2832 * (h + vec3(0.0, 0.67, 0.33))), 0.0, 1.0);
}

// How far something is `t` seconds after it set off, a second on its way to
// full speed, 1 a second.
float gone(float t)
{
    return t <= 0.0 ? 0.0 : t < 1.0 ? 0.5 * t * t : t - 0.5;
}

void main()
{
    vec2 p = floor(qt_TexCoord0 * size) + origin + 0.5;
    // From the screen's middle, up, its height 2.
    vec2 at = (p - 0.5 * stage) / (0.5 * stage.y) * vec2(1.0, -1.0);
    bool demo = span > 0.0;

    // How far the stair has come. In the Demo it stands still while its
    // lines fold and unfold.
    float w = (demo ? gone(clock - 2.6) - gone(clock - (span - 4.6)) : time) * 0.30;
    float first = floor(w / GAP);
    vec3 light = vec3(0.0);
    vec3 haze = vec3(0.0);
    float hot = 0.0;
    for (float i = BARS; i >= 1.0; i -= 1.0) {
        float n = first + i;
        // How far off it is: near ones go by, far ones pile up.
        float far = n * GAP - w;
        float z = 1.22 + far;
        // The stair's bend and its turning, slow and in one: a bar differs
        // from the next by a hair, and by a little of its own.
        float own = grain(vec2(mod(n, 512.0), 3.0)) - 0.5;
        float own2 = grain(vec2(mod(n, 512.0), 11.0)) - 0.5;
        float sway = 0.34 * sin(far * 0.85 + time * 0.23) * min(1.0, 0.35 + far * 0.4);
        vec3 middle = vec3(sway, -2.20 + 1.06 * z, z);
        float yaw = 0.50 * sin(far * 1.15 + time * 0.31) + 0.07 * own;
        float roll = 0.055 * own2 + 0.03 * sin(far * 0.9 - time * 0.2);
        vec3 arm = 1.02 * vec3(cos(yaw), roll, 0.9 * sin(yaw));
        vec3 a3 = middle - arm, b3 = middle + arm;
        float az = max(a3.z, 0.40), bz = max(b3.z, 0.40);
        vec2 a = 1.28 * a3.xy / az, b = 1.28 * b3.xy / bz;
        // Each comes in from the dark, and goes out as it passes.
        float seen = smoothstep(1.24, 1.55, z) * smoothstep(BARS * GAP + 1.22, BARS * GAP + 0.1, z) / (0.86 + 0.10 * z);
        // The rainbow runs up the stair, and the bars run through it.
        float shade = n / 15.0 + 0.47;
        float fold = 1.0;
        if (demo) {
            // The far ones first as they fold, the near ones as they unfold.
            float of = i / BARS;
            fold = smoothstep(0.0, 1.0, (clock - 0.1 - 1.2 * (1.0 - of)) / 1.7)
                 * (1.0 - smoothstep(0.0, 1.0, (clock - (span - 3.4) - 1.3 * of) / 1.9));
            float level = 2.0 * (i - 0.5) / BARS - 1.0;
            a = mix(vec2(-2.6, level), a, fold);
            b = mix(vec2(2.6, level), b, fold);
            seen = mix(0.75, seen, fold);
            // By the shortest way round the colours.
            shade = i / BARS + (fract(shade - i / BARS + 0.5) - 0.5) * fold;
        }
        vec3 colour = hue(shade);
        // How far the pixel is from it, and how far along it.
        vec2 ab = b - a, ap = at - a;
        float on = clamp(dot(ap, ab) / max(dot(ab, ab), 0.0001), 0.0, 1.0);
        float away = length(ap - ab * on);
        float deep = mix(az, bz, on);
        float thick = mix(0.0075, 0.020 / deep, fold);
        float glow = thick / (away + thick * 0.8);
        light += seen * colour * (glow * 0.36 + glow * glow * 1.7);
        // The air between two bars, full of their light.
        haze += seen * fold * colour * exp(-away * deep * 9.0);
        hot = max(hot, seen * 1.35 * smoothstep(thick * 0.95, thick * 0.25, away));
    }
    light += 0.55 * haze + vec3(0.020, 0.024, 0.052);
    light = min(light + hot * hot, 1.0);
    float cover = 0.80;
    fragColor = vec4(light * cover, cover) * qt_Opacity;
}
