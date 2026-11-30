#pragma once
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <string>

namespace check {
inline int failures = 0, total = 0;
template <class A, class B>
void eq(const A& a, const B& b, const char* what, const char* file, int line) {
  ++total;
  if (a == b) return;
  if (++failures <= 20) {
    std::ostringstream s;
    const auto put = [&](const auto& v) {
      if constexpr (requires { s << v; }) s << v; else s << static_cast<int>(v);
    };
    put(a), s << " != ", put(b);
    std::fprintf(stderr, "%s:%d: %s: %s\n", file, line, what, s.str().c_str());
  }
}
inline int finish() {
  std::printf("%d checks, %d failures\n", total, failures);
  return failures == 0 ? 0 : 1;
}
}  // namespace check
#define CHECK(x) check::eq(static_cast<bool>(x), true, #x, __FILE__, __LINE__)
#define EQ(a, b) check::eq((a), (b), #a, __FILE__, __LINE__)
