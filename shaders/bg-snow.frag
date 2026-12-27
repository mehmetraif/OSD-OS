#version 440
// Settings → Look → Effects → Background Effect's Snow: flakes falling down the window, swaying
// as they fall, the nearer ones bigger and faster. Now and then a gust of
// wind runs along the foot of it and scatters those it catches, each its own
// way, while the ones higher up fall on. In art pixels, on the screen's grid,
// as the Matrix rain is (bg-matrix.frag).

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

// A gust comes once in so many seconds.
const float EVERY = 11.0;

// How hard it blows at `at`, 0 to 1, `t` seconds into gust `n`: a gust is
// three tongues of wind running along the foot of the screen, one after
// another and none like the next, hard at the very foot and gone about half
// way up. The snow over them, and between them, falls as if there were none.
float wind(vec2 at, float t, float n)
{
    float hard = 0.0;
    for (int k = 0; k < 3; ++k) {
        vec2 which = vec2(n, 31.0 + 5.0 * float(k));
        float width = stage.x * (0.14 + 0.13 * grain(which));
        float eye = stage.x * (0.30 + 0.16 * grain(which + 1.0)) * (t - 1.1 * float(k) - 0.9 * grain(which + 2.0)) - width;
        float along = (at.x - eye) / width;
        // Sudden at its front, dying away behind it.
        float here = smoothstep(1.0, 0.55, along) * smoothstep(-2.0, 0.2, along);
        float top = 0.42 + 0.26 * grain(which + 3.0) + 0.10 * (1.0 - here);
        hard = max(hard, here * smoothstep(top, 1.0, at.y / stage.y));
    }
    return hard;
}

void main()
{
    vec2 p = floor(qt_TexCoord0 * size) + origin;
    float n = floor(time / EVERY);
    float t = time - n * EVERY - 1.0 - 2.0 * grain(vec2(n, 41.0));
    float hard = t > 0.0 ? wind(p, t, n) : 0.0;
    float light = 0.0;
    for (int i = 0; i < 3; ++i) {
        float layer = float(i);
        float square = 13.0 - 3.0 * layer;
        float column = floor(p.x / square);
        // Each column of squares falls at its own pace, and sways.
        float fall = time * (4.0 + 4.0 * layer + 3.0 * grain(vec2(column, layer)));
        float sway = sin(time * (0.9 + 0.5 * layer) + grain(vec2(column, 3.0)) * 6.28) * (1.0 + layer);
        vec2 q = p - vec2(floor(sway), floor(fall));
        vec2 cell = floor(q / square);
        if (grain(cell + layer * 17.0) > 0.22 + 0.06 * layer)
            continue;
        vec2 flake = floor(vec2(grain(cell * 1.9 + 2.0), grain(cell * 0.3 + 8.0)) * (square - 2.0));
        vec2 d = abs(floor(q - cell * square) - flake);
        // Far ones a dot, near ones a little cross; the wind takes the light
        // ones first.
        if ((layer < 2.0 && d.x + d.y < 0.5) || (layer >= 2.0 && d.x + d.y < 1.5 && min(d.x, d.y) < 0.5)) {
            float heavy = 0.08 + 0.75 * grain(cell * 0.7 + 4.0);
            light = max(light, (0.45 + 0.25 * layer) * smoothstep(heavy + 0.12, heavy, hard));
        }
    }
    // What the wind has caught: flakes driven along, each at a pace of its
    // own and tossed up and down by itself, so that they scatter.
    if (t > 0.0 && p.y > stage.y * 0.3) {
        for (int i = 0; i < 2; ++i) {
            float layer = float(i);
            float row = floor(p.y / 9.0);
            for (int j = -2; j < 3; ++j) {
                float lane = row + float(j);
                float pace = 38.0 + 74.0 * grain(vec2(lane, 11.0 + layer)) + 22.0 * layer;
                float run = floor(pace * t);
                float square = floor((p.x - run) / 13.0);
                vec2 cell = vec2(square, lane + 57.0 * layer);
                float toss = 6.28 * grain(cell * 1.3 + 5.0);
                vec2 flake = vec2(square * 13.0 + run + floor(10.0 * grain(cell + 9.0)),
                                  lane * 9.0 + floor(9.0 * grain(cell * 2.1 + 6.0)
                                                     + (4.0 + 7.0 * grain(cell * 0.9 + 1.0)) * sin(toss + t * (2.0 + 3.5 * grain(cell * 1.7 + 3.0)))));
                float held = wind(flake, t, n);
                if (grain(cell * 0.37 + n) > held * 0.85)
                    continue;
                vec2 d = p - flake;
                float lit = (0.70 + 0.30 * layer) * smoothstep(0.0, 0.22, held);
                if (d.y == 0.0 && d.x <= 0.0 && d.x >= -2.0 - layer)
                    light = max(light, lit * (1.0 + 0.25 * d.x));
                else if (layer > 0.0 && d.x == 0.0 && abs(d.y) == 1.0)
                    light = max(light, lit * 0.8);
            }
        }
    }
    vec3 color = mix(ink.rgb, vec3(1.0), 0.5);
    fragColor = vec4(color * light, light) * qt_Opacity;
}
