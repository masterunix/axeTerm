#version 440
// The sizes of half.frag laid over each other. The smaller ones reach further.
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf { mat4 qt_Matrix; float qt_Opacity; float share1; float share2; float share3; float share4; float share5; float share6; };
layout(binding = 1) uniform sampler2D from1;
layout(binding = 2) uniform sampler2D from2;
layout(binding = 3) uniform sampler2D from3;
layout(binding = 4) uniform sampler2D from4;
layout(binding = 5) uniform sampler2D from5;
layout(binding = 6) uniform sampler2D from6;
void main()
{
    fragColor = (texture(from1, qt_TexCoord0) * share1 + texture(from2, qt_TexCoord0) * share2 + texture(from3, qt_TexCoord0) * share3
        + texture(from4, qt_TexCoord0) * share4 + texture(from5, qt_TexCoord0) * share5 + texture(from6, qt_TexCoord0) * share6) * qt_Opacity;
}
