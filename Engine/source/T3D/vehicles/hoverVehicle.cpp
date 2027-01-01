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
#include "T3D/vehicles/hoverVehicle.h"

#include "core/stream/bitStream.h"
#include "scene/sceneRenderState.h"
#include "collision/clippedPolyList.h"
#include "collision/planeExtractor.h"
#include "T3D/gameBase/moveManager.h"
#include "ts/tsShapeInstance.h"
#include "console/consoleTypes.h"
#include "scene/sceneManager.h"
#include "sfx/sfxSystem.h"
#include "sfx/sfxProfile.h"
#include "sfx/sfxSource.h"
#include "T3D/fx/particleEmitter.h"
#include "math/mathIO.h"
#include "T3D/gameBase/gravityT2.h"   // HH: Added for Tribes 2 compatibility.
#include "T3D/gameBase/t2Layout.h"    // HH: Added for Tribes 2 compatibility.
#include "T3D/vehicles/retailX87.h"   // HH: Added for Tribes 2 compatibility.


IMPLEMENT_CO_DATABLOCK_V1(HoverVehicleData);
IMPLEMENT_CO_NETOBJECT_V1(HoverVehicle);

ConsoleDocClass( HoverVehicleData,
   "@brief Defines the properties of a HoverVehicle.\n\n"
   "@ingroup Vehicles\n"
);

ConsoleDocClass( HoverVehicle,
   "@brief A hovering vehicle.\n\n"
   "A hover vehicle is a vehicle that maintains a specific distance between the "
   "vehicle and the ground at all times; unlike a flying vehicle which is free "
   "to ascend and descend at will."
   "The model used for the HoverVehicle has the following requirements:\n"
   "<dl>"
   "<dt>Collision mesh</dt><dd>A convex collision mesh at detail size -1.</dd>"
   "<dt>JetNozzle0-1 nodes</dt><dd>Particle emitter nodes used when thrusting "
   "forward.</dd>"
   "<dt>JetNozzle2-3 nodes</dt><dd>Particle emitter nodes used when thrusting "
   "downward.</dd>"
   "<dt>JetNozzleX node</dt><dd>Particle emitter node used when thrusting "
   "backward.</dd>"
   "<dt>activateBack animation</dt><dd>Non-cyclic animation sequence played "
   "when the vehicle begins thrusting forwards.</dd>"
   "<dt>maintainBack animation</dt><dd>Cyclic animation sequence played after "
   "activateBack when the vehicle continues thrusting forwards.</dd>"
   "</dl>"
   "@ingroup Vehicles\n"
);

namespace {

const U32 sIntergrationsPerTick = 1;
// HH: Modified for Tribes 2 compatibility.
F32 &sHoverVehicleGravity = gWorldGravity;

// HH: Modified for Tribes 2 compatibility.
// Retail's mask (0x618d20, 0x103610c, on server and client alike) adds the
// force fields to Torque's.
const U32 sCollisionMoveMask = (TerrainObjectType        | InteriorObjectType   |
                                PlayerObjectType         | StaticShapeObjectType |
                                VehicleObjectType        | VehicleBlockerObjectType |
                                ForceFieldObjectType);

const U32 sServerCollisionMask = sCollisionMoveMask; // ItemObjectType
const U32 sClientCollisionMask = sCollisionMoveMask;

void nonFilter(SceneObject* object,void *key)
{
   SceneContainer::CallbackInfo* info = reinterpret_cast<SceneContainer::CallbackInfo*>(key);
   object->buildPolyList(info->context,info->polyList,info->boundingBox,info->boundingSphere);
}

} // namespace {}

const char* HoverVehicle::sJetSequence[HoverVehicle::JetAnimCount] =
{
   "activateBack",
   "maintainBack",
};

const char* HoverVehicleData::sJetNode[HoverVehicleData::MaxJetNodes] =
{
   "JetNozzle0",  // Thrust Forward
   "JetNozzle1",
   "JetNozzleX",  // Thrust Backward
   "JetNozzleX",
   "JetNozzle2",  // Thrust Downward
   "JetNozzle3",
};

// Convert thrust direction into nodes & emitters
HoverVehicle::JetActivation HoverVehicle::sJetActivation[NumThrustDirections] = {
   { HoverVehicleData::ForwardJetNode,  HoverVehicleData::ForwardJetEmitter },
   { HoverVehicleData::BackwardJetNode, HoverVehicleData::BackwardJetEmitter },
   { HoverVehicleData::DownwardJetNode, HoverVehicleData::DownwardJetEmitter },
};

//--------------------------------------------------------------------------
//--------------------------------------
//
HoverVehicleData::HoverVehicleData()
{
   dragForce            = 0;
   vertFactor           = 0.25f;
   floatingThrustFactor = 0.15f;

   mainThrustForce    = 0;
   reverseThrustForce = 0;
   strafeThrustForce  = 0;
   turboFactor        = 1.0f;

   stabLenMin = 0.5f;
   stabLenMax = 2.0f;
   stabSpringConstant  = 30;
   stabDampingConstant = 10;

   gyroDrag = 10;
   normalForce = 30;
   restorativeForce = 10;
   steeringForce = 25;
   rollForce = 2.5f;
   pitchForce = 2.5f;

   dustTrailEmitter = NULL;
   dustTrailID = -1;                // HH: Modified for Tribes 2 compatibility.
   dustTrailOffset.set( 0.0f, 0.0f, 0.0f );
   dustTrailFreqMod = 15.0f;
   triggerTrailHeight = 2.5f;

   floatingGravMag = 1;
   brakingForce = 0;
   brakingActivationSpeed = 0;

   for (S32 k = 0; k < MaxJetNodes; k++)
      jetNode[k] = -1;

   // HH: Modified for Tribes 2 compatibility.
   for (S32 j = 0; j < MaxJetEmitters; j++)
   {
      jetEmitter[j] = 0;
      jetEmitterID[j] = -1;
   }

   for (S32 i = 0; i < MaxSounds; i++)
   {
      sound[i] = 0;
      soundID[i] = -1;
   }
}

HoverVehicleData::~HoverVehicleData()
{

}


//--------------------------------------------------------------------------
void HoverVehicleData::initPersistFields()
{
   addField( "dragForce", TypeF32, Offset(dragForce, HoverVehicleData),
      "Drag force factor that acts opposite to the vehicle velocity.\nAlso "
      "used to determnine the vehicle's maxThrustSpeed.\n@see mainThrustForce" );
   addField( "vertFactor", TypeF32, Offset(vertFactor, HoverVehicleData),
      "Scalar applied to the vertical portion of the velocity drag acting on "
      "the vehicle.\nFor the horizontal (X and Y) components of velocity drag, "
      "a factor of 0.25 is applied when the vehicle is floating, and a factor "
      "of 1.0 is applied when the vehicle is not floating. This velocity drag "
      "is multiplied by the vehicle's dragForce, as defined above, and the "
      "result is subtracted from it's movement force.\n"
      "@note The vertFactor must be between 0.0 and 1.0 (inclusive)." );
   addField( "floatingThrustFactor", TypeF32, Offset(floatingThrustFactor, HoverVehicleData),
      "Scalar applied to the vehicle's thrust force when the vehicle is floating.\n"
      "@note The floatingThrustFactor must be between 0.0 and 1.0 (inclusive)." );
   addField( "mainThrustForce", TypeF32, Offset(mainThrustForce, HoverVehicleData),
      "Force generated by thrusting the vehicle forward.\nAlso used to determine "
      "the maxThrustSpeed:\n\n"
      "@tsexample\n"
      "maxThrustSpeed = (mainThrustForce + strafeThrustForce) / dragForce;\n"
      "@endtsexample\n" );
   addField( "reverseThrustForce", TypeF32, Offset(reverseThrustForce, HoverVehicleData),
      "Force generated by thrusting the vehicle backward." );
   addField( "strafeThrustForce", TypeF32, Offset(strafeThrustForce, HoverVehicleData),
      "Force generated by thrusting the vehicle to one side.\nAlso used to "
      "determine the vehicle's maxThrustSpeed.\n@see mainThrustForce" );
   addField( "turboFactor", TypeF32, Offset(turboFactor, HoverVehicleData),
      "Scale factor applied to the vehicle's thrust force when jetting." );

   addField( "stabLenMin", TypeF32, Offset(stabLenMin, HoverVehicleData),
      "Length of the base stabalizer when travelling at minimum speed (0).\n"
      "Each tick, the vehicle performs 2 raycasts (from the center back and "
      "center front of the vehicle) to check for contact with the ground. The "
      "base stabalizer length determines the length of that raycast; if "
      "neither raycast hit the ground, the vehicle is floating, stabalizer "
      "spring and ground normal forces are not applied.\n\n"
      "<img src=\"images/hoverVehicle_forces.png\">\n"
      "@see stabSpringConstant" );
   addField( "stabLenMax", TypeF32, Offset(stabLenMax, HoverVehicleData),
      "Length of the base stabalizer when travelling at maximum speed "
      "(maxThrustSpeed).\n\n@see stabLenMin\n\n@see mainThrustForce" );

   addField( "stabSpringConstant", TypeF32, Offset(stabSpringConstant, HoverVehicleData),
      "Value used to generate stabalizer spring force. The force generated "
      "depends on stabilizer compression, that is how close the vehicle is "
      "to the ground proportional to current stabalizer length.\n\n"
      "@see stabLenMin" );
   addField( "stabDampingConstant", TypeF32, Offset(stabDampingConstant, HoverVehicleData),
      "Damping spring force acting against changes in the stabalizer length.\n\n"
      "@see stabLenMin" );

   addField( "gyroDrag", TypeF32, Offset(gyroDrag, HoverVehicleData),
      "Damping torque that acts against the vehicle's current angular momentum." );
   addField( "normalForce", TypeF32, Offset(normalForce, HoverVehicleData),
      "Force generated in the ground normal direction when the vehicle is not "
      "floating (within stabalizer length from the ground).\n\n"
      "@see stabLenMin" );
   addField( "restorativeForce", TypeF32, Offset(restorativeForce, HoverVehicleData),
      "Force generated to stabalize the vehicle (return it to neutral pitch/roll) "
      "when the vehicle is floating (more than stabalizer length from the "
      "ground.\n\n@see stabLenMin" );
   addField( "steeringForce", TypeF32, Offset(steeringForce, HoverVehicleData),
      "Yaw (rotation about the Z-axis) force applied when steering in the x-axis direction."
      "about the vehicle's Z-axis)" );
   addField( "rollForce", TypeF32, Offset(rollForce, HoverVehicleData),
      "Roll (rotation about the Y-axis) force applied when steering in the x-axis direction." );
   addField( "pitchForce", TypeF32, Offset(pitchForce, HoverVehicleData),
      "Pitch (rotation about the X-axis) force applied when steering in the y-axis direction." );

   addField( "jetSound", TYPEID< SFXProfile >(), Offset(sound[JetSound], HoverVehicleData),
      "Looping sound played when the vehicle is jetting." );
   addField( "engineSound", TYPEID< SFXProfile >(), Offset(sound[EngineSound], HoverVehicleData),
      "Looping engine sound.\nThe volume is dynamically adjusted based on the "
      "current thrust level." );
   addField( "floatSound", TYPEID< SFXProfile >(), Offset(sound[FloatSound], HoverVehicleData),
      "Looping sound played while the vehicle is floating.\n\n@see stabMinLen" );

   addField( "dustTrailEmitter", TYPEID< ParticleEmitterData >(), Offset(dustTrailEmitter, HoverVehicleData),
      "Emitter to generate particles for the vehicle's dust trail.\nThe trail "
      "of dust particles is generated only while the vehicle is moving." );
   addField( "dustTrailOffset", TypePoint3F, Offset(dustTrailOffset, HoverVehicleData),
      "\"X Y Z\" offset from the vehicle's origin from which to generate dust "
      "trail particles.\nBy default particles are emitted directly beneath the "
      "origin of the vehicle model." );
   addField( "triggerTrailHeight", TypeF32, Offset(triggerTrailHeight, HoverVehicleData),
      "Maximum height above surface to emit dust trail particles.\nIf the vehicle "
      "is less than triggerTrailHeight above a static surface with a material that "
      "has 'showDust' set to true, the vehicle will emit particles from the "
      "dustTrailEmitter." );
   addField( "dustTrailFreqMod", TypeF32, Offset(dustTrailFreqMod, HoverVehicleData),
      "Number of dust trail particles to generate based on vehicle speed.\nThe "
      "vehicle's speed is divided by this value to determine how many particles "
      "to generate each frame. Lower values give a more dense trail, higher "
      "values a more sparse trail." );

   addField( "floatingGravMag", TypeF32, Offset(floatingGravMag, HoverVehicleData),
      "Scale factor applied to the vehicle gravitational force when the vehicle "
      "is floating.\n\n@see stabLenMin" );
   addField( "brakingForce", TypeF32, Offset(brakingForce, HoverVehicleData),
      "Force generated by braking.\nThe vehicle is considered to be braking if "
      "it is moving, but the throttle is off, and no left or right thrust is "
      "being applied. This force is only applied when the vehicle's velocity is "
      "less than brakingActivationSpeed." );
   addField( "brakingActivationSpeed", TypeF32, Offset(brakingActivationSpeed, HoverVehicleData),
      "Maximum speed below which a braking force is applied.\n\n@see brakingForce" );

   addField( "forwardJetEmitter", TYPEID< ParticleEmitterData >(), Offset(jetEmitter[ForwardJetEmitter], HoverVehicleData),
      "Emitter to generate particles for forward jet thrust.\nForward jet "
      "thrust particles are emitted from model nodes JetNozzle0 and JetNozzle1." );

   Parent::initPersistFields();
}


//--------------------------------------------------------------------------
bool HoverVehicleData::onAdd()
{
   if(!Parent::onAdd())
      return false;

   return true;
}


bool HoverVehicleData::preload(bool server, String &errorStr)
{
   if (Parent::preload(server, errorStr) == false)
      return false;

   if (dragForce <= 0.01f) {
      Con::warnf("HoverVehicleData::preload: dragForce must be at least 0.01");
      dragForce = 0.01f;
   }
   if (vertFactor < 0.0f || vertFactor > 1.0f) {
      Con::warnf("HoverVehicleData::preload: vert factor must be [0, 1]");
      vertFactor = vertFactor < 0.0f ? 0.0f : 1.0f;
   }
   if (floatingThrustFactor < 0.0f || floatingThrustFactor > 1.0f) {
      Con::warnf("HoverVehicleData::preload: floatingThrustFactor must be [0, 1]");
      floatingThrustFactor = floatingThrustFactor < 0.0f ? 0.0f : 1.0f;
   }

   maxThrustSpeed = (mainThrustForce + strafeThrustForce) / dragForce;

   massCenter = Point3F(0, 0, 0);

   // Resolve objects transmitted from server
   // HH: Modified for Tribes 2 compatibility.
   // Retail (0x6164b0) looks every id up again on a client, whatever it held
   // before, and only a missing dust trail is reported.
   if (!server) {
      for (S32 i = 0; i < MaxSounds; i++)
         if (soundID[i] != -1)
            Sim::findObject(soundID[i], sound[i]);
      for (S32 j = 0; j < MaxJetEmitters; j++)
         if (jetEmitterID[j] != -1)
            Sim::findObject(jetEmitterID[j], jetEmitter[j]);

      if( dustTrailID != -1 && !Sim::findObject( dustTrailID, dustTrailEmitter ) )
      {
         Con::errorf( ConsoleLogEntry::General, "HoverVehicleData::preload Invalid packet, bad datablockId(dustTrailEmitter): 0x%x", dustTrailID );
      }
   }
   // Resolve jet nodes
   for (S32 j = 0; j < MaxJetNodes; j++)
      jetNode[j] = mShape->findNode(sJetNode[j]);

   return true;
}

// HH: Added for Tribes 2 compatibility.
// The fields HoverVehicleData::unpackData (0x616a20) reads after
// VehicleData's.
bool HoverVehicleData::unpackData(BitStream *stream, U32 classId)
{
   if (!Parent::unpackData(stream, classId))
      return false;

   F32 value;
   if (isUnpackedInPlace() ||
       !T2Layout::lastDataBlockField(T2Layout::T2DbDragForce, &value))
      return true;

   static const struct { U32 field; F32 HoverVehicleData::*member; } sFields[] =
   {
      { T2Layout::T2DbDragForce,              &HoverVehicleData::dragForce              },
      { T2Layout::T2DbVertFactor,             &HoverVehicleData::vertFactor             },
      { T2Layout::T2DbFloatingThrustFactor,   &HoverVehicleData::floatingThrustFactor   },
      { T2Layout::T2DbMainThrustForce,        &HoverVehicleData::mainThrustForce        },
      { T2Layout::T2DbReverseThrustForce,     &HoverVehicleData::reverseThrustForce     },
      { T2Layout::T2DbStrafeThrustForce,      &HoverVehicleData::strafeThrustForce      },
      { T2Layout::T2DbTurboFactor,            &HoverVehicleData::turboFactor            },
      { T2Layout::T2DbStabLenMin,             &HoverVehicleData::stabLenMin             },
      { T2Layout::T2DbStabLenMax,             &HoverVehicleData::stabLenMax             },
      { T2Layout::T2DbStabSpringConstant,     &HoverVehicleData::stabSpringConstant     },
      { T2Layout::T2DbStabDampingConstant,    &HoverVehicleData::stabDampingConstant    },
      { T2Layout::T2DbGyroDrag,               &HoverVehicleData::gyroDrag               },
      { T2Layout::T2DbNormalForce,            &HoverVehicleData::normalForce            },
      { T2Layout::T2DbRestorativeForce,       &HoverVehicleData::restorativeForce       },
      { T2Layout::T2DbSteeringForce,          &HoverVehicleData::steeringForce          },
      { T2Layout::T2DbRollForce,              &HoverVehicleData::rollForce              },
      { T2Layout::T2DbPitchForce,             &HoverVehicleData::pitchForce             },
      { T2Layout::T2DbTriggerTrailHeight,     &HoverVehicleData::triggerTrailHeight     },
      { T2Layout::T2DbDustTrailFreqMod,       &HoverVehicleData::dustTrailFreqMod       },
      { T2Layout::T2DbFloatingGravMag,        &HoverVehicleData::floatingGravMag        },
      { T2Layout::T2DbBrakingForce,           &HoverVehicleData::brakingForce           },
      { T2Layout::T2DbBrakingActivationSpeed, &HoverVehicleData::brakingActivationSpeed },
   };

   for (U32 i = 0; i < sizeof(sFields) / sizeof(sFields[0]); i++)
      T2Layout::lastDataBlockField(sFields[i].field, &(this->*sFields[i].member));

   T2Layout::lastDataBlockField(T2Layout::T2DbDustTrailOffset,     &dustTrailOffset.x);
   T2Layout::lastDataBlockField(T2Layout::T2DbDustTrailOffset + 1, &dustTrailOffset.y);
   T2Layout::lastDataBlockField(T2Layout::T2DbDustTrailOffset + 2, &dustTrailOffset.z);

   // Retail lets go of the sounds and jet emitters it had, and preload looks
   // them up again.
   for (U32 i = 0; i < MaxSounds; i++)
   {
      sound[i] = NULL;
      soundID[i] = sentDataBlockId(T2Layout::T2DbVehicleSound + i);
   }
   for (U32 i = 0; i < MaxJetEmitters; i++)
   {
      jetEmitter[i] = NULL;
      jetEmitterID[i] = sentDataBlockId(T2Layout::T2DbVehicleJetEmitter + i);
   }
   dustTrailID = sentDataBlockId(T2Layout::T2DbDustTrailEmitter);

   return true;
}

// HH: Added for Tribes 2 compatibility.
// The fields HoverVehicleData::unpackData (0x616a20) reads after VehicleData's.
void HoverVehicleData::publishT2Data()
{
   Parent::publishT2Data();

   static const struct { U32 field; F32 HoverVehicleData::*member; } sFields[] =
   {
      { T2Layout::T2DbDragForce,              &HoverVehicleData::dragForce              },
      { T2Layout::T2DbVertFactor,             &HoverVehicleData::vertFactor             },
      { T2Layout::T2DbFloatingThrustFactor,   &HoverVehicleData::floatingThrustFactor   },
      { T2Layout::T2DbMainThrustForce,        &HoverVehicleData::mainThrustForce        },
      { T2Layout::T2DbReverseThrustForce,     &HoverVehicleData::reverseThrustForce     },
      { T2Layout::T2DbStrafeThrustForce,      &HoverVehicleData::strafeThrustForce      },
      { T2Layout::T2DbTurboFactor,            &HoverVehicleData::turboFactor            },
      { T2Layout::T2DbStabLenMin,             &HoverVehicleData::stabLenMin             },
      { T2Layout::T2DbStabLenMax,             &HoverVehicleData::stabLenMax             },
      { T2Layout::T2DbStabSpringConstant,     &HoverVehicleData::stabSpringConstant     },
      { T2Layout::T2DbStabDampingConstant,    &HoverVehicleData::stabDampingConstant    },
      { T2Layout::T2DbGyroDrag,               &HoverVehicleData::gyroDrag               },
      { T2Layout::T2DbNormalForce,            &HoverVehicleData::normalForce            },
      { T2Layout::T2DbRestorativeForce,       &HoverVehicleData::restorativeForce       },
      { T2Layout::T2DbSteeringForce,          &HoverVehicleData::steeringForce          },
      { T2Layout::T2DbRollForce,              &HoverVehicleData::rollForce              },
      { T2Layout::T2DbPitchForce,             &HoverVehicleData::pitchForce             },
      { T2Layout::T2DbTriggerTrailHeight,     &HoverVehicleData::triggerTrailHeight     },
      { T2Layout::T2DbDustTrailFreqMod,       &HoverVehicleData::dustTrailFreqMod       },
      { T2Layout::T2DbFloatingGravMag,        &HoverVehicleData::floatingGravMag        },
      { T2Layout::T2DbBrakingForce,           &HoverVehicleData::brakingForce           },
      { T2Layout::T2DbBrakingActivationSpeed, &HoverVehicleData::brakingActivationSpeed },
   };

   for (U32 i = 0; i < sizeof(sFields) / sizeof(sFields[0]); i++)
      T2Layout::publishDataBlockWhole(sFields[i].field, this->*sFields[i].member);

   T2Layout::publishDataBlockWhole(T2Layout::T2DbDustTrailOffset,     dustTrailOffset.x);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbDustTrailOffset + 1, dustTrailOffset.y);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbDustTrailOffset + 2, dustTrailOffset.z);

   for (U32 i = 0; i < MaxSounds; i++)
      publishDataBlockId(T2Layout::T2DbVehicleSound + i, sound[i], soundID[i]);
   for (U32 i = 0; i < MaxJetEmitters; i++)
      publishDataBlockId(T2Layout::T2DbVehicleJetEmitter + i, jetEmitter[i],
                         jetEmitterID[i]);
   publishDataBlockId(T2Layout::T2DbDustTrailEmitter, dustTrailEmitter,
                      dustTrailID);
}


//--------------------------------------------------------------------------




//--------------------------------------------------------------------------
// HH: Added for Tribes 2 compatibility.
bool HoverVehicle::smRetailStabilizers = true;

void HoverVehicle::consoleInit()
{
   Con::addVariable("$HoverVehicle::retailStabilizers", TypeBool, &smRetailStabilizers,
      "True (the default) puts a hover vehicle's two stabilisers on its box's left edge, "
      "front and back, as retail Tribes 2 does. False puts them on the centre line, as "
      "stock Torque does. The stabilisers are where the hover rays are cast from.\n"
      "@ingroup GameObjects");
}

//--------------------------------------------------------------------------
//--------------------------------------
//
HoverVehicle::HoverVehicle()
{
   // Todo: ScopeAlways?
   mNetFlags.set(Ghostable);

   mFloating      = false;
   mForwardThrust = 0;
   mReverseThrust = 0;
   mLeftThrust    = 0;
   mRightThrust   = 0;

   mJetSound    = NULL;
   mEngineSound = NULL;
   mFloatSound  = NULL;

   mDustTrailEmitter = NULL;

   mBackMaintainOn = false;
   for (S32 i = 0; i < JetAnimCount; i++)
      mJetThread[i] = 0;
}

HoverVehicle::~HoverVehicle()
{
   //
}

//--------------------------------------------------------------------------
bool HoverVehicle::onAdd()
{
   if(!Parent::onAdd())
      return false;

   addToScene();


   if( !isServerObject() )
   {
      if( mDataBlock->dustTrailEmitter )
      {
         mDustTrailEmitter = new ParticleEmitter;
         mDustTrailEmitter->onNewDataBlock( mDataBlock->dustTrailEmitter, false );
         if( !mDustTrailEmitter->registerObject() )
         {
            Con::warnf( ConsoleLogEntry::General, "Could not register dust emitter for class: %s", mDataBlock->getName() );
            delete mDustTrailEmitter;
            mDustTrailEmitter = NULL;
         }
      }
      // Jet Sequences
      for (S32 i = 0; i < JetAnimCount; i++) {
         TSShape const* shape = mShapeInstance->getShape();
         mJetSeq[i] = shape->findSequence(sJetSequence[i]);
         if (mJetSeq[i] != -1) {
            if (i == BackActivate) {
               mJetThread[i] = mShapeInstance->addThread();
               mShapeInstance->setSequence(mJetThread[i],mJetSeq[i],0);
               mShapeInstance->setTimeScale(mJetThread[i],0);
            }
         }
         else
            mJetThread[i] = 0;
      }
   }


   if (isServerObject())
      scriptOnAdd();

   return true;
}


void HoverVehicle::onRemove()
{
   SFX_DELETE( mJetSound );
   SFX_DELETE( mEngineSound );
   SFX_DELETE( mFloatSound );

   scriptOnRemove();
   removeFromScene();
   Parent::onRemove();
}


bool HoverVehicle::onNewDataBlock(GameBaseData* dptr, bool reload)
{
   mDataBlock = dynamic_cast<HoverVehicleData*>(dptr);
   if (!mDataBlock || !Parent::onNewDataBlock(dptr,reload))
      return false;

   if (isGhost()) 
   {
      // Create the sounds ahead of time.  This reduces runtime
      // costs and makes the system easier to understand.

      SFX_DELETE( mEngineSound );
      SFX_DELETE( mFloatSound );
      SFX_DELETE( mJetSound );

      if ( mDataBlock->sound[HoverVehicleData::EngineSound] )
         mEngineSound = SFX->createSource( mDataBlock->sound[HoverVehicleData::EngineSound], &getTransform() );

      if ( !mDataBlock->sound[HoverVehicleData::FloatSound] )
         mFloatSound = SFX->createSource( mDataBlock->sound[HoverVehicleData::FloatSound], &getTransform() );

      if ( mDataBlock->sound[HoverVehicleData::JetSound] )
         mJetSound = SFX->createSource( mDataBlock->sound[HoverVehicleData::JetSound], &getTransform() );
   }

   // Todo: Uncomment if this is a "leaf" class
   scriptOnNewDataBlock();

   return true;
}



//--------------------------------------------------------------------------
void HoverVehicle::advanceTime(F32 dt)
{
   Parent::advanceTime(dt);

   // Update jetsound...
   if ( mJetSound ) 
   {
      if ( mJetting )
      {
         if ( !mJetSound->isPlaying() )
            mJetSound->play();

         mJetSound->setTransform( getTransform() );
      }
      else 
         mJetSound->stop();
   }

   // Update engine sound...
   if ( mEngineSound )
   {
      if ( !mEngineSound->isPlaying() )
         mEngineSound->play();

      mEngineSound->setTransform( getTransform() );

      F32 denom  = mDataBlock->mainThrustForce + mDataBlock->strafeThrustForce;
      F32 factor = getMin(mThrustLevel, denom) / denom;
      F32 vol = 0.25 + factor * 0.75;
      mEngineSound->setVolume( vol );
   }

   // Are we floating?  If so, start the floating sound...
   if ( mFloatSound )
   {
      if ( mFloating )
      {
         if ( !mFloatSound->isPlaying() )
            mFloatSound->play();

         mFloatSound->setTransform( getTransform() );
      }
      else
         mFloatSound->stop();
   }

   updateJet(dt);
   updateDustTrail( dt );
}


//--------------------------------------------------------------------------




//--------------------------------------------------------------------------
void HoverVehicle::updateMove(const Move* move)
{
   Parent::updateMove(move);

   mForwardThrust = mThrottle > 0.0f ?  mThrottle : 0.0f;
   mReverseThrust = mThrottle < 0.0f ? -mThrottle : 0.0f;
   mLeftThrust    = move->x   < 0.0f ? -move->x   : 0.0f;
   mRightThrust   = move->x   > 0.0f ?  move->x   : 0.0f;

   mThrustDirection = (!move->y)? ThrustDown: (move->y > 0)? ThrustForward: ThrustBackward;
}

// HH: Added for Tribes 2 compatibility.
// HoverVehicle::unpackUpdate (0x617340) reads the thrust even from a body
// Vehicle's read ended early, for the client that drives it.
void HoverVehicle::onT2BodyRead(const T2Layout::Body &body)
{
   Parent::onT2BodyRead(body);

   if (body.vehicle.hasThrust)
      mThrustDirection = ThrustDirection(body.vehicle.thrust);
}

// HH: Added for Tribes 2 compatibility. The thrust follows Vehicle's tail in
// every body, whether or not the tail ended early.
void HoverVehicle::getT2Body(T2Layout::Body *body, bool isInitial, U32 mask,
                             NetConnection *conn) const
{
   Parent::getT2Body(body, isInitial, mask, conn);

   body->vehicle.hasThrust = true;
   body->vehicle.thrust = U32(mThrustDirection);
}

F32 HoverVehicle::getBaseStabilizerLength() const
{
   F32 base = mDataBlock->stabLenMin;
   F32 lengthDiff = mDataBlock->stabLenMax - mDataBlock->stabLenMin;
   F32 velLength  = mRigid.linVelocity.len();
   F32 minVel     = getMin(velLength, mDataBlock->maxThrustSpeed);
   F32 velDiff    = mDataBlock->maxThrustSpeed - minVel;
   // Protect against divide by zero.
   F32 velRatio   = mDataBlock->maxThrustSpeed != 0.0f ? ( velDiff / mDataBlock->maxThrustSpeed ) : 0.0f;
   F32 inc        = lengthDiff * ( 1.0 - velRatio );
   base += inc;

   return base;
}


struct StabPoint
{
   Point3F osPoint;           //
   Point3F wsPoint;           //
   F32     extension;
   Point3F wsExtension;       //
   Point3F wsVelocity;        //
};


void HoverVehicle::updateForces(F32 /*dt*/)
{
   PROFILE_SCOPE( HoverVehicle_UpdateForces );

#ifdef OT_RETAIL_X87_PHYSICS
   updateForcesRetailX87();
   return;
#endif

   Point3F gravForce(0, 0, sHoverVehicleGravity * mRigid.mass * mGravityMod);

   MatrixF currTransform;
   mRigid.getTransform(&currTransform);
   mRigid.atRest = false;

   mThrustLevel = (mForwardThrust * mDataBlock->mainThrustForce    +
                   mReverseThrust * mDataBlock->reverseThrustForce +
                   mLeftThrust    * mDataBlock->strafeThrustForce  +
                   mRightThrust   * mDataBlock->strafeThrustForce);

   Point3F thrustForce = ((Point3F( 0,  1, 0) * (mForwardThrust * mDataBlock->mainThrustForce))    +
                          (Point3F( 0, -1, 0) * (mReverseThrust * mDataBlock->reverseThrustForce)) +
                          (Point3F(-1,  0, 0) * (mLeftThrust    * mDataBlock->strafeThrustForce))  +
                          (Point3F( 1,  0, 0) * (mRightThrust   * mDataBlock->strafeThrustForce)));
   currTransform.mulV(thrustForce);
   if (mJetting)
      thrustForce *= mDataBlock->turboFactor;

   Point3F torque(0, 0, 0);
   Point3F force(0, 0, 0);

   Point3F vel = mRigid.linVelocity;
   F32 baseStabLen = getBaseStabilizerLength();
   Point3F stabExtend(0, 0, -baseStabLen);
   currTransform.mulV(stabExtend);

   // HH: Modified for Tribes 2 compatibility.
   // Retail (0x6178d5) puts both stabilisers on the box's left edge: it
   // averages the box's minimum x with itself, not with the maximum.
   // $HoverVehicle::retailStabilizers false restores Torque's centre line.
   const F32 stabOtherX = smRetailStabilizers ? mObjBox.minExtents.x : mObjBox.maxExtents.x;
   StabPoint stabPoints[2];
   stabPoints[0].osPoint = Point3F((mObjBox.minExtents.x + stabOtherX) * 0.5,
                                   mObjBox.maxExtents.y,
                                   (mObjBox.minExtents.z + mObjBox.maxExtents.z) * 0.5);
   stabPoints[1].osPoint = Point3F((mObjBox.minExtents.x + stabOtherX) * 0.5,
                                   mObjBox.minExtents.y,
                                   (mObjBox.minExtents.z + mObjBox.maxExtents.z) * 0.5);
   U32 j, i;
   for (i = 0; i < 2; i++) {
      currTransform.mulP(stabPoints[i].osPoint, &stabPoints[i].wsPoint);
      stabPoints[i].wsExtension = stabExtend;
      stabPoints[i].extension   = baseStabLen;
      stabPoints[i].wsVelocity  = mRigid.linVelocity;
   }

   RayInfo rinfo;

   mFloating = true;
   bool reallyFloating = true;
   F32 compression[2] = { 0.0f, 0.0f };
   F32  normalMod[2]  = { 0.0f, 0.0f };
   bool normalSet[2]  = { false, false };
   Point3F normal[2];

   for (j = 0; j < 2; j++) {
      if (getContainer()->castRay(stabPoints[j].wsPoint, stabPoints[j].wsPoint + stabPoints[j].wsExtension * 2.0,
                                  TerrainObjectType | 
                                  InteriorObjectType | WaterObjectType, &rinfo)) 
      {
         reallyFloating = false;

         if (rinfo.t <= 0.5) {
            // Ok, stab is in contact with the ground, let's calc the forces...
            compression[j] = (1.0 - (rinfo.t * 2.0)) * baseStabLen;
         }
         normalSet[j] = true;
         normalMod[j] = rinfo.t < 0.5 ? 1.0 : (1.0 - ((rinfo.t - 0.5) * 2.0));

         normal[j] = rinfo.normal;
      }
      
      if ( pointInWater( stabPoints[j].wsPoint ) )
         compression[j] = baseStabLen;
   }

   for (j = 0; j < 2; j++) {
      if (compression[j] != 0.0) {
         mFloating = false;

         // Spring force and damping
         Point3F springForce = -stabPoints[j].wsExtension;
         springForce.normalize();
         springForce *= compression[j] * mDataBlock->stabSpringConstant;

         Point3F springDamping = -stabPoints[j].wsExtension;
         springDamping.normalize();
         springDamping *= -getMin(mDot(springDamping, stabPoints[j].wsVelocity), 0.7f) * mDataBlock->stabDampingConstant;

         force += springForce + springDamping;
      }
   }

   // Gravity
   if (reallyFloating == false)
      force += gravForce;
   else
      force += gravForce * mDataBlock->floatingGravMag;

   // Braking
   F32 vellen = mRigid.linVelocity.len();
   if (mThrottle == 0.0f &&
       mLeftThrust == 0.0f &&
       mRightThrust == 0.0f &&
       vellen != 0.0f &&
       vellen < mDataBlock->brakingActivationSpeed)
   {
      Point3F dir = mRigid.linVelocity;
      dir.normalize();
      dir.neg();
      force += dir *  mDataBlock->brakingForce;
   }

   // Gyro Drag
   torque = -mRigid.angMomentum * mDataBlock->gyroDrag;

   // Move to proper normal
   Point3F sn, r;
   currTransform.getColumn(2, &sn);
   if (normalSet[0] || normalSet[1]) {
      if (normalSet[0] && normalSet[1]) {
         F32 dot = mDot(normal[0], normal[1]);
         if (dot > 0.999) {
            // Just pick the first normal.  They're too close to call
            if ((sn - normal[0]).lenSquared() > 0.00001) {
               mCross(sn, normal[0], &r);
               torque += r * mDataBlock->normalForce * normalMod[0];
            }
         } else {
            Point3F rotAxis;
            mCross(normal[0], normal[1], &rotAxis);
            rotAxis.normalize();

            F32 angle = mAcos(dot) * (normalMod[0] / (normalMod[0] + normalMod[1]));
            AngAxisF aa(rotAxis, angle);
            QuatF q(aa);
            MatrixF tempMat(true);
            q.setMatrix(&tempMat);
            Point3F newNormal;
            tempMat.mulV(normal[1], &newNormal);

            if ((sn - newNormal).lenSquared() > 0.00001) {
               mCross(sn, newNormal, &r);
               torque += r * (mDataBlock->normalForce * ((normalMod[0] + normalMod[1]) * 0.5));
            }
         }
      } else {
         Point3F useNormal;
         F32     useMod;
         if (normalSet[0]) {
            useNormal = normal[0];
            useMod    = normalMod[0];
         } else {
            useNormal = normal[1];
            useMod    = normalMod[1];
         }

         if ((sn - useNormal).lenSquared() > 0.00001) {
            mCross(sn, useNormal, &r);
            torque += r * mDataBlock->normalForce * useMod;
         }
      }
   } else {
      if ((sn - Point3F(0, 0, 1)).lenSquared() > 0.00001) {
         mCross(sn, Point3F(0, 0, 1), &r);
         torque += r * mDataBlock->restorativeForce;
      }
   }

   Point3F sn2;
   currTransform.getColumn(0, &sn);
   currTransform.getColumn(1, &sn2);
   mCross(sn, sn2, &r);
   r.normalize();
   torque -= r * (mSteering.x * mDataBlock->steeringForce);

   currTransform.getColumn(0, &sn);
   currTransform.getColumn(2, &sn2);
   mCross(sn, sn2, &r);
   r.normalize();
   torque -= r * (mSteering.x * mDataBlock->rollForce);

   currTransform.getColumn(1, &sn);
   currTransform.getColumn(2, &sn2);
   mCross(sn, sn2, &r);
   r.normalize();
   torque -= r * (mSteering.y * mDataBlock->pitchForce);

   // Apply drag
   Point3F vDrag = mRigid.linVelocity;
   if (!mFloating) {
      vDrag.convolve(Point3F(1, 1, mDataBlock->vertFactor));
   } else {
      vDrag.convolve(Point3F(0.25, 0.25, mDataBlock->vertFactor));
   }
   force -= vDrag * mDataBlock->dragForce;

   force += mFloating ? thrustForce * mDataBlock->floatingThrustFactor : thrustForce;

   // Add in physical zone force
   force += mAppliedForce;

   // Container buoyancy & drag
   force  += Point3F(0, 0,-mBuoyancy * sHoverVehicleGravity * mRigid.mass * mGravityMod);
   force  -= mRigid.linVelocity * mDrag;
   torque -= mRigid.angMomentum * mDrag;

   mRigid.force  = force;
   mRigid.torque = torque;
}


#ifdef OT_RETAIL_X87_PHYSICS
//----------------------------------------------------------------------------
// HH: Added for Tribes 2 compatibility (troubleshooting build only).
// getBaseStabilizerLength as retail's x87 computes it (0x617470): the speed
// through a double, the ratio kept in extended precision.
F32 HoverVehicle::getBaseStabilizerLengthRetailX87() const
{
   using namespace retailX87;
   const HoverVehicleData* db = mDataBlock;
   const F32 base = db->stabLenMin;
   const F32 lengthDiff = F32(D(db->stabLenMax) - base);
   const F32 velLength = lengthViaDouble(mRigid.linVelocity);
   const F32 maxSpeed = db->maxThrustSpeed;
   const F32 minVel = velLength > maxSpeed ? maxSpeed : velLength;
   const D velRatio = (D(maxSpeed) - minVel) / maxSpeed;
   const F32 inc = F32((1.0 - velRatio) * lengthDiff);
   return F32(D(inc) + base);
}

//----------------------------------------------------------------------------
// HH: Added for Tribes 2 compatibility (troubleshooting build only).
// updateForces as retail's x87 computes it (0x617550): the same terms in the
// same order, with retail's float stores. Retail weighs nothing by a mass
// here; the body's mass is 1.
void HoverVehicle::updateForcesRetailX87()
{
   using namespace retailX87;
   const HoverVehicleData* db = mDataBlock;
   const D G = sHoverVehicleGravity;
   const F32 gravZ = F32(G * mGravityMod);

   MatrixF mat;
   rigidTransform(mRigid, &mat);
   const F32* M = mat;
   const Point3F& v = mRigid.linVelocity;
   const Point3F& am = mRigid.angMomentum;
   mRigid.atRest = false;

   // Thrust (0x617592): Torque's sum of four vectors, as the compiler kept it.
   const D strafe = db->strafeThrustForce;
   mThrustLevel = F32(D(mReverseThrust) * db->reverseThrustForce +
                      D(mForwardThrust) * db->mainThrustForce +
                      D(mLeftThrust) * strafe + D(mRightThrust) * strafe);
   const D right = D(mRightThrust) * strafe;
   const D left = D(mLeftThrust) * strafe;
   const D rev = D(mReverseThrust) * db->reverseThrustForce;
   const D fwd = D(mForwardThrust) * db->mainThrustForce;
   const F32 xLeft = F32(D(-1.0f) * left);
   const F32 xRev = F32(D(0.0f) * rev);
   const F32 xFwd = F32(D(0.0f) * fwd);
   Point3F thrustForce(F32(D(1.0f) * right + (D(xFwd) + xRev + xLeft)),
                       F32(D(-1.0f) * rev + D(1.0f) * fwd + D(0.0f) * left + D(0.0f) * right),
                       F32(D(xFwd) + xRev + D(0.0f) * left + D(0.0f) * right));
   mulV(mat, thrustForce, &thrustForce);
   if (mJetting)
      thrustForce.set(F32(D(thrustForce.x) * db->turboFactor),
                      F32(D(thrustForce.y) * db->turboFactor),
                      F32(D(thrustForce.z) * db->turboFactor));

   // Stabilisers (0x6177a1): both on the box's left edge, unless
   // $HoverVehicle::retailStabilizers is false.
   const F32 baseStabLen = getBaseStabilizerLengthRetailX87();
   Point3F stabExtend(0.0f, 0.0f, -baseStabLen);
   mulV(mat, stabExtend, &stabExtend);

   const F32 stabOtherX = smRetailStabilizers ? mObjBox.minExtents.x : mObjBox.maxExtents.x;
   const F32 xs = F32((D(mObjBox.minExtents.x) + stabOtherX) * 0.5);
   const F32 zc = F32((D(mObjBox.minExtents.z) + mObjBox.maxExtents.z) * 0.5);
   StabPoint stabPoints[2];
   stabPoints[0].osPoint.set(xs, mObjBox.maxExtents.y, zc);
   stabPoints[1].osPoint.set(xs, mObjBox.minExtents.y, zc);
   for (U32 i = 0; i < 2; i++)
   {
      mulP(mat, stabPoints[i].osPoint, &stabPoints[i].wsPoint);
      stabPoints[i].wsExtension = stabExtend;
      stabPoints[i].extension = baseStabLen;
      stabPoints[i].wsVelocity = v;
   }

   mFloating = true;
   bool reallyFloating = true;
   F32 compression[2] = { 0.0f, 0.0f };
   F32 normalMod[2] = { 0.0f, 0.0f };
   bool normalSet[2] = { false, false };
   Point3F normal[2];
   for (U32 j = 0; j < 2; j++)
   {
      const StabPoint& sp = stabPoints[j];
      const Point3F end(F32(D(sp.wsExtension.x) * 2.0f + sp.wsPoint.x),
                        F32(D(sp.wsExtension.y) * 2.0f + sp.wsPoint.y),
                        F32(D(sp.wsExtension.z) * 2.0f + sp.wsPoint.z));
      RayInfo rinfo;
      if (getContainer()->castRay(sp.wsPoint, end,
                                  TerrainObjectType | InteriorObjectType | WaterObjectType, &rinfo))
      {
         reallyFloating = false;
         if (rinfo.t <= 0.5)
            compression[j] = F32(D(baseStabLen) * (1.0 - D(rinfo.t) * 2.0));
         normalSet[j] = true;
         normalMod[j] = rinfo.t < 0.5 ? 1.0f : F32(1.0 - (D(rinfo.t) - 0.5) * 2.0);
         normal[j] = rinfo.normal;
      }
      if (pointInWater(stabPoints[j].wsPoint))
         compression[j] = baseStabLen;
   }

   // Springs and damping (0x617da0).
   F32 fx = 0.0f, fy = 0.0f, fz = 0.0f;
   for (U32 j = 0; j < 2; j++)
   {
      const F32 comp = compression[j];
      if (comp == 0.0f)
         continue;
      mFloating = false;
      const StabPoint& sp = stabPoints[j];
      Point3F s(-sp.wsExtension.x, -sp.wsExtension.y, -sp.wsExtension.z);
      pointNormalize(s);
      const D k = D(db->stabSpringConstant) * comp;
      s.set(F32(D(s.x) * k), F32(D(s.y) * k), F32(D(s.z) * k));
      Point3F d(-sp.wsExtension.x, -sp.wsExtension.y, -sp.wsExtension.z);
      pointNormalize(d);
      D dot = D(d.y) * sp.wsVelocity.y + D(d.x) * sp.wsVelocity.x + D(d.z) * sp.wsVelocity.z;
      if (dot > D(0.7f))
         dot = D(0.7f);
      const D kd = -dot * db->stabDampingConstant;
      d.set(F32(D(d.x) * kd), F32(D(d.y) * kd), F32(D(d.z) * kd));
      fx = F32(D(s.x) + d.x + fx);
      fy = F32(D(s.y) + d.y + fy);
      fz = F32(D(s.z) + d.z + fz);
   }

   // Gravity (0x617f4e).
   if (!reallyFloating)
   {
      fx = F32(D(fx) + 0.0f);
      fy = F32(D(fy) + 0.0f);
      fz = F32(D(fz) + gravZ);
   }
   else
   {
      const D gm = db->floatingGravMag;
      const D zero = D(0.0f) * gm;
      fx = F32(D(fx) + zero);
      fy = F32(D(fy) + zero);
      fz = F32(D(gravZ) * gm + fz);
   }

   // Braking (0x617fe0).
   const F32 speed = lengthViaDouble(v);
   if (mThrottle == 0.0f && mLeftThrust == 0.0f && mRightThrust == 0.0f &&
       speed != 0.0f && speed < db->brakingActivationSpeed)
   {
      Point3F dir = v;
      pointNormalize(dir);
      const D bf = db->brakingForce;
      fx = F32(-D(dir.x) * bf + fx);
      fy = F32(-D(dir.y) * bf + fy);
      fz = F32(-D(dir.z) * bf + fz);
   }

   // Gyro drag (0x61818a).
   const D gd = db->gyroDrag;
   F32 tx = F32(-D(am.x) * gd), ty = F32(-D(am.y) * gd), tz = F32(-D(am.z) * gd);

   // Move to the ground's normal (0x6181ca).
   const Point3F sn(M[2], M[6], M[10]);
   if (normalSet[0] && normalSet[1])
   {
      const Point3F& n0 = normal[0];
      const Point3F& n1 = normal[1];
      const F32 dot = F32(D(n0.y) * n1.y + D(n0.x) * n1.x + D(n0.z) * n1.z);
      if (dot > 0.999)
      {
         const D ex = D(sn.x) - n0.x, ey = D(sn.y) - n0.y, ez = D(sn.z) - n0.z;
         if (ey * ey + ex * ex + ez * ez > 0.00001)
         {
            const Point3F r(F32(D(sn.y) * n0.z - D(sn.z) * n0.y),
                            F32(D(sn.z) * n0.x - D(sn.x) * n0.z),
                            F32(D(sn.x) * n0.y - D(sn.y) * n0.x));
            const D nf = db->normalForce;
            tx = F32(D(r.x) * nf * normalMod[0] + tx);
            ty = F32(D(r.y) * nf * normalMod[0] + ty);
            tz = F32(D(r.z) * nf * normalMod[0] + tz);
         }
      }
      else
      {
         Point3F rotAxis(F32(D(n0.y) * n1.z - D(n0.z) * n1.y),
                         F32(D(n0.z) * n1.x - D(n0.x) * n1.z),
                         F32(D(n0.x) * n1.y - D(n0.y) * n1.x));
         pointNormalize(rotAxis);
         const F32 angle0 = F32(x87Pi() * D(0.5f) - x87Patan(dot, std::sqrt(1.0L - D(dot) * dot)));
         const F32 modSum = F32(D(normalMod[0]) + normalMod[1]);
         const F32 angle = F32(D(normalMod[0]) / modSum * angle0);
         QuatF q;
         quatFromAngAxis(rotAxis, angle, q);
         MatrixF tempMat(true);
         quatSetMatrix(q, &tempMat);
         const F32* Q = tempMat;
         const D nnx = D(Q[1]) * n1.y + D(Q[0]) * n1.x + D(Q[2]) * n1.z;
         const D nny = D(Q[5]) * n1.y + D(Q[4]) * n1.x + D(Q[6]) * n1.z;
         const D nnz = D(Q[9]) * n1.y + D(Q[8]) * n1.x + D(Q[10]) * n1.z;
         const D ex = sn.x - nnx, ey = sn.y - nny, ez = sn.z - nnz;
         if (ey * ey + ex * ex + ez * ez > 0.00001)
         {
            const Point3F r(F32(sn.y * nnz - sn.z * nny),
                            F32(sn.z * nnx - sn.x * nnz),
                            F32(sn.x * nny - sn.y * nnx));
            const F32 k = F32(D(modSum) * 0.5 * db->normalForce);
            tx = F32(D(r.x) * k + tx);
            ty = F32(D(r.y) * k + ty);
            tz = F32(D(r.z) * k + tz);
         }
      }
   }
   else if (normalSet[0] || normalSet[1])
   {
      const Point3F& n = normalSet[0] ? normal[0] : normal[1];
      const F32 mod = normalSet[0] ? normalMod[0] : normalMod[1];
      const D ex = D(sn.x) - n.x, ez = D(sn.z) - n.z;
      const F32 ey = F32(D(sn.y) - n.y);
      if (D(ey) * ey + ex * ex + ez * ez > 0.00001)
      {
         const Point3F r(F32(D(sn.y) * n.z - D(sn.z) * n.y),
                         F32(D(sn.z) * n.x - D(sn.x) * n.z),
                         F32(D(sn.x) * n.y - D(sn.y) * n.x));
         const D nf = db->normalForce;
         tx = F32(D(r.x) * nf * mod + tx);
         ty = F32(D(r.y) * nf * mod + ty);
         tz = F32(D(r.z) * nf * mod + tz);
      }
   }
   else
   {
      const D ex = D(sn.x) - 0.0f, ey = D(sn.y) - 0.0f, ez = D(sn.z) - 1.0f;
      if (ey * ey + ex * ex + ez * ez > 0.00001)
      {
         const Point3F r(F32(D(sn.y) * 1.0f - D(sn.z) * 0.0f),
                         F32(D(sn.z) * 0.0f - D(sn.x) * 1.0f),
                         F32(D(sn.x) * 0.0f - D(sn.y) * 0.0f));
         const D rf = db->restorativeForce;
         tx = F32(D(r.x) * rf + tx);
         ty = F32(D(r.y) * rf + ty);
         tz = F32(D(r.z) * rf + tz);
      }
   }

   // Steering, roll and pitch (0x61882f): each about a normalised cross of
   // two of the matrix's columns.
   Point3F r(F32(D(M[4]) * M[9] - D(M[8]) * M[5]),
             F32(D(M[8]) * M[1] - D(M[0]) * M[9]),
             F32(D(M[0]) * M[5] - D(M[4]) * M[1]));
   pointNormalize(r);
   D k = D(mSteering.x) * db->steeringForce;
   tx = F32(D(tx) - D(r.x) * k);
   ty = F32(D(ty) - D(r.y) * k);
   tz = F32(D(tz) - D(r.z) * k);

   r.set(F32(D(M[4]) * M[10] - D(M[8]) * M[6]),
         F32(D(M[8]) * M[2] - D(M[0]) * M[10]),
         F32(D(M[0]) * M[6] - D(M[4]) * M[2]));
   pointNormalize(r);
   k = D(mSteering.x) * db->rollForce;
   tx = F32(D(tx) - D(r.x) * k);
   ty = F32(D(ty) - D(r.y) * k);
   tz = F32(D(tz) - D(r.z) * k);

   r.set(F32(D(M[5]) * M[10] - D(M[9]) * M[6]),
         F32(D(M[9]) * M[2] - D(M[1]) * M[10]),
         F32(D(M[1]) * M[6] - D(M[5]) * M[2]));
   pointNormalize(r);
   k = D(mSteering.y) * db->pitchForce;
   tx = F32(D(tx) - D(r.x) * k);
   ty = F32(D(ty) - D(r.y) * k);
   tz = F32(D(tz) - D(r.z) * k);

   // Drag (0x618a9d).
   const F32 horiz = mFloating ? 0.25f : 1.0f;
   const D dvx = D(v.x) * horiz, dvy = D(v.y) * horiz, dvz = D(v.z) * db->vertFactor;
   const D dragForce = db->dragForce;
   fx = F32(D(fx) - dvx * dragForce);
   fy = F32(D(fy) - dvy * dragForce);
   fz = F32(D(fz) - dvz * dragForce);

   // Thrust, physical zones, buoyancy and container drag (0x618b1f).
   if (mFloating)
   {
      const D ft = db->floatingThrustFactor;
      thrustForce.set(F32(D(thrustForce.x) * ft), F32(D(thrustForce.y) * ft),
                      F32(D(thrustForce.z) * ft));
   }
   fx = F32(D(fx) + thrustForce.x);
   fy = F32(D(fy) + thrustForce.y);
   fz = F32(D(fz) + thrustForce.z);
   fx = F32(D(fx) + mAppliedForce.x);
   fy = F32(D(fy) + mAppliedForce.y);
   fz = F32(D(fz) + mAppliedForce.z);
   fx = F32(D(fx) + 0.0f);
   fy = F32(D(fy) + 0.0f);
   fz = F32(-D(mBuoyancy) * G * mGravityMod + fz);
   fx = F32(D(fx) - D(v.x) * mDrag);
   fy = F32(D(fy) - D(v.y) * mDrag);
   fz = F32(D(fz) - D(v.z) * mDrag);
   tx = F32(D(tx) - D(am.x) * mDrag);
   ty = F32(D(ty) - D(am.y) * mDrag);
   tz = F32(D(tz) - D(am.z) * mDrag);

   mRigid.force.set(fx, fy, fz);
   mRigid.torque.set(tx, ty, tz);
}
#endif


//--------------------------------------------------------------------------
U32 HoverVehicle::getCollisionMask()
{
   if (isServerObject())
      return sServerCollisionMask;
   else
      return sClientCollisionMask;
}

void HoverVehicle::updateDustTrail( F32 dt )
{
   // Check to see if we're moving.

   VectorF velocityVector = getVelocity();
   F32 velocity = velocityVector.len();

   if( velocity > 2.0 )
   {
      velocityVector.normalize();
      emitDust( mDustTrailEmitter, mDataBlock->triggerTrailHeight, mDataBlock->dustTrailOffset,
                ( U32 )( dt * 1000 * ( velocity / mDataBlock->dustTrailFreqMod ) ),
                velocityVector );
   }
}

void HoverVehicle::updateJet(F32 dt)
{
   if (mJetThread[BackActivate] == NULL)
      return;

   // Thrust Animation threads
   //  Back
   if (mJetSeq[BackActivate] >=0 ) {
      if (!mBackMaintainOn || mThrustDirection != ThrustForward) {
         if (mBackMaintainOn) {
            mShapeInstance->setPos(mJetThread[BackActivate], 1);
            mShapeInstance->destroyThread(mJetThread[BackMaintain]);
            mBackMaintainOn = false;
         }
         mShapeInstance->setTimeScale(mJetThread[BackActivate],
                                      (mThrustDirection == ThrustForward)? 1.0f : -1.0f);
         mShapeInstance->advanceTime(dt,mJetThread[BackActivate]);
      }
   }

   if (mJetSeq[BackMaintain] >= 0 && !mBackMaintainOn &&
       mShapeInstance->getPos(mJetThread[BackActivate]) >= 1.0f)
   {
      mShapeInstance->setPos(mJetThread[BackActivate], 0);
      mShapeInstance->setTimeScale(mJetThread[BackActivate], 0);
      mJetThread[BackMaintain] = mShapeInstance->addThread();
      mShapeInstance->setSequence(mJetThread[BackMaintain],mJetSeq[BackMaintain],0);
      mShapeInstance->setTimeScale(mJetThread[BackMaintain],1);
      mBackMaintainOn = true;
   }

   if(mBackMaintainOn)
      mShapeInstance->advanceTime(dt,mJetThread[BackMaintain]);

   // Jet particles
   for (S32 j = 0; j < NumThrustDirections; j++) {
      JetActivation& jet = sJetActivation[j];
      updateEmitter(mJetting && j == mThrustDirection,dt,mDataBlock->jetEmitter[jet.emitter],
                    jet.node,HoverVehicleData::MaxDirectionJets);
   }
}

void HoverVehicle::updateEmitter(bool active,F32 dt,ParticleEmitterData *emitter,S32 idx,S32 count)
{
   if (!emitter)
      return;
   for (S32 j = idx; j < idx + count; j++)
      if (active) {
         if (mDataBlock->jetNode[j] != -1) {
            if (!bool(mJetEmitter[j])) {
               mJetEmitter[j] = new ParticleEmitter;
               mJetEmitter[j]->onNewDataBlock( emitter, false );
               mJetEmitter[j]->registerObject();
            }
            MatrixF mat;
            Point3F pos,axis;
            mat.mul(getRenderTransform(),
                    mShapeInstance->mNodeTransforms[mDataBlock->jetNode[j]]);
            mat.getColumn(1,&axis);
            mat.getColumn(3,&pos);
            mJetEmitter[j]->emitParticles(pos,true,axis,getVelocity(),(U32)(dt * 1000.0f));
         }
      }
      else {
         for (S32 j = idx; j < idx + count; j++)
            if (bool(mJetEmitter[j])) {
               mJetEmitter[j]->deleteWhenEmpty();
               mJetEmitter[j] = 0;
            }
      }
}
