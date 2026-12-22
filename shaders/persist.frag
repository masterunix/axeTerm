#version 440
// Phosphor afterglow: every frame keeps the brighter of "now" and "a dimmer then".
// On light backgrounds it is the ink that lingers, so the roles are swapped.
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf { mat4 qt_Matrix; float qt_Opacity; float decay; float light; };
layout(binding = 1) uniform sampler2D source;
layout(binding = 2) uniform sampler2D previous;
void main() {
    vec4 now = texture(source, uv), then = texture(previous, uv);
    vec3 a = mix(now.rgb, 1.0 - now.rgb, light), b = mix(then.rgb, 1.0 - then.rgb, light);
    vec3 m = max(a, max(b * decay - 0.004, 0.0));
    fragColor = vec4(mix(m, 1.0 - m, light), 1.0);
}
