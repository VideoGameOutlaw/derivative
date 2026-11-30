// Literal extraction and literal search: Teddy, memchr and Aho-Corasick.
#pragma once
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "derivative/ast.hpp"
#include "derivative/static_regex.hpp"

namespace derivative {

// Every match starts with one of these strings. If `exact`, the strings are the
// whole language, in priority order.
struct LiteralSet {
  std::vector<std::string> words;
  bool exact = true;
};
// Empty if no useful set was found.
std::optional<LiteralSet> prefix_literals(const Ast& ast);

class AhoCorasick {
 public:
  explicit AhoCorasick(std::vector<std::string> words);
  // Leftmost match; ties go to the longest word or to the earliest word.
  std::optional<Span> find(std::string_view text, std::size_t at, bool longest) const;
  std::size_t states() const { return longest_output_.size(); }

 private:
  std::vector<std::string> words_;
  std::uint8_t cls_[256] = {};
  std::uint32_t stride_ = 1;
  std::vector<std::uint32_t> next_;
  std::vector<std::uint32_t> depth_, longest_output_;
};

// Finds positions where a match may start.
class Prefilter {
 public:
  explicit Prefilter(const LiteralSet& set);
  // The first position >= at where one of the words occurs, or npos.
  std::size_t next(std::string_view text, std::size_t at) const;
  std::optional<Span> find(std::string_view text, std::size_t at, bool longest) const;
  const char* kind() const;

 private:
  enum class Method { memchr_rare, teddy, scalar_buckets, aho_corasick };
  Method method_;
  std::vector<std::string> words_;
  std::unique_ptr<AhoCorasick> ac_;
  std::size_t rare_ = 0;  // offset of the rarest byte of a single word
  int width_ = 1;         // fingerprint bytes
  std::uint8_t lo_[3][16] = {}, hi_[3][16] = {};
  std::vector<std::uint32_t> buckets_[8];
  std::uint8_t first_[256] = {};

  bool any_word_at(std::string_view text, std::size_t i, unsigned buckets) const;
  std::size_t teddy(std::string_view text, std::size_t at) const;
  std::size_t scalar(std::string_view text, std::size_t at) const;
};

}  // namespace derivative
