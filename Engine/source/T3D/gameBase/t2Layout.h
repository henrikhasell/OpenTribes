// HH: Added for Tribes 2 compatibility.
#ifndef _T2LAYOUT_H_
#define _T2LAYOUT_H_

#ifndef _COLOR_H_
#include "core/color.h"
#endif

#ifndef _PLATFORM_H_
#include "platform/platform.h"
#endif

#ifndef _TORQUE_STRING_H_
#include "core/util/str.h"
#endif

#ifndef _MPOINT3_H_
#include "math/mPoint3.h"
#endif

#ifndef _MMATRIX_H_
#include "math/mMatrix.h"
#endif

class BitStream;

namespace T2Layout
{
   /// Eight image slots, of which item.cs fills four: weapon, auxiliary,
   /// backpack and flag.
   enum { MaxImages = 8 };

   enum { MaxThreads = 4 };

   /// ShapeBase's playAudio slots.
   enum { MaxSounds = 4 };

   /// The most wheels WheeledVehicleData's preload looks for (0x611f42).
   enum { MaxWheels = 8 };

   struct Body
   {
      bool    hasDataBlock;         ///< the object's own datablock came with
      U32     dataBlockId;          ///< the body, as GameBase sends it
      bool    hasPosition;
      Point3F position;
      bool    hasYaw;
      F32     yaw;                  ///< radians
      bool    hasHead;
      Point2F head;                 ///< a player's head pitch and yaw, each
                                    ///< -1..1 of its datablock's maxLookAngle
      bool    hasRotation;
      MatrixF rotation;             ///< the whole orientation, where the body
      bool    hasScale;
      Point3F scale;
      bool    hasVelocity;
      Point3F velocity;             ///< metres a second, world space
      bool    hasDirection;
      Point3F direction;
      bool    flightWords;          ///< a flying body's point, velocity and
                                    ///< explosion go out as the words its
                                    ///< layout names, and its gates follow
                                    ///< which of those the body carries
      bool    hasImpactNormal;
      Point3F impactNormal;
      bool    zapHit;               ///< the lance reached something; a dry
                                    ///  fire sends its ends with this clear
      bool    hasZap;               ///< a shock lance's two ends followed
      Point3F zapStart;             ///< world space, the muzzle end
      Point3F zapEnd;               ///< world space, what it reached
      bool    hasDamage;
      F32     damage;               ///< share of the object's maxDamage
      bool    hasDamageState;
      U32     damageState;
      bool    blowApart;
      bool    hasDamageDir;
      Point3F damageDir;
      bool    hasShield;            ///< the shield turned a hit away
      Point3F shieldNormal;
      F32     shieldEnergy;         ///< share of maxEnergy left, 0 to 1
      bool    hasExplodePoint;
      Point3F explodePoint;
      bool    hasCurrTick;
      U32     currTick;
      bool    hasSourceObject;
      U32     sourceObject;
      U32     sourceSlot;
      bool    hasBeamTarget;        ///< a beam named what it has hold of
      U32     beamTarget;           ///< that object's ghost index
      bool    hasVehicleObject;
      U32     vehicleObject;
      bool    hasStationObject;     ///< a station effect named its station
      U32     stationObject;        ///< the station's ghost index
      bool    hasEmitterBlock;      ///< a particle emission dummy named its
      U32     emitterBlockId;       ///< emitter, less DataBlockObjectIdFirst

      /// What a seeking missile's body says about what it is chasing and how
      /// fast it was already going when it left the muzzle.
      bool    hasInheritedVel;
      Point3F inheritedVel;         ///< the share of its source's velocity it
                                    ///< carries, which its motor works on top
      bool    hasSeekInfo;          ///< the body named what it is chasing,
                                    ///< and nothing named is nothing chased
      bool    hasSeekObject;        ///< it is chasing a ghost
      U32     seekObject;           ///< that object's ghost index
      bool    hasSeekPoint;         ///< it is flying at a point instead
      Point3F seekPoint;
      bool    seekCoasting;         ///< its motor has not lit yet

      bool    targetChanged;        ///< the body carries the target's
                                    ///< block, which may say it has none
      bool    hasTarget;            ///< the body changed the target
      S32     target;               ///< the target manager's id, or -1
      bool    quickSplash;
      bool    hasJetting;
      bool    jetting;              ///< the jet pack is lit
      bool    controlledHere;       ///< a controlled connection's body ends after the arm
      bool    hasRotate;
      bool    rotate;               ///< the body spins about its own Z axis
      bool    hasStatic;
      bool    isStatic;             ///< it never moves, so it never simulates
      bool    hasAtRest;
      bool    atRest;               ///< it has stopped where the server left
                                    ///< it, and carries no velocity
      bool    hasWarp;
      bool    warp;                 ///< interpolate to the position rather
                                    ///< than snap to it
      bool    hasImpactSound;       ///< the body asked for an impact sound
      U32     impactSound;          ///< none, a landing or a ski scrape
      bool    hasAction;
      U32     action;               ///< a Tribes 2 action number
      bool    actionHold;
      bool    actionAtEnd;
      bool    actionFirstPerson;
      bool    hasActionPos;
      F32     actionPos;            ///< how far through the thread, -1..1
      bool    hasArm;
      U32     arm;                  ///< the action the arms hold a weapon in
      bool    hasInvincible;
      F32     invincibleTime;
      F32     invincibleSpeed;
      bool    hasFieldState;
      U32     fieldState;
      bool    hasBeaconType;
      U32     beaconType;
      U32     fieldFade;
      struct Run
      {
         S32  at;
         U32  count;
      };
      Run     zonePoints;
      Run     zonePlanes;
      Run     zoneEdges;
      F32     velocityMod;
      F32     gravityMod;
      bool    hasAppliedForce;
      Point3F appliedForce;
      bool    hasZoneActive;
      bool    zoneActive;
      bool    hasCloaked;
      bool    cloaked;
      bool    cloakControlled;      ///< some client controls the shape
      bool    hasFade;
      bool    fading;
      bool    fadeVisible;
      bool    fadeOut;
      F32     fadeTime;
      bool    hasMount;             ///< the body said what the object sits
                                    ///< on, which may be nothing
      S32     mountGhost;           ///< the mount's ghost index, or -1 to
                                    ///< get off
      U32     mountNode;            ///< the mount point on the mount

      bool    hasPowered;
      bool    powered;              ///< a StaticShape's power is on
      bool    hasWayPointName;
      char    wayPointName[256];    ///< what a WayPoint is marked with
      bool    hasWayPointTeam;
      S32     wayPointTeam;
      bool    hasWayPointHidden;
      bool    wayPointHidden;
      bool    hasTurretAim;         ///< a turret's aim and activation came
      F32     turretHeading;        ///< readFloat(10): share of a full turn
      F32     turretPitch;          ///< readFloat(10): share of the way from
                                    ///< its datablock's thetaMin to thetaMax
      F32     turretActivation;     ///< readFloat(8): how far it has opened

      /// What a beam's body says besides its two ends, which come as the
      /// position and the explode point.
      bool    beamInitial;          ///< the first body, which carries it all
      bool    beamHit;              ///< its end is on something
      bool    beamWet;              ///< and that something is water
      bool    beamFollow;           ///< its end is wherever its source aims
      bool    hasBeamEnergy;
      F32     beamEnergy;           ///< share of the shot's full strength

      /// What a body said about one of its object's image slots -- the
      /// weapon in the hand, the pack on the back.
      struct Image
      {
         bool   present;            ///< the body carried this slot at all;
                                    ///< the rest means nothing without it
         bool   hasDataBlock;       ///< clear is an emptied slot, not an
                                    ///< unchanged one
         U32    dataBlockId;
         bool   hasSkinName;
         String skinName;
         bool   hasSkinTag;
         U32    skinTag;            ///< a net string id, which needs the
                                    ///< connection's table to mean anything
         bool   triggerDown;
         bool   loaded;
         bool   ammo;
         bool   wet;
         bool   target;
         U32    fireCount;
         bool   fireOnInitial;      ///< an initial body's extra flag: the
                                    ///< slot was firing when the ghost was sent
      };
      Image   images[MaxImages];

      struct Thread
      {
         bool   present;
         U32    sequence;
         U32    state;
         bool   forward;
         bool   atEnd;
      };
      Thread  threads[MaxThreads];

      /// A sound slot the server started or stopped on the object.
      struct Sound
      {
         bool   present;            ///< the body changed this slot
         bool   play;
         S32    profile;            ///< an AudioProfile's id, or -1
      };
      Sound   sounds[MaxSounds];

      /// What Vehicle::unpackUpdate (0x60dc30) reads after ShapeBase's body,
      /// and what a hover or flying vehicle reads after that. The jetting
      /// flag comes first and is kept in hasJetting and jetting.
      struct VehicleTail
      {
         bool   present;            ///< the body carried a vehicle's tail
         bool   controlled;         ///< this client drives it, so the rest
                                    ///< comes in its packet data instead
         F32    steering[2];        ///< readFloat(9): 0..1 of the datablock's
                                    ///< range, which is not on the wire
         bool   hasMoveRot[3];
         U32    moveRot[3];         ///< the Move's yaw, pitch and roll words
         U32    moveAxis[3];        ///< its x, y and z, six bits each
         bool   freeLook;
         bool   trigger[6];
         bool   frozen;
         bool   hasPosition;        ///< the PositionMask block followed
         Point3F position;
         U32    words[10];          ///< the quat, then linear and angular
                                    ///< momentum, each sent whole
         bool   hasEnergy;
         F32    energy;             ///< readFloat(8): share of maxEnergy
         bool   hasThrust;
         U32    thrust;             ///< a hover or flyer's thrust direction
         bool   hasCreateHeight;
         bool   createHeightOn;     ///< a flyer still at its pad height
         bool   hasBraking;         ///< a wheeled vehicle's own tail, which
                                    ///< its controller is not sent
         bool   braking;
         bool   hasWheels;          ///< the wheels' block followed
         U32    wheelCount;         ///< the wheels it carried
         U32    wheelWords;         ///< the words read so far, for the walk
         U32    wheels[MaxWheels][3]; ///< per wheel: the angular velocity,
                                    ///< then the longitudinal and lateral
                                    ///< tire deflection, each sent whole
      };
      VehicleTail vehicle;
   };

   const Body &lastBody();

   enum T2DataBlockField
   {
      T2DbJetForce,
      T2DbUnderwaterJetForce,
      T2DbUnderwaterVertJetFactor,
      T2DbJetEnergyDrain,
      T2DbUnderwaterJetEnergyDrain,
      T2DbMinJetEnergy,
      T2DbMaxJetForwardSpeed,
      T2DbMaxJetHorizontalPercentage,
      T2DbJetEmitter,
      T2DbPlayerJetEffect,
      T2DbPlayerDecal,
      T2DbPlayerSplash,
      T2DbPlayerSplashEmitter,
      T2DbPlayerSplashEmitterLast = T2DbPlayerSplashEmitter + 2,
      T2DbShapeConstructorCount,
      T2DbHeatDecayPerSec,
      T2DbHeatIncreasePerSec,
      T2DbCameraMaxDist,
      T2DbImageShapeFile,
      T2DbImageMountPoint,
      T2DbImageCloakable,
      T2DbImageEmap,   // HH: Added for Tribes 2 compatibility.
      T2DbImageOffset,
      T2DbImageOffsetLast = T2DbImageOffset + 5,
      T2DbImageOffsetWNegative,
      T2DbImageShellExitDir,
      T2DbImageShellExitDirLast = T2DbImageShellExitDir + 2,
      T2DbImageShellExitVariance,
      T2DbImageShellVelocity,
      T2DbImageCasing,
      // HH: Added for Tribes 2 compatibility. The rest of
      // ShapeBaseImageData::packData's body (0x005f5700).
      T2DbImageOffsetIdentity,      ///< set when the offset is the identity
      T2DbImageFirstPerson,
      T2DbImageMass,
      T2DbImageUsesEnergy,
      T2DbImageMinEnergy,
      T2DbImageHasFlash,            ///< a state sets stateSequenceRandomFlash
      T2DbImageProjectile,
      T2DbImageMuzzleFlash,         ///< a ShockwaveData (deployable barrels)
      T2DbImageSeekRadius,
      T2DbImageMaxSeekAngle,
      T2DbImageSeekTime,
      T2DbImageMinSeekHeat,
      T2DbImageUseTargetAudio,
      T2DbImageMinTargetingDistance,
      T2DbImageLightType,
      T2DbImageLightRadius,
      T2DbImageLightTime,
      T2DbImageLightColor,
      T2DbImageLightColorLast = T2DbImageLightColor + 3,
      T2DbProjectileShapeName,
      T2DbProjectileEmitterDelay,
      T2DbProjectileBubbleEmitTime,
      T2DbProjectileExplodeOnWaterImpact,
      T2DbProjectileDepthTolerance,
      T2DbProjectileUnderwaterExplosion,
      T2DbProjectileSplash,
      T2DbProjectileFireSound,
      T2DbProjectileWetFireSound,
      T2DbProjectileDelayEmitter,
      T2DbProjectileDecal,
      T2DbProjectileDecalLast = T2DbProjectileDecal + 5,
      T2DbProjectileDryVelocity,
      T2DbProjectileWetVelocity,
      T2DbProjectileFizzleTime,
      T2DbProjectileFizzleUnderwater,
      T2DbProjectileActivateDelay,
      T2DbProjectileExplodeOnDeath,
      T2DbProjectileReflectOnWaterImpactAngle,
      T2DbProjectileDeflectionOnWaterImpact,
      T2DbProjectileDoDynamicClientHits,
      T2DbProjectileMinRotSpeedX,
      T2DbProjectileMinRotSpeedY,
      T2DbProjectileMinRotSpeedZ,
      T2DbProjectileMaxRotSpeedX,
      T2DbProjectileMaxRotSpeedY,
      T2DbProjectileMaxRotSpeedZ,
      T2DbProjectileSize,
      T2DbProjectileUseLensFlare,
      T2DbHeatSignature,
      T2DbDecalTextureName,
      T2DbProjectileString,
      T2DbProjectileStringLast = T2DbProjectileString + 11,
      T2DbBeamHeadMultiplier,
      T2DbShockLanceEmitter,
      T2DbShockLanceShockwave,
      T2DbElfEmitter,
      T2DbBeamHitColor,
      T2DbBeamHitScale,
      T2DbTracerMinPixels,
      T2DbTracerAlpha,
      T2DbTracerColor,
      T2DbRenderCross,
      T2DbProjectileVelocity,
      T2DbProjectileLifetime,
      T2DbProjectileSound,
      T2DbTracerLength,
      T2DbTracerWidth,
      T2DbCrossSize,
      T2DbCrossViewAng,
      T2DbElasticity,
      T2DbFriction,
      T2DbGravityMod,
      T2DbProjectileDrag,
      T2DbProjectileDensity,
      T2DbArmingDelay,
      T2DbBlurLifetime,
      T2DbBlurWidth,
      T2DbBlurColorR,
      T2DbBlurColorG,
      T2DbBlurColorB,
      T2DbNumFlares,
      T2DbFlareColor,
      T2DbFlareSize0,
      T2DbFlareSize1,
      T2DbFlareSize2,
      T2DbScaleX,
      T2DbScaleY,
      T2DbScaleZ,
      T2DbExplosion,
      T2DbProjectileBaseEmitter,
      T2DbProjectileBubbleEmitter,
      T2DbFaceViewer,
      T2DbProjectileLightRadius,
      T2DbProjectileLightColorR,
      T2DbProjectileLightColorG,
      T2DbProjectileLightColorB,
      T2DbProjectileWaterLightColorR,
      T2DbProjectileWaterLightColorG,
      T2DbProjectileWaterLightColorB,
      T2DbExplosionScaleX,
      T2DbExplosionScaleY,
      T2DbExplosionScaleZ,
      T2DbPlaySpeed,
      T2DbDelayMS,
      T2DbDelayVariance,
      T2DbExplosionLifetime,
      T2DbLifetimeVariance,
      T2DbExplosionOffset,
      T2DbExplosionKeys,
      T2DbExplosionTime,
      T2DbExplosionSize,
      T2DbExplosionShape,
      T2DbExplosionSound,
      T2DbExplosionParticleEmitter,
      T2DbExplosionParticleDensity,
      T2DbExplosionParticleRadius,
      T2DbExplosionDebrisThetaMin,
      T2DbExplosionDebrisThetaMax,
      T2DbExplosionDebrisPhiMin,
      T2DbExplosionDebrisPhiMax,
      T2DbExplosionDebrisNum,
      T2DbExplosionDebrisNumVariance,
      T2DbExplosionDebrisVelocity,
      T2DbExplosionDebrisVelocityVariance,
      T2DbExplosionShakeCamera,
      T2DbExplosionShockwaveOnTerrain,
      T2DbExplosionShockwave,
      T2DbExplosionShakeFreqX,
      T2DbExplosionShakeFreqY,
      T2DbExplosionShakeFreqZ,
      T2DbExplosionShakeAmpX,
      T2DbExplosionShakeAmpY,
      T2DbExplosionShakeAmpZ,
      T2DbExplosionShakeDuration,
      T2DbExplosionShakeRadius,
      T2DbExplosionShakeFalloff,
      T2DbExplosionDebris,
      T2DbExplosionEmitter0,
      T2DbExplosionEmitter1,
      T2DbExplosionEmitter2,
      T2DbExplosionEmitter3,
      T2DbSubExplosion0,
      T2DbSubExplosion1,
      T2DbSubExplosion2,
      T2DbSubExplosion3,
      T2DbSubExplosion4,

      T2DbDebrisTexture,
      T2DbDebrisShape,
      T2DbDebrisElasticity,
      T2DbDebrisFriction,
      T2DbDebrisNumBounces,
      T2DbDebrisBounceVariance,
      T2DbDebrisMinSpinSpeed,
      T2DbDebrisMaxSpinSpeed,
      T2DbDebrisExplodeOnMaxBounce,
      T2DbDebrisStaticOnMaxBounce,
      T2DbDebrisSnapOnMaxBounce,
      T2DbDebrisLifetime,
      T2DbDebrisLifetimeVariance,
      T2DbDebrisVelocity,
      T2DbDebrisVelocityVariance,
      T2DbDebrisFade,
      T2DbDebrisUseRadiusMass,
      T2DbDebrisBaseRadius,
      T2DbDebrisGravModifier,
      T2DbDebrisTerminalVelocity,
      T2DbDebrisIgnoreWater,
      T2DbDebrisEmitter0,
      T2DbDebrisEmitter1,
      T2DbDebrisExplosion,

      T2DbAudioDescription,
      T2DbAudioEffect,
      T2DbAudioFile,
      T2DbAudioVolume,
      T2DbAudioLooping,
      T2DbAudio3D,
      T2DbAudioChannel,
      T2DbAudioReferenceDistance,
      T2DbAudioMaxDistance,
      T2DbAudioConeInsideAngle,
      T2DbAudioConeOutsideAngle,
      T2DbAudioConeOutsideVolume,
      // HH: Added for Tribes 2 compatibility. The rest of retail's
      // AudioDescription::packData (0x0040c080).
      T2DbAudioConeVectorPhi,
      T2DbAudioConeVectorTheta,
      T2DbAudioEnvironmentLevel,
      T2DbAudioLoopCount,
      T2DbAudioMinLoopGap,
      T2DbAudioMaxLoopGap,

      T2DbMass,
      T2DbDrag,
      T2DbDensity,
      T2DbMaxEnergy,

      T2DbShapeExplosion,
      T2DbShapeUnderwaterExplosion,
      T2DbShapeDebris,
      T2DbShieldEffectLifetimeMS,
      T2DbShieldEffectScaleX,
      T2DbShieldEffectScaleY,
      T2DbShieldEffectScaleZ,

      T2DbComputeCRC,
      T2DbShapeCRC,
      T2DbShapeFile,
      T2DbCameraMinDist,
      T2DbCameraDefaultFov,
      T2DbCameraMinFov,
      T2DbCameraMaxFov,
      T2DbDebrisShapeName,
      T2DbCmdCategory,
      T2DbCmdMiniIconName,
      T2DbCmdIcon,
      T2DbObserveThroughObject,
      T2DbEmap,   // HH: Added for Tribes 2 compatibility.
      T2DbIsInvincible,
      T2DbRenderWhenDestroyed,
      T2DbInheritEnergyFromMount,
      T2DbFirstPersonOnly,
      T2DbUseEyePoint,
      T2DbSensorRadius,
      T2DbSensorColorR,
      T2DbSensorColorG,
      T2DbSensorColorB,
      T2DbSensorColorA,
      T2DbCanControl,
      T2DbCanObserve,

      // VehicleData's run, which every vehicle datablock carries next. Where
      // a field shares a name with one a PlayerData sends, it shares that
      // entry too.
      T2DbBodyRestitution,
      T2DbBodyFriction,
      T2DbBodySound,
      T2DbBodySoundLast = T2DbBodySound + 1,
      T2DbSoftImpactSpeed,
      T2DbHardImpactSpeed,
      T2DbMinRollSpeed,
      T2DbMaxSteerinAngle,
      T2DbMaxDrag,
      T2DbMinDrag,
      T2DbCameraOffset,
      T2DbCameraLag,
      T2DbTriggerDustHeight,
      T2DbDustHeight,
      T2DbNumDmgEmitterAreas,
      T2DbSoftSplashSoundVel,
      T2DbWaterSound,
      T2DbWaterSoundLast = T2DbWaterSound + 4,
      T2DbDamageEmitter,
      T2DbDamageEmitterLast = T2DbDamageEmitter + 2,
      T2DbSplashEmitter,
      T2DbSplashEmitterLast = T2DbSplashEmitter + 1,
      T2DbDamageEmitterOffset,
      T2DbDamageEmitterOffsetLast = T2DbDamageEmitterOffset + 5,
      T2DbDamageLevelTolerance,
      T2DbDamageLevelToleranceLast = T2DbDamageLevelTolerance + 1,
      T2DbCollDamageThresholdVel,
      T2DbCollDamageMultiplier,

      // What a flying, hover or wheeled vehicle datablock adds after it.
      T2DbVehicleSound,
      T2DbVehicleSoundLast = T2DbVehicleSound + 3,
      T2DbVehicleJetEmitter,
      T2DbVehicleJetEmitterLast = T2DbVehicleJetEmitter + 3,
      T2DbManeuveringForce,
      T2DbHorizontalSurfaceForce,
      T2DbVerticalSurfaceForce,
      T2DbAutoInputDamping,
      T2DbSteeringForce,
      T2DbSteeringRollForce,
      T2DbRollForce,
      T2DbAutoAngularForce,
      T2DbRotationalDrag,
      T2DbAutoLinearForce,
      T2DbMaxAutoSpeed,
      T2DbHoverHeight,
      T2DbCreateHoverHeight,
      T2DbMinTrailSpeed,
      T2DbVertThrustMultiple,
      T2DbDragForce,
      T2DbVertFactor,
      T2DbFloatingThrustFactor,
      T2DbMainThrustForce,
      T2DbReverseThrustForce,
      T2DbStrafeThrustForce,
      T2DbTurboFactor,
      T2DbStabLenMin,
      T2DbStabLenMax,
      T2DbStabSpringConstant,
      T2DbStabDampingConstant,
      T2DbGyroDrag,
      T2DbNormalForce,
      T2DbRestorativeForce,
      T2DbPitchForce,
      T2DbDustTrailOffset,
      T2DbDustTrailOffsetLast = T2DbDustTrailOffset + 2,
      T2DbTriggerTrailHeight,
      T2DbDustTrailFreqMod,
      T2DbDustTrailEmitter,
      T2DbFloatingGravMag,
      T2DbBrakingForce,
      T2DbBrakingActivationSpeed,
      T2DbTireFriction,
      T2DbTireRestitution,
      T2DbTireRadius,
      T2DbTireLateralForce,
      T2DbTireLateralDamping,
      T2DbTireLateralRelaxation,
      T2DbTireLongitudinalForce,
      T2DbTireLongitudinalDamping,
      T2DbTireLongitudinalRelaxation,
      T2DbTireEmitter,
      T2DbSpringForce,
      T2DbSpringDamping,
      T2DbAntiSwayForce,
      T2DbAntiRockForce,
      T2DbMaxWheelSpeed,
      T2DbEngineTorque,
      T2DbBrakeTorque,
      T2DbStaticLoadScale,
      T2DbStabilizerForce,
      T2DbGyroForce,
      T2DbGyroDamping,

      T2DbItemFriction,
      T2DbItemElasticity,
      T2DbItemSticky,
      T2DbItemGravityMod,
      T2DbItemMaxVelocity,
      T2DbItemLightType,
      T2DbItemLightColorR,
      T2DbItemLightColorG,
      T2DbItemLightColorB,
      T2DbItemLightColorA,
      T2DbItemLightTime,
      T2DbItemLightRadius,
      T2DbItemLightOnlyStatic,

      T2DbNoFrictionOnSki,
      T2DbMinLookAngle,
      T2DbMaxLookAngle,
      T2DbMaxFreelookAngle,
      T2DbMaxTimeScale,
      T2DbMaxStepHeight,
      T2DbRunForce,
      T2DbRunEnergyDrain,
      T2DbMinRunEnergy,
      T2DbMaxForwardSpeed,
      T2DbMaxBackwardSpeed,
      T2DbMaxSideSpeed,
      T2DbMaxUnderwaterForwardSpeed,
      T2DbMaxUnderwaterBackwardSpeed,
      T2DbMaxUnderwaterSideSpeed,
      T2DbRunSurfaceAngle,
      T2DbRecoverDelay,
      T2DbRecoverRunForceScale,
      T2DbJumpForce,
      T2DbJumpEnergyDrain,
      T2DbMinJumpEnergy,
      T2DbMinJumpSpeed,
      T2DbMaxJumpSpeed,
      T2DbJumpSurfaceAngle,
      T2DbJumpDelay,
      T2DbHorizMaxSpeed,
      T2DbHorizResistSpeed,
      T2DbHorizResistFactor,
      T2DbUpMaxSpeed,
      T2DbUpResistSpeed,
      T2DbUpResistFactor,
      T2DbSplashVelocity,
      T2DbSplashAngle,
      T2DbSplashFreqMod,
      T2DbSplashVelEpsilon,
      T2DbBubbleEmitTime,
      T2DbMedSplashSoundVel,
      T2DbHardSplashSoundVel,
      T2DbExitSplashSoundVel,
      T2DbFootSplashHeight,
      T2DbMinImpactSpeed,
      T2DbPlayerSound,
      T2DbPlayerSoundLast = T2DbPlayerSound + 31,
      T2DbBoxSizeX,
      T2DbBoxSizeY,
      T2DbBoxSizeZ,
      T2DbFootPuffEmitter,
      T2DbFootPuffNumParts,
      T2DbFootPuffRadius,
      T2DbDecalOffset,
      T2DbDecalSizeX,
      T2DbDecalSizeY,
      T2DbDustEmitter,
      T2DbGroundImpactMinSpeed,
      T2DbGroundImpactShakeFreqX,
      T2DbGroundImpactShakeFreqY,
      T2DbGroundImpactShakeFreqZ,
      T2DbGroundImpactShakeAmpX,
      T2DbGroundImpactShakeAmpY,
      T2DbGroundImpactShakeAmpZ,
      T2DbGroundImpactShakeDuration,
      T2DbGroundImpactShakeFalloff,

      T2DbEjectionPeriodMS,
      T2DbPeriodVarianceMS,
      T2DbEjectionVelocity,
      T2DbVelocityVariance,
      T2DbEjectionOffset,
      T2DbThetaMin,
      T2DbThetaMax,
      T2DbPhiReferenceVel,
      T2DbPhiVariance,
      T2DbOverrideAdvance,
      T2DbOrientParticles,
      T2DbOrientOnVelocity,
      T2DbEmitterLifetimeMS,
      T2DbEmitterLifetimeVarianceMS,
      T2DbUseEmitterSizes,
      T2DbUseEmitterColors,

      T2DbDragCoefficient,
      T2DbWindCoefficient,
      T2DbGravityCoefficient,
      T2DbInheritedVelFactor,
      T2DbConstantAcceleration,
      T2DbParticleLifetimeMS,
      T2DbParticleLifetimeVarianceMS,
      T2DbSpinSpeed,
      T2DbSpinRandomMin,
      T2DbSpinRandomMax,
      T2DbUseInvAlpha,
      T2DbParticleColorR,
      T2DbParticleColorG,
      T2DbParticleColorB,
      T2DbParticleColorA,
      T2DbParticleSize,
      T2DbParticleTime,

      T2DbFieldFadeMS,
      T2DbFieldBaseTranslucency,
      T2DbFieldPowerOffTranslucency,
      T2DbFieldTeamPermiable,
      T2DbFieldOtherPermiable,
      T2DbFieldColor,
      T2DbFieldPowerOffColor,
      T2DbFieldFramesPerSec,
      T2DbFieldNumFrames,
      T2DbFieldScrollSpeed,
      T2DbFieldUMapping,
      T2DbFieldVMapping,

      T2DbBeamRange,
      T2DbBeamColor,
      T2DbBeamFadeTime,
      T2DbBeamStartWidth,
      T2DbBeamEndWidth,
      T2DbBeamPulseWidth,
      T2DbBeamFlareAngle,
      T2DbBeamMinFlareSize,
      T2DbBeamMaxFlareSize,
      T2DbBeamPulseSpeed,
      T2DbBeamPulseLength,

      // A repair beam's own run, which shares only its range with those.
      T2DbRepairWidth,
      T2DbRepairSegments,
      T2DbRepairSpeed,
      T2DbRepairTexRepeat,
      T2DbRepairBlurFreq,
      T2DbRepairBlurLifetime,
      T2DbRepairCutoffAngle,

      // An ELF beam's own run.
      T2DbElfBeamWidth,
      T2DbElfBeamSpeed,
      T2DbElfBeamRepeat,
      T2DbElfLightningWidth,
      T2DbElfLightningDist,

      // A shock lance's zap: seven of its own, then four a bolt at a time.
      T2DbZapDuration,
      T2DbBoltLength,
      T2DbBoltParts,
      T2DbShockLightningFreq,
      T2DbShockLightningDensity,
      T2DbShockLightningAmp,
      T2DbShockLightningWidth,
      T2DbBoltStartWidth0,
      T2DbBoltEndWidth0,
      T2DbBoltSpeed0,
      T2DbBoltTexWrap0,
      T2DbBoltStartWidth1,
      T2DbBoltEndWidth1,
      T2DbBoltSpeed1,
      T2DbBoltTexWrap1,

      // SeekerProjectileData's own run. turningSpeed and
      // terrainAvoidanceSpeed are degrees a second; proximityRadius has no
      // addField, so it is always the ten metres the constructor leaves.
      T2DbSeekerMuzzleVelocity,
      T2DbSeekerTurningSpeed,
      T2DbSeekerProximityRadius,
      T2DbSeekerAvoidanceSpeed,
      T2DbSeekerScanAhead,
      T2DbSeekerHeightFail,
      T2DbSeekerAvoidanceRadius,
      T2DbSeekerFlareDistance,
      T2DbSeekerFlareAngle,
      T2DbSeekerUseFlechette,
      T2DbSeekerMaxVelocity,
      T2DbSeekerAcceleration,
      T2DbSeekerFlechetteDelay,
      T2DbSeekerExhaustTime,
      T2DbSeekerExhaustNode,
      T2DbSeekerCasingShape,
      T2DbSeekerPuffEmitter,
      T2DbSeekerExhaustEmitter,
      T2DbSeekerCasingDebris,

      // TurretData's run after StaticShapeData's, and TurretImageData's after
      // ShapeBaseImageData's. thetaMin and thetaMax share the emitter's.
      T2DbThetaNull,
      T2DbNeverUpdateControl,
      T2DbPrimaryAxis,
      T2DbMaxCapacitorEnergy,
      T2DbCapacitorRechargeRate,
      T2DbActivationMS,
      T2DbDeactivateDelayMS,
      T2DbDegPerSecTheta,
      T2DbDegPerSecPhi,
      T2DbDontFireInsideDamageRadius,
      T2DbDamageRadius,
      T2DbUseCapacitor,

      // StationFXVehicleData's run, every field of it but the strings.
      T2DbStationGlowTopHeight,
      T2DbStationGlowBottomHeight,
      T2DbStationGlowTopRadius,
      T2DbStationGlowBottomRadius,
      T2DbStationNumGlowSegments,
      T2DbStationGlowFadeTime,
      T2DbStationArmLightDelay,
      T2DbStationArmLightLifetime,
      T2DbStationArmLightFadeTime,
      T2DbStationLifetime,
      T2DbStationNumArcSegments,
      T2DbStationSphereColor,
      T2DbStationSpherePhiSegments,
      T2DbStationSphereThetaSegments,
      T2DbStationSphereRadius,
      T2DbStationSphereScaleX,
      T2DbStationSphereScaleY,
      T2DbStationSphereScaleZ,

      // StationFXPersonalData's run beside them; it shares lifetime and
      // numArcSegments.
      T2DbStationDelay,
      T2DbStationFadeDelay,
      T2DbStationHeight,
      T2DbStationNumDegrees,
      T2DbStationTrailFadeTime,
      T2DbStationLeftRadius,
      T2DbStationRightRadius,

      // StationFXPersonalData's left and right arm nodes, then its two
      // textures, as four strings in the order its layout reads them.
      T2DbStationLeftNode,
      T2DbStationRightNode,
      T2DbStationTexture0,
      T2DbStationTexture1,

      // ShapeBaseData's eight hud blocks, which every shape datablock carries
      // after shieldEffectScale.
      T2DbHudImageFriendly,
      T2DbHudImageFriendlyLast = T2DbHudImageFriendly + 7,
      T2DbHudImageEnemy,
      T2DbHudImageEnemyLast = T2DbHudImageEnemy + 7,
      T2DbHudRenderCenter,
      T2DbHudRenderCenterLast = T2DbHudRenderCenter + 7,
      T2DbHudRenderModulated,
      T2DbHudRenderModulatedLast = T2DbHudRenderModulated + 7,
      T2DbHudRenderAlways,
      T2DbHudRenderAlwaysLast = T2DbHudRenderAlways + 7,
      T2DbHudRenderDistance,
      T2DbHudRenderDistanceLast = T2DbHudRenderDistance + 7,
      T2DbHudRenderName,
      T2DbHudRenderNameLast = T2DbHudRenderName + 7,

      // SplashData's runs, each kept as a list in the order it is sent.
      T2DbSplashWord,
      T2DbSplashRingColor,
      T2DbSplashRingTime,
      // HH: Modified for Tribes 2 compatibility. One field apiece: each id
      // sits behind a flag of its own, which a shared list cannot plan.
      T2DbSplashEmitter0,
      T2DbSplashEmitter1,
      T2DbSplashEmitter2,

      // PrecipitationData, settled against demo000's rain, snow and sand.
      T2DbPrecipSound,
      T2DbPrecipType,
      T2DbPrecipMaxSize,
      T2DbPrecipMaterialList,
      T2DbPrecipSizeX,
      T2DbPrecipSizeY,
      T2DbPrecipMovingBoxPer,
      T2DbPrecipDivHeightVal,
      T2DbPrecipSizeBigBox,
      T2DbPrecipTopBoxSpeed,
      T2DbPrecipFrontBoxSpeed,
      T2DbPrecipTopBoxDrawPer,
      T2DbPrecipBottomDrawHeight,
      T2DbPrecipSkipIfPer,
      T2DbPrecipBottomSpeedPer,
      T2DbPrecipFrontSpeedPer,
      T2DbPrecipFrontRadiusPer,

      // ShockwaveData, every node of it settled against a recorded server.
      T2DbShockwaveOne,
      T2DbShockwaveOneLast = T2DbShockwaveOne + 2,
      T2DbShockwaveLifetime,
      T2DbShockwaveWidth,
      T2DbShockwaveSegments,
      T2DbShockwaveVertSegments,
      T2DbShockwaveVelocity,
      T2DbShockwaveHeight,
      T2DbShockwaveVerticalCurve,
      T2DbShockwaveAcceleration,
      T2DbShockwaveTexWrap,
      T2DbShockwaveIs2D,
      T2DbShockwaveOrientToNormal,
      T2DbShockwaveMapToTerrain,
      T2DbShockwaveRenderBottom,
      T2DbShockwaveRenderSquare,
      T2DbShockwaveColor,
      T2DbShockwaveColorLast = T2DbShockwaveColor + 3,
      T2DbShockwaveTime,
      T2DbShockwaveTimeLast = T2DbShockwaveTime + 3,
      T2DbShockwaveTexture,
      T2DbShockwaveTextureLast = T2DbShockwaveTexture + 1,

      // EffectProfile, as retail's packData writes it (0x0050dd50): the two
      // distances, audioScale, directional and the effect it names.
      T2DbEffectMinDistance,
      T2DbEffectMaxDistance,
      T2DbEffectAudioScale,
      T2DbEffectDirectional,
      T2DbEffectName,

      // RunningLightData. One set of nodes under two namings, which its type
      // picks between: a cone light calls them radius, color and nodeName,
      // and a point light pointSize, pointColor and pointNodeName.
      T2DbLightRadius,
      T2DbLightColor,
      T2DbLightType,
      T2DbLightLength,
      T2DbLightNodeName,
      T2DbLightDirection,
      T2DbLightDirectionLast = T2DbLightDirection + 2,
      T2DbLightOffset,
      T2DbLightOffsetLast = T2DbLightOffset + 2,
      T2DbLightTexture,

      // ParticleEmissionDummyData's one value, and the debris a
      // FireballAtmosphere throws, each the only thing its body carries.
      T2DbEmissionDummyTimeMultiple,
      T2DbFireballDebris,
      // HH: Added for Tribes 2 compatibility. StaticShapeData's flag in
      // front of its dynamicType.
      // HH: Added for Tribes 2 compatibility. TriggerData's one word.
      // HH: Added for Tribes 2 compatibility. AudioEnvironment's room path.
      // HH: Added for Tribes 2 compatibility. LightningData.
      // HH: Added for Tribes 2 compatibility. StationFXPersonalData sends
      // numArcSegments a second time, after its height (0x0069bf43).
      T2DbStationNumArcSegmentsFirst,
      T2DbLightningThunder,
      T2DbLightningThunderLast = T2DbLightningThunder + 7,
      T2DbLightningTexture,
      T2DbLightningTextureLast = T2DbLightningTexture + 7,
      T2DbLightningStrikeSound,
      T2DbEnvUseRoom,
      T2DbEnvRoom,
      T2DbEnvEffectVolume,
      T2DbTriggerTickPeriod,
      T2DbNoIndividualDamage,
      T2DbDynamicType,              ///< HH: StaticShapeData's dynamicType, in
                                    ///< retail's type bits

      // JetEffectData, which is two colours, seven whole floats and a
      // texture, in the order its body carries them.
      T2DbJetCoolColor,
      T2DbJetHotColor,
      T2DbJetActivateTime,
      T2DbJetDeactivateTime,
      T2DbJetLength,
      T2DbJetWidth,
      T2DbJetSpeed,
      T2DbJetStretch,
      T2DbJetYOffset,
      T2DbJetTexture,

      // ParticleEmitterData's particle list: a count and then an id apiece.
      T2DbEmitterParticleCount,
      T2DbEmitterParticle,

      // What ParticleData's two selects count: its colour keys, one less than
      // how many there are, and the texture names that end it, then the names
      // themselves.
      T2DbParticleKeysLast,
      T2DbParticleTextures,
      T2DbParticleTextureName,

      T2DbFieldCount
   };

   inline F32 t2Float(U32 word, U32 bits)
   {
      const U32 mask = bits >= 32 ? 0xffffffffu : (1u << bits) - 1;
      return mask ? F32(word & mask) / F32(mask) : 0.0f;
   }

   inline F32 t2SignedFloat(U32 word, U32 bits)
   {
      return t2Float(word, bits) * 2.0f - 1.0f;
   }

   // HH: Added for Tribes 2 compatibility.
   /// t2Float's inverse, for the side that sends. A value outside the scale
   /// the width carries is held at its end rather than wrapped, since a
   /// wrapped one reads back as its opposite.
   ///
   /// The scaled value is truncated, not rounded, which is what retail's own
   /// words come back as: a drag of 1.5 over ten bits is 306 and not 307, and
   /// a size of 1 over fourteen is 327 and not 328.
   inline U32 t2FloatWord(F32 value, U32 bits)
   {
      const U32 mask = bits >= 32 ? 0xffffffffu : (1u << bits) - 1;
      if(!mask)
         return 0;

      // The scale is in double precision because retail's build does it on
      // the x87 stack, and the result is not held to the field: retail writes
      // it and the bit stream keeps the low bits, so a value over the range
      // wraps rather than sticking at the top. A particle size of 56 over a
      // range of fifty is 1964 in fourteen bits and not 16383, and a key's
      // time of two is 254 in eight.
      const F64 scaled = F64(value) * F64(mask);
      if(scaled <= 0.0)
         return 0;
      return U32(scaled) & mask;
   }

   inline U32 t2SignedFloatWord(F32 value, U32 bits)
   {
      return t2FloatWord((value + 1.0f) * 0.5f, bits);
   }

   /// The word a whole float goes out as, where Tribes 2 sends all 32 bits of
   /// one rather than a fraction of a scale.
   /// A value scaled into a whole number as retail makes one: the multiply is in
/// double precision, because retail's build does it on the x87 stack, and the
/// result is cut rather than rounded. An ejection velocity of 7.45968 over a
/// scale of a hundred is 745, where rounding gives 746 and a float32 product
/// rounds the product itself before that.
inline U32 t2ScaledWord(F32 value, F64 scale, F64 half = 0.0)
{
   const F64 scaled = F64(value) * scale + half;
   return scaled <= 0.0 ? 0 : U32(scaled);
}

/// The object a body is written against. Tribes 2's packData sends a field
/// only where it differs from the same field of a default-made object of the
/// class that *declares* it, and it keeps one such object per class --
/// ShapeBaseData's is at 0x8403e0, and its packData compares mass against
/// 0x840454, which is that object's own mass. The class matters: an item's
/// density of 2 goes out because a plain ShapeBaseData's is 1, even though
/// every ItemData starts at 2.
template< class T > const T &t2DefaultOf()
{
   static const T sDefault;
   return sDefault;
}

/// A colour's byte as retail makes one. The multiply is in double precision
/// because retail's build does it on the x87 stack: a red of 0.7 is 178 and
/// not 179, because the float nearest 0.7 times 255 is 178.49999 and only a
/// float32 product would round that to 178.5 before the half is added.
inline U32 t2ColorByte(F32 part)
{
   // A colour's byte is the one scaling retail rounds: 0.3 goes out as 77.
   return t2ScaledWord(mClampF(part, 0.0f, 1.0f), 255.0, 0.5);
}

/// The four bytes of a colour, in the order a body carries them.
inline U32 t2ColorWord(const ColorF &colour)
{
   return t2ColorByte(colour.red) | (t2ColorByte(colour.green) << 8) |
          (t2ColorByte(colour.blue) << 16) | (t2ColorByte(colour.alpha) << 24);
}

/// A time in milliseconds as retail keeps one: whole ticks, rounded up. A
/// lifetimeMS of 5000 is 157 ticks and goes out as 5024.
inline U32 t2TickMs(S32 ms, S32 least = 0, S32 most = 0)
{
   if(ms < least)
      ms = least;
   S32 ticks = (ms + 31) / 32;
   if(most && ticks > most)
      ticks = most;
   return U32(ticks * 32);
}

inline U32 t2WholeWord(F32 value)
   {
      U32 word;
      dMemcpy(&word, &value, sizeof(word));
      return word;
   }

   /// How many states a Tribes 2 image datablock can carry, which is what a
   /// way out of one is wide enough to name.
   enum { MaxImageStates = 32 };

   struct ImageState
   {
      /// The ways out of a state, in the order the body carries them, which
      /// is Torque's own: each pair is the false arm and then the true one.
      enum
      {
         NotLoaded, Loaded, NoAmmo, Ammo, NoTarget, Target, NotWet, Wet,
         TriggerUp, TriggerDown, Timeout,

         TransitionCount
      };

      String name;
      S32    transition[TransitionCount]; ///< a state, or -1 for no way out
      bool   hasTimeout;
      F32    timeout;
      bool   waitForTimeout;
      bool   fire;
         /// Of the 211 states of the game's 45 images only the chaingun's Fire sets
         /// this, and retail has it ejecting a shell and carrying a flash alike.
      bool   ejectShell;
      bool   direction;          ///< play the sequence forwards
      U32    loaded;             ///< ShapeBaseImageData::StateData::LoadedState
      U32    spin;               ///< ...::SpinState
      U32    recoil;             ///< ...::RecoilState
      S32    sound;              ///< an AudioProfile, or -1 for a silent state

         /// The sequence this state plays and the one its muzzle flash plays,
         /// as indices into the shape's own sequences. The server resolves the
         /// names its script gives and sends what it resolved, so a client
         /// never looks a sequence up by name. A state that plays nothing
         /// carries no index at all.
      bool   hasSequence;
      S32    sequence;
      bool   hasSequenceVis;
      S32    sequenceVis;

         /// Each index arrives as a sign and a magnitude.
      bool   sequenceNegative;
      bool   sequenceVisNegative;

         /// HH: Added for Tribes 2 compatibility. The state's
         /// stateEnergyDrain, behind a flag set when it is not 0.
      bool   hasEnergyDrain;
      F32    energyDrain;
         /// HH: Added for Tribes 2 compatibility. stateShockwave, the fourth
         /// of the six flags after the timeout; set in the deployable
         /// barrels' Fire alone.
      bool   shockwave;
         /// HH: Added for Tribes 2 compatibility. The fifth of the six flags
         /// after the timeout. Retail sets it in every one of the 321 states
         /// it sent in a Firestorm join, including those whose script clears
         /// stateAllowImageChange; which script field it is is not known.
      bool   fifthFlag;
         /// HH: Added for Tribes 2 compatibility. stateSequenceRandomFlash and
         /// stateIgnoreLoadedForReady, the two bare flags after the sequences.
      bool   sequenceRandomFlash;
      bool   ignoreLoadedForReady;
   };

   /// The states the last datablock read, in the order it read them.
   const Vector<ImageState> &lastImageStates();

   bool lastDataBlockField(U32 field, F32 *out);

   /// The same read as the bits it arrived as, for a field Tribes 2 writes
   /// as a whole word rather than a float.
   bool lastDataBlockWord(U32 field, U32 *out);

   const Vector<U32> &lastDataBlockValues(U32 field);

   /// A field the last datablock sent as a string, or NULL where it sent none.
   const char *lastDataBlockString(U32 field);

   // HH: Added for Tribes 2 compatibility.
   /// What a datablock hands the write walk, in the same field slots the read
   /// walk fills off the wire. A class publishes its fields and the walk
   /// writes each one at its own node, taking the branches that lead there
   /// and leaving everything it was told nothing about at the default an
   /// unported class writes.
   ///
   /// Publish in the order the body carries a field it repeats: the walk
   /// takes one value per node it reaches.
   void beginDataBlock();
   void publishDataBlockWord(U32 field, U32 value);
   void publishDataBlockFlag(U32 field, bool value);
   /// A float Tribes 2 sends as a fraction of its width's scale.
   void publishDataBlockFloat(U32 field, F32 value, U32 bits);
   void publishDataBlockSignedFloat(U32 field, F32 value, U32 bits);
   /// A float Tribes 2 sends whole.
   void publishDataBlockWhole(U32 field, F32 value);
   void publishDataBlockString(U32 field, const char *value);

   /// The image states an image datablock carries, in the order its body
   /// carries them. The walk takes the first n of the layout's state blocks.
   void publishImageStates(const Vector<ImageState> &states);

   /// Everything a body says nothing about, so a class can fill one and say
   /// only what it means to.
   void clearBody(Body *body);

   /// Start a body: what a class published for the last one is forgotten.
   void beginBody();

   /// What a ghost body carries: a class fills the same Body a read fills and
   /// the walk takes the values back out of it.
   void publishBody(const Body &body);

   /// A word, and a string, of a body whose reader takes them in the order
   /// they came rather than by named node. They go out in the order they are
   /// published here, to the nodes that read a word and a string.
   void publishBodyWord(U32 word);
   void publishBodyString(const String &text);

   /// What a body leaves out because retail reads it off the object and the
   /// connection rather than the stream. A walk without one takes the object
   /// for nobody's control object, with no wheels.
   struct Subject
   {
      Subject() : isControlObject(false), dataBlockId(0), wheelCount(NULL) {}

      /// The connection's control object is this object.
      bool isControlObject;
      /// The datablock the object already has, for a body that names none.
      U32  dataBlockId;
      /// The wheels a datablock has. The walk asks with the id the body named
      /// where it named one, because a first body names it before the wheels.
      U32 (*wheelCount)(U32 dataBlockId);
   };

   bool readDataBlock(BitStream *stream, U32 classId);

   bool readGhost(BitStream *stream, const char *className,
                  bool isInitial = false, const Subject *subject = NULL);
   bool readEvent(BitStream *stream, const char *className);

   /// The class of the object in a ghost slot, and its subject, for a layout
   /// that goes on to read that object's packet data.
   typedef const char *(*GhostClassFn)(void *ctx, U32 ghostIndex,
                                       Subject *subject);

   bool readPacketData(BitStream *stream, const char *className,
                       GhostClassFn resolve = NULL, void *ctx = NULL,
                       const Subject *subject = NULL);

   bool writeDataBlock(BitStream *stream, U32 classId);

   bool writeGhost(BitStream *stream, const char *className,
                   bool isInitial = false, const Subject *subject = NULL);
   bool writeEvent(BitStream *stream, const char *className);

   bool writePacketData(BitStream *stream, const char *className,
                        GhostClassFn resolve = NULL, void *ctx = NULL,
                        const Subject *subject = NULL);

   const char *lastShapeFile();

   /// Every datablock id the last body named, in the order it named them.
   const Vector<U32> &lastDataBlockIds();

   const char *firstString();

   bool firstWord32(U32 *out);

   const Vector<String> &lastStrings();

   /// Every 32-bit word the last ghost body read, in the order it read them.
   const Vector<U32> &lastWords();

   /// A Tribes 2 resource name is a bare file name; Torque wants a path.
   String resourcePath(const char *name, const char *dir);
}

#endif
