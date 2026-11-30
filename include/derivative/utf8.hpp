// Splitting code point ranges into sequences of byte ranges.
#pragma once
#include <cstdint>
#include <string_view>
#include <vector>

#include "derivative/charset.hpp"

namespace derivative {

struct Utf8Seq {
  int n = 0;
  std::uint8_t lo[4] = {}, hi[4] = {};
};

constexpr int utf8_encode(std::uint32_t c, std::uint8_t* out) {
  if (c < 0x80) {
    out[0] = static_cast<std::uint8_t>(c);
    return 1;
  }
  if (c < 0x800) {
    out[0] = static_cast<std::uint8_t>(0xC0 | (c >> 6));
    out[1] = static_cast<std::uint8_t>(0x80 | (c & 63));
    return 2;
  }
  if (c < 0x10000) {
    out[0] = static_cast<std::uint8_t>(0xE0 | (c >> 12));
    out[1] = static_cast<std::uint8_t>(0x80 | ((c >> 6) & 63));
    out[2] = static_cast<std::uint8_t>(0x80 | (c & 63));
    return 3;
  }
  out[0] = static_cast<std::uint8_t>(0xF0 | (c >> 18));
  out[1] = static_cast<std::uint8_t>(0x80 | ((c >> 12) & 63));
  out[2] = static_cast<std::uint8_t>(0x80 | ((c >> 6) & 63));
  out[3] = static_cast<std::uint8_t>(0x80 | (c & 63));
  return 4;
}

// Decodes one code point. Returns its length, or 0 if the bytes are not valid.
constexpr int utf8_decode(std::string_view s, std::size_t at, std::uint32_t& cp) {
  const auto byte = [&](std::size_t i) { return static_cast<std::uint8_t>(s[i]); };
  if (at >= s.size()) return 0;
  const std::uint32_t b0 = byte(at);
  if (b0 < 0x80) {
    cp = b0;
    return 1;
  }
  const int n = b0 >= 0xF0 ? 4 : b0 >= 0xE0 ? 3 : b0 >= 0xC2 ? 2 : 0;
  if (n == 0 || b0 > 0xF4 || at + static_cast<std::size_t>(n) > s.size()) return 0;
  cp = b0 & (0xFFu >> (n + 1));
  for (int i = 1; i < n; ++i) {
    const std::uint32_t b = byte(at + static_cast<std::size_t>(i));
    if ((b & 0xC0) != 0x80) return 0;
    cp = cp << 6 | (b & 63);
  }
  const std::uint32_t least = n == 2 ? 0x80 : n == 3 ? 0x800 : 0x10000;
  if (cp < least || cp > max_code_point || (cp >= 0xD800 && cp <= 0xDFFF)) return 0;
  return n;
}

constexpr bool utf8_boundary(std::string_view s, std::size_t at) {
  return at == 0 || at >= s.size() || (static_cast<std::uint8_t>(s[at]) & 0xC0) != 0x80;
}

constexpr void utf8_split(std::uint32_t lo, std::uint32_t hi, std::vector<Utf8Seq>& out) {
  if (lo > hi) return;
  for (std::uint32_t edge : {0x7Fu, 0x7FFu, 0xFFFFu}) {
    if (lo <= edge && hi > edge) {
      utf8_split(lo, edge, out);
      utf8_split(edge + 1, hi, out);
      return;
    }
  }
  if (hi >= 0x80) {
    for (int i = 1; i < 4; ++i) {
      const std::uint32_t m = (1u << (6 * i)) - 1;
      if ((lo & ~m) != (hi & ~m)) {
        if (lo & m) {
          utf8_split(lo, lo | m, out);
          utf8_split((lo | m) + 1, hi, out);
          return;
        }
        if ((hi & m) != m) {
          utf8_split(lo, (hi & ~m) - 1, out);
          utf8_split(hi & ~m, hi, out);
          return;
        }
      }
    }
  }
  Utf8Seq s;
  s.n = utf8_encode(lo, s.lo);
  utf8_encode(hi, s.hi);
  out.push_back(s);
}

// Sequences come out in lexicographic order. Two sequences that share a first
// byte share the whole first range, so grouping by first range gives a trie.
constexpr std::vector<Utf8Seq> utf8_sequences(const CodeSet& set) {
  std::vector<Utf8Seq> out;
  for (const auto& r : set.ranges()) utf8_split(r.lo, r.hi, out);
  return out;
}

}  // namespace derivative
