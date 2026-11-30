#include "derivative/literals.hpp"

#include <algorithm>
#include <array>
#include <cstring>

#include "derivative/engines.hpp"

#if defined(__x86_64__)
#include <tmmintrin.h>
#define DERIVATIVE_TEDDY 1
#endif

namespace derivative {
namespace {

constexpr std::size_t max_words = 64, max_length = 24;

using Opt = std::optional<LiteralSet>;

// Literal prefixes of a node. nullopt means "nothing useful".
Opt prefixes(const Ast& ast, std::uint32_t id) {
  const Node& n = ast.nodes[id];
  switch (n.kind) {
    case Kind::empty: return LiteralSet{{""}, true};
    case Kind::set: {
      if (n.set.count() > 8) return std::nullopt;
      LiteralSet out;
      for (const auto& r : n.set.ranges())
        for (std::uint32_t c = r.lo; c <= r.hi; ++c) {
          std::uint8_t b[4];
          const int len = utf8_encode(c, b);
          out.words.emplace_back(reinterpret_cast<char*>(b), static_cast<std::size_t>(len));
        }
      return out;
    }
    case Kind::group: return prefixes(ast, n.kids[0]);
    case Kind::concat: {
      LiteralSet out{{""}, true};
      for (auto k : n.kids) {
        const Opt next = prefixes(ast, k);
        if (!next || out.words.size() * next->words.size() > max_words) {
          out.exact = false;
          break;
        }
        std::vector<std::string> joined;
        bool fits = true;
        for (const auto& a : out.words)
          for (const auto& b : next->words) {
            joined.push_back(a + b);
            fits = fits && joined.back().size() <= max_length;
          }
        if (!fits) {
          out.exact = false;
          break;
        }
        out.words = std::move(joined);
        if (!next->exact) {
          out.exact = false;
          break;
        }
      }
      return out;
    }
    case Kind::alternate: {
      LiteralSet out;
      for (auto k : n.kids) {
        const Opt next = prefixes(ast, k);
        if (!next) return std::nullopt;
        out.exact = out.exact && next->exact;
        out.words.insert(out.words.end(), next->words.begin(), next->words.end());
        if (out.words.size() > 4096) return std::nullopt;
      }
      return out;
    }
    case Kind::repeat: {
      if (n.min == 0) return std::nullopt;
      Opt one = prefixes(ast, n.kids[0]);
      if (!one) return std::nullopt;
      if (n.min != 1 || n.max != 1) one->exact = false;
      return one;
    }
    default: return std::nullopt;
  }
}

// Rough frequency of bytes in text and code; smaller is rarer.
int commonness(std::uint8_t b) {
  static const std::string_view order = " etaoinshrdlucmfwypvbgk";
  const auto p = order.find(static_cast<char>(b));
  if (p != std::string_view::npos) return 200 - static_cast<int>(p) * 4;
  if (b >= 'a' && b <= 'z') return 60;
  if (b == '\n' || (b >= '0' && b <= '9') || (b >= 'A' && b <= 'Z')) return 50;
  return b < 0x80 ? 40 : 30;
}

}  // namespace

std::optional<LiteralSet> prefix_literals(const Ast& ast) {
  if (ast.has_looks || ast.has_extended) return std::nullopt;
  Opt r = prefixes(ast, ast.root);
  if (!r || r->words.empty()) return std::nullopt;
  for (const auto& w : r->words)
    if (w.empty()) return std::nullopt;
  std::vector<std::string> unique;  // keep the first occurrence of each word
  std::vector<std::string> sorted = r->words;
  std::sort(sorted.begin(), sorted.end());
  std::vector<bool> used(sorted.size(), false);
  for (auto& w : r->words) {
    const auto i = static_cast<std::size_t>(std::lower_bound(sorted.begin(), sorted.end(), w) - sorted.begin());
    if (!used[i]) {
      used[i] = true;
      unique.push_back(w);
    }
  }
  r->words = std::move(unique);
  return r;
}

AhoCorasick::AhoCorasick(std::vector<std::string> words) : words_(std::move(words)) {
  for (const auto& w : words_)
    for (char c : w) {
      std::uint8_t& k = cls_[static_cast<std::uint8_t>(c)];
      if (k == 0) k = static_cast<std::uint8_t>(stride_++);
    }
  if (stride_ > 255) {
    stride_ = 256;
    for (int b = 0; b < 256; ++b) cls_[b] = static_cast<std::uint8_t>(b);
  }
  const auto add_state = [&](std::uint32_t depth) {
    next_.resize(next_.size() + stride_, 0);
    depth_.push_back(depth);
    longest_output_.push_back(0);
    return static_cast<std::uint32_t>(depth_.size() - 1);
  };
  add_state(0);
  for (const auto& w : words_) {
    std::uint32_t s = 0;
    for (char c : w) {
      const std::size_t i = s * stride_ + cls_[static_cast<std::uint8_t>(c)];
      if (next_[i] == 0) {
        const std::uint32_t fresh = add_state(depth_[s] + 1);
        next_[i] = fresh;
      }
      s = next_[i];
    }
    longest_output_[s] = depth_[s];
  }
  std::vector<std::uint32_t> queue, fail(depth_.size(), 0);
  for (std::uint32_t c = 0; c < stride_; ++c)
    if (next_[c]) queue.push_back(next_[c]);
  for (std::size_t q = 0; q < queue.size(); ++q) {
    const std::uint32_t s = queue[q];
    longest_output_[s] = std::max(longest_output_[s], longest_output_[fail[s]]);
    for (std::uint32_t c = 0; c < stride_; ++c) {
      std::uint32_t& t = next_[s * stride_ + c];
      const std::uint32_t f = next_[fail[s] * stride_ + c];
      if (t) {
        fail[t] = f;
        queue.push_back(t);
      } else {
        t = f;
      }
    }
  }
}

std::optional<Span> AhoCorasick::find(std::string_view text, std::size_t at, bool longest) const {
  std::size_t begin = npos;
  std::uint32_t s = 0;
  for (std::size_t i = at; i < text.size(); ++i) {
    s = next_[s * stride_ + cls_[static_cast<std::uint8_t>(text[i])]];
    if (longest_output_[s]) begin = std::min(begin, i + 1 - longest_output_[s]);
    // Stop once nothing in progress could start further to the left.
    if (begin != npos && i + 1 - depth_[s] >= begin) break;
  }
  if (begin == npos) return std::nullopt;
  std::size_t best = 0;
  for (const auto& w : words_) {
    if (w.size() > best && text.substr(begin).starts_with(w)) {
      best = w.size();
      if (!longest) break;
    }
  }
  return Span{begin, begin + best};
}

Prefilter::Prefilter(const LiteralSet& set) : words_(set.words) {
  std::size_t shortest = npos;
  for (const auto& w : words_) shortest = std::min(shortest, w.size());
  if (words_.size() == 1) {
    method_ = Method::memchr_rare;
    for (std::size_t i = 1; i < words_[0].size(); ++i)
      if (commonness(static_cast<std::uint8_t>(words_[0][i])) <
          commonness(static_cast<std::uint8_t>(words_[0][rare_])))
        rare_ = i;
    return;
  }
  if (words_.size() > 48) {
    method_ = Method::aho_corasick;
    ac_ = std::make_unique<AhoCorasick>(words_);
    return;
  }
  method_ = Method::scalar_buckets;
#ifdef DERIVATIVE_TEDDY
  if (__builtin_cpu_supports("ssse3")) method_ = Method::teddy;
#endif
  width_ = static_cast<int>(std::min<std::size_t>(3, shortest));
  // Words with similar prefixes share a bucket.
  std::vector<std::uint32_t> order(words_.size());
  for (std::uint32_t i = 0; i < order.size(); ++i) order[i] = i;
  std::sort(order.begin(), order.end(), [&](auto a, auto b) { return words_[a] < words_[b]; });
  for (std::size_t k = 0; k < order.size(); ++k) {
    const std::size_t bucket = k * 8 / std::max<std::size_t>(order.size(), 8);
    buckets_[bucket].push_back(order[k]);
    const std::string& w = words_[order[k]];
    first_[static_cast<std::uint8_t>(w[0])] |= static_cast<std::uint8_t>(1u << bucket);
    for (int j = 0; j < width_; ++j) {
      const auto b = static_cast<std::uint8_t>(w[static_cast<std::size_t>(j)]);
      lo_[j][b & 15] |= static_cast<std::uint8_t>(1u << bucket);
      hi_[j][b >> 4] |= static_cast<std::uint8_t>(1u << bucket);
    }
  }
}

const char* Prefilter::kind() const {
  switch (method_) {
    case Method::memchr_rare: return "memchr on the rarest byte";
    case Method::teddy: return "Teddy (SSSE3)";
    case Method::scalar_buckets: return "scalar buckets";
    case Method::aho_corasick: return "Aho-Corasick";
  }
  return "";
}

bool Prefilter::any_word_at(std::string_view text, std::size_t i, unsigned buckets) const {
  const std::string_view rest = text.substr(i);
  for (int b = 0; buckets; ++b, buckets >>= 1)
    if (buckets & 1)
      for (auto w : buckets_[b])
        if (rest.starts_with(words_[w])) return true;
  return false;
}

std::size_t Prefilter::scalar(std::string_view text, std::size_t at) const {
  for (; at < text.size(); ++at) {
    const unsigned b = first_[static_cast<std::uint8_t>(text[at])];
    if (b && any_word_at(text, at, b)) return at;
  }
  return npos;
}

#ifdef DERIVATIVE_TEDDY
// Each byte of the window is looked up by nibble in a table of bucket bits. A
// position survives if one bucket allows every fingerprint byte.
__attribute__((target("ssse3"))) std::size_t Prefilter::teddy(std::string_view text, std::size_t at) const {
  const __m128i mask = _mm_set1_epi8(15);
  __m128i lo[3], hi[3];
  for (int j = 0; j < width_; ++j) {
    lo[j] = _mm_loadu_si128(reinterpret_cast<const __m128i*>(lo_[j]));
    hi[j] = _mm_loadu_si128(reinterpret_cast<const __m128i*>(hi_[j]));
  }
  const char* t = text.data();
  for (; at + 16 + 2 <= text.size(); at += 16) {
    __m128i hit = _mm_set1_epi8(-1);
    for (int j = 0; j < width_; ++j) {
      const __m128i x = _mm_loadu_si128(reinterpret_cast<const __m128i*>(t + at + j));
      const __m128i l = _mm_shuffle_epi8(lo[j], _mm_and_si128(x, mask));
      const __m128i h = _mm_shuffle_epi8(hi[j], _mm_and_si128(_mm_srli_epi16(x, 4), mask));
      hit = _mm_and_si128(hit, _mm_and_si128(l, h));
    }
    unsigned live = 0xFFFFu & ~static_cast<unsigned>(_mm_movemask_epi8(_mm_cmpeq_epi8(hit, _mm_setzero_si128())));
    if (!live) continue;
    alignas(16) std::uint8_t lanes[16];
    _mm_store_si128(reinterpret_cast<__m128i*>(lanes), hit);
    for (; live; live &= live - 1) {
      const auto i = static_cast<std::size_t>(__builtin_ctz(live));
      if (any_word_at(text, at + i, lanes[i])) return at + i;
    }
  }
  return scalar(text, at);
}
#else
std::size_t Prefilter::teddy(std::string_view text, std::size_t at) const { return scalar(text, at); }
#endif

std::size_t Prefilter::next(std::string_view text, std::size_t at) const {
  if (at >= text.size()) return npos;
  switch (method_) {
    case Method::memchr_rare: {
      const std::string& w = words_[0];
      for (std::size_t i = at; i + w.size() <= text.size(); ++i) {
        const void* hit = std::memchr(text.data() + i + rare_, w[rare_], text.size() - i - w.size() + 1);
        if (!hit) return npos;
        i = static_cast<std::size_t>(static_cast<const char*>(hit) - text.data()) - rare_;
        if (std::memcmp(text.data() + i, w.data(), w.size()) == 0) return i;
      }
      return npos;
    }
    case Method::teddy: return teddy(text, at);
    case Method::scalar_buckets: return scalar(text, at);
    case Method::aho_corasick: {
      const auto s = ac_->find(text, at, false);
      return s ? s->begin : npos;
    }
  }
  return npos;
}

std::optional<Span> Prefilter::find(std::string_view text, std::size_t at, bool longest) const {
  if (method_ == Method::aho_corasick) return ac_->find(text, at, longest);
  const std::size_t i = next(text, at);
  if (i == npos) return std::nullopt;
  std::size_t best = 0;
  for (const auto& w : words_)
    if (w.size() > best && text.substr(i).starts_with(w)) {
      best = w.size();
      if (!longest) break;
    }
  return Span{i, i + best};
}

}  // namespace derivative
