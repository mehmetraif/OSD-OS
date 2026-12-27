#version 440
// The Demo's first part (Settings → Look → Effects → Background Effect): the
// old demos' rainbow bars. They drop in one after another, bounce, and lie
// on each other until they fill the screen; the whole of them sways like a
// sheet, then each parts into lines of light, which the Neon Road
// (bg-road.frag), next, folds into its stair.

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    vec2 size;
    vec2 origin;
    vec2 stage;
    float time;
    // Seconds into the part, and how many it lasts.
    float clock;
    float span;
};

const float BARS = 8.0;
// The road's bars (bg-road.frag): the lines at the end are as many.
const float LINES = 40.0;

vec3 hue(float h)
{
    return clamp(0.52 + 0.60 * cos(6.2832 * (h + vec3(0.0, 0.67, 0.33))), 0.0, 1.0);
}

// How high over its place a bar is `t` seconds after it was let go: a fall,
// and two bounces, each lower.
float bounce(float t)
{
    if (t < 0.75)
        return 2.4 * (1.0 - t * t / 0.5625);
    t -= 0.75;
    if (t < 0.56)
        return 1.0 * t * (0.56 - t) * 4.0;
    t -= 0.56;
    return t < 0.30 ? 1.0 * t * (0.30 - t) * 4.0 : 0.0;
}

void main()
{
    vec2 p = floor(qt_TexCoord0 * size) + origin + 0.5;
    vec2 at = (p - 0.5 * stage) / (0.5 * stage.y) * vec2(1.0, -1.0);
    vec3 light = mix(vec3(0.020, 0.010, 0.055), vec3(0.055, 0.020, 0.11), 0.5 - 0.5 * at.y) * smoothstep(0.0, 1.0, clock);

    // All there: swaying, from side to side and up and down, and still
    // again as they part.
    float parting = smoothstep(span - 3.2, span - 0.6, clock);
    float sways = smoothstep(7.4, 9.0, clock) * (1.0 - smoothstep(span - 2.6, span - 0.3, clock));
    float y = at.y + sways * (0.13 * sin(at.x * 1.7 + clock * 1.25) + 0.07 * sin(at.x * 3.1 - clock * 0.9));
    for (float n = 0.0; n < BARS; n += 1.0) {
        float over = bounce(max(0.0, clock - 0.3 - 0.72 * n));
        float low = 2.0 * n / BARS - 1.0 + over;
        float into = (y - low) * BARS * 0.5;
        // The lowest and the highest go on past the screen's edge.
        if ((into < 0.0 && n > 0.5) || (into >= 1.0 && n < BARS - 1.5))
            continue;
        float round_ = clamp(into, 0.0, 1.0) * 2.0 - 1.0;
        // Like a rod of polished metal, in steps, its glint wandering.
        float side = sqrt(max(0.0, 1.0 - round_ * round_));
        float glint = 0.30 + 0.16 * sin(clock * 0.9 + n * 0.8 + at.x * 1.3);
        float lit = side * 0.80 + 0.55 * exp(-pow((round_ - glint) * 3.2, 2.0));
        lit = floor(lit * 9.0 + 0.5) / 9.0;
        vec3 colour = hue((n + 0.5) / BARS);
        light = colour * lit * 0.92 + vec3(1.0) * max(0.0, lit - 0.95) * 0.9;
    }

    // Parted into lines, as the road has them.
    if (parting > 0.0) {
        float row = (y + 1.0) * 0.5 * LINES;
        vec3 lines = vec3(0.020, 0.024, 0.052);
        float hot = 0.0;
        for (float k = -3.0; k <= 3.0; k += 1.0) {
            float j = floor(row) + k + 1.0;
            if (j < 1.0 || j > LINES)
                continue;
            float away = abs(y - (2.0 * (j - 0.5) / LINES - 1.0));
            float thick = 0.0075;
            float glow = thick / (away + thick * 0.8);
            lines += 0.75 * hue(j / LINES) * (glow * 0.36 + glow * glow * 1.7);
            hot = max(hot, 1.01 * smoothstep(thick * 0.95, thick * 0.25, away));
        }
        light = mix(light, min(lines + hot * hot, 1.0), parting);
    }
    light = min(light, 1.0);
    // The menus over it: as strong as the road by its end.
    float cover = mix(0.55, 0.80, parting);
    fragColor = vec4(light * cover, cover) * qt_Opacity;
}
