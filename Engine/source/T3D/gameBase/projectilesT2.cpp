// HH: Added for Tribes 2 compatibility.
/// A Tribes 2 projectile is told to a client once, in the body that creates
/// it: where it left the muzzle and which way it is going. How fast and for
/// how long are its datablock's, and every position after the first is the
/// client's own arithmetic -- so a projectile that is only decoded is a
/// projectile that is never anywhere, and never drawn.
#include "platform/platform.h"
#include "console/console.h"
#include "console/consoleTypes.h"
#include "console/engineAPI.h"
#include "core/resourceManager.h"
#include "core/stream/bitStream.h"
#include "gfx/gfxDevice.h"
#include "gfx/gfxTextureHandle.h"
#include "gfx/gfxTransformSaver.h"
#include "gfx/primBuilder.h"
#include "lighting/lightInfo.h"
#include "lighting/lightManager.h"
#include "lighting/lightQuery.h"
#include "math/mathUtils.h"
#include "math/mRandom.h"
#include "renderInstance/renderPassManager.h"
#include "scene/sceneManager.h"
#include "scene/sceneRenderState.h"
#include "sfx/sfxSystem.h"
#include "sfx/sfxSource.h"
#include "sfx/sfxTrack.h"
#include "sfx/sfxTypes.h"
#include "T3D/debris.h"
#include "T3D/decal/decalData.h"
#include "T3D/debris.h"
#include "T3D/gameBase/dataBlocksT2.h"
#include "T3D/gameBase/decalsT2.h"
#include "T3D/gameBase/processList.h"
#include "T3D/fx/explosion.h"
#include "T3D/fx/particleEmitter.h"
#include "T3D/fx/splash.h"
#include "T3D/gameBase/t2Layout.h"
#include "T3D/objectTypes.h"
#include "T3D/gameBase/gameConnection.h"
#include "T3D/gameBase/gravityT2.h"
#include "T3D/shapeBase.h"
#include "environment/waterBlock.h"
#include "T3D/gameBase/forceFieldBareT2.h"
#include "sim/netConnection.h"
#include "ts/tsShapeInstance.h"
#include "T3D/gameBase/retailMathT2.h"
#include "terrain/terrData.h"

class ProjectileDataT2 : public DataBlockT2
{
   typedef DataBlockT2 Parent;

public:
   F32    velocity;        ///< metres a second along the way it was fired
   U32    lifetimeMS;      ///< how long retail's client keeps it
   F32    streakLength;    ///< the tracer a bullet is seen as, where it is
   F32    streakWidth;     ///< seen as one rather than drawn as a shape
   F32    crossSize;       ///< the quad a bolt is seen as end on
   F32    crossViewAng;    ///< how square to the view that has to be
   Point3F scale;          ///< a bolt's width, and its length in widths
   F32    elasticity;      ///< what a bounce keeps of its speed
   F32    friction;        ///< what a bounce takes off along the surface
   F32    gravityMod;      ///< a share of gravity, and zero for a bolt
   F32    drag;
   F32    density;
   U32    armingDelayMS;   ///< it bounces until this, and goes off after
   U32    explosionId;     ///< the ExplosionData it ends as
   U32    baseEmitterId;   ///< the ParticleEmitterData it trails in flight
   U32    bubbleEmitterId; ///< and the one it trails under water instead
   U32    soundId;         ///< the AudioProfile it flies to
   U32    splashId;        ///< the SplashData it goes into water as

      /// HH: What a server's scripts name for those four. A client is handed
      /// the ids above instead and resolves them in preload, so a datablock
      /// holds one or the other and sends whichever it has.
   ExplosionData       *explosion;
   ExplosionData       *underwaterExplosion;
   ParticleEmitterData *baseEmitter;
   ParticleEmitterData *bubbleEmitter;
   ParticleEmitterData *delayEmitter;
   SFXTrack            *sound;
   SFXTrack            *fireSound;
   SFXTrack            *wetFireSound;
   SplashData          *splash;
   F32                  velInheritFactor; ///< how much of the firer's speed
   S32                  emitterDelay;     ///< ms before its trail lights

      /// The rest of the run every projectile datablock opens with.
   F32  bubbleEmitTime;       ///< seconds it trails bubbles under water
   F32  depthTolerance;       ///< how deep water has to be to drown it
   bool explodeOnWaterImpact; ///< it goes off where it goes in

      /// What a bolt or a bullet carries where a grenade carries its flight.
   F32  dryVelocity;          ///< metres a second in air
   F32  wetVelocity;          ///< and under water
   S32  fizzleTimeMS;         ///< when it goes out rather than off
   S32  fizzleUnderwaterMS;
   S32  activateDelayMS;      ///< before it can hit anything
   bool explodeOnDeath;
   bool doDynamicClientHits;
   F32  reflectOnWaterImpactAngle; ///< degrees it skips off water at
   F32  deflectionOnWaterImpact;   ///< and how far it is turned

      /// A vehicle's bomb turns as it falls, and a flare burns at a size.
   Point3F minRotSpeed;
   Point3F maxRotSpeed;
   bool    useLensFlare;

      /// What a bullet's streak is drawn with.
   F32    tracerMinPixels;
   F32    tracerAlpha;
   ColorF tracerColor;
   bool   renderCross;
   F32    blurLifetime;    ///< seconds a length of the trail lasts
   F32    blurWidth;
   ColorF blurColor;
   String boltTexture[4];  ///< the bolt's and the cross's, and a lance's four
   U32    numFlares;       ///< the petals a plasma bolt is seen as
   F32    flareSize[3];    ///< how far out they start and end
   ColorF flareColor;
   bool   faceViewer;      ///< its shape is turned to the camera
   bool   hasLight;        ///< it lights what it flies past
   F32    lightRadius;
   ColorF lightColor;
   bool   hasWaterLight; ///< and has another colour under water
   ColorF waterLightColor;

      /// The marks it leaves where it goes off.  A projectile's datablock
      /// carries six of them and retail lays the first (0x0062d9c8); they
      /// are the only DecalData its body names.
   Vector<U32> decalIds;
   DecalData  *decal;
      /// What a server's scripts name instead, six slots of them.
   DecalData  *decalData[6];

   ProjectileDataT2();

      // HH: Added for Tribes 2 compatibility. What a server raises where one
      // goes off: `ProjectileData::onExplode(%data, %proj, %pos, %mod)` is
      // where a mission's damage comes from -- it calls RadiusExplosion with
      // the datablock's radius, its indirect damage and its kick.
   DECLARE_CALLBACK(void, onExplode, (GameBase *proj, const char *pos, const char *mod));

      // HH: Added for Tribes 2 compatibility. `ProjectileData::onCollision` is
      // where a direct hit's damage comes from: the target takes the
      // datablock's direct damage, and the explosion follows it.
   DECLARE_CALLBACK(void, onCollision, (GameBase *proj, GameBase *target,
                                        F32 mod, const char *pos,
                                        const char *normal));

      // HH: Added for Tribes 2 compatibility. Retail writes a point these
      // callbacks get as "%f %f %f" and onExplode's share as "%f"
      // (0x0062dd2e, 0x006327e4), where a Point3F argument says "%g".
   void explodeCallback(GameBase *proj, const Point3F &pos, F32 mod);
   void collisionCallback(GameBase *proj, GameBase *target, F32 mod,
                          const Point3F &pos, const Point3F &normal);

      /// A bullet is seen as the streak it leaves, which is what retail draws
      /// of one, so the shape its datablock also names is never wanted.
   bool namesGameBaseShape() const { return streakLength <= 0.0f; }

      /// The strings its own middle carries, read back. A bolt and a bullet
      /// are drawn with theirs.
   virtual void readT2Strings()
   {
      for(U32 i = 0; i < 2; i++)
      {
         const char *at = T2Layout::lastDataBlockString(
                             T2Layout::T2DbProjectileString + i);
         if(at)
            boltTexture[i] = at;
      }
   }

      /// The strings its own middle carries. A bolt and a bullet put what
      /// they are drawn with there; a seeker puts a node name and a shape.
   virtual void publishT2Strings()
   {
      T2Layout::publishDataBlockString(T2Layout::T2DbProjectileString + 0,
                                       boltTexture[0].c_str());
      T2Layout::publishDataBlockString(T2Layout::T2DbProjectileString + 1,
                                       boltTexture[1].c_str());
   }

      /// What its lifetime goes over as. A grenade's is the milliseconds it
      /// was given; a bolt's and a bullet's are whole ticks, rounded up,
      /// between one tick and 510 of them, which retail's onAdd says in as
      /// many words.
   virtual U32 lifetimeWord() const { return U32(lifetimeMS); }

      /// A bolt and a bullet fly at one speed in air and another under water;
      /// every other class flies at the one velocity.
   virtual F32 launchSpeed(bool inWater) const { return velocity; }

      /// HH: Added for Tribes 2 compatibility. The way to fire from sourcePos,
      /// moving at sourceVel, to meet a target at targetPos moving at
      /// targetVel, and when it would (ProjectileData::calculateAim, the
      /// datablock's vtable slot 0x50). A turret aims with it and fires only
      /// when it finds a way. Retail's own is a warning and no way
      /// (0x00630ff0); each kind of projectile has its own.
   virtual bool calculateAim(const Point3F &targetPos, const Point3F &targetVel,
                             const Point3F &sourcePos, const Point3F &sourceVel,
                             Point3F *outMin, F32 *outMinTime,
                             Point3F *outMax, F32 *outMaxTime)
   {
      Con::warnf("Projectile::calculateAim: this function is (essentially) "
                 "pure virtual.  Should never be called");
      return false;
   }
   bool unpackData(BitStream *stream, U32 classId);

      // HH: Added for Tribes 2 compatibility.
   void publishT2Data() override;
   static void initPersistFields();
   bool preload(bool server, String &errorStr);

   DECLARE_CONOBJECT(ProjectileDataT2);
};

// The console name is Tribes 2's own: every projectile datablock in the game
// descends from it, and the scripts' ProjectileData methods are found through
// it.
IMPLEMENT_CO_DATABLOCK_V1_NAMED(ProjectileDataT2, "ProjectileData");

IMPLEMENT_CALLBACK( ProjectileDataT2, onExplode, void,
   ( GameBase *proj, const char *pos, const char *mod ), ( proj, pos, mod ),
   "@brief Called on the server where a projectile goes off.\n\n"
   "@param proj The projectile\n"
   "@param pos Where it went off\n"
   "@param mod How much of its damage it carries\n" );

IMPLEMENT_CALLBACK( ProjectileDataT2, onCollision, void,
   ( GameBase *proj, GameBase *target, F32 mod, const char *pos, const char *normal ),
   ( proj, target, mod, pos, normal ),
   "@brief Called on the server where a projectile hits something it can "
   "damage, before it goes off.\n\n"
   "@param proj The projectile\n"
   "@param target What it hit\n"
   "@param mod How much of its direct damage it carries\n"
   "@param pos Where it hit\n"
   "@param normal The surface it hit\n" );

void ProjectileDataT2::explodeCallback(GameBase *proj, const Point3F &pos, F32 mod)
{
   char where[96], share[32];
   dSprintf(where, sizeof(where), "%f %f %f", pos.x, pos.y, pos.z);
   dSprintf(share, sizeof(share), "%f", mod);
   onExplode_callback(proj, where, share);
}

void ProjectileDataT2::collisionCallback(GameBase *proj, GameBase *target, F32 mod,
                                         const Point3F &pos, const Point3F &normal)
{
   char where[96], facing[96];
   dSprintf(where, sizeof(where), "%f %f %f", pos.x, pos.y, pos.z);
   dSprintf(facing, sizeof(facing), "%f %f %f", normal.x, normal.y, normal.z);
   onCollision_callback(proj, target, mod, where, facing);
}

ConsoleDocClass( ProjectileDataT2,
   "@brief What a Tribes 2 projectile's datablock says about its flight.\n\n"
   "@internal" );

ProjectileDataT2::ProjectileDataT2()
   : velocity(0.0f),
     lifetimeMS(20000),
     streakLength(0.0f),
     streakWidth(0.0f),
     crossSize(0.0f),
     crossViewAng(0.0f),
     scale(1.0f, 1.0f, 1.0f),
     elasticity(0.0f),
     friction(0.0f),
     gravityMod(1.0f),
     drag(0.0f),
     density(1.0f),
     armingDelayMS(0),
     explosionId(0),
     baseEmitterId(0),
     bubbleEmitterId(0),
     soundId(0),
     splashId(0),
     explosion(NULL),
     underwaterExplosion(NULL),
     delayEmitter(NULL),
     fireSound(NULL),
     wetFireSound(NULL),
     splash(NULL),
     velInheritFactor(0.0f),
     emitterDelay(-1),
     bubbleEmitTime(0.5f),
     depthTolerance(5.0f),
     explodeOnWaterImpact(false),
     dryVelocity(0.1f),
     wetVelocity(0.1f),
     fizzleTimeMS(0),
     fizzleUnderwaterMS(-1),
     activateDelayMS(-1),
     explodeOnDeath(false),
     doDynamicClientHits(false),
     reflectOnWaterImpactAngle(0.0f),
     deflectionOnWaterImpact(0.0f),
     minRotSpeed(0.0f, 0.0f, 0.0f),
     maxRotSpeed(0.0f, 0.0f, 0.0f),
     useLensFlare(false),
     tracerMinPixels(0.0f),
     tracerAlpha(0.0f),
     tracerColor(1.0f, 1.0f, 1.0f, 1.0f),
     renderCross(false),
     baseEmitter(NULL),
     bubbleEmitter(NULL),
     sound(NULL),
     blurLifetime(0.0f),
     blurWidth(0.0f),
     blurColor(1.0f, 1.0f, 1.0f, 1.0f),
     numFlares(0),
     flareColor(1.0f, 1.0f, 1.0f, 1.0f),
     faceViewer(false),
     hasLight(false),
     lightRadius(1.0f),
     lightColor(1.0f, 1.0f, 1.0f, 1.0f),
     hasWaterLight(false),
     waterLightColor(1.0f, 1.0f, 1.0f, 1.0f),
     decal(NULL)
{
   flareSize[0] = 0.2f;
   flareSize[1] = 0.25f;
   flareSize[2] = 3.0f;
   for(U32 i = 0; i < 6; i++)
      decalData[i] = NULL;
}

/// The decals are the only DecalData among the datablocks a projectile's
/// body names; the rest are its explosion, its splash, its emitters and its
/// sounds.  Retail keeps the six it is given in the order they were sent and
/// marks the world with the first.
bool ProjectileDataT2::preload(bool server, String &errorStr)
{
   if(!Parent::preload(server, errorStr))
      return false;

   for(U32 i = 0; !decal && i < decalIds.size(); i++)
   {
      DecalData *data;
      if(Sim::findObject(decalIds[i], data))
         decal = data;
   }

   return true;
}

// HH: Added for Tribes 2 compatibility.
// The fields the game's own scripts set on a projectile datablock, under the
// names they use -- every one of them a name the retail exe carries too, so
// these are fields retail's engine reads rather than values its scripts keep
// to themselves. Without them a server held none of this: the values landed
// in dynamic fields and the members they belong to stayed at nought, so a
// body went out empty however well it was written.
//
// `dryVelocity` and `wetVelocity` are not here: a linear projectile carries
// two speeds where this holds one, and which node the second travels on is
// not settled yet.
void ProjectileDataT2::initPersistFields()
{
   Parent::initPersistFields();

   addField("projectileShapeName", TypeShapeFilename, Offset(shapeName, ProjectileDataT2),
      "The shape it flies as, where it is seen as one.");
   addField("muzzleVelocity",   TYPEID< F32 >(),     Offset(velocity, ProjectileDataT2),
      "Metres a second along the way it was fired.");
   addField("lifetimeMS",       TYPEID< S32 >(),     Offset(lifetimeMS, ProjectileDataT2),
      "How long it lives for.");
   addField("tracerLength",     TYPEID< F32 >(),     Offset(streakLength, ProjectileDataT2),
      "The streak a bullet is seen as, where it is seen as one.");
   addField("tracerWidth",      TYPEID< F32 >(),     Offset(streakWidth, ProjectileDataT2),
      "How wide that streak is.");
   addField("crossSize",        TYPEID< F32 >(),     Offset(crossSize, ProjectileDataT2),
      "The quad a bolt is seen as end on.");
   addField("crossViewAng",     TYPEID< F32 >(),     Offset(crossViewAng, ProjectileDataT2),
      "How square to the view that has to be.");
   addField("scale",            TYPEID< Point3F >(), Offset(scale, ProjectileDataT2),
      "A bolt's width, and its length in widths.");
   addField("grenadeElasticity",TYPEID< F32 >(),     Offset(elasticity, ProjectileDataT2),
      "What a bounce keeps of its speed.");
   addField("grenadeFriction",  TYPEID< F32 >(),     Offset(friction, ProjectileDataT2),
      "What a bounce takes off along the surface.");
   addField("gravityMod",       TYPEID< F32 >(),     Offset(gravityMod, ProjectileDataT2),
      "A share of gravity, and nought for a bolt.");
   addField("drag",             TYPEID< F32 >(),     Offset(drag, ProjectileDataT2),
      "Drag through the air.");
   addField("density",          TYPEID< F32 >(),     Offset(density, ProjectileDataT2),
      "Density, which is what it floats or sinks by.");
   addField("armingDelayMS",    TYPEID< S32 >(),     Offset(armingDelayMS, ProjectileDataT2),
      "It bounces until this and goes off after it.");
   addField("blurLifetime",     TYPEID< F32 >(),     Offset(blurLifetime, ProjectileDataT2),
      "Seconds a length of the trail lasts.");
   addField("blurWidth",        TYPEID< F32 >(),     Offset(blurWidth, ProjectileDataT2),
      "How wide the trail is.");
   addField("blurColor",        TYPEID< ColorF >(),  Offset(blurColor, ProjectileDataT2),
      "What colour the trail is.");
   addField("numFlares",        TYPEID< S32 >(),     Offset(numFlares, ProjectileDataT2),
      "The petals a plasma bolt is seen as.");
   addField("flareColor",       TYPEID< ColorF >(),  Offset(flareColor, ProjectileDataT2),
      "What colour those petals are.");
   addField("flareSize",        TYPEID< F32 >(),     Offset(flareSize, ProjectileDataT2), 3,
      "How far out they start and end.");
   addField("faceViewer",       TYPEID< bool >(),    Offset(faceViewer, ProjectileDataT2),
      "Its shape is turned to the camera.");
   addField("hasLight",         TYPEID< bool >(),    Offset(hasLight, ProjectileDataT2),
      "It lights what it flies past.");
   addField("lightRadius",      TYPEID< F32 >(),     Offset(lightRadius, ProjectileDataT2),
      "How far that light reaches.");
   addField("lightColor",       TYPEID< ColorF >(),  Offset(lightColor, ProjectileDataT2),
      "What colour it is.");
   addField("hasLightUnderwaterColor", TYPEID< bool >(),
      Offset(hasWaterLight, ProjectileDataT2),
      "Whether its light is another colour under water.");
   addField("hasWaterLight",    TYPEID< bool >(),    Offset(hasWaterLight, ProjectileDataT2),
      "It lights differently under water.");

   addField("explosion",    TYPEID< ExplosionData >(),       Offset(explosion, ProjectileDataT2),
      "The explosion it ends as.");
   addField("bubbleEmitTime", TYPEID< F32 >(), Offset(bubbleEmitTime, ProjectileDataT2),
      "Seconds it trails bubbles under water.");
   addField("depthTolerance", TYPEID< F32 >(), Offset(depthTolerance, ProjectileDataT2),
      "How deep water has to be to drown it.");
   addField("explodeOnWaterImpact", TYPEID< bool >(),
      Offset(explodeOnWaterImpact, ProjectileDataT2),
      "It goes off where it goes in.");
   addField("dryVelocity", TYPEID< F32 >(), Offset(dryVelocity, ProjectileDataT2),
      "Metres a second in air, for one that flies at a fixed speed.");
   addField("wetVelocity", TYPEID< F32 >(), Offset(wetVelocity, ProjectileDataT2),
      "And under water.");
   addField("fizzleTimeMS", TYPEID< S32 >(), Offset(fizzleTimeMS, ProjectileDataT2),
      "When it goes out rather than off.");
   addField("fizzleUnderwaterMS", TYPEID< S32 >(),
      Offset(fizzleUnderwaterMS, ProjectileDataT2),
      "And how long it lasts under water.");
   addField("activateDelayMS", TYPEID< S32 >(), Offset(activateDelayMS, ProjectileDataT2),
      "Before it can hit anything.");
   addField("explodeOnDeath", TYPEID< bool >(), Offset(explodeOnDeath, ProjectileDataT2),
      "Whether running out of life sets it off.");
   addField("doDynamicClientHits", TYPEID< bool >(),
      Offset(doDynamicClientHits, ProjectileDataT2),
      "Whether a client tests it against moving things.");
   addField("reflectOnWaterImpactAngle", TYPEID< F32 >(),
      Offset(reflectOnWaterImpactAngle, ProjectileDataT2),
      "Degrees it skips off water at.");
   addField("deflectionOnWaterImpact", TYPEID< F32 >(),
      Offset(deflectionOnWaterImpact, ProjectileDataT2),
      "And how far going in turns it.");
   addField("tracerMinPixels", TYPEID< F32 >(), Offset(tracerMinPixels, ProjectileDataT2),
      "The least a streak is drawn as.");
   addField("tracerAlpha", TYPEID< F32 >(), Offset(tracerAlpha, ProjectileDataT2),
      "How solid that streak is.");
   addField("tracerColor", TYPEID< ColorF >(), Offset(tracerColor, ProjectileDataT2),
      "And its colour.");
   addField("minRotSpeed", TYPEID< Point3F >(), Offset(minRotSpeed, ProjectileDataT2),
      "How slowly a falling bomb turns.");
   addField("maxRotSpeed", TYPEID< Point3F >(), Offset(maxRotSpeed, ProjectileDataT2),
      "And how fast.");
   addField("useLensFlare", TYPEID< bool >(), Offset(useLensFlare, ProjectileDataT2),
      "Whether a flare is drawn as one.");
   addField("tracerTex", TypeRealString, Offset(boltTexture, ProjectileDataT2), 2,
      "What its streak is drawn with, and what its cross is.");
   addField("texture",   TypeRealString, Offset(boltTexture, ProjectileDataT2), 4,
      "What a bolt is drawn with along its flight and end on, and the four a "
      "lance's zap is drawn with.");
   // A flare bolt names the same two slots its own way, and the one it is
   // modulated by comes first on the wire.
   addField("flareModTexture", TypeRealString, Offset(boltTexture, ProjectileDataT2),
      "What a flare bolt's petals are modulated by.");
   addField("flareBaseTexture", TypeRealString,
      Offset(boltTexture, ProjectileDataT2) + sizeof(String),
      "And what they are drawn from.");
   addField("size", TYPEID< F32 >(), Offset(flareSize, ProjectileDataT2), 3,
      "How far a flare bolt's petals start and end out, and how big a flare "
      "grenade burns -- a flare bolt keeps three and a grenade the first.");
   addField("renderCross", TYPEID< bool >(), Offset(renderCross, ProjectileDataT2),
      "Whether it is drawn end on as a cross.");
   addField("delayEmitter", TYPEID< ParticleEmitterData >(),
      Offset(delayEmitter, ProjectileDataT2),
      "What it trails once its delay is up.");
   addField("fireSound", TYPEID< SFXTrack >(), Offset(fireSound, ProjectileDataT2),
      "What is heard where it was fired.");
   addField("wetFireSound", TYPEID< SFXTrack >(), Offset(wetFireSound, ProjectileDataT2),
      "And what is heard under water instead.");
   addField("decalData", TYPEID< DecalData >(), Offset(decalData, ProjectileDataT2), 6,
      "The marks it leaves where it goes off.");
   addField("underwaterExplosion", TYPEID< ExplosionData >(),
      Offset(underwaterExplosion, ProjectileDataT2),
      "The one it ends as under water instead.");
   addField("splash",       TYPEID< SplashData >(),          Offset(splash, ProjectileDataT2),
      "The splash it makes going in.");
   addField("velInheritFactor", TYPEID< F32 >(), Offset(velInheritFactor, ProjectileDataT2),
      "How much of the firer's speed it keeps.");
   addField("emitterDelay", TYPEID< S32 >(), Offset(emitterDelay, ProjectileDataT2),
      "Ticks before its trail lights, and -1 for none.");
   addField("baseEmitter",  TYPEID< ParticleEmitterData >(), Offset(baseEmitter, ProjectileDataT2),
      "The emitter it trails in flight.");
   addField("bubbleEmitter",TYPEID< ParticleEmitterData >(), Offset(bubbleEmitter, ProjectileDataT2),
      "The one it trails under water instead.");
   addField("sound",        TypeSFXTrackName,                Offset(sound, ProjectileDataT2),
      "The sound it flies to.");
   addField("underWaterLightColor", TYPEID< ColorF >(),
      Offset(waterLightColor, ProjectileDataT2),
      "And what colour that is.");
   addField("waterLightColor",  TYPEID< ColorF >(),  Offset(waterLightColor, ProjectileDataT2),
      "What colour it is there.");
}


// HH: Added for Tribes 2 compatibility. unpackData's fields the other way
// round, which every projectile datablock in the game shares. Its shape and
// its two textures are strings the layout does not name yet, and so are the
// decals it leaves, and those still go out as defaults.
void ProjectileDataT2::publishT2Data()
{
   Parent::publishT2Data();

   // The run every projectile datablock opens with.
   T2Layout::publishDataBlockString(T2Layout::T2DbProjectileShapeName,
                                    shapeName ? shapeName : "");
   T2Layout::publishDataBlockWord(T2Layout::T2DbProjectileEmitterDelay,
                                  U32(emitterDelay));
   T2Layout::publishDataBlockWhole(T2Layout::T2DbProjectileBubbleEmitTime,
                                   bubbleEmitTime);
   T2Layout::publishDataBlockWord(T2Layout::T2DbProjectileExplodeOnWaterImpact,
                                  explodeOnWaterImpact ? 1 : 0);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbProjectileDepthTolerance,
                                   depthTolerance);

   T2Layout::publishDataBlockWhole(T2Layout::T2DbProjectileVelocity, velocity);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbTracerLength, streakLength);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbTracerWidth, streakWidth);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbCrossSize, crossSize);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbCrossViewAng, crossViewAng);

   // A grenade's arming delay is whole ticks and never under 250ms, which
   // retail's onAdd says in as many words: 650 goes out as 672.
   T2Layout::publishDataBlockWord(T2Layout::T2DbArmingDelay,
                                  T2Layout::t2TickMs(armingDelayMS, 250));

   // A bolt's and a bullet's own flight. Each of its three times is whole
   // ticks too, between one tick and 510 of them.
   T2Layout::publishDataBlockWhole(T2Layout::T2DbProjectileDryVelocity,
                                   dryVelocity);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbProjectileWetVelocity,
                                   wetVelocity);
   // A grenade's lifetime goes over as it stands; a bolt's is whole ticks,
   // between one and 510 of them.
   T2Layout::publishDataBlockWord(T2Layout::T2DbProjectileLifetime,
                                  lifetimeWord());

   T2Layout::publishDataBlockWord(T2Layout::T2DbProjectileFizzleTime,
      T2Layout::t2TickMs(fizzleTimeMS <= 0 || fizzleTimeMS > lifetimeMS
                            ? lifetimeMS : fizzleTimeMS, 32, 510));
   // A time it cannot live to see is no time at all: retail sends -1 for a
   // fizzleUnderwaterMS past the lifetime, as it does for one no script set.
   // ChaingunBullet's 3000 goes out as 3008 against a lifetime of 3000, and
   // ScoutChaingunBullet's same 3000 as -1 against a lifetime of 1000.
   const U32 underwater = T2Layout::t2TickMs(fizzleUnderwaterMS, 32, 510);
   T2Layout::publishDataBlockWord(T2Layout::T2DbProjectileFizzleUnderwater,
      fizzleUnderwaterMS > 0 && underwater <= lifetimeWord()
         ? underwater : U32(-1));
   T2Layout::publishDataBlockWord(T2Layout::T2DbProjectileActivateDelay,
                                  U32(activateDelayMS));
   T2Layout::publishDataBlockFlag(T2Layout::T2DbProjectileExplodeOnDeath,
                                  explodeOnDeath);
   T2Layout::publishDataBlockFlag(T2Layout::T2DbProjectileDoDynamicClientHits,
                                  doDynamicClientHits);
   T2Layout::publishDataBlockWord(T2Layout::T2DbProjectileReflectOnWaterImpactAngle,
      U32(mClampF(reflectOnWaterImpactAngle, 0.0f, 90.0f)));
   T2Layout::publishDataBlockWord(T2Layout::T2DbProjectileDeflectionOnWaterImpact,
      U32(mClampF(deflectionOnWaterImpact, 0.0f, 90.0f)));

   // A bullet's streak, and the cross it is drawn as end on.
   T2Layout::publishDataBlockWhole(T2Layout::T2DbTracerMinPixels, tracerMinPixels);
   T2Layout::publishDataBlockWord(T2Layout::T2DbTracerAlpha, U32(tracerAlpha));
   T2Layout::publishDataBlockWord(T2Layout::T2DbTracerColor,
                                  T2Layout::t2ColorWord(tracerColor));
   T2Layout::publishDataBlockWord(T2Layout::T2DbRenderCross, renderCross ? 1 : 0);

   T2Layout::publishDataBlockWhole(T2Layout::T2DbProjectileMinRotSpeedX,
                                   minRotSpeed.x);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbProjectileMinRotSpeedY,
                                   minRotSpeed.y);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbProjectileMinRotSpeedZ,
                                   minRotSpeed.z);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbProjectileMaxRotSpeedX,
                                   maxRotSpeed.x);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbProjectileMaxRotSpeedY,
                                   maxRotSpeed.y);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbProjectileMaxRotSpeedZ,
                                   maxRotSpeed.z);
   // A flare grenade's size is the first of the three a flare bolt keeps.
   T2Layout::publishDataBlockWhole(T2Layout::T2DbProjectileSize, flareSize[0]);
   T2Layout::publishDataBlockWord(T2Layout::T2DbProjectileUseLensFlare,
                                  useLensFlare ? 1 : 0);

   publishT2Strings();

   // Each is an id the body only carries where there is one, named here by a
   // server's scripts and handed to a client as a number.
   const SimObject *named[] =
   {
      explosion, underwaterExplosion, splash, sound, fireSound, wetFireSound,
      baseEmitter, delayEmitter, bubbleEmitter,
      decalData[0], decalData[1], decalData[2],
      decalData[3], decalData[4], decalData[5],
   };
   static const U32 sIdFields[] =
   {
      T2Layout::T2DbExplosion,
      T2Layout::T2DbProjectileUnderwaterExplosion,
      T2Layout::T2DbProjectileSplash,
      T2Layout::T2DbProjectileSound,
      T2Layout::T2DbProjectileFireSound,
      T2Layout::T2DbProjectileWetFireSound,
      T2Layout::T2DbProjectileBaseEmitter,
      T2Layout::T2DbProjectileDelayEmitter,
      T2Layout::T2DbProjectileBubbleEmitter,
      T2Layout::T2DbProjectileDecal + 0,
      T2Layout::T2DbProjectileDecal + 1,
      T2Layout::T2DbProjectileDecal + 2,
      T2Layout::T2DbProjectileDecal + 3,
      T2Layout::T2DbProjectileDecal + 4,
      T2Layout::T2DbProjectileDecal + 5,
   };
   const U32 sIdWords[] =
   {
      explosionId, 0, 0, soundId, 0, 0,
      baseEmitterId, 0, bubbleEmitterId,
      0, 0, 0, 0, 0, 0,
   };

   for(U32 i = 0; i < sizeof(sIdFields) / sizeof(sIdFields[0]); i++)
   {
      const U32 id = named[i] ? named[i]->getId() - DataBlockObjectIdFirst
                              : sIdWords[i];
      if(id)
         T2Layout::publishDataBlockWord(sIdFields[i], id);
   }

   T2Layout::publishDataBlockWhole(T2Layout::T2DbBlurLifetime, blurLifetime);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbBlurWidth, blurWidth);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbBlurColorR, blurColor.red);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbBlurColorG, blurColor.green);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbBlurColorB, blurColor.blue);

   // A scale of one is the default the flag before it says is not there, and
   // a retail server sends nothing for one.
   if(scale.x != 1.0f || scale.y != 1.0f || scale.z != 1.0f)
   {
      T2Layout::publishDataBlockWhole(T2Layout::T2DbScaleX, scale.x);
      T2Layout::publishDataBlockWhole(T2Layout::T2DbScaleY, scale.y);
      T2Layout::publishDataBlockWhole(T2Layout::T2DbScaleZ, scale.z);
   }

   T2Layout::publishDataBlockWhole(T2Layout::T2DbElasticity, elasticity);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbFriction, friction);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbGravityMod, gravityMod);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbProjectileDrag, drag);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbProjectileDensity, density);

   T2Layout::publishDataBlockWord(T2Layout::T2DbNumFlares, numFlares);
   T2Layout::publishDataBlockWord(T2Layout::T2DbFlareColor,
                                  T2Layout::t2ColorWord(flareColor));
   T2Layout::publishDataBlockWhole(T2Layout::T2DbFlareSize0, flareSize[0]);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbFlareSize1, flareSize[1]);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbFlareSize2, flareSize[2]);

   T2Layout::publishDataBlockFlag(T2Layout::T2DbFaceViewer, faceViewer);

   // The light goes over as a share of twenty, and only behind its flag.
   if(hasLight)
   {
      T2Layout::publishDataBlockFloat(T2Layout::T2DbProjectileLightRadius,
                                      lightRadius / 20.0f, 8);
      T2Layout::publishDataBlockFloat(T2Layout::T2DbProjectileLightColorR,
                                      lightColor.red, 7);
      T2Layout::publishDataBlockFloat(T2Layout::T2DbProjectileLightColorG,
                                      lightColor.green, 7);
      T2Layout::publishDataBlockFloat(T2Layout::T2DbProjectileLightColorB,
                                      lightColor.blue, 7);
   }

   if(hasWaterLight)
   {
      T2Layout::publishDataBlockFloat(T2Layout::T2DbProjectileWaterLightColorR,
                                      waterLightColor.red, 7);
      T2Layout::publishDataBlockFloat(T2Layout::T2DbProjectileWaterLightColorG,
                                      waterLightColor.green, 7);
      T2Layout::publishDataBlockFloat(T2Layout::T2DbProjectileWaterLightColorB,
                                      waterLightColor.blue, 7);
   }
}


bool ProjectileDataT2::unpackData(BitStream *stream, U32 classId)
{
   if(!Parent::unpackData(stream, classId))
      return false;

   F32 value;
   U32 word;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbProjectileVelocity, &value))
      velocity = value;
   if(T2Layout::lastDataBlockWord(T2Layout::T2DbProjectileLifetime, &word))
      lifetimeMS = word;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbTracerLength, &value))
      streakLength = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbTracerWidth, &value))
      streakWidth = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbCrossSize, &value))
      crossSize = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbCrossViewAng, &value))
      crossViewAng = value;
   if(T2Layout::lastDataBlockWord(T2Layout::T2DbArmingDelay, &word))
      armingDelayMS = word;
   if(T2Layout::lastDataBlockWord(T2Layout::T2DbExplosion, &word))
      explosionId = word + DataBlockObjectIdFirst;
   if(T2Layout::lastDataBlockWord(T2Layout::T2DbProjectileBaseEmitter, &word))
      baseEmitterId = word + DataBlockObjectIdFirst;
   if(T2Layout::lastDataBlockWord(T2Layout::T2DbProjectileBubbleEmitter, &word))
      bubbleEmitterId = word + DataBlockObjectIdFirst;
   if(T2Layout::lastDataBlockWord(T2Layout::T2DbProjectileSound, &word))
      soundId = word + DataBlockObjectIdFirst;
   if(T2Layout::lastDataBlockWord(T2Layout::T2DbProjectileSplash, &word))
      splashId = word + DataBlockObjectIdFirst;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbBlurLifetime, &value))
      blurLifetime = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbBlurWidth, &value))
      blurWidth = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbBlurColorR, &value))
      blurColor.red = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbBlurColorG, &value))
      blurColor.green = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbBlurColorB, &value))
      blurColor.blue = value;
      // A scale is only on the wire when it is not the default one.
   if(T2Layout::lastDataBlockField(T2Layout::T2DbScaleX, &value))
      scale.x = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbScaleY, &value))
      scale.y = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbScaleZ, &value))
      scale.z = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbElasticity, &value))
      elasticity = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbFriction, &value))
      friction = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbGravityMod, &value))
      gravityMod = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbProjectileDrag, &value))
      drag = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbProjectileDensity, &value))
      density = value;
   if(T2Layout::lastDataBlockWord(T2Layout::T2DbNumFlares, &word))
      numFlares = S32(word) > 0 ? word : 0;
   if(T2Layout::lastDataBlockWord(T2Layout::T2DbFlareColor, &word))
      flareColor.set(F32(word & 0xff) / 255.0f, F32((word >> 8) & 0xff) / 255.0f,
                     F32((word >> 16) & 0xff) / 255.0f);
   if(T2Layout::lastDataBlockField(T2Layout::T2DbFlareSize0, &value))
      flareSize[0] = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbFlareSize1, &value))
      flareSize[1] = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbFlareSize2, &value))
      flareSize[2] = value;
   if(T2Layout::lastDataBlockWord(T2Layout::T2DbFaceViewer, &word))
      faceViewer = word != 0;
      // The light is only on the wire behind hasLight, and its radius goes
      // over it as a share of twenty (0x006317f6).
   hasLight = T2Layout::lastDataBlockWord(T2Layout::T2DbProjectileLightRadius,
                                          &word);
   if(hasLight)
      lightRadius = T2Layout::t2Float(word, 8) * 20.0f;
   if(T2Layout::lastDataBlockWord(T2Layout::T2DbProjectileLightColorR, &word))
      lightColor.red = T2Layout::t2Float(word, 7);
   if(T2Layout::lastDataBlockWord(T2Layout::T2DbProjectileLightColorG, &word))
      lightColor.green = T2Layout::t2Float(word, 7);
   if(T2Layout::lastDataBlockWord(T2Layout::T2DbProjectileLightColorB, &word))
      lightColor.blue = T2Layout::t2Float(word, 7);
   hasWaterLight = T2Layout::lastDataBlockWord(
                      T2Layout::T2DbProjectileWaterLightColorR, &word);
   if(hasWaterLight)
      waterLightColor.red = T2Layout::t2Float(word, 7);
   if(T2Layout::lastDataBlockWord(T2Layout::T2DbProjectileWaterLightColorG, &word))
      waterLightColor.green = T2Layout::t2Float(word, 7);
   if(T2Layout::lastDataBlockWord(T2Layout::T2DbProjectileWaterLightColorB, &word))
      waterLightColor.blue = T2Layout::t2Float(word, 7);

   // What the run every projectile opens with carries, and what a bolt or a
   // bullet puts in the middle.
   if(T2Layout::lastDataBlockField(T2Layout::T2DbProjectileBubbleEmitTime, &value))
      bubbleEmitTime = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbProjectileDepthTolerance, &value))
      depthTolerance = value;
   if(T2Layout::lastDataBlockWord(T2Layout::T2DbProjectileExplodeOnWaterImpact, &word))
      explodeOnWaterImpact = word != 0;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbProjectileDryVelocity, &value))
      dryVelocity = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbProjectileWetVelocity, &value))
      wetVelocity = value;
   if(T2Layout::lastDataBlockWord(T2Layout::T2DbProjectileFizzleTime, &word))
      fizzleTimeMS = S32(word);
   if(T2Layout::lastDataBlockWord(T2Layout::T2DbProjectileFizzleUnderwater, &word))
      fizzleUnderwaterMS = S32(word);
   if(T2Layout::lastDataBlockWord(T2Layout::T2DbProjectileActivateDelay, &word))
      activateDelayMS = S32(word);
   if(T2Layout::lastDataBlockWord(T2Layout::T2DbProjectileExplodeOnDeath, &word))
      explodeOnDeath = word != 0;
   if(T2Layout::lastDataBlockWord(T2Layout::T2DbProjectileDoDynamicClientHits, &word))
      doDynamicClientHits = word != 0;
   if(T2Layout::lastDataBlockWord(
         T2Layout::T2DbProjectileReflectOnWaterImpactAngle, &word))
      reflectOnWaterImpactAngle = F32(word);
   if(T2Layout::lastDataBlockWord(
         T2Layout::T2DbProjectileDeflectionOnWaterImpact, &word))
      deflectionOnWaterImpact = F32(word);
   if(T2Layout::lastDataBlockField(T2Layout::T2DbTracerMinPixels, &value))
      tracerMinPixels = value;
   if(T2Layout::lastDataBlockWord(T2Layout::T2DbTracerAlpha, &word))
      tracerAlpha = F32(word);
   if(T2Layout::lastDataBlockWord(T2Layout::T2DbTracerColor, &word))
      tracerColor.set(F32(word & 0xff) / 255.0f, F32((word >> 8) & 0xff) / 255.0f,
                      F32((word >> 16) & 0xff) / 255.0f,
                      F32((word >> 24) & 0xff) / 255.0f);
   if(T2Layout::lastDataBlockWord(T2Layout::T2DbRenderCross, &word))
      renderCross = word != 0;

   decalIds = T2Layout::lastDataBlockIds();

   // The shape it flies as, which its layout names first of all.
   if(T2Layout::lastDataBlockString(T2Layout::T2DbProjectileShapeName))
      shapeName = StringTable->insert(
         T2Layout::lastDataBlockString(T2Layout::T2DbProjectileShapeName));

   readT2Strings();

   return true;
}

namespace
{

typedef retailMathT2::Real AimReal;

/// What every calculateAim gives back when it finds no way.
bool noAim(Point3F *outMin, F32 *outMinTime, Point3F *outMax, F32 *outMaxTime)
{
   outMin->set(0.0f, 0.0f, 1.0f);
   outMax->set(0.0f, 0.0f, 1.0f);
   *outMinTime = -1.0f;
   *outMaxTime = -1.0f;
   return false;
}

/// A straight flier's way to its target: the time it takes to close the
/// distance at its speed, from the quadratic in it, the smaller positive
/// root; then the way it must start to be where the target will be
/// (LinearProjectileData::calculateAim, 0x0062b4d0, and the energy
/// projectile's copy of it, 0x00694e50). It finds one only if it gets there
/// within its lifetime.
bool linearCalculateAim(const ProjectileDataT2 &data, F32 speed,
                        const Point3F &targetPos, const Point3F &targetVel,
                        const Point3F &sourcePos, const Point3F &sourceVel,
                        Point3F *outMin, F32 *outMinTime,
                        Point3F *outMax, F32 *outMaxTime)
{
   using namespace retailMathT2;

   const Point3F pos(F32(Real(targetPos.x) - sourcePos.x),
                     F32(Real(targetPos.y) - sourcePos.y),
                     F32(Real(targetPos.z) - sourcePos.z));
   const Real inherit = data.velInheritFactor;
   const Point3F vel(F32(targetVel.x - sourceVel.x * inherit),
                     F32(targetVel.y - sourceVel.y * inherit),
                     F32(targetVel.z - sourceVel.z * inherit));

   Point3F normPos = pos;
   if(!isZero(normPos))
      normalize(normPos);
   Point3F normVel = vel;
   if(!isZero(normVel))
      normalize(normVel);

   const F32 velSq = lenSquared(vel);
   const F32 a = F32(velSq - Real(speed) * speed);
   const F32 dot = F32(Real(normPos.y) * normVel.y + Real(normPos.x) * normVel.x +
                       Real(normPos.z) * normVel.z);
   const F32 posSq = lenSquared(pos);
   const F32 posLen = sqrtF(posSq);
   const F32 velLen = sqrtF(velSq);
   const F32 b = F32(Real(2.0f) * posLen * velLen * dot);
   const F32 det = F32(Real(b) * b - Real(4.0f) * a * posSq);
   if(det < 0.0f)
      return noAim(outMin, outMinTime, outMax, outMaxTime);

   const F32 negB = -b;
   const F32 twoA = F32(Real(2.0f) * a);
   const F32 sol1 = F32((Real(sqrtF(det)) + negB) / twoA);
   // The other root stays in a register.
   const Real sol2 = (Real(negB) - sqrtF(det)) / twoA;
   const F32 time = sol2 > 0.0 ? F32(sol2) : sol1;
   if(time < 0.0f)
      return noAim(outMin, outMinTime, outMax, outMaxTime);

   const Real overSpeed = Real(1.0f) / speed;
   const Real overDist = Real(1.0f) / (Real(speed) * time);
   Point3F aim(F32(vel.x * overSpeed + pos.x * overDist),
               F32(vel.y * overSpeed + pos.y * overDist),
               F32(vel.z * overSpeed + pos.z * overDist));
   normalize(aim);
   *outMin = aim;
   *outMax = aim;
   *outMinTime = time;
   *outMaxTime = time;
   return Real(data.lifetimeMS) >= time * 1000.0;
}

/// Where a falling projectile fired along `aim` would be aimed to be at the
/// target at time t: (target + its velocity t + half gravity t^2 - source)
/// / t, less the inherited velocity, over the muzzle velocity; each step a
/// float (0x00633708).
void ballisticAimAt(const ProjectileDataT2 &data, F32 g, F32 t,
                    const Point3F &targetPos, const Point3F &targetVel,
                    const Point3F &sourcePos, const Point3F &sourceVel,
                    Point3F *out)
{
   using namespace retailMathT2;

   Point3F v = targetPos;
   v.x = F32(Real(targetVel.x) * t + v.x);
   v.y = F32(Real(v.y) + Real(targetVel.y) * t);
   v.z = F32(Real(v.z) + Real(targetVel.z) * t);
   const F32 negG = -g;
   v.x = F32(Real(v.x) - Real(0.0f) * t * t);
   v.y = F32(Real(v.y) - Real(0.0f) * t * t);
   v.z = F32(Real(v.z) - Real(negG) * 0.5f * t * t);
   v.x = F32(Real(v.x) - sourcePos.x);
   v.y = F32(Real(v.y) - sourcePos.y);
   v.z = F32(Real(v.z) - sourcePos.z);
   const Real overT = Real(1.0f) / t;
   v.x = F32(v.x * overT);
   v.y = F32(v.y * overT);
   v.z = F32(v.z * overT);
   const Real inherit = data.velInheritFactor;
   v.x = F32(Real(v.x) - sourceVel.x * inherit);
   v.y = F32(Real(v.y) - sourceVel.y * inherit);
   v.z = F32(Real(v.z) - sourceVel.z * inherit);
   const Real overSpeed = Real(1.0f) / data.velocity;
   v.x = F32(v.x * overSpeed);
   v.y = F32(v.y * overSpeed);
   v.z = F32(v.z * overSpeed);
   normalize(v);
   *out = v;
}

/// A falling projectile's way to its target (GrenadeProjectileData's,
/// 0x006334a0, which the bomb and the flare share): the times it could meet
/// the target are the quartic's positive roots, the soonest and the latest
/// (the latest is the soonest when there is one); it finds a way only if it
/// gets there within its lifetime.
bool ballisticCalculateAim(const ProjectileDataT2 &data,
                           const Point3F &targetPos, const Point3F &targetVel,
                           const Point3F &sourcePos, const Point3F &sourceVel,
                           Point3F *outMin, F32 *outMinTime,
                           Point3F *outMax, F32 *outMaxTime)
{
   using namespace retailMathT2;

   // The difference is kept in registers; of the velocity only y is stored.
   const Real px = Real(targetPos.x) - sourcePos.x;
   const Real py = Real(targetPos.y) - sourcePos.y;
   const Real pz = Real(targetPos.z) - sourcePos.z;
   const Real inherit = data.velInheritFactor;
   const Real vx = targetVel.x - sourceVel.x * inherit;
   const F32 vy = F32(targetVel.y - sourceVel.y * inherit);
   const Real vz = targetVel.z - sourceVel.z * inherit;
   // The world's gravity as the mission sets it (0x007a1a20, -20 unless the
   // mission says otherwise), by retail's own 0.4905 (0x007acf44), a float a
   // step above 0.4905f.
   const F32 scale = 0x1.f645a4p-2f;
   const F32 g = F32(-(Real(scale) * gWorldGravity) * data.gravityMod);

   const F32 e = F32(py * py + px * px + pz * pz);
   const F32 d = F32((py * vy + px * vx + pz * vz) * 2.0f);
   const F32 c = F32(Real(vy) * vy + vx * vx + vz * vz + pz * g -
                     Real(data.velocity) * data.velocity);
   const F32 b = F32(vz * g);
   const F32 a = F32(Real(g) * g * 0.25);

   F32 roots[4];
   const U32 count = mSolveQuartic(a, b, c, d, e, roots);
   if(count == 0)
      return noAim(outMin, outMinTime, outMax, outMaxTime);

   F32 minTime = 1.0e8f;
   F32 maxTime = 1.0e8f;
   for(U32 i = 0; i < count; i++)
   {
      const F32 t = roots[i];
      if(!(t > 0.0f))
         continue;
      if(t < minTime)
      {
         maxTime = minTime;
         minTime = t;
      }
      else if(t < maxTime)
         maxTime = t;
   }
   if(minTime == 1.0e8f)
      return noAim(outMin, outMinTime, outMax, outMaxTime);
   if(maxTime == 1.0e8f)
      maxTime = minTime;

   ballisticAimAt(data, g, minTime, targetPos, targetVel, sourcePos, sourceVel, outMin);
   ballisticAimAt(data, g, maxTime, targetPos, targetVel, sourcePos, sourceVel, outMax);
   *outMinTime = minTime;
   *outMaxTime = maxTime;
   return minTime * 1000.0 < Real(data.lifetimeMS);
}

}

#define IMPLEMENT_PROJECTILE_DATA_T2( className, linear )                    \
   class className : public ProjectileDataT2                                 \
   {                                                                         \
      typedef ProjectileDataT2 Parent;                                       \
   public:                                                                   \
      DECLARE_CONOBJECT(className);                                          \
      className()                                                            \
      {                                                                      \
         if(linear)                                                          \
            gravityMod = 0.0f;                                               \
      }                                                                      \
      F32 launchSpeed(bool inWater) const                                    \
      {                                                                      \
         return linear ? (inWater ? wetVelocity : dryVelocity)               \
                       : Parent::launchSpeed(inWater);                       \
      }                                                                      \
      U32 lifetimeWord() const                                               \
      {                                                                      \
         return linear ? T2Layout::t2TickMs(lifetimeMS, 32, 510)             \
                       : Parent::lifetimeWord();                             \
      }                                                                      \
      bool calculateAim(const Point3F &targetPos, const Point3F &targetVel,  \
                        const Point3F &sourcePos, const Point3F &sourceVel,  \
                        Point3F *outMin, F32 *outMinTime,                    \
                        Point3F *outMax, F32 *outMaxTime)                    \
      {                                                                      \
         return aimOf##className(*this, targetPos, targetVel, sourcePos,     \
                                 sourceVel, outMin, outMinTime, outMax,      \
                                 outMaxTime);                                \
      }                                                                      \
   };                                                                        \
   IMPLEMENT_CO_DATABLOCK_V1(className);                                     \
   ConsoleDocClass( className, "@brief A Tribes 2 projectile's datablock."    \
                               "\n\n@internal" )

//----------------------------------------------------------------------------

//----------------------------------------------------------------------------

// Which calculateAim each one has (the datablocks' vtable slot 0x50).
#define AIM_LINEAR(className, speedField)                                    \
   static bool aimOf##className(ProjectileDataT2 &data,                      \
      const Point3F &tp, const Point3F &tv, const Point3F &sp,               \
      const Point3F &sv, Point3F *o1, F32 *t1, Point3F *o2, F32 *t2)          \
   { return linearCalculateAim(data, data.speedField, tp, tv, sp, sv,        \
                               o1, t1, o2, t2); }
#define AIM_BALLISTIC(className)                                             \
   static bool aimOf##className(ProjectileDataT2 &data,                      \
      const Point3F &tp, const Point3F &tv, const Point3F &sp,               \
      const Point3F &sv, Point3F *o1, F32 *t1, Point3F *o2, F32 *t2)          \
   { return ballisticCalculateAim(data, tp, tv, sp, sv, o1, t1, o2, t2); }

AIM_BALLISTIC( BombProjectileData )                  // 0x006334a0
AIM_LINEAR( EnergyProjectileData, velocity )          // 0x00694e50
AIM_BALLISTIC( FlareProjectileData )                 // 0x006334a0
AIM_BALLISTIC( GrenadeProjectileData )               // 0x006334a0
AIM_LINEAR( LinearFlareProjectileData, dryVelocity )  // 0x0062b4d0
AIM_LINEAR( LinearProjectileData, dryVelocity )       // 0x0062b4d0
AIM_LINEAR( TracerProjectileData, dryVelocity )       // 0x0062b4d0

IMPLEMENT_PROJECTILE_DATA_T2( BombProjectileData,        false );
IMPLEMENT_PROJECTILE_DATA_T2( EnergyProjectileData,      false );
IMPLEMENT_PROJECTILE_DATA_T2( FlareProjectileData,       false );
IMPLEMENT_PROJECTILE_DATA_T2( GrenadeProjectileData,     false );
IMPLEMENT_PROJECTILE_DATA_T2( LinearFlareProjectileData, true  );
IMPLEMENT_PROJECTILE_DATA_T2( LinearProjectileData,      true  );
IMPLEMENT_PROJECTILE_DATA_T2( TracerProjectileData,      true  );

//----------------------------------------------------------------------------

/// A shape flies nose first along its own +Y, with the world's up for its
/// roll: the trail of a disc runs down its -Y, and a roll taken from any
/// perpendicular at all turns the disc over at random. Tribes 2 builds it
/// with one routine (0x00553d00), and straight up or down, where the world's
/// up gives no roll, that routine takes the world's +X for the right. A disc
/// fired straight up then faces along -Y.
static void headingMatrixT2(MatrixF *mat, const VectorF &along)
{
   VectorF forward = along;
   if(forward.isZero())
      return;
   forward.normalize();

      // Each part on its own, not the length: within about 0.6 degrees of
      // vertical, where a length test would still take a roll. A cross with
      // the world's up has no z.
   VectorF right = mCross(forward, Point3F(0.0f, 0.0f, 1.0f));
   if(mFabs(right.x) < 0.01f && mFabs(right.y) < 0.01f)
      right.set(1.0f, 0.0f, 0.0f);
   right.normalize();

   const VectorF up = mCross(right, forward);

   mat->setColumn(0, right);
   mat->setColumn(1, forward);
   mat->setColumn(2, up);
}

static bool isInWaterT2(SceneContainer *container, const Point3F &point);

/// The ghost index a connection has for the object that fired a projectile or
/// beam, or -1 when there is none. A body names its source by that index, and
/// leaves the source out where the connection has not ghosted it yet.
static S32 launchSourceGhost(SimObjectId source, NetConnection *conn)
{
   if(!conn || !source)
      return -1;

   NetObject *obj = dynamic_cast<NetObject *>(Sim::findObject(source));
   return obj ? conn->getGhostIndex(obj) : -1;
}

class ProjectileT2 : public GameBase, public ISceneLight
{
   typedef GameBase Parent;

   ProjectileDataT2 *mData;
   TSShapeInstance  *mShapeInstance;
   TSThread         *mAmbientThread;
   TSThread         *mFlightThread;  ///< Activate, and Maintain after it
   S32               mMaintainSeq;
   GFXTexHandle      mTexture[2];
   GFXStateBlockRef  mBoltSB;
   GFXStateBlockRef  mTrailSB;

   /// One length of the trail a bolt leaves, aged from each end so the quad
   /// fades along itself as well as away.
   struct Trail
   {
      Point3F from, to;
      F32     ageFrom, ageTo;
   };
   Vector<Trail> mTrail;
   Point3F mTrailAt;          ///< where the last length of it ended
   F32     mBoxReach;         ///< what the bolt and its trail need enclosing
   F32     mSinceTrail;       ///< seconds since the last length was laid

   /// One of the petals a plasma bolt is seen as: a thin cone out from the
   /// bolt along a way of its own, which grows out and then opens and fades.
   struct Flare
   {
      Point3F way;
      F32     from, to;       ///< how far out it reaches, first and last
      F32     tilt;           ///< how far its sides lean once it opens
      F32     peak, life, age;
   };
   Vector<Flare>    mFlares;
   GFXTexHandle     mFlareTexture;
   GFXStateBlockRef mFlareSB;

   Point3F mStart;            ///< where the body put it
   Point3F mPosition;         ///< where it has got to since
   VectorF mVelocity;         ///< metres a second, which is all the flight is
   VectorF mLaunchVelocity;   ///< what a server's body says it was fired at
   bool    mNeedsSpeed;       ///< the body gave a direction and the datablock
                              ///< the speed, and it arrives after the body
   bool    mBounces;          ///< a grenade's family does; a disc goes off
   U32     mLineTicks;        ///< ticks a server's linear one has flown: it
                              ///< is where its line puts it after that long
   bool    mSegHit;           ///< a server's linear one meets the world...
   U32     mSegEndMs;         ///< ...this long into its flight (its whole
                              ///< lifetime when it meets nothing)...
   Point3F mSegEnd;           ///< ...here...
   VectorF mSegNormal;
   SimObjectId mSegObject;    ///< ...on this
   U32     mSegObjectMask;
   F32     mAge;
   F32     mCatchUp;
   bool    mFlying;
   bool    mExploded;         ///< it only goes off once
   bool    mMarks;            ///< what it hit takes a decal
   VectorF mImpactNormal;
   Point3F mExplodeAt;        ///< where it went off, which a server puts a
                              ///< centimetre out of what it hit
   bool    mPendingHit;       ///< a server's flight reached what ends it and
                              ///< goes off on the next tick
   SimObjectId mPendingTarget;///< what that was, if it takes a direct hit
   SFXSource *mSound;         ///< what it is heard as on the way
   SimObjectPtr<ParticleEmitter> mEmitter;  ///< the smoke it trails
   SimObjectPtr<ParticleEmitter> mBubbleEmitter;
   Point3F mEmitAt;           ///< where the smoke last got to
   F32     mEmitMS;           ///< flight not yet handed to the emitter

   SimObjectId mSourceObject;
   SimObjectId mVehicleObject;
   F32     mNoSourceHit;

   LightInfo *mLight;

   GFXStateBlockRef boltStateBlock();
   TSThread *startThread(const char *name);
   ParticleEmitter *createEmitter(U32 dataId);
   void step(F32 dt);
   void stepGrenade();
   void setupLine();
   void stepLine();
   Point3F lineAt(U32 ticks) const;
   void explode();
   void explodeAt(const Point3F &at);
   void endFlight();
   void ageTrail(F32 dt);
   void renderBolt(ObjectRenderInst *ri, SceneRenderState *state,
                   BaseMatInstance *overrideMat);
   void drawTrail(const Point3F &eye);
   void drawStreak(const Point3F &eye);
   void drawBolt(const Point3F &eye);
   void drawCross(const Point3F &eye);
   void spawnFlare(Flare &flare);
   void drawFlares(F32 clear);
   void drawGlow(const SceneRenderState *state, F32 clear);

protected:
   bool    mStopsOnDamageable;///< an energy bolt goes off on anything it can
                              ///< damage; a grenade bounces off it
   bool    mGrenadeFamily;    ///< a grenade, flare, bomb or energy bolt: its
                              ///< body carries a velocity and it bounces
   bool    mGrenadeFlight;    ///< a grenade, whose server flies it as
                              ///< GrenadeProjectile::processTick does
   U32     mTicks;            ///< ticks a server's grenade has flown...
   U32     mArmTick;          ///< ...the last one it still bounces on...
   U32     mEndTick;          ///< ...and the one it is deleted on (~0: none)
   bool    mInWater;          ///< a grenade's drag test found it in water
   bool    mQuickSplash;      ///< a grenade crossed water before its first
                              ///< update went out, which then says so
   mutable bool mInitialSent; ///< a grenade's first update has gone out
   bool crossesWater(const Point3F &a, const Point3F &b);
public:
   bool    mFlare;            ///< a flare, which a seeker may take for its
                              ///< target
   S32     mSeekers;          ///< seekers chasing it (GameBase 0x280)
   static Vector<ProjectileT2 *> smFlares;  ///< a server's flares (0x009e89fc)
protected:
   S32     mRetireTicks;      ///< ticks a server keeps what went off before
                              ///< deleting it, so the explosion gets out; -1
                              ///< while it is still flying
   void retire();

public:
   ProjectileT2();
   ~ProjectileT2();

   bool onAdd();
   void onRemove();
   bool onNewDataBlock(GameBaseData *dptr, bool reload);
   void onT2BodyRead(const T2Layout::Body &body);
   void processTick(const Move *move);
   void advanceTime(F32 dt);
   void prepRenderImage(SceneRenderState *state);

   void submitLights(LightManager *lm, bool staticLighting);
   LightInfo *getLight() { return mLight; }

      // HH: Added for Tribes 2 compatibility. What a server's scripts state
      // when they fire one, and what its body says when it is ghosted.
   static void initPersistFields();
   enum { ExplodeMask = Parent::NextFreeMask, BounceMask = ExplodeMask << 1 };
   void getT2Body(T2Layout::Body *body, bool isInitial, U32 mask,
                  NetConnection *conn) const;

      /// Where a script put it and which way it was aimed, held until onAdd
      /// so the two arrive together however the fields were written.
   Point3F mInitialPosition;
   VectorF mInitialDirection;
   S32     mSourceSlotField;

   DECLARE_CONOBJECT(ProjectileT2);
};

IMPLEMENT_CONOBJECT(ProjectileT2);

// HH: Added for Tribes 2 compatibility. A weapon's script fires one by making
// it and stating these: `new (%data.projectileType)() { dataBlock = ...;
// initialDirection = %obj.getMuzzleVector(%slot); initialPosition =
// %obj.getMuzzlePoint(%slot); sourceObject = %obj; sourceSlot = %slot; }`.
// Without them a fired projectile sat at the origin with no flight.
void ProjectileT2::initPersistFields()
{
   Parent::initPersistFields();

   addField("initialPosition",  TYPEID< Point3F >(),
      Offset(mInitialPosition, ProjectileT2),
      "Where it starts, which is the muzzle point of what fired it.");
   addField("initialDirection", TYPEID< Point3F >(),
      Offset(mInitialDirection, ProjectileT2),
      "And the way it was aimed.");
   addField("sourceObject",     TYPEID< S32 >(),
      Offset(mSourceObject, ProjectileT2),
      "What fired it, which it does not hit on the way out.");
   addField("sourceSlot",       TYPEID< S32 >(),
      Offset(mSourceSlotField, ProjectileT2),
      "The image slot it was fired from.");
}

// HH: Added for Tribes 2 compatibility. A projectile's body says where it
// started and which way, and a client works the speed out of the datablock.
void ProjectileT2::getT2Body(T2Layout::Body *body, bool isInitial, U32 mask,
                             NetConnection *conn) const
{
   Parent::getT2Body(body, isInitial, mask, conn);

   body->hasRotation = false;
   body->hasScale = false;
   body->flightWords = true;

   // What went off is the impact arm. A linear projectile's reader takes its
   // position for the end and explodes it there; an initial body of a linear
   // one that went off first says the same, so the client never flies it.
   // HH: Modified for Tribes 2 compatibility. A grenade's family names the
   // detonation as its explode words: the grenade's own position, which an
   // armed hit moved to the hit point, and the surface it hit
   // (GrenadeProjectile::packUpdate 0x00635fb0).
   if(mExploded)
   {
      body->hasImpactNormal = true;
      body->impactNormal = mImpactNormal;
      if(!mGrenadeFamily)
      {
         body->hasPosition = true;
         body->position = mExplodeAt;
         return;
      }
      body->hasExplodePoint = true;
      body->explodePoint = mPosition;
   }

   if(isInitial)
   {
      // HH: Modified for Tribes 2 compatibility. A grenade's first body
      // opens with where it is, how fast it goes and the ticks it has flown,
      // as they are when the body goes out, even once it has gone off, with
      // the detonation inside it (0x00635c93, 0x00635d1c, 0x00635d50). Only
      // a grenade counts its ticks; the rest of its family says its launch.
      const bool now = mGrenadeFlight || mExploded;
      body->hasPosition = true;
      body->position = now ? mPosition : mStart;
      if(mGrenadeFlight)
      {
         body->hasCurrTick = true;
         body->currTick = mTicks;
      }

      // A grenade's family says its launch as a velocity, which the reader
      // flies as a bouncing body; a linear one says its direction and the
      // client takes the speed from the datablock.
      if(mGrenadeFamily)
      {
         body->hasVelocity = true;
         body->velocity = now ? mVelocity : mLaunchVelocity;

         // HH: Added for Tribes 2 compatibility. Whether it crossed water
         // before this went out (GrenadeProjectile::packUpdate 0x00635ecf).
         body->quickSplash = mQuickSplash;
         mInitialSent = true;
      }
      else
      {
         body->hasDirection = !mInitialDirection.isZero();
         body->direction = mInitialDirection;
      }

      // The shooter is left out of its own shot until the connection has
      // ghosted it, which is what the reader's source covers.
      const S32 ghost = launchSourceGhost(mSourceObject, conn);
      if(ghost >= 0)
      {
         body->hasSourceObject = true;
         body->sourceObject = U32(ghost);
         body->sourceSlot = U32(mSourceSlotField);
      }
   }
   else if(mGrenadeFamily && (mask & BounceMask))
   {
      // HH: Added for Tribes 2 compatibility. After it comes off a shape, a
      // grenade's flight as it is now, which goes out ahead of a detonation
      // in the same update (GrenadeProjectile::packUpdate 0x00635ee7).
      body->hasPosition = true;
      body->position = mPosition;
      body->hasVelocity = true;
      body->velocity = mVelocity;
   }
}

ConsoleDocClass( ProjectileT2,
   "@brief A Tribes 2 projectile, flown by the client that was told of it.\n\n"
   "@internal" );

ProjectileT2::ProjectileT2()
   : mInitialPosition(0.0f, 0.0f, 0.0f),
     mInitialDirection(0.0f, 0.0f, 0.0f),
     mSourceSlotField(0),
     mData(NULL),
     mSound(NULL),
     mShapeInstance(NULL),
     mAmbientThread(NULL),
     mFlightThread(NULL),
     mMaintainSeq(-1),
     mStart(0.0f, 0.0f, 0.0f),
     mPosition(0.0f, 0.0f, 0.0f),
     mVelocity(0.0f, 0.0f, 0.0f),
     mLaunchVelocity(0.0f, 0.0f, 0.0f),
     mNeedsSpeed(false),
     mLineTicks(0),
     mSegHit(false),
     mSegEndMs(0),
     mSegEnd(0.0f, 0.0f, 0.0f),
     mSegNormal(0.0f, 0.0f, 1.0f),
     mSegObject(0),
     mSegObjectMask(0),
     mBounces(false),
     mTrail(__FILE__, __LINE__),
     mTrailAt(0.0f, 0.0f, 0.0f),
     mBoxReach(0.0f),
     mSinceTrail(0.0f),
     mFlares(__FILE__, __LINE__),
     mAge(0.0f),
     mCatchUp(0.0f),
     mFlying(false),
     mExploded(false),
     mMarks(false),
     mImpactNormal(0.0f, 0.0f, 1.0f),
     mExplodeAt(0.0f, 0.0f, 0.0f),
     mPendingHit(false),
     mPendingTarget(0),
     mEmitAt(0.0f, 0.0f, 0.0f),
     mEmitMS(0.0f),
     mSourceObject(0),
     mVehicleObject(0),
     mNoSourceHit(0.0f),
     mLight(NULL)
{
   mStopsOnDamageable = false;
   mGrenadeFamily = false;
   mGrenadeFlight = false;
   mFlare = false;
   mSeekers = 0;
   mTicks = 0;
   mArmTick = 0;
   mEndTick = ~U32(0);
   mInWater = false;
   mQuickSplash = false;
   mInitialSent = false;
   mRetireTicks = -1;
   mTypeMask |= ProjectileObjectType;
}

ProjectileT2::~ProjectileT2()
{
   delete mShapeInstance;
   SAFE_DELETE(mLight);
}

Vector<ProjectileT2 *> ProjectileT2::smFlares;

/// HH: Added for Tribes 2 compatibility. What a projectile inherits from
/// what fired it (Projectile::onAdd 0x00631d38): the firer's velocity (its
/// vehicle's, if it rides one) times velInheritFactor, kept as a way and a
/// whole number of metres a second, rounded.
static U32 inheritT2(SceneObject *source, SceneObject *vehicle, F32 factor,
                     VectorF *way)
{
   typedef retailMathT2::Real Real;
   way->set(0.0f, 0.0f, 0.0f);
   ShapeBase *shape = dynamic_cast<ShapeBase *>(vehicle ? vehicle : source);
   if(!shape)
      return 0;
   const Point3F v = shape->getVelocity();
   const VectorF iv(F32(Real(v.x) * factor), F32(Real(v.y) * factor),
                    F32(Real(v.z) * factor));
   const F32 speed = retailMathT2::sqrtF(Real(iv.y) * iv.y + Real(iv.x) * iv.x +
                                         Real(iv.z) * iv.z);
   const U32 whole = U32(S64(Real(0.5f) + speed));
   if(whole)
   {
      const Real f = Real(1.0f) / speed;
      way->set(F32(iv.x * f), F32(iv.y * f), F32(iv.z * f));
   }
   return whole;
}

bool ProjectileT2::onAdd()
{
   if(!Parent::onAdd())
      return false;

   mObjBox.minExtents.set(-0.5f, -0.5f, -0.5f);
   mObjBox.maxExtents.set( 0.5f,  0.5f,  0.5f);

   // HH: Added for Tribes 2 compatibility. A server's scripts make one and
   // state where it starts and which way it was aimed; a client is told the
   // same two in the body. Either way the flight starts from them.
   if(isServerObject() && !mInitialDirection.isZero())
   {
      mStart = mPosition = mInitialPosition;

      // HH: Added for Tribes 2 compatibility.
      // A grenade's family starts 15 cm back along the line it was aimed
      // (0x006343a0), so its first tick reaches 15 cm short of a linear
      // projectile's.
      if(mGrenadeFamily && mInitialDirection.len() > 0.0001f)
      {
         VectorF back = mInitialDirection;
         back.normalize();
         mStart = mPosition = mInitialPosition - back * 0.15f;
      }

      mTrailAt = mEmitAt = mStart;
      mVelocity = mInitialDirection;
      mNeedsSpeed = true;
      mBounces = mGrenadeFamily;
      mFlying = true;

      // The shooter is left out of its own shot for the first seven ticks, as
      // a client has it from the body. The muzzle can sit inside the shooter.
      mNoSourceHit = 7.0f * TickSec;

      // HH: Added for Tribes 2 compatibility. A grenade is armed once past
      // its arming delay in whole ticks, and deleted on the tick its
      // lifetime runs out (GrenadeProjectile::onAdd 0x00634186).
      if(mGrenadeFlight && mData)
      {
         mArmTick = T2Layout::t2TickMs(mData->armingDelayMS, 250) / 32;
         mEndTick = U32(mData->lifetimeMS) >> 5;
      }

      MatrixF mat(true);
      mat.setPosition(mPosition);
      setTransform(mat);
   }

   resetWorldBox();
   addToScene();

   // HH: Added for Tribes 2 compatibility. A server's flares are kept in a
   // set, where seekers look for them.
   if(isServerObject() && mFlare)
      smFlares.push_back(this);

   // The launch processTick makes is worked out here, once the object has the
   // container the water test needs, so a body can say it before the first tick.
   if(isServerObject() && mNeedsSpeed && mData)
   {
      SceneContainer *container = getContainer();
      const F32 speed =
         mData->launchSpeed(container && isInWaterT2(container, mPosition));
      if(mGrenadeFlight)
      {
         // HH: Added for Tribes 2 compatibility. A grenade leaves at its aim
         // as given times its muzzle velocity, with what it inherits on top,
         // and starts 15 cm back along that (GrenadeProjectile::onAdd
         // 0x006341ed..0x006343d9).
         typedef retailMathT2::Real Real;
         SceneObject *source = NULL;
         SceneObject *vehicle = NULL;
         if(mSourceObject)
            Sim::findObject(mSourceObject, source);
         if(mVehicleObject)
            Sim::findObject(mVehicleObject, vehicle);
         VectorF way;
         const Real whole = inheritT2(source, vehicle, mData->velInheritFactor, &way);
         VectorF v(F32(Real(mInitialDirection.x) * speed),
                   F32(Real(mInitialDirection.y) * speed),
                   F32(Real(mInitialDirection.z) * speed));
         v.set(F32(way.x * whole + v.x), F32(way.y * whole + v.y),
               F32(way.z * whole + v.z));
         mVelocity = mLaunchVelocity = v;
         mNeedsSpeed = false;

         VectorF n = v;
         F32 len = 0.0f;
         if(!retailMathT2::isZero(n))
            len = retailMathT2::sqrtF(Real(n.y) * n.y + Real(n.x) * n.x + Real(n.z) * n.z);
         if(len > 0.0001)
         {
            const F32 f = F32(1.0 / Real(len));
            n.set(n.x * f, n.y * f, n.z * f);
         }
         mPosition.set(F32(mInitialPosition.x - Real(n.x) * 0.15f),
                       F32(mInitialPosition.y - Real(n.y) * 0.15f),
                       F32(mInitialPosition.z - Real(n.z) * 0.15f));
         mStart = mPosition;
         mTrailAt = mEmitAt = mStart;
         MatrixF mat(true);
         mat.setPosition(mPosition);
         setTransform(mat);
      }
      else if(mGrenadeFamily)
         mLaunchVelocity = mInitialDirection * speed;
      else
      {
         // HH: Added for Tribes 2 compatibility. A server flies a linear one
         // along its direction as a 14-bit normal, the one its clients read,
         // at the datablock's speed (LinearProjectile 0x0062c5f1).
#ifdef OT_RETAIL_X87_PHYSICS
         const Point3F dir = retailMathT2::dumbDownNormal(mInitialDirection, 14);
#else
         const Point3F dir = BitStream::dumbDownNormal(mInitialDirection, 14);
#endif
         mLaunchVelocity.set(F32(dir.x * speed), F32(dir.y * speed),
                             F32(dir.z * speed));
         mVelocity = mLaunchVelocity;
         mNeedsSpeed = false;
         setupLine();
      }
   }

      // Nothing else moves it: the flight happens here, on a server as well
      // as on a client, because a server's own copy is what goes off and
      // damages what it reaches.
   setProcessTick(true);

   return true;
}

void ProjectileT2::onRemove()
{
   SFX_DELETE(mSound);

   for(S32 i = smFlares.size() - 1; i >= 0; i--)
      if(smFlares[i] == this)
         smFlares.erase(i);

      // What it has already trailed is left to clear on its own.
   if(bool(mEmitter))
      mEmitter->deleteWhenEmpty();
   mEmitter = NULL;
   if(bool(mBubbleEmitter))
      mBubbleEmitter->deleteWhenEmpty();
   mBubbleEmitter = NULL;

   removeFromScene();
   Parent::onRemove();
}

bool ProjectileT2::onNewDataBlock(GameBaseData *dptr, bool reload)
{
   mData = dynamic_cast<ProjectileDataT2 *>(dptr);
   if(!mData || !Parent::onNewDataBlock(dptr, reload))
      return false;

   SFX_DELETE(mSound);
   if(isClientObject() && mData->soundId)
   {
      SFXTrack *track = NULL;
      if(Sim::findObject(mData->soundId, track))
         mSound = SFX->createSource(track, &getTransform());
   }

   if(bool(mEmitter))
      mEmitter->deleteWhenEmpty();
   if(bool(mBubbleEmitter))
      mBubbleEmitter->deleteWhenEmpty();

   mEmitter = createEmitter(mData->baseEmitterId);
   mBubbleEmitter = createEmitter(mData->bubbleEmitterId);

   if(mData->hasLight)
      mTypeMask |= LightObjectType;
   else
      mTypeMask &= ~LightObjectType;

   delete mShapeInstance;
   mShapeInstance = NULL;

   mAmbientThread = NULL;
   mFlightThread = NULL;
   mMaintainSeq = -1;

   mFlares.clear();
   mFlareTexture = NULL;
   if(isClientObject() && mData->numFlares && mData->boltTexture[0].isNotEmpty())
   {
      mFlareTexture.set(String("textures/") + mData->boltTexture[0],
                        &GFXDefaultStaticDiffuseProfile, "ProjectileT2");
      mFlares.setSize(mData->numFlares);
      for(U32 i = 0; i < mFlares.size(); i++)
         spawnFlare(mFlares[i]);
   }

   if(bool(mData->mShape))
   {
      mShapeInstance = new TSShapeInstance(mData->mShape, isClientObject());
      mObjBox = mData->mShape->bounds;
      resetWorldBox();
      mBoxReach = 0.0f;

         // The spin of a disc is in the shape, not in the transform: it
         // carries Ambient, Activate and Maintain, and a projectile that
         // plays none of them is a frozen frame of itself.
      mAmbientThread = startThread("ambient");
      mMaintainSeq = mData->mShape->findSequence("maintain");
      mFlightThread = startThread("activate");
      if(!mFlightThread && mMaintainSeq >= 0)
         mFlightThread = startThread("maintain");
   }
   else
   {
      for(U32 i = 0; i < 2; i++)
         if(mData->boltTexture[i].isNotEmpty())
            mTexture[i].set(String("textures/") + mData->boltTexture[i],
                            &GFXDefaultStaticDiffuseProfile, "ProjectileT2");

         // A bolt is drawn five metres long and trails a fifth of a second
         // behind itself, and none of that is inside a box the size of the
         // point it is at -- which would have the scene cull the lot.
      mBoxReach = getMax(mData->scale.x * mData->scale.y * 0.5f,
                         mData->blurLifetime *
                         getMax(mData->launchSpeed(false),
                                mData->launchSpeed(true))) + 1.0f;
      mObjBox.minExtents.set(-mBoxReach, -mBoxReach, -mBoxReach);
      mObjBox.maxExtents.set( mBoxReach,  mBoxReach,  mBoxReach);
      resetWorldBox();
   }

   return true;
}

TSThread *ProjectileT2::startThread(const char *name)
{
   const S32 seq = mData->mShape->findSequence(name);
   if(seq < 0)
      return NULL;

   TSThread *thread = mShapeInstance->addThread();
   mShapeInstance->setTimeScale(thread, 1.0f);
   mShapeInstance->setSequence(thread, seq, 0.0f);
   return thread;
}

ParticleEmitter *ProjectileT2::createEmitter(U32 dataId)
{
   ParticleEmitterData *data = NULL;
   if(!isClientObject() || !dataId || !Sim::findObject(dataId, data))
      return NULL;

   ParticleEmitter *emitter = new ParticleEmitter;
   emitter->onNewDataBlock(data, false);
   if(emitter->registerObject())
      return emitter;

   Con::warnf("ProjectileT2: %s could not register its emitter.",
              mData->getName());
   delete emitter;
   return NULL;
}

/// Water is any liquid but lava, which is the test retail makes of the
/// water blocks a point is in (0x00632cd0).
static bool isInWaterT2(SceneContainer *container, const Point3F &point)
{
   Vector<SceneObject *> found;
   const Point3F reach(0.01f, 0.01f, 0.01f);
   container->findObjectList(Box3F(point - reach, point + reach),
                             WaterObjectType, &found);

   for(U32 i = 0; i < found.size(); i++)
   {
      WaterObject *water = dynamic_cast<WaterObject *>(found[i]);
      if(water && water->isUnderwater(point) &&
         !WaterBlock::isLava(dAtoi(water->getLiquidType())))
         return true;
   }

   return false;
}

void ProjectileT2::onT2BodyRead(const T2Layout::Body &body)
{
   Parent::onT2BodyRead(body);

   if(body.hasSourceObject)
   {
      NetConnection *conn = NetConnection::getConnectionToServer();
      NetObject *obj = conn ? conn->resolveGhost(S32(body.sourceObject))
                            : NULL;
      mSourceObject = obj ? obj->getId() : 0;
      mNoSourceHit = 7.0f * TickSec;
   }

   if(body.hasVehicleObject)
   {
      NetConnection *conn = NetConnection::getConnectionToServer();
      NetObject *obj = conn ? conn->resolveGhost(S32(body.vehicleObject))
                            : NULL;
      mVehicleObject = obj ? obj->getId() : 0;
   }

   if(body.hasCurrTick)
      mAge = F32(body.currTick) * TickSec;

   if(body.hasPosition)
   {
      if(!mFlying && !body.hasCurrTick)
         mAge = 0.0f;

      mStart = mPosition = body.position;
      if(mTrail.empty())
         mTrailAt = body.position;
      if(!mFlying)
         mEmitAt = body.position;

      if(body.hasVelocity)
      {
         mVelocity = body.velocity;
         mNeedsSpeed = false;
         mBounces = true;
         mFlying = true;
      }
      else if(body.hasDirection)
      {
         mVelocity = body.direction;
         mNeedsSpeed = true;
         mBounces = false;
         mFlying = true;

         mCatchUp = body.hasCurrTick ? F32(body.currTick) * 0.032f : 0.0f;
      }
      else if(!body.hasExplodePoint)
      {
         mFlying = false;
         if(body.hasImpactNormal)
            mImpactNormal = body.impactNormal;
         explode();
      }
   }

   if(body.hasExplodePoint)
   {
      mPosition = body.explodePoint;
      if(body.hasImpactNormal)
         mImpactNormal = body.impactNormal;
      mFlying = false;
      explode();
   }
}

/// What retail's client does with the body that ends a projectile: play the
/// datablock's explosion where it ended (projectile.cc 0x00632530 and
/// Projectile::explode).
void ProjectileT2::explode()
{
   explodeAt(mPosition);
}

void ProjectileT2::explodeAt(const Point3F &at)
{
   if(mExploded)
      return;

   mExploded = true;

   // The explosion goes to the ghosts in a body of its own. Without it a
   // client flies on with its own copy past the point the server stopped it.
   // A server's goes off a centimetre out of what stopped it (0x0062dc9f), so
   // the splash's sight lines do not start inside that surface. That point
   // is the explosion's own: the object stays where its flight left it.
   mExplodeAt = at;
   if(isServerObject())
   {
#ifdef OT_RETAIL_X87_PHYSICS
      // Each part rounded once, the normal's share left on the x87
      // (0x0062dca2).
      typedef long double Real;
      mExplodeAt.set(F32(Real(mImpactNormal.x) * 0.01f + at.x),
                     F32(Real(mImpactNormal.y) * 0.01f + at.y),
                     F32(Real(mImpactNormal.z) * 0.01f + at.z));
#else
      mExplodeAt += mImpactNormal * 0.01f;
#endif
      setMaskBits(ExplodeMask);
   }

   // HH: Added for Tribes 2 compatibility. The damage is the script's, and a
   // server is the only end that deals it: ProjectileData::onExplode calls
   // RadiusExplosion, which searches for what is near and damages it.
   if(isServerObject() && mData)
      mData->explodeCallback(this, mExplodeAt, 1.0f);

      // The mark it leaves goes down where it went off (0x0062d9dc), facing
      // out of the surface it hit.
   if(mMarks && mData && mData->decal && gDecalManagerT2)
      gDecalManagerT2->addDecal(mExplodeAt, mImpactNormal, mData->decal);

   ExplosionData *data = NULL;
   if(!mData || !mData->explosionId ||
      !Sim::findObject(mData->explosionId, data) || !data)
      return;

   Explosion *blast = new Explosion;
   blast->onNewDataBlock(data, false);

   MatrixF mat(true);
   mat.setPosition(mExplodeAt);
   blast->setTransform(mat);
   blast->setInitialState(mExplodeAt, mImpactNormal);

   if(!blast->registerObject())
   {
      Con::warnf("ProjectileT2: %s could not register its explosion.",
                 mData->getName());
      delete blast;
   }
}

// HH: Added for Tribes 2 compatibility. A server flies its own copy a tick at
// a time, which is what goes off and damages what it reaches -- a client's
// copy is the one that is seen, and that flies in advanceTime a frame at a
// time. The flight itself is the same step().
void ProjectileT2::processTick(const Move *move)
{
   Parent::processTick(move);

   if(!isServerObject() || !mData)
      return;

   // What has gone off stays a few ticks, so its explosion is packed into an
   // update before the object is deleted and the ghost with it.
   if(!mFlying)
   {
      if(mRetireTicks >= 0 && --mRetireTicks < 0)
         safeDeleteObject();
      return;
   }

   if(mPendingHit)
   {
      endFlight();
      retire();
      return;
   }

   if(mNeedsSpeed)
   {
      mVelocity *= mData->launchSpeed(isInWaterT2(getContainer(), mPosition));
      mNeedsSpeed = false;
   }

   // HH: Added for Tribes 2 compatibility. A linear one follows its line
   // to where it first meets the world (LinearProjectile::processTick
   // 0x0062e010).
   if(!mGrenadeFamily)
   {
      stepLine();
      MatrixF mat(true);
      headingMatrixT2(&mat, mVelocity);
      mat.setPosition(mPosition);
      setTransform(mat);
      if(!mFlying)
         retire();
      return;
   }

   // HH: Added for Tribes 2 compatibility. A grenade's own flight.
   if(mGrenadeFlight)
   {
      stepGrenade();
      return;
   }

   // HH: Modified for Tribes 2 compatibility.
   // Retail flies a projectile 32 ms a tick, the tick's own length, where the
   // engine's TickSec is 1/32 s (0x00634419 and 0x006367a3 multiply by 32 ms
   // and 0.032 s).
   const F32 tickSec = F32(TickMs) * 0.001f;

   mAge += tickSec;

   // One that runs out of life goes off where it is if its datablock says so,
   // and otherwise simply stops being.
   if(mData->lifetimeMS && mAge * 1000.0f > F32(mData->lifetimeMS))
   {
      mFlying = false;
      if(mData->explodeOnDeath)
         explode();
      retire();
      return;
   }

   step(tickSec);

   MatrixF mat(true);
   headingMatrixT2(&mat, mVelocity);
   mat.setPosition(mPosition);
   setTransform(mat);

   // step() ends the flight where it hit something, and the explosion with it;
   // the object is kept for the ticks it takes that to reach the ghosts.
   if(!mFlying)
      retire();
}

/// Ticks a server keeps what has gone off, which covers an update's send.
static const S32 sRetireTicks = 16;

void ProjectileT2::retire()
{
   mRetireTicks = sRetireTicks;
}

void ProjectileT2::advanceTime(F32 dt)
{
   Parent::advanceTime(dt);

   if(dt <= 0.0f)
      return;

      // The trail outlives the bolt: retail keeps the object a blurLifetime
      // past the explosion so what is left of it fades out rather than going
      // with it.
   ageTrail(dt);

   if(mSound)
   {
      if(mExploded || !mFlying)
         mSound->stop();
      else
      {
         if(!mSound->isPlaying())
            mSound->play();

         mSound->setVelocity(mVelocity);
         mSound->setTransform(getRenderTransform());
      }
   }

   if(!mFlying)
      return;

   if(mNeedsSpeed)
   {
      mVelocity *= mData->launchSpeed(isInWaterT2(getContainer(), mPosition));
      mNeedsSpeed = false;

      if(mCatchUp > 0.0f)
      {
         mPosition = mStart + mVelocity * mCatchUp;
         mTrailAt = mEmitAt = mPosition;
         mCatchUp = 0.0f;
      }
   }

   mAge += dt;

      // Each flare is replaced as soon as it has run out (0x0063df30).
   for(U32 i = 0; i < mFlares.size(); i++)
   {
      mFlares[i].age += dt;
      if(mFlares[i].age > mFlares[i].life)
         spawnFlare(mFlares[i]);
   }

   if(mData->lifetimeMS && mAge * 1000.0f > F32(mData->lifetimeMS))
   {
      mFlying = false;
      return;
   }

   step(dt);

      // The smoke runs from where the last of it was laid to where the
      // flight has got, backwards along it: Projectile::emitParticles
      // (0x00632530), which GrenadeProjectile calls a tick at a time
      // (0x006359a6). Here it is a frame at a time, so the milliseconds a
      // frame leaves over are kept for the next.
      // Under water the smoke stops and the bubbles, if there are any,
      // rise straight up instead (0x0063597e, 0x00636a48).
   if(bool(mEmitter) || bool(mBubbleEmitter))
   {
      mEmitMS += dt * 1000.0f;
      const U32 ms = U32(mEmitMS);
      if(ms)
      {
         const bool inWater = isInWaterT2(getContainer(), mPosition);
         ParticleEmitter *emitter = inWater ? mBubbleEmitter : mEmitter;

         VectorF axis = -mVelocity;
         if(inWater || axis.isZero())
            axis.set(0.0f, 0.0f, 1.0f);
         else
            axis.normalize();

         if(emitter)
            emitter->emitParticles(mEmitAt, mPosition, axis, mVelocity, ms);
         mEmitAt = mPosition;
         mEmitMS -= F32(ms);
      }
   }

      // One length of trail per tick, which is where retail lays one -- the
      // flight here is per frame, and a length a frame would be four of them
      // for every one of its.
   mSinceTrail += dt;
   if(mData->blurLifetime > 0.0f && mSinceTrail >= TickSec)
   {
      mTrail.increment();
      Trail &t = mTrail.last();
      t.from = mTrailAt;
      t.to = mPosition;
      t.ageFrom = t.ageTo = 0.0f;
      mTrailAt = mPosition;
      mSinceTrail = 0.0f;
   }

   MatrixF mat(true);
   headingMatrixT2(&mat, mVelocity);
   mat.setPosition(mPosition);
   setTransform(mat);

   if(!mShapeInstance)
      return;

      // Activate runs once and hands over to Maintain, which is the one that
      // keeps going for as long as the projectile is in the air.
   if(mFlightThread && mMaintainSeq >= 0 &&
      (S32)mShapeInstance->getSequence(mFlightThread) != mMaintainSeq &&
      mShapeInstance->getTime(mFlightThread) + dt >
         mShapeInstance->getDuration(mFlightThread))
      mShapeInstance->setSequence(mFlightThread, mMaintainSeq, 0.0f);

   mShapeInstance->advanceTime(dt);
}

/// Retail casts a projectile's ray against two masks it ors together: the
/// static half at 0x007abf60, which a force field is in next to static
/// objects, terrain and interiors, and the half at 0x007abf64 of everything
/// a projectile can damage -- players, vehicles, turrets, damageable items,
/// sensors, stations and generators, which are all shapes here.
static const U32 sProjectileStaticMask =
   StaticObjectType | TerrainObjectType | InteriorObjectType |
   ForceFieldObjectType;

static const U32 sProjectileDamageableMask =
   StaticShapeObjectType | PlayerObjectType | VehicleObjectType |
   ItemObjectType;

/// Terrain and interiors carry StaticShapeObjectType here as well as their
/// own, so the world has to be taken back out of the damageable half.
static const U32 sProjectileWorldMask =
   TerrainObjectType | InteriorObjectType;

static const U32 sProjectileCollisionMask =
   sProjectileStaticMask | sProjectileDamageableMask;

/// Age every length of the trail from both ends and drop the ones that have
/// run out, which is GrenadeBlur's advance at 0x00698380 and the pass after it
/// at 0x006983d0.
void ProjectileT2::ageTrail(F32 dt)
{
   if(mTrail.empty())
      return;

   for(U32 i = 0; i < mTrail.size(); i++)
   {
      mTrail[i].ageFrom += dt;
      mTrail[i].ageTo += dt;
   }

   while(!mTrail.empty() && mTrail.first().ageTo >= mData->blurLifetime)
      mTrail.pop_front();
}

/// One step of the flight of a grenade -- which a blaster bolt is underneath,
/// at no gravity and very nearly all of its speed kept. Both the bounce and
/// the rule that ends it are GrenadeProjectile's: the reflect, the tangent
/// rubbed off by friction and the elasticity at 0x00635001, and the test at
/// 0x00634e0f that bounces only while the projectile is younger than its
/// arming delay and goes off on the first thing it touches after that.
/// What a server's linear one damages it finds with a ray of its own each
/// tick (0x0062dac0, mask 0x78214000).
static const U32 sLineDamageableMask =
   PlayerObjectType | VehicleObjectType | TurretObjectType |
   DamagableItemObjectType | SensorObjectType | StationObjectType |
   GeneratorObjectType;

/// HH: Added for Tribes 2 compatibility. Where a server's linear one first
/// meets the world is worked out once as it starts, along its whole
/// lifetime's line, against the static world (0x0062c856, mask 0x10d): the
/// time in whole milliseconds, the point, the normal and what it met. With
/// nothing met it ends where its lifetime does, facing back along its line.
void ProjectileT2::setupLine()
{
   mStart = mPosition;
   const F32 life = F32(F64(mData->lifetimeMS) * 0.001);
   Point3F end;
#ifdef OT_RETAIL_X87_PHYSICS
   typedef long double Real;
   end.set(F32(Real(mVelocity.x) * life + mStart.x),
           F32(Real(mVelocity.y) * life + mStart.y),
           F32(Real(mVelocity.z) * life + mStart.z));
#else
   end = mStart + mVelocity * life;
#endif

   RayInfo info;
   SceneContainer *container = getContainer();
   disableCollision();
   const bool hit = container && container->castRay(mStart, end, sProjectileStaticMask, &info);
   enableCollision();

   mSegHit = hit;
   if(hit)
   {
#ifdef OT_RETAIL_X87_PHYSICS
      mSegEndMs = U32(S64(Real(mData->lifetimeMS) * info.t));
#else
      mSegEndMs = U32(S64(F64(mData->lifetimeMS) * info.t));
#endif
      mSegEnd = info.point;
      mSegNormal = info.normal;
      mSegObject = info.object ? info.object->getId() : 0;
      mSegObjectMask = info.object ? info.object->getTypeMask() : 0;
   }
   else
   {
      mSegEndMs = mData->lifetimeMS;
      mSegEnd = end;
      mSegNormal = mVelocity;
      mSegNormal.normalize();
      mSegNormal = -mSegNormal;
      mSegObject = 0;
      mSegObjectMask = 0;
   }
}

/// 0x0062f790: 32 ms a tick along the line, worked out afresh from where it
/// started, and held at the world once past it.
Point3F ProjectileT2::lineAt(U32 ticks) const
{
   const U32 ms = ticks * 32;
   if(ms > mSegEndMs)
      return mSegEnd;
#ifdef OT_RETAIL_X87_PHYSICS
   typedef long double Real;
   const Real t = Real(U64(ms)) * 0.001f;
   return Point3F(F32(Real(mStart.x) + mVelocity.x * t),
                  F32(Real(mStart.y) + mVelocity.y * t),
                  F32(Real(mStart.z) + mVelocity.z * t));
#else
   return mStart + mVelocity * (F32(ms) * 0.001f);
#endif
}

/// LinearProjectile::processTick (0x0062e010): once the tick before has
/// passed the time it meets the world, it goes off there (or, meeting
/// nothing, where its lifetime ends if its datablock says so); until then
/// each tick's ray looks for something it can damage on the way to where
/// its line puts it, and it goes off on what it finds.
void ProjectileT2::stepLine()
{
   mLineTicks++;

   if((mLineTicks - 1) * 32 >= mSegEndMs)
   {
      mFlying = false;
      if(mSegHit && (mSegObjectMask & sProjectileWorldMask))
         mMarks = true;
      if(mSegHit || mData->explodeOnDeath)
      {
         mPosition = mSegEnd;
         mImpactNormal = mSegNormal;
         ShapeBase *shape = NULL;
         if(mSegHit && mSegObject && Sim::findObject(mSegObject, shape))
            mData->collisionCallback(this, shape, 1.0f, mSegEnd, mSegNormal);
         explodeAt(mSegEnd);
      }
      return;
   }

   const Point3F from = mPosition;
   const Point3F to = lineAt(mLineTicks);

   SceneObject *source = NULL;
   SceneObject *vehicle = NULL;
   if(mNoSourceHit > 0.0f)
   {
      mNoSourceHit -= F32(TickMs) * 0.001f;
      if(mSourceObject)
         Sim::findObject(mSourceObject, source);
      if(mVehicleObject)
         Sim::findObject(mVehicleObject, vehicle);
   }
   if(source)
      source->disableCollision();
   if(vehicle)
      vehicle->disableCollision();
   RayInfo info;
   disableCollision();
   const bool hit = getContainer()->castRay(from, to, sLineDamageableMask, &info);
   enableCollision();
   if(source)
      source->enableCollision();
   if(vehicle)
      vehicle->enableCollision();

   if(!hit)
   {
      mPosition = to;
      return;
   }

   // It goes to what it hit before the scripts hear of it (0x0062e2b6).
   mPosition = info.point;
   mImpactNormal = info.normal;
   mFlying = false;
   MatrixF mat(true);
   mat.setPosition(info.point);
   setTransform(mat);
   ShapeBase *shape = dynamic_cast<ShapeBase *>(info.object);
   if(shape)
      mData->collisionCallback(this, shape, 1.0f, info.point, info.normal);
   explodeAt(info.point);
}

/// HH: Added for Tribes 2 compatibility. Whether a grenade's way from a to b
/// crosses a water surface (0x00636840): one end in water and the other out,
/// and a cast a metre past both ends meets the water.
bool ProjectileT2::crossesWater(const Point3F &a, const Point3F &b)
{
   SceneContainer *container = getContainer();
   if(!container || isInWaterT2(container, a) == isInWaterT2(container, b))
      return false;
   VectorF d(b.x - a.x, b.y - a.y, b.z - a.z);
   if(retailMathT2::isZero(d))
      return false;
   d.normalize();
   RayInfo info;
   return container->castRay(Point3F(a.x - d.x, a.y - d.y, a.z - d.z),
                             Point3F(b.x + d.x, b.y + d.y, b.z + d.z),
                             WaterObjectType, &info);
}

/// HH: Added for Tribes 2 compatibility.
/// A server's grenade for a tick, as GrenadeProjectile::processTick flies it
/// (0x00634910): gravity (and water's drag) into the velocity, then 32 ms of
/// it; lava on the way sets it off; up to five legs, each bounce flying the
/// rest of the tick from 5 cm off the surface, until what it hits once armed
/// sets it off there. Five bounces in a tick leave it where it started.
/// With OT_RETAIL_X87_PHYSICS the rounding is retail's too.
void ProjectileT2::stepGrenade()
{
#ifdef OT_RETAIL_X87_PHYSICS
   typedef long double GReal;
#else
   typedef F64 GReal;
#endif
   // The tick is counted first (Projectile::processTick 0x006324af); the
   // shooter is left out while seven less the ticks flown is not yet none.
   mTicks++;
   mAge += F32(TickMs) * 0.001f;
   if(mEndTick != ~U32(0) && mTicks >= mEndTick)
   {
      mFlying = false;
      safeDeleteObject();
      return;
   }

   // The next state (0x00636670): the acceleration a float, gravity's share
   // at 0.4905 of the world's in a double; in water a drag of 15 times the
   // datablock's against the velocity. The velocity moves first, then the
   // position by it, 0.032 s each.
   F32 accel[3] = { 0.0f, 0.0f,
                    F32(mData->gravityMod * (GReal(gWorldGravity) * 0.4905)) };
   if(mData->drag != 0.0f || mData->density != 1.0f)
   {
      mInWater = isInWaterT2(getContainer(), mPosition);
      if(mInWater && mData->drag != 0.0f)
      {
         const GReal k = GReal(15.0f) * mData->drag;
         accel[0] = F32(-mVelocity.x * k + accel[0]);
         accel[1] = F32(-mVelocity.y * k + accel[1]);
         accel[2] = F32(-mVelocity.z * k + accel[2]);
      }
   }
   mVelocity.x = F32(GReal(accel[0]) * 0.032f + mVelocity.x);
   mVelocity.y = F32(GReal(accel[1]) * 0.032f + mVelocity.y);
   mVelocity.z = F32(GReal(accel[2]) * 0.032f + mVelocity.z);
   Point3F start = mPosition;
   Point3F end(F32(GReal(mVelocity.x) * 0.032f + mPosition.x),
               F32(GReal(mVelocity.y) * 0.032f + mPosition.y),
               F32(GReal(mVelocity.z) * 0.032f + mPosition.z));

   SceneObject *source = NULL;
   SceneObject *vehicle = NULL;
   if(mTicks < 7)
   {
      if(mSourceObject)
         Sim::findObject(mSourceObject, source);
      if(mVehicleObject)
         Sim::findObject(mVehicleObject, vehicle);
   }
   if(source)
      source->disableCollision();
   if(vehicle)
      vehicle->disableCollision();
   disableCollision();

   bool armedHit = false;
   RayInfo info;

   // Lava it passes into sets it off where it meets it (0x00634a17).
   bool lava = false;
   if(getContainer()->castRay(start, end, WaterObjectType, &info))
   {
      WaterObject *water = dynamic_cast<WaterObject *>(info.object);
      if(water && WaterBlock::isLava(dAtoi(water->getLiquidType())))
         armedHit = lava = true;
   }

   if(!armedHit)
   {
      F32 rest = 1.0f;
      for(U32 leg = 0; leg < 5; leg++)
      {
         if(F32(mFabs(start.x - end.x)) < 0.0001 &&
            F32(mFabs(start.y - end.y)) < 0.0001 &&
            F32(mFabs(start.z - end.z)) < 0.0001)
         {
            mPosition = end;
            break;
         }

         if(!getContainer()->castRay(start, end,
                                     sProjectileStaticMask | sLineDamageableMask,
                                     &info))
         {
            mPosition = end;
            break;
         }

         // What it hits that is not the world sends its flight again, so
         // its clients see it come off (0x00634e01).
         if(!info.object || !(info.object->getTypeMask() & sProjectileStaticMask))
            setMaskBits(BounceMask);

         if(mTicks > mArmTick)
         {
            armedHit = true;
            break;
         }

         // The bounce (0x00635001): reflected, less friction along the
         // surface, times the elasticity.
         const VectorF n = info.normal;
         const F32 d2 = F32((GReal(mVelocity.y) * n.y + GReal(mVelocity.x) * n.x +
                             GReal(mVelocity.z) * n.z) * 2.0);
         const F32 bz = F32(mVelocity.z - GReal(n.z) * d2);
         const F32 by = F32(mVelocity.y - GReal(n.y) * d2);
         const GReal bx = mVelocity.x - GReal(n.x) * d2;
         const GReal td = GReal(by) * n.y + bx * n.x + GReal(bz) * n.z;
         const F32 friction = mData->friction;
         mVelocity.x = F32(F32(bx) - (bx - n.x * td) * friction);
         mVelocity.y = F32(by - (by - n.y * td) * friction);
         mVelocity.z = F32(bz - (bz - n.z * td) * friction);
         mVelocity *= mData->elasticity;

         // The rest of the tick, from 5 cm off the surface.
         rest = F32((1.0 - GReal(info.t)) * rest);
         start.set(F32(GReal(n.x) * 0.05f + info.point.x),
                   F32(GReal(n.y) * 0.05f + info.point.y),
                   F32(GReal(n.z) * 0.05f + info.point.z));
         const F32 dtRest = F32(GReal(rest) * 0.001 * 32.0);
         end.set(F32(GReal(dtRest) * mVelocity.x + start.x),
                 F32(GReal(dtRest) * mVelocity.y + start.y),
                 F32(start.z + GReal(dtRest) * mVelocity.z));
      }
   }

   // Until its first update has gone out, a crossing of a water surface on
   // the tick's last leg is noted for it (0x0063536d).
   if(!lava && !mInitialSent && crossesWater(start, end))
      mQuickSplash = true;

   enableCollision();
   if(source)
      source->enableCollision();
   if(vehicle)
      vehicle->enableCollision();

   if(armedHit)
   {
      // It goes off where it hit, still, and is deleted 13 ticks on
      // (0x00634e2d, 0x00634fed).
      mPosition = info.point;
      mImpactNormal = info.normal;
      mVelocity.set(0.0f, 0.0f, 0.0f);
      const U32 hitMask = info.object ? info.object->getTypeMask() : 0;
      mMarks = (hitMask & sProjectileWorldMask) != 0;
      mFlying = false;
      MatrixF mat(true);
      mat.setPosition(mPosition);
      setTransform(mat);
      explode();
      mRetireTicks = 12;
      return;
   }

   MatrixF mat(true);
   mat.setPosition(mPosition);
   setTransform(mat);
}

void ProjectileT2::step(F32 dt)
{
      // no gravity of its own holds its line.
   mVelocity.z += gWorldGravity * WorldGravityScale * mData->gravityMod * dt;

   SceneObject *source = NULL;
   SceneObject *vehicle = NULL;
   if(mNoSourceHit > 0.0f)
   {
      mNoSourceHit -= dt;
      if(mSourceObject)
         Sim::findObject(mSourceObject, source);
      if(mVehicleObject)
         Sim::findObject(mVehicleObject, vehicle);
   }

   // HH: Modified for Tribes 2 compatibility.
   // A bounce spends only the part of the tick it took to get there: retail
   // flies the rest from just off the surface, up to five legs a tick
   // (0x00634c0a, the rest of the tick at 0x00635175).
   Point3F from = mPosition;
   F32 rest = 1.0f;
   for(U32 leg = 0; leg < 5; leg++)
   {
      const Point3F to = from + mVelocity * (dt * rest);
      if(mFabs(to.x - from.x) < 0.0001f && mFabs(to.y - from.y) < 0.0001f &&
         mFabs(to.z - from.z) < 0.0001f)
      {
         mPosition = to;
         return;
      }

      if(source)
         source->disableCollision();
      if(vehicle)
         vehicle->disableCollision();

      RayInfo info;
      disableCollision();
      const bool hit = getContainer()->castRay(from, to,
                                               sProjectileCollisionMask, &info);
      enableCollision();

      if(source)
         source->enableCollision();
      if(vehicle)
         vehicle->enableCollision();

      if(!hit)
      {
         mPosition = to;
         return;
      }

      mPosition = info.point;
      mImpactNormal = info.normal;

      const U32 hitMask = info.object ? info.object->getTypeMask() : 0;

         // Only the ground and a building are marked (0x0062e09b, where the
         // mask is Tribes 2's Terrain and Interior); a shot that hits a
         // player, a vehicle or a deployable leaves nothing behind.
      mMarks = (hitMask & sProjectileWorldMask) != 0;

      const bool damageable = (hitMask & sProjectileDamageableMask) != 0 &&
                              (hitMask & sProjectileWorldMask) == 0;

         // A disc goes off on the first thing it touches; a grenade bounces
         // until its arming delay has run and goes off on the first thing
         // after that (0x00634e0f); an energy bolt also goes off on anything
         // it can damage, however young it is (0x0069588e).
      if(!mBounces || mAge * 1000.0f > F32(mData->armingDelayMS) ||
         (mStopsOnDamageable && damageable))
      {
         mPendingTarget = 0;
         if(damageable && info.object)
            mPendingTarget = info.object->getId();

         // HH: Modified for Tribes 2 compatibility.
         // A disc works out when its flight meets what ends it, in whole
         // milliseconds rounded down, and goes off on the first tick whose
         // start is at or past that time (0x0062e07d). The flight stops at
         // what it hit and goes off a tick later; one that meets it within
         // the first millisecond of a tick goes off on that tick, from where
         // the tick began, without moving. A grenade's family goes off where
         // it hit, on the tick it hit (0x00634e2d).
         if(!mBounces && (info.point - from).len() < mVelocity.len() * 0.001f)
         {
            mPosition = from;
            mFlying = false;
            const Point3F at = info.point;
            SimObjectId target = mPendingTarget;
            mPendingTarget = 0;
            ShapeBase *shape = NULL;
            if(isServerObject() && target && Sim::findObject(target, shape))
               mData->collisionCallback(this, shape, 1.0f, at,
                                           mImpactNormal);
            explodeAt(at);
            return;
         }

         if(mBounces || !isServerObject())
         {
            endFlight();
            return;
         }

         mPendingHit = true;
         return;
      }

      // HH: Added for Tribes 2 compatibility.
      // A grenade launched from a muzzle clamped onto a field starts its
      // flight on the field's face, where the box test names no normal and
      // the container makes one up (straight up). Retail's box test leaves
      // that normal unset (see ForceFieldBare::entryFaceNormal) and its
      // grenade came back off the field, so the face the leg starts on
      // stands in.
      if(info.t == 0.0f)
         if(ForceFieldBare *field = dynamic_cast<ForceFieldBare *>(info.object))
            field->entryFaceNormal(from, to, &info.normal);

      const Point3F bounced =
         mVelocity - info.normal * (mDot(mVelocity, info.normal) * 2.0f);
      const Point3F tangent =
         bounced - info.normal * mDot(bounced, info.normal);

      mVelocity = (bounced - tangent * mData->friction) * mData->elasticity;

         // Off the surface, so the next leg does not start inside it.
      rest *= 1.0f - info.t;
      from = info.point + info.normal * 0.05f;
      mPosition = from;
   }
}

/// The tick after a server's flight reached what ends it: the direct hit, if
/// it takes one, and the explosion where the flight stopped.
void ProjectileT2::endFlight()
{
   mPendingHit = false;
   mFlying = false;

      // A direct hit is the target's damage before the explosion, which is
      // the datablock's onCollision.
   ShapeBase *target = NULL;
   if(isServerObject() && mPendingTarget &&
      Sim::findObject(mPendingTarget, target))
      mData->collisionCallback(this, target, 1.0f, mPosition,
                                  mImpactNormal);
   mPendingTarget = 0;

   explode();
}

void ProjectileT2::prepRenderImage(SceneRenderState *state)
{
   if(mShapeInstance)
   {
      if(!mFlying)
         return;

      GFXTransformSaver saver;

      TSRenderState rdata;
      rdata.setSceneState(state);

      LightQuery query;
      query.init(getWorldSphere());
      rdata.setLightQuery(&query);

         // Turned to face the camera and scaled by the datablock, as
         // Projectile::renderObject does it (0x00632880, 0x00632ad1).
      MatrixF mat = getRenderTransform();
      const Point3F at = mat.getPosition();
      VectorF toEye = state->getCameraPosition() - at;
      if(mData->faceViewer && !toEye.isZero())
      {
         toEye.normalize();
         mat = MathUtils::createOrientFromDir(toEye);
         mat.setPosition(at);
      }
      mat.scale(mData->scale);
      GFX->setWorldMatrix(mat);

      mShapeInstance->setDetailFromPosAndScale(state, at, mData->scale);
      mShapeInstance->animate();
      mShapeInstance->render(rdata);
      if(mFlares.empty())
         return;
   }
   else if(mTexture[0].isNull() && mTrail.empty())
      return;

   ObjectRenderInst *ri = state->getRenderPass()->allocInst<ObjectRenderInst>();
   ri->renderDelegate.bind(this, &ProjectileT2::renderBolt);
   ri->type = RenderPassManager::RIT_Foliage;
   state->getRenderPass()->addInst(ri);
}

/// Projectile::registerLights (0x006323d0): a point light where the
/// projectile is drawn, with the datablock's radius and colour, for as long
/// as it has not gone off (0x006348c4). Its colour under water is taken only
/// by a grenade's family, the one projectile that keeps track of whether it
/// is in water (0x00635c01).
void ProjectileT2::submitLights(LightManager *lm, bool staticLighting)
{
   if(staticLighting || !mData || !mData->hasLight || !mFlying)
      return;

   if(!mLight)
      mLight = LightManager::createLightInfo();

   mLight->setType(LightInfo::Point);
   mLight->setPosition(getRenderPosition());
   mLight->setRange(mData->lightRadius);
   const bool underwater = mData->hasWaterLight && mBounces &&
                           isInWaterT2(getContainer(), mPosition);
   mLight->setColor(underwater ? mData->waterLightColor : mData->lightColor);

   lm->registerGlobalLight(mLight, this);
}

/// How much of the fog lies between the eye and a point: the haze that
/// thickens from fogDistance out to visibleDistance and the share of each fog
/// volume the line crosses, which is the scene's getHazeAndFog (0x00570b40).
static F32 fogBetween(const FogData &fog, const Point3F &eye,
                      const Point3F &at)
{
   const F32 dist = (at - eye).len();

   const F32 t = mClampF((dist - fog.densityOffset) * fog.hazeScale,
                         0.0f, 1.0f) - 1.0f;
   F32 fogged = 1.0f - t * t;

   const F32 dz = at.z - eye.z;
   for(U32 i = 0; i < FogData::MaxBands; i++)
   {
      if(fog.bandFactor[i] == 0.0f)
         continue;

      const F32 lo = fog.bandMin[i];
      const F32 hi = fog.bandMax[i];
      F32 frac;
      if(mFabs(dz) > 1e-4f)
         frac = (mClampF(at.z, lo, hi) - mClampF(eye.z, lo, hi)) / dz;
      else
         frac = (eye.z >= lo && eye.z <= hi) ? 1.0f : 0.0f;
      fogged += dist * frac * fog.bandFactor[i];
   }

   return mClampF(fogged, 0.0f, 1.0f);
}

/// Everything retail's EnergyProjectile::renderObject (0x00696dd0) draws, in
/// the order it draws it: the trail first, and then the bolt and its cross
/// only while the bolt is still there.
void ProjectileT2::renderBolt(ObjectRenderInst *, SceneRenderState *state,
                              BaseMatInstance *overrideMat)
{
   if(overrideMat)
      return;

   const Point3F eye = state->getCameraPosition();

   drawTrail(eye);

   if(!mFlying)
      return;

      // What the fog leaves of them, by the distance and the climb to the
      // bolt (0x0063e3ba): they are added into the scene, so they fade out
      // into the fog rather than being blended towards its colour.
   const F32 clear = 1.0f - fogBetween(state->getSceneManager()->getFogData(),
                                       eye, getRenderPosition());
   drawFlares(clear);
   if(mShapeInstance)
      return;

   if(dynamic_cast<LinearFlareProjectileData *>(mData))
   {
      drawGlow(state, clear);
      return;
   }

   if(mData->streakLength > 0.0f)
      drawStreak(eye);
   else
      drawBolt(eye);

   drawCross(eye);
}

/// A length of trail is a flat quad, untextured, carrying the datablock's
/// blurColor at an alpha of one less the share of its life each end has used.
/// The oldest length has its far end pinned transparent, which is what keeps
/// the trail from ending in a hard edge.
void ProjectileT2::drawTrail(const Point3F &eye)
{
   if(mTrail.empty() || mData->blurLifetime <= 0.0f)
      return;

   if(mTrailSB.isNull())
   {
      GFXStateBlockDesc desc;
      desc.setBlend(true, GFXBlendSrcAlpha, GFXBlendOne);
      desc.setCullMode(GFXCullNone);
      desc.zWriteEnable = false;
      mTrailSB = GFX->createStateBlock(desc);
   }

   GFX->setStateBlock(mTrailSB);
   GFX->setupGenericShaders(GFXDevice::GSColor);

   const F32 half = mData->blurWidth * 0.5f;
   const ColorF &c = mData->blurColor;

   for(U32 i = 0; i < mTrail.size(); i++)
   {
      const Trail &t = mTrail[i];

      VectorF across = mCross(t.to - t.from, t.from - eye);
      if(across.isZero())
         continue;
      across.normalize();
      across *= half;

      const F32 a = i ? 1.0f - t.ageFrom / mData->blurLifetime : 0.0f;
      const F32 b = 1.0f - t.ageTo / mData->blurLifetime;

      PrimBuild::begin(GFXTriangleFan, 4);
      PrimBuild::color4f(c.red, c.green, c.blue, a);
      PrimBuild::vertex3fv(t.from + across);
      PrimBuild::vertex3fv(t.from - across);
      PrimBuild::color4f(c.red, c.green, c.blue, b);
      PrimBuild::vertex3fv(t.to - across);
      PrimBuild::vertex3fv(t.to + across);
      PrimBuild::end(false);
   }
}

/// What all three of the textured quads are drawn with, which is the state
/// retail sets before each of them: no cull, no depth write, and the blend
/// that adds them into the scene.
GFXStateBlockRef ProjectileT2::boltStateBlock()
{
   if(mBoltSB.isNull())
   {
      GFXStateBlockDesc desc;
      desc.setBlend(true, GFXBlendSrcAlpha, GFXBlendOne);
      desc.setCullMode(GFXCullNone);
      desc.zWriteEnable = false;
      desc.samplersDefined = true;
      desc.samplers[0] = GFXSamplerStateDesc::getClampLinear();
      mBoltSB = GFX->createStateBlock(desc);
   }

   return mBoltSB;
}

/// A bullet is the streak it leaves: a quad from where it is back along its
/// flight by the whole of tracerLength, tracerWidth to either side of it, flat
/// into the view. Retail builds it at 0x006406c0 -- the width is not halved
/// there, and the colour of the quad is white whatever tracerColor says.
void ProjectileT2::drawStreak(const Point3F &eye)
{
   if(mTexture[0].isNull() || mVelocity.isZero())
      return;

   const Point3F at = getRenderTransform().getPosition();

   VectorF across = mCross(at - eye, mVelocity);
   if(across.isZero())
      return;
   across.normalize();
   across *= mData->streakWidth;

   VectorF along = mVelocity;
   along.normalize();

   const Point3F tail = at - along * mData->streakLength;

   GFX->setStateBlock(boltStateBlock());
   GFX->setTexture(0, mTexture[0]);

   PrimBuild::color4f(1.0f, 1.0f, 1.0f, 1.0f);
   PrimBuild::begin(GFXTriangleFan, 4);
   PrimBuild::texCoord2f(0.0f, 0.0f);
   PrimBuild::vertex3fv(tail + across);
   PrimBuild::texCoord2f(0.0f, 1.0f);
   PrimBuild::vertex3fv(tail - across);
   PrimBuild::texCoord2f(1.0f, 1.0f);
   PrimBuild::vertex3fv(at - across);
   PrimBuild::texCoord2f(1.0f, 0.0f);
   PrimBuild::vertex3fv(at + across);
   PrimBuild::end();
}

/// The bolt itself: a quad along the flight, as wide as the datablock's scale
/// in x and as long as that again in its y, drawn flat into the view. Retail
/// builds it at 0x00696ed0 from the velocity and the way to the camera, and
/// takes the half length as scale.x * scale.y * 0.5.
void ProjectileT2::drawBolt(const Point3F &eye)
{
   if(mTexture[0].isNull() || mVelocity.isZero())
      return;

   const Point3F at = getRenderTransform().getPosition();

   VectorF across = mCross(at - eye, mVelocity);
   if(across.isZero())
      return;
   across.normalize();
   across *= mData->scale.x;

   VectorF along = mVelocity;
   along.normalize();
   along *= mData->scale.x * mData->scale.y * 0.5f;

   const Point3F tail = at - along;
   const Point3F nose = at + along;

   GFX->setStateBlock(boltStateBlock());
   GFX->setTexture(0, mTexture[0]);

   PrimBuild::color4f(1.0f, 1.0f, 1.0f, 1.0f);
   PrimBuild::begin(GFXTriangleFan, 4);
   PrimBuild::texCoord2f(0.0f, 0.0f);
   PrimBuild::vertex3fv(tail + across);
   PrimBuild::texCoord2f(0.0f, 1.0f);
   PrimBuild::vertex3fv(tail - across);
   PrimBuild::texCoord2f(1.0f, 1.0f);
   PrimBuild::vertex3fv(nose - across);
   PrimBuild::texCoord2f(1.0f, 0.0f);
   PrimBuild::vertex3fv(nose + across);
   PrimBuild::end();
}

/// A bolt coming at the camera is a quad the width of its flight instead, and
/// retail draws that one only once the flight is within crossViewAng of the
/// way to the eye (0x006973b0).
void ProjectileT2::drawCross(const Point3F &eye)
{
   if(mTexture[1].isNull() || mData->crossSize <= 0.0f || mVelocity.isZero())
      return;

   const Point3F at = getRenderTransform().getPosition();

   VectorF toEye = at - eye;
   if(toEye.isZero())
      return;
   toEye.normalize();

   VectorF along = mVelocity;
   along.normalize();

   if(mFabs(mDot(along, toEye)) < mData->crossViewAng)
      return;

      // Square to the flight, which is what the matrix retail loads for it
      // puts the quad in.
   VectorF right = mCross(along, Point3F(0.0f, 0.0f, 1.0f));
   if(right.len() < 0.001f)
      right = mCross(along, Point3F(1.0f, 0.0f, 0.0f));
   right.normalize();
   const VectorF up = mCross(right, along);

   const F32 half = mData->crossSize * 0.5f;
   const Point3F r = right * half;
   const Point3F u = up * half;

   GFX->setStateBlock(boltStateBlock());
   GFX->setTexture(0, mTexture[1]);

   PrimBuild::color4f(1.0f, 1.0f, 1.0f, 1.0f);
   PrimBuild::begin(GFXTriangleFan, 4);
   PrimBuild::texCoord2f(0.0f, 0.0f);
   PrimBuild::vertex3fv(at - r + u);
   PrimBuild::texCoord2f(0.0f, 1.0f);
   PrimBuild::vertex3fv(at - r - u);
   PrimBuild::texCoord2f(1.0f, 1.0f);
   PrimBuild::vertex3fv(at + r - u);
   PrimBuild::texCoord2f(1.0f, 0.0f);
   PrimBuild::vertex3fv(at + r + u);
   PrimBuild::end();
}

/// A fresh flare, from the ranges retail's advance draws one from
/// (0x0063dfe3): it starts out reaching size[1] and a little more, ends
/// reaching size[2] and up to a metre more, peaks inside the first 0.4 of a
/// second and is gone inside the first one.
void ProjectileT2::spawnFlare(Flare &flare)
{
   flare.way.set(1.0f - 2.0f * gRandGen.randF(),
                 1.0f - 2.0f * gRandGen.randF(),
                 1.0f - 2.0f * gRandGen.randF());
   flare.way.normalizeSafe();
   flare.from = mData->flareSize[1] + gRandGen.randF() * 0.25f;
   flare.to = mData->flareSize[2] + gRandGen.randF();
   flare.tilt = mDegToRad(65.0f + gRandGen.randF() * 20.0f);
   flare.peak = 0.15f + gRandGen.randF() * 0.225f;
   flare.life = 0.4f + gRandGen.randF() * 0.595f;
   flare.age = 0.0f;
}

/// What retail draws of a LinearFlareProjectile besides its shape
/// (0x0063e2b0): each flare a ring of eight quads from size[0] out along its
/// way, flareModTexture's root at the bolt and its tip at the far end, added
/// into the scene and culled like any other face. A flare grows out nearly
/// closed, at 87 degrees, until its peak, then holds its reach and opens out
/// to its tilt while it fades, and its tip is half and a quarter as bright
/// as its root (0x0063ee80, 0x0063f4e0). All of it is dimmed by what the
/// fog leaves clear.
void ProjectileT2::drawFlares(F32 clear)
{
   if(mFlares.empty() || mFlareTexture.isNull() || clear <= 0.0f)
      return;

   if(mFlareSB.isNull())
   {
      GFXStateBlockDesc desc;
      desc.setBlend(true, GFXBlendOne, GFXBlendOne);
      desc.setCullMode(GFXCullCCW);
      desc.zWriteEnable = false;
      desc.samplersDefined = true;
      desc.samplers[0] = GFXSamplerStateDesc::getClampLinear();
      mFlareSB = GFX->createStateBlock(desc);
   }

   GFX->setStateBlock(mFlareSB);
   GFX->setTexture(0, mFlareTexture);

   static const F32 sClosed = mDegToRad(87.0f);
   static const F32 sU[6] = { 0.5f, 0.0f, 0.0f, 0.5f, 1.0f, 1.0f };
   static const F32 sV[6] = { 0.9f, 0.9f, 0.1f, 0.1f, 0.1f, 0.9f };
   static const U32 sShade[6] = { 0, 0, 1, 2, 1, 0 };
   static const U32 sFan[12] = { 0, 1, 2, 0, 2, 3, 0, 3, 4, 0, 4, 5 };

   const MatrixF &mat = getRenderTransform();
   const ColorF c = mData->flareColor * clear;
   const F32 root = mData->flareSize[0];

   PrimBuild::begin(GFXTriangleList, mFlares.size() * 4 * 12);
   for(U32 i = 0; i < mFlares.size(); i++)
   {
      const Flare &f = mFlares[i];

      F32 angle, reach, glow;
      if(f.age < f.peak)
      {
         glow = f.age / f.peak;
         angle = sClosed;
         reach = f.from + (f.to - f.from) * glow;
      }
      else
      {
         const F32 t = (f.age - f.peak) / (f.life - f.peak);
         glow = 1.0f - t;
         angle = sClosed + (f.tilt - sClosed) * t;
         reach = f.to;
      }

      const ColorF shade[3] = { c * glow, c * (glow * 0.5f),
                                c * (glow * 0.25f) };

      VectorF u = mCross(f.way, mFabs(f.way.x) < 0.9f ? Point3F(1, 0, 0)
                                                      : Point3F(0, 1, 0));
      u.normalize();
      VectorF v = mCross(f.way, u);
      v.normalize();
      u *= mCos(angle);
      v *= mCos(angle);

      const VectorF sink = f.way * (1.0f - mSin(angle));
      const VectorF side[8] = { -v - u, -u, v - u, v, v + u, u, u - v, -v };

      Point3F in[8], out[8];
      for(U32 k = 0; k < 8; k++)
      {
         in[k] = (f.way + side[k]) * root;
         out[k] = (f.way + side[k]) * reach - sink;
         mat.mulP(in[k]);
         mat.mulP(out[k]);
      }

      for(U32 k = 0; k < 8; k += 2)
      {
         const U32 j = (k + 2) & 7;
         const Point3F *at[6] = { &in[k + 1], &in[k], &out[k], &out[k + 1],
                                  &out[j], &in[j] };
         for(U32 n = 0; n < 12; n++)
         {
            const U32 m = sFan[n];
            PrimBuild::color(shade[sShade[m]]);
            PrimBuild::texCoord2f(sU[m], sV[m]);
            PrimBuild::vertex3fv(*at[m]);
         }
      }
   }
   PrimBuild::end();
}

/// What retail draws of a LinearFlareProjectile that has no shape, after its
/// flares (0x0063e50a): two squares of flareBaseTexture flat to the view and
/// added into the scene, one 1.2 of scale.x across in the root of the flare
/// colour and one half that across in white, both dimmed by the fog.
void ProjectileT2::drawGlow(const SceneRenderState *state, F32 clear)
{
   if(mTexture[1].isNull() || clear <= 0.0f)
      return;

   const MatrixF &cam = state->getCameraTransform();
   VectorF right, up;
   cam.getColumn(0, &right);
   cam.getColumn(2, &up);

   const Point3F at = getRenderPosition();
   const ColorF &c = mData->flareColor;
   const ColorF shade[2] = {
      ColorF(mSqrt(c.red) * clear, mSqrt(c.green) * clear,
             mSqrt(c.blue) * clear),
      ColorF(clear, clear, clear) };
   const F32 half[2] = { mData->scale.x * 0.6f, mData->scale.x * 0.3f };

   GFX->setStateBlock(boltStateBlock());
   GFX->setTexture(0, mTexture[1]);

   for(U32 i = 0; i < 2; i++)
   {
      const Point3F r = right * half[i];
      const Point3F u = up * half[i];

      PrimBuild::color(shade[i]);
      PrimBuild::begin(GFXTriangleFan, 4);
      PrimBuild::texCoord2f(0.0f, 0.0f);
      PrimBuild::vertex3fv(at - r - u);
      PrimBuild::texCoord2f(0.0f, 1.0f);
      PrimBuild::vertex3fv(at - r + u);
      PrimBuild::texCoord2f(1.0f, 1.0f);
      PrimBuild::vertex3fv(at + r + u);
      PrimBuild::texCoord2f(1.0f, 0.0f);
      PrimBuild::vertex3fv(at + r - u);
      PrimBuild::end();
   }
}

// HH: The grenade family is the classes whose layout names a velocity, and
// which bounce; the linear family flies its direction at the datablock's speed.
#define IMPLEMENT_PROJECTILE_T2( className, stopsOnDamageable, grenade,      \
                                 grenadeFlight )                             \
   class className : public ProjectileT2                                     \
   {                                                                         \
      typedef ProjectileT2 Parent;                                           \
   public:                                                                   \
      className()                                                            \
      {                                                                      \
         mStopsOnDamageable = stopsOnDamageable;                             \
         mGrenadeFamily = grenade;                                           \
         mGrenadeFlight = grenadeFlight;                                     \
         mFlare = !dStrcmp(#className, "FlareProjectile");                   \
      }                                                                      \
      DECLARE_CONOBJECT(className);                                          \
   };                                                                        \
   IMPLEMENT_CO_NETOBJECT_V1(className);                                     \
   ConsoleDocClass( className, "@brief A Tribes 2 projectile.\n\n@internal" )

IMPLEMENT_PROJECTILE_T2( EnergyProjectile, true, true, false );
IMPLEMENT_PROJECTILE_T2( GrenadeProjectile, false, true, true );
IMPLEMENT_PROJECTILE_T2( FlareProjectile, false, true, false );
IMPLEMENT_PROJECTILE_T2( BombProjectile, false, true, false );
IMPLEMENT_PROJECTILE_T2( LinearFlareProjectile, false, false, false );
IMPLEMENT_PROJECTILE_T2( LinearProjectile, false, false, false );
IMPLEMENT_PROJECTILE_T2( TracerProjectile, false, false, false );

//----------------------------------------------------------------------------

/// What both of Tribes 2's beams are drawn with. A sniper shot names twelve
/// textures and a targeting beam four, each in its own order.
class BeamProjectileDataT2 : public ProjectileDataT2
{
   typedef ProjectileDataT2 Parent;

public:
   enum { MaxTextures = 12 };

   F32    range;           ///< how far a source aims one
   ColorF color;
   F32    fadeTime;        ///< a sniper shot's, over which it goes
   F32    startWidth;
   F32    endWidth;        ///< what a sniper shot has spread to by then
   F32    pulseWidth;
   F32    flareAngle;      ///< degrees off the beam its start flares from
   F32    minFlareSize;
   F32    maxFlareSize;    ///< pixels
   F32    pulseSpeed;
   F32    pulseLength;
   F32    headMultiplier;  ///< what a sniper shot does to a head
   String textureName[MaxTextures];
   GFXTexHandle texture[MaxTextures];

   BeamProjectileDataT2();
   bool unpackData(BitStream *stream, U32 classId);
   bool preload(bool server, String &errorStr);

      // HH: Added for Tribes 2 compatibility.
   static void initPersistFields();
   void publishT2Data() override;
   void publishT2Strings() override;
   void readT2Strings() override;

   DECLARE_CONOBJECT(BeamProjectileDataT2);
};

IMPLEMENT_CONOBJECT(BeamProjectileDataT2);

ConsoleDocClass( BeamProjectileDataT2,
   "@brief What a Tribes 2 beam's datablock says about how it is drawn.\n\n"
   "@internal" );

BeamProjectileDataT2::BeamProjectileDataT2()
   : range(1000.0f),
     color(1.0f, 1.0f, 1.0f, 1.0f),
     fadeTime(1.0f),
     startWidth(0.25f),
     endWidth(0.5f),
     pulseWidth(0.5f),
     flareAngle(3.0f),
     minFlareSize(0.0f),
     maxFlareSize(400.0f),
     pulseSpeed(6.0f),
     pulseLength(0.15f),
     headMultiplier(1.0f)
{
}

bool BeamProjectileDataT2::unpackData(BitStream *stream, U32 classId)
{
   if(!Parent::unpackData(stream, classId))
      return false;

   F32 value;
   U32 word;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbBeamRange, &value))
      range = value;
   if(T2Layout::lastDataBlockWord(T2Layout::T2DbBeamColor, &word))
      color.set(F32(word & 0xff) / 255.0f, F32((word >> 8) & 0xff) / 255.0f,
                F32((word >> 16) & 0xff) / 255.0f,
                F32((word >> 24) & 0xff) / 255.0f);
   if(T2Layout::lastDataBlockField(T2Layout::T2DbBeamFadeTime, &value))
      fadeTime = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbBeamStartWidth, &value))
      startWidth = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbBeamEndWidth, &value))
      endWidth = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbBeamPulseWidth, &value))
      pulseWidth = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbBeamFlareAngle, &value))
      flareAngle = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbBeamMinFlareSize, &value))
      minFlareSize = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbBeamMaxFlareSize, &value))
      maxFlareSize = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbBeamPulseSpeed, &value))
      pulseSpeed = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbBeamPulseLength, &value))
      pulseLength = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbBeamHeadMultiplier, &value))
      headMultiplier = value;

   return true;
}

bool BeamProjectileDataT2::preload(bool server, String &errorStr)
{
   if(!Parent::preload(server, errorStr))
      return false;

   if(!server)
      for(U32 i = 0; i < MaxTextures; i++)
         if(textureName[i].isNotEmpty())
            texture[i].set(String("textures/") + textureName[i],
                           &GFXDefaultStaticDiffuseProfile, "BeamProjectileT2");

   return true;
}

// HH: What a beam's scripts name, and what its body carries. Nothing sets its
// textures: every body a retail server sends has the twelve its engine was
// built with, so those are the defaults here.
void BeamProjectileDataT2::initPersistFields()
{
   Parent::initPersistFields();

   addField("maxRifleRange",      TYPEID< F32 >(),
      Offset(range, BeamProjectileDataT2), "How far it reaches.");
   addField("rifleHeadMultiplier", TYPEID< F32 >(),
      Offset(headMultiplier, BeamProjectileDataT2),
      "What a hit on the head is worth.");
   addField("beamColor",          TYPEID< ColorF >(),
      Offset(color, BeamProjectileDataT2), "The colour it is drawn in.");
   addField("fadeTime",           TYPEID< F32 >(),
      Offset(fadeTime, BeamProjectileDataT2), "Seconds it takes to go.");
   addField("startBeamWidth",     TYPEID< F32 >(),
      Offset(startWidth, BeamProjectileDataT2), "How wide it leaves at.");
   addField("endBeamWidth",       TYPEID< F32 >(),
      Offset(endWidth, BeamProjectileDataT2), "And how wide it arrives.");
   addField("pulseBeamWidth",     TYPEID< F32 >(),
      Offset(pulseWidth, BeamProjectileDataT2), "The pulse that runs along it.");
   addField("beamFlareAngle",     TYPEID< F32 >(),
      Offset(flareAngle, BeamProjectileDataT2),
      "Degrees off the beam its flare shows within.");
   addField("minFlareSize",       TYPEID< F32 >(),
      Offset(minFlareSize, BeamProjectileDataT2), "The least that flare is.");
   addField("maxFlareSize",       TYPEID< F32 >(),
      Offset(maxFlareSize, BeamProjectileDataT2), "And the most, in pixels.");
   addField("pulseSpeed",         TYPEID< F32 >(),
      Offset(pulseSpeed, BeamProjectileDataT2), "How fast the pulse runs.");
   addField("pulseLength",        TYPEID< F32 >(),
      Offset(pulseLength, BeamProjectileDataT2), "And how long it is.");
   addField("textureName",        TypeRealString,
      Offset(textureName, BeamProjectileDataT2), MaxTextures,
      "The textures it is drawn with.");
}

void BeamProjectileDataT2::publishT2Data()
{
   Parent::publishT2Data();

   T2Layout::publishDataBlockWhole(T2Layout::T2DbBeamRange, range);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbBeamHeadMultiplier,
                                   headMultiplier);
   T2Layout::publishDataBlockWord(T2Layout::T2DbBeamColor,
                                  T2Layout::t2ColorWord(color));
   T2Layout::publishDataBlockWhole(T2Layout::T2DbBeamFadeTime, fadeTime);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbBeamStartWidth, startWidth);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbBeamEndWidth, endWidth);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbBeamPulseWidth, pulseWidth);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbBeamFlareAngle, flareAngle);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbBeamMinFlareSize, minFlareSize);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbBeamMaxFlareSize, maxFlareSize);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbBeamPulseSpeed, pulseSpeed);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbBeamPulseLength, pulseLength);

   // Two more a sniper's body carries that no script sets: a colour of
   // 0xffe60000 and a one.
   T2Layout::publishDataBlockWord(T2Layout::T2DbBeamHitColor, 0xff000066);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbBeamHitScale, 1.0f);
}

void BeamProjectileDataT2::publishT2Strings()
{
   for(U32 i = 0; i < MaxTextures; i++)
      T2Layout::publishDataBlockString(T2Layout::T2DbProjectileString + i,
                                       textureName[i].c_str());
}

void BeamProjectileDataT2::readT2Strings()
{
   for(U32 i = 0; i < MaxTextures; i++)
   {
      const char *at = T2Layout::lastDataBlockString(
                          T2Layout::T2DbProjectileString + i);
      if(at)
         textureName[i] = at;
   }
}

// The textures each of them is built with, which its scripts never name.
static const char *const sT2SniperTextures[] =
{
   "special/flare", "special/nonlingradient",
   "special/laserrip01", "special/laserrip02", "special/laserrip03",
   "special/laserrip04", "special/laserrip05", "special/laserrip06",
   "special/laserrip07", "special/laserrip08", "special/laserrip09",
   "special/sniper00", NULL
};

static const char *const sT2TargetTextures[] = { NULL };

#define IMPLEMENT_BEAM_DATA_T2( className, defaults )                        \
   class className : public BeamProjectileDataT2                             \
   {                                                                         \
      typedef BeamProjectileDataT2 Parent;                                   \
   public:                                                                   \
      className()                                                            \
      {                                                                      \
         for(U32 i = 0; i < MaxTextures && defaults[i]; i++)                 \
            textureName[i] = defaults[i];                                    \
      }                                                                      \
      DECLARE_CONOBJECT(className);                                          \
   };                                                                        \
   IMPLEMENT_CO_DATABLOCK_V1(className);                                     \
   ConsoleDocClass( className, "@brief A Tribes 2 beam's datablock."         \
                               "\n\n@internal" )

IMPLEMENT_BEAM_DATA_T2( SniperProjectileData, sT2SniperTextures );
IMPLEMENT_BEAM_DATA_T2( TargetProjectileData, sT2TargetTextures );

//----------------------------------------------------------------------------

/// A beam is told to a client as its two ends, or as a source and its muzzle
/// slot instead of the start. One that follows its source has its end worked
/// out by the client too, every frame, from where that source is aiming.
class BeamProjectileT2 : public GameBase
{
   typedef GameBase Parent;

protected:
   BeamProjectileDataT2 *mData;
   bool    mFades;            ///< a sniper shot goes over its fadeTime; a
                              ///< targeting beam lasts until it is deleted
   F32     mEaseTime;         ///< how long a moved end takes to get there
   Point3F mStart;
   Point3F mEnd;
   Point3F mEndFrom;
   Point3F mEndTo;
   F32     mEase;             ///< seconds into that, or < 0 once it is there
   F32     mElapsed;
   F32     mEnergy;
   bool    mHit;
   bool    mWet;
   bool    mFollow;
   SimObjectId mSourceObject;
   U32     mSourceSlot;
      /// Where a server's scripts fired it from and the way it was aimed, and
      /// the source and slot they named, which its body says.
   Point3F mInitialPosition;
   VectorF mInitialDirection;
   S32     mLaunchSource;
   S32     mLaunchSlot;
   GFXStateBlockRef mBeamSB;
   GFXStateBlockRef mFlareSB;
   GFXStateBlockRef mGlowSB;

   ShapeBase *source() const;
   void renderBeam(ObjectRenderInst *ri, SceneRenderState *state,
                   BaseMatInstance *overrideMat);
   void drawQuad(const VectorF &across, F32 width, F32 u0, F32 du);
   F32 flareShare(SceneRenderState *state, const VectorF &along);
   void drawSprite(SceneRenderState *state, const Point3F &at, F32 width,
                   F32 spin);

public:
   BeamProjectileT2();
   static void initPersistFields();

   bool onAdd();
   void onRemove();
   bool onNewDataBlock(GameBaseData *dptr, bool reload);
   void onT2BodyRead(const T2Layout::Body &body);
   void getT2Body(T2Layout::Body *body, bool isInitial, U32 mask,
                  NetConnection *conn) const;
   void processTick(const Move *move);
   void advanceTime(F32 dt);
   void prepRenderImage(SceneRenderState *state);

   /// Where a targeting beam is on something, as the scripts' getTargetPoint
   /// has it; false while it reaches nothing.
   bool getTargetPoint(Point3F *point) const
   {
      if(!mHit)
         return false;
      *point = mEnd;
      return true;
   }

   DECLARE_CONOBJECT(BeamProjectileT2);
};

IMPLEMENT_CONOBJECT(BeamProjectileT2);

ConsoleDocClass( BeamProjectileT2,
   "@brief A Tribes 2 beam, drawn by the client that was told of it.\n\n"
   "@internal" );

BeamProjectileT2::BeamProjectileT2()
   : mData(NULL),
     mFades(false),
     mEaseTime(0.15f),
     mStart(0.0f, 0.0f, 0.0f),
     mEnd(0.0f, 0.0f, 0.0f),
     mEndFrom(0.0f, 0.0f, 0.0f),
     mEndTo(0.0f, 0.0f, 0.0f),
     mEase(-1.0f),
     mElapsed(0.0f),
     mEnergy(1.0f),
     mHit(false),
     mWet(false),
     mFollow(false),
     mSourceObject(0),
     mSourceSlot(0),
     mInitialPosition(0.0f, 0.0f, 0.0f),
     mInitialDirection(0.0f, 0.0f, 0.0f),
     mLaunchSource(0),
     mLaunchSlot(0)
{
   mTypeMask |= ProjectileObjectType;
}

// HH: Added for Tribes 2 compatibility. A server's scripts fire a beam from
// its muzzle and state where, and which way it was aimed, the same as a
// projectile is fired.
void BeamProjectileT2::initPersistFields()
{
   Parent::initPersistFields();

   addField("initialPosition",  TYPEID< Point3F >(),
      Offset(mInitialPosition, BeamProjectileT2),
      "Where it starts, which is the muzzle point of what fired it.");
   addField("initialDirection", TYPEID< Point3F >(),
      Offset(mInitialDirection, BeamProjectileT2),
      "And the way it was aimed.");
   addField("sourceObject",     TYPEID< S32 >(),
      Offset(mLaunchSource, BeamProjectileT2),
      "What fired it, which its body names so a client can follow it.");
   addField("sourceSlot",       TYPEID< S32 >(),
      Offset(mLaunchSlot, BeamProjectileT2),
      "The image slot it was fired from.");
}

bool BeamProjectileT2::onAdd()
{
   if(!Parent::onAdd())
      return false;

      // A beam can be a kilometre long and go anywhere; retail gives it a
      // box of 1e7 either way (0x006425e7).
   setGlobalBounds();
   resetWorldBox();
   addToScene();

   // A server has no source to follow, so it works out where a fixed beam
   // ends with the same cast a client makes, and says so in its body.
   if(isServerObject() && mData && !mInitialDirection.isZero())
   {
      VectorF aim = mInitialDirection;
      aim.normalizeSafe();

      mStart = mInitialPosition;
      mEnd = mStart + aim * mData->range;

      SceneContainer *container = getContainer();
      ShapeBase *src = dynamic_cast<ShapeBase *>(
         Sim::findObject(SimObjectId(mLaunchSource)));
      RayInfo info;
      if(container)
      {
         if(src)
            src->disableCollision();
         mHit = container->castRay(mStart, mEnd,
                                   sProjectileCollisionMask | WaterObjectType,
                                   &info);
         if(src)
            src->enableCollision();
      }
      if(mHit)
      {
         mEnd = info.point;
         mWet = info.object && (info.object->getTypeMask() & WaterObjectType);
      }
   }

   if(isClientObject() && mData && mFades)
   {
         // A weaker shot starts that much of the way through its fade
         // (0x006421c0), and goes off where it hit unless that was water,
         // where it splashes instead (0x006424f2).
      mElapsed = (1.0f - mEnergy) * mData->fadeTime;

      ExplosionData *data = NULL;
      if(mHit && !mWet && mData->explosionId &&
         Sim::findObject(mData->explosionId, data) && data)
      {
         VectorF along = mEnd - mStart;
         along.normalizeSafe();

         Explosion *blast = new Explosion;
         blast->onNewDataBlock(data, false);

         MatrixF mat(true);
         mat.setPosition(mEnd);
         blast->setTransform(mat);
         blast->setInitialState(mEnd, along);
         if(!blast->registerObject())
            delete blast;
      }

      SplashData *splashData = NULL;
      if(mHit && mWet && mData->splashId &&
         Sim::findObject(mData->splashId, splashData) && splashData)
      {
         MatrixF mat = getTransform();
         mat.setPosition(mEnd);

         Splash *splash = new Splash;
         splash->onNewDataBlock(splashData, false);
         splash->setTransform(mat);
         splash->setInitialState(mEnd, Point3F(0.0f, 0.0f, 1.0f));
         if(!splash->registerObject())
            delete splash;
      }
   }

   return true;
}

void BeamProjectileT2::onRemove()
{
   removeFromScene();
   Parent::onRemove();
}

bool BeamProjectileT2::onNewDataBlock(GameBaseData *dptr, bool reload)
{
   mData = dynamic_cast<BeamProjectileDataT2 *>(dptr);
   if(!mData || !Parent::onNewDataBlock(dptr, reload))
      return false;

   return true;
}

ShapeBase *BeamProjectileT2::source() const
{
   ShapeBase *obj = NULL;
   if(mSourceObject)
      Sim::findObject(mSourceObject, obj);
   return obj;
}

void BeamProjectileT2::onT2BodyRead(const T2Layout::Body &body)
{
   Parent::onT2BodyRead(body);

   mSourceObject = 0;
   if(body.hasSourceObject)
   {
      NetConnection *conn = NetConnection::getConnectionToServer();
      NetObject *obj = conn ? conn->resolveGhost(S32(body.sourceObject))
                            : NULL;
      mSourceObject = obj ? obj->getId() : 0;
      mSourceSlot = getMin(body.sourceSlot,
                           U32(ShapeBase::MaxMountedImages - 1));
   }

   mFollow = body.beamFollow && mSourceObject;
   mHit = body.beamHit;

   if(body.hasPosition)
      mStart = body.position;

   if(body.beamInitial)
   {
      mEnd = mEndFrom = mEndTo = body.explodePoint;
      mEase = -1.0f;
      mWet = body.beamWet;
      if(body.hasBeamEnergy)
         mEnergy = body.beamEnergy;
   }
   else if(body.hasExplodePoint && !mFollow)
   {
         // A moved end is eased to rather than jumped to (0x00643740,
         // 0x00649800).
      mEndFrom = mEnd;
      mEndTo = body.explodePoint;
      mEase = 0.0f;
   }
}

// HH: Added for Tribes 2 compatibility. The first body is the whole beam: where
// it starts and ends, whether it hit and whether that was water, and the source
// and slot a targeting beam follows the aim of. A client works the follow out
// for itself, so the body only has to name the source.
void BeamProjectileT2::getT2Body(T2Layout::Body *body, bool isInitial, U32 mask,
                                 NetConnection *conn) const
{
   Parent::getT2Body(body, isInitial, mask, conn);

   body->hasRotation = false;
   body->hasScale = false;
   body->flightWords = true;

   if(!isInitial)
      return;

   const S32 ghost = launchSourceGhost(SimObjectId(mLaunchSource), conn);

   body->beamInitial = true;
   body->hasPosition = true;
   body->position = mStart;
   body->hasExplodePoint = true;
   body->explodePoint = mEnd;
   body->beamHit = mHit;
   body->beamWet = mWet;
   body->beamFollow = !mFades && ghost >= 0;
   body->hasBeamEnergy = true;
   body->beamEnergy = 1.0f;

   if(ghost >= 0)
   {
      body->hasSourceObject = true;
      body->sourceObject = U32(ghost);
      body->sourceSlot = U32(mLaunchSlot);
   }
}

void BeamProjectileT2::processTick(const Move *move)
{
   Parent::processTick(move);

   // A targeting beam's end follows where its source aims on the server
   // too (0x006493d0), so getTargetPoint gives what it is on when it is let
   // go: the bomber's beacon goes there (BomberTargetingImage::deconstruct).
   if(!isServerObject() || mFades || !mData)
      return;

   ShapeBase *src = NULL;
   if(!mLaunchSource || !Sim::findObject(SimObjectId(mLaunchSource), src))
      return;

   VectorF aim;
   src->getMuzzlePoint(mLaunchSlot, &mStart);
   src->getMuzzleVector(mLaunchSlot, &aim);
   mEnd = mStart + aim * mData->range;

   RayInfo info;
   src->disableCollision();
   mHit = getContainer()->castRay(mStart, mEnd,
                                  sProjectileCollisionMask | WaterObjectType,
                                  &info);
   src->enableCollision();
   if(mHit)
   {
      mEnd = info.point;
      mWet = info.object && (info.object->getTypeMask() & WaterObjectType);
   }
}

void BeamProjectileT2::advanceTime(F32 dt)
{
   Parent::advanceTime(dt);

   if(!mData || dt <= 0.0f)
      return;

   mElapsed += dt;

      // A targeting beam starts at its source's muzzle wherever that has got
      // to (0x006497b0); a sniper shot only while it follows.
   ShapeBase *src = source();
   if(src && (mFollow || !mFades))
      src->getRenderMuzzlePoint(mSourceSlot, &mStart);

   if(mFollow && src)
   {
         // Its end is as far as the source can aim it, or the first thing
         // in the way (0x006493d0).
      VectorF aim;
      src->getRenderMuzzleVector(mSourceSlot, &aim);
      mEnd = mStart + aim * mData->range;

      RayInfo info;
      src->disableCollision();
      mHit = getContainer()->castRay(mStart, mEnd,
                                     sProjectileCollisionMask | WaterObjectType,
                                     &info);
      src->enableCollision();
      if(mHit)
         mEnd = info.point;
   }
   else if(mEase >= 0.0f)
   {
      mEase += dt;
      const F32 t = mClampF(mEase / mEaseTime, 0.0f, 1.0f);
      mEnd = mEndFrom + (mEndTo - mEndFrom) * t;
      if(t >= 1.0f)
         mEase = -1.0f;
   }
}

void BeamProjectileT2::prepRenderImage(SceneRenderState *state)
{
   if(!mData || (mFades && mElapsed >= mData->fadeTime))
      return;

   ObjectRenderInst *ri = state->getRenderPass()->allocInst<ObjectRenderInst>();
   ri->renderDelegate.bind(this, &BeamProjectileT2::renderBeam);
   ri->type = RenderPassManager::RIT_Foliage;
   state->getRenderPass()->addInst(ri);
}

/// One quad from the start to the end, width wide, flat into the view; its
/// texture runs along it from u0 for du (0x00677b80).
void BeamProjectileT2::drawQuad(const VectorF &across, F32 width, F32 u0,
                                F32 du)
{
   const Point3F side = across * (width * 0.5f);

   PrimBuild::begin(GFXTriangleFan, 4);
   PrimBuild::texCoord2f(u0, 0.0f);
   PrimBuild::vertex3fv(mStart + side);
   PrimBuild::texCoord2f(u0, 1.0f);
   PrimBuild::vertex3fv(mStart - side);
   PrimBuild::texCoord2f(u0 + du, 1.0f);
   PrimBuild::vertex3fv(mEnd - side);
   PrimBuild::texCoord2f(u0 + du, 0.0f);
   PrimBuild::vertex3fv(mEnd + side);
   PrimBuild::end();
}

/// How much of its flare a beam's start shows: none unless the beam comes
/// at the camera and the camera faces it, and all of it only straight down
/// the beam, flareAngle being where it runs out (0x00642940).
F32 BeamProjectileT2::flareShare(SceneRenderState *state, const VectorF &along)
{
   const Point3F eye = state->getCameraPosition();
   VectorF toStart = mStart - eye;
   toStart.normalizeSafe();
   const F32 dot = mDot(toStart, along);

   VectorF facing;
   state->getCameraTransform().getColumn(1, &facing);
   if(dot >= -0.5f || mDot(facing, along) >= -0.5f)
      return 0.0f;

   ShapeBase *src = source();
   RayInfo info;
   if(src)
      src->disableCollision();
   const bool hidden = getContainer()->castRay(eye, mStart,
                          sProjectileCollisionMask | WaterObjectType, &info);
   if(src)
      src->enableCollision();
   if(hidden || mData->maxFlareSize <= 0.0f)
      return 0.0f;

   const F32 edge = -mCos(mDegToRad(mData->flareAngle));
   if(dot >= edge)
      return mData->minFlareSize / mData->maxFlareSize;

   return (dot - edge) / (-1.0f - edge);
}

/// A square facing the camera, width wide and turned spin radians in the
/// view, as retail draws its flares.
void BeamProjectileT2::drawSprite(SceneRenderState *state, const Point3F &at,
                                  F32 width, F32 spin)
{
   const MatrixF &cam = state->getCameraTransform();
   VectorF right, up;
   cam.getColumn(0, &right);
   cam.getColumn(2, &up);

   const F32 half = width * 0.5f;
   const F32 c = mCos(spin) * half;
   const F32 s = mSin(spin) * half;
   const VectorF a = right * c + up * s;
   const VectorF b = up * c - right * s;

   PrimBuild::begin(GFXTriangleFan, 4);
   PrimBuild::texCoord2f(0.0f, 0.0f);
   PrimBuild::vertex3fv(at - a - b);
   PrimBuild::texCoord2f(0.0f, 1.0f);
   PrimBuild::vertex3fv(at - a + b);
   PrimBuild::texCoord2f(1.0f, 1.0f);
   PrimBuild::vertex3fv(at + a + b);
   PrimBuild::texCoord2f(1.0f, 0.0f);
   PrimBuild::vertex3fv(at + a - b);
   PrimBuild::end();
}

/// SniperProjectile::renderObject (0x00642820) and TargetProjectile's
/// (0x00647de0): the flare at the start, the glow at a targeting beam's
/// end, then the beam in two passes.
void BeamProjectileT2::renderBeam(ObjectRenderInst *, SceneRenderState *state,
                                  BaseMatInstance *overrideMat)
{
   if(overrideMat)
      return;

   const Point3F eye = state->getCameraPosition();
   VectorF along = mEnd - mStart;
   const F32 length = along.len();
   if(length < 0.001f)
      return;
   along /= length;

   VectorF across = mCross(along, mStart - eye);
   if(across.isZero())
      return;
   across.normalize();

   if(mBeamSB.isNull())
   {
      GFXStateBlockDesc desc;
      desc.setBlend(true, GFXBlendSrcAlpha, GFXBlendInvSrcAlpha);
      desc.setCullMode(GFXCullNone);
      desc.zWriteEnable = false;
      desc.samplersDefined = true;
      desc.samplers[0] = GFXSamplerStateDesc::getWrapLinear();
      mBeamSB = GFX->createStateBlock(desc);

      desc.setZReadWrite(false, false);
      desc.samplers[0] = GFXSamplerStateDesc::getClampLinear();
      mFlareSB = GFX->createStateBlock(desc);

      desc.setBlend(true, GFXBlendOne, GFXBlendOne);
      mGlowSB = GFX->createStateBlock(desc);
   }

   const F32 t = mFades ? mClampF(mElapsed / mData->fadeTime, 0.0f, 1.0f)
                        : 0.0f;
   ColorF color = mData->color;
   color.alpha = 1.0f - t;

      // The flare is pixels across wherever the start is, which is how far
      // away a world-sized one has to be scaled.
   const F32 share = flareShare(state, along);
   const GFXTexHandle &flare = mData->texture[mFades ? 0 : 1];
   if(share > 0.0f && flare.isValid())
   {
      VectorF facing;
      state->getCameraTransform().getColumn(1, &facing);
      const F32 depth = getMax(mDot(mStart - eye, facing), 0.01f);
      const F32 width = mData->maxFlareSize * share * depth /
                        state->getWorldToScreenScale().y;

      GFX->setStateBlock(mFlareSB);
      GFX->setTexture(0, flare);
      PrimBuild::color(color);
      drawSprite(state, mStart, width, mElapsed);
      drawSprite(state, mStart, width * 0.75f, -mElapsed);
   }

      // A targeting beam's end glows green over whatever it is on, unless
      // something else is in the way (0x00648090, 0x00648cb0).
   if(!mFades && mData->texture[3].isValid())
   {
      const Point3F glow = mEnd - along * 0.2f;
      ShapeBase *src = source();
      RayInfo info;
      if(src)
         src->disableCollision();
      const bool hidden = getContainer()->castRay(eye, glow,
                          sProjectileCollisionMask | WaterObjectType, &info);
      if(src)
         src->enableCollision();

      if(!hidden)
      {
         GFX->setStateBlock(mGlowSB);
         GFX->setTexture(0, mData->texture[3]);
         PrimBuild::color4f(0.0f, 1.0f, 0.0f, 1.0f);
         drawSprite(state, mEnd, 0.6f, 0.0f);
      }
   }

   GFX->setStateBlock(mBeamSB);

   if(mFades)
   {
         // A sniper shot widens as it fades, its core white and its colour
         // over it a texture that tears as it goes (0x00642f60).
      const F32 width = mData->startWidth +
                        (mData->endWidth - mData->startWidth) * t;
      const U32 rip = getMin(U32(t * 10.0f + 1.0f), U32(BeamProjectileDataT2::MaxTextures - 1));

      GFX->setTexture(0, mData->texture[11]);
      PrimBuild::color4f(1.0f, 1.0f, 1.0f, 1.0f - t);
      drawQuad(across, width, 0.0f, 1.0f);

      GFX->setTexture(0, mData->texture[rip]);
      PrimBuild::color(color);
      drawQuad(across, width * 1.25f, -mData->pulseSpeed * mElapsed * 0.5f,
               length * mData->pulseLength);
   }
   else
   {
         // A targeting beam is a pulse running out along it under a steady
         // core (0x00648810).
      PrimBuild::color(color);
      GFX->setTexture(0, mData->texture[2]);
      drawQuad(across, mData->pulseWidth, -mData->pulseSpeed * mElapsed,
               length * mData->pulseLength);

      GFX->setTexture(0, mData->texture[0]);
      drawQuad(across, mData->startWidth, 0.0f, 1.0f);
   }
}

#define IMPLEMENT_BEAM_T2( className, fades, easeTime )                      \
   class className : public BeamProjectileT2                                 \
   {                                                                         \
      typedef BeamProjectileT2 Parent;                                       \
   public:                                                                   \
      className() { mFades = fades; mEaseTime = easeTime; }                  \
      DECLARE_CONOBJECT(className);                                          \
   };                                                                        \
   IMPLEMENT_CO_NETOBJECT_V1(className);                                     \
   ConsoleDocClass( className, "@brief A Tribes 2 beam.\n\n@internal" )

// A sniper shot's moved end takes ten ticks to get there, a targeting
// beam's 0.15 seconds.
IMPLEMENT_BEAM_T2( SniperProjectile, true,  0.32f );
IMPLEMENT_BEAM_T2( TargetProjectile, false, 0.15f );

DefineEngineMethod( TargetProjectile, getTargetPoint, const char *, (),,
   "@brief Where the beam is on something, and 0, or \"0 0 0 -1\" while it "
   "reaches nothing.\n\n@internal" )
{
   // 0x00647990.
   Point3F point;
   if(!object->getTargetPoint(&point))
      return "0 0 0 -1";

   char *ret = Con::getReturnBuffer(256);
   dSprintf(ret, 256, "%f %f %f %d", point.x, point.y, point.z, 0);
   return ret;
}

//----------------------------------------------------------------------------

/// What a repair beam's datablock says about how it is drawn. It shares only
/// its range with the sniper's beam, so it is its own class rather than more
/// fields on that one: a width, the segments it is built from, how fast the
/// texture runs along it, how often that texture repeats, how often it leaves
/// a fading copy of itself behind and how long one of those lives, and the
/// angle off the muzzle it will still be drawn at.
class RepairProjectileDataT2 : public ProjectileDataT2
{
   typedef ProjectileDataT2 Parent;

public:
   F32    range;
   F32    width;
   U32    segments;
   F32    speed;
   F32    texRepeat;
   F32    blurFreq;
   F32    blurLifetime;
   F32    cutoffAngle;      ///< degrees
   String textureName[3];
   GFXTexHandle texture[3];

   RepairProjectileDataT2();
   bool unpackData(BitStream *stream, U32 classId);
   bool preload(bool server, String &errorStr);

      // HH: Added for Tribes 2 compatibility.
   static void initPersistFields();
   void publishT2Data() override;
   void publishT2Strings() override;
   void readT2Strings() override;

      /// How many strings its own middle carries: two for a repair beam and
      /// three for an ELF.
   virtual U32 beamStrings() const { return 2; }

   DECLARE_CONOBJECT(RepairProjectileDataT2);
};

IMPLEMENT_CONOBJECT(RepairProjectileDataT2);

ConsoleDocClass( RepairProjectileDataT2,
   "@brief What a Tribes 2 repair beam's datablock says about how it is "
   "drawn.\n\n@internal" );

RepairProjectileDataT2::RepairProjectileDataT2()
   : range(10.0f),
     width(0.15f),
     segments(20),
     speed(1.0f),
     texRepeat(0.2f),
     blurFreq(10.0f),
     blurLifetime(1.0f),
     cutoffAngle(25.0f)
{
   // What every repair beam a retail server sends is drawn with.
   textureName[0] = "special/redbump2";
   textureName[1] = "special/redflare";
}

bool RepairProjectileDataT2::unpackData(BitStream *stream, U32 classId)
{
   if(!Parent::unpackData(stream, classId))
      return false;

   F32 value;
   U32 word;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbBeamRange, &value))
      range = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbRepairWidth, &value))
      width = value;
   if(T2Layout::lastDataBlockWord(T2Layout::T2DbRepairSegments, &word))
      segments = word ? word : 1;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbRepairSpeed, &value))
      speed = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbRepairTexRepeat, &value))
      texRepeat = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbRepairBlurFreq, &value))
      blurFreq = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbRepairBlurLifetime, &value))
      blurLifetime = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbRepairCutoffAngle, &value))
      cutoffAngle = value;
   return true;
}

// HH: A repair beam's own run. Its two textures are the ones retail's engine
// is built with, which no script names.
void RepairProjectileDataT2::initPersistFields()
{
   Parent::initPersistFields();

   addField("beamRange",   TYPEID< F32 >(), Offset(range, RepairProjectileDataT2),
      "How far it reaches.");
   addField("beamWidth",   TYPEID< F32 >(), Offset(width, RepairProjectileDataT2),
      "How wide it is drawn.");
   addField("numSegments", TYPEID< S32 >(), Offset(segments, RepairProjectileDataT2),
      "How many lengths it is drawn in.");
   addField("texRepeat",   TYPEID< F32 >(), Offset(texRepeat, RepairProjectileDataT2),
      "How often its texture repeats along it.");
   addField("blurFreq",    TYPEID< F32 >(), Offset(blurFreq, RepairProjectileDataT2),
      "How fast it shimmers.");
   addField("blurLifetime",TYPEID< F32 >(), Offset(blurLifetime, RepairProjectileDataT2),
      "And how long a shimmer lasts.");
   addField("cutoffAngle", TYPEID< F32 >(), Offset(cutoffAngle, RepairProjectileDataT2),
      "Degrees off aim it will still hold a target within.");
   addField("textures",    TypeRealString,
      Offset(textureName, RepairProjectileDataT2), 3,
      "The beam's textures, two for a repair gun and three for an ELF.");
}

void RepairProjectileDataT2::publishT2Data()
{
   Parent::publishT2Data();

   T2Layout::publishDataBlockWhole(T2Layout::T2DbBeamRange, range);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbRepairWidth, width);
   T2Layout::publishDataBlockWord(T2Layout::T2DbRepairSegments, segments);
   // The node between its segments and its texture repeat, which every body
   // carries as a one and no script sets.
   T2Layout::publishDataBlockWhole(T2Layout::T2DbRepairSpeed, speed);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbRepairTexRepeat, texRepeat);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbRepairBlurFreq, blurFreq);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbRepairBlurLifetime, blurLifetime);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbRepairCutoffAngle, cutoffAngle);
}

void RepairProjectileDataT2::publishT2Strings()
{
   for(U32 i = 0; i < beamStrings(); i++)
      T2Layout::publishDataBlockString(T2Layout::T2DbProjectileString + i,
                                       textureName[i].c_str());
}

void RepairProjectileDataT2::readT2Strings()
{
   for(U32 i = 0; i < beamStrings(); i++)
   {
      const char *at = T2Layout::lastDataBlockString(
                          T2Layout::T2DbProjectileString + i);
      if(at)
         textureName[i] = at;
   }
}

bool RepairProjectileDataT2::preload(bool server, String &errorStr)
{
   if(!Parent::preload(server, errorStr))
      return false;

   if(!server)
      for(U32 i = 0; i < 3; i++)
         if(textureName[i].isNotEmpty())
            texture[i].set(String("textures/") + textureName[i],
                           &GFXDefaultStaticDiffuseProfile,
                           "RepairProjectileT2");

   return true;
}

/// Tribes 2 does not draw a beam as a straight line. It fits a quadratic to
/// three points -- the muzzle, a control point one beam-length along the gun's
/// barrel, and the far end -- and walks that. The weighting is its own:
/// P(t) = (p2 - p1)t^2 + (p1 - p0)t + p0, which passes through p0 and p2 and
/// leaves p0 along p1, so the beam exits down the barrel and bends to whatever
/// it has hold of.
struct T2BeamCurve
{
   Point3F quad;
   Point3F lin;
   Point3F con;

   void set(const Point3F &p0, const Point3F &p1, const Point3F &p2)
   {
      quad = p2 - p1;
      lin  = p1 - p0;
      con  = p0;
   }

   Point3F at(F32 t) const { return quad * (t * t) + lin * t + con; }
};

/// A strip of quads along a curve, each turned flat into the view, with the
/// texture running along it. The texture repeats over the straight distance
/// between the curve's ends times the datablock's repeat -- a multiplier, not
/// a divisor -- and slides along by the scroll it is given.
///
/// Tribes 2 has two of these: one for a beam, which leaves the colour to its
/// caller (0x0044da90), and one for a fading copy of a beam, which carries a
/// colour and draws the first pair of corners at no alpha at all so that the
/// copy comes out of the muzzle rather than starting there (0x0044de00).
static void drawT2BeamRibbon(const T2BeamCurve &curve, U32 segments,
                             F32 halfWidth, F32 scroll, F32 repeats,
                             const Point3F &eye, const ColorF *color = NULL)
{
   if(segments < 2)
      return;

   const F32 span = (curve.at(1.0f) - curve.at(0.0f)).len() * repeats;
   const F32 step = 1.0f / F32(segments);

   PrimBuild::begin(GFXTriangleStrip, segments * 2);
   for(U32 i = 0; i < segments; i++)
   {
      const F32 t = F32(i) / F32(segments - 1);
      const Point3F p = curve.at(t);

         // The last point has nothing after it to look towards, so it takes
         // the direction it arrived from instead.
      VectorF along = i + 1 == segments
                         ? p - curve.at(F32(segments - 1) / F32(segments))
                         : curve.at(t + step) - p;
      if(along.isZero())
         continue;
      along.normalize();

         // Tribes 2 drops a point only when the step along the curve is
         // degenerate, never when the corner offset is (0x0044dfb2). Dropping
         // one pair out of a strip welds the strip across the gap, which puts
         // a triangle the width of the beam across the view.
      VectorF across = mCross(along, p - eye);
      if(across.isZero())
         across.set(0.0f, 0.0f, 0.0f);
      else
      {
         across.normalize();
         across *= halfWidth;
      }

      if(color)
         PrimBuild::color4f(color->red, color->green, color->blue,
                            i == 0 ? 0.0f : color->alpha);

      const F32 u = span * t + scroll;
      PrimBuild::texCoord2f(u, 0.0f); PrimBuild::vertex3fv(p + across);
      PrimBuild::texCoord2f(u, 1.0f); PrimBuild::vertex3fv(p - across);
   }
   PrimBuild::end();
}

/// A beam runs from its source's muzzle to whatever it has hold of, and stays
/// there while the trigger is down: the server sends it once with the two
/// objects and the client keeps both ends on them.
class RepairProjectileT2 : public GameBase
{
   typedef GameBase Parent;

protected:
      /// What a repair beam leaves behind it: a copy of the curve it was
      /// drawn along, which fades and widens where it stands until it has
      /// outlived the datablock's blurLifetime. Tribes 2 keeps room for five
      /// (0x00645c40 walks this+0x360 five times in steps of 0x58).
   enum { NumBlurs = 5 };

   struct Blur
   {
      F32 age;
      F32 life;
      F32 alpha;
      T2BeamCurve curve;
   };

   RepairProjectileDataT2 *mData;
   SimObjectId mSourceObject;
   U32         mSourceSlot;
   SimObjectId mTargetObject;
   F32         mElapsed;
   F32         mBlurTime;
   Point3F     mStart;
   VectorF     mAim;
   Point3F     mHit;
   Point3F     mEnd;
   bool        mEndPlaced;
   T2BeamCurve mCurve;
   bool        mHaveEnds;
   Blur        mBlur[NumBlurs];
   GFXStateBlockRef mBeamSB;
   GFXStateBlockRef mFlareSB;

   ShapeBase *resolve(SimObjectId id) const;
   void ageBlur(F32 dt);
   bool flareVisible(const Point3F &eye);
   void drawFlare(const Point3F &eye) const;
   void drawBlur(const Point3F &eye) const;
   virtual void renderBeam(ObjectRenderInst *ri, SceneRenderState *state,
                           BaseMatInstance *overrideMat);

public:
   RepairProjectileT2();

   static void initPersistFields();
   bool onAdd();
   void onRemove();
   bool onNewDataBlock(GameBaseData *dptr, bool reload);
   void getT2Body(T2Layout::Body *body, bool isInitial, U32 mask,
                  NetConnection *conn) const;
   void onT2BodyRead(const T2Layout::Body &body);
   virtual void advanceTime(F32 dt);
   void prepRenderImage(SceneRenderState *state);

   DECLARE_CONOBJECT(RepairProjectileT2);
};

IMPLEMENT_CONOBJECT(RepairProjectileT2);

ConsoleDocClass( RepairProjectileT2,
   "@brief A Tribes 2 repair beam.\n\n@internal" );

RepairProjectileT2::RepairProjectileT2()
   : mData(NULL),
     mSourceObject(0),
     mSourceSlot(0),
     mTargetObject(0),
     mElapsed(0.0f),
     mBlurTime(0.0f),
     mStart(0.0f, 0.0f, 0.0f),
     mAim(0.0f, 1.0f, 0.0f),
     mHit(0.0f, 0.0f, 0.0f),
     mEnd(0.0f, 0.0f, 0.0f),
     mEndPlaced(false),
     mHaveEnds(false)
{
   mTypeMask |= ProjectileObjectType;

   for(U32 i = 0; i < NumBlurs; i++)
   {
      mBlur[i].age   = 0.0f;
      mBlur[i].life  = 0.0f;
      mBlur[i].alpha = 0.0f;
   }
}

// HH: Added for Tribes 2 compatibility. A server's scripts make a repair beam
// with `new RepairProjectile() { dataBlock = DefaultRepairBeam;
// initialDirection = ...; initialPosition = ...; sourceObject = %player;
// sourceSlot = $WeaponSlot; targetObject = %player.repairing; }`
// (repairpack.cs). Without these the beam had no ends to send, and no client
// drew it. Its start and aim are left out: a client places both ends from
// the objects every frame.
void RepairProjectileT2::initPersistFields()
{
   Parent::initPersistFields();

   addField("sourceObject", TYPEID< S32 >(),
      Offset(mSourceObject, RepairProjectileT2),
      "What the beam leaves from.");
   addField("sourceSlot",   TYPEID< S32 >(),
      Offset(mSourceSlot, RepairProjectileT2),
      "The image slot on the source the beam leaves by.");
   addField("targetObject", TYPEID< S32 >(),
      Offset(mTargetObject, RepairProjectileT2),
      "What the beam has hold of.");
}

// HH: Added for Tribes 2 compatibility. RepairProjectile::packUpdate
// (0x006453f0): an initial body names the source, its slot and the target by
// their ghost indices, and only when the connection has ghosted both;
// otherwise it says neither and the client draws nothing.
void RepairProjectileT2::getT2Body(T2Layout::Body *body, bool isInitial,
                                   U32 mask, NetConnection *conn) const
{
   Parent::getT2Body(body, isInitial, mask, conn);

   body->hasRotation = false;
   body->hasScale = false;

   if(!isInitial)
      return;

   body->beamInitial = true;

   const S32 source = launchSourceGhost(mSourceObject, conn);
   const S32 target = launchSourceGhost(mTargetObject, conn);
   if(source < 0 || target < 0)
      return;

      // The flag in front of the source is the one a flight's source sits
      // behind, which goes out only with a flight's words.
   body->flightWords = true;
   body->hasSourceObject = true;
   body->sourceObject = U32(source);
   body->sourceSlot = getMin(mSourceSlot, U32(ShapeBase::MaxMountedImages - 1));
   body->hasBeamTarget = true;
   body->beamTarget = U32(target);
}

bool RepairProjectileT2::onAdd()
{
   if(!Parent::onAdd())
      return false;

      // Both ends move with the objects they are on, so the beam is given
      // the same global box the other beams have rather than one that would
      // have to be chased every tick.
   setGlobalBounds();
   resetWorldBox();
   addToScene();
   return true;
}

void RepairProjectileT2::onRemove()
{
   removeFromScene();
   Parent::onRemove();
}

bool RepairProjectileT2::onNewDataBlock(GameBaseData *dptr, bool reload)
{
   mData = dynamic_cast<RepairProjectileDataT2 *>(dptr);
   if(!mData || !Parent::onNewDataBlock(dptr, reload))
      return false;

   return true;
}

ShapeBase *RepairProjectileT2::resolve(SimObjectId id) const
{
   ShapeBase *obj = NULL;
   if(id)
      Sim::findObject(id, obj);
   return obj;
}

void RepairProjectileT2::onT2BodyRead(const T2Layout::Body &body)
{
   Parent::onT2BodyRead(body);

   NetConnection *conn = NetConnection::getConnectionToServer();

   if(body.hasSourceObject)
   {
      NetObject *obj = conn ? conn->resolveGhost(S32(body.sourceObject))
                            : NULL;
      mSourceObject = obj ? obj->getId() : 0;
      mSourceSlot = getMin(body.sourceSlot,
                           U32(ShapeBase::MaxMountedImages - 1));
   }

   if(body.hasBeamTarget)
   {
      NetObject *obj = conn ? conn->resolveGhost(S32(body.beamTarget))
                            : NULL;
      mTargetObject = obj ? obj->getId() : 0;
   }
}

/// RepairProjectile::advanceTime (0x006457d0). Both of a beam's ends are
/// objects, so it is placed from scratch every frame rather than flown.
void RepairProjectileT2::advanceTime(F32 dt)
{
   Parent::advanceTime(dt);

   if(!mData || dt <= 0.0f)
      return;

      // Nothing is drawn at all without both ends: Tribes 2 leaves from here
      // before it has a muzzle to run from (0x006457ee).
   ShapeBase *src = resolve(mSourceObject);
   ShapeBase *dst = resolve(mTargetObject);
   mHaveEnds = src != NULL && dst != NULL;
   if(!mHaveEnds)
      return;

   mElapsed += dt;
   mBlurTime += dt;

   src->getRenderMuzzlePoint(mSourceSlot, &mStart);

      // Not the muzzle node's own forward. Tribes 2's getRenderMuzzleVector
      // bends it onto whatever is straight ahead of the firer's eye, and it
      // does so for a ghost as well as for the player this machine drives --
      // the connection it asks is the one the ghost came down, which every
      // client has. weapon_elf.dts's Muzzlepoint node faces up, so without
      // the bend the beam leaves the gun into the sky.
   MatrixF muzzle;
   src->getRenderMuzzleTransform(mSourceSlot, &muzzle);
   if(!src->getCorrectedAim(muzzle, &mAim))
      muzzle.getColumn(1, &mAim);

      // The far end is where the aim meets the thing being repaired, not that
      // thing's middle: the beam lands on the part of the shape being aimed
      // at. The cast is made with the target's own type mask (0x00645905), so
      // only something of its kind can be hit, and an answer that is not the
      // target is thrown away and the last point held.
   RayInfo info;
   if(getContainer()->castRay(mStart, mStart + mAim * mData->range,
                              dst->getTypeMask(), &info)
      && info.object == dst)
   {
      mHit = info.point;
      if(!mEndPlaced)
      {
            // The first one is taken as it stands, or the beam would reel in
            // from wherever the end happened to be.
         mEndPlaced = true;
         mEnd = mHit;
      }
   }

      // After that the drawn end chases the aimed-at point instead of jumping
      // to it, which is what slides the beam over a shape as the gun turns.
   mEnd += (mHit - mEnd) * dt * 2.0f;

   mCurve.set(mStart, mStart + mAim * (mEnd - mStart).len(), mEnd);

   ageBlur(dt);
}

/// RepairProjectile::updateBlur (0x00645c40), which only a ghost runs: age
/// every copy of the beam, and once a blurFreq of a second has gone by leave
/// another behind in the first slot that has expired.
void RepairProjectileT2::ageBlur(F32 dt)
{
   if(!isGhost())
      return;

   for(U32 i = 0; i < NumBlurs; i++)
      mBlur[i].age += dt;

   const F32 interval = 1.0f / mData->blurFreq;
   if(mBlurTime <= interval)
      return;
   mBlurTime -= interval;

   for(U32 i = 0; i < NumBlurs; i++)
      if(mBlur[i].age >= mBlur[i].life)
      {
         mBlur[i].age   = 0.0f;
         mBlur[i].life  = mData->blurLifetime;
         mBlur[i].alpha = 0.5f;
         mBlur[i].curve.set(mStart,
                            mStart + mAim * (mStart - mEnd).len(), mEnd);
         return;
      }
}

void RepairProjectileT2::prepRenderImage(SceneRenderState *state)
{
   if(!mData || !mHaveEnds || mData->texture[0].isNull())
      return;

   ObjectRenderInst *ri = state->getRenderPass()->allocInst<ObjectRenderInst>();
   ri->renderDelegate.bind(this, &RepairProjectileT2::renderBeam);
   ri->type = RenderPassManager::RIT_Foliage;
   state->getRenderPass()->addInst(ri);
}

/// Whether the flare where the beam lands can be seen from the camera
/// (0x006465a0): not if the beam is coming back at the camera, and not if
/// anything but the two ends stands between the two.
bool RepairProjectileT2::flareVisible(const Point3F &eye)
{
   ShapeBase *src = resolve(mSourceObject);
   ShapeBase *dst = resolve(mTargetObject);
   if(!src || !dst)
      return false;

   VectorF along = mEnd - mStart;
   VectorF toEnd = mEnd - eye;
   if(along.isZero() || toEnd.isZero())
      return false;
   along.normalize();
   toEnd.normalize();

      // Looking into the beam rather than along it, within about forty
      // degrees of head on, and there is no flare (0x00646952).
   if(mDot(along, toEnd) < -0.75f)
      return false;

      // The firer is stepped over as well as the target unless some client is
      // watching it from outside its own head, which is the one case where
      // its body is between the camera and the beam (0x00646602).
   const GameConnection *conn = src->getControllingClient();
   const bool skipSource = conn == NULL || conn->isFirstPerson();

   dst->disableCollision();
   if(skipSource)
      src->disableCollision();

   RayInfo info;
   const bool blocked = getContainer()->castRay(eye + toEnd * 0.5f, mEnd,
                                                0xFFFFFFFF, &info);

   if(skipSource)
      src->enableCollision();
   dst->enableCollision();

   return !blocked;
}

/// RepairProjectile::renderFlare (0x00646a20): three billboards of the
/// beam's second texture where it lands, each its own size and turning at its
/// own rate, drawn through anything in front of them.
void RepairProjectileT2::drawFlare(const Point3F &eye) const
{
   static const F32 sSize[3] = { 2.00f, 1.70f, 1.82f };
   static const F32 sSpin[3] = { 0.15f, -0.10f, 0.05f };

   VectorF toEye = eye - mEnd;
   if(toEye.isZero())
      return;
   toEye.normalize();

   VectorF right = mCross(toEye, VectorF(0.0f, 0.0f, 1.0f));
   if(right.isZero())
      right = mCross(toEye, VectorF(0.0f, 1.0f, 0.0f));
   right.normalize();
   const VectorF up = mCross(right, toEye);

   GFX->setStateBlock(mFlareSB);
   GFX->setupGenericShaders(GFXDevice::GSModColorTexture);
   GFX->setTexture(0, mData->texture[1]);

      // A third of white, and the alpha the beam was drawn with left where it
      // was: the flare is put down with glColor3f (0x00646a96).
   PrimBuild::color4f(1.0f / 3.0f, 1.0f / 3.0f, 1.0f / 3.0f, 1.0f);
   for(U32 i = 0; i < 3; i++)
   {
         // Six tenths is what the renderer asks for, halved because the
         // billboard is drawn a size across rather than a size out.
      const F32 half = sSize[i] * 0.6f * 0.5f;
      const F32 a = mElapsed * sSpin[i] * F32(M_2PI);
      const VectorF x = (right * mCos(a) + up * mSin(a)) * half;
      const VectorF y = (up * mCos(a) - right * mSin(a)) * half;

      PrimBuild::begin(GFXTriangleStrip, 4);
      PrimBuild::texCoord2f(0.0f, 0.0f); PrimBuild::vertex3fv(mEnd - x + y);
      PrimBuild::texCoord2f(0.0f, 1.0f); PrimBuild::vertex3fv(mEnd - x - y);
      PrimBuild::texCoord2f(1.0f, 0.0f); PrimBuild::vertex3fv(mEnd + x + y);
      PrimBuild::texCoord2f(1.0f, 1.0f); PrimBuild::vertex3fv(mEnd + x - y);
      PrimBuild::end();
   }
}

/// Every copy of the beam that has not yet outlived its lifetime, drawn in
/// the red of the beam's own texture, widening from three tenths of a metre
/// to eight and fading out over the first half of its life (0x006464b7,
/// 0x006464a3).
void RepairProjectileT2::drawBlur(const Point3F &eye) const
{
   for(U32 i = 0; i < NumBlurs; i++)
   {
      if(mBlur[i].age >= mBlur[i].life)
         continue;

      const F32 t = mBlur[i].age / mBlur[i].life;

         // Past half its life the alpha Tribes 2 works out goes negative, and
         // glColor4f clamps it to nothing: the second half of a copy's life is
         // spent invisible. Our own colour is packed into a byte, where a
         // negative alpha comes back out near opaque, so the copy has to be
         // dropped here instead.
      const F32 alpha = (mBlur[i].alpha - t) * mBlur[i].alpha;
      if(alpha <= 0.0f)
         continue;

      const F32 width = t * 0.5f + 0.3f;
      const ColorF color(1.0f, 0.0f, 0.0f, alpha);

      drawT2BeamRibbon(mBlur[i].curve, mData->segments, width * 0.5f,
                       -mElapsed * mData->speed, mData->texRepeat, eye,
                       &color);
   }
}

/// RepairProjectile::renderObject (0x00645fc0): the flare where the beam
/// lands, the beam itself, and the copies it has left behind it.
void RepairProjectileT2::renderBeam(ObjectRenderInst *, SceneRenderState *state,
                                    BaseMatInstance *overrideMat)
{
   if(overrideMat || !mHaveEnds)
      return;

   VectorF along = mEnd - mStart;
   if(along.isZero())
      return;
   along.normalize();

      // The beam is not drawn at all once the gun has swung too far off what
      // it has hold of. Tribes 2 measures that in ninetieths rather than
      // taking an arc cosine, and compares the answer against the cutoffAngle
      // its datablock carries (0x00646114).
   if(90.0f * (1.0f - mDot(along, mAim)) > mData->cutoffAngle)
      return;

   if(mBeamSB.isNull())
   {
      GFXStateBlockDesc desc;
      desc.setBlend(true, GFXBlendSrcAlpha, GFXBlendOne);
      desc.setCullMode(GFXCullNone);
      desc.zWriteEnable = false;
      desc.samplersDefined = true;
      desc.samplers[0] = GFXSamplerStateDesc::getWrapLinear();
      mBeamSB = GFX->createStateBlock(desc);

         // The flare is drawn through whatever is in front of it
         // (0x00646a41).
      desc.zEnable = false;
      mFlareSB = GFX->createStateBlock(desc);
   }

   const Point3F eye = state->getCameraPosition();

   GFX->setupGenericShaders(GFXDevice::GSModColorTexture);

   if(mData->texture[1].isValid() && flareVisible(eye))
      drawFlare(eye);

   GFX->setStateBlock(mBeamSB);
   GFX->setTexture(0, mData->texture[0]);

      // Twenty segments, a tenth of a metre either side and three quarters
      // alpha: Tribes 2 fixes all three in the renderer rather than reading
      // the numSegments and beamWidth its datablock carries.
   PrimBuild::color4f(1.0f, 1.0f, 1.0f, 0.75f);
   drawT2BeamRibbon(mCurve, 20, 0.1f, -mElapsed * mData->speed,
                    mData->texRepeat, eye);

   drawBlur(eye);
}

/// What an ELF beam's datablock says about how it is drawn: the beam's own
/// four words, two for the lightning that runs along it, and three textures.
class ELFProjectileDataT2 : public RepairProjectileDataT2
{
   typedef RepairProjectileDataT2 Parent;

public:
   F32 lightningWidth;
   F32 lightningDist;

      /// The sparks it throws, which its body carries as the one datablock of
      /// its own.
   ParticleEmitterData *emitter;
   U32                  emitterId;

   /// The cosine of the half-angle the gun will hold a target within.
   /// Tribes 2 calls the angle beamHitWidth, keeps it in degrees, clamps it
   /// to ninety and takes the cosine once in preload (0x0064aa14). It is not
   /// on the wire and no script sets it, so every beam uses the thirty
   /// degrees the constructor puts there.
   F32 hitAngleCos;

   ELFProjectileDataT2();
   bool unpackData(BitStream *stream, U32 classId);

      /// ELFProjectileData::calculateAim (0x0064aba0): straight at the
      /// target, at once, if it is within the beam's range.
   bool calculateAim(const Point3F &targetPos, const Point3F &targetVel,
                     const Point3F &sourcePos, const Point3F &sourceVel,
                     Point3F *outMin, F32 *outMinTime,
                     Point3F *outMax, F32 *outMaxTime)
   {
      using namespace retailMathT2;

      const Real dx = Real(targetPos.x) - sourcePos.x;
      const Real dy = Real(targetPos.y) - sourcePos.y;
      const Real dz = Real(targetPos.z) - sourcePos.z;
      const F32 dist = sqrtF(dy * dy + dx * dx + dz * dz);
      if(dist > range)
         return noAim(outMin, outMinTime, outMax, outMaxTime);

      Point3F aim;
      aim.set(F32(dx), F32(dy), F32(dz));
      *outMinTime = 0.0f;
      normalize(aim);
      *outMin = aim;
      *outMax = aim;
      *outMaxTime = *outMinTime;
      return true;
   }

      // HH: Added for Tribes 2 compatibility.
   static void initPersistFields();
   void publishT2Data() override;
   U32 beamStrings() const override { return 3; }

   DECLARE_CONOBJECT(ELFProjectileDataT2);
};

IMPLEMENT_CONOBJECT(ELFProjectileDataT2);

ConsoleDocClass( ELFProjectileDataT2,
   "@brief What a Tribes 2 ELF beam's datablock says about how it is drawn."
   "\n\n@internal" );

ELFProjectileDataT2::ELFProjectileDataT2()
   : lightningWidth(0.1f),
     lightningDist(0.15f),
     emitter(NULL),
     emitterId(0),
     hitAngleCos(mCos(mDegToRad(30.0f)))
{
   width = 0.1f;
   speed = 9.0f;
   texRepeat = 0.25f;
   range = 38.0f;

   // Its textures start empty, as a retail server's do.
   textureName[0] = "";
   textureName[1] = "";
   textureName[2] = "";
}

// HH: An ELF beam's own run: the beam, and the lightning that crawls along it.
void ELFProjectileDataT2::initPersistFields()
{
   Parent::initPersistFields();

   addField("mainBeamWidth",  TYPEID< F32 >(),
      Offset(width, ELFProjectileDataT2), "How wide the beam is drawn.");
   addField("mainBeamSpeed",  TYPEID< F32 >(),
      Offset(speed, ELFProjectileDataT2), "How fast its texture runs along it.");
   addField("mainBeamRepeat", TYPEID< F32 >(),
      Offset(texRepeat, ELFProjectileDataT2), "And how often that repeats.");
   addField("lightningWidth", TYPEID< F32 >(),
      Offset(lightningWidth, ELFProjectileDataT2),
      "How wide the lightning along it is.");
   addField("lightningDist",  TYPEID< F32 >(),
      Offset(lightningDist, ELFProjectileDataT2),
      "And how far it strays from the beam.");
   addField("emitter",        TYPEID< ParticleEmitterData >(),
      Offset(emitter, ELFProjectileDataT2),
      "The sparks it throws where it lands.");
}

void ELFProjectileDataT2::publishT2Data()
{
   // Not RepairProjectileDataT2's run: an ELF keeps the same members in
   // different nodes, and carries no blur or cutoff at all.
   ProjectileDataT2::publishT2Data();

   T2Layout::publishDataBlockWhole(T2Layout::T2DbBeamRange, range);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbElfBeamWidth, width);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbElfBeamSpeed, speed);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbElfBeamRepeat, texRepeat);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbElfLightningWidth, lightningWidth);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbElfLightningDist, lightningDist);

   const U32 id = emitter ? emitter->getId() - DataBlockObjectIdFirst
                          : emitterId;
   if(id)
      T2Layout::publishDataBlockWord(T2Layout::T2DbElfEmitter, id);
}

bool ELFProjectileDataT2::unpackData(BitStream *stream, U32 classId)
{
   if(!Parent::unpackData(stream, classId))
      return false;

   F32 value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbElfBeamWidth, &value))
      width = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbElfBeamSpeed, &value))
      speed = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbElfBeamRepeat, &value))
      texRepeat = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbElfLightningWidth, &value))
      lightningWidth = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbElfLightningDist, &value))
      lightningDist = value;

   U32 word;
   if(T2Layout::lastDataBlockWord(T2Layout::T2DbElfEmitter, &word))
      emitterId = word + DataBlockObjectIdFirst;

   return true;
}

/// An ELF beam is the same curve with three ropes of lightning threaded along
/// it and a flash where it lands.
///
/// The lightning is not simulated. Each rope is sixteen points; every point
/// but the two ends carries one random direction of length lightningDist,
/// drawn once and then redrawn thirty times a second, and the rope is just
/// the curve sampled at those sixteen places with the offsets added. Each
/// span of the rope wears one whole copy of the lightning texture, laid down
/// alternately forwards and backwards, which is what makes it read as a chain
/// of separate arcs rather than one stretched streak.
class ELFProjectileT2 : public RepairProjectileT2
{
   typedef RepairProjectileT2 Parent;

   enum {
      NumBolts  = 3,
      NumPoints = 16
   };

   /// Tribes 2 rolls the lightning again every tick.
   static const F32 sRollPeriod;

   ELFProjectileDataT2 *mElf;
   Point3F mOffset[NumBolts][NumPoints];
   F32     mSinceRoll;
   bool    mRoll;
   bool    mBlocked;
   GFXStateBlockRef mBoltSB;

   // HH: Added for Tribes 2 compatibility. The server's half of the beam:
   // what it has hold of, which it looks for itself every tick.
   enum
   {
      TargetMask = Parent::NextFreeMask << 0,
      NextFreeMask = Parent::NextFreeMask << 1
   };

   SimObjectPtr<ShapeBase> mTarget;

   void findTarget();
   static Point3F boxCentre(const SceneObject *obj);
   static Point3F holdPoint(SceneObject *obj);
   bool holdable(ShapeBase *obj, const Point3F &start, const VectorF &aim,
                 bool *keep);
   void holdTarget(ShapeBase *obj);
   void zapTarget(ShapeBase *target, const char *callback);

   void clipToTarget();
   void rollLightning();
   void drawLightning(U32 bolt, const Point3F &eye) const;
   void drawFlash(const Point3F &eye) const;

public:
   ELFProjectileT2();

   bool onAdd();
   void onRemove();
   bool onNewDataBlock(GameBaseData *dptr, bool reload);
   void processTick(const Move *move);
   void getT2Body(T2Layout::Body *body, bool isInitial, U32 mask,
                  NetConnection *conn) const;
   void onT2BodyRead(const T2Layout::Body &body);
   bool hasTarget() const { return bool(mTarget); }
   void advanceTime(F32 dt);
   void renderBeam(ObjectRenderInst *ri, SceneRenderState *state,
                   BaseMatInstance *overrideMat);

   DECLARE_CONOBJECT(ELFProjectileT2);
};

IMPLEMENT_CONOBJECT(ELFProjectileT2);

ConsoleDocClass( ELFProjectileT2,
   "@brief A Tribes 2 ELF beam.\n\n@internal" );

const F32 ELFProjectileT2::sRollPeriod = 1.0f / 30.0f;

ELFProjectileT2::ELFProjectileT2()
   : mElf(NULL),
     mSinceRoll(0.0f),
     mRoll(true),
     mBlocked(false)
{
   for(U32 b = 0; b < NumBolts; b++)
      for(U32 i = 0; i < NumPoints; i++)
         mOffset[b][i].set(0.0f, 0.0f, 0.0f);
}

bool ELFProjectileT2::onNewDataBlock(GameBaseData *dptr, bool reload)
{
   if(!Parent::onNewDataBlock(dptr, reload))
      return false;

   mElf = dynamic_cast<ELFProjectileDataT2 *>(dptr);
   return mElf != NULL;
}

// HH: Added for Tribes 2 compatibility. ELFProjectile's server side: it
// looks for a target as soon as it is added (0x0064b150) and again every tick
// (0x0064b380), and lets go of one when it is removed (0x0064b280).
bool ELFProjectileT2::onAdd()
{
   if(!Parent::onAdd())
      return false;

   if(isServerObject())
      findTarget();
   return true;
}

void ELFProjectileT2::onRemove()
{
   if(isServerObject() && bool(mTarget))
      zapTarget(mTarget, "unzapTarget");

   Parent::onRemove();
}

void ELFProjectileT2::processTick(const Move *move)
{
   Parent::processTick(move);

   if(isServerObject())
      findTarget();
}

/// What an ELF beam can hold, and what stops it: retail's two masks
/// (0x007abf68, and 0x007abf60 with it for the rays). StaticShapeObjectType
/// is not among them; a station, generator or sensor is held by the type its
/// datablock gives it.
static const U32 sElfTargetMask =
   PlayerObjectType | VehicleObjectType | TurretObjectType |
   SensorObjectType | StationObjectType | GeneratorObjectType |
   DamagableItemObjectType;
static const U32 sElfRayMask =
   StaticObjectType | TerrainObjectType | InteriorObjectType |
   ForceFieldObjectType | sElfTargetMask;

/// The script callbacks a change of target makes, on the datablock:
/// zapTarget (0x0064b590) and unzapTarget (0x0064b5f0), each given the beam,
/// the target and the shooter, as ELFProjectileData::zapTarget(%data,
/// %projectile, %target, %targeter) takes them.
void ELFProjectileT2::zapTarget(ShapeBase *target, const char *callback)
{
   if(!mData || !target)
      return;

   char shooter[16];
   dSprintf(shooter, sizeof(shooter), "%d", S32(mSourceObject));
   Con::executef(mData, callback, getIdString(), target->getIdString(),
                 shooter);
}

/// Change what the beam holds: let go of the old one, tell the clients, then
/// take hold of the new one (0x0064b80b).
void ELFProjectileT2::holdTarget(ShapeBase *obj)
{
   if(obj == mTarget)
      return;

   if(bool(mTarget))
      zapTarget(mTarget, "unzapTarget");

   setMaskBits(TargetMask);
   mTarget = obj;

   if(obj)
      zapTarget(obj, "zapTarget");
}

/// The middle of a shape's object box, scaled and placed in the world, which
/// is where retail measures a candidate from (0x0064bd5b).
Point3F ELFProjectileT2::boxCentre(const SceneObject *obj)
{
   Point3F centre = obj->getObjBox().getCenter();
   centre.convolve(obj->getScale());
   obj->getTransform().mulP(centre);
   return centre;
}

/// The point on a shape the beam ends on (0x0064d760). Retail casts the
/// shape's own ray from the middle of its object box straight up, then
/// straight down, a thousand metres each. Only a hit on the way down moves
/// the point: it is placed in the world unscaled. A hit on the way up, or
/// none at all, leaves the middle of the box.
Point3F ELFProjectileT2::holdPoint(SceneObject *obj)
{
   const Point3F centre = obj->getObjBox().getCenter();
   RayInfo info;
   if(!obj->castRay(centre, centre + Point3F(0.0f, 0.0f, 1000.0f), &info))
   {
      info = RayInfo();
      if(obj->castRay(centre, centre - Point3F(0.0f, 0.0f, 1000.0f), &info))
      {
         Point3F point = info.point;
         obj->getTransform().mulP(point);
         return point;
      }
   }
   return boxCentre(obj);
}

/// Whether the beam can take hold of a shape it found: one not mounted on
/// anything, with the curve the beam is drawn along clear to it, that can be
/// hurt. A destroyed one is not taken, but the search stops there and the beam
/// keeps what it had (*keep): retail returns at that point (0x0064b805,
/// 0x0064c042) and leaves the script to notice the target is gone.
bool ELFProjectileT2::holdable(ShapeBase *obj, const Point3F &start,
                               const VectorF &aim, bool *keep)
{
   *keep = false;
   if(!obj || obj->getObjectMount())
      return false;

   // The curve from the muzzle to the point the beam holds, bowed out along
   // the aim, as a client draws it (0x0064cd70). It is walked in sixteen
   // steps with the shooter left out and water in the mask (0x0064c650);
   // anything but the target on it is in the way.
   const Point3F end = holdPoint(obj);
   T2BeamCurve curve;
   curve.set(start, start + aim * (end - start).len(), end);

   ShapeBase *src = resolve(mSourceObject);
   if(src)
      src->disableCollision();

   Point3F from = curve.at(0.0f);
   RayInfo info;
   bool hit = false;
   for(U32 i = 0; i < 16 && !hit; i++)
   {
      const Point3F to = curve.at(F32(i + 1) * 0.0625f);
      hit = getContainer()->castRay(from, to, sElfRayMask | WaterObjectType,
                                    &info);
      from = to;
   }

   if(src)
      src->enableCollision();

   if(hit && info.object != obj)
      return false;

   if(obj->isInvincible())
      return false;

   if(obj->getDamageState() == ShapeBase::Destroyed)
   {
      *keep = true;
      return false;
   }

   return true;
}

/// ELFProjectile's target search (0x0064b650). First what lies straight down
/// the muzzle within beamRange; failing that, the first shape in the
/// container within beamRange and inside the cone of beamHitWidth about the
/// aim with nothing in the way. With neither, the beam lets go.
void ELFProjectileT2::findTarget()
{
   ShapeBase *src = resolve(mSourceObject);
   if(!src || !mElf)
      return;

   const U32 slot = getMin(mSourceSlot, U32(ShapeBase::MaxMountedImages - 1));
   Point3F start;
   VectorF aim;
   src->getMuzzlePoint(slot, &start);
   src->getMuzzleVector(slot, &aim);

   // Retail starts both searches 0.4 below the muzzle (0x0064b6be).
   start.z -= 0.4f;
   const F32 range = mData->range;
   const Point3F end = start + aim * range;

   bool keep;
   src->disableCollision();
   RayInfo info;
   const bool hit = getContainer()->castRay(start, end, sElfRayMask, &info);
   src->enableCollision();

   if(hit && info.object && (info.object->getTypeMask() & sElfTargetMask))
   {
      ShapeBase *obj = dynamic_cast<ShapeBase *>(info.object);
      if(holdable(obj, start, aim, &keep))
      {
         holdTarget(obj);
         return;
      }
      if(keep)
         return;
   }

   // The box the cone fits in: the start, the end, and the end pushed out
   // along each axis by the cone's radius there.
   const F32 spread = range * mSqrt(getMax(0.0f,
                         1.0f - mElf->hitAngleCos * mElf->hitAngleCos));
   Box3F box(start, start);
   box.extend(end);
   box.extend(end + Point3F(spread, spread, spread));
   box.extend(end - Point3F(spread, spread, spread));

   Vector<SceneObject *> found;
   getContainer()->findObjectList(box, sElfTargetMask, &found);

   for(U32 i = 0; i < found.size(); i++)
   {
      SceneObject *candidate = found[i];
      if(candidate->getObjectMount())
         continue;

      const Point3F centre = boxCentre(candidate);
      VectorF to = centre - start;
      const F32 dist = to.len();
      if(dist > range || dist <= 0.0f)
         continue;

      // Retail leaves the beam itself out of this ray, not the shooter
      // (0x0064befc); the beam has no collision of its own.
      const bool blocked =
         getContainer()->castRay(start, centre, sElfRayMask, &info) &&
         info.object != candidate;
      if(blocked)
         continue;

      to /= dist;
      if(mDot(to, aim) < mElf->hitAngleCos)
         continue;

      ShapeBase *obj = dynamic_cast<ShapeBase *>(candidate);
      if(!obj)
         continue;
      if(holdable(obj, start, aim, &keep))
      {
         holdTarget(obj);
         return;
      }
      if(keep)
         return;
   }

   holdTarget(NULL);
}

// HH: Added for Tribes 2 compatibility. ELFProjectile::packUpdate (0x0064d360)
// writes, after GameBase's part and on every update, a flag set while the
// beam has both a source and a target, then a flag set when the connection
// has ghosted both, then the source (11 bits), its slot (3 bits) and the
// target (11 bits). A client that reads the first flag clear lets go of both
// ends and draws nothing, so a beam with no target is not drawn.
void ELFProjectileT2::getT2Body(T2Layout::Body *body, bool isInitial,
                                U32 mask, NetConnection *conn) const
{
   GameBase::getT2Body(body, isInitial, mask, conn);

   body->hasPosition = false;
   body->hasRotation = false;
   body->hasScale = false;

   ShapeBase *target = mTarget;
   if(!mSourceObject || !target)
      return;

   body->beamInitial = true;

   const S32 source = launchSourceGhost(mSourceObject, conn);
   const S32 held = conn ? conn->getGhostIndex(target) : -1;
   if(source < 0 || held < 0)
      return;

   body->flightWords = true;
   body->hasSourceObject = true;
   body->sourceObject = U32(source);
   body->sourceSlot = getMin(mSourceSlot, U32(ShapeBase::MaxMountedImages - 1));
   body->hasBeamTarget = true;
   body->beamTarget = U32(held);
}

// HH: Added for Tribes 2 compatibility. The client's half of that update
// (0x0064d360's unpack): with the first flag clear the server has let go, so
// both ends go and the beam stops drawing.
void ELFProjectileT2::onT2BodyRead(const T2Layout::Body &body)
{
   Parent::onT2BodyRead(body);

   if(!body.beamInitial)
   {
      mSourceObject = 0;
      mTargetObject = 0;
   }
}

void ELFProjectileT2::rollLightning()
{
   for(U32 b = 0; b < NumBolts; b++)
      for(U32 i = 0; i < NumPoints; i++)
      {
            // The ends are pinned to the beam; everything between gets one
            // direction, at the distance the datablock allows.
         if(i == 0 || i + 1 == NumPoints)
         {
            mOffset[b][i].set(0.0f, 0.0f, 0.0f);
            continue;
         }

         VectorF v(gRandGen.randF(-1.0f, 1.0f),
                   gRandGen.randF(-1.0f, 1.0f),
                   gRandGen.randF(-1.0f, 1.0f));
         const F32 len = v.len();
         if(len > 0.01f)
            v /= len;
         mOffset[b][i] = v * mElf->lightningDist;
      }
}

/// Walk the curve in sixteen steps looking for the first thing in the way. If
/// that is what the beam has hold of, the far end moves onto it; if it is
/// anything else the link is broken and nothing is drawn until it clears.
/// Tribes 2 does this in its render, once a frame, at 0x0064c650.
void ELFProjectileT2::clipToTarget()
{
   ShapeBase *src = resolve(mSourceObject);
   if(src == NULL)
      return;

   const SceneObject *target = resolve(mTargetObject);

      // A target that has walked out of range, or out of the cone the gun
      // holds one in, breaks the link as surely as one that has stepped
      // behind a wall. Tribes 2 makes both tests while it works out what the
      // gun is holding -- the range against beamRange (0x0064bee7) and the
      // angle as a dot product against the cosine it prepared (0x0064bfc6) --
      // and it makes them only on the server. The server leaves the beam
      // object alone afterwards, so a client that does not make the same
      // tests keeps drawing to a target it can no longer reach.
   VectorF toTarget = mEnd - mStart;
   const F32 reach = toTarget.len();
   if(reach > mData->range)
   {
      mBlocked = true;
      return;
   }

   if(reach > 0.0f)
   {
      toTarget /= reach;
      if(mDot(toTarget, mAim) < mElf->hitAngleCos)
      {
         mBlocked = true;
         return;
      }
   }

   src->disableCollision();

   Point3F from = mCurve.at(0.0f);
   RayInfo info;
   bool hit = false;
   for(U32 i = 0; i < 16 && !hit; i++)
   {
      const Point3F to = mCurve.at(F32(i + 1) / 16.0f);
      hit = getContainer()->castRay(from, to, sProjectileCollisionMask, &info);
      from = to;
   }

   src->enableCollision();

   mBlocked = hit && info.object != target;
   if(hit && !mBlocked)
   {
      mEnd = info.point;
      mCurve.set(mStart, mStart + mAim * (mEnd - mStart).len(), mEnd);
   }
}

void ELFProjectileT2::advanceTime(F32 dt)
{
   Parent::advanceTime(dt);

   if(!mElf || dt <= 0.0f)
      return;

   if(mHaveEnds)
      clipToTarget();

   mSinceRoll += dt;
   while(mSinceRoll >= sRollPeriod)
   {
      mSinceRoll -= sRollPeriod;
      mRoll = true;
   }
}

void ELFProjectileT2::drawLightning(U32 bolt, const Point3F &eye) const
{
   Point3F pt[NumPoints];
   for(U32 i = 0; i < NumPoints; i++)
      pt[i] = mCurve.at(F32(i) / F32(NumPoints - 1)) + mOffset[bolt][i];

   PrimBuild::begin(GFXTriangleStrip, NumPoints * 2);
   for(U32 i = 0; i < NumPoints; i++)
   {
      VectorF along = i + 1 == NumPoints ? pt[i] - pt[i - 1]
                                         : pt[i + 1] - pt[i];
      if(along.isZero())
         continue;
      along.normalize();

      VectorF across = mCross(along, pt[i] - eye);
      if(across.isZero())
         continue;
      across.normalize();
      across *= mElf->lightningWidth * 0.5f;

      const F32 u = F32(i & 1);
      PrimBuild::texCoord2f(u, 1.0f); PrimBuild::vertex3fv(pt[i] - across);
      PrimBuild::texCoord2f(u, 0.0f); PrimBuild::vertex3fv(pt[i] + across);
   }
   PrimBuild::end();
}

/// Where the beam lands: three sprites of the same texture over one another,
/// each a different size and each turning at its own rate, two one way and
/// one the other.
void ELFProjectileT2::drawFlash(const Point3F &eye) const
{
   static const F32 sSize[3] = { 2.00f, 1.70f, 1.82f };
   static const F32 sSpin[3] = { 0.30f, -0.20f, 0.10f };

   VectorF toEye = eye - mEnd;
   if(toEye.isZero())
      return;
   toEye.normalize();

   VectorF right = mCross(toEye, VectorF(0.0f, 0.0f, 1.0f));
   if(right.isZero())
      right = mCross(toEye, VectorF(0.0f, 1.0f, 0.0f));
   right.normalize();
   const VectorF up = mCross(right, toEye);

   PrimBuild::color4f(1.0f, 1.0f, 1.0f, 1.0f / 3.0f);
   for(U32 i = 0; i < 3; i++)
   {
      const F32 half = sSize[i] * 0.5f * 0.5f;
      const F32 a = mElapsed * sSpin[i] * F32(M_2PI);
      const VectorF x = (right * mCos(a) + up * mSin(a)) * half;
      const VectorF y = (up * mCos(a) - right * mSin(a)) * half;

      PrimBuild::begin(GFXTriangleStrip, 4);
      PrimBuild::texCoord2f(0.0f, 0.0f); PrimBuild::vertex3fv(mEnd - x + y);
      PrimBuild::texCoord2f(0.0f, 1.0f); PrimBuild::vertex3fv(mEnd - x - y);
      PrimBuild::texCoord2f(1.0f, 0.0f); PrimBuild::vertex3fv(mEnd + x + y);
      PrimBuild::texCoord2f(1.0f, 1.0f); PrimBuild::vertex3fv(mEnd + x - y);
      PrimBuild::end();
   }
}

void ELFProjectileT2::renderBeam(ObjectRenderInst *, SceneRenderState *state,
                                 BaseMatInstance *overrideMat)
{
   if(overrideMat || !mHaveEnds || !mElf || mBlocked)
      return;

   if((mEnd - mStart).isZero())
      return;

   if(mBoltSB.isNull())
   {
      GFXStateBlockDesc desc;
      desc.setBlend(true, GFXBlendSrcAlpha, GFXBlendOne);
      desc.setCullMode(GFXCullNone);
      desc.zWriteEnable = false;
      desc.samplersDefined = true;
      desc.samplers[0] = GFXSamplerStateDesc::getWrapLinear();
      mBoltSB = GFX->createStateBlock(desc);
   }

   const Point3F eye = state->getCameraPosition();

   GFX->setStateBlock(mBoltSB);
   GFX->setupGenericShaders(GFXDevice::GSModColorTexture);

   if(mElf->texture[0].isValid())
   {
      GFX->setTexture(0, mElf->texture[0]);
      PrimBuild::color4f(1.0f, 1.0f, 1.0f, 1.0f);
      drawT2BeamRibbon(mCurve, 16, mElf->width, -mElapsed * mElf->speed,
                       mElf->texRepeat, eye);
   }

   if(mElf->texture[1].isValid())
   {
      if(mRoll)
      {
         const_cast<ELFProjectileT2 *>(this)->rollLightning();
         const_cast<ELFProjectileT2 *>(this)->mRoll = false;
      }

      GFX->setTexture(0, mElf->texture[1]);
      PrimBuild::color4f(1.0f, 1.0f, 1.0f, 1.0f);
      for(U32 b = 0; b < NumBolts; b++)
         drawLightning(b, eye);
   }

   if(mElf->texture[2].isValid())
   {
      GFX->setTexture(0, mElf->texture[2]);
      drawFlash(eye);
   }
}

/// What a shock lance's zap looks like. Seven words of its own, then four at
/// a time for each of the two bolts, and four textures. Tribes 2 writes the
/// array fields a bolt at a time rather than a field at a time, which the
/// field list does not say and only the values do: startWidth, endWidth,
/// boltSpeed and texWrap for bolt nought, then the same four for bolt one.
class ShockLanceProjectileDataT2 : public ProjectileDataT2
{
   typedef ProjectileDataT2 Parent;

public:
   enum { NumBolts = 2 };

   F32    zapDuration;
   F32    boltLength;
   U32    parts;
   F32    lightningFreq;
   F32    lightningDensity;
   F32    lightningAmp;
   F32    lightningWidth;
   F32    startWidth[NumBolts];
   F32    endWidth[NumBolts];
   F32    boltSpeed[NumBolts];
   F32    texWrap[NumBolts];
   String textureName[4];
   GFXTexHandle texture[4];

      /// The emitter it sparks with.
   ParticleEmitterData *emitter;
   U32                  emitterId;

      /// HH: Modified for Tribes 2 compatibility. The shockwave its scripts
      /// name, which a retail server's body carries too (node 47, behind the
      /// flag at node 31): BasicShocker's ShocklanceHit.
   StringTableEntry     shockwaveName;

   ShockLanceProjectileDataT2();
   bool unpackData(BitStream *stream, U32 classId);
   bool preload(bool server, String &errorStr);

      // HH: Added for Tribes 2 compatibility.
   static void initPersistFields();
   void publishT2Data() override;
   void publishT2Strings() override;
   void readT2Strings() override;

   DECLARE_CONOBJECT(ShockLanceProjectileDataT2);
};

IMPLEMENT_CONOBJECT(ShockLanceProjectileDataT2);

ConsoleDocClass( ShockLanceProjectileDataT2,
   "@brief What a Tribes 2 shock lance's zap says about how it is drawn."
   "\n\n@internal" );

ShockLanceProjectileDataT2::ShockLanceProjectileDataT2()
   : zapDuration(1.0f),
     boltLength(14.0f),
     parts(25),
     lightningFreq(25.0f),
     lightningDensity(3.0f),
     lightningAmp(0.25f),
     lightningWidth(0.05f),
     emitter(NULL),
     emitterId(0),
     shockwaveName(StringTable->EmptyString())
{
   // What a lance a retail server has just made holds, before a script has
   // said otherwise; its textures start empty.
   for(U32 i = 0; i < NumBolts; i++)
   {
      startWidth[i] = 0.1f;
      endWidth[i] = 1.0f;
      boltSpeed[i] = i ? 1.2f : 1.0f;
      texWrap[i] = 1.0f;
   }
}

// HH: The lance's own run: how long its zap lasts, how far it reaches, and
// the two bolts it is drawn as.
void ShockLanceProjectileDataT2::initPersistFields()
{
   Parent::initPersistFields();

   addField("zapDuration",      TYPEID< F32 >(),
      Offset(zapDuration, ShockLanceProjectileDataT2), "Seconds the zap lasts.");
   addField("boltLength",       TYPEID< F32 >(),
      Offset(boltLength, ShockLanceProjectileDataT2), "How far it reaches.");
   addField("lightningFreq",    TYPEID< F32 >(),
      Offset(lightningFreq, ShockLanceProjectileDataT2),
      "How often its lightning jumps.");
   addField("lightningDensity", TYPEID< F32 >(),
      Offset(lightningDensity, ShockLanceProjectileDataT2),
      "How much of it there is.");
   addField("lightningAmp",     TYPEID< F32 >(),
      Offset(lightningAmp, ShockLanceProjectileDataT2),
      "And how far it strays.");
   addField("lightningWidth",   TYPEID< F32 >(),
      Offset(lightningWidth, ShockLanceProjectileDataT2),
      "How wide each stroke is.");
   addField("startWidth",  TYPEID< F32 >(),
      Offset(startWidth, ShockLanceProjectileDataT2), NumBolts,
      "How wide each bolt leaves at.");
   addField("endWidth",    TYPEID< F32 >(),
      Offset(endWidth, ShockLanceProjectileDataT2), NumBolts,
      "And how wide it arrives.");
   addField("boltSpeed",   TYPEID< F32 >(),
      Offset(boltSpeed, ShockLanceProjectileDataT2), NumBolts,
      "How fast its texture runs along it.");
   addField("texWrap",     TYPEID< F32 >(),
      Offset(texWrap, ShockLanceProjectileDataT2), NumBolts,
      "And how often that repeats.");

   addField("emitter",     TYPEID< ParticleEmitterData >(),
      Offset(emitter, ShockLanceProjectileDataT2), 1,
      "The sparks it throws where it lands.");
   addField("shockwave",   TypeString,
      Offset(shockwaveName, ShockLanceProjectileDataT2),
      "The shockwave it sets off where it lands.");
}

void ShockLanceProjectileDataT2::publishT2Data()
{
   Parent::publishT2Data();

   T2Layout::publishDataBlockWhole(T2Layout::T2DbZapDuration, zapDuration);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbBoltLength, boltLength);
   T2Layout::publishDataBlockWord(T2Layout::T2DbBoltParts, parts);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbShockLightningFreq, lightningFreq);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbShockLightningDensity,
                                   lightningDensity);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbShockLightningAmp, lightningAmp);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbShockLightningWidth, lightningWidth);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbBoltStartWidth0, startWidth[0]);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbBoltEndWidth0, endWidth[0]);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbBoltSpeed0, boltSpeed[0]);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbBoltTexWrap0, texWrap[0]);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbBoltStartWidth1, startWidth[1]);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbBoltEndWidth1, endWidth[1]);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbBoltSpeed1, boltSpeed[1]);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbBoltTexWrap1, texWrap[1]);

   const U32 id = emitter ? emitter->getId() - DataBlockObjectIdFirst
                          : emitterId;
   if(id)
      T2Layout::publishDataBlockWord(T2Layout::T2DbShockLanceEmitter, id);

   SimDataBlock *shockwave = shockwaveName && shockwaveName[0]
      ? dynamic_cast<SimDataBlock *>(Sim::findObject(shockwaveName)) : NULL;
   if(shockwave)
      T2Layout::publishDataBlockWord(T2Layout::T2DbShockLanceShockwave,
                                     shockwave->getId() - DataBlockObjectIdFirst);
}

void ShockLanceProjectileDataT2::publishT2Strings()
{
   for(U32 i = 0; i < 4; i++)
      T2Layout::publishDataBlockString(T2Layout::T2DbProjectileString + i,
                                       boltTexture[i].c_str());
}

void ShockLanceProjectileDataT2::readT2Strings()
{
   for(U32 i = 0; i < 4; i++)
   {
      const char *at = T2Layout::lastDataBlockString(
                          T2Layout::T2DbProjectileString + i);
      if(at)
         textureName[i] = at;
   }
}

bool ShockLanceProjectileDataT2::unpackData(BitStream *stream, U32 classId)
{
   if(!Parent::unpackData(stream, classId))
      return false;

   F32 value;
   U32 word;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbZapDuration, &value))
      zapDuration = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbBoltLength, &value))
      boltLength = value;
   if(T2Layout::lastDataBlockWord(T2Layout::T2DbBoltParts, &word))
      parts = word ? getMin(word, U32(64)) : 1;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbShockLightningFreq, &value))
      lightningFreq = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbShockLightningDensity, &value))
      lightningDensity = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbShockLightningAmp, &value))
      lightningAmp = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbShockLightningWidth, &value))
      lightningWidth = value;

   if(T2Layout::lastDataBlockField(T2Layout::T2DbBoltStartWidth0, &value))
      startWidth[0] = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbBoltEndWidth0, &value))
      endWidth[0] = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbBoltSpeed0, &value))
      boltSpeed[0] = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbBoltTexWrap0, &value))
      texWrap[0] = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbBoltStartWidth1, &value))
      startWidth[1] = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbBoltEndWidth1, &value))
      endWidth[1] = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbBoltSpeed1, &value))
      boltSpeed[1] = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbBoltTexWrap1, &value))
      texWrap[1] = value;

   if(T2Layout::lastDataBlockWord(T2Layout::T2DbShockLanceEmitter, &word))
      emitterId = word + DataBlockObjectIdFirst;

   return true;
}

bool ShockLanceProjectileDataT2::preload(bool server, String &errorStr)
{
   if(!Parent::preload(server, errorStr))
      return false;

   if(!server)
      for(U32 i = 0; i < 4; i++)
         if(textureName[i].isNotEmpty())
            texture[i].set(String("textures/") + textureName[i],
                           &GFXDefaultStaticDiffuseProfile,
                           "ShockLanceProjectileT2");

   return true;
}

/// A shock lance's zap. Unlike the repair and ELF beams this one carries both
/// of its ends on the wire, so there is nothing to cast for: it is drawn
/// where the server put it and goes away after zapDuration. A dry fire is the
/// exception -- see placeDryFire.
class ShockLanceProjectileT2 : public GameBase
{
   typedef GameBase Parent;

   enum { NumRopes = 2, MaxRopePoints = 50 };

   ShockLanceProjectileDataT2 *mData;
   SimObjectId mSourceObject;
   U32     mSourceSlot;
   Point3F mStart;
   Point3F mEnd;
   F32     mElapsed;
   F32     mSinceRoll;
   bool    mHaveEnds;
   bool    mHit;
      /// In the zap's own frame, not the world: a rope is rolled once every
      /// lightningFreq and has to ride the muzzle until the next one.
   Point3F mRope[NumRopes][MaxRopePoints];
   U32     mRopePoints;
   GFXStateBlockRef mBoltSB;

   ShapeBase *resolve(SimObjectId id) const;
   void placeDryFire();
   void rollLightning();
   void drawBolt(U32 bolt, F32 widthScale, const Point3F &eye) const;
   void drawFilaments(const Point3F &eye) const;
   void renderZap(ObjectRenderInst *ri, SceneRenderState *state,
                  BaseMatInstance *overrideMat);

public:
   ShockLanceProjectileT2();

   bool onAdd();
   void onRemove();
   bool onNewDataBlock(GameBaseData *dptr, bool reload);
   void onT2BodyRead(const T2Layout::Body &body);
   void advanceTime(F32 dt);
   void prepRenderImage(SceneRenderState *state);

   DECLARE_CONOBJECT(ShockLanceProjectileT2);
};

IMPLEMENT_CONOBJECT(ShockLanceProjectileT2);

ConsoleDocClass( ShockLanceProjectileT2,
   "@brief A Tribes 2 shock lance's zap.\n\n@internal" );

ShockLanceProjectileT2::ShockLanceProjectileT2()
   : mData(NULL),
     mSourceObject(0),
     mSourceSlot(0),
     mStart(0.0f, 0.0f, 0.0f),
     mEnd(0.0f, 0.0f, 0.0f),
     mElapsed(0.0f),
     mSinceRoll(0.0f),
     mHaveEnds(false),
     mHit(false),
     mRopePoints(0)
{
   mTypeMask |= ProjectileObjectType;
}

bool ShockLanceProjectileT2::onAdd()
{
   if(!Parent::onAdd())
      return false;

   setGlobalBounds();
   resetWorldBox();
   addToScene();
   return true;
}

void ShockLanceProjectileT2::onRemove()
{
   removeFromScene();
   Parent::onRemove();
}

bool ShockLanceProjectileT2::onNewDataBlock(GameBaseData *dptr, bool reload)
{
   mData = dynamic_cast<ShockLanceProjectileDataT2 *>(dptr);
   if(!mData || !Parent::onNewDataBlock(dptr, reload))
      return false;

   rollLightning();
   return true;
}

void ShockLanceProjectileT2::onT2BodyRead(const T2Layout::Body &body)
{
   Parent::onT2BodyRead(body);

   if(body.hasZap)
   {
      mStart = body.zapStart;
      mEnd = body.zapEnd;
      mHaveEnds = true;
      mHit = body.zapHit;
   }

   if(body.hasSourceObject)
   {
      NetConnection *conn = NetConnection::getConnectionToServer();
      NetObject *obj = conn ? conn->resolveGhost(S32(body.sourceObject)) : NULL;
      mSourceObject = obj ? obj->getId() : 0;
      mSourceSlot = getMin(body.sourceSlot,
                           U32(ShapeBase::MaxMountedImages - 1));
   }
}

ShapeBase *ShockLanceProjectileT2::resolve(SimObjectId id) const
{
   ShapeBase *obj = NULL;
   if(id)
      Sim::findObject(id, obj);
   return obj;
}

/// A lance that reached nothing throws its two wire ends away and is drawn as a
/// stub off the muzzle instead, remade every frame so it tracks the aim
/// (0x0064f960, called from renderObject before anything is drawn). The 0.2 is
/// retail's literal, not its boltLength.
void ShockLanceProjectileT2::placeDryFire()
{
   ShapeBase *src = resolve(mSourceObject);
   if(!src)
      return;

   src->getRenderMuzzlePoint(mSourceSlot, &mStart);

   VectorF aim;
   MatrixF muzzle;
   src->getRenderMuzzleTransform(mSourceSlot, &muzzle);
   if(!src->getCorrectedAim(muzzle, &aim))
      muzzle.getColumn(1, &aim);

   mEnd = mStart + aim * 0.2f;
}

/// Both ropes are rolled afresh lightningFreq times a second (0x00650c20).
/// lightningDensity is points per metre, not a count, so a short zap gets a
/// short rope -- and a dry fire is given twenty a metre at an amplitude of
/// 0.1 whatever the datablock says (0x0064f8f3).
void ShockLanceProjectileT2::rollLightning()
{
   F32 density = mData->lightningDensity;
   F32 amp = mData->lightningAmp;
   if(!mHit)
   {
      density = 20.0f;
      amp = 0.1f;
   }

   const F32 len = (mEnd - mStart).len();
   const S32 points = S32(density * len);
   mRopePoints = U32(getMax(getMin(points, S32(MaxRopePoints)), 0));
   if(!mRopePoints)
      return;

   const F32 step = len / F32(mRopePoints);

      // The offset is a whole direction, so a point wanders along the zap as
      // well as across it; the ends are not pinned.
   for(U32 r = 0; r < NumRopes; r++)
      for(U32 i = 0; i < mRopePoints; i++)
      {
         VectorF off(gRandGen.randF(-1.0f, 1.0f),
                     gRandGen.randF(-1.0f, 1.0f),
                     gRandGen.randF(-1.0f, 1.0f));
         if(off.lenSquared() > 0.0001f)
            off.normalize();
         else
            off.set(0.0f, 0.0f, 0.0f);

         mRope[r][i].set(off.x * amp, F32(i) * step + off.y * amp,
                         off.z * amp);
      }
}

void ShockLanceProjectileT2::advanceTime(F32 dt)
{
   Parent::advanceTime(dt);

   if(!mData || dt <= 0.0f)
      return;

   mElapsed += dt;

   const F32 period = mData->lightningFreq > 0.0f
                         ? 1.0f / mData->lightningFreq : 1.0f;
   if((mSinceRoll += dt) >= period)
   {
      mSinceRoll -= period;
      if(!mHit)
         placeDryFire();
      rollLightning();
   }
}

void ShockLanceProjectileT2::prepRenderImage(SceneRenderState *state)
{
   if(!mData || !mHaveEnds || mElapsed > mData->zapDuration)
      return;

   ObjectRenderInst *ri = state->getRenderPass()->allocInst<ObjectRenderInst>();
   ri->renderDelegate.bind(this, &ShockLanceProjectileT2::renderZap);
   ri->type = RenderPassManager::RIT_Foliage;
   state->getRenderPass()->addInst(ri);
}

/// One bolt: a strip of quads that widens from the muzzle to the far end, with
/// its texture running along it and scrolling at its own speed. The two bolts
/// scroll opposite ways, which is what gives the zap its churn.
void ShockLanceProjectileT2::drawBolt(U32 bolt, F32 widthScale,
                                      const Point3F &eye) const
{
   const U32 parts = mData->parts;
   const F32 repeats = mData->texWrap[bolt] > 0.0f ? mData->texWrap[bolt] : 1.0f;
   const F32 scroll = mElapsed * mData->boltSpeed[bolt];

   PrimBuild::begin(GFXTriangleList, parts * 6);
   for(U32 i = 0; i < parts; i++)
   {
      const F32 t0 = F32(i) / F32(parts);
      const F32 t1 = F32(i + 1) / F32(parts);
      const Point3F a = mStart + (mEnd - mStart) * t0;
      const Point3F b = mStart + (mEnd - mStart) * t1;

      VectorF seg = b - a;
      VectorF across = mCross(seg, a - eye);
      if(across.isZero())
         continue;
      across.normalize();

      const F32 w0 = mLerp(mData->startWidth[bolt],
                           mData->endWidth[bolt], t0) * widthScale;
      const F32 w1 = mLerp(mData->startWidth[bolt],
                           mData->endWidth[bolt], t1) * widthScale;
      const VectorF a0 = across * w0 * 0.5f;
      const VectorF a1 = across * w1 * 0.5f;
      const F32 u0 = scroll + t0 * repeats;
      const F32 u1 = scroll + t1 * repeats;

      PrimBuild::texCoord2f(u0, 0.0f); PrimBuild::vertex3fv(a + a0);
      PrimBuild::texCoord2f(u0, 1.0f); PrimBuild::vertex3fv(a - a0);
      PrimBuild::texCoord2f(u1, 1.0f); PrimBuild::vertex3fv(b - a1);

      PrimBuild::texCoord2f(u0, 0.0f); PrimBuild::vertex3fv(a + a0);
      PrimBuild::texCoord2f(u1, 1.0f); PrimBuild::vertex3fv(b - a1);
      PrimBuild::texCoord2f(u1, 0.0f); PrimBuild::vertex3fv(b + a1);
   }
   PrimBuild::end();
}

/// The two ropes, each a strip of width lightningWidth through the points
/// rolled for it. Every span wears one whole copy of the texture, laid
/// alternately forwards and backwards (0x006512cd) -- that is what makes the
/// painted bolt read as a chain of arcs instead of one stretched streak.
void ShockLanceProjectileT2::drawFilaments(const Point3F &eye) const
{
   if(mRopePoints < 2)
      return;

   VectorF along = mEnd - mStart;
   if(along.isZero())
      return;
   along.normalize();

   VectorF right = mCross(along, VectorF(0.0f, 0.0f, 1.0f));
   if(right.isZero())
      right = mCross(along, VectorF(0.0f, 1.0f, 0.0f));
   right.normalize();
   const VectorF up = mCross(right, along);

   const F32 half = mData->lightningWidth * 0.5f;

   for(U32 r = 0; r < NumRopes; r++)
   {
      PrimBuild::begin(GFXTriangleList, (mRopePoints - 1) * 6);
      for(U32 i = 0; i + 1 < mRopePoints; i++)
      {
         Point3F pt[2];
         for(U32 k = 0; k < 2; k++)
         {
            const Point3F &p = mRope[r][i + k];
            pt[k] = mStart + right * p.x + along * p.y + up * p.z;
         }

         VectorF across = mCross(pt[1] - pt[0], pt[0] - eye);
         if(across.isZero())
            continue;
         across.normalize();
         across *= half;

         const F32 u0 = F32(i & 1);
         const F32 u1 = F32((i + 1) & 1);

         PrimBuild::texCoord2f(u0, 0.0f); PrimBuild::vertex3fv(pt[0] + across);
         PrimBuild::texCoord2f(u0, 1.0f); PrimBuild::vertex3fv(pt[0] - across);
         PrimBuild::texCoord2f(u1, 1.0f); PrimBuild::vertex3fv(pt[1] - across);

         PrimBuild::texCoord2f(u0, 0.0f); PrimBuild::vertex3fv(pt[0] + across);
         PrimBuild::texCoord2f(u1, 1.0f); PrimBuild::vertex3fv(pt[1] - across);
         PrimBuild::texCoord2f(u1, 0.0f); PrimBuild::vertex3fv(pt[1] + across);
      }
      PrimBuild::end();
   }
}

void ShockLanceProjectileT2::renderZap(ObjectRenderInst *, SceneRenderState *state,
                                       BaseMatInstance *overrideMat)
{
   if(overrideMat || !mHaveEnds || !mData)
      return;

   if(!mHit)
      placeDryFire();

   if((mEnd - mStart).isZero())
      return;

   if(mBoltSB.isNull())
   {
      GFXStateBlockDesc desc;
      desc.setBlend(true, GFXBlendSrcAlpha, GFXBlendOne);
      desc.setCullMode(GFXCullNone);
      desc.zWriteEnable = false;
      desc.samplersDefined = true;
      desc.samplers[0] = GFXSamplerStateDesc::getWrapLinear();
      mBoltSB = GFX->createStateBlock(desc);
   }

   const Point3F eye = state->getCameraPosition();

   GFX->setStateBlock(mBoltSB);
   GFX->setupGenericShaders(GFXDevice::GSModColorTexture);

      // The whole zap fades out over its life (0x0064fe44, 0x00650478).
   const F32 fade = mData->zapDuration > 0.0f
                       ? 1.0f - mElapsed / mData->zapDuration : 1.0f;
   PrimBuild::color4f(1.0f, 1.0f, 1.0f, getMax(fade, 0.0f));

      // Bolts and ropes alike are drawn with the fourth texture and only the
      // fourth -- special/ELFBeam, not one of the three shockLightning
      // bitmaps, which are loaded and never bound (0x0064e596 puts the
      // handles at +0x194, and both render paths read +0x1a0). The jag is in
      // the rope, not the artwork.
   GFX->setTexture(0, mData->texture[3]);

      // A dry fire draws no bolt at all (0x0064fd90), only the ropes, and by
      // here those run over the stub placeDryFire put at the muzzle.
   if(mHit)
      for(U32 i = 0; i < ShockLanceProjectileDataT2::NumBolts; i++)
         drawBolt(i, 1.0f, eye);

   drawFilaments(eye);
}

#define IMPLEMENT_BEAM_PAIR_T2( objectName, dataName, dataBase, objectBase ) \
   class dataName : public dataBase                                          \
   {                                                                         \
      typedef dataBase Parent;                                               \
   public:                                                                   \
      DECLARE_CONOBJECT(dataName);                                           \
   };                                                                        \
   IMPLEMENT_CO_DATABLOCK_V1(dataName);                                      \
   ConsoleDocClass( dataName, "@brief A Tribes 2 beam's datablock."          \
                              "\n\n@internal" );                             \
   class objectName : public objectBase                                      \
   {                                                                         \
      typedef objectBase Parent;                                             \
   public:                                                                   \
      DECLARE_CONOBJECT(objectName);                                         \
   };                                                                        \
   IMPLEMENT_CO_NETOBJECT_V1(objectName);                                    \
   ConsoleDocClass( objectName, "@brief A Tribes 2 beam.\n\n@internal" )

IMPLEMENT_BEAM_PAIR_T2( RepairProjectile, RepairProjectileData,
                        RepairProjectileDataT2, RepairProjectileT2 );
IMPLEMENT_BEAM_PAIR_T2( ELFProjectile, ELFProjectileData,
                        ELFProjectileDataT2, ELFProjectileT2 );
IMPLEMENT_BEAM_PAIR_T2( ShockLanceProjectile, ShockLanceProjectileData,
                        ShockLanceProjectileDataT2, ShockLanceProjectileT2 );

// HH: Added for Tribes 2 compatibility. ELFProjectile::hasTarget (0x0064d9d0,
// registered at 0x0064d9f0): whether the beam holds anything. ElfGunImage's
// onFire asks it of a beam it has just made, which has already searched once
// in onAdd, and plays the dry-fire sound when it holds nothing.
ConsoleMethod(ELFProjectileT2, hasTarget, bool, 2, 2,
              "() Whether the beam holds a target.")
{
   return object->hasTarget();
}

//----------------------------------------------------------------------------

/// What a seeking missile's datablock says about its flight, on top of the run
/// every projectile shares. turningSpeed and terrainAvoidanceSpeed are degrees
/// a second; proximityRadius has no addField, so the ten metres
/// SeekerProjectileData's constructor leaves is the only value the wire ever
/// carries (0x00636fdd).
class SeekerProjectileDataT2 : public ProjectileDataT2
{
   typedef ProjectileDataT2 Parent;

public:
   F32  muzzleVelocity;    ///< how fast it leaves, before its motor lights
   F32  turningSpeed;      ///< degrees a second it can turn its nose
   F32  proximityRadius;   ///< how near the target it goes off once past it
   F32  avoidanceSpeed;    ///< degrees a second it can pull up by
   F32  scanAhead;         ///< how far ahead it looks for ground
   F32  heightFail;        ///< how far below itself that look reaches
   F32  avoidanceRadius;   ///< inside this it only pulls up for ground that
                           ///< stands between it and its target
   F32  flareDistance;     ///< how far off a flare can take it
   F32  flareAngle;
   bool useFlechette;      ///< it drops a casing when its motor lights
   F32  maxVelocity;       ///< what the motor takes it to
   F32  acceleration;      ///< metres a second a second
   U32  flechetteDelayMS;  ///< how long the motor takes to light
   U32  exhaustTimeMS;     ///< how long the launcher blows back for
   StringTableEntry exhaustNodeName;  ///< the launcher's node it comes out of
   StringTableEntry casingShapeName;  ///< the missile with its casing still on
   Resource<TSShape> mCasingShape;
   U32  puffEmitterId;     ///< the puff the casing comes off in
   U32  exhaustEmitterId;
   U32  casingDebrisId;

      /// What a server's scripts name instead, which a read leaves alone: the
      /// ids above are what came off the wire, these are what goes out.
   DebrisData          *casingDeb;
   ParticleEmitterData *puffEmitter;
   ParticleEmitterData *exhaustEmitter;

   SeekerProjectileDataT2();

   bool unpackData(BitStream *stream, U32 classId);
   bool preload(bool server, String &errorStr);

      /// A seeker's lifetime is whole ticks too, but between 500ms and 30s.
   U32 lifetimeWord() const
   {
      return T2Layout::t2TickMs(lifetimeMS, 500, 937);
   }

      /// SeekerProjectileData::calculateAim (0x006372b0): a seeker steers
      /// itself, so it is fired straight at the target. It finds a way if,
      /// flying at its top speed for its whole lifetime, it would reach where
      /// the target will be by then; the time is the distance now over that
      /// speed.
   bool calculateAim(const Point3F &targetPos, const Point3F &targetVel,
                     const Point3F &sourcePos, const Point3F &sourceVel,
                     Point3F *outMin, F32 *outMinTime,
                     Point3F *outMax, F32 *outMaxTime)
   {
      using namespace retailMathT2;

      const F32 life = F32(Real(U64(lifetimeMS)) * 0.001);
      const Real ahx = Real(targetVel.x) * life + (Real(targetPos.x) - sourcePos.x);
      const Real ahy = Real(targetVel.y) * life + (Real(targetPos.y) - sourcePos.y);
      const Real ahz = Real(targetVel.z) * life + (Real(targetPos.z) - sourcePos.z);
      const F32 reach = sqrtF(ahy * ahy + ahx * ahx + ahz * ahz);
      if(Real(U64(lifetimeMS)) * 0.001 * maxVelocity < reach)
         return noAim(outMin, outMinTime, outMax, outMaxTime);

      Point3F aim(F32(Real(targetPos.x) - sourcePos.x),
                  F32(Real(targetPos.y) - sourcePos.y),
                  F32(Real(targetPos.z) - sourcePos.z));
      const F32 dist = sqrtF(Real(aim.y) * aim.y + Real(aim.x) * aim.x +
                             Real(aim.z) * aim.z);
      *outMinTime = F32(dist / Real(maxVelocity));
      normalize(aim);
      *outMin = aim;
      *outMax = aim;
      *outMaxTime = *outMinTime;
      return true;
   }

      // HH: Added for Tribes 2 compatibility.
   static void initPersistFields();
   void publishT2Data() override;
   void publishT2Strings() override;

   DECLARE_CONOBJECT(SeekerProjectileDataT2);
};

IMPLEMENT_CONOBJECT(SeekerProjectileDataT2);

ConsoleDocClass( SeekerProjectileDataT2,
   "@brief What a Tribes 2 seeking missile's datablock says about its "
   "flight.\n\n@internal" );

SeekerProjectileDataT2::SeekerProjectileDataT2()
   : muzzleVelocity(100.0f),
     turningSpeed(180.0f),
     proximityRadius(10.0f),
     avoidanceSpeed(0.0f),
     scanAhead(0.0f),
     heightFail(0.0f),
     avoidanceRadius(0.0f),
     flareDistance(0.0f),
     flareAngle(0.0f),
     useFlechette(false),
     maxVelocity(65.0f),
     acceleration(10.0f),
     flechetteDelayMS(500),
     exhaustTimeMS(1000),
     exhaustNodeName(StringTable->EmptyString()),
     casingShapeName(StringTable->EmptyString()),
     puffEmitterId(0),
     exhaustEmitterId(0),
     casingDebrisId(0),
     casingDeb(NULL),
     puffEmitter(NULL),
     exhaustEmitter(NULL)
{
}

void SeekerProjectileDataT2::initPersistFields()
{
   Parent::initPersistFields();

   // muzzleVelocity is not named again here: ProjectileData already carries
   // that field, against the velocity every projectile is fired at, and a
   // second one of the same name would take a script's value away from it.
   addField("turningSpeed", TYPEID< F32 >(),
      Offset(turningSpeed, SeekerProjectileDataT2),
      "Degrees a second it can turn.");
   addField("terrainAvoidanceSpeed", TYPEID< F32 >(),
      Offset(avoidanceSpeed, SeekerProjectileDataT2),
      "How hard it pulls up from the ground.");
   addField("terrainScanAhead", TYPEID< F32 >(),
      Offset(scanAhead, SeekerProjectileDataT2),
      "How far ahead it looks for it.");
   addField("terrainHeightFail", TYPEID< F32 >(),
      Offset(heightFail, SeekerProjectileDataT2),
      "The height it gives up at.");
   addField("terrainAvoidanceRadius", TYPEID< F32 >(),
      Offset(avoidanceRadius, SeekerProjectileDataT2),
      "And how wide it keeps clear.");
   addField("flareDistance", TYPEID< F32 >(),
      Offset(flareDistance, SeekerProjectileDataT2),
      "How far off a flare takes it.");
   addField("flareAngle", TYPEID< F32 >(),
      Offset(flareAngle, SeekerProjectileDataT2),
      "And within what angle one works.");
   addField("maxVelocity", TYPEID< F32 >(),
      Offset(maxVelocity, SeekerProjectileDataT2),
      "The fastest it flies.");
   addField("acceleration", TYPEID< F32 >(),
      Offset(acceleration, SeekerProjectileDataT2),
      "And how quickly it gets there.");
   addField("flechetteDelayMs", TypeS32,
      Offset(flechetteDelayMS, SeekerProjectileDataT2),
      "Before a flechette breaks up.");
   addField("exhaustTimeMs", TypeS32,
      Offset(exhaustTimeMS, SeekerProjectileDataT2),
      "How long its exhaust burns.");
   addField("useFlechette", TYPEID< bool >(),
      Offset(useFlechette, SeekerProjectileDataT2),
      "Whether it breaks up at all.");
   addField("exhaustNodeName", TypeString,
      Offset(exhaustNodeName, SeekerProjectileDataT2),
      "The node its exhaust hangs off.");
   addField("casingShapeName", TypeString,
      Offset(casingShapeName, SeekerProjectileDataT2),
      "The casing it sheds on the way out.");
   addField("casingDeb", TYPEID< DebrisData >(),
      Offset(casingDeb, SeekerProjectileDataT2),
      "What that casing is.");
   addField("puffEmitter", TYPEID< ParticleEmitterData >(),
      Offset(puffEmitter, SeekerProjectileDataT2),
      "The puff it leaves the tube in.");
   addField("exhaustEmitter", TYPEID< ParticleEmitterData >(),
      Offset(exhaustEmitter, SeekerProjectileDataT2),
      "And the trail it flies on.");
}

// HH: Added for Tribes 2 compatibility. unpackData's fields the other way
// round. The node its exhaust comes out of and the shape its casing is are
// the two strings its own middle carries, which the shared matcher leaves to
// the fields named against those nodes.
void SeekerProjectileDataT2::publishT2Strings()
{
   T2Layout::publishDataBlockString(T2Layout::T2DbSeekerExhaustNode,
                                    exhaustNodeName ? exhaustNodeName : "");
   T2Layout::publishDataBlockString(T2Layout::T2DbSeekerCasingShape,
                                    casingShapeName ? casingShapeName : "");
}

void SeekerProjectileDataT2::publishT2Data()
{
   Parent::publishT2Data();

   // The node every projectile carries its muzzle velocity on, which this
   // class names as its own: it goes out from ProjectileData's field, which
   // is the one a script set, and not from the member a read parks -- nothing
   // but the wire ever fills that.
   T2Layout::publishDataBlockWhole(T2Layout::T2DbSeekerMuzzleVelocity,
                                   velocity);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbSeekerTurningSpeed,
                                   turningSpeed);
   // A float no script sets, so it is the ten metres the constructor leaves
   // that every body carries.
   T2Layout::publishDataBlockWhole(T2Layout::T2DbSeekerProximityRadius,
                                   proximityRadius);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbSeekerAvoidanceSpeed,
                                   avoidanceSpeed);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbSeekerScanAhead, scanAhead);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbSeekerHeightFail, heightFail);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbSeekerAvoidanceRadius,
                                   avoidanceRadius);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbSeekerFlareDistance,
                                   flareDistance);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbSeekerFlareAngle, flareAngle);
   T2Layout::publishDataBlockWord(T2Layout::T2DbSeekerUseFlechette,
                                  useFlechette ? 1 : 0);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbSeekerMaxVelocity,
                                   maxVelocity);
   T2Layout::publishDataBlockWhole(T2Layout::T2DbSeekerAcceleration,
                                   acceleration);
   T2Layout::publishDataBlockWord(T2Layout::T2DbSeekerFlechetteDelay,
                                  flechetteDelayMS);
   T2Layout::publishDataBlockWord(T2Layout::T2DbSeekerExhaustTime,
                                  exhaustTimeMS);

   // Each is an id a server's scripts named, and what a read parked is what
   // goes back out where they named nothing.
   const SimObject *named[] = { casingDeb, puffEmitter, exhaustEmitter };
   static const U32 sFields[] =
   {
      T2Layout::T2DbSeekerCasingDebris,
      T2Layout::T2DbSeekerPuffEmitter,
      T2Layout::T2DbSeekerExhaustEmitter,
   };
   const U32 sWords[] = { casingDebrisId, puffEmitterId, exhaustEmitterId };

   for(U32 i = 0; i < 3; i++)
   {
      const U32 id = named[i] ? named[i]->getId() - DataBlockObjectIdFirst
                              : sWords[i];
      if(id)
         T2Layout::publishDataBlockWord(sFields[i], id);
   }
}

// The casing's shape is loaded beside the projectile's, and the missile is
// drawn with it until the casing comes off (0x006379de, 0x0063cf9d).
bool SeekerProjectileDataT2::preload(bool server, String &errorStr)
{
   if(!Parent::preload(server, errorStr))
      return false;

   if(casingShapeName && casingShapeName[0])
      mCasingShape = ResourceManager::get().load(
         T2Layout::resourcePath(casingShapeName, "shapes/"));

   return true;
}

bool SeekerProjectileDataT2::unpackData(BitStream *stream, U32 classId)
{
   if(!Parent::unpackData(stream, classId))
      return false;

   F32 value;
   U32 word;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbSeekerMuzzleVelocity, &value))
      muzzleVelocity = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbSeekerTurningSpeed, &value))
      turningSpeed = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbSeekerProximityRadius, &value))
      proximityRadius = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbSeekerAvoidanceSpeed, &value))
      avoidanceSpeed = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbSeekerScanAhead, &value))
      scanAhead = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbSeekerHeightFail, &value))
      heightFail = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbSeekerAvoidanceRadius, &value))
      avoidanceRadius = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbSeekerFlareDistance, &value))
      flareDistance = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbSeekerFlareAngle, &value))
      flareAngle = value;
   if(T2Layout::lastDataBlockWord(T2Layout::T2DbSeekerUseFlechette, &word))
      useFlechette = word != 0;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbSeekerMaxVelocity, &value))
      maxVelocity = value;
   if(T2Layout::lastDataBlockField(T2Layout::T2DbSeekerAcceleration, &value))
      acceleration = value;
   if(T2Layout::lastDataBlockWord(T2Layout::T2DbSeekerFlechetteDelay, &word))
      flechetteDelayMS = word;
   if(T2Layout::lastDataBlockWord(T2Layout::T2DbSeekerExhaustTime, &word))
      exhaustTimeMS = word;
   if(const char *name = T2Layout::lastDataBlockString(T2Layout::T2DbSeekerExhaustNode))
      exhaustNodeName = StringTable->insert(name);
   if(const char *name = T2Layout::lastDataBlockString(T2Layout::T2DbSeekerCasingShape))
      casingShapeName = StringTable->insert(name);
   if(T2Layout::lastDataBlockWord(T2Layout::T2DbSeekerPuffEmitter, &word))
      puffEmitterId = word + DataBlockObjectIdFirst;
   if(T2Layout::lastDataBlockWord(T2Layout::T2DbSeekerExhaustEmitter, &word))
      exhaustEmitterId = word + DataBlockObjectIdFirst;
   if(T2Layout::lastDataBlockWord(T2Layout::T2DbSeekerCasingDebris, &word))
      casingDebrisId = word + DataBlockObjectIdFirst;

   return true;
}

//----------------------------------------------------------------------------

/// The seconds a tick is worth to a missile. The engine's general physics
/// constant is a thirty-second (0x0079c140), but projSeeker.cc carries its own
/// 0.032 (0x007adf30) and uses it for every step and every push of the motor
/// -- so a missile is 2.4% quicker than the rest of the engine would make it.
/// Measured against the retail server: a shoulder missile holds 93.2 metres a
/// second where a thirty-second tick holds 91.2.
static const F32 sSeekerTickSec = 0.032f;

/// Turn `way` towards `want` by at most `limit` radians, and answer whether
/// `want` lies ahead of it at all -- which is what tells a missile it has gone
/// past what it was chasing (0x006399cc). Retail builds the same turn out of
/// an axis and an angle it hands to AngAxisF; here it is the rotation in the
/// plane the two ways span, which needs no axis and so cannot take its sign
/// the wrong way round.
static bool turnTowards(VectorF *way, const VectorF &want, F32 limit)
{
   const F32 speed = way->len();
   if(speed < 1e-4f || want.isZero())
      return true;

   VectorF from = *way / speed;
   VectorF to = want;
   to.normalize();

   const F32 dot = mClampF(mDot(to, from), -1.0f, 1.0f);

      // Within a hundredth of a degree it is already pointing there, which is
      // the cosine retail compares against (0x00639a0c).
   if(dot >= 0.99985f)
      return true;

   const F32 turn = getMin(mAcos(dot), limit);
   if(turn <= 0.0f)
      return dot >= 0.0f;

   VectorF across = to - from * dot;
   if(across.isZero())
      return dot >= 0.0f;
   across.normalize();

   *way = (from * mCos(turn) + across * mSin(turn)) * speed;
   return dot >= 0.0f;
}

/// A Tribes 2 seeking missile. The server flies it and sends where it has got
/// to and what it is chasing; between those bodies the client flies the same
/// simulation, which is what gives the flight its curve rather than a line
/// from one body to the next (SeekerProjectile::processTick 0x0063a430, the
/// ghost half from 0x0063ae37).
class SeekerProjectileT2 : public GameBase, public ISceneLight
{
   typedef GameBase Parent;

   /// What it is chasing, which the body names on any update: a ghost, a
   /// point in the world, or nothing at all (0x00638eb0).
   enum Chasing
   {
      ChasingNothing,
      ChasingPoint,
      ChasingObject
   };

   SeekerProjectileDataT2 *mData;
   TSShapeInstance *mShapeInstance;
   TSShapeInstance *mCasingInstance;   ///< drawn in its place until the
                                       ///< casing comes off

   Point3F mPosition;
   VectorF mVelocity;
   VectorF mInherit;          ///< the share of its source's velocity it left
                              ///< with, which the motor works on top of
   VectorF mLaunchDir;        ///< the way it is drawn along until its motor
                              ///< lights, which is the way it was fired

   U32         mChasing;
   SimObjectId mTargetId;
   SimObjectId mOrigTargetId; ///< what it was fired at, which a flare may
                              ///< have taken it off (0x378)
   Point3F     mTargetPoint;  ///< where the target was, which is what a lost
                              ///< lock leaves behind (0x00638ed7)

   bool mCoasting;            ///< its motor has not lit yet
   bool mPuffed;              ///< and the puff it lights in has been laid
   F32  mAge;                 ///< seconds since this ghost arrived
   F32  mThrustTime;          ///< flight the motor has not yet been given
   bool mFlying;
   bool mExploded;
   VectorF mImpactNormal;

   SFXSource *mSound;
   SimObjectPtr<ParticleEmitter> mEmitter;
   SimObjectPtr<ParticleEmitter> mBubbleEmitter;
   SimObjectPtr<ParticleEmitter> mPuffEmitter;
   SimObjectPtr<ParticleEmitter> mExhaustEmitter;
   Point3F mEmitAt;
   F32     mEmitMS;
   F32     mExhaustMS;        ///< the launcher's blow-back a frame has left
                              ///< over, kept the way the smoke's is

   SimObjectId mSourceObject;
   U32         mSourceSlot;   ///< the image slot it was fired from, which is
                              ///< where the blow-back comes out
   F32         mNoSourceHit;

   LightInfo *mLight;

      /// What a server's scripts state when they fire one, held until onAdd
      /// so the two arrive together however the fields were written.
   Point3F mInitialPosition;
   VectorF mInitialDirection;

      /// Server only: the whole ticks it has flown.
   U32     mTicks;

      /// HH: Added for Tribes 2 compatibility. A server's flight as
      /// SeekerProjectile::processTick has it (0x0063a45d): the tick its
      /// lifetime ends on, the tick it is deleted on, and whether its last
      /// hit also crossed water.
   U32     mLifeTick;
   U32     mDeleteTick;
   bool    mHitWater;

   ParticleEmitter *createEmitter(U32 dataId);
   bool motorLit() const;
   bool casingDropped() const;

   /// Throw the casing's four pieces off at `at`.
   void dropCasing(const Point3F &at);

   /// Blow the launcher's exhaust out of its muzzle for `dt`.
   void blowExhaust(F32 dt);

   bool targetPosition(Point3F *out);
   void serverTick();
   bool guide(const Point3F &target, VectorF *outVel);
   bool moveTo(const Point3F &to, Point3F *point, VectorF *normal);
   void serverExplode(const Point3F &at, const VectorF &normal);
   void releaseFlare();
   void seek(F32 dt);
   void avoidTerrain(const Point3F &target, F32 dt);
   void step(F32 dt);
   void explode(const Point3F &at, const VectorF &normal);

public:
   SeekerProjectileT2();
   ~SeekerProjectileT2();

   bool onAdd();
   void onRemove();
   bool onNewDataBlock(GameBaseData *dptr, bool reload);
   void onT2BodyRead(const T2Layout::Body &body);
   void advanceTime(F32 dt);
   void prepRenderImage(SceneRenderState *state);

   void submitLights(LightManager *lm, bool staticLighting);
   LightInfo *getLight() { return mLight; }

      // HH: Added for Tribes 2 compatibility. What a server's scripts state
      // when they fire one, what its console methods name as its target, and
      // what its body says when it is ghosted.
   static void initPersistFields();
   enum { FlightMask = Parent::NextFreeMask, ExplodeMask = FlightMask << 1 };
   void processTick(const Move *move);
   void getT2Body(T2Layout::Body *body, bool isInitial, U32 mask,
                  NetConnection *conn) const;

   void chaseObject(SceneObject *obj);
   void chasePoint(const Point3F &at);
   void chaseNothing();
   S32  chasedObject() const;

   DECLARE_CONOBJECT(SeekerProjectileT2);
};

IMPLEMENT_CONOBJECT(SeekerProjectileT2);

ConsoleDocClass( SeekerProjectileT2,
   "@brief A Tribes 2 seeking missile.\n\n@internal" );

// HH: Added for Tribes 2 compatibility. A weapon's script fires one by making
// it and stating these, as it does a linear projectile. A server launches
// from them in onAdd; a client is told the same in the body.
void SeekerProjectileT2::initPersistFields()
{
   Parent::initPersistFields();

   addField("initialPosition",  TYPEID< Point3F >(),
      Offset(mInitialPosition, SeekerProjectileT2),
      "Where it starts, which is the muzzle point of what fired it.");
   addField("initialDirection", TYPEID< Point3F >(),
      Offset(mInitialDirection, SeekerProjectileT2),
      "And the way it was aimed.");
   addField("sourceObject",     TYPEID< S32 >(),
      Offset(mSourceObject, SeekerProjectileT2),
      "What fired it, which it does not hit on the way out.");
   addField("sourceSlot",       TYPEID< S32 >(),
      Offset(mSourceSlot, SeekerProjectileT2),
      "The image slot it was fired from.");
}

// HH: Added for Tribes 2 compatibility. The body the layout's seeker rows
// read: the launch (where it started, how fast it was going, the share of its
// source's velocity it inherited, and who fired it), then each flight (where
// it has got to), then the detonation. Every body but the detonation names
// what it is chasing.
void SeekerProjectileT2::getT2Body(T2Layout::Body *body, bool isInitial,
                                   U32 mask, NetConnection *conn) const
{
   Parent::getT2Body(body, isInitial, mask, conn);

   body->hasRotation = false;
   body->hasScale = false;
   body->flightWords = true;

      // The detonation goes out on a later body that carries it: where the
      // missile is, which a hit leaves at its last step, and the way back
      // along its flight as the normal (SeekerProjectile::packUpdate
      // 0x0063bdb8). The reader takes an explode point for the end of the
      // flight. One that stopped without going off never sends it.
   if(!isInitial && (mask & ExplodeMask))
   {
      VectorF back(F32(mVelocity.x * -1.0f), F32(mVelocity.y * -1.0f),
                   F32(mVelocity.z * -1.0f));
      back.normalize();
      body->hasExplodePoint = true;
      body->explodePoint = mPosition;
      body->hasImpactNormal = true;
      body->impactNormal = back;
      return;
   }

   body->hasPosition = true;
   body->position = mPosition;
   body->hasVelocity = true;
   body->velocity = mVelocity;

      // What it chases, looked up as the body goes out, as retail's writer
      // does: the lookup can take a flare or go back to what it was fired at
      // here too (0x0063bcd6). An object this connection has ghosted goes by
      // its ghost index, anything else by the point. Always named, so a body
      // that chases nothing says so, and the client lets its lock go.
   Point3F at;
   const bool chasing =
      const_cast<SeekerProjectileT2 *>(this)->targetPosition(&at);
   body->hasSeekInfo = true;
   if(chasing)
   {
      S32 ghost = -1;
      if(mChasing == ChasingObject && conn)
      {
         NetObject *target =
            dynamic_cast<NetObject *>(Sim::findObject(mTargetId));
         if(target)
            ghost = conn->getGhostIndex(target);
      }
      if(ghost >= 0)
      {
         body->hasSeekObject = true;
         body->seekObject = U32(ghost);
      }
      else
      {
         body->hasSeekPoint = true;
         body->seekPoint = at;
      }
   }

   if(isInitial)
   {
         // Coasting until the tick its motor lights, in whole ticks
         // (0x0063bd92).
      body->seekCoasting = mData && mTicks < (mData->flechetteDelayMS >> 5);
      body->hasInheritedVel = true;
      body->inheritedVel = mInherit;

      // The shooter is left out of its own shot until the connection has
      // ghosted it, which is what the reader's source covers.
      const S32 ghost = launchSourceGhost(mSourceObject, conn);
      if(ghost >= 0)
      {
         body->hasSourceObject = true;
         body->sourceObject = U32(ghost);
         body->sourceSlot = mSourceSlot;
      }
   }
}

SeekerProjectileT2::SeekerProjectileT2()
   : mData(NULL),
     mShapeInstance(NULL),
     mCasingInstance(NULL),
     mPosition(0.0f, 0.0f, 0.0f),
     mVelocity(0.0f, 0.0f, 0.0f),
     mInherit(0.0f, 0.0f, 0.0f),
     mLaunchDir(0.0f, 1.0f, 0.0f),
     mChasing(ChasingNothing),
     mTargetId(0),
     mOrigTargetId(0),
     mTargetPoint(0.0f, 0.0f, 0.0f),
     mCoasting(false),
     mPuffed(false),
     mAge(0.0f),
     mThrustTime(0.0f),
     mFlying(false),
     mExploded(false),
     mImpactNormal(0.0f, 0.0f, 1.0f),
     mSound(NULL),
     mEmitAt(0.0f, 0.0f, 0.0f),
     mEmitMS(0.0f),
     mExhaustMS(0.0f),
     mSourceObject(0),
     mSourceSlot(0),
     mNoSourceHit(0.0f),
     mLight(NULL),
     mInitialPosition(0.0f, 0.0f, 0.0f),
     mInitialDirection(0.0f, 0.0f, 0.0f),
     mTicks(0),
     mLifeTick(0),
     mDeleteTick(~U32(0)),
     mHitWater(false)
{
   mTypeMask |= ProjectileObjectType;
}

SeekerProjectileT2::~SeekerProjectileT2()
{
   delete mShapeInstance;
   delete mCasingInstance;
   SAFE_DELETE(mLight);
}

bool SeekerProjectileT2::onAdd()
{
   if(!Parent::onAdd())
      return false;

      // A quarter of a metre either way, which is the box retail gives one
      // (0x00638c09).
   mObjBox.minExtents.set(-0.25f, -0.25f, -0.25f);
   mObjBox.maxExtents.set( 0.25f,  0.25f,  0.25f);

      // HH: Added for Tribes 2 compatibility. The launch is worked out here,
      // as ProjectileT2's is, so the first body already says it. The motor is
      // still coasting, and what the shooter was moving at comes with it,
      // scaled by the datablock's velInheritFactor.
   if(isServerObject() && mData && !mInitialDirection.isZero())
   {
      VectorF along = mInitialDirection;
      along.normalize();
      mLaunchDir = along;

      // HH: Modified for Tribes 2 compatibility.
      // The shooter's velocity times velInheritFactor is kept as a way and
      // a whole number of metres a second, rounded (Projectile::onAdd
      // 0x00631d6a); a seeker keeps the share of that speed along its aim,
      // rounded down, the way its shooter went (0x00638885). It leaves at
      // the aim as given times its muzzle velocity, and that on top.
      typedef retailMathT2::Real Real;
      mVelocity.set(F32(Real(mInitialDirection.x) * mData->velocity),
                    F32(Real(mInitialDirection.y) * mData->velocity),
                    F32(Real(mInitialDirection.z) * mData->velocity));
      mInherit.set(0.0f, 0.0f, 0.0f);
      SceneObject *source = NULL;
      if(mSourceObject)
         Sim::findObject(mSourceObject, source);
      VectorF way;
      const U32 whole = inheritT2(source, NULL, mData->velInheritFactor, &way);
      if(whole)
      {
         const F32 share = mFabs(F32(Real(way.y) * mInitialDirection.y +
                                     Real(way.x) * mInitialDirection.x +
                                     Real(way.z) * mInitialDirection.z));
         const Real kept = Real(U32(S64(Real(share) * Real(whole))));
         mInherit.set(F32(way.x * kept), F32(way.y * kept), F32(way.z * kept));
         mVelocity.set(F32(way.x * kept + mVelocity.x), F32(way.y * kept + mVelocity.y),
                       F32(way.z * kept + mVelocity.z));
      }

      mLifeTick = mData->lifetimeWord() >> 5;
      mDeleteTick = mLifeTick + 13;
      mPosition = mInitialPosition;
      mCoasting = true;
      mAge = 0.0f;
      mFlying = true;

      // The shooter is left out of its own shot for the first seven ticks,
      // as a client has it from the body.
      mNoSourceHit = 7.0f * TickSec;

      MatrixF mat(true);
      mat.setPosition(mPosition);
      setTransform(mat);
   }

   resetWorldBox();
   addToScene();

   return true;
}

void SeekerProjectileT2::onRemove()
{
   SFX_DELETE(mSound);

   if(bool(mEmitter))
      mEmitter->deleteWhenEmpty();
   mEmitter = NULL;
   if(bool(mBubbleEmitter))
      mBubbleEmitter->deleteWhenEmpty();
   mBubbleEmitter = NULL;
   if(bool(mPuffEmitter))
      mPuffEmitter->deleteWhenEmpty();
   mPuffEmitter = NULL;
   if(bool(mExhaustEmitter))
      mExhaustEmitter->deleteWhenEmpty();
   mExhaustEmitter = NULL;

   removeFromScene();
   Parent::onRemove();
}

ParticleEmitter *SeekerProjectileT2::createEmitter(U32 dataId)
{
   ParticleEmitterData *data = NULL;
   if(!isClientObject() || !dataId || !Sim::findObject(dataId, data))
      return NULL;

   ParticleEmitter *emitter = new ParticleEmitter;
   emitter->onNewDataBlock(data, false);
   if(emitter->registerObject())
      return emitter;

   delete emitter;
   return NULL;
}

bool SeekerProjectileT2::onNewDataBlock(GameBaseData *dptr, bool reload)
{
   mData = dynamic_cast<SeekerProjectileDataT2 *>(dptr);
   if(!mData || !Parent::onNewDataBlock(dptr, reload))
      return false;

   SFX_DELETE(mSound);
   if(isClientObject() && mData->soundId)
   {
      SFXTrack *track = NULL;
      if(Sim::findObject(mData->soundId, track))
         mSound = SFX->createSource(track, &getTransform());
   }

   if(bool(mEmitter))
      mEmitter->deleteWhenEmpty();
   if(bool(mBubbleEmitter))
      mBubbleEmitter->deleteWhenEmpty();
   if(bool(mPuffEmitter))
      mPuffEmitter->deleteWhenEmpty();
   if(bool(mExhaustEmitter))
      mExhaustEmitter->deleteWhenEmpty();

   mEmitter = createEmitter(mData->baseEmitterId);
   mBubbleEmitter = createEmitter(mData->bubbleEmitterId);
   mPuffEmitter = createEmitter(mData->puffEmitterId);
   mExhaustEmitter = createEmitter(mData->exhaustEmitterId);

   if(mData->hasLight)
      mTypeMask |= LightObjectType;
   else
      mTypeMask &= ~LightObjectType;

   delete mShapeInstance;
   mShapeInstance = NULL;
   if(bool(mData->mShape))
      mShapeInstance = new TSShapeInstance(mData->mShape, isClientObject());

   delete mCasingInstance;
   mCasingInstance = NULL;
   if(bool(mData->mCasingShape))
      mCasingInstance = new TSShapeInstance(mData->mCasingShape,
                                            isClientObject());

   return true;
}

/// The motor lights a flechetteDelayMs after the launch. A missile the
/// client picks up already under way says so in its first body, and skips
/// the wait.
bool SeekerProjectileT2::motorLit() const
{
   return !mCoasting || mAge * 1000.0f >= F32(mData->flechetteDelayMS);
}

/// The casing comes off **halfway** through that delay, counted in whole
/// ticks (0x0063c8c6), and that is also where the missile stops being drawn
/// along the way it was fired and starts being drawn along its flight
/// (0x0063b945).  Half a second of coasting is therefore two things, not
/// one: a quarter of a second of cased missile pointing where the launcher
/// did, then a quarter of an uncased one already following its own nose
/// before the motor pushes it.
bool SeekerProjectileT2::casingDropped() const
{
   return !mCoasting ||
          mAge >= F32(S32(mData->flechetteDelayMS) / 64) * sSeekerTickSec;
}

/// The four pieces the casing breaks into, in the missile's own frame: one
/// to each corner of its nose, five parts forward to one or two out, which
/// is what sends them ahead of it in a widening cross (0x0063ca5e).  Each
/// piece spins a full turn and a quarter a second about two axes, which the
/// debris datablock's own spin speeds would not give it.
struct CasingPiece
{
   F32 x, z;       ///< the sign each random part goes on
   F32 spinX, spinZ;
};

static const CasingPiece sCasingPieces[] =
{
   { -1.0f, -1.0f,  450.0f, -450.0f },
   {  1.0f, -1.0f,  450.0f,  450.0f },
   {  1.0f,  1.0f, -450.0f,  450.0f },
   { -1.0f,  1.0f, -450.0f, -450.0f },
};

// HH: Added for Tribes 2 compatibility.
// Four of the casing datablock, thrown from the point the motor lit at,
// each along the missile's own axes and at eight metres a second
// (0x0063c9d6).  They are the missile's own debris, not the server's, so
// nothing about them is sent.
void SeekerProjectileT2::dropCasing(const Point3F &at)
{
   if(!mData->useFlechette || !mData->casingDebrisId)
      return;

   DebrisData *data = NULL;
   if(!Sim::findObject(mData->casingDebrisId, data))
      return;

   MatrixF mat = getTransform();
   mat.setPosition(at);

   for(U32 i = 0; i < sizeof(sCasingPieces) / sizeof(sCasingPieces[0]); i++)
   {
      const CasingPiece &piece = sCasingPieces[i];

         // One and two, so no piece goes straight up the nose.
      const F32 a = gRandGen.randF() + 1.0f;
      const F32 b = gRandGen.randF() + 1.0f;

      VectorF velocity(piece.x * b, 5.0f, piece.z * a);
      velocity.normalize();
      velocity *= 8.0f;
      mat.mulV(velocity);

      Debris *casing = new Debris;
      casing->onNewDataBlock(data, false);
      casing->setTransform(mat);
      if(!casing->registerObject())
      {
         delete casing;
         continue;
      }

      casing->init(at, velocity);
      casing->setRotAngles(Point3F(piece.spinX, 0.0f, piece.spinZ));
   }
}

// HH: Added for Tribes 2 compatibility.
// The launcher's own exhaust, out of the node its datablock names on the
// image the missile was fired from, for as long as exhaustTimeMs says
// (0x0063b447).  It comes out of the launcher rather than off the missile,
// so it needs the shooter rather than this: a missile whose source has gone
// blows nothing.
void SeekerProjectileT2::blowExhaust(F32 dt)
{
   if(!bool(mExhaustEmitter) || !mData->exhaustNodeName ||
      !mData->exhaustNodeName[0])
      return;

      // Retail counts whole ticks, so 300ms of exhaust is nine of them.
   if(mAge > F32(S32(mData->exhaustTimeMS) / S32(TickMs)) * TickSec)
      return;

   ShapeBase *source = NULL;
   if(!mSourceObject || !Sim::findObject(mSourceObject, source))
      return;

   mExhaustMS += dt * 1000.0f;
   const U32 ms = U32(mExhaustMS);
   if(!ms)
      return;
   mExhaustMS -= F32(ms);

   MatrixF node(true);
   source->getImageTransform(mSourceSlot, mData->exhaustNodeName, &node);

   const Point3F at = node.getPosition();
   Point3F along;
   node.getColumn(1, &along);

      // Against the shooter's own velocity, so the cloud it leaves stands
      // still rather than being dragged along with them.
   Point3F against = source->getVelocity();
   against.neg();

   mExhaustEmitter->emitParticles(at, at, along, against, ms);
}

bool SeekerProjectileT2::targetPosition(Point3F *out)
{
   if(mChasing == ChasingNothing)
      return false;

   // HH: Added for Tribes 2 compatibility. A server's seeker goes back to
   // what it was fired at once the flare it took went, and while it chases
   // that, takes the nearest flare within flareDistance and flareAngle of
   // its flight that no other seeker has taken (0x00638f00..0x00639286).
   if(mChasing == ChasingObject && isServerObject() && mData)
   {
      if(!mTargetId || !Sim::findObject(mTargetId))
      {
         if(!mOrigTargetId || !Sim::findObject(mOrigTargetId))
            return false;
         mTargetId = mOrigTargetId;
      }
      if(mTargetId == mOrigTargetId && mData->flareDistance > 0.0f &&
         mData->flareAngle > 0.0f)
      {
         typedef retailMathT2::Real Real;
         const F32 cosFlare = retailMathT2::cosF(
            F32(Real(mData->flareAngle) * 3.141592653589793 * 0.005555555555555556));
         ProjectileT2 *best = NULL;
         F32 bestDist = 100000000.0f;
         for(U32 i = 0; i < ProjectileT2::smFlares.size(); i++)
         {
            ProjectileT2 *flare = ProjectileT2::smFlares[i];
            if(flare->mSeekers != 0)
               continue;
            const Box3F &box = flare->getWorldBox();
            VectorF d(F32((Real(box.minExtents.x) + box.maxExtents.x) * 0.5) - mPosition.x,
                      F32((Real(box.minExtents.y) + box.maxExtents.y) * 0.5) - mPosition.y,
                      F32((Real(box.minExtents.z) + box.maxExtents.z) * 0.5) - mPosition.z);
            const F32 dist = retailMathT2::sqrtF(Real(d.y) * d.y + Real(d.x) * d.x +
                                                 Real(d.z) * d.z);
            if(dist > mData->flareDistance || dist > bestDist)
               continue;
            d.normalize();
            VectorF way = mVelocity;
            way.normalize();
            if(Real(d.y) * way.y + Real(d.x) * way.x + Real(d.z) * way.z > cosFlare)
            {
               best = flare;
               bestDist = dist;
            }
         }
         if(best && best->getId() != mTargetId)
         {
            releaseFlare();
            mTargetId = best->getId();
            best->mSeekers++;
            setMaskBits(FlightMask);
         }
      }
   }

   if(mChasing == ChasingObject)
   {
      SceneObject *obj = NULL;
      if(mTargetId && Sim::findObject(mTargetId, obj))
      {
            // The middle of its world box, which is what retail aims at
            // rather than its origin (0x0063c38a).
         const Box3F &box = obj->getWorldBox();
         mTargetPoint = (box.minExtents + box.maxExtents) * 0.5f;
      }
      else
      {
            // The lock is gone; what is left is where it last was. A server
            // lets the lock go outright instead, so its flight goes straight
            // on and its body names nothing, which is how the client follows.
         mChasing = isServerObject() ? ChasingNothing : ChasingPoint;
      }
   }

   *out = mTargetPoint;
   return true;
}

/// Turn the flight towards what it is chasing, and once it is already pointing
/// there, away from ground that stands in the way (0x006397a0).
void SeekerProjectileT2::seek(F32 dt)
{
   Point3F target;
   if(!targetPosition(&target))
      return;

      // Retail multiplies turningSpeed by the target's heat and compares the
      // product, in degrees, against an angle in radians (0x00639b29): the
      // only heat that holds the turn back at all is none.
   if(mChasing == ChasingObject)
   {
      ShapeBase *shape = NULL;
      if(Sim::findObject(mTargetId, shape) && shape->getHeat() <= 0.0f)
         return;
   }

   const VectorF toTarget = target - mPosition;
   const F32 turn = mDegToRad(mData->turningSpeed) * dt;
   const bool ahead = turnTowards(&mVelocity, toTarget, turn);

   if(!ahead)
   {
         // It has gone past: inside the proximity radius that is a hit, and
         // outside it the lock is dropped (0x0063a700, 0x0063b3b7).
      if(toTarget.len() < mData->proximityRadius)
      {
         VectorF normal = -mVelocity;
         if(!normal.isZero())
            normal.normalize();
         mFlying = false;
         explode(mPosition, normal);
         return;
      }

      mChasing = ChasingNothing;
      return;
   }

      // Only once it is lined up: a missile still turning onto its target
      // never looks at the ground (0x00639ce2).
   VectorF way = mVelocity;
   if(way.isZero() || toTarget.isZero())
      return;
   way.normalize();
   VectorF to = toTarget;
   to.normalize();
   if(mDot(to, way) >= 0.99985f)
      avoidTerrain(target, dt);
}

void SeekerProjectileT2::avoidTerrain(const Point3F &target, F32 dt)
{
   if(mData->scanAhead <= 0.0f)
      return;

      // Near the target it only pulls up for ground that stands between the
      // two: the mask is the target's own next to the terrain's, so a ray
      // that stops on the target means the way is clear (0x00639e11).
   if((mPosition - target).len() < mData->avoidanceRadius)
   {
      U32 mask = TerrainObjectType;
      SceneObject *obj = NULL;
      if(mChasing == ChasingObject && mTargetId &&
         Sim::findObject(mTargetId, obj))
         mask |= obj->getTypeMask();

      RayInfo los;
      disableCollision();
      const bool blocked = getContainer()->castRay(mPosition, target, mask,
                                                   &los) &&
                           los.object &&
                           (los.object->getTypeMask() & TerrainObjectType);
      enableCollision();

      if(!blocked)
         return;
   }

      // A look along the flight, scanAhead out and heightFail down: ground
      // inside that wedge is ground it would fly into (0x00639eeb).
   VectorF ahead = mVelocity;
   if(ahead.isZero())
      return;
   ahead.normalize();
   ahead *= mData->scanAhead;

   const Point3F probe(mPosition.x + ahead.x, mPosition.y + ahead.y,
                       mPosition.z - mData->heightFail + ahead.z);

   RayInfo info;
   disableCollision();
   const bool ground = getContainer()->castRay(mPosition, probe,
                                               TerrainObjectType, &info);
   enableCollision();

   if(ground)
      turnTowards(&mVelocity, Point3F(0.0f, 0.0f, 1.0f),
                  mDegToRad(mData->avoidanceSpeed) * dt);
}

void SeekerProjectileT2::step(F32 dt)
{
      // The motor accelerates the way the missile is already thrusting, which
      // is its flight less what it inherited from whoever fired it -- so a
      // missile fired from a moving vehicle keeps that speed and adds to it
      // along its own nose (0x0063afaf).
      //
      // A tick's worth at a time, not a frame's: retail stops the moment the
      // speed has passed maxVelocity, so what it settles at is the first
      // whole tick of thrust past it -- 93.2 metres a second for a shoulder
      // missile, not the 90 its datablock asks for. A frame's worth at a time
      // settles on the 90 instead, which is the wrong answer by 3%.
   if(motorLit())
   {
      mThrustTime += dt;
      while(mThrustTime >= sSeekerTickSec)
      {
         mThrustTime -= sSeekerTickSec;
         if(mVelocity.len() >= mData->maxVelocity)
            continue;

         VectorF thrust = mVelocity - mInherit;
         if(thrust.isZero())
            continue;
         thrust.normalize();
         mVelocity += thrust * mData->acceleration * sSeekerTickSec;
      }
   }

   seek(dt);
   if(!mFlying)
      return;

   const Point3F from = mPosition;
   const Point3F to = from + mVelocity * dt;

      // A ghost only stops on the static world: what a missile does to a
      // player is the server's to decide, and its body says so (0x0063b57c
      // passes no damageable mask).
   SceneObject *source = NULL;
   if(mNoSourceHit > 0.0f)
   {
      mNoSourceHit -= dt;
      if(mSourceObject && Sim::findObject(mSourceObject, source))
         source->disableCollision();
   }

      // HH: Added for Tribes 2 compatibility. A server also stops on what it
      // can damage, since a hit is what it does to a player or a vehicle; the
      // ghost stays on the static world, which is all the client needs.
   const U32 mask = isServerObject() ? sProjectileCollisionMask
                                     : sProjectileStaticMask;

   RayInfo info;
   disableCollision();
   const bool hit = getContainer()->castRay(from, to, mask, &info);
   enableCollision();

   if(source)
      source->enableCollision();

   if(!hit)
   {
      mPosition = to;
      return;
   }

      // While the casing is still on it is a casing coming out of the
      // launcher, and what it touches does not set it off -- the same half
      // delay the casing comes off at, not the whole one (0x0063b5f2).
   mPosition = info.point;
   mFlying = false;
   if(casingDropped())
   {
         // A direct hit is the target's damage before the explosion, which is
         // the datablock's onCollision (ProjectileT2::step). Only a server
         // deals it.
      if(isServerObject() && info.object)
      {
         const U32 hitMask = info.object->getTypeMask();
         ShapeBase *target = dynamic_cast<ShapeBase *>(info.object);
         if(target && (hitMask & sProjectileDamageableMask) &&
            !(hitMask & sProjectileWorldMask))
            mData->collisionCallback(this, target, 1.0f, mPosition,
                                        info.normal);
      }

      explode(info.point, info.normal);
   }
}

/// The explosion goes a centimetre back along the way it came, facing out of
/// whatever stopped it (0x00639414).
void SeekerProjectileT2::explode(const Point3F &at, const VectorF &normal)
{
   if(mExploded)
      return;

   mExploded = true;
   mImpactNormal = normal;
   mPosition = at;

      // HH: Added for Tribes 2 compatibility. The detonation goes to the
      // ghosts in a body of its own, and the splash is the datablock's
      // onExplode, which is where a server's damage comes from.
   if(isServerObject())
   {
      setMaskBits(ExplodeMask);
      if(mData)
         mData->explodeCallback(this, mPosition, 1.0f);
   }

   ExplosionData *data = NULL;
   if(!mData || !mData->explosionId ||
      !Sim::findObject(mData->explosionId, data) || !data)
      return;

   const Point3F blastAt = at + normal * 0.01f;

   Explosion *blast = new Explosion;
   blast->onNewDataBlock(data, false);

   MatrixF mat(true);
   mat.setPosition(blastAt);
   blast->setTransform(mat);
   blast->setInitialState(blastAt, normal);

   if(!blast->registerObject())
   {
      Con::warnf("SeekerProjectileT2: %s could not register its explosion.",
                 mData->getName());
      delete blast;
   }
}

void SeekerProjectileT2::onT2BodyRead(const T2Layout::Body &body)
{
   Parent::onT2BodyRead(body);

   if(body.hasSourceObject)
   {
      NetConnection *conn = NetConnection::getConnectionToServer();
      NetObject *obj = conn ? conn->resolveGhost(S32(body.sourceObject))
                            : NULL;
      mSourceObject = obj ? obj->getId() : 0;
      mSourceSlot = getMin(body.sourceSlot,
                           U32(ShapeBase::MaxMountedImages - 1));
      mNoSourceHit = 7.0f * TickSec;
   }

      // The inherited velocity and whether the motor has lit come only on the
      // first body, and the first body is also the launch.
   if(body.hasInheritedVel)
      mInherit = body.inheritedVel;
   if(body.hasPosition && body.hasVelocity && !mFlying)
   {
      mCoasting = body.seekCoasting;
      mAge = 0.0f;
      mLaunchDir = body.velocity - mInherit;
      if(mLaunchDir.isZero())
         mLaunchDir = body.velocity;
      if(mLaunchDir.isZero())
         mLaunchDir.set(0.0f, 1.0f, 0.0f);
      mLaunchDir.normalize();
   }

   if(body.hasSeekInfo)
   {
      if(body.hasSeekObject)
      {
         NetConnection *conn = NetConnection::getConnectionToServer();
         NetObject *obj = conn ? conn->resolveGhost(S32(body.seekObject))
                               : NULL;
         SceneObject *scene = dynamic_cast<SceneObject *>(obj);
         if(scene)
         {
            mTargetId = scene->getId();
            mChasing = ChasingObject;
            const Box3F &box = scene->getWorldBox();
            mTargetPoint = (box.minExtents + box.maxExtents) * 0.5f;
         }
         else
            mChasing = ChasingNothing;
      }
      else if(body.hasSeekPoint)
      {
         mTargetPoint = body.seekPoint;
         mChasing = ChasingPoint;
      }
      else
         mChasing = ChasingNothing;
   }

      // A body with both ends is the detonation; one with a position and a
      // velocity is the flight, and the server's is the one that counts.
   if(body.hasExplodePoint)
   {
      mFlying = false;
      explode(body.explodePoint,
              body.hasImpactNormal ? body.impactNormal : mImpactNormal);
      return;
   }

   if(body.hasPosition && body.hasVelocity)
   {
      if(!mFlying)
         mEmitAt = body.position;

      mPosition = body.position;
      mVelocity = body.velocity;
      mFlying = true;

      MatrixF mat(true);
      mat.setPosition(mPosition);
      setTransform(mat);
   }
}

// HH: Added for Tribes 2 compatibility. A server flies its own copy a tick at
// a time, and this is what goes off and damages what it reaches. The flight
// is step(), as a ghost's is, with the hit test widened to what it can
// damage. advanceTime is the client's alone (StdClientProcessList), so the
// server's flight is here rather than there, as ProjectileT2's is.
// HH: Added for Tribes 2 compatibility. A server's seeker, a tick at a time,
// as SeekerProjectile::processTick flies it (0x0063a45d..0x0063ae32). With
// OT_RETAIL_X87_PHYSICS the rounding is retail's too.
namespace
{
typedef retailMathT2::Real SeekReal;

/// A length as retail's inlined ones are: the squares summed y, x, z, the
/// root a double, read as a float.
inline F32 seekLen(SeekReal x, SeekReal y, SeekReal z)
{
   return retailMathT2::sqrtF(y * y + x * x + z * z);
}

/// The x87's fldpi.
inline SeekReal seekPi()
{
#ifdef OT_RETAIL_X87_PHYSICS
   long double r;
   __asm__("fldpi" : "=t"(r));
   return r;
#else
   return M_PI;
#endif
}

/// The angle whose cosine is c, as retail works it out: a quarter turn less
/// the fpatan of c over the root of 1 - c squared (0x00639abe).
inline F32 seekAcos(SeekReal c)
{
   return F32(seekPi() * SeekReal(0.5f) -
              retailMathT2::atan2(c, std::sqrt(SeekReal(1) - c * c)));
}

/// The cosine of a turn of `degrees` a second over a 32 ms tick, as the
/// datablock's preload keeps it (0x00637a14): the angle a float, the cosine
/// the x87's.
inline F32 seekTickCos(F32 degrees)
{
   const F32 a = F32(SeekReal(0.032f) * degrees * 3.141592653589793 *
                     0.005555555555555556);
   return retailMathT2::cosF(a);
}

/// v turned by angle about axis, through QuatF::set and setMatrix, each row
/// summed y, x, z (0x00639bc4..0x00639cda).
VectorF seekTurn(const VectorF &v, const VectorF &axis, F32 angle)
{
   QuatF q;
   q.set(AngAxisF(axis, angle));
   MatrixF m(true);
   q.setMatrix(&m);
   const F32 *r = m;
   return VectorF(F32(SeekReal(r[1]) * v.y + SeekReal(r[0]) * v.x + SeekReal(r[2]) * v.z),
                  F32(SeekReal(r[5]) * v.y + SeekReal(r[4]) * v.x + SeekReal(r[6]) * v.z),
                  F32(SeekReal(r[9]) * v.y + SeekReal(r[8]) * v.x + SeekReal(r[10]) * v.z));
}
}

/// The turn towards the target (0x006397a0): the velocity is turned onto
/// the way to the target by no more than turningSpeed a tick -- and, for a
/// target object, no more than turningSpeed times its heat, in radians --
/// and then pulls up for ground ahead. Returns whether the target is not
/// behind it.
bool SeekerProjectileT2::guide(const Point3F &target, VectorF *outVel)
{
   const SeekReal dx = SeekReal(target.x) - mPosition.x;
   const SeekReal dy = SeekReal(target.y) - mPosition.y;
   const SeekReal dz = SeekReal(target.z) - mPosition.z;
   VectorF to((F32)dx, (F32)dy, (F32)dz);
   VectorF way = mVelocity;
   const F32 toLen = seekLen(dx, dy, dz);
   const F32 wayLen = seekLen(way.x, way.y, way.z);
   if(toLen > 1e-9)
   {
      const SeekReal f = SeekReal(1.0f) / toLen;
      to.set(F32(to.x * f), F32(to.y * f), F32(to.z * f));
   }
   else
      to.set(0.0f, 0.0f, 1.0f);
   if(wayLen > 1e-9)
   {
      const SeekReal f = SeekReal(1.0f) / wayLen;
      way.set(F32(way.x * f), F32(way.y * f), F32(way.z * f));
   }
   else
      way.set(0.0f, 0.0f, 1.0f);

   const F32 dot = F32(SeekReal(to.y) * way.y + SeekReal(to.x) * way.x +
                       SeekReal(to.z) * way.z);
   const bool ahead = !(dot < 0.0);

   if(dot < 0.99985)
   {
      VectorF axis(F32(SeekReal(to.y) * way.z - SeekReal(to.z) * way.y),
                   F32(SeekReal(to.z) * way.x - SeekReal(to.x) * way.z),
                   F32(SeekReal(to.x) * way.y - SeekReal(to.y) * way.x));
      axis.normalize();
      const F32 turnCos = seekTickCos(mData->turningSpeed);
      F32 angle = seekAcos(dot < turnCos ? turnCos : dot);
      if(mChasing == ChasingObject)
      {
         ShapeBase *shape = NULL;
         const F32 heat = (mTargetId && Sim::findObject(mTargetId, shape)) ?
                          shape->getHeat() : 0.0f;
         const F32 most = F32(SeekReal(mData->turningSpeed) * heat);
         if(angle > most)
            angle = most;
      }
      // No turn at all is the end of it; a turn goes on to the look for
      // ground, as a missile already lined up does (0x00639cdd).
      if(angle == 0.0f)
      {
         *outVel = mVelocity;
         return ahead;
      }
      *outVel = seekTurn(mVelocity, axis, angle);
   }
   else
      *outVel = mVelocity;

   if(mData->scanAhead <= 0.0f || !getContainer())
      return ahead;

   // Near the target it only pulls up for ground between the two: a ray
   // that stops on the target, or on nothing, leaves it be (0x00639e11).
   U32 mask = TerrainObjectType;
   SceneObject *obj = NULL;
   if(mChasing == ChasingObject && mTargetId && Sim::findObject(mTargetId, obj))
      mask |= obj->getTypeMask();
   const F32 dist = seekLen(SeekReal(mPosition.x) - target.x,
                            SeekReal(mPosition.y) - target.y,
                            SeekReal(mPosition.z) - target.z);
   RayInfo info;
   if(dist < mData->avoidanceRadius)
   {
      disableCollision();
      const bool hit = getContainer()->castRay(mPosition, target, mask, &info);
      enableCollision();
      if(!hit || !dynamic_cast<TerrainBlock *>(info.object))
         return ahead;
   }

   // A look scanAhead along the flight and heightFail down, then straight
   // down: ground either way turns it up by avoidanceSpeed a tick
   // (0x00639eeb, 0x00639fd5).
   VectorF look = *outVel;
   look.normalize();
   look.set(F32(look.x * mData->scanAhead), F32(look.y * mData->scanAhead),
            F32(look.z * mData->scanAhead));
   const Point3F probe(F32(SeekReal(mPosition.x) - 0.0f + look.x),
                       F32(SeekReal(look.y) + (SeekReal(mPosition.y) - 0.0f)),
                       F32(SeekReal(look.z) + (SeekReal(mPosition.z) - mData->heightFail)));
   disableCollision();
   bool ground = getContainer()->castRay(mPosition, probe, TerrainObjectType, &info);
   if(!ground)
   {
      const Point3F down(F32(SeekReal(mPosition.x) - 0.0f),
                         F32(SeekReal(mPosition.y) - 0.0f),
                         F32(SeekReal(mPosition.z) - mData->heightFail));
      ground = getContainer()->castRay(mPosition, down, TerrainObjectType, &info);
   }
   enableCollision();
   if(!ground)
      return ahead;

   VectorF n = *outVel;
   n.normalize();
   const F32 up = F32(SeekReal(0.0f) * n.x + SeekReal(0.0f) * n.y + SeekReal(1.0f) * n.z);
   VectorF axis(F32(SeekReal(0.0f) * n.z - SeekReal(1.0f) * n.y),
                F32(SeekReal(1.0f) * n.x - SeekReal(0.0f) * n.z),
                F32(SeekReal(0.0f) * n.y - SeekReal(0.0f) * n.x));
   axis.normalize();
   const F32 avoidCos = seekTickCos(mData->avoidanceSpeed);
   *outVel = seekTurn(*outVel, axis, seekAcos(up < avoidCos ? avoidCos : up));
   return ahead;
}

/// The move to `to` (0x00639670): a cast against the world and what it can
/// damage, and water if its datablock goes off in water, with the shooter
/// always left out. A hit also notes whether the way crossed water. Returns
/// whether it got there.
bool SeekerProjectileT2::moveTo(const Point3F &to, Point3F *point, VectorF *normal)
{
   SceneObject *source = NULL;
   if(mSourceObject)
      Sim::findObject(mSourceObject, source);
   if(source)
      source->disableCollision();

   U32 mask = sProjectileStaticMask | sLineDamageableMask;
   if(mData->explodeOnWaterImpact)
      mask |= WaterObjectType;

   RayInfo info;
   disableCollision();
   const bool hit = getContainer()->castRay(mPosition, to, mask, &info);
   if(hit)
   {
      *point = info.point;
      *normal = info.normal;
      RayInfo water;
      if(getContainer()->castRay(mPosition, to, WaterObjectType, &water))
         mHitWater = true;
   }
   enableCollision();

   if(source)
      source->enableCollision();
   return !hit;
}

/// Going off (0x00639370): the splash a centimetre out along the normal.
/// A flare it lets go of may be taken by another seeker.
void SeekerProjectileT2::releaseFlare()
{
   ProjectileT2 *flare = dynamic_cast<ProjectileT2 *>(Sim::findObject(mTargetId));
   if(flare && flare->mFlare && flare->mSeekers > 0)
      flare->mSeekers--;
}

void SeekerProjectileT2::serverExplode(const Point3F &at, const VectorF &normal)
{
   if(mExploded)
      return;

   // The flare it was chasing goes with it (0x006393ab).
   if(mChasing == ChasingObject)
   {
      ProjectileT2 *flare = dynamic_cast<ProjectileT2 *>(Sim::findObject(mTargetId));
      if(flare && flare->mFlare)
         flare->safeDeleteObject();
   }
   // The missile stays where its last step left it, which is what the
   // detonation's body says (0x00639370 leaves the position alone).
   mExploded = true;
   mFlying = false;
   setMaskBits(ExplodeMask);
   const Point3F splash(F32(SeekReal(normal.x) * 0.01f + at.x),
                        F32(SeekReal(normal.y) * 0.01f + at.y),
                        F32(SeekReal(normal.z) * 0.01f + at.z));
   if(mData)
      mData->explodeCallback(this, splash, 1.0f);
}

void SeekerProjectileT2::serverTick()
{
   mTicks++;
   mAge += TickSec;
   if(mTicks >= mDeleteTick)
   {
      safeDeleteObject();
      return;
   }
   if(mExploded)
      return;

   // Its lifetime out, it goes off where it is, facing back along its flight.
   if(mTicks >= mLifeTick)
   {
      VectorF back(F32(mVelocity.x * -1.0f), F32(mVelocity.y * -1.0f),
                   F32(mVelocity.z * -1.0f));
      back.normalize();
      serverExplode(mPosition, back);
      mChasing = ChasingNothing;
      return;
   }

   Point3F target;
   if(targetPosition(&target))
   {
      VectorF turned;
      const bool ahead = guide(target, &turned);
      mVelocity = turned;
      if(!ahead)
      {
         // Past the target, inside the proximity radius (0x0063a664).
         const F32 dist = seekLen(SeekReal(mPosition.x) - target.x,
                                  SeekReal(mPosition.y) - target.y,
                                  SeekReal(mPosition.z) - target.z);
         if(dist < mData->proximityRadius)
         {
            VectorF back(F32(mVelocity.x * -1.0f), F32(mVelocity.y * -1.0f),
                         F32(mVelocity.z * -1.0f));
            back.normalize();
            serverExplode(mPosition, back);
            mChasing = ChasingNothing;
            mDeleteTick = mTicks + 13;
            return;
         }
      }
   }
   else if(mChasing != ChasingNothing)
   {
      // The lock is gone: one body says so (0x0063a850).
      mChasing = ChasingNothing;
      setMaskBits(FlightMask);
   }

   // The motor, once lit, up to maxVelocity: along the flight less what it
   // inherited, accelerating 32 ms (0x0063a872).
   const bool lit = mTicks >= (mData->flechetteDelayMS >> 5);
   if(lit && seekLen(mVelocity.x, mVelocity.y, mVelocity.z) < mData->maxVelocity)
   {
      mVelocity -= mInherit;
      VectorF d = mVelocity;
      F32 len;
      if(retailMathT2::isZero(d))
         len = 0.0f;
      else
         len = seekLen(d.x, d.y, d.z);
      if(len > 0.0001)
      {
         const F32 f = F32(1.0 / SeekReal(len));
         d.set(d.x * f, d.y * f, d.z * f);
      }
      const F32 accel = mData->acceleration;
      mVelocity.set(F32(SeekReal(d.x) * accel * 0.032f + mVelocity.x),
                    F32(SeekReal(d.y) * accel * 0.032f + mVelocity.y),
                    F32(SeekReal(d.z) * accel * 0.032f + mVelocity.z));
      mVelocity += mInherit;
   }

   const Point3F to(F32(SeekReal(mVelocity.x) * 0.032f + mPosition.x),
                    F32(SeekReal(mVelocity.y) * 0.032f + mPosition.y),
                    F32(SeekReal(mVelocity.z) * 0.032f + mPosition.z));
   Point3F point;
   VectorF normal;
   if(moveTo(to, &point, &normal))
   {
      mPosition = to;
      MatrixF mat(true);
      mat.setPosition(mPosition);
      setTransform(mat);
      // Only a missile chasing an object sends its flight every tick; one
      // chasing a point or nothing is left to the client (0x0063ae1c).
      if(mChasing == ChasingObject)
         setMaskBits(FlightMask);
      return;
   }

   // What it hits sets it off, unless its motor had not lit or the way went
   // through water, when it simply stops (0x0063ac35).
   if(mHitWater || !lit)
   {
      mExploded = true;
      mFlying = false;
   }
   else
      serverExplode(point, normal);
   mChasing = ChasingNothing;
   mDeleteTick = mTicks + 13;
}

void SeekerProjectileT2::processTick(const Move *move)
{
   Parent::processTick(move);

   if(!isServerObject() || !mData)
      return;

   // HH: Modified for Tribes 2 compatibility. Retail's server flight.
   serverTick();
}

void SeekerProjectileT2::chaseObject(SceneObject *obj)
{
      // Retail keeps the id, lets go of any point and takes the object as the
      // mode. Nothing to chase is no lock at all, the same as a lost one.
   mTargetId = mOrigTargetId = obj ? obj->getId() : 0;
   mChasing = obj ? ChasingObject : ChasingNothing;
}

void SeekerProjectileT2::chasePoint(const Point3F &at)
{
   mTargetPoint = at;
   mTargetId = 0;
   mChasing = ChasingPoint;
}

void SeekerProjectileT2::chaseNothing()
{
   mChasing = ChasingNothing;
}

S32 SeekerProjectileT2::chasedObject() const
{
   return mChasing == ChasingObject && mTargetId ? S32(mTargetId) : -1;
}

void SeekerProjectileT2::advanceTime(F32 dt)
{
   Parent::advanceTime(dt);

   if(dt <= 0.0f)
      return;

   if(mSound)
   {
      if(!mFlying || mExploded)
         mSound->stop();
      else
      {
         if(!mSound->isPlaying())
            mSound->play();

         mSound->setVelocity(mVelocity);
         mSound->setTransform(getRenderTransform());
      }
   }

   if(!mFlying)
      return;

   const bool hadCasing = !casingDropped();
   mAge += dt;

      // A missile that lost its last body keeps flying on its own; retail's
      // server ends it at its lifetime and sends the body that says so, and
      // without that body there is nothing to draw past it (0x00638974).
   if(mData->lifetimeMS && mAge * 1000.0f > F32(mData->lifetimeMS))
   {
      mFlying = false;
      return;
   }

   step(dt);

      // The casing comes off in a puff where the motor lights, and breaks
      // into four as it goes (0x0063c93d).  The puff is laid still: its
      // particles carry no velocity of the missile's, so the cloud stays
      // where the casing left rather than chasing the missile.
   if(hadCasing && casingDropped() && !mPuffed)
   {
      mPuffed = true;
      if(bool(mPuffEmitter))
         mPuffEmitter->emitParticles(mPosition, mPosition,
                                     Point3F(0.0f, 0.0f, 1.0f),
                                     Point3F(0.0f, 0.0f, 0.0f), 1000);
      dropCasing(mPosition);
   }

   blowExhaust(dt);

      // The smoke runs from where the last of it was laid to where the flight
      // has got, backwards along it, and under water the bubbles rise
      // instead -- Projectile::emitParticles (0x00632530), a frame at a time
      // here with the milliseconds a frame leaves over kept for the next.
   if(bool(mEmitter) || bool(mBubbleEmitter))
   {
      mEmitMS += dt * 1000.0f;
      const U32 ms = U32(mEmitMS);
      if(ms)
      {
         const bool inWater = isInWaterT2(getContainer(), mPosition);
         ParticleEmitter *emitter = inWater ? mBubbleEmitter : mEmitter;

         VectorF axis = -mVelocity;
         if(inWater || axis.isZero())
            axis.set(0.0f, 0.0f, 1.0f);
         else
            axis.normalize();

         if(emitter)
            emitter->emitParticles(mEmitAt, mPosition, axis, mVelocity, ms);
         mEmitAt = mPosition;
         mEmitMS -= F32(ms);
      }
   }

      // Until the casing is off, the missile is still pointing the way it was
      // fired; after it, along its flight (0x0063b98e).
   MatrixF mat(true);
   headingMatrixT2(&mat, casingDropped() ? mVelocity : mLaunchDir);
   mat.setPosition(mPosition);
   setTransform(mat);

   if(mShapeInstance)
      mShapeInstance->advanceTime(dt);
   if(mCasingInstance)
      mCasingInstance->advanceTime(dt);
}

void SeekerProjectileT2::prepRenderImage(SceneRenderState *state)
{
   // A missile that drops a casing is the casing until it does, and the
   // missile under it afterwards (0x0063cf97).
   TSShapeInstance *instance = mShapeInstance;
   if(mData->useFlechette && !casingDropped() && mCasingInstance)
      instance = mCasingInstance;

   if(!instance || !mFlying)
      return;

   GFXTransformSaver saver;

   TSRenderState rdata;
   rdata.setSceneState(state);

   LightQuery query;
   query.init(getWorldSphere());
   rdata.setLightQuery(&query);

   MatrixF mat = getRenderTransform();
   mat.scale(mData->scale);
   GFX->setWorldMatrix(mat);

   instance->setDetailFromPosAndScale(state, mat.getPosition(), mData->scale);
   instance->animate();
   instance->render(rdata);
}

void SeekerProjectileT2::submitLights(LightManager *lm, bool staticLighting)
{
   if(staticLighting || !mData || !mData->hasLight || !mFlying)
      return;

   if(!mLight)
      mLight = LightManager::createLightInfo();

   mLight->setType(LightInfo::Point);
   mLight->setPosition(getRenderPosition());
   mLight->setRange(mData->lightRadius);
   mLight->setColor(mData->lightColor);

   lm->registerGlobalLight(mLight, this);
}

// HH: Added for Tribes 2 compatibility. The weapon scripts name what a missile
// chases once it is made (MissileLauncherImage::onFire and friends).
ConsoleMethod(SeekerProjectileT2, setObjectTarget, void, 3, 3,
   "missile.setObjectTarget(obj)")
{
   SceneObject *obj = NULL;
   Sim::findObject(argv[2], obj);
   object->chaseObject(obj);
}

ConsoleMethod(SeekerProjectileT2, setPositionTarget, void, 3, 3,
   "missile.setPositionTarget(pos)")
{
   Point3F at(0.0f, 0.0f, 0.0f);
   if(dSscanf(argv[2], "%g %g %g", &at.x, &at.y, &at.z) == 3)
      object->chasePoint(at);
   else
      object->chaseNothing();
}

ConsoleMethod(SeekerProjectileT2, setNoTarget, void, 2, 2,
   "missile.setNoTarget()")
{
   object->chaseNothing();
}

ConsoleMethod(SeekerProjectileT2, getTargetObject, S32, 2, 2,
   "missile.getTargetObject()")
{
   return object->chasedObject();
}

#define IMPLEMENT_SEEKER_T2( objectName, dataName )                          \
   class dataName : public SeekerProjectileDataT2                            \
   {                                                                         \
      typedef SeekerProjectileDataT2 Parent;                                 \
   public:                                                                   \
      DECLARE_CONOBJECT(dataName);                                           \
   };                                                                        \
   IMPLEMENT_CO_DATABLOCK_V1(dataName);                                      \
   ConsoleDocClass( dataName, "@brief A Tribes 2 seeking missile's "          \
                              "datablock.\n\n@internal" );                   \
   class objectName : public SeekerProjectileT2                              \
   {                                                                         \
      typedef SeekerProjectileT2 Parent;                                     \
   public:                                                                   \
      DECLARE_CONOBJECT(objectName);                                         \
   };                                                                        \
   IMPLEMENT_CO_NETOBJECT_V1(objectName);                                    \
   ConsoleDocClass( objectName, "@brief A Tribes 2 seeking missile."          \
                                "\n\n@internal" )

IMPLEMENT_SEEKER_T2( SeekerProjectile, SeekerProjectileData );

//----------------------------------------------------------------------------

// HH: Added for Tribes 2 compatibility. The turret (turretT2.cpp) knows its
// barrel's projectile only as the GameBaseData the image names.
bool projectileCalculateAimT2(GameBaseData *data,
                              const Point3F &targetPos, const Point3F &targetVel,
                              const Point3F &sourcePos, const Point3F &sourceVel,
                              Point3F *outMin, F32 *outMinTime,
                              Point3F *outMax, F32 *outMaxTime)
{
   ProjectileDataT2 *proj = dynamic_cast<ProjectileDataT2 *>(data);
   if(!proj)
      return noAim(outMin, outMinTime, outMax, outMaxTime);
   return proj->calculateAim(targetPos, targetVel, sourcePos, sourceVel,
                             outMin, outMinTime, outMax, outMaxTime);
}
