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
#include "collision/convex.h"
#include "T3D/vehicles/retailX87.h"   // HH: Added for Tribes 2 compatibility.

#include "platform/types.h"
#include "core/dataChunker.h"
#include "collision/collision.h"
#include "scene/sceneObject.h"
#include "collision/gjk.h"
#include "collision/concretePolyList.h"
#include "platform/profiler.h"

//----------------------------------------------------------------------------
//----------------------------------------------------------------------------

static DataChunker sChunker;

CollisionStateList CollisionStateList::sFreeList;
CollisionWorkingList CollisionWorkingList::sFreeList;
F32 sqrDistanceEdges(const Point3F& start0,
                     const Point3F& end0,
                     const Point3F& start1,
                     const Point3F& end1,
                     Point3F*       is,
                     Point3F*       it);


//----------------------------------------------------------------------------
// Collision State
//----------------------------------------------------------------------------

CollisionState::CollisionState()
{
   mLista = mListb = 0;
}

CollisionState::~CollisionState()
{
   if (mLista)
      mLista->free();
   if (mListb)
      mListb->free();
}

void CollisionState::swap()
{
}

void CollisionState::set(Convex* a,Convex* b,const MatrixF& a2w, const MatrixF& b2w)
{
}


F32 CollisionState::distance(const MatrixF& a2w, const MatrixF& b2w, const F32 dontCareDist,
                       const MatrixF* w2a, const MatrixF* _w2b)
{
   return 0;
}

//----------------------------------------------------------------------------
// Feature Collision
//----------------------------------------------------------------------------

void ConvexFeature::reset()
{
   material = NULL;
   object = NULL;
   mVertexList.clear();
   mEdgeList.clear();
   mFaceList.clear();
}

bool ConvexFeature::collide(ConvexFeature& cf,CollisionList* cList, F32 tol)
{
   // Our vertices vs. other faces
   const Point3F* vert = mVertexList.begin();
   const Point3F* vend = mVertexList.end();
   while (vert != vend) {
      cf.testVertex(*vert,cList,false, tol);
      vert++;
   }

   // Other vertices vs. our faces
   vert = cf.mVertexList.begin();
   vend = cf.mVertexList.end();
   while (vert != vend) {
      U32 storeCount = cList->getCount();
      testVertex(*vert,cList,true, tol);

      // Fix up last reference.  material and object are copied from this rather
      //  than the object we're colliding against.
      if (storeCount != cList->getCount()) 
      {
         Collision &col = (*cList)[cList->getCount() - 1];
         col.material = cf.material;
         col.object   = cf.object;
      }
      vert++;
   }

   // Edge vs. Edge
   const Edge* edge = mEdgeList.begin();
   const Edge* eend = mEdgeList.end();
   while (edge != eend) {
      cf.testEdge(this,mVertexList[edge->vertex[0]],
         mVertexList[edge->vertex[1]],cList, tol);
      edge++;
   }

   return true;
}

// HH: Modified for Tribes 2 compatibility.
// Retail's test (0x417f45) keeps a point on an edge as inside.
inline bool isInside(const Point3F& p, const Point3F& a, const Point3F& b, const VectorF& n)
{
#ifdef OT_RETAIL_X87_PHYSICS
   {
      // 0x418150, 0x418110, 0x4180f0: the edge, its cross product and the
      // offset are stored as floats; the dot product is rounded once.
      typedef long double D;
      const Point3F e = b - a;
      const Point3F c(F32(D(n.y) * e.z - D(n.z) * e.y), F32(D(n.z) * e.x - D(n.x) * e.z),
                      F32(D(n.x) * e.y - D(n.y) * e.x));
      const Point3F d = p - a;
      return F32(D(c.y) * d.y + D(c.x) * d.x + D(c.z) * d.z) <= 0.0f;
   }
#endif
   VectorF v;
   mCross(n,b - a,&v);
   return mDot(v,p - a) <= 0.0f;
}

// HH: Modified for Tribes 2 compatibility.
// Retail's (0x417de0) measures a vertex's distance from the face without
// its sign, so a vertex sunk into a face reports how far it is in.
void ConvexFeature::testVertex(const Point3F& v,CollisionList* cList,bool flip, F32 tol)
{
   // Test vertex against all faces
   const Face* face = mFaceList.begin();
   const Face* end  = mFaceList.end();
   for (; face != end; face++) {
      if (cList->getCount() >= CollisionList::MaxCollisions)
         return;

      const Point3F& p0 = mVertexList[face->vertex[0]];
      const Point3F& p1 = mVertexList[face->vertex[1]];
      const Point3F& p2 = mVertexList[face->vertex[2]];

      // Point near the plane?
#ifdef OT_RETAIL_X87_PHYSICS
      // 0x417ec0: the offset and the products in extended precision.
      const F32 distance = F32(fabsl((static_cast<long double>(v.y) - p0.y) * face->normal.y +
                                     (static_cast<long double>(v.x) - p0.x) * face->normal.x +
                                     (static_cast<long double>(v.z) - p0.z) * face->normal.z));
#else
      F32 distance = mFabs(mDot(face->normal,v - p0));
#endif
      if (!(distance <= tol))
         continue;

      // Make sure it's within the bounding edges
      if (isInside(v,p0,p1,face->normal) && isInside(v,p1,p2,face->normal) &&
            isInside(v,p2,p0,face->normal)) {

         // Add collision to this face
         Collision& info = cList->increment();
         info.point = v;
         info.normal = face->normal;
         if (flip)
            info.normal.neg();
         info.material = material;
         info.object = object;
         info.distance = distance;
      }
   }
}

// HH: Modified for Tribes 2 compatibility.
// Retail's (0x418190) skips parallel edges, takes the closest points of the
// two segments wherever they fall, ends included, and gives the distance
// with no sign. Coincident points get an upward normal.
void ConvexFeature::testEdge(ConvexFeature* cf,const Point3F& s1, const Point3F& e1, CollisionList* cList, F32 tol)
{
   F32 tolSquared = tol*tol;
   const Point3F d1 = e1 - s1;

   // Test edges against edges
   const Edge* edge = mEdgeList.begin();
   const Edge* end  = mEdgeList.end();
   for (; edge != end; edge++) {
      if (cList->getCount() >= CollisionList::MaxCollisions)
         return;

      const Point3F& s2 = mVertexList[edge->vertex[0]];
      const Point3F& e2 = mVertexList[edge->vertex[1]];

#ifdef OT_RETAIL_X87_PHYSICS
      typedef long double D;
      const D d2x = D(e2.x) - s2.x, d2y = D(e2.y) - s2.y, d2z = D(e2.z) - s2.z;
      const D cx = d1.y * d2z - d1.z * d2y, cy = d1.z * d2x - d1.x * d2z, cz = d1.x * d2y - d1.y * d2x;
      if (cx * cx + cy * cy + cz * cz < 1e-9)
         continue;
#else
      Point3F c;
      mCross(d1, e2 - s2, &c);
      if (c.lenSquared() < 1e-9)
         continue;
#endif

      // Get the distance and closest points
      Point3F i1,i2;
      F32 distance = sqrDistanceEdges(s1, e1, s2, e2, &i1, &i2);
      if (!(distance <= tolSquared))
         continue;
#ifdef OT_RETAIL_X87_PHYSICS
      distance = F32(sqrtl(distance));
#else
      distance = mSqrt(distance);
#endif

      // Contact normal
      VectorF normal = i1 - i2;
      if (normal.x * normal.x <= POINT_EPSILON && normal.y * normal.y <= POINT_EPSILON &&
          normal.z * normal.z <= POINT_EPSILON)
         normal.set(0.0f, 0.0f, 1.0f);
      else
#ifdef OT_RETAIL_X87_PHYSICS
         retailX87::pointNormalize(normal);
#else
         normal.normalize();
#endif

      // Return a collision
      Collision& info = cList->increment();
      info.point    = i1;
      info.normal   = normal;
      info.distance = distance;
      info.material = material;
      info.object   = object;
   }
}

bool ConvexFeature::inVolume(const Point3F& v)
{
   // Test the point to see if it's inside the volume
   const Face* face = mFaceList.begin();
   const Face* end  = mFaceList.end();
   for (; face != end; face++) {
      const Point3F& p0 = mVertexList[face->vertex[0]];
      if (mDot(face->normal,v - p0) > 0)
         return false;
   }
   return true;
}


//----------------------------------------------------------------------------
// Collision State management
//----------------------------------------------------------------------------

//----------------------------------------------------------------------------

CollisionStateList::CollisionStateList()
{
   mPrev = mNext = this;
   mState = NULL;
}

void CollisionStateList::linkAfter(CollisionStateList* ptr)
{
   mPrev = ptr;
   mNext = ptr->mNext;
   ptr->mNext = this;
   mNext->mPrev = this;
}

void CollisionStateList::unlink()
{
   mPrev->mNext = mNext;
   mNext->mPrev = mPrev;
   mPrev = mNext = this;
}

CollisionStateList* CollisionStateList::alloc()
{
   if (!sFreeList.isEmpty()) {
      CollisionStateList* nxt = sFreeList.mNext;
      nxt->unlink();
      nxt->mState = NULL;
      return nxt;
   }
   return constructInPlace((CollisionStateList*)sChunker.alloc(sizeof(CollisionStateList)));
}

void CollisionStateList::free()
{
   unlink();
   linkAfter(&sFreeList);
}


//----------------------------------------------------------------------------

CollisionWorkingList::CollisionWorkingList()
{
   wLink.mPrev = wLink.mNext = this;
   rLink.mPrev = rLink.mNext = this;
}

void CollisionWorkingList::wLinkAfter(CollisionWorkingList* ptr)
{
   wLink.mPrev = ptr;
   wLink.mNext = ptr->wLink.mNext;
   ptr->wLink.mNext = this;
   wLink.mNext->wLink.mPrev = this;
}

void CollisionWorkingList::rLinkAfter(CollisionWorkingList* ptr)
{
   rLink.mPrev = ptr;
   rLink.mNext = ptr->rLink.mNext;
   ptr->rLink.mNext = this;
   rLink.mNext->rLink.mPrev = this;
}

void CollisionWorkingList::unlink()
{
   wLink.mPrev->wLink.mNext = wLink.mNext;
   wLink.mNext->wLink.mPrev = wLink.mPrev;
   wLink.mPrev = wLink.mNext = this;

   rLink.mPrev->rLink.mNext = rLink.mNext;
   rLink.mNext->rLink.mPrev = rLink.mPrev;
   rLink.mPrev = rLink.mNext = this;
}

CollisionWorkingList* CollisionWorkingList::alloc()
{
   if (sFreeList.wLink.mNext != &sFreeList) {
      CollisionWorkingList* nxt = sFreeList.wLink.mNext;
      nxt->unlink();
      return nxt;
   }
   return constructInPlace((CollisionWorkingList*)sChunker.alloc(sizeof(CollisionWorkingList)));
}

void CollisionWorkingList::free()
{
   unlink();
   wLinkAfter(&sFreeList);
}


//----------------------------------------------------------------------------
// Convex Base Class
//----------------------------------------------------------------------------

U32 Convex::sTag = (U32)-1;

//----------------------------------------------------------------------------

Convex::Convex()
{
   mNext = mPrev = this;
   mTag = 0;
}

Convex::~Convex()
{
   // Unlink from Convex Database
   unlink();

   // Delete collision states
   while (mList.mNext != &mList)
      delete mList.mNext->mState;

   // Free up working list
   while (mWorking.wLink.mNext != &mWorking)
      mWorking.wLink.mNext->free();

   // Free up references
   while (mReference.rLink.mNext != &mReference)
      mReference.rLink.mNext->free();
}


//----------------------------------------------------------------------------

void Convex::collectGarbage()
{
   // Delete unreferenced Convex Objects
   for (Convex* itr = mNext; itr != this; itr = itr->mNext) {
      if (itr->mReference.rLink.mNext == &itr->mReference) {
         Convex* ptr = itr;
         itr = itr->mPrev;
         delete ptr;
      }
   }
}

void Convex::nukeList()
{
   // Delete all Convex Objects
   for (Convex* itr = mNext; itr != this; itr = itr->mNext) {
      Convex* ptr = itr;
      itr = itr->mPrev;
      delete ptr;
   }
}

void Convex::registerObject(Convex *convex)
{
   convex->linkAfter(this);
}


//----------------------------------------------------------------------------

void Convex::linkAfter(Convex* ptr)
{
   mPrev = ptr;
   mNext = ptr->mNext;
   ptr->mNext = this;
   mNext->mPrev = this;
}

void Convex::unlink()
{
   mPrev->mNext = mNext;
   mNext->mPrev = mPrev;
   mPrev = mNext = this;
}


//----------------------------------------------------------------------------

Point3F Convex::support(const VectorF&) const
{
   return Point3F(0,0,0);
}

void Convex::getFeatures(const MatrixF&,const VectorF&,ConvexFeature* f)
{
   f->object = NULL;
}

const MatrixF& Convex::getTransform() const
{
   return mObject->getTransform();
}

const Point3F& Convex::getScale() const
{
   return mObject->getScale();
}

Box3F Convex::getBoundingBox() const
{
   return mObject->getWorldBox();
}

Box3F Convex::getBoundingBox(const MatrixF& mat, const Point3F& scale) const
{
   Box3F wBox = mObject->getObjBox();
   wBox.minExtents.convolve(scale);
   wBox.maxExtents.convolve(scale);
   mat.mul(wBox);
   return wBox;
}

//----------------------------------------------------------------------------

void Convex::addToWorkingList(Convex* ptr)
{
   CollisionWorkingList* cl = CollisionWorkingList::alloc();
   cl->wLinkAfter(&mWorking);
   cl->rLinkAfter(&ptr->mReference);
   cl->mConvex = ptr;
};


//----------------------------------------------------------------------------

void Convex::updateWorkingList(const Box3F& box, const U32 colMask)
{
   PROFILE_SCOPE( Convex_UpdateWorkingList );

   sTag++;

   // Clear objects off the working list that are no longer intersecting
   for (CollisionWorkingList* itr = mWorking.wLink.mNext; itr != &mWorking; itr = itr->wLink.mNext) {
      itr->mConvex->mTag = sTag;
      if ((!box.isOverlapped(itr->mConvex->getBoundingBox())) || (!itr->mConvex->getObject()->isCollisionEnabled())) {
         CollisionWorkingList* cl = itr;
         itr = itr->wLink.mPrev;
         cl->free();
      }
   }

   // Special processing for the terrain and interiors...
   AssertFatal(mObject->getContainer(), "Must be in a container!");

   SimpleQueryList sql;
   mObject->getContainer()->findObjects(box, colMask,SimpleQueryList::insertionCallback, &sql);
   for (U32 i = 0; i < sql.mList.size(); i++)
      sql.mList[i]->buildConvex(box, this);
}

void Convex::clearWorkingList()
{
   PROFILE_SCOPE( Convex_ClearWorkingList );

   sTag++;

   for (CollisionWorkingList* itr = mWorking.wLink.mNext; itr != &mWorking; itr = itr->wLink.mNext)
   {
      itr->mConvex->mTag = sTag;
      CollisionWorkingList* cl = itr;
      itr = itr->wLink.mPrev;
      cl->free();
   }
}

// ---------------------------------------------------------------------------

void Convex::updateStateList(const MatrixF& mat, const Point3F& scale, const Point3F* displacement)
{
   PROFILE_SCOPE( Convex_UpdateStateList );

   Box3F box1 = getBoundingBox(mat, scale);
   box1.minExtents -= Point3F(1, 1, 1);
   box1.maxExtents += Point3F(1, 1, 1);
   if (displacement) {
      Point3F oldMin = box1.minExtents;
      Point3F oldMax = box1.maxExtents;

      box1.minExtents.setMin(oldMin + *displacement);
      box1.minExtents.setMin(oldMax + *displacement);
      box1.maxExtents.setMax(oldMin + *displacement);
      box1.maxExtents.setMax(oldMax + *displacement);
   }
   sTag++;

   // Destroy states which are no longer intersecting
   for (CollisionStateList* itr = mList.mNext; itr != &mList; itr = itr->mNext) {
      Convex* cv = (itr->mState->a == this)? itr->mState->b: itr->mState->a;
      cv->mTag = sTag;
      if (!box1.isOverlapped(cv->getBoundingBox())) {
         CollisionState* cs = itr->mState;
         itr = itr->mPrev;
         delete cs;
      }
   }

   // Add collision states for new overlapping objects
   for (CollisionWorkingList* itr0 = mWorking.wLink.mNext; itr0 != &mWorking; itr0 = itr0->wLink.mNext) {
      register Convex* cv = itr0->mConvex;
      if (cv->mTag != sTag && box1.isOverlapped(cv->getBoundingBox())) {
         CollisionState* state = new GjkCollisionState;
         state->set(this,cv,mat,cv->getTransform());
         state->mLista->linkAfter(&mList);
         state->mListb->linkAfter(&cv->mList);
      }
   }
}


//----------------------------------------------------------------------------

CollisionState* Convex::findClosestState(const MatrixF& mat, const Point3F& scale, const F32 dontCareDist)
{
   PROFILE_SCOPE( Convex_FindClosestState );

   updateStateList(mat, scale);
   F32 dist = +1E30f;
   CollisionState *st = 0;

   // Prepare scaled version of transform
   MatrixF axform = mat;
   axform.scale(scale);
   MatrixF axforminv(true);
   MatrixF temp(mat);
   axforminv.scale(Point3F(1.0f/scale.x, 1.0f/scale.y, 1.0f/scale.z));
   temp.affineInverse();
   axforminv.mul(temp);

   for (CollisionStateList* itr = mList.mNext; itr != &mList; itr = itr->mNext) 
   {
      CollisionState* state = itr->mState;
      if (state->mLista != itr)
         state->swap();

      // Prepare scaled version of transform
      MatrixF bxform = state->b->getTransform();
      temp = bxform;
      Point3F bscale = state->b->getScale();
      bxform.scale(bscale);
      MatrixF bxforminv(true);
      bxforminv.scale(Point3F(1.0f/bscale.x, 1.0f/bscale.y, 1.0f/bscale.z));
      temp.affineInverse();
      bxforminv.mul(temp);

      //
      F32 dd = state->distance(axform, bxform, dontCareDist, &axforminv, &bxforminv);
      if (dd < dist) 
      {
         dist = dd;
         st = state;
      }
   }
   if (dist < dontCareDist)
      return st;
   else
      return NULL;
}


//----------------------------------------------------------------------------

bool Convex::getCollisionInfo(const MatrixF& mat, const Point3F& scale, CollisionList* cList,F32 tol)
{
   PROFILE_SCOPE( Convex_GetCollisionInfo );

   // Making these static prevents needless Vector resizing that occurs
   // in the ConvexFeature constructor.
   static ConvexFeature fa;
   static ConvexFeature fb;

   for ( CollisionStateList* itr = mList.mNext; 
         itr != &mList; 
         itr = itr->mNext) 
   {

      CollisionState* state = itr->mState;

      if (state->mLista != itr)
         state->swap();

      // HH: Modified for Tribes 2 compatibility.
      // Retail (0x4193b4) takes a pair strictly closer than the tolerance.
      if (state->dist < tol) 
      {
         fa.reset();
         fb.reset();
         VectorF v;

         // The idea is that we need to scale the matrix, so we need to
         // make a copy of it, before we can pass it in to getFeatures.
         // This is used to scale us for comparison against the other
         // convex, which is correctly scaled.
         MatrixF omat = mat;
         omat.scale(scale);

         MatrixF imat = omat;
#ifdef OT_RETAIL_X87_PHYSICS
         // HH: Added for Tribes 2 compatibility (troubleshooting build only).
         // The support directions through retail's inverse (0x54dad0) and
         // its matrix-vector order (0x419472, 0x419536).
         retailX87::matInverse(imat);
         retailX87::mulV(imat, -state->v, &v);
#else
         imat.inverse();
         imat.mulV(-state->v,&v);
#endif

         getFeatures(omat,v,&fa);

         imat = state->b->getTransform();
         imat.scale(state->b->getScale());

         MatrixF bxform = imat;
#ifdef OT_RETAIL_X87_PHYSICS
         retailX87::matInverse(imat);
         retailX87::mulV(imat, state->v, &v);
#else
         imat.inverse();
         imat.mulV(state->v,&v);
#endif

         state->b->getFeatures(bxform,v,&fb);

         fa.collide(fb,cList,tol);
      }
   }

   return (cList->getCount() != 0);
}

void Convex::getPolyList(AbstractPolyList*)
{

}

void Convex::renderWorkingList()
{
   //bool rendered = false;

   CollisionWorkingList& rList = getWorkingList();
   CollisionWorkingList* pList = rList.wLink.mNext;
   while (pList != &rList) {
      Convex* pConvex = pList->mConvex;
      pConvex->render();
      //rendered = true;
      pList = pList->wLink.mNext;
   }

   //Con::warnf( "convex rendered - %s", rendered ? "YES" : "NO" );
}

void Convex::render()
{
   ConcretePolyList polyList;
   getPolyList( &polyList );
   polyList.render();
}

//-----------------------------------------------------------------------------
// This function based on code originally written for the book:
// 3D Game Engine Design, by David H. Eberly
//
#ifdef OT_RETAIL_X87_PHYSICS
// HH: Added for Tribes 2 compatibility (troubleshooting build only).
// sqrDistanceEdges (0x4197c0) with retail's x87 rounding.
static F32 sqrDistanceEdgesRetailX87(const Point3F& start0, const Point3F& end0,
   const Point3F& start1, const Point3F& end1,
   Point3F* is, Point3F* it)
{
   // Retail keeps fB0, fC, fS and fT in x87 registers (doubles) and rounds
   // to a float only what it stores: the other dot products, the negated fB0
   // it compares with, each fTmp, the determinant and its reciprocal, the
   // distance and the closest points.
   typedef long double D;
   const Point3F direction0 = end0 - start0;
   const Point3F direction1 = end1 - start1;
   const Point3F kDiff = start0 - start1;
   const D fA00 = F32(D(direction0.y)*direction0.y + D(direction0.x)*direction0.x + D(direction0.z)*direction0.z);
   const D fA01 = F32(-(D(direction0.y)*direction1.y + D(direction0.x)*direction1.x + D(direction0.z)*direction1.z));
   const D fA11 = F32(D(direction1.y)*direction1.y + D(direction1.x)*direction1.x + D(direction1.z)*direction1.z);
   const D fB0  = D(kDiff.y)*direction0.y + D(kDiff.x)*direction0.x + D(kDiff.z)*direction0.z;
   const D nB0  = F32(-fB0);
   const D fC   = D(kDiff.y)*kDiff.y + D(kDiff.x)*kDiff.x + D(kDiff.z)*kDiff.z;
   const D fDet = F32(mAbs(S32(fA00*fA11 - fA01*fA01)));
   D fB1, fS, fT, fSqrDist, fTmp;

   if (fDet >= 0.00001)
   {
      // Not parallel
      fB1 = F32(-(D(kDiff.y)*direction1.y + D(kDiff.x)*direction1.x + D(kDiff.z)*direction1.z));
      fS = fA01*fB1 - fA11*fB0;
      fT = fA01*fB0 - fA00*fB1;

      if (fS >= 0.0f)
      {
         if (fS <= fDet)
         {
            if (fT >= 0.0f)
            {
               if (fT <= fDet)  // region 0 (interior)
               {
                  D fInvDet = F32(1.0 / fDet);
                  fS *= fInvDet;
                  fT *= fInvDet;
                  fSqrDist = fS*(fA00*fS + fA01*fT + 2.0*fB0) +
                     fT*(fA01*fS + fA11*fT + 2.0*fB1) + fC;
               }
               else  // region 3 (side)
               {
                  fT = 1.0f;
                  fTmp = F32(fA01 + fB0);
                  if (fTmp >= 0.0f) { fS = 0.0f; fSqrDist = fA11 + 2.0*fB1 + fC; }
                  else if (-fTmp >= fA00) { fS = 1.0f; fSqrDist = fA00 + fA11 + fC + 2.0*(fB1 + fTmp); }
                  else { fS = -fTmp/fA00; fSqrDist = fTmp*fS + fA11 + 2.0*fB1 + fC; }
               }
            }
            else  // region 7 (side)
            {
               fT = 0.0f;
               if (fB0 >= 0.0f) { fS = 0.0f; fSqrDist = fC; }
               else if (nB0 >= fA00) { fS = 1.0f; fSqrDist = fA00 + 2.0*fB0 + fC; }
               else { fS = nB0/fA00; fSqrDist = fB0*fS + fC; }
            }
         }
         else
         {
            if (fT >= 0.0f)
            {
               if (fT <= fDet)  // region 1 (side)
               {
                  fS = 1.0f;
                  fTmp = F32(fA01 + fB1);
                  if (fTmp >= 0.0f) { fT = 0.0f; fSqrDist = fA00 + 2.0*fB0 + fC; }
                  else if (-fTmp >= fA11) { fT = 1.0f; fSqrDist = fA00 + fA11 + fC + 2.0*(fB0 + fTmp); }
                  else { fT = -fTmp/fA11; fSqrDist = fTmp*fT + fA00 + 2.0*fB0 + fC; }
               }
               else  // region 2 (corner)
               {
                  fTmp = F32(fA01 + fB0);
                  if (-fTmp <= fA00)
                  {
                     fT = 1.0f;
                     if (fTmp >= 0.0f) { fS = 0.0f; fSqrDist = fA11 + 2.0*fB1 + fC; }
                     else { fS = -fTmp/fA00; fSqrDist = fTmp*fS + fA11 + 2.0*fB1 + fC; }
                  }
                  else
                  {
                     fS = 1.0f;
                     fTmp = F32(fA01 + fB1);
                     if (fTmp >= 0.0f) { fT = 0.0f; fSqrDist = fA00 + 2.0*fB0 + fC; }
                     else if (-fTmp >= fA11) { fT = 1.0f; fSqrDist = fA00 + fA11 + fC + 2.0*(fB0 + fTmp); }
                     else { fT = -fTmp/fA11; fSqrDist = fTmp*fT + fA00 + 2.0*fB0 + fC; }
                  }
               }
            }
            else  // region 8 (corner)
            {
               if (nB0 < fA00)
               {
                  fT = 0.0f;
                  if (fB0 >= 0.0f) { fS = 0.0f; fSqrDist = fC; }
                  else { fS = nB0/fA00; fSqrDist = fB0*fS + fC; }
               }
               else
               {
                  fS = 1.0f;
                  fTmp = F32(fA01 + fB1);
                  if (fTmp >= 0.0f) { fT = 0.0f; fSqrDist = fA00 + 2.0*fB0 + fC; }
                  else if (-fTmp >= fA11) { fT = 1.0f; fSqrDist = fA00 + fA11 + fC + 2.0*(fB0 + fTmp); }
                  else { fT = -fTmp/fA11; fSqrDist = fTmp*fT + fA00 + 2.0*fB0 + fC; }
               }
            }
         }
      }
      else
      {
         if (fT >= 0.0f)
         {
            if (fT <= fDet)  // region 5 (side)
            {
               fS = 0.0f;
               if (fB1 >= 0.0f) { fT = 0.0f; fSqrDist = fC; }
               else if (-fB1 >= fA11) { fT = 1.0f; fSqrDist = fA11 + 2.0*fB1 + fC; }
               else { fT = -fB1/fA11; fSqrDist = fB1*fT + fC; }
            }
            else  // region 4 (corner)
            {
               fTmp = F32(fA01 + fB0);
               if (fTmp < 0.0f)
               {
                  fT = 1.0f;
                  if (-fTmp >= fA00) { fS = 1.0f; fSqrDist = fA00 + fA11 + fC + 2.0*(fB1 + fTmp); }
                  else { fS = -fTmp/fA00; fSqrDist = fTmp*fS + fA11 + 2.0*fB1 + fC; }
               }
               else
               {
                  fS = 0.0f;
                  if (fB1 >= 0.0f) { fT = 0.0f; fSqrDist = fC; }
                  else if (-fB1 >= fA11) { fT = 1.0f; fSqrDist = fA11 + 2.0*fB1 + fC; }
                  else { fT = -fB1/fA11; fSqrDist = fB1*fT + fC; }
               }
            }
         }
         else   // region 6 (corner)
         {
            if (fB0 < 0.0f)
            {
               fT = 0.0f;
               if (nB0 >= fA00) { fS = 1.0f; fSqrDist = fA00 + 2.0*fB0 + fC; }
               else { fS = nB0/fA00; fSqrDist = fB0*fS + fC; }
            }
            else
            {
               fS = 0.0f;
               if (fB1 >= 0.0f) { fT = 0.0f; fSqrDist = fC; }
               else if (-fB1 >= fA11) { fT = 1.0f; fSqrDist = fA11 + 2.0*fB1 + fC; }
               else { fT = -fB1/fA11; fSqrDist = fB1*fT + fC; }
            }
         }
      }
   }
   else
   {
      // Parallel
      if (fA01 > 0.0f)
      {
         // Obtuse angle
         if (fB0 >= 0.0f) { fS = 0.0f; fT = 0.0f; fSqrDist = fC; }
         else if (nB0 <= fA00) { fS = nB0/fA00; fT = 0.0f; fSqrDist = fB0*fS + fC; }
         else
         {
            fB1 = F32(-(D(kDiff.y)*direction1.y + D(kDiff.x)*direction1.x + D(kDiff.z)*direction1.z));
            fS = 1.0f;
            fTmp = F32(fA00 + fB0);
            if (-fTmp >= fA01) { fT = 1.0f; fSqrDist = fA00 + fA11 + fC + 2.0*(fA01 + fB0 + fB1); }
            else { fT = -fTmp/fA01; fSqrDist = fA00 + 2.0*fB0 + fC + fT*(fA11*fT + 2.0*(fA01 + fB1)); }
         }
      }
      else
      {
         // Acute angle
         if (nB0 >= fA00) { fS = 1.0f; fT = 0.0f; fSqrDist = fA00 + 2.0*fB0 + fC; }
         else if (fB0 <= 0.0f) { fS = nB0/fA00; fT = 0.0f; fSqrDist = fB0*fS + fC; }
         else
         {
            fB1 = F32(-(D(kDiff.y)*direction1.y + D(kDiff.x)*direction1.x + D(kDiff.z)*direction1.z));
            fS = 0.0f;
            if (fB0 >= -fA01) { fT = 1.0f; fSqrDist = fA11 + 2.0*fB1 + fC; }
            else { fT = nB0/fA01; fSqrDist = fC + fT*(2.0*fB1 + fA11*fT); }
         }
      }
   }

   is->set(F32(D(direction0.x)*fS + start0.x), F32(D(direction0.y)*fS + start0.y), F32(D(direction0.z)*fS + start0.z));
   it->set(F32(D(direction1.x)*fT + start1.x), F32(D(direction1.y)*fT + start1.y), F32(D(direction1.z)*fT + start1.z));
   return F32(fabsl(fSqrDist));
}
#endif

// HH: Modified for Tribes 2 compatibility.
// Retail's (0x4197c0) is the book's segment-to-segment distance in full:
// the closest points are clamped to the segments rather than given up on
// when an end is nearest.
F32 sqrDistanceEdges(const Point3F& start0, const Point3F& end0,
   const Point3F& start1, const Point3F& end1,
   Point3F* is, Point3F* it)
{
#ifdef OT_RETAIL_X87_PHYSICS
   return sqrDistanceEdgesRetailX87(start0, end0, start1, end1, is, it);
#endif
   const Point3F direction0 = end0 - start0;
   const Point3F direction1 = end1 - start1;
   const Point3F kDiff = start0 - start1;
   const F32 fA00 = direction0.lenSquared();
   const F32 fA01 = -mDot(direction0, direction1);
   const F32 fA11 = direction1.lenSquared();
   const F32 fB0  = mDot(kDiff, direction0);
   const F32 fC   = kDiff.lenSquared();
   // Retail takes the determinant's absolute value with an integer abs, so
   // it is truncated to a whole number (0x419978).
   const F32 fDet = F32(mAbs(S32(fA00*fA11 - fA01*fA01)));
   F32 fB1, fS, fT, fSqrDist, fTmp;

   if (fDet >= 0.00001)
   {
      // Not parallel
      fB1 = -mDot(kDiff, direction1);
      fS = fA01*fB1 - fA11*fB0;
      fT = fA01*fB0 - fA00*fB1;

      if (fS >= 0.0f)
      {
         if (fS <= fDet)
         {
            if (fT >= 0.0f)
            {
               if (fT <= fDet)  // region 0 (interior)
               {
                  F32 fInvDet = 1.0 / fDet;
                  fS *= fInvDet;
                  fT *= fInvDet;
                  fSqrDist = fS*(fA00*fS + fA01*fT + 2.0*fB0) +
                     fT*(fA01*fS + fA11*fT + 2.0*fB1) + fC;
               }
               else  // region 3 (side)
               {
                  fT = 1.0f;
                  fTmp = fA01 + fB0;
                  if (fTmp >= 0.0f) { fS = 0.0f; fSqrDist = fA11 + 2.0*fB1 + fC; }
                  else if (-fTmp >= fA00) { fS = 1.0f; fSqrDist = fA00 + fA11 + fC + 2.0*(fB1 + fTmp); }
                  else { fS = -fTmp/fA00; fSqrDist = fTmp*fS + fA11 + 2.0*fB1 + fC; }
               }
            }
            else  // region 7 (side)
            {
               fT = 0.0f;
               if (fB0 >= 0.0f) { fS = 0.0f; fSqrDist = fC; }
               else if (-fB0 >= fA00) { fS = 1.0f; fSqrDist = fA00 + 2.0*fB0 + fC; }
               else { fS = -fB0/fA00; fSqrDist = fB0*fS + fC; }
            }
         }
         else
         {
            if (fT >= 0.0f)
            {
               if (fT <= fDet)  // region 1 (side)
               {
                  fS = 1.0f;
                  fTmp = fA01 + fB1;
                  if (fTmp >= 0.0f) { fT = 0.0f; fSqrDist = fA00 + 2.0*fB0 + fC; }
                  else if (-fTmp >= fA11) { fT = 1.0f; fSqrDist = fA00 + fA11 + fC + 2.0*(fB0 + fTmp); }
                  else { fT = -fTmp/fA11; fSqrDist = fTmp*fT + fA00 + 2.0*fB0 + fC; }
               }
               else  // region 2 (corner)
               {
                  fTmp = fA01 + fB0;
                  if (-fTmp <= fA00)
                  {
                     fT = 1.0f;
                     if (fTmp >= 0.0f) { fS = 0.0f; fSqrDist = fA11 + 2.0*fB1 + fC; }
                     else { fS = -fTmp/fA00; fSqrDist = fTmp*fS + fA11 + 2.0*fB1 + fC; }
                  }
                  else
                  {
                     fS = 1.0f;
                     fTmp = fA01 + fB1;
                     if (fTmp >= 0.0f) { fT = 0.0f; fSqrDist = fA00 + 2.0*fB0 + fC; }
                     else if (-fTmp >= fA11) { fT = 1.0f; fSqrDist = fA00 + fA11 + fC + 2.0*(fB0 + fTmp); }
                     else { fT = -fTmp/fA11; fSqrDist = fTmp*fT + fA00 + 2.0*fB0 + fC; }
                  }
               }
            }
            else  // region 8 (corner)
            {
               if (-fB0 < fA00)
               {
                  fT = 0.0f;
                  if (fB0 >= 0.0f) { fS = 0.0f; fSqrDist = fC; }
                  else { fS = -fB0/fA00; fSqrDist = fB0*fS + fC; }
               }
               else
               {
                  fS = 1.0f;
                  fTmp = fA01 + fB1;
                  if (fTmp >= 0.0f) { fT = 0.0f; fSqrDist = fA00 + 2.0*fB0 + fC; }
                  else if (-fTmp >= fA11) { fT = 1.0f; fSqrDist = fA00 + fA11 + fC + 2.0*(fB0 + fTmp); }
                  else { fT = -fTmp/fA11; fSqrDist = fTmp*fT + fA00 + 2.0*fB0 + fC; }
               }
            }
         }
      }
      else
      {
         if (fT >= 0.0f)
         {
            if (fT <= fDet)  // region 5 (side)
            {
               fS = 0.0f;
               if (fB1 >= 0.0f) { fT = 0.0f; fSqrDist = fC; }
               else if (-fB1 >= fA11) { fT = 1.0f; fSqrDist = fA11 + 2.0*fB1 + fC; }
               else { fT = -fB1/fA11; fSqrDist = fB1*fT + fC; }
            }
            else  // region 4 (corner)
            {
               fTmp = fA01 + fB0;
               if (fTmp < 0.0f)
               {
                  fT = 1.0f;
                  if (-fTmp >= fA00) { fS = 1.0f; fSqrDist = fA00 + fA11 + fC + 2.0*(fB1 + fTmp); }
                  else { fS = -fTmp/fA00; fSqrDist = fTmp*fS + fA11 + 2.0*fB1 + fC; }
               }
               else
               {
                  fS = 0.0f;
                  if (fB1 >= 0.0f) { fT = 0.0f; fSqrDist = fC; }
                  else if (-fB1 >= fA11) { fT = 1.0f; fSqrDist = fA11 + 2.0*fB1 + fC; }
                  else { fT = -fB1/fA11; fSqrDist = fB1*fT + fC; }
               }
            }
         }
         else   // region 6 (corner)
         {
            if (fB0 < 0.0f)
            {
               fT = 0.0f;
               if (-fB0 >= fA00) { fS = 1.0f; fSqrDist = fA00 + 2.0*fB0 + fC; }
               else { fS = -fB0/fA00; fSqrDist = fB0*fS + fC; }
            }
            else
            {
               fS = 0.0f;
               if (fB1 >= 0.0f) { fT = 0.0f; fSqrDist = fC; }
               else if (-fB1 >= fA11) { fT = 1.0f; fSqrDist = fA11 + 2.0*fB1 + fC; }
               else { fT = -fB1/fA11; fSqrDist = fB1*fT + fC; }
            }
         }
      }
   }
   else
   {
      // Parallel
      if (fA01 > 0.0f)
      {
         // Obtuse angle
         if (fB0 >= 0.0f) { fS = 0.0f; fT = 0.0f; fSqrDist = fC; }
         else if (-fB0 <= fA00) { fS = -fB0/fA00; fT = 0.0f; fSqrDist = fB0*fS + fC; }
         else
         {
            fB1 = -mDot(kDiff, direction1);
            fS = 1.0f;
            fTmp = fA00 + fB0;
            if (-fTmp >= fA01) { fT = 1.0f; fSqrDist = fA00 + fA11 + fC + 2.0*(fA01 + fB0 + fB1); }
            else { fT = -fTmp/fA01; fSqrDist = fA00 + 2.0*fB0 + fC + fT*(fA11*fT + 2.0*(fA01 + fB1)); }
         }
      }
      else
      {
         // Acute angle
         if (-fB0 >= fA00) { fS = 1.0f; fT = 0.0f; fSqrDist = fA00 + 2.0*fB0 + fC; }
         else if (fB0 <= 0.0f) { fS = -fB0/fA00; fT = 0.0f; fSqrDist = fB0*fS + fC; }
         else
         {
            fB1 = -mDot(kDiff, direction1);
            fS = 0.0f;
            if (fB0 >= -fA01) { fT = 1.0f; fSqrDist = fA11 + 2.0*fB1 + fC; }
            else { fT = -fB0/fA01; fSqrDist = fC + fT*(2.0*fB1 + fA11*fT); }
         }
      }
   }

   *is = start0 + direction0 * fS;
   *it = start1 + direction1 * fT;
   return mFabs(fSqrDist);
}
