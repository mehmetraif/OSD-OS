#version 440
// Settings → Look → Effects → Transition's Glitch: the old window's signal
// breaks up. Bars of it are torn aside, their colours come apart, blocks fall
// out and show the new one, more of them with every jolt, until a last few
// slip into place. In art pixels, a new picture every so many of a second's.

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float progress;   // 0 the old window, 1 the new
    float px;         // screen pixels to an art pixel
    vec2 resolution;  // the screen, in its pixels
    vec2 corner;      // of no matter here but that no two are the same
    vec4 ink;         // the colour scheme's colour
};
layout(binding = 1) uniform sampler2D from;
layout(binding = 2) uniform sampler2D to;

float grain(vec2 p)
{
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

vec4 window(vec2 cell, vec2 art, float isNew)
{
    vec2 at = (clamp(cell, vec2(0.0), art - 1.0) + 0.5) / art;
    return isNew > 0.5 ? texture(to, at) : texture(from, at);
}

void main()
{
    vec2 art = resolution / px;
    vec2 cell = floor(qt_TexCoord0 * art);
    // The jolts, eleven of them, each a picture held for a moment.
    float jolt = floor(progress * 11.0) + 23.0 * corner.x + 51.0 * corner.y;
    // How broken it is: at its worst in the middle.
    float broken = sin(3.14159265 * clamp(progress, 0.0, 1.0));
    broken *= 0.45 + 0.55 * grain(vec2(jolt, 7.0));

    // Bars of the picture, some thick and some thin, torn aside.
    float thick = floor(cell.y / (6.0 + floor(18.0 * grain(vec2(jolt, 3.0)))));
    float thin = floor(cell.y / 3.0);
    float torn = step(1.0 - 0.60 * broken, grain(vec2(thick, jolt))) * (grain(vec2(thick, jolt + 9.0)) - 0.5) * 90.0;
    torn += step(1.0 - 0.22 * broken, grain(vec2(thin, jolt + 31.0))) * (grain(vec2(thin, jolt + 40.0)) - 0.5) * 40.0;
    torn = floor(torn * broken);
    vec2 at = vec2(cell.x + torn, cell.y);

    // The blocks that have changed over, more at every jolt; none goes back.
    vec2 block = floor(vec2(cell.x + torn, cell.y) / vec2(20.0, 9.0));
    float turn = 0.12 + 0.70 * grain(block + 3.0 * corner);
    float isNew = step(turn, progress);

    // Its colours apart.
    float apart = floor(1.0 + 7.0 * broken * grain(vec2(thick, jolt + 17.0))) * step(0.02, broken) * step(progress, 0.995);
    vec4 middle = window(at, art, isNew);
    vec4 color = vec4(window(at - vec2(apart, 0.0), art, isNew).r, middle.g, window(at + vec2(apart, 0.0), art, isNew).b, middle.a);

    // A block that is turning over: its cells as bits, in the scheme's ink.
    float turning = smoothstep(0.075, 0.0, abs(progress - turn)) * step(progress, 0.93);
    vec2 bit = floor(cell / 2.0);
    float set = step(0.55, grain(bit + jolt * 3.0));
    color.rgb = mix(color.rgb, ink.rgb * set * (0.55 + 0.45 * grain(bit * 1.7 + jolt)), step(0.35, turning) * 0.85);

    // And here and there a line of it gone white.
    float gone = step(1.0 - 0.05 * broken, grain(vec2(thin, jolt + 77.0))) * step(grain(vec2(floor(cell.x / 30.0), thin + jolt)), 0.5);
    color = mix(color, vec4(1.0), gone * 0.8);
    fragColor = vec4(color.rgb, max(color.a, max(gone, turning))) * qt_Opacity;
}
