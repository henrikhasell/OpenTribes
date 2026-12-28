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
#include "T3D/vehicles/vehicle.h"

#include "math/mMath.h"
#include "console/simBase.h"
#include "console/console.h"
#include "console/consoleTypes.h"
#include "console/engineAPI.h"
#include "collision/clippedPolyList.h"
#include "collision/planeExtractor.h"
#include "core/stream/bitStream.h"
#include "core/dnet.h"
#include "T3D/gameBase/gameConnection.h"
#include "T3D/fx/cameraFXMgr.h"
#include "ts/tsShapeInstance.h"
#include "T3D/fx/particleEmitter.h"
#include "sfx/sfxSystem.h"
#include "sfx/sfxProfile.h"
#include "sfx/sfxSource.h"
#include "math/mathIO.h"
#include "scene/sceneRenderState.h"
#include "T3D/trigger.h"
#include "T3D/item.h"
#include "gfx/primBuilder.h"
#include "gfx/gfxDrawUtil.h"
#include "materials/materialDefinition.h"
#include "T3D/gameBase/t2Layout.h"   // HH: Added for Tribes 2 compatibility.

#include "T3D/vehicles/retailX87.h"

#ifdef OT_RETAIL_X87_PHYSICS
// HH: Added for Tribes 2 compatibility (troubleshooting build only).
// Retail's physics runs on the x87, under Wine at the default 64-bit
// (extended) precision. This build compiles the vehicle and collision code
// for the x87 and makes sure of that precision for a vehicle's tick.
namespace {
struct RetailX87Precision
{
   unsigned short saved;
   RetailX87Precision()
   {
      unsigned short cw;
      __asm__ volatile ("fnstcw %0" : "=m"(saved));
      cw = saved | 0x300;
      __asm__ volatile ("fldcw %0" : : "m"(cw));
   }
   ~RetailX87Precision() { __asm__ volatile ("fldcw %0" : : "m"(saved)); }
};
}
#endif


namespace {

const U32 sMoveRetryCount = 3;

// Client prediction
const S32 sMaxWarpTicks = 3;           // Max warp duration in ticks
const S32 sMaxPredictionTicks = 30;    // Number of ticks to predict

} // namespace {}

IMPLEMENT_CONOBJECT(VehicleData);

ConsoleDocClass( VehicleData,
   "@brief Base properties shared by all Vehicles (FlyingVehicle, HoverVehicle, "
   "WheeledVehicle).\n\n"
   "This datablock defines properties shared by all Vehicle types, but should "
   "not be instantiated directly. Instead, set the desired properties in the "
   "FlyingVehicleData, HoverVehicleData or WheeledVehicleData datablock.\n"

   "@section VehicleData_damage Damage\n\n"

   "The VehicleData class extends the basic energy/damage functionality provided "
   "by ShapeBaseData to include damage from collisions, as well as particle "
   "emitters activated automatically when damage levels reach user specified "
   "thresholds.\n\n"

   "The example below shows how to setup a Vehicle to:\n"
   "<ul>\n"
   "  <li>take damage when colliding with another object\n"
   "  <li>emit gray smoke particles from two locations on the Vehicle when damaged above 50%</li>\n"
   "  <li>emit black smoke particles from two locations on the Vehicle when damaged above 85%</li>\n"
   "  <li>emit bubbles when any active damage emitter point is underwater</li>\n"
   "</ul>\n\n"

   "@tsexample\n"
   "// damage from collisions\n"
   "collDamageMultiplier = 0.05;\n"
   "collDamageThresholdVel = 15;\n\n"

   "// damage levels\n"
   "damageLevelTolerance[0] = 0.5;\n"
   "damageEmitter[0] = GraySmokeEmitter;     // emitter used when damage is >= 50%\n"
   "damageLevelTolerance[1] = 0.85;\n"
   "damageEmitter[1] = BlackSmokeEmitter;    // emitter used when damage is >= 85%\n"
   "damageEmitter[2] = DamageBubbleEmitter;  // emitter used instead of damageEmitter[0:1]\n"
   "                                         // when offset point is underwater\n"
   "// emit offsets (used for all active damage level emitters)\n"
   "damageEmitterOffset[0] = \"0.5 3 1\";\n"
   "damageEmitterOffset[1] = \"-0.5 3 1\";\n"
   "numDmgEmitterAreas = 2;\n"
   "@endtsexample\n"

   "@ingroup Vehicles\n"
);

IMPLEMENT_CALLBACK( VehicleData, onEnterLiquid, void, ( Vehicle* obj, F32 coverage, const char* type ), ( obj, coverage, type ),
   "Called when the vehicle enters liquid.\n"
   "@param obj the Vehicle object\n"
   "@param coverage percentage of the vehicle's bounding box covered by the liquid\n"
   "@param type type of liquid the vehicle has entered\n" );

IMPLEMENT_CALLBACK( VehicleData, onLeaveLiquid, void, ( Vehicle* obj, const char* type ), ( obj, type ),
   "Called when the vehicle leaves liquid.\n"
   "@param obj the Vehicle object\n"
   "@param type type of liquid the vehicle has left\n" );

//----------------------------------------------------------------------------

VehicleData::VehicleData()
{
   shadowEnable = true;
   shadowSize = 256;
   shadowProjectionDistance = 14.0f;

   // HH: Added for Tribes 2 compatibility.
   // Tribes 2's VehicleData constructor (0x00608cfa).
   genericShadowLevel = 0.7f;
   noShadowLevel = 0.2f;


   body.friction = 0;
   body.restitution = 1;

   minImpactSpeed = 25;
   softImpactSpeed = 25;
   hardImpactSpeed = 50;
   minRollSpeed = 0;
   // HH: Modified for Tribes 2 compatibility.
   // Retail's constructor (0x608a50) stores 0.785 itself, not a quarter of
   // pi.
   maxSteeringAngle = 0.785f;

   cameraRoll = true;
   cameraLag = 0;
   cameraDecay = 0;
   cameraOffset = 0;

   minDrag = 0;
   maxDrag = 0;
   integration = 1;
   collisionTol = 0.1f;
   contactTol = 0.1f;
   massCenter.set(0,0,0);
   massBox.set(0,0,0);

   drag = 0.7f;
   density = 4;

   jetForce = 500;
   jetEnergyDrain =  0.8f;
   minJetEnergy = 1;

   // HH: Added for Tribes 2 compatibility.
   stuckTimerTicks = 1;
   stuckTimerAngle = 180;
   stuckTimerCos = mCos(stuckTimerAngle);

   // HH: Modified for Tribes 2 compatibility.
   // Retail's none is -1, as id 0 is a datablock here.
   for (S32 i = 0; i < Body::MaxSounds; i++)
   {
      body.sound[i] = 0;
      bodySoundID[i] = -1;
   }

   dustEmitter = NULL;
   dustID = -1;
   triggerDustHeight = 3.0;
   dustHeight = 1.0;

   dMemset( damageEmitterList, 0, sizeof( damageEmitterList ) );
   dMemset( damageEmitterOffset, 0, sizeof( damageEmitterOffset ) );
   dMemset( damageEmitterIDList, -1, sizeof( damageEmitterIDList ) );
   dMemset( damageLevelTolerance, 0, sizeof( damageLevelTolerance ) );
   dMemset( splashEmitterList, 0, sizeof( splashEmitterList ) );
   dMemset( splashEmitterIDList, -1, sizeof( splashEmitterIDList ) );

   numDmgEmitterAreas = 0;

   splashFreqMod = 300.0;
   splashVelEpsilon = 0.50;
   exitSplashSoundVel = 2.0;
   softSplashSoundVel = 1.0;
   medSplashSoundVel = 2.0;
   hardSplashSoundVel = 3.0;

   dMemset(waterSound, 0, sizeof(waterSound));
   dMemset(waterSoundID, -1, sizeof(waterSoundID));   // HH: Added for Tribes 2 compatibility.

   collDamageThresholdVel = 20;
   collDamageMultiplier   = 0.05f;
}


//----------------------------------------------------------------------------

bool VehicleData::preload(bool server, String &errorStr)
{
   if (!Parent::preload(server, errorStr))
      return false;

   // Vehicle objects must define a collision detail
   // HH: Retail's preload (0x608d50) has no such test, but every retail
   // vehicle shape has a Collision-1 detail, and onNewDataBlock relies on it.
   if (!collisionDetails.size() || collisionDetails[0] == -1)
   {
      Con::errorf("VehicleData::preload failed: Vehicle models must define a collision-1 detail");
      return false;
   }

   // HH: Added for Tribes 2 compatibility.
   // Retail's server checks the stuck timer here (0x608f5d), and every
   // preload takes the angle's cosine as if it were in radians.
   if (server) {
      if (stuckTimerTicks <= 0) {
         Con::errorf("VehicleData::preload: stuck timer ticks must be >= 1");
         stuckTimerTicks = 1;
      }
      if (stuckTimerAngle < 0.0f || stuckTimerAngle > 180.0f) {
         Con::errorf("VehicleData::preload: stuck timer angle must be in range [0, 180]");
         stuckTimerAngle = (stuckTimerAngle < 0.0f) ? 0.0f : 180.0f;
      }
      stuckTimerCos = mCos(stuckTimerAngle);
   }

   // HH: Modified for Tribes 2 compatibility.
   // Retail resolves every id on server and client alike, and says nothing
   // when an impact sound is missing.
   for (S32 i = 0; i < Body::MaxSounds; i++)
      if (!body.sound[i] && bodySoundID[i] != -1)
         Sim::findObject(bodySoundID[i], body.sound[i]);

   if( !dustEmitter && dustID != -1 )
   {
      if( !Sim::findObject( dustID, dustEmitter ) )
      {
         Con::errorf( ConsoleLogEntry::General, "VehicleData::preload Invalid packet, bad datablockId(dustEmitter): 0x%x", dustID );
      }
   }

   U32 i;
   for( i=0; i<VC_NUM_DAMAGE_EMITTERS; i++ )
   {
      if( !damageEmitterList[i] && damageEmitterIDList[i] != -1 )
      {
         if( !Sim::findObject( damageEmitterIDList[i], damageEmitterList[i] ) )
         {
            Con::errorf( ConsoleLogEntry::General, "VehicleData::preload Invalid packet, bad datablockId(damageEmitter): 0x%x", damageEmitterIDList[i] );
         }
      }
   }

   for( i=0; i<VC_NUM_SPLASH_EMITTERS; i++ )
   {
      if( !splashEmitterList[i] && splashEmitterIDList[i] != -1 )
      {
         if( !Sim::findObject( splashEmitterIDList[i], splashEmitterList[i] ) )
         {
            Con::errorf( ConsoleLogEntry::General, "VehicleData::preload Invalid packet, bad datablockId(splashEmitter): 0x%x", splashEmitterIDList[i] );
         }
      }
   }

   // HH: Added for Tribes 2 compatibility.
   for( i=0; i<MaxSounds; i++ )
   {
      if( !waterSound[i] && waterSoundID[i] != -1 &&
          !Sim::findObject( waterSoundID[i], waterSound[i] ) )
         Con::errorf( ConsoleLogEntry::General, "VehicleData::preload: Invalid packet, bad datablockId(waterSound[%d]): 0x%x", i, waterSoundID[i] );
   }

   return true;
}

// HH: Added for Tribes 2 compatibility.
// The Sim id of a datablock the last body named, or -1 where its flag said
// none.
S32 VehicleData::sentDataBlockId(U32 field)
{
   U32 id;
   return T2Layout::lastDataBlockWord(field, &id) ?
          S32(id + DataBlockObjectIdFirst) : -1;
}

// HH: Added for Tribes 2 compatibility.
// The fields VehicleData::unpackData (0x609450) reads after ShapeBaseData's.
bool VehicleData::unpackData(BitStream *stream, U32 classId)
{
   if (!Parent::unpackData(stream, classId))
      return false;

   // bodyRestitution opens the run, so a body without it is one whose layout
   // the run was not found in.
   F32 value;
   if (isUnpackedInPlace() ||
       !T2Layout::lastDataBlockField(T2Layout::T2DbBodyRestitution, &value))
      return true;

   body.restitution = value;
   T2Layout::lastDataBlockField(T2Layout::T2DbBodyFriction, &body.friction);

   static const struct { U32 field; F32 VehicleData::*member; } sFields[] =
   {
      { T2Layout::T2DbMinImpactSpeed,         &VehicleData::minImpactSpeed         },
      { T2Layout::T2DbSoftImpactSpeed,        &VehicleData::softImpactSpeed        },
      { T2Layout::T2DbHardImpactSpeed,        &VehicleData::hardImpactSpeed        },
      { T2Layout::T2DbMinRollSpeed,           &VehicleData::minRollSpeed           },
      { T2Layout::T2DbMaxSteerinAngle,        &VehicleData::maxSteeringAngle       },
      { T2Layout::T2DbMaxDrag,                &VehicleData::maxDrag                },
      { T2Layout::T2DbMinDrag,                &VehicleData::minDrag                },
      { T2Layout::T2DbJetForce,               &VehicleData::jetForce               },
      { T2Layout::T2DbJetEnergyDrain,         &VehicleData::jetEnergyDrain         },
      { T2Layout::T2DbMinJetEnergy,           &VehicleData::minJetEnergy           },
      { T2Layout::T2DbCameraOffset,           &VehicleData::cameraOffset           },
      { T2Layout::T2DbCameraLag,              &VehicleData::cameraLag              },
      { T2Layout::T2DbTriggerDustHeight,      &VehicleData::triggerDustHeight      },
      { T2Layout::T2DbDustHeight,             &VehicleData::dustHeight             },
      { T2Layout::T2DbNumDmgEmitterAreas,     &VehicleData::numDmgEmitterAreas     },
      { T2Layout::T2DbExitSplashSoundVel,     &VehicleData::exitSplashSoundVel     },
      { T2Layout::T2DbSoftSplashSoundVel,     &VehicleData::softSplashSoundVel     },
      { T2Layout::T2DbMedSplashSoundVel,      &VehicleData::medSplashSoundVel      },
      { T2Layout::T2DbHardSplashSoundVel,     &VehicleData::hardSplashSoundVel     },
      { T2Layout::T2DbSplashFreqMod,          &VehicleData::splashFreqMod          },
      { T2Layout::T2DbSplashVelEpsilon,       &VehicleData::splashVelEpsilon       },
      { T2Layout::T2DbCollDamageThresholdVel, &VehicleData::collDamageThresholdVel },
      { T2Layout::T2DbCollDamageMultiplier,   &VehicleData::collDamageMultiplier   },
   };

   for (U32 i = 0; i < sizeof(sFields) / sizeof(sFields[0]); i++)
      T2Layout::lastDataBlockField(sFields[i].field, &(this->*sFields[i].member));

   for (U32 i = 0; i < VC_NUM_DAMAGE_EMITTER_AREAS; i++)
   {
      const U32 at = T2Layout::T2DbDamageEmitterOffset + i * 3;
      T2Layout::lastDataBlockField(at,     &damageEmitterOffset[i].x);
      T2Layout::lastDataBlockField(at + 1, &damageEmitterOffset[i].y);
      T2Layout::lastDataBlockField(at + 2, &damageEmitterOffset[i].z);
   }

   for (U32 i = 0; i < VC_NUM_DAMAGE_LEVELS; i++)
      T2Layout::lastDataBlockField(T2Layout::T2DbDamageLevelTolerance + i,
                                   &damageLevelTolerance[i]);

   // Retail lets go of the sounds it had, to look the new ids up in preload,
   // but keeps the emitters it had.
   for (U32 i = 0; i < Body::MaxSounds; i++)
   {
      body.sound[i] = NULL;
      bodySoundID[i] = sentDataBlockId(T2Layout::T2DbBodySound + i);
   }

   for (U32 i = 0; i < MaxSounds; i++)
   {
      waterSound[i] = NULL;
      waterSoundID[i] = sentDataBlockId(T2Layout::T2DbWaterSound + i);
   }

   dustID = sentDataBlockId(T2Layout::T2DbDustEmitter);
   for (U32 i = 0; i < VC_NUM_DAMAGE_EMITTERS; i++)
      damageEmitterIDList[i] =
         sentDataBlockId(T2Layout::T2DbDamageEmitter + i);
   for (U32 i = 0; i < VC_NUM_SPLASH_EMITTERS; i++)
      splashEmitterIDList[i] =
         sentDataBlockId(T2Layout::T2DbSplashEmitter + i);

   return true;
}

// HH: Added for Tribes 2 compatibility.
// The id a datablock field goes out as: the object's own where the script
// named one, else the id it was sent, and no field at all where neither is.
void VehicleData::publishDataBlockId(U32 field, const SimObject *object,
                                     S32 sentId)
{
   const S32 id = object ? S32(object->getId()) : sentId;
   if (id != -1 && id != 0)
      T2Layout::publishDataBlockWord(field, U32(id) - DataBlockObjectIdFirst);
}

// HH: Added for Tribes 2 compatibility.
// The fields VehicleData::unpackData (0x609450) reads after ShapeBaseData's.
// Every vehicle datablock carries them, so each subclass publishes on top.
void VehicleData::publishT2Data()
{
   Parent::publishT2Data();

   T2Layout::publishDataBlockWhole(T2Layout::T2DbBodyRestitution,
                                   body.restitution);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbBodyFriction,
                                   body.friction);

   for (U32 i = 0; i < Body::MaxSounds; i++)
      publishDataBlockId(T2Layout::T2DbBodySound + i, body.sound[i],
                         bodySoundID[i]);

   static const struct { U32 field; F32 VehicleData::*member; } sFields[] =
   {
      { T2Layout::T2DbMinImpactSpeed,         &VehicleData::minImpactSpeed         },
      { T2Layout::T2DbSoftImpactSpeed,        &VehicleData::softImpactSpeed        },
      { T2Layout::T2DbHardImpactSpeed,        &VehicleData::hardImpactSpeed        },
      { T2Layout::T2DbMinRollSpeed,           &VehicleData::minRollSpeed           },
      { T2Layout::T2DbMaxSteerinAngle,        &VehicleData::maxSteeringAngle       },
      { T2Layout::T2DbMaxDrag,                &VehicleData::maxDrag                },
      { T2Layout::T2DbMinDrag,                &VehicleData::minDrag                },
      { T2Layout::T2DbJetForce,               &VehicleData::jetForce               },
      { T2Layout::T2DbJetEnergyDrain,         &VehicleData::jetEnergyDrain         },
      { T2Layout::T2DbMinJetEnergy,           &VehicleData::minJetEnergy           },
      { T2Layout::T2DbCameraOffset,           &VehicleData::cameraOffset           },
      { T2Layout::T2DbCameraLag,              &VehicleData::cameraLag              },
      { T2Layout::T2DbTriggerDustHeight,      &VehicleData::triggerDustHeight      },
      { T2Layout::T2DbDustHeight,             &VehicleData::dustHeight             },
      { T2Layout::T2DbNumDmgEmitterAreas,     &VehicleData::numDmgEmitterAreas     },
      { T2Layout::T2DbExitSplashSoundVel,     &VehicleData::exitSplashSoundVel     },
      { T2Layout::T2DbSoftSplashSoundVel,     &VehicleData::softSplashSoundVel     },
      { T2Layout::T2DbMedSplashSoundVel,      &VehicleData::medSplashSoundVel      },
      { T2Layout::T2DbHardSplashSoundVel,     &VehicleData::hardSplashSoundVel     },
      { T2Layout::T2DbSplashFreqMod,          &VehicleData::splashFreqMod          },
      { T2Layout::T2DbSplashVelEpsilon,       &VehicleData::splashVelEpsilon       },
      { T2Layout::T2DbCollDamageThresholdVel, &VehicleData::collDamageThresholdVel },
      { T2Layout::T2DbCollDamageMultiplier,   &VehicleData::collDamageMultiplier   },
   };

   for (U32 i = 0; i < sizeof(sFields) / sizeof(sFields[0]); i++)
      T2Layout::publishDataBlockWhole(sFields[i].field, this->*sFields[i].member);

   for (U32 i = 0; i < VC_NUM_DAMAGE_EMITTER_AREAS; i++)
   {
      const U32 at = T2Layout::T2DbDamageEmitterOffset + i * 3;
      T2Layout::publishDataBlockWhole(at,     damageEmitterOffset[i].x);
      T2Layout::publishDataBlockWhole(at + 1, damageEmitterOffset[i].y);
      T2Layout::publishDataBlockWhole(at + 2, damageEmitterOffset[i].z);
   }

   for (U32 i = 0; i < VC_NUM_DAMAGE_LEVELS; i++)
      T2Layout::publishDataBlockWhole(T2Layout::T2DbDamageLevelTolerance + i,
                                      damageLevelTolerance[i]);

   for (U32 i = 0; i < MaxSounds; i++)
      publishDataBlockId(T2Layout::T2DbWaterSound + i, waterSound[i],
                         waterSoundID[i]);

   publishDataBlockId(T2Layout::T2DbDustEmitter, dustEmitter, dustID);

   for (U32 i = 0; i < VC_NUM_DAMAGE_EMITTERS; i++)
      publishDataBlockId(T2Layout::T2DbDamageEmitter + i,
                         damageEmitterList[i], damageEmitterIDList[i]);

   for (U32 i = 0; i < VC_NUM_SPLASH_EMITTERS; i++)
      publishDataBlockId(T2Layout::T2DbSplashEmitter + i,
                         splashEmitterList[i], splashEmitterIDList[i]);
}


//----------------------------------------------------------------------------




//----------------------------------------------------------------------------

void VehicleData::initPersistFields()
{
   addField( "jetForce", TypeF32, Offset(jetForce, VehicleData),
      "@brief Additional force applied to the vehicle when it is jetting.\n\n"
      "For WheeledVehicles, the force is applied in the forward direction. For "
      "FlyingVehicles, the force is applied in the thrust direction." );
   addField( "jetEnergyDrain", TypeF32, Offset(jetEnergyDrain, VehicleData),
      "@brief Energy amount to drain for each tick the vehicle is jetting.\n\n"
      "Once the vehicle's energy level reaches 0, it will no longer be able to jet." );
   addField( "minJetEnergy", TypeF32, Offset(minJetEnergy, VehicleData),
      "Minimum vehicle energy level to begin jetting." );

   // HH: Modified for Tribes 2 compatibility.
   // Retail has neither field: its body is a unit mass about the object's
   // origin with identity inertia (0x60a2d0).
   addField( "massCenter", TypePoint3F, Offset(massCenter, VehicleData),
      "Unused. A Tribes 2 vehicle turns about its origin." );
   addField( "massBox", TypePoint3F, Offset(massBox, VehicleData),
      "Unused. A Tribes 2 vehicle's body has identity inertia." );
   addField( "bodyRestitution", TypeF32, Offset(body.restitution, VehicleData),
      "Collision 'bounciness'.\nNormally in the range 0 (not bouncy at all) to "
      "1 (100% bounciness)." );
   addField( "bodyFriction", TypeF32, Offset(body.friction, VehicleData),
      "Collision friction coefficient.\nHow well this object will slide against "
      "objects it collides with." );
   addField( "softImpactSound", TYPEID< SFXProfile >(), Offset(body.sound[Body::SoftImpactSound], VehicleData),
      "@brief Sound to play on a 'soft' impact.\n\n"
      "This sound is played if the impact speed is < hardImpactSpeed and >= "
      "softImpactSpeed.\n\n"
      "@see softImpactSpeed" );
   addField( "hardImpactSound", TYPEID< SFXProfile >(), Offset(body.sound[Body::HardImpactSound], VehicleData),
      "@brief Sound to play on a 'hard' impact.\n\n"
      "This sound is played if the impact speed >= hardImpactSpeed.\n\n"
      "@see hardImpactSpeed" );

   addField( "minImpactSpeed", TypeF32, Offset(minImpactSpeed, VehicleData),
      "Minimum collision speed for the onImpact callback to be invoked." );
   addField( "softImpactSpeed", TypeF32, Offset(softImpactSpeed, VehicleData),
      "Minimum collision speed for the softImpactSound to be played." );
   addField( "hardImpactSpeed", TypeF32, Offset(hardImpactSpeed, VehicleData),
      "Minimum collision speed for the hardImpactSound to be played." );
   addField( "minRollSpeed", TypeF32, Offset(minRollSpeed, VehicleData),
      "Unused" );
   // HH: Modified for Tribes 2 compatibility.
   // Retail registers the name misspelt (0x609b00), so a script's
   // maxSteeringAngle is a dynamic field and never reaches the engine.
   addField( "maxSteerinAngle", TypeF32, Offset(maxSteeringAngle, VehicleData),
      "Maximum yaw (horizontal) and pitch (vertical) steering angle in radians." );

   addField( "maxDrag", TypeF32, Offset(maxDrag, VehicleData),
      "Maximum drag coefficient.\nCurrently unused." );
   addField( "minDrag", TypeF32, Offset(minDrag, VehicleData),
      "Minimum drag coefficient.\nCurrently only used by FlyingVehicle." );
   // HH: Modified for Tribes 2 compatibility.
   // Retail has no such field: its tick runs the forces once (0x60a800) and
   // updatePos picks its own steps.
   addField( "integration", TypeS32, Offset(integration, VehicleData),
      "Unused. A Tribes 2 vehicle takes the forces once a tick." );
   addField( "collisionTol", TypeF32, Offset(collisionTol, VehicleData),
      "Minimum distance between objects for them to be considered as colliding." );
   addField( "contactTol", TypeF32, Offset(contactTol, VehicleData),
      "Maximum relative velocity between objects for collisions to be resolved "
      "as contacts.\nVelocities greater than this are handled as collisions." );

   addField( "cameraRoll", TypeBool, Offset(cameraRoll, VehicleData),
      "If true, the camera will roll with the vehicle. If false, the camera will "
      "always have the positive Z axis as up." );
   // HH: Modified for Tribes 2 compatibility.
   // Retail sends cameraLag with the datablock but nothing reads it, and has
   // no cameraDecay: a vehicle's camera is ShapeBase's.
   addField( "cameraLag", TypeF32, Offset(cameraLag, VehicleData),
      "Unused. Sent with the datablock, as Tribes 2 sends it." );
   addField("cameraDecay",  TypeF32, Offset(cameraDecay, VehicleData),
      "Unused." );
   addField("cameraOffset", TypeF32, Offset(cameraOffset, VehicleData),
      "Vertical (Z axis) height of the camera above the vehicle." );

   addField( "dustEmitter", TYPEID< ParticleEmitterData >(), Offset(dustEmitter, VehicleData),
      "Dust particle emitter.\n\n@see triggerDustHeight\n\n@see dustHeight");
   addField( "triggerDustHeight", TypeF32, Offset(triggerDustHeight, VehicleData),
      "@brief Maximum height above surface to emit dust particles.\n\n"
      "If the vehicle is less than triggerDustHeight above a static surface "
      "with a material that has 'showDust' set to true, the vehicle will emit "
      "particles from the dustEmitter." );
   addField( "dustHeight", TypeF32, Offset(dustHeight, VehicleData),
      "Height above ground at which to emit particles from the dustEmitter." );

   addField( "damageEmitter", TYPEID< ParticleEmitterData >(), Offset(damageEmitterList, VehicleData), VC_NUM_DAMAGE_EMITTERS,
      "@brief Array of particle emitters used to generate damage (dust, smoke etc) "
      "effects.\n\n"
      "Currently, the first two emitters (indices 0 and 1) are used when the damage "
      "level exceeds the associated damageLevelTolerance. The 3rd emitter is used "
      "when the emitter point is underwater.\n\n"
      "@see damageEmitterOffset" );
   addField( "damageEmitterOffset", TypePoint3F, Offset(damageEmitterOffset, VehicleData), VC_NUM_DAMAGE_EMITTER_AREAS,
      "@brief Object space \"x y z\" offsets used to emit particles for the "
      "active damageEmitter.\n\n"
      "@tsexample\n"
      "// damage levels\n"
      "damageLevelTolerance[0] = 0.5;\n"
      "damageEmitter[0] = SmokeEmitter;\n"
      "// emit offsets (used for all active damage level emitters)\n"
      "damageEmitterOffset[0] = \"0.5 3 1\";\n"
      "damageEmitterOffset[1] = \"-0.5 3 1\";\n"
      "numDmgEmitterAreas = 2;\n"
      "@endtsexample\n" );
   addField( "damageLevelTolerance", TypeF32, Offset(damageLevelTolerance, VehicleData), VC_NUM_DAMAGE_LEVELS,
      "@brief Damage levels (as a percentage of maxDamage) above which to begin "
      "emitting particles from the associated damageEmitter.\n\n"
      "Levels should be in order of increasing damage.\n\n"
      "@see damageEmitterOffset" );
   addField( "numDmgEmitterAreas", TypeF32, Offset(numDmgEmitterAreas, VehicleData),
      "Number of damageEmitterOffset values to use for each damageEmitter.\n\n"
      "@see damageEmitterOffset" );

   addField( "splashEmitter", TYPEID< ParticleEmitterData >(), Offset(splashEmitterList, VehicleData), VC_NUM_SPLASH_EMITTERS,
      "Array of particle emitters used to generate splash effects." );
   addField( "splashFreqMod",  TypeF32, Offset(splashFreqMod, VehicleData),
      "@brief Number of splash particles to generate based on vehicle speed.\n\n"
      "This value is multiplied by the current speed to determine how many "
      "particles to generate each frame." );
   addField( "splashVelEpsilon", TypeF32, Offset(splashVelEpsilon, VehicleData),
      "Minimum speed when moving through water to generate splash particles." );

   addField( "exitSplashSoundVelocity", TypeF32, Offset(exitSplashSoundVel, VehicleData),
      "Minimum velocity when leaving the water for the exitingWater sound to play." );
   addField( "softSplashSoundVelocity", TypeF32, Offset(softSplashSoundVel, VehicleData),
      "Minimum velocity when entering the water for the imapactWaterEasy sound "
      "to play.\n\n@see impactWaterEasy" );
   addField( "mediumSplashSoundVelocity", TypeF32, Offset(medSplashSoundVel, VehicleData),
      "Minimum velocity when entering the water for the imapactWaterMedium sound "
      "to play.\n\n@see impactWaterMedium" );
   addField( "hardSplashSoundVelocity", TypeF32, Offset(hardSplashSoundVel, VehicleData),
      "Minimum velocity when entering the water for the imapactWaterHard sound "
      "to play.\n\n@see impactWaterHard" );
   addField( "exitingWater", TYPEID< SFXProfile >(), Offset(waterSound[ExitWater], VehicleData),
      "Sound to play when exiting the water." );
   addField( "impactWaterEasy", TYPEID< SFXProfile >(), Offset(waterSound[ImpactSoft], VehicleData),
      "Sound to play when entering the water with speed >= softSplashSoundVelocity "
      "and < mediumSplashSoundVelocity." );
   addField( "impactWaterMedium", TYPEID< SFXProfile >(), Offset(waterSound[ImpactMedium], VehicleData),
      "Sound to play when entering the water with speed >= mediumSplashSoundVelocity "
      "and < hardSplashSoundVelocity." );
   addField( "impactWaterHard", TYPEID< SFXProfile >(), Offset(waterSound[ImpactHard], VehicleData),
      "Sound to play when entering the water with speed >= hardSplashSoundVelocity." );
   addField( "waterWakeSound", TYPEID< SFXProfile >(), Offset(waterSound[Wake], VehicleData),
      "Looping sound to play while moving through the water." );

   addField( "collDamageThresholdVel", TypeF32, Offset(collDamageThresholdVel, VehicleData),
      "Minimum collision velocity to cause damage to this vehicle.\nCurrently unused." );
   addField( "collDamageMultiplier", TypeF32, Offset(collDamageMultiplier, VehicleData),
      "@brief Damage to this vehicle after a collision (multiplied by collision "
      "velocity).\n\nCurrently unused." );

   // HH: Added for Tribes 2 compatibility.
   addField( "stuckTimerTicks", TypeS32, Offset(stuckTimerTicks, VehicleData),
      "Ticks a vehicle may spend tipped past stuckTimerAngle before it is destroyed." );
   addField( "stuckTimerAngle", TypeF32, Offset(stuckTimerAngle, VehicleData),
      "How far a vehicle may tip before the stuck timer counts." );

   Parent::initPersistFields();
}


//----------------------------------------------------------------------------
//----------------------------------------------------------------------------

//----------------------------------------------------------------------------
IMPLEMENT_CONOBJECT(Vehicle);

ConsoleDocClass( Vehicle,
   "@brief Base functionality shared by all Vehicles (FlyingVehicle, HoverVehicle, "
   "WheeledVehicle).\n\n"
   "This object implements functionality shared by all Vehicle types, but should "
   "not be instantiated directly. Create a FlyingVehicle, HoverVehicle, or "
   "WheeledVehicle instead.\n"
   "@note The model used for any Vehicle must include a collision mesh at detail "
   "size -1.\n"
   "@ingroup Vehicles\n"
);

Vehicle::Vehicle()
{
   mDataBlock = 0;
   mTypeMask |= VehicleObjectType | DynamicShapeObjectType;

   // Retail's vehicles are at full heat from the start (a fresh hover reads
   // 1); ShapeBase's default of 0 would hide them from heat seekers and
   // turrets until they had been in water.
   mHeat = 1.0f;

   mDelta.pos = Point3F(0,0,0);
   mDelta.posVec = Point3F(0,0,0);
   mDelta.warpTicks = mDelta.warpCount = 0;
   mDelta.dt = 1;
   mDelta.move = NullMove;
   mPredictionCount = 0;
   mDelta.cameraOffset.set(0,0,0);
   mDelta.cameraVec.set(0,0,0);
   mDelta.cameraRot.set(0,0,0);
   mDelta.cameraRotVec.set(0,0,0);

   mRigid.linPosition.set(0, 0, 0);
   mRigid.linVelocity.set(0, 0, 0);
   mRigid.angPosition.identity();
   mRigid.angVelocity.set(0, 0, 0);
   mRigid.linMomentum.set(0, 0, 0);
   mRigid.angMomentum.set(0, 0, 0);

   mSteering.set(0,0);
   mThrottle = 0;
   mJetting = false;

   dMemset( mDustEmitterList, 0, sizeof( mDustEmitterList ) );
   dMemset( mDamageEmitterList, 0, sizeof( mDamageEmitterList ) );
   dMemset( mSplashEmitterList, 0, sizeof( mSplashEmitterList ) );

   mDisableMove = false;
   mFrozen = false;   // HH: Added for Tribes 2 compatibility.
   mStuckTicks = 0;   // HH: Added for Tribes 2 compatibility.

   inLiquid = false;
   mWakeSound = NULL;
}

// HH: Modified for Tribes 2 compatibility.
// Retail's (0x60a290) is no error: it collides with nothing, and each
// subclass names its own.
U32 Vehicle::getCollisionMask()
{
   return 0;
}

Point3F Vehicle::getVelocity() const
{
   return mRigid.linVelocity;
}

//----------------------------------------------------------------------------

bool Vehicle::onAdd()
{
   if (!Parent::onAdd())
      return false;

   // When loading from a mission script, the base SceneObject's transform
   // will have been set and needs to be transfered to the rigid body.
   mRigid.setTransform(mObjToWorld);

   // HH: Added for Tribes 2 compatibility.
   // Retail's body (0x60a338) has a mass of 1 whatever the datablock says:
   // the datablock's mass reaches it only through ShapeBase's, by which
   // applyImpulse and the subclasses' forces are divided. It passes half the
   // object box for an inertia, which 0x5c5d10 ignores, leaving identity.
   mRigid.mass = 1.0f;
   mRigid.oneOverMass = 1.0f / mRigid.mass;
   mRigid.objectInertia.identity();
   mRigid.invObjectInertia.identity();
   mRigid.updateInertialTensor();

   // Initialize interpolation vars.
   mDelta.rot[1] = mDelta.rot[0] = mRigid.angPosition;
   mDelta.pos = mRigid.linPosition;
   mDelta.posVec = Point3F(0,0,0);

   // Create Emitters on the client
   if( isClientObject() )
   {
      if( mDataBlock->dustEmitter )
      {
         for( int i=0; i<VehicleData::VC_NUM_DUST_EMITTERS; i++ )
         {
            mDustEmitterList[i] = new ParticleEmitter;
            mDustEmitterList[i]->onNewDataBlock( mDataBlock->dustEmitter, false );
            if( !mDustEmitterList[i]->registerObject() )
            {
               Con::warnf( ConsoleLogEntry::General, "Could not register dust emitter for class: %s", mDataBlock->getName() );
               delete mDustEmitterList[i];
               mDustEmitterList[i] = NULL;
            }
         }
      }

      U32 j;
      for( j=0; j<VehicleData::VC_NUM_DAMAGE_EMITTERS; j++ )
      {
         if( mDataBlock->damageEmitterList[j] )
         {
            mDamageEmitterList[j] = new ParticleEmitter;
            mDamageEmitterList[j]->onNewDataBlock( mDataBlock->damageEmitterList[j], false );
            if( !mDamageEmitterList[j]->registerObject() )
            {
               Con::warnf( ConsoleLogEntry::General, "Could not register damage emitter for class: %s", mDataBlock->getName() );
               delete mDamageEmitterList[j];
               mDamageEmitterList[j] = NULL;
            }

         }
      }

      for( j=0; j<VehicleData::VC_NUM_SPLASH_EMITTERS; j++ )
      {
         if( mDataBlock->splashEmitterList[j] )
         {
            mSplashEmitterList[j] = new ParticleEmitter;
            mSplashEmitterList[j]->onNewDataBlock( mDataBlock->splashEmitterList[j], false );
            if( !mSplashEmitterList[j]->registerObject() )
            {
               Con::warnf( ConsoleLogEntry::General, "Could not register splash emitter for class: %s", mDataBlock->getName() );
               delete mSplashEmitterList[j];
               mSplashEmitterList[j] = NULL;
            }

         }
      }
   }

   // Create a new convex.
   AssertFatal(mDataBlock->collisionDetails[0] != -1, "Error, a vehicle must have a collision-1 detail!");
   mConvex.mObject    = this;
   mConvex.pShapeBase = this;
   mConvex.hullId     = 0;
   mConvex.box        = mObjBox;
   mConvex.box.minExtents.convolve(mObjScale);
   mConvex.box.maxExtents.convolve(mObjScale);
   // HH: Modified for Tribes 2 compatibility.
   // No node transform: retail's convex has none (0x6b2b00, 0x5f0700).

   return true;
}

void Vehicle::onRemove()
{
   U32 i=0;
   for( i=0; i<VehicleData::VC_NUM_DUST_EMITTERS; i++ )
   {
      if( mDustEmitterList[i] )
      {
         mDustEmitterList[i]->deleteWhenEmpty();
         mDustEmitterList[i] = NULL;
      }
   }

   for( i=0; i<VehicleData::VC_NUM_DAMAGE_EMITTERS; i++ )
   {
      if( mDamageEmitterList[i] )
      {
         mDamageEmitterList[i]->deleteWhenEmpty();
         mDamageEmitterList[i] = NULL;
      }
   }

   for( i=0; i<VehicleData::VC_NUM_SPLASH_EMITTERS; i++ )
   {
      if( mSplashEmitterList[i] )
      {
         mSplashEmitterList[i]->deleteWhenEmpty();
         mSplashEmitterList[i] = NULL;
      }
   }

   Parent::onRemove();
}


//----------------------------------------------------------------------------

void Vehicle::processTick(const Move* move)
{
   PROFILE_SCOPE( Vehicle_ProcessTick );

#ifdef OT_RETAIL_X87_PHYSICS
   RetailX87Precision x87Precision;
#endif

   Parent::processTick(move);

   // Warp to catch up to server
   if (mDelta.warpCount < mDelta.warpTicks)
   {
      mDelta.warpCount++;

      // Set new pos.
      mObjToWorld.getColumn(3,&mDelta.pos);
      mDelta.pos += mDelta.warpOffset;
      mDelta.rot[0] = mDelta.rot[1];
      mDelta.rot[1].interpolate(mDelta.warpRot[0],mDelta.warpRot[1],F32(mDelta.warpCount)/mDelta.warpTicks);
      setPosition(mDelta.pos,mDelta.rot[1]);
      onWarpTick();   // HH: Added for Tribes 2 compatibility.

      // Pos backstepping
      mDelta.posVec.x = -mDelta.warpOffset.x;
      mDelta.posVec.y = -mDelta.warpOffset.y;
      mDelta.posVec.z = -mDelta.warpOffset.z;
   }
   else 
   {
      if (!move) 
      {
         if (isGhost()) 
         {
            // If we haven't run out of prediction time,
            // predict using the last known move.
            if (mPredictionCount-- <= 0)
               return;
            move = &mDelta.move;
         }
         else
            move = &NullMove;
      }

      // HH: Added for Tribes 2 compatibility.
      // Retail steps a frozen vehicle not at all (0x60a965): it stays where
      // the server put it, and a ghost must not predict it off from there.
      if (mFrozen)
      {
         mDelta.pos = mRigid.linPosition;
         mDelta.posVec.set(0, 0, 0);
         mDelta.rot[1] = mDelta.rot[0] = mRigid.angPosition;
         setPosition(mRigid.linPosition, mRigid.angPosition);
         return;
      }

      // HH: Modified for Tribes 2 compatibility.
      // Retail's order (0x60a965): the working set comes before the move,
      // and the forces are summed here, once a tick, rather than inside
      // updatePos. There is no integration count to loop over.
      updateWorkingCollisionSet(getCollisionMask());

      // Process input move
      updateMove(move);

      // Save current rigid state interpolation
      mDelta.posVec = mRigid.linPosition;
      mDelta.rot[0] = mRigid.angPosition;

      mRigid.clearForces();
      updateForces(TickSec);
      updatePos(TickSec);

      // Wrap up interpolation info
      mDelta.pos     = mRigid.linPosition;
      mDelta.posVec -= mRigid.linPosition;
      mDelta.rot[1]  = mRigid.angPosition;

      // Update container database
      setPosition(mRigid.linPosition, mRigid.angPosition);
      setMaskBits(PositionMask);
      updateContainer();
   }
}

void Vehicle::interpolateTick(F32 dt)
{
   PROFILE_SCOPE( Vehicle_InterpolateTick );

   Parent::interpolateTick(dt);

   // HH: Added for Tribes 2 compatibility.
   // Retail draws a frozen vehicle where its last tick left it (0x60abe1).
   if (mFrozen)
   {
      mDelta.dt = 0;
      return;
   }

   if(dt == 0.0f)
      setRenderPosition(mDelta.pos, mDelta.rot[1]);
   else
   {
      QuatF rot;
      rot.interpolate(mDelta.rot[1], mDelta.rot[0], dt);
      Point3F pos = mDelta.pos + mDelta.posVec * dt;
      setRenderPosition(pos,rot);
   }
   mDelta.dt = dt;
}

void Vehicle::advanceTime(F32 dt)
{
   PROFILE_SCOPE( Vehicle_AdvanceTime );

   Parent::advanceTime(dt);

   updateLiftoffDust( dt );
   updateDamageSmoke( dt );
   updateFroth(dt);
}


//----------------------------------------------------------------------------

bool Vehicle::onNewDataBlock(GameBaseData* dptr,bool reload)
{
   mDataBlock = dynamic_cast<VehicleData*>(dptr);
   if (!mDataBlock || !Parent::onNewDataBlock(dptr, reload))
      return false;

   // HH: Modified for Tribes 2 compatibility.
   // Retail's (0x60ace0) gives the body nothing: its mass and inertia are
   // set once in onAdd, its restitution and friction keep the rigid body's
   // own 0.3 and 0.5, and there is no massCenter to move.

   if (isGhost()) 
   {
      // Create the sound ahead of time.  This reduces runtime
      // costs and makes the system easier to understand.
      SFX_DELETE( mWakeSound );

      if ( mDataBlock->waterSound[VehicleData::Wake] )
         mWakeSound = SFX->createSource( mDataBlock->waterSound[VehicleData::Wake], &getTransform() );
   }

   return true;
}


//----------------------------------------------------------------------------

void Vehicle::getCameraParameters(F32 *min,F32* max,Point3F* off,MatrixF* rot)
{
   *min = mDataBlock->cameraMinDist;
   *max = mDataBlock->cameraMaxDist;

   off->set(0,0,mDataBlock->cameraOffset);
   rot->identity();
}

//----------------------------------------------------------------------------

void Vehicle::getVelocity(const Point3F& r, Point3F* v)
{
   mRigid.getVelocity(r, v);
}

// HH: Modified for Tribes 2 compatibility.
// Retail's (0x60ae30) arms the impulse from the object's transform at the
// datablock's +0x424, which preload zeroes (0x60900e), and divides it by
// ShapeBase's mass before the unit-mass body takes it (0x60aef0).
void Vehicle::applyImpulse(const Point3F &pos, const Point3F &impulse)
{
   Point3F origin;
   mObjToWorld.getColumn(3, &origin);
   mRigid.applyImpulse(pos - origin, impulse * mOneOverMass);
}


//----------------------------------------------------------------------------

void Vehicle::updateMove(const Move* move)
{
   PROFILE_SCOPE( Vehicle_UpdateMove );

   mDelta.move = *move;

   // Image Triggers
   if (mDamageState == Enabled) {
      setImageTriggerState(0,move->trigger[0]);
      setImageTriggerState(1,move->trigger[1]);
   }

   // Throttle
   if(!mDisableMove)
      mThrottle = move->y;

   // Steering
   if (move != &NullMove) {
      F32 y = move->yaw;
      mSteering.x = mClampF(mSteering.x + y,-mDataBlock->maxSteeringAngle,
                            mDataBlock->maxSteeringAngle);
      F32 p = move->pitch;
      mSteering.y = mClampF(mSteering.y + p,-mDataBlock->maxSteeringAngle,
                            mDataBlock->maxSteeringAngle);
   }
   else {
      mSteering.x = 0;
      mSteering.y = 0;
   }

   // Jetting flag
   if (move->trigger[3]) {
      if (!mJetting && getEnergyLevel() >= mDataBlock->minJetEnergy)
         mJetting = true;
      if (mJetting) {
         F32 newEnergy = getEnergyLevel() - mDataBlock->jetEnergyDrain;
         if (newEnergy < 0) {
            newEnergy = 0;
            mJetting = false;
         }
         setEnergyLevel(newEnergy);
      }
   }
   else
      mJetting = false;

   // HH: Moved for Tribes 2 compatibility.
   // Retail's updateMove (0x60b399), not its updatePos, tells the scripts
   // and the splash sounds about the water, before the tick's physics.
   if (isServerObject()) {

      // Water script callbacks. Retail's water also hides the vehicle's
      // heat, and leaving it restores it in full.
      if (!inLiquid && mWaterCoverage != 0.0f) {
         mDataBlock->onEnterLiquid_callback( this, mWaterCoverage, mLiquidType.c_str() );
         inLiquid = true;
         mHeat = 0.0f;
      }
      else if (inLiquid && mWaterCoverage == 0.0f) {
         mDataBlock->onLeaveLiquid_callback( this, mLiquidType.c_str() );
         inLiquid = false;
         mHeat = 1.0f;
      }
   }
   else {

      // Water volume sounds
      F32 vSpeed = getVelocity().len();
      if (!inLiquid && mWaterCoverage >= 0.8f) {
         if (vSpeed >= mDataBlock->hardSplashSoundVel)
            SFX->playOnce( mDataBlock->waterSound[VehicleData::ImpactHard], &getTransform() );
         else
            if (vSpeed >= mDataBlock->medSplashSoundVel)
               SFX->playOnce( mDataBlock->waterSound[VehicleData::ImpactMedium], &getTransform() );
         else
            if (vSpeed >= mDataBlock->softSplashSoundVel)
               SFX->playOnce( mDataBlock->waterSound[VehicleData::ImpactSoft], &getTransform() );
         inLiquid = true;
      }
      else
         if(inLiquid && mWaterCoverage < 0.8f) {
            if (vSpeed >= mDataBlock->exitSplashSoundVel)
               SFX->playOnce( mDataBlock->waterSound[VehicleData::ExitWater], &getTransform() );
         inLiquid = false;
      }
   }
}


//----------------------------------------------------------------------------

void Vehicle::setPosition(const Point3F& pos,const QuatF& rot)
{
   MatrixF mat;
#ifdef OT_RETAIL_X87_PHYSICS
   retailX87::quatSetMatrix(rot, &mat);
#else
   rot.setMatrix(&mat);
#endif
   mat.setColumn(3,pos);
   Parent::setTransform(mat);
}

void Vehicle::setRenderPosition(const Point3F& pos, const QuatF& rot)
{
   MatrixF mat;
   rot.setMatrix(&mat);
   mat.setColumn(3,pos);
   Parent::setRenderTransform(mat);
}

void Vehicle::setTransform(const MatrixF& newMat)
{
   mRigid.setTransform(newMat);
   Parent::setTransform(newMat);
   mRigid.atRest = false;
}


//-----------------------------------------------------------------------------

void Vehicle::disableCollision()
{
   Parent::disableCollision();
   for (SceneObject* ptr = getMountList(); ptr; ptr = ptr->getMountLink())
      ptr->disableCollision();
}

void Vehicle::enableCollision()
{
   Parent::enableCollision();
   for (SceneObject* ptr = getMountList(); ptr; ptr = ptr->getMountLink())
      ptr->enableCollision();
}


//----------------------------------------------------------------------------
// HH: Modified for Tribes 2 compatibility.
// Tribes 2's rigid body steps (0x5c54b0, 0x5c5930, 0x5c5b40, 0x5c5820,
// 0x5c57a0). Each takes the body being stepped (state) apart from the one
// whose constants it uses (body): the vehicle's solver steps a copy of its
// rigid body, while the mass, restitution, friction and object inertia come
// from the body itself. The integration takes its angle from the body's spin
// but its axis from the copy's.

namespace {

void stepUpdateVelocity(const Rigid& body, Rigid& state)
{
   state.linVelocity = state.linMomentum * body.oneOverMass;
   state.invWorldInertia.mulV(state.angMomentum, &state.angVelocity);
}

F32 stepZeroImpulse(const Rigid& body, const Rigid& state, const Point3F& r, const Point3F& normal)
{
   Point3F a, b, c;
   mCross(r, normal, &a);
   state.invWorldInertia.mulV(a, &b);
   mCross(b, r, &c);
   return 1.0f / (body.oneOverMass + mDot(c, normal));
}

void stepApplyImpulse(Rigid& body, Rigid& state, const Point3F& r, const Point3F& impulse)
{
   body.atRest = false;
   state.linMomentum += impulse;
   state.linVelocity = state.linMomentum * body.oneOverMass;
   Point3F tv;
   mCross(r, impulse, &tv);
   state.angMomentum += tv;
   state.invWorldInertia.mulV(state.angMomentum, &state.angVelocity);
}

// The impulse that stops the copy moving into the surface at p, with
// friction that is the normal impulse's share of what would stop it sliding.
void stepResolveCollision(Rigid& body, Rigid& state, const Point3F& p, const Point3F& normal)
{
   body.atRest = false;
   Point3F r = p - state.linPosition;
   Point3F v;
   state.getVelocity(r, &v);
   const F32 n = -mDot(v, normal);
   if (!(n >= 0.0f))
      return;

   const F32 zi = stepZeroImpulse(body, state, r, normal);
   Point3F impulse = normal * ((1.0f + body.restitution) * n * zi);
   Point3F uv = v + normal * n;
   const F32 ul = uv.len();
   if (ul != 0.0f) {
      uv *= 1.0f / -ul;
      const F32 zt = stepZeroImpulse(body, state, r, uv);
      impulse += uv * (n * zi * body.friction * zt);
   }
   stepApplyImpulse(body, state, r, impulse);
}

#ifdef OT_RETAIL_X87_PHYSICS
// HH: Added for Tribes 2 compatibility (troubleshooting build only).
// The rigid body's contact maths with retail's x87 rounding.
using retailX87::D;

// Rigid::getVelocity (0x5c5c50): the spin's cross product is stored as a
// float before the linear velocity is added.
void x87GetVelocity(const Rigid& state, const Point3F& r, Point3F* v)
{
   const Point3F& w = state.angVelocity;
   const F32 cx = F32(D(w.y) * r.z - D(w.z) * r.y);
   const F32 cy = F32(D(w.z) * r.x - D(w.x) * r.z);
   const F32 cz = F32(D(w.x) * r.y - D(w.y) * r.x);
   v->set(F32(D(cx) + state.linVelocity.x), F32(D(cy) + state.linVelocity.y), F32(D(cz) + state.linVelocity.z));
}

F32 x87Dot(const Point3F& a, const Point3F& b)
{
   return F32(D(a.y) * b.y + D(a.x) * b.x + D(a.z) * b.z);
}

// Rigid::getZeroImpulse (0x5c5b40), returned unrounded.
D x87ZeroImpulse(const Rigid& body, const Rigid& state, const Point3F& r, const Point3F& n)
{
   const D ax = D(r.y) * n.z - D(r.z) * n.y;
   const F32 ay = F32(D(r.z) * n.x - D(r.x) * n.z);
   const F32 az = F32(D(r.x) * n.y - D(r.y) * n.x);
   const F32* I = state.invWorldInertia;
   const F32 bx = F32(D(I[1]) * ay + D(I[0]) * ax + D(I[2]) * az);
   const F32 by = F32(D(I[5]) * ay + D(I[4]) * ax + D(I[6]) * az);
   const D bz = D(I[9]) * ay + D(I[8]) * ax + D(I[10]) * az;
   const D cx = D(by) * r.z - bz * r.y;
   const D cy = bz * r.x - D(bx) * r.z;
   const D cz = D(bx) * r.y - D(by) * r.x;
   return 1.0 / ((cy * n.y + cx * n.x) + cz * n.z + body.oneOverMass);
}

// Rigid::updateVelocity (0x5c57a0).
void x87UpdateVelocity(const Rigid& body, Rigid& state)
{
   const Point3F& L = state.linMomentum;
   state.linVelocity.set(F32(D(L.x) * body.oneOverMass), F32(D(L.y) * body.oneOverMass),
                         F32(D(L.z) * body.oneOverMass));
   retailX87::mulV(state.invWorldInertia, state.angMomentum, &state.angVelocity);
}

// Rigid::applyImpulse (0x5c5820): the y of the torque is stored as a float.
void x87ApplyImpulse(Rigid& body, Rigid& state, const Point3F& r, const Point3F& imp)
{
   body.atRest = false;
   Point3F& L = state.linMomentum;
   L.set(F32(D(L.x) + imp.x), F32(D(L.y) + imp.y), F32(D(L.z) + imp.z));
   state.linVelocity.set(F32(D(L.x) * body.oneOverMass), F32(D(L.y) * body.oneOverMass),
                         F32(D(L.z) * body.oneOverMass));
   const D tx = D(r.y) * imp.z - D(r.z) * imp.y;
   const F32 ty = F32(D(r.z) * imp.x - D(r.x) * imp.z);
   const D tz = D(r.x) * imp.y - D(r.y) * imp.x;
   Point3F& A = state.angMomentum;
   A.set(F32(tx + A.x), F32(D(A.y) + ty), F32(tz + A.z));
   retailX87::mulV(state.invWorldInertia, A, &state.angVelocity);
}

// Rigid::resolveCollision (0x5c5930).
void x87ResolveCollision(Rigid& body, Rigid& state, const Point3F& p, const Point3F& normal)
{
   body.atRest = false;
   const Point3F r = p - state.linPosition;
   Point3F v;
   x87GetVelocity(state, r, &v);
   const F32 n = F32(-(D(v.y) * normal.y + D(v.x) * normal.x + D(v.z) * normal.z));
   if (!(n >= 0.0f))
      return;
   const F32 zi = F32(x87ZeroImpulse(body, state, r, normal));
   const F32 k = F32((1.0 + body.restitution) * n * zi);
   Point3F impulse(F32(D(normal.x) * k), F32(D(normal.y) * k), F32(D(normal.z) * k));
   Point3F uv(F32(D(normal.x) * n + v.x), F32(D(normal.y) * n + v.y), F32(D(normal.z) * n + v.z));
   const F32 ul = retailX87::length(uv);
   if (ul != 0.0f) {
      const D f = 1.0 / -D(ul);
      uv.set(F32(uv.x * f), F32(uv.y * f), F32(uv.z * f));
      const D zt = x87ZeroImpulse(body, state, r, uv);
      const F32 fr = F32(D(n) * zi * body.friction * zt);
      impulse.set(F32(D(uv.x) * fr + impulse.x), F32(D(uv.y) * fr + impulse.y), F32(D(uv.z) * fr + impulse.z));
   }
   x87ApplyImpulse(body, state, r, impulse);
}
#endif

void stepIntegrate(Rigid& body, Rigid& state, F32 dt)
{
#ifdef OT_RETAIL_X87_PHYSICS
   {
      // Rigid::integrate (0x5c54b0) with retail's rounding.
      using namespace retailX87;
      Point3F& p = state.linPosition;
      const Point3F& v = state.linVelocity;
      p.set(F32(D(v.x) * dt + p.x), F32(D(v.y) * dt + p.y), F32(D(v.z) * dt + p.z));
      Point3F& L = state.linMomentum;
      L.set(F32(D(state.force.x) * dt + L.x), F32(D(state.force.y) * dt + L.y), F32(D(state.force.z) * dt + L.z));
      state.linVelocity.set(F32(D(L.x) * body.oneOverMass), F32(D(L.y) * body.oneOverMass),
                            F32(D(L.z) * body.oneOverMass));

      const F32 angle = length(body.angVelocity);
      if (angle != 0.0f) {
         const F32 half = F32(D(angle) * dt * -0.5);
         const F32 s = F32(std::sin(D(half)));
         const F32 c = F32(std::cos(D(half)));
         const D k = (1.0 / angle) * s;
         QuatF dq;
         dq.x = F32(state.angVelocity.x * k);
         dq.y = F32(state.angVelocity.y * k);
         dq.z = F32(state.angVelocity.z * k);
         dq.w = c;
         const QuatF tmp = state.angPosition;
         quatMul(state.angPosition, tmp, dq);
         quatNormalize(state.angPosition);
      }
      Point3F& A = state.angMomentum;
      A.set(F32(D(state.torque.x) * dt + A.x), F32(D(state.torque.y) * dt + A.y), F32(D(state.torque.z) * dt + A.z));
      worldInertia(state.angPosition, body.invObjectInertia, &state.invWorldInertia);
      mulV(state.invWorldInertia, A, &state.angVelocity);
      return;
   }
#endif
   state.linPosition += state.linVelocity * dt;
   state.linMomentum += state.force * dt;
   state.linVelocity = state.linMomentum * body.oneOverMass;

   const F32 angle = body.angVelocity.len();
   if (angle != 0.0f) {
      const F32 half = F32(angle * dt * -0.5);
      QuatF dq;
      const F32 k = (1.0f / angle) * mSin(half);
      dq.x = state.angVelocity.x * k;
      dq.y = state.angVelocity.y * k;
      dq.z = state.angVelocity.z * k;
      dq.w = mCos(half);
      QuatF tmp = state.angPosition;
      state.angPosition.mul(tmp, dq);
      state.angPosition.normalize();
   }
   state.angMomentum += state.torque * dt;

   MatrixF iv, qmat;
   state.angPosition.setMatrix(&qmat);
   iv.mul(qmat, body.invObjectInertia);
   qmat.transpose();
   state.invWorldInertia.mul(iv, qmat);
   state.invWorldInertia.mulV(state.angMomentum, &state.angVelocity);
}

// Retail's solver works to fixed tolerances: the datablock's collisionTol
// and contactTol are not fields it has.
const F32 sCollisionTol = 0.07f;         // 0x7a541c
const F32 sCollisionInfoTol = 0.0875f;   // 0x7a5440
const F32 sPenetrationTol = 0.01f;       // 0x7a5444
const F32 sContactVel = -0.5f;           // 0x7a54b8
const F32 sMinStep = 0.0001f;            // 0x7a5450

} // namespace {}

//----------------------------------------------------------------------------
// HH: Modified for Tribes 2 compatibility.
// Tribes 2's body step (0x60b730). It moves a copy of the rigid body in
// steps of half the tick at most. A step that ends deeper than 1 cm into
// something, and no shallower than it began, is undone and retried at a
// quarter of the length; a step that passes grows by a fifth, up to half the
// tick, until the tick is used up. Steps shorter than 0.1 ms stop the
// vehicle dead. Once anything has been hit, the tick's forces no longer act.
// Returns false when it stopped the vehicle that way.
bool Vehicle::updatePos(F32 dt)
{
   PROFILE_SCOPE( Vehicle_UpdatePos );

   const Point3F origVelocity = mRigid.linVelocity;
   Rigid ns = mRigid;

   MatrixF mat;
   mConvex.transform = &mat;
#ifdef OT_RETAIL_X87_PHYSICS
   retailX87::rigidTransform(mRigid, &mat);
#else
   mRigid.getTransform(&mat);
#endif
   CollisionState* state = mConvex.findClosestState(mConvex.getTransform(), getScale(), sCollisionTol);

   const F32 halfDt = F32(dt * 0.5);
   F32 step = halfDt;
   F32 elapsed = 0.0f;
   bool collided = false;
   bool displaced = false;
   bool moved = true;

   do {
      const F32 lastDist = state ? state->dist : 1e7f;
      mCollisionList.clear();

      // Contacts are only looked for once the closest point is within
      // reach; until then the copy simply moves.
      if (state && state->dist < sCollisionTol) {
         if (resolveDisplacement(ns, state, halfDt)) {
            displaced = true;
            state = NULL;
            continue;
         }

         mConvex.getCollisionInfo(mConvex.getTransform(), getScale(), &mCollisionList, sCollisionInfoTol);
         collided |= resolveCollision(ns, mCollisionList);
         resolveContacts(ns, mCollisionList, step);
         if (collided) {
            ns.force.set(0.0f, 0.0f, 0.0f);
            ns.torque.set(0.0f, 0.0f, 0.0f);
         }
      }
      stepIntegrate(mRigid, ns, step);

#ifdef OT_RETAIL_X87_PHYSICS
      retailX87::rigidTransform(ns, &mat);
#else
      ns.getTransform(&mat);
#endif
      state = mConvex.findClosestState(mConvex.getTransform(), getScale(), sCollisionTol);
      if (state && state->dist <= sPenetrationTol && state->dist <= lastDist) {
         step *= 0.25f;
         if (step < sMinStep) {
            moved = false;
            collided = true;
            mRigid.linVelocity.set(0.0f, 0.0f, 0.0f);
            mRigid.linMomentum.set(0.0f, 0.0f, 0.0f);
            mRigid.angVelocity.set(0.0f, 0.0f, 0.0f);
            mRigid.angMomentum.set(0.0f, 0.0f, 0.0f);
            break;
         }
         ns = mRigid;
         state = NULL;
      }
      else {
         mRigid = ns;
         elapsed += step;
         if (step < halfDt)
            step *= 1.2f;
         const F32 remaining = dt - elapsed;
         if (step > remaining)
            step = remaining;
      }
   } while (elapsed < dt);

   mConvex.transform = NULL;
   mRigid.worldCenterOfMass = mRigid.linPosition;

   if (!collided && !displaced) {
      if (isServerObject())
         mStuckTicks = 0;
      return moved;
   }

   // The impact runs from the velocity after the tick to the one before it.
   Point3F collVec = origVelocity - mRigid.linVelocity;
   const F32 collSpeed = collVec.len();
   if (collVec.x * collVec.x <= POINT_EPSILON && collVec.y * collVec.y <= POINT_EPSILON &&
       collVec.z * collVec.z <= POINT_EPSILON)
      collVec.set(0.0f, 0.0f, 1.0f);
   else
      collVec.normalize();

   if (isGhost()) {
      // Impact sounds on the client.
      S32 impactSound = -1;
      if (collSpeed >= mDataBlock->hardImpactSpeed)
         impactSound = VehicleData::Body::HardImpactSound;
      else if (collSpeed >= mDataBlock->softImpactSpeed)
         impactSound = VehicleData::Body::SoftImpactSound;

      if (impactSound != -1 && mDataBlock->body.sound[impactSound] != NULL)
         SFX->playOnce( mDataBlock->body.sound[impactSound], &getTransform() );
      return moved;
   }

   if (collSpeed > mDataBlock->minImpactSpeed)
      onImpact(collVec * collSpeed);
   notifyCollisionDamage(collSpeed);
   checkStuck();
   return moved;
}

//----------------------------------------------------------------------------
// HH: Added for Tribes 2 compatibility.
// Retail's collision notice for a vehicle (0x60c7d0). Each object queued
// this tick hears of the collision, and is damaged through its datablock's
// damageObject with $DamageType::Impact: by the tick's impact speed, or by
// the speed it was queued with when it has one, above
// collDamageThresholdVel and scaled by collDamageMultiplier. The queue is
// emptied, timeouts and all.
void Vehicle::notifyCollisionDamage(F32 collSpeed)
{
   F32 damage = (collSpeed - mDataBlock->collDamageThresholdVel) * mDataBlock->collDamageMultiplier;
   if (damage < 0.0f)
      damage = 0.0f;

   char type[16];
   dSprintf(type, sizeof(type), "%d", Con::getIntVariable("$DamageType::Impact"));

   for (CollisionTimeout* ptr = mTimeoutList; ptr; ptr = ptr->next) {
      SimObjectPtr<SceneObject> safePtr(ptr->object);
      SimObjectPtr<ShapeBase> safeThis(this);
      onCollision(ptr->object, ptr->vector);
      ptr->object = 0;
      if (!bool(safeThis))
         return;

      if (bool(safePtr)) {
         F32 amount = 0.0f;
         if (!ptr->hasSpeed && damage != 0.0f)
            amount = damage;
         else if (ptr->speed > mDataBlock->collDamageThresholdVel)
            amount = (ptr->speed - mDataBlock->collDamageThresholdVel) * mDataBlock->collDamageMultiplier;

         ShapeBase* col = dynamic_cast<ShapeBase*>((SceneObject*)safePtr);
         if (amount != 0.0f && col && col->getDataBlock()) {
            char pos[256], amt[64];
            dSprintf(pos, sizeof(pos), "%f %f %f",
                     mRigid.linPosition.x, mRigid.linPosition.y, mRigid.linPosition.z);
            dSprintf(amt, sizeof(amt), "%f", amount);
            Con::executef(col->getDataBlock(), "damageObject", col->getIdString(), getIdString(),
                          pos, amt, type);
         }
      }

      if (bool(safeThis) && bool(safePtr))
         safePtr->onCollision(this, ptr->vector);
      if (!bool(safeThis))
         return;
   }

   CollisionTimeout* ptr = mTimeoutList;
   mTimeoutList = NULL;
   while (ptr) {
      CollisionTimeout* next = ptr->next;
      ptr->next = sFreeTimeoutList;
      sFreeTimeoutList = ptr;
      ptr = next;
   }
}

//----------------------------------------------------------------------------
// HH: Added for Tribes 2 compatibility.
// Retail's stuck timer (0x60c59b), run on the server after each tick that
// hit something. A vehicle tipped more than 104.5 degrees, or for
// stuckTimerTicks such ticks past stuckTimerAngle, is destroyed through
// damageObject with $DamageType::Ground.
void Vehicle::checkStuck()
{
   MatrixF mat;
#ifdef OT_RETAIL_X87_PHYSICS
   retailX87::rigidTransform(mRigid, &mat);
#else
   mRigid.getTransform(&mat);
#endif
   const F32 upZ = mat(2, 2);

   bool stuck = upZ < -0.25f;
   if (!stuck) {
      if (upZ <= mDataBlock->stuckTimerCos)
         mStuckTicks++;
      else
         mStuckTicks = 0;
      stuck = mStuckTicks >= mDataBlock->stuckTimerTicks;
   }
   if (!stuck)
      return;

   char pos[256], type[16];
   dSprintf(pos, sizeof(pos), "%f %f %f",
            mRigid.linPosition.x, mRigid.linPosition.y, mRigid.linPosition.z);
   dSprintf(type, sizeof(type), "%d", Con::getIntVariable("$DamageType::Ground"));
   Con::executef(mDataBlock, "damageObject", getIdString(), "0", pos, "1000", type);
}


//----------------------------------------------------------------------------

void Vehicle::updateForces(F32 /*dt*/)
{
   // Nothing here.
}


//----------------------------------------------------------------------------
// HH: Modified for Tribes 2 compatibility.
// Retail's (0x60cc10) applies the impulses again and again until a whole
// pass over the contacts finds none still closing faster than 0.5 m/s.
bool Vehicle::resolveCollision(Rigid& ns, CollisionList& cList)
{
   PROFILE_SCOPE( Vehicle_ResolveCollision );

   bool collided = false;
   bool again;
   // Retail has no limit; this one only stops a pass count no stock
   // contact set comes near from hanging the server.
   U32 passes = 0;
   do {
      again = false;
      for (S32 i = 0; i < cList.getCount(); i++) {
         Collision& c = cList[i];
         if (!(c.distance < sCollisionTol))
            continue;

         Point3F v;
         Point3F r = c.point - ns.linPosition;
#ifdef OT_RETAIL_X87_PHYSICS
         x87GetVelocity(ns, r, &v);
         if (x87Dot(v, c.normal) < sContactVel) {
            x87ResolveCollision(mRigid, ns, c.point, c.normal);
#else
         ns.getVelocity(r, &v);
         if (mDot(v, c.normal) < sContactVel) {
            stepResolveCollision(mRigid, ns, c.point, c.normal);
#endif
            again = collided = true;

            if (!isGhost() && c.object->getTypeMask() & ShapeBaseObjectType)
               queueCollision(c.object, -1e9f);
         }
      }
   } while (again && ++passes < 1000);

   return collided;
}

//----------------------------------------------------------------------------
// HH: Modified for Tribes 2 compatibility.
// Retail's (0x60cd90) pushes out of each contact with a spring on the square
// of the depth, damped by twice the speed into it, and drags along it by the
// spring's share of the body's friction. The sum is one momentum change.
void Vehicle::resolveContacts(Rigid& ns, CollisionList& cList, F32 dt)
{
   PROFILE_SCOPE( Vehicle_ResolveContacts );

   Point3F p(0, 0, 0), l(0, 0, 0);
   for (S32 i = 0; i < cList.getCount(); i++) {
      const Collision& c = cList[i];
      if (!(c.distance < sCollisionTol))
         continue;

      Point3F v;
      Point3F r = c.point - ns.linPosition;
#ifdef OT_RETAIL_X87_PHYSICS
      {
         // resolveContacts (0x60cdf9) with retail's x87 rounding.
         x87GetVelocity(ns, r, &v);
         const F32 vn = x87Dot(v, c.normal);
         if (!(vn > sContactVel))
            continue;
         const F32 zi = F32(x87ZeroImpulse(mRigid, mRigid, r, c.normal));
         const F32 depth = F32((D(sCollisionTol) - c.distance) * D(F32(1.0 / 0.07)));
         const F32 s = F32(D(depth) * depth * zi * 400.0 - 2.0 * vn);
         const F32 sdt = F32(D(s) * dt);
         Point3F f(F32(D(c.normal.x) * sdt), F32(D(c.normal.y) * sdt), F32(D(c.normal.z) * sdt));
         const Point3F uv(F32(D(v.x) - D(c.normal.x) * vn), F32(D(v.y) - D(c.normal.y) * vn),
                          F32(D(v.z) - D(c.normal.z) * vn));
         const F32 ul = retailX87::length(uv);
         if (s > 0.0f && ul != 0.0f) {
            const D k = D(s) * mRigid.friction * dt / ul;
            f.set(F32(f.x - uv.x * k), F32(f.y - uv.y * k), F32(f.z - uv.z * k));
         }
         p.set(F32(D(p.x) + f.x), F32(D(p.y) + f.y), F32(D(p.z) + f.z));
         l.set(F32((D(r.y) * f.z - D(r.z) * f.y) + l.x), F32((D(r.z) * f.x - D(r.x) * f.z) + l.y),
               F32((D(r.x) * f.y - D(r.y) * f.x) + l.z));
         continue;
      }
#endif
      ns.getVelocity(r, &v);
      const F32 vn = mDot(v, c.normal);
      if (!(vn > sContactVel))
         continue;

      const F32 zi = stepZeroImpulse(mRigid, mRigid, r, c.normal);
      const F32 depth = (sCollisionTol - c.distance) * F32(1.0 / 0.07);
      const F32 s = depth * depth * zi * 400.0f - 2.0f * vn;
      Point3F f = c.normal * (s * dt);

      Point3F uv = v - c.normal * vn;
      const F32 ul = uv.len();
      if (s > 0.0f && ul != 0.0f)
         f -= uv * (s * mRigid.friction * dt / ul);

      p += f;
      Point3F t;
      mCross(r, f, &t);
      l += t;
   }

   ns.linMomentum += p;
   ns.angMomentum += l;
#ifdef OT_RETAIL_X87_PHYSICS
   x87UpdateVelocity(mRigid, ns);
#else
   stepUpdateVelocity(mRigid, ns);
#endif
}


//----------------------------------------------------------------------------
// HH: Modified for Tribes 2 compatibility.
// Retail's solver (0x60ba33) pushes a displaceable shape out of the way when
// it is within reach, with the vehicle's momentum and a tenth more, and
// queues it with the speed it lost.
bool Vehicle::resolveDisplacement(Rigid& ns,CollisionState *state, F32 dt)
{
   PROFILE_SCOPE( Vehicle_ResolveDisplacement );

   SceneObject* obj = (state->a->getObject() == this)?
       state->b->getObject(): state->a->getObject();

   if (obj->isDisplacable() && ((obj->getTypeMask() & ShapeBaseObjectType) != 0))
   {
      // Try to displace the object by the amount we're trying to move
      Point3F objNewMom = ns.linVelocity * obj->getMass() * 1.1f;
      Point3F objOldMom = obj->getMomentum();
      Point3F objNewVel = objNewMom * (1.0f / obj->getMass());

      Point3F myCenter;
      Point3F theirCenter;
      getWorldBox().getCenter(&myCenter);
      obj->getWorldBox().getCenter(&theirCenter);
      if (mDot(myCenter - theirCenter, objNewMom) >= 0.0f || objNewVel.len() < 0.01)
      {
         objNewMom = (theirCenter - myCenter);
         objNewMom.normalize();
         objNewMom *= obj->getMass();
         objNewVel = objNewMom * (1.0f / obj->getMass());
      }

      obj->setMomentum(objNewMom);
      if (obj->displaceObject(objNewVel * 1.1f * dt) == true)
      {
         // Queue collision and change in velocity
         VectorF dv = objOldMom * (1.0f / obj->getMass()) - objNewMom * (1.0f / obj->getMass());
         queueCollision(static_cast<ShapeBase*>(obj), dv.len());
         return true;
      }
   }

   return false;
}


//----------------------------------------------------------------------------

// HH: Modified for Tribes 2 compatibility.
// Retail's (0x60af50) keeps no cached box: every tick it rebuilds the list
// from the convex's box, grown by this tick's travel plus the 1.5625 m that
// 50 m/s would add, times 1.1 and 0.1 more.
void Vehicle::updateWorkingCollisionSet(const U32 mask)
{
   PROFILE_SCOPE( Vehicle_UpdateWorkingCollisionSet );

   Box3F convexBox = mConvex.getBoundingBox(getTransform(), getScale());
   const F32 len = (mRigid.linVelocity * TickSec).len();
   const F32 l = F32((len + 1.5625f) * 1.1 + 0.1);
   convexBox.minExtents -= Point3F(l, l, l);
   convexBox.maxExtents += Point3F(l, l, l);

   disableCollision();
   mConvex.updateWorkingList(convexBox, mask);
   enableCollision();
}


//----------------------------------------------------------------------------

// HH: Modified for Tribes 2 compatibility.
// Vehicle::writePacketData (0x60d5a0): the body's momenta, with no atRest or
// contacts flag, and the frozen state last.
void Vehicle::writePacketData(GameConnection *connection, BitStream *stream)
{
   Parent::writePacketData(connection, stream);
   mathWrite(*stream, mSteering);

   mathWrite(*stream, mRigid.linPosition);
   mathWrite(*stream, mRigid.angPosition);
   mathWrite(*stream, mRigid.linMomentum);
   mathWrite(*stream, mRigid.angMomentum);

   stream->writeFlag(mDisableMove);
   stream->writeFlag(mFrozen);
   // Retail sets it on the connection (0x588a90), as Player's does.
   stream->setCompressionPoint(mRigid.linPosition);
}

// HH: Modified for Tribes 2 compatibility.
// Vehicle::readPacketData (0x60d740). Retail refreshes only its velocities
// from the momenta it reads (0x5c57a0), and leaves atRest and the contacts
// as they were.
void Vehicle::readPacketData(GameConnection *connection, BitStream *stream)
{
   Parent::readPacketData(connection, stream);
   mathRead(*stream, &mSteering);

   Point3F pos, linMom, angMom;
   QuatF rot;
   mathRead(*stream, &pos);
   mathRead(*stream, &rot);
   mathRead(*stream, &linMom);
   mathRead(*stream, &angMom);
   setRigidStateT2(pos, rot, linMom, angMom);

   mDisableMove = stream->readFlag();
   mFrozen = stream->readFlag();
   stream->setCompressionPoint(mRigid.linPosition);
}

// HH: Added for Tribes 2 compatibility.
// What retail's packet data (0x60d8ae) and ghost (0x60df5e) do with a body
// they are sent: keep the momenta, and take the velocities from them through
// the world inertia already stored, not one from the new rotation. With unit
// mass and identity inertia the velocities are the momenta, but for the
// low bits that R*I*R^T rounds.
void Vehicle::setRigidStateT2(const Point3F &pos, const QuatF &rot,
                              const Point3F &linMom, const Point3F &angMom)
{
   mRigid.linPosition = pos;
   mRigid.angPosition = rot;
   mRigid.linMomentum = linMom;
   mRigid.angMomentum = angMom;
   mRigid.updateVelocity();
   // Torque's own rigid body keeps a world centre of mass beside the
   // position; with massCenter inert it is the position.
   mRigid.updateCenterOfMass();
}

// HH: Added for Tribes 2 compatibility.
// Vehicle::unpackUpdate (0x60dc30). TGE's has the same shape, but retail's
// warp starts from where the object stands rather than from where it was
// being drawn, holds a frozen vehicle where the server puts it, and has no
// atRest or contacts flag to read.
void Vehicle::onT2BodyRead(const T2Layout::Body &body)
{
   Parent::onT2BodyRead(body);

   const T2Layout::Body::VehicleTail &tail = body.vehicle;
   if (!tail.present)
      return;

   mJetting = body.jetting;
   if (tail.controlled)
      return;

   // Retail scales these by the datablock the body has just named; a body
   // read before any datablock is applied has none to scale by.
   if (mDataBlock)
   {
      const F32 max = mDataBlock->maxSteeringAngle;
      mSteering.x = tail.steering[0] * 2.0f * max - max;
      mSteering.y = tail.steering[1] * 2.0f * max - max;
   }

   Move move = NullMove;
   move.pyaw   = tail.hasMoveRot[0] ? tail.moveRot[0] : 0;
   move.ppitch = tail.hasMoveRot[1] ? tail.moveRot[1] : 0;
   move.proll  = tail.hasMoveRot[2] ? tail.moveRot[2] : 0;
   move.px = tail.moveAxis[0];
   move.py = tail.moveAxis[1];
   move.pz = tail.moveAxis[2];
   move.unclamp();
   move.freeLook = tail.freeLook;
   for (U32 i = 0; i < MaxTriggerKeys; i++)
      move.trigger[i] = tail.trigger[i];
   mDelta.move = move;

   mFrozen = tail.frozen;

   if (tail.hasPosition)
   {
      const F32 speed = mRigid.linVelocity.len();
      mDelta.warpRot[0] = mRigid.angPosition;

      F32 w[10];
      dMemcpy(w, tail.words, sizeof(w));
      setRigidStateT2(tail.position, QuatF(w[0], w[1], w[2], w[3]),
                      Point3F(w[4], w[5], w[6]), Point3F(w[7], w[8], w[9]));
      mPredictionCount = sMaxPredictionTicks;

      if (isProperlyAdded() && !mFrozen)
      {
         const Point3F cp = getPosition();
         mDelta.warpOffset = mRigid.linPosition - cp;

         // Retail times the warp by a tick of exactly 1/32 s (0x7a5630).
         const F32 as = (speed + mRigid.linVelocity.len()) * 0.5f * 0.03125f;
         F32 dt;
         if (as == 0.0f || (dt = mDelta.warpOffset.len() / as) > sMaxWarpTicks)
            dt = mDelta.dt + sMaxWarpTicks;
         else
            dt = (dt <= mDelta.dt) ? mDelta.dt
                                   : mCeil(dt - mDelta.dt) + mDelta.dt;

         if (mDelta.dt != 0.0f)
         {
            mDelta.pos = cp + mDelta.warpOffset * (mDelta.dt / dt);
            mDelta.posVec = (cp - mDelta.pos) * (1.0f / mDelta.dt);
            QuatF cr;
            cr.interpolate(mDelta.rot[1], mDelta.rot[0], mDelta.dt);
            mDelta.rot[1].interpolate(cr, mRigid.angPosition, mDelta.dt / dt);
            mDelta.rot[0].extrapolate(mDelta.rot[1], cr, mDelta.dt);
         }

         mDelta.warpCount = 0;
         mDelta.warpTicks = (S32)mFloor(dt);
         if (mDelta.warpTicks)
         {
            mDelta.warpOffset = mRigid.linPosition - mDelta.pos;
            mDelta.warpOffset *= 1.0f / mDelta.warpTicks;
            mDelta.warpRot[0] = mDelta.rot[1];
            mDelta.warpRot[1] = mRigid.angPosition;
         }
      }
      else
      {
         mDelta.dt = 0;
         mDelta.pos = mRigid.linPosition;
         mDelta.posVec.set(0, 0, 0);
         mDelta.rot[1] = mDelta.rot[0] = mRigid.angPosition;
         mDelta.warpCount = mDelta.warpTicks = 0;
         setPosition(mRigid.linPosition, mRigid.angPosition);
      }
   }

   // Only a passenger is sent this: it is what the energy gauge shows.
   if (tail.hasEnergy && mDataBlock)
      setEnergyLevel(tail.energy * mDataBlock->maxEnergy);

   if (Con::getBoolVariable("$pref::Net::traceGhostVehicles", false))
      Con::printf("T2 vehicle: %s %d (ghost %d) jet %d frozen %d pos %d "
                  "(%g %g %g) warp %d steer %g %g energy %d %g",
                  getClassName(), getId(), getNetIndex(), mJetting, mFrozen,
                  tail.hasPosition, tail.position.x, tail.position.y,
                  tail.position.z, mDelta.warpTicks, mSteering.x,
                  mSteering.y, tail.hasEnergy, tail.energy);
}

// HH: Added for Tribes 2 compatibility.
// What Vehicle::unpackUpdate (0x60dc30) reads for the tail, as this vehicle
// has it: the steering as a share of its range, no Move, the frozen state and
// the position with the momenta. The position and the energy go out on a
// first body and whenever their mask bits are set, as the damage block does.
// The body the caller passes holds whatever it held, so the tail is reset
// first; a part this class does not send must read as clear.
void Vehicle::getT2Body(T2Layout::Body *body, bool isInitial, U32 mask,
                        NetConnection *conn) const
{
   Parent::getT2Body(body, isInitial, mask, conn);

   T2Layout::Body::VehicleTail &tail = body->vehicle;
   tail = T2Layout::Body::VehicleTail();
   tail.present = true;
   body->hasJetting = true;
   body->jetting = mJetting;

   if (mDataBlock && mDataBlock->maxSteeringAngle != 0.0f)
   {
      const F32 max = mDataBlock->maxSteeringAngle;
      tail.steering[0] = (mSteering.x + max) / (2.0f * max);
      tail.steering[1] = (mSteering.y + max) / (2.0f * max);
   }
   else
   {
      tail.steering[0] = 0.5f;
      tail.steering[1] = 0.5f;
   }

   // A Move of nothing: each axis is 16, which Move::unclamp reads as zero.
   for (U32 i = 0; i < 3; i++)
      tail.moveAxis[i] = 16;

   tail.frozen = mFrozen;

   if (isInitial || (mask & PositionMask))
   {
      tail.hasPosition = true;
      tail.position = mRigid.linPosition;
      const QuatF &rot = mRigid.angPosition;
      tail.words[0] = T2Layout::t2WholeWord(rot.x);
      tail.words[1] = T2Layout::t2WholeWord(rot.y);
      tail.words[2] = T2Layout::t2WholeWord(rot.z);
      tail.words[3] = T2Layout::t2WholeWord(rot.w);
      tail.words[4] = T2Layout::t2WholeWord(mRigid.linMomentum.x);
      tail.words[5] = T2Layout::t2WholeWord(mRigid.linMomentum.y);
      tail.words[6] = T2Layout::t2WholeWord(mRigid.linMomentum.z);
      tail.words[7] = T2Layout::t2WholeWord(mRigid.angMomentum.x);
      tail.words[8] = T2Layout::t2WholeWord(mRigid.angMomentum.y);
      tail.words[9] = T2Layout::t2WholeWord(mRigid.angMomentum.z);
   }

   if (mDataBlock && (isInitial || (mask & EnergyMask)))
   {
      tail.hasEnergy = true;
      const F32 max = mDataBlock->maxEnergy;
      tail.energy = max > 0.0f ? mClampF(mEnergy / max, 0.0f, 1.0f) : 0.0f;
   }
}


//----------------------------------------------------------------------------




//----------------------------------------------------------------------------

// HH: Modified for Tribes 2 compatibility.
// Retail's (0x60a250) registers blowup and no variables: there is no working
// query box to tune.
void Vehicle::consoleInit()
{
}

// HH: Added for Tribes 2 compatibility.
// Tribes 2's, at 0x0060a240. Unlike ShapeBase's it sets no mask bit; the
// damage block carries the flag when something else sends it. Our server
// does not pack that block yet, so for now only the server sees the flag.
DefineEngineMethod( Vehicle, blowup, void, (),,
   "@brief Mark the vehicle to burst into its explosion and debris.\n\n"
   "The flag goes to clients with the vehicle's next damage update.\n\n")
{
   object->setBlowApart();
}

// HH: Added for Tribes 2 compatibility.
// Tribes 2's, at 0x00608a30 -> 0x0060e850. It sets the flag and nothing more:
// the call after it (0x5f0520) is empty, so no mask bit is set, and clients
// learn of it with the vehicle's next update.
DefineEngineMethod( Vehicle, setFrozenState, void, ( bool frozen ),,
   "@brief Hold the vehicle where it is, or let it go.\n\n"
   "A frozen vehicle takes no move and steps no physics; its clients draw it "
   "where its last tick left it.\n\n"
   "@param frozen true to freeze the vehicle, false to thaw it.\n\n")
{
   object->setFrozenState( frozen );
}

void Vehicle::initPersistFields()
{
   addField( "disableMove", TypeBool, Offset(mDisableMove, Vehicle),
      "When this flag is set, the vehicle will ignore throttle changes." );

   Parent::initPersistFields();
}


void Vehicle::mountObject(SceneObject *obj, S32 node, const MatrixF &xfm )
{
   Parent::mountObject( obj, node, xfm );

   // Clear objects off the working list that are from objects mounted to us.
   //  (This applies mostly to players...)
   for ( CollisionWorkingList* itr = mConvex.getWorkingList().wLink.mNext; 
         itr != &mConvex.getWorkingList(); 
         itr = itr->wLink.mNext) 
   {
      if (itr->mConvex->getObject() == obj) 
      {
         CollisionWorkingList* cl = itr;
         itr = itr->wLink.mPrev;
         cl->free();
      }
   }
}

//----------------------------------------------------------------------------

void Vehicle::updateLiftoffDust( F32 dt )
{
   Point3F offset( 0.0, 0.0, mDataBlock->dustHeight );
   emitDust( mDustEmitterList[ 0 ], mDataBlock->triggerDustHeight, offset,
             ( U32 )( dt * 1000 ) );
}

//----------------------------------------------------------------------------

void Vehicle::updateDamageSmoke( F32 dt )
{

   for( S32 j=VehicleData::VC_NUM_DAMAGE_LEVELS-1; j>=0; j-- )
   {
      F32 damagePercent = mDamage / mDataBlock->maxDamage;
      if( damagePercent >= mDataBlock->damageLevelTolerance[j] )
      {
         for( int i=0; i<mDataBlock->numDmgEmitterAreas; i++ )
         {
            MatrixF trans = getTransform();
            Point3F offset = mDataBlock->damageEmitterOffset[i];
            trans.mulP( offset );
            Point3F emitterPoint = offset;

            if( pointInWater(offset ) )
            {
               U32 emitterOffset = VehicleData::VC_BUBBLE_EMITTER;
               if( mDamageEmitterList[emitterOffset] )
               {
                  mDamageEmitterList[emitterOffset]->emitParticles( emitterPoint, emitterPoint, Point3F( 0.0, 0.0, 1.0 ), getVelocity(), (U32)( dt * 1000 ) );
               }
            }
            else
            {
               if( mDamageEmitterList[j] )
               {
                  mDamageEmitterList[j]->emitParticles( emitterPoint, emitterPoint, Point3F( 0.0, 0.0, 1.0 ), getVelocity(), (U32)(dt * 1000));
               }
            }
         }
         break;
      }
   }

}


//--------------------------------------------------------------------------
void Vehicle::updateFroth( F32 dt )
{
   // update bubbles
   Point3F moveDir = getVelocity();

   Point3F contactPoint;
   if( !collidingWithWater( contactPoint ) )
   {
      if ( mWakeSound )
         mWakeSound->stop();
      return;
   }

   F32 speed = moveDir.len();
   if( speed < mDataBlock->splashVelEpsilon ) speed = 0.0;

   U32 emitRate = (U32)(speed * mDataBlock->splashFreqMod * dt);

   U32 i;

   if ( mWakeSound )
   {
      if ( !mWakeSound->isPlaying() )
         mWakeSound->play();

      mWakeSound->setTransform( getTransform() );
      mWakeSound->setVelocity( getVelocity() );
   }

   for( i=0; i<VehicleData::VC_NUM_SPLASH_EMITTERS; i++ )
   {
      if( mSplashEmitterList[i] )
      {
         mSplashEmitterList[i]->emitParticles( contactPoint, contactPoint, Point3F( 0.0, 0.0, 1.0 ),
                                               moveDir, emitRate );
      }
   }

}


//--------------------------------------------------------------------------
// Returns true if vehicle is intersecting a water surface (roughly)
//--------------------------------------------------------------------------
bool Vehicle::collidingWithWater( Point3F &waterHeight )
{
   Point3F curPos = getPosition();

   F32 height = mFabs( mObjBox.maxExtents.z - mObjBox.minExtents.z );

   RayInfo rInfo;
   if( gClientContainer.castRay( curPos + Point3F(0.0, 0.0, height), curPos, WaterObjectType, &rInfo) )
   {
      waterHeight = rInfo.point;
      return true;
   }

   return false;
}

void Vehicle::setEnergyLevel(F32 energy)
{
   Parent::setEnergyLevel(energy);
   setMaskBits(EnergyMask);
}

void Vehicle::prepBatchRender( SceneRenderState *state, S32 mountedImageIndex )
{
   Parent::prepBatchRender( state, mountedImageIndex );

   if ( !gShowBoundingBox )
      return;

   if ( mountedImageIndex != -1 )
   {
      ObjectRenderInst *ri = state->getRenderPass()->allocInst<ObjectRenderInst>();
      ri->renderDelegate.bind( this, &Vehicle::_renderMuzzleVector );
      ri->objectIndex = mountedImageIndex;
      ri->type = RenderPassManager::RIT_Editor;
      state->getRenderPass()->addInst( ri );
      return;
   }

   ObjectRenderInst *ri = state->getRenderPass()->allocInst<ObjectRenderInst>();
   ri->renderDelegate.bind( this, &Vehicle::_renderMassAndContacts );
   ri->type = RenderPassManager::RIT_Editor;
   state->getRenderPass()->addInst( ri );
}

void Vehicle::_renderMassAndContacts( ObjectRenderInst *ri, SceneRenderState *state, BaseMatInstance *overrideMat )
{
   GFXStateBlockDesc desc;
   desc.setBlend(false, GFXBlendSrcAlpha, GFXBlendInvSrcAlpha);
   desc.setZReadWrite(false,true);
   desc.fillMode = GFXFillWireframe;

   // Render the mass center.   
   GFX->getDrawUtil()->drawCube(desc, Point3F(0.1f,0.1f,0.1f),mDataBlock->massCenter, ColorI(255, 255, 255), &mRenderObjToWorld);

   // Now render all the contact points.
   for (int i = 0; i < mCollisionList.getCount(); i++)
   {
      const Collision& collision = mCollisionList[i];
      GFX->getDrawUtil()->drawCube(desc, Point3F(0.05f,0.05f,0.05f),collision.point, ColorI(0, 0, 255));
   }

   // Finally render the normals as one big batch.
   PrimBuild::begin(GFXLineList, mCollisionList.getCount() * 2);
   for (int i = 0; i < mCollisionList.getCount(); i++)
   {
      const Collision& collision = mCollisionList[i];
      PrimBuild::color3f(1, 1, 1);
      PrimBuild::vertex3fv(collision.point);
      PrimBuild::vertex3fv(collision.point + collision.normal * 0.05f);
   }
   PrimBuild::end();

   // Build and render the collision polylist which is returned
   // in the server's world space.
   ClippedPolyList polyList;
   polyList.mPlaneList.setSize(6);
   polyList.mPlaneList[0].set(getWorldBox().minExtents,VectorF(-1,0,0));
   polyList.mPlaneList[1].set(getWorldBox().minExtents,VectorF(0,-1,0));
   polyList.mPlaneList[2].set(getWorldBox().minExtents,VectorF(0,0,-1));
   polyList.mPlaneList[3].set(getWorldBox().maxExtents,VectorF(1,0,0));
   polyList.mPlaneList[4].set(getWorldBox().maxExtents,VectorF(0,1,0));
   polyList.mPlaneList[5].set(getWorldBox().maxExtents,VectorF(0,0,1));
   Box3F dummyBox;
   SphereF dummySphere;
   buildPolyList(PLC_Collision, &polyList, dummyBox, dummySphere);
   //polyList.render();
}

void Vehicle::_renderMuzzleVector( ObjectRenderInst *ri, SceneRenderState *state, BaseMatInstance *overrideMat )
{
   const U32 index = ri->objectIndex;

   AssertFatal( index > 0 && index < MaxMountedImages, "Vehicle::_renderMuzzleVector() - Bad object index!" );
   AssertFatal( mMountedImageList[index].dataBlock, "Vehicle::_renderMuzzleVector() - Bad object index!" );

	Point3F muzzlePoint, muzzleVector, endpoint;
	getMuzzlePoint(index, &muzzlePoint);
	getMuzzleVector(index, &muzzleVector);
	endpoint = muzzlePoint + muzzleVector * 250;

   if (mSolidSB.isNull())
   {
      GFXStateBlockDesc desc;
      desc.setBlend(false, GFXBlendSrcAlpha, GFXBlendInvSrcAlpha);
      desc.setZReadWrite(false);
      mSolidSB = GFX->createStateBlock(desc);
   }

   GFX->setStateBlock(mSolidSB);

   PrimBuild::begin(GFXLineList, 2);

   PrimBuild::color4f(0, 1, 0, 1);
   PrimBuild::vertex3fv(muzzlePoint);
	PrimBuild::vertex3fv(endpoint);

   PrimBuild::end();
}
