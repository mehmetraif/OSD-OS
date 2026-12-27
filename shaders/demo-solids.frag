#version 440
// The Demo's solids (Settings → Look → Effects → Background Effect): a turning
// cube in the logo's colours, that turns into a ring, a cut jewel and a
// wobbling ball of chrome, each before a ground of its own. It begins as the
// square the logo turned into (demo-logo.frag); at the end the ball comes
// nearer until there is nothing else, and what is inside it is the next part
// (bg-cubes.frag).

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

float plasma(vec2 p, float t)
{
    return sin(p.x * 2.3 + t) + sin(p.y * 2.9 - t * 1.3) + sin((p.x + p.y) * 1.9 + t * 0.7)
         + sin(length(p - 0.8 * vec2(sin(t * 0.6), cos(t * 0.8))) * 4.6 - t * 1.4);
}

// What is behind the solids, each with a pattern and colours of its own:
// the cube a plasma, the ring two rings of waves running into each other, the
// jewel a kaleidoscope, the ball a whirl.
vec3 behind(vec2 p, float shape)
{
    float t = clock * 0.7;
    if (shape < 0.5) {
        float v = plasma(p * 1.1, t) * 0.16;
        return ramp(vec3(0.03, 0.01, 0.13), vec3(0.26, 0.03, 0.42), vec3(0.04, 0.36, 0.52), 0.5 + 0.5 * sin(6.2832 * v));
    }
    if (shape < 1.5) {
        float v = sin(length(p - vec2(sin(t * 0.7), 0.6 * cos(t * 0.9))) * 11.0 - t * 4.0)
                + sin(length(p + vec2(0.9 * cos(t * 0.5), 0.7 * sin(t * 0.8))) * 11.0 - t * 3.2);
        return ramp(vec3(0.10, 0.0, 0.02), vec3(0.50, 0.04, 0.03), vec3(0.88, 0.40, 0.04), 0.5 + 0.25 * v);
    }
    if (shape < 2.5) {
        // Folded on itself in six, turning.
        float a = atan(p.y, p.x) + t * 0.35, r = length(p);
        a = abs(mod(a, 1.0471976) - 0.5235988);
        vec2 k = r * vec2(cos(a), sin(a));
        float v = sin(k.x * 7.0 - t * 2.6) + sin(k.y * 13.0 + t * 1.7) + sin((k.x + k.y * 1.7) * 6.0 + t);
        return ramp(vec3(0.0, 0.06, 0.05), vec3(0.0, 0.33, 0.21), vec3(0.50, 0.72, 0.10), 0.5 + 0.17 * v);
    }
    float r = length(p) + 0.05;
    float v = sin(atan(p.y, p.x) * 3.0 + 5.0 * log(r) - t * 3.4) + 0.5 * sin(atan(p.y, p.x) * 2.0 - 3.0 * log(r) - t * 2.0);
    return ramp(vec3(0.01, 0.02, 0.12), vec3(0.04, 0.15, 0.58), vec3(0.45, 0.72, 0.95), 0.5 + 0.33 * v) * smoothstep(0.0, 0.7, r);
}

// The chrome of each: the light over its horizon, the sky's top, the ground.
vec3 metal(float up, float shape)
{
    vec3 light = vec3(0.90, 1.0, 1.0), sky = vec3(0.0, 0.50, 0.66), ground = vec3(0.13, 0.02, 0.04);
    if (shape > 2.5) {
        light = vec3(1.0, 0.95, 0.74);
        sky = vec3(0.95, 0.47, 0.03);
        ground = vec3(0.17, 0.05, 0.02);
    } else if (shape > 1.5) {
        light = vec3(1.0, 0.84, 0.92);
        sky = vec3(0.88, 0.03, 0.36);
        ground = vec3(0.12, 0.0, 0.11);
    }
    return mix(ground, mix(light, sky, clamp(up * 1.3, 0.0, 1.0)), smoothstep(-0.12, 0.10, up));
}

// The solid there is now, `shape` 0 the cube, 1 the ring, 2 the jewel, 3 the
// ball; between two, one becoming the other.
float solid(vec3 p, float shape)
{
    vec3 a = abs(p);
    vec3 d = a - 0.62;
    float cube = length(max(d, 0.0)) + min(max(d.x, max(d.y, d.z)), 0.0) - 0.03;
    vec2 r = vec2(length(p.xz) - 0.78, p.y);
    float ring = length(r) - 0.30;
    float jewel = max((a.x + a.y + a.z - 1.28) * 0.57735, a.y - 0.78);
    float ball = length(p) - 0.86 - 0.085 * sin(p.x * 6.0 + clock * 2.3) * sin(p.y * 6.0 - clock * 1.9) * sin(p.z * 6.0 + clock * 1.6);
    float s = mix(cube, ring, smoothstep(0.0, 1.0, shape));
    s = mix(s, jewel, smoothstep(1.0, 2.0, shape));
    s = mix(s, ball, smoothstep(2.0, 3.0, shape));
    return s;
}

// How far something is `t` seconds after it set off, two seconds on its way
// to full speed, 1 a second.
float gone(float t)
{
    return t < 2.0 ? 0.25 * t * t : t - 1.0;
}

void main()
{
    vec2 p = floor(qt_TexCoord0 * size) + origin + 0.5;
    vec2 at = (p - 0.5 * stage) / (0.5 * stage.y) * vec2(1.0, -1.0);
    float swallowed = smoothstep(span - 2.4, span - 0.1, clock);
    // Each solid stays for a while, and a second later it is the next.
    float each = (span - 2.6) / 4.0;
    float n = floor(clock / each);
    float shape = min(3.0, n + smoothstep(each - 1.3, each, clock - n * each));
    // The one it is, the one it turns into, and how far.
    float is = floor(shape), next = min(3.0, is + 1.0), turned = shape - is;
    vec3 light = behind(at, is);
    if (turned > 0.0) {
        // The next one's ground spreads from behind the solid.
        light = mix(light, behind(at, next), smoothstep(0.0, 0.25, turned * 2.2 - length(at)));
    }
    light *= 0.80 * smoothstep(0.0, 2.5, clock);
    float a = gone(clock) * 0.9, b = gone(clock) * 0.63;
    float ca = cos(a), sa = sin(a), cb = cos(b), sb = sin(b);
    // Turning the eye round the solid is turning the solid.
    float free = smoothstep(0.0, 3.0, clock) * (1.0 - swallowed);
    vec3 eye = vec3(-0.45 * sin(clock * 0.5) * free, (0.08 - 0.16 * abs(sin(clock * 1.7))) * free, mix(-3.4, -1.02, swallowed));
    vec3 ray = normalize(vec3(at, 2.05));
    float close = dot(-eye, ray);
    if (dot(eye, eye) - close * close < 1.75) {
        float z = max(0.0, close - 1.35);
        vec3 q = vec3(0.0);
        float hit = 0.0;
        for (int i = 0; i < 30; ++i) {
            q = eye + ray * z;
            q = vec3(q.x * ca + q.z * sa, q.y, q.z * ca - q.x * sa);
            q = vec3(q.x, q.y * cb - q.z * sb, q.y * sb + q.z * cb);
            float s = solid(q, shape);
            if (s < 0.004) {
                hit = 1.0;
                break;
            }
            z += s * 0.88;
            if (z > close + 1.4)
                break;
        }
        if (hit > 0.5) {
            vec2 e = vec2(0.012, -0.012);
            vec3 normal = normalize(e.xyy * solid(q + e.xyy, shape) + e.yyx * solid(q + e.yyx, shape)
                                  + e.yxy * solid(q + e.yxy, shape) + e.xxx * solid(q + e.xxx, shape));
            // On its faces: the plasma, in squares.
            vec3 w = abs(normal);
            vec2 face = w.x > w.y && w.x > w.z ? q.yz : w.y > w.z ? q.xz : q.xy;
            vec2 tile = floor(face * 6.45);
            float check = mod(tile.x + tile.y, 2.0);
            vec3 painted = ours(plasma(tile / 3.2, clock * 1.3) * 0.17) * (0.62 + 0.38 * check);
            // Back where the light is: turned as the eye was, the other way.
            normal = vec3(normal.x, normal.y * cb + normal.z * sb, normal.z * cb - normal.y * sb);
            normal = vec3(normal.x * ca - normal.z * sa, normal.y, normal.z * ca + normal.x * sa);
            float sun = max(0.0, dot(normal, normalize(vec3(-0.5, 0.75, -0.65))));
            vec3 back = reflect(ray, normal);
            // Chrome: a bright sky over a dark ground, and what is behind
            // the eye in it.
            vec3 chrome = mix(metal(back.y, max(1.0, is)), metal(back.y, max(1.0, next)), turned);
            chrome += behind(back.xy * 1.6, is) * 0.35;
            float shiny = smoothstep(0.3, 1.0, shape);
            vec3 colour = mix(painted * (0.25 + 0.95 * sun), chrome, shiny);
            colour += vec3(1.0) * pow(max(0.0, dot(back, normalize(vec3(-0.5, 0.75, -0.65)))), 30.0) * 0.9;
            light = colour * (1.0 - smoothstep(0.72, 0.98, swallowed));
        }
    }
    light = min(light, 1.0);
    float cover = mix(0.70, 0.62, swallowed);
    fragColor = vec4(light * cover, cover) * qt_Opacity;
}
