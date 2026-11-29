// The password box on the TribesNext login screen. It is a text edit control
// that masks what is typed; the login scripts ask for this with password = "1".
#ifndef _GUILOGINPASSWORDCTRL_H_
#define _GUILOGINPASSWORDCTRL_H_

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

   /// The login screen asks to remember the password. Passwords are not written
   /// to disk, so this only warns.
   void savePassword();
};

#endif // _GUILOGINPASSWORDCTRL_H_
