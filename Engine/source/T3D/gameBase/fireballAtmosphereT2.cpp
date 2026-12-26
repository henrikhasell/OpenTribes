// HH: Added for Tribes 2 compatibility.
#include "platform/platform.h"
#include "T3D/gameBase/fireballAtmosphereT2.h"

#include "console/consoleTypes.h"
#include "core/stream/bitStream.h"
#include "math/mathUtils.h"
#include "math/mRandom.h"
#include "T3D/debris.h"
#include "T3D/gameBase/gameConnection.h"
#include "T3D/gameBase/t2Layout.h"

IMPLEMENT_CO_DATABLOCK_V1(FireballAtmosphereData);

ConsoleDocClass( FireballAtmosphereData,
   "@brief The debris a Tribes 2 FireballAtmosphere throws.\n\n@internal" );

FireballAtmosphereData::FireballAtmosphereData()
   : fireball(NULL),
     fireballId(0)
{
}

void FireballAtmosphereData::initPersistFields()
{
   addField("fireball", TYPEID<DebrisData>(), Offset(fireball, FireballAtmosphereData));

   Parent::initPersistFields();
}

bool FireballAtmosphereData::onAdd()
{
   if(!Parent::onAdd())
      return false;

   if(!fireball && fireballId != 0 && !Sim::findObject(fireballId, fireball))
      Con::errorf(ConsoleLogEntry::General,
                  "FireballAtmosphereData::onAdd: bad datablockId(fireball): 0x%x",
                  fireballId);

   return true;
}

bool FireballAtmosphereData::preload(bool server, String &errorStr)
{
   if(!Parent::preload(server, errorStr))
      return false;

   if(!fireball && fireballId != 0)
      Sim::findObject(fireballId, fireball);

   return true;
}

/// 0x0069b010: the debris, behind the flag that says there is one.
bool FireballAtmosphereData::unpackData(BitStream *stream, U32 classId)
{
   if(!Parent::unpackData(stream, classId))
      return false;

   U32 word;
   if(T2Layout::lastDataBlockWord(T2Layout::T2DbFireballDebris, &word))
      fireballId = S32(word + DataBlockObjectIdFirst);

   return true;
}

/// 0x0069afc0: the debris, behind the flag that says there is one.
void FireballAtmosphereData::publishT2Data()
{
   Parent::publishT2Data();

   if(fireball)
      T2Layout::publishDataBlockWord(T2Layout::T2DbFireballDebris,
                                     fireball->getId() - DataBlockObjectIdFirst);
}

IMPLEMENT_CO_NETOBJECT_V1(FireballAtmosphere);

ConsoleDocClass( FireballAtmosphere,
   "@brief Tribes 2's falling fireballs, as Firestorm has them.\n\n@internal" );

/// The defaults the constructor at 0x0069b070 sets.
FireballAtmosphere::FireballAtmosphere()
   : mDataBlock(NULL),
     mElapsed(0.0f),
     mDropRadius(600.0f),
     mDropsPerMinute(3.0f),
     mMinDropAngle(0.0f),
     mMaxDropAngle(30.0f),
     mStartVelocity(20.0f),
     mDropHeight(500.0f),
     mDropDir(0.5f, 0.5f, -0.5f)
{
   // HH: Modified for Tribes 2 compatibility. A retail server scopes it as it
   // does any other ghost, so it reaches a joining client after the
   // always-scoped objects, in an ordinary ghost update; its bounds cover the
   // whole world, so every camera scopes it.
   mNetFlags.set(Ghostable);
}

void FireballAtmosphere::initPersistFields()
{
   addField("dropRadius",     TypeF32,     Offset(mDropRadius,     FireballAtmosphere));
   addField("dropsPerMinute", TypeF32,     Offset(mDropsPerMinute, FireballAtmosphere));
   addField("minDropAngle",   TypeF32,     Offset(mMinDropAngle,   FireballAtmosphere));
   addField("maxDropAngle",   TypeF32,     Offset(mMaxDropAngle,   FireballAtmosphere));
   addField("startVelocity",  TypeF32,     Offset(mStartVelocity,  FireballAtmosphere));
   addField("dropHeight",     TypeF32,     Offset(mDropHeight,     FireballAtmosphere));
   addField("dropDir",        TypePoint3F, Offset(mDropDir,        FireballAtmosphere));

   Parent::initPersistFields();
}

/// 0x0069b1b0: the drops fall wherever the camera is, so the object is
/// everywhere.
bool FireballAtmosphere::onAdd()
{
   if(!Parent::onAdd())
      return false;

   // HH: Added for Tribes 2 compatibility. Retail caps its debris at the
   // start velocity (0x0069b1d8), on the datablock itself, so a server sends
   // Firestorm's fireball debris with a terminal velocity of 300.
   if(isServerObject() && mDataBlock && mDataBlock->fireball)
      mDataBlock->fireball->terminalVelocity = mStartVelocity;

   mDropDir.normalizeSafe();

   mObjBox.set(Point3F(-1e6f, -1e6f, -1e6f), Point3F(1e6f, 1e6f, 1e6f));
   resetWorldBox();
   addToScene();
   return true;
}

void FireballAtmosphere::onRemove()
{
   removeFromScene();
   Parent::onRemove();
}

/// 0x0069b270.
bool FireballAtmosphere::onNewDataBlock(GameBaseData *dptr, bool reload)
{
   mDataBlock = dynamic_cast<FireballAtmosphereData *>(dptr);
   if(!mDataBlock || !Parent::onNewDataBlock(dptr, reload))
      return false;

   scriptOnNewDataBlock();
   return true;
}

/// 0x0069b6c0: behind the initial flag, the nine floats packUpdate
/// (0x0069b5a0) writes -- maxDropAngle before minDropAngle.
bool FireballAtmosphere::unpackUpdate(BitStream *stream, bool isInitial)
{
   if(!Parent::unpackUpdate(stream, isInitial))
      return false;

   const Vector<U32> &words = T2Layout::lastWords();
   if(words.size() < 9)
      return true;

   F32 values[9];
   dMemcpy(values, words.address(), sizeof(values));

   mDropRadius     = values[0];
   mDropsPerMinute = values[1];
   mMaxDropAngle   = values[2];
   mMinDropAngle   = values[3];
   mStartVelocity  = values[4];
   mDropHeight     = values[5];
   mDropDir.set(values[6], values[7], values[8]);
   mDropDir.normalizeSafe();

   return true;
}

// HH: Added for Tribes 2 compatibility. FireballAtmosphere::packUpdate
// (0x0069b5a0): behind a flag set on the initial body, the nine floats, in the
// order unpackUpdate reads them back. Every client throws its own fireballs
// from these. Without them a retail client kept its constructor's defaults
// (0x0069b070): 20 m/s instead of Firestorm's 300, three drops a minute
// instead of ten, from 500 m instead of 1000, within 30 degrees of
// (0.5, 0.5, -0.5) instead of 10 degrees of the mission's dropDir.
void FireballAtmosphere::getT2Body(T2Layout::Body *body, bool isInitial,
                                   U32 mask, NetConnection *conn) const
{
   Parent::getT2Body(body, isInitial, mask, conn);

   // GameBase's part of the body has no transform for this class.
   body->hasPosition = false;
   body->hasRotation = false;
   body->hasScale = false;

   if(!isInitial)
      return;

   const F32 values[9] =
   {
      mDropRadius, mDropsPerMinute, mMaxDropAngle, mMinDropAngle,
      mStartVelocity, mDropHeight, mDropDir.x, mDropDir.y, mDropDir.z
   };
   for(U32 i = 0; i < 9; i++)
   {
      U32 word;
      dMemcpy(&word, &values[i], sizeof(word));
      T2Layout::publishBodyWord(word);
   }
}

/// 0x0069b320: one drop each 60 / dropsPerMinute seconds, never more than one
/// a frame.
void FireballAtmosphere::advanceTime(F32 dt)
{
   Parent::advanceTime(dt);

   if(!isClientObject() || mDropsPerMinute <= 0.0f)
      return;

   mElapsed += dt;
   const F32 period = 60.0f / mDropsPerMinute;
   if(mElapsed > period)
   {
      mElapsed -= period;
      dropFireball();
   }
}

/// 0x0069b380: a fireball heading down within the drop angles of dropDir,
/// aimed to cross z = 0 somewhere between a tenth of dropRadius and all of it
/// from the camera, and started back along its path at dropHeight.
void FireballAtmosphere::dropFireball()
{
   if(!mDataBlock || !mDataBlock->fireball)
      return;

   GameConnection *conn = GameConnection::getConnectionToServer();
   MatrixF camera;
   if(!conn || !conn->getControlCameraTransform(0.0f, &camera))
      return;

   Point3F velocity = MathUtils::randomDir(mDropDir, mMinDropAngle, mMaxDropAngle);
   velocity *= mStartVelocity;
   if(velocity.z >= 0.0f)
      return;

   Point3F across = MathUtils::randomDir(Point3F(0.0f, 0.0f, -1.0f), 90.0f, 90.0f);
   across *= mDropRadius * (gRandGen.randF() * 0.9f + 0.1f);

   Point3F position = camera.getPosition() + across;
   position.z = 0.0f;
   position += velocity * (mDropHeight / velocity.z);

   // Debris::onAdd scales the velocity to the datablock's; retail makes that
   // this object's start velocity.
   mDataBlock->fireball->velocity = mStartVelocity;

   Debris *debris = new Debris;
   debris->setDataBlock(mDataBlock->fireball);
   debris->init(position, velocity);
   if(!debris->registerObject())
      delete debris;
}
