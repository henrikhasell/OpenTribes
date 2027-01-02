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

/// m_matF_determinant (0x54df00): an extended result the caller stores.
inline D matDeterminant(const F32* m)
{
   return (D(m[2]) * m[9] - D(m[1]) * m[10]) * m[4] + (D(m[5]) * m[10] - D(m[6]) * m[9]) * m[0] +
          (D(m[1]) * m[6] - D(m[2]) * m[5]) * m[8];
}

/// m_matF_inverse (0x54dad0), in place: Cramer's rule with each cofactor
/// times the reciprocal of the float determinant rounded once, then the
/// translation through the new rotation.
inline void matInverse(MatrixF& mat)
{
   F32* m = mat;
   const F32 det = F32(matDeterminant(m));
   const F32 invDet = F32(D(1.0f) / det);
   const F32 m0 = m[0], m1 = m[1], m2 = m[2], m4 = m[4], m5 = m[5], m6 = m[6];
   const F32 m8 = m[8], m9 = m[9], m10 = m[10];
   const F32 r0 = F32((D(m5) * m10 - D(m6) * m9) * invDet);
   const F32 r1 = F32((D(m9) * m2 - D(m10) * m1) * invDet);
   const F32 r2 = F32((D(m1) * m6 - D(m2) * m5) * invDet);
   const F32 r4 = F32((D(m6) * m8 - D(m4) * m10) * invDet);
   const F32 r5 = F32((D(m10) * m0 - D(m8) * m2) * invDet);
   const F32 r6 = F32((D(m2) * m4 - D(m0) * m6) * invDet);
   const F32 r8 = F32((D(m4) * m9 - D(m5) * m8) * invDet);
   const F32 r9 = F32((D(m8) * m1 - D(m9) * m0) * invDet);
   const F32 r10 = F32((D(m0) * m5 - D(m1) * m4) * invDet);
   const F32 tx = -m[3], ty = -m[7], tz = -m[11];
   m[0] = r0; m[1] = r1; m[2] = r2;
   m[4] = r4; m[5] = r5; m[6] = r6;
   m[8] = r8; m[9] = r9; m[10] = r10;
   m[7] = F32(D(r5) * ty + D(r4) * tx + D(r6) * tz);
   m[11] = F32(D(r9) * ty + D(r8) * tx + D(r10) * tz);
   m[3] = F32(D(r1) * ty + D(r0) * tx + D(r2) * tz);
}

/// The support vertex as the convexes take it (0x5f0610, 0x5f0762,
/// 0x5950c0): each dot product kept in extended precision, the first of
/// equals kept.
inline U32 supportIndex(const Point3F* verts, U32 count, const Point3F& v)
{
   D best = D(verts[0].y) * v.y + D(verts[0].x) * v.x + D(verts[0].z) * v.z;
   U32 index = 0;
   for (U32 i = 1; i < count; i++)
   {
      const D dp = D(verts[i].y) * v.y + D(verts[i].x) * v.x + D(verts[i].z) * v.z;
      if (dp > best)
      {
         best = dp;
         index = i;
      }
   }
   return index;
}

/// The normal of PlaneF::set(k, j, l) (0x51f3f0): the edges from j in
/// extended precision, all but k's z difference, which is a float; the
/// length through a double, and a multiply by its reciprocal.
inline Point3F planeNormal(const Point3F& k, const Point3F& j, const Point3F& l)
{
   const D ax = D(k.x) - j.x, ay = D(k.y) - j.y;
   const F32 az = F32(D(k.z) - j.z);
   const D bx = D(l.x) - j.x, by = D(l.y) - j.y, bz = D(l.z) - j.z;
   Point3F n(F32(ay * bz - D(az) * by), F32(D(az) * bx - ax * bz), F32(ax * by - ay * bx));
   const D sq = D(n.y) * n.y + D(n.x) * n.x + D(n.z) * n.z;
   if (sq == 0.0)
      return Point3F(0.0f, 0.0f, 1.0f);
   const F32 len = F32(F64(std::sqrt(sq)));
   const D inv = D(1.0f) / len;
   n.set(F32(n.x * inv), F32(n.y * inv), F32(n.z * inv));
   return n;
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
