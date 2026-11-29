#include "platform/platform.h"
#include "gui/controls/guiLoginPasswordCtrl.h"

#include "console/console.h"
#include "console/consoleTypes.h"
#include "console/engineAPI.h"

IMPLEMENT_CONOBJECT(GuiLoginPasswordCtrl);

GuiLoginPasswordCtrl::GuiLoginPasswordCtrl()
{
   // masked unless the screen asks otherwise
   mPasswordText = true;
}

void GuiLoginPasswordCtrl::savePassword()
{
   Con::warnf(ConsoleLogEntry::General,
      "GuiLoginPasswordCtrl::savePassword: passwords are not stored on this machine.");
}

DefineEngineMethod( GuiLoginPasswordCtrl, savePassword, void, (),,
   "Asks to remember the password. Passwords are not written to disk, so this only warns." )
{
   object->savePassword();
}
