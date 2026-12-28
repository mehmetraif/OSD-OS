#version 440
// Settings → Look → Effects → Background Effect's Snow: flakes falling down
// the window, swaying as they fall, the nearer ones bigger and faster. Now
// and then a gust of wind, none as hard as the last, pushes them aside: some
// far, some hardly at all, none across the whole screen, and they fall on
// from where it left them. In art pixels, on the screen's grid, as the Matrix
// rain is (bg-matrix.frag).

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    vec2 size;
    vec2 origin;
    vec2 stage;
    float time;
    vec4 ink;
    vec4 paper;
};

float grain(vec2 p)
{
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

// A gust comes once in so many seconds, at a moment of its own in them, and
// has died away before the next: the air is still for most of the time.
const float EVERY = 10.0;

void main()
{
    vec2 p = floor(qt_TexCoord0 * size) + origin;
    float n = floor(time / EVERY);
    float t = time - n * EVERY - 4.0 * grain(vec2(n, 41.0));
    // Where the wind has the air before this gust and after it: how far
    // apart the two are is how hard it blows, and which way.
    float before = grain(vec2(n, 31.0));
    float after = grain(vec2(n + 1.0, 31.0));
    float light = 0.0;
    for (int i = 0; i < 6; ++i) {
        float layer = float(i);
        float square = 14.0 - floor(layer * 0.5) * 2.0;
        // The flakes of a layer fall together, in rows; the wind takes each
        // row by itself, one sooner than another, and as far as it is light.
        float y = p.y - floor(time * (5.0 + 1.9 * layer));
        float row = floor(y / square);
        vec2 which = vec2(row, 7.0 + 13.0 * layer);
        float ease = clamp((t - 1.8 * grain(which + 1.0)) / (1.4 + 2.0 * grain(which + 2.0)), 0.0, 1.0);
        ease = 1.0 - (1.0 - ease) * (1.0 - ease) * (1.0 - ease);
        float weight = grain(which + 3.0);
        float reach = stage.x * (0.03 + 0.42 * weight * weight);
        float x = p.x - floor(reach * mix(before, after, ease));
        vec2 cell = vec2(floor(x / square), row);
        if (grain(cell + layer * 17.0) > 0.32)
            continue;
        // Swaying within its square, and tossed about there while the gust
        // has it.
        float own = 6.28 * grain(vec2(cell.x * 1.3, cell.y + layer));
        float tossed = ease * (1.0 - ease) * 4.0 * min(1.0, 3.0 * abs(after - before));
        vec2 flake = 3.0 + vec2(grain(cell * 1.9 + 2.0), grain(cell * 0.3 + 8.0)) * (square - 7.0)
                     + vec2(sin(time * (0.9 + 0.2 * layer) + own) * 1.6, tossed * 3.0 * sin(own + 5.0 * t));
        vec2 d = abs(vec2(x, y) - cell * square - floor(flake));
        // Far ones a dot, near ones a little cross.
        if (layer < 4.0 ? d.x + d.y < 0.5 : d.x + d.y < 1.5 && min(d.x, d.y) < 0.5)
            light = max(light, 0.45 + 0.25 * floor(layer * 0.5));
    }
    vec3 color = mix(ink.rgb, vec3(1.0), 0.5);
    fragColor = vec4(color * light, light) * qt_Opacity;
}
