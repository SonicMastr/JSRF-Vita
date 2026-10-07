// Shows the 640x480 back buffer on the display (gles2/gles2_backend.cpp, present): one triangle that covers the
// viewport, which the backend sets to the largest 4:3 rectangle centred in the display. The backend puts
// "#version 100" in front.

attribute vec2 in_corner;       // clip-space (-1,-1), (-1,3), (3,-1): the triangle encloses the [-1,1] square
varying vec2 frag_texcoord;

void main() {
    // The back buffer holds its top row first in memory (the orientation note in gles2_backend.cpp), at texture
    // coordinate v = 0. The display's top is clip-space y = +1, so v runs from 0 at the top to 1 at the bottom.
    frag_texcoord = vec2((in_corner.x + 1.0) * 0.5, (1.0 - in_corner.y) * 0.5);
    gl_Position = vec4(in_corner, 0.0, 1.0);
}
