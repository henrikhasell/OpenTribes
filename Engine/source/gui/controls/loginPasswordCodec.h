// The remembered login password, in the form the retail Tribes 2 client keeps it:
// a 36-byte REG_BINARY value named _mMaskFileKey under
// HKEY_LOCAL_MACHINE\SOFTWARE\Microsoft\Windows\CurrentVersion. Read from
// the Tribes2.exe shipped with TribesNext (getLoginPassword and
// setLoginPassword, around 0x561bd0 and 0x561db0) and checked against blobs
// that client wrote.
//
// Each stored byte is the plain byte XORed with keyByte(position). Plain bytes:
//   [0]        the length in its low 7 bits, and 0x80 when every character is ASCII
//   [1 + 2i]   character i for i < length; a random byte once past the password
//   [2 + 2i]   random for ASCII passwords (0xff or 0x00 above a non-ASCII byte)
//   [35]       random
// This hides the password from a casual look at the registry. It does not
// encrypt it: the key is in the client.
#ifndef _LOGINPASSWORDCODEC_H_
#define _LOGINPASSWORDCODEC_H_

#ifdef TRIBESNEXT

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace LoginPasswordCodec
{
   const size_t kBlobSize = 36;
   const size_t kMaxLength = 16;
   typedef std::array<uint8_t, kBlobSize> Blob;

   // The client XORs each dword with 0xd2a57b47; in memory that is these bytes.
   inline uint8_t keyByte(size_t position)
   {
      static const uint8_t key[4] = { 0x47, 0x7b, 0xa5, 0xd2 };
      return key[position & 3];
   }

   /// Encodes password into blob. fill() returns a random byte. Returns false if
   /// the password is longer than kMaxLength bytes, as the retail client refuses.
   template<typename Fill>
   bool encode(const std::string &password, Blob &blob, Fill fill)
   {
      if (password.size() > kMaxLength)
         return false;

      const size_t length = password.size();
      bool ascii = true;
      for (char c : password)
         if ((unsigned char)c >= 0x80)
            ascii = false;

      uint8_t plain[kBlobSize];
      plain[0] = uint8_t(length | (ascii ? 0x80 : 0));
      for (size_t i = 0; i < 17; i++)
      {
         const size_t at = 1 + 2 * i;
         if (i < length)
         {
            const uint8_t c = (uint8_t)password[i];
            plain[at] = c;
            // The client sign-extends each character to 16 bits, so a non-ASCII
            // byte has 0xff above it. ASCII characters get a random byte there.
            plain[at + 1] = ascii ? fill() : (c >= 0x80 ? 0xff : 0x00);
         }
         else
         {
            plain[at] = fill();
            plain[at + 1] = fill();
         }
      }
      plain[kBlobSize - 1] = fill();

      for (size_t j = 0; j < kBlobSize; j++)
         blob[j] = uint8_t(plain[j] ^ keyByte(j));
      return true;
   }

   /// Decodes blob into password. Returns false if the stored length is more than kMaxLength.
   inline bool decode(const Blob &blob, std::string &password)
   {
      uint8_t plain[kBlobSize];
      for (size_t j = 0; j < kBlobSize; j++)
         plain[j] = uint8_t(blob[j] ^ keyByte(j));

      const size_t length = plain[0] & 0x7f;
      if (length > kMaxLength)
         return false;

      password.clear();
      for (size_t i = 0; i < length; i++)
         password += char(plain[1 + 2 * i]);
      return true;
   }
}

#endif // TRIBESNEXT

#endif // _LOGINPASSWORDCODEC_H_
