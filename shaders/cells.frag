#version 440
layout(location = 0) in vec2 vTexel;
layout(location = 1) in vec4 vColor;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    vec2 atlasSize;
    float qt_Opacity;
};
layout(binding = 1) uniform sampler2D atlas;
void main() {
    vec4 t = texture(atlas, abs(vTexel) / atlasSize);
    // A negative texel marks a glyph that brings its own colors, like emoji.
    fragColor = (vTexel.x < 0.0 ? t * vColor.a : vColor * t.a) * qt_Opacity;
}
