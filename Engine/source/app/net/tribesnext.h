// Cryptography for the TribesNext account system, in place of the Ruby code the
// retail scripts load: SHA-1, RC4 for the password-protected account key,
// modular exponentiation for RSA, RSA key generation, and random numbers. The
// Torque bindings are in tribesnext.cpp. Standard C++ only.
#ifndef _TRIBESNEXT_H_
#define _TRIBESNEXT_H_

#include <string>

namespace TribesNext
{
   /// SHA-1 of the bytes of data, as 40 lowercase hex digits.
   std::string sha1Hex(const std::string &data);

   /// RC4 over the bytes that hexData encodes, keyed by the characters of key,
   /// with the first 2048 keystream bytes discarded. Returns lowercase hex, or
   /// an empty string if hexData is not hex.
   std::string rc4Hex(const std::string &key, const std::string &hexData);

   /// base to the power exp, modulo mod, for hex numbers. Returns lowercase hex
   /// with no leading zeros, or an empty string for bad input or a zero modulus.
   std::string modExpHex(const std::string &base, const std::string &exp, const std::string &mod);

   /// A random number of the given byte count, as lowercase hex with no leading
   /// zeros.
   std::string randomHex(unsigned bytes);

   /// The current UTC time as "YYYY-MM-DD HH:MM:SS UTC".
   std::string utcTimestamp();

   /// The private-key operation, message^d mod n, with the account key the login
   /// screen loaded (the Ruby global $accountKey), as lowercase hex. Returns an
   /// empty string if no account key is loaded or message is not hex.
   std::string accountKeyDecryptHex(const std::string &message);

   /// An RSA key of about the given bit size, as three lowercase hex numbers
   /// separated by tabs: e, n, d. Returns an empty string if bits is out of range.
   std::string generateKeyHex(unsigned bits);

   /// Runs Ruby statements in the subset the TribesNext scripts use (see
   /// tribesnext.cpp). Returns false and sets error if a statement fails.
   bool evaluateRuby(const std::string &source, std::string &error);
}

#endif // _TRIBESNEXT_H_
