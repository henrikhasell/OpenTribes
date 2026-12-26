// HH: Added for Tribes 2 compatibility.
#include "platform/platform.h"
#include "T3D/gameBase/particleEmissionDummyT2.h"

#include "console/consoleTypes.h"
#include "console/engineAPI.h"
#include "T3D/fx/particleEmitter.h"
#include "T3D/gameBase/t2Layout.h"

IMPLEMENT_CO_DATABLOCK_V1(ParticleEmissionDummyData);

ConsoleDocClass( ParticleEmissionDummyData,
   "@brief How fast a Tribes 2 particle emission dummy runs its emitter.\n\n"
   "@internal" );

/// 0x00626040.
ParticleEmissionDummyData::ParticleEmissionDummyData()
   : timeMultiple(1.0f)
{
}

/// 0x00626080.
void ParticleEmissionDummyData::initPersistFields()
{
   addField("timeMultiple", TypeF32,
            Offset(timeMultiple, ParticleEmissionDummyData));

   Parent::initPersistFields();
}

void ParticleEmissionDummyData::publishT2Data()
{
   Parent::publishT2Data();
   T2Layout::publishDataBlockWhole(T2Layout::T2DbEmissionDummyTimeMultiple,
                                   timeMultiple);
}

IMPLEMENT_CO_NETOBJECT_V1(ParticleEmissionDummy);

ConsoleDocClass( ParticleEmissionDummy,
   "@brief A point a Tribes 2 mission places to give off particles.\n\n"
   "@internal" );

/// 0x006261c0.
ParticleEmissionDummy::ParticleEmissionDummy()
   : mEmitterDatablock(NULL),
     mVelocity(1.0f)
{
   mNetFlags.set(Ghostable);
}

void ParticleEmissionDummy::initPersistFields()
{
   addField("emitter",  TYPEID< ParticleEmitterData >(),
            Offset(mEmitterDatablock, ParticleEmissionDummy));
   addField("velocity", TypeF32, Offset(mVelocity, ParticleEmissionDummy));

   Parent::initPersistFields();
}

bool ParticleEmissionDummy::onAdd()
{
   if(!Parent::onAdd())
      return false;

   // The server scopes what the scene holds, so a dummy left out of it is
   // never ghosted and no client gives off its particles.
   mObjBox.minExtents.set(-0.5f, -0.5f, -0.5f);
   mObjBox.maxExtents.set( 0.5f,  0.5f,  0.5f);
   resetWorldBox();
   addToScene();
   return true;
}

void ParticleEmissionDummy::onRemove()
{
   removeFromScene();
   Parent::onRemove();
}

// The first body carries GameBase's part, the transform and the scale, then a
// flag and the emitter's datablock id, as a retail server's does: on its
// wire the Firestorm dummies name SmallHeavyDamageSmoke and LightDamageSmoke
// there. Without the id a retail client has nothing to give off.
void ParticleEmissionDummy::getT2Body(T2Layout::Body *body, bool isInitial,
                                      U32 mask, NetConnection *conn) const
{
   Parent::getT2Body(body, isInitial, mask, conn);

   if(isInitial && mEmitterDatablock)
   {
      body->hasEmitterBlock = true;
      body->emitterBlockId = mEmitterDatablock->getId() - DataBlockObjectIdFirst;
   }
}
