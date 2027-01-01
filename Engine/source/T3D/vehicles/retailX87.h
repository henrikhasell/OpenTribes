//-----------------------------------------------------------------------------
// HH: Added for Tribes 2 compatibility (troubleshooting build only).
//
// With OT_RETAIL_X87_PHYSICS, the vehicle physics reproduces the rounding of
// the retail exe, which does its float maths on the x87. Under Wine its
// control word is Wine's default, 64-bit (extended) precision: every
// intermediate keeps a 64-bit mantissa, and is a float only where retail
// stores one to memory. (A 53-bit reading reproduces the free-flight cases
// but not the tiny cross terms of the inertia, which extended precision
// matches to the bit.) The routines below are those of retail that the
// vehicle step calls, with retail's order of operations and its stores;
// each names the address it is taken from. long double is the x87's
// extended type on x86 GCC builds.
//
// It exists so that a comparison against a retail server shows differences
// in logic rather than in rounding. It is off by default.
//-----------------------------------------------------------------------------

#ifndef _T2_RETAILX87_H_
#define _T2_RETAILX87_H_

#ifdef OT_RETAIL_X87_PHYSICS

#include "math/mMatrix.h"
#include "math/mQuat.h"
#include "T3D/rigid.h"
#include <cmath>

namespace retailX87
{
typedef long double D;

/// QuatF::setMatrix (0x54f4f0) and m_quatF_set_matF (0x54d500).
inline void quatSetMatrix(const QuatF& q, MatrixF* mat)
{
   F32* m = *mat;
   if (D(q.y) * q.y + D(q.x) * q.x + D(q.z) * q.z < D(F32(1e-19)))
   {
      mat->identity();
      return;
   }
   const D x2 = 2.0 * q.x, y2 = 2.0 * q.y, z2 = 2.0 * q.z;
   const F32 wx = F32(q.w * x2), wy = F32(q.w * y2);
   const F32 xy = F32(q.x * y2), yz = F32(q.y * z2);
   const D wz = q.w * z2, xx = q.x * x2, xz = q.x * z2, yy = q.y * y2, zz = q.z * z2;
   m[0] = F32(1.0 - (yy + zz));
   m[4] = F32(xy - wz);
   m[8] = F32(xz + wy);
   m[12] = 0.0f;
   m[1] = F32(xy + wz);
   m[5] = F32(1.0 - (xx + zz));
   m[9] = F32(yz - wx);
   m[13] = 0.0f;
   m[2] = F32(xz - wy);
   m[6] = F32(yz + wx);
   m[10] = F32(1.0 - (xx + yy));
   m[14] = 0.0f;
   m[3] = m[7] = m[11] = 0.0f;
   m[15] = 1.0f;
}

/// Rigid::getTransform (0x5c5cb0).
inline void rigidTransform(const Rigid& r, MatrixF* mat)
{
   quatSetMatrix(r.angPosition, mat);
   mat->setColumn(3, r.linPosition);
}

/// QuatF::mul (0x54f8e0): this = a * b.
inline void quatMul(QuatF& out, const QuatF& a, const QuatF& b)
{
   out.w = F32(D(a.w) * b.w - D(a.x) * b.x - D(a.y) * b.y - D(a.z) * b.z);
   out.x = F32(D(a.x) * b.w + D(a.w) * b.x + D(a.y) * b.z - D(a.z) * b.y);
   out.y = F32(D(a.y) * b.w + D(a.w) * b.y + D(a.z) * b.x - D(a.x) * b.z);
   out.z = F32(D(a.z) * b.w + D(a.w) * b.z + D(a.x) * b.y - D(a.y) * b.x);
}

/// QuatF::normalize (0x54f1d0): the length rounded to a float, then a
/// division by it.
inline void quatNormalize(QuatF& q)
{
   const F32 l = F32(std::sqrt(D(q.y) * q.y + D(q.x) * q.x + D(q.z) * q.z + D(q.w) * q.w));
   if (l == 0.0f)
   {
      q.identity();
      return;
   }
   q.x = F32(D(q.x) / l);
   q.y = F32(D(q.y) / l);
   q.z = F32(D(q.z) / l);
   q.w = F32(D(q.w) / l);
}

/// m_point3F_normalize (0x54d2a0, the only one retail installs).
inline void pointNormalize(Point3F& v)
{
   const D sq = D(v.y) * v.y + D(v.x) * v.x + D(v.z) * v.z;
   if (sq == 0.0)
      return;
   const F32 len = F32(std::sqrt(sq));
   const D f = 1.0 / len;
   v.set(F32(v.x * f), F32(v.y * f), F32(v.z * f));
}

/// m_matF_x_matF (0x54df70): out = a * b.
inline void matMul(F32* out, const F32* a, const F32* b)
{
   for (S32 i = 0; i < 4; i++)
      for (S32 j = 0; j < 4; j++)
         out[i * 4 + j] = F32(D(a[i * 4 + 1]) * b[4 + j] + D(a[i * 4]) * b[j] +
                              D(a[i * 4 + 2]) * b[8 + j] + D(a[i * 4 + 3]) * b[12 + j]);
}

/// A matrix times a vector as the rigid body does it inline (0x5c573b).
inline void mulV(const MatrixF& mat, const Point3F& v, Point3F* out)
{
   const F32* m = mat;
   const F32 x = F32(D(m[1]) * v.y + D(m[0]) * v.x + D(m[2]) * v.z);
   const F32 y = F32(D(m[5]) * v.y + D(m[4]) * v.x + D(m[6]) * v.z);
   const F32 z = F32(D(m[9]) * v.y + D(m[8]) * v.x + D(m[10]) * v.z);
   out->set(x, y, z);
}

/// A matrix times a point as ShapeBaseConvex::getFeatures does it (0x5f0856).
inline void mulP(const MatrixF& mat, const Point3F& v, Point3F* out)
{
   const F32* m = mat;
   const F32 x = F32(D(m[1]) * v.y + D(m[0]) * v.x + D(m[2]) * v.z + m[3]);
   const F32 y = F32(D(m[5]) * v.y + D(m[4]) * v.x + D(m[6]) * v.z + m[7]);
   const F32 z = F32(D(m[9]) * v.y + D(m[8]) * v.x + D(m[10]) * v.z + m[11]);
   out->set(x, y, z);
}

/// The world inertia the integration rebuilds (0x5c56ee): R * I * R^T.
inline void worldInertia(const QuatF& q, const MatrixF& invObjectInertia, MatrixF* out)
{
   MatrixF r, iv;
   quatSetMatrix(q, &r);
   matMul(iv, r, invObjectInertia);
   r.transpose();
   matMul(*out, iv, r);
}

/// The length of a vector as retail takes it: a double sqrt rounded to a
/// float (vehicle speed, 0x610251 and 0x6104e7; spin, 0x5c554c).
inline F32 length(const Point3F& v)
{
   return F32(std::sqrt(D(v.y) * v.y + D(v.x) * v.x + D(v.z) * v.z));
}

/// The same length stored to a double before it is a float, as the hover
/// vehicle takes its speed (0x6174ca, 0x618025).
inline F32 lengthViaDouble(const Point3F& v)
{
   return F32(F64(std::sqrt(D(v.y) * v.y + D(v.x) * v.x + D(v.z) * v.z)));
}

/// The x87's own instructions, for the few places retail uses them inline.
inline D x87Patan(D y, D x)
{
   D r;
   __asm__("fpatan" : "=t"(r) : "0"(x), "u"(y) : "st(1)");
   return r;
}

inline D x87Sin(D x)
{
   D r;
   __asm__("fsin" : "=t"(r) : "0"(x));
   return r;
}

inline D x87Cos(D x)
{
   D r;
   __asm__("fcos" : "=t"(r) : "0"(x));
   return r;
}

inline D x87Pi()
{
   D r;
   __asm__("fldpi" : "=t"(r));
   return r;
}

/// QuatF::set(const AngAxisF&) (0x54f150): the sine and cosine of half the
/// angle, each a float.
inline void quatFromAngAxis(const Point3F& axis, F32 angle, QuatF& q)
{
   const D half = D(0.5f) * angle;
   const F32 s = F32(x87Sin(half));
   const F32 c = F32(x87Cos(half));
   q.x = F32(D(axis.x) * s);
   q.y = F32(D(axis.y) * s);
   q.z = F32(D(axis.z) * s);
   q.w = c;
}

} // namespace retailX87

#endif // OT_RETAIL_X87_PHYSICS
#endif // _T2_RETAILX87_H_
