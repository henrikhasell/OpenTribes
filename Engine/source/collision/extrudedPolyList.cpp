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
#include "math/mMath.h"
#include "console/console.h"
#include "collision/extrudedPolyList.h"
#include "math/mPolyhedron.h"
#include "collision/collision.h"

// HH: Modified for Tribes 2 compatibility.
// Retail's ExtrudedPolyList is Torque's first one (0x0041f410..0x00420a10):
// a face's time is the polygon's nearest point over the extrusion, with no
// back-off, a vertex is behind a plane pair unless FaceEpsilon in front of
// it, and an edge collision takes the extruded face's plane as its normal.
// With OT_RETAIL_X87_PHYSICS the sums are kept on the x87 in retail's order
// (y, x, z, then d) and rounded where retail stores a float.
namespace
{
#ifdef OT_RETAIL_X87_PHYSICS
typedef long double EplReal;

inline EplReal eplDist(const PlaneF &plane, const Point3F &p)
{
   return EplReal(plane.y) * p.y + EplReal(plane.x) * p.x + EplReal(plane.z) * p.z + plane.d;
}

inline EplReal eplDot(const Point3F &a, const Point3F &b)
{
   return EplReal(a.y) * b.y + EplReal(a.x) * b.x + EplReal(a.z) * b.z;
}
#else
typedef F32 EplReal;

inline F32 eplDist(const PlaneF &plane, const Point3F &p)
{
   return plane.distToPlane(p);
}

inline F32 eplDot(const Point3F &a, const Point3F &b)
{
   return mDot(a, b);
}
#endif

/// The plane through k, j and l as retail inlines PlaneF::set (0x0041f6ca,
/// 0x0041fb30): the cross product of k - j and l - j, normalized once
/// (straight up when it has no length), d from j.
void eplSetPlane(PlaneF &plane, const Point3F &k, const Point3F &j, const Point3F &l)
{
#ifdef OT_RETAIL_X87_PHYSICS
   // The products on the x87, the length's square rounded for mSqrt, the
   // factor 1 / length a float.
   const F32 ax = k.x - j.x;
   const EplReal ay = EplReal(k.y) - j.y;
   const EplReal az = EplReal(k.z) - j.z;
   const EplReal bx = EplReal(l.x) - j.x;
   const EplReal by = EplReal(l.y) - j.y;
   const EplReal bz = EplReal(l.z) - j.z;
   plane.x = F32(ay * bz - az * by);
   plane.y = F32(az * bx - ax * bz);
   plane.z = F32(ax * by - ay * bx);
   const EplReal sq = EplReal(plane.y) * plane.y + EplReal(plane.x) * plane.x +
                      EplReal(plane.z) * plane.z;
   if (sq == 0.0f)
      plane.set(0.0f, 0.0f, 1.0f);
   else
   {
      // mSqrt (0x0041d950) roots the float in a double.
      const F32 inv = F32(EplReal(1.0f) / EplReal(sqrt(F64(F32(sq)))));
      plane.x *= inv;
      plane.y *= inv;
      plane.z *= inv;
   }
   plane.d = F32(-eplDot(j, plane));
#else
   plane.set(k, j, l);
#endif
}
}

// Minimum distance from a face
F32 ExtrudedPolyList::FaceEpsilon = 0.01f;

// Value used to compare collision times
F32 ExtrudedPolyList::EqualEpsilon = 0.0001f;

ExtrudedPolyList::ExtrudedPolyList()
{
   VECTOR_SET_ASSOCIATION(mVertexList);
   VECTOR_SET_ASSOCIATION(mIndexList);
   VECTOR_SET_ASSOCIATION(mExtrudedList);
   VECTOR_SET_ASSOCIATION(mPlaneList);
   VECTOR_SET_ASSOCIATION(mPolyPlaneList);

   mVelocity.set(0.0f,0.0f,0.0f);
   mIndexList.reserve(128);
   mVertexList.reserve(64);
   mPolyPlaneList.reserve(64);
   mPlaneList.reserve(64);
   mCollisionList = 0;
}

ExtrudedPolyList::~ExtrudedPolyList()
{
}

//----------------------------------------------------------------------------

bool ExtrudedPolyList::isEmpty() const
{
   return mCollisionList->getCount() == 0;
}


//----------------------------------------------------------------------------

void ExtrudedPolyList::extrude(const Polyhedron& pt, const VectorF& vector)
{
   // Clear state
   mIndexList.clear();
   mVertexList.clear();
   mPlaneList.clear();
   mPolyPlaneList.clear();

   // Determine which faces will be extruded.
   mExtrudedList.setSize(pt.planeList.size());

   for (U32 f = 0; f < pt.planeList.size(); f++) 
   {
      const PlaneF& face = pt.planeList[f];
      ExtrudedFace& eface = mExtrudedList[f];
      const EplReal dot = eplDot(face,vector);
      eface.active = dot > EqualEpsilon;
      
      if (eface.active) 
      {
         eface.faceShift = F32(EplReal(FaceEpsilon) / dot);
         eface.maxDistance = F32(dot);
         eface.plane = face;
         eface.planeMask = BIT(mPlaneList.size());

         // Add the face as a plane to clip against.
         mPlaneList.increment(2);
         PlaneF* plane = mPlaneList.end() - 2;
         plane[0] = plane[1] = face;
         plane[0].invert();
      }
   }

   // Produce extruded planes for bounding and internal edges
   for (U32 e = 0; e < pt.edgeList.size(); e++) 
   {
      Polyhedron::Edge const& edge = pt.edgeList[e];
      ExtrudedFace& ef1 = mExtrudedList[edge.face[0]];
      ExtrudedFace& ef2 = mExtrudedList[edge.face[1]];
      if (ef1.active || ef2.active) 
      {

         // Assumes that the edge points are clockwise
         // for face[0].
         const Point3F& p1 = pt.pointList[edge.vertex[1]];
         const Point3F &p2 = pt.pointList[edge.vertex[0]];
         Point3F p3 = p2 + vector;

         mPlaneList.increment(2);
         PlaneF* plane = mPlaneList.end() - 2;
         eplSetPlane(plane[0],p3,p2,p1);
         plane[1] = plane[0];
         plane[1].invert();

         U32 pmask = BIT(mPlaneList.size()-2);
         ef1.planeMask |= pmask;
         ef2.planeMask |= pmask << 1;
      }
   }
}


//----------------------------------------------------------------------------

void ExtrudedPolyList::setCollisionList(CollisionList* info)
{
   mCollisionList = info;
   mCollisionList->clear();
   mCollisionList->setTime( 2.0f );
}

//----------------------------------------------------------------------------

void ExtrudedPolyList::adjustCollisionTime()
{
   if( !mCollisionList->getCount() )
      return;

   mCollisionList->setTime( mClampF( mCollisionList->getTime(), 0.f, 1.f ) );
}


//----------------------------------------------------------------------------

U32 ExtrudedPolyList::addPoint(const Point3F& p)
{
   mVertexList.increment();
   Vertex& v = mVertexList.last();

   v.point.x = p.x * mScale.x;
   v.point.y = p.y * mScale.y;
   v.point.z = p.z * mScale.z;
#ifdef OT_RETAIL_X87_PHYSICS
   // mulP with each row summed y, x, z, then the translation (0x0041f9b6).
   const Point3F s = v.point;
   const F32 *m = mMatrix;
   v.point.y = F32(EplReal(m[5]) * s.y + EplReal(m[4]) * s.x + EplReal(m[6]) * s.z + m[7]);
   v.point.z = F32(EplReal(m[9]) * s.y + EplReal(m[8]) * s.x + EplReal(m[10]) * s.z + m[11]);
   v.point.x = F32(EplReal(m[1]) * s.y + EplReal(m[0]) * s.x + EplReal(m[2]) * s.z + m[3]);
#else
   mMatrix.mulP(v.point);
#endif

   // Build the plane mask, planes come in pairs: the point is in front of
   // the first of a pair only when FaceEpsilon in front of it (0x0041fa21).
   v.mask = 0;
   for (U32 i = 0; i < mPlaneList.size(); i += 2)
      if (eplDist(mPlaneList[i], v.point) >= FaceEpsilon)
         v.mask |= BIT(i);
      else
         v.mask |= BIT(i + 1);

   return mVertexList.size() - 1;
}


U32 ExtrudedPolyList::addPlane(const PlaneF& plane)
{
   mPolyPlaneList.increment();
   mPlaneTransformer.transform(plane, mPolyPlaneList.last());

   return mPolyPlaneList.size() - 1;
}


//----------------------------------------------------------------------------

void ExtrudedPolyList::begin(BaseMatInstance* material, U32 /*surfaceKey*/)
{
   mPoly.object = mCurrObject;
   mPoly.material = material;
   mIndexList.clear();
}

void ExtrudedPolyList::plane(U32 v1, U32 v2, U32 v3)
{
   eplSetPlane(mPoly.plane,
               mVertexList[v1].point,
               mVertexList[v2].point,
               mVertexList[v3].point);
}

void ExtrudedPolyList::plane(const PlaneF& p)
{
   mPlaneTransformer.transform(p, mPoly.plane);
}

void ExtrudedPolyList::plane(const U32 index)
{
   AssertFatal(index < mPolyPlaneList.size(), "Out of bounds index!");
   mPoly.plane = mPolyPlaneList[index];
}

const PlaneF& ExtrudedPolyList::getIndexedPlane(const U32 index)
{
   AssertFatal(index < mPolyPlaneList.size(), "Out of bounds index!");
   return mPolyPlaneList[index];
}


void ExtrudedPolyList::vertex(U32 vi)
{
   mIndexList.push_back(vi);
}

void ExtrudedPolyList::end()
{
   // Anything facing away from the mVelocity is rejected  (and also
   // cap to max collisions)
   if (mCollisionList->getCount() >= CollisionList::MaxCollisions ||
      eplDot(mPoly.plane, mNormalVelocity) > 0.f)
      return;

   // Test the built up poly (stored in mPoly) against all our extruded
   // faces.
   U32           cFaceCount = 0;
   ExtrudedFace* cFace[30];
   bool          cEdgeColl[30];
   ExtrudedFace* face = mExtrudedList.begin();
   ExtrudedFace* end = mExtrudedList.end();

   for (; face != end; face++)
   {
      // Skip inactive..
      if (!face->active)
         continue;

      // Update the dot product.
      face->faceDot = F32(-eplDot(face->plane,mPoly.plane));
      
      // Skip it if we're facing towards...
      if(face->faceDot <= 0.f)
         continue;

      // Test, and skip if colliding.
      if (!testPoly(*face))
         continue;
 
      // Note collision.
      cFace[cFaceCount]       = face;
      cEdgeColl[cFaceCount++] = false;
   }

   if (!cFaceCount)
   {
      face = mExtrudedList.begin();
      end  = mExtrudedList.end();
      for (; face != end; face++)
      {
         if (!face->active)
            continue;
         face->faceDot = F32(-eplDot(face->plane,mPoly.plane));

         // Skip it if we're facing away...
         if(face->faceDot > 0.f)
            continue;

         // Do collision as above.
         if (!testPoly(*face))
            continue;

         // Note the collision.
         cFace[cFaceCount]       = face;
         cEdgeColl[cFaceCount++] = true;
      }
   }

   // If we STILL don't have any collisions, just skip out.
   if (!cFaceCount)
      return;

   // Pick the best collision face based on best alignment with respective
   // face.
   face = cFace[0];
   bool edge = cEdgeColl[0];
   for (U32 f = 1; f < cFaceCount; f++)
   {
      if (cFace[f]->faceDot <= face->faceDot)
         continue;

      face = cFace[f];
      edge = cEdgeColl[f];
   }

   // Add it to the collision list if it's better and/or equal
   // to our current best.

   // Don't add it to the collision list if it's too far away. Retail keeps
   // a time past the move's end too (0x0041ff80).
   if (face->time > EplReal(mCollisionList->getTime()) + EqualEpsilon)
      return;

   if (face->time < EplReal(mCollisionList->getTime()) - EqualEpsilon) 
   {
      // If this is significantly closer than before, then clear out the
      // list, as it's a better match than the old stuff.
      mFaceShift = face->faceShift;
      mCollisionList->clear();
      mCollisionList->setTime( face->time );
      mCollisionList->setMaxHeight( face->height );
   }
   else 
   {
      // Otherwise, just update some book-keeping stuff.
      if ( face->height > mCollisionList->getMaxHeight() )
         mCollisionList->setMaxHeight( face->height );
      if ( face->faceShift > mFaceShift )
         mFaceShift = face->faceShift;
   }

   // Note the collision in our collision list.
   Collision& collision = mCollisionList->increment();
   collision.point    = face->point;
   collision.faceDot  = face->faceDot;
   collision.face     = face - mExtrudedList.begin();
   collision.object   = mPoly.object;
   // An edge collision's normal is the extruded face's, reversed (0x00420092).
   if (edge)
      collision.normal.set(-face->plane.x, -face->plane.y, -face->plane.z);
   else
      collision.normal = mPoly.plane;
   collision.material = mPoly.material;
}


//----------------------------------------------------------------------------

bool ExtrudedPolyList::testPoly(ExtrudedFace& face)
{
   // Build intial inside/outside plane masks
   U32 indexStart = 0;
   U32 indexEnd = mIndexList.size();
   U32 oVertexSize = mVertexList.size();
   U32 oIndexSize = mIndexList.size();

   U32 frontMask = 0,backMask = 0;
   for (U32 i = indexStart; i < indexEnd; i++) 
   {
      U32 mask = mVertexList[mIndexList[i]].mask & face.planeMask;
      frontMask |= mask;
      backMask |= ~mask;
   }

   // Clip the mPoly against the planes that bound the face...
   // Trivial accept if all the vertices are on the backsides of
   // all the planes.
   if (frontMask) 
   {
      // Trivial reject if any plane not crossed has all it's points
      // on the front.
      U32 crossMask = frontMask & backMask;
      if (~crossMask & frontMask)
         return false;

      // Need to do some clipping
      for (U32 p=0; p < mPlaneList.size(); p++) 
      {
         U32 pmask    = BIT(p);
         U32 newStart = mIndexList.size();

         // Only test against this plane if we have something
         // on both sides - otherwise skip.
         if (!(face.planeMask & crossMask & pmask))
            continue;

         U32 i1 = indexEnd - 1;
         U32 mask1 = mVertexList[mIndexList[i1]].mask;

         for (U32 i2 = indexStart; i2 < indexEnd; i2++) 
         {
            const U32 mask2 = mVertexList[mIndexList[i2]].mask;
            if ((mask1 ^ mask2) & pmask)
            {
               // Clip the edge against the plane.
               mVertexList.increment();
               VectorF& v1 = mVertexList[mIndexList[i1]].point;
               VectorF& v2 = mVertexList[mIndexList[i2]].point;
               VectorF vv = v2 - v1;
               F32 t = F32(-eplDist(mPlaneList[p],v1) / eplDot(mPlaneList[p],vv));

               mIndexList.push_back(mVertexList.size() - 1);
               Vertex& iv = mVertexList.last();
               iv.point.x = F32(EplReal(vv.x) * t + v1.x);
               iv.point.y = F32(EplReal(vv.y) * t + v1.y);
               iv.point.z = F32(EplReal(vv.z) * t + v1.z);
               iv.mask = 0;

               // The first of the face's remaining planes it is in front of
               // is the only one it is noted as in front of (0x00420516).
               for (U32 i = p+1; i < mPlaneList.size(); i ++)
               {
                  if ((face.planeMask & BIT(i)) && eplDist(mPlaneList[i], iv.point) > 0.f)
                  {
                     iv.mask = BIT(i);
                     break;
                  }
               }
            }

            if (!(mask2 & pmask)) 
            {
               U32 index = mIndexList[i2];
               mIndexList.push_back(index);
            }

            mask1 = mask2;
            i1 = i2;
         }

         // Check for degenerate
         indexStart = newStart;
         indexEnd = mIndexList.size();
         if (mIndexList.size() - indexStart < 3) 
         {
            mVertexList.setSize(oVertexSize);
            mIndexList.setSize(oIndexSize);
            return false;
         }
      }
   }

   // Find closest point on the mPoly
   Point3F bp(0.0f, 0.0f, 0.0f);
   F32 bd = 1E30f;
   F32 height = -1E30f;
   for (U32 b = indexStart; b < indexEnd; b++) 
   {
      Vertex& vertex = mVertexList[mIndexList[b]];
      const EplReal dist = eplDist(face.plane, vertex.point);
      if (dist <= bd) 
      {
         bd = (dist < 0)? 0: F32(dist);
         bp = vertex.point;
      }
      
      // Since we don't clip against the back plane, we'll
      // only include vertex heights that are within range.
      if (vertex.point.z > height && dist < face.maxDistance)
         height = vertex.point.z;
   }

   // Remove temporary data
   mVertexList.setSize(oVertexSize);
   mIndexList.setSize(oIndexSize);

   // HH: Modified for Tribes 2 compatibility.
   // The time is the nearest point's, with no back-off, and a point up to
   // FaceEpsilon past the extrusion's end still counts (0x004207ec).
   if (EplReal(face.maxDistance) + FaceEpsilon > bd)
   {
      face.time = bd / face.maxDistance;
      face.height = height;
      face.point  = bp;
      return true;
   }
   return false;
}

//--------------------------------------------------------------------------
void ExtrudedPolyList::setVelocity(const VectorF& velocity)
{
   mVelocity = velocity;
   if (velocity.isZero() == false)
   {
      mNormalVelocity = velocity;
      mNormalVelocity.normalize();
      setInterestNormal(mNormalVelocity);
   }
   else
   {
      mNormalVelocity.set(0.0f, 0.0f, 0.0f);
      clearInterestNormal();
   }
}
