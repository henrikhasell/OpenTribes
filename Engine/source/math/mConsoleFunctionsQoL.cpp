// HH: Added for Tribes 2 compatibility.
// The vector functions the TribesNext QoL patch (IFC22.dll, the 2025 build)
// adds under "Physics/Math". Each follows the DLL's code (0x10004070 to
// 0x100056d0) rather than the usual maths where the two differ, including the
// order of its float operations: vectors are read with "%g %g %g" (missing
// components are 0) and written with "%.16g %.16g %.16g".
#include "platform/platform.h"

#ifdef TRIBESNEXT_QOL

#include "console/console.h"
#include "core/strings/stringFunctions.h"
#include "math/mPoint3.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace
{
   /// Below this a length counts as zero and the vector normalises to zero.
   const F32 kLengthEpsilon = 1.1920928955078125e-07f;

   S32 readVector(const char *text, Point3F &v)
   {
      v.set(0.0f, 0.0f, 0.0f);
      return dSscanf(text, "%g %g %g", &v.x, &v.y, &v.z);
   }

   /// value as "%.16g" prints it on Windows: a float's exact decimal digits
   /// rounded to 16 with halves away from zero. glibc rounds halves to even,
   /// which changes the last digit of values such as -1.0257110595703125.
   void formatG16(char *out, U32 size, F64 value)
   {
      if (!std::isfinite(value))
      {
         dSprintf(out, size, "%.16g", value);
         return;
      }

      // Every float has a finite decimal expansion, and glibc prints it exactly.
      char exact[128];
      dSprintf(exact, sizeof(exact), "%.60e", value);

      const bool negative = exact[0] == '-';
      const char *p = exact + (negative ? 1 : 0);
      char digits[80];
      U32 count = 0;
      for (; *p && *p != 'e'; p++)
         if (*p >= '0' && *p <= '9')
            digits[count++] = *p;
      S32 exponent = dAtoi(p + 1);

      // Round to 16 significant digits, halves away from zero.
      bool roundUp = count > 16 && digits[16] >= '5';
      count = getMin(count, 16u);
      for (S32 i = 15; roundUp && i >= 0; i--)
      {
         if (digits[i] == '9')
            digits[i] = '0';
         else
         {
            digits[i]++;
            roundUp = false;
         }
      }
      if (roundUp)
      {
         dMemmove(digits + 1, digits, 15);
         digits[0] = '1';
         exponent++;
      }

      while (count > 1 && digits[count - 1] == '0')
         count--;
      if (value == 0.0)
         exponent = 0;

      char *o = out;
      char *end = out + size - 1;
      if (negative && o < end)
         *o++ = '-';

      if (exponent < -4 || exponent >= 16)
      {
         *o++ = digits[0];
         if (count > 1)
         {
            *o++ = '.';
            for (U32 i = 1; i < count && o < end; i++)
               *o++ = digits[i];
         }
         dSprintf(o, end - o + 1, "e%c%02d", exponent < 0 ? '-' : '+', exponent < 0 ? -exponent : exponent);
         return;
      }

      if (exponent < 0)
      {
         *o++ = '0';
         *o++ = '.';
         for (S32 i = -1; i > exponent && o < end; i--)
            *o++ = '0';
         for (U32 i = 0; i < count && o < end; i++)
            *o++ = digits[i];
      }
      else
      {
         for (S32 i = 0; i <= exponent && o < end; i++)
            *o++ = U32(i) < count ? digits[i] : '0';
         if (count > U32(exponent + 1))
         {
            *o++ = '.';
            for (U32 i = exponent + 1; i < count && o < end; i++)
               *o++ = digits[i];
         }
      }
      *o = 0;
   }

   const char *writeVector(F32 x, F32 y, F32 z)
   {
      char parts[3][64];
      formatG16(parts[0], sizeof(parts[0]), F64(x));
      formatG16(parts[1], sizeof(parts[1]), F64(y));
      formatG16(parts[2], sizeof(parts[2]), F64(z));

      char *buffer = Con::getReturnBuffer(256);
      dSprintf(buffer, 256, "%s %s %s", parts[0], parts[1], parts[2]);
      return buffer;
   }

   const char *writeVector(const Point3F &v)
   {
      return writeVector(v.x, v.y, v.z);
   }

   /// The DLL sums squares y, x, z in that order.
   F32 lengthSquared(const Point3F &v)
   {
      return v.y * v.y + v.x * v.x + v.z * v.z;
   }

   F32 length(const Point3F &v)
   {
      return F32(std::sqrt(F64(lengthSquared(v))));
   }

   /// v scaled to length 1, or zero when it is too short.
   Point3F normalised(const Point3F &v)
   {
      const F32 len = length(v);
      if (kLengthEpsilon > len)
         return Point3F(0.0f, 0.0f, 0.0f);

      const F32 inverse = 1.0f / len;
      return Point3F(v.x * inverse, v.y * inverse, v.z * inverse);
   }

   /// a . b, summed y, x, z.
   F32 dot(const Point3F &a, const Point3F &b)
   {
      return a.y * b.y + a.x * b.x + a.z * b.z;
   }

   /// A four component vector scaled to length 1, the way the DLL's SSE code
   /// does it; zero when its squared length is below kLengthEpsilon.
   void normalise4(F32 v[4])
   {
      const F32 sum = (v[1] * v[1] + v[3] * v[3]) + (v[0] * v[0] + v[2] * v[2]);
      if (kLengthEpsilon > sum)
      {
         v[0] = v[1] = v[2] = v[3] = 0.0f;
         return;
      }

      const F32 len = std::sqrt(sum);
      for (U32 i = 0; i < 4; i++)
         v[i] /= len;
   }
}

ConsoleFunction( VectorMultiply, const char *, 3, 3, "VectorMultiply(vec,vec)" )
{
   Point3F a, b;
   readVector(argv[1], a);
   readVector(argv[2], b);
   return writeVector(a.x * b.x, a.y * b.y, a.z * b.z);
}

// A component where either side is 0 comes out 0.
ConsoleFunction( VectorDivide, const char *, 3, 3, "VectorDivide(vec,vec)" )
{
   Point3F a, b;
   readVector(argv[1], a);
   readVector(argv[2], b);

   Point3F r(0.0f, 0.0f, 0.0f);
   if (a.x != 0.0f && b.x != 0.0f)
      r.x = a.x / b.x;
   if (a.y != 0.0f && b.y != 0.0f)
      r.y = a.y / b.y;
   if (a.z != 0.0f && b.z != 0.0f)
      r.z = a.z / b.z;
   return writeVector(r);
}

// The angle between the two vectors in radians.
ConsoleFunction( VectorAngle, F32, 3, 3, "VectorAngle(vec,vec)" )
{
   Point3F a, b;
   readVector(argv[1], a);
   readVector(argv[2], b);

   const F32 lengthB = length(b);
   const F32 lengthA = length(a);
   const F32 cosine = (1.0f / (lengthB * lengthA)) * dot(b, a);

   if (cosine > 1.0f)
      return 0.0f;
   if (-1.0f > cosine)
      return 3.14159274f;
   return F32(std::acos(F64(cosine)));
}

// How many times b fits in a along b: (a . b) / (b . b).
ConsoleFunction( VectorCouple, F32, 3, 3, "VectorCouple(vec,vec)" )
{
   Point3F a, b;
   readVector(argv[1], a);
   readVector(argv[2], b);
   return dot(b, a) / lengthSquared(b);
}

// a projected onto b.
ConsoleFunction( VectorProject, const char *, 3, 3, "VectorProject(vec,vec)" )
{
   Point3F a, b;
   readVector(argv[1], a);
   readVector(argv[2], b);

   const F32 k = dot(b, a) / lengthSquared(b);
   return writeVector(k * b.x, k * b.y, k * b.z);
}

// a reflected off a surface with normal b. With a refraction ratio, a refracted
// through it instead, as a unit vector. The DLL's refraction adds eta^2 (1 -
// c^2) under the root where Snell's law subtracts it, so it never totally
// reflects; that is kept, and the reflection only runs if the root goes
// negative, which it cannot.
ConsoleFunction( VectorReflect, const char *, 3, 4, "VectorReflect(vec,vec[, refraction_ratio])" )
{
   Point3F a, b;
   readVector(argv[1], a);
   readVector(argv[2], b);

   const Point3F n = normalised(b);

   if (argc == 4)
   {
      const Point3F i = normalised(a);
      const F32 eta = F32(dAtof(argv[3]));
      const F32 cosine = (i.y * n.y + i.x * n.x) + i.z * n.z;
      const F32 etaCosine = cosine * eta;
      const F32 k = (eta * eta + 1.0f) - etaCosine * etaCosine;

      if (!(0.0f > k))
      {
         const F32 t = F32(std::sqrt(F64(k))) + etaCosine;
         return writeVector(i.x * eta - t * n.x,
                            i.y * eta - t * n.y,
                            i.z * eta - t * n.z);
      }
   }

   F32 d = (n.y * a.y + n.x * a.x) + n.z * a.z;
   d = d + d;
   return writeVector(a.x - d * n.x, a.y - d * n.y, a.z - d * n.z);
}

// Whether the vectors are equal, or with epsilon, within it on every axis. An
// epsilon outside (0, 1) becomes 0.00001. A single number for the second
// vector stands for all three components.
ConsoleFunction( VectorCompare, bool, 3, 4, "VectorCompare(vec,vec[,epsilon])" )
{
   Point3F a, b;
   readVector(argv[1], a);
   if (readVector(argv[2], b) == 1)
      b.y = b.z = b.x;

   if (argc == 4)
   {
      F32 epsilon = F32(dAtof(argv[3]));
      if (0.0f >= epsilon || epsilon >= 1.0f)
         epsilon = 9.99999974737875e-06f;

      return epsilon >= std::fabs(a.x - b.x) &&
             epsilon >= std::fabs(a.y - b.y) &&
             epsilon >= std::fabs(a.z - b.z);
   }

   return a.x == b.x && a.y == b.y && a.z == b.z;
}

// vec rotated by angle radians about axis. The rotation is clockwise looking
// along the axis (the DLL negates the angle). The axis can carry the angle as
// a fourth component. With three components and no angle, the axis is
// normalised and its components are used as X, Y and Z rotations in radians
// instead. With fewer than three, vec comes back unchanged.
ConsoleFunction( VectorRotate, const char *, 3, 4, "VectorRotate(vec,axis[,angle])" )
{
   Point3F v;
   readVector(argv[1], v);

   F32 axis[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
   const S32 count = dSscanf(argv[2], "%g %g %g %g", &axis[0], &axis[1], &axis[2], &axis[3]);
   if (count < 3)
      return Con::getReturnBuffer(argv[1]);

   const Point3F n = normalised(Point3F(axis[0], axis[1], axis[2]));

   if (count == 4)
   {
      // A quaternion for half the negated angle, applied as
      // 2 (u . v) u + (w^2 - u . u) v + 2 w (u x v).
      const F64 half = -axis[3] * 0.5f;
      const F32 c = F32(std::cos(half));
      const F32 s = F32(std::sin(half));

      F32 q[4] = { n.x * s, n.y * s, n.z * s, c };
      const F32 sum = (q[1] * q[1] + q[3] * q[3]) + (q[0] * q[0] + q[2] * q[2]);
      if (0.0f >= sum)
      {
         q[0] = q[1] = q[2] = 0.0f;
         q[3] = 1.0f;
      }
      else
      {
         const F32 len = std::sqrt(sum);
         for (U32 i = 0; i < 4; i++)
            q[i] /= len;
      }

      F32 dot2 = (q[1] * v.y + q[0] * v.x) + q[2] * v.z;
      dot2 = dot2 + dot2;
      const F32 uu = (q[1] * q[1] + q[0] * q[0]) + q[2] * q[2];
      const F32 k = q[3] * q[3] - uu;
      const F32 w2 = q[3] + q[3];

      const F32 x = (q[1] * v.z - q[2] * v.y) * w2 + (q[0] * dot2 + k * v.x);
      const F32 y = (q[2] * v.x - q[0] * v.z) * w2 + (q[1] * dot2 + k * v.y);
      const F32 z = (q[0] * v.y - q[1] * v.x) * w2 + (q[2] * dot2 + k * v.z);
      return writeVector(x, y, z);
   }

   if (argc == 4)
   {
      // Rodrigues' formula for the negated angle.
      const F64 angle = -F32(dAtof(argv[3]));
      const F32 c = F32(std::cos(angle));
      const F32 s = F32(std::sin(angle));

      const F32 d = ((v.x * n.x + n.y * v.y) + n.z * v.z) * (1.0f - c);
      const F32 x = ((v.z * n.y - n.z * v.y) * s + v.x * c) + n.x * d;
      const F32 y = ((n.z * v.x - v.z * n.x) * s + v.y * c) + n.y * d;
      const F32 z = ((v.y * n.x - n.y * v.x) * s + v.z * c) + n.z * d;
      return writeVector(x, y, z);
   }

   // Euler angles: the rows of a rotation matrix, each normalised.
   const F32 sx = F32(std::sin(F64(n.x))), cx = F32(std::cos(F64(n.x)));
   const F32 sy = F32(std::sin(F64(n.y))), cy = F32(std::cos(F64(n.y)));
   const F32 sz = F32(std::sin(F64(n.z))), cz = F32(std::cos(F64(n.z)));

   F32 r0[4] = { cz * cy, (cz * sx) * sy + sz * cx, sz * sx - (cz * cx) * sy, 0.0f };
   F32 r1[4] = { -cy * sz, cz * cx - (sz * sy) * sx, (sz * sy) * cx + cz * sx, 0.0f };
   F32 r2[4] = { sy, -cy * sx, cy * cx, 0.0f };
   normalise4(r0);
   normalise4(r1);
   normalise4(r2);

   return writeVector(r2[0] * v.z + (r1[0] * v.y + r0[0] * v.x),
                      r2[1] * v.z + (r1[1] * v.y + r0[1] * v.x),
                      r2[2] * v.z + (r1[2] * v.y + r0[2] * v.x));
}

#endif // TRIBESNEXT_QOL
