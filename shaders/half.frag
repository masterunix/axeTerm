#version 440
// A picture at half its size and a little softer: four samples around each point, turned against the grid so that it does not show.
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf { mat4 qt_Matrix; float qt_Opacity; vec2 texel; };
layout(binding = 1) uniform sampler2D source;
void main()
{
    vec2 a = texel * vec2(1.0, 0.36), b = texel * vec2(0.36, -1.0);
    fragColor = (texture(source, qt_TexCoord0 + a) + texture(source, qt_TexCoord0 + b)
        + texture(source, qt_TexCoord0 - b) + texture(source, qt_TexCoord0 - a)) * 0.25 * qt_Opacity;
}
