#version 440
// Settings → Look → Effects → Transition's Flames: a fire breaks out at the
// old window's foot and climbs until it covers the screen, then sinks back
// to the foot and goes out, the new window behind it. The Fire background's
// flames (bg-fire.frag), in its colours and dithered as they are, on whole
// art pixels.

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float progress;   // 0 the old window, 1 the new
    vec2 resolution;  // the screen, in its pixels
    float px;         // screen pixels to an art pixel
    vec2 corner;      // of no matter here but that a fire isn't always the same one
};

layout(binding = 1) uniform sampler2D from;
layout(binding = 2) uniform sampler2D to;

float grain(vec2 p)
{
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

float smoke(vec2 p)
{
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    return mix(mix(grain(i), grain(i + vec2(1.0, 0.0)), u.x),
               mix(grain(i + vec2(0.0, 1.0)), grain(i + vec2(1.0, 1.0)), u.x), u.y);
}

float turbulence(vec2 p)
{
    float sum = 0.0;
    float amount = 0.5;
    for (int i = 0; i < 4; ++i) {
        sum += amount * smoke(p);
        p = p * 2.03 + vec2(1.7, 9.2);
        amount *= 0.5;
    }
    return sum;
}

void main()
{
    vec2 art = resolution / px;
    vec2 cell = floor(qt_TexCoord0 * art);
    vec2 at = (cell + 0.5) / art;
    // Up from the foot, the screen's height 1.
    float up = (art.y - cell.y) / art.y;
    float rise = progress * 4.4;
    vec2 q = vec2(cell.x + 211.0 * corner.x + 97.0 * corner.y, art.y - cell.y);
    float flame = turbulence(vec2(q.x * 0.060, q.y * 0.045 - rise * 2.1)) * 0.75
                + turbulence(vec2(q.x * 0.19 + 5.0, q.y * 0.12 - rise * 3.6)) * 0.30;

    // How high the fire stands: up past the top by the middle of the change,
    // and down again. It burns upwards all the while.
    float height = mix(-0.28, 1.36, smoothstep(0.0, 0.48, progress) * (1.0 - smoothstep(0.52, 1.0, progress)));
    float heat = (height - up) * 1.5 + (flame - 0.52) * 1.35;
    heat = min(heat, 0.10 + flame * 0.95);
    // The windows change places while nothing is seen of either.
    vec4 behind = progress < 0.5 ? texture(from, at) : texture(to, at);
    // Lit by the fire near it.
    float near = smoothstep(-0.45, 0.0, heat);
    behind.rgb += vec3(0.42, 0.13, 0.02) * near * near;

    heat += mod(cell.x + cell.y, 2.0) < 1.0 ? 0.025 : -0.025;
    vec3 color;
    if (heat < 0.0)       { fragColor = clamp(behind, 0.0, 1.0) * qt_Opacity; return; }
    else if (heat < 0.10) { color = vec3(0.45, 0.04, 0.0); }
    else if (heat < 0.22) { color = vec3(0.78, 0.12, 0.0); }
    else if (heat < 0.36) { color = vec3(1.0, 0.42, 0.0); }
    else if (heat < 0.50) { color = vec3(1.0, 0.68, 0.06); }
    else if (heat < 0.64) { color = vec3(1.0, 0.90, 0.3); }
    else                  { color = vec3(1.0, 1.0, 0.8); }
    fragColor = vec4(color, 1.0) * qt_Opacity;
}
