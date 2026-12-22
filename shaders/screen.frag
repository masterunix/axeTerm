#version 440
// The flat-panel subset of cool-retro-term's screen effects.
// GPL-3.0-or-later; noise and glow line after Filippo Scognamiglio's shaders.
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float time;
    float bloom;
    float persistence;
    float scanlines;
    float noise;
    float glowLine;
    float flicker;
    float rgbShift;
    float vignette;
    float light;
    float scanSize;
    vec2 pixels;
    vec4 ground;
};
layout(binding = 1) uniform sampler2D source;
layout(binding = 2) uniform sampler2D glow;
layout(binding = 3) uniform sampler2D trail;
layout(binding = 4) uniform sampler2D halo;

float hash(vec2 p) {
    vec3 q = fract(vec3(p.xyx) * 0.1031);
    q += dot(q, q.yzx + 33.33);
    return fract((q.x + q.y) * q.z);
}

void main() {
    vec4 base = texture(source, uv);
    vec3 c = base.rgb;
    if (rgbShift > 0.0) {
        vec2 d = vec2(rgbShift * 2.0 / pixels.x, 0.0);
        c.r = mix(c.r, texture(source, uv + d).r, 0.7);
        c.b = mix(c.b, texture(source, uv - d).b, 0.7);
    }
    if (persistence > 0.0) {
        vec3 t = texture(trail, uv).rgb;
        c = mix(max(c, mix(c, t, 0.75)), min(c, mix(c, t, 0.55)), light);
    }
    if (bloom > 0.0) {
        // Only what stands out from the background glows, so black stays black.
        vec3 g = max(texture(glow, uv).rgb * 0.6 + texture(halo, uv).rgb * 0.7 - ground.rgb * 1.3, 0.0);
        // Large bright areas would drown dark text on them; hold those back.
        float full = max(g.r, max(g.g, g.b));
        float own = max(c.r, max(c.g, c.b));
        c += g * bloom * (1.0 - own) * (1.0 - 0.85 * smoothstep(0.2, 1.1, full));
    }
    if (scanlines > 0.0) {
        float w = 0.5 + 0.5 * cos(6.2831853 * uv.y * pixels.y / scanSize);
        c *= 1.0 - scanlines * 0.55 * w;
    }
    if (glowLine > 0.0) {
        float y = fract(uv.y - time * 0.12);
        c += ground.a * glowLine * 0.10 * smoothstep(0.75, 1.0, y) * (vec3(0.15) + c);
    }
    if (flicker > 0.0) c *= 1.0 - flicker * 0.10 * hash(vec2(floor(time * 24.0), 7.0));
    if (vignette > 0.0) {
        vec2 v = uv * (1.0 - uv);
        c *= mix(1.0, clamp(pow(v.x * v.y * 16.0, 0.25), 0.0, 1.0), vignette);
    }
    // Always a trace of dither: it hides banding in the glow.
    float n = hash(floor(uv * pixels) + fract(time) * 641.0) - 0.5;
    c += n * (noise * 0.22 + 0.004) * base.a;
    fragColor = vec4(clamp(c, 0.0, 1.0) * 1.0, base.a) * qt_Opacity;
}
