#version 440
// Afterglow memory, from cool-retro-term's burn_in.frag. Alpha marks what is lit
// right now, so that only what has gone dark leaves a trail.
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float burnInLastUpdate;
    float burnInTime;
    float prevLastUpdate;
    vec4 ground;
    vec4 beam;
    vec4 still;  // left, top, right, bottom of the tab bar, and of the status bar:
    vec4 still2; // controls that change have to change at once
    float full;  // no light is brighter than this many times the beam, see screen.frag
    mat4 plain;  // web pages, a column each: they are shown as they are
};
bool within(vec4 r) { return uv.x >= r.x && uv.x <= r.z && uv.y >= r.y && uv.y <= r.w; }
layout(binding = 1) uniform sampler2D source;
layout(binding = 2) uniform sampler2D previous;
// Light fades in its own color. With each channel at the pace of the beam's, yellow turned green on an amber screen, and white blue.
vec3 dim(vec3 c, vec3 full, float fade) {
    vec3 r = c / max(full, vec3(0.25 * max(full.r, max(full.g, full.b)) + 0.0001));
    return c * max(0.0, 1.0 - fade / clamp(max(r.r, max(r.g, r.b)), 0.0001, 1.0));
}
void main() {
    if (within(still) || within(still2) || within(plain[0]) || within(plain[1]) || within(plain[2]) || within(plain[3])) { fragColor = vec4(ground.rgb, 1.0); return; } // nothing to remember
    vec3 span = beam.rgb - ground.rgb;
    vec3 way = mix(vec3(-1.0), vec3(1.0), step(vec3(0.0), span));
    vec4 old = texture(previous, uv);
    vec3 now = min((texture(source, uv).rgb - ground.rgb) * way, abs(span) * full);
    float fade = clamp((burnInLastUpdate - prevLastUpdate) * burnInTime, 0.0, 1.0);
    fade = max(0.0, fade - old.a);
    vec3 c = max(dim((old.rgb - ground.rgb) * way, abs(span), fade), now);
    float lit = step(dot(c, abs(span)), dot(now, abs(span)));
    fragColor = vec4(ground.rgb + c * way, lit);
}
