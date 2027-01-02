//-----------------------------------------------------------------------------
// HH: Added for Tribes 2 compatibility.
//
// The float maths of the turret's aim and of the projectiles' aim solutions
// as retail does it, with its order of operations and the points where it
// stores a float. Retail keeps its intermediates on the x87: with
// OT_RETAIL_X87_PHYSICS they are long doubles here (extended, as under Wine)
// and every store rounds as retail's does; otherwise they are doubles, which
// only differs in the last bit now and then.
//-----------------------------------------------------------------------------

#ifndef _T2_RETAILMATHT2_H_
#define _T2_RETAILMATHT2_H_

#include "math/mPoint3.h"
#include <cmath>

namespace retailMathT2
{

#ifdef OT_RETAIL_X87_PHYSICS
typedef long double Real;

/// The x87's fpatan: atan2(y, x) in extended precision.
inline Real atan2(Real y, Real x)
{
   Real r;
   __asm__("fpatan" : "=t"(r) : "0"(x), "u"(y) : "st(1)");
   return r;
}

/// The x87's fsin and fcos.
inline Real sin(Real x)
{
   Real r;
   __asm__("fsin" : "=t"(r) : "0"(x));
   return r;
}

inline Real cos(Real x)
{
   Real r;
   __asm__("fcos" : "=t"(r) : "0"(x));
   return r;
}
#else
typedef F64 Real;

inline Real atan2(Real y, Real x)
{
   return std::atan2(y, x);
}

inline Real sin(Real x)
{
   return std::sin(x);
}

inline Real cos(Real x)
{
   return std::cos(x);
}
#endif

/// Degrees to radians as retail's inlined mDegToRad: times pi, times 1/180,
/// in doubles, stored to a float.
inline F32 degToRad(Real degrees)
{
   return F32(degrees * 3.141592653589793 * 0.005555555555555556);
}

/// mSin and mCos of a float, as retail inlines them: the x87's fsin and
/// fcos, stored to a float.
inline F32 sinF(F32 radians)
{
   return F32(sin(Real(radians)));
}

inline F32 cosF(F32 radians)
{
   return F32(cos(Real(radians)));
}

/// A square root stored to a double and then read as a float, as retail's
/// inlined mSqrt does (it keeps the result in a double local).
inline F32 sqrtF(Real v)
{
   return F32(F64(std::sqrt(v)));
}

/// m_point3F_normalize (0x0054d2a0, the one retail installs): the squares
/// summed y, x, z; the length a float; the factor 1 / length kept extended.
inline void normalize(Point3F &v)
{
   const Real sq = Real(v.y) * v.y + Real(v.x) * v.x + Real(v.z) * v.z;
   if(sq == 0.0)
      return;
   const F32 len = sqrtF(sq);
   const Real f = Real(1.0f) / len;
   v.set(F32(v.x * f), F32(v.y * f), F32(v.z * f));
}

/// Point3F::isZero as retail inlines it: each part squared no more than
/// 0.0001 (0x0062b579).
inline bool isZero(const Point3F &v)
{
   return Real(v.x) * v.x <= 0.0001 && Real(v.y) * v.y <= 0.0001 &&
          Real(v.z) * v.z <= 0.0001;
}

/// A squared length summed y, x, z, as retail's inlined ones are, rounded.
inline F32 lenSquared(const Point3F &v)
{
   return F32(Real(v.y) * v.y + Real(v.x) * v.x + Real(v.z) * v.z);
}

/// BitStream::writeSignedFloat's integer (0x0043c000): (f + 1) * 0.5 times
/// 2^bits - 1, all on the x87, truncated; writeInt keeps the low bits.
inline U32 signedFloatBits(F32 f, S32 bits)
{
   const U32 max = (1u << bits) - 1;
   return U32(S32((Real(1.0f) + f) * 0.5 * Real(S32(max)))) & max;
}

/// BitStream::readSignedFloat (0x0043c060): twice the integer over
/// 2^bits - 1, less one, left on the x87.
inline Real signedFloatFromBits(U32 value, S32 bits)
{
   return Real(S32(value * 2)) / Real(S32((1u << bits) - 1)) - 1.0f;
}

/// BitStream::dumbDownNormal (0x0043c360): a unit vector written as a
/// normal of `bits` bits (writeNormalVector 0x0043c170) and read back
/// (readNormalVector 0x0043c260). A server flies a linear projectile along
/// this, the direction its clients are sent.
inline Point3F dumbDownNormal(const Point3F &vec, S32 bits)
{
   const F32 phi = F32(F32(atan2(vec.x, vec.y)) * 0.3183098861837907);
   const F32 across = sqrtF(Real(vec.y) * vec.y + Real(vec.x) * vec.x);
   const F32 theta =
      F32(F32(F64(atan2(vec.z, Real(F64(across))))) * 0.6366197723675814);

   const U32 phiBits = signedFloatBits(phi, bits + 1);
   const U32 thetaBits = signedFloatBits(theta, bits);
   const F32 readPhi =
      F32(signedFloatFromBits(phiBits, bits + 1) * 3.141592653589793);
   const F32 readTheta =
      F32(signedFloatFromBits(thetaBits, bits) * 1.5707963267948966);

   return Point3F(F32(Real(sinF(readPhi)) * cosF(readTheta)),
                  F32(Real(cosF(readPhi)) * cosF(readTheta)),
                  sinF(readTheta));
}

} // namespace retailMathT2

#endif
