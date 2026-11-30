#include <map>

#include "derivative/engines.hpp"

namespace derivative {

OnePass::OnePass(const Program& p) {
  if (p.slots > 32 || p.insts.size() > 4000) return;
  classes_ = p.classes.count;
  slots_ = p.slots;
  for (int b = 0; b < 256; ++b) cls_[b] = p.classes.of[b];
  std::map<std::uint32_t, std::uint32_t> node_of;
  std::vector<std::uint32_t> nodes;
  const auto node = [&](std::uint32_t pc) {
    const auto [it, fresh] = node_of.try_emplace(pc, static_cast<std::uint32_t>(nodes.size()));
    if (fresh) nodes.push_back(pc);
    return it->second;
  };
  node(p.start);
  struct Path {
    std::uint32_t pc, saves;
    std::uint8_t looks;
  };
  for (std::size_t n = 0; n < nodes.size(); ++n) {
    if (nodes.size() > 1000) return;
    table_.resize((n + 1) * static_cast<std::size_t>(classes_));
    finish_.resize(n + 1);
    std::vector<bool> seen(p.insts.size(), false);
    std::vector<Path> stack{{nodes[n], 0, 0}};
    while (!stack.empty()) {
      Path x = stack.back();
      stack.pop_back();
      if (seen[x.pc]) return;  // two ways to the same place
      seen[x.pc] = true;
      const Inst& in = p.insts[x.pc];
      switch (in.op) {
        case Op::fail: break;
        case Op::split:
          stack.push_back({in.out1, x.saves, x.looks});
          stack.push_back({in.out, x.saves, x.looks});
          break;
        case Op::save: stack.push_back({in.out, x.saves | 1u << in.arg, x.looks}); break;
        case Op::look:
          stack.push_back({in.out, x.saves,
                           static_cast<std::uint8_t>(x.looks | 1u << static_cast<int>(in.look))});
          break;
        case Op::match:
          if (finish_[n].next) return;
          finish_[n] = {1, x.saves, x.looks};
          break;
        case Op::bytes:
          for (int c = 0; c < classes_; ++c) {
            const std::uint32_t to = p.follow(in, p.classes.representative[c]);
            if (to == 0) continue;
            const std::uint32_t next = node(to) + 1;
            Action& a = table_[n * static_cast<std::size_t>(classes_) + static_cast<std::size_t>(c)];
            if (a.next) return;
            a = {next, x.saves, x.looks};
          }
          break;
      }
    }
  }
  usable_ = true;
}

bool OnePass::apply(const Action& a, std::string_view t, std::size_t at, Slots& slots) {
  if (a.next == 0) return false;
  for (int l = 0; l < 6; ++l)
    if (a.looks >> l & 1 &&
        !holds(static_cast<Look>(l), side_of(byte_before(t, at)), side_of(byte_at(t, at))))
      return false;
  for (std::uint32_t s = a.saves, i = 0; s; s >>= 1, ++i)
    if (s & 1) slots[i] = at;
  return true;
}

bool OnePass::run(std::string_view text, Span span, Slots& slots) const {
  slots.assign(static_cast<std::size_t>(slots_), npos);
  std::size_t n = 0;
  for (std::size_t at = span.begin; at < span.end; ++at) {
    const Action& a = table_[n * static_cast<std::size_t>(classes_) + cls_[static_cast<std::uint8_t>(text[at])]];
    if (!apply(a, text, at, slots)) return false;
    n = a.next - 1;
  }
  if (!apply(finish_[n], text, span.end, slots)) return false;
  slots[0] = span.begin;
  slots[1] = span.end;
  return true;
}

}  // namespace derivative
