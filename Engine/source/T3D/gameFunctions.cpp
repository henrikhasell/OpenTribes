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
#include "T3D/gameFunctions.h"
#include "T3D/gameBase/gameConnection.h"
#include "T3D/gameBase/targetsT2.h"
#include "T3D/camera.h"
#include "T3D/shapeBase.h"
#include "terrain/terrData.h"
#include "gfx/gfxDevice.h"
#include "gfx/gfxTransformSaver.h"
#include "gfx/primBuilder.h"
#include "T3D/sfx/sfx3DWorld.h"
#include "console/consoleTypes.h"
#include "gui/3d/guiTSControl.h"
#include "core/util/journal/process.h"
#include "materials/materialManager.h"
#include "math/mEase.h"
#include "core/module.h"
#include "console/engineAPI.h"


static void RegisterGameFunctions();
static void Process3D();

MODULE_BEGIN( 3D )

   MODULE_INIT_AFTER( Process )
   MODULE_INIT_AFTER( Scene )
   
   MODULE_SHUTDOWN_BEFORE( Process )
   MODULE_SHUTDOWN_BEFORE( Sim )
   MODULE_SHUTDOWN_AFTER( Scene )
   
   MODULE_INIT
   {
      Process::notify(Process3D, PROCESS_TIME_ORDER);

      GameConnection::smFovUpdate.notify(GameSetCameraFov);

      RegisterGameFunctions();
   }
   
   MODULE_SHUTDOWN
   {
      GameConnection::smFovUpdate.remove(GameSetCameraFov);

      Process::remove(Process3D);

      // HH: Added for Tribes 2 compatibility.
      // Ahead of Sim, which deletes the materials they were made from.
      ShieldImpactT2::freeRedrawMaterials();
   }

MODULE_END;


static S32 gEaseInOut = Ease::InOut;
static S32 gEaseIn = Ease::In;
static S32 gEaseOut = Ease::Out;

static S32 gEaseLinear = Ease::Linear;
static S32 gEaseQuadratic= Ease::Quadratic;
static S32 gEaseCubic= Ease::Cubic;
static S32 gEaseQuartic = Ease::Quartic;
static S32 gEaseQuintic = Ease::Quintic;
static S32 gEaseSinusoidal= Ease::Sinusoidal;
static S32 gEaseExponential = Ease::Exponential;
static S32 gEaseCircular = Ease::Circular;
static S32 gEaseElastic = Ease::Elastic;
static S32 gEaseBack = Ease::Back;
static S32 gEaseBounce = Ease::Bounce;	


extern void ShowInit();

//------------------------------------------------------------------------------
/// Camera and FOV info
namespace {

   const  U32 MaxZoomSpeed             = 2000;     ///< max number of ms to reach target FOV

   static F32 sConsoleCameraFov        = 90.f;     ///< updated to camera FOV each frame
   static F32 sDefaultFov              = 90.f;     ///< normal FOV
   static F32 sCameraFov               = 90.f;     ///< current camera FOV
   static F32 sTargetFov               = 90.f;     ///< the desired FOV
   static F32 sLastCameraUpdateTime    = 0;        ///< last time camera was updated
   static S32 sZoomSpeed               = 500;      ///< ms per 90deg fov change

   /// A scale to apply to the normal visible distance
   /// typically used for tuning performance.
   static F32 sVisDistanceScale = 1.0f;

} // namespace {}

// query
static SimpleQueryList sgServerQueryList;
static U32 sgServerQueryIndex = 0;

//SERVER FUNCTIONS ONLY
ConsoleFunctionGroupBegin( Containers, "Spatial query functions. <b>Server side only!</b>");

ConsoleFunction(containerFindFirst, const char*, 6, 6, "(int mask, Point3F point, float x, float y, float z)"
   "@brief Find objects matching the bitmask type within a box centered at point, with extents x, y, z.\n\n"
   "@returns The first object found, or an empty string if nothing was found.  Thereafter, you can get more "
   "results using containerFindNext()."
   "@see containerFindNext\n"
   "@ingroup Game")
{
   //find out what we're looking for
   U32 typeMask = U32(dAtoi(argv[1]));

   //find the center of the container volume
   Point3F origin(0.0f, 0.0f, 0.0f);
   dSscanf(argv[2], "%g %g %g", &origin.x, &origin.y, &origin.z);

   //find the box dimensions
   Point3F size(0.0f, 0.0f, 0.0f);
   size.x = mFabs(dAtof(argv[3]));
   size.y = mFabs(dAtof(argv[4]));
   size.z = mFabs(dAtof(argv[5]));

   //build the container volume
   Box3F queryBox;
   queryBox.minExtents = origin;
   queryBox.maxExtents = origin;
   queryBox.minExtents -= size;
   queryBox.maxExtents += size;

   //initialize the list, and do the query
   sgServerQueryList.mList.clear();
   gServerContainer.findObjects(queryBox, typeMask, SimpleQueryList::insertionCallback, &sgServerQueryList);

   //return the first element
   sgServerQueryIndex = 0;
   char *buff = Con::getReturnBuffer(100);
   if (sgServerQueryList.mList.size())
      dSprintf(buff, 100, "%d", sgServerQueryList.mList[sgServerQueryIndex++]->getId());
   else
      buff[0] = '\0';

   return buff;
}

ConsoleFunction( containerFindNext, const char*, 1, 1, "()"
   "@brief Get more results from a previous call to containerFindFirst().\n\n"
   "@note You must call containerFindFirst() to begin the search.\n"
   "@returns The next object found, or an empty string if nothing else was found.\n"
   "@see containerFindFirst()\n"
	"@ingroup Game")
{
   //return the next element
   char *buff = Con::getReturnBuffer(100);
   if (sgServerQueryIndex < sgServerQueryList.mList.size())
      dSprintf(buff, 100, "%d", sgServerQueryList.mList[sgServerQueryIndex++]->getId());
   else
      buff[0] = '\0';

   return buff;
}

ConsoleFunctionGroupEnd( Containers );

//------------------------------------------------------------------------------

bool GameGetCameraTransform(MatrixF *mat, Point3F *velocity)
{
   // Return the position and velocity of the control object
   GameConnection* connection = GameConnection::getConnectionToServer();
   return connection && connection->getControlCameraTransform(0, mat) &&
      connection->getControlCameraVelocity(velocity);
}

//------------------------------------------------------------------------------
DefineEngineFunction( setDefaultFov, void, ( F32 defaultFOV ),,
				"@brief Set the default FOV for a camera.\n"
            "@param defaultFOV The default field of view in degrees\n"
				"@ingroup CameraSystem")
{
   sDefaultFov = mClampF(defaultFOV, MinCameraFov, MaxCameraFov);
   if(sCameraFov == sTargetFov)
      sTargetFov = sDefaultFov;
}

DefineEngineFunction( setZoomSpeed, void, ( S32 speed ),,
				"@brief Set the zoom speed of the camera.\n"
            "This affects how quickly the camera changes from one field of view "
            "to another.\n"
            "@param speed The camera's zoom speed in ms per 90deg FOV change\n"
				"@ingroup CameraSystem")
{
   sZoomSpeed = mClamp(speed, 0, MaxZoomSpeed);
}

DefineEngineFunction( setFov, void, ( F32 FOV ),,
				"@brief Set the FOV of the camera.\n"
            "@param FOV The camera's new FOV in degrees\n"
				"@ingroup CameraSystem")
{
   sTargetFov = mClampF(FOV, MinCameraFov, MaxCameraFov);
}

// HH: Added for Tribes 2 compatibility.
// The vehicle dashboard's two read-outs, which client.cs polls twice a
// second. A seated player reads what it sits in, so a pilot sees the
// vehicle's speed and height.
DefineEngineFunction( getControlObjectSpeed, const char *, (),,
   "@brief The speed of the control object, or of what it is seated in.\n\n"
   "@return Metres a second to a tenth, or \"0\" with no control object.\n"
   "@ingroup Game")
{
   GameConnection *connection = GameConnection::getConnectionToServer();
   ShapeBase *obj = connection ? dynamic_cast<ShapeBase*>(connection->getControlObject()) : NULL;
   if (!obj)
      return "0";

   SceneObject *mount = obj->getObjectMount();
   const F32 speed = (mount ? mount->getVelocity() : obj->getVelocity()).len();
   const F32 whole = mFloor(speed);

   char *ret = Con::getReturnBuffer(128);
   dSprintf(ret, 128, "%g.%g", whole, mFloor((speed - whole) * 10.0f));
   return ret;
}

DefineEngineFunction( getControlObjectAltitude, const char *, (),,
   "@brief How far the control object, or what it is seated in, is above the terrain.\n\n"
   "@return Whole metres, never below 0, or \"0\" with no control object.\n"
   "@ingroup Game")
{
   GameConnection *connection = GameConnection::getConnectionToServer();
   ShapeBase *obj = connection ? dynamic_cast<ShapeBase*>(connection->getControlObject()) : NULL;
   if (!obj)
      return "0";

   // A seated player measures from the top corner of its seat's box. Retail
   // means to take the lowest corner, but compares each one against a fixed
   // 1e30 rather than the lowest so far, so it always keeps the last; a
   // parked Shrike reads about 7 m.
   Point3F from = obj->getPosition();
   if (SceneObject *mount = obj->getObjectMount())
   {
      from = mount->getObjBox().maxExtents;
      mount->getTransform().mulP(from);
   }

   F32 ground = 0.0f;
   const Vector<SceneObject*> &terrains = gClientContainer.getTerrains();
   for (U32 i = 0; i < terrains.size(); i++)
   {
      TerrainBlock *terrain = dynamic_cast<TerrainBlock*>(terrains[i]);
      if (!terrain)
         continue;

      Point3F local = from;
      terrain->getWorldTransform().mulP(local);
      F32 height;
      if (terrain->getHeight(Point2F(local.x, local.y), &height))
      {
         Point3F top(local.x, local.y, height);
         terrain->getTransform().mulP(top);
         ground = top.z;
         break;
      }
   }

   char *ret = Con::getReturnBuffer(64);
   dSprintf(ret, 64, "%g", mFloor(getMax(from.z - ground, 0.0f)));
   return ret;
}

F32 GameGetCameraFov()
{
   return(sCameraFov);
}

void GameSetCameraFov(F32 fov)
{
   sTargetFov = sCameraFov = fov;
}

void GameSetCameraTargetFov(F32 fov)
{
   sTargetFov = fov;
}

void GameUpdateCameraFov()
{
   F32 time = F32(Platform::getVirtualMilliseconds());

   // need to update fov?
   if(sTargetFov != sCameraFov)
   {
      F32 delta = time - sLastCameraUpdateTime;

      // snap zoom?
      if((sZoomSpeed == 0) || (delta <= 0.f))
         sCameraFov = sTargetFov;
      else
      {
         // gZoomSpeed is time in ms to zoom 90deg
         F32 step = 90.f * (delta / F32(sZoomSpeed));

         if(sCameraFov > sTargetFov)
         {
            sCameraFov -= step;
            if(sCameraFov < sTargetFov)
               sCameraFov = sTargetFov;
         }
         else
         {
            sCameraFov += step;
            if(sCameraFov > sTargetFov)
               sCameraFov = sTargetFov;
         }
      }
   }

   // the game connection controls the vertical and the horizontal
   GameConnection * connection = GameConnection::getConnectionToServer();
   if(connection)
   {
      // check if fov is valid on control object
      if(connection->isValidControlCameraFov(sCameraFov))
         connection->setControlCameraFov(sCameraFov);
      else
      {
         // will set to the closest fov (fails only on invalid control object)
         if(connection->setControlCameraFov(sCameraFov))
         {
            F32 setFov = sCameraFov;
            connection->getControlCameraFov(&setFov);
            sTargetFov = sCameraFov = setFov;
         }
      }
   }

   // update the console variable
   sConsoleCameraFov = sCameraFov;
   sLastCameraUpdateTime = time;
}
//--------------------------------------------------------------------------

#ifdef TORQUE_DEBUG
// ConsoleFunction(dumpTSShapes, void, 1, 1, "dumpTSShapes();")
// {
//    argc, argv;

//    FindMatch match("*.dts", 4096);
//    gResourceManager->findMatches(&match);

//    for (U32 i = 0; i < match.numMatches(); i++)
//    {
//       U32 j;
//       Resource<TSShape> shape = ResourceManager::get().load(match.matchList[i]);
//       if (bool(shape) == false)
//          Con::errorf(" aaa Couldn't load: %s", match.matchList[i]);

//       U32 numMeshes = 0, numSkins = 0;
//       for (j = 0; j < shape->meshes.size(); j++)
//          if (shape->meshes[j])
//             numMeshes++;
//       for (j = 0; j < shape->skins.size(); j++)
//          if (shape->skins[j])
//             numSkins++;

//      Con::printf(" aaa Shape: %s (%d meshes, %d skins)", match.matchList[i], numMeshes, numSkins);
//       Con::printf(" aaa   Meshes");
//       for (j = 0; j < shape->meshes.size(); j++)
//       {
//          if (shape->meshes[j])
//             Con::printf(" aaa     %d -> nf: %d, nmf: %d, nvpf: %d (%d, %d, %d, %d, %d)",
//                         shape->meshes[j]->meshType & TSMesh::TypeMask,
//                         shape->meshes[j]->numFrames,
//                         shape->meshes[j]->numMatFrames,
//                         shape->meshes[j]->vertsPerFrame,
//                         shape->meshes[j]->verts.size(),
//                         shape->meshes[j]->norms.size(),
//                         shape->meshes[j]->tverts.size(),
//                         shape->meshes[j]->primitives.size(),
//                         shape->meshes[j]->indices.size());
//       }
//       Con::printf(" aaa   Skins");
//       for (j = 0; j < shape->skins.size(); j++)
//       {
//          if (shape->skins[j])
//             Con::printf(" aaa     %d -> nf: %d, nmf: %d, nvpf: %d (%d, %d, %d, %d, %d)",
//                         shape->skins[j]->meshType & TSMesh::TypeMask,
//                         shape->skins[j]->numFrames,
//                         shape->skins[j]->numMatFrames,
//                         shape->skins[j]->vertsPerFrame,
//                         shape->skins[j]->verts.size(),
//                         shape->skins[j]->norms.size(),
//                         shape->skins[j]->tverts.size(),
//                         shape->skins[j]->primitives.size(),
//                         shape->skins[j]->indices.size());
//       }
//    }
// }
#endif

bool GameProcessCameraQuery(CameraQuery *query)
{
   GameConnection* connection = GameConnection::getConnectionToServer();

   if (connection && connection->getControlCameraTransform(0.032f, &query->cameraMatrix))
   {
      query->object = dynamic_cast<ShapeBase*>(connection->getControlObject());
      query->nearPlane = gClientSceneGraph->getNearClip();

      // Scale the normal visible distance by the performance 
      // tuning scale which we never let over 1.
      sVisDistanceScale = mClampF( sVisDistanceScale, 0.01f, 1.0f );
      query->farPlane = gClientSceneGraph->getVisibleDistance() * sVisDistanceScale;

      F32 cameraFov;
      if(!connection->getControlCameraFov(&cameraFov))
         return false;

      query->fov = mDegToRad(cameraFov);
      return true;
   }
   return false;
}

void GameRenderWorld()
{
   PROFILE_START(GameRenderWorld);
   FrameAllocator::setWaterMark(0);

   gClientSceneGraph->renderScene( SPT_Diffuse );

   // renderScene leaves some states dirty, which causes problems if GameTSCtrl is the last Gui object rendered
   GFX->updateStates();

   AssertFatal(FrameAllocator::getWaterMark() == 0,
      "Error, someone didn't reset the water mark on the frame allocator!");
   FrameAllocator::setWaterMark(0);
   PROFILE_END();
}

// HH: Added for Tribes 2 compatibility.
// Retail's GameRenderFilters (0x005bbd80). Each filter is a colour over the
// whole view at its own alpha, stacked from the bottom up: whiteout, damage
// flash, blackout, then the control object's invincible pulse. Retail folds
// the stack into one premultiplied quad whose alpha is how much of the view
// still shows through, and draws nothing while that is 99% or more. It puts a
// fifth filter on top, a tint while the camera is in water, which is left to
// the water's own underwater drawing here.
void GameRenderFilters(const CameraQuery &camq)
{
   GameConnection *connection = GameConnection::getConnectionToServer();
   ShapeBase *shape = dynamic_cast<ShapeBase*>(camq.object);

   struct Filter { F32 red, green, blue, alpha; };
   Filter filters[] =
   {
      { 1.0f, 1.0f, 1.0f, connection ? connection->getWhiteOut() : 0.0f },
      { 1.0f, 0.0f, 0.0f, connection ? getMin(connection->getDamageFlash(), 0.76f) : 0.0f },
      { 0.0f, 0.0f, 0.0f, connection ? connection->getBlackOut() : 0.0f },
      { 0.0f, 0.0f, 1.0f, shape ? shape->getInvincibleEffect() : 0.0f },
   };

   F32 red = 0.0f, green = 0.0f, blue = 0.0f, through = 1.0f;
   for (U32 i = 0; i < sizeof(filters) / sizeof(filters[0]); i++)
   {
      const Filter &f = filters[i];
      const F32 alpha = mClampF(f.alpha, 0.0f, 1.0f);
      red   = red   * (1.0f - alpha) + f.red   * alpha;
      green = green * (1.0f - alpha) + f.green * alpha;
      blue  = blue  * (1.0f - alpha) + f.blue  * alpha;
      through *= 1.0f - alpha;
   }

   if (through >= 0.99f)
      return;

   GFXStateBlockDesc desc;
   desc.setBlend(true, GFXBlendOne, GFXBlendSrcAlpha);
   desc.setCullMode(GFXCullNone);
   desc.setZReadWrite(false);

   GFXTransformSaver saver;
   GFX->setProjectionMatrix(MatrixF::Identity);
   GFX->setViewMatrix(MatrixF::Identity);
   GFX->setWorldMatrix(MatrixF::Identity);

   GFX->setStateBlock(GFX->createStateBlock(desc));
   GFX->setupGenericShaders(GFXDevice::GSColor);

   PrimBuild::color4f(red, green, blue, through);
   PrimBuild::begin(GFXTriangleFan, 4);
   PrimBuild::vertex3f(-1.0f, -1.0f, 0.0f);
   PrimBuild::vertex3f( 1.0f, -1.0f, 0.0f);
   PrimBuild::vertex3f( 1.0f,  1.0f, 0.0f);
   PrimBuild::vertex3f(-1.0f,  1.0f, 0.0f);
   PrimBuild::end(false);
}

static void Process3D()
{
   MATMGR->updateTime();
   
   // Update the SFX world, if there is one.
   
   if( gSFX3DWorld )
      gSFX3DWorld->update();
}

static void RegisterGameFunctions()
{
   Con::addVariable( "$pref::Camera::distanceScale", TypeF32, &sVisDistanceScale, 
      "A scale to apply to the normal visible distance, typically used for tuning performance.\n"
	   "@ingroup Game");
   Con::addVariable( "$cameraFov", TypeF32, &sConsoleCameraFov,
      "The camera's Field of View.\n\n"
	   "@ingroup Game" );
   // HH: Added for Tribes 2 compatibility.
   // Tribes 2 registers it beside $cameraFov (0x005bba73) and the options
   // dialog's "HI-RES SHIELD EFFECTS" toggle sets it.
   Con::addVariable( "$pref::useOldShieldEffect", TypeBool, &ShieldImpactT2::smUseOldShieldEffect,
      "Draw a shield's flash over the shape it covers instead of as a bubble.\n\n"
	   "@ingroup Game" );

   // HH: Added for Tribes 2 compatibility.
   // Tribes 2 registers it beside $pref::use512PlayerSkins (0x005f26a7).
   Con::addVariable( "$pref::usePrefSkins", TypeBool, &T2Targets::smUsePrefSkins,
      "Show a player in the skin they chose rather than in their team's.\n\n"
	   "@ingroup Game" );

   // HH: Added for Tribes 2 compatibility.
   Con::addVariable( "$pref::use512PlayerSkins", TypeBool,
      &T2Targets::smUse512PlayerSkins,
      "Take the larger artwork of a player's own skin where the game has "
      "one.\n\n@ingroup Game" );

   // Stuff game types into the console
   Con::setIntVariable("$TypeMasks::StaticObjectType",         StaticObjectType);
   Con::setIntVariable("$TypeMasks::EnvironmentObjectType",    EnvironmentObjectType);
   Con::setIntVariable("$TypeMasks::TerrainObjectType",        TerrainObjectType);
   Con::setIntVariable("$TypeMasks::InteriorObjectType",       InteriorObjectType);
   Con::setIntVariable("$TypeMasks::WaterObjectType",          WaterObjectType);
   Con::setIntVariable("$TypeMasks::TriggerObjectType",        TriggerObjectType);
   Con::setIntVariable("$TypeMasks::MarkerObjectType",         MarkerObjectType);
   Con::setIntVariable("$TypeMasks::GameBaseObjectType",       GameBaseObjectType);
   Con::setIntVariable("$TypeMasks::ShapeBaseObjectType",      ShapeBaseObjectType);
   Con::setIntVariable("$TypeMasks::CameraObjectType",         CameraObjectType);
   // HH: Modified for Tribes 2 compatibility. The scripts mean Tribes 2's
   // StaticShapes alone: with Torque's, a search for them at a deploy point
   // found the ground it sat on.
   Con::setIntVariable("$TypeMasks::StaticShapeObjectType",    T2StaticShapeObjectType);
   Con::setIntVariable("$TypeMasks::DynamicShapeObjectType",   DynamicShapeObjectType);
   Con::setIntVariable("$TypeMasks::PlayerObjectType",         PlayerObjectType);
   Con::setIntVariable("$TypeMasks::ItemObjectType",           ItemObjectType);
   Con::setIntVariable("$TypeMasks::VehicleObjectType",        VehicleObjectType);
   Con::setIntVariable("$TypeMasks::VehicleBlockerObjectType", VehicleBlockerObjectType);
   Con::setIntVariable("$TypeMasks::ProjectileObjectType",     ProjectileObjectType);
   Con::setIntVariable("$TypeMasks::ExplosionObjectType",      ExplosionObjectType);
   Con::setIntVariable("$TypeMasks::CorpseObjectType",         CorpseObjectType);
   Con::setIntVariable("$TypeMasks::DebrisObjectType",         DebrisObjectType);
   Con::setIntVariable("$TypeMasks::PhysicalZoneObjectType",   PhysicalZoneObjectType);
   Con::setIntVariable("$TypeMasks::ForceFieldObjectType",     ForceFieldObjectType); // HH: Added for Tribes 2 compatibility.
   Con::setIntVariable("$TypeMasks::TurretObjectType",         TurretObjectType); // HH: Added for Tribes 2 compatibility.
   // HH: Added for Tribes 2 compatibility.
   Con::setIntVariable("$TypeMasks::SensorObjectType",         SensorObjectType);
   Con::setIntVariable("$TypeMasks::StationObjectType",        StationObjectType);
   Con::setIntVariable("$TypeMasks::GeneratorObjectType",      GeneratorObjectType);
   Con::setIntVariable("$TypeMasks::DamagableItemObjectType",  DamagableItemObjectType);
   Con::setIntVariable("$TypeMasks::LightObjectType",          LightObjectType);

   Con::addVariable("Ease::InOut", TypeS32, &gEaseInOut, 
      "InOut ease for curve movement.\n"
	   "@ingroup Game");
   Con::addVariable("Ease::In", TypeS32, &gEaseIn, 
      "In ease for curve movement.\n"
	   "@ingroup Game");
   Con::addVariable("Ease::Out", TypeS32, &gEaseOut, 
      "Out ease for curve movement.\n"
	   "@ingroup Game");

   Con::addVariable("Ease::Linear", TypeS32, &gEaseLinear, 
      "Linear ease for curve movement.\n"
	   "@ingroup Game");
   Con::addVariable("Ease::Quadratic", TypeS32, &gEaseQuadratic, 
      "Quadratic ease for curve movement.\n"
	   "@ingroup Game");
   Con::addVariable("Ease::Cubic", TypeS32, &gEaseCubic, 
      "Cubic ease for curve movement.\n"
	   "@ingroup Game");
   Con::addVariable("Ease::Quartic", TypeS32, &gEaseQuartic, 
      "Quartic ease for curve movement.\n"
	   "@ingroup Game");
   Con::addVariable("Ease::Quintic", TypeS32, &gEaseQuintic, 
      "Quintic ease for curve movement.\n"
	   "@ingroup Game");
   Con::addVariable("Ease::Sinusoidal", TypeS32, &gEaseSinusoidal, 
      "Sinusoidal ease for curve movement.\n"
	   "@ingroup Game");
   Con::addVariable("Ease::Exponential", TypeS32, &gEaseExponential, 
      "Exponential ease for curve movement.\n"
	   "@ingroup Game");
   Con::addVariable("Ease::Circular", TypeS32, &gEaseCircular, 
      "Circular ease for curve movement.\n"
	   "@ingroup Game");
   Con::addVariable("Ease::Elastic", TypeS32, &gEaseElastic, 
      "Elastic ease for curve movement.\n"
	   "@ingroup Game");
   Con::addVariable("Ease::Back", TypeS32, &gEaseBack, 
      "Backwards ease for curve movement.\n"
	   "@ingroup Game");
   Con::addVariable("Ease::Bounce", TypeS32, &gEaseBounce, 
      "Bounce ease for curve movement.\n"
	   "@ingroup Game");
}
