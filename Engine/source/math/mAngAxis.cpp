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

#include "math/mAngAxis.h"
#include "math/mQuat.h"
#include "math/mMatrix.h"

#include <cmath>
#include <limits>

// HH: Tribes 2 compatibility. Scripts read a transform as an axis and an
// angle (getTransform), so both conversions are those of the retail exe.
// Retail keeps its intermediates on the x87; the troubleshooting build
// (OT_RETAIL_X87_PHYSICS) keeps them in its extended type, as Wine runs it,
// and the default build in doubles. A value is a float where retail stores
// one, and a square root goes to memory as a double before it is a float.

namespace
{
#ifdef OT_RETAIL_X87_PHYSICS
typedef long double RetailReal;
const RetailReal RetailPi = 3.14159265358979323846264338327950288L;
#else
typedef F64 RetailReal;
const RetailReal RetailPi = 3.14159265358979323846;
#endif

/// The square root retail takes in these conversions: a negative or NaN
/// argument gives its NaN (0x7d3850), otherwise the root goes to memory as a
/// double and is read back as a float.
F32 retailRoot(RetailReal v)
{
   if (!(v >= 0))
      return std::numeric_limits<F32>::quiet_NaN();
   return F32(F64(std::sqrt(v)));
}

/// QuatF::set(const MatrixF&) as retail builds it (0x54f2a0). Unlike ours it
/// does not normalize the result.
void retailQuatFromMatrix(const MatrixF& mat, QuatF& q)
{
   const F32* m = mat;
   const RetailReal trace = RetailReal(m[0]) + m[5] + m[10];
   if (trace > 0)
   {
      const F32 s = retailRoot(RetailReal(1.0f) + trace);
      q.w = F32(s * RetailReal(0.5));
      const F32 inv = F32(RetailReal(0.5) / s);
      q.x = F32((RetailReal(m[6]) - m[9]) * inv);
      q.y = F32((RetailReal(m[8]) - m[2]) * inv);
      q.z = F32((RetailReal(m[1]) - m[4]) * inv);
      return;
   }

   U32 i = 0;
   if (m[5] > m[0])
      i = 1;
   if (m[10] > m[i * 5])
      i = 2;
   const U32 j = (i + 1) % 3;
   const U32 k = (j + 1) % 3;
   const F32 sq = F32(RetailReal(m[i * 5]) - (RetailReal(m[j * 5]) + m[k * 5]) + RetailReal(1.0));
   const F32 s = retailRoot(sq);
   F32* v = &q.x;
   v[i] = F32(s * RetailReal(0.5));
   const F32 inv = F32(RetailReal(0.5) / s);
   v[j] = F32((RetailReal(m[i * 4 + j]) + m[j * 4 + i]) * inv);
   v[k] = F32((RetailReal(m[i * 4 + k]) + m[k * 4 + i]) * inv);
   q.w = F32((RetailReal(m[j * 4 + k]) - m[k * 4 + j]) * inv);
}
}

/// Retail's AngAxisF::set(const QuatF&) (0x54f000): the angle is twice
/// pi/2 - atan2(w, sqrt(1 - w*w)), and the sine of the half angle comes
/// from w, not from the length of x, y, z.
AngAxisF & AngAxisF::set( const QuatF & q )
{
   const RetailReal w = q.w;
   const F32 half = F32(RetailPi * RetailReal(0.5) - std::atan2(w, std::sqrt(RetailReal(1) - w * w)));
   angle = F32(RetailReal(2.0f) * half);
   const F32 sinHalfAngle = retailRoot(RetailReal(1.0f) - w * w);
   if (sinHalfAngle != 0.0f)
      axis.set( F32(q.x / RetailReal(sinHalfAngle)), F32(q.y / RetailReal(sinHalfAngle)),
                F32(q.z / RetailReal(sinHalfAngle)) );
   else
      axis.set(1.0f,0.0f,0.0f);
   return *this;
}

/// Retail's AngAxisF::set(const MatrixF&) (0x54f0f0): its quaternion, then
/// the conversion above.
AngAxisF & AngAxisF::set( const MatrixF & mat )
{
   QuatF q;
   retailQuatFromMatrix( mat, q );
   set( q );
   return *this;
}

MatrixF * AngAxisF::setMatrix( MatrixF * mat ) const
{
   QuatF q( *this );
   return q.setMatrix( mat );
}

void AngAxisF::RotateX(F32 angle, MatrixF * mat)
{
   // for now...do it the easy way
   AngAxisF rotX(Point3F(1.0f,0.0f,0.0f),angle);
   rotX.setMatrix(mat);
}

void AngAxisF::RotateY(F32 angle, MatrixF * mat)
{
   // for now...do it the easy way
   AngAxisF rotY(Point3F(0.0f,1.0f,0.0f),angle);
   rotY.setMatrix(mat);
}

void AngAxisF::RotateZ(F32 angle, MatrixF * mat)
{
   // for now...do it the easy way
   AngAxisF rotZ(Point3F(0.0f,0.0f,1.0f),angle);
   rotZ.setMatrix(mat);
}

void AngAxisF::RotateX(F32 angle, const Point3F & from, Point3F * to)
{
   // for now...do it the easy way
   MatrixF mat;
   AngAxisF::RotateX(angle,&mat);
   mat.mulV(from,to);
}

void AngAxisF::RotateY(F32 angle, const Point3F & from, Point3F * to)
{
   // for now...do it the easy way
   MatrixF mat;
   AngAxisF::RotateY(angle,&mat);
   mat.mulV(from,to);
}

void AngAxisF::RotateZ(F32 angle, const Point3F & from, Point3F * to)
{
   // for now...do it the easy way
   MatrixF mat;
   AngAxisF::RotateZ(angle,&mat);
   mat.mulV(from,to);
}

