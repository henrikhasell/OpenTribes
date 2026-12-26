// HH: Added for Tribes 2 compatibility.
#ifndef _AUDIOEMITTERT2_H_
#define _AUDIOEMITTERT2_H_

#ifndef _SCENEOBJECT_H_
#include "scene/sceneObject.h"
#endif

/// A sound a mission places: Firestorm's lava hiss is two of them. A server
/// sends every client each one as a ghost that is always in scope, with the
/// settings that differ from the defaults, and each client plays it.
class AudioEmitter : public SceneObject
{
   typedef SceneObject Parent;

public:
   /// The settings a body can carry, in the order it carries them: retail's
   /// dirty bits at [this+0x2b0].
   enum Dirty
   {
      ProfileDirty            = BIT(0),
      DescriptionDirty        = BIT(1),
      FilenameDirty           = BIT(2),
      UseProfileDescDirty     = BIT(3),
      VolumeDirty             = BIT(4),
      IsLoopingDirty          = BIT(5),
      Is3DDirty               = BIT(6),
      MinDistanceDirty        = BIT(7),
      MaxDistanceDirty        = BIT(8),
      ConeInsideAngleDirty    = BIT(9),
      ConeOutsideAngleDirty   = BIT(10),
      ConeOutsideVolumeDirty  = BIT(11),
      ConeVectorDirty         = BIT(12),
      LoopCountDirty          = BIT(13),
      MinLoopGapDirty         = BIT(14),
      MaxLoopGapDirty         = BIT(15),
      TransformDirty          = BIT(16),
      TypeDirty               = BIT(17),
      OutsideAmbientDirty     = BIT(18),

      AllDirty                = BIT(19) - 1,
      /// What a description, or a profile's own, decides instead.
      DescriptionSettings     = 0x2fff0,
      LoopSettings            = LoopCountDirty | MinLoopGapDirty |
                                MaxLoopGapDirty,
      /// What only a 3D sound has: its distances and its cone.
      Settings3D              = MinDistanceDirty | MaxDistanceDirty |
                                ConeInsideAngleDirty | ConeOutsideAngleDirty |
                                ConeOutsideVolumeDirty | ConeVectorDirty,
   };

   enum MaskBits
   {
      TransformMask = Parent::NextFreeMask,
      NextFreeMask  = Parent::NextFreeMask << 1
   };

private:
   StringTableEntry mProfileName;
   StringTableEntry mDescriptionName;
   StringTableEntry mFileName;
   bool             mUseProfileDescription;
   bool             mOutsideAmbient;
   F32              mVolume;
   bool             mIsLooping;
   bool             mIs3D;
   F32              mMinDistance;
   F32              mMaxDistance;
   S32              mConeInsideAngle;
   S32              mConeOutsideAngle;
   F32              mConeOutsideVolume;
   Point3F          mConeVector;
   S32              mLoopCount;
   S32              mMinLoopGap;
   S32              mMaxLoopGap;
   S32              mType;

   U32 dataBlockId(StringTableEntry name) const;

public:
   AudioEmitter();

   static void initPersistFields();

   bool onAdd();
   void onRemove();
   void setTransform(const MatrixF &mat);

   U32 packUpdate(NetConnection *conn, U32 mask, BitStream *stream,
                  bool isInitial);

   DECLARE_CONOBJECT(AudioEmitter);
};

#endif
