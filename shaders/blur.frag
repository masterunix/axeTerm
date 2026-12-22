#version 440
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf { mat4 qt_Matrix; float qt_Opacity; vec2 texelStep; };
layout(binding = 1) uniform sampler2D source;
void main() {
    // Nine-tap Gaussian in five fetches, using linear filtering between texels.
    vec4 c = texture(source, uv) * 0.2270270270;
    vec2 a = texelStep * 1.3846153846, b = texelStep * 3.2307692308;
    c += (texture(source, uv + a) + texture(source, uv - a)) * 0.3162162162;
    c += (texture(source, uv + b) + texture(source, uv - b)) * 0.0702702703;
    fragColor = c;
}
