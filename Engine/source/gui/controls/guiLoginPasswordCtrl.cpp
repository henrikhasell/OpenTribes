#ifdef TRIBESNEXT

#include "platform/platform.h"
#include "gui/controls/guiLoginPasswordCtrl.h"
#include "gui/controls/guiTextCtrl.h"
#include "gui/controls/loginPasswordCodec.h"

#include "console/console.h"
#include "console/consoleTypes.h"
#include "console/engineAPI.h"

#include <random>
#include <string>

#if defined(TORQUE_OS_WIN32)
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

IMPLEMENT_CONOBJECT(GuiLoginPasswordCtrl);

namespace
{
   // The retail client's registry value. The client is a 32-bit program, so on
   // 64-bit Windows it writes under Wow6432Node. The Windows code below asks for
   // that 32-bit view with KEY_WOW64_32KEY, so a 64-bit build finds the same value.
   const char kRegistryKey[] = "SOFTWARE\\Microsoft\\Windows\\CurrentVersion";
   const char kRegistryValue[] = "_mMaskFileKey";

   unsigned char randomByte()
   {
      static std::mt19937 generator{ std::random_device{}() };
      return (unsigned char)(generator() & 0xff);
   }

#if defined(TORQUE_OS_WIN32)
#if !defined(KEY_WOW64_32KEY)
#define KEY_WOW64_32KEY 0x0200
#endif

   bool readBlob(LoginPasswordCodec::Blob &blob)
   {
      HKEY key;
      if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, kRegistryKey, 0, KEY_QUERY_VALUE | KEY_WOW64_32KEY, &key) != ERROR_SUCCESS)
         return false;

      DWORD type = 0;
      DWORD size = (DWORD)blob.size();
      LONG result = RegQueryValueExA(key, kRegistryValue, NULL, &type, blob.data(), &size);
      RegCloseKey(key);
      return result == ERROR_SUCCESS && type == REG_BINARY && size == blob.size();
   }

   bool writeBlob(const LoginPasswordCodec::Blob &blob)
   {
      HKEY key;
      if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, kRegistryKey, 0, KEY_SET_VALUE | KEY_WOW64_32KEY, &key) != ERROR_SUCCESS)
         return false;

      LONG result = RegSetValueExA(key, kRegistryValue, 0, REG_BINARY, blob.data(), (DWORD)blob.size());
      RegCloseKey(key);
      return result == ERROR_SUCCESS;
   }
#else
   // Linux has no registry, so the blob lives in a file of its own under the
   // user's data directory ($XDG_DATA_HOME, or ~/.local/share), readable by the
   // user only. The game folder is not used, so a reinstall does not lose it.
   std::string blobPath()
   {
      std::string dir = std::string(Platform::getUserDataDirectory()) + "/OpenTribes";
      mkdir(dir.c_str(), 0700); // harmless if it exists already
      return dir + "/login-password.bin";
   }

   bool readBlob(LoginPasswordCodec::Blob &blob)
   {
      int fd = open(blobPath().c_str(), O_RDONLY);
      if (fd < 0)
         return false;

      ssize_t count = read(fd, blob.data(), blob.size());
      close(fd);
      return count == (ssize_t)blob.size();
   }

   bool writeBlob(const LoginPasswordCodec::Blob &blob)
   {
      int fd = open(blobPath().c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
      if (fd < 0)
         return false;

      ssize_t count = write(fd, blob.data(), blob.size());
      close(fd);
      return count == (ssize_t)blob.size();
   }
#endif

   bool readStoredPassword(std::string &password)
   {
      LoginPasswordCodec::Blob blob;
      return readBlob(blob) && LoginPasswordCodec::decode(blob, password);
   }
}

GuiLoginPasswordCtrl::GuiLoginPasswordCtrl()
{
   // masked unless the screen asks otherwise
   mPasswordText = true;
}

bool GuiLoginPasswordCtrl::onWake()
{
   if (!Parent::onWake())
      return false;

   // The retail client fills the box with the remembered password when the screen
   // opens, if the player asked it to remember. This control hides getText and
   // setText overloads, so the GuiTextCtrl methods are called through a cast.
   std::string password;
   if (Con::getBoolVariable("$pref::RememberPassword", false) && readStoredPassword(password))
      static_cast<GuiTextCtrl*>(this)->setText(password.c_str());
   return true;
}

void GuiLoginPasswordCtrl::savePassword()
{
   const char *text = static_cast<GuiTextCtrl*>(this)->getText();
   LoginPasswordCodec::Blob blob;
   if (!LoginPasswordCodec::encode(std::string(text ? text : ""), blob, randomByte))
   {
      Con::warnf(ConsoleLogEntry::General,
         "setLoginPassword - Failed, password is longer than 16 characters!");
      return;
   }

   if (!writeBlob(blob))
      Con::warnf(ConsoleLogEntry::General,
         "GuiLoginPasswordCtrl::savePassword: the password could not be stored.");
}

DefineEngineMethod( GuiLoginPasswordCtrl, savePassword, void, (),,
   "Remembers the password in the box, as the retail client does. Passwords over 16 "
   "characters are refused." )
{
   object->savePassword();
}

#endif // TRIBESNEXT
