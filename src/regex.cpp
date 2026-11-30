#include "derivative/regex.hpp"

#include "derivative/dfa.hpp"
#include "derivative/literals.hpp"

namespace derivative {

std::string_view name(Backend b) {
  switch (b) {
    case Backend::automatic: return "automatic";
    case Backend::pike: return "pike";
    case Backend::backtrack: return "backtrack";
    case Backend::nfa_dfa: return "nfa-dfa";
    case Backend::antimirov: return "antimirov";
    case Backend::brzozowski: return "brzozowski";
    case Backend::glushkov: return "glushkov";
  }
  return "";
}

SyntaxError::SyntaxError(ErrorCode c, std::size_t at)
    : std::runtime_error(std::string(describe(c)) + " at offset " + std::to_string(at)), code(c), offset(at) {}

namespace {
template <class T, class F>
T& lazily(std::unique_ptr<T>& p, F&& make) {
  if (!p) p = make();
  return *p;
}
}  // namespace

struct Regex::Impl {
  Ast ast;
  Options options;
  Program fwd, rev;  // empty for extended patterns
  std::optional<LiteralSet> literals;
  std::unique_ptr<Prefilter> prefilter;
  std::unique_ptr<PikeVm> pike;
  std::unique_ptr<Backtracker> back;
  std::unique_ptr<OnePass> onepass;
  std::unique_ptr<Glushkov> glushkov;
  std::unique_ptr<LazyDfa> nfa_first, nfa_longest, nfa_rev;
  std::unique_ptr<LazyDfa> partial_first, partial_longest;
  std::unique_ptr<LazyDfa> deriv_fwd, deriv_rev;

  bool first() const { return options.semantics == Semantics::leftmost_first; }
  PikeVm& pike_vm() { return lazily(pike, [&] { return std::make_unique<PikeVm>(fwd); }); }
  Backtracker& backtracker() { return lazily(back, [&] { return std::make_unique<Backtracker>(fwd); }); }
  OnePass& one_pass() { return lazily(onepass, [&] { return std::make_unique<OnePass>(fwd); }); }
  Glushkov& glush() {
    return lazily(glushkov, [&] {
      RxArena a, b;
      const RxId x = Lowering(ast, a, false).run(), y = Lowering(ast, b, true).run();
      return std::make_unique<Glushkov>(a, x, b, y);
    });
  }
  LazyDfa& nfa(std::unique_ptr<LazyDfa>& p, const Program& prog, Semantics s) {
    return lazily(p, [&] { return std::make_unique<LazyDfa>(make_nfa_stepper(prog, s)); });
  }
  LazyDfa& partial(std::unique_ptr<LazyDfa>& p, Semantics s) {
    return lazily(p, [&] { return std::make_unique<LazyDfa>(make_partial_stepper(ast, s)); });
  }
  LazyDfa& deriv(bool reverse) {
    return lazily(reverse ? deriv_rev : deriv_fwd,
                  [&] { return std::make_unique<LazyDfa>(make_derivative_stepper(ast, reverse)); });
  }

  // The start of the leftmost match does not depend on the semantics, so both
  // begin with a leftmost-first scan for an end and a reverse scan for the start.
  std::optional<Span> dfa_find(std::string_view text, std::size_t at, bool antimirov, const Prefilter* skip) {
    LazyDfa& f = antimirov ? partial(partial_first, Semantics::leftmost_first)
                           : nfa(nfa_first, fwd, Semantics::leftmost_first);
    const std::size_t end = f.forward(text, at, false, false, skip);
    if (end == npos) return std::nullopt;
    LazyDfa& r = antimirov ? deriv(true) : nfa(nfa_rev, rev, Semantics::leftmost_longest);
    const std::size_t begin = r.backward(text, end, at, true);
    if (first()) return Span{begin, end};
    LazyDfa& l = antimirov ? partial(partial_longest, Semantics::leftmost_longest)
                           : nfa(nfa_longest, fwd, Semantics::leftmost_longest);
    return Span{begin, l.forward(text, begin, true, false)};
  }
  std::optional<Span> raw_find(Backend b, std::string_view text, std::size_t at) {
    switch (b) {
      case Backend::automatic:
        if (ast.has_extended) return raw_find(Backend::brzozowski, text, at);
        if (literals && literals->exact) return prefilter->find(text, at, !first());
        return dfa_find(text, at, false, prefilter.get());
      case Backend::nfa_dfa: return dfa_find(text, at, false, nullptr);
      case Backend::antimirov: return dfa_find(text, at, true, nullptr);
      case Backend::brzozowski: {
        const std::size_t begin = deriv(true).backward(text, text.size(), at, false);
        if (begin == npos) return std::nullopt;
        return Span{begin, deriv(false).forward(text, begin, true, false)};
      }
      case Backend::glushkov: return glush().find(text, at);
      case Backend::pike:
      case Backend::backtrack: {
        Request rq{.at = at, .semantics = options.semantics};
        Slots slots;
        const bool hit = b == Backend::pike ? pike_vm().run(text, rq, slots) : backtracker().run(text, rq, slots);
        if (!hit) return std::nullopt;
        return Span{slots[0], slots[1]};
      }
    }
    return std::nullopt;
  }
  // Only empty matches can begin inside a code point; those are skipped.
  std::optional<Span> find(Backend b, std::string_view text, std::size_t at) {
    for (; at <= text.size();) {
      const auto m = raw_find(b, text, at);
      if (!m || utf8_boundary(text, m->begin)) return m;
      at = m->begin + 1;
    }
    return std::nullopt;
  }
};

Regex::Regex(std::string_view pattern, Options options) : impl_(std::make_unique<Impl>()) {
  ParseResult r = parse(pattern, options.syntax);
  if (!r.ok()) throw SyntaxError(r.error, r.offset);
  impl_->ast = std::move(r.ast);
  impl_->options = options;
  if (impl_->ast.has_extended) {
    impl_->options.semantics = Semantics::leftmost_longest;
    return;
  }
  try {
    impl_->fwd = compile_program(impl_->ast, false);
    impl_->rev = compile_program(impl_->ast, true);
  } catch (const std::length_error&) {
    throw SyntaxError(ErrorCode::pattern_too_large, 0);
  }
  impl_->literals = prefix_literals(impl_->ast);
  if (impl_->literals) impl_->prefilter = std::make_unique<Prefilter>(*impl_->literals);
}
Regex::~Regex() = default;
Regex::Regex(Regex&&) noexcept = default;
Regex& Regex::operator=(Regex&&) noexcept = default;

const Ast& Regex::ast() const { return impl_->ast; }
const Options& Regex::options() const { return impl_->options; }

bool Regex::is_match(std::string_view text) {
  // An empty match inside a code point implies none at its boundary only for
  // zero-width tests, so those take the careful path.
  if (impl_->ast.has_extended || impl_->ast.has_looks) return find(text).has_value();
  if (impl_->literals && impl_->literals->exact) return impl_->prefilter->next(text, 0) != npos;
  return impl_->nfa(impl_->nfa_first, impl_->fwd, Semantics::leftmost_first)
             .forward(text, 0, false, true, impl_->prefilter.get()) != npos;
}

bool Regex::full_match(std::string_view text) {
  return impl_->deriv(false).forward(text, 0, true, false) == text.size();
}

std::optional<Span> Regex::find(std::string_view text, std::size_t at) {
  return impl_->find(Backend::automatic, text, at);
}

std::optional<Span> Regex::find_with(Backend b, std::string_view text, std::size_t at) {
  return impl_->find(b, text, at);
}

bool Regex::supports(Backend b) {
  if (b == Backend::automatic) return true;
  if (impl_->ast.has_extended) return b == Backend::brzozowski;
  if (b == Backend::brzozowski) return !impl_->first();
  if (b == Backend::glushkov) return !impl_->first() && impl_->glush().usable();
  return true;
}

bool Regex::is_one_pass() { return !impl_->ast.has_extended && impl_->one_pass().usable(); }

std::optional<Captures> Regex::captures_with(Backend b, std::string_view text, Span span) {
  Captures c;
  if (impl_->ast.has_extended) {  // only the overall span is defined
    c.slots.assign(static_cast<std::size_t>(2 * (group_count() + 1)), npos);
    c.slots[0] = span.begin;
    c.slots[1] = span.end;
    return c;
  }
  if (b == Backend::automatic && impl_->one_pass().usable()) {
    if (impl_->onepass->run(text, span, c.slots)) return c;
    return std::nullopt;
  }
  const Request rq{.at = span.begin, .anchored = true, .pinned = span.end};
  const bool bits = b == Backend::backtrack ||
                    (b == Backend::automatic && impl_->fwd.insts.size() < 4096 && span.end - span.begin < 4096);
  if (bits && impl_->backtracker().fits(span.end - span.begin)) {
    if (impl_->backtracker().run(text, rq, c.slots)) return c;
    return std::nullopt;
  }
  if (impl_->pike_vm().run(text, rq, c.slots)) return c;
  return std::nullopt;
}

std::optional<Captures> Regex::captures(std::string_view text, std::size_t at) {
  const auto m = find(text, at);
  if (!m) return std::nullopt;
  return captures_with(Backend::automatic, text, *m);
}

std::vector<Span> Regex::find_all(std::string_view text) {
  std::vector<Span> out;
  if (impl_->ast.has_extended) {
    // One reverse scan finds every start; the rest only moves forward.
    std::vector<std::size_t> starts;
    impl_->deriv(true).backward(text, text.size(), 0, false, &starts);
    std::size_t free = 0;
    for (std::size_t i = starts.size(); i-- > 0;) {
      const std::size_t begin = starts[i];
      if (begin < free || !utf8_boundary(text, begin)) continue;
      const std::size_t end = impl_->deriv(false).forward(text, begin, true, false);
      if (end == begin && !out.empty() && out.back().end == begin) continue;
      out.push_back({begin, end});
      free = end;
    }
    return out;
  }
  for (std::size_t at = 0; at <= text.size();) {
    const auto m = find(text, at);
    if (!m) break;
    const bool empty = m->begin == m->end;
    // An empty match directly after the previous match is not reported.
    if (!(empty && !out.empty() && out.back().end == m->begin)) out.push_back(*m);
    at = empty ? m->end + 1 : m->end;
  }
  return out;
}

std::optional<int> Regex::group_index(std::string_view n) const {
  for (std::size_t i = 0; i < ast().names.size(); ++i)
    if (!n.empty() && ast().names[i] == n) return static_cast<int>(i) + 1;
  return std::nullopt;
}

std::string Regex::explain() {
  std::string s;
  if (impl_->ast.has_extended) {
    s = "Brzozowski derivatives, lazy DFA, reverse scan for the start";
  } else if (impl_->literals && impl_->literals->exact) {
    s = std::string("literals only: ") + impl_->prefilter->kind();
  } else {
    s = "lazy DFA over the Thompson NFA";
    if (impl_->prefilter) s += std::string(", prefilter: ") + impl_->prefilter->kind();
  }
  if (is_one_pass()) s += "; captures: one-pass";
  return s;
}

}  // namespace derivative
