//-----------------------------------------------------------------------------
// Copyright (c) 2012 GarageGames, LLC
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to
// deal in the Software without restriction, including without limitation the
// rights to use, copy, modify, merge, publish, distribute, sublicense, and/or
// sell copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in
// all copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
// FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
// IN THE SOFTWARE.
//-----------------------------------------------------------------------------

#include "platform/platform.h"
#include "core/dnet.h"
#include "core/stream/bitStream.h"
#include "app/game.h"
#include "math/mMath.h"
#include "console/simBase.h"
#include "console/console.h"
#include "console/consoleTypes.h"
#include "T3D/gameBase/moveManager.h"
#include "ts/tsShapeInstance.h"
#include "T3D/staticShape.h"
#include "T3D/gameBase/t2Layout.h"
#include "math/mathIO.h"
#include "sim/netConnection.h"
#include "scene/sceneObjectLightingPlugin.h"

extern void wireCube(F32 size,Point3F pos);

// HH: Modified for Tribes 2 compatibility. Retail's StaticShape::onAdd
// (0x00602ad1) takes only the sensor, station and generator bits from the
// datablock's dynamicType (staticShape.cs, station.cs, deployables.cs give
// them); any other bit a script names is dropped.
static const U32 sgAllowedDynamicTypes = SensorObjectType |
   StationObjectType | GeneratorObjectType;

//----------------------------------------------------------------------------

IMPLEMENT_CO_DATABLOCK_V1(StaticShapeData);

ConsoleDocClass( StaticShapeData,
	"@brief The most basic ShapeBaseData derrived shape datablock available in Torque 3D.\n\n"

	"When it comes to placing 3D objects in the scene, you effectively have two options:\n\n"
	"1. TSStatic objects\n\n"
	"2. ShapeBase derived objects\n\n"

	"Since ShapeBase and ShapeBaseData are not meant to be instantiated in script, you "
	"will use one of its child classes instead. Several game related objects are derived "
	"from ShapeBase: Player, Vehicle, Item, and so on.\n\n"

	"When you need a 3D object with datablock capabilities, you will use an object derived "
	"from ShapeBase. When you need an object with extremely low overhead, and with no other "
	"purpose than to be a 3D object in the scene, you will use TSStatic.\n\n"

	"The most basic child of ShapeBase is StaticShape. It does not introduce any of the "
	"additional functionality you see in Player, Item, Vehicle or the other game play "
	"heavy classes. At its core, it is comparable to a TSStatic, but with a datbalock.  Having "
   "a datablock provides a location for common variables as well as having access to "
   "various ShapeBaseData, GameBaseData and SimDataBlock callbacks.\n\n"

	"@tsexample\n"
	   "// Create a StaticShape using a datablock\n"
	   "datablock StaticShapeData(BasicShapeData)\n" 
	   "{\n"
	   "	shapeFile = \"art/shapes/items/kit/healthkit.dts\";\n"
	   "	testVar = \"Simple string, not a stock variable\";\n"
	   "};\n\n"
	   "new StaticShape()\n"
	   "{\n"
	   "	dataBlock = \"BasicShapeData\";\n"
	   "	position = \"0.0 0.0 0.0\";\n"
	   "	rotation = \"1 0 0 0\";\n"
	   "	scale = \"1 1 1\";\n"
	   "};\n"
	"@endtsexample\n\n"

	"@see StaticShape\n"
   "@see ShapeBaseData\n"
	"@see TSStatic\n\n"

	"@ingroup gameObjects\n"
	"@ingroup Datablocks");

StaticShapeData::StaticShapeData()
{
   dynamicTypeField     = 0;

   shadowEnable = true;

   noIndividualDamage = false;
}

// HH: Added for Tribes 2 compatibility. A script's $TypeMasks value is in this
// engine's bits; retail sends and reads them in its own (the values its
// $TypeMasks variables hold). Bits retail has no type for are dropped.
static U32 t2TypeBits(U32 mask)
{
   static const struct { U32 ours; U32 retail; } sMap[] =
   {
      { StaticObjectType,          0x00000001 },
      { EnvironmentObjectType,     0x00000002 },
      { TerrainObjectType,         0x00000004 },
      { InteriorObjectType,        0x00000008 },
      { WaterObjectType,           0x00000010 },
      { TriggerObjectType,         0x00000020 },
      { MarkerObjectType,          0x00000040 },
      { ForceFieldObjectType,      0x00000100 },
      { GameBaseObjectType,        0x00000400 },
      { ShapeBaseObjectType,       0x00000800 },
      { CameraObjectType,          0x00001000 },
      { StaticShapeObjectType,     0x00002000 },
      { PlayerObjectType,          0x00004000 },
      { ItemObjectType,            0x00008000 },
      { VehicleObjectType,         0x00010000 },
      { VehicleBlockerObjectType,  0x00020000 },
      { ProjectileObjectType,      0x00040000 },
      { ExplosionObjectType,       0x00080000 },
      { CorpseObjectType,          0x00100000 },
      { TurretObjectType,          0x00200000 },
      { DebrisObjectType,          0x00400000 },
      { PhysicalZoneObjectType,    0x00800000 },
      { DamagableItemObjectType,   0x08000000 },
      { SensorObjectType,          0x10000000 },
      { StationObjectType,         0x20000000 },
      { GeneratorObjectType,       0x40000000 },
   };

   U32 retail = 0;
   for(U32 i = 0; i < sizeof(sMap) / sizeof(sMap[0]); i++)
      if(mask & sMap[i].ours)
         retail |= sMap[i].retail;
   return retail;
}

// HH: Added for Tribes 2 compatibility. StaticShapeData::packData (0x006029a1)
// sends the script's dynamicType whole (a vehicle pad's StaticObjectType and
// the satchel's StaticShapeObjectType go out as they are), though onAdd keeps
// only three of its bits.
void StaticShapeData::publishT2Data()
{
   Parent::publishT2Data();

   // HH: Added for Tribes 2 compatibility. Retail sends noIndividualDamage as
   // a flag in front of the dynamic type; the generators and stations set it.
   T2Layout::publishDataBlockFlag(T2Layout::T2DbNoIndividualDamage,
                                  noIndividualDamage);
   T2Layout::publishDataBlockWord(T2Layout::T2DbDynamicType,
                                  t2TypeBits(U32(dynamicTypeField)));
}

void StaticShapeData::initPersistFields()
{
   addField("noIndividualDamage",   TypeBool, Offset(noIndividualDamage,   StaticShapeData), "Deprecated\n\n @internal");
   addField("dynamicType",          TypeS32,  Offset(dynamicTypeField,     StaticShapeData), 
      "@brief An integer value which, if speficied, is added to the value retured by getType().\n\n"
      "This allows you to extend the type mask for a StaticShape that uses this datablock.  Type masks "
      "are used for container queries, etc.");

   Parent::initPersistFields();
}




//----------------------------------------------------------------------------

IMPLEMENT_CO_NETOBJECT_V1(StaticShape);

ConsoleDocClass( StaticShape,
	"@brief The most basic 3D shape with a datablock available in Torque 3D.\n\n"

	"When it comes to placing 3D objects in the scene, you technically have two options:\n\n"
	"1. TSStatic objects\n\n"
	"2. ShapeBase derived objects\n\n"

	"Since ShapeBase and ShapeBaseData are not meant to be instantiated in script, you "
	"will use one of its child classes instead. Several game related objects are derived "
	"from ShapeBase: Player, Vehicle, Item, and so on.\n\n"

	"When you need a 3D object with datablock capabilities, you will use an object derived "
	"from ShapeBase. When you need an object with extremely low overhead, and with no other "
	"purpose than to be a 3D object in the scene, you will use TSStatic.\n\n"

	"The most basic child of ShapeBase is StaticShape. It does not introduce any of the "
	"additional functionality you see in Player, Item, Vehicle or the other game play "
	"heavy classes. At its core, it is comparable to a TSStatic, but with a datbalock.  Having "
   "a datablock provides a location for common variables as well as having access to "
   "various ShapeBaseData, GameBaseData and SimDataBlock callbacks.\n\n"

	"@tsexample\n"
	   "// Create a StaticShape using a datablock\n"
	   "datablock StaticShapeData(BasicShapeData)\n" 
	   "{\n"
	   "	shapeFile = \"art/shapes/items/kit/healthkit.dts\";\n"
	   "	testVar = \"Simple string, not a stock variable\";\n"
	   "};\n\n"
	   "new StaticShape()\n"
	   "{\n"
	   "	dataBlock = \"BasicShapeData\";\n"
	   "	position = \"0.0 0.0 0.0\";\n"
	   "	rotation = \"1 0 0 0\";\n"
	   "	scale = \"1 1 1\";\n"
	   "};\n"
	"@endtsexample\n\n"

	"@see StaticShapeData\n"
	"@see ShapeBase\n"
	"@see TSStatic\n\n"

	"@ingroup gameObjects\n");

StaticShape::StaticShape()
{
   mTypeMask |= StaticShapeObjectType | StaticObjectType;
   mDataBlock = 0;
}

StaticShape::~StaticShape()
{
}


//----------------------------------------------------------------------------

void StaticShape::initPersistFields()
{
   Parent::initPersistFields();
}

bool StaticShape::onAdd()
{
   if(!Parent::onAdd() || !mDataBlock)
      return false;

   // We need to modify our type mask based on what our datablock says...
   mTypeMask |= (mDataBlock->dynamicTypeField & sgAllowedDynamicTypes);

   addToScene();

   if (isServerObject())
      scriptOnAdd();
   return true;
}

bool StaticShape::onNewDataBlock(GameBaseData* dptr, bool reload)
{
   mDataBlock = dynamic_cast<StaticShapeData*>(dptr);
   if (!mDataBlock || !Parent::onNewDataBlock(dptr, reload))
      return false;

   scriptOnNewDataBlock();
   return true;
}

void StaticShape::onRemove()
{
   scriptOnRemove();
   removeFromScene();
   Parent::onRemove();
}


//----------------------------------------------------------------------------

void StaticShape::processTick(const Move* move)
{
   Parent::processTick(move);

   // Image Triggers
   if (move && mDamageState == Enabled) {
      setImageTriggerState(0,move->trigger[0]);
      setImageTriggerState(1,move->trigger[1]);
   }

   if (isMounted()) {
      MatrixF mat;
      mMount.object->getMountTransform( mMount.node, mMount.xfm, &mat );
      Parent::setTransform(mat);
      Parent::setRenderTransform(mat);
   }
}

void StaticShape::interpolateTick(F32 delta)
{
   if (isMounted()) {
      MatrixF mat;
      mMount.object->getRenderMountTransform( delta, mMount.node, mMount.xfm, &mat );
      Parent::setRenderTransform(mat);
   }
}

void StaticShape::setTransform(const MatrixF& mat)
{
   Parent::setTransform(mat);
   setMaskBits(PositionMask);
}

void StaticShape::onUnmount(ShapeBase*,S32)
{
   // Make sure the client get's the final server pos.
   setMaskBits(PositionMask);
}

// HH: Added for Tribes 2 compatibility. The layout reads the transform block
// (the quaternion's flag and the scale) under the flag a shape's transform
// sets, and the scale is read whenever the block is, so a unit scale goes out
// too. The power is a bare flag every body carries, so it goes out on every
// body. A moved shape sends its transform again.
void StaticShape::getT2Body(T2Layout::Body *body, bool isInitial, U32 mask,
                            NetConnection *conn) const
{
   Parent::getT2Body(body, isInitial, mask, conn);

   body->hasPowered = true;
   body->powered = mPowered;

   if(!isInitial && !(mask & PositionMask))
      return;

   const MatrixF &transform = getTransform();
   body->hasPosition = true;
   body->position = transform.getPosition();
   body->hasRotation = true;
   body->rotation = transform;
   body->hasScale = true;
   body->scale = getScale();
}


//----------------------------------------------------------------------------




//----------------------------------------------------------------------------
// This appears to be legacy T2 stuff
// Marked internal, as this is flagged to be deleted
// [8/1/2010 mperry]
ConsoleMethod( StaticShape, setPoweredState, void, 3, 3, "(bool isPowered)"
			  "@internal")
{
   if(!object->isServerObject())
      return;
   object->setPowered(dAtob(argv[2]));
}

ConsoleMethod( StaticShape, getPoweredState, bool, 2, 2, "@internal")
{
   if(!object->isServerObject())
      return(false);
   return(object->isPowered());
}
