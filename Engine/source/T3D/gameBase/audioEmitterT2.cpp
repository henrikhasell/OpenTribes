// HH: Added for Tribes 2 compatibility.
#include "platform/platform.h"
#include "T3D/gameBase/audioEmitterT2.h"

#include "console/consoleTypes.h"
#include "console/simDatablock.h"
#include "core/stream/bitStream.h"
#include "math/mathIO.h"

IMPLEMENT_CO_NETOBJECT_V1(AudioEmitter);

ConsoleDocClass( AudioEmitter,
   "@brief A sound a Tribes 2 mission places.\n\n@internal" );

namespace
{
   /// The description a new emitter starts from and a first body leaves out
   /// what matches, as retail's static initializer (0x0067fbf0) sets it.
   const F32  sDefaultVolume            = 1.0f;
   const bool sDefaultIsLooping         = true;
   const bool sDefaultIs3D              = true;
   const F32  sDefaultMinDistance       = 1.0f;
   const F32  sDefaultMaxDistance       = 100.0f;
   const S32  sDefaultConeInsideAngle   = 360;
   const S32  sDefaultConeOutsideAngle  = 360;
   const F32  sDefaultConeOutsideVolume = 1.0f;
   const S32  sDefaultLoopCount         = -1;
   const S32  sDefaultMinLoopGap        = 0;
   const S32  sDefaultMaxLoopGap        = 0;
   const S32  sDefaultType              = 3;

   const Point3F sDefaultConeVector(0.0f, 0.0f, 1.0f);
}

/// 0x0067dbc0: a server's emitter is a ghost always in scope.
AudioEmitter::AudioEmitter()
   : mProfileName(StringTable->EmptyString()),
     mDescriptionName(StringTable->EmptyString()),
     mFileName(StringTable->EmptyString()),
     mUseProfileDescription(false),
     mOutsideAmbient(true),
     mVolume(sDefaultVolume),
     mIsLooping(sDefaultIsLooping),
     mIs3D(sDefaultIs3D),
     mMinDistance(sDefaultMinDistance),
     mMaxDistance(sDefaultMaxDistance),
     mConeInsideAngle(sDefaultConeInsideAngle),
     mConeOutsideAngle(sDefaultConeOutsideAngle),
     mConeOutsideVolume(sDefaultConeOutsideVolume),
     mConeVector(sDefaultConeVector),
     mLoopCount(sDefaultLoopCount),
     mMinLoopGap(sDefaultMinLoopGap),
     mMaxLoopGap(sDefaultMaxLoopGap),
     mType(sDefaultType)
{
   mNetFlags.set(Ghostable | ScopeAlways);
}

/// 0x0067fa40.
void AudioEmitter::initPersistFields()
{
   addField("profile",               TypeString,  Offset(mProfileName,           AudioEmitter));
   addField("description",           TypeString,  Offset(mDescriptionName,       AudioEmitter));
   addField("fileName",              TypeString,  Offset(mFileName,              AudioEmitter));
   addField("useProfileDescription", TypeBool,    Offset(mUseProfileDescription, AudioEmitter));
   addField("outsideAmbient",        TypeBool,    Offset(mOutsideAmbient,        AudioEmitter));
   addField("volume",                TypeF32,     Offset(mVolume,                AudioEmitter));
   addField("isLooping",             TypeBool,    Offset(mIsLooping,             AudioEmitter));
   addField("is3D",                  TypeBool,    Offset(mIs3D,                  AudioEmitter));
   addField("minDistance",           TypeF32,     Offset(mMinDistance,           AudioEmitter));
   addField("maxDistance",           TypeF32,     Offset(mMaxDistance,           AudioEmitter));
   addField("coneInsideAngle",       TypeS32,     Offset(mConeInsideAngle,       AudioEmitter));
   addField("coneOutsideAngle",      TypeS32,     Offset(mConeOutsideAngle,      AudioEmitter));
   addField("coneOutsideVolume",     TypeF32,     Offset(mConeOutsideVolume,     AudioEmitter));
   addField("coneVector",            TypePoint3F, Offset(mConeVector,            AudioEmitter));
   addField("loopCount",             TypeS32,     Offset(mLoopCount,             AudioEmitter));
   addField("minLoopGap",            TypeS32,     Offset(mMinLoopGap,            AudioEmitter));
   addField("maxLoopGap",            TypeS32,     Offset(mMaxLoopGap,            AudioEmitter));
   addField("type",                  TypeS32,     Offset(mType,                  AudioEmitter));

   Parent::initPersistFields();
}

bool AudioEmitter::onAdd()
{
   if(!Parent::onAdd())
      return false;

   mObjBox.minExtents.set(-0.5f, -0.5f, -0.5f);
   mObjBox.maxExtents.set( 0.5f,  0.5f,  0.5f);
   resetWorldBox();
   addToScene();
   return true;
}

void AudioEmitter::onRemove()
{
   removeFromScene();
   Parent::onRemove();
}

void AudioEmitter::setTransform(const MatrixF &mat)
{
   Parent::setTransform(mat);
   setMaskBits(TransformMask);
}

/// The id of the datablock a field names, or 0 for none.
U32 AudioEmitter::dataBlockId(StringTableEntry name) const
{
   if(!name || !name[0])
      return 0;

   SimDataBlock *block = dynamic_cast<SimDataBlock *>(Sim::findObject(name));
   return block ? block->getId() : 0;
}

/// AudioEmitter::packUpdate (0x0067ee10). A first body carries every setting
/// that differs from the defaults; a later one carries a moved transform.
/// The flags run in the order of the dirty bits, each with its setting behind
/// it, and the looping and 3D flags decide whether the loop and distance
/// settings after them still go out.
U32 AudioEmitter::packUpdate(NetConnection *, U32 mask, BitStream *stream,
                             bool isInitial)
{
   const U32 profileId = dataBlockId(mProfileName);
   const U32 descriptionId = dataBlockId(mDescriptionName);

   U32 dirty = 0;
   if(stream->writeFlag(isInitial))
   {
      mask |= TransformMask;
      dirty = AllDirty;
      if(!profileId)
         dirty &= ~ProfileDirty;
      if(!descriptionId)
         dirty &= ~DescriptionDirty;
      if(!mFileName || !mFileName[0])
         dirty &= ~FilenameDirty;
      if(!mUseProfileDescription)
         dirty &= ~UseProfileDescDirty;
      if(mOutsideAmbient)
         dirty &= ~OutsideAmbientDirty;
   }

   if(stream->writeFlag(mask & TransformMask))
   {
      const MatrixF &mat = getTransform();
      const QuatF rot(mat);
      const Point3F &pos = mat.getPosition();
      stream->write(pos.x);
      stream->write(pos.y);
      stream->write(pos.z);
      stream->write(rot.x);
      stream->write(rot.y);
      stream->write(rot.z);
      stream->writeFlag(rot.w < 0.0f);
   }

   if(stream->writeFlag(dirty & ProfileDirty) && stream->writeFlag(profileId))
      stream->writeInt(profileId - DataBlockObjectIdFirst, DataBlockObjectIdBitSize);

   if(stream->writeFlag(dirty & DescriptionDirty) &&
      stream->writeFlag(descriptionId))
      stream->writeInt(descriptionId - DataBlockObjectIdFirst,
                       DataBlockObjectIdBitSize);

   if(stream->writeFlag(dirty & FilenameDirty))
      stream->writeString(mFileName, 255);

   // A profile's own description stands in for the settings, which then stay
   // off the wire; without a profile there is none to use.
   if(stream->writeFlag(dirty & UseProfileDescDirty))
   {
      if(mUseProfileDescription)
      {
         if(!profileId)
            mUseProfileDescription = false;
         else
            dirty &= ~DescriptionSettings;
      }
      if(!mUseProfileDescription)
         dirty |= DescriptionSettings;
      stream->writeFlag(mUseProfileDescription);
   }

   if(descriptionId && !mUseProfileDescription)
      dirty &= ~DescriptionSettings;

   // A first body leaves out each setting still at its default.
   if(isInitial && !mUseProfileDescription)
   {
      if(mVolume == sDefaultVolume)
         dirty &= ~VolumeDirty;

      if(mIsLooping != sDefaultIsLooping)
         dirty &= ~LoopSettings;
      else
      {
         dirty &= ~IsLoopingDirty;
         if(mLoopCount == sDefaultLoopCount)
            dirty &= ~LoopCountDirty;
         if(mMinLoopGap == sDefaultMinLoopGap)
            dirty &= ~MinLoopGapDirty;
         if(mMaxLoopGap == sDefaultMaxLoopGap)
            dirty &= ~MaxLoopGapDirty;
      }

      if(mIs3D != sDefaultIs3D)
         dirty &= ~Settings3D;
      else
      {
         dirty &= ~Is3DDirty;
         if(mMinDistance == sDefaultMinDistance)
            dirty &= ~MinDistanceDirty;
         if(mMaxDistance == sDefaultMaxDistance)
            dirty &= ~MaxDistanceDirty;
         if(mConeInsideAngle == sDefaultConeInsideAngle)
            dirty &= ~ConeInsideAngleDirty;
         if(mConeOutsideAngle == sDefaultConeOutsideAngle)
            dirty &= ~ConeOutsideAngleDirty;
         if(mConeOutsideVolume == sDefaultConeOutsideVolume)
            dirty &= ~ConeOutsideVolumeDirty;
         if(mConeVector == sDefaultConeVector)
            dirty &= ~ConeVectorDirty;
      }

      dirty &= ~TypeDirty;
   }

   if(stream->writeFlag(dirty & VolumeDirty))
      stream->write(mVolume);

   if(stream->writeFlag(dirty & IsLoopingDirty))
   {
      if(mIsLooping)
         dirty |= LoopSettings;
      else
         dirty &= ~LoopSettings;
      stream->writeFlag(mIsLooping);
   }

   if(stream->writeFlag(dirty & Is3DDirty))
   {
      if(mIs3D)
         dirty |= Settings3D;
      else
         dirty &= ~Settings3D;
      stream->writeFlag(mIs3D);
   }

   if(stream->writeFlag(dirty & MinDistanceDirty))
      stream->write(mMinDistance);
   if(stream->writeFlag(dirty & MaxDistanceDirty))
      stream->write(mMaxDistance);
   if(stream->writeFlag(dirty & ConeInsideAngleDirty))
      stream->write(mConeInsideAngle);
   if(stream->writeFlag(dirty & ConeOutsideAngleDirty))
      stream->write(mConeOutsideAngle);
   if(stream->writeFlag(dirty & ConeOutsideVolumeDirty))
      stream->write(mConeOutsideVolume);
   if(stream->writeFlag(dirty & ConeVectorDirty))
   {
      stream->write(mConeVector.x);
      stream->write(mConeVector.y);
      stream->write(mConeVector.z);
   }
   if(stream->writeFlag(dirty & LoopCountDirty))
      stream->write(mLoopCount);
   if(stream->writeFlag(dirty & MinLoopGapDirty))
      stream->write(mMinLoopGap);
   if(stream->writeFlag(dirty & MaxLoopGapDirty))
      stream->write(mMaxLoopGap);
   if(stream->writeFlag(dirty & TypeDirty))
      stream->write(mType);
   if(stream->writeFlag(dirty & OutsideAmbientDirty))
      stream->writeFlag(mOutsideAmbient);

   return 0;
}
