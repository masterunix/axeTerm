#version 440
// The picture without web pages, for the glow: they give no light to what is beside them.
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf { mat4 qt_Matrix; float qt_Opacity; vec4 ground; mat4 plain; };
layout(binding = 1) uniform sampler2D source;
bool within(vec4 r) { return uv.x >= r.x && uv.x <= r.z && uv.y >= r.y && uv.y <= r.w; }
void main() { fragColor = within(plain[0]) || within(plain[1]) || within(plain[2]) || within(plain[3]) ? vec4(ground.rgb, 1.0) : texture(source, uv); }
