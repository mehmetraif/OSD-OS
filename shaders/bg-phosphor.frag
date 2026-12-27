#version 440
// Settings → Look → Effects → Background Effect's Phosphor: a picture tube
// seen from a hand's breadth away, tilted, with data running over it: great
// blocks and small ones, holes cut in them, thin lines across, each column
// and each line at a pace of its own. In focus its red, green and blue dots
// are seen one by one; towards the top and the foot they run together, and
// what is lit is a soft white.

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    vec2 size;
    vec2 origin;
    vec2 stage;
    float time;
};

float grain(vec2 p)
{
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

// What is lit at a dot of the tube, its triad's place: 0 to 1.
float data(vec2 at)
{
    vec2 q = floor(at);
    // Blocks of an uneven size: their rows and columns are bent first.
    float x = q.x + 4.0 * sin(q.x * 0.21) + 2.0 * sin(q.x * 0.083 + 2.0);
    float column = floor(x / 12.0);
    float own = grain(vec2(column, 1.0));
    float y = q.y + 5.0 * sin(q.y * 0.17 + own * 6.0) - floor(time * (1.0 + 7.0 * own * own)) * (own > 0.5 ? 1.0 : -1.0);
    float block = floor(y / 11.0);
    float kind = grain(vec2(column, block) + 3.0);
    // In a block: nothing, all of it, or stripes of its own width, from one
    // dot to half the block, their brightness falling off down the block.
    float into = y - block * 11.0;
    float every = 2.0 + floor(grain(vec2(column, block) + 17.0) * 7.0);
    float lit = kind < 0.42 ? 0.0
              : kind < 0.60 ? 1.0 - 0.55 * grain(vec2(block, column)) * into / 11.0
              : step(mod(into, every), 0.5 * every - 0.4) * (1.0 - 0.04 * into);
    // A few holes and a few loose bits.
    float bit = grain(vec2(floor(q.x / 3.0), floor(y / 2.0)) + 21.0);
    lit = lit > 0.0 ? lit * step(0.07, bit) : step(0.955, bit) * 0.8;
    // Lines, one dot high, that run sideways across it all.
    float pace = floor(time * (8.0 + 30.0 * grain(vec2(q.y, 5.0))));
    float dash = grain(vec2(floor((q.x + pace) / (14.0 + 24.0 * grain(vec2(q.y, 6.0)))), q.y + 40.0));
    return max(lit, step(0.80, dash) * step(0.80, grain(vec2(q.y, 9.0))) * 0.85);
}

void main()
{
    vec2 p = floor(qt_TexCoord0 * size) + origin + 0.5;
    vec2 at = (p - 0.5 * stage) / (0.5 * stage.y);
    // The tube is tilted, leans back, and is looked over slowly.
    at = vec2(at.x * 0.9945 - at.y * 0.1045, at.x * 0.1045 + at.y * 0.9945);
    float depth = 1.0 / (1.0 + 0.30 * at.y);
    vec2 glass = vec2(at.x * depth, at.y * depth * 1.28) * 19.0 + vec2(time * 1.1, time * 0.8);

    // In focus across the middle.
    float blur = smoothstep(0.22, 0.95, abs(at.y + 0.08));
    vec3 dots = vec3(0.0);
    for (int i = 0; i < 3; ++i) {
        // The channel's dot of the triad, every other row half a triad on.
        vec2 q = glass + vec2(float(i) / 3.0, 0.0);
        q.x += 0.5 * mod(floor(q.y), 2.0);
        vec2 d = (fract(q) - 0.5) * vec2(1.0, 0.92);
        float spot = smoothstep(0.30, 0.12, length(d));
        float shown = data(q);
        float value = 0.055 * spot + shown * (spot * 1.55 + 0.16);
        if (i == 0)
            dots.r = value;
        else if (i == 1)
            dots.g = value;
        else
            dots.b = value;
    }
    // Out of focus: what is lit all round it, run together. Every pixel
    // looks round it from an angle of its own, so no edge shows twice.
    float soft = 0.0;
    float turn = grain(p) * 6.2832;
    float wide = 0.5 + 1.9 * blur;
    for (int i = 0; i < 6; ++i) {
        float n = float(i);
        float a = turn + n * 2.39996;
        soft += data(glass + vec2(cos(a), sin(a)) * wide * sqrt((n + 0.7) / 6.0));
    }
    soft /= 6.0;
    vec3 light = mix(dots, vec3(0.045) + soft * vec3(1.12, 1.10, 1.06), smoothstep(0.10, 0.80, blur));
    // What is bright spills over a little everywhere.
    light += soft * 0.14;
    light = min(light, 1.0);
    float cover = 0.80;
    fragColor = vec4(light * cover, cover) * qt_Opacity;
}
