// The account natives the QoL login scripts call: the RSA key in use, the
// account store, and the SHA-1 and RC4 the account key uses. They replace the
// Ruby code the retail glue loaded, and keep the same files and encryption, so
// accounts the retail client stored log in unchanged.
#include "platform/platform.h"
// The TribesNext login is built only with the TRIBESNEXT option.
#ifdef TRIBESNEXT

#include "console/console.h"
#include "console/consoleTypes.h"

#include "app/net/t2csri.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <initializer_list>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace T2csri
{
namespace
{
   // Little-endian 32-bit limbs, with no zero limbs at the top. Zero is empty.
   typedef std::vector<uint32_t> Limbs;

   void trimLimbs(Limbs &a)
   {
      while (!a.empty() && a.back() == 0)
         a.pop_back();
   }

   int hexDigit(char c)
   {
      if (c >= '0' && c <= '9') return c - '0';
      if (c >= 'a' && c <= 'f') return c - 'a' + 10;
      if (c >= 'A' && c <= 'F') return c - 'A' + 10;
      return -1;
   }

   Limbs fromHex(const std::string &hex)
   {
      Limbs r;
      for (size_t end = hex.size(); end > 0; )
      {
         size_t start = end >= 8 ? end - 8 : 0;
         uint32_t limb = 0;
         for (size_t i = start; i < end; i++)
            limb = (limb << 4) | uint32_t(hexDigit(hex[i]));
         r.push_back(limb);
         end = start;
      }
      trimLimbs(r);
      return r;
   }

   std::string toHex(const Limbs &a)
   {
      if (a.empty())
         return "0";
      static const char digits[] = "0123456789abcdef";
      std::string out;
      for (size_t i = a.size(); i-- > 0; )
      {
         for (int shift = 28; shift >= 0; shift -= 4)
         {
            char c = digits[(a[i] >> shift) & 0xF];
            if (out.empty() && c == '0')
               continue;
            out.push_back(c);
         }
      }
      return out.empty() ? "0" : out;
   }

   int cmpLimbs(const Limbs &a, const Limbs &b)
   {
      if (a.size() != b.size())
         return a.size() < b.size() ? -1 : 1;
      for (size_t i = a.size(); i-- > 0; )
      {
         if (a[i] != b[i])
            return a[i] < b[i] ? -1 : 1;
      }
      return 0;
   }

   size_t bitLength(const Limbs &a)
   {
      if (a.empty())
         return 0;
      uint32_t top = a.back();
      size_t bits = 0;
      while (top)
      {
         bits++;
         top >>= 1;
      }
      return (a.size() - 1) * 32 + bits;
   }

   Limbs addLimbs(const Limbs &a, const Limbs &b)
   {
      size_t n = a.size() > b.size() ? a.size() : b.size();
      Limbs r(n + 1, 0);
      uint64_t carry = 0;
      for (size_t i = 0; i < n; i++)
      {
         uint64_t sum = carry;
         if (i < a.size()) sum += a[i];
         if (i < b.size()) sum += b[i];
         r[i] = uint32_t(sum);
         carry = sum >> 32;
      }
      r[n] = uint32_t(carry);
      trimLimbs(r);
      return r;
   }

   // a - b, for a >= b
   Limbs subLimbs(const Limbs &a, const Limbs &b)
   {
      Limbs r(a.size(), 0);
      int64_t borrow = 0;
      for (size_t i = 0; i < a.size(); i++)
      {
         int64_t t = int64_t(a[i]) - (i < b.size() ? int64_t(b[i]) : 0) - borrow;
         if (t < 0)
         {
            t += int64_t(1) << 32;
            borrow = 1;
         }
         else
            borrow = 0;
         r[i] = uint32_t(t);
      }
      trimLimbs(r);
      return r;
   }

   Limbs mulLimbs(const Limbs &a, const Limbs &b)
   {
      if (a.empty() || b.empty())
         return Limbs();
      Limbs r(a.size() + b.size(), 0);
      for (size_t i = 0; i < a.size(); i++)
      {
         uint64_t carry = 0;
         for (size_t j = 0; j < b.size(); j++)
         {
            uint64_t cur = uint64_t(r[i + j]) + uint64_t(a[i]) * b[j] + carry;
            r[i + j] = uint32_t(cur);
            carry = cur >> 32;
         }
         r[i + b.size()] = uint32_t(carry);
      }
      trimLimbs(r);
      return r;
   }

   // Knuth's algorithm D: q = u / v and r = u % v. v must not be empty.
   void divModLimbs(const Limbs &u, const Limbs &v, Limbs &q, Limbs &r)
   {
      if (cmpLimbs(u, v) < 0)
      {
         q.clear();
         r = u;
         return;
      }

      const size_t n = v.size();
      const size_t m = u.size() - n;
      const uint64_t base = uint64_t(1) << 32;

      if (n == 1)
      {
         q.assign(u.size(), 0);
         uint64_t rem = 0;
         for (size_t i = u.size(); i-- > 0; )
         {
            uint64_t cur = (rem << 32) | u[i];
            q[i] = uint32_t(cur / v[0]);
            rem = cur % v[0];
         }
         trimLimbs(q);
         r.clear();
         if (rem != 0)
            r.push_back(uint32_t(rem));
         return;
      }

      // Normalise so the top limb of the divisor has its high bit set.
      int s = 0;
      uint32_t top = v[n - 1];
      while (!(top & 0x80000000u))
      {
         top <<= 1;
         s++;
      }

      Limbs vn(n), un(u.size() + 1);
      for (size_t i = n - 1; i > 0; i--)
         vn[i] = (v[i] << s) | (s ? uint32_t(uint64_t(v[i - 1]) >> (32 - s)) : 0);
      vn[0] = v[0] << s;

      un[u.size()] = s ? uint32_t(uint64_t(u[u.size() - 1]) >> (32 - s)) : 0;
      for (size_t i = u.size() - 1; i > 0; i--)
         un[i] = (u[i] << s) | (s ? uint32_t(uint64_t(u[i - 1]) >> (32 - s)) : 0);
      un[0] = u[0] << s;

      q.assign(m + 1, 0);
      for (size_t j = m + 1; j-- > 0; )
      {
         uint64_t num = (uint64_t(un[j + n]) << 32) | un[j + n - 1];
         uint64_t qhat = num / vn[n - 1];
         uint64_t rhat = num % vn[n - 1];

         while (qhat >= base || qhat * vn[n - 2] > ((rhat << 32) | un[j + n - 2]))
         {
            qhat--;
            rhat += vn[n - 1];
            if (rhat >= base)
               break;
         }

         // Multiply and subtract qhat * v from the window of u.
         int64_t borrow = 0;
         uint64_t carry = 0;
         for (size_t i = 0; i < n; i++)
         {
            uint64_t p = qhat * vn[i] + carry;
            carry = p >> 32;
            int64_t t = int64_t(un[i + j]) - borrow - int64_t(p & 0xFFFFFFFFu);
            un[i + j] = uint32_t(t);
            borrow = t < 0 ? 1 : 0;
         }
         int64_t top2 = int64_t(un[j + n]) - borrow - int64_t(carry);
         un[j + n] = uint32_t(top2);
         q[j] = uint32_t(qhat);

         // qhat was one too large: add v back.
         if (top2 < 0)
         {
            q[j]--;
            uint64_t c = 0;
            for (size_t i = 0; i < n; i++)
            {
               uint64_t sum = uint64_t(un[i + j]) + vn[i] + c;
               un[i + j] = uint32_t(sum);
               c = sum >> 32;
            }
            un[j + n] = uint32_t(un[j + n] + c);
         }
      }
      trimLimbs(q);

      r.assign(n, 0);
      for (size_t i = 0; i < n; i++)
      {
         uint32_t hi = s ? uint32_t(uint64_t(un[i + 1]) << (32 - s)) : 0;
         r[i] = (un[i] >> s) | hi;
      }
      trimLimbs(r);
   }

   Limbs modLimbs(const Limbs &a, const Limbs &m)
   {
      Limbs q, r;
      divModLimbs(a, m, q, r);
      return r;
   }

   Limbs modExpLimbs(const Limbs &base, const Limbs &exp, const Limbs &mod)
   {
      if (mod.size() == 1 && mod[0] == 1)
         return Limbs();

      Limbs b = modLimbs(base, mod);
      Limbs result(1, 1);
      for (size_t i = exp.size() * 32; i-- > 0; )
      {
         result = modLimbs(mulLimbs(result, result), mod);
         if ((exp[i / 32] >> (i % 32)) & 1)
            result = modLimbs(mulLimbs(result, b), mod);
      }
      return result;
   }

   Limbs shiftRightOne(const Limbs &a)
   {
      Limbs r(a.size(), 0);
      for (size_t i = 0; i < a.size(); i++)
         r[i] = (a[i] >> 1) | (i + 1 < a.size() ? a[i + 1] << 31 : 0);
      trimLimbs(r);
      return r;
   }

   // The inverse of a modulo m, or an empty value when a and m share a factor.
   Limbs modInverse(const Limbs &a, const Limbs &m)
   {
      Limbs r0 = m;
      Limbs r1 = modLimbs(a, m);
      Limbs t0;
      Limbs t1(1, 1);
      while (!r1.empty())
      {
         Limbs q, r;
         divModLimbs(r0, r1, q, r);

         // t2 = t0 - q * t1, kept between 0 and m
         Limbs qt = modLimbs(mulLimbs(q, t1), m);
         Limbs t2 = cmpLimbs(t0, qt) >= 0 ? subLimbs(t0, qt) : subLimbs(addLimbs(t0, m), qt);

         r0 = r1;
         r1 = r;
         t0 = t1;
         t1 = t2;
      }

      if (!(r0.size() == 1 && r0[0] == 1))
         return Limbs();
      return modLimbs(t0, m);
   }

   // Random numbers for keys and nonces come from the platform's random device.
   uint32_t randomWord()
   {
      static std::random_device device;
      return uint32_t(device());
   }

   // A random number of exactly bits bits when setTop is set, otherwise a
   // random number of at most bits bits.
   Limbs randomBits(unsigned bits, bool setTop)
   {
      size_t count = (bits + 31) / 32;
      Limbs r(count, 0);
      for (size_t i = 0; i < count; i++)
         r[i] = randomWord();

      unsigned extra = unsigned(count * 32 - bits);
      if (extra)
         r[count - 1] &= 0xFFFFFFFFu >> extra;
      if (setTop)
         r[count - 1] |= uint32_t(1) << ((bits - 1) % 32);

      trimLimbs(r);
      return r;
   }

   // A random number below n, with n above zero.
   Limbs randomBelow(const Limbs &n)
   {
      size_t bits = bitLength(n);
      while (true)
      {
         Limbs r = randomBits(unsigned(bits), false);
         if (cmpLimbs(r, n) < 0)
            return r;
      }
   }

   // Miller-Rabin: a composite number passes a round with probability at most 1/4.
   bool isProbablePrime(const Limbs &n, int rounds)
   {
      if (n.empty() || (n.size() == 1 && n[0] < 2))
         return false;

      static const uint32_t smallPrimes[] = {
         2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37, 41, 43, 47, 53, 59, 61, 67, 71,
         73, 79, 83, 89, 97
      };
      for (uint32_t p : smallPrimes)
      {
         Limbs divisor(1, p);
         if (cmpLimbs(n, divisor) == 0)
            return true;
         if (modLimbs(n, divisor).empty())
            return false;
      }

      // n - 1 = d * 2^s with d odd
      const Limbs one(1, 1);
      const Limbs nMinusOne = subLimbs(n, one);
      Limbs d = nMinusOne;
      unsigned s = 0;
      while (!d.empty() && (d[0] & 1) == 0)
      {
         d = shiftRightOne(d);
         s++;
      }

      const Limbs three(1, 3);
      const Limbs two(1, 2);
      const Limbs range = subLimbs(n, three);
      for (int round = 0; round < rounds; round++)
      {
         // a in [2, n - 2]
         Limbs a = addLimbs(randomBelow(range), two);
         Limbs x = modExpLimbs(a, d, n);
         if (cmpLimbs(x, one) == 0 || cmpLimbs(x, nMinusOne) == 0)
            continue;

         bool composite = true;
         for (unsigned r = 1; r < s; r++)
         {
            x = modLimbs(mulLimbs(x, x), n);
            if (cmpLimbs(x, nMinusOne) == 0)
            {
               composite = false;
               break;
            }
         }
         if (composite)
            return false;
      }
      return true;
   }

   Limbs randomPrime(unsigned bits)
   {
      while (true)
      {
         Limbs candidate = randomBits(bits, true);
         candidate[0] |= 1;
         if (isProbablePrime(candidate, 40))
            return candidate;
      }
   }
}

std::string sha1Hex(const std::string &data)
{
   uint32_t h[5] = { 0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u };

   std::string msg = data;
   msg.push_back(char(0x80));
   while (msg.size() % 64 != 56)
      msg.push_back(0);
   uint64_t bits = uint64_t(data.size()) * 8;
   for (int i = 7; i >= 0; i--)
      msg.push_back(char((bits >> (i * 8)) & 0xFF));

   for (size_t chunk = 0; chunk < msg.size(); chunk += 64)
   {
      uint32_t w[80];
      for (int i = 0; i < 16; i++)
      {
         const unsigned char *p = reinterpret_cast<const unsigned char *>(&msg[chunk + i * 4]);
         w[i] = (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
      }
      for (int i = 16; i < 80; i++)
      {
         uint32_t x = w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16];
         w[i] = (x << 1) | (x >> 31);
      }

      uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
      for (int i = 0; i < 80; i++)
      {
         uint32_t f, k;
         if (i < 20)      { f = (b & c) | (~b & d);          k = 0x5A827999u; }
         else if (i < 40){ f = b ^ c ^ d;                    k = 0x6ED9EBA1u; }
         else if (i < 60){ f = (b & c) | (b & d) | (c & d);  k = 0x8F1BBCDCu; }
         else             { f = b ^ c ^ d;                    k = 0xCA62C1D6u; }
         uint32_t t = ((a << 5) | (a >> 27)) + f + e + k + w[i];
         e = d;
         d = c;
         c = (b << 30) | (b >> 2);
         b = a;
         a = t;
      }
      h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
   }

   static const char digits[] = "0123456789abcdef";
   std::string out;
   for (int i = 0; i < 5; i++)
      for (int shift = 28; shift >= 0; shift -= 4)
         out.push_back(digits[(h[i] >> shift) & 0xF]);
   return out;
}

std::string generateKeyHex(unsigned bits)
{
   if (bits < 256 || bits > 8192)
      return std::string();

   const unsigned half = bits / 2;
   const Limbs one(1, 1);

   for (int attempt = 0; attempt < 100; attempt++)
   {
      Limbs p = randomPrime(half);
      Limbs q = randomPrime(half);
      if (cmpLimbs(p, q) == 0)
         continue;

      // p and q must not be too close, or the key can be factored quickly.
      Limbs gap = cmpLimbs(p, q) > 0 ? subLimbs(p, q) : subLimbs(q, p);
      if (bitLength(gap) <= bits / 4 + 1)
         continue;

      Limbs n = mulLimbs(p, q);
      Limbs phi = mulLimbs(subLimbs(p, one), subLimbs(q, one));

      // the smallest public exponent that is coprime to phi
      Limbs e;
      Limbs d;
      for (uint32_t candidate : { 3u, 5u, 7u })
      {
         e = Limbs(1, candidate);
         d = modInverse(e, phi);
         if (!d.empty())
            break;
      }
      if (d.empty())
         continue;

      // check the key with a few round trips before trusting it
      bool works = true;
      for (int i = 0; i < 10 && works; i++)
      {
         Limbs m = randomBelow(n);
         Limbs back = modExpLimbs(modExpLimbs(m, e, n), d, n);
         works = cmpLimbs(back, m) == 0;
      }
      if (!works)
         continue;

      return toHex(e) + "\t" + toHex(n) + "\t" + toHex(d);
   }
   return std::string();
}
}

// ---------------------------------------------------------------------------
// The account store and the key in use. The retail scripts kept these in the
// Ruby environment they loaded; the natives below keep them here, with the
// same files and the same encryption, so accounts stored by the retail client
// log in unchanged.

namespace T2csri
{
   // The auth server's key. Its signatures are checked with the public
   // exponent 3.
   static const char kAuthModulusHex[] = "a2303d7c7d3ff28daa2dfd4f7fddcbb939aa461a3a298f22f4cbc8f87c6e584479861b1a638ea2daf87a18420f65b486cbe70453ce4f5f38a55b30026457eab3ef2716aa409d25cb8b809a9ef06e3bcdc5b37f0d975cca972601d6a6d4be10e8e5994708e878ab846caa58466eea79ccd1b49f9f06e4d6b335ba2b47b6dc81a04167a2c2fa2b9f847c1375cb6fef1a3c7ced04f750a9605fab584d2d2a4bbed6d41d4c2eeb5e223ac3bc6d8ac025f4b25bb1058998f768025baea18272a3bddab58f94a9cb4a14452eaf7a50812e012fc42feb5d986183da134f168b447e4da6e00c351bc679b098b78bfdf3e17efcd65ec3d2098a14426957db5e30fa01292961f3caf3aadb12aff45782dd9f8737953491c90ad4df8b76ef2559b4ef3bae957f964cf4c9ded3d2171c9d190ba5a6a079a3d75f2c583217db626bd4074a2559794b475a9c2384096aa2b4816d2e61c144d1de14164b77428a5329da3a4a8174b6a84d8733495ac6bc7efa981f23b4f401a6216e18771856721c74ff136c1cbe7449de0dff26c04f940d3ce31ef369e3b09932ffe7ffb347554bd2171dc5c79337a6d0dad0f8aa5f45bf054d0d0e5b73eaa83e6fdcaf4cbf2422697aa570823c682d76087b6815b0212c80e3ed550420a45f70533214619efc468548af45b6e73fec0acbae55b08c978c0c3de09c79a50626502c49b541b7bf002508cc5a8095";

   // The key the scripts sign and decrypt with: the new key once generated,
   // then the key of the account logged in.
   struct AccountKey
   {
      Limbs e;
      Limbs n;
      Limbs d;
      bool valid = false;
   };

   struct StoredAccount
   {
      std::string name;         // as the public store spells it
      std::string publicLine;   // username, guid, e, n, signature
      std::string privateLine;  // username, then nonce:encrypted key
   };

   static AccountKey gKey;
   // The certificate of the account logged in. Empty until one is.
   static std::string gLoginCertificate;
   // In the order the public store lists them.
   static std::vector<StoredAccount> gAccounts;
   static bool gStoreLoaded = false;

   // Scripts and clients both feed hex into the natives. Anything else is
   // refused, and so is anything over 4096 bits: a client's exponent should
   // not cost the server unbounded time.
   static const size_t kMaxHexDigits = 1024;

   static bool validHex(const std::string &s)
   {
      if (s.empty() || s.size() > kMaxHexDigits)
         return false;
      for (char c : s)
      {
         if (hexDigit(c) < 0)
            return false;
      }
      return true;
   }

   static std::string lowerAscii(std::string s)
   {
      for (char &c : s)
         c = char(std::tolower(static_cast<unsigned char>(c)));
      return s;
   }

   // The tab-separated fields of a line. A line always has at least one.
   static std::vector<std::string> splitTabs(const std::string &line)
   {
      std::vector<std::string> fields;
      size_t start = 0;
      while (true)
      {
         size_t tab = line.find('\t', start);
         fields.push_back(line.substr(start, tab == std::string::npos ? std::string::npos : tab - start));
         if (tab == std::string::npos)
            return fields;
         start = tab + 1;
      }
   }

   // The non-empty lines of a store file. The files end their lines with CRLF,
   // and CR alone also ends one, so both count as ends.
   static std::vector<std::string> readStoreLines(const char *path)
   {
      std::vector<std::string> lines;
      std::ifstream in(path, std::ios::binary);
      std::string current;
      char c;
      while (in.get(c))
      {
         if (c == '\r' || c == '\n')
         {
            if (!current.empty())
               lines.push_back(current);
            current.clear();
         }
         else
            current.push_back(c);
      }
      if (!current.empty())
         lines.push_back(current);
      return lines;
   }

   static bool appendStoreLine(const char *path, const std::string &line)
   {
      std::ofstream out(path, std::ios::app | std::ios::binary);
      if (!out)
         return false;
      out << line << "\r\n";
      return bool(out);
   }

   static int findAccount(const std::string &name)
   {
      std::string key = lowerAscii(name);
      for (size_t i = 0; i < gAccounts.size(); i++)
      {
         if (lowerAscii(gAccounts[i].name) == key)
            return int(i);
      }
      return -1;
   }

   // As the retail store reads them: the last line for a name wins, and a
   // name keeps the place it first had.
   static void loadStore()
   {
      if (gStoreLoaded)
         return;
      gStoreLoaded = true;

      std::map<std::string, std::string> privateLines;
      for (const std::string &line : readStoreLines("private.store"))
      {
         std::vector<std::string> fields = splitTabs(line);
         if (!fields[0].empty())
            privateLines[lowerAscii(fields[0])] = line;
      }

      for (const std::string &line : readStoreLines("public.store"))
      {
         std::vector<std::string> fields = splitTabs(line);
         if (fields[0].empty())
            continue;
         int i = findAccount(fields[0]);
         if (i < 0)
         {
            gAccounts.push_back(StoredAccount());
            i = int(gAccounts.size()) - 1;
         }
         gAccounts[i].name = fields[0];
         gAccounts[i].publicLine = line;
      }

      for (StoredAccount &account : gAccounts)
      {
         auto found = privateLines.find(lowerAscii(account.name));
         if (found != privateLines.end())
            account.privateLine = found->second;
      }
   }

   // The stored key is RC4 output: the key is keyed with the characters of
   // keyText, and each hex pair of text is one byte. The output has the same
   // length, in hex. The same call encrypts and decrypts.
   static std::string rc4Hex(const std::string &text, const std::string &keyText)
   {
      static const char digits[] = "0123456789abcdef";

      unsigned char s[256];
      for (unsigned i = 0; i < 256; i++)
         s[i] = static_cast<unsigned char>(i);

      unsigned j = 0;
      for (unsigned i = 0; i < 256; i++)
      {
         j = (j + s[i] + static_cast<unsigned char>(keyText[i % keyText.size()])) & 0xFF;
         std::swap(s[i], s[j]);
      }

      // The first bytes of the stream are biased, so they are dropped.
      unsigned si = 0;
      unsigned sj = 0;
      for (unsigned k = 0; k < 2048; k++)
      {
         si = (si + 1) & 0xFF;
         sj = (sj + s[si]) & 0xFF;
         std::swap(s[si], s[sj]);
      }

      std::string out;
      for (size_t p = 0; p + 1 < text.size(); p += 2)
      {
         si = (si + 1) & 0xFF;
         sj = (sj + s[si]) & 0xFF;
         std::swap(s[si], s[sj]);
         unsigned byte = unsigned((hexDigit(text[p]) << 4) | hexDigit(text[p + 1]));
         unsigned value = (s[(s[si] + s[sj]) & 0xFF] ^ byte) & 0xFF;
         out.push_back(digits[value >> 4]);
         out.push_back(digits[value & 0xF]);
      }
      return out;
   }

   // The key as the store keeps it: the nonce, the SHA-1 of the plain key,
   // then the plain key encrypted with the password. A key with an odd number
   // of hex digits is padded with a zero before it is encrypted; unlockKey
   // recovers the odd digit.
   static std::string sealKey(const std::string &plain, const std::string &password)
   {
      std::string nonce = sha1Hex(plain);
      std::string padded = plain.size() % 2 ? plain + "0" : plain;
      return nonce + ":" + rc4Hex(padded, sha1Hex(password + nonce));
   }

   static std::string hexByte(unsigned value)
   {
      static const char digits[] = "0123456789abcdef";
      std::string out;
      out.push_back(digits[(value >> 4) & 0xF]);
      out.push_back(digits[value & 0xF]);
      return out;
   }

   // The plain key from the stored blob and the password, or false if the
   // password is wrong. The nonce is the SHA-1 of the plain key, which is how
   // a wrong password is told apart.
   static bool unlockKey(const std::string &blob, const std::string &password, const std::string &nonce, std::string &plain)
   {
      std::string out = rc4Hex(blob, sha1Hex(password + nonce));
      if (sha1Hex(out) == nonce)
      {
         plain = out;
         return true;
      }

      // An odd number of digits was padded before it was sealed, so the
      // last digit is the low nibble of the final byte.
      std::string trimmed = out.size() >= 2 ? out.substr(0, out.size() - 2) : std::string();
      static const char digits[] = "0123456789abcdef";
      for (unsigned i = 0; i < 16; i++)
      {
         std::string candidate = trimmed + digits[i];
         if (sha1Hex(candidate) == nonce)
         {
            plain = candidate;
            return true;
         }
      }

      // The last byte may be wrong as a whole.
      for (unsigned i = 0; i < 256; i++)
      {
         std::string candidate = trimmed + hexByte(i);
         if (sha1Hex(candidate) == nonce)
         {
            plain = candidate;
            return true;
         }
      }
      return false;
   }

   // base^exponent mod modulus, with every number as hex. Empty if an input
   // is bad or the modulus is zero.
   static std::string modExpHex(const std::string &base, const std::string &exponent, const std::string &modulus)
   {
      if (!validHex(base) || !validHex(exponent) || !validHex(modulus))
         return std::string();
      Limbs n = fromHex(modulus);
      if (n.empty())
         return std::string();
      return toHex(modExpLimbs(fromHex(base), fromHex(exponent), n));
   }

   static std::string keyHex(const Limbs &value)
   {
      return toHex(value);
   }

   bool generateKeypair(unsigned bits)
   {
      // generateKeyHex gives e, n and d as three tab-separated hex numbers.
      std::vector<std::string> fields = splitTabs(generateKeyHex(bits));
      if (fields.size() != 3)
         return false;

      gKey.e = fromHex(fields[0]);
      gKey.n = fromHex(fields[1]);
      gKey.d = fromHex(fields[2]);
      gKey.valid = true;
      gLoginCertificate.clear();
      return true;
   }

   void clearAccount()
   {
      gKey = AccountKey();
      gLoginCertificate.clear();
   }

   std::string encryptAccountKey(const std::string &password)
   {
      if (!gKey.valid)
         return "-1";
      return sealKey(keyHex(gKey.d), password);
   }

   // The certificate for the name in the store, or empty if there is none.
   std::string accountCertificate(const std::string &name)
   {
      loadStore();
      int i = findAccount(name);
      return i < 0 ? std::string() : gAccounts[i].publicLine;
   }

   // The logged-in account's certificate. While a new key is pending, its
   // public half, e and n, which the account request sends.
   std::string currentCertificate()
   {
      if (!gLoginCertificate.empty())
         return gLoginCertificate;
      if (gKey.valid)
         return keyHex(gKey.e) + "\t" + keyHex(gKey.n);
      return std::string();
   }

   std::string listAccounts()
   {
      loadStore();
      std::string list;
      for (const StoredAccount &account : gAccounts)
      {
         if (!list.empty())
            list += "\t";
         list += account.name;
      }
      return list;
   }

   bool storeAccount(const std::string &publicLine, const std::string &privateLine)
   {
      loadStore();
      std::vector<std::string> fields = splitTabs(publicLine);
      if (fields[0].empty())
         return false;
      if (!appendStoreLine("public.store", publicLine) || !appendStoreLine("private.store", privateLine))
         return false;

      int i = findAccount(fields[0]);
      if (i < 0)
      {
         gAccounts.push_back(StoredAccount());
         i = int(gAccounts.size()) - 1;
      }
      gAccounts[i].name = fields[0];
      gAccounts[i].publicLine = publicLine;
      gAccounts[i].privateLine = privateLine;
      return true;
   }

   std::string loginAccount(const std::string &username, const std::string &password)
   {
      loadStore();
      int i = findAccount(username);
      if (i < 0 || gAccounts[i].privateLine.empty())
      {
         Con::warnf("t2csri_loginAccount: '%s' was not found locally!", username.c_str());
         return "NO_SUCH_ACCOUNT";
      }

      const StoredAccount &account = gAccounts[i];
      std::vector<std::string> pub = splitTabs(account.publicLine);
      std::vector<std::string> priv = splitTabs(account.privateLine);
      if (pub.size() < 4 || priv.size() < 2 || !validHex(pub[2]) || !validHex(pub[3]))
         return "INVALID_ACCOUNT";

      size_t colon = priv[1].find(':');
      if (colon == std::string::npos)
         return "INVALID_ACCOUNT";
      std::string nonce = priv[1].substr(0, colon);
      std::string blob = priv[1].substr(colon + 1);
      if (nonce.size() != 40 || !validHex(blob) || blob.size() % 2)
         return "INVALID_ACCOUNT";

      std::string plain;
      if (!unlockKey(blob, password, nonce, plain))
         return "INVALID_PASSWORD";

      gKey.e = fromHex(pub[2]);
      gKey.n = fromHex(pub[3]);
      gKey.d = fromHex(plain);
      gKey.valid = true;
      gLoginCertificate = account.publicLine;
      return "SUCCESS";
   }

   std::string rsaDecrypt(const std::string &hex)
   {
      if (!gKey.valid)
         return std::string();
      return modExpHex(hex, keyHex(gKey.d), keyHex(gKey.n));
   }

   std::string rsaEncrypt(const std::string &hex)
   {
      if (!gKey.valid)
         return std::string();
      return modExpHex(hex, keyHex(gKey.e), keyHex(gKey.n));
   }

   // The SHA-1 of a certificate, as the auth server signed it.
   std::string verifyAuthSignature(const std::string &hex)
   {
      return modExpHex(hex, "3", kAuthModulusHex);
   }

   void init()
   {
      Con::setBoolVariable("$T2CSRI::AccountState", true);
   }
}

// ---------------------------------------------------------------------------
// The console functions the scripts call.

// The general commands the QoL patch lists under Commands. The account natives
// below use the same helpers, so only the console functions are left out.
#ifdef TRIBESNEXT_QOL

ConsoleFunction( sha1sum, const char *, 2, 2, "sha1sum(string)" )
{
   return Con::getReturnBuffer(T2csri::sha1Hex(argv[1]).c_str());
}

ConsoleFunction( DecToHex, const char *, 2, 2, "DecToHex(int)" )
{
   char buffer[32];
   std::snprintf(buffer, sizeof(buffer), "%llx", std::strtoull(argv[1], NULL, 10));
   return Con::getReturnBuffer(buffer);
}

ConsoleFunction( isxdigit, bool, 2, 2, "isxdigit(char)" )
{
   return argv[1][0] != 0 && T2csri::hexDigit(argv[1][0]) >= 0;
}

ConsoleFunction( ord, S32, 2, 2, "ord(char)" )
{
   return S32(static_cast<unsigned char>(argv[1][0]));
}

ConsoleFunction( currentEpochTime, S32, 1, 1, "currentEpochTime()" )
{
   return S32(std::time(NULL));
}

ConsoleFunction( time, S32, 1, 1, "time()" )
{
   return S32(std::time(NULL));
}

// rand_challenge([max]): a random number below max as lowercase hex. The
// default max is 2^64, which is what the scripts ask for.
ConsoleFunction( rand_challenge, const char *, 1, 2, "rand_challenge([max])" )
{
   static std::mt19937_64 generator(std::random_device{}());
   unsigned long long limit = 0;
   if (argc > 1)
      limit = std::strtoull(argv[1], NULL, 10);
   unsigned long long value = generator();
   if (limit != 0)
      value %= limit;

   char buffer[32];
   std::snprintf(buffer, sizeof(buffer), "%llx", value);
   return Con::getReturnBuffer(buffer);
}

ConsoleFunction( rsa_mod_exp, const char *, 4, 4, "rsa_mod_exp(base, exponent, modulus)" )
{
   return Con::getReturnBuffer(T2csri::modExpHex(argv[1], argv[2], argv[3]).c_str());
}

#endif // TRIBESNEXT_QOL

ConsoleFunction( t2csri_rsa_decrypt, const char *, 2, 2, "t2csri_rsa_decrypt(hexString)" )
{
   return Con::getReturnBuffer(T2csri::rsaDecrypt(argv[1]).c_str());
}

ConsoleFunction( t2csri_rsa_encrypt, const char *, 2, 2, "t2csri_rsa_encrypt(hexString)" )
{
   return Con::getReturnBuffer(T2csri::rsaEncrypt(argv[1]).c_str());
}

ConsoleFunction( t2csri_verify_auth_signature, const char *, 2, 2, "t2csri_verify_auth_signature(signature)" )
{
   return Con::getReturnBuffer(T2csri::verifyAuthSignature(argv[1]).c_str());
}

// Clan DCE signatures are checked against the authoritative root's key, which
// the natives do not carry yet. An empty result makes the scripts reject the DCE.
ConsoleFunction( t2csri_verify_deleg_signature, const char *, 2, 2, "t2csri_verify_deleg_signature(signature)" )
{
   return "";
}

ConsoleFunction( t2csri_generateKeypair, bool, 2, 2, "t2csri_generateKeypair(size)" )
{
   return T2csri::generateKeypair(unsigned(std::strtoul(argv[1], NULL, 10)));
}

ConsoleFunction( t2csri_clearAccount, void, 1, 1, "t2csri_clearAccount()" )
{
   T2csri::clearAccount();
}

ConsoleFunction( t2csri_encryptAccountKey, const char *, 2, 2, "t2csri_encryptAccountKey(password)" )
{
   return Con::getReturnBuffer(T2csri::encryptAccountKey(argv[1]).c_str());
}

ConsoleFunction( t2csri_storeAccount, bool, 3, 3, "t2csri_storeAccount(publicCert, privateKey)" )
{
   return T2csri::storeAccount(argv[1], argv[2]);
}

ConsoleFunction( t2csri_listAccounts, const char *, 1, 1, "t2csri_listAccounts()" )
{
   return Con::getReturnBuffer(T2csri::listAccounts().c_str());
}

ConsoleFunction( t2csri_getAccountCertificate, const char *, 1, 2, "t2csri_getAccountCertificate([username])" )
{
   std::string certificate = argc > 1 ? T2csri::accountCertificate(argv[1]) : T2csri::currentCertificate();
   return Con::getReturnBuffer(certificate.c_str());
}

ConsoleFunction( t2csri_loginAccount, const char *, 3, 3, "t2csri_loginAccount(username, password)" )
{
   return Con::getReturnBuffer(T2csri::loginAccount(argv[1], argv[2]).c_str());
}

#endif // TRIBESNEXT
