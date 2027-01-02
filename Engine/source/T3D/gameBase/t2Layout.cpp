#include "platform/platform.h"
#include "core/stream/bitStream.h"
#include "core/stringTable.h"
#include "core/strings/stringFunctions.h"
#include "console/console.h"
#include "console/netClassTable.h"
#include "console/sim.h"
#include "math/mPoint3.h"
#include "math/mQuat.h"
#include "math/mMathFn.h"
#include "T3D/gameBase/t2Layout.h"

namespace T2Layout
{

#define ELEMENTS( a ) ( sizeof( a ) / sizeof( ( a )[ 0 ] ) )

#include "T3D/gameBase/t2DataBlockTables.h"
#include "T3D/gameBase/t2GhostTablesRecovered.h"
#include "T3D/gameBase/t2EventTables.h"
#include "T3D/gameBase/t2EventTablesRecovered.h"
#include "T3D/gameBase/t2PacketDataTables.h"
#include "T3D/gameBase/t2PacketDataTablesRecovered.h"
#include "T3D/gameBase/t2GhostFields.h"
#include "T3D/gameBase/t2DataBlockFields.h"

using namespace T2Protocol;

static GhostClassFn sResolve = NULL;
static void *sResolveCtx = NULL;
static Subject sSubject;
static U32 sOwnDataBlockId = 0;
static char sShapeName[256] = { 0 };
static Vector<U32> sDataBlockIds(__FILE__, __LINE__);
static char sFirstString[256] = { 0 };
static U32 sFirstWord32 = 0;
static bool sHaveFirstWord32 = false;
static Vector<String> sStrings(__FILE__, __LINE__);
static Vector<U32> sWords(__FILE__, __LINE__);
static Body sBody;

static const T2GhostFieldRow *sRows[32] = { NULL };
static U32 sRowCount = 0;
static const char *sFieldsFor = NULL;

// Room for every field one class names. PlayerData names the most, 125, and
// every shape datablock 56 more for its hud blocks.
static const T2DataBlockFieldRow *sDbRows[512] = { NULL };
static U32 sDbRowCount = 0;
static S32 sDbRowsFor = -1;
static const void *sDbLayout = NULL;
static F32 sDbValues[T2DbFieldCount] = { 0.0f };
static U32 sDbWords[T2DbFieldCount] = { 0 };
static bool sDbHas[T2DbFieldCount] = { false };
static Vector<U32> sDbList[T2DbFieldCount];

static S32 sTransformAt = -1;
static S32 sAffineAt = -1;
static S32 sScaleAt = -1;
static S32 sPointAt = -1;
static S32 sVelocityAt = -1;
static S32 sExplodeAt = -1;
static S32 sImpactAt = -1;
static S32 sZapStartAt = -1;
static S32 sZapEndAt = -1;
static S32 sForceAt = -1;
static S32 sInheritedAt = -1;
static S32 sSeekPointAt = -1;
static bool sQuatNegative = false;
static bool sAxisNegative = false;
static F32 sSpeed = 0.0f;
static F32 sPhi = 0.0f;
static const void *sFieldsLayout = NULL;

// HH: Added for Tribes 2 compatibility. True while a ghost body is being
// written. The body's labels belong to its class's ghost layout, so a packet
// data walk, which runs another layout, must not read them.
static bool sGhostWalk = false;

const Body &lastBody()
{
   return sBody;
}

bool lastDataBlockField(U32 field, F32 *out)
{
   if(field >= T2DbFieldCount || !sDbHas[field])
      return false;
   *out = sDbValues[field];
   return true;
}

bool lastDataBlockWord(U32 field, U32 *out)
{
   if(field >= T2DbFieldCount || !sDbHas[field])
      return false;
   *out = sDbWords[field];
   return true;
}

const Vector<U32> &lastDataBlockValues(U32 field)
{
   static Vector<U32> none;
   return field < T2DbFieldCount ? sDbList[field] : none;
}

const char *lastDataBlockString(U32 field)
{
   if(field >= T2DbFieldCount || !sDbHas[field] ||
      sDbWords[field] >= U32(sStrings.size()))
      return NULL;
   return sStrings[sDbWords[field]].c_str();
}

const char *lastShapeFile()
{
   return sShapeName[0] ? sShapeName : NULL;
}

const Vector<U32> &lastDataBlockIds()
{
   return sDataBlockIds;
}

const char *firstString()
{
   return sFirstString[0] ? sFirstString : NULL;
}

bool firstWord32(U32 *out)
{
   if(!sHaveFirstWord32)
      return false;
   *out = sFirstWord32;
   return true;
}

const Vector<String> &lastStrings()
{
   return sStrings;
}

const Vector<U32> &lastWords()
{
   return sWords;
}

String resourcePath(const char *name, const char *dir)
{
   String path(name);
   if(path.find('/') != String::NPos || path.find('\\') != String::NPos)
      return path;
   return String(dir) + path;
}

static void noteString(const char *str)
{
   if(sShapeName[0] || !str)
      return;

   const U32 len = dStrlen(str);
   if(len > 4 && !dStricmp(str + len - 4, ".dts"))
   {
      dStrncpy(sShapeName, str, sizeof(sShapeName) - 1);
      sShapeName[sizeof(sShapeName) - 1] = 0;
   }
}

// HH: Added for Tribes 2 compatibility.
/// Say what every node of a body read, for the classes named in
/// $pref::Net::traceLayout -- a space or comma separated list, or a bare *
/// for every class there is.
/// Whether a space or comma separated list names a class, with a bare * for
/// all of them.
static bool namedInList(const char *list, const char *name)
{
   if(list[0] == '*' && !list[1])
      return true;

   const U32 len = dStrlen(name);
   for(const char *at = list; *at; )
   {
      while(*at == ' ' || *at == ',')
         at++;

      const char *end = at;
      while(*end && *end != ' ' && *end != ',')
         end++;

      if(U32(end - at) == len && !dStrnicmp(at, name, len))
         return true;

      at = end;
   }

   return false;
}

static bool sTrace = false;
static U32 sTraceBody = 0;
static const char *sTraceClass = "";

static void traced(S32 at, U32 op, U32 bits, const char *value)
{
   if(sTrace)
      Con::printf("T2 trace %s %d: node %d op %d bits %d = %s", sTraceClass,
                  sTraceBody, at, op, bits, value);
}

static void traced(S32 at, U32 op, U32 bits, U32 value)
{
   char buf[32];
   dSprintf(buf, sizeof(buf), "%u", value);
   traced(at, op, bits, buf);
}

/// Reading takes a node's value off the wire; writing puts a default one on
/// it at the same width. Every branch below therefore asks for its value
/// through one of these two and then treats it the same way, so the writer
/// cannot drift away from the reader's idea of how wide a node is.
static U32 writeWord(S32 at);

static U32 xferInt(BitStream *stream, U32 bits, bool write, S32 at = -1,
                   U32 op = 0)
{
   if(!bits)
      return 0;

   if(write)
   {
      // HH: Modified for Tribes 2 compatibility. What the datablock published
      // for this node, or the default an unported class still writes.
      const U32 value = writeWord(at);
      stream->writeInt(value, bits);
      return value;
   }

   const U32 value = stream->readInt(bits);
   traced(at, op, bits, value);
   return value;
}

static F32 signedFloatOf(U32 word, U32 bits)
{
   const U32 mask = (1 << bits) - 1;
   return (F32)(word & mask) * 2.0f / (F32)mask - 1.0f;
}

static Point3F normalVector(U32 word, U32 bits)
{
   const F32 phi   = signedFloatOf(word, bits + 1) * M_PI_F;
   const F32 theta = signedFloatOf(word >> (bits + 1), bits) * M_HALFPI_F;

   return Point3F(mSin(phi) * mCos(theta), mCos(phi) * mCos(theta),
                  mSin(theta));
}

static bool planTakesSet(S32 at);
static bool ghostFlagAt(S32 at, bool *set);
static bool ghostWordAt(S32 at, U32 *word);

static bool xferFlag(BitStream *stream, bool write, S32 at = -1)
{
   if(write)
   {
      // HH: Modified for Tribes 2 compatibility. A flag the body keeps the
      // value of sends that value; one that gates a run sends whether the run
      // follows.
      const bool set = planTakesSet(at);
      stream->writeFlag(set);
      return set;
   }

   const bool set = stream->readFlag();
   traced(at, OpFlag, 1, U32(set));
   return set;
}

static const T2GhostFieldRow *fieldAt(const T2DataBlockLayout *layout, S32 at)
{
   if(!sRowCount || layout != sFieldsLayout)
      return NULL;

   for(U32 i = 0; i < sRowCount; i++)
      if(sRows[i]->node == at)
         return sRows[i];

   return NULL;
}

static void noteDbField(const T2DataBlockFieldRow *row, U32 word)
{
   dMemcpy(&sDbValues[row->field], &word, sizeof(F32));
   sDbWords[row->field] = word;
   sDbHas[row->field] = true;
   sDbList[row->field].push_back(word);
}

// HH: Added for Tribes 2 compatibility.
/// How many of a published field's values the write walk has sent, so a field
/// a body repeats goes out in the order it was published.
static U32 sDbTaken[T2DbFieldCount] = { 0 };

/// The image states a datablock published, in the order its body carries them,
/// with each name's place among the body's strings.
static Vector<ImageState> sWriteStates(__FILE__, __LINE__);
static Vector<U32>        sWriteStateName(__FILE__, __LINE__);

void publishImageStates(const Vector<ImageState> &states)
{
   sWriteStates = states;
   sWriteStateName.setSize(states.size());
   for(U32 i = 0; i < states.size(); i++)
   {
      sWriteStateName[i] = U32(sStrings.size());
      sStrings.push_back(states[i].name);
   }
}

void beginDataBlock()
{
   // HH: Added for Tribes 2 compatibility. A class may publish body strings and
   // words of its own, and they must not carry over into the next datablock.
   beginBody();

   sWriteStates.clear();
   sWriteStateName.clear();
   for(U32 i = 0; i < T2DbFieldCount; i++)
   {
      sDbHas[i] = false;
      sDbWords[i] = 0;
      sDbValues[i] = 0.0f;
      sDbList[i].clear();
      sDbTaken[i] = 0;
   }
   sStrings.clear();
}

void publishDataBlockWord(U32 field, U32 value)
{
   if(field >= T2DbFieldCount)
      return;

   dMemcpy(&sDbValues[field], &value, sizeof(F32));
   sDbWords[field] = value;
   sDbHas[field] = true;
   sDbList[field].push_back(value);
}

void publishDataBlockFlag(U32 field, bool value)
{
   publishDataBlockWord(field, value ? 1 : 0);
}

void publishDataBlockFloat(U32 field, F32 value, U32 bits)
{
   publishDataBlockWord(field, t2FloatWord(value, bits));
}

void publishDataBlockSignedFloat(U32 field, F32 value, U32 bits)
{
   publishDataBlockWord(field, t2SignedFloatWord(value, bits));
}

void publishDataBlockWhole(U32 field, F32 value)
{
   publishDataBlockWord(field, t2WholeWord(value));
}

void publishDataBlockString(U32 field, const char *value)
{
   // A string field keeps where it sits among the body's strings, which is
   // what the read side records for one too.
   sStrings.push_back(String(value ? value : ""));
   publishDataBlockWord(field, U32(sStrings.size() - 1));
}

static const T2DataBlockFieldRow *dbFieldAt(const T2DataBlockLayout *layout,
                                            S32 at)
{
   if(!sDbRowCount || layout != sDbLayout)
      return NULL;

   for(U32 i = 0; i < sDbRowCount; i++)
      if(sDbRows[i]->node == at)
         return sDbRows[i];

   return NULL;
}

/// The nodes of one image slot, in the order the walk reaches them.
enum T2ImagePart
{
   T2ImageMask,                     ///< the flag that says the body carried
                                    ///< this slot
   T2ImageHasBlock,
   T2ImageBlockId,
   T2ImageHasSkin,
   T2ImageSkinKind,
   T2ImageSkinName,
   T2ImageSkinTag,
   T2ImageTrigger,
   T2ImageLoaded,
   T2ImageAmmo,
   T2ImageWet,
   T2ImageTarget,
   T2ImageFireCount,
   T2ImageInitial,
   T2ImageExtra,                    ///< one more flag, on an initial body only

   T2ImageParts
};


struct T2ImageMap
{
   const T2DataBlockLayout *layout;
   U32                      slots;  ///< the longest run found, for the log
   Vector<S16>              part;   ///< node -> slot * T2ImageParts + part,
                                    ///< or -1
};

static Vector<T2ImageMap *> sImageMaps(__FILE__, __LINE__);
static const T2ImageMap *sImages = NULL;

static const T2DataNode *nodeAt(const T2DataBlockLayout *layout, S32 at)
{
   return at >= 0 && U32(at) < layout->count ? &layout->nodes[at] : NULL;
}

/// A flag the body keeps the value of but does not branch on: both arms of it
/// go to the same place.
static bool isBareFlag(const T2DataNode *n)
{
   return n && n->op == OpFlag && n->bits == 1 && n->a == n->b;
}

   /// An image slot is fifteen nodes of one particular shape, in the order two
   /// independent readings of ShapeBase::unpackUpdate agree on.
static bool matchImageSlot(const T2DataBlockLayout *layout, S32 top,
                           S16 *parts)
{
   const T2DataNode *mask = nodeAt(layout, top);
   if(!mask || mask->op != OpFlag || mask->bits != 1 || mask->a == mask->b)
      return false;

   /// Where a slot the body left out carries on, which is where the slot it
   /// did carry has to end up as well.
   const S32 after = mask->a;

   const T2DataNode *hasBlock = nodeAt(layout, mask->b);
   if(!hasBlock || hasBlock->op != OpFlag || hasBlock->bits != 1)
      return false;

   const T2DataNode *blockId = nodeAt(layout, hasBlock->b);
   if(!blockId || blockId->op != OpDataBlockId || blockId->bits != 11 ||
      blockId->a != hasBlock->a)
      return false;

   const T2DataNode *hasSkin = nodeAt(layout, hasBlock->a);
   if(!hasSkin || hasSkin->op != OpFlag || hasSkin->bits != 1)
      return false;

   const T2DataNode *skinKind = nodeAt(layout, hasSkin->b);
   if(!skinKind || skinKind->op != OpFlag || skinKind->bits != 1)
      return false;

   const T2DataNode *skinName = nodeAt(layout, skinKind->a);
   if(!skinName || skinName->op != OpString || skinName->a != hasSkin->a)
      return false;

   const T2DataNode *skinTag = nodeAt(layout, skinKind->b);
   if(!skinTag || skinTag->op != OpRaw || skinTag->bits != 10 ||
      skinTag->a != hasSkin->a)
      return false;

   S32 flag[5];
   S32 walk = hasSkin->a;
   for(U32 i = 0; i < 5; i++)
   {
      const T2DataNode *n = nodeAt(layout, walk);
      if(!isBareFlag(n))
         return false;
      flag[i] = walk;
      walk = n->a;
   }

   const T2DataNode *fireCount = nodeAt(layout, walk);
   if(!fireCount || fireCount->op != OpRaw || fireCount->bits != 3)
      return false;
   const S32 fireCountAt = walk;

   const T2DataNode *initial = nodeAt(layout, fireCount->a);
   if(!initial || initial->op != OpInitial || initial->a != after)
      return false;

   const T2DataNode *extra = nodeAt(layout, initial->b);
   if(!isBareFlag(extra) || extra->a != after)
      return false;

   parts[T2ImageMask]      = S16(top);
   parts[T2ImageHasBlock]  = S16(mask->b);
   parts[T2ImageBlockId]   = S16(hasBlock->b);
   parts[T2ImageHasSkin]   = S16(hasBlock->a);
   parts[T2ImageSkinKind]  = S16(hasSkin->b);
   parts[T2ImageSkinName]  = S16(skinKind->a);
   parts[T2ImageSkinTag]   = S16(skinKind->b);
   parts[T2ImageTrigger]   = S16(flag[0]);
   parts[T2ImageLoaded]    = S16(flag[1]);
   parts[T2ImageAmmo]      = S16(flag[2]);
   parts[T2ImageWet]       = S16(flag[3]);
   parts[T2ImageTarget]    = S16(flag[4]);
   parts[T2ImageFireCount] = S16(fireCountAt);
   parts[T2ImageInitial]   = S16(fireCount->a);
   parts[T2ImageExtra]     = S16(initial->b);
   return true;
}

   /// The slots run one into the next: a slot's unread arm is the next slot's
   /// first node.
static const T2ImageMap *resolveImages(const T2DataBlockLayout *layout)
{
   for(U32 i = 0; i < sImageMaps.size(); i++)
      if(sImageMaps[i]->layout == layout)
         return sImageMaps[i];

   T2ImageMap *map = new T2ImageMap;
   map->layout = layout;
   map->slots = 0;
   map->part.setSize(layout->count);
   for(U32 i = 0; i < layout->count; i++)
      map->part[i] = -1;

   Vector<S16> parts(__FILE__, __LINE__);
   parts.setSize(layout->count * T2ImageParts);

   Vector<bool> isSlot(__FILE__, __LINE__);
   isSlot.setSize(layout->count);
   for(U32 i = 0; i < layout->count; i++)
      isSlot[i] = matchImageSlot(layout, S32(i), &parts[i * T2ImageParts]);

   for(U32 i = 0; i < layout->count; i++)
   {
      if(!isSlot[i])
         continue;

      // A run's first block is one no other block runs into.
      bool head = true;
      for(U32 j = 0; j < layout->count && head; j++)
         if(isSlot[j] && layout->nodes[j].a == S32(i))
            head = false;
      if(!head)
         continue;

      U32 slot = 0;
      for(S32 at = S32(i);
          slot < MaxImages && at >= 0 && U32(at) < layout->count && isSlot[at];
          at = layout->nodes[at].a, slot++)
         for(U32 p = 0; p < T2ImageParts; p++)
            map->part[parts[at * T2ImageParts + p]] =
               S16(slot * T2ImageParts + p);

      if(slot > map->slots)
         map->slots = slot;
   }

   if(map->slots)
      Con::printf("T2 layout: %s carries %d image slots", layout->name,
                  map->slots);

   sImageMaps.push_back(map);
   return map;
}

enum T2ThreadPart
{
   T2ThreadMask,
   T2ThreadSequence,
   T2ThreadState,
   T2ThreadForward,
   T2ThreadAtEnd,

   T2ThreadParts
};

struct T2ThreadMap
{
   const T2DataBlockLayout *layout;
   U32                      slots;
   Vector<S16>              part;
};

static Vector<T2ThreadMap *> sThreadMaps(__FILE__, __LINE__);
static const T2ThreadMap *sThreads = NULL;

static bool isValue(const T2DataNode *n, U32 bits)
{
   return n && n->bits == bits &&
          (n->op == OpInt || n->op == OpRaw || n->op == OpFloat ||
           n->op == OpSignedFloat);
}

static bool matchThreadSlot(const T2DataBlockLayout *layout, S32 top,
                            S16 *parts)
{
   const T2DataNode *mask = nodeAt(layout, top);
   if(!mask || mask->op != OpFlag || mask->bits != 1 || mask->a == mask->b)
      return false;

   const S32 after = mask->a;

   const T2DataNode *sequence = nodeAt(layout, mask->b);
   if(!isValue(sequence, 5))
      return false;

   const T2DataNode *state = nodeAt(layout, sequence->a);
   if(!isValue(state, 2))
      return false;

   const T2DataNode *forward = nodeAt(layout, state->a);
   if(!isBareFlag(forward))
      return false;

   const T2DataNode *atEnd = nodeAt(layout, forward->a);
   if(!isBareFlag(atEnd) || atEnd->a != after)
      return false;

   parts[T2ThreadMask]     = S16(top);
   parts[T2ThreadSequence] = S16(mask->b);
   parts[T2ThreadState]    = S16(sequence->a);
   parts[T2ThreadForward]  = S16(state->a);
   parts[T2ThreadAtEnd]    = S16(forward->a);
   return true;
}

static const T2ThreadMap *resolveThreads(const T2DataBlockLayout *layout)
{
   for(U32 i = 0; i < sThreadMaps.size(); i++)
      if(sThreadMaps[i]->layout == layout)
         return sThreadMaps[i];

   T2ThreadMap *map = new T2ThreadMap;
   map->layout = layout;
   map->slots = 0;
   map->part.setSize(layout->count);
   for(U32 i = 0; i < layout->count; i++)
      map->part[i] = -1;

   Vector<S16> parts(__FILE__, __LINE__);
   parts.setSize(layout->count * T2ThreadParts);

   Vector<bool> isSlot(__FILE__, __LINE__);
   isSlot.setSize(layout->count);
   for(U32 i = 0; i < layout->count; i++)
      isSlot[i] = matchThreadSlot(layout, S32(i), &parts[i * T2ThreadParts]);

   for(U32 i = 0; i < layout->count; i++)
   {
      if(!isSlot[i])
         continue;

      bool head = true;
      for(U32 j = 0; j < layout->count && head; j++)
         if(isSlot[j] && layout->nodes[j].a == S32(i))
            head = false;
      if(!head)
         continue;

      U32 slot = 0;
      for(S32 at = S32(i);
          slot < MaxThreads && at >= 0 && U32(at) < layout->count && isSlot[at];
          at = layout->nodes[at].a, slot++)
         for(U32 p = 0; p < T2ThreadParts; p++)
            map->part[parts[at * T2ThreadParts + p]] =
               S16(slot * T2ThreadParts + p);

      if(slot > map->slots)
         map->slots = slot;
   }

   if(map->slots)
      Con::printf("T2 layout: %s carries %d animation threads", layout->name,
                  map->slots);

   sThreadMaps.push_back(map);
   return map;
}

enum T2DamagePart
{
   T2DamageLevel,
   T2DamageState,
   T2DamageBlowApart,
   T2DamageDirPhi,
   T2DamageDirTheta,

   T2DamageParts
};

struct T2DamageMap
{
   const T2DataBlockLayout *layout;
   bool                     found;
   S16                      part[T2DamageParts];
};

static Vector<T2DamageMap *> sDamageMaps(__FILE__, __LINE__);
static const T2DamageMap *sDamage = NULL;

static bool matchDamage(const T2DataBlockLayout *layout, S32 top, S16 *parts)
{
   const T2DataNode *level = nodeAt(layout, top);
   if(!isValue(level, 6))
      return false;

   const T2DataNode *state = nodeAt(layout, level->a);
   if(!isValue(state, 2))
      return false;

   const T2DataNode *blowApart = nodeAt(layout, state->a);
   if(!isBareFlag(blowApart))
      return false;

   const T2DataNode *phi = nodeAt(layout, blowApart->a);
   if(!phi)
      return false;

   S16 theta = -1;
   if(isValue(phi, 17))
      ;
   else if(isValue(phi, 9))
   {
      const T2DataNode *rest = nodeAt(layout, phi->a);
      if(!isValue(rest, 8))
         return false;
      theta = S16(phi->a);
   }
   else
      return false;

   parts[T2DamageLevel]     = S16(top);
   parts[T2DamageState]     = S16(level->a);
   parts[T2DamageBlowApart] = S16(state->a);
   parts[T2DamageDirPhi]    = S16(blowApart->a);
   parts[T2DamageDirTheta]  = theta;

   return true;
}

static const T2DamageMap *resolveDamage(const T2DataBlockLayout *layout)
{
   for(U32 i = 0; i < sDamageMaps.size(); i++)
      if(sDamageMaps[i]->layout == layout)
         return sDamageMaps[i];

   T2DamageMap *map = new T2DamageMap;
   map->layout = layout;
   map->found = false;
   for(U32 p = 0; p < T2DamageParts; p++)
      map->part[p] = -1;

   S16 parts[T2DamageParts];
   U32 blocks = 0;
   for(U32 i = 0; i < layout->count; i++)
      if(matchDamage(layout, S32(i), parts))
      {
         blocks++;
         if(!map->found)
         {
            map->found = true;
            for(U32 p = 0; p < T2DamageParts; p++)
               map->part[p] = parts[p];
         }
      }

   if(blocks > 1)
      Con::warnf("T2 layout: %s has %d blocks shaped like ShapeBase's damage; "
                 "the first is being taken", layout->name, blocks);

   sDamageMaps.push_back(map);
   return map;
}

static bool damageAt(const T2DataBlockLayout *layout, S32 at, U32 *part)
{
   if(!sDamage || sDamage->layout != layout || !sDamage->found || at < 0)
      return false;

   for(U32 p = 0; p < T2DamageParts; p++)
      if(sDamage->part[p] == S16(at))
      {
         *part = p;
         return true;
      }

   return false;
}

static F32 sDamagePhi = 0.0f;

static void noteDamage(U32 part, U32 word, U32 bits)
{
   switch(part)
   {
      case T2DamageLevel:
         sBody.hasDamage = true;
         sBody.damage = t2Float(word, bits);
         break;

      case T2DamageState:
         sBody.hasDamageState = true;
         sBody.damageState = word;
         break;

      case T2DamageDirPhi:
         if(bits == 17)
         {
            sBody.hasDamageDir = true;
            sBody.damageDir = normalVector(word, 8);
         }
         else
            sDamagePhi = signedFloatOf(word, bits) * M_PI_F;
         break;

      case T2DamageDirTheta:
      {
         const F32 theta = signedFloatOf(word, bits) * M_HALFPI_F;
         sBody.hasDamageDir = true;
         sBody.damageDir.set(mSin(sDamagePhi) * mCos(theta),
                             mCos(sDamagePhi) * mCos(theta), mSin(theta));
         break;
      }

      default:
         break;
   }
}

enum T2ShieldPart
{
   T2ShieldNormal,                  ///< the whole normal, or its phi alone
   T2ShieldTheta,
   T2ShieldEnergy,
   T2ShieldFlag,                    ///< set when a shield turned a hit away

   T2ShieldParts
};

struct T2ShieldMap
{
   const T2DataBlockLayout *layout;
   bool                     found;
   S16                      part[T2ShieldParts];
};

static Vector<T2ShieldMap *> sShieldMaps(__FILE__, __LINE__);
static const T2ShieldMap *sShield = NULL;

/// ShapeBase::unpackUpdate (0x005efada) reads a flag, and under it a second
/// that picks between a third flag and the shield's normal and energy, after
/// either of which the body goes on in the same place.
static bool matchShield(const T2DataBlockLayout *layout, S32 top, S16 *parts)
{
   const T2DataNode *pick = nodeAt(layout, top);
   if(!pick || pick->op != OpFlag || pick->bits != 1 || pick->a == pick->b)
      return false;

   const T2DataNode *normal = nodeAt(layout, pick->a);
   if(!normal)
      return false;

   S16 theta = -1;
   const T2DataNode *energy = NULL;
   if(isValue(normal, 17))
      energy = nodeAt(layout, normal->a);
   else if(isValue(normal, 9))
   {
      const T2DataNode *rest = nodeAt(layout, normal->a);
      if(!isValue(rest, 8))
         return false;
      theta = S16(normal->a);
      energy = nodeAt(layout, rest->a);
   }
   if(!isValue(energy, 5))
      return false;

   const T2DataNode *other = nodeAt(layout, pick->b);
   if(!isBareFlag(other) || other->a != energy->a)
      return false;

   // The flag that says a shield is there is the one whose set arm is this
   // block: it reads the normal and energy only when it is set.
   S16 outer = S16(top);
   for(U32 i = 0; i < layout->count; i++)
   {
      const T2DataNode *n = nodeAt(layout, S32(i));
      if(n && n->op == OpFlag && n->b == top && n->a != top)
      {
         outer = S16(i);
         break;
      }
   }
   parts[T2ShieldFlag]   = outer;
   parts[T2ShieldNormal] = S16(pick->a);
   parts[T2ShieldTheta]  = theta;
   parts[T2ShieldEnergy] = theta >= 0 ? S16(nodeAt(layout, theta)->a)
                                      : S16(normal->a);
   return true;
}

static const T2ShieldMap *resolveShield(const T2DataBlockLayout *layout)
{
   for(U32 i = 0; i < sShieldMaps.size(); i++)
      if(sShieldMaps[i]->layout == layout)
         return sShieldMaps[i];

   T2ShieldMap *map = new T2ShieldMap;
   map->layout = layout;
   map->found = false;
   for(U32 p = 0; p < T2ShieldParts; p++)
      map->part[p] = -1;

   S16 parts[T2ShieldParts];
   U32 blocks = 0;
   for(U32 i = 0; i < layout->count; i++)
      if(matchShield(layout, S32(i), parts))
      {
         blocks++;
         if(!map->found)
         {
            map->found = true;
            for(U32 p = 0; p < T2ShieldParts; p++)
               map->part[p] = parts[p];
         }
      }

   if(blocks > 1)
      Con::warnf("T2 layout: %s has %d blocks shaped like ShapeBase's shield; "
                 "the first is being taken", layout->name, blocks);

   sShieldMaps.push_back(map);
   return map;
}

static bool shieldAt(const T2DataBlockLayout *layout, S32 at, U32 *part)
{
   if(!sShield || sShield->layout != layout || !sShield->found || at < 0)
      return false;

   for(U32 p = 0; p < T2ShieldParts; p++)
      if(sShield->part[p] == S16(at))
      {
         *part = p;
         return true;
      }

   return false;
}

static F32 sShieldPhi = 0.0f;

static void noteShield(U32 part, U32 word, U32 bits)
{
   switch(part)
   {
      case T2ShieldNormal:
         if(bits == 17)
            sBody.shieldNormal = normalVector(word, 8);
         else
            sShieldPhi = signedFloatOf(word, bits) * M_PI_F;
         break;

      case T2ShieldTheta:
      {
         const F32 theta = signedFloatOf(word, bits) * M_HALFPI_F;
         sBody.shieldNormal.set(mSin(sShieldPhi) * mCos(theta),
                                mCos(sShieldPhi) * mCos(theta), mSin(theta));
         break;
      }

      case T2ShieldEnergy:
         sBody.hasShield = true;
         sBody.shieldEnergy = t2Float(word, bits);
         break;

      default:
         break;
   }
}

/// The blocks every shape's body shares whatever its class adds around them:
/// the target GameBase reads, and the invincibility and mount ShapeBase ends
/// on.
enum T2ShapePart
{
   T2TargetChanged,
   T2TargetHere,
   T2TargetId,
   T2InvincibleHere,
   T2InvincibleTime,
   T2InvincibleSpeed,
   T2MountChanged,
   T2Mounted,
   T2MountGhost,
   T2MountNode,

   T2ShapeParts
};

struct T2ShapeMap
{
   const T2DataBlockLayout *layout;
   Vector<S16>              part;   ///< node -> part, or -1
};

static Vector<T2ShapeMap *> sShapeMaps(__FILE__, __LINE__);
static const T2ShapeMap *sShape = NULL;

/// A value read as a plain run of bits, which is how retail reads an id, a
/// node and a float it sends whole.
static bool isWord(const T2DataNode *n, U32 bits)
{
   return n && n->bits == bits && (n->op == OpInt || n->op == OpRaw);
}

static bool isBranch(const T2DataNode *n)
{
   return n && n->op == OpFlag && n->bits == 1 && n->a != n->b;
}

   /// GameBase::unpackUpdate (0x5e3426): a flag for a change, a flag for there
   /// being a target at all, then its id, with every clear arm landing past it.
static bool matchTarget(const T2DataBlockLayout *layout, S32 top, S16 *parts)
{
   const T2DataNode *changed = nodeAt(layout, top);
   if(!isBranch(changed))
      return false;

   const T2DataNode *here = nodeAt(layout, changed->b);
   if(!isBranch(here) || here->a != changed->a)
      return false;

   // HH: Modified for Tribes 2 compatibility. Some recoveries read the id as
   // a branch on its value, both of whose arms land past the block (a
   // FireballAtmosphere's, a force field's, a beam's).
   const T2DataNode *id = nodeAt(layout, here->b);
   const bool idWord = isWord(id, 9) && id->a == changed->a;
   const bool idBranch = id && id->op == OpReadBr && id->bits == 9 &&
                         layout->select && id->a >= 0 &&
                         layout->select[id->a] == changed->a &&
                         layout->select[id->a + 1] == changed->a;
   if(!idWord && !idBranch)
      return false;

   parts[T2TargetChanged] = S16(top);
   parts[T2TargetHere]    = S16(changed->b);
   parts[T2TargetId]      = S16(here->b);
   return true;
}

   /// The two blocks ShapeBase::unpackUpdate ends on, one straight after the
   /// other: the invincibility's time and speed behind a flag (0x5efbe5), then
   /// the mount (0x5efc26), which is a flag for a change, a flag for being
   /// mounted at all, the mount's ghost index and the node. Either alone is
   /// too plain a shape to be sure of; together they occur once per class.
static bool matchShapeTail(const T2DataBlockLayout *layout, S32 top,
                           S16 *parts)
{
   const T2DataNode *invincible = nodeAt(layout, top);
   if(!isBranch(invincible))
      return false;

   const T2DataNode *time = nodeAt(layout, invincible->b);
   if(!isWord(time, 32))
      return false;

   const T2DataNode *speed = nodeAt(layout, time->a);
   if(!isWord(speed, 32) || speed->a != invincible->a)
      return false;

   const S32 mountAt = invincible->a;
   const T2DataNode *changed = nodeAt(layout, mountAt);
   if(!isBranch(changed))
      return false;

   const T2DataNode *mounted = nodeAt(layout, changed->b);
   if(!isBranch(mounted) || mounted->a != changed->a)
      return false;

   const T2DataNode *ghost = nodeAt(layout, mounted->b);
   if(!isWord(ghost, 10))
      return false;

   const T2DataNode *node = nodeAt(layout, ghost->a);
   if(!isWord(node, 5) || node->a != changed->a)
      return false;

   parts[T2InvincibleHere]  = S16(top);
   parts[T2InvincibleTime]  = S16(invincible->b);
   parts[T2InvincibleSpeed] = S16(time->a);
   parts[T2MountChanged]    = S16(mountAt);
   parts[T2Mounted]         = S16(changed->b);
   parts[T2MountGhost]      = S16(mounted->b);
   parts[T2MountNode]       = S16(ghost->a);
   return true;
}

/// Whether the target block starting at a change flag reads its id as a
/// branch on its value rather than as a plain word.
static bool targetIdIsBranch(const T2DataBlockLayout *layout, S32 changedAt)
{
   const T2DataNode *changed = nodeAt(layout, changedAt);
   const T2DataNode *here = changed ? nodeAt(layout, changed->b) : NULL;
   const T2DataNode *id = here ? nodeAt(layout, here->b) : NULL;
   return id && id->op == OpReadBr;
}

static const T2ShapeMap *resolveShape(const T2DataBlockLayout *layout)
{
   for(U32 i = 0; i < sShapeMaps.size(); i++)
      if(sShapeMaps[i]->layout == layout)
         return sShapeMaps[i];

   T2ShapeMap *map = new T2ShapeMap;
   map->layout = layout;
   map->part.setSize(layout->count);
   for(U32 i = 0; i < layout->count; i++)
      map->part[i] = -1;

   S16 parts[T2ShapeParts];
   U32 targets = 0;
   U32 tails = 0;
   S32 mountAt = -1;
   for(U32 i = 0; i < layout->count; i++)
   {
      for(U32 p = 0; p < T2ShapeParts; p++)
         parts[p] = -1;

      if(matchTarget(layout, S32(i), parts))
         targets++;

      // Two tails would be two mounts to choose between, and nothing to
      // choose by, so only the first one counts.
      if(matchShapeTail(layout, S32(i), parts) && !tails++)
         mountAt = parts[T2MountChanged];
      else
         for(U32 p = T2InvincibleHere; p <= T2MountNode; p++)
            parts[p] = -1;

      for(U32 p = 0; p < T2ShapeParts; p++)
         if(parts[p] >= 0)
            map->part[parts[p]] = S16(p);
   }

   if(tails > 1)
      Con::warnf("T2 layout: %s has %d blocks shaped like ShapeBase's "
                 "invincibility and mount; the first is being taken",
                 layout->name, tails);
   if(mountAt >= 0)
      Con::printf("T2 layout: %s carries a mount at node %d", layout->name,
                  mountAt);

   sShapeMaps.push_back(map);
   return map;
}

static bool shapeAt(const T2DataBlockLayout *layout, S32 at, U32 *part)
{
   if(!sShape || sShape->layout != layout || at < 0 ||
      U32(at) >= sShape->part.size())
      return false;

   const S16 what = sShape->part[at];
   if(what < 0)
      return false;

   *part = U32(what);
   return true;
}

/// The nodes of one of ShapeBase's sound slots.
enum T2SoundPart
{
   T2SoundChanged,
   T2SoundPlay,
   T2SoundProfile,

   T2SoundParts
};

struct T2SoundMap
{
   const T2DataBlockLayout *layout;
   Vector<S16>              part;   ///< node -> slot * T2SoundParts + part,
                                    ///< or -1
};

static Vector<T2SoundMap *> sSoundMaps(__FILE__, __LINE__);
static const T2SoundMap *sSounds = NULL;

   /// ShapeBase::unpackUpdate (0x5ef2a3): a flag for the block, then for each
   /// of the four slots a flag for a change, a flag for playing and the
   /// profile's id, every clear arm landing on the next slot and the last
   /// slot's on the block's own clear arm. The recovery calls the id an int
   /// in some classes and a datablock id in others; it is read whole either
   /// way.
static bool matchSounds(const T2DataBlockLayout *layout, S32 top, S16 *parts)
{
   const T2DataNode *mask = nodeAt(layout, top);
   if(!isBranch(mask))
      return false;

   S32 at = mask->b;
   for(U32 slot = 0; slot < MaxSounds; slot++)
   {
      const T2DataNode *changed = nodeAt(layout, at);
      if(!isBranch(changed))
         return false;

      const T2DataNode *play = nodeAt(layout, changed->b);
      if(!isBranch(play) || play->a != changed->a)
         return false;

      const T2DataNode *profile = nodeAt(layout, play->b);
      if(!profile || profile->a != changed->a ||
         !(isWord(profile, 11) ||
           (profile->op == OpDataBlockId && profile->bits == 11)))
         return false;

      parts[slot * T2SoundParts + T2SoundChanged] = S16(at);
      parts[slot * T2SoundParts + T2SoundPlay]    = S16(changed->b);
      parts[slot * T2SoundParts + T2SoundProfile] = S16(play->b);
      at = changed->a;
   }

   return at == mask->a;
}

static const T2SoundMap *resolveSounds(const T2DataBlockLayout *layout)
{
   for(U32 i = 0; i < sSoundMaps.size(); i++)
      if(sSoundMaps[i]->layout == layout)
         return sSoundMaps[i];

   T2SoundMap *map = new T2SoundMap;
   map->layout = layout;
   map->part.setSize(layout->count);
   for(U32 i = 0; i < layout->count; i++)
      map->part[i] = -1;

   S16 parts[MaxSounds * T2SoundParts];
   U32 blocks = 0;
   for(U32 i = 0; i < layout->count; i++)
   {
      // Two blocks would be two sets of slots to choose between, and nothing
      // to choose by, so only the first one counts.
      if(!matchSounds(layout, S32(i), parts) || blocks++)
         continue;

      for(U32 p = 0; p < MaxSounds * T2SoundParts; p++)
         map->part[parts[p]] = S16(p);
   }

   if(blocks > 1)
      Con::warnf("T2 layout: %s has %d blocks shaped like ShapeBase's sound "
                 "slots; the first is being taken", layout->name, blocks);
   else if(blocks)
      Con::printf("T2 layout: %s carries %d sound slots", layout->name,
                  MaxSounds);

   sSoundMaps.push_back(map);
   return map;
}

static bool soundAt(const T2DataBlockLayout *layout, S32 at, U32 *slot,
                    U32 *part)
{
   if(!sSounds || sSounds->layout != layout || at < 0 ||
      U32(at) >= sSounds->part.size())
      return false;

   const S16 what = sSounds->part[at];
   if(what < 0)
      return false;

   *slot = U32(what) / T2SoundParts;
   *part = U32(what) % T2SoundParts;
   return true;
}

/// The nodes of the tail Vehicle::unpackUpdate adds to ShapeBase's body, and
/// of what a hover or flying vehicle reads after it.
enum T2VehiclePart
{
   T2VehicleJetting,
   T2VehicleControlled,
   T2VehicleSteering,
   T2VehicleMoveRotHere = T2VehicleSteering + 2,
   T2VehicleMoveRot     = T2VehicleMoveRotHere + 3,
   T2VehicleMoveAxis    = T2VehicleMoveRot + 3,
   T2VehicleFreeLook    = T2VehicleMoveAxis + 3,
   T2VehicleTrigger,
   T2VehicleFrozen      = T2VehicleTrigger + 6,
   T2VehiclePositionHere,
   T2VehiclePosition,
   T2VehicleWord,
   T2VehicleEnergyHere  = T2VehicleWord + 10,
   T2VehicleEnergy,
   T2VehicleCreateHeight,
   T2VehicleThrust,
   T2VehicleBraking,
   T2VehicleWheelsHere,
   T2VehicleWheelWord,

   T2VehicleParts       = T2VehicleWheelWord + 3
};

struct T2VehicleMap
{
   const T2DataBlockLayout *layout;
   Vector<S16>              part;   ///< node -> part, or -1
};

static Vector<T2VehicleMap *> sVehicleMaps(__FILE__, __LINE__);
static const T2VehicleMap *sVehicle = NULL;

   /// WheeledVehicle::unpackUpdate (0x615a70), after Vehicle's: nothing for
   /// the connection's control object, else the brake, then a flag and, under
   /// it, three whole words for each of the datablock's wheels. Every way out
   /// lands where the read returns.
static void matchWheeledTail(const T2DataBlockLayout *layout, S32 top,
                             S16 *parts)
{
   const T2DataNode *control = nodeAt(layout, top);
   const T2DataNode *braking = nodeAt(layout, control->a);
   if(!isBareFlag(braking))
      return;

   const T2DataNode *wheelsHere = nodeAt(layout, braking->a);
   if(!isBranch(wheelsHere) || wheelsHere->a != control->b)
      return;

   const T2DataNode *count = nodeAt(layout, wheelsHere->b);
   if(!count || count->op != OpWheelCount)
      return;

   const T2DataNode *loop = nodeAt(layout, count->a);
   if(!loop || loop->op != OpLoop || loop->bits != count->b ||
      loop->a != wheelsHere->a)
      return;

   S16 words[3];
   S32 at = loop->b;
   for(U32 i = 0; i < 3; i++)
   {
      const T2DataNode *word = nodeAt(layout, at);
      if(!isWord(word, 32))
         return;
      words[i] = S16(at);
      at = word->a;
   }
   if(at != -1)
      return;

   parts[T2VehicleBraking]    = S16(control->a);
   parts[T2VehicleWheelsHere] = S16(braking->a);
   for(U32 i = 0; i < 3; i++)
      parts[T2VehicleWheelWord + i] = words[i];
}

   /// Vehicle::unpackUpdate (0x60dc30): jetting, then a flag that ends the
   /// tail when this client drives the vehicle, then two steering words of
   /// nine bits, the Move (0x601800), frozen, the position block behind its
   /// own flag -- a compressed point and ten whole words -- and the energy
   /// behind another. The controlled flag's set arm lands where the energy's
   /// arms do, since both are where Vehicle's read returns; that is what
   /// tells the tail's end from whatever a subclass reads next.
static bool matchVehicleTail(const T2DataBlockLayout *layout, S32 top,
                             S16 *parts)
{
   const T2DataNode *jetting = nodeAt(layout, top);
   if(!isBareFlag(jetting))
      return false;

   const T2DataNode *controlled = nodeAt(layout, jetting->a);
   if(!isBranch(controlled))
      return false;

   parts[T2VehicleJetting]    = S16(top);
   parts[T2VehicleControlled] = S16(jetting->a);

   S32 at = controlled->a;
   for(U32 i = 0; i < 2; i++)
   {
      const T2DataNode *steering = nodeAt(layout, at);
      if(!isWord(steering, 9))
         return false;
      parts[T2VehicleSteering + i] = S16(at);
      at = steering->a;
   }

   for(U32 i = 0; i < 3; i++)
   {
      const T2DataNode *here = nodeAt(layout, at);
      if(!isBranch(here))
         return false;

      const T2DataNode *rot = nodeAt(layout, here->b);
      if(!isWord(rot, 16) || rot->a != here->a)
         return false;

      parts[T2VehicleMoveRotHere + i] = S16(at);
      parts[T2VehicleMoveRot + i]     = S16(here->b);
      at = here->a;
   }

   for(U32 i = 0; i < 3; i++)
   {
      const T2DataNode *axis = nodeAt(layout, at);
      if(!isWord(axis, 6))
         return false;
      parts[T2VehicleMoveAxis + i] = S16(at);
      at = axis->a;
   }

   // freeLook, the six triggers, then frozen.
   for(U32 i = 0; i < 8; i++)
   {
      const T2DataNode *flag = nodeAt(layout, at);
      if(!isBareFlag(flag))
         return false;
      parts[T2VehicleFreeLook + i] = S16(at);
      at = flag->a;
   }

   const T2DataNode *positionHere = nodeAt(layout, at);
   if(!isBranch(positionHere))
      return false;

   const T2DataNode *position = nodeAt(layout, positionHere->b);
   if(!position || position->op != OpPoint)
      return false;

   parts[T2VehiclePositionHere] = S16(at);
   parts[T2VehiclePosition]     = S16(positionHere->b);

   S32 word = position->a;
   for(U32 i = 0; i < 10; i++)
   {
      const T2DataNode *n = nodeAt(layout, word);
      if(!isWord(n, 32))
         return false;
      parts[T2VehicleWord + i] = S16(word);
      word = n->a;
   }
   if(word != positionHere->a)
      return false;

   const T2DataNode *energyHere = nodeAt(layout, positionHere->a);
   if(!isBranch(energyHere))
      return false;

   const T2DataNode *energy = nodeAt(layout, energyHere->b);
   if(!isWord(energy, 8) || energy->a != energyHere->a ||
      energyHere->a != controlled->b)
      return false;

   parts[T2VehicleEnergyHere] = S16(positionHere->a);
   parts[T2VehicleEnergy]     = S16(energyHere->b);

   // HoverVehicle::unpackUpdate (0x617340) reads its thrust whether or not
   // Vehicle's returned early. FlyingVehicle's (0x6116a0) has a controlled
   // flag of its own ahead of createHeightOn and the thrust.
   const S32 next = energyHere->a;
   const T2DataNode *after = nodeAt(layout, next);
   if(isWord(after, 3))
      parts[T2VehicleThrust] = S16(next);
   else if(isBranch(after))
   {
      const T2DataNode *createHeight = nodeAt(layout, after->a);
      const T2DataNode *thrust =
         isBareFlag(createHeight) ? nodeAt(layout, createHeight->a) : NULL;
      if(isWord(thrust, 3) && thrust->a == after->b)
      {
         parts[T2VehicleCreateHeight] = S16(after->a);
         parts[T2VehicleThrust]       = S16(createHeight->a);
      }
   }
   else if(after && after->op == OpControlObject)
      matchWheeledTail(layout, next, parts);
   return true;
}

static const T2VehicleMap *resolveVehicle(const T2DataBlockLayout *layout)
{
   for(U32 i = 0; i < sVehicleMaps.size(); i++)
      if(sVehicleMaps[i]->layout == layout)
         return sVehicleMaps[i];

   T2VehicleMap *map = new T2VehicleMap;
   map->layout = layout;
   map->part.setSize(layout->count);
   for(U32 i = 0; i < layout->count; i++)
      map->part[i] = -1;

   S16 parts[T2VehicleParts];
   U32 tails = 0;
   S32 tailAt = -1;
   for(U32 i = 0; i < layout->count; i++)
   {
      for(U32 p = 0; p < T2VehicleParts; p++)
         parts[p] = -1;

      // Two tails would be two vehicles' states to choose between, and
      // nothing to choose by, so only the first one counts.
      if(!matchVehicleTail(layout, S32(i), parts) || tails++)
         continue;

      tailAt = S32(i);
      for(U32 p = 0; p < T2VehicleParts; p++)
         if(parts[p] >= 0)
            map->part[parts[p]] = S16(p);
   }

   if(tails > 1)
      Con::warnf("T2 layout: %s has %d blocks shaped like Vehicle's tail; "
                 "the first is being taken", layout->name, tails);
   else if(tails)
      Con::printf("T2 layout: %s carries a vehicle's tail at node %d",
                  layout->name, tailAt);

   sVehicleMaps.push_back(map);
   return map;
}

static bool vehicleAt(const T2DataBlockLayout *layout, S32 at, U32 *part)
{
   if(!sVehicle || sVehicle->layout != layout || at < 0 ||
      U32(at) >= sVehicle->part.size())
      return false;

   const S16 what = sVehicle->part[at];
   if(what < 0)
      return false;

   *part = U32(what);
   return true;
}

static bool threadAt(const T2DataBlockLayout *layout, S32 at, U32 *slot,
                     U32 *part)
{
   if(!sThreads || sThreads->layout != layout || at < 0 ||
      U32(at) >= sThreads->part.size())
      return false;

   const S16 what = sThreads->part[at];
   if(what < 0)
      return false;

   *slot = U32(what) / T2ThreadParts;
   *part = U32(what) % T2ThreadParts;
   return true;
}

/// The nodes of one image state, in the order the walk reaches them.
enum T2StatePart
{
   T2StateName,
   T2StateTransition,
   T2StateHasTimeout = T2StateTransition + ImageState::TransitionCount,
   T2StateTimeout,
   T2StateWaitForTimeout,
   T2StateFire,
   T2StateEjectShell,
   T2StateDirection,
   T2StateLoaded,
   T2StateSpin,
   T2StateRecoil,
   T2StateSound,
   T2StateSequenceSign,
   T2StateSequence,
   T2StateSequenceVisSign,
   T2StateSequenceVis,
   // HH: Added for Tribes 2 compatibility.
   T2StateShockwave,
   T2StateFifthFlag,
   T2StateEnergyDrain,
   T2StateRandomFlash,
   T2StateIgnoreLoaded,

   T2StateParts
};

/// Where an image datablock's states live in its graph.
struct T2StateMap
{
   const T2DataBlockLayout *layout;
   U32                      states;
   Vector<S16>              part;   ///< node -> state * T2StateParts + part,
                                    ///< or -1
   /// HH: the flag that reaches each state -> that state's number, or -1.
   /// A writer takes the first n of them and leaves the rest clear.
   Vector<S16>              head;
};

static Vector<T2StateMap *> sStateMaps(__FILE__, __LINE__);
static const T2StateMap *sStates = NULL;
static Vector<ImageState> sImageStates(__FILE__, __LINE__);

const Vector<ImageState> &lastImageStates()
{
   return sImageStates;
}

   /// A select whose cases all land together is a field rather than a branch.
static S32 selectValue(const T2DataBlockLayout *layout, S32 at, U32 bits)
{
   const T2DataNode *n = nodeAt(layout, at);
   if(!n || n->op != OpSelect || n->bits != bits || !layout->select || n->a < 0)
      return -1;

   const S16 to = layout->select[n->a];
   for(U32 i = 1; i < (1U << bits); i++)
      if(layout->select[n->a + i] != to)
         return -1;

   return to;
}

   /// Named by the shape of the block rather than by an index, with each field
   /// settled against retail's own datablock.
static bool matchImageState(const T2DataBlockLayout *layout, S32 top,
                            S16 *parts)
{
   const T2DataNode *name = nodeAt(layout, top);
   if(!name || name->op != OpString)
      return false;
   parts[T2StateName] = S16(top);

   S32 at = name->a;
   for(U32 i = 0; i < ImageState::TransitionCount; i++)
   {
      const S32 next = selectValue(layout, at, 5);
      if(next < 0)
         return false;
      parts[T2StateTransition + i] = S16(at);
      at = next;
   }

   // The timeout, behind the flag that says the state has one.
   const T2DataNode *hasTimeout = nodeAt(layout, at);
   if(!hasTimeout || hasTimeout->op != OpFlag || hasTimeout->bits != 1)
      return false;
   const T2DataNode *timeout = nodeAt(layout, hasTimeout->b);
   if(!timeout || timeout->op != OpRaw || timeout->bits != 32 ||
      timeout->a != hasTimeout->a)
      return false;
   parts[T2StateHasTimeout] = S16(at);
   parts[T2StateTimeout] = S16(hasTimeout->b);
   at = hasTimeout->a;

      // Six flags the body keeps the value of; two are the same in all 211 states
      // the game's 45 images carry.
   S16 flag[6];
   for(U32 i = 0; i < 6; i++)
   {
      const T2DataNode *n = nodeAt(layout, at);
      if(!isBareFlag(n))
         return false;
      flag[i] = S16(at);
      at = n->a;
   }
   parts[T2StateWaitForTimeout] = flag[0];
   parts[T2StateFire]           = flag[1];
   parts[T2StateEjectShell]     = flag[2];
   parts[T2StateDirection]      = flag[5];
   // HH: Added for Tribes 2 compatibility. stateShockwave, which only the
   // deployable barrels' Fire sets, and a flag retail sets in every state.
   parts[T2StateShockwave]      = flag[3];
   parts[T2StateFifthFlag]      = flag[4];

   // An energy drain, carried the way the timeout is.
   const T2DataNode *hasDrain = nodeAt(layout, at);
   if(!hasDrain || hasDrain->op != OpFlag || hasDrain->bits != 1)
      return false;
   const T2DataNode *drain = nodeAt(layout, hasDrain->b);
   if(!drain || drain->op != OpRaw || drain->bits != 32 ||
      drain->a != hasDrain->a)
      return false;
   // HH: Added for Tribes 2 compatibility. The flag in front of it is set
   // when the state drains anything (writeStateFlag).
   parts[T2StateEnergyDrain] = S16(hasDrain->b);
   at = hasDrain->a;

   for(U32 i = 0; i < 3; i++)
   {
      const S32 next = selectValue(layout, at, 3);
      if(next < 0)
         return false;
      parts[T2StateLoaded + i] = S16(at);
      at = next;
   }

      // The sound is the last thing in the block, four flags and an emitter
      // past the three selects.  A state is still a state without it, so a
      // shape that does not match leaves the sound unread rather than taking
      // the whole state machine down with it.
   for(U32 i = 0; i < 2; i++)
   {
      // A sequence index: a flag whose set arm is a sign and a magnitude.
      const T2DataNode *has = nodeAt(layout, at);
      if(!has || has->op != OpFlag || has->bits != 1)
         return true;

      const T2DataNode *sign = nodeAt(layout, has->b);
      if(!isBareFlag(sign))
         return true;

      const T2DataNode *magnitude = nodeAt(layout, sign->a);
      if(!magnitude || magnitude->op != OpInt || magnitude->a != has->a)
         return true;

      parts[T2StateSequenceSign + i * 2] = S16(has->b);
      parts[T2StateSequence + i * 2]     = S16(sign->a);

      at = has->a;
   }

   // HH: Modified for Tribes 2 compatibility. stateSequenceRandomFlash, then
   // stateIgnoreLoadedForReady: retail sets the first in the chaingun's Fire
   // alone and the second in the repair gun's Validate alone, as their
   // scripts do.
   for(U32 i = 0; i < 2; i++)
   {
      const T2DataNode *n = nodeAt(layout, at);
      if(!isBareFlag(n))
         return true;
      parts[i == 0 ? T2StateRandomFlash : T2StateIgnoreLoaded] = S16(at);
      at = n->a;
   }

   // An emitter: an id, how long it runs and the node it hangs off.
   const T2DataNode *hasEmitter = nodeAt(layout, at);
   if(!hasEmitter || hasEmitter->op != OpFlag || hasEmitter->bits != 1)
      return true;

   const T2DataNode *emitter = nodeAt(layout, hasEmitter->b);
   if(!emitter || emitter->op != OpDataBlockId)
      return true;

   const T2DataNode *emitterTime = nodeAt(layout, emitter->a);
   if(!emitterTime || emitterTime->op != OpRaw || emitterTime->bits != 32)
      return true;

   const T2DataNode *emitterNode = nodeAt(layout, emitterTime->a);
   if(!emitterNode || emitterNode->op != OpRaw || emitterNode->bits != 32 ||
      emitterNode->a != hasEmitter->a)
      return true;

   at = hasEmitter->a;

   const T2DataNode *hasSound = nodeAt(layout, at);
   if(!hasSound || hasSound->op != OpFlag || hasSound->bits != 1)
      return true;

   const T2DataNode *sound = nodeAt(layout, hasSound->b);
   if(!sound || sound->op != OpDataBlockId || sound->a != hasSound->a)
      return true;

   parts[T2StateSound] = S16(hasSound->b);

   return true;
}

   /// The flags that reach the states run one into the next, so a block's place
   /// in that run is its state number.
static const T2StateMap *resolveStates(const T2DataBlockLayout *layout)
{
   for(U32 i = 0; i < sStateMaps.size(); i++)
      if(sStateMaps[i]->layout == layout)
         return sStateMaps[i];

   T2StateMap *map = new T2StateMap;
   map->layout = layout;
   map->states = 0;
   map->part.setSize(layout->count);
   map->head.setSize(layout->count);
   for(U32 i = 0; i < layout->count; i++)
   {
      map->part[i] = -1;
      map->head[i] = -1;
   }

   Vector<S16> parts(__FILE__, __LINE__);
   parts.setSize(layout->count * T2StateParts);

   Vector<bool> isState(__FILE__, __LINE__);
   isState.setSize(layout->count);
   for(U32 i = 0; i < layout->count; i++)
      isState[i] = matchImageState(layout, S32(i), &parts[i * T2StateParts]);

   // The flags that reach them, which are the run the state number comes
   // from.
   Vector<S32> heads(__FILE__, __LINE__);
   for(U32 i = 0; i < layout->count; i++)
   {
      const T2DataNode &n = layout->nodes[i];
      if(n.op == OpFlag && n.bits == 1 && n.b >= 0 &&
         U32(n.b) < layout->count && isState[n.b])
         heads.push_back(S32(i));
   }

   for(U32 i = 0; i < heads.size(); i++)
   {
      bool first = true;
      for(U32 j = 0; j < heads.size() && first; j++)
         if(layout->nodes[heads[j]].a == heads[i])
            first = false;
      if(!first)
         continue;

      U32 state = 0;
      for(S32 at = heads[i];
          state < MaxImageStates && at >= 0 && U32(at) < layout->count &&
          layout->nodes[at].op == OpFlag && layout->nodes[at].b >= 0 &&
          U32(layout->nodes[at].b) < layout->count && isState[layout->nodes[at].b];
          at = layout->nodes[at].a, state++)
      {
         const S32 block = layout->nodes[at].b;
         map->head[at] = S16(state);
         for(U32 p = 0; p < T2StateParts; p++)
            map->part[parts[block * T2StateParts + p]] =
               S16(state * T2StateParts + p);
      }

      if(state > map->states)
         map->states = state;
   }

   if(map->states)
      Con::printf("T2 layout: %s carries %d image states", layout->name,
                  map->states);

   sStateMaps.push_back(map);
   return map;
}

/// Which state and field this node is, where it is one of a state's.
static bool stateAt(const T2DataBlockLayout *layout, S32 at, U32 *state,
                    U32 *part)
{
   if(!sStates || sStates->layout != layout || at < 0 ||
      U32(at) >= sStates->part.size())
      return false;

   const S16 what = sStates->part[at];
   if(what < 0)
      return false;

   *state = U32(what) / T2StateParts;
   *part = U32(what) % T2StateParts;
   return true;
}

// HH: Added for Tribes 2 compatibility.
/// Which state the flag at \a at reaches, where it reaches one.
static bool headAt(const T2DataBlockLayout *layout, S32 at, U32 *state)
{
   if(!sStates || sStates->layout != layout || at < 0 ||
      U32(at) >= sStates->head.size())
      return false;

   const S16 what = sStates->head[at];
   if(what < 0)
      return false;

   *state = U32(what);
   return true;
}

/// Which slot and field this node is, where it is one of an image slot's.
static bool imageAt(const T2DataBlockLayout *layout, S32 at, U32 *slot,
                    U32 *part)
{
   if(!sImages || sImages->layout != layout || at < 0 ||
      U32(at) >= sImages->part.size())
      return false;

   const S16 what = sImages->part[at];
   if(what < 0)
      return false;

   *slot = U32(what) / T2ImageParts;
   *part = U32(what) % T2ImageParts;
   return true;
}

/// HH: Added for Tribes 2 compatibility. A flag that announces a part a body
/// can carry: the mask of an image slot, a thread, a sound slot or a mount.
static bool isBodyMask(const T2DataBlockLayout *layout, S32 at)
{
   U32 slot, part;
   if(imageAt(layout, at, &slot, &part))
      return part == T2ImageMask;
   if(threadAt(layout, at, &slot, &part))
      return part == T2ThreadMask;
   if(soundAt(layout, at, &slot, &part))
      return part == T2SoundChanged;
   if(shapeAt(layout, at, &part) &&
      (part == T2MountChanged || part == T2InvincibleHere))
      return true;
   // The damage block's gate is the level, which a body carries when it has
   // any damage to send. The state and direction behind it are not gates.
   if(damageAt(layout, at, &part))
      return part == T2DamageLevel;

   // The shield's flag is the gate in front of its block, and a body carries
   // it only when a shield turned a hit away. Without it a shield's block sat
   // behind a gate no body could open, so the flash never went out.
   U32 shieldPart;
   if(shieldAt(layout, at, &shieldPart))
      return shieldPart == T2ShieldFlag;

   // The look block has no flag of its own that a body could set; its head
   // pitch is the first word under it, sent whenever the body carries a head.
   // The cloak block's first flag is whether the shape is cloaked, which a
   // body carries along with the fade behind it.
   const T2GhostFieldRow *row = fieldAt(layout, at);
   return row && (row->field == T2FieldHeadPitch ||
                  row->field == T2FieldCloaked);
}

/// Whether a body carries the part a node is, for the gate in front of it.
static bool bodyPartCarried(const T2DataBlockLayout *layout, S32 at,
                            bool *carried);

static bool writeBodyFlag(const T2DataBlockLayout *layout, S32 at, bool *set);

// HH: Added for Tribes 2 compatibility.
//
// Writing a body is reading one backwards: the same graph, with the values a
// datablock published put where the read walk would have taken them from. The
// only thing the graph does not say is which way to go at a flag the body does
// not keep the value of, because such a flag is there to say whether what is
// behind it follows at all. Those flags gate a run of value nodes that rejoins
// the clear arm -- ParticleData's node 1 is a flag over windCoefficient alone,
// node 8 a flag over the two spin bounds -- so the way to go is "set, if
// anything in the run is a field this datablock published".
//
// A flag over something that is not a plain run keeps its clear arm, which is
// what an unported class writes anyway. Nothing is silently dropped on that
// account: the walk is run once without a stream first, and a field that was
// published and does not come up says so.
namespace Plan
{
   static const T2DataBlockLayout *sFor = NULL;
   static U32    sPublished[(T2DbFieldCount + 31) / 32] = { 0 };
   static Vector<S16> sField(__FILE__, __LINE__);  ///< node -> field, or -1
   static Vector<U8>  sTakeSet(__FILE__, __LINE__);///< node -> take the set arm

   static bool published(U32 field)
   {
      return field < T2DbFieldCount &&
             (sPublished[field >> 5] & (1u << (field & 31))) != 0;
   }

   /// Everything reachable from \a from, up to a bound, which is how the
   /// two arms of a flag are told apart: what they share is not what either
   /// of them gates.
   static U32 reachable(const T2DataBlockLayout *layout, S32 from, S32 *out,
                        U32 room)
   {
      S32 stack[128];
      U32 depth = 0, count = 0;
      stack[depth++] = from;

      while(depth)
      {
         const S32 at = stack[--depth];
         if(at < 0 || U32(at) >= layout->count)
            continue;

         U32 i = 0;
         for(; i < count; i++)
            if(out[i] == at)
               break;
         if(i < count)
            continue;
         if(count >= room)
            return count;
         out[count++] = at;

         const T2DataNode &n = layout->nodes[at];
         if(n.op == OpEnd || n.op == OpEndBody)
            continue;

         if(n.op == OpSelect || n.op == OpReadBr)
         {
            if(!layout->select)
               continue;
            const U32 arms = n.op == OpReadBr ? 2u : 1u << n.bits;
            for(U32 arm = 0; arm < arms && depth < ELEMENTS(stack); arm++)
               stack[depth++] = layout->select[n.a + arm];
            continue;
         }

         if(depth < ELEMENTS(stack))
            stack[depth++] = n.a;
         if((n.op == OpFlag || n.op == OpLoop) && depth < ELEMENTS(stack))
            stack[depth++] = n.b;
      }

      return count;
   }

   /// Every node a gate's set arm reaches before the arm rejoins its clear
   /// arm, which is the block the gate says is there. False when the block is
   /// too large to walk, which a gate treats as holding nothing.
   static bool gateNodes(const T2DataBlockLayout *layout, S32 at,
                         Vector<S32> *out)
   {
      const T2DataNode &flag = layout->nodes[at];

      S32 shared[192];
      const U32 sharedCount = reachable(layout, flag.a, shared,
                                        ELEMENTS(shared));

      S32 stack[128];
      U32 depth = 0;
      stack[depth++] = flag.b;

      S32 seen[192];
      U32 seenCount = 0;

      while(depth)
      {
         const S32 walk = stack[--depth];
         if(walk < 0 || U32(walk) >= layout->count)
            continue;

         // Shared with the clear arm, so past where the two rejoin.
         U32 i = 0;
         for(; i < sharedCount; i++)
            if(shared[i] == walk)
               break;
         if(i < sharedCount)
            continue;

         for(i = 0; i < seenCount; i++)
            if(seen[i] == walk)
               break;
         if(i < seenCount)
            continue;
         if(seenCount >= ELEMENTS(seen))
            return false;
         seen[seenCount++] = walk;
         out->push_back(walk);

         const T2DataNode &n = layout->nodes[walk];
         if(n.op == OpEnd || n.op == OpEndBody)
            continue;

         if(n.op == OpSelect || n.op == OpReadBr)
         {
            if(!layout->select)
               return false;
            const U32 arms = n.op == OpReadBr ? 2u : 1u << n.bits;
            for(U32 arm = 0; arm < arms; arm++)
            {
               if(depth >= ELEMENTS(stack))
                  return false;
               stack[depth++] = layout->select[n.a + arm];
            }
            continue;
         }

         if(depth + 2 > ELEMENTS(stack))
            return false;
         stack[depth++] = n.a;
         if(n.op == OpFlag || n.op == OpLoop)
            stack[depth++] = n.b;
      }

      return true;
   }

   /// Whether anything the flag at \a at gates was published. What it gates is
   /// what its set arm reaches and its clear arm does not -- the two come back
   /// together somewhere, and everything from there on belongs to neither.
   /// A flag over one value and one over a whole block, as ShapeBaseData's hud
   /// images are, are both this.
   static bool gatesWanted(const T2DataBlockLayout *layout, S32 at)
   {
      const T2DataNode &flag = layout->nodes[at];

      S32 shared[192];
      const U32 sharedCount = reachable(layout, flag.a, shared,
                                        ELEMENTS(shared));

      S32 stack[128];
      U32 depth = 0;
      stack[depth++] = flag.b;

      S32 seen[192];
      U32 seenCount = 0;

      while(depth)
      {
         const S32 walk = stack[--depth];
         if(walk < 0 || U32(walk) >= layout->count)
            continue;

         // Shared with the clear arm, so past where the two rejoin.
         U32 i = 0;
         for(; i < sharedCount; i++)
            if(shared[i] == walk)
               break;
         if(i < sharedCount)
            continue;

         for(i = 0; i < seenCount; i++)
            if(seen[i] == walk)
               break;
         if(i < seenCount)
            continue;
         if(seenCount >= ELEMENTS(seen))
            return false;
         seen[seenCount++] = walk;

         if(U32(walk) < sField.size() && sField[walk] >= 0 &&
            published(U32(sField[walk])))
            return true;

         const T2DataNode &n = layout->nodes[walk];
         if(n.op == OpEnd || n.op == OpEndBody)
            continue;

         if(n.op == OpSelect || n.op == OpReadBr)
         {
            if(!layout->select)
               return false;
            const U32 arms = n.op == OpReadBr ? 2u : 1u << n.bits;
            for(U32 arm = 0; arm < arms; arm++)
            {
               if(depth >= ELEMENTS(stack))
                  return false;
               stack[depth++] = layout->select[n.a + arm];
            }
            continue;
         }

         if(depth + 2 > ELEMENTS(stack))
            return false;
         stack[depth++] = n.a;
         if(n.op == OpFlag || n.op == OpLoop)
            stack[depth++] = n.b;
      }

      return false;
   }

   /// HH: Added for Tribes 2 compatibility. The body-part masks behind each
   /// gate of one layout, worked out once for it: a gate in front of a block
   /// of ShapeBase's parts is set when the body carries one of them. Kept
   /// apart from the datablock plan above, which packet data and datablocks
   /// still use.
   struct GateParts
   {
      const T2DataBlockLayout *layout;
      Vector<Vector<S32> >     parts;
   };
   static Vector<GateParts *> sGateCaches(__FILE__, __LINE__);

   /// Worked out once per class and set of published fields, since every
   /// instance of a class publishes the same ones.
   static void resolve(const T2DataBlockLayout *layout)
   {
      U32 now[(T2DbFieldCount + 31) / 32] = { 0 };
      for(U32 i = 0; i < T2DbFieldCount; i++)
         if(sDbHas[i])
            now[i >> 5] |= 1u << (i & 31);

      if(sFor == layout && !dMemcmp(now, sPublished, sizeof(now)))
         return;

      sFor = layout;
      dMemcpy(sPublished, now, sizeof(sPublished));

      sField.setSize(layout->count);
      for(U32 i = 0; i < layout->count; i++)
         sField[i] = -1;
      for(U32 i = 0; i < sDbRowCount; i++)
         if(sDbRows[i]->node >= 0 && U32(sDbRows[i]->node) < layout->count)
            sField[sDbRows[i]->node] = S16(sDbRows[i]->field);

      sTakeSet.setSize(layout->count);
      for(U32 i = 0; i < layout->count; i++)
      {
         const T2DataNode &n = layout->nodes[i];
         sTakeSet[i] = n.op == OpFlag && isBranch(&n) &&
                       sField[i] < 0 && gatesWanted(layout, S32(i));
      }
   }

   /// HH: Added for Tribes 2 compatibility. Builds the gate table for a layout
   /// the first time it is asked for, and keeps it for the next body.
   static void resolveBodyGates(const T2DataBlockLayout *layout,
                                Vector<Vector<S32> > *parts)
   {
      parts->setSize(layout->count);
      for(U32 i = 0; i < layout->count; i++)
      {
         (*parts)[i].clear();
         const T2DataNode &n = layout->nodes[i];
         if(n.op != OpFlag || !isBranch(&n))
            continue;
         Vector<S32> nodes(__FILE__, __LINE__);
         if(!gateNodes(layout, S32(i), &nodes))
            continue;
         for(U32 j = 0; j < nodes.size(); j++)
            if(isBodyMask(layout, nodes[j]))
               (*parts)[i].push_back(nodes[j]);
      }
   }

   static const Vector<Vector<S32> > &gatePartsFor(
      const T2DataBlockLayout *layout)
   {
      for(U32 i = 0; i < sGateCaches.size(); i++)
         if(sGateCaches[i]->layout == layout)
            return sGateCaches[i]->parts;

      GateParts *cache = new GateParts;
      cache->layout = layout;
      resolveBodyGates(layout, &cache->parts);
      sGateCaches.push_back(cache);
      return cache->parts;
   }

   static S16 fieldAt(S32 at)
   {
      return at >= 0 && U32(at) < sField.size() ? sField[at] : -1;
   }

   static bool takeSet(S32 at)
   {
      return at >= 0 && U32(at) < sTakeSet.size() && sTakeSet[at];
   }

   /// HH: Added for Tribes 2 compatibility. Whether the body carries any part
   /// behind this gate. False for a gate with no body part behind it, which
   /// falls back to the datablock fields.
   static bool bodyGate(const T2DataBlockLayout *layout, S32 at, bool *set)
   {
      const Vector<Vector<S32> > &gates = gatePartsFor(layout);
      if(at < 0 || U32(at) >= gates.size() || gates[at].empty())
         return false;

      *set = false;
      const Vector<S32> &masks = gates[at];
      for(U32 i = 0; i < masks.size() && !*set; i++)
      {
         bool carried = false;
         if(bodyPartCarried(layout, masks[i], &carried) && carried)
            *set = true;
      }
      return true;
   }
}

// HH: Added for Tribes 2 compatibility.
/// The state and part a node belongs to, for the class whose layout is loaded.
static bool writeStateAt(S32 at, U32 *state, U32 *part)
{
   if(!sStates || sWriteStates.empty())
      return false;
   if(!stateAt(sStates->layout, at, state, part))
      return false;
   return *state < sWriteStates.size();
}

/// What a node of a published image state sends.
static bool writeStateWord(S32 at, U32 *word)
{
   U32 index, part;
   if(!writeStateAt(at, &index, &part))
      return false;

   const ImageState &state = sWriteStates[index];
   if(part == T2StateName)
   {
      *word = index < sWriteStateName.size() ? sWriteStateName[index] : 0;
      return true;
   }
   if(part >= T2StateTransition &&
      part < T2StateTransition + ImageState::TransitionCount)
   {
      // Nothing is zero; a way out is the state behind it.
      *word = U32(state.transition[part - T2StateTransition] + 1);
      return true;
   }

   switch(part)
   {
      case T2StateTimeout:        *word = t2WholeWord(state.timeout); return true;
      case T2StateLoaded:         *word = state.loaded;               return true;
      case T2StateSpin:           *word = state.spin;                 return true;
      case T2StateRecoil:         *word = state.recoil;               return true;
      case T2StateSound:
         *word = state.sound >= 0 ? U32(state.sound) : 0;
         return true;
      case T2StateSequence:
         *word = U32(state.sequence < 0 ? -state.sequence : state.sequence);
         return true;
      case T2StateSequenceVis:
         *word = U32(state.sequenceVis < 0 ? -state.sequenceVis
                                           : state.sequenceVis);
         return true;
      // HH: Added for Tribes 2 compatibility.
      case T2StateEnergyDrain:
         *word = t2WholeWord(state.energyDrain);
         return true;
      default:
         break;
   }

   return false;
}

/// Whether a flag of a published image state goes out set.
static bool writeStateFlag(S32 at, bool *set)
{
   U32 index, part;
   if(writeStateAt(at, &index, &part))
   {
      const ImageState &state = sWriteStates[index];
      switch(part)
      {
         case T2StateHasTimeout:    *set = state.hasTimeout;      return true;
         case T2StateWaitForTimeout:*set = state.waitForTimeout;  return true;
         case T2StateFire:          *set = state.fire;            return true;
         case T2StateEjectShell:    *set = state.ejectShell;      return true;
         case T2StateDirection:     *set = state.direction;       return true;
         case T2StateSequenceSign:  *set = state.sequence < 0;    return true;
         case T2StateSequenceVisSign:
            *set = state.sequenceVis < 0;
            return true;
         // HH: Added for Tribes 2 compatibility.
         case T2StateShockwave:     *set = state.shockwave;            return true;
         case T2StateFifthFlag:     *set = state.fifthFlag;            return true;
         case T2StateRandomFlash:   *set = state.sequenceRandomFlash;  return true;
         case T2StateIgnoreLoaded:  *set = state.ignoreLoadedForReady; return true;
         default:
            break;
      }
   }

   if(!sStates || at < 0 || U32(at) >= sStates->layout->count)
      return false;

   // The flag that reaches a state: the first n of them are the states this
   // datablock has, and the rest are left clear.
   U32 reaches;
   if(headAt(sStates->layout, at, &reaches))
   {
      *set = reaches < sWriteStates.size();
      return true;
   }

   // A flag over one of a state's own optional values -- a sequence index,
   // which the state keeps a sign and a magnitude for.
   const T2DataNode &n = sStates->layout->nodes[at];
   if(n.b >= 0 && writeStateAt(n.b, &index, &part))
   {
      const ImageState &state = sWriteStates[index];
      if(part == T2StateSequenceSign)    { *set = state.hasSequence;    return true; }
      if(part == T2StateSequenceVisSign) { *set = state.hasSequenceVis; return true; }
      // A state's sound is an id behind this flag; the flag is set when the
      // state has one, which is what the reader takes to start its sound.
      if(part == T2StateSound)           { *set = state.sound >= 0;     return true; }
      // HH: Added for Tribes 2 compatibility. The drain behind its flag.
      if(part == T2StateEnergyDrain)     { *set = state.hasEnergyDrain; return true; }
   }

   return false;
}

static bool writingFlight();
static bool writingShield();
static bool writingCloak();

/// Whether a flag goes out set: the value the body keeps there if it keeps
/// one, or whether the run behind it holds anything published.
static bool planTakesSet(S32 at)
{
   bool set;
   if(ghostFlagAt(at, &set))
      return set;
   // HH: Added for Tribes 2 compatibility. An interior's showTerrainInside
   // (node 32) and alarmState (node 52) go out clear, as a retail server sends
   // them. The default sent alarmState set, and a retail client crashes when a
   // second interior loads with it set.
   if(sGhostWalk && sFieldsLayout && (at == 32 || at == 52) &&
      !dStrcmp(((const T2DataBlockLayout *)sFieldsLayout)->name, "InteriorInstance"))
      return false;
   if(writeStateFlag(at, &set))
      return set;

   // A projectile's body names every flag it sends, and a flag it does not
   // name clears. The defaults below are the datablock write's table, which
   // a ghost walk inherits from whichever layout that write last resolved, so
   // a flight could take an impact arm by accident. An item flies too, and
   // its gates still open on the shape parts it carries (its damage and
   // threads), as a mine's deploy thread and its blast need.
   if(writingFlight())
      return Plan::bodyGate((const T2DataBlockLayout *)sFieldsLayout, at,
                            &set) && set;

   // A body that carries a shield is planned from its gates alone, as a flight
   // is: the plan is the last datablock write's, which does not name a ghost's
   // nodes, and it would set a flag on the way to the shield's block.
   // A cloak's block shares its outer gate with the shield's (Player's node
   // 64), so a body that carries one is planned the same way.
   const S16 field = writingShield() || writingCloak() ? S16(-1)
                                                       : Plan::fieldAt(at);
   if(field >= 0)
      return sDbHas[field] && writeWord(at) != 0;

   if(sGhostWalk &&
      Plan::bodyGate((const T2DataBlockLayout *)sFieldsLayout, at, &set))
      return set;

   // A ghost body does not inherit the take-set table: it belongs to whichever
   // datablock write resolved last, and its set arm can end the body early (a
   // Player's node 32 ends it), so the walk would drop the movement block.
   if(sGhostWalk)
      return false;

   return Plan::takeSet(at);
}

// HH: Added for Tribes 2 compatibility.
/// What a ghost body carries on the write side. A class fills the same Body a
/// read fills and the walk takes the values back out of it, so one
/// description of a class's state serves both directions.
static Body sWriteBody;
static bool sHasWriteBody = false;
static bool sWriteInitial = false;

/// Whether the ghost being written is a projectile's flight or impact, whose
/// body names every flag it sends.
static bool writingFlight()
{
   return sGhostWalk && sWriteBody.flightWords;
}

/// Whether the ghost being written carries a shield, whose walk is planned
/// from its gates alone (see planTakesSet).
static bool writingShield()
{
   return sGhostWalk && sWriteBody.hasShield;
}

/// HH: Added for Tribes 2 compatibility. Whether the ghost being written
/// carries its cloak block, which is planned from its gates as a shield is.
static bool writingCloak()
{
   return sGhostWalk && sWriteBody.hasCloaked;
}

/// The words a multi-word field still owes, in the order the body carries
/// them: a run is started by the node its field row names and taken by the
/// nodes the walk visits after it.
static U32 sWriteRun[16] = { 0 };
static U32 sWriteRunLeft = 0;

/// The words and strings a class's body carries in the order its layout
/// reads them, for a class whose reader takes them positionally rather than
/// by named node.
static Vector<U32> sWriteBodyWords(__FILE__, __LINE__);
static U32 sWriteBodyWordsTaken = 0;
/// The wheel words a vehicle's body has sent so far, three to a wheel.
static U32 sWriteWheelWords = 0;
/// The seek-point words a missile's body has sent so far, three to a point.
static U32 sWriteSeekWords = 0;
static Vector<String> sWriteBodyStrings(__FILE__, __LINE__);
static U32 sWriteBodyStringsTaken = 0;

void beginBody()
{
   sHasWriteBody = false;
   sWriteRunLeft = 0;
   sWriteBodyWords.clear();
   sWriteBodyWordsTaken = 0;
   sWriteWheelWords = 0;
   sWriteSeekWords = 0;
   sWriteBodyStrings.clear();
   sWriteBodyStringsTaken = 0;
}

void publishBody(const Body &body)
{
   sWriteBody = body;
   sHasWriteBody = true;
}

void publishBodyWord(U32 word)
{
   sWriteBodyWords.push_back(word);
}

void publishBodyString(const String &text)
{
   sWriteBodyStrings.push_back(text);
}

static U32 floatWord(F32 value)
{
   U32 word;
   dMemcpy(&word, &value, sizeof(word));
   return word;
}

/// The quaternion a body's rotation is sent as, which is its three axis parts
/// with the fourth taken from them and its sign sent as a flag.
static QuatF writeQuat()
{
   MatrixF m = sWriteBody.rotation;
   return QuatF(m);
}

// HH: Added for Tribes 2 compatibility. The inverses of what the reader takes
// back: the yaw as a share of a turn, the speed in thirty-seconds of a metre
// and the direction as normalVector(word, 10) reads it.

/// The heading a body's yaw goes out as, a share of a turn read back as
/// word / mask turns.
static U32 writeYawWord(U32 bits)
{
   const U32 mask = (1 << bits) - 1;
   const F32 yaw = sWriteBody.hasYaw ? sWriteBody.yaw : 0.0f;
   const F32 turns = yaw / M_2PI_F;
   const F32 share = turns - mFloor(turns);
   return t2ScaledWord(share, F64(mask), 0.5) & mask;
}

/// The speed a body's velocity goes out as, in thirty-seconds of a metre.
static U32 writeSpeedWord(U32 bits)
{
   const U32 mask = (1 << bits) - 1;
   const U32 word = t2ScaledWord(sWriteBody.velocity.len(), 32.0);
   return word > mask ? mask : word;
}

/// The direction of a body's velocity: a heading in the low eleven bits and an
/// elevation in the ten above them.
static U32 writeDirectionWord()
{
   const F32 len = sWriteBody.velocity.len();
   const Point3F dir = len > 0.0f ? sWriteBody.velocity * (1.0f / len)
                                  : Point3F(0.0f, 0.0f, 0.0f);

   const F32 phi   = mAtan2(dir.x, dir.y);
   const F32 theta = mAsin(mClampF(dir.z, -1.0f, 1.0f));
   return t2SignedFloatWord(phi / M_PI_F, 11) |
          (t2SignedFloatWord(theta / M_HALFPI_F, 10) << 11);
}

/// The angles a unit vector goes out as. The reader builds the vector as
/// (sin phi cos theta, cos phi cos theta, sin theta), so phi is its heading and
/// theta its elevation.
static void vectorAngles(const Point3F &v, F32 *phi, F32 *theta)
{
   const F32 len = v.len();
   const Point3F dir = len > 0.0f ? v * (1.0f / len) : Point3F(0.0f, 0.0f, 1.0f);

   *phi   = mAtan2(dir.x, dir.y);
   *theta = mAsin(mClampF(dir.z, -1.0f, 1.0f));
}

/// The point, velocity, explosion or impact a flight's body carries under a
/// field that names it as words, or NULL when it carries none.
static const Point3F *flightPoint(U32 field)
{
   if(!sWriteBody.flightWords)
      return NULL;

   switch(field)
   {
      case T2FieldPointWords:
         return sWriteBody.hasPosition ? &sWriteBody.position : NULL;
      case T2FieldVelocityWords:
         return sWriteBody.hasVelocity ? &sWriteBody.velocity : NULL;
      case T2FieldExplodeWords:
         return sWriteBody.hasExplodePoint ? &sWriteBody.explodePoint : NULL;
      case T2FieldImpactWords:
         return sWriteBody.hasImpactNormal ? &sWriteBody.impactNormal : NULL;
      case T2FieldInheritedVel:
         return sWriteBody.hasInheritedVel ? &sWriteBody.inheritedVel : NULL;
      default:
         return NULL;
   }
}

/// Whether the node starts a run of words the body has, and with what.
static bool ghostRunAt(S32 at)
{
   const T2DataBlockLayout *layout = (const T2DataBlockLayout *)sFieldsLayout;
   const T2GhostFieldRow *row = layout ? fieldAt(layout, at) : NULL;
   if(!row || !sHasWriteBody)
      return false;

   const U32 words = t2FieldWords(row->field);
   if(!words || words > ELEMENTS(sWriteRun))
      return false;

   switch(row->field)
   {
      case T2FieldTransform:
      {
         // The reader takes the sixteen words in the matrix's own order, so
         // they go out in that order too; without them it reads a zero matrix.
         if(!sWriteBody.hasRotation)
            return false;

         const F32 *m = sWriteBody.rotation;
         for(U32 i = 0; i < 16; i++)
            sWriteRun[i] = floatWord(m[i]);
         sWriteRunLeft = 16;
         return true;
      }

      case T2FieldAffine:
      {
         if(!sWriteBody.hasPosition && !sWriteBody.hasRotation)
            return false;

         const QuatF q = writeQuat();
         sWriteRun[0] = floatWord(sWriteBody.position.x);
         sWriteRun[1] = floatWord(sWriteBody.position.y);
         sWriteRun[2] = floatWord(sWriteBody.position.z);
         sWriteRun[3] = floatWord(q.x);
         sWriteRun[4] = floatWord(q.y);
         sWriteRun[5] = floatWord(q.z);
         sWriteRunLeft = 6;
         return true;
      }

      case T2FieldScale:
      {
         if(!sWriteBody.hasScale)
            return false;

         sWriteRun[0] = floatWord(sWriteBody.scale.x);
         sWriteRun[1] = floatWord(sWriteBody.scale.y);
         sWriteRun[2] = floatWord(sWriteBody.scale.z);
         sWriteRunLeft = 3;
         return true;
      }

      case T2FieldPointWords:
      case T2FieldVelocityWords:
      case T2FieldExplodeWords:
      case T2FieldImpactWords:
      case T2FieldInheritedVel:
      {
         const Point3F *v = flightPoint(row->field);
         if(!v)
            return false;

         sWriteRun[0] = floatWord(v->x);
         sWriteRun[1] = floatWord(v->y);
         sWriteRun[2] = floatWord(v->z);
         sWriteRunLeft = 3;
         return true;
      }

      default:
         break;
   }

   return false;
}

/// The datablock a ghost body names, which the recovered graph branches on at
/// its root: the set arm reads the id and the clear arm says the object keeps
/// the one it has.
static bool ghostDataBlockAt(S32 at, bool *isTheNode)
{
   const T2DataBlockLayout *layout = (const T2DataBlockLayout *)sFieldsLayout;
   *isTheNode = false;
   if(!layout || layout->root < 0 || U32(layout->root) >= layout->count)
      return false;

   const T2DataNode &root = layout->nodes[layout->root];
   if(root.op != OpFlag || !isBranch(&root))
      return false;
   if(root.b < 0 || U32(root.b) >= layout->count)
      return false;

   // The datablock the body names sits on the root's set arm, as an id a
   // class reads for itself or one the walk takes. A root whose set arm is
   // anything else -- a terrain's whole state, say -- is a flag over the body
   // rather than over a datablock.
   const T2DataNode &behind = layout->nodes[root.b];
   if(behind.bits != 11 ||
      (behind.op != OpReadBr && behind.op != OpDataBlockId))
      return false;

   if(at == layout->root)
      return true;

   *isTheNode = root.b == at;
   return false;
}

/// Whether a ghost layout's root flag is the one over the whole body, which a
/// first body sets and a later one does not.
static bool ghostBodyFlagAt(S32 at)
{
   const T2DataBlockLayout *layout = (const T2DataBlockLayout *)sFieldsLayout;
   if(!layout || at != layout->root)
      return false;

   bool unused;
   if(ghostDataBlockAt(at, &unused))
      return false;

   const T2DataNode &root = layout->nodes[layout->root];
   return root.op == OpFlag && isBranch(&root);
}

// HH: Added for Tribes 2 compatibility.
// The write side of the parts the readers in runGhost label. Each one is a
// flag or a word a ShapeBase or Player body carries, and is taken from the
// body published for it, so the reader gets back what the server holds. A
// node none of these claims is left to the walk, which sends its default.

static bool bodyPartCarried(const T2DataBlockLayout *layout, S32 at,
                            bool *carried)
{
   const T2GhostFieldRow *row = fieldAt(layout, at);
   if(row && row->field == T2FieldHeadPitch)
   {
      *carried = sWriteBody.hasHead;
      return true;
   }
   if(row && row->field == T2FieldCloaked)
   {
      *carried = sWriteBody.hasCloaked;
      return true;
   }
   return writeBodyFlag(layout, at, carried);
}

/// The flag a labelled node sends, when it is one of the parts a body carries.
static bool writeBodyFlag(const T2DataBlockLayout *layout, S32 at, bool *set)
{
   U32 slot, part;
   if(imageAt(layout, at, &slot, &part))
   {
      const Body::Image &image = sWriteBody.images[slot];
      switch(part)
      {
         case T2ImageMask:      *set = image.present;                 return true;
         case T2ImageHasBlock:  *set = image.hasDataBlock;            return true;
         case T2ImageHasSkin:   *set = image.hasSkinName || image.hasSkinTag;
                                                                      return true;
         // Set is a skin sent as a tag; a clear one is a name.
         case T2ImageSkinKind:  *set = image.hasSkinTag;              return true;
         case T2ImageTrigger:   *set = image.triggerDown;             return true;
         case T2ImageLoaded:    *set = image.loaded;                  return true;
         case T2ImageAmmo:      *set = image.ammo;                    return true;
         case T2ImageWet:       *set = image.wet;                     return true;
         case T2ImageTarget:    *set = image.target;                  return true;
         case T2ImageExtra:     *set = image.fireOnInitial;           return true;
         default:                                                     return false;
      }
   }

   if(threadAt(layout, at, &slot, &part))
   {
      const Body::Thread &thread = sWriteBody.threads[slot];
      switch(part)
      {
         case T2ThreadMask:     *set = thread.present;                return true;
         case T2ThreadForward:  *set = thread.forward;                return true;
         case T2ThreadAtEnd:    *set = thread.atEnd;                  return true;
         default:                                                     return false;
      }
   }

   if(soundAt(layout, at, &slot, &part))
   {
      const Body::Sound &sound = sWriteBody.sounds[slot];
      switch(part)
      {
         case T2SoundChanged:   *set = sound.present;                 return true;
         case T2SoundPlay:      *set = sound.play;                    return true;
         default:                                                     return false;
      }
   }

   if(shapeAt(layout, at, &part))
   {
      switch(part)
      {
         case T2MountChanged:   *set = sWriteBody.hasMount;           return true;
         // HH: Added for Tribes 2 compatibility.
         case T2InvincibleHere: *set = sWriteBody.hasInvincible;      return true;
         case T2Mounted:
            *set = sWriteBody.hasMount && sWriteBody.mountGhost >= 0;
                                                                      return true;
         // HH: Modified for Tribes 2 compatibility. Set on a first body and
         // after a change, with or without a target behind it.
         case T2TargetChanged:
            *set = sWriteBody.targetChanged || sWriteBody.hasTarget;
                                                                      return true;
         // The here flag names the id that follows it, and goes out with it.
         case T2TargetHere:     *set = sWriteBody.hasTarget;          return true;
         default:                                                     return false;
      }
   }

   // A vehicle's tail goes out as the body has it. Its controlled flag is set
   // on the connection's own vehicle, which then reads none of the tail.
   U32 vehiclePart;
   if(vehicleAt(layout, at, &vehiclePart))
   {
      const Body::VehicleTail &v = sWriteBody.vehicle;
      if(vehiclePart == T2VehicleJetting)
         *set = sWriteBody.hasJetting && sWriteBody.jetting;
      else if(vehiclePart == T2VehicleControlled)
         *set = sSubject.isControlObject;
      else if(vehiclePart >= T2VehicleMoveRotHere &&
              vehiclePart < T2VehicleMoveRot)
         *set = v.hasMoveRot[vehiclePart - T2VehicleMoveRotHere];
      else if(vehiclePart == T2VehicleFreeLook)
         *set = v.freeLook;
      else if(vehiclePart >= T2VehicleTrigger && vehiclePart < T2VehicleFrozen)
         *set = v.trigger[vehiclePart - T2VehicleTrigger];
      else if(vehiclePart == T2VehicleFrozen)
         *set = v.frozen;
      else if(vehiclePart == T2VehiclePositionHere)
         *set = v.hasPosition;
      else if(vehiclePart == T2VehicleEnergyHere)
         *set = v.hasEnergy;
      else if(vehiclePart == T2VehicleCreateHeight)
         *set = v.hasCreateHeight && v.createHeightOn;
      else if(vehiclePart == T2VehicleBraking)
         *set = v.hasBraking && v.braking;
      else if(vehiclePart == T2VehicleWheelsHere)
         *set = v.hasWheels;
      else
         return false;
      return true;
   }

   // The shield's flag goes out on the body of a hit it turned away.
   U32 shieldPart;
   if(shieldAt(layout, at, &shieldPart) && shieldPart == T2ShieldFlag)
   {
      *set = sWriteBody.hasShield;
      return true;
   }

   // The damage block goes out when the body has damage to send, and its
   // blow-apart flag says whether the object is blown apart.
   U32 damagePart;
   if(damageAt(layout, at, &damagePart))
   {
      switch(damagePart)
      {
         case T2DamageLevel:     *set = sWriteBody.hasDamage;         return true;
         case T2DamageBlowApart: *set = sWriteBody.blowApart;         return true;
         default:                                                     break;
      }
   }

   const T2GhostFieldRow *row = fieldAt(layout, at);
   if(!row)
      return false;
   switch(row->field)
   {
      case T2FieldJetting:            *set = sWriteBody.jetting;          return true;
      case T2FieldControlledHere:     *set = sWriteBody.controlledHere;   return true;
      case T2FieldVelocityHere:       *set = sWriteBody.hasVelocity;      return true;
      // HH: Added for Tribes 2 compatibility. A grenade's first update says
      // whether it crossed water before it went out.
      case T2FieldQuickSplash:        *set = sWriteBody.quickSplash;      return true;
      // HH: Added for Tribes 2 compatibility. A missile names what it chases
      // (its seek info) and whether its motor has lit. The flag is set when it
      // chases an object or a point; clear lets a lock go (0x0063bce3). A body
      // that chases nothing still names its seek info, with this flag clear.
      case T2FieldSeekHere:
         *set = sWriteBody.hasSeekObject || sWriteBody.hasSeekPoint;
         return true;
      case T2FieldSeekCoasting:       *set = sWriteBody.seekCoasting;     return true;
      case T2FieldImpactHere:         *set = sWriteBody.hasImpactSound;   return true;
      case T2FieldActionHere:         *set = sWriteBody.hasAction;        return true;
      case T2FieldActionHold:         *set = sWriteBody.actionHold;       return true;
      case T2FieldActionAtEnd:        *set = sWriteBody.actionAtEnd;      return true;
      case T2FieldActionFirstPerson:  *set = sWriteBody.actionFirstPerson; return true;
      case T2FieldActionPosHere:      *set = sWriteBody.hasActionPos;     return true;
      case T2FieldArmHere:            *set = sWriteBody.hasArm;           return true;
      // An item's at-rest flag gates the velocity words after it. Its spin and
      // static flags go out as the body has them.
      case T2FieldAtRest:
         *set = sWriteBody.hasAtRest && sWriteBody.atRest;
         return true;
      case T2FieldRotate:
         *set = sWriteBody.hasRotate && sWriteBody.rotate;
         return true;
      case T2FieldStatic:
         *set = sWriteBody.hasStatic && sWriteBody.isStatic;
         return true;
      // A linear projectile that is flying sets this flag, and so does one that
      // went off in flight: its flying arm carries the direction, or else the
      // explosion. Only an impact that was never flying clears it, and an
      // explosion is what that arm is for.
      case T2FieldFlying:             *set = sWriteBody.flightWords &&
                                             (sWriteBody.hasDirection ||
                                              sWriteBody.hasImpactNormal);
                                                                          return true;
      // Set on the explosion arm of a flying projectile, which the reader takes
      // as where it went off and the surface it hit.
      case T2FieldExploded:           *set = sWriteBody.flightWords &&
                                             sWriteBody.hasImpactNormal;  return true;
      // HH: Added for Tribes 2 compatibility. A grenade's or a missile's first
      // body sits behind this flag, and only the initial update sets it. A
      // later body carries a position too, and read as a first body it never
      // moved the client's copy.
      case T2FieldInitialHere:        *set = sWriteInitial;               return true;
      case T2FieldBeamInitial:        *set = sWriteBody.beamInitial;      return true;
      case T2FieldBeamHit:            *set = sWriteBody.beamHit;          return true;
      case T2FieldBeamWet:            *set = sWriteBody.beamWet;          return true;
      case T2FieldBeamFollow:         *set = sWriteBody.beamFollow;       return true;
      // The team a field lets through is named only on a body that has one.
      case T2FieldTargetHere:         *set = sWriteBody.hasTarget;        return true;
      // HH: Added for Tribes 2 compatibility. A turret's aim block, after
      // whether it rides a vehicle and whether this is its controller's copy
      // (Turret::packUpdate, 0x00655e5e).
      case T2FieldTurretMounted:      *set = sWriteBody.turretMounted;    return true;
      case T2FieldTurretControlled:   *set = sWriteBody.turretControlled; return true;
      case T2FieldTurretAim:          *set = sWriteBody.hasTurretAim;     return true;
      // A StaticShape's power is a bare flag, so every body carries it.
      case T2FieldPowered:
         *set = sWriteBody.hasPowered && sWriteBody.powered;
         return true;
      // Nothing names the block behind this flag, so it is never sent.
      case T2FieldStaticBlock:        *set = false;                       return true;
      // The transform goes out with its scale, whenever the body carries one.
      case T2FieldTransformHere:      *set = sWriteBody.hasRotation;      return true;
      // Every StaticShape body carries its ShapeBase body, which sits behind
      // this flag's set arm.
      case T2FieldShapeBaseHere:      *set = true;                        return true;
      // Nothing the class sends sits behind this flag, so it goes out clear.
      case T2FieldUnnamedBlock:       *set = false;                       return true;
      // HH: Added for Tribes 2 compatibility. The words behind this flag are
      // the ones the class published in order, so it goes out set while any
      // are still to go.
      case T2FieldBodyWordsHere:
         *set = sWriteBodyWordsTaken < U32(sWriteBodyWords.size());
         return true;
      // HH: Added for Tribes 2 compatibility. The same for strings.
      case T2FieldBodyStringsHere:
         *set = sWriteBodyStringsTaken < U32(sWriteBodyStrings.size());
         return true;
      // HH: Added for Tribes 2 compatibility. Whether a waypoint is hidden.
      case T2FieldWayPointHidden:
         *set = sWriteBody.hasWayPointHidden && sWriteBody.wayPointHidden;
         return true;
      // HH: Added for Tribes 2 compatibility. The cloak block: whether the
      // shape is cloaked, then whether a fade is running, and either whether
      // the shape shows at all or which way the fade goes.
      case T2FieldCloaked:
         *set = sWriteBody.hasCloaked && sWriteBody.cloaked;
         return true;
      case T2FieldCloakControlled:
         *set = sWriteBody.hasCloaked && sWriteBody.cloakControlled;
         return true;
      case T2FieldFading:
         *set = sWriteBody.hasFade && sWriteBody.fading;
         return true;
      case T2FieldFadeVisible:
         *set = sWriteBody.hasFade && sWriteBody.fadeVisible;
         return true;
      case T2FieldFadeOut:
         *set = sWriteBody.hasFade && sWriteBody.fadeOut;
         return true;
      default:                                                            return false;
   }
}

/// The word a labelled node sends, when it is one of the parts a body carries.
static bool writeBodyWord(const T2DataBlockLayout *layout, S32 at, U32 *word)
{
   if(!layout || at < 0 || U32(at) >= layout->count)
      return false;
   const T2DataNode &n = layout->nodes[at];

   // A vehicle's tail words: the steering share, the Move, the position's ten
   // whole words, the energy share, the thrust, and the wheels' three words
   // each, which go out in the order the loop visits them.
   U32 vehiclePart;
   if(vehicleAt(layout, at, &vehiclePart))
   {
      const Body::VehicleTail &v = sWriteBody.vehicle;
      if(vehiclePart >= T2VehicleSteering && vehiclePart < T2VehicleMoveRotHere)
         *word = t2FloatWord(v.steering[vehiclePart - T2VehicleSteering], 9);
      else if(vehiclePart >= T2VehicleMoveRot && vehiclePart < T2VehicleMoveAxis)
         *word = v.moveRot[vehiclePart - T2VehicleMoveRot];
      else if(vehiclePart >= T2VehicleMoveAxis && vehiclePart < T2VehicleFreeLook)
         *word = v.moveAxis[vehiclePart - T2VehicleMoveAxis];
      else if(vehiclePart >= T2VehicleWord && vehiclePart < T2VehicleEnergyHere)
         *word = v.words[vehiclePart - T2VehicleWord];
      else if(vehiclePart == T2VehicleEnergy)
         *word = t2FloatWord(v.energy, 8);
      else if(vehiclePart == T2VehicleThrust)
         *word = v.thrust;
      else if(vehiclePart >= T2VehicleWheelWord && vehiclePart < T2VehicleParts)
      {
         // The reader counts the wheel words it has read to tell the wheel;
         // the writer counts the same way.
         const U32 count = sWriteWheelWords++;
         const U32 wheel = count / 3;
         *word = wheel < MaxWheels && wheel < v.wheelCount
            ? v.wheels[wheel][count % 3] : 0;
      }
      else
         return false;
      return true;
   }

   U32 slot, part;
   if(imageAt(layout, at, &slot, &part))
   {
      const Body::Image &image = sWriteBody.images[slot];
      switch(part)
      {
         case T2ImageBlockId:   *word = image.dataBlockId;  return true;
         case T2ImageSkinTag:   *word = image.skinTag;      return true;
         case T2ImageFireCount: *word = image.fireCount;    return true;
         default:                                           return false;
      }
   }

   if(threadAt(layout, at, &slot, &part))
   {
      const Body::Thread &thread = sWriteBody.threads[slot];
      switch(part)
      {
         case T2ThreadSequence: *word = U32(thread.sequence); return true;
         case T2ThreadState:    *word = thread.state;         return true;
         default:                                             return false;
      }
   }

   if(soundAt(layout, at, &slot, &part) && part == T2SoundProfile)
   {
      *word = U32(sWriteBody.sounds[slot].profile);
      return true;
   }

   if(shapeAt(layout, at, &part))
   {
      switch(part)
      {
         case T2MountGhost:     *word = U32(sWriteBody.mountGhost); return true;
         // HH: Added for Tribes 2 compatibility. Raw floats, as retail
         // writes them (0x5ef01b).
         case T2InvincibleTime:
            dMemcpy(word, &sWriteBody.invincibleTime, sizeof(F32));
            return true;
         case T2InvincibleSpeed:
            dMemcpy(word, &sWriteBody.invincibleSpeed, sizeof(F32));
            return true;
         case T2MountNode:      *word = sWriteBody.mountNode;       return true;
         case T2TargetId:
            if(!sWriteBody.hasTarget)
               return false;
            *word = U32(sWriteBody.target);
            return true;
         default:                                                   break;
      }
   }

   // The shield's words, in the order the reader takes them: the normal, then
   // the energy left. They go out only on a body that carries a shield.
   U32 shieldPart;
   if(shieldAt(layout, at, &shieldPart) && shieldPart != T2ShieldFlag)
   {
      if(!sWriteBody.hasShield)
         return false;

      switch(shieldPart)
      {
         case T2ShieldNormal:
         case T2ShieldTheta:
         {
            F32 phi, theta;
            vectorAngles(sWriteBody.shieldNormal, &phi, &theta);
            // A whole normal is a 9-bit phi above an 8-bit theta; a node
            // that is one part of it carries only that part.
            if(n.bits == 17)
               *word = t2SignedFloatWord(phi / M_PI_F, 9) |
                       (t2SignedFloatWord(theta / M_HALFPI_F, 8) << 9);
            else if(shieldPart == T2ShieldNormal)
               *word = t2SignedFloatWord(phi / M_PI_F, n.bits);
            else
               *word = t2SignedFloatWord(theta / M_HALFPI_F, n.bits);
            return true;
         }
         case T2ShieldEnergy:
            *word = t2FloatWord(sWriteBody.shieldEnergy, n.bits);
            return true;
         default:                                                    break;
      }
   }

   // The damage block's words, in the order the reader takes them: the level,
   // the state, then the direction's phi and theta.
   U32 damagePart;
   if(damageAt(layout, at, &damagePart))
   {
      switch(damagePart)
      {
         case T2DamageLevel:
            if(!sWriteBody.hasDamage)
               return false;
            *word = t2FloatWord(sWriteBody.damage, n.bits);
            return true;
         case T2DamageState:
            *word = sWriteBody.damageState;
            return true;
         case T2DamageDirPhi:
         case T2DamageDirTheta:
         {
            if(!sWriteBody.hasDamageDir)
               return false;

            F32 phi, theta;
            vectorAngles(sWriteBody.damageDir, &phi, &theta);
            // HH: Modified for Tribes 2 compatibility. A whole normal is a
            // 9-bit phi above an 8-bit theta (writeNormalVector), as the
            // shield's is; one 17-bit float sent (0,0,1) as phi pi.
            if(n.bits == 17)
               *word = t2SignedFloatWord(phi / M_PI_F, 9) |
                       (t2SignedFloatWord(theta / M_HALFPI_F, 8) << 9);
            else
               *word = damagePart == T2DamageDirPhi
                  ? t2SignedFloatWord(phi / M_PI_F, n.bits)
                  : t2SignedFloatWord(theta / M_HALFPI_F, n.bits);
            return true;
         }
         default:                                                    break;
      }
   }

   const T2GhostFieldRow *row = fieldAt(layout, at);
   if(!row)
      return false;
   switch(row->field)
   {
      case T2FieldImpactSound: *word = sWriteBody.impactSound;      return true;
      case T2FieldAction:      *word = sWriteBody.action;           return true;
      case T2FieldActionPos:
         *word = t2SignedFloatWord(sWriteBody.actionPos, n.bits);  return true;
      case T2FieldArm:         *word = sWriteBody.arm;              return true;
      case T2FieldHeadPitch:
         *word = t2SignedFloatWord(sWriteBody.head.x, n.bits);     return true;
      case T2FieldHeadYaw:
         *word = t2SignedFloatWord(sWriteBody.head.y, n.bits);     return true;
      case T2FieldYaw:         *word = writeYawWord(n.bits);        return true;
      // HH: Added for Tribes 2 compatibility. A turret's aim as shares.
      case T2FieldTurretHeading:
         *word = t2FloatWord(sWriteBody.turretHeading, n.bits);    return true;
      case T2FieldTurretPitch:
         *word = t2FloatWord(sWriteBody.turretPitch, n.bits);      return true;
      case T2FieldTurretActivation:
         *word = t2FloatWord(sWriteBody.turretActivation, n.bits); return true;
      case T2FieldTurretCapacitor:
         *word = t2FloatWord(sWriteBody.turretCapacitor, n.bits);  return true;
      // An item's heading, a raw float the reader takes back as its yaw.
      case T2FieldZAngle:
         if(!sWriteBody.hasYaw)
            return false;
         *word = floatWord(sWriteBody.yaw);
         return true;
      case T2FieldSpeed:       *word = writeSpeedWord(n.bits);      return true;
      case T2FieldDirection:   *word = writeDirectionWord();        return true;
      case T2FieldNormalPhi:
      case T2FieldNormalTheta:
      {
         if(!sWriteBody.hasDirection)
            return false;

         F32 phi, theta;
         vectorAngles(sWriteBody.direction, &phi, &theta);
         *word = row->field == T2FieldNormalPhi
            ? t2SignedFloatWord(phi / M_PI_F, n.bits)
            : t2SignedFloatWord(theta / M_HALFPI_F, n.bits);
         return true;
      }
      // The surface an impact arm names is the same vector, on the same two
      // words in the reader's order (phi first, then theta).
      case T2FieldImpactPhi:
      case T2FieldImpactTheta:
      {
         if(!sWriteBody.hasImpactNormal)
            return false;

         F32 phi, theta;
         vectorAngles(sWriteBody.impactNormal, &phi, &theta);
         *word = row->field == T2FieldImpactPhi
            ? t2SignedFloatWord(phi / M_PI_F, n.bits)
            : t2SignedFloatWord(theta / M_HALFPI_F, n.bits);
         return true;
      }
      case T2FieldSourceObject:
         *word = sWriteBody.hasSourceObject ? sWriteBody.sourceObject : 0;
         return true;
      // HH: Added for Tribes 2 compatibility. The ghost index of what a repair
      // or ELF beam has hold of, its far end.
      case T2FieldBeamTarget:
         *word = sWriteBody.hasBeamTarget ? sWriteBody.beamTarget : 0;
         return true;
      // HH: Added for Tribes 2 compatibility. The ghost index of the station a
      // station effect plays on, which the client resolves to draw its arms.
      case T2FieldStationObject:
         *word = sWriteBody.hasStationObject ? sWriteBody.stationObject : 0;
         return true;
      // HH: Added for Tribes 2 compatibility. The emitter a particle emission
      // dummy gives off, as a datablock id less DataBlockObjectIdFirst.
      case T2FieldEmitterBlock:
         *word = sWriteBody.hasEmitterBlock ? sWriteBody.emitterBlockId : 0;
         return true;
      // HH: Added for Tribes 2 compatibility. The ghost index of the object a
      // missile chases, and its point as three raw float words, x then y then z,
      // which the reader takes back with wordFloat.
      case T2FieldSeekObject:
         *word = sWriteBody.hasSeekObject ? sWriteBody.seekObject : 0;
         return true;
      case T2FieldSeekPoint:
      {
         const U32 part = sWriteSeekWords++ % 3;
         F32 c = 0.0f;
         if(sWriteBody.hasSeekPoint)
            c = part == 0 ? sWriteBody.seekPoint.x
              : part == 1 ? sWriteBody.seekPoint.y
              :             sWriteBody.seekPoint.z;
         dMemcpy(word, &c, sizeof(c));
         return true;
      }
      case T2FieldSourceSlot:
         *word = sWriteBody.sourceSlot;
         return true;
      // HH: Added for Tribes 2 compatibility. The ticks a grenade has flown
      // when its first body goes out (GrenadeProjectile::packUpdate
      // 0x00635d1c). A body that does not count them leaves the word alone.
      case T2FieldCurrTick:
         if(!sWriteBody.hasCurrTick)
            return false;
         *word = sWriteBody.currTick;
         return true;
      // A field's state, the fade an opening or closing one is in, and the
      // team it lets through (nine bits, the target manager's id).
      case T2FieldFieldState:
         *word = sWriteBody.fieldState;
         return true;
      case T2FieldFieldFade:
         *word = sWriteBody.fieldFade;
         return true;
      case T2FieldTarget:
         *word = U32(sWriteBody.target) & 0x1ff;
         return true;
      case T2FieldBeamEnergy:
         if(!sWriteBody.hasBeamEnergy)
            return false;
         *word = t2FloatWord(sWriteBody.beamEnergy, n.bits);
         return true;
      // HH: Added for Tribes 2 compatibility. A waypoint's team, which the
      // client colours its marker by.
      case T2FieldWayPointTeam:
         if(!sWriteBody.hasWayPointTeam)
            return false;
         *word = U32(sWriteBody.wayPointTeam);
         return true;
      // HH: Added for Tribes 2 compatibility. A fade's length, a raw float.
      case T2FieldFadeTime:
         if(!sWriteBody.hasFade)
            return false;
         *word = floatWord(sWriteBody.fadeTime);
         return true;
      default:                                                     return false;
   }
}

/// The word a ghost body sends at this node, where it has one.
static bool ghostWordAt(S32 at, U32 *word)
{
   if(!sHasWriteBody)
      return false;

   if(sWriteRunLeft)
   {
      *word = sWriteRun[0];
      for(U32 i = 1; i < sWriteRunLeft; i++)
         sWriteRun[i - 1] = sWriteRun[i];
      sWriteRunLeft--;
      return true;
   }

   if(ghostRunAt(at))
      return ghostWordAt(at, word);

   bool isDataBlockNode = false;
   ghostDataBlockAt(at, &isDataBlockNode);
   if(isDataBlockNode && sWriteBody.hasDataBlock)
   {
      *word = sWriteBody.dataBlockId;
      return true;
   }

   U32 labelled;
   if(sGhostWalk &&
      writeBodyWord((const T2DataBlockLayout *)sFieldsLayout, at, &labelled))
   {
      *word = labelled;
      return true;
   }

   // A word of a body whose reader takes them in the order they came. A count
   // is not one of them: what it counts is its own, and a class that sends
   // none leaves it clear.
   const T2DataBlockLayout *layout = (const T2DataBlockLayout *)sFieldsLayout;
   if(layout && at >= 0 && U32(at) < layout->count &&
      sWriteBodyWordsTaken < U32(sWriteBodyWords.size()))
   {
      const U32 op = layout->nodes[at].op;
      if(op == OpInt || op == OpRaw)
      {
         *word = sWriteBodyWords[sWriteBodyWordsTaken++];
         return true;
      }
   }

   return false;
}

/// Whether a ghost body's flag goes out set.
static bool ghostFlagAt(S32 at, bool *set)
{
   const T2DataBlockLayout *layout = (const T2DataBlockLayout *)sFieldsLayout;
   if(!sHasWriteBody || !layout)
      return false;

   bool unused;
   if(ghostDataBlockAt(at, &unused))
   {
      *set = sWriteBody.hasDataBlock;
      return true;
   }

   if(ghostBodyFlagAt(at))
   {
      *set = sWriteInitial;
      return true;
   }

   const T2GhostFieldRow *row = fieldAt(layout, at);
   if(row && row->field == T2FieldQuatSign)
   {
      *set = writeQuat().w < 0.0f;
      return true;
   }

   if(sGhostWalk && writeBodyFlag(layout, at, set))
      return true;

   // A flag whose set arm starts a run of words: it goes out set when the
   // body has them.
   const T2DataNode &n = layout->nodes[at];
   if(n.op == OpFlag && n.b >= 0 && U32(n.b) < layout->count)
   {
      // A station effect nests its station one flag down: the flag at node 2
      // gates the flag at node 4, whose set arm is the station word. It goes
      // out set when the body names its station, as the flag beneath does.
      const T2DataNode &inner = layout->nodes[n.b];
      if(inner.op == OpFlag && inner.b >= 0 && U32(inner.b) < layout->count)
      {
         const T2GhostFieldRow *station = fieldAt(layout, inner.b);
         if(station && station->field == T2FieldStationObject)
         {
            *set = sWriteBody.hasStationObject;
            return true;
         }
      }

      const T2GhostFieldRow *behind = fieldAt(layout, n.b);
      if(behind)
         switch(behind->field)
         {
            case T2FieldAffine:
               *set = sWriteBody.hasPosition || sWriteBody.hasRotation;
               return true;
            case T2FieldScale:
               *set = sWriteBody.hasScale;
               return true;
            // A flight's words go out set only when the body carries them, so
            // a grenade's explosion stays clear until it has one.
            case T2FieldPointWords:
            case T2FieldVelocityWords:
            case T2FieldExplodeWords:
            case T2FieldImpactWords:
            case T2FieldInheritedVel:
               if(!sWriteBody.flightWords)
                  break;
               *set = flightPoint(behind->field) != NULL;
               return true;
            case T2FieldSourceObject:
               if(!sWriteBody.flightWords)
                  break;
               *set = sWriteBody.hasSourceObject;
               return true;
            // HH: Added for Tribes 2 compatibility. A missile's target is a
            // ghost index behind this flag, or a point in the world when it
            // is clear (0x0063bd1c). Without this arm the flag went out clear,
            // and a retail client chased the point 0 0 0.
            case T2FieldSeekObject:
               if(!sWriteBody.flightWords)
                  break;
               *set = sWriteBody.hasSeekObject;
               return true;
            // A field's state flag goes out set when the body has a state; the
            // team flag goes out set when it has a team, and leads into the
            // state's flag.
            case T2FieldFieldState:
               *set = sWriteBody.hasFieldState;
               return true;
            case T2FieldTargetHere:
               *set = sWriteBody.hasTarget;
               return true;
            // The flag before an item's heading goes out set when the body has
            // one. The axis sign after it stays clear, so the angle is read as
            // it was sent.
            case T2FieldAxisZSign:
               *set = sWriteBody.hasYaw;
               return true;
            // A station effect's flag goes out set when the body names its
            // station, which is the word the flag leads to.
            case T2FieldStationObject:
               *set = sWriteBody.hasStationObject;
               return true;
            // HH: Added for Tribes 2 compatibility. A particle emission
            // dummy's emitter sits behind a flag of its own, set when the
            // body names one.
            case T2FieldEmitterBlock:
               *set = sWriteBody.hasEmitterBlock;
               return true;
            // HH: Added for Tribes 2 compatibility. A waypoint's name, team
            // and hidden flag each sit behind a flag of their own, set when
            // the body carries them.
            case T2FieldWayPointName:
               *set = sWriteBody.hasWayPointName;
               return true;
            case T2FieldWayPointTeam:
               *set = sWriteBody.hasWayPointTeam;
               return true;
            case T2FieldWayPointHidden:
               *set = sWriteBody.hasWayPointHidden;
               return true;
            // An item's tail (rotate, then static, then scale) sits behind this
            // flag. Without this arm a flight clears it, which drops the static
            // flag too, and a placed item never reads as static on the client.
            case T2FieldRotate:
               *set = sWriteBody.hasRotate || sWriteBody.hasStatic ||
                      sWriteBody.hasScale;
               return true;
            default:
               break;
         }
   }

   return false;
}

/// The text a string node sends: an image state's name, a published string
/// field, or nothing.
static const char *writeText(S32 at);

/// The word a node sends: the next of what its field published, or the default
/// a class with no encoder yet writes.
static U32 writeWord(S32 at)
{
   U32 word;
   if(ghostWordAt(at, &word))
      return word;
   if(writeStateWord(at, &word))
      return word;

   const S16 field = Plan::fieldAt(at);
   if(field < 0 || !sDbHas[field])
      return 0;

   const Vector<U32> &list = sDbList[field];
   if(sDbTaken[field] < U32(list.size()))
      return list[sDbTaken[field]++];

   return sDbWords[field];
}

static const char *writeText(S32 at)
{
   // HH: Added for Tribes 2 compatibility. An image slot's skin is named by the
   // slot, so it goes out from there rather than from the positional queue.
   const T2DataBlockLayout *layout = (const T2DataBlockLayout *)sFieldsLayout;
   U32 slot, part;
   if(sGhostWalk && layout && imageAt(layout, at, &slot, &part) &&
      part == T2ImageSkinName)
      return sWriteBody.images[slot].skinName.c_str();

   // HH: Added for Tribes 2 compatibility. A waypoint's name.
   if(sGhostWalk && layout && sWriteBody.hasWayPointName)
   {
      const T2GhostFieldRow *row = fieldAt(layout, at);
      if(row && row->field == T2FieldWayPointName)
         return sWriteBody.wayPointName;
   }

   // A string of a body whose reader takes them in the order they came.
   if(sWriteBodyStringsTaken < U32(sWriteBodyStrings.size()))
      return sWriteBodyStrings[sWriteBodyStringsTaken++].c_str();

   U32 index;
   if(writeStateWord(at, &index))
      return index < U32(sStrings.size()) ? sStrings[index].c_str() : "";

   const S16 field = Plan::fieldAt(at);
   if(field < 0 || !sDbHas[field])
      return "";

   index = writeWord(at);
   return index < U32(sStrings.size()) ? sStrings[index].c_str() : "";
}

static bool runGraph(BitStream *stream, const T2DataBlockLayout *layout,
                     S32 at, U32 *slots, U32 depth, bool isInitial,
                     bool write)
{
   if(depth > 8)
   {
      Con::warnf("T2 layout: %s nested deeper than 8", layout->name);
      return false;
   }

   char buf[512];
   U32 guard = 0;

   while(at >= 0 && U32(at) < layout->count)
   {
      if(++guard > 65536)
      {
         Con::warnf("T2 layout: %s spinning at node %d", layout->name, at);
         return false;
      }

      const T2DataNode &n = layout->nodes[at];

      switch(n.op)
      {
         case OpEnd:
         case OpEndBody:
            return true;

         case OpFlag:
         {
            const bool set = xferFlag(stream, write, at);
            if(!write)
            {
               const T2GhostFieldRow *row = fieldAt(layout, at);
               if(row)
                  switch(row->field)
                  {
                     case T2FieldQuatSign:
                        sQuatNegative = set;
                        break;
                     case T2FieldAxisZSign:
                        sAxisNegative = set;
                        break;
                     case T2FieldVelocityHere:
                        sBody.hasVelocity = true;
                        sBody.velocity.set(0.0f, 0.0f, 0.0f);
                        break;
                     case T2FieldJetting:
                        sBody.hasJetting = true;
                        sBody.jetting = set;
                        break;
                     case T2FieldRotate:
                        sBody.hasRotate = true;
                        sBody.rotate = set;
                        break;
                     case T2FieldStatic:
                        sBody.hasStatic = true;
                        sBody.isStatic = set;
                        break;
                     case T2FieldAtRest:
                        sBody.hasAtRest = true;
                        sBody.atRest = set;
                        break;
                     case T2FieldWarp:
                        sBody.hasWarp = true;
                        sBody.warp = set;
                        break;
                     // ForceFieldBare names its target block by row; every
                     // other class's is matched by shape.
                     case T2FieldTargetHere:
                        sBody.hasTarget = true;
                        sBody.target = -1;
                        break;
                     case T2FieldQuickSplash:
                        sBody.quickSplash = set;
                        break;
                     // A missile that names nothing is chasing nothing: the
                     // clear arm of this flag is how a lock is let go
                     // (0x0063c470).
                     case T2FieldSeekHere:
                        sBody.hasSeekInfo = true;
                        break;
                     case T2FieldSeekCoasting:
                        sBody.seekCoasting = set;
                        break;
                     case T2FieldImpactHere:
                        sBody.hasImpactSound = set;
                        break;
                     case T2FieldActionHere:
                        sBody.hasAction = set;
                        break;
                     case T2FieldActionHold:
                        sBody.actionHold = set;
                        break;
                     case T2FieldActionAtEnd:
                        sBody.actionAtEnd = set;
                        break;
                     case T2FieldActionFirstPerson:
                        sBody.actionFirstPerson = set;
                        break;
                     case T2FieldActionPosHere:
                        sBody.hasActionPos = set;
                        break;
                     case T2FieldArmHere:
                        sBody.hasArm = set;
                        break;
                     case T2FieldZoneActive:
                        sBody.hasZoneActive = true;
                        sBody.zoneActive = set;
                        break;
                     case T2FieldCloaked:
                        sBody.hasCloaked = true;
                        sBody.cloaked = set;
                        break;
                     case T2FieldFading:
                        sBody.hasFade = true;
                        sBody.fading = set;
                        break;
                     case T2FieldFadeVisible:
                        sBody.fadeVisible = set;
                        break;
                     case T2FieldFadeOut:
                        sBody.fadeOut = set;
                        break;
                     case T2FieldBeamInitial:
                        sBody.beamInitial = set;
                        break;
                     case T2FieldBeamHit:
                        sBody.beamHit = set;
                        break;
                     case T2FieldZapHit:
                        sBody.zapHit = set;
                        break;
                     case T2FieldBeamWet:
                        sBody.beamWet = set;
                        break;
                     case T2FieldBeamFollow:
                        sBody.beamFollow = set;
                        break;
                     case T2FieldPowered:
                        sBody.hasPowered = true;
                        sBody.powered = set;
                        break;
                     case T2FieldWayPointHidden:
                        sBody.hasWayPointHidden = true;
                        sBody.wayPointHidden = set;
                        break;
                     case T2FieldTurretAim:
                        sBody.hasTurretAim = set;
                        break;
                     // One node for two flags: both arms of the body end in
                     // a flag, and the recovered graph merged them.
                     case T2FieldBeamLast:
                        if(sBody.beamInitial)
                           sBody.beamFollow = set;
                        else
                           sBody.beamHit = set;
                        break;
                     default:
                        break;
                  }

               U32 slotOf, partOf;
               if(threadAt(layout, at, &slotOf, &partOf))
               {
                  Body::Thread &thread = sBody.threads[slotOf];
                  switch(partOf)
                  {
                     case T2ThreadMask:    thread.present = set; break;
                     case T2ThreadForward: thread.forward = set; break;
                     case T2ThreadAtEnd:   thread.atEnd   = set; break;
                     default:                                    break;
                  }
               }

               if(damageAt(layout, at, &partOf) && partOf == T2DamageBlowApart)
                  sBody.blowApart = set;

               if(soundAt(layout, at, &slotOf, &partOf))
               {
                  Body::Sound &sound = sBody.sounds[slotOf];
                  if(partOf == T2SoundChanged)
                     sound.present = set;
                  else if(partOf == T2SoundPlay)
                  {
                     // Retail parks a stopped slot's profile at -1 (0x5ef375).
                     sound.play = set;
                     sound.profile = -1;
                  }
               }

               if(shapeAt(layout, at, &partOf))
                  switch(partOf)
                  {
                     // A change with nothing behind it is a target or a mount
                     // taken away.
                     case T2TargetChanged:
                        // HH: A block whose id the recovery reads as a branch
                        // is labelled for the writer only; its reader keeps
                        // the target rows it had.
                        if(set && !targetIdIsBranch(layout, at))
                        {
                           sBody.hasTarget = true;
                           sBody.target = -1;
                        }
                        break;
                     case T2InvincibleHere:
                        sBody.hasInvincible = set;
                        break;
                     case T2MountChanged:
                        if(set)
                        {
                           sBody.hasMount = true;
                           sBody.mountGhost = -1;
                        }
                        break;
                     default:
                        break;
                  }

               if(vehicleAt(layout, at, &partOf))
               {
                  Body::VehicleTail &v = sBody.vehicle;
                  if(partOf == T2VehicleJetting)
                  {
                     v.present = true;
                     sBody.hasJetting = true;
                     sBody.jetting = set;
                  }
                  else if(partOf == T2VehicleControlled)
                     v.controlled = set;
                  else if(partOf >= T2VehicleMoveRotHere &&
                          partOf < T2VehicleMoveRot)
                     v.hasMoveRot[partOf - T2VehicleMoveRotHere] = set;
                  else if(partOf == T2VehicleFreeLook)
                     v.freeLook = set;
                  else if(partOf >= T2VehicleTrigger &&
                          partOf < T2VehicleFrozen)
                     v.trigger[partOf - T2VehicleTrigger] = set;
                  else if(partOf == T2VehicleFrozen)
                     v.frozen = set;
                  else if(partOf == T2VehiclePositionHere)
                     v.hasPosition = set;
                  else if(partOf == T2VehicleEnergyHere)
                     v.hasEnergy = set;
                  else if(partOf == T2VehicleCreateHeight)
                  {
                     v.hasCreateHeight = true;
                     v.createHeightOn = set;
                  }
                  else if(partOf == T2VehicleBraking)
                  {
                     v.hasBraking = true;
                     v.braking = set;
                  }
                  else if(partOf == T2VehicleWheelsHere)
                     v.hasWheels = set;
               }

               U32 state, part;
               if(stateAt(layout, at, &state, &part))
               {
                  ImageState &s = sImageStates[state];
                  switch(part)
                  {
                     case T2StateHasTimeout:     s.hasTimeout     = set; break;
                     case T2StateWaitForTimeout: s.waitForTimeout = set; break;
                     case T2StateFire:           s.fire           = set; break;
                     case T2StateEjectShell:     s.ejectShell     = set; break;
                     case T2StateDirection:      s.direction      = set; break;
                     case T2StateSequenceSign:    s.sequenceNegative    = set; break;
                     case T2StateSequenceVisSign: s.sequenceVisNegative = set; break;
                     // HH: Added for Tribes 2 compatibility.
                     case T2StateShockwave:    s.shockwave            = set; break;
                     case T2StateFifthFlag:    s.fifthFlag            = set; break;
                     case T2StateRandomFlash:  s.sequenceRandomFlash  = set; break;
                     case T2StateIgnoreLoaded: s.ignoreLoadedForReady = set; break;
                     default:                                            break;
                  }
               }

               U32 slot;
               if(imageAt(layout, at, &slot, &part))
               {
                  Body::Image &image = sBody.images[slot];
                  switch(part)
                  {
                     case T2ImageMask:    image.present     = set; break;
                     case T2ImageTrigger: image.triggerDown = set; break;
                     case T2ImageLoaded:  image.loaded      = set; break;
                     case T2ImageAmmo:    image.ammo        = set; break;
                     case T2ImageWet:     image.wet         = set; break;
                     case T2ImageTarget:  image.target      = set; break;
                     case T2ImageExtra:   image.fireOnInitial = set; break;
                     default:                                      break;
                  }
               }
            }
            if(!write)
            {
               const T2DataBlockFieldRow *dbRow = dbFieldAt(layout, at);
               if(dbRow)
                  noteDbField(dbRow, U32(set));
            }

            at = set ? n.b : n.a;
            continue;
         }

         case OpInitial:
            at = isInitial ? n.b : n.a;
            continue;

         case OpControlObject:
            at = sSubject.isControlObject ? n.b : n.a;
            continue;

         case OpWheelCount:
         {
            // Retail has already taken the datablock a body names when it
            // reaches the wheels, so that one counts before the object's.
            const U32 id = sOwnDataBlockId ? sOwnDataBlockId
                                           : sSubject.dataBlockId;
            slots[n.b & 7] = sSubject.wheelCount && id ?
                             sSubject.wheelCount(id) : 0;
            at = n.a;
            continue;
         }

         case OpCountBits:
         {
            U32 v = xferInt(stream, n.bits, write, at, n.op);
            U32 set = 0;
            for(; v; v >>= 1)
               set += v & 1;
            slots[n.b & 7] = set;
            at = n.a;
            continue;
         }

         case OpPacketDataOf:
         {
            const U32 idx = xferInt(stream, n.bits, write, at, n.op);
            Subject subject;
            const char *cls = sResolve ? sResolve(sResolveCtx, idx, &subject)
                                       : NULL;
            if(!cls)
            {
               Con::warnf("T2 layout: %s %s the packet data of ghost %d, "
                          "which we cannot name", layout->name,
                          write ? "writes" : "reads", idx);
               return false;
            }
            if(write)
            {
               if(!writePacketData(stream, cls, sResolve, sResolveCtx,
                                   &subject))
                  return false;
            }
            else if(!readPacketData(stream, cls, sResolve, sResolveCtx,
                                    &subject))
               return false;
            at = n.a;
            continue;
         }

         case OpSelect:
         {
            const U32 v = xferInt(stream, n.bits, write, at, n.op);
            if(!write)
            {
               U32 state, part;
               if(stateAt(layout, at, &state, &part))
               {
                  ImageState &s = sImageStates[state];
                  if(part >= T2StateTransition &&
                     part < T2StateTransition + ImageState::TransitionCount)
                     // Nothing is zero; a way out is the state behind it.
                     s.transition[part - T2StateTransition] = S32(v) - 1;
                  else if(part == T2StateLoaded)  s.loaded = v;
                  else if(part == T2StateSpin)    s.spin   = v;
                  else if(part == T2StateRecoil)  s.recoil = v;
               }

               const T2DataBlockFieldRow *dbRow = dbFieldAt(layout, at);
               if(dbRow)
                  noteDbField(dbRow, v);

               const T2GhostFieldRow *row = fieldAt(layout, at);
               if(row && row->field == T2FieldFieldState)
               {
                  sBody.hasFieldState = true;
                  sBody.fieldState = v;
               }
               if(row && row->field == T2FieldBeaconType)
               {
                  sBody.hasBeaconType = true;
                  sBody.beaconType = v;
               }
               if(row && row->field == T2FieldSourceSlot)
                  sBody.sourceSlot = v;
            }
            if(!layout->select || v >= (1U << n.bits))
            {
               Con::warnf("T2 layout: %s node %d select %u out of range",
                          layout->name, at, v);
               return false;
            }
            at = layout->select[n.a + v];
            continue;
         }

         case OpReadBr:
         {
            const U32 v = xferInt(stream, n.bits, write, at, n.op);
            if(!write)
            {
               const T2DataBlockFieldRow *dbRow = dbFieldAt(layout, at);
               if(dbRow)
                  noteDbField(dbRow, v);

               const T2GhostFieldRow *row = fieldAt(layout, at);
               if(row && row->field == T2FieldTarget)
                  sBody.target = S32(v);

               // GameBase's datablock, where the recovered graph branches on
               // whether setDataBlock took it (BeaconObject's, at 0x5e3426).
               const T2DataNode &root = layout->nodes[layout->root];
               if(root.op == OpFlag && root.b == at)
               {
                  if(layout == sFieldsLayout)
                  {
                     sBody.hasDataBlock = true;
                     sBody.dataBlockId = v + DataBlockObjectIdFirst;
                  }
                  if(depth == 0)
                     sOwnDataBlockId = v + DataBlockObjectIdFirst;
               }
            }
            if(!layout->select)
            {
               Con::warnf("T2 layout: %s node %d has no select table",
                          layout->name, at);
               return false;
            }
            if(n.b >= 0)
               slots[n.b & 7] = v;
            at = layout->select[n.a + (v ? 1 : 0)];
            continue;
         }

         case OpCount:
         {
            const U32 v = xferInt(stream, n.bits, write, at, n.op);
            slots[n.b & 7] = v;

            const T2GhostFieldRow *row = write ? NULL : fieldAt(layout, at);
            const Body::Run run = { S32(sWords.size()), v };
            if(row)
               switch(row->field)
               {
                  case T2FieldZonePoints: sBody.zonePoints = run; break;
                  case T2FieldZonePlanes: sBody.zonePlanes = run; break;
                  case T2FieldZoneEdges:  sBody.zoneEdges  = run; break;
                  default:                                         break;
               }
            break;
         }

         case OpLoop:
         {
            const U32 count = slots[n.bits & 7];
            if(count > 4096)
            {
               Con::warnf("T2 layout: %s node %d loop count %u",
                          layout->name, at, count);
               return false;
            }
            for(U32 i = 0; i < count; i++)
               if(!runGraph(stream, layout, n.b, slots, depth + 1, isInitial,
                            write))
                  return false;
            at = n.a;
            continue;
         }

         case OpDataBlockId:
         {
            const U32 dbId = xferInt(stream, n.bits, write, at, n.op);
            U32 slot, part;
            const bool isImage = !write && imageAt(layout, at, &slot, &part) &&
                                 part == T2ImageBlockId;
            U32 soundSlot, soundPart;
            const bool isSound = !write &&
                                 soundAt(layout, at, &soundSlot, &soundPart) &&
                                 soundPart == T2SoundProfile;

               // An image slot names a ShapeBaseImageData, never the object's own
               // datablock.
            if(!write)
            {
               const T2DataBlockFieldRow *dbRow = dbFieldAt(layout, at);
               if(dbRow)
                  noteDbField(dbRow, dbId);
            }

            if(!write)
            {
               U32 state, part;
               if(stateAt(layout, at, &state, &part) && part == T2StateSound)
                  sImageStates[state].sound = S32(dbId);
            }

               // Every GameBase body opens with a flag and, when it is set, the
               // object's own datablock; any other id in the body is something
               // else's -- an image slot's, or a sound slot's profile.
            const T2DataNode &root = layout->nodes[layout->root];
            if(!write && layout == sFieldsLayout && root.op == OpFlag &&
               root.b == at)
            {
               sBody.hasDataBlock = true;
               sBody.dataBlockId = dbId + DataBlockObjectIdFirst;
            }
            // GameBase's own, under the flag every body opens with. The first
            // id a body reads is not always it: a sound slot names a profile.
            if(depth == 0 && at == root.b && root.op == OpFlag)
               sOwnDataBlockId = dbId + DataBlockObjectIdFirst;
            if(isImage)
            {
               sBody.images[slot].hasDataBlock = true;
               sBody.images[slot].dataBlockId = dbId + DataBlockObjectIdFirst;
            }
            // HH: Modified for Tribes 2 compatibility. A sound slot's profile
            // comes less DataBlockObjectIdFirst, as every datablock id does.
            if(isSound)
               sBody.sounds[soundSlot].profile =
                  S32(dbId + DataBlockObjectIdFirst);
            if(!write)
               sDataBlockIds.push_back(dbId + DataBlockObjectIdFirst);
            break;
         }

         case OpSignedFloat:
         {
            const U32 word = xferInt(stream, n.bits, write, at, n.op);
            const T2GhostFieldRow *row = write ? NULL : fieldAt(layout, at);

            // HH: Added for Tribes 2 compatibility. A datablock field named
            // against one of these was read off the wire and then dropped,
            // which cost ParticleData its gravityCoefficient: every particle
            // in a mission fell at whatever the class defaults to.
            if(!write)
            {
               const T2DataBlockFieldRow *dbRow = dbFieldAt(layout, at);
               if(dbRow)
                  noteDbField(dbRow, word);
            }

            if(row && (row->field == T2FieldNormalPhi ||
                       row->field == T2FieldImpactPhi))
               sPhi = signedFloatOf(word, n.bits) * M_PI_F;
            if(row && (row->field == T2FieldNormalTheta ||
                       row->field == T2FieldImpactTheta))
            {
               const F32 theta = signedFloatOf(word, n.bits) * M_HALFPI_F;
               const Point3F v(mSin(sPhi) * mCos(theta),
                               mCos(sPhi) * mCos(theta), mSin(theta));
               if(row->field == T2FieldNormalTheta)
               {
                  sBody.direction = v;
                  sBody.hasDirection = true;
               }
               else
               {
                  sBody.impactNormal = v;
                  sBody.hasImpactNormal = true;
               }
            }

            U32 part;
            if(!write && damageAt(layout, at, &part))
               noteDamage(part, word, n.bits);
            if(!write && shieldAt(layout, at, &part))
               noteShield(part, word, n.bits);
            break;
         }

         case OpFloat:
         case OpRangedF32:
         case OpRangedU32:
         case OpColor:
         {
            const U32 word = xferInt(stream, n.bits, write, at, n.op);
            const T2DataBlockFieldRow *dbRow = write ? NULL
                                                     : dbFieldAt(layout, at);
            if(dbRow)
               noteDbField(dbRow, word);

            U32 part;
            if(!write && damageAt(layout, at, &part))
               noteDamage(part, word, n.bits);
            if(!write && shieldAt(layout, at, &part))
               noteShield(part, word, n.bits);

            const T2GhostFieldRow *row = write ? NULL : fieldAt(layout, at);
            if(row && row->field == T2FieldBeamEnergy)
            {
               sBody.hasBeamEnergy = true;
               sBody.beamEnergy = t2Float(word, n.bits);
            }
            break;
         }

         case OpInt:
         case OpRaw:
         {
            const T2GhostFieldRow *row = write ? NULL : fieldAt(layout, at);

            if(row)
               switch(row->field)
               {
                  case T2FieldTransform:     sTransformAt = sWords.size(); break;
                  case T2FieldAffine:        sAffineAt    = sWords.size(); break;
                  case T2FieldScale:         sScaleAt     = sWords.size(); break;
                  case T2FieldPointWords:    sPointAt     = sWords.size(); break;
                  case T2FieldVelocityWords: sVelocityAt  = sWords.size(); break;
                  case T2FieldExplodeWords:  sExplodeAt   = sWords.size(); break;
                  case T2FieldImpactWords:   sImpactAt    = sWords.size(); break;
                  case T2FieldZapStart:      sZapStartAt  = sWords.size(); break;
                  case T2FieldZapEnd:        sZapEndAt    = sWords.size(); break;
                  case T2FieldAppliedForce:  sForceAt     = sWords.size(); break;
                  case T2FieldInheritedVel:  sInheritedAt = sWords.size(); break;
                  case T2FieldSeekPoint:     sSeekPointAt = sWords.size(); break;
                  default:                                                 break;
               }

            const U32 word = xferInt(stream, n.bits, write, at, n.op);

            if(!write)
            {
               if(row && row->field == T2FieldBeamTarget)
               {
                  sBody.hasBeamTarget = true;
                  sBody.beamTarget = word;
               }

               if(row && row->field == T2FieldSeekObject)
               {
                  sBody.hasSeekObject = true;
                  sBody.seekObject = word;
               }

               U32 state, part;
               if(stateAt(layout, at, &state, &part))
               {
                  ImageState &s = sImageStates[state];
                  if(part == T2StateSequence)
                  {
                     s.hasSequence = true;
                     s.sequence = s.sequenceNegative ? -S32(word) : S32(word);
                  }
                  else if(part == T2StateSequenceVis)
                  {
                     s.hasSequenceVis = true;
                     s.sequenceVis = s.sequenceVisNegative ? -S32(word)
                                                           : S32(word);
                  }
               }
            }

            if(n.bits == 32 && !write)
            {
               if(!sHaveFirstWord32)
               {
                  sHaveFirstWord32 = true;
                  sFirstWord32 = word;
               }
               sWords.push_back(word);
            }
            if(!write)
            {
               const T2DataBlockFieldRow *dbRow = dbFieldAt(layout, at);
               if(dbRow)
                  noteDbField(dbRow, word);
            }
            if(row && row->field == T2FieldYaw && n.bits)
            {
               sBody.hasYaw = true;
               sBody.yaw = (F32)word / (F32)((1 << n.bits) - 1) * M_2PI_F;
            }
            if(row && row->field == T2FieldZAngle)
            {
               // An angle about the Z axis, with the sign of that axis read
               // a node earlier: a heading, whichever way the axis points.
               F32 angle;
               dMemcpy(&angle, &word, sizeof(angle));
               sBody.hasYaw = true;
               sBody.yaw = sAxisNegative ? -angle : angle;
            }
            if(row && row->field == T2FieldSpeed)
               sSpeed = (F32)word / 32.0f;
            if(row && row->field == T2FieldDirection)
               sBody.velocity = normalVector(word, 10) * sSpeed;
            if(row)
               switch(row->field)
               {
                  case T2FieldCurrTick:
                     sBody.hasCurrTick = true;
                     sBody.currTick = word;
                     break;
                  case T2FieldSourceObject:
                     sBody.hasSourceObject = true;
                     sBody.sourceObject = word;
                     break;
                  case T2FieldSourceSlot:
                     sBody.sourceSlot = word;
                     break;
                  case T2FieldVehicleObject:
                     sBody.hasVehicleObject = true;
                     sBody.vehicleObject = word;
                     break;
                  case T2FieldStationObject:
                     sBody.hasStationObject = true;
                     sBody.stationObject = word;
                     break;
                  case T2FieldImpactSound:
                     sBody.impactSound = word;
                     break;
                  case T2FieldAction:
                     sBody.action = word;
                     break;
                  case T2FieldActionPos:
                     sBody.actionPos = t2SignedFloat(word, n.bits);
                     break;
                  case T2FieldArm:
                     sBody.arm = word;
                     break;
                  case T2FieldFieldFade:
                     sBody.fieldFade = word;
                     break;
                  case T2FieldWayPointTeam:
                     sBody.hasWayPointTeam = true;
                     sBody.wayPointTeam = S32(word);
                     break;
                  case T2FieldVelocityMod:
                     dMemcpy(&sBody.velocityMod, &word, sizeof(F32));
                     break;
                  case T2FieldGravityMod:
                     dMemcpy(&sBody.gravityMod, &word, sizeof(F32));
                     break;
                  case T2FieldFadeTime:
                     dMemcpy(&sBody.fadeTime, &word, sizeof(F32));
                     break;
                  case T2FieldHeadPitch:
                     sBody.hasHead = true;
                     sBody.head.x = t2SignedFloat(word, n.bits);
                     break;
                  case T2FieldHeadYaw:
                     sBody.head.y = t2SignedFloat(word, n.bits);
                     break;
                  case T2FieldTurretHeading:
                     sBody.turretHeading = t2Float(word, n.bits);
                     break;
                  case T2FieldTurretPitch:
                     sBody.turretPitch = t2Float(word, n.bits);
                     break;
                  case T2FieldTurretActivation:
                     sBody.turretActivation = t2Float(word, n.bits);
                     break;
                  default:
                     break;
               }

            if(!write)
            {
               U32 slot, part;
               if(imageAt(layout, at, &slot, &part))
               {
                  if(part == T2ImageSkinTag)
                  {
                     sBody.images[slot].hasSkinTag = true;
                     sBody.images[slot].skinTag = word;
                  }
                  else if(part == T2ImageFireCount)
                     sBody.images[slot].fireCount = word;
               }

               if(threadAt(layout, at, &slot, &part))
               {
                  if(part == T2ThreadSequence)
                     sBody.threads[slot].sequence = word;
                  else if(part == T2ThreadState)
                     sBody.threads[slot].state = word;
               }

               if(damageAt(layout, at, &part))
                  noteDamage(part, word, n.bits);
               if(shieldAt(layout, at, &part))
                  noteShield(part, word, n.bits);

               // HH: Modified for Tribes 2 compatibility. Less
               // DataBlockObjectIdFirst on the wire, as above.
               if(soundAt(layout, at, &slot, &part) && part == T2SoundProfile)
                  sBody.sounds[slot].profile =
                     S32(word + DataBlockObjectIdFirst);

               if(shapeAt(layout, at, &part))
                  switch(part)
                  {
                     case T2TargetId:
                        sBody.target = S32(word);
                        break;
                     case T2InvincibleTime:
                        dMemcpy(&sBody.invincibleTime, &word, sizeof(F32));
                        break;
                     case T2InvincibleSpeed:
                        dMemcpy(&sBody.invincibleSpeed, &word, sizeof(F32));
                        break;
                     case T2MountGhost:
                        sBody.mountGhost = S32(word);
                        break;
                     case T2MountNode:
                        sBody.mountNode = word;
                        break;
                     default:
                        break;
                  }

               if(vehicleAt(layout, at, &part))
               {
                  Body::VehicleTail &v = sBody.vehicle;
                  if(part >= T2VehicleSteering && part < T2VehicleMoveRotHere)
                     v.steering[part - T2VehicleSteering] = t2Float(word, 9);
                  else if(part >= T2VehicleMoveRot && part < T2VehicleMoveAxis)
                     v.moveRot[part - T2VehicleMoveRot] = word;
                  else if(part >= T2VehicleMoveAxis &&
                          part < T2VehicleFreeLook)
                     v.moveAxis[part - T2VehicleMoveAxis] = word;
                  else if(part >= T2VehicleWord && part < T2VehicleEnergyHere)
                     v.words[part - T2VehicleWord] = word;
                  else if(part == T2VehicleEnergy)
                     v.energy = t2Float(word, 8);
                  else if(part == T2VehicleThrust)
                  {
                     v.hasThrust = true;
                     v.thrust = word;
                  }
                  else if(part >= T2VehicleWheelWord &&
                          part < T2VehicleParts)
                  {
                     // The loop visits each wheel's three words in turn, so
                     // the count of them read says which wheel this is.
                     const U32 wheel = v.wheelWords++ / 3;
                     if(wheel < MaxWheels)
                     {
                        v.wheels[wheel][part - T2VehicleWheelWord] = word;
                        v.wheelCount = wheel + 1;
                     }
                  }
               }

               U32 state;
               if(stateAt(layout, at, &state, &part) && part == T2StateTimeout)
                  dMemcpy(&sImageStates[state].timeout, &word, sizeof(F32));
               // HH: Added for Tribes 2 compatibility. Read only behind its
               // set flag, so reading it says the state has one.
               if(stateAt(layout, at, &state, &part) &&
                  part == T2StateEnergyDrain)
               {
                  sImageStates[state].hasEnergyDrain = true;
                  dMemcpy(&sImageStates[state].energyDrain, &word,
                          sizeof(F32));
               }
            }
            break;
         }

         case OpPoint:
         {
            Point3F p(0.0f, 0.0f, 0.0f);
            if(write)
            {
               // HH: Modified for Tribes 2 compatibility. A ghost body's position
               // goes out where the walk reads it; a point that is no position
               // keeps going out as the origin it always has.
               const T2GhostFieldRow *row = fieldAt(layout, at);
               if(sGhostWalk && row && row->field == T2FieldPosition &&
                  sWriteBody.hasPosition)
                  p = sWriteBody.position;

               // A vehicle's position is the point in its tail, which the
               // reader keeps apart from the position SceneObject places.
               U32 vehiclePart;
               if(sGhostWalk && vehicleAt(layout, at, &vehiclePart) &&
                  vehiclePart == T2VehiclePosition &&
                  sWriteBody.vehicle.hasPosition)
                  p = sWriteBody.vehicle.position;
               stream->writeCompressedPoint(p, 0.01f);
            }
            else
            {
               stream->readCompressedPoint(&p, 0.01f);
               const T2GhostFieldRow *row = fieldAt(layout, at);
               if(row && row->field == T2FieldPosition)
               {
                  sBody.hasPosition = true;
                  sBody.position = p;
               }

               // Kept apart from the position SceneObject places a body at:
               // a vehicle's goes to its rigid body and is warped to.
               U32 part;
               if(vehicleAt(layout, at, &part) && part == T2VehiclePosition)
                  sBody.vehicle.position = p;
            }
            break;
         }

         case OpString:
            if(write)
               // HH: Modified for Tribes 2 compatibility. A string field keeps
               // where it sits among the body's strings, both ways round.
               stream->writeString(writeText(at));
            else
            {
               stream->readString(buf);
               traced(at, n.op, 0, buf);
               noteString(buf);
               sStrings.push_back(String(buf));

               // A string field keeps where it sits among the body's strings.
               const T2DataBlockFieldRow *dbRow = dbFieldAt(layout, at);
               if(dbRow)
                  noteDbField(dbRow, U32(sStrings.size() - 1));

               const T2GhostFieldRow *row = fieldAt(layout, at);
               if(row && row->field == T2FieldWayPointName)
               {
                  sBody.hasWayPointName = true;
                  dStrncpy(sBody.wayPointName, buf, sizeof(sBody.wayPointName) - 1);
                  sBody.wayPointName[sizeof(sBody.wayPointName) - 1] = 0;
               }

               if(!sFirstString[0])
               {
                  dStrncpy(sFirstString, buf, sizeof(sFirstString) - 1);
                  sFirstString[sizeof(sFirstString) - 1] = 0;
               }

               U32 state, part;
               if(stateAt(layout, at, &state, &part) && part == T2StateName)
                  sImageStates[state].name = buf;

               U32 slot;
               if(imageAt(layout, at, &slot, &part) &&
                  part == T2ImageSkinName)
               {
                  sBody.images[slot].hasSkinName = true;
                  sBody.images[slot].skinName = buf;
               }
            }
            break;

         default:
            Con::warnf("T2 layout: %s unknown op %d at node %d",
                       layout->name, n.op, at);
            return false;
      }
      at = n.a;
   }

   if(at >= 0)
      Con::warnf("T2 layout: %s node %d past end (%d)", layout->name, at,
                 layout->count);
   return at < 0;
}

static const T2DataBlockLayout *findNamed(const char *name,
                                          const T2DataBlockLayout *table,
                                          U32 count)
{
   if(!name)
      return NULL;

   for(U32 i = 0; i < count; i++)
      if(!dStrcmp(table[i].name, name))
         return &table[i];

   return NULL;
}

static bool runNamed(BitStream *stream, const char *name,
                     const T2DataBlockLayout *table, U32 count,
                     bool *found = NULL, bool isInitial = false,
                     bool write = false)
{
   const T2DataBlockLayout *layout = findNamed(name, table, count);
   if(!layout)
      return false;

   if(found)
      *found = true;

   U32 slots[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
   return runGraph(stream, layout, layout->root, slots, 0, isInitial, write);
}

static Vector<StringTableEntry> sUnimplemented(__FILE__, __LINE__);

// HH: Added for Tribes 2 compatibility.
static Vector<StringTableEntry> sUnwritten(__FILE__, __LINE__);

/// A field the class published and the walk did not reach, which means either
/// a field named against the wrong node or a gate this does not model.
static void warnUnwritten(const char *name, U32 field, U32 taken, U32 had)
{
   char keyed[160];
   dSprintf(keyed, sizeof(keyed), "%s field %u", name, field);

   StringTableEntry key = StringTable->insert(keyed);
   for(U32 i = 0; i < sUnwritten.size(); i++)
      if(sUnwritten[i] == key)
         return;
   sUnwritten.push_back(key);

   Con::errorf("T2 datablock write: %s published %u value(s) of field %u and "
               "the body carried %u of them -- the other end sees the rest as "
               "defaults.", name, had, field, taken);
}

static void warnUnimplemented(const char *kind, const char *name, bool write)
{
   char what[192];
   dSprintf(what, sizeof(what), "%s %s", kind, name ? name : "(unnamed)");

   char keyed[256];
   dSprintf(keyed, sizeof(keyed), "%s %s", write ? "write" : "read", what);

   StringTableEntry key = StringTable->insert(keyed);
   for(U32 i = 0; i < sUnimplemented.size(); i++)
      if(sUnimplemented[i] == key)
         return;
   sUnimplemented.push_back(key);

   Con::errorf("No Tribes 2 layout for %s -- the rest of the %s is lost.",
               what, write ? "body we are writing" : "packet");
}

// HH: Added for Tribes 2 compatibility.
/// ShapeBaseData::packData (0x5e5d10) writes the first fields of every shape
/// datablock, whatever its class goes on to add, so they come in the same
/// order in all of them. The recovery numbered each flagged value after the
/// rest of its class, though, so one field is a different node in each. They
/// are found from the root by their shape instead, and given rows there.
/// VehicleData's fields and its subclasses' follow on in the same way.
struct T2ShapeDataMap
{
   const T2DataBlockLayout     *layout;
   Vector<T2DataBlockFieldRow>  rows;
};

static Vector<T2ShapeDataMap *> sShapeDataMaps(__FILE__, __LINE__);

/// A flag whose set arm is a run of values that then rejoins its clear arm,
/// which is how a field sent only when it differs from the default looks.
/// The first value's node, or -1.
static S32 flaggedRun(const T2DataBlockLayout *layout, S32 at, U32 op,
                      U32 bits, U32 count = 1)
{
   const T2DataNode *flag = nodeAt(layout, at);
   if(!isBranch(flag))
      return -1;

   S32 next = flag->b;
   for(U32 i = 0; i < count; i++)
   {
      const T2DataNode *value = nodeAt(layout, next);
      if(!value || value->op != op || value->bits != bits)
         return -1;
      next = value->a;
   }

   return next == flag->a ? flag->b : -1;
}

static void addShapeDataRow(T2ShapeDataMap *map, S32 at, U32 field)
{
   const T2DataNode &n = map->layout->nodes[at];
   const T2DataBlockFieldRow row = { map->layout->name, S16(at), n.op, n.bits,
                                     T2DataBlockField(field) };
   map->rows.push_back(row);
}

/// Finds, from the layout's root, each field in the order
/// ShapeBaseData::unpackData (0x5e63e0) reads them. The fields this engine
/// has no use for are matched all the same, since the run is only sure to be
/// ShapeBaseData's as a whole. *end is the node after shieldEffectScale.
static bool matchShapeData(T2ShapeDataMap *map, S32 *end)
{
   const T2DataBlockLayout *layout = map->layout;
   S32 at = layout->root;

   const S32 crc = flaggedRun(layout, at, OpRaw, 32);
   if(crc < 0)
      return false;
   addShapeDataRow(map, at, T2DbComputeCRC);
   addShapeDataRow(map, crc, T2DbShapeCRC);
   at = layout->nodes[at].a;

   const T2DataNode *n = nodeAt(layout, at);
   if(!n || n->op != OpString)
      return false;
   addShapeDataRow(map, at, T2DbShapeFile);
   at = n->a;

   static const U32 sWords[] =
   {
      T2DbMass, T2DbDrag, T2DbDensity, T2DbMaxEnergy, T2DbCameraMaxDist,
      T2DbCameraMinDist, T2DbCameraDefaultFov, T2DbCameraMinFov,
      T2DbCameraMaxFov,
   };
   for(U32 i = 0; i < ELEMENTS(sWords); i++)
   {
      const S32 word = flaggedRun(layout, at, OpRaw, 32);
      if(word < 0)
         return false;
      addShapeDataRow(map, word, sWords[i]);
      at = layout->nodes[at].a;
   }

   n = nodeAt(layout, at);
   if(!n || n->op != OpString)
      return false;
   addShapeDataRow(map, at, T2DbDebrisShapeName);
   at = n->a;

   // sensorRadius in ten bits, then sensorColor's four bytes.
   const T2DataNode *sensor = nodeAt(layout, at);
   if(!isBranch(sensor) || !isWord(nodeAt(layout, sensor->b), 10))
      return false;
   addShapeDataRow(map, sensor->b, T2DbSensorRadius);
   S32 next = layout->nodes[sensor->b].a;
   for(U32 i = 0; i < 4; i++)
   {
      if(!isWord(nodeAt(layout, next), 8))
         return false;
      addShapeDataRow(map, next, T2DbSensorColorR + i);
      next = layout->nodes[next].a;
   }
   if(next != sensor->a)
      return false;
   at = sensor->a;

   // heatSignature, which a sensor reads a shape by: named now, so a shape
   // that is colder than one can say so.
   const S32 heat = flaggedRun(layout, at, OpRaw, 32);
   if(heat < 0)
      return false;
   addShapeDataRow(map, heat, T2DbHeatSignature);
   at = layout->nodes[at].a;

   static const U32 sStringFields[] = { T2DbCmdCategory, T2DbCmdMiniIconName };
   for(U32 i = 0; i < ELEMENTS(sStringFields); i++)
   {
      n = nodeAt(layout, at);
      if(!n || n->op != OpString)
         return false;
      addShapeDataRow(map, at, sStringFields[i]);
      at = n->a;
   }

   // canControl, canObserve, observeThroughObject, emap, isInvincible and
   // renderWhenDestroyed, in that order.
   static const S32 sFlags[] =
   {
      T2DbCanControl, T2DbCanObserve, T2DbObserveThroughObject, T2DbEmap,
      T2DbIsInvincible, T2DbRenderWhenDestroyed,
   };
   for(U32 i = 0; i < ELEMENTS(sFlags); i++)
   {
      if(!isBareFlag(nodeAt(layout, at)))
         return false;
      if(sFlags[i] >= 0)
         addShapeDataRow(map, at, U32(sFlags[i]));
      at = layout->nodes[at].a;
   }

   static const U32 sIds[] =
   {
      T2DbCmdIcon, T2DbShapeExplosion, T2DbShapeUnderwaterExplosion,
      T2DbShapeDebris,
   };
   for(U32 i = 0; i < ELEMENTS(sIds); i++)
   {
      const S32 id = flaggedRun(layout, at, OpDataBlockId, 11);
      if(id < 0)
         return false;
      addShapeDataRow(map, id, sIds[i]);
      at = layout->nodes[at].a;
   }

   static const U32 sLastFlags[] =
   {
      T2DbInheritEnergyFromMount, T2DbFirstPersonOnly, T2DbUseEyePoint,
   };
   for(U32 i = 0; i < ELEMENTS(sLastFlags); i++)
   {
      if(!isBareFlag(nodeAt(layout, at)))
         return false;
      addShapeDataRow(map, at, sLastFlags[i]);
      at = layout->nodes[at].a;
   }

   // shieldEffectLifetimeMS, then shieldEffectScale's three words.
   if(!isWord(nodeAt(layout, at), 32))
      return false;
   at = layout->nodes[at].a;
   if(flaggedRun(layout, at, OpRaw, 32, 3) < 0)
      return false;
   *end = layout->nodes[at].a;
   return true;
}

/// Each of ShapeBaseData's eight hud blocks: a flag, then hudImageName, a
/// flag for hudImageNameEnemy, and five bare flags.
static bool isHudBlock(const T2DataBlockLayout *layout, S32 at)
{
   const T2DataNode *flag = nodeAt(layout, at);
   if(!isBranch(flag))
      return false;

   const T2DataNode *name = nodeAt(layout, flag->b);
   if(!name || name->op != OpString)
      return false;

   const T2DataNode *enemy = nodeAt(layout, name->a);
   if(!isBranch(enemy))
      return false;
   const T2DataNode *enemyName = nodeAt(layout, enemy->b);
   if(!enemyName || enemyName->op != OpString || enemyName->a != enemy->a)
      return false;

   S32 next = enemy->a;
   for(U32 i = 0; i < 5; i++)
   {
      if(!isBareFlag(nodeAt(layout, next)))
         return false;
      next = layout->nodes[next].a;
   }

   return next == flag->a;
}

/// ShapeBaseData's eight hud blocks, from *at, which is left after them. The
/// enemy image and the five flags are on the wire only after a friendly one.
static bool matchHudBlocks(T2ShapeDataMap *map, S32 *at)
{
   const T2DataBlockLayout *layout = map->layout;
   S32 block = *at;

   for(U32 i = 0; i < 8; i++)
   {
      if(!isHudBlock(layout, block))
         return false;

      const T2DataNode &flag = layout->nodes[block];
      addShapeDataRow(map, flag.b, T2DbHudImageFriendly + i);

      const S32 enemy = layout->nodes[flag.b].a;
      addShapeDataRow(map, layout->nodes[enemy].b, T2DbHudImageEnemy + i);

      static const U32 sFlags[] =
      {
         T2DbHudRenderCenter, T2DbHudRenderModulated, T2DbHudRenderAlways,
         T2DbHudRenderDistance, T2DbHudRenderName,
      };
      S32 next = layout->nodes[enemy].a;
      for(U32 f = 0; f < ELEMENTS(sFlags); f++)
      {
         addShapeDataRow(map, next, sFlags[f] + i);
         next = layout->nodes[next].a;
      }

      block = flag.a;
   }

   *at = block;
   return true;
}

static bool matchWords(T2ShapeDataMap *map, S32 *at, const U32 *fields,
                       U32 count)
{
   for(U32 i = 0; i < count; i++)
   {
      const T2DataNode *n = nodeAt(map->layout, *at);
      if(!isWord(n, 32))
         return false;
      addShapeDataRow(map, *at, fields[i]);
      *at = n->a;
   }
   return true;
}

/// A run of flagged datablock ids, which a clear flag sends as none.
static bool matchIds(T2ShapeDataMap *map, S32 *at, U32 field, U32 count)
{
   for(U32 i = 0; i < count; i++)
   {
      const S32 id = flaggedRun(map->layout, *at, OpDataBlockId, 11);
      if(id < 0)
         return false;
      addShapeDataRow(map, id, field + i);
      *at = map->layout->nodes[*at].a;
   }
   return true;
}

/// VehicleData::unpackData (0x609450) reads its fields after ShapeBaseData's
/// hud blocks, in the same order in every vehicle datablock. *end is the node
/// its subclass carries on from.
static bool matchVehicleData(T2ShapeDataMap *map, S32 at, S32 *end)
{
   static const U32 sBody[] = { T2DbBodyRestitution, T2DbBodyFriction };
   if(!matchWords(map, &at, sBody, ELEMENTS(sBody)) ||
      !matchIds(map, &at, T2DbBodySound, 2))
      return false;

   static const U32 sWords[] =
   {
      T2DbMinImpactSpeed, T2DbSoftImpactSpeed, T2DbHardImpactSpeed,
      T2DbMinRollSpeed, T2DbMaxSteerinAngle, T2DbMaxDrag, T2DbMinDrag,
      T2DbJetForce, T2DbJetEnergyDrain, T2DbMinJetEnergy, T2DbCameraOffset,
      T2DbCameraLag, T2DbTriggerDustHeight, T2DbDustHeight,
      T2DbNumDmgEmitterAreas, T2DbExitSplashSoundVel, T2DbSoftSplashSoundVel,
      T2DbMedSplashSoundVel, T2DbHardSplashSoundVel,
   };
   if(!matchWords(map, &at, sWords, ELEMENTS(sWords)) ||
      !matchIds(map, &at, T2DbWaterSound, 5) ||
      !matchIds(map, &at, T2DbDustEmitter, 1) ||
      !matchIds(map, &at, T2DbDamageEmitter, 3) ||
      !matchIds(map, &at, T2DbSplashEmitter, 2))
      return false;

   static const U32 sTail[] =
   {
      T2DbDamageEmitterOffset,     T2DbDamageEmitterOffset + 1,
      T2DbDamageEmitterOffset + 2, T2DbDamageEmitterOffset + 3,
      T2DbDamageEmitterOffset + 4, T2DbDamageEmitterOffset + 5,
      T2DbDamageLevelTolerance,    T2DbDamageLevelTolerance + 1,
      T2DbSplashFreqMod, T2DbSplashVelEpsilon, T2DbCollDamageThresholdVel,
      T2DbCollDamageMultiplier,
   };
   if(!matchWords(map, &at, sTail, ELEMENTS(sTail)))
      return false;

   *end = at;
   return true;
}

static bool isEnd(const T2DataBlockLayout *layout, S32 at)
{
   const T2DataNode *n = nodeAt(layout, at);
   return n && n->op == OpEnd;
}

/// FlyingVehicleData::unpackData (0x60fc40), after VehicleData's.
static bool matchFlyingVehicleData(T2ShapeDataMap *map, S32 at)
{
   static const U32 sWords[] =
   {
      T2DbManeuveringForce, T2DbHorizontalSurfaceForce,
      T2DbVerticalSurfaceForce, T2DbAutoInputDamping, T2DbSteeringForce,
      T2DbSteeringRollForce, T2DbRollForce, T2DbAutoAngularForce,
      T2DbRotationalDrag, T2DbAutoLinearForce, T2DbMaxAutoSpeed,
      T2DbHoverHeight, T2DbCreateHoverHeight, T2DbMinTrailSpeed,
      T2DbVertThrustMultiple, T2DbMaxForwardSpeed,
   };
   return matchIds(map, &at, T2DbVehicleSound, 2) &&
          matchIds(map, &at, T2DbVehicleJetEmitter, 4) &&
          matchWords(map, &at, sWords, ELEMENTS(sWords)) &&
          isEnd(map->layout, at);
}

/// HoverVehicleData::unpackData (0x616a20), after VehicleData's.
static bool matchHoverVehicleData(T2ShapeDataMap *map, S32 at)
{
   static const U32 sWords[] =
   {
      T2DbDragForce, T2DbVertFactor, T2DbFloatingThrustFactor,
      T2DbMainThrustForce, T2DbReverseThrustForce, T2DbStrafeThrustForce,
      T2DbTurboFactor, T2DbStabLenMin, T2DbStabLenMax,
      T2DbStabSpringConstant, T2DbStabDampingConstant, T2DbGyroDrag,
      T2DbNormalForce, T2DbRestorativeForce, T2DbSteeringForce,
      T2DbRollForce, T2DbPitchForce, T2DbDustTrailOffset,
      T2DbDustTrailOffset + 1, T2DbDustTrailOffset + 2,
      T2DbTriggerTrailHeight, T2DbDustTrailFreqMod,
   };
   static const U32 sLast[] =
   {
      T2DbFloatingGravMag, T2DbBrakingForce, T2DbBrakingActivationSpeed,
   };
   return matchWords(map, &at, sWords, ELEMENTS(sWords)) &&
          matchIds(map, &at, T2DbVehicleSound, 3) &&
          matchIds(map, &at, T2DbVehicleJetEmitter, 3) &&
          matchIds(map, &at, T2DbDustTrailEmitter, 1) &&
          matchWords(map, &at, sLast, ELEMENTS(sLast)) &&
          isEnd(map->layout, at);
}

/// WheeledVehicleData::unpackData (0x6128c0), after VehicleData's: the tire,
/// its emitter, the four sounds, then the springs and the drive.
static bool matchWheeledVehicleData(T2ShapeDataMap *map, S32 at)
{
   static const U32 sTire[] =
   {
      T2DbTireFriction, T2DbTireRestitution, T2DbTireRadius,
      T2DbTireLateralForce, T2DbTireLateralDamping, T2DbTireLateralRelaxation,
      T2DbTireLongitudinalForce, T2DbTireLongitudinalDamping,
      T2DbTireLongitudinalRelaxation,
   };
   static const U32 sDrive[] =
   {
      T2DbSpringForce, T2DbSpringDamping, T2DbAntiSwayForce,
      T2DbAntiRockForce, T2DbMaxWheelSpeed, T2DbEngineTorque,
      T2DbBrakeTorque, T2DbStaticLoadScale, T2DbStabilizerForce,
      T2DbGyroForce, T2DbGyroDamping,
   };
   return matchWords(map, &at, sTire, ELEMENTS(sTire)) &&
          matchIds(map, &at, T2DbTireEmitter, 1) &&
          matchIds(map, &at, T2DbVehicleSound, 4) &&
          matchWords(map, &at, sDrive, ELEMENTS(sDrive)) &&
          isEnd(map->layout, at);
}

/// Each run is kept only whole, so a layout it was not found in carries no
/// rows of it at all.
static bool keepRun(T2ShapeDataMap *map, U32 from, bool found)
{
   if(!found)
      map->rows.setSize(from);
   return found;
}

// HH: Added for Tribes 2 compatibility.
/// Every projectile datablock in the game opens and closes the same way,
/// whatever its class puts between: twenty-four nodes of ProjectileData's own
/// fields, and a tail of twenty-five -- the light it casts, the fifteen
/// datablocks it can name, and its scale. Only the middle is the class's, so
/// the shared part is found by that shape rather than numbered per class.
///
/// Settled by asking a retail server: a datablock declared at its console goes
/// out to a client that joins after, so a body whose every field holds a value
/// nothing else could have written names its own nodes. Twelve of the thirteen
/// projectile classes answered with the same opening, node for node.
static const U32 sT2ProjectileIds[] =
{
   // Ascending, which is the order a body reads them in; the flags that gate
   // them run the other way, from node 5 for the last of these.
   T2DbProjectileDecal + 5,
   T2DbProjectileDecal + 4,
   T2DbProjectileDecal + 3,
   T2DbProjectileDecal + 2,
   T2DbProjectileDecal + 1,
   T2DbProjectileDecal,
   T2DbProjectileFireSound,
   T2DbProjectileWetFireSound,
   T2DbProjectileSound,
   T2DbProjectileSplash,
   T2DbProjectileUnderwaterExplosion,
   T2DbExplosion,
   T2DbProjectileBubbleEmitter,
   T2DbProjectileDelayEmitter,
   T2DbProjectileBaseEmitter,
};

/// The light, which ProjectileData writes behind the hasLight flag as the
/// radius over twenty at eight bits and the colour at seven (0x0063127d),
/// with the colour it has under water behind a flag of its own (0x006312db)
/// in the three nodes before.
static const U32 sT2ProjectileLight[] =
{
   T2DbProjectileWaterLightColorR,
   T2DbProjectileWaterLightColorG,
   T2DbProjectileWaterLightColorB,
   T2DbProjectileLightRadius,
   T2DbProjectileLightColorR,
   T2DbProjectileLightColorG,
   T2DbProjectileLightColorB,
};

static const U8 sT2ProjectileLightBits[] = { 7, 7, 7, 8, 7, 7, 7 };

/// Whether a class names a node of its own in the table, which the shared
/// matcher must then leave alone: a seeker's exhaust node and casing shape
/// are strings its middle carries under names of their own, so the generic
/// run of textures must not claim those nodes as well. The table is read
/// rather than the rows resolved against this layout, because a matcher's
/// answer is cached and must not depend on what has been resolved yet.
static bool namesNodeInTable(const char *cls, S32 at)
{
   for(U32 i = 0; i < ELEMENTS(sT2DataBlockFields); i++)
      if(sT2DataBlockFields[i].node == at &&
         !dStrcmp(sT2DataBlockFields[i].cls, cls))
         return true;

   return false;
}

static bool matchProjectileData(T2ShapeDataMap *map)
{
   const T2DataBlockLayout *layout = map->layout;

   // The tail is twenty-five nodes and the opening twenty-four, with at least
   // one node of the class's own between them.
   if(layout->root != 0 || layout->count < 50)
      return false;

   if(!nodeAt(layout, 0) || layout->nodes[0].op != OpString)
      return false;
   if(!isWord(nodeAt(layout, 1), 32) || !isWord(nodeAt(layout, 2), 32))
      return false;

   // A flag it keeps the value of, and then eighteen it does not: one for its
   // scale, fifteen for the datablocks it names, one for its light and one
   // for the colour that light has under water.
   const T2DataNode *faceViewer = nodeAt(layout, 3);
   if(!faceViewer || faceViewer->op != OpFlag || faceViewer->bits != 1 ||
      faceViewer->a != faceViewer->b)
      return false;

   for(U32 i = 4; i <= 21; i++)
      if(!isBranch(nodeAt(layout, S32(i))))
         return false;

   if(!isWord(nodeAt(layout, 22), 8) || !isWord(nodeAt(layout, 23), 32))
      return false;

   const U32 scaleAt = layout->count - 3;
   const U32 idsAt   = layout->count - 18;
   const U32 lightAt = layout->count - 25;

   for(U32 i = 0; i < 3; i++)
      if(!isWord(nodeAt(layout, S32(scaleAt + i)), 32))
         return false;

   for(U32 i = 0; i < ELEMENTS(sT2ProjectileIds); i++)
   {
      const T2DataNode *n = nodeAt(layout, S32(idsAt + i));
      if(!n || n->op != OpDataBlockId || n->bits != 11)
         return false;
   }

   for(U32 i = 0; i < ELEMENTS(sT2ProjectileLight); i++)
   {
      const T2DataNode *n = nodeAt(layout, S32(lightAt + i));
      if(!n || n->op != OpFloat || n->bits != sT2ProjectileLightBits[i])
         return false;
   }

   addShapeDataRow(map, 0, T2DbProjectileShapeName);
   addShapeDataRow(map, 1, T2DbProjectileEmitterDelay);
   addShapeDataRow(map, 2, T2DbProjectileBubbleEmitTime);
   addShapeDataRow(map, 3, T2DbFaceViewer);
   addShapeDataRow(map, 22, T2DbProjectileExplodeOnWaterImpact);
   addShapeDataRow(map, 23, T2DbProjectileDepthTolerance);

   static const U32 sScale[] = { T2DbScaleX, T2DbScaleY, T2DbScaleZ };
   for(U32 i = 0; i < 3; i++)
      addShapeDataRow(map, S32(scaleAt + i), sScale[i]);

   for(U32 i = 0; i < ELEMENTS(sT2ProjectileIds); i++)
      addShapeDataRow(map, S32(idsAt + i), sT2ProjectileIds[i]);

   for(U32 i = 0; i < ELEMENTS(sT2ProjectileLight); i++)
      addShapeDataRow(map, S32(lightAt + i), sT2ProjectileLight[i]);

   // The textures a class's own middle names, in the order it reads them: a
   // bullet's streak and its cross, a repair beam's two, a sniper's twelve.
   // A node the class names itself is that field's, not one of these, and it
   // takes none of their order with it.
   U32 texture = 0;
   for(U32 at = 24; at < lightAt && texture < 12; at++)
      if(layout->nodes[at].op == OpString &&
         !namesNodeInTable(layout->name, S32(at)))
         addShapeDataRow(map, S32(at), T2DbProjectileString + texture++);

   return true;
}

static const T2ShapeDataMap *resolveShapeData(const T2DataBlockLayout *layout)
{
   for(U32 i = 0; i < sShapeDataMaps.size(); i++)
      if(sShapeDataMaps[i]->layout == layout)
         return sShapeDataMaps[i];

   T2ShapeDataMap *map = new T2ShapeDataMap;
   map->layout = layout;
   S32 at;

   // HH: A projectile datablock opens its own way, not ShapeBaseData's.
   if(matchProjectileData(map))
   {
      Con::printf("T2 layout: %s opens with ProjectileData's fields",
                  layout->name);
      sShapeDataMaps.push_back(map);
      return map;
   }

   if(matchShapeData(map, &at))
   {
      Con::printf("T2 layout: %s opens with ShapeBaseData's fields",
                  layout->name);

      U32 from = map->rows.size();
      const bool hud = keepRun(map, from, matchHudBlocks(map, &at));

      from = map->rows.size();
      if(hud && keepRun(map, from, matchVehicleData(map, at, &at)))
      {
         from = map->rows.size();
         const char *tail = NULL;
         if(keepRun(map, from, matchFlyingVehicleData(map, at)))
            tail = "FlyingVehicleData's";
         else if(keepRun(map, from, matchHoverVehicleData(map, at)))
            tail = "HoverVehicleData's";
         else if(keepRun(map, from, matchWheeledVehicleData(map, at)))
            tail = "WheeledVehicleData's";
         Con::printf("T2 layout: %s carries VehicleData's fields%s%s",
                     layout->name, tail ? " and " : "", tail ? tail : "");
      }
   }
   else
      map->rows.clear();

   sShapeDataMaps.push_back(map);
   return map;
}

static void resolveDataBlockFields(U32 classId, const T2DataBlockLayout *layout)
{
   if(S32(classId) == sDbRowsFor)
      return;

   sDbRowsFor = S32(classId);
   sDbRowCount = 0;
   sDbLayout = layout;

   for(U32 i = 0; i < ELEMENTS(sT2DataBlockFields); i++)
   {
      const T2DataBlockFieldRow &row = sT2DataBlockFields[i];
      if(dStrcmp(row.cls, layout->name))
         continue;

      if(row.node < 0 || U32(row.node) >= layout->count)
      {
         Con::errorf("T2 datablock field: %s node %d is past the end of its "
                     "layout -- this class is acting on its defaults.",
                     layout->name, row.node);
         continue;
      }

      const T2DataNode &n = layout->nodes[row.node];
      if(n.op != row.op || n.bits != row.bits)
      {
         Con::errorf("T2 datablock field: %s node %d is op %d of %d bits, not "
                     "the op %d of %d bits it was named against -- the layout "
                     "moved under the field, so this class is acting on its "
                     "defaults.", layout->name, row.node, n.op, n.bits,
                     row.op, row.bits);
         continue;
      }

      if(sDbRowCount >= ELEMENTS(sDbRows))
      {
         Con::errorf("T2 datablock field: %s names more fields than there is "
                     "room for; node %d is being ignored.", layout->name,
                     row.node);
         continue;
      }

      sDbRows[sDbRowCount++] = &row;
   }

   const T2ShapeDataMap *shape = resolveShapeData(layout);
   for(U32 i = 0; i < shape->rows.size(); i++)
   {
      if(sDbRowCount >= ELEMENTS(sDbRows))
      {
         Con::errorf("T2 datablock field: %s names more fields than there is "
                     "room for; node %d is being ignored.", layout->name,
                     shape->rows[i].node);
         continue;
      }

      sDbRows[sDbRowCount++] = &shape->rows[i];
   }
}

static bool runDataBlock(BitStream *stream, U32 classId, bool write)
{
   AssertFatal(ELEMENTS(sT2DataBlocks) == NetClassTable::DataBlockCount,
      "The datablock layouts are not one per net class id!");

   // HH: Modified for Tribes 2 compatibility. These are what a read leaves
   // behind for its class to pick up; a write arrives with them already
   // holding what the class published.
   if(!write)
   {
      sShapeName[0] = 0;
      sDataBlockIds.clear();
      sStrings.clear();
   }
   if(classId >= ELEMENTS(sT2DataBlocks))
   {
      char id[32];
      dSprintf(id, sizeof(id), "class id %u", classId);
      warnUnimplemented("datablock", id, write);
      return false;
   }

   const T2DataBlockLayout *layout = &sT2DataBlocks[classId];
   resolveDataBlockFields(classId, layout);
   // HH: Modified for Tribes 2 compatibility. A read starts from nothing
   // known; a write starts from what the class published.
   if(!write)
      for(U32 i = 0; i < T2DbFieldCount; i++)
      {
         sDbHas[i] = false;
         sDbList[i].clear();
      }
   else
   {
      Plan::resolve(layout);
      for(U32 i = 0; i < T2DbFieldCount; i++)
         sDbTaken[i] = 0;
   }

   // HH: Added for Tribes 2 compatibility.
   sStates = resolveStates(layout);
   sImageStates.setSize(sStates->states);
   for(U32 i = 0; i < sImageStates.size(); i++)
   {
      ImageState &s = sImageStates[i];
      s.name = String::EmptyString;
      for(U32 t = 0; t < ImageState::TransitionCount; t++)
         s.transition[t] = -1;
      s.hasTimeout = false;
      s.timeout = 0.0f;
      s.waitForTimeout = false;
      s.fire = false;
      s.ejectShell = false;
      s.direction = false;
      s.loaded = 0;
      s.spin = 0;
      s.recoil = 0;
      s.sound = -1;
      s.hasSequence = false;
      s.sequence = -1;
      s.hasSequenceVis = false;
      s.sequenceVis = -1;
      s.sequenceNegative = false;
      s.sequenceVisNegative = false;
      s.hasEnergyDrain = false;
      s.energyDrain = 0.0f;
      s.shockwave = false;
      s.fifthFlag = false;
      s.sequenceRandomFlash = false;
      s.ignoreLoadedForReady = false;
   }

   // HH: Added for Tribes 2 compatibility.
   const char *traceName = Con::getVariable("$pref::Net::traceLayout");
   sTrace = !write && traceName && traceName[0] &&
            namedInList(traceName, layout->name);
   if(sTrace)
   {
      sTraceClass = layout->name;
      sTraceBody++;
   }

   U32 slots[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
   const bool ok = runGraph(stream, layout, layout->root, slots, 0, false,
                            write);
   sTrace = false;

   // HH: Added for Tribes 2 compatibility. A field the class published that
   // the walk never came to is a field the other end will not see, which is
   // worth hearing about once rather than hunting for in the body.
   // A publisher shared by a family of classes offers every field any of them
   // carries, so a field this layout has no node for is not a loss: what is
   // worth hearing about is a field the layout does name and the walk still
   // did not come to.
   if(write && ok)
      for(U32 i = 0; i < T2DbFieldCount; i++)
      {
         if(!sDbHas[i] || sDbTaken[i] >= U32(sDbList[i].size()))
            continue;

         bool named = false;
         for(U32 r = 0; r < sDbRowCount && !named; r++)
            named = U32(sDbRows[r]->field) == i;

         if(named)
            warnUnwritten(layout->name, i, sDbTaken[i], sDbList[i].size());
      }

   return ok;
}

static bool isRawRun(const T2DataBlockLayout *layout, S32 at, U32 words)
{
   for(U32 i = 0; i < words; i++)
   {
      if(at < 0 || U32(at) >= layout->count)
         return false;

      const T2DataNode &n = layout->nodes[at];
      if(n.op != OpRaw || n.bits != 32)
         return false;

      at = n.a;
   }

   return true;
}

/// ShapeBase::unpackUpdate's cloak block (0x005ef937), for the classes whose
/// rows do not name it: a flag for the block, whether the shape is cloaked,
/// the controlled flag, then the fade -- whether one has begun; if not,
/// whether the shape shows at all; if so, whether it goes out and over how
/// long. Every arm ends where the block's clear one does.
struct T2CloakRows
{
   const T2DataBlockLayout *layout;
   Vector<T2GhostFieldRow>  rows;
};

static Vector<T2CloakRows *> sCloakRows(__FILE__, __LINE__);

static bool matchCloak(const T2DataBlockLayout *layout, S32 top, S16 *nodes)
{
   const T2DataNode *block = nodeAt(layout, top);
   if(!isBranch(block))
      return false;

   const T2DataNode *cloaked = nodeAt(layout, block->b);
   if(!isBareFlag(cloaked))
      return false;
   const T2DataNode *controlled = nodeAt(layout, cloaked->a);
   if(!isBareFlag(controlled))
      return false;

   const T2DataNode *fading = nodeAt(layout, controlled->a);
   if(!isBranch(fading))
      return false;
   const T2DataNode *visible = nodeAt(layout, fading->a);
   const T2DataNode *out = nodeAt(layout, fading->b);
   if(!isBareFlag(visible) || visible->a != block->a || !isBareFlag(out))
      return false;
   const T2DataNode *time = nodeAt(layout, out->a);
   if(!isWord(time, 32) || time->a != block->a)
      return false;

   nodes[0] = S16(block->b);
   nodes[1] = S16(controlled->a);
   nodes[2] = S16(fading->a);
   nodes[3] = S16(fading->b);
   nodes[4] = S16(out->a);
   nodes[5] = S16(cloaked->a);
   return true;
}

static const T2CloakRows *resolveCloak(const T2DataBlockLayout *layout)
{
   for(U32 i = 0; i < sCloakRows.size(); i++)
      if(sCloakRows[i]->layout == layout)
         return sCloakRows[i];

   T2CloakRows *map = new T2CloakRows;
   map->layout = layout;

   static const T2GhostField sFields[6] =
   {
      T2FieldCloaked, T2FieldFading, T2FieldFadeVisible, T2FieldFadeOut,
      T2FieldFadeTime, T2FieldCloakControlled,
   };

   S16 nodes[6];
   U32 blocks = 0;
   for(U32 i = 0; i < layout->count; i++)
   {
      // Two blocks would be two cloaks to choose between, and nothing to
      // choose by, so only the first one counts.
      if(!matchCloak(layout, S32(i), nodes) || blocks++)
         continue;

      for(U32 f = 0; f < 6; f++)
      {
         const T2DataNode &n = layout->nodes[nodes[f]];
         T2GhostFieldRow row = { layout->name, nodes[f], n.op, n.bits,
                                 sFields[f] };
         map->rows.push_back(row);
      }
   }

   if(blocks > 1)
      Con::warnf("T2 layout: %s has %d blocks shaped like ShapeBase's cloak; "
                 "the first is being taken", layout->name, blocks);

   sCloakRows.push_back(map);
   return map;
}

static void resolveGhostFields(const char *className)
{
   if(className == sFieldsFor)
      return;

   sFieldsFor = className;
   sRowCount = 0;
   sFieldsLayout = NULL;
   sImages = NULL;
   sThreads = NULL;
   sDamage = NULL;
   sShield = NULL;
   sShape = NULL;
   sSounds = NULL;
   sVehicle = NULL;

   const T2DataBlockLayout *layout =
      findNamed(className, sT2GhostsRecovered, ELEMENTS(sT2GhostsRecovered));
   if(!layout)
      return;

   sFieldsLayout = layout;
   sImages = resolveImages(layout);
   sThreads = resolveThreads(layout);
   sDamage = resolveDamage(layout);
   sShield = resolveShield(layout);
   sShape = resolveShape(layout);
   sSounds = resolveSounds(layout);
   sVehicle = resolveVehicle(layout);

   for(U32 i = 0; i < ELEMENTS(sT2GhostFields); i++)
   {
      const T2GhostFieldRow &row = sT2GhostFields[i];
      if(dStrcmp(row.cls, className))
         continue;

      if(row.node < 0 || U32(row.node) >= layout->count)
      {
         Con::errorf("T2 field: %s node %d is past the end of its layout -- "
                     "the transform of this class is not being read.",
                     className, row.node);
         continue;
      }

      const T2DataNode &n = layout->nodes[row.node];
      if(n.op != row.op || n.bits != row.bits)
      {
         Con::errorf("T2 field: %s node %d is op %d of %d bits, not the op %d "
                     "of %d bits it was named against -- the layout moved "
                     "under the field, so the transform of this class is not "
                     "being read.", className, row.node, n.op, n.bits,
                     row.op, row.bits);
         continue;
      }

      const U32 words = t2FieldWords(row.field);
      if(words && !isRawRun(layout, row.node, words))
      {
         Con::errorf("T2 field: %s node %d does not start %d words of float "
                     "-- the layout moved under the field, so the transform "
                     "of this class is not being read.", className, row.node,
                     words);
         continue;
      }

      if(sRowCount >= ELEMENTS(sRows))
      {
         Con::errorf("T2 field: %s names more fields than there is room for; "
                     "node %d is being ignored.", className, row.node);
         continue;
      }

      sRows[sRowCount++] = &row;
   }

   // Only Player's rows name its cloak; every other shape's is found by its
   // shape, so that a vehicle bought at a pad stays hidden until it is built.
   bool named = false;
   for(U32 i = 0; i < sRowCount; i++)
      named |= sRows[i]->field == T2FieldCloaked;

   const T2CloakRows *cloak = named ? NULL : resolveCloak(layout);
   for(U32 i = 0; cloak && i < cloak->rows.size(); i++)
   {
      if(sRowCount >= ELEMENTS(sRows))
      {
         Con::errorf("T2 field: %s names more fields than there is room for; "
                     "its cloak is being ignored.", className);
         break;
      }
      sRows[sRowCount++] = &cloak->rows[i];
   }
}

static F32 wordFloat(U32 at)
{
   F32 f;
   dMemcpy(&f, &sWords[at], sizeof(f));
   return f;
}

static void assembleBody()
{
   if(sTransformAt >= 0 && sWords.size() >= U32(sTransformAt) + 16)
   {
      F32 *m = sBody.rotation;
      for(U32 i = 0; i < 16; i++)
         m[i] = wordFloat(sTransformAt + i);

      sBody.hasRotation = true;
      sBody.position = sBody.rotation.getPosition();
      sBody.hasPosition = true;
   }
   else if(sAffineAt >= 0 && sWords.size() >= U32(sAffineAt) + 6)
   {
      QuatF q;
      q.x = wordFloat(sAffineAt + 3);
      q.y = wordFloat(sAffineAt + 4);
      q.z = wordFloat(sAffineAt + 5);
      q.w = mSqrt(1.0f - getMin(q.x * q.x + q.y * q.y + q.z * q.z, 1.0f));
      if(sQuatNegative)
         q.w = -q.w;

      q.setMatrix(&sBody.rotation);
      sBody.hasRotation = true;
      sBody.position.set(wordFloat(sAffineAt), wordFloat(sAffineAt + 1),
                         wordFloat(sAffineAt + 2));
      sBody.hasPosition = true;
   }

   if(sPointAt >= 0 && sWords.size() >= U32(sPointAt) + 3)
   {
      sBody.position.set(wordFloat(sPointAt), wordFloat(sPointAt + 1),
                         wordFloat(sPointAt + 2));
      sBody.hasPosition = true;
   }

   if(sVelocityAt >= 0 && sWords.size() >= U32(sVelocityAt) + 3)
   {
      sBody.velocity.set(wordFloat(sVelocityAt), wordFloat(sVelocityAt + 1),
                         wordFloat(sVelocityAt + 2));
      sBody.hasVelocity = true;
   }

   if(sScaleAt >= 0 && sWords.size() >= U32(sScaleAt) + 3)
   {
      sBody.scale.set(wordFloat(sScaleAt), wordFloat(sScaleAt + 1),
                      wordFloat(sScaleAt + 2));
      sBody.hasScale = true;
   }

   if(sExplodeAt >= 0 && sWords.size() >= U32(sExplodeAt) + 3)
   {
      sBody.explodePoint.set(wordFloat(sExplodeAt), wordFloat(sExplodeAt + 1),
                             wordFloat(sExplodeAt + 2));
      sBody.hasExplodePoint = true;
   }

   if(sImpactAt >= 0 && sWords.size() >= U32(sImpactAt) + 3)
   {
      sBody.impactNormal.set(wordFloat(sImpactAt), wordFloat(sImpactAt + 1),
                             wordFloat(sImpactAt + 2));
      sBody.hasImpactNormal = true;
   }

   if(sForceAt >= 0 && sWords.size() >= U32(sForceAt) + 3)
   {
      sBody.appliedForce.set(wordFloat(sForceAt), wordFloat(sForceAt + 1),
                             wordFloat(sForceAt + 2));
      sBody.hasAppliedForce = true;
   }

   if(sZapStartAt >= 0 && sZapEndAt >= 0 &&
      sWords.size() >= U32(sZapEndAt) + 3)
   {
      sBody.zapStart.set(wordFloat(sZapStartAt), wordFloat(sZapStartAt + 1),
                         wordFloat(sZapStartAt + 2));
      sBody.zapEnd.set(wordFloat(sZapEndAt), wordFloat(sZapEndAt + 1),
                       wordFloat(sZapEndAt + 2));
      sBody.hasZap = true;
   }

   if(sInheritedAt >= 0 && sWords.size() >= U32(sInheritedAt) + 3)
   {
      sBody.inheritedVel.set(wordFloat(sInheritedAt),
                             wordFloat(sInheritedAt + 1),
                             wordFloat(sInheritedAt + 2));
      sBody.hasInheritedVel = true;
   }

   if(sSeekPointAt >= 0 && sWords.size() >= U32(sSeekPointAt) + 3)
   {
      sBody.seekPoint.set(wordFloat(sSeekPointAt), wordFloat(sSeekPointAt + 1),
                          wordFloat(sSeekPointAt + 2));
      sBody.hasSeekPoint = true;
   }
}

// HH: Added for Tribes 2 compatibility.
/// Everything a body says nothing about, so that a read says what came
/// and a write says what a class put there.
void clearBody(Body *body)
{
   body->hasDataBlock = false;
   body->dataBlockId = 0;
   body->hasPosition = false;
   body->hasYaw = false;
   body->hasHead = false;
   body->hasRotation = false;
   body->hasScale = false;
   body->hasVelocity = false;
   body->hasDirection = false;
   body->flightWords = false;
   body->hasImpactNormal = false;
   body->hasBeamTarget = false;
   body->hasZap = false;
   body->zapHit = false;
   body->hasInheritedVel = false;
   body->hasSeekInfo = false;
   body->hasSeekObject = false;
   body->hasSeekPoint = false;
   body->seekCoasting = false;
   body->hasDamage = false;
   body->hasDamageState = false;
   body->blowApart = false;
   body->hasDamageDir = false;
   body->hasShield = false;
   body->shieldNormal.set(0.0f, 0.0f, 1.0f);
   body->shieldEnergy = 0.0f;
   body->hasExplodePoint = false;
   body->hasCurrTick = false;
   body->hasSourceObject = false;
   body->sourceSlot = 0;
   body->hasVehicleObject = false;
   body->hasStationObject = false;
   body->hasEmitterBlock = false;
   body->emitterBlockId = 0;
   body->targetChanged = false;
   body->hasTarget = false;
   body->target = -1;
   body->quickSplash = false;
   body->hasJetting = false;
   body->jetting = false;
   body->controlledHere = false;
   body->hasRotate = false;
   body->rotate = false;
   body->hasStatic = false;
   body->isStatic = false;
   body->hasAtRest = false;
   body->atRest = false;
   body->hasWarp = false;
   body->warp = false;
   body->hasImpactSound = false;
   body->impactSound = 0;
   body->hasAction = false;
   body->action = 0;
   body->actionHold = false;
   body->actionAtEnd = false;
   body->actionFirstPerson = false;
   body->hasActionPos = false;
   body->actionPos = 0.0f;
   body->hasArm = false;
   body->arm = 0;
   body->hasInvincible = false;
   body->invincibleTime = 0.0f;
   body->invincibleSpeed = 0.0f;
   body->hasFieldState = false;
   body->fieldState = 0;
   body->hasBeaconType = false;
   body->beaconType = 0;
   body->fieldFade = 0;
   const Body::Run none = { -1, 0 };
   body->zonePoints = none;
   body->zonePlanes = none;
   body->zoneEdges = none;
   body->velocityMod = 1.0f;
   body->gravityMod = 1.0f;
   body->hasAppliedForce = false;
   body->appliedForce.set(0.0f, 0.0f, 0.0f);
   body->hasZoneActive = false;
   body->zoneActive = false;
   body->hasCloaked = false;
   body->cloaked = false;
   body->cloakControlled = false;
   body->hasFade = false;
   body->fading = false;
   body->fadeVisible = false;
   body->fadeOut = false;
   body->fadeTime = 0.0f;
   body->hasMount = false;
   body->mountGhost = -1;
   body->mountNode = 0;
   body->hasPowered = false;
   body->powered = false;
   body->hasWayPointName = false;
   body->wayPointName[0] = 0;
   body->hasWayPointTeam = false;
   body->wayPointTeam = 0;
   body->hasWayPointHidden = false;
   body->wayPointHidden = false;
   body->hasTurretAim = false;
   body->turretHeading = 0.0f;
   body->turretPitch = 0.0f;
   body->turretActivation = 0.0f;
   body->turretMounted = false;
   body->turretCapacitor = 0.0f;
   body->turretControlled = false;
   body->beamInitial = false;
   body->beamHit = false;
   body->beamWet = false;
   body->beamFollow = false;
   body->hasBeamEnergy = false;
   body->beamEnergy = 1.0f;
   for(U32 i = 0; i < MaxImages; i++)
   {
      Body::Image &image = body->images[i];
      image.present = false;
      image.hasDataBlock = false;
      image.dataBlockId = 0;
      image.hasSkinName = false;
      image.skinName = String::EmptyString;
      image.hasSkinTag = false;
      image.skinTag = 0;
      image.triggerDown = false;
      image.loaded = false;
      image.ammo = false;
      image.wet = false;
      image.target = false;
      image.fireCount = 0;
      image.fireOnInitial = false;
   }
   for(U32 i = 0; i < MaxThreads; i++)
   {
      Body::Thread &thread = body->threads[i];
      thread.present = false;
      thread.sequence = 0;
      thread.state = 0;
      thread.forward = false;
      thread.atEnd = false;
   }
   for(U32 i = 0; i < MaxSounds; i++)
   {
      Body::Sound &sound = body->sounds[i];
      sound.present = false;
      sound.play = false;
      sound.profile = -1;
   }
   dMemset(&body->vehicle, 0, sizeof(body->vehicle));
}

static bool runGhost(BitStream *stream, const char *className,
                     bool isInitial, bool write, const Subject *subject)
{
   sSubject = subject ? *subject : Subject();
   sWriteInitial = isInitial;
   sOwnDataBlockId = 0;
   sFirstString[0] = 0;
   sHaveFirstWord32 = false;
   sFirstWord32 = 0;
   sStrings.clear();
   sWords.clear();
   clearBody(&sBody);
   sTransformAt = -1;
   sAffineAt = -1;
   sScaleAt = -1;
   sPointAt = -1;
   sVelocityAt = -1;
   sExplodeAt = -1;
   sImpactAt = -1;
   sZapStartAt = -1;
   sZapEndAt = -1;
   sForceAt = -1;
   sInheritedAt = -1;
   sSeekPointAt = -1;
   sQuatNegative = false;
   sAxisNegative = false;
   sSpeed = 0.0f;
   sPhi = 0.0f;
   sDamagePhi = 0.0f;
   sShieldPhi = 0.0f;
   resolveGhostFields(className);
   bool found = false;
   const bool outerGhost = sGhostWalk;
   sGhostWalk = write;
   const bool ok = runNamed(stream, className, sT2GhostsRecovered,
                            ELEMENTS(sT2GhostsRecovered), &found, isInitial,
                            write);
   sGhostWalk = outerGhost;
   if(!found)
      warnUnimplemented("ghost", className, write);
   if(ok && !write)
      assembleBody();
   return ok;
}

static bool runEvent(BitStream *stream, const char *className, bool write)
{
   bool found = false;
   const bool ok = runNamed(stream, className, sT2EventsRecovered,
                            ELEMENTS(sT2EventsRecovered), &found, false,
                            write);
   if(found)
      return ok;

   const bool shipped = runNamed(stream, className, sT2Events,
                                 ELEMENTS(sT2Events), &found, false, write);
   if(!found)
      warnUnimplemented("event", className, write);
   return shipped;
}

static bool runPacketData(BitStream *stream, const char *className,
                          GhostClassFn resolve, void *ctx, bool write,
                          const Subject *subject)
{
   sResolve = resolve;
   sResolveCtx = ctx;

   // A Player's packet data goes on into its vehicle's, which is another
   // object's: the player's subject is back in force once that returns.
   const Subject outer = sSubject;
   const U32 outerOwn = sOwnDataBlockId;
   sSubject = subject ? *subject : Subject();
   sOwnDataBlockId = 0;
   const bool outerGhost = sGhostWalk;
   sGhostWalk = false;

   bool found = false;
   bool ok = runNamed(stream, className, sT2PacketDataRecovered,
                      ELEMENTS(sT2PacketDataRecovered), &found, false, write);
   if(!found)
      ok = runNamed(stream, className, sT2PacketData,
                    ELEMENTS(sT2PacketData), &found, false, write);
   if(!found)
      warnUnimplemented("control object", className, write);

   sSubject = outer;
   sOwnDataBlockId = outerOwn;
   sGhostWalk = outerGhost;
   return ok;
}

bool readDataBlock(BitStream *stream, U32 classId)
{
   return runDataBlock(stream, classId, false);
}

bool readGhost(BitStream *stream, const char *className, bool isInitial,
               const Subject *subject)
{
   return runGhost(stream, className, isInitial, false, subject);
}

bool readEvent(BitStream *stream, const char *className)
{
   return runEvent(stream, className, false);
}

bool readPacketData(BitStream *stream, const char *className,
                    GhostClassFn resolve, void *ctx, const Subject *subject)
{
   return runPacketData(stream, className, resolve, ctx, false, subject);
}

bool writeDataBlock(BitStream *stream, U32 classId)
{
   return runDataBlock(stream, classId, true);
}

bool writeGhost(BitStream *stream, const char *className, bool isInitial,
                const Subject *subject)
{
   return runGhost(stream, className, isInitial, true, subject);
}

bool writeEvent(BitStream *stream, const char *className)
{
   return runEvent(stream, className, true);
}

bool writePacketData(BitStream *stream, const char *className,
                     GhostClassFn resolve, void *ctx, const Subject *subject)
{
   return runPacketData(stream, className, resolve, ctx, true, subject);
}

}
