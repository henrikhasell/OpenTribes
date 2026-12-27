// HH: Added for Tribes 2 compatibility.

#ifndef _AUDIOT2_H_
#define _AUDIOT2_H_

#ifndef _SFXPROFILE_H_
#include "sfx/sfxProfile.h"
#endif
#ifndef _SFXDESCRIPTION_H_
#include "sfx/sfxDescription.h"
#endif

class SFXSource;


/// Tribes 2's mixer channels.
///
/// Retail exposes these to script as `$GuiAudioType` and its siblings, and an
/// AudioDescription carries one over the wire, so the numbering is retail's
/// and not ours: its own console answers 0, 1, 2, 3, 4, 5 for default, chat,
/// gui, effect, voice and music.  Radio is ours; nothing on the wire uses it.
namespace AudioChannels
{
   enum Channel
   {
      Default = 0,
      Chat    = 1,
      Gui     = 2,
      Effect  = 3,
      Voice   = 4,
      Music   = 5,
      Radio   = 6,

      Count
   };

   /// Build the channel groups and publish the `$*AudioType` globals.
   ///
   /// Safe to call more than once; the second call does nothing.
   void create();

   /// The group every sound on \a channel plays under, or NULL before
   /// create().
   SFXSource* group( S32 channel );

   /// The group the channel groups themselves play under, which carries the
   /// master volume.
   SFXSource* master();
}


/// How Tribes 2 describes a sound: its volume, whether it loops and whether it
/// is placed in the world.
///
/// Those three are Torque 3D's own fields under the same names, so there is
/// nothing to map.  Tribes 2 also gives a `type`, its mixer channel, which
/// Torque 3D models as a source group.
class AudioDescription : public SFXDescription
{
   typedef SFXDescription Parent;

public:

   virtual bool onAdd();

   /// Take what the last datablock body read into this description.
   void readT2Fields();

   bool unpackData( BitStream *stream, U32 classId ) override;
   void publishT2Data() override;

   DECLARE_CONOBJECT( AudioDescription );
};


/// A sound, as Tribes 2 names one: a file, a description and whether to load
/// it up front.
///
/// All three are Torque 3D's own fields under the same names.  Tribes 2 also
/// gives an `effect`, an EffectProfile, which is left as a dynamic field.
class AudioProfile : public SFXProfile
{
   typedef SFXProfile Parent;

public:

   bool onAdd() override;
   bool preload( bool server, String &errorStr ) override;

   /// Settle the distances of the EffectProfile this profile names, as
   /// retail's onAdd and preload do.
   void settleEffect();

   /// Take what the last datablock body read into this profile.
   void readT2Fields();

   bool unpackData( BitStream *stream, U32 classId ) override;
   void publishT2Data() override;

   DECLARE_CONOBJECT( AudioProfile );
};


#endif // _AUDIOT2_H_
