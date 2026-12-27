#include "platform/platform.h"
#include "core/stream/bitStream.h"
#include "core/stringTable.h"
#include "console/console.h"
#include "console/consoleTypes.h"
#include "console/simDatablock.h"
#include "T3D/gameBase/dataBlocksT2.h"
#include "T3D/gameBase/t2Layout.h"
#include "core/resourceManager.h"
#include "ts/tsShapeConstruct.h"

IMPLEMENT_CONOBJECT(DataBlockT2);

ConsoleDocClass( DataBlockT2,
   "@brief A Tribes 2 datablock the port reads by its layout.\n\n@internal" );

DataBlockT2::DataBlockT2()
{
   shapeName = StringTable->EmptyString();
}

bool DataBlockT2::preload(bool server, String &errorStr)
{
   if(!Parent::preload(server, errorStr))
      return false;

   if(namesGameBaseShape() && shapeName && shapeName[0])
   {
      mShape = ResourceManager::get().load(T2Layout::resourcePath(shapeName, "shapes/"));
   }

   return true;
}

static String sequenceEntry(const String &field)
{
   const String::SizeType split = field.find(' ', 0, String::Right);
   if(split == String::NPos)
      return T2Layout::resourcePath(field.c_str(), "shapes/");

   return T2Layout::resourcePath(field.substr(0, split).c_str(), "shapes/") +
          field.substr(split);
}

class TSShapeConstructorT2 : public DataBlockT2
{
   typedef DataBlockT2 Parent;

   Vector<String> mFields;

public:
   DECLARE_CONOBJECT(TSShapeConstructorT2);

   bool unpackData(BitStream *stream, U32 classId)
   {
      if(!Parent::unpackData(stream, classId))
         return false;

      mFields = T2Layout::lastStrings();
      return true;
   }

   // HH: Added for Tribes 2 compatibility. The body is the base shape, then how
   // many sequences follow, then each sequence in the order the script set them.
   void publishT2Data()
   {
      Parent::publishT2Data();

      const char *base = getDataField(StringTable->insert("baseShape"), NULL);
      T2Layout::publishBodyString(String(base ? base : ""));

      Vector<String> sequences;
      for(U32 i = 0; ; i++)
      {
         char slot[32];
         dSprintf(slot, sizeof(slot), "sequence%u", i);
         const char *value = getDataField(StringTable->insert(slot), NULL);
         if(!value || !value[0])
            break;
         sequences.push_back(String(value));
      }

      T2Layout::publishDataBlockWord(T2Layout::T2DbShapeConstructorCount,
                                     sequences.size());
      for(U32 i = 0; i < sequences.size(); i++)
         T2Layout::publishBodyString(sequences[i]);
   }

   // HH: Added for Tribes 2 compatibility. The base shape and the sequences
   // as the script set them, for a datablock no wire sent: a local game
   // declares its shape constructors in script and never unpacks them.
   Vector<String> scriptFields()
   {
      Vector<String> fields;
      const char *base = getDataField(StringTable->insert("baseShape"), NULL);
      if(!base || !base[0])
         return fields;

      fields.push_back(String(base));
      for(U32 i = 0; ; i++)
      {
         char slot[32];
         dSprintf(slot, sizeof(slot), "sequence%u", i);
         const char *value = getDataField(StringTable->insert(slot), NULL);
         if(!value || !value[0])
            break;
         fields.push_back(String(value));
      }
      return fields;
   }

   bool preload(bool server, String &errorStr)
   {
      if(!Parent::preload(server, errorStr))
         return false;

      const Vector<String> fields = mFields.empty() ? scriptFields() : mFields;
      if(fields.empty())
         return true;

      const String shape = T2Layout::resourcePath(fields[0].c_str(),
                                                  "shapes/");
      if(TSShapeConstructor::findShapeConstructor(shape))
         return true;

      TSShapeConstructor *ctor = new TSShapeConstructor(shape);
      for(U32 i = 1; i < fields.size(); i++)
      {
         const String entry = sequenceEntry(fields[i]);
         ctor->setDataField(StringTable->insert("sequence"), NULL,
                            entry.c_str());
      }

      if(!ctor->registerObject())
         delete ctor;

      return true;
   }
};

IMPLEMENT_CO_DATABLOCK_V1(TSShapeConstructorT2);

ConsoleDocClass( TSShapeConstructorT2,
   "@brief The Tribes 2 datablock that names a shape's animations.\n\n"
   "@internal" );

IMPLEMENT_DATABLOCK_T2( CannedChatItem );
// HH: Modified for Tribes 2 compatibility. Every AudioEnvironment the game's
// scripts make names an EAX room: retail sends a set useRoom flag, the room's
// index among its names over five bits, then effectVolume over eight. The
// room names are retail's enum, in EAX's order.
class AudioEnvironment : public DataBlockT2
{
   typedef DataBlockT2 Parent;

public:
   DECLARE_CONOBJECT(AudioEnvironment);

   bool unpackData(BitStream *stream, U32 classId)
   {
      StubT2::warn("datablock", getClassName());
      return Parent::unpackData(stream, classId);
   }

   void publishT2Data()
   {
      Parent::publishT2Data();

      static const char *sRooms[] =
      {
         "GENERIC", "PADDEDCELL", "ROOM", "BATHROOM", "LIVINGROOM",
         "STONEROOM", "AUDITORIUM", "CONCERTHALL", "CAVE", "ARENA", "HANGAR",
         "CARPETEDHALLWAY", "HALLWAY", "STONECORRIDOR", "ALLEY", "FOREST",
         "CITY", "MOUNTAINS", "QUARRY", "PLAIN", "PARKINGLOT", "SEWERPIPE",
         "UNDERWATER", "DRUGGED", "DIZZY", "PSYCHOTIC",
      };

      const char *useRoom = getDataField(StringTable->insert("useRoom"), NULL);
      if(!useRoom || !dAtob(useRoom))
         return;

      U32 room = 0;
      const char *name = getDataField(StringTable->insert("room"), NULL);
      for(U32 i = 0; name && i < sizeof(sRooms) / sizeof(sRooms[0]); i++)
         if(!dStricmp(name, sRooms[i]))
            room = i;

      const char *volume = getDataField(StringTable->insert("effectVolume"), NULL);
      T2Layout::publishDataBlockFlag(T2Layout::T2DbEnvUseRoom, true);
      T2Layout::publishDataBlockWord(T2Layout::T2DbEnvRoom, room);
      T2Layout::publishDataBlockFloat(T2Layout::T2DbEnvEffectVolume,
                                      volume && volume[0] ? F32(dAtof(volume)) : 0.0f, 8);
   }
};

IMPLEMENT_CO_DATABLOCK_V1(AudioEnvironment);
ConsoleDocClass( AudioEnvironment, "@brief A Tribes 2 datablock the port reads "
                                   "by its layout.\n\n@internal" );
IMPLEMENT_DATABLOCK_T2( AudioSampleEnvironment );
// HH: Modified for Tribes 2 compatibility. Retail's constructor (0x0050dae0)
// starts both distances at -1, audioScale at 0.125 and directional clear. An
// AudioProfile that names the effect settles the distances when it is added
// (AudioProfile::onAdd, audioT2.cpp); one no profile names keeps its -1s.
static const StubT2::Field sT2EffectProfileFields[] =
{
   { "minDistance", T2Layout::T2DbEffectMinDistance, StubT2::Whole, "-1"    },
   { "maxDistance", T2Layout::T2DbEffectMaxDistance, StubT2::Whole, "-1"    },
   { "audioScale",  T2Layout::T2DbEffectAudioScale,  StubT2::Whole, "0.125" },
   { "directional", T2Layout::T2DbEffectDirectional, StubT2::Flag,  "0"     },
   { "effectname",  T2Layout::T2DbEffectName,        StubT2::Text,  NULL    },
};

IMPLEMENT_DATABLOCK_T2_WRITES( EffectProfile );
// HH: The jet flame, settled against a recorded retail server: two colours,
// then seven whole floats, then the texture behind a flag. Body 1 of demo004
// is HumanArmorJetEffect, whose 0.05, 0.75, -15 and 2.0 pin four of the seven
// outright, and body 2 is the medium armour, whose yOffset of 0.4 pins the
// last. activateTime and width are 0.2 in every jet effect the game has, so
// nothing on the wire can tell those two apart; the order is the script's.
static const StubT2::Field sT2JetEffectDataFields[] =
{
   { "coolColor",      T2Layout::T2DbJetCoolColor,      StubT2::Colour, NULL },
   { "hotColor",       T2Layout::T2DbJetHotColor,       StubT2::Colour, NULL },
   { "activateTime",   T2Layout::T2DbJetActivateTime,   StubT2::Whole, NULL  },
   { "deactivateTime", T2Layout::T2DbJetDeactivateTime, StubT2::Whole, NULL  },
   { "length",         T2Layout::T2DbJetLength,         StubT2::Whole, NULL  },
   { "width",          T2Layout::T2DbJetWidth,          StubT2::Whole, NULL  },
   { "speed",          T2Layout::T2DbJetSpeed,          StubT2::Whole, NULL  },
   { "stretch",        T2Layout::T2DbJetStretch,        StubT2::Whole, NULL  },
   { "yOffset",        T2Layout::T2DbJetYOffset,        StubT2::Whole, NULL  },
   { "texture",        T2Layout::T2DbJetTexture,        StubT2::Text, NULL   },
};

IMPLEMENT_DATABLOCK_T2_WRITES( JetEffectData );
// HH: Modified for Tribes 2 compatibility. Retail's RunningLightData declares
// only these fields (0x006a0940); the MPB's script also sets pointSize,
// pointColor and pointNodeName, which retail ignores, so its lights go out
// with the defaults. The fallbacks are retail's constructor's (0x006a05b6),
// and the direction goes out normalised, as retail sends it.
static const StubT2::Field sT2RunningLightDataFields[] =
{
   { "radius",        T2Layout::T2DbLightRadius,    StubT2::Whole, "0.5"  },
   { "color",         T2Layout::T2DbLightColor,     StubT2::Colour, "1 1 1 1" },
   { "type",          T2Layout::T2DbLightType,      StubT2::Word, "0"     },
   { "length",        T2Layout::T2DbLightLength,    StubT2::Whole, "1.0"  },
   { "nodeName",      T2Layout::T2DbLightNodeName,  StubT2::Text, NULL    },
   { "direction",     T2Layout::T2DbLightDirection, StubT2::UnitVector3, "0 1 0" },
   { "offset",        T2Layout::T2DbLightOffset,    StubT2::Vector3, "0 0 0" },
   { "texture",       T2Layout::T2DbLightTexture,   StubT2::Text, NULL    },
};

IMPLEMENT_DATABLOCK_T2_WRITES( RunningLightData );
// The fourth colour and the fourth time are the values retail sends where a
// script names only three, and the three ones at the front are in every body
// it writes.
static const StubT2::Field sT2ShockwaveDataFields[] =
{
   { "1.0",            T2Layout::T2DbShockwaveOne + 0,      StubT2::Constant, NULL },
   { "1.0",            T2Layout::T2DbShockwaveOne + 1,      StubT2::Constant, NULL },
   { "1.0",            T2Layout::T2DbShockwaveOne + 2,      StubT2::Constant, NULL },
   { "lifetimeMS",     T2Layout::T2DbShockwaveLifetime,     StubT2::Word,     NULL },
   { "width",          T2Layout::T2DbShockwaveWidth,        StubT2::Whole,    NULL },
   { "numSegments",    T2Layout::T2DbShockwaveSegments,     StubT2::Word,     NULL },
   { "numVertSegments",T2Layout::T2DbShockwaveVertSegments, StubT2::Word,     NULL },
   { "velocity",       T2Layout::T2DbShockwaveVelocity,     StubT2::Whole,    NULL },
   { "height",         T2Layout::T2DbShockwaveHeight,       StubT2::Whole,    NULL },
   { "verticalCurve",  T2Layout::T2DbShockwaveVerticalCurve,StubT2::Whole,    "1.0" },
   { "acceleration",   T2Layout::T2DbShockwaveAcceleration, StubT2::Whole,    NULL },
   { "texWrap",        T2Layout::T2DbShockwaveTexWrap,      StubT2::Whole,    NULL },
   { "is2D",           T2Layout::T2DbShockwaveIs2D,         StubT2::Flag,     "0"  },
   { "orientToNormal", T2Layout::T2DbShockwaveOrientToNormal, StubT2::Flag,   "0"  },
   { "mapToTerrain",   T2Layout::T2DbShockwaveMapToTerrain, StubT2::Flag,     "1"  },
   { "renderBottom",   T2Layout::T2DbShockwaveRenderBottom, StubT2::Flag,     "0"  },
   { "renderSquare",   T2Layout::T2DbShockwaveRenderSquare, StubT2::Flag,     "0"  },
   { "colors0",        T2Layout::T2DbShockwaveColor + 0,    StubT2::Colour,   NULL },
   { "colors1",        T2Layout::T2DbShockwaveColor + 1,    StubT2::Colour,   NULL },
   { "colors2",        T2Layout::T2DbShockwaveColor + 2,    StubT2::Colour,   NULL },
   { "colors3",        T2Layout::T2DbShockwaveColor + 3,    StubT2::Colour,   "1 1 1 1" },
   { "times0",         T2Layout::T2DbShockwaveTime + 0,     StubT2::Whole,    NULL },
   { "times1",         T2Layout::T2DbShockwaveTime + 1,     StubT2::Whole,    NULL },
   { "times2",         T2Layout::T2DbShockwaveTime + 2,     StubT2::Whole,    NULL },
   { "times3",         T2Layout::T2DbShockwaveTime + 3,     StubT2::Whole,    "1.0" },
   { "texture0",       T2Layout::T2DbShockwaveTexture + 0,  StubT2::Text,     NULL },
   { "texture1",       T2Layout::T2DbShockwaveTexture + 1,  StubT2::Text,     NULL },
};

IMPLEMENT_DATABLOCK_T2_WRITES( ShockwaveData );
