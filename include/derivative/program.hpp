// Thompson NFA over bytes.
#pragma once
#include <cstdint>
#include <vector>

#include "derivative/ast.hpp"

namespace derivative {

enum class Op : std::uint8_t { fail, match, bytes, split, save, look };

struct Inst {
  Op op = Op::fail;
  Look look = Look::text_start;
  std::uint32_t out = 0, out1 = 0;  // split prefers out
  std::uint32_t arg = 0;            // save: slot. bytes: first edge, out1 edges
};

struct Edge {
  std::uint8_t lo, hi;
  std::uint32_t to;
};

struct Program {
  std::vector<Inst> insts;
  std::vector<Edge> edges;   // per instruction sorted and disjoint
  std::uint32_t start = 0;
  std::uint32_t unanchored = 0;  // start preceded by a lowest-priority byte loop
  int slots = 2;
  bool has_looks = false;
  ByteClasses classes;

  // Target of a bytes instruction, or 0 (which is always Op::fail).
  std::uint32_t follow(const Inst& in, std::uint8_t b) const {
    const Edge* e = edges.data() + in.arg;
    for (const Edge* stop = e + in.out1; e != stop; ++e)
      if (b <= e->hi) return b >= e->lo ? e->to : 0;
    return 0;
  }
};

// Throws std::length_error when the program would be too large.
Program compile_program(const Ast& ast, bool reverse);

}  // namespace derivative
