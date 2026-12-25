#include "platform/platform.h"
#include "T3D/gameBase/targetManagerT2.h"

#include "console/console.h"
#include "console/simBase.h"
#include "console/simDatablock.h"
#include "core/strings/stringFunctions.h"
#include "T3D/gameBase/gameBase.h"
#include "T3D/gameBase/gameConnection.h"
#include "T3D/shapeBase.h"
#include "sfx/sfxDescription.h"
#include "console/consoleTypes.h"
#include "math/mathUtils.h"
#include "scene/sceneContainer.h"
#include "T3D/gameBase/dataBlocksT2.h"

TargetManagerT2::TargetManagerT2()
{
   reset();
}

TargetManagerT2 *TargetManagerT2::server()
{
   // Retail builds its manager once at startup (0x66fcb0) and keeps it for
   // the life of the process.  Never destroyed: its handles would outlive
   // the string table and the objects they point at.
   static TargetManagerT2 *sServer = new TargetManagerT2;
   return sServer;
}

void TargetManagerT2::clearTarget(Target &target)
{
   target.name     = NetStringHandle();
   target.skin     = NetStringHandle();
   target.prefSkin = NetStringHandle();
   target.voice    = NetStringHandle();
   target.type     = NetStringHandle();
   target.voicePitch  = 1.0f;
   target.sensorGroup = 0;
   target.allocated   = false;
   target.object      = NULL;
   target.dataBlock   = NULL;
   target.alwaysVisMask = 0;
   target.neverVisMask  = 0;
   target.friendlyMask  = 0;
   target.sensedMask    = 0;
   target.jamFlags      = 0;
   target.renderMask    = 0;
   target.sensorData    = NULL;
}

void TargetManagerT2::reset()
{
   // 0x66c4a0.
   for(U32 i = 0; i < BlockWords; i++)
      mBlock[i] = 0;
   freeCount() = MaxTargets;
   for(U32 i = 0; i < MaxTargets; i++)
      clearTarget(mTargets[i]);

   // The team targets take the first word whole, so allocation starts at
   // 32, yet they stay unallocated: the validator lets them be read.
   freeCount() -= TeamTargets;
   allocMask(0) = 0xffffffff;

   for(U32 i = 0; i < SensorGroups; i++)
   {
      mTargets[i].sensorGroup = i;
      groupMask(BlockFriendly, i)  = 1u << i;
      groupMask(BlockAlwaysVis, i) = 1u << i;
      groupMask(BlockListen, i)    = 1u << i;
      groupMask(BlockNeverVis, i)  = 0;
   }
}

void TargetManagerT2::resetTargets()
{
   // 0x66d830.  Retail first sends each client connection the event that
   // clears its copy of the targets (0x66d610); that is V34e.  Each object
   // then loses its target as setTargetInfo(NULL) has it (0x5e37e0), so an
   // object outliving the reset is not left naming an id reused later.
   broadcastReset();
   for(U32 i = 0; i < MaxTargets; i++)
      if(GameBase *obj = mTargets[i].object)
         obj->mTarget = -1;

   reset();
}

void TargetManagerT2::takeGroupMasks(Target &target, S32 group) const
{
   // 0x66d070 and 0x66dcc0: each mask is read at its table + group * 4.
   // allocTarget never checks the group, so one outside 0..31 reads the
   // neighbouring table, as it does here.  Past the run retail reads the
   // per-group records below it or target 0 above it; those are not
   // modelled and read as 0.
   const auto read = [&](S32 table) -> U32
   {
      const S64 index = (S64)table + group;
      return index >= 0 && index < BlockWords ? mBlock[index] : 0;
   };
   target.alwaysVisMask = read(BlockAlwaysVis);
   target.neverVisMask  = read(BlockNeverVis);
   target.friendlyMask  = read(BlockFriendly);
}

S32 TargetManagerT2::allocTarget(const NetStringHandle &name,
                                 const NetStringHandle &skin,
                                 const NetStringHandle &voice,
                                 const NetStringHandle &type,
                                 S32 sensorGroup, S32 dataBlockId,
                                 F32 voicePitch,
                                 const NetStringHandle &prefSkin)
{
   // 0x66ceb0.
   if(freeCount() == 0)
      return -1;

   S32 id = -1;
   for(U32 word = 0; word < MaskWords && id == -1; word++)
   {
      if(allocMask(word) == 0xffffffff)
         continue;
      for(U32 bit = 0; bit < 32; bit++)
         if(!(allocMask(word) & (1u << bit)))
         {
            id = word * 32 + bit;
            allocMask(word) |= 1u << bit;
            break;
         }
   }
   freeCount()--;

   Target &target = mTargets[id];
   target.allocated   = true;
   target.name        = name;
   target.skin        = skin;
   target.voice       = voice;
   target.type        = type;
   target.prefSkin    = prefSkin;
   target.sensorGroup = sensorGroup;
   target.voicePitch  = voicePitch;
   takeGroupMasks(target, sensorGroup);

   ShapeBaseData *data = NULL;
   if(dataBlockId != -1 && dataBlockId != -2)
      Sim::findObject(dataBlockId, data);
   target.dataBlock = data;

   broadcastInfo(id, FieldAll);
   return id;
}

void TargetManagerT2::freeTarget(S32 id)
{
   // 0x66d390.  The object loses its target as GameBase::setTargetInfo(NULL)
   // has it (0x5e37e0); any other object still naming the id keeps it.
   Target &target = mTargets[id];
   if(GameBase *obj = target.object)
      obj->mTarget = -1;

   broadcastFree(id);
   clearTarget(target);

   const U32 bit = 1u << (id & 31);
   if(allocMask(id >> 5) & bit)
   {
      allocMask(id >> 5) &= ~bit;
      freeCount()++;
   }
}

void TargetManagerT2::setSensorGroup(S32 id, S32 group)
{
   // 0x66dcc0.
   Target &target = mTargets[id];
   if(target.sensorGroup == group)
      return;

   target.sensorGroup = group;
   takeGroupMasks(target, group);
   broadcastInfo(id, FieldSensorGroup);
}

void TargetManagerT2::setName(S32 id, const NetStringHandle &name)
{
   // 0x66ea90 and 0x66d9a0.
   Target &target = mTargets[id];
   if(target.name == name)
      return;

   target.name = name;
   broadcastInfo(id, FieldName);
}

void TargetManagerT2::setSkin(S32 id, const NetStringHandle &skin)
{
   // 0x66ec30 and 0x66da70.
   Target &target = mTargets[id];
   if(target.skin == skin)
      return;

   target.skin = skin;
   broadcastInfo(id, FieldSkin);
}

void TargetManagerT2::setRenderMask(S32 id, U32 mask)
{
   // 0x66fb00 and 0x66ddf0.  Retail sends it even when nothing changed.
   mTargets[id].renderMask = mask & 0x1ff;
   broadcastInfo(id, FieldRenderMask);
}

void TargetManagerT2::setDataBlock(S32 id, ShapeBaseData *data)
{
   // 0x66de40.  Retail sends it even when the datablock is already set.
   mTargets[id].dataBlock = data;
   broadcastInfo(id, FieldDataBlock);
}

void TargetManagerT2::sendTargetsTo(GameConnection *conn)
{
   // 0x66e3a0 and 0x66ccc0.  Nothing is sent to a connection not yet told
   // about targets, and the scripts ask for it once its data blocks are in.
   if(!conn->isEstablished() || !conn->getReceivedDataBlocks())
      return;

   for(S32 id = 0; id < MaxTargets; id++)
      if(allocMask(id >> 5) & (1u << (id & 31)))
         conn->sendTargetInfo(id, FieldAll);
}

void TargetManagerT2::broadcastInfo(S32 id, U32 fields)
{
   SimGroup *clients = Sim::getClientGroup();
   for(S32 i = 0; i < clients->size(); i++)
      if(GameConnection *conn = dynamic_cast<GameConnection *>((*clients)[i]))
         if(conn->isEstablished() && conn->getReceivedDataBlocks())
            conn->sendTargetInfo(id, fields);
}

void TargetManagerT2::broadcastFree(S32 id)
{
   SimGroup *clients = Sim::getClientGroup();
   for(S32 i = 0; i < clients->size(); i++)
      if(GameConnection *conn = dynamic_cast<GameConnection *>((*clients)[i]))
         conn->sendTargetFree(id);
}

void TargetManagerT2::broadcastReset()
{
   SimGroup *clients = Sim::getClientGroup();
   for(S32 i = 0; i < clients->size(); i++)
      if(GameConnection *conn = dynamic_cast<GameConnection *>((*clients)[i]))
         if(conn->isEstablished() && conn->getReceivedDataBlocks())
            conn->sendResetTargets(false);
}

void TargetManagerT2::setTargetObject(S32 id, GameBase *obj)
{
   // 0x66d910.
   mTargets[id].object = obj;
}

void TargetManagerT2::setGroupMask(GroupMask which, S32 group, U32 mask)
{
   // 0x66df80, then 0x66e020, 0x66e060 or 0x66e0a0: every target in the
   // group takes the new mask, team targets too, and so does each one
   // allocated into it later.
   static const S32 tables[] = { BlockAlwaysVis, BlockNeverVis, BlockFriendly };
   for(U32 id = 0; id < MaxTargets; id++)
   {
      Target &target = mTargets[id];
      if(!(allocMask(id >> 5) & (1u << (id & 31))) || target.sensorGroup != group)
         continue;
      if(which == GroupAlwaysVis)
         target.alwaysVisMask = mask;
      else if(which == GroupNeverVis)
         target.neverVisMask = mask;
      else
         target.friendlyMask = mask;
   }
   groupMask(tables[which], group) = mask;
}

void TargetManagerT2::setGroupColours(S32 group, U32 mask, const ColorI &colour)
{
   // 0x66f950, with 0x66ca50 telling the connections. Only the viewer group's
   // own connections are sent its row, and a connection that joins later is
   // sent it with its group.
   for(U32 i = 0; i < SensorGroups; i++)
      if(mask & (1u << i))
         mColours[group][i] = colour;

   SimGroup *clients = Sim::getClientGroup();
   for(S32 i = 0; i < clients->size(); i++)
      if(GameConnection *conn = dynamic_cast<GameConnection *>((*clients)[i]))
         if(conn->getSensorGroup() == group)
            conn->sendSensorGroupColours(group, mask, mColours[group]);
}

//----------------------------------------------------------------------------

// HH: Added for Tribes 2 compatibility. The SensorData a target senses with,
// given to it by setTargetSensorData. These are the stock script's fields with
// retail's defaults (0x66a180). Pings are read but not yet acted on.
class SensorData : public DataBlockT2
{
   typedef DataBlockT2 Parent;

public:
   DECLARE_CONOBJECT(SensorData);

   bool detects;
   bool detectsUsingLOS;
   bool detectsPassiveJammed;
   bool detectsActiveJammed;
   bool detectsCloaked;
   bool detectionPings;
   bool detectsFOVOnly;
   F32  detectMinVelocity;
   F32  detectRadius;
   F32  detectFOV;
   bool jams;
   bool jamsOnlyGroup;
   bool jamsUsingLOS;
   F32  jamRadius;
   F32  detectFOVPercent;
   bool useObjectFOV;

   SensorData();
   static void initPersistFields();
};

IMPLEMENT_CO_DATABLOCK_V1(SensorData);

ConsoleDocClass( SensorData,
   "@brief A Tribes 2 sensor, which a target senses with.\n\n@internal" );

SensorData::SensorData()
   : detects(true),
     detectsUsingLOS(true),
     detectsPassiveJammed(false),
     detectsActiveJammed(false),
     detectsCloaked(false),
     detectionPings(true),
     detectsFOVOnly(false),
     detectMinVelocity(0.0f),
     detectRadius(250.0f),
     detectFOV(90.0f),
     jams(false),
     jamsOnlyGroup(false),
     jamsUsingLOS(false),
     jamRadius(0.0f),
     detectFOVPercent(0.0f),
     useObjectFOV(false)
{
}

void SensorData::initPersistFields()
{
   Parent::initPersistFields();

   addField("detects",             TypeBool, Offset(detects, SensorData));
   addField("detectsUsingLOS",     TypeBool, Offset(detectsUsingLOS, SensorData));
   addField("detectsPassiveJammed", TypeBool, Offset(detectsPassiveJammed, SensorData));
   addField("detectsActiveJammed", TypeBool, Offset(detectsActiveJammed, SensorData));
   addField("detectsCloaked",      TypeBool, Offset(detectsCloaked, SensorData));
   addField("detectionPings",      TypeBool, Offset(detectionPings, SensorData));
   addField("detectsFOVOnly",      TypeBool, Offset(detectsFOVOnly, SensorData));
   addField("detectMinVelocity",   TypeF32,  Offset(detectMinVelocity, SensorData));
   addField("detectRadius",        TypeF32,  Offset(detectRadius, SensorData));
   addField("detectFOV",           TypeF32,  Offset(detectFOV, SensorData));
   addField("jams",                TypeBool, Offset(jams, SensorData));
   addField("jamsOnlyGroup",       TypeBool, Offset(jamsOnlyGroup, SensorData));
   addField("jamsUsingLOS",        TypeBool, Offset(jamsUsingLOS, SensorData));
   addField("jamRadius",           TypeF32,  Offset(jamRadius, SensorData));
   addField("detectFOVPercent",    TypeF32,  Offset(detectFOVPercent, SensorData));
   addField("useObjectFOV",        TypeBool, Offset(useObjectFOV, SensorData));
}

//----------------------------------------------------------------------------

// HH: Added for Tribes 2 compatibility. Where retail's sensor pass measures a
// target from (0x00672068): a player's eye, anything else the middle of its
// world box.
static Point3F sensorCentre(GameBase *obj)
{
   if(obj->getTypeMask() & PlayerObjectType)
   {
      MatrixF eye;
      static_cast<ShapeBase *>(obj)->getEyeTransform(&eye);
      return eye.getPosition();
   }
   return obj->getWorldBox().getCenter();
}

/// HH: Added for Tribes 2 compatibility. The jamming half of retail's sensor
/// pass (0x00671ef0). For each target it walks every other allocated target
/// whose SensorData jams, in index order:
///  - a target whose own sensor jams is actively jammed;
///  - only a shape that is enabled jams;
///  - the jammer reaches it within jamRadius, and with a clear line from
///    centre to centre when jamsUsingLOS (terrain, interiors and shapes stop
///    it; the two objects and the target's mount are left out, 0x006729b0);
///  - a jammer of its own group actively jams it; another group's jammer
///    jams it, and actively jams it unless jamsOnlyGroup (0x00672a5b).
/// A jammed shape that is cloaked is told to uncloak (0x00672bf7).
void TargetManagerT2::updateJamming(S32 t)
{
   const U32 losMask = TerrainObjectType | InteriorObjectType |
                       ShapeBaseObjectType;

   {
      Target &target = mTargets[t];
      target.jamFlags &= ~(JamActive | JamJammed);
      if(!target.allocated || !target.object)
         return;

      GameBase *targetObj = target.object;
      const Point3F at = sensorCentre(targetObj);
      bool active = false;
      bool jammed = false;

      for(S32 o = 0; o < MaxTargets; o++)
      {
         const Target &jammer = mTargets[o];
         if(!jammer.allocated || !jammer.object)
            continue;
         const SensorData *sensor =
            dynamic_cast<const SensorData *>(jammer.sensorData.getObject());
         if(!sensor)
            continue;

         if(o == t)
         {
            if(sensor->jams)
               active = true;
            continue;
         }

         ShapeBase *jammerShape = dynamic_cast<ShapeBase *>(
            (GameBase *)jammer.object);
         if(!jammerShape ||
            jammerShape->getDamageState() != ShapeBase::Enabled)
            continue;
         if(!sensor->jams)
            continue;
         if(active && jammed)
            continue;

         const bool sameGroup = jammer.sensorGroup == target.sensorGroup;
         if(sameGroup && active)
            continue;
         if(!sameGroup && jammed && sensor->jamsOnlyGroup)
            continue;

         const Point3F from = sensorCentre(jammerShape);
         if((at - from).lenSquared() > sensor->jamRadius * sensor->jamRadius)
            continue;

         if(sensor->jamsUsingLOS)
         {
            SceneObject *mount = (targetObj->getTypeMask() & ShapeBaseObjectType)
                                 ? targetObj->getObjectMount() : NULL;
            targetObj->disableCollision();
            jammerShape->disableCollision();
            if(mount)
               mount->disableCollision();
            RayInfo ray;
            const bool blocked =
               gServerContainer.castRay(from, at, losMask, &ray);
            targetObj->enableCollision();
            jammerShape->enableCollision();
            if(mount)
               mount->enableCollision();
            if(blocked)
               continue;
         }

         if(sameGroup)
            active = true;
         else
         {
            active = !sensor->jamsOnlyGroup;
            jammed = true;
         }
      }

      if(active)
         target.jamFlags |= JamActive;
      if(jammed)
      {
         target.jamFlags |= JamJammed;
         if(ShapeBase *shape = dynamic_cast<ShapeBase *>(targetObj))
            shape->forceUncloak("jammed");
      }
   }
}

/// HH: Added for Tribes 2 compatibility. Which of retail's four detection
/// lists a sensor adds a target's group to (0x0067236f): one that detects
/// active jamming, else one that detects cloaking, else one that detects
/// passive jamming, else a plain one.
enum SensorKind { SenseActive = 1, SenseCloaked = 2, SensePassive = 4,
                  SensePlain = 8 };

static U32 sensorKind(const SensorData *sensor)
{
   if(sensor->detectsActiveJammed)
      return SenseActive;
   if(sensor->detectsCloaked)
      return SenseCloaked;
   if(sensor->detectsPassiveJammed)
      return SensePassive;
   return SensePlain;
}

/// HH: Added for Tribes 2 compatibility. Which lists count for a target
/// (0x00672b02): an actively jammed one only shows to the first, a cloaked
/// one to the first two, a passively jammed one to the first three, and
/// anything else to all four.
static U32 kindsThatSee(const TargetManagerT2::Target &target)
{
   if(target.jamFlags & TargetManagerT2::JamActive)
      return SenseActive;
   ShapeBase *shape = dynamic_cast<ShapeBase *>((GameBase *)target.object);
   if(shape && shape->getCloakedState())
      return SenseActive | SenseCloaked;
   if(shape && shape->isPassiveJammed())
      return SenseActive | SenseCloaked | SensePassive;
   return SenseActive | SenseCloaked | SensePassive | SensePlain;
}

// HH: Added for Tribes 2 compatibility. Retail runs its sensor pass once a
// tick, before the objects tick (0x006023aa, in the server process list's
// advance), and each pass covers only part of the targets (0x00671ef0): it
// goes on from the target after the last one it reached, and stops once it
// has done allocated / 32 + 1 targets that have objects, or has been round
// all of them. Each target is so refreshed about once every 32 ticks.
void TargetManagerT2::updateSensors()
{
   const U32 allocated = MaxTargets - freeCount();
   const U32 perPass = (allocated >> 5) + 1;
   const U32 start = mBlock[BlockCursor];
   U32 last = start;
   U32 done = 0;
   for(U32 i = start + 1; i - start < U32(MaxTargets) && done < perPass; i++)
   {
      const S32 t = S32(i & (MaxTargets - 1));
      if(!mTargets[t].allocated || !mTargets[t].object)
         continue;

      updateJamming(t);
      updateSensing(t);
      last = i;
      done++;
   }
   mBlock[BlockCursor] = last;
}

// HH: Added for Tribes 2 compatibility. Which sensor groups sense one target,
// as retail's sensor pass works it out (0x00671ef0). Every other allocated
// target with a SensorData that detects, on a shape that is enabled, may
// detect it; each sensor adds its group to one of four lists by the kind of
// sensor it is (sensorKind), and the lists that count for the target make its
// mask (kindsThatSee). A sensor sees the target when:
//  - the target's always- or never-visible masks don't already name the
//    sensor's group (0x0067228f);
//  - its list doesn't already hold the group with the same ping state
//    (0x006723b4);
//  - the two aren't in the same place, and it is within detectRadius
//    (0x00672405, 0x00672486);
//  - it moves at least detectMinVelocity, when that is set (0x00672496);
//  - with detectsFOVOnly, it lies within the sensor's field of view: the
//    sensor shape's camera fov when useObjectFOV, and then, with
//    detectFOVPercent, its world sphere fills at least that percentage of
//    the view's half-height; otherwise within detectFOV (0x006724f5);
//  - with detectsUsingLOS, the line from centre to centre is clear of
//    terrain, interiors and shapes, the two and the target's mount left out
//    (0x006727bd).
// A sensor with detectionPings pings what it sees unless the target's group
// is friendly to it (0x006728a6); the ping goes on the target's flags.
void TargetManagerT2::updateSensing(S32 t)
{
   const U32 losMask = TerrainObjectType | InteriorObjectType |
                       ShapeBaseObjectType;

   Target &target = mTargets[t];
   target.sensedMask = 0;
   target.jamFlags &= ~JamPinged;
   if(!target.allocated || !target.object)
      return;

   GameBase *targetObj = target.object;
   const Point3F at = sensorCentre(targetObj);
   U32 lists[4] = { 0, 0, 0, 0 };
   bool pinged = false;

   for(S32 o = 0; o < MaxTargets; o++)
   {
      const Target &observer = mTargets[o];
      if(o == t || !observer.allocated || !observer.object)
         continue;

      const SensorData *sensor =
         dynamic_cast<const SensorData *>(observer.sensorData.getObject());
      if(!sensor)
         continue;

      ShapeBase *shape = dynamic_cast<ShapeBase *>((GameBase *)observer.object);
      if(!shape || shape->getDamageState() != ShapeBase::Enabled)
         continue;

      const U32 bit = 1u << (U32(observer.sensorGroup) & 31);
      if((target.alwaysVisMask | target.neverVisMask) & bit)
         continue;
      if(!sensor->detects)
         continue;

      const U32 kind = sensorKind(sensor);
      U32 &list = lists[kind == SenseActive ? 0 : kind == SenseCloaked ? 1 :
                        kind == SensePassive ? 2 : 3];
      if((list & bit) && pinged == sensor->detectionPings)
         continue;

      const Point3F eye = sensorCentre(shape);
      VectorF delta = at - eye;
      if(delta.x * delta.x <= 0.0001f && delta.y * delta.y <= 0.0001f &&
         delta.z * delta.z <= 0.0001f)
         continue;

      const F32 distSq = delta.lenSquared();
      if(distSq > sensor->detectRadius * sensor->detectRadius)
         continue;

      if(sensor->detectMinVelocity != 0.0f &&
         targetObj->getVelocity().lenSquared() <
            sensor->detectMinVelocity * sensor->detectMinVelocity)
         continue;

      if(sensor->detectsFOVOnly)
      {
         MatrixF eyeMat;
         shape->getEyeTransform(&eyeMat);
         VectorF forward;
         eyeMat.getColumn(1, &forward);

         VectorF dir = delta;
         dir.normalizeSafe();
         const F32 cosAngle = mClampF(mDot(dir, forward), -1.0f, 1.0f);

         if(sensor->useObjectFOV)
         {
            const F32 half = mDegToRad(shape->getCameraFov()) * 0.5f;
            if(cosAngle < mCos(half))
               continue;
            if(sensor->detectFOVPercent != 0.0f)
            {
               const F32 dist = mSqrt(distSq);
               const F32 share = targetObj->getWorldSphere().radius /
                                 (dist * mTan(half)) * 100.0f;
               if(share < sensor->detectFOVPercent)
                  continue;
            }
         }
         else if(cosAngle < mCos(mDegToRad(sensor->detectFOV) * 0.5f))
            continue;
      }

      if(sensor->detectsUsingLOS)
      {
         SceneObject *mount = (targetObj->getTypeMask() & ShapeBaseObjectType)
                              ? targetObj->getObjectMount() : NULL;
         targetObj->disableCollision();
         shape->disableCollision();
         if(mount)
            mount->disableCollision();
         RayInfo ray;
         const bool blocked = gServerContainer.castRay(eye, at, losMask, &ray);
         targetObj->enableCollision();
         shape->enableCollision();
         if(mount)
            mount->enableCollision();
         if(blocked)
            continue;
      }

      list |= bit;
      if(sensor->detectionPings &&
         !(observer.friendlyMask & (1u << (U32(target.sensorGroup) & 31))))
         pinged = true;
   }

   const U32 kinds = kindsThatSee(target);
   if(kinds & SenseActive)  target.sensedMask |= lists[0];
   if(kinds & SenseCloaked) target.sensedMask |= lists[1];
   if(kinds & SensePassive) target.sensedMask |= lists[2];
   if(kinds & SensePlain)   target.sensedMask |= lists[3];
   if(pinged)
      target.jamFlags |= JamPinged;
}

bool TargetManagerT2::isTargetVisible(S32 id, S32 group) const
{
   // 0x66e130.  Past what a group is never shown, it sees a target that is
   // always visible to it, or one its sensors reach (updateSensors).
   const Target &target = mTargets[id];
   const U32 bit = 1u << group;
   if(target.neverVisMask & bit)
      return false;
   return ((target.alwaysVisMask | target.sensedMask) & bit) != 0;
}

bool TargetManagerT2::isTargetFriendly(S32 id, S32 group) const
{
   // 0x66e100.
   return (mTargets[id].friendlyMask & (1u << group)) != 0;
}

//----------------------------------------------------------------------------

// Defined here, beside the manager they keep in step with.

S32 GameBase::getTarget() const
{
   return mTarget;
}

void GameBase::setTarget(S32 target)
{
   // 0x5e2fa0.  Only targets past the team ones learn their object.
   if(mTarget == target)
      return;

   mTarget = target;
   if(mTarget >= TargetManagerT2::TeamTargets)
      TargetManagerT2::server()->setTargetObject(mTarget, this);
}

//----------------------------------------------------------------------------

namespace
{

/// The checks every per-target function makes first (0x66e180). A getter
/// passes mutate false; even a getter fails on an unallocated target past
/// the team ones.
S32 validateTarget(S32 id, const char *fn, bool mutate)
{
   if(id < 0 || id >= TargetManagerT2::MaxTargets)
   {
      Con::errorf("TargetManager::%s: invalid target index [%d]", fn, id);
      return -1;
   }
   if(mutate && id < TargetManagerT2::TeamTargets)
   {
      Con::errorf("TargetManager::%s: cannot change attribute on team target [%d]", fn, id);
      return -1;
   }
   if(!TargetManagerT2::server()->getTarget(id).allocated &&
      id >= TargetManagerT2::TeamTargets)
   {
      Con::errorf("TargetManager::%s: cannot change attribute on unallocated target [%d]", fn, id);
      return -1;
   }
   return id;
}

S32 validateSensorGroup(S32 group, const char *fn)
{
   // 0x66e220.
   if(group < 0 || group >= TargetManagerT2::SensorGroups)
   {
      Con::errorf("TargetManager::%s: invalid sensor group [%d]", fn, group);
      return -1;
   }
   return group;
}

/// A tagged string names its entry after the tag byte; retail reads any
/// other non-empty string as an entry number too.
NetStringHandle tagArg(const char *arg)
{
   U32 index = 0;
   if(arg[0] == StringTagPrefixByte)
      index = dAtoi(arg + 1);
   else if(arg[0])
      index = dAtoi(arg);
   return NetStringHandle(index);
}

}

ConsoleFunction(allocTarget, S32, 8, 9,
   "allocTarget(nameTag, skinTag, voiceTag, typeTag, sensorGroup, dataBlockId, voicePitch, [prefskin])")
{
   // 0x66e3f0.
   NetStringHandle name  = tagArg(argv[1]);
   NetStringHandle skin  = tagArg(argv[2]);
   NetStringHandle voice = tagArg(argv[3]);
   NetStringHandle type  = tagArg(argv[4]);
   const S32 sensorGroup = dAtoi(argv[5]);

   // Anything that is not a datablock is no datablock at all.
   S32 dataBlockId = -1;
   SimDataBlock *data = NULL;
   if(Sim::findObject(dAtoi(argv[6]), data))
      dataBlockId = data->getId();

   F32 voicePitch = dAtof(argv[7]);
   if(voicePitch < 0.5f || voicePitch > 2.0f)
      voicePitch = 1.0f;

   NetStringHandle prefSkin;
   if(argc == 9)
      prefSkin = tagArg(argv[8]);

   return TargetManagerT2::server()->allocTarget(name, skin, voice, type,
      sensorGroup, dataBlockId, voicePitch, prefSkin);
}

ConsoleFunction(freeTarget, void, 2, 2, "freeTarget(targetId)")
{
   // 0x66e960.
   const S32 id = validateTarget(dAtoi(argv[1]), "cFreeTarget", true);
   if(id == -1)
      return;
   TargetManagerT2::server()->freeTarget(id);
}

ConsoleFunction(resetTargets, void, 1, 1, "resetTargets()")
{
   // 0x66e2c0.  The scripts' resetTargetManager, at every mission load and
   // when the server goes down.
   TargetManagerT2::server()->resetTargets();
}

// HH: Added for Tribes 2 compatibility. isTargetVisible (0x0066f6b0): whether
// a sensor group sees a target, which ai.cs asks of cloaked players.
ConsoleFunction(isTargetVisible, bool, 3, 3, "isTargetVisible(target, sensorGroup)")
{
   const S32 id = validateTarget(dAtoi(argv[1]), "cIsTargetVisible", false);
   if(id == -1)
      return false;
   const S32 group = validateSensorGroup(dAtoi(argv[2]), "cIsTargetVisible");
   if(group == -1)
      return false;
   return TargetManagerT2::server()->isTargetVisible(id, group);
}

ConsoleFunction(getTargetSensorGroup, S32, 2, 2, "getTargetSensorGroup(targetId)")
{
   // 0x66f0a0.
   const S32 id = validateTarget(dAtoi(argv[1]), "cGetTargetSensorGroup", false);
   if(id == -1)
      return -1;
   return TargetManagerT2::server()->getTarget(id).sensorGroup;
}

ConsoleFunction(getTargetGameName, const char*, 2, 2, "getTargetGameName(targetId)")
{
   // The name a task or waypoint is labelled with: the target's name tag and
   // its type tag, as the sensors and the commander map show it.  Empty for
   // a target that is not allocated.
   const S32 id = validateTarget(dAtoi(argv[1]), "cGetTargetGameName", false);
   if(id == -1)
      return "";

   const TargetManagerT2::Target &target = TargetManagerT2::server()->getTarget(id);
   const char *name = target.name.getString();
   const char *type = target.type.getString();

   char *buffer = Con::getReturnBuffer(256);
   buffer[0] = 0;
   if(name && name[0] && type && type[0])
      dSprintf(buffer, 256, "%s %s", name, type);
   else if(name && name[0])
      dSprintf(buffer, 256, "%s", name);
   else if(type && type[0])
      dSprintf(buffer, 256, "%s", type);
   return buffer;
}

ConsoleFunction(setTargetSensorGroup, void, 3, 3, "setTargetSensorGroup(targetId, sensorGroup)")
{
   // 0x66f0e0.
   const S32 id = validateTarget(dAtoi(argv[1]), "cSetTargetSensorGroup", true);
   if(id == -1)
      return;
   const S32 group = validateSensorGroup(dAtoi(argv[2]), "cSetTargetSensorGroup");
   if(group == -1)
      return;
   TargetManagerT2::server()->setSensorGroup(id, group);
}

// The scripts cap a friendly shot's damage with this (StaticShapeData::
// damageObject), so a missing one reads as an enemy and the cap never applies.
ConsoleFunction(isTargetFriendly, bool, 3, 3, "isTargetFriendly(targetId, sensorGroup)")
{
   const S32 id = validateTarget(dAtoi(argv[1]), "cIsTargetFriendly", false);
   if(id == -1)
      return false;
   const S32 group = validateSensorGroup(dAtoi(argv[2]), "cIsTargetFriendly");
   if(group == -1)
      return false;
   return TargetManagerT2::server()->isTargetFriendly(id, group);
}

ConsoleFunction(setTargetSensorData, void, 3, 3, "setTargetSensorData(targetId, sensorData)")
{
   // 0x66f720.  Anything that is not a datablock is no sensor at all.
   const S32 id = dAtoi(argv[1]);
   if(id < 0 || id >= TargetManagerT2::MaxTargets)
      return;
   SimDataBlock *data = NULL;
   Sim::findObject(argv[2], data);
   TargetManagerT2::server()->getTarget(id).sensorData = data;
}

ConsoleFunction(setTargetAlwaysVisMask, void, 3, 3, "setTargetAlwaysVisMask(target, mask)")
{
   // 0x66f290.
   const S32 id = validateTarget(dAtoi(argv[1]), "cSetTargetAlwaysVisMask", false);
   if(id == -1)
      return;
   TargetManagerT2::server()->getTarget(id).alwaysVisMask = dAtoui(argv[2]);
}

ConsoleFunction(setTargetNeverVisMask, void, 3, 3, "setTargetNeverVisMask(target, mask)")
{
   // 0x66f320.
   const S32 id = validateTarget(dAtoi(argv[1]), "cSetTargetNeverVisMask", false);
   if(id == -1)
      return;
   TargetManagerT2::server()->getTarget(id).neverVisMask = dAtoui(argv[2]);
}

ConsoleFunction(setTargetFriendlyMask, void, 3, 3, "setTargetFriendlyMask(target, mask)")
{
   // 0x66f3b0.
   const S32 id = validateTarget(dAtoi(argv[1]), "cSetTargetFriendlyMask", false);
   if(id == -1)
      return;
   TargetManagerT2::server()->getTarget(id).friendlyMask = dAtoui(argv[2]);
}

ConsoleFunction(setSensorGroupAlwaysVisMask, void, 3, 3, "setSensorGroupAlwaysVisMask(sensorGroup, mask)")
{
   // 0x66f440.
   const S32 group = validateSensorGroup(dAtoi(argv[1]), "cSetSensorGroupAlwaysVisMask");
   if(group == -1)
      return;
   TargetManagerT2::server()->setGroupMask(TargetManagerT2::GroupAlwaysVis, group, dAtoui(argv[2]));
}

ConsoleFunction(setSensorGroupFriendlyMask, void, 3, 3, "setSensorGroupFriendlyMask(sensorGroup, mask)")
{
   // 0x66f560.
   const S32 group = validateSensorGroup(dAtoi(argv[1]), "cSetSensorGroupFriendlyMask");
   if(group == -1)
      return;
   TargetManagerT2::server()->setGroupMask(TargetManagerT2::GroupFriendly, group, dAtoui(argv[2]));
}

ConsoleFunction(setSensorGroupColor, void, 4, 4, "setSensorGroupColor(sensorGroup, groupMask, color)")
{
   // 0x66f950.  The colour is "r g b a" as the script gives it. A value it
   // leaves off is 0, and alpha is 255. Retail's value there is not established.
   const S32 group = validateSensorGroup(dAtoi(argv[1]), "cSetSensorGroupColor");
   if(group == -1)
      return;

   S32 r = 0, g = 0, b = 0, a = 255;
   dSscanf(argv[3], "%d %d %d %d", &r, &g, &b, &a);
   TargetManagerT2::server()->setGroupColours(group, dAtoui(argv[2]),
      ColorI((U8)r, (U8)g, (U8)b, (U8)a));
}

ConsoleFunction(setSensorGroupCount, void, 2, 2, "setSensorGroupCount(count)")
{
   // 0x66f210.  Zero up to every group, team zero included, is valid.
   const S32 count = dAtoi(argv[1]);
   if(count < 0 || count > TargetManagerT2::SensorGroups)
   {
      Con::errorf("TargetManager::cSetSensorGroupCount: invalid group count [%d]", count);
      return;
   }
   TargetManagerT2::server()->setGroupCount(count);
}

ConsoleFunction(setTargetName, void, 3, 3, "setTargetName(targetId, nameTag)")
{
   // 0x66ea90.  Team targets are named too; the checks let them be changed.
   const S32 id = validateTarget(dAtoi(argv[1]), "cSetTargetName", false);
   if(id == -1)
      return;
   TargetManagerT2::server()->setName(id, tagArg(argv[2]));
}

ConsoleFunction(setTargetSkin, void, 3, 3, "setTargetSkin(targetId, skinTag)")
{
   // 0x66ec30.
   const S32 id = validateTarget(dAtoi(argv[1]), "cSetTargetSkin", false);
   if(id == -1)
      return;
   TargetManagerT2::server()->setSkin(id, tagArg(argv[2]));
}

ConsoleFunction(getTargetRenderMask, S32, 2, 2, "getTargetRenderMask(targetId)")
{
   // 0x66fab0.
   const S32 id = validateTarget(dAtoi(argv[1]), "cGetTargetRender", false);
   if(id == -1)
      return -1;
   return TargetManagerT2::server()->getTarget(id).renderMask;
}

ConsoleFunction(setTargetRenderMask, void, 3, 3, "setTargetRenderMask(targetId, mask)")
{
   // 0x66fb00.
   const S32 id = validateTarget(dAtoi(argv[1]), "cSetTargetRender", false);
   if(id == -1)
      return;
   TargetManagerT2::server()->setRenderMask(id, dAtoui(argv[2]));
}

ConsoleFunction(setTargetDataBlock, void, 3, 3, "setTargetDataBlock(targetId, dataBlock)")
{
   // 0x66fa40.  Anything that is not a datablock, 0 included, clears it.
   const S32 id = validateTarget(dAtoi(argv[1]), "cSetTargetDataBlock", false);
   if(id == -1)
      return;
   ShapeBaseData *data = NULL;
   Sim::findObject(argv[2], data);
   TargetManagerT2::server()->setDataBlock(id, data);
}

ConsoleFunction(sendTargetsToClient, void, 2, 2, "sendTargetsToClient(client)")
{
   // 0x66e3a0.  The scripts send each client its targets once its data
   // blocks are in.
   GameConnection *conn = NULL;
   if(!Sim::findObject(argv[1], conn))
      return;
   TargetManagerT2::server()->sendTargetsTo(conn);
}

ConsoleFunction(playTargetAudio, bool, 5, 5,
   "playTargetAudio(target, fileTag, desc, update)")
{
   // 0x66fb50, then 0x66c010 for the send. The line is heard from the
   // target's object. A file that is not a tagged string is entry 0, which
   // is refused, so the scripts pass 'name' with its quotes.
   SFXDescription *desc = NULL;
   if(!Sim::findObject(argv[3], desc))
   {
      Con::errorf("Invalid audio description '%s'.", argv[3]);
      return false;
   }

   const S32 id = dAtoi(argv[1]);
   NetStringHandle file = tagArg(argv[2]);
   if(id < 0 || id >= TargetManagerT2::MaxTargets)
   {
      Con::errorf("Failed to send target audio event to clients");
      return false;
   }

   TargetManagerT2::Target &target = TargetManagerT2::server()->getTarget(id);
   if(!target.allocated || target.object.isNull() || !file.isValidString())
   {
      Con::errorf("Failed to send target audio event to clients");
      return false;
   }

   const Point3F position = target.object->getPosition();
   SimGroup *clients = Sim::getClientGroup();
   for(S32 i = 0; i < clients->size(); i++)
      if(GameConnection *conn = dynamic_cast<GameConnection *>((*clients)[i]))
         conn->sendTargetAudio(id, file, desc->getId(), position, dAtob(argv[4]));

   return true;
}

ConsoleFunction(resetClientTargets, void, 3, 3, "resetClientTargets(client, tasksOnly)")
{
   // 0x66e2e0.  tasksOnly asks for the commander's tasks and waypoints, which
   // a client does not keep, so the client clears nothing for it.
   GameConnection *conn = NULL;
   if(!Sim::findObject(argv[1], conn))
      return;
   conn->sendResetTargets(dAtob(argv[2]));
}

ConsoleMethod(GameBase, setTarget, void, 3, 3, "obj.setTarget(targetId)")
{
   // 0x5e3570.  A ghost's target is the server's to say.
   if(object->isGhost())
      return;

   const S32 id = dAtoi(argv[2]);
   if(id < -1 || id >= TargetManagerT2::MaxTargets)
   {
      Con::errorf("GameBase::cSetTargetId: invalid target id [%s]", argv[2]);
      return;
   }
   object->setTarget(id);
}

ConsoleMethod(GameBase, getTarget, S32, 2, 2, "obj.getTarget()")
{
   // 0x5e35d0.
   return object->getTarget();
}

ConsoleMethod(GameConnection, setSensorGroup, void, 3, 3, "conn.setSensorGroup(groupId)")
{
   // 0x5fdc90.  Unchecked: the scripts pass team numbers.  The connection
   // to a server is not one a server can place in a group.
   if(object == GameConnection::getConnectionToServer())
      return;
   object->assignSensorGroup(dAtoi(argv[2]));
}

ConsoleMethod(GameConnection, getSensorGroup, S32, 2, 2, "conn.getSensorGroup()")
{
   // 0x5fdcd0.
   return object->getSensorGroup();
}

ConsoleMethod(GameConnection, getReceivedDataBlocks, bool, 2, 2, "conn.getReceivedDataBlocks()")
{
   return object->getReceivedDataBlocks();
}

ConsoleMethod(GameConnection, setReceivedDataBlocks, void, 3, 3, "conn.setReceivedDataBlocks(received)")
{
   object->setReceivedDataBlocks(dAtob(argv[2]));
}
