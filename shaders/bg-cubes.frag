#version 440
// Settings → Look → Effects → Background Effect's Glass Cubes, and a part of
// the Demo: down the axis of a lattice of glass cubes, row behind row as far
// as the eye goes, each with a smaller one inside. They turn together, and
// the turn runs down the rows as a wave, so the whole keeps its pattern.
//
// The line of sight goes from one cell of the lattice to the next, and
// through the cube in it, which lets most of the light through.
//
// In the Demo the cubes grow out of the dark, the near ones first; at the end
// they shrink to sparks and fall together into one light, which bursts into
// the Stardust (bg-stardust.frag).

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

const int CELLS = 24;

// What a line meets of a cube: x how much of its faces' light, y of its
// edges'; nothing where it misses it.
vec2 cube(vec3 from, vec3 ray, float half_, float line)
{
    vec3 inverse = 1.0 / ray;
    vec3 middle = -from * inverse;
    vec3 reach = abs(inverse) * half_;
    vec3 a = middle - reach, b = middle + reach;
    float enter = max(max(a.x, a.y), a.z), leave = min(min(b.x, b.y), b.z);
    if (enter > leave || leave < 0.0)
        return vec2(0.0);
    vec3 p = (from + ray * enter) / half_, q = (from + ray * leave) / half_;
    vec3 u = abs(p), v = abs(q);
    // The middle one of the three: 1 on an edge of the face the point is on.
    float near = max(min(u.x, u.y), max(min(u.y, u.z), min(u.x, u.z)));
    float far = max(min(v.x, v.y), max(min(v.y, v.z), min(v.x, v.z)));
    // Each of the sides in a light of its own, and streaks in the glass.
    float side = a.x > a.y && a.x > a.z ? 0.80 : a.y > a.z ? 1.25 : 1.0;
    float streak = 0.88 + 0.12 * sin(dot(p, vec3(9.0, 5.0, 7.0)) + 3.0 * sin(p.x * 3.0 + p.y * 2.0));
    return vec2(side * streak * (0.75 + 0.25 * smoothstep(0.2, 1.0, near)) + 0.20,
                smoothstep(1.0 - line, 1.0 - line * 0.35, near) + 0.35 * smoothstep(1.0 - line, 1.0, far));
}

void main()
{
    vec2 p = floor(qt_TexCoord0 * size) + origin + 0.5;
    vec2 at = (p - 0.5 * stage) / (0.5 * stage.y);
    // The view rolls, very slowly, and never leaves the axis by much.
    float roll = 0.22 * sin(time * 0.11);
    at = vec2(at.x * cos(roll) - at.y * sin(roll), at.x * sin(roll) + at.y * cos(roll));
    vec3 eye = vec3(0.10 * sin(time * 0.31), 0.10 * cos(time * 0.24), time * 0.95);
    vec3 ray = normalize(vec3(at, 0.80)) + vec3(0.00013, 0.00017, 0.0);

    // The rows lie round the axis: it runs between four of them, clear.
    vec3 from = eye + vec3(0.5, 0.5, 0.0);
    vec3 cell = floor(from);
    vec3 way = sign(ray);
    vec3 step3 = abs(1.0 / ray);
    vec3 next = (cell + 0.5 + 0.5 * way - from) / ray;
    float z = 0.0;
    vec3 light = vec3(0.0);
    float left = 1.0;
    float ending = span > 0.0 ? smoothstep(span - 3.2, span - 0.6, clock) : 0.0;
    for (int i = 0; i < CELLS; ++i) {
        vec2 row = cell.xy;
        float grown = 1.0;
        if (span > 0.0) {
            float off = cell.z - eye.z;
            grown = smoothstep(0.0, 1.0, (clock + 0.4 - 0.16 * off) / 1.5) * smoothstep(0.0, 0.5, clock) * (1.0 - 0.93 * smoothstep(0.0, 1.0, (clock - (span - 3.2) - 0.05 * off) / 1.7));
        }
        if (abs(row.x) + abs(row.y) > 0.5 && grown > 0.01) {
            vec3 to = from - cell - 0.5;
            // The wave: how far the cubes of this rank have turned.
            float turn = 0.34 * sin(cell.z * 0.30 - time * 0.8);
            float c = cos(turn), s = sin(turn);
            to = vec3(to.x * c - to.y * s, to.x * s + to.y * c, to.z);
            vec3 bent = vec3(ray.x * c - ray.y * s, ray.x * s + ray.y * c, ray.z);
            // And they lean back and forth with it.
            float t2 = 0.30 * cos(cell.z * 0.30 - time * 0.8);
            c = cos(t2);
            s = sin(t2);
            to = vec3(to.x * c + to.z * s, to.y, to.z * c - to.x * s);
            bent = vec3(bent.x * c + bent.z * s, bent.y, bent.z * c - bent.x * s);
            vec2 shell = cube(to, bent, 0.285 * grown, 0.085);
            if (shell.x > 0.0) {
                vec2 core = cube(to, bent, 0.165 * grown, 0.12);
                float away = exp(-z * 0.150);
                // Pulses of light go down the rows, orange, the next
                // one after every second and a half.
                float pulse = smoothstep(1.7, 0.0, abs(mod(cell.z - eye.z - time * 6.0 + 4.5, 9.0) - 4.5));
                vec3 body = mix(vec3(0.075, 0.20, 0.92), vec3(1.0, 0.36, 0.08), pulse);
                vec3 edge = mix(vec3(0.22, 0.52, 1.0), vec3(1.0, 0.82, 0.50), pulse);
                body = mix(body, vec3(1.0, 0.10, 0.62), ending);
                edge = mix(edge, vec3(1.0, 0.72, 0.92), ending);
                light += left * away * (body * (shell.x * 0.62 + core.x * 0.16) + edge * (shell.y * 0.50 + core.y * 0.16));
                left *= 0.34;
                if (left < 0.03)
                    break;
            }
        }
        if (next.x < next.y && next.x < next.z) {
            z = next.x;
            next.x += step3.x;
            cell.x += way.x;
        } else if (next.y < next.z) {
            z = next.y;
            next.y += step3.y;
            cell.y += way.y;
        } else {
            z = next.z;
            next.z += step3.z;
            cell.z += way.z;
        }
    }
    light *= 1.45;
    if (ending > 0.0) {
        // The one light, growing until it is all there is.
        float far = length(at);
        float burst = smoothstep(span - 1.7, span, clock);
        light *= 1.0 - smoothstep(span - 1.0, span - 0.2, clock);
        light += vec3(0.80, 0.26, 0.60) * burst * burst * min(1.0, exp(-far * mix(14.0, 0.0, burst * burst)));
    }
    light = min(light, 1.0);
    float cover = mix(0.62, 0.70, ending);
    fragColor = vec4(light * cover, cover) * qt_Opacity;
}
