#version 450
// sx > 0.5: the target stores sRGB-encoded values in a UNORM format (after the game's tonemapping): encode here
layout(set = 0, binding = 0) uniform sampler2D pic;
layout(push_constant) uniform PC { float z; float gain; float sx; float sy; } pc;
layout(location = 0) in vec2 uv; layout(location = 0) out vec4 o;
vec3 enc(vec3 l) { l = clamp(l, 0.0, 1.0); return mix(l * 12.92, 1.055 * pow(l, vec3(1.0 / 2.4)) - 0.055, step(vec3(0.0031308), l)); }
void main() { vec3 c = texture(pic, uv).rgb * pc.gain; if (pc.sx > 0.5) c = enc(c); o = vec4(c, 1.0); }
