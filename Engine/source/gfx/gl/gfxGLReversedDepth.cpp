// HH: Added for Tribes 2 compatibility.
// See gfxGLReversedDepth.h.
#include "platform/platform.h"
#include "gfx/gl/gfxGLReversedDepth.h"

#ifdef TRIBESNEXT_QOL

#include "console/console.h"

namespace GFXGLReversedDepth
{
namespace
{
   bool    sActive = false;

   GLuint  sFramebuffer = 0;
   GLuint  sColor = 0;
   GLuint  sDepth = 0;
   Point2I sSize(0, 0);

   /// False once the framebuffer could not be made, so the window's own is
   /// used from then on.
   bool    sFramebufferWorks = true;

   void releaseFramebuffer()
   {
      if (sFramebuffer)
         glDeleteFramebuffers(1, &sFramebuffer);
      if (sColor)
         glDeleteRenderbuffers(1, &sColor);
      if (sDepth)
         glDeleteRenderbuffers(1, &sDepth);

      sFramebuffer = sColor = sDepth = 0;
      sSize.set(0, 0);
   }

   /// Makes the framebuffer size by size: RGBA8 colour, and float depth with
   /// the stencil the engine's passes use. The QoL patch's has no stencil.
   bool makeFramebuffer(const Point2I &size)
   {
      releaseFramebuffer();

      glGenRenderbuffers(1, &sColor);
      glBindRenderbuffer(GL_RENDERBUFFER, sColor);
      glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, size.x, size.y);

      glGenRenderbuffers(1, &sDepth);
      glBindRenderbuffer(GL_RENDERBUFFER, sDepth);
      glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH32F_STENCIL8, size.x, size.y);

      glBindRenderbuffer(GL_RENDERBUFFER, 0);

      glGenFramebuffers(1, &sFramebuffer);
      glBindFramebuffer(GL_FRAMEBUFFER, sFramebuffer);
      glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, sColor);
      glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, sDepth);

      if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
      {
         Con::errorf("GFXGLReversedDepth - the float depth framebuffer is incomplete; "
                     "keeping the window's own depth buffer.");
         glBindFramebuffer(GL_FRAMEBUFFER, 0);
         releaseFramebuffer();
         return false;
      }

      sSize = size;
      return true;
   }
}

void init()
{
   sActive = glClipControl != NULL && (GLAD_GL_VERSION_4_5 || GLAD_GL_ARB_clip_control);

   if (sActive)
      glClipControl(GL_LOWER_LEFT, GL_ZERO_TO_ONE);

   Con::printf("   Reversed depth: %s", sActive ? "on" : "off (no glClipControl)");
}

bool isActive()
{
   return sActive;
}

GLuint windowFramebuffer()
{
   return sFramebuffer;
}

GLenum windowBuffer()
{
   return sFramebuffer ? GL_COLOR_ATTACHMENT0 : GL_BACK;
}

void bindWindow(const Point2I &size)
{
   if (!sActive || !sFramebufferWorks || size.x <= 0 || size.y <= 0)
      return;

   if (size != sSize && !makeFramebuffer(size))
   {
      sFramebufferWorks = false;
      return;
   }

   glBindFramebuffer(GL_FRAMEBUFFER, sFramebuffer);
   glDrawBuffer(GL_COLOR_ATTACHMENT0);
   glReadBuffer(GL_COLOR_ATTACHMENT0);
}

void blitToWindow(const Point2I &size)
{
   if (!sFramebuffer)
      return;

   // The blit is scissored like any draw, and the engine leaves the scissor
   // set to whatever it clipped to last.
   const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
   glDisable(GL_SCISSOR_TEST);

   glBindFramebuffer(GL_READ_FRAMEBUFFER, sFramebuffer);
   glReadBuffer(GL_COLOR_ATTACHMENT0);
   glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
   glDrawBuffer(GL_BACK);
   glBlitFramebuffer(0, 0, sSize.x, sSize.y, 0, 0, size.x, size.y,
                     GL_COLOR_BUFFER_BIT, GL_NEAREST);

   if (scissor)
      glEnable(GL_SCISSOR_TEST);
}

GLenum depthFunc(GLenum func)
{
   if (!sActive)
      return func;

   switch (func)
   {
      case GL_LESS:    return GL_GREATER;
      case GL_LEQUAL:  return GL_GEQUAL;
      case GL_GREATER: return GL_LESS;
      case GL_GEQUAL:  return GL_LEQUAL;
      default:         return func;
   }
}

F32 clearDepth(F32 z)
{
   return sActive ? 1.0f - z : z;
}

F32 polygonOffset(F32 value)
{
   return sActive ? -value : value;
}

const char *vertexPrologue()
{
   return sActive ? "#define main torqueVertexMain\n" : "";
}

const char *vertexEpilogue()
{
   return sActive ?
      "\n#undef main\n"
      "void main()\n"
      "{\n"
      "   torqueVertexMain();\n"
      "   gl_Position.z = gl_Position.w - gl_Position.z;\n"
      "}\n" : "";
}
}

#endif // TRIBESNEXT_QOL
