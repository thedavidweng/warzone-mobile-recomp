#version 450
// After the game's tonemapping: the picture's own pixels, only where the scene's HDR colour (read in the layout the
// tonemap pass reads it in) is still exactly the picture drawn there (gain * picture): nothing of the scene (operator,
// see-through gear, effects) was drawn over that pixel. sx > 0.5: UNORM target, write sRGB-encoded values.
// sy: brightness. z > 0.5 (debug, [ui] menu_bg_debug=1): show the HDR colour read (scaled), z > 1.5: show the mask.
layout(set = 0, binding = 0) uniform sampler2D pic;
layout(set = 0, binding = 1) uniform sampler2D hdr;
layout(push_constant) uniform PC { float z; float gain; float sx; float sy; } pc;
layout(location = 0) in vec2 uv; layout(location = 0) out vec4 o;
vec3 enc(vec3 l) { l = clamp(l, 0.0, 1.0); return mix(l * 12.92, 1.055 * pow(l, vec3(1.0 / 2.4)) - 0.055, step(vec3(0.0031308), l)); }
void main() {
    vec3 p = texture(pic, uv).rgb;
    vec3 h = texelFetch(hdr, ivec2(gl_FragCoord.xy), 0).rgb;
    vec3 e = p * pc.gain;
    bool bg = !any(greaterThan(abs(h - e), e * 0.05 + vec3(0.0005)));
    if (pc.z > 1.5) { o = vec4(bg ? vec3(1.0, 0.0, 1.0) : vec3(0.0), 1.0); return; }
    if (pc.z > 0.5) { o = vec4(enc(h * 0.3), 1.0); return; }
    if (!bg) discard;
    vec3 c = p * pc.sy; if (pc.sx > 0.5) c = enc(c);
    o = vec4(c, 1.0);
}
