// Code point sets and byte sets. Everything here is usable at compile time.
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace derivative {

inline constexpr std::uint32_t max_code_point = 0x10FFFF;

struct CodeRange {
  std::uint32_t lo = 0, hi = 0;
  constexpr bool operator==(const CodeRange&) const = default;
};

// Sorted, disjoint, non-adjacent ranges of Unicode scalar values.
class CodeSet {
 public:
  constexpr CodeSet() = default;
  constexpr void add(std::uint32_t lo, std::uint32_t hi) {
    if (lo <= hi) ranges_.push_back({lo, hi});
  }
  constexpr void add(const CodeSet& o) {
    for (const auto& r : o.ranges_) ranges_.push_back(r);
  }
  // Restores the invariant after a batch of add() calls. Surrogates are removed
  // because they cannot be encoded in UTF-8.
  constexpr void normalise() {
    std::sort(ranges_.begin(), ranges_.end(), [](const CodeRange& a, const CodeRange& b) {
      return a.lo < b.lo || (a.lo == b.lo && a.hi < b.hi);
    });
    std::vector<CodeRange> merged;
    for (const auto& r : ranges_) {
      if (!merged.empty() && r.lo <= merged.back().hi + 1) {
        if (r.hi > merged.back().hi) merged.back().hi = r.hi;
      } else {
        merged.push_back(r);
      }
    }
    ranges_.clear();
    for (const auto& r : merged) {
      if (r.hi < 0xD800 || r.lo > 0xDFFF) {
        ranges_.push_back(r);
        continue;
      }
      if (r.lo < 0xD800) ranges_.push_back({r.lo, 0xD7FF});
      if (r.hi > 0xDFFF) ranges_.push_back({0xE000, r.hi});
    }
  }
  constexpr CodeSet complement() const {
    CodeSet out;
    std::uint32_t next = 0;
    for (const auto& r : ranges_) {
      if (r.lo > next) out.ranges_.push_back({next, r.lo - 1});
      next = r.hi + 1;
    }
    if (next <= max_code_point) out.ranges_.push_back({next, max_code_point});
    out.normalise();
    return out;
  }
  constexpr CodeSet intersect(const CodeSet& o) const {
    CodeSet out;
    std::size_t i = 0, j = 0;
    while (i < ranges_.size() && j < o.ranges_.size()) {
      const std::uint32_t lo = std::max(ranges_[i].lo, o.ranges_[j].lo);
      const std::uint32_t hi = std::min(ranges_[i].hi, o.ranges_[j].hi);
      if (lo <= hi) out.ranges_.push_back({lo, hi});
      if (ranges_[i].hi < o.ranges_[j].hi) ++i; else ++j;
    }
    return out;
  }
  constexpr bool contains(std::uint32_t c) const {
    for (const auto& r : ranges_)
      if (c >= r.lo && c <= r.hi) return true;
    return false;
  }
  constexpr std::uint64_t count() const {
    std::uint64_t n = 0;
    for (const auto& r : ranges_) n += r.hi - r.lo + 1;
    return n;
  }
  constexpr bool empty() const { return ranges_.empty(); }
  constexpr const std::vector<CodeRange>& ranges() const { return ranges_; }
  constexpr bool operator==(const CodeSet&) const = default;

 private:
  std::vector<CodeRange> ranges_;
};

struct ByteSet {
  std::uint64_t w[4] = {0, 0, 0, 0};

  constexpr void set(unsigned b) { w[b >> 6] |= std::uint64_t{1} << (b & 63); }
  constexpr void set_range(unsigned lo, unsigned hi) {
    for (unsigned b = lo; b <= hi; ++b) set(b);
  }
  constexpr bool test(unsigned b) const { return (w[b >> 6] >> (b & 63)) & 1; }
  constexpr bool none() const { return !(w[0] | w[1] | w[2] | w[3]); }
  constexpr bool operator==(const ByteSet&) const = default;
  constexpr ByteSet operator|(const ByteSet& o) const {
    return {{w[0] | o.w[0], w[1] | o.w[1], w[2] | o.w[2], w[3] | o.w[3]}};
  }
  constexpr ByteSet operator&(const ByteSet& o) const {
    return {{w[0] & o.w[0], w[1] & o.w[1], w[2] & o.w[2], w[3] & o.w[3]}};
  }
  static constexpr ByteSet range(unsigned lo, unsigned hi) {
    ByteSet s;
    s.set_range(lo, hi);
    return s;
  }
  static constexpr ByteSet all() { return {{~0ull, ~0ull, ~0ull, ~0ull}}; }
};

// Partition of the 256 byte values into classes that no set in the pattern can
// tell apart. Automata are indexed by class instead of by byte.
struct ByteClasses {
  std::uint8_t of[256] = {};
  std::uint8_t representative[256] = {};
  int count = 1;

  constexpr void refine(const ByteSet& s) {
    int inside[256], outside[256];
    for (int i = 0; i < count; ++i) inside[i] = outside[i] = -1;
    int next = count;
    // The first member keeps the old number, so numbering stays dense.
    for (int b = 0; b < 256; ++b) {
      const int c = of[b];
      int& mine = s.test(static_cast<unsigned>(b)) ? inside[c] : outside[c];
      const int other = s.test(static_cast<unsigned>(b)) ? outside[c] : inside[c];
      if (mine < 0) mine = other < 0 ? c : next++;
      of[b] = static_cast<std::uint8_t>(mine);
    }
    count = next;
  }
  constexpr void finish() {
    // Prefer printable representatives so that witnesses are readable.
    for (int b = 255; b >= 0; --b) representative[of[b]] = static_cast<std::uint8_t>(b);
    for (int b = 126; b >= 33; --b) representative[of[b]] = static_cast<std::uint8_t>(b);
    for (int b = 'z'; b >= 'a'; --b) representative[of[b]] = static_cast<std::uint8_t>(b);
  }
};

}  // namespace derivative
