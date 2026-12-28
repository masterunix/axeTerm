#version 440
// cool-retro-term's screen, without the curvature and the bezel.
// Ported from its terminal_static, terminal_dynamic and terminal_frame shaders,
// (c) 2013-2025 Filippo Scognamiglio, GPL-3.0-or-later.
//
// The original draws white on black, adds its effects, and maps the result to
// background + light * (font - background) at the end. Here the text already
// has its final colors. That mapping is linear, so an effect that adds k there
// adds k * (beam - ground) here, where beam is what white maps to, and the
// outcome is the same.
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float time;
    float bloom;
    float brightness;
    float burnIn;
    float burnInTime;
    float burnInLastUpdate;
    float scanlines;
    float scanSize;
    float raster;
    float staticNoise;
    float glowLine;
    float flicker;
    float jitter;
    float horizontalSync;
    float rgbShift;
    float ambient;
    float vignette;
    float lineSpeed;
    float lineSize;
    float chroma;
    float glassOpacity;
    float overText;
    float textBlur;
    vec2 logicalSize;
    vec2 pixels;
    vec2 noiseScale;
    vec4 ground;
    vec4 beam;
    vec4 still;
    vec4 still2;
    mat4 plain; // web pages, a column each
};
layout(binding = 1) uniform sampler2D source;
layout(binding = 2) uniform sampler2D glow;
layout(binding = 3) uniform sampler2D trail;
layout(binding = 4) uniform sampler2D noiseSource;

bool within(vec4 r) { return uv.x >= r.x && uv.x <= r.z && uv.y >= r.y && uv.y <= r.w; }
float rand2(vec2 v) { return fract(sin(dot(v, vec2(12.9898, 78.233))) * 43758.5453); }

// Everything a pixel adds to the background.
vec3 light(sampler2D s, vec2 at) { vec4 c = texture(s, at); return c.rgb - ground.rgb * c.a; }

// Light fades in its own color. With each channel at the pace of the beam's, yellow turned green on an amber screen, and white blue.
vec3 dim(vec3 c, vec3 full, float fade) {
    vec3 r = c / max(full, vec3(0.25 * max(full.r, max(full.g, full.b)) + 0.0001));
    return c * max(0.0, 1.0 - fade / clamp(max(r.r, max(r.g, r.b)), 0.0001, 1.0));
}

void main() {
    if (within(plain[0]) || within(plain[1]) || within(plain[2]) || within(plain[3])) { fragColor = texture(source, uv) * qt_Opacity; return; }
    vec3 span = beam.rgb - ground.rgb;
    vec3 way = mix(vec3(-1.0), vec3(1.0), step(vec3(0.0), span)); // paper-like looks run downwards
    float reach = length(vec2(0.5) - uv);
    vec4 roll = texture(noiseSource, vec2(fract(time / 2.048), fract(time / 1048.576)));

    vec2 at = uv;
    float syncStrength = mix(0.05, 0.35, horizontalSync);
    float slip = syncStrength - roll.r;
    slip = step(0.0, slip) * slip * syncStrength * horizontalSync;
    at.x += sin((uv.y + time) * mix(4.0, 40.0, roll.g)) * slip;

    vec4 grain = texture(noiseSource, noiseScale * at + vec2(fract(time / 0.051), fract(time / 0.237)));
    vec2 txt = at + (grain.ba - vec2(0.5)) * vec2(0.007, 0.002) * jitter * jitter;

    // terminal_static: color fringe, bloom, brightness, a trace of fixed dither
    float alpha = texture(source, txt).a;
    vec3 c = light(source, txt);
    if (textBlur > 0.0) {
        vec2 d = vec2(textBlur) / logicalSize;
        c = c * 0.36 + 0.16 * (light(source, txt + vec2(d.x, 0.0)) + light(source, txt - vec2(d.x, 0.0))
                               + light(source, txt + vec2(0.0, d.y)) + light(source, txt - vec2(0.0, d.y)));
    }
    if (rgbShift > 0.0) {
        vec3 r = light(source, txt + vec2(rgbShift, 0.0)), l = light(source, txt - vec2(rgbShift, 0.0));
        c.r = l.r * 0.10 + r.r * 0.30 + c.r * 0.60;
        c.g = l.g * 0.20 + r.g * 0.20 + c.g * 0.60;
        c.b = l.b * 0.30 + r.b * 0.10 + c.b * 0.60;
    }
    if (bloom > 0.0) {
        vec3 g = light(glow, txt) * way * bloom * texture(glow, txt).a;
        c += clamp(g, vec3(0.0), abs(span) * 0.5) * way;
    }
    c *= brightness;
    // No brighter than full power, no darker than off.
    float full = 1.0 + bloom;
    c = clamp(c * way + abs(span) * (rand2(uv) - 0.5) * 0.025 * full, vec3(0.0), abs(span) * full) * way;

    // terminal_dynamic: noise, the falling line, afterglow, scanlines
    float add = 0.0001 + grain.a * staticNoise * (1.0 - reach * 1.3);
    float height = logicalSize.y;
    add += fract(smoothstep(-lineSize, 0.0, at.y * height - (height + lineSize) * fract(time * 0.15 * lineSpeed))) * glowLine;
    float glassAlpha = 0.3 * ambient;
    add *= 1.0 - glassAlpha;

    if (burnIn > 0.0 && !within(still) && !within(still2)) {
        vec4 old = texture(trail, uv);
        float fade = clamp((time - burnInLastUpdate) * burnInTime, 0.0, 1.0);
        vec3 lag = 0.65 * dim((old.rgb - ground.rgb) * way, abs(span), fade) * (1.0 - old.a);
        c = max(c * way, lag) * way;
    }
    c += span * add;
    // Lines behind the text: how much of this pixel is empty screen?
    float line = abs(fract(uv.y * pixels.y / scanSize) * 2.0 - 1.0);
    float behind = 0.0;
    if (scanlines > 0.0 && overText < 0.5) {
        vec3 own = abs(light(source, txt));
        behind = 1.0 - smoothstep(0.04, 0.22, max(own.r, max(own.g, own.b)));
    }
    if (scanlines > 0.0 && overText > 0.5) {
        vec3 r = c;
        vec2 cell = uv * pixels / scanSize, at2 = fract(cell) * 2.0 - 1.0;
        float mask = 1.0 - abs(at2.y); // lines
        if (raster > 1.5) {            // subpixels: three beams side by side
            vec3 beams = (3.0 + sin(cell.x * 6.283185308 + 3.141592654 * vec3(0.5, 0.5 - 2.0 / 3.0, 0.5 - 4.0 / 3.0))) / 4.0;
            // One color of light only knows how bright it is.
            r *= mix(vec3(dot(beams, vec3(0.21, 0.72, 0.04)) / 0.97), beams, chroma);
        } else if (raster > 0.5) {     // pixels
            mask = 1.0 - at2.x * at2.x - at2.y * at2.y;
        }
        float t = dot(r, span) / max(dot(span, span), 0.0001);
        c = mix(c, r * mix(0.7 + 0.1 * t, 1.3 - 0.2 * t, mask), scanlines);
    }

    vec3 color = ground.rgb * alpha + c;
    color *= 1.0 + scanlines * behind * mix(0.45, -0.60, line);
    color *= 1.0 + (roll.g - 0.5) * flicker;

    // terminal_frame: room light on the glass
    float glass = clamp(ambient * sqrt(max(uv.x * (1.0 - uv.y) * uv.y * (1.0 - uv.x) * 25.0, 0.0)), 0.0, 1.0);
    color = mix(color, vec3(glass) * alpha, glassAlpha);

    if (vignette > 0.0) { // ours
        vec2 v = uv * (1.0 - uv);
        color *= mix(1.0, clamp(pow(v.x * v.y * 16.0, 0.25), 0.0, 1.0), vignette);
    }
    fragColor = vec4(clamp(color, 0.0, 1.0), alpha * glassOpacity) * qt_Opacity;
}
