// HH: Added for Tribes 2 compatibility.
#ifndef _FIREBALLATMOSPHERET2_H_
#define _FIREBALLATMOSPHERET2_H_

#ifndef _GAMEBASE_H_
#include "T3D/gameBase/gameBase.h"
#endif

class DebrisData;

/// The debris a FireballAtmosphere throws.
class FireballAtmosphereData : public GameBaseData
{
   typedef GameBaseData Parent;

public:
   DebrisData *fireball;
   S32         fireballId;

   FireballAtmosphereData();

   static void initPersistFields();
   bool onAdd();
   bool preload(bool server, String &errorStr);
   bool unpackData(BitStream *stream, U32 classId);
   void publishT2Data();

   DECLARE_CONOBJECT(FireballAtmosphereData);
};

/// Fireballs falling out of the sky round the client's camera, each a piece
/// of the datablock's debris. Every client throws its own: the server sends
/// only how often and from where.
class FireballAtmosphere : public GameBase
{
   typedef GameBase Parent;

   FireballAtmosphereData *mDataBlock;

   F32     mElapsed;          ///< seconds since the last drop
   F32     mDropRadius;
   F32     mDropsPerMinute;
   F32     mMinDropAngle;
   F32     mMaxDropAngle;
   F32     mStartVelocity;
   F32     mDropHeight;
   Point3F mDropDir;

   void dropFireball();

public:
   FireballAtmosphere();

   static void initPersistFields();

   bool onAdd();
   void onRemove();
   bool onNewDataBlock(GameBaseData *dptr, bool reload);
   bool unpackUpdate(BitStream *stream, bool isInitial);
   void getT2Body(T2Layout::Body *body, bool isInitial, U32 mask,
                  NetConnection *conn) const;

   void advanceTime(F32 dt);

   DECLARE_CONOBJECT(FireballAtmosphere);
};

#endif
