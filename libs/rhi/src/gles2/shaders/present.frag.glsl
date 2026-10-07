// The back buffer's pixels, for present.vert.glsl. The backend samples it with linear filtering when it scales.

#ifdef GL_ES
precision mediump float;
#endif

uniform sampler2D back_buffer;
varying vec2 frag_texcoord;

void main() {
    gl_FragColor = texture2D(back_buffer, frag_texcoord);
}
