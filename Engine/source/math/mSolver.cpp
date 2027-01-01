//-----------------------------------------------------------------------------
// Copyright (c) 2012 GarageGames, LLC
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to
// deal in the Software without restriction, including without limitation the
// rights to use, copy, modify, merge, publish, distribute, sublicense, and/or
// sell copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in
// all copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
// FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
// IN THE SOFTWARE.
//-----------------------------------------------------------------------------

#include "platform/platform.h"
#include "math/mMathFn.h"

// HH: Modified for Tribes 2 compatibility. The solvers are retail's
// (mSolveQuadratic 0x00551a30, mSolveCubic 0x00551bc0, mSolveQuartic
// 0x005521c0), the ones it installs in its math table and its console
// functions and GrenadeProjectileData::calculateAim call. They are Graphics
// Gems I's, with retail's own slips: the quadratic gives the roots of
// a x^2 - b x + c (it adds b where the formula subtracts it), which the
// quartic's two quadratics inherit, and the quartic takes anything within
// 0.0001 of zero as zero where the rest use 1e-8. Retail keeps most of the
// working on the x87 and rounds only what it stores; with
// OT_RETAIL_X87_PHYSICS so do these, and otherwise they work in floats.

#include <cmath>

namespace
{

#ifdef OT_RETAIL_X87_PHYSICS
typedef long double Real;

/// mPow as retail inlines it for a cube root: fyl2x, then 2^x by f2xm1 and
/// fscale; the library's pow for anything not above zero.
Real retailPow(Real x, Real y)
{
   if(!(x > 0))
      return Real(std::pow(F64(x), F64(y)));
   Real r;
   __asm__("fyl2x\n\t"
           "fld %%st(0)\n\t"
           "frndint\n\t"
           "fxch %%st(1)\n\t"
           "fsub %%st(1), %%st\n\t"
           "f2xm1\n\t"
           "fld1\n\t"
           "faddp\n\t"
           "fscale\n\t"
           "fstp %%st(1)"
           : "=t"(r) : "0"(x), "u"(y) : "st(1)");
   return r;
}

Real retailCos(Real x)
{
   Real r;
   __asm__("fcos" : "=t"(r) : "0"(x));
   return r;
}

/// mAcos as retail inlines it: pi / 2 less fpatan(x, sqrt(1 - x x)).
Real retailAcos(Real x)
{
   Real root = sqrtl(Real(1) - x * x), asin, pi;
   __asm__("fpatan" : "=t"(asin) : "0"(root), "u"(x) : "st(1)");
   __asm__("fldpi" : "=t"(pi));
   return pi * 0.5f - asin;
}

Real retailSqrt(Real x) { return sqrtl(x); }
#else
// Without OT_RETAIL_X87_PHYSICS the working stays in floats, as the
// solvers always kept it here; only retail's logic is taken.
typedef F32 Real;

Real retailPow(Real x, Real y) { return mPow(x, y); }
Real retailCos(Real x) { return mCos(x); }
Real retailAcos(Real x) { return mAcos(x); }
Real retailSqrt(Real x) { return mSqrt(x); }
#endif

inline bool nearZero(Real v, F64 epsilon)
{
   return v > -epsilon && v < epsilon;
}

/// A cube root's float, as retail's mCbrt stores it: the power of a third
/// (the float third, as a double) of the magnitude, the sign put back.
inline F32 cubeRoot(Real v)
{
   const Real third = F64(F32(1.0f / 3.0f));
   return v < 0.0f ? -F32(retailPow(-v, third)) : F32(retailPow(v, third));
}

/// The root of a number as retail's inlined mSqrt keeps it: a double,
/// then a float.
inline F32 rootF(Real v)
{
   return F32(F64(retailSqrt(v)));
}

void resubstituteAndSort(F32 *x, U32 num, F32 sub)
{
   for(U32 i = 0; i < num; i++)
      x[i] = F32(Real(x[i]) - sub);
   for(S32 j = 0; j < S32(num) - 1; j++)
      for(U32 k = j + 1; k < num; k++)
         if(x[k] < x[j])
         {
            const F32 t = x[k];
            x[k] = x[j];
            x[j] = t;
         }
}

} // namespace

static U32 mSolveQuadratic_c(F32 a, F32 b, F32 c, F32 * x)
{
   // really linear?
   if(nearZero(a, 1e-8))
   {
      if(nearZero(b, 1e-8))
         return 0;
      x[0] = F32(-Real(c) / b);
      return 1;
   }

   const Real desc = Real(b) * b - Real(4.0f) * a * c;
   if(nearZero(desc, 1e-8))
   {
      x[0] = F32(Real(b) / (Real(2.0f) * a));
      return 1;
   }
   if(!(desc > 0.0f))
      return 0;

   const F32 root = rootF(desc);
   const Real den = Real(2.0f) * a;
   x[0] = F32((Real(b) + root) / den);
   x[1] = F32((Real(b) - root) / den);
   if(x[1] < x[0])
   {
      const F32 t = x[0];
      x[0] = x[1];
      x[1] = t;
   }
   return 2;
}

U32 mSolveCubic_c(F32 a, F32 b, F32 c, F32 d, F32 * x)
{
   if(nearZero(a, 1e-8))
      return mSolveQuadratic(b, c, d, x);

   // normal form x^3 + A x^2 + B x + C, depressed to x^3 + p x + q
   const Real A = Real(b) / a;
   const Real B = Real(c) / a;
   const Real A2 = A * A;
   const F32 p = F32((Real(-1.0f / 3.0f) * A2 + B) * Real(1.0f / 3.0f));
   const F32 sub = F32(Real(1.0f / 3.0f) * A);
   const F32 q = F32(((A2 * A) * Real(2.0f / 27.0f) - Real(sub) * B + Real(d) / a) *
                     Real(0.5f));

   const Real p3 = Real(p) * p * p;
   const Real D = Real(q) * q + p3;

   U32 num;
   if(nearZero(D, 1e-8))
   {
      if(nearZero(q, 1e-8))
      {
         x[0] = 0.0f;
         num = 1;
      }
      else
      {
         const F32 u = cubeRoot(-Real(q));
         x[0] = F32(Real(2.0f) * u);
         x[1] = -u;
         num = 2;
      }
   }
   else if(D < 0.0f)
   {
      // casus irreducibilis
      const F32 root = rootF(-p3);
      const F32 angle = F32(retailAcos(-Real(q) / root));
      const F32 phi = F32(Real(1.0f / 3.0f) * angle);
      const Real t = Real(rootF(-Real(p))) * 2.0f;
      const Real third = 1.0471975511965976;   // pi / 3, a double
      x[0] = F32(t * F32(retailCos(phi)));
      x[1] = F32(-t * retailCos(phi + third));
      x[2] = F32(-t * retailCos(phi - third));
      num = 3;
   }
   else
   {
      const F32 root = rootF(D);
      const F32 u = cubeRoot(Real(root) - q);
      const F32 v = cubeRoot(Real(root) + q);
      x[0] = F32(-Real(v) + u);
      num = 1;
   }

   resubstituteAndSort(x, num, sub);
   return num;
}

U32 mSolveQuartic_c(F32 a, F32 b, F32 c, F32 d, F32 e, F32 * x)
{
   if(nearZero(a, 1e-8))
      return mSolveCubic(b, c, d, e, x);

   // normal form x^4 + A x^3 + B x^2 + C x + D, then y = x - A / 4:
   // y^4 + p y^2 + q y + r
   const Real A = Real(b) / a;
   const Real B = Real(c) / a;
   const F32 C = F32(Real(d) / a);
   const Real A2 = A * A;
   const F32 p = F32(Real(-3.0f / 8.0f) * A2 + B);
   const F32 q = F32(A2 * A * Real(1.0f / 8.0f) - Real(0.5f) * A * B + C);
   const F32 sub = F32(Real(0.25f) * A);
   const F32 r = F32(Real(1.0f / 16.0f) * A2 * B + A2 * A2 * Real(-3.0f / 256.0f) -
                     Real(sub) * C + Real(e) / a);

   U32 num;
   if(nearZero(r, 1e-8))
   {
      // no absolute term: y (y^3 + p y + q)
      num = mSolveCubic(1.0f, 0.0f, p, q, x);
      x[num++] = 0.0f;
   }
   else
   {
      // the resolvent cubic, and two quadratics from its first root
      mSolveCubic(1.0f, F32(Real(-0.5f) * p), -r,
                  F32(Real(0.5f) * r * p - Real(q) * q * Real(1.0f / 8.0f)), x);
      const F32 z = x[0];

      const Real u = Real(z) * z - r;
      const F32 v = F32(Real(2.0f) * z - p);

      F32 uRoot, vRoot;
      if(nearZero(u, 0.0001))
         uRoot = 0.0f;
      else if(u > 0.0f)
         uRoot = rootF(u);
      else
         return 0;

      if(nearZero(v, 0.0001))
         vRoot = 0.0f;
      else if(v > 0.0f)
         vRoot = rootF(v);
      else
         return 0;

      num = mSolveQuadratic(1.0f, vRoot, F32(Real(z) - uRoot), x);
      num += mSolveQuadratic(1.0f, -vRoot, F32(Real(z) + uRoot), x + num);
   }

   resubstituteAndSort(x, num, sub);
   return num;
}

U32 (*mSolveQuadratic)( F32 a, F32 b, F32 c, F32* x ) = mSolveQuadratic_c;
U32 (*mSolveCubic)( F32 a, F32 b, F32 c, F32 d, F32* x ) = mSolveCubic_c;
U32 (*mSolveQuartic)( F32 a, F32 b, F32 c, F32 d, F32 e, F32* x ) = mSolveQuartic_c;
