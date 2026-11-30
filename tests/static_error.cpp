// Must not compile: the test looks for the error code in the compiler output.
#include "derivative/static_regex.hpp"
constexpr derivative::static_regex<"ab[c-a]"> broken;
int main() { return broken.matches("") ? 1 : 0; }
