#version 450
// [fsr4] the upscaler's output onto the game's upscale target (which has no transfer usage, so no copy)
layout(binding = 0) uniform sampler2D src;
layout(location = 0) out vec4 col;
void main() { col = texelFetch(src, ivec2(gl_FragCoord.xy), 0); }
