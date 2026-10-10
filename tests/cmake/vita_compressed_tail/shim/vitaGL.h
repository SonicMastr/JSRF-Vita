#pragma once
void glFinish();
using GLenum = unsigned int;
using GLint = int;
using GLsizei = int;
extern "C" void __wrap_glCompressedTexImage2D(GLenum, GLint, GLenum, GLsizei, GLsizei, GLint, GLsizei, const void*);
