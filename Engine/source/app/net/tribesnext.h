// The Ruby subset the retail TribesNext scripts run, in place of the Ruby
// interpreter they load: SHA-1 and RSA key generation for the account key, and
// the statements they send through rubyEval and rubyExec. The Torque bindings are
// in tribesnext.cpp. Standard C++ only.
#ifndef _TRIBESNEXT_H_
#define _TRIBESNEXT_H_

#include <string>

namespace TribesNext
{
   /// SHA-1 of the bytes of data, as 40 lowercase hex digits.
   std::string sha1Hex(const std::string &data);

   /// An RSA key of about the given bit size, as three lowercase hex numbers
   /// separated by tabs: e, n, d. Returns an empty string if bits is out of range.
   std::string generateKeyHex(unsigned bits);

   /// Runs Ruby statements in the subset the TribesNext scripts use (see
   /// tribesnext.cpp). Returns false and sets error if a statement fails.
   bool evaluateRuby(const std::string &source, std::string &error);
}

#endif // _TRIBESNEXT_H_
