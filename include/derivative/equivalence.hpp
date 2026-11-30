// Comparing the languages of two patterns.
#pragma once
#include <optional>
#include <string>
#include <string_view>

#include "derivative/ast.hpp"

namespace derivative {

enum class Verdict { holds, fails, undecided };  // undecided: state limit reached

struct Comparison {
  Verdict verdict = Verdict::undecided;
  std::string counterexample;  // a shortest one (in bytes) if the verdict is `fails`
  std::size_t states = 0;      // pairs explored
};

// Do both patterns match exactly the same whole strings? Throws SyntaxError.
Comparison equivalent(std::string_view a, std::string_view b, Syntax syntax = {}, std::size_t limit = 200000);
// Is every whole string matched by `a` also matched by `b`?
Comparison included(std::string_view a, std::string_view b, Syntax syntax = {}, std::size_t limit = 200000);

}  // namespace derivative
