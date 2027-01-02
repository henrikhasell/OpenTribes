// HH: Added for Tribes 2 compatibility.
// The events a Tribes 2 server opens a session with.  A client that cannot
// read one cannot read the rest of the packet either, so each takes its own
// bits off the wire even where the port does nothing with them.
#include "platform/platform.h"
#include "core/stream/bitStream.h"
#include "console/consoleTypes.h"
#include "sim/netConnection.h"
#include "T3D/gameBase/gameConnection.h"
#include "T3D/gameBase/t2Layout.h"
#include "T3D/gameBase/targetsT2.h"
#include "T3D/gameBase/targetManagerT2.h"
#include "T3D/shapeBase.h"
#include "T3D/player.h"
#include "core/crc.h"
#include "core/stream/fileStream.h"
#include "ts/tsShape.h"
#include "ts/tsShapeInstance.h"
#include "ts/tsMaterialList.h"
#include "core/volume.h"
#include "T3D/gameBase/dataBlocksT2.h"
#include "sfx/sfxDescription.h"
#include "sfx/sfxProfile.h"
#include "sfx/sfxSource.h"
#include "sfx/sfxSystem.h"

//----------------------------------------------------------------------------

namespace
{
   /// What a client keeps of one target: the strings the server tagged for
   /// it, which TargetInfoEvent sends in this order, its voice's pitch, the
   /// hud images it is drawn with, and whether this client senses it.
   struct ClientTarget
   {
      enum Tag { Name, Skin, PrefSkin, Voice, Type, NumTags };

      NetStringHandle tags[NumTags];
      F32 voicePitch;
      U32 sensorGroup;
      U32 renderMask;
      /// The datablock the server allocated it with, or 0 for none.
      SimObjectId dataBlock;
      bool allocated;
      bool sensed;

      ClientTarget() : voicePitch(1.0f), sensorGroup(0), renderMask(0),
                       dataBlock(0), allocated(false), sensed(false) {}

      /// What a freed target forgets. Whether it is sensed is the server's to
      /// change, and it sends only the changes, so that stays.
      void free()
      {
         const bool wasSensed = sensed;
         *this = ClientTarget();
         sensed = wasSensed;
      }
   };

   enum
   {
      TargetBits = 9,
      NumTargets = 1 << TargetBits,
      GroupBits = 5,
      NumGroups = 1 << GroupBits,
   };

   ClientTarget sClientTargets[NumTargets];

   /// The colour of each target group as each viewer group sees it.
   ColorI sGroupColors[NumGroups][NumGroups];

   U32 sClientSensorGroup = 0;
}

U32 T2Targets::sensorGroup(S32 target)
{
   if (target < 0 || target >= NumTargets)
      return 0;
   return sClientTargets[target].sensorGroup;
}

bool T2Targets::smUsePrefSkins = false;
bool T2Targets::smUse512PlayerSkins = false;

namespace
{
   /// The part of a material name after its directory, which is the part a
   /// reskin matches and replaces.
   String fileOf(const String &name)
   {
      String::SizeType at = 0;
      for (String::SizeType i = 0; i < name.length(); i++)
         if (name[i] == '/' || name[i] == '\\')
            at = i + 1;

      return name.substr(at);
   }

   /// Whether a name starts with this, ignoring case.
   bool startsWith(const String &name, const char *head)
   {
      const String::SizeType len = (String::SizeType)dStrlen(head);
      return name.length() >= len &&
             name.compare(head, len, String::NoCase) == 0;
   }

   /// What the material of a shape wearing this skin is called. Tribes 2's
   /// skinning (0x005e76f0) takes the "base" part of a name holding "base."
   /// and puts the skin's own name there, leaving the directory alone: the
   /// one material of flag.dts goes from skins/base.flag to skins/swolf.flag.
   bool skinnedName(const String &material, const char *skin, String *out)
   {
      const String::SizeType at = material.find("base.");
      if (at == String::NPos)
         return false;

      // Only where it is the whole of the file's first part; a material called
      // database.foo is not a skinned one.
      if (at > 0 && material[at - 1] != '/' && material[at - 1] != '\\')
         return false;

      *out = material.substr(0, at) + skin + material.substr(at + 4);
      return true;
   }

   /// The larger artwork of a skinned material name, which retail builds at
   /// 0x005eff80. Only names under "skins" have one, and each tribe's own
   /// prefix is rewritten before "_512" goes on the end -- the separator moves
   /// for two of them and the stem changes for a third, which is why this is
   /// not a suffix a reskin could bolt on:
   ///
   ///     skins/basebot.lmale  -> skins/a.lrobot_512
   ///     skins/basebbot.lmale -> skins/b.lrobot_512
   ///     skins/base.lbioderm  -> skins/a.lbioderm_512
   ///     skins/baseb.lbioderm -> skins/b.lbioderm_512
   ///     skins/horde.lbioderm -> skins/base.lbioderm_512
   ///     skins/cotp.lmale     -> skins/cotp_lmale_512
   ///     skins/swolf.lmale    -> skins/swolf_lmale_512
   ///     skins/dsword.lmale   -> skins/ds.lmale_512
   ///     skins/beagle.lmale   -> skins/beagle.lmale_512
   ///
   /// Every one of those names is in skins.vl2, and the thirty-five the game
   /// ships are exactly the ones these rules reach. The bot rules keep only
   /// the armour's size letter; the two bioderm rules ask for that word and
   /// nothing else, which is what tells a bioderm from a human of the same
   /// team. Retail tests for "skins/" and the .dts wrote "skins\", so the
   /// separator is turned round first -- the stock formula resolves either way
   /// once it is.
   bool name512(const String &skinned, String *out)
   {
      const String file = fileOf(skinned);
      String dir = skinned.substr(0, skinned.length() - file.length());

      String slashed(dir);
      slashed.replace('\\', '/');
      if (!slashed.equal("skins/", String::NoCase))
         return false;

      String mapped;
      if (startsWith(file, "basebot.") && file.length() > 8)
         mapped = String("a.") + file.substr(8, 1) + "robot";
      else if (startsWith(file, "basebbot.") && file.length() > 9)
         mapped = String("b.") + file.substr(9, 1) + "robot";
      else if (startsWith(file, "base.") && file.length() > 6 &&
               file.substr(6).equal("bioderm", String::NoCase))
         mapped = String("a.") + file.substr(5);
      else if (startsWith(file, "baseb.") && file.length() > 7 &&
               file.substr(7).equal("bioderm", String::NoCase))
         mapped = String("b.") + file.substr(6);
      else if (startsWith(file, "horde."))
         mapped = String("base.") + file.substr(6);
      else if (startsWith(file, "cotp."))
         mapped = String("cotp_") + file.substr(5);
      else if (startsWith(file, "swolf."))
         mapped = String("swolf_") + file.substr(6);
      else if (startsWith(file, "dsword."))
         mapped = String("ds.") + file.substr(7);
      else
         mapped = file;

      *out = dir + mapped + "_512";
      return true;
   }

   /// Whether the game has this material's texture. Stock resolves one by
   /// formula -- under "textures", with the separator its tools wrote turned
   /// round, and exactly two extensions tried.
   bool textureExists(const String &material)
   {
      String path(material);
      path.replace('\\', '/');
      path = String("textures/") + path;

      return Torque::FS::IsFile(path + ".png") ||
             Torque::FS::IsFile(path + ".bm8");
   }

   /// Where in the material list the one material a skin renames sits, or -1
   /// where the shape has none. Found on the shape and not on the instance:
   /// a reskin clones the list and renames the copy, so only the resource
   /// still holds the "base" name a skin is recognised by.
   S32 baseMaterialIndex(TSShapeInstance *inst)
   {
      if (!inst || !inst->getShape() || !inst->getShape()->materialList ||
          !inst->getMaterialList())
         return -1;

      const Vector<String> &names =
         inst->getShape()->materialList->getMaterialNameList();

      for (S32 i = 0; i < names.size(); i++)
      {
         String skinned;
         if (skinnedName(names[i], "x", &skinned))
            return i;
      }

      return -1;
   }

   /// The material this skin asks for, in its larger artwork where the client
   /// wants that and the game has it. Empty where the skin has no artwork for
   /// this shape at all, which is retail's reason to leave a material alone.
   String skinnedTarget(const String &base, const char *skin, bool allow512)
   {
      String name;
      if (!skin || !skin[0] || !skinnedName(base, skin, &name))
         return String::EmptyString;

      if (allow512)
      {
         String bigger;
         if (name512(name, &bigger) && textureExists(bigger))
            return bigger;
      }

      return textureExists(name) ? name : String::EmptyString;
   }
}

void T2Targets::applySkin(ShapeBase *shape)
{
   const S32 target = shape->getT2Target();
   if (target < 0 || target >= NumTargets)
      return;

   const ClientTarget &info = sClientTargets[target];

   TSShapeInstance *inst = shape->getShapeInstance();
   const S32 slot = baseMaterialIndex(inst);
   if (slot < 0)
      return;

   const String base =
      inst->getShape()->materialList->getMaterialNameList()[slot];

   // A player's own skin where this client asks for it, in the larger artwork
   // where it asks for that too; the team's otherwise, and never its larger
   // artwork -- retail asks about 512 inside the preferred-skin arm and
   // nowhere else. A skin with no artwork for this armour is not worn at all:
   // the tribe skins carry no bioderm, so a bioderm on a tribe-skinned team
   // goes back to base rather than losing its texture.
   String want;
   if (smUsePrefSkins)
      want = skinnedTarget(base, info.tags[ClientTarget::PrefSkin].getString(),
                           smUse512PlayerSkins);
   if (want.isEmpty())
      want = skinnedTarget(base, info.tags[ClientTarget::Skin].getString(),
                           false);
   if (want.isEmpty())
      want = base;

   // The rename replaces whatever this instance wears now, which is read off
   // its own list rather than remembered: a shape that changes -- a player
   // respawning in another armour -- gets a fresh list holding "base" again,
   // and a remembered name would no longer be in it. Saying the old name
   // outright with Torque's own "old=new" is also what lets a 512 name be
   // worn at all, since that renames the whole file and not its first part.
   const String was =
      fileOf(inst->getMaterialList()->getMaterialNameList()[slot]);
   const String now = fileOf(want);
   if (was.equal(now, String::NoCase))
      return;

   shape->setTargetSkin(NetStringHandle((was + "=" + now).c_str()));
}

void T2Targets::wearSkin(TSShapeInstance *inst, const char *skin)
{
   const S32 slot = baseMaterialIndex(inst);
   if (slot < 0)
      return;

   const String base =
      inst->getShape()->materialList->getMaterialNameList()[slot];

   // The Warrior Setup preview (0x0067cfd0) asks about 512 as a personal skin
   // does, but not about usePrefSkins: the skin is the player's own choice.
   const String want = skinnedTarget(base, skin, smUse512PlayerSkins);
   if (!want.isEmpty())
      inst->reSkin(fileOf(want), fileOf(base));
}

U32 T2Targets::renderMask(S32 target)
{
   if (target < 0 || target >= NumTargets)
      return 0;
   return sClientTargets[target].renderMask;
}

/// A tag that is empty or starts with an underscore is not for showing.
static const char *shownTag(const NetStringHandle &tag)
{
   const char *str = tag.getString();
   return str && str[0] && str[0] != '_' ? str : NULL;
}

bool T2Targets::getTargetName(S32 target, char *buffer, U32 size)
{
   if (target < 0 || target >= NumTargets || !sClientTargets[target].allocated)
      return false;

   const ClientTarget &t = sClientTargets[target];
   const char *name = shownTag(t.tags[ClientTarget::Name]);
   const char *type = shownTag(t.tags[ClientTarget::Type]);

   buffer[0] = 0;
   if (name && type)
      dSprintf(buffer, size, "%s %s", name, type);
   else if (name || type)
      dSprintf(buffer, size, "%s", name ? name : type);
   return true;
}

bool T2Targets::isAllocated(S32 target)
{
   return target >= 0 && target < NumTargets && sClientTargets[target].allocated;
}

SimDataBlock *T2Targets::dataBlock(S32 target)
{
   if (target < 0 || target >= NumTargets || !sClientTargets[target].dataBlock)
      return NULL;

   SimDataBlock *data;
   return Sim::findObject(sClientTargets[target].dataBlock, data) ? data : NULL;
}

U32 T2Targets::typeTag(S32 target)
{
   if (target < 0 || target >= NumTargets)
      return 0;
   return sClientTargets[target].tags[ClientTarget::Type].getIndex();
}

U32 T2Targets::nameTag(S32 target)
{
   if (target < 0 || target >= NumTargets)
      return 0;
   return sClientTargets[target].tags[ClientTarget::Name].getIndex();
}

bool T2Targets::isSensed(S32 target)
{
   if (target < 0 || target >= NumTargets)
      return false;
   return sClientTargets[target].sensed;
}

void T2Targets::toggleSensed(U32 word, U32 bits)
{
   for (U32 i = word * 32; bits && i < NumTargets; bits >>= 1, i++)
      if (bits & 1)
         sClientTargets[i].sensed = !sClientTargets[i].sensed;
}

U32 T2Targets::clientSensorGroup()
{
   return sClientSensorGroup;
}

ColorI T2Targets::groupColor(U32 viewer, U32 target)
{
   if (viewer >= NumGroups || target >= NumGroups)
      return ColorI(255, 0, 0, 255);
   return sGroupColors[viewer][target];
}

void T2Targets::reset()
{
   for (U32 i = 0; i < NumTargets; i++)
      sClientTargets[i] = ClientTarget();
}

/// 0x00670660: the colour a group is given when none is sent, the colour of
/// each group as each group sees it, then every target as the client knew it.
void T2Targets::readDemoState(BitStream *stream)
{
   ColorI fallback;
   stream->read(&fallback);

   for (U32 viewer = 0; viewer < NumGroups; viewer++)
      for (U32 target = 0; target < NumGroups; target++)
      {
         sGroupColors[viewer][target] = fallback;
         if (stream->readFlag())
            stream->read(&sGroupColors[viewer][target]);
      }

   for (U32 i = 0; i < NumTargets; i++)
   {
      ClientTarget &target = sClientTargets[i];
      target = ClientTarget();
      if (!stream->readFlag())
         continue;

      U32 word;
      if (stream->readFlag())
      {
         stream->read(&word);
         target.renderMask = word;
      }
      if (stream->readFlag())
      {
         stream->read(&word);
         target.sensed = (word & 1) != 0;
      }

      char buf[256];
      for (U32 t = 0; t < ClientTarget::NumTags; t++)
         if (stream->readFlag())
         {
            stream->readString(buf);
            target.tags[t] = NetStringHandle(buf);
         }

      target.sensorGroup = stream->readInt(GroupBits);
      target.renderMask = stream->readInt(9);
      target.allocated = true;

      // The team targets below 32 carry no datablock.
      if (i >= 32 && stream->readFlag())
         target.dataBlock = DataBlockObjectIdFirst + stream->readInt(11);

      target.voicePitch = 0.5f + 1.5f * stream->readFloat(7);
   }
}


//----------------------------------------------------------------------------

class ResetClientTargetsEvent : public NetEvent
{
   typedef NetEvent Parent;
   bool mAll;

public:
   ResetClientTargetsEvent(bool all = false)
   {
      mGuaranteeType = GuaranteedOrdered;
      mAll = all;
   }

   void pack(NetConnection *, BitStream *stream) { stream->writeFlag(mAll); }
   void write(NetConnection *, BitStream *stream) { stream->writeFlag(mAll); }
   void unpack(NetConnection *, BitStream *stream) { mAll = stream->readFlag(); }

   /// The flag asks for the commander's tasks and waypoints only, which this
   /// client does not keep; without it every target goes, sensed or not.
   void process(NetConnection *)
   {
      if (mAll)
         return;

      for (U32 i = 0; i < NumTargets; i++)
         sClientTargets[i] = ClientTarget();
   }

   DECLARE_CONOBJECT(ResetClientTargetsEvent);
};

IMPLEMENT_CO_CLIENTEVENT_V1(ResetClientTargetsEvent);

ConsoleDocClass( ResetClientTargetsEvent,
   "@brief Tells a client to forget every target it holds.\n\n@internal" );

//----------------------------------------------------------------------------

class RemoveClientTargetTypeEvent : public NetEvent
{
   typedef NetEvent Parent;
   U32 mType;

public:
   RemoveClientTargetTypeEvent(U32 type = 0)
   {
      mGuaranteeType = GuaranteedOrdered;
      mType = type;
   }

   void pack(NetConnection *, BitStream *stream) { stream->writeInt(mType, TypeBits); }
   void write(NetConnection *, BitStream *stream) { stream->writeInt(mType, TypeBits); }
   void unpack(NetConnection *, BitStream *stream) { mType = stream->readInt(TypeBits); }
   void process(NetConnection *) {}

   enum { TypeBits = 2 };

   DECLARE_CONOBJECT(RemoveClientTargetTypeEvent);
};

IMPLEMENT_CO_CLIENTEVENT_V1(RemoveClientTargetTypeEvent);

ConsoleDocClass( RemoveClientTargetTypeEvent,
   "@brief Tells a client to forget one kind of target.\n\n@internal" );

//----------------------------------------------------------------------------

class SetSensorGroupEvent : public NetEvent
{
   typedef NetEvent Parent;
   U32 mGroup;

public:
   SetSensorGroupEvent(U32 group = 0)
   {
      mGuaranteeType = GuaranteedOrdered;
      mGroup = group;
   }

   void pack(NetConnection *, BitStream *stream) { stream->writeInt(mGroup, GroupBits); }
   void write(NetConnection *, BitStream *stream) { stream->writeInt(mGroup, GroupBits); }
   void unpack(NetConnection *, BitStream *stream) { mGroup = stream->readInt(GroupBits); }
   /// 0x5feca0: the connection to the server keeps it too, which is what
   /// its getSensorGroup answers and how the commander map's scripts tell
   /// a friend's orders from a foe's.
   void process(NetConnection *conn)
   {
      sClientSensorGroup = mGroup;
      if (GameConnection *game = dynamic_cast<GameConnection *>(conn))
         game->setSensorGroup(mGroup);
   }

   DECLARE_CONOBJECT(SetSensorGroupEvent);
};

IMPLEMENT_CO_CLIENTEVENT_V1(SetSensorGroupEvent);

ConsoleDocClass( SetSensorGroupEvent,
   "@brief Tells a client which sensor group it belongs to.\n\n@internal" );

//----------------------------------------------------------------------------

class SensorGroupColorEvent : public NetEvent
{
   typedef NetEvent Parent;
   U32 mGroup;
   U32 mMask;
   bool mHere[NumGroups];
   ColorI mColors[NumGroups];

public:
   SensorGroupColorEvent()
   {
      mGuaranteeType = GuaranteedOrdered;
      mGroup = 0;
      mMask = 0;
      for (U32 i = 0; i < NumGroups; i++)
         mHere[i] = false;
   }

   /// The colours of one viewer group for the targets in mask. Every colour in
   /// the mask is sent, where retail leaves out those equal to its default: a
   /// left-off colour reads back as red here, so sending all is the safe form.
   SensorGroupColorEvent(U32 group, U32 mask, const ColorI *colours)
   {
      mGuaranteeType = GuaranteedOrdered;
      mGroup = group;
      mMask = mask;
      for (U32 i = 0; i < NumGroups; i++)
      {
         mHere[i] = (mask & (1 << i)) != 0;
         mColors[i] = colours[i];
      }
   }

   /// A group, a mask of the groups whose colour follows, and for each a flag
   /// and the colour's four bytes. A colour left off is red.
   void pack(NetConnection *, BitStream *stream)
   {
      stream->writeInt(mGroup, GroupBits);
      stream->write(mMask);
      for (U32 i = 0; i < NumGroups; i++)
         if ((mMask & (1 << i)) && stream->writeFlag(mHere[i]))
            stream->write(mColors[i]);
   }
   void write(NetConnection *conn, BitStream *stream) { pack(conn, stream); }
   void unpack(NetConnection *, BitStream *stream)
   {
      mGroup = stream->readInt(GroupBits);
      stream->read(&mMask);
      for (U32 i = 0; i < NumGroups; i++)
      {
         mColors[i].set(255, 0, 0, 255);
         if ((mMask & (1 << i)) && (mHere[i] = stream->readFlag()))
            stream->read(&mColors[i]);
      }
   }
   void process(NetConnection *)
   {
      for (U32 i = 0; i < NumGroups; i++)
         if (mMask & (1 << i))
            sGroupColors[mGroup][i] = mColors[i];
   }

   DECLARE_CONOBJECT(SensorGroupColorEvent);
};

IMPLEMENT_CO_CLIENTEVENT_V1(SensorGroupColorEvent);

ConsoleDocClass( SensorGroupColorEvent,
   "@brief Gives a client the colour to draw a sensor group in.\n\n@internal" );

void GameConnection::sendSensorGroupColours(U32 group, U32 mask, const ColorI *colours)
{
   // As retail does, nothing goes to a connection that is not established yet.
   if (!isEstablished())
      return;
   postNetEvent(new SensorGroupColorEvent(group, mask, colours));
}

void GameConnection::assignSensorGroup(S32 group)
{
   // 0x5fdc90. Retail sends the colours before the group, and this keeps that
   // order. An unchanged group sends nothing.
   if (group == getSensorGroup())
      return;

   setSensorGroup(group);
   sendSensorGroupColours(group, 0xffffffff,
      TargetManagerT2::server()->groupColours(group));
   postNetEvent(new SetSensorGroupEvent(group));
}

//----------------------------------------------------------------------------

class TargetFreeEvent : public NetEvent
{
   typedef NetEvent Parent;
   U32 mTarget;

public:
   TargetFreeEvent(U32 target = 0)
   {
      mGuaranteeType = GuaranteedOrdered;
      mTarget = target;
   }

   void pack(NetConnection *, BitStream *stream) { stream->writeInt(mTarget, TargetBits); }
   void write(NetConnection *, BitStream *stream) { stream->writeInt(mTarget, TargetBits); }
   void unpack(NetConnection *, BitStream *stream) { mTarget = stream->readInt(TargetBits); }
   void process(NetConnection *) { sClientTargets[mTarget].free(); }

   DECLARE_CONOBJECT(TargetFreeEvent);
};

IMPLEMENT_CO_CLIENTEVENT_V1(TargetFreeEvent);

ConsoleDocClass( TargetFreeEvent,
   "@brief Tells a client one target is gone.\n\n@internal" );

//----------------------------------------------------------------------------

class SetObjectActiveImageEvent : public NetEvent
{
   typedef NetEvent Parent;
   U32 mGhost;
   U32 mSlot;

public:
   SetObjectActiveImageEvent(U32 ghost = 0, U32 slot = 0)
   {
      mGuaranteeType = GuaranteedOrdered;
      mGhost = ghost;
      mSlot = slot;
   }

   void pack(NetConnection *, BitStream *stream)
   {
      stream->writeInt(mGhost, NetConnection::GhostIdBitSize);
      stream->writeInt(mSlot, SlotBits);
   }
   void write(NetConnection *conn, BitStream *stream) { pack(conn, stream); }
   void unpack(NetConnection *, BitStream *stream)
   {
      mGhost = stream->readInt(NetConnection::GhostIdBitSize);
      mSlot = stream->readInt(SlotBits);
   }
   void process(NetConnection *) {}

   enum { SlotBits = 4 };

   DECLARE_CONOBJECT(SetObjectActiveImageEvent);
};

IMPLEMENT_CO_CLIENTEVENT_V1(SetObjectActiveImageEvent);

ConsoleDocClass( SetObjectActiveImageEvent,
   "@brief Tells a client which image slot an object is holding up.\n\n@internal" );

ConsoleMethod(GameConnection, setObjectActiveImage, void, 4, 4, "conn.setObjectActiveImage(obj, imageSlot)")
{
   // 0x5fe2c0 and 0x5faea0.  The client draws the reticle and weapon HUD of
   // the image named here: a vehicle's or a vehicle turret's, once a pilot
   // or gunner takes its seat.  An object this client has no ghost of yet
   // sends nothing.
   if (object == GameConnection::getConnectionToServer())
      return;

   ShapeBase *obj;
   if (!Sim::findObject(argv[2], obj))
   {
      Con::errorf("GameConnection::cSetObjectActiveImage: invalid object %s", argv[2]);
      return;
   }
   U32 slot = dAtoi(argv[3]);
   if (slot >= ShapeBase::MaxMountedImages)
   {
      Con::errorf("GameConnection::cSetControlObjectActiveImage: image slot out of range [%d]", slot);
      return;
   }

   S32 ghost = object->getGhostIndex(obj);
   if (ghost == -1)
      return;
   object->postNetEvent(new SetObjectActiveImageEvent(ghost, slot));
}

ConsoleMethod(GameConnection, isVehicleTeleportEnabled, bool, 2, 2, "conn.isVehicleTeleportEnabled()")
{
   // 0x5fe4b0.  createVehicle reads it to teleport the buyer into the
   // pilot's seat.
   return object->isVehicleTeleportEnabled();
}

ConsoleMethod(GameConnection, setVehicleTeleportEnabled, void, 3, 3, "conn.setVehicleTeleportEnabled( bool )")
{
   // 0x5fe4d0.  serverCmdEnableVehicleTeleport passes the client's
   // $pref::Vehicle::pilotTeleport.
   object->setVehicleTeleportEnabled(dAtob(argv[2]));
}

//----------------------------------------------------------------------------

class CRCChallengeResponseEvent : public NetEvent
{
   typedef NetEvent Parent;
   U32 mSeed;
   U32 mSum;
   U32 mLength;

public:
   CRCChallengeResponseEvent(U32 seed = 0, U32 sum = 0, U32 length = 0)
   {
      mGuaranteeType = GuaranteedOrdered;
      mSeed = seed;
      mSum = sum;
      mLength = length;
   }

   void pack(NetConnection *, BitStream *stream)
   {
      stream->write(mSeed);
      stream->write(mSum);
      stream->write(mLength);
   }
   void write(NetConnection *conn, BitStream *stream) { pack(conn, stream); }
   void unpack(NetConnection *, BitStream *stream)
   {
      stream->read(&mSeed);
      stream->read(&mSum);
      stream->read(&mLength);
   }
   // The answer releases the datablock transfer. Retail runs dataBlocksDone
   // whether or not the sums match, so the sums are not checked here.
   void process(NetConnection *conn)
   {
      static_cast<GameConnection *>(conn)->finishDataBlocks(mLength);
   }

   DECLARE_CONOBJECT(CRCChallengeResponseEvent);
};

IMPLEMENT_CO_SERVEREVENT_V1(CRCChallengeResponseEvent);

ConsoleDocClass( CRCChallengeResponseEvent,
   "@brief A client's answer to a checksum challenge.\n\n@internal" );

//----------------------------------------------------------------------------

class CRCChallengeEvent : public NetEvent
{
   typedef NetEvent Parent;
   U32  mSeed;
   U32  mStart;
   U32  mLength;
   bool mWhole;

public:
   CRCChallengeEvent()
   {
      mGuaranteeType = GuaranteedOrdered;
      mSeed = mStart = mLength = 0;
      mWhole = false;
   }

   CRCChallengeEvent(U32 seed, U32 start, U32 length, bool whole)
   {
      mGuaranteeType = GuaranteedOrdered;
      mSeed = seed;
      mStart = start;
      mLength = length;
      mWhole = whole;
   }

   void pack(NetConnection *, BitStream *stream)
   {
      stream->write(mSeed);
      stream->write(mStart);
      stream->write(mLength);
      stream->writeFlag(mWhole);
   }
   void write(NetConnection *conn, BitStream *stream) { pack(conn, stream); }
   void unpack(NetConnection *, BitStream *stream)
   {
      stream->read(&mSeed);
      stream->read(&mStart);
      stream->read(&mLength);
      mWhole = stream->readFlag();
   }

   static bool sum(const char *path, U32 &crc, U32 &total)
   {
      FileStream *file = FileStream::createAndOpen(path, Torque::FS::File::Read);
      if(!file)
         return false;

      crc = CRC::calculateCRCStream(file, crc);
      total += file->getStreamSize();
      delete file;
      return true;
   }

   void process(NetConnection *conn)
   {
      U32 crc = mSeed;
      U32 total = 0;

      for(U32 id = DataBlockObjectIdFirst; id <= DataBlockObjectIdLast; id++)
      {
         StringTableEntry   name  = NULL;
         const TSShape     *shape = NULL;

         if(ShapeBaseData *data = dynamic_cast<ShapeBaseData *>(Sim::findObject(id)))
         {
            name  = data->shapeName;
            shape = data->mShape;
         }
         else if(DataBlockT2 *stub = dynamic_cast<DataBlockT2 *>(Sim::findObject(id)))
         {
            if(!stub->isShapeBaseData())
               continue;

            name  = stub->shapeName;
            shape = stub->mShape;
         }

         if(!shape)
            continue;

         if(!sum(T2Layout::resourcePath(name, "shapes/"), crc, total))
            continue;

         if(!mWhole || dynamic_cast<PlayerData *>(Sim::findObject(id)))
            continue;

         const TSMaterialList *materials = shape->materialList;
         for(U32 i = 0; materials && i < materials->size(); i++)
         {
            const String &texture = materials->getMaterialName(i);
            if(!sum(T2Layout::resourcePath(texture + ".png", "textures/"), crc, total))
               sum(T2Layout::resourcePath(texture + ".bm8", "textures/"), crc, total);
         }
      }

      conn->postNetEvent(new CRCChallengeResponseEvent(crc + total, total, mLength));
   }

   DECLARE_CONOBJECT(CRCChallengeEvent);
};

IMPLEMENT_CO_CLIENTEVENT_V1(CRCChallengeEvent);

ConsoleDocClass( CRCChallengeEvent,
   "@brief Asks a client to checksum part of its install.\n\n@internal" );

void GameConnection::sendDataBlocksChallenge(U32 sequence)
{
   if(isLocalConnection())
   {
      dataBlocksDone_callback(sequence);
      return;
   }

   // Retail seeds its checksum once per process; a seed per transfer does the
   // same job, as the client only folds it into the sums it sends back.
   U32 seed = (U32) (Platform::getRandom() * (F32) U32_MAX);
   postNetEvent(new CRCChallengeEvent(seed, 0, sequence, Con::getBoolVariable("$Host::CRCTextures")));
}

//----------------------------------------------------------------------------

//----------------------------------------------------------------------------

class FogChallengeEvent : public NetEvent
{
   typedef NetEvent Parent;
   U32 mKey;

public:
   FogChallengeEvent(U32 key = 0)
   {
      mGuaranteeType = GuaranteedOrdered;
      mKey = key;
   }

   void pack(NetConnection *, BitStream *stream) { stream->writeInt(mKey, KeyBits); }
   void write(NetConnection *, BitStream *stream) { stream->writeInt(mKey, KeyBits); }
   void unpack(NetConnection *, BitStream *stream) { mKey = stream->readInt(KeyBits); }
   void process(NetConnection *) {}

   enum { KeyBits = 16 };

   DECLARE_CONOBJECT(FogChallengeEvent);
};

// Retail declares this event in both directions, and its client sends it to
// the server, so the server must accept it from a client.
IMPLEMENT_CO_NETEVENT_V1(FogChallengeEvent);

ConsoleDocClass( FogChallengeEvent,
   "@brief Asks a client how far it can see through fog.\n\n@internal" );

//----------------------------------------------------------------------------


class TargetInfoEvent : public NetEvent
{
   typedef NetEvent Parent;

   enum
   {
      SensorGroupBits = 5,
      DataBlockBits = 11,
      RenderMaskBits = 9,
      VoicePitchBits = 7,
   };

   U32 mTarget;
   bool mTagHere[ClientTarget::NumTags];
   U32 mTag[ClientTarget::NumTags];
   bool mVoicePitchHere;
   U32 mVoicePitch;
   bool mSensorGroupHere;
   U32 mSensorGroup;
   bool mRenderMaskHere;
   U32 mRenderMask;
   bool mDataBlockHere;
   SimObjectId mDataBlock;

public:
   /// Built empty: a field goes out only once a setter has given it.
   TargetInfoEvent(U32 target = 0)
   {
      mGuaranteeType = GuaranteedOrdered;
      mTarget = target;
      for (U32 i = 0; i < ClientTarget::NumTags; i++)
      {
         mTagHere[i] = false;
         mTag[i] = 0;
      }
      mVoicePitchHere = false;
      mVoicePitch = 0;
      mSensorGroupHere = false;
      mSensorGroup = 0;
      mRenderMaskHere = false;
      mRenderMask = 0;
      mDataBlockHere = false;
      mDataBlock = 0;
   }

   /// A tag is its connection index for the string, or none for an empty one.
   void setTag(U32 tag, U32 index, bool hasString)
   {
      mTagHere[tag] = true;
      mTag[tag] = hasString ? index + 1 : 0;
   }
   void setSensorGroup(U32 group)
   {
      mSensorGroupHere = true;
      mSensorGroup = group;
   }
   /// The datablock's object id, or 0 for none.
   void setDataBlock(SimObjectId id)
   {
      mDataBlockHere = true;
      mDataBlock = id;
   }
   void setRenderMask(U32 mask)
   {
      mRenderMaskHere = true;
      mRenderMask = mask;
   }
   /// A pitch from 0.5 to 2, sent as a share of that range.
   void setVoicePitch(F32 pitch)
   {
      F32 share = (pitch - 0.5f) / 1.5f;
      if (share < 0.0f)
         share = 0.0f;
      if (share > 1.0f)
         share = 1.0f;
      mVoicePitchHere = true;
      mVoicePitch = U32(share * F32((1 << VoicePitchBits) - 1) + 0.5f);
   }

   void pack(NetConnection *, BitStream *stream)
   {
      stream->writeInt(mTarget, TargetBits);
      for (U32 i = 0; i < ClientTarget::NumTags; i++)
         if (stream->writeFlag(mTagHere[i]) && stream->writeFlag(mTag[i] != 0))
            stream->writeInt(mTag[i] - 1, ConnectionStringTable::EntryBitSize);
      if (stream->writeFlag(mSensorGroupHere))
         stream->writeInt(mSensorGroup, SensorGroupBits);
      if (stream->writeFlag(mDataBlockHere) && stream->writeFlag(mDataBlock != 0))
         stream->writeInt(mDataBlock - DataBlockObjectIdFirst, DataBlockBits);
      if (stream->writeFlag(mRenderMaskHere))
         stream->writeInt(mRenderMask, RenderMaskBits);
      if (stream->writeFlag(mVoicePitchHere))
         stream->writeInt(mVoicePitch, VoicePitchBits);
   }
   void write(NetConnection *conn, BitStream *stream) { pack(conn, stream); }
   void unpack(NetConnection *, BitStream *stream)
   {
      mTarget = stream->readInt(TargetBits);

      // Each tag is a flag for a change, then a flag for a string at all.
      for (U32 i = 0; i < ClientTarget::NumTags; i++)
         if ((mTagHere[i] = stream->readFlag()))
            mTag[i] = stream->readFlag()
                    ? stream->readInt(ConnectionStringTable::EntryBitSize) + 1
                    : 0;

      if ((mSensorGroupHere = stream->readFlag()))
         mSensorGroup = stream->readInt(SensorGroupBits);
      // A flag for a change, then a flag for a datablock at all.
      if ((mDataBlockHere = stream->readFlag()))
         mDataBlock = stream->readFlag()
                    ? DataBlockObjectIdFirst + stream->readInt(DataBlockBits)
                    : 0;
      if ((mRenderMaskHere = stream->readFlag()))
         mRenderMask = stream->readInt(RenderMaskBits);
      if ((mVoicePitchHere = stream->readFlag()))
         mVoicePitch = stream->readInt(VoicePitchBits);
   }
   void process(NetConnection *conn)
   {
      ClientTarget &target = sClientTargets[mTarget];
      const NetStringHandle wasSkin = target.tags[ClientTarget::Skin];

      for (U32 i = 0; i < ClientTarget::NumTags; i++)
         if (mTagHere[i])
            target.tags[i] = mTag[i] ? conn->translateRemoteStringId(mTag[i] - 1)
                                     : NetStringHandle();

      // A target's skin can change under a ghost already in scope: a flag
      // taken from a stand keeps its object and is reskinned where it stands.
      if (target.tags[ClientTarget::Skin] != wasSkin)
         reskinGhostsWearing(conn);

      // allocTarget takes a pitch from 0.5 to 2, sent as a share of that.
      if (mSensorGroupHere)
         target.sensorGroup = mSensorGroup;

      if (mRenderMaskHere)
         target.renderMask = mRenderMask;

      if (mDataBlockHere)
         target.dataBlock = mDataBlock;

      // The team targets below 32 are never allocated.
      if (mTarget >= 32)
         target.allocated = true;

      if (mVoicePitchHere)
         target.voicePitch = 0.5f + 1.5f * F32(mVoicePitch) /
                                    F32((1 << VoicePitchBits) - 1);
   }

   DECLARE_CONOBJECT(TargetInfoEvent);

private:
   /// Hand the new skin to every ghost already wearing this target.
   void reskinGhostsWearing(NetConnection *conn) const
   {
      if (!conn->isGhostingTo())
         return;

      for (S32 i = 0; i < NetConnection::MaxGhostCount; i++)
      {
         ShapeBase *shape = dynamic_cast<ShapeBase *>(conn->resolveGhost(i));
         if (shape && shape->getT2Target() == S32(mTarget))
            T2Targets::applySkin(shape);
      }
   }
};

IMPLEMENT_CO_CLIENTEVENT_V1(TargetInfoEvent);

ConsoleDocClass( TargetInfoEvent,
   "@brief Tells a client what one target is called and how it "
   "sounds.\n\n@internal" );

void GameConnection::sendTargetInfo(S32 target, U32 fields)
{
   // 0x66d1c0. Only the fields asked for are set, and a tag goes out as this
   // connection's index for its string, which the mapping event before it
   // has already sent.
   TargetManagerT2::Target &t = TargetManagerT2::server()->getTarget(target);
   TargetInfoEvent *event = new TargetInfoEvent(target);

   NetStringHandle *tags[ClientTarget::NumTags] =
      { &t.name, &t.skin, &t.prefSkin, &t.voice, &t.type };
   for (U32 i = 0; i < ClientTarget::NumTags; i++)
   {
      if (!(fields & (1 << i)))
         continue;

      NetStringHandle string = *tags[i];
      if (string.isValidString())
         event->setTag(i, checkString(string, NULL), true);
      else
         event->setTag(i, 0, false);
   }

   if (fields & TargetManagerT2::FieldSensorGroup)
      event->setSensorGroup(t.sensorGroup);
   if (fields & TargetManagerT2::FieldDataBlock)
      event->setDataBlock(t.dataBlock.isNull() ? 0 : t.dataBlock->getId());
   if (fields & TargetManagerT2::FieldRenderMask)
      event->setRenderMask(t.renderMask);
   if (fields & TargetManagerT2::FieldVoicePitch)
      event->setVoicePitch(t.voicePitch);

   postNetEvent(event);
}

void GameConnection::sendTargetFree(S32 target)
{
   // 0x66d390. Only an established connection is told.
   if (isEstablished())
      postNetEvent(new TargetFreeEvent(target));
}

void GameConnection::sendResetTargets(bool tasksOnly)
{
   // 0x66e2e0. Only an established connection is told.
   if (isEstablished())
   {
      postNetEvent(new ResetClientTargetsEvent(tasksOnly));

      // A full reset clears the sensed bits on the client too, so the sensed
      // state the packets have built up starts again from nothing.
      if (!tasksOnly)
         dMemset(mSensedSent, 0, sizeof(mSensedSent));
   }
}

U32 GameConnection::sensedTargets(S32 word) const
{
   // Retail's rule for what a sensor group knows: a target is sensed by a
   // group when it belongs to that group, which is why the commander map
   // scopes a team's own objects, or when the target is always visible to
   // the group. Nothing on this server senses anything beyond that.
   TargetManagerT2 *targets = TargetManagerT2::server();
   U32 bits = 0;
   for (U32 bit = 0; bit < 32; bit++)
   {
      const S32 id = word * 32 + S32(bit);
      const TargetManagerT2::Target &target = targets->getTarget(id);
      // Only the team targets below 32 are ever unallocated and still known.
      if (!target.allocated && id >= TargetManagerT2::TeamTargets)
         continue;

      if (target.sensorGroup == mSensorGroup ||
          targets->isTargetVisible(id, mSensorGroup))
         bits |= 1u << bit;
   }
   return bits;
}

void GameConnection::writeSensedTargets(BitStream *bstream, GamePacketNotify *gnote)
{
   // Each word whose sensed state changed since the last packet goes out as
   // the flips of its 32 targets, the client toggling each one it finds set:
   // a flag, the word, the flips. A flag clear ends the list.
   for (U32 word = 0; word < TargetWords; word++)
   {
      const U32 want = sensedTargets(S32(word));
      const U32 flips = want ^ mSensedSent[word];
      if (!flips)
         continue;

      bstream->writeFlag(true);
      bstream->writeInt(S32(word), TargetWordBits);
      bstream->writeInt(S32(flips), 32);
      mSensedSent[word] = want;
      gnote->sensedFlips[word] = flips;
   }
   bstream->writeFlag(false);
}

//----------------------------------------------------------------------------

class SimTargetAudioEvent : public NetEvent
{
   typedef NetEvent Parent;

   enum { DataBlockBits = 11 };

   U32 mTarget;
   U32 mFile;
   bool mDescriptionHere;
   U32 mDescription;
   bool mPositionHere;
   Point3F mPosition;
   bool mUpdate;

public:
   SimTargetAudioEvent()
   {
      mGuaranteeType = GuaranteedOrdered;
      mTarget = 0;
      mFile = 0;
      mDescriptionHere = false;
      mDescription = 0;
      mPositionHere = false;
      mPosition.set(0.0f, 0.0f, 0.0f);
      mUpdate = false;
   }

   /// A line as playTargetAudio sends it. The file is this connection's
   /// string entry and the description the datablock's position in the send
   /// order. Guaranteed, because an unguaranteed event is read and released
   /// with no reference taken (NetConnection::eventReadPacket), which asserts
   /// in a client on the first line.
   SimTargetAudioEvent(U32 target, U32 file, U32 description,
                       const Point3F &position, bool update)
   {
      mGuaranteeType = GuaranteedOrdered;
      mTarget = target;
      mFile = file;
      mDescriptionHere = true;
      mDescription = description;
      mPositionHere = false;
      mPosition = position;
      mUpdate = update;
   }

   void pack(NetConnection *, BitStream *stream)
   {
      stream->writeInt(mTarget, TargetBits);
      stream->writeInt(mFile, ConnectionStringTable::EntryBitSize);
      if (stream->writeFlag(mDescriptionHere))
         stream->writeInt(mDescription, DataBlockBits);
      if (stream->writeFlag(mPositionHere))
         stream->writeCompressedPoint(mPosition, 0.01f);
      stream->writeFlag(mUpdate);
   }
   void write(NetConnection *conn, BitStream *stream) { pack(conn, stream); }
   void unpack(NetConnection *, BitStream *stream)
   {
      mTarget = stream->readInt(TargetBits);
      mFile = stream->readInt(ConnectionStringTable::EntryBitSize);
      if ((mDescriptionHere = stream->readFlag()))
         mDescription = stream->readInt(DataBlockBits);
      if ((mPositionHere = stream->readFlag()))
         stream->readCompressedPoint(&mPosition, 0.01f);

      // playTargetAudio's last argument, which says nothing about the sound.
      stream->readFlag();
   }
   void process(NetConnection *conn)
   {
      const ClientTarget &target = sClientTargets[mTarget];
      const char *voice = target.tags[ClientTarget::Voice].getString();
      const char *file = conn->translateRemoteStringId(mFile).getString();
      if (!voice || !voice[0] || !file || !file[0])
         return;

      SFXDescription *description = NULL;
      if (mDescriptionHere)
         Sim::findObject(DataBlockObjectIdFirst + mDescription, description);
      if (!description)
         return;

      char path[256];
      dSprintf(path, sizeof(path), "voice/%s/%s.wav", voice, file);

      SFXProfile *profile = new SFXProfile(description,
                                           StringTable->insert(path), true);
      if (!profile->registerObject())
      {
         delete profile;
         return;
      }
      profile->setAutoDelete(true);

      // A line is spoken by a shape, so it is heard from wherever that shape
      // has got to: a taunt from a player who jets away recedes with him.
      if (ShapeBase *speaker = findSpeaker(conn))
      {
         speaker->playVoiceAudio(profile, target.voicePitch);
         return;
      }

      // With no shape to speak it, the server says where it was spoken.  A
      // line with neither is one this client cannot place, and a sound at the
      // world origin is further from the truth than silence.
      if (!mPositionHere)
         return;

      MatrixF transform(true);
      transform.setColumn(3, mPosition);

      SFXSource *source = SFX->createSource(profile, &transform);
      if (!source)
         return;

      source->setPitch(target.voicePitch);
      source->play();
      SFX->deleteWhenStopped(source);
   }

   DECLARE_CONOBJECT(SimTargetAudioEvent);

private:
   /// The shape wearing this target, which any GameBase can do: a turret and
   /// a vehicle speak as well as a player.
   ShapeBase *findSpeaker(NetConnection *conn) const
   {
      if (!conn->isGhostingTo())
         return NULL;

      for (S32 i = 0; i < NetConnection::MaxGhostCount; i++)
      {
         ShapeBase *shape = dynamic_cast<ShapeBase *>(conn->resolveGhost(i));
         if (shape && shape->getT2Target() == S32(mTarget))
            return shape;
      }
      return NULL;
   }
};

IMPLEMENT_CO_CLIENTEVENT_V1(SimTargetAudioEvent);

ConsoleDocClass( SimTargetAudioEvent,
   "@brief Plays a line from a target's own voice pack.\n\n@internal" );

void GameConnection::sendTargetAudio(S32 target, const NetStringHandle &file,
                                     SimObjectId description,
                                     const Point3F &position, bool update)
{
   // 0x66c010. A connection without its datablocks has no description to
   // name, so it is told nothing.
   if (!isEstablished() || !getReceivedDataBlocks())
      return;

   // The string entry is checked here, so a NetStringEvent for it is posted
   // ahead of the line.
   NetStringHandle string = file;
   const U32 entry = checkString(string, NULL);
   postNetEvent(new SimTargetAudioEvent(U32(target), entry,
                                        U32(description - DataBlockObjectIdFirst),
                                        position, update));
}
