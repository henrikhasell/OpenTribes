// HH: Added for Tribes 2 compatibility.
// The TribesNext QoL patch's depth buffer: reversed, so depth runs from 1 at
// the near plane to 0 at the far plane, and 32-bit float where the driver can
// clip to [0, 1]. IFC22.dll (the 2025 QoL build) turns it on whenever
// glClipControl exists (0x1004707a) and then:
//
// - builds every projection with depth reversed (0x10031b40, 0x10042a20),
// - swaps glDepthFunc's LESS and GREATER, LEQUAL and GEQUAL (0x10040f60),
// - negates glPolygonOffset's factor and units (0x10040e20),
// - clears depth to 0 instead of 1,
// - renders into a framebuffer with a GL_DEPTH_COMPONENT32F depth buffer.
//
// The engine builds its projections D3D style, depth 0 at the near plane and
// 1 at the far one, on many paths. Rather than reverse each, the vertex
// shaders reverse what they output, so the CPU side keeps its matrices.
//
// Without TRIBESNEXT_QOL every function here leaves things as they were.
#ifndef _GFXGLREVERSEDDEPTH_H_
#define _GFXGLREVERSEDDEPTH_H_

#ifndef _TGL_H_
#include "gfx/gl/tGL/tGL.h"
#endif
#ifndef _MPOINT2_H_
#include "math/mPoint2.h"
#endif

namespace GFXGLReversedDepth
{
#ifdef TRIBESNEXT_QOL

   /// Turns reversed depth on if the driver has glClipControl. Call once the
   /// context is current and the GL functions are loaded.
   void init();

   /// Whether depth is reversed.
   bool isActive();

   /// The framebuffer the window renders into: the float depth one, or 0 for
   /// the window's own when depth is not reversed or it could not be made.
   GLuint windowFramebuffer();

   /// The colour buffer to draw and read on windowFramebuffer().
   GLenum windowBuffer();

   /// Binds windowFramebuffer() for drawing and reading, first making it the
   /// size of the window.
   void bindWindow(const Point2I &size);

   /// Copies windowFramebuffer() to the window's back buffer, ready to swap.
   void blitToWindow(const Point2I &size);

   /// The depth test to give GL for func.
   GLenum depthFunc(GLenum func);

   /// The depth to clear to for depth z.
   F32 clearDepth(F32 z);

   /// A glPolygonOffset factor or units value.
   F32 polygonOffset(F32 value);

   /// Source that goes before a vertex shader and after it, so the shader's
   /// main runs and its gl_Position comes out with depth reversed. Both are
   /// empty when depth is not reversed.
   const char *vertexPrologue();
   const char *vertexEpilogue();

#else

   inline void init() {}
   inline bool isActive() { return false; }
   inline GLuint windowFramebuffer() { return 0; }
   inline GLenum windowBuffer() { return GL_BACK; }
   inline void bindWindow(const Point2I &) {}
   inline void blitToWindow(const Point2I &) {}
   inline GLenum depthFunc(GLenum func) { return func; }
   inline F32 clearDepth(F32 z) { return z; }
   inline F32 polygonOffset(F32 value) { return value; }
   inline const char *vertexPrologue() { return ""; }
   inline const char *vertexEpilogue() { return ""; }

#endif
}

#endif // _GFXGLREVERSEDDEPTH_H_
