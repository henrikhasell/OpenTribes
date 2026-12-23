// The password box on the TribesNext login screen. It is a text edit control
// that masks what is typed; the login scripts ask for this with password = "1".
#ifndef _GUILOGINPASSWORDCTRL_H_
#define _GUILOGINPASSWORDCTRL_H_

#ifdef TRIBESNEXT

#ifndef _SHELLTEXTEDITCTRL_H_
#include "gui/shell/shellTextEditCtrl.h"
#endif

// Shell-styled, like the account box beside it, so the frame and focus glow match.
class GuiLoginPasswordCtrl : public ShellTextEditCtrl
{
   typedef ShellTextEditCtrl Parent;

public:
   GuiLoginPasswordCtrl();

   DECLARE_CONOBJECT(GuiLoginPasswordCtrl);
   DECLARE_CATEGORY("Gui Text");
   DECLARE_DESCRIPTION("A password entry box for the login screen.");

   /// Fills the box with the remembered password when the screen opens and
   /// $pref::RememberPassword is set.
   bool onWake();

   /// Stores the password in the box, so onWake can fill it in next time. The
   /// store is the retail client's registry value on Windows, and a file under
   /// the user's data directory on Linux (see guiLoginPasswordCtrl.cpp).
   void savePassword();
};

#endif // TRIBESNEXT

#endif // _GUILOGINPASSWORDCTRL_H_
