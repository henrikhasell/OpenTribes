// HH: Added for Tribes 2 compatibility.
#ifndef _PARTICLEEMISSIONDUMMYT2_H_
#define _PARTICLEEMISSIONDUMMYT2_H_

#ifndef _GAMEBASE_H_
#include "T3D/gameBase/gameBase.h"
#endif
#ifndef _DATABLOCKST2_H_
#include "T3D/gameBase/dataBlocksT2.h"
#endif

class ParticleEmitterData;

/// How fast a dummy runs its emitter: Firestorm's two dummies use the half
/// and double time ones.
class ParticleEmissionDummyData : public DataBlockT2
{
   typedef DataBlockT2 Parent;

public:
   F32 timeMultiple;

   ParticleEmissionDummyData();

   static void initPersistFields();
   void publishT2Data();

   DECLARE_CONOBJECT(ParticleEmissionDummyData);
};

/// A point a mission places to give off particles: the smoke over Firestorm's
/// island is two of them. The server sends where it is, and the emitter
/// datablock it gives off; each client runs the emitter itself.
class ParticleEmissionDummy : public GameBase
{
   typedef GameBase Parent;

   ParticleEmitterData *mEmitterDatablock;
   F32                  mVelocity;

public:
   ParticleEmissionDummy();

   static void initPersistFields();

   bool onAdd();
   void onRemove();
   void getT2Body(T2Layout::Body *body, bool isInitial, U32 mask,
                  NetConnection *conn) const;

   DECLARE_CONOBJECT(ParticleEmissionDummy);
};

#endif
