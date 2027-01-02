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

#ifndef _GAMECONNECTION_H_
#define _GAMECONNECTION_H_

#ifndef _SIMBASE_H_
#include "console/simBase.h"
#endif
#ifndef _GAMEBASE_H_
#include "T3D/gameBase/gameBase.h"
#endif
#ifndef _NETCONNECTION_H_
#include "sim/netConnection.h"
#endif
#ifndef _MOVEMANAGER_H_
#include "T3D/gameBase/moveManager.h"
#endif
#ifndef _BITVECTOR_H_
#include "core/bitVector.h"
#endif

enum GameConnectionConstants
{
   MaxClients = 126,
   DataBlockQueueCount = 16
};

class SFXProfile;
class MatrixF;
class MatrixF;
class Point3F;
class MoveManager;
class MoveList;
struct Move;
struct AuthInfo;
class ColorI;

#define GameString TORQUE_APP_NAME

const F32 MinCameraFov              = 1.f;      ///< min camera FOV
const F32 MaxCameraFov              = 179.f;    ///< max camera FOV

class GameConnection : public NetConnection
{
private:
   typedef NetConnection Parent;

   SimObjectPtr<GameBase> mControlObject;
   SimObjectPtr<GameBase> mCameraObject;
   U32 mDataBlockSequence;
   char mDisconnectReason[256];

   U32  mMissionCRC;             // crc of the current mission file from the server

private:
   U32 mLastControlRequestTime;
   U32 mDemoTickCount;     ///< HH: Added for Tribes 2 compatibility.
   S32 mDataBlockModifiedKey;
   S32 mMaxDataBlockModifiedKey;

   /// @name Client side first/third person
   /// @{

   bool  mUpdateCameraFov; ///< Set to notify server of camera FOV change.
   F32   mCameraFov;       ///< Current camera fov (in degrees).
   F32   mCameraPos;       ///< Current camera pos (0-1).
   F32   mCameraSpeed;     ///< Camera in/out speed.
   /// @}

public:

   /// @name Protocol Versions
   ///
   /// Protocol versions are used to indicated changes in network traffic.
   /// These could be changes in how any object transmits or processes
   /// network information. You can specify backwards compatibility by
   /// specifying a MinRequireProtocolVersion.  If the client
   /// protocol is >= this min value, the connection is accepted.
   ///
   /// Torque (V12) SDK 1.0 uses protocol  =  1
   ///
   /// Torque SDK 1.1 uses protocol = 2
   /// Torque SDK 1.4 uses protocol = 12
   /// @{
   static const U32 CurrentProtocolVersion;
   static const U32 MinRequiredProtocolVersion;
   /// @}

   /// Configuration
   enum Constants {
      BlockTypeMove = NetConnectionBlockTypeCount,
      // HH: Added for Tribes 2 compatibility.
      // Written once per received packet: the first-person flag and the camera
      // field of view (0x005fb263).
      BlockTypeCameraFov,
      GameConnectionBlockTypeCount,
      MaxConnectArgs = 16,
      DataBlocksDone = NumConnectionMessages,
      DataBlocksDownloadDone,

      // HH: Added for Tribes 2 compatibility.
      ObserverModeBits = 2,       ///< How Tribes 2 sizes its observer mode.
      ObserverFollowsObject = 1,  ///< A ghost follows, named right after.
      ObserverFacesDirection = 2, ///< A direction follows instead.
      TargetWordBits = 4,         ///< Which word of client targets went dirty.
      TargetWords = 1 << TargetWordBits, ///< 32 targets a word, 9-bit ids.
   };
   static_assert( DataBlocksDownloadDone < NetConnection::SendNextDownloadRequest,
                  "GameConnection's messages must stay below the download pair" );

   /// Set connection arguments; these are passed to the server when we connect.
   void setConnectArgs(U32 argc, const char **argv);

   /// Set the server password to use when we join.
   void setJoinPassword(const char *password);

   /// @name Event Handling
   /// @{

   virtual void onTimedOut();
   virtual void onConnectTimedOut();
   virtual void onDisconnect(const char *reason);
   virtual void onConnectionRejected(const char *reason);
   virtual void onConnectionChallengeRejected(const char *reason);   // HH: Added for Tribes 2 compatibility.
   virtual void onConnectionEstablished(bool isInitiator);
   virtual void handleStartupError(const char *errorString);
   /// @}

   /// @name Packet I/O
   /// @{

   virtual void writeConnectChallengeRequest(BitStream *stream);
   virtual void writeConnectRequest(BitStream *stream);
   virtual bool readConnectRequest(BitStream *stream, const char **errorString);
   virtual void writeConnectAccept(BitStream *stream);
   virtual bool readConnectAccept(BitStream *stream, const char **errorString);
   /// @}

   bool canRemoteCreate();

private:
   /// @name Connection State
   /// This data is set with setConnectArgs() and setJoinPassword(), and
   /// sent across the wire when we connect.
   /// @{

   U32      mConnectArgc;
   char *mConnectArgv[MaxConnectArgs];
   char *mJoinPassword;
   /// @}

protected:
   struct GamePacketNotify : public NetConnection::PacketNotify
   {
      S32 cameraFov;
      /// The sensed flips each word of targets carried in this packet, so a
      /// packet that is dropped can take them back (see packetDropped).
      U32 sensedFlips[TargetWords];
      GamePacketNotify();
   };
   PacketNotify *allocNotify();

   bool mControlForceMismatch;

   // HH: Added for Tribes 2 compatibility. The hash of the control object the
   // client sent in its last packet (retail's +0x8408, stored at 0x005fc3dd),
   // and the test writePacket makes against it.
   U32  mClientControlChecksum;
   bool controlBodyNeeded();

   Vector<SimDataBlock *> mDataBlockLoadList;

public:

   MoveList *mMoveList;

protected:
   bool        mAIControlled;
   AuthInfo *  mAuthInfo;

   static S32  mLagThresholdMS;
   S32         mLastPacketTime;
   bool        mLagging;

   // HH: Added for Tribes 2 compatibility.
   // The sensor group a server's scripts put this client in; 0 until they
   // do (0x5fa5eb).
   S32         mSensorGroup = 0;
   /// Whether a vehicle this client buys teleports it into the pilot's
   /// seat; on until its scripts say otherwise (0x5fa68c).
   bool        mVehicleTeleportEnabled = true;
   /// The sensed state of each target as this client has it, from the flips
   /// sent so far. Writing a packet sends only what differs from it.
   U32         mSensedSent[TargetWords] = {};
   bool        mReceivedDataBlocks = false;
   /// Whether the commander map is open on this client, which scopes every
   /// object its team knows of.
   bool        mScopingCommanderMap = false;
   /// What this client's next order is about: a target, or -1, and a place
   /// (0x5fa0c0).
   S32         mServerTarget = -1;
   Point3F     mServerTargetPos = Point3F(0.0f, 0.0f, 0.0f);

   /// @name Flashing
   ////
   /// Note, these variables are not networked, they are for the local connection only.
   /// @{
   F32 mDamageFlash;
   F32 mWhiteOut;

   // HH: Added for Tribes 2 compatibility.
   // What a Tribes 2 server sends between the damage flash and the control
   // object: what has a lock on this client, and what this client's own
   // missile launcher is working on.
   bool     mSensorPing;
   bool     mSensorJammed;
   bool     mIndicator[2];       ///< something holds a lock on us, and a
                                 ///  missile is homing on us (0x005fcd96)
   U32      mObserverMode;       ///< nothing, an object, or a second point
   bool     mObserverPosValid;   ///< a point came with it
   Point3F  mObserverPos;
   Point3F  mObserverRot;        ///< the second point, not an angle
   SimObjectPtr<GameBase> mObserverObject;

   /// Whether each of the four tones is playing, so each one is turned on
   /// and off once (0x007a1a58 and the three after it).
   bool     mLockWarning;
   bool     mHomeWarning;
   bool     mTargetLocked;
   bool     mTrackingTarget;

   F32   mBlackOut;
   S32   mBlackOutTimeMS;
   S32   mBlackOutStartTimeMS;
   bool  mFadeToBlack;

   /// @}

   /// @name Packet I/O
   /// @{

   void readPacket      (BitStream *bstream);
   void writePacket     (BitStream *bstream, PacketNotify *note);
   /// The words of targets whose sensed state changed for this group, as the
   /// flips the client toggles.
   void writeSensedTargets(BitStream *bstream, GamePacketNotify *gnote);
   /// The 32 targets of one word that this connection's sensor group senses.
   U32  sensedTargets(S32 word) const;
   void packetReceived  (PacketNotify *note);
   void packetDropped   (PacketNotify *note);
   void connectionError (const char *errorString);

   void writeDemoStartBlock   (ResizeBitStream *stream);
   bool readDemoStartBlock    (BitStream *stream);
   void handleRecordedBlock   (U32 type, U32 size, void *data);
   /// @}
   void ghostWriteExtra(NetObject *,BitStream *);
   void ghostReadExtra(NetObject *,BitStream *, bool newGhost);
   void ghostPreRead(NetObject *, bool newGhost);
   
   virtual void onEndGhosting();

public:

   DECLARE_CONOBJECT(GameConnection);
   void handleConnectionMessage(U32 message, U32 sequence, U32 ghostCount);
   void preloadDataBlock(SimDataBlock *block);
   void fileDownloadSegmentComplete();
   void preloadNextDataBlock(bool hadNew);
   
   static void consoleInit();

   void setDisconnectReason(const char *reason);
   GameConnection();
   ~GameConnection();

   bool onAdd();
   void onRemove();

   static GameConnection *getConnectionToServer() 
   { 
      return dynamic_cast<GameConnection*>((NetConnection *) mServerConnection); 
   }
   
   static GameConnection *getLocalClientConnection() 
   { 
      return dynamic_cast<GameConnection*>((NetConnection *) mLocalClientConnection); 
   }

   // HH: Added for Tribes 2 compatibility.
   S32  getSensorGroup() const   { return mSensorGroup; }
   void setSensorGroup(S32 group) { mSensorGroup = group; }
   bool isVehicleTeleportEnabled() const      { return mVehicleTeleportEnabled; }
   void setVehicleTeleportEnabled(bool enabled) { mVehicleTeleportEnabled = enabled; }
   /// Set by the scripts once the client has its datablocks. Targets go to a
   /// connection only after that (retail's flag at +0x836c).
   bool getReceivedDataBlocks() const { return mReceivedDataBlocks; }
   void setReceivedDataBlocks(bool on) { mReceivedDataBlocks = on; }
   /// The server's side of conn.setSensorGroup: the colours the group sees
   /// go first, then the group itself. Only the server sends these.
   void assignSensorGroup(S32 group);
   /// Sends the colours one viewer group sees, for the targets in mask.
   void sendSensorGroupColours(U32 group, U32 mask, const ColorI *colours);
   /// Sends what a target is called and how it sounds: the fields of
   /// TargetManagerT2::InfoField, from the server's record of the target.
   void sendTargetInfo(S32 target, U32 fields);
   /// Tells this connection a target is gone, or that it should forget all.
   void sendTargetFree(S32 target);
   /// Plays a line of a target's voice pack at a position, on this connection.
   void sendTargetAudio(S32 target, const NetStringHandle &file,
                        SimObjectId description, const Point3F &position,
                        bool update);
   void sendResetTargets(bool tasksOnly);
   bool isScopingCommanderMap() const    { return mScopingCommanderMap; }
   void setScopingCommanderMap(bool on) { mScopingCommanderMap = on; }
   S32  getServerTarget() const           { return mServerTarget; }
   const Point3F &getServerTargetPos() const { return mServerTargetPos; }
   void setServerTarget(S32 target, const Point3F &pos)
   {
      mServerTarget = target;
      mServerTargetPos = pos;
   }

   /// @name Control object
   /// @{

   ///
   void setControlObject(GameBase *);
   GameBase* getControlObject() {  return  mControlObject; }
   const GameBase* getControlObject() const {  return  mControlObject; }
   
   void setCameraObject(GameBase *);
   GameBase* getCameraObject();

   // HH: Added for Tribes 2 compatibility.
   // What the server says this client's missile launcher is working on, for
   // HudNavDisplay to mark.  The mode says which of the three is meant.
   U32 getObserverMode() const { return mObserverMode; }
   bool hasObserverPos() const { return mObserverPosValid; }
   const Point3F& getObserverPos() const { return mObserverPos; }
   const Point3F& getObserverPoint() const { return mObserverRot; }
   GameBase* getObserverObject() const { return mObserverObject; }

   /// Turn the two tones a shooter hears on and off (0x005fccc0).
   void updateTargetTones();

   /// And the two a target hears (0x005fcd90).
   void updateWarningTones();


   bool getControlCameraTransform(F32 dt,MatrixF* mat);
   bool getControlCameraVelocity(Point3F *vel);

   bool getControlCameraDefaultFov(F32 *fov);
   bool getControlCameraFov(F32 *fov);
   bool setControlCameraFov(F32 fov);
   bool isValidControlCameraFov(F32 fov);
   
   // Used by editor
   bool isControlObjectRotDampedCamera();

   /// @}

   void detectLag();

   /// @name Datablock management
   /// @{

   S32  getDataBlockModifiedKey     ()  { return mDataBlockModifiedKey; }
   void setDataBlockModifiedKey     (S32 key)  { mDataBlockModifiedKey = key; }
   S32  getMaxDataBlockModifiedKey  ()  { return mMaxDataBlockModifiedKey; }
   void setMaxDataBlockModifiedKey  (S32 key)  { mMaxDataBlockModifiedKey = key; }

   /// Return the datablock sequence number that this game connection is on.
   /// The datablock sequence number is synchronized to the mission sequence number
   /// on each datablock transmission.
   U32 getDataBlockSequence() { return mDataBlockSequence; }
   
   /// Set the datablock sequence number.
   void setDataBlockSequence(U32 seq) { mDataBlockSequence = seq; }

   /// End the datablock transfer the way Tribes 2 does. A remote client is sent
   /// the checksum challenge, and dataBlocksDone waits for its answer; a local
   /// connection has nothing to checksum, so dataBlocksDone runs at once.
   void sendDataBlocksChallenge(U32 sequence);

   /// Run dataBlocksDone. Called when the client answers the checksum challenge.
   void finishDataBlocks(U32 sequence) { dataBlocksDone_callback(sequence); }

   /// @}

   /// @name Fade control
   /// @{

   F32 getDamageFlash() const { return mDamageFlash; }
   F32 getWhiteOut() const { return mWhiteOut; }

   void setBlackOut(bool fadeToBlack, S32 timeMS);
   F32  getBlackOut();
   /// @}

   /// @name Authentication
   ///
   /// This is remnant code from Tribes 2.
   /// @{

   void            setAuthInfo(const AuthInfo *info);
   const AuthInfo *getAuthInfo();
   /// @}

   /// @name Sound
   /// @{

   void play2D(SFXProfile *profile);
   void play3D(SFXProfile *profile, const MatrixF *transform);
   /// @}

   /// @name Misc.
   /// @{

   bool isFirstPerson() const  { return mCameraPos == 0; }
   bool isAIControlled() { return mAIControlled; }

   void doneScopingScene();
   void demoPlaybackComplete();

   // HH: Added for Tribes 2 compatibility.
   /// A BlockTypeCameraFov record as retail lays it out: eight bytes, the
   /// three after the flag being padding.
   struct CameraFovBlock
   {
      U8 firstPerson;
      U8 pad[3];
      F32 cameraFov;
   };

   // HH: Added for Tribes 2 compatibility.
   /// How far playback has got, in ms: the moves played at 32 ms each, which
   /// is what retail reports (0x00588390).
   U32 getDemoCurrentTime() const { return mDemoTickCount << 5; }

   void setMissionCRC(U32 crc)           { mMissionCRC = crc; }
   U32  getMissionCRC()           { return(mMissionCRC); }
   /// @}

   static Signal<void(F32)> smFovUpdate;
   static Signal<void()> smPlayingDemo;

protected:
   DECLARE_CALLBACK( void, onConnectionTimedOut, () );
   DECLARE_CALLBACK( void, onConnectionAccepted, () );
   DECLARE_CALLBACK( void, onConnectRequestTimedOut, () );
   DECLARE_CALLBACK( void, onConnectionDropped, (const char* reason) );
   DECLARE_CALLBACK( void, onConnectRequestRejected, (const char* reason) );
   DECLARE_CALLBACK( void, onConnectionError, (const char* errorString) );
   DECLARE_CALLBACK( void, onDrop, (const char* disconnectReason) );
   DECLARE_CALLBACK( void, initialControlSet, () );
   DECLARE_CALLBACK( void, sensorPing, (bool state) );
   DECLARE_CALLBACK( void, sensorJammed, (bool state) );
   DECLARE_CALLBACK( void, onControlObjectChange, () );
   DECLARE_CALLBACK( void, setLagIcon, (bool state) );
   DECLARE_CALLBACK( void, dataBlocksDone, (U32 sequence) );
   DECLARE_CALLBACK( void, onFlash, (bool state) );

   // HH: Added for Tribes 2 compatibility.
   // The four tones a missile lock plays.  Their state is a string because
   // the scripts that take them compare it against "true".
   DECLARE_CALLBACK( void, onTargetLocked, (const char *state) );
   DECLARE_CALLBACK( void, onTrackingTarget, (const char *state) );
   DECLARE_CALLBACK( void, onLockWarning, (const char *state) );
   DECLARE_CALLBACK( void, onHomeWarning, (const char *state) );
};

#endif
