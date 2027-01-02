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
#include "T3D/vehicles/flyingVehicle.h"

#include "app/game.h"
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
#include "ts/tsShapeInstance.h"
#include "T3D/fx/particleEmitter.h"
#include "sfx/sfxSystem.h"
#include "sfx/sfxProfile.h"
#include "sfx/sfxSource.h"
#include "T3D/missionArea.h"
#include "T3D/gameBase/gravityT2.h"   // HH: Added for Tribes 2 compatibility.
#include "T3D/gameBase/t2Layout.h"    // HH: Added for Tribes 2 compatibility.
#include "T3D/vehicles/retailX87.h"     // HH: Added for Tribes 2 compatibility.

//----------------------------------------------------------------------------

// HH: Modified for Tribes 2 compatibility.
// Retail's mask (0x7a5b48) adds the force fields to Torque's.
const static U32 sCollisionMoveMask = ( TerrainObjectType        | InteriorObjectType   |
                                        WaterObjectType          | PlayerObjectType     |
                                        StaticShapeObjectType    | VehicleObjectType    |
                                        VehicleBlockerObjectType | ForceFieldObjectType );
static U32 sServerCollisionMask = sCollisionMoveMask; // ItemObjectType
static U32 sClientCollisionMask = sCollisionMoveMask;

// HH: Modified for Tribes 2 compatibility.
static F32 &sFlyingVehicleGravity = gWorldGravity;

//
const char* FlyingVehicle::sJetSequence[FlyingVehicle::JetAnimCount] =
{
   "activateBack",
   "maintainBack",
   "activateBot",
   "maintainBot",
};

const char* FlyingVehicleData::sJetNode[FlyingVehicleData::MaxJetNodes] =
{
   "JetNozzle0",  // Thrust Forward
   "JetNozzle1",
   "JetNozzleX",  // Thrust Backward
   "JetNozzleY",
   "JetNozzle2",  // Thrust Downward
   "JetNozzle3",
   "contrail0",   // Trail
   "contrail1",
   "contrail2",
   "contrail3",
};

// Convert thrust direction into nodes & emitters
FlyingVehicle::JetActivation FlyingVehicle::sJetActivation[NumThrustDirections] = {
   { FlyingVehicleData::ForwardJetNode, FlyingVehicleData::ForwardJetEmitter },
   { FlyingVehicleData::BackwardJetNode, FlyingVehicleData::BackwardJetEmitter },
   { FlyingVehicleData::DownwardJetNode, FlyingVehicleData::DownwardJetEmitter },
};


//----------------------------------------------------------------------------

IMPLEMENT_CO_DATABLOCK_V1(FlyingVehicleData);

ConsoleDocClass( FlyingVehicleData,
   "@brief Defines the properties of a FlyingVehicle.\n\n"
   "@ingroup Vehicles\n"
);

FlyingVehicleData::FlyingVehicleData()
{
   maneuveringForce = 0;
   horizontalSurfaceForce = 0;
   verticalSurfaceForce = 0;
   autoInputDamping = 1;
   steeringForce = 1;
   steeringRollForce = 1;
   rollForce = 1;
   autoAngularForce = 0;
   rotationalDrag = 0;
   autoLinearForce = 0;
   maxAutoSpeed = 0;
   hoverHeight = 2;
   createHoverHeight = 2;
   maxSteeringAngle = M_PI_F;
   minTrailSpeed = 1;
   maxSpeed = 100;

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

   vertThrustMultiple = 1.0;
   maxForwardSpeed = 20;            // HH: Added for Tribes 2 compatibility.
}

bool FlyingVehicleData::preload(bool server, String &errorStr)
{
   if (!Parent::preload(server, errorStr))
      return false;

   TSShapeInstance* si = new TSShapeInstance(mShape, false);

   // HH: Modified for Tribes 2 compatibility.
   // Retail (0x60f550) resolves these on server and client alike, and
   // silently.
   for (S32 i = 0; i < MaxSounds; i++)
      if (!sound[i] && soundID[i] != -1)
         Sim::findObject(soundID[i], sound[i]);

   for (S32 j = 0; j < MaxJetEmitters; j++)
      if (!jetEmitter[j] && jetEmitterID[j] != -1)
         Sim::findObject(jetEmitterID[j], jetEmitter[j]);

   // Extract collision planes from shape collision detail level
   if (collisionDetails[0] != -1)
   {
      MatrixF imat(1);
      PlaneExtractorPolyList polyList;
      polyList.mPlaneList = &rigidBody.mPlaneList;
      polyList.setTransform(&imat, Point3F(1,1,1));
      si->animate(collisionDetails[0]);
      si->buildPolyList(&polyList,collisionDetails[0]);
   }

   // Resolve jet nodes
   for (S32 j = 0; j < MaxJetNodes; j++)
      jetNode[j] = mShape->findNode(sJetNode[j]);

   //
   maxSpeed = maneuveringForce / minDrag;

   delete si;
   return true;
}

void FlyingVehicleData::initPersistFields()
{
   addField( "jetSound", TYPEID< SFXProfile >(), Offset(sound[JetSound], FlyingVehicleData),
      "Looping sound to play while the vehicle is jetting." );
   addField( "engineSound", TYPEID< SFXProfile >(), Offset(sound[EngineSound], FlyingVehicleData),
      "Looping engine sound." );

   addField( "maneuveringForce", TypeF32, Offset(maneuveringForce, FlyingVehicleData),
      "@brief Maximum X and Y (horizontal plane) maneuvering force.\n\n"
      "The actual force applied depends on the current thrust." );
   addField( "horizontalSurfaceForce", TypeF32, Offset(horizontalSurfaceForce, FlyingVehicleData),
      "@brief Damping force in the opposite direction to sideways velocity.\n\n"
      "Provides \"bite\" into the wind for climbing/diving and turning)." );
   addField( "verticalSurfaceForce", TypeF32, Offset(verticalSurfaceForce, FlyingVehicleData),
      "@brief Damping force in the opposite direction to vertical velocity.\n\n"
      "Controls side slip; lower numbers give more slide." );
   addField( "vertThrustMultiple", TypeF32, Offset(vertThrustMultiple, FlyingVehicleData),
      "Multiplier applied to the jetForce (defined in VehicleData) when thrusting vertically." );
   addField( "steeringForce", TypeF32, Offset(steeringForce, FlyingVehicleData),
      "@brief Maximum X and Z (sideways and vertical) steering force.\n\n"
      "The actual force applied depends on the current steering input." );
   addField( "steeringRollForce", TypeF32, Offset(steeringRollForce, FlyingVehicleData),
      "Roll force induced by sideways steering input value (controls how much "
      "the vehicle rolls when turning)." );
   addField( "rollForce", TypeF32, Offset(rollForce, FlyingVehicleData),
      "@brief Damping torque against rolling maneuvers (rotation about the y-axis), "
      "proportional to linear velocity.\n\n"
      "Acts to adjust roll to a stable position over time as the vehicle moves." );
   addField( "rotationalDrag", TypeF32, Offset(rotationalDrag, FlyingVehicleData),
      "Rotational drag factor (slows vehicle rotation speed in all axes)." );

   addField( "maxAutoSpeed", TypeF32, Offset(maxAutoSpeed, FlyingVehicleData),
      "Maximum speed for automatic vehicle control assistance - vehicles "
      "travelling at speeds above this value do not get control assitance." );
   addField( "autoInputDamping", TypeF32, Offset(autoInputDamping, FlyingVehicleData),
      "@brief Scale factor applied to steering input if speed is less than "
      "maxAutoSpeed to.improve handling at very low speeds.\n\n"
      "Smaller values make steering less sensitive." );
   addField( "autoLinearForce", TypeF32, Offset(autoLinearForce, FlyingVehicleData),
      "@brief Corrective force applied to slow the vehicle when moving at less than "
      "maxAutoSpeed.\n\n"
      "The force is inversely proportional to vehicle speed." );
   addField( "autoAngularForce", TypeF32, Offset(autoAngularForce, FlyingVehicleData),
      "@brief Corrective torque applied to level out the vehicle when moving at less "
      "than maxAutoSpeed.\n\n"
      "The torque is inversely proportional to vehicle speed." );

   addField( "hoverHeight", TypeF32, Offset(hoverHeight, FlyingVehicleData),
      "The vehicle's height off the ground when at rest." );
   addField( "createHoverHeight", TypeF32, Offset(createHoverHeight, FlyingVehicleData),
      "@brief The vehicle's height off the ground when useCreateHeight is active.\n\n"
      "This can help avoid problems with spawning the vehicle." );

   addField( "forwardJetEmitter",TYPEID< ParticleEmitterData >(), Offset(jetEmitter[ForwardJetEmitter], FlyingVehicleData),
      "@brief Emitter to generate particles for forward jet thrust.\n\n"
      "Forward jet thrust particles are emitted from model nodes JetNozzle0 "
      "and JetNozzle1." );
   addField( "backwardJetEmitter",TYPEID< ParticleEmitterData >(), Offset(jetEmitter[BackwardJetEmitter], FlyingVehicleData),
      "@brief Emitter to generate particles for backward jet thrust.\n\n"
      "Backward jet thrust particles are emitted from model nodes JetNozzleX "
      "and JetNozzleY." );
   addField( "downJetEmitter",TYPEID< ParticleEmitterData >(), Offset(jetEmitter[DownwardJetEmitter], FlyingVehicleData),
      "@brief Emitter to generate particles for downward jet thrust.\n\n"
      "Downward jet thrust particles are emitted from model nodes JetNozzle2 "
      "and JetNozzle3." );
   addField( "trailEmitter",TYPEID< ParticleEmitterData >(), Offset(jetEmitter[TrailEmitter], FlyingVehicleData),
      "Emitter to generate contrail particles from model nodes contrail0 - contrail3." );
   addField( "minTrailSpeed", TypeF32, Offset(minTrailSpeed, FlyingVehicleData),
      "Minimum speed at which to start generating contrail particles." );

   // HH: Added for Tribes 2 compatibility.
   addField( "maxForwardSpeed", TypeF32, Offset(maxForwardSpeed, FlyingVehicleData),
      "Speed below which jetting and thrust still push the vehicle forwards." );

   Parent::initPersistFields();
}

// HH: Added for Tribes 2 compatibility.
// The fields FlyingVehicleData::unpackData (0x60fc40) reads after
// VehicleData's. Retail keeps the sounds and emitters it had, which preload
// then leaves as they are.
bool FlyingVehicleData::unpackData(BitStream *stream, U32 classId)
{
   if (!Parent::unpackData(stream, classId))
      return false;

   F32 value;
   if (isUnpackedInPlace() ||
       !T2Layout::lastDataBlockField(T2Layout::T2DbManeuveringForce, &value))
      return true;

   static const struct { U32 field; F32 FlyingVehicleData::*member; } sFields[] =
   {
      { T2Layout::T2DbManeuveringForce,       &FlyingVehicleData::maneuveringForce       },
      { T2Layout::T2DbHorizontalSurfaceForce, &FlyingVehicleData::horizontalSurfaceForce },
      { T2Layout::T2DbVerticalSurfaceForce,   &FlyingVehicleData::verticalSurfaceForce   },
      { T2Layout::T2DbAutoInputDamping,       &FlyingVehicleData::autoInputDamping       },
      { T2Layout::T2DbSteeringForce,          &FlyingVehicleData::steeringForce          },
      { T2Layout::T2DbSteeringRollForce,      &FlyingVehicleData::steeringRollForce      },
      { T2Layout::T2DbRollForce,              &FlyingVehicleData::rollForce              },
      { T2Layout::T2DbAutoAngularForce,       &FlyingVehicleData::autoAngularForce       },
      { T2Layout::T2DbRotationalDrag,         &FlyingVehicleData::rotationalDrag         },
      { T2Layout::T2DbAutoLinearForce,        &FlyingVehicleData::autoLinearForce        },
      { T2Layout::T2DbMaxAutoSpeed,           &FlyingVehicleData::maxAutoSpeed           },
      { T2Layout::T2DbHoverHeight,            &FlyingVehicleData::hoverHeight            },
      { T2Layout::T2DbCreateHoverHeight,      &FlyingVehicleData::createHoverHeight      },
      { T2Layout::T2DbMinTrailSpeed,          &FlyingVehicleData::minTrailSpeed          },
      { T2Layout::T2DbVertThrustMultiple,     &FlyingVehicleData::vertThrustMultiple     },
      { T2Layout::T2DbMaxForwardSpeed,        &FlyingVehicleData::maxForwardSpeed        },
   };

   for (U32 i = 0; i < sizeof(sFields) / sizeof(sFields[0]); i++)
      T2Layout::lastDataBlockField(sFields[i].field, &(this->*sFields[i].member));

   for (U32 i = 0; i < MaxSounds; i++)
      soundID[i] = sentDataBlockId(T2Layout::T2DbVehicleSound + i);
   for (U32 i = 0; i < MaxJetEmitters; i++)
      jetEmitterID[i] = sentDataBlockId(T2Layout::T2DbVehicleJetEmitter + i);

   return true;
}

// HH: Added for Tribes 2 compatibility. The fields FlyingVehicleData::unpackData
// reads after VehicleData's, which a client cannot fly without: its hover and
// thrust forces are divided by some of them.
void FlyingVehicleData::publishT2Data()
{
   Parent::publishT2Data();

   static const struct { U32 field; F32 FlyingVehicleData::*member; } sFields[] =
   {
      { T2Layout::T2DbManeuveringForce,       &FlyingVehicleData::maneuveringForce       },
      { T2Layout::T2DbHorizontalSurfaceForce, &FlyingVehicleData::horizontalSurfaceForce },
      { T2Layout::T2DbVerticalSurfaceForce,   &FlyingVehicleData::verticalSurfaceForce   },
      { T2Layout::T2DbAutoInputDamping,       &FlyingVehicleData::autoInputDamping       },
      { T2Layout::T2DbSteeringForce,          &FlyingVehicleData::steeringForce          },
      { T2Layout::T2DbSteeringRollForce,      &FlyingVehicleData::steeringRollForce      },
      { T2Layout::T2DbRollForce,              &FlyingVehicleData::rollForce              },
      { T2Layout::T2DbAutoAngularForce,       &FlyingVehicleData::autoAngularForce       },
      { T2Layout::T2DbRotationalDrag,         &FlyingVehicleData::rotationalDrag         },
      { T2Layout::T2DbAutoLinearForce,        &FlyingVehicleData::autoLinearForce        },
      { T2Layout::T2DbMaxAutoSpeed,           &FlyingVehicleData::maxAutoSpeed           },
      { T2Layout::T2DbHoverHeight,            &FlyingVehicleData::hoverHeight            },
      { T2Layout::T2DbCreateHoverHeight,      &FlyingVehicleData::createHoverHeight      },
      { T2Layout::T2DbMinTrailSpeed,          &FlyingVehicleData::minTrailSpeed          },
      { T2Layout::T2DbVertThrustMultiple,     &FlyingVehicleData::vertThrustMultiple     },
      { T2Layout::T2DbMaxForwardSpeed,        &FlyingVehicleData::maxForwardSpeed        },
   };

   for (U32 i = 0; i < sizeof(sFields) / sizeof(sFields[0]); i++)
      T2Layout::publishDataBlockWhole(sFields[i].field, this->*sFields[i].member);

   for (U32 i = 0; i < MaxSounds; i++)
      publishDataBlockId(T2Layout::T2DbVehicleSound + i, sound[i], soundID[i]);
   for (U32 i = 0; i < MaxJetEmitters; i++)
      publishDataBlockId(T2Layout::T2DbVehicleJetEmitter + i, jetEmitter[i],
                         jetEmitterID[i]);
}




//----------------------------------------------------------------------------

IMPLEMENT_CO_NETOBJECT_V1(FlyingVehicle);

ConsoleDocClass( FlyingVehicle,
   "@brief A flying vehicle.\n\n"
   "@ingroup Vehicles\n"
);

FlyingVehicle::FlyingVehicle()
{
   mSteering.set(0,0);
   mThrottle = 0;
   mJetting = false;

   mJetSound = 0;
   mEngineSound = 0;

   mBackMaintainOn = false;
   mBottomMaintainOn = false;
   createHeightOn = false;

   for (S32 i = 0; i < JetAnimCount; i++)
      mJetThread[i] = 0;
}

FlyingVehicle::~FlyingVehicle()
{
}


//----------------------------------------------------------------------------

bool FlyingVehicle::onAdd()
{
   if(!Parent::onAdd())
      return false;

   addToScene();

   if (isServerObject())
      scriptOnAdd();
   return true;
}

bool FlyingVehicle::onNewDataBlock(GameBaseData* dptr, bool reload)
{
   mDataBlock = dynamic_cast<FlyingVehicleData*>(dptr);
   if (!mDataBlock || !Parent::onNewDataBlock(dptr,reload))
      return false;

   // Sounds
   if ( isGhost() ) 
   {
      // Create the sounds ahead of time.  This reduces runtime
      // costs and makes the system easier to understand.

      SFX_DELETE( mJetSound );
      SFX_DELETE( mEngineSound );

      if ( mDataBlock->sound[FlyingVehicleData::EngineSound] )
         mEngineSound = SFX->createSource( mDataBlock->sound[FlyingVehicleData::EngineSound], &getTransform() );

      if ( mDataBlock->sound[FlyingVehicleData::JetSound] )
         mJetSound = SFX->createSource( mDataBlock->sound[FlyingVehicleData::JetSound], &getTransform() );
   }

   // Jet Sequences
   for (S32 i = 0; i < JetAnimCount; i++) {
      TSShape const* shape = mShapeInstance->getShape();
      mJetSeq[i] = shape->findSequence(sJetSequence[i]);
      if (mJetSeq[i] != -1) {
         if (i == BackActivate || i == BottomActivate) {
            mJetThread[i] = mShapeInstance->addThread();
            mShapeInstance->setSequence(mJetThread[i],mJetSeq[i],0);
            mShapeInstance->setTimeScale(mJetThread[i],0);
         }
      }
      else
         mJetThread[i] = 0;
   }

   scriptOnNewDataBlock();
   return true;
}

void FlyingVehicle::onRemove()
{
   SFX_DELETE( mJetSound );
   SFX_DELETE( mEngineSound );

   scriptOnRemove();
   removeFromScene();
   Parent::onRemove();
}


//----------------------------------------------------------------------------

void FlyingVehicle::advanceTime(F32 dt)
{
   Parent::advanceTime(dt);

   updateEngineSound(1);
   updateJet(dt);
}


//----------------------------------------------------------------------------

void FlyingVehicle::updateMove(const Move* move)
{
   PROFILE_SCOPE( FlyingVehicle_UpdateMove );

   Parent::updateMove(move);

   if (move == &NullMove)
      mSteering.set(0,0);

#ifdef OT_RETAIL_X87_PHYSICS
   F32 speed = retailX87::length(mRigid.linVelocity);
#else
   F32 speed = mRigid.linVelocity.len();
#endif
   if (speed < mDataBlock->maxAutoSpeed)
      mSteering *= mDataBlock->autoInputDamping;

   // Check the mission area to get the factor for the flight ceiling
   MissionArea * obj = MissionArea::getServerObject();
   mCeilingFactor = 1.0f;
   if (obj != NULL)
   {
      F32 flightCeiling = obj->getFlightCeiling();
      F32 ceilingRange  = obj->getFlightCeilingRange();

      if (mRigid.linPosition.z > flightCeiling)
      {
         // Thrust starts to fade at the ceiling, and is 0 at ceil + range
         if (ceilingRange == 0)
         {
            mCeilingFactor = 0;
         }
         else
         {
            mCeilingFactor = 1.0f - ((mRigid.linPosition.z - flightCeiling) / (flightCeiling + ceilingRange));
            if (mCeilingFactor < 0.0f)
               mCeilingFactor = 0.0f;
         }
      }
   }

   mThrust.x = move->x;
   mThrust.y = move->y;

   // HH: Modified for Tribes 2 compatibility.
   // Above the ceiling retail (0x610410) keeps only forward thrust, and only
   // while the last tick's rotation has a non-negative x; otherwise the
   // thrust and the jet are cut.
   if (mCeilingFactor == 1.0f) {
      if (mThrust.y != 0.0f)
         if (mThrust.y > 0)
            mThrustDirection = ThrustForward;
         else
            mThrustDirection = ThrustBackward;
      else
         mThrustDirection = ThrustDown;
   }
   else if (mDelta.rot[1].x >= 0.0f && mThrust.y > 0.0f)
      mThrustDirection = ThrustForward;
   else {
      mThrust.set(0.0f, 0.0f);
      mJetting = false;
   }
}


//----------------------------------------------------------------------------

void FlyingVehicle::updateForces(F32 /*dt*/)
{
   PROFILE_SCOPE( FlyingVehicle_UpdateForces );

#ifdef OT_RETAIL_X87_PHYSICS
   updateForcesRetailX87();
   return;
#endif

   MatrixF currPosMat;
   mRigid.getTransform(&currPosMat);

   Point3F xv,yv,zv;
   currPosMat.getColumn(0,&xv);
   currPosMat.getColumn(1,&yv);
   currPosMat.getColumn(2,&zv);
   F32 speed = mRigid.linVelocity.len();

   // HH: Modified for Tribes 2 compatibility.
   // The body's mass is 1 (Vehicle::onAdd); retail weighs the vehicle by
   // ShapeBase's mass here (0x61056c) and divides the sum by it at the end.
   Point3F force  = Point3F(0, 0, sFlyingVehicleGravity * mMass * mGravityMod);
   Point3F torque = Point3F(0, 0, 0);

   // Drag at any speed
   force  -= mRigid.linVelocity * mDataBlock->minDrag;
   torque -= mRigid.angMomentum * mDataBlock->rotationalDrag;

   // Auto-stop at low speeds
   if (speed < mDataBlock->maxAutoSpeed) {
      F32 autoScale = 1 - speed / mDataBlock->maxAutoSpeed;

      // Gyroscope
      F32 gf = mDataBlock->autoAngularForce * autoScale;
      torque -= xv * gf * mDot(yv,Point3F(0,0,1));

      // Manuevering jets
      F32 sf = mDataBlock->autoLinearForce * autoScale;
      force -= yv * sf * mDot(yv, mRigid.linVelocity);
      force -= xv * sf * mDot(xv, mRigid.linVelocity);
   }

   // Hovering Jet
   F32 vf = -sFlyingVehicleGravity * mMass * mGravityMod;
   F32 h  = getHeight();
   if (h <= 1) {
      if (h > 0) {
         vf -= vf * h * 0.1;
      } else {
         vf += mDataBlock->jetForce * -h;
      }
   }
   force += zv * vf;

   // Damping "surfaces"
   // HH: Modified for Tribes 2 compatibility.
   // Tribes 2's surfaces bite with the square of the speed, as TGE's did:
   // without it a Shrike side-slips and sinks at speed as if they were not
   // there.
   force -= xv * speed * mDot(xv,mRigid.linVelocity) * mDataBlock->horizontalSurfaceForce;
   force -= zv * speed * mDot(zv,mRigid.linVelocity) * mDataBlock->verticalSurfaceForce;

   // Turbo Jet
   // HH: Modified for Tribes 2 compatibility.
   // At maxForwardSpeed the forward jet and the fore-and-aft thrust cut out,
   // which is what holds a Shrike to its top speed; the rest never do.
   const bool belowMaxForward = speed < mDataBlock->maxForwardSpeed;
   if (mJetting) {
      if (mThrustDirection == ThrustForward) {
         if (belowMaxForward)
            force += yv * mDataBlock->jetForce * mCeilingFactor;
      }
      else if (mThrustDirection == ThrustBackward)
         force -= yv * mDataBlock->jetForce * mCeilingFactor;
      else
         force += zv * mDataBlock->jetForce * mDataBlock->vertThrustMultiple * mCeilingFactor;
   }

   // Maneuvering jets
   if (belowMaxForward)
      force += yv * (mThrust.y * mDataBlock->maneuveringForce * mCeilingFactor);
   force += xv * (mThrust.x * mDataBlock->maneuveringForce * mCeilingFactor);

   // Steering
   Point2F steering;
   steering.x = mSteering.x / mDataBlock->maxSteeringAngle;
   steering.x *= mFabs(steering.x);
   steering.y = mSteering.y / mDataBlock->maxSteeringAngle;
   steering.y *= mFabs(steering.y);
   torque -= xv * steering.y * mDataBlock->steeringForce;
   torque -= zv * steering.x * mDataBlock->steeringForce;

   // Roll
   torque += yv * steering.x * mDataBlock->steeringRollForce;
   F32 ar = mDataBlock->autoAngularForce * mDot(xv,Point3F(0,0,1));
   ar -= mDataBlock->rollForce * mDot(xv, mRigid.linVelocity);
   torque += yv * ar;

   // Add in force from physical zones...
   force += mAppliedForce;

   // Container buoyancy & drag
   force -= Point3F(0, 0, 1) * (mBuoyancy * sFlyingVehicleGravity * mRigid.mass * mGravityMod);
   force -= mRigid.linVelocity * mDrag;

   // HH: Modified for Tribes 2 compatibility.
   // Retail divides both sums by ShapeBase's mass (0x610ca0), which is the
   // mass the unit-mass body does not carry.
   mRigid.force  = force * mOneOverMass;
   mRigid.torque = torque * mOneOverMass;
}



#ifdef OT_RETAIL_X87_PHYSICS
//----------------------------------------------------------------------------
// HH: Added for Tribes 2 compatibility (troubleshooting build only).
// updateForces as retail's x87 computes it (0x610490): the same terms in the
// same order, each sum a double, each accumulator a float. Retail also keeps
// two of its products as floats ([ebp-0xc0], [ebp-0xbc]) and the side-slip
// dot product ([ebp-0xa4]).
void FlyingVehicle::updateForcesRetailX87()
{
   using namespace retailX87;
   const FlyingVehicleData* db = mDataBlock;
   MatrixF mat;
   rigidTransform(mRigid, &mat);
   Point3F xv, yv, zv;
   mat.getColumn(0, &xv);
   mat.getColumn(1, &yv);
   mat.getColumn(2, &zv);
   const Point3F& v = mRigid.linVelocity;
   const F32 speed = length(v);
   const D G = sFlyingVehicleGravity;

   F32 fx = 0.0f, fy = 0.0f, fz = F32(G * mMass * mGravityMod);
   F32 tx = 0.0f, ty = 0.0f, tz = 0.0f;

   const D md = db->minDrag;
   fx = F32(fx - D(v.x) * md);
   fy = F32(fy - D(v.y) * md);
   fz = F32(fz - D(v.z) * md);
   const D rd = db->rotationalDrag;
   const Point3F& am = mRigid.angMomentum;
   tx = F32(tx - D(am.x) * rd);
   ty = F32(ty - D(am.y) * rd);
   tz = F32(tz - D(am.z) * rd);

   if (speed < db->maxAutoSpeed) {
      const D autoScale = 1.0 - D(speed) / db->maxAutoSpeed;
      const D gf = db->autoAngularForce * autoScale;
      const D up = D(yv.y) * 0.0 + D(yv.x) * 0.0 + D(yv.z) * 1.0;
      const F32 gx = F32(D(xv.x) * gf);
      tx = F32(tx - D(gx) * up);
      ty = F32(ty - D(xv.y) * gf * up);
      tz = F32(tz - D(xv.z) * gf * up);
      const D sf = db->autoLinearForce * autoScale;
      const D dy = D(yv.y) * v.y + D(yv.x) * v.x + D(yv.z) * v.z;
      fx = F32(fx - D(yv.x) * sf * dy);
      fy = F32(fy - D(yv.y) * sf * dy);
      fz = F32(fz - D(yv.z) * sf * dy);
      const D dx = D(xv.y) * v.y + D(xv.x) * v.x + D(xv.z) * v.z;
      fx = F32(fx - D(xv.x) * sf * dx);
      fy = F32(fy - D(xv.y) * sf * dx);
      fz = F32(fz - D(xv.z) * sf * dx);
   }

   F32 vf = F32(-G * mMass * mGravityMod);
   const F32 h = getHeight();
   if (h <= 1.0f) {
      if (h > 0.0f) {
         const F32 t = F32(D(vf) * h * 0.1);
         vf = F32(vf - D(t));
      }
      else
         vf = F32(-D(h) * db->jetForce + vf);
   }
   fx = F32(D(zv.x) * vf + fx);
   fy = F32(D(zv.y) * vf + fy);
   fz = F32(D(zv.z) * vf + fz);

   const F32 side = F32(D(xv.y) * v.y + D(xv.x) * v.x + D(xv.z) * v.z);
   const D hsf = db->horizontalSurfaceForce;
   fx = F32(fx - D(xv.x) * speed * side * hsf);
   fy = F32(fy - D(xv.y) * speed * side * hsf);
   fz = F32(fz - D(xv.z) * speed * side * hsf);
   const D vsf = db->verticalSurfaceForce;
   const D lift = D(zv.y) * v.y + D(zv.x) * v.x + D(zv.z) * v.z;
   fx = F32(fx - D(zv.x) * speed * lift * vsf);
   fy = F32(fy - D(zv.y) * speed * lift * vsf);
   fz = F32(fz - D(zv.z) * speed * lift * vsf);

   const D cf = mCeilingFactor;
   const D jf = db->jetForce;
   if (mJetting) {
      if (mThrustDirection == ThrustForward) {
         if (speed < db->maxForwardSpeed) {
            fx = F32(D(yv.x) * jf * cf + fx);
            fy = F32(D(yv.y) * jf * cf + fy);
            fz = F32(D(yv.z) * jf * cf + fz);
         }
      }
      else if (mThrustDirection == ThrustBackward) {
         fx = F32(fx - D(yv.x) * jf * cf);
         fy = F32(fy - D(yv.y) * jf * cf);
         fz = F32(fz - D(yv.z) * jf * cf);
      }
      else {
         const D vtm = db->vertThrustMultiple;
         fx = F32(D(zv.x) * jf * vtm * cf + fx);
         fy = F32(D(zv.y) * jf * vtm * cf + fy);
         fz = F32(D(zv.z) * jf * vtm * cf + fz);
      }
   }

   if (speed < db->maxForwardSpeed) {
      const D ty_ = D(mThrust.y) * db->maneuveringForce * cf;
      fx = F32(D(yv.x) * ty_ + fx);
      fy = F32(D(yv.y) * ty_ + fy);
      fz = F32(D(yv.z) * ty_ + fz);
   }
   const D tx_ = D(mThrust.x) * db->maneuveringForce * cf;
   fx = F32(D(xv.x) * tx_ + fx);
   fy = F32(D(xv.y) * tx_ + fy);
   fz = F32(D(xv.z) * tx_ + fz);

   D sx = D(mSteering.x) / db->maxSteeringAngle;
   sx *= F32(std::fabs(sx));
   D sy = D(mSteering.y) / db->maxSteeringAngle;
   sy *= F32(std::fabs(sy));
   const D stf = db->steeringForce;
   const F32 px = F32(D(xv.x) * sy);
   tx = F32(tx - D(px) * stf);
   ty = F32(ty - D(xv.y) * sy * stf);
   tz = F32(tz - D(xv.z) * sy * stf);
   tx = F32(tx - D(zv.x) * sx * stf);
   ty = F32(ty - D(zv.y) * sx * stf);
   tz = F32(tz - D(zv.z) * sx * stf);
   const D srf = db->steeringRollForce;
   tx = F32(D(yv.x) * sx * srf + tx);
   ty = F32(D(yv.y) * sx * srf + ty);
   tz = F32(D(yv.z) * sx * srf + tz);
   D ar = (D(xv.y) * 0.0 + D(xv.x) * 0.0 + D(xv.z) * 1.0) * db->autoAngularForce;
   ar -= D(db->rollForce) * side;
   tx = F32(D(yv.x) * ar + tx);
   ty = F32(D(yv.y) * ar + ty);
   tz = F32(D(yv.z) * ar + tz);

   fx = F32(D(fx) + mAppliedForce.x);
   fy = F32(D(fy) + mAppliedForce.y);
   fz = F32(D(fz) + mAppliedForce.z);

   const D b = D(mBuoyancy) * G * mGravityMod;
   fx = F32(fx - 0.0 * b);
   fy = F32(fy - 0.0 * b);
   fz = F32(fz - 1.0 * b);
   const D dr = mDrag;
   fx = F32(fx - D(v.x) * dr);
   fy = F32(fy - D(v.y) * dr);
   fz = F32(fz - D(v.z) * dr);

   mRigid.force.set(F32(D(fx) * mOneOverMass), F32(D(fy) * mOneOverMass), F32(D(fz) * mOneOverMass));
   mRigid.torque.set(F32(D(tx) * mOneOverMass), F32(D(ty) * mOneOverMass), F32(D(tz) * mOneOverMass));
}
#endif

//----------------------------------------------------------------------------

F32 FlyingVehicle::getHeight()
{
   Point3F sp,ep;
   RayInfo collision;
   F32 height = (createHeightOn) ? mDataBlock->createHoverHeight : mDataBlock->hoverHeight;
   F32 r = 10 + height;
   getTransform().getColumn(3, &sp);
   ep.x = sp.x;
   ep.y = sp.y;
   ep.z = sp.z - r;
   // HH: Modified for Tribes 2 compatibility.
   // Retail's (0x610d10) casts against every type of object.
   disableCollision();
   if( !mContainer->castRay(sp, ep, 0xffffffff, &collision) == true )
      collision.t = 1;
   enableCollision();
#ifdef OT_RETAIL_X87_PHYSICS
   return F32((retailX87::D(r) * collision.t - height) * retailX87::D(0.1f));
#endif
   return (r * collision.t - height) * 0.1f;
}


//----------------------------------------------------------------------------
U32 FlyingVehicle::getCollisionMask()
{
   if (isServerObject())
      return sServerCollisionMask;
   else
      return sClientCollisionMask;
}

//----------------------------------------------------------------------------

void FlyingVehicle::updateEngineSound(F32 level)
{
   if ( !mEngineSound )
      return;

   if ( !mEngineSound->isPlaying() )
      mEngineSound->play();

   mEngineSound->setTransform( getTransform() );
   mEngineSound->setVelocity( getVelocity() );

   mEngineSound->setPitch( level );
}

void FlyingVehicle::updateJet(F32 dt)
{
   // Thrust Animation threads
   //  Back
   if (mJetSeq[BackActivate] >=0 ) {
      if(!mBackMaintainOn || mThrustDirection != ThrustForward) {
         if(mBackMaintainOn) {
            mShapeInstance->setPos(mJetThread[BackActivate], 1);
            mShapeInstance->destroyThread(mJetThread[BackMaintain]);
            mBackMaintainOn = false;
         }
         mShapeInstance->setTimeScale(mJetThread[BackActivate],
            (mThrustDirection == ThrustForward)? 1.0f : -1.0f);
         mShapeInstance->advanceTime(dt,mJetThread[BackActivate]);
      }
      if(mJetSeq[BackMaintain] >= 0 && !mBackMaintainOn &&
            mShapeInstance->getPos(mJetThread[BackActivate]) >= 1.0) {
         mShapeInstance->setPos(mJetThread[BackActivate], 0);
         mShapeInstance->setTimeScale(mJetThread[BackActivate], 0);
         mJetThread[BackMaintain] = mShapeInstance->addThread();
         mShapeInstance->setSequence(mJetThread[BackMaintain],mJetSeq[BackMaintain],0);
         mShapeInstance->setTimeScale(mJetThread[BackMaintain],1);
         mBackMaintainOn = true;
      }
      if(mBackMaintainOn)
         mShapeInstance->advanceTime(dt,mJetThread[BackMaintain]);
   }

   // Thrust Animation threads
   //   Bottom
   if (mJetSeq[BottomActivate] >=0 ) {
      if(!mBottomMaintainOn || mThrustDirection != ThrustDown || !mJetting) {
         if(mBottomMaintainOn) {
            mShapeInstance->setPos(mJetThread[BottomActivate], 1);
            mShapeInstance->destroyThread(mJetThread[BottomMaintain]);
            mBottomMaintainOn = false;
         }
         mShapeInstance->setTimeScale(mJetThread[BottomActivate],
            (mThrustDirection == ThrustDown && mJetting)? 1.0f : -1.0f);
         mShapeInstance->advanceTime(dt,mJetThread[BottomActivate]);
      }
      if(mJetSeq[BottomMaintain] >= 0 && !mBottomMaintainOn &&
            mShapeInstance->getPos(mJetThread[BottomActivate]) >= 1.0) {
         mShapeInstance->setPos(mJetThread[BottomActivate], 0);
         mShapeInstance->setTimeScale(mJetThread[BottomActivate], 0);
         mJetThread[BottomMaintain] = mShapeInstance->addThread();
         mShapeInstance->setSequence(mJetThread[BottomMaintain],mJetSeq[BottomMaintain],0);
         mShapeInstance->setTimeScale(mJetThread[BottomMaintain],1);
         mBottomMaintainOn = true;
      }
      if(mBottomMaintainOn)
         mShapeInstance->advanceTime(dt,mJetThread[BottomMaintain]);
   }

   // Jet particles
   for (S32 j = 0; j < NumThrustDirections; j++) {
      JetActivation& jet = sJetActivation[j];
      updateEmitter(mJetting && j == mThrustDirection,dt,mDataBlock->jetEmitter[jet.emitter],
                    jet.node,FlyingVehicleData::MaxDirectionJets);
   }

   // Trail jets
   Point3F yv;
   mObjToWorld.getColumn(1,&yv);
   F32 speed = mFabs(mDot(yv,mRigid.linVelocity));
   F32 trail = 0;
   if (speed > mDataBlock->minTrailSpeed) {
      trail = dt;
      if (speed < mDataBlock->maxSpeed)
         trail *= (speed - mDataBlock->minTrailSpeed) / mDataBlock->maxSpeed;
   }
   updateEmitter(trail,trail,mDataBlock->jetEmitter[FlyingVehicleData::TrailEmitter],
                 FlyingVehicleData::TrailNode,FlyingVehicleData::MaxTrails);

   // Allocate/Deallocate voice on demand.
   if ( !mJetSound )
      return;

   if ( !mJetting ) 
      mJetSound->stop();
   else 
   {
      if ( !mJetSound->isPlaying() )
         mJetSound->play();

      mJetSound->setTransform( getTransform() );
      mJetSound->setVelocity( getVelocity() );
   }
}

//----------------------------------------------------------------------------

void FlyingVehicle::updateEmitter(bool active,F32 dt,ParticleEmitterData *emitter,S32 idx,S32 count)
{
   if (!emitter)
      return;
   for (S32 j = idx; j < idx + count; j++)
      if (active) {
         if (mDataBlock->jetNode[j] != -1) {
            if (!bool(mJetEmitter[j])) {
               mJetEmitter[j] = new ParticleEmitter;
               mJetEmitter[j]->onNewDataBlock(emitter,false);
               mJetEmitter[j]->registerObject();
            }
            MatrixF mat;
            Point3F pos,axis;
            mat.mul(getRenderTransform(),
                    mShapeInstance->mNodeTransforms[mDataBlock->jetNode[j]]);
            mat.getColumn(1,&axis);
            mat.getColumn(3,&pos);
            mJetEmitter[j]->emitParticles(pos,true,axis,getVelocity(),(U32)(dt * 1000));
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


//----------------------------------------------------------------------------

void FlyingVehicle::writePacketData(GameConnection *connection, BitStream *stream)
{
   Parent::writePacketData(connection, stream);
}

void FlyingVehicle::readPacketData(GameConnection *connection, BitStream *stream)
{
   Parent::readPacketData(connection, stream);

   setPosition(mRigid.linPosition,mRigid.angPosition);
   mDelta.pos = mRigid.linPosition;
   mDelta.rot[1] = mRigid.angPosition;
}

// HH: Added for Tribes 2 compatibility.
// FlyingVehicle::unpackUpdate (0x6116a0) sends the client that flies it
// neither of these.
void FlyingVehicle::onT2BodyRead(const T2Layout::Body &body)
{
   Parent::onT2BodyRead(body);

   if (body.vehicle.hasCreateHeight)
      createHeightOn = body.vehicle.createHeightOn;
   if (body.vehicle.hasThrust)
      mThrustDirection = ThrustDirection(body.vehicle.thrust);
}

// HH: Added for Tribes 2 compatibility. A flyer's tail carries its create-
// height flag ahead of the thrust, and both go out in every body.
void FlyingVehicle::getT2Body(T2Layout::Body *body, bool isInitial, U32 mask,
                              NetConnection *conn) const
{
   Parent::getT2Body(body, isInitial, mask, conn);

   body->vehicle.hasCreateHeight = true;
   body->vehicle.createHeightOn = createHeightOn;
   body->vehicle.hasThrust = true;
   body->vehicle.thrust = U32(mThrustDirection);
}



void FlyingVehicle::initPersistFields()
{
   Parent::initPersistFields();
}

DefineEngineMethod( FlyingVehicle, useCreateHeight, void, ( bool enabled ),,
   "@brief Set whether the vehicle should temporarily use the createHoverHeight "
   "specified in the datablock.\n\nThis can help avoid problems with spawning.\n"
   "@param enabled true to use the datablock createHoverHeight, false otherwise\n" )
{
   object->useCreateHeight( enabled );
}

void FlyingVehicle::useCreateHeight(bool val)
{
   createHeightOn = val;
   setMaskBits(HoverHeight);
}
