#include "platform/platform.h"
#include "console/console.h"
#include "console/consoleTypes.h"

#include "app/net/tribesnext.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <fstream>
#include <initializer_list>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace TribesNext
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

   bool isHex(const std::string &s)
   {
      for (size_t i = 0; i < s.size(); i++)
         if (hexDigit(s[i]) < 0)
            return false;
      return true;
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

   std::string utcStamp()
   {
      std::time_t now = std::time(nullptr);
      std::tm utc = *std::gmtime(&now);
      char buffer[64];
      std::strftime(buffer, sizeof(buffer), "%Y-%m-%d %H:%M:%S UTC", &utc);
      return buffer;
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

std::string rc4Hex(const std::string &key, const std::string &hexData)
{
   if (key.empty() || hexData.size() % 2 != 0 || !isHex(hexData))
      return std::string();

   unsigned char s[256];
   for (int i = 0; i < 256; i++)
      s[i] = static_cast<unsigned char>(i);

   unsigned j = 0;
   for (int i = 0; i < 256; i++)
   {
      j = (j + s[i] + static_cast<unsigned char>(key[i % key.size()])) & 0xFF;
      unsigned char t = s[i]; s[i] = s[j]; s[j] = t;
   }

   // Discard the first 2048 keystream bytes, as the TribesNext scripts do.
   unsigned i = 0;
   j = 0;
   for (int n = 0; n < 2048; n++)
   {
      i = (i + 1) & 0xFF;
      j = (j + s[i]) & 0xFF;
      unsigned char t = s[i]; s[i] = s[j]; s[j] = t;
   }

   static const char digits[] = "0123456789abcdef";
   std::string out;
   for (size_t n = 0; n < hexData.size(); n += 2)
   {
      i = (i + 1) & 0xFF;
      j = (j + s[i]) & 0xFF;
      unsigned char t = s[i]; s[i] = s[j]; s[j] = t;
      unsigned char k = s[(s[i] + s[j]) & 0xFF];

      unsigned char in = static_cast<unsigned char>((hexDigit(hexData[n]) << 4) | hexDigit(hexData[n + 1]));
      unsigned char byte = in ^ k;
      out.push_back(digits[byte >> 4]);
      out.push_back(digits[byte & 0xF]);
   }
   return out;
}

std::string modExpHex(const std::string &base, const std::string &exp, const std::string &mod)
{
   if (base.empty() || exp.empty() || mod.empty() || !isHex(base) || !isHex(exp) || !isHex(mod))
      return std::string();

   Limbs m = fromHex(mod);
   if (m.empty())
      return std::string();

   return toHex(modExpLimbs(fromHex(base), fromHex(exp), m));
}

std::string randomHex(unsigned bytes)
{
   static const char digits[] = "0123456789abcdef";
   std::string hex;
   for (unsigned i = 0; i < bytes; i++)
   {
      unsigned byte = randomWord() & 0xFF;
      hex.push_back(digits[byte >> 4]);
      hex.push_back(digits[byte & 0xF]);
   }
   size_t first = hex.find_first_not_of('0');
   return first == std::string::npos ? std::string("0") : hex.substr(first);
}

std::string utcTimestamp()
{
   return utcStamp();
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
// ---------------------------------------------------------------------------
// evaluateRuby: the Ruby statements the retail TribesNext scripts send to the
// Ruby interpreter, run here instead. The scripts use a small part of Ruby:
// assignments, method calls on the key, hash and hasher objects, string and
// integer arithmetic, and tsEval, which hands a TorqueScript statement back to
// the game. The library files (crypto.rb, certstore.rb) are sent through
// rubyEval as well. Their definitions are skipped, because the methods they
// define are built in here. Anything outside this subset is an error.

namespace
{
   // The auth server's public key: a 4096-bit modulus with exponent 3. This is
   // the key the retail client checks lookups against (t2dll.dll).
   const char kAuthModulusHex[] = "a2303d7c7d3ff28daa2dfd4f7fddcbb939aa461a3a298f22f4cbc8f87c6e584479861b1a638ea2daf87a18420f65b486cbe70453ce4f5f38a55b30026457eab3ef2716aa409d25cb8b809a9ef06e3bcdc5b37f0d975cca972601d6a6d4be10e8e5994708e878ab846caa58466eea79ccd1b49f9f06e4d6b335ba2b47b6dc81a04167a2c2fa2b9f847c1375cb6fef1a3c7ced04f750a9605fab584d2d2a4bbed6d41d4c2eeb5e223ac3bc6d8ac025f4b25bb1058998f768025baea18272a3bddab58f94a9cb4a14452eaf7a50812e012fc42feb5d986183da134f168b447e4da6e00c351bc679b098b78bfdf3e17efcd65ec3d2098a14426957db5e30fa01292961f3caf3aadb12aff45782dd9f8737953491c90ad4df8b76ef2559b4ef3bae957f964cf4c9ded3d2171c9d190ba5a6a079a3d75f2c583217db626bd4074a2559794b475a9c2384096aa2b4816d2e61c144d1de14164b77428a5329da3a4a8174b6a84d8733495ac6bc7efa981f23b4f401a6216e18771856721c74ff136c1cbe7449de0dff26c04f940d3ce31ef369e3b09932ffe7ffb347554bd2171dc5c79337a6d0dad0f8aa5f45bf054d0d0e5b73eaa83e6fdcaf4cbf2422697aa570823c682d76087b6815b0212c80e3ed550420a45f70533214619efc468548af45b6e73fec0acbae55b08c978c0c3de09c79a50626502c49b541b7bf002508cc5a8095";

   const char kPublicStore[] = "public.store";
   const char kPrivateStore[] = "private.store";

   struct RubyError
   {
      std::string message;
   };

   [[noreturn]] void rubyFail(const std::string &message)
   {
      throw RubyError{ message };
   }

   enum class RubyTokKind { End, Newline, Semi, Str, Int, Ident, Const, Global, Ivar, Op };

   struct RubyToken
   {
      RubyTokKind kind;
      std::string text;
      bool spaceBefore;
   };

   // Integers in the Ruby subset: signed, with a magnitude of any size.
   struct RubyInt
   {
      bool negative = false;
      Limbs mag;
   };

   struct RubyObject;

   struct RubyHash
   {
      std::vector<std::pair<std::string, std::string>> entries;
   };

   struct RubyValue
   {
      enum Kind { Nil, String, Integer, Hash, Object };
      Kind kind = Nil;
      std::string text;
      RubyInt number;
      std::shared_ptr<RubyHash> hash;
      std::shared_ptr<RubyObject> object;
   };

   struct RubyObject
   {
      enum Kind { ClassRef, Key, Sha1, Twister, Clock };
      Kind kind = ClassRef;
      std::string name;        // ClassRef: the constant's name
      RubyInt e, n, d;         // Key
      bool hasKey = false;
      bool isProtected = false;
      std::string buffer;      // Sha1: the text appended so far
      int64_t epoch = 0;       // Clock
   };

   // The global variables, shared by every rubyEval call, as in the interpreter.
   std::map<std::string, RubyValue> &rubyVariables()
   {
      static std::map<std::string, RubyValue> variables;
      return variables;
   }

   RubyValue readVariable(const std::string &name)
   {
      auto &variables = rubyVariables();
      auto found = variables.find(name);
      return found == variables.end() ? RubyValue() : found->second;
   }

   RubyValue valueString(const std::string &text)
   {
      RubyValue v;
      v.kind = RubyValue::String;
      v.text = text;
      return v;
   }

   RubyValue valueInt(const RubyInt &number)
   {
      RubyValue v;
      v.kind = RubyValue::Integer;
      v.number = number;
      return v;
   }

   RubyValue valueObject(std::shared_ptr<RubyObject> object)
   {
      RubyValue v;
      v.kind = RubyValue::Object;
      v.object = object;
      return v;
   }

   RubyValue valueHash(std::shared_ptr<RubyHash> hash)
   {
      RubyValue v;
      v.kind = RubyValue::Hash;
      v.hash = hash;
      return v;
   }

   std::string lowerAscii(std::string s)
   {
      for (char &c : s)
         c = char(std::tolower((unsigned char)c));
      return s;
   }

   std::string trimSpace(const std::string &s)
   {
      size_t first = s.find_first_not_of(" \t\r\n");
      if (first == std::string::npos)
         return std::string();
      size_t last = s.find_last_not_of(" \t\r\n");
      return s.substr(first, last - first + 1);
   }

   // The account name at the start of a store line: the text before the first tab.
   std::string storeKey(const std::string &line)
   {
      size_t tab = line.find('\t');
      return lowerAscii(tab == std::string::npos ? line : line.substr(0, tab));
   }

   // ----- integers ---------------------------------------------------------

   RubyInt makeInt(Limbs mag, bool negative)
   {
      trimLimbs(mag);
      RubyInt n;
      n.negative = negative && !mag.empty();
      n.mag = mag;
      return n;
   }

   RubyInt intFromInt64(int64_t v)
   {
      bool negative = v < 0;
      uint64_t u = negative ? uint64_t(-(v + 1)) + 1 : uint64_t(v);
      Limbs mag;
      while (u)
      {
         mag.push_back(uint32_t(u));
         u >>= 32;
      }
      return makeInt(mag, negative);
   }

   // Reads digits as a decimal number, stopping at the first non-digit, as Ruby's to_i does.
   Limbs limbsFromDecimal(const std::string &digits)
   {
      Limbs r;
      for (char c : digits)
      {
         if (c < '0' || c > '9')
            break;
         r = addLimbs(mulLimbs(r, Limbs(1, 10)), Limbs(1, uint32_t(c - '0')));
      }
      return r;
   }

   // Reads hex digits, stopping at the first non-hex digit, as Ruby's to_i(16) does.
   Limbs limbsFromHexPrefix(const std::string &digits)
   {
      size_t n = 0;
      while (n < digits.size() && hexDigit(digits[n]) >= 0)
         n++;
      return fromHex(digits.substr(0, n));
   }

   RubyInt intFromString(const std::string &text, int base)
   {
      size_t i = 0;
      bool negative = false;
      if (i < text.size() && (text[i] == '-' || text[i] == '+'))
      {
         negative = text[i] == '-';
         i++;
      }
      std::string digits = text.substr(i);
      Limbs mag = base == 16 ? limbsFromHexPrefix(digits) : limbsFromDecimal(digits);
      return makeInt(mag, negative);
   }

   std::string limbsToDecimal(const Limbs &m)
   {
      if (m.empty())
         return "0";

      const Limbs billion(1, 1000000000u);
      std::vector<uint32_t> chunks;
      Limbs cur = m;
      while (!cur.empty())
      {
         Limbs q, r;
         divModLimbs(cur, billion, q, r);
         chunks.push_back(r.empty() ? 0 : r[0]);
         cur = q;
      }

      std::string out = std::to_string(chunks.back());
      for (size_t i = chunks.size() - 1; i-- > 0; )
      {
         std::string part = std::to_string(chunks[i]);
         out += std::string(9 - part.size(), '0') + part;
      }
      return out;
   }

   std::string intToString(const RubyInt &n, int base)
   {
      std::string body = base == 16 ? toHex(n.mag) : limbsToDecimal(n.mag);
      return (n.negative ? "-" : "") + body;
   }

   RubyInt intAdd(const RubyInt &a, const RubyInt &b)
   {
      if (a.negative == b.negative)
         return makeInt(addLimbs(a.mag, b.mag), a.negative);
      if (cmpLimbs(a.mag, b.mag) >= 0)
         return makeInt(subLimbs(a.mag, b.mag), a.negative);
      return makeInt(subLimbs(b.mag, a.mag), b.negative);
   }

   RubyInt intNegate(const RubyInt &a)
   {
      return makeInt(a.mag, !a.negative);
   }

   // Ruby's %: the result takes the sign of the divisor, which must be positive here.
   RubyInt intMod(const RubyInt &a, const RubyInt &m)
   {
      if (m.mag.empty())
         rubyFail("divided by 0");
      if (m.negative)
         rubyFail("negative modulus is not supported");
      Limbs r = modLimbs(a.mag, m.mag);
      if (a.negative && !r.empty())
         r = subLimbs(m.mag, r);
      return makeInt(r, false);
   }

   RubyInt modExpInt(const RubyInt &base, const RubyInt &exp, const RubyInt &mod)
   {
      if (base.negative || exp.negative || mod.negative || mod.mag.empty())
         rubyFail("unsupported operands for modular exponentiation");
      return makeInt(modExpLimbs(base.mag, exp.mag, mod.mag), false);
   }

   // The UTC time in the form Ruby's Time#to_s gives: "YYYY-MM-DD HH:MM:SS UTC".
   std::string utcTextAt(int64_t epoch)
   {
      std::time_t when = std::time_t(epoch);
      std::tm utc = *std::gmtime(&when);
      char buffer[64];
      std::strftime(buffer, sizeof(buffer), "%Y-%m-%d %H:%M:%S UTC", &utc);
      return buffer;
   }

   // ----- the certificate stores ------------------------------------------

   // Ruby's hash held in a global variable, made empty the first time it is used.
   std::shared_ptr<RubyHash> storeHash(const std::string &name)
   {
      RubyValue &slot = rubyVariables()[name];
      if (slot.kind != RubyValue::Hash)
         slot = valueHash(std::make_shared<RubyHash>());
      return slot.hash;
   }

   void hashSet(RubyHash &hash, const std::string &key, const std::string &value)
   {
      for (auto &entry : hash.entries)
      {
         if (entry.first == key)
         {
            entry.second = value;
            return;
         }
      }
      hash.entries.emplace_back(key, value);
   }

   // A missing store file is an empty store, so a first login can still start.
   void loadStoreFile(const char *path, const std::string &variable)
   {
      std::ifstream in(path, std::ios::binary);
      if (!in)
         return;

      std::shared_ptr<RubyHash> hash = storeHash(variable);
      std::string line;
      while (std::getline(in, line))
      {
         std::string key = storeKey(line);
         if (!key.empty())
            hashSet(*hash, key, trimSpace(line));
      }
   }

   void appendStoreLine(const char *path, const std::string &text)
   {
      std::ofstream out(path, std::ios::binary | std::ios::app);
      out << text;
   }

   // The account names in the public store, tab-separated, in the order they were added.
   std::string storedAccountNames()
   {
      std::string list;
      std::shared_ptr<RubyHash> certs = storeHash("$accCerts");
      for (const auto &entry : certs->entries)
      {
         if (!list.empty())
            list += '\t';
         list += entry.second.substr(0, entry.second.find('\t'));
      }
      return list;
   }

   void addStoredAccount(const std::string &publicLine, const std::string &privateLine)
   {
      std::string key = storeKey(publicLine);
      hashSet(*storeHash("$accCerts"), key, publicLine);
      hashSet(*storeHash("$accPrivateKeys"), key, privateLine);
      appendStoreLine(kPublicStore, publicLine + "\r\n");
      appendStoreLine(kPrivateStore, privateLine + "\r\n");
   }

   // ----- tokens -----------------------------------------------------------

   bool isIdentStart(char c)
   {
      return std::isalpha((unsigned char)c) || c == '_';
   }

   bool isIdentChar(char c)
   {
      return std::isalnum((unsigned char)c) || c == '_';
   }

   // Reads one backslash escape inside a string literal. Single-quoted strings
   // only have \' and \\; double-quoted ones have the usual letter escapes.
   bool stringEscape(char quote, char next, char &out)
   {
      if (quote == '\'')
      {
         if (next == '\'' || next == '\\')
         {
            out = next;
            return true;
         }
         return false;
      }
      switch (next)
      {
         case 'n': out = '\n'; return true;
         case 't': out = '\t'; return true;
         case 'r': out = '\r'; return true;
         case '"': out = '"'; return true;
         case '\\': out = '\\'; return true;
         default: return false;
      }
   }

   std::vector<RubyToken> tokenizeRuby(const std::string &src)
   {
      std::vector<RubyToken> out;
      bool space = false;
      int nesting = 0;
      size_t i = 0;

      auto push = [&](RubyTokKind kind, const std::string &text) {
         out.push_back(RubyToken{ kind, text, space });
         space = false;
      };

      while (i < src.size())
      {
         char c = src[i];
         if (c == ' ' || c == '\t' || c == '\r')
         {
            space = true;
            i++;
         }
         else if (c == '\n')
         {
            // a newline inside brackets carries on the statement
            if (nesting == 0)
               push(RubyTokKind::Newline, "\n");
            else
               space = true;
            i++;
         }
         else if (c == '#')
         {
            while (i < src.size() && src[i] != '\n')
               i++;
         }
         else if (c == ';')
         {
            push(RubyTokKind::Semi, ";");
            i++;
         }
         else if (c == '\'' || c == '"')
         {
            std::string text;
            i++;
            while (true)
            {
               if (i >= src.size())
                  rubyFail("unterminated string");
               char s = src[i];
               if (s == c)
               {
                  i++;
                  break;
               }
               if (s == '\\' && i + 1 < src.size())
               {
                  char escaped;
                  if (stringEscape(c, src[i + 1], escaped))
                  {
                     text.push_back(escaped);
                     i += 2;
                     continue;
                  }
               }
               text.push_back(s);
               i++;
            }
            push(RubyTokKind::Str, text);
         }
         else if (std::isdigit((unsigned char)c))
         {
            std::string digits;
            while (i < src.size() && (std::isdigit((unsigned char)src[i]) || src[i] == '_'))
            {
               if (src[i] != '_')
                  digits.push_back(src[i]);
               i++;
            }
            push(RubyTokKind::Int, digits);
         }
         else if (c == '$' || c == '@')
         {
            size_t start = i++;
            while (i < src.size() && isIdentChar(src[i]))
               i++;
            push(c == '$' ? RubyTokKind::Global : RubyTokKind::Ivar, src.substr(start, i - start));
         }
         else if (isIdentStart(c))
         {
            size_t start = i;
            while (i < src.size() && isIdentChar(src[i]))
               i++;
            RubyTokKind kind = std::isupper((unsigned char)c) ? RubyTokKind::Const : RubyTokKind::Ident;
            push(kind, src.substr(start, i - start));
         }
         else
         {
            if (c == '(' || c == '[' || c == '{')
               nesting++;
            else if ((c == ')' || c == ']' || c == '}') && nesting > 0)
               nesting--;
            push(RubyTokKind::Op, std::string(1, c));
            i++;
         }
      }
      push(RubyTokKind::End, "");
      return out;
   }

   // ----- evaluation -------------------------------------------------------

   RubyValue callFunction(const std::string &name, const std::vector<RubyValue> &args);
   RubyValue callMethod(const RubyValue &receiver, const std::string &name, const std::vector<RubyValue> &args);

   void expectArgs(const std::string &method, const std::vector<RubyValue> &args, size_t count)
   {
      if (args.size() != count)
         rubyFail("wrong number of arguments calling '" + method + "'");
   }

   const RubyInt &intArg(const RubyValue &value, const std::string &method)
   {
      if (value.kind != RubyValue::Integer)
         rubyFail("wrong argument type for '" + method + "' (expected Integer)");
      return value.number;
   }

   const std::string &stringArg(const RubyValue &value, const std::string &method)
   {
      if (value.kind != RubyValue::String)
         rubyFail("wrong argument type for '" + method + "' (expected String)");
      return value.text;
   }

   RubyValue indexValue(const RubyValue &receiver, const RubyValue &key)
   {
      if (receiver.kind != RubyValue::Hash)
         rubyFail("undefined method '[]'");
      std::string name = stringArg(key, "[]");
      for (const auto &entry : receiver.hash->entries)
      {
         if (entry.first == name)
            return valueString(entry.second);
      }
      return RubyValue();
   }

   RubyValue binaryOp(const std::string &op, const RubyValue &left, const RubyValue &right)
   {
      if (op == "+" && left.kind == RubyValue::String && right.kind == RubyValue::String)
         return valueString(left.text + right.text);
      if (left.kind == RubyValue::Integer && right.kind == RubyValue::Integer)
      {
         if (op == "+")
            return valueInt(intAdd(left.number, right.number));
         if (op == "-")
            return valueInt(intAdd(left.number, intNegate(right.number)));
         if (op == "%")
            return valueInt(intMod(left.number, right.number));
      }
      if (op == "+")
         rubyFail("no implicit conversion into String or Integer");
      rubyFail("unsupported operator '" + op + "'");
   }

   // What puts prints for a value.
   std::string displayText(const RubyValue &value)
   {
      switch (value.kind)
      {
         case RubyValue::String: return value.text;
         case RubyValue::Integer: return intToString(value.number, 10);
         case RubyValue::Nil: return std::string();
         default: rubyFail("cannot print this value");
      }
   }

   RubyValue classValue(const std::string &name)
   {
      auto object = std::make_shared<RubyObject>();
      object->kind = RubyObject::ClassRef;
      object->name = name;
      return valueObject(object);
   }

   RubyValue newObjectOf(const std::string &className)
   {
      if (className == "Hash")
         return valueHash(std::make_shared<RubyHash>());

      auto object = std::make_shared<RubyObject>();
      if (className == "RSAKey")
         object->kind = RubyObject::Key;
      else if (className == "SHA1Pure")
         object->kind = RubyObject::Sha1;
      else if (className == "MersenneTwister")
         object->kind = RubyObject::Twister;
      else if (className == "Time")
      {
         object->kind = RubyObject::Clock;
         object->epoch = int64_t(std::time(nullptr));
      }
      else
         rubyFail("uninitialized constant " + className);
      return valueObject(object);
   }

   // RSAKey.generate: the same key the scripts used to make in Ruby, as e, n and d.
   void generateKey(RubyObject &key, const RubyInt &bits)
   {
      if (bits.negative || bits.mag.size() > 1)
         rubyFail("unsupported key size");
      unsigned size = bits.mag.empty() ? 0 : bits.mag[0];

      std::string text = generateKeyHex(size);
      if (text.empty())
         rubyFail("key generation failed");

      size_t firstTab = text.find('\t');
      size_t secondTab = text.find('\t', firstTab + 1);
      if (firstTab == std::string::npos || secondTab == std::string::npos)
         rubyFail("key generation failed");

      key.e = intFromString(text.substr(0, firstTab), 16);
      key.n = intFromString(text.substr(firstTab + 1, secondTab - firstTab - 1), 16);
      key.d = intFromString(text.substr(secondTab + 1), 16);
      key.hasKey = true;
   }

   RubyValue objectMethod(RubyObject &object, const std::string &name, const std::vector<RubyValue> &args)
   {
      switch (object.kind)
      {
         case RubyObject::ClassRef:
            if (name == "new")
            {
               expectArgs(name, args, 0);
               return newObjectOf(object.name);
            }
            if (name == "now" && object.name == "Time")
               return newObjectOf("Time");
            break;

         case RubyObject::Key:
            if (name == "e" || name == "n" || name == "d")
            {
               expectArgs(name, args, 0);
               if (!object.hasKey || (name == "d" && object.isProtected))
                  return RubyValue();
               return valueInt(name == "e" ? object.e : name == "n" ? object.n : object.d);
            }
            if (name == "e=" || name == "n=" || name == "d=")
            {
               expectArgs(name, args, 1);
               const RubyInt &value = intArg(args[0], name);
               if (name == "e=") object.e = value;
               else if (name == "n=") object.n = value;
               else object.d = value;
               object.hasKey = true;
               return RubyValue();
            }
            if (name == "twister" || name == "twister=")
               return RubyValue();
            if (name == "protect")
            {
               expectArgs(name, args, 0);
               object.isProtected = true;
               return RubyValue();
            }
            if (name == "generate")
            {
               expectArgs(name, args, 1);
               generateKey(object, intArg(args[0], name));
               return RubyValue();
            }
            if (name == "decrypt" || name == "encrypt")
            {
               expectArgs(name, args, 1);
               if (!object.hasKey)
                  rubyFail("the key has no values");
               const RubyInt &message = intArg(args[0], name);
               const RubyInt &exponent = name == "decrypt" ? object.d : object.e;
               return valueInt(modExpInt(message, exponent, object.n));
            }
            break;

         case RubyObject::Sha1:
            if (name == "prepare")
            {
               expectArgs(name, args, 0);
               object.buffer.clear();
               return RubyValue();
            }
            if (name == "append")
            {
               expectArgs(name, args, 1);
               object.buffer += stringArg(args[0], name);
               return RubyValue();
            }
            if (name == "hexdigest")
            {
               expectArgs(name, args, 0);
               return valueString(sha1Hex(object.buffer));
            }
            break;

         case RubyObject::Twister:
            if (name == "seedgen")
               return RubyValue();
            if (name == "randomnumber")
            {
               expectArgs(name, args, 1);
               const RubyInt &bits = intArg(args[0], name);
               if (bits.negative || bits.mag.size() > 1)
                  rubyFail("unsupported bit count");
               unsigned count = bits.mag.empty() ? 0 : bits.mag[0];
               return valueInt(makeInt(randomBits(count, false), false));
            }
            break;

         case RubyObject::Clock:
            if (name == "to_i")
            {
               expectArgs(name, args, 0);
               return valueInt(intFromInt64(object.epoch));
            }
            if (name == "getutc")
            {
               expectArgs(name, args, 0);
               return valueObject(std::make_shared<RubyObject>(object));
            }
            if (name == "to_s")
            {
               expectArgs(name, args, 0);
               return valueString(utcTextAt(object.epoch));
            }
            break;
      }
      rubyFail("undefined method '" + name + "'");
   }

   // The base argument of to_s and to_i: one argument, a small integer.
   int baseArg(const std::vector<RubyValue> &args, const std::string &method)
   {
      expectArgs(method, args, 1);
      const RubyInt &base = intArg(args[0], method);
      if (base.negative || base.mag.size() > 1)
         rubyFail("unsupported base");
      return base.mag.empty() ? 0 : int(base.mag[0]);
   }

   RubyValue stringMethod(const std::string &text, const std::string &name, const std::vector<RubyValue> &args)
   {
      if (name == "to_s")
      {
         expectArgs(name, args, 0);
         return valueString(text);
      }
      if (name == "to_i")
      {
         int base = args.empty() ? 10 : baseArg(args, name);
         if (base != 10 && base != 16)
            rubyFail("unsupported base for to_i");
         return valueInt(intFromString(text, base));
      }
      if (name == "downcase")
      {
         expectArgs(name, args, 0);
         return valueString(lowerAscii(text));
      }
      rubyFail("undefined method '" + name + "' for String");
   }

   RubyValue integerMethod(const RubyInt &number, const std::string &name, const std::vector<RubyValue> &args)
   {
      if (name == "to_s")
      {
         int base = args.empty() ? 10 : baseArg(args, name);
         if (base != 10 && base != 16)
            rubyFail("unsupported base for to_s");
         return valueString(intToString(number, base));
      }
      if (name == "to_i")
      {
         expectArgs(name, args, 0);
         return valueInt(number);
      }
      rubyFail("undefined method '" + name + "' for Integer");
   }

   RubyValue callMethod(const RubyValue &receiver, const std::string &name, const std::vector<RubyValue> &args)
   {
      switch (receiver.kind)
      {
         case RubyValue::String:
            return stringMethod(receiver.text, name, args);
         case RubyValue::Integer:
            return integerMethod(receiver.number, name, args);
         case RubyValue::Nil:
            if (name == "to_s")
            {
               expectArgs(name, args, 0);
               return valueString(std::string());
            }
            break;
         case RubyValue::Object:
            return objectMethod(*receiver.object, name, args);
         default:
            break;
      }
      rubyFail("undefined method '" + name + "'");
   }

   RubyValue callFunction(const std::string &name, const std::vector<RubyValue> &args)
   {
      if (name == "rand")
      {
         expectArgs(name, args, 1);
         const RubyInt &limit = intArg(args[0], name);
         if (limit.negative)
            rubyFail("invalid argument for rand");
         if (limit.mag.empty())
            return valueInt(RubyInt());
         return valueInt(makeInt(randomBelow(limit.mag), false));
      }
      if (name == "puts")
      {
         for (const RubyValue &arg : args)
            Con::printf("%s", displayText(arg).c_str());
         return RubyValue();
      }
      if (name == "tsEval")
      {
         // hands the TorqueScript statement to the game
         expectArgs(name, args, 1);
         Con::evaluate(stringArg(args[0], name).c_str(), false, nullptr);
         return RubyValue();
      }
      if (name == "certstore_loadAccounts")
      {
         expectArgs(name, args, 0);
         loadStoreFile(kPublicStore, "$accCerts");
         loadStoreFile(kPrivateStore, "$accPrivateKeys");
         return RubyValue();
      }
      if (name == "certstore_addAccount")
      {
         expectArgs(name, args, 2);
         addStoredAccount(stringArg(args[0], name), stringArg(args[1], name));
         return RubyValue();
      }
      if (name == "certstore_listAccounts")
      {
         expectArgs(name, args, 0);
         return valueString(storedAccountNames());
      }
      if (name == "rsa_mod_exp")
      {
         expectArgs(name, args, 3);
         return valueInt(modExpInt(intArg(args[0], name), intArg(args[1], name), intArg(args[2], name)));
      }
      if (name == "t2csri_verify_auth_signature")
      {
         // the auth server's signature: the signed value, raised to the public exponent
         expectArgs(name, args, 1);
         RubyInt signature = intFromString(stringArg(args[0], name), 16);
         RubyInt modulus = intFromString(kAuthModulusHex, 16);
         return valueInt(modExpInt(signature, intFromInt64(3), modulus));
      }
      rubyFail("unsupported function '" + name + "'");
   }

   // ----- parsing ----------------------------------------------------------

   bool isBlockOpener(const std::string &word)
   {
      return word == "def" || word == "class" || word == "module" || word == "do" ||
             word == "if" || word == "unless" || word == "while" || word == "until" ||
             word == "begin" || word == "case";
   }

   class RubyParser
   {
   public:
      explicit RubyParser(std::vector<RubyToken> tokens) : t(std::move(tokens)) {}

      void run()
      {
         while (true)
         {
            skipSeparators();
            if (cur().kind == RubyTokKind::End)
               return;
            statement();
         }
      }

   private:
      std::vector<RubyToken> t;
      size_t p = 0;

      const RubyToken &cur() const { return t[p]; }

      const RubyToken &ahead(size_t k) const
      {
         return t[std::min(p + k, t.size() - 1)];
      }

      void advance()
      {
         if (p + 1 < t.size())
            p++;
      }

      static bool isOp(const RubyToken &tok, const char *text)
      {
         return tok.kind == RubyTokKind::Op && tok.text == text;
      }

      void expectOp(const char *text)
      {
         if (!isOp(cur(), text))
            rubyFail(std::string("syntax error: expected '") + text + "' near '" + cur().text + "'");
         advance();
      }

      void skipNewlines()
      {
         while (cur().kind == RubyTokKind::Newline)
            advance();
      }

      void skipSeparators()
      {
         while (cur().kind == RubyTokKind::Newline || cur().kind == RubyTokKind::Semi)
            advance();
      }

      std::string identName()
      {
         if (cur().kind != RubyTokKind::Ident)
            rubyFail("syntax error: expected a method name near '" + cur().text + "'");
         std::string name = cur().text;
         advance();
         return name;
      }

      // The arguments in parentheses after a method or function name, if any.
      std::vector<RubyValue> optionalArgs()
      {
         std::vector<RubyValue> args;
         if (!isOp(cur(), "("))
            return args;
         advance();
         skipNewlines();
         if (!isOp(cur(), ")"))
         {
            args.push_back(expression());
            skipNewlines();
            while (isOp(cur(), ","))
            {
               advance();
               skipNewlines();
               args.push_back(expression());
               skipNewlines();
            }
         }
         expectOp(")");
         return args;
      }

      // def, class and module are skipped with their bodies: the methods they
      // define are built in.
      void skipDefinition()
      {
         int depth = 0;
         do
         {
            if (cur().kind == RubyTokKind::End)
               rubyFail("unterminated definition");
            if (cur().kind == RubyTokKind::Ident)
            {
               if (isBlockOpener(cur().text))
                  depth++;
               else if (cur().text == "end")
                  depth--;
            }
            advance();
         } while (depth > 0);
      }

      bool hasAssignment() const
      {
         int depth = 0;
         for (size_t k = p; k < t.size(); k++)
         {
            const RubyToken &tok = t[k];
            if (tok.kind == RubyTokKind::End)
               return false;
            if (depth == 0 && (tok.kind == RubyTokKind::Newline || tok.kind == RubyTokKind::Semi))
               return false;
            if (tok.kind == RubyTokKind::Op)
            {
               if (tok.text == "(" || tok.text == "[")
                  depth++;
               else if (tok.text == ")" || tok.text == "]")
                  depth--;
               else if (tok.text == "=" && depth == 0)
                  return true;
            }
         }
         return false;
      }

      // A call with no parentheses: an identifier, a space, then an argument.
      bool isCommandCall() const
      {
         const RubyToken &tok = cur();
         if (tok.kind != RubyTokKind::Ident || tok.text == "nil")
            return false;
         const RubyToken &next = ahead(1);
         if (!next.spaceBefore)
            return false;
         // "puts -3" and "puts (x)" pass an argument; "a - 3" subtracts
         if (next.kind == RubyTokKind::Op)
         {
            if (next.text == "(")
               return true;
            return next.text == "-" && !ahead(2).spaceBefore;
         }
         switch (next.kind)
         {
            case RubyTokKind::Str:
            case RubyTokKind::Int:
            case RubyTokKind::Global:
            case RubyTokKind::Ident:
            case RubyTokKind::Const:
            case RubyTokKind::Ivar:
               return true;
            default:
               return false;
         }
      }

      void commandCall()
      {
         std::string name = cur().text;
         advance();
         std::vector<RubyValue> args;
         args.push_back(expression());
         while (isOp(cur(), ","))
         {
            advance();
            skipNewlines();
            args.push_back(expression());
         }
         callFunction(name, args);
      }

      // target = value, where the target is a variable, a method's setter
      // (obj.name = value) or a hash entry (obj[key] = value).
      void assignment()
      {
         RubyValue base;
         std::string variable;
         bool isVariable = false;

         const RubyToken first = cur();
         if (first.kind == RubyTokKind::Global || first.kind == RubyTokKind::Ident)
         {
            variable = first.text;
            isVariable = true;
            base = readVariable(variable);
            advance();
         }
         else if (first.kind == RubyTokKind::Const)
         {
            base = classValue(first.text);
            advance();
         }
         else if (isOp(first, "("))
         {
            advance();
            base = expression();
            expectOp(")");
         }
         else
            rubyFail("syntax error near '" + first.text + "'");

         enum { Plain, Setter, Index } kind = Plain;
         RubyValue receiver;
         std::string member;
         RubyValue key;

         while (true)
         {
            if (isOp(cur(), "."))
            {
               advance();
               std::string name = identName();
               isVariable = false;
               if (isOp(cur(), "="))
               {
                  advance();
                  kind = Setter;
                  receiver = base;
                  member = name;
                  break;
               }
               base = callMethod(base, name, optionalArgs());
            }
            else if (isOp(cur(), "["))
            {
               advance();
               skipNewlines();
               RubyValue index = expression();
               skipNewlines();
               expectOp("]");
               isVariable = false;
               if (isOp(cur(), "="))
               {
                  advance();
                  kind = Index;
                  receiver = base;
                  key = index;
                  break;
               }
               base = indexValue(base, index);
            }
            else
               break;
         }

         if (kind == Plain)
         {
            if (!isVariable)
               rubyFail("syntax error: nothing to assign to");
            expectOp("=");
         }

         RubyValue value = expression();
         switch (kind)
         {
            case Plain:
               rubyVariables()[variable] = value;
               break;
            case Setter:
               callMethod(receiver, member + "=", std::vector<RubyValue>{ value });
               break;
            case Index:
               if (receiver.kind != RubyValue::Hash)
                  rubyFail("undefined method '[]='");
               hashSet(*receiver.hash, stringArg(key, "[]="), stringArg(value, "[]="));
               break;
         }
      }

      void statement()
      {
         const RubyToken &tok = cur();
         if (tok.kind == RubyTokKind::Ident && (tok.text == "def" || tok.text == "class" || tok.text == "module"))
            skipDefinition();
         else if (hasAssignment())
            assignment();
         else if (isCommandCall())
            commandCall();
         else
            expression();

         if (cur().kind != RubyTokKind::Newline && cur().kind != RubyTokKind::Semi && cur().kind != RubyTokKind::End)
            rubyFail("syntax error near '" + cur().text + "'");
      }

      RubyValue expression()
      {
         RubyValue left = multiplicative();
         while (true)
         {
            if (!isOp(cur(), "+") && !isOp(cur(), "-"))
               return left;
            std::string op = cur().text;
            advance();
            skipNewlines();
            left = binaryOp(op, left, multiplicative());
         }
      }

      RubyValue multiplicative()
      {
         RubyValue left = unary();
         while (isOp(cur(), "%"))
         {
            advance();
            skipNewlines();
            left = binaryOp("%", left, unary());
         }
         return left;
      }

      RubyValue unary()
      {
         if (isOp(cur(), "-"))
         {
            advance();
            RubyValue operand = unary();
            if (operand.kind != RubyValue::Integer)
               rubyFail("undefined method '-@'");
            return valueInt(intNegate(operand.number));
         }
         return postfix();
      }

      RubyValue postfix()
      {
         RubyValue value = primary();
         while (true)
         {
            if (isOp(cur(), "."))
            {
               advance();
               std::string name = identName();
               value = callMethod(value, name, optionalArgs());
            }
            else if (isOp(cur(), "["))
            {
               advance();
               skipNewlines();
               RubyValue index = expression();
               skipNewlines();
               expectOp("]");
               value = indexValue(value, index);
            }
            else
               return value;
         }
      }

      RubyValue primary()
      {
         const RubyToken tok = cur();
         switch (tok.kind)
         {
            case RubyTokKind::Str:
               advance();
               return valueString(tok.text);
            case RubyTokKind::Int:
               advance();
               return valueInt(makeInt(limbsFromDecimal(tok.text), false));
            case RubyTokKind::Global:
               advance();
               return readVariable(tok.text);
            case RubyTokKind::Ivar:
               // instance variables only occur inside skipped definitions
               advance();
               return RubyValue();
            case RubyTokKind::Const:
               advance();
               return classValue(tok.text);
            case RubyTokKind::Ident:
               advance();
               if (tok.text == "nil")
                  return RubyValue();
               if (isOp(cur(), "("))
                  return callFunction(tok.text, optionalArgs());
               // a name that is not a variable is a call with no arguments, as in Ruby
               if (rubyVariables().count(tok.text))
                  return readVariable(tok.text);
               return callFunction(tok.text, std::vector<RubyValue>());
            case RubyTokKind::Op:
               if (tok.text == "(")
               {
                  advance();
                  skipNewlines();
                  RubyValue value = expression();
                  skipNewlines();
                  expectOp(")");
                  return value;
               }
               break;
            default:
               break;
         }
         rubyFail("syntax error near '" + tok.text + "'");
      }
   };
}

bool evaluateRuby(const std::string &source, std::string &error)
{
   try
   {
      RubyParser(tokenizeRuby(source)).run();
      return true;
   }
   catch (const RubyError &failure)
   {
      error = failure.message;
      return false;
   }
}

std::string accountKeyDecryptHex(const std::string &message)
{
   if (message.empty() || !isHex(message))
      return std::string();

   // the key is only read here, never handed to the scripts
   auto found = rubyVariables().find("$accountKey");
   if (found == rubyVariables().end() || found->second.kind != RubyValue::Object || !found->second.object)
      return std::string();
   const RubyObject &key = *found->second.object;
   if (key.kind != RubyObject::Key || !key.hasKey || key.n.mag.empty())
      return std::string();

   return intToString(modExpInt(intFromString(message, 16), key.d, key.n), 16);
}

}

// ---------------------------------------------------------------------------
// Torque bindings. The TribesNext scripts call these in place of the Ruby code
// the retail scripts loaded.

namespace
{
   const char *returnString(const std::string &s)
   {
      char *buffer = Con::getReturnBuffer(s.size() + 1);
      std::memcpy(buffer, s.c_str(), s.size() + 1);
      return buffer;
   }
}

// tnSha1(string): SHA-1 of the string's bytes, as 40 lowercase hex digits.
ConsoleFunction( tnSha1, const char*, 2, 2, "tnSha1(string data)"
   "@brief SHA-1 of a string, as lowercase hex, for the TribesNext scripts.")
{
   return returnString(TribesNext::sha1Hex(argv[1]));
}

// tnRc4Hex(key, hex): RC4 over the bytes of hex, keyed by the characters of key.
ConsoleFunction( tnRc4Hex, const char*, 3, 3, "tnRc4Hex(string key, string hex)"
   "@brief RC4 with the TribesNext keystream discard, over hex-encoded bytes.")
{
   return returnString(TribesNext::rc4Hex(argv[1], argv[2]));
}

// tnModExpHex(base, exp, mod): base^exp mod mod, all hex. Used for RSA.
ConsoleFunction( tnModExpHex, const char*, 4, 4, "tnModExpHex(hex base, hex exp, hex mod)"
   "@brief Modular exponentiation of hex numbers, for the TribesNext RSA steps.")
{
   return returnString(TribesNext::modExpHex(argv[1], argv[2], argv[3]));
}

// tnRandomHex(bytes): a random number of that many bytes, as lowercase hex.
ConsoleFunction( tnRandomHex, const char*, 2, 2, "tnRandomHex(int bytes)"
   "@brief A random number of the given byte count, as lowercase hex.")
{
   return returnString(TribesNext::randomHex((unsigned)dAtoi(argv[1])));
}

// tnUtcTimestamp(): the current UTC time as "YYYY-MM-DD HH:MM:SS UTC".
ConsoleFunction( tnUtcTimestamp, const char*, 1, 1, "tnUtcTimestamp()"
   "@brief The current UTC time in the form the TribesNext account server expects.")
{
   return returnString(TribesNext::utcTimestamp());
}

// tnGenerateKey(bits): an RSA key as "e<TAB>n<TAB>d" in hex. Returns "" if the
// size is out of range. Slow for large keys.
ConsoleFunction( tnGenerateKey, const char*, 2, 2, "tnGenerateKey(int bits)"
   "@brief Generate an RSA key for a TribesNext account: returns e, n and d as hex, tab-separated.")
{
   return returnString(TribesNext::generateKeyHex((unsigned)dAtoi(argv[1])));
}

// tnAccountDecrypt(hex): the private-key operation with the account the login
// screen loaded. The join handshake uses it, so the private exponent never reaches
// the scripts. Returns "" when no account is loaded.
ConsoleFunction( tnAccountDecrypt, const char*, 2, 2, "tnAccountDecrypt(hex message)"
   "@brief The RSA private-key operation on a hex message, with the logged-in account's key.")
{
   return returnString(TribesNext::accountKeyDecryptHex(argv[1]));
}

// rubyEval(ruby): runs the Ruby statements the TribesNext scripts send, in place
// of the Ruby interpreter they used to load. See evaluateRuby.
ConsoleFunction( rubyEval, void, 2, 2, "rubyEval(string ruby)"
   "@brief Runs the Ruby statements the TribesNext scripts send, without Ruby.")
{
   std::string error;
   if (!TribesNext::evaluateRuby(argv[1], error))
      Con::errorf(ConsoleLogEntry::General, "rubyEval: %s", error.c_str());
}
