#version 440
// The Demo's logo (Settings → Look → Effects → Background Effect): the lines
// the Neon Road leaves (bg-road.frag) break into dots, and the dots that lie
// in the OSD/OS logo's letters grow together into it while the others go out.
// Copper bars run over the letters, in front of a honeycomb of light, and it
// sways. At the end it turns, faster and faster, its squares changing over
// one by one, into the front of the solids' cube (demo-solids.frag).
// The letters are the logo's own (assets/images/logo-wordmark.svg), drawn
// here box by box.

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

float grain(vec2 p)
{
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

// Three colours, one into the next, at 0 to 1.
vec3 ramp(vec3 a, vec3 b, vec3 c, float at)
{
    return at < 0.5 ? mix(a, b, at * 2.0) : mix(b, c, at * 2.0 - 1.0);
}

// The logo's colours, the honeycomb's and the cube's: violet, pink and a
// light blue, round and round.
vec3 ours(float v)
{
    return ramp(vec3(0.20, 0.08, 0.62), vec3(0.98, 0.14, 0.62), vec3(0.28, 0.92, 1.0), 0.5 + 0.5 * cos(6.2832 * v));
}

// The road's lines' own, and the solids' plasma: as they have them.
vec3 neon(float h)
{
    return clamp(0.52 + 0.60 * cos(6.2832 * (h + vec3(0.0, 0.67, 0.33))), 0.0, 1.0);
}

float plasma(vec2 p)
{
    return sin(p.x * 2.3) + sin(p.y * 2.9) + sin((p.x + p.y) * 1.9) + sin(length(p - vec2(0.0, 0.8)) * 4.6);
}

vec3 hexagon(vec2 p)
{
    const vec2 step2 = vec2(1.0, 1.7320508);
    vec2 a = mod(p, step2) - 0.5 * step2;
    vec2 b = mod(p + 0.5 * step2, step2) - 0.5 * step2;
    vec2 in2 = dot(a, a) < dot(b, b) ? a : b;
    vec2 q = abs(in2);
    return vec3(p - in2, 0.5 - max(q.x, dot(q, vec2(0.5, 0.8660254))));
}

// Whether a point is in the box from `a` to `b`.
float box(vec2 p, float ax, float ay, float bx, float by)
{
    return step(ax, p.x) * step(p.x, bx) * step(ay, p.y) * step(p.y, by);
}

// The letters, each 44 wide and 60 high.
float letterO(vec2 p)
{
    return max(box(p, 8.1, 0.0, 36.1, 59.7), box(p, 0.0, 7.9, 44.2, 51.9)) * (1.0 - box(p, 11.7, 12.6, 32.5, 47.2));
}

float letterS(vec2 p)
{
    float ink = max(box(p, 8.1, 0.0, 36.1, 12.6), box(p, 8.1, 47.2, 36.1, 59.7));
    ink = max(ink, box(p, 0.0, 7.9, 11.7, 28.2));
    ink = max(ink, box(p, 8.1, 23.6, 36.1, 36.1));
    ink = max(ink, box(p, 32.5, 31.4, 44.2, 51.9));
    return max(ink, max(box(p, 32.5, 7.9, 44.2, 20.4), box(p, 0.0, 39.3, 11.7, 51.9)));
}

float letterD(vec2 p)
{
    float ink = box(p, 0.0, 0.0, 11.7, 59.7);
    ink = max(ink, max(box(p, 0.0, 0.0, 28.0, 12.6), box(p, 0.0, 47.2, 28.0, 59.7)));
    ink = max(ink, max(box(p, 24.4, 7.9, 36.1, 20.4), box(p, 24.4, 39.3, 36.1, 51.9)));
    return max(ink, box(p, 32.5, 15.7, 44.2, 44.0));
}

// The logo at a point, 316.6 by 59.8 from its top left: 1 in a letter; 2, 3
// and 4 in the slash's red, blue and green.
float logo(vec2 p)
{
    float ink = letterO(p);
    ink = max(ink, letterS(p - vec2(55.5, 0.0)));
    ink = max(ink, letterD(p - vec2(111.0, 0.0)));
    ink = max(ink, letterO(p - vec2(216.8, 0.0)));
    ink = max(ink, letterS(p - vec2(272.3, 0.0)));
    float across = p.x - (189.3 - 29.25 * p.y / 59.15);
    if (p.y > 0.6 && p.y < 59.8 && across > 0.0 && across < 22.6)
        ink = 2.0 + floor(across / 7.54);
    return ink;
}

// The road's lines, as many as it has bars, and half of what is between two.
const float LINES = 40.0;
const float HALF = 1.0 / LINES;
// Half the logo's width and height, the screen's height 2.
const vec2 PLATE = vec2(1.03, 0.1946);
// Half the front of the cube, as the solids' eye sees it.
const float FACE = 0.4845;

void main()
{
    vec2 p = floor(qt_TexCoord0 * size) + origin + 0.5;
    vec2 at = (p - 0.5 * stage) / (0.5 * stage.y);
    float far = length(at);
    // What it is made of, and what it turns into.
    float made = smoothstep(0.0, 1.0, (clock - 1.0 - 0.75 * far) / 1.3);
    float sharp = smoothstep(3.1, 3.9, clock);
    float leaving = smoothstep(span - 3.4, span - 0.25, clock);

    // The honeycomb, coming up as the dots go out.
    float bulge = 1.0 / sqrt(max(0.06, 1.0 - 0.30 * far * far));
    vec3 light = vec3(0.0);
    float shaft = 1.0;
    for (int i = 0; i < 6; ++i) {
        vec2 q = at * bulge * (3.4 + 0.5 * sin(clock * 0.21)) * shaft;
        // A cell in the very middle: the lattice has one half a cell away.
        vec3 cell = hexagon(q + vec2(0.0, 0.8660254));
        float beat = grain(floor(cell.xy * 4.0 + 0.5));
        float lit = 0.25 + 0.75 * smoothstep(0.55, 1.0, sin(clock * (0.6 + beat) + beat * 40.0));
        float share = 1.0 - float(i) / 6.0;
        float edge = smoothstep(0.075, 0.0, cell.z);
        // The letters' colours, running down it as they do.
        light += ours(at.y * 0.45 - clock * 0.18 + 0.10 * float(i)) * edge * lit * (i == 0 ? 0.95 : 0.24 * share);
        shaft *= 0.94;
    }
    light = light * (1.05 - 0.4 * far) * 0.65 + vec3(0.22, 0.08, 0.50) * exp(-far * 3.0) * 0.7;
    light *= smoothstep(1.6, 4.6, clock) * (1.0 - smoothstep(span - 3.4, span - 1.0, clock));

    // The lines, breaking into dots, which go out from the middle outwards.
    if (clock < 4.0) {
        vec2 grid = vec2(at.x, -at.y) / (2.0 * HALF);
        float dash = HALF * (1.0 - smoothstep(0.05, 1.05, clock));
        float dx = max(0.0, abs(fract(grid.x) - 0.5) * 2.0 * HALF - dash);
        float parted = smoothstep(0.05, 0.6, clock);
        vec3 lines = vec3(0.020, 0.024, 0.052) * (1.0 - made);
        float hot = 0.0;
        for (float k = -3.0; k <= 3.0; k += 1.0) {
            float j = floor((1.0 - at.y) * 0.5 * LINES) + k + 1.0;
            if (j < 1.0 || j > LINES)
                continue;
            float away = length(vec2(dx, -at.y - (2.0 * (j - 0.5) / LINES - 1.0)));
            float thick = 0.0075;
            float glow = thick / (away + thick * 0.8);
            lines += 0.75 * neon(j / LINES) * (glow * 0.36 + glow * glow * 1.7);
            hot = max(hot, 1.01 * smoothstep(thick * mix(0.95, 1.5, parted), thick * 0.25, away));
        }
        light += (lines + hot * hot) * (1.0 - made);
    }

    // The logo: a plate that lies still, sways, and at the end turns and
    // draws together into a square.
    float calm = smoothstep(4.4, 6.4, clock) * (1.0 - smoothstep(span - 5.4, span - 3.4, clock));
    vec2 q = at;
    q.y -= 0.06 * sin(clock * 1.7) * calm;
    q.x += calm * 0.075 * sin(q.y * 7.0 + clock * 2.6);
    q.y += calm * 0.050 * sin(q.x * 3.6 - clock * 2.1);
    q /= 1.0 + 0.06 * sin(clock * 1.3) * calm;
    float narrow = cos(12.5664 * leaving * leaving);
    q.x /= abs(narrow) < 0.03 ? 0.03 : narrow;
    vec2 on = q / mix(PLATE, vec2(FACE), smoothstep(0.15, 1.0, leaving));
    vec2 in316 = on * vec2(158.3, 29.9) + vec2(158.3, 29.9);
    float ink = 0.0;
    vec3 grown = vec3(0.0);
    if (sharp < 1.0) {
        // Still in dots: a dot is a letter's if its middle is, and it grows
        // until it meets the next; then the letters come into focus.
        vec2 cell = (floor(at / (2.0 * HALF)) + 0.5) * 2.0 * HALF;
        vec2 to = abs(at - cell);
        float reach = mix(0.006, HALF * 1.02, made);
        vec2 look_ = mix(cell, at, sharp) / PLATE;
        ink = logo(look_ * vec2(158.3, 29.9) + vec2(158.3, 29.9)) * step(max(to.x, to.y), mix(reach, 1.0, step(0.001, sharp))) * step(0.02, made);
        grown = neon(0.5 - 0.5 * cell.y) * (1.0 - made);
    } else {
        ink = logo(in316);
        // Its shadow, to the right and down.
        light *= 1.0 - 0.75 * step(0.5, logo(in316 - vec2(5.0, 5.0))) * smoothstep(3.9, 4.6, clock);
    }
    if (ink > 0.5) {
        vec3 colour;
        if (ink > 1.5) {
            colour = ink < 2.5 ? vec3(1.0, 0.24, 0.24) : ink < 3.5 ? vec3(0.18, 0.42, 1.0) : vec3(0.18, 0.88, 0.39);
        } else {
            // Copper bars, rolling down over the letters.
            float roll = in316.y / 59.8 * 2.2 - clock * 0.55;
            float shine = 0.5 + 0.5 * cos(6.2832 * roll * 1.5);
            colour = mix(vec3(0.86, 0.92, 1.0), ours(roll * 0.33), 0.78) * (0.42 + 0.72 * shine) + vec3(0.6) * pow(shine, 7.0);
        }
        light = mix(colour, grown + 0.3, 1.0 - made);
    }
    // Its squares, one after another, the cube's: the solids' first picture.
    if (leaving > 0.0 && max(abs(on.x), abs(on.y)) <= 1.0) {
        vec2 tile = floor(vec2(on.x, -on.y) * 0.65 * 6.45);
        if (grain(tile + 20.0) < smoothstep(0.12, 0.85, leaving) * 1.02) {
            float check = mod(tile.x + tile.y, 2.0);
            light = ours(plasma(tile / 3.2) * 0.17) * (0.62 + 0.38 * check) * 0.805;
        }
    }
    light = min(light, 1.0);
    float cover = mix(0.80, 0.70, leaving);
    fragColor = vec4(light * cover, cover) * qt_Opacity;
}
