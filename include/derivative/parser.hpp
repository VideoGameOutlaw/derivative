// Pattern parser. The same code runs at run time and in constant expressions.
#pragma once
#include "derivative/ast.hpp"
#include "derivative/unicode_tables.hpp"
#include "derivative/utf8.hpp"

namespace derivative {

namespace detail {

constexpr CodeSet category_set(std::string_view name, bool& known) {
  CodeSet out;
  known = false;
  if (name == "Any") {
    known = true;
    out.add(0, max_code_point);
    out.normalise();
    return out;
  }
  bool wanted[64] = {};
  int i = 0;
  for (const auto& c : category_names) {
    if ((name.size() == 1 && c[0] == name[0]) ||
        (name.size() == 2 && c[0] == name[0] && c[1] == name[1]))
      wanted[i] = known = true;
    ++i;
  }
  if (known)
    for (const auto& r : category_ranges)
      if (wanted[r.category]) out.add(r.lo, r.hi);
  out.normalise();
  return out;
}

constexpr CodeSet perl_set(char kind, bool unicode) {
  CodeSet s;
  bool known = false;
  if (kind == 'd') {
    if (unicode) s.add(category_set("Nd", known)); else s.add('0', '9');
  } else if (kind == 'w') {
    if (unicode) {
      for (std::string_view c : {"L", "M", "N", "Pc"}) s.add(category_set(c, known));
    } else {
      s.add('0', '9'); s.add('A', 'Z'); s.add('a', 'z'); s.add('_', '_');
    }
  } else {
    s.add('\t', '\r'); s.add(' ', ' ');
    if (unicode) {
      s.add(0x85, 0x85);
      s.add(category_set("Z", known));
    }
  }
  s.normalise();
  return s;
}

// Closes a set under simple case folding. A case orbit has at most four
// members, so the successor map is followed three times.
constexpr CodeSet fold_case(CodeSet s) {
  for (int round = 0; round < 3; ++round) {
    CodeSet grown = s;
    const bool ascii_only = !s.empty() && s.ranges().back().hi < 0x80;
    for (const auto& c : case_ranges) {
      if (ascii_only && c.lo >= 0x80) break;
      for (const auto& r : s.ranges()) {
        if (r.hi < c.lo || r.lo > c.hi) continue;
        std::uint32_t lo = std::max(r.lo, c.lo), hi = std::min(r.hi, c.hi);
        lo += (c.step - (lo - c.lo) % c.step) % c.step;
        if (c.step == 1) {
          grown.add(static_cast<std::uint32_t>(static_cast<std::int64_t>(lo) + c.delta),
                    static_cast<std::uint32_t>(static_cast<std::int64_t>(hi) + c.delta));
        } else {
          for (std::uint32_t x = lo; x <= hi; x += c.step) {
            const auto y = static_cast<std::uint32_t>(static_cast<std::int64_t>(x) + c.delta);
            grown.add(y, y);
          }
        }
      }
    }
    grown.normalise();
    if (grown == s) break;
    s = grown;
  }
  return s;
}

constexpr CodeSet posix_set(std::string_view name) {
  CodeSet s;
  const auto is = [&](std::string_view x) { return name == x; };
  if (is("alpha") || is("alnum") || is("word")) { s.add('a', 'z'); s.add('A', 'Z'); }
  if (is("digit") || is("alnum") || is("word") || is("xdigit")) s.add('0', '9');
  if (is("word")) s.add('_', '_');
  if (is("xdigit")) { s.add('a', 'f'); s.add('A', 'F'); }
  if (is("upper")) s.add('A', 'Z');
  if (is("lower")) s.add('a', 'z');
  if (is("space")) { s.add('\t', '\r'); s.add(' ', ' '); }
  if (is("blank")) { s.add(' ', ' '); s.add('\t', '\t'); }
  if (is("punct")) { s.add('!', '/'); s.add(':', '@'); s.add('[', '`'); s.add('{', '~'); }
  if (is("cntrl")) { s.add(0, 31); s.add(127, 127); }
  if (is("print")) s.add(32, 126);
  if (is("graph")) s.add(33, 126);
  s.normalise();
  return s;
}

}  // namespace detail

class Parser {
 public:
  constexpr Parser(std::string_view pattern, Syntax syntax) : p_(pattern), flags_(syntax) {}

  constexpr ParseResult run() {
    for (std::size_t i = 0; i < p_.size();) {
      std::uint32_t cp = 0;
      const int n = utf8_decode(p_, i, cp);
      if (n == 0) return failed(ErrorCode::invalid_utf8, i);
      i += static_cast<std::size_t>(n);
    }
    ast_.root = parse_alternation();
    if (error_ == ErrorCode::none && at_ < p_.size()) fail(ErrorCode::unbalanced_parenthesis, at_);
    if (error_ == ErrorCode::none) check_atomics(ast_.root, Follow{}, false);
    if (error_ != ErrorCode::none) return failed(error_, error_at_);
    ParseResult r;
    r.ast = ast_;
    return r;
  }

 private:
  std::string_view p_;
  Syntax flags_;
  std::size_t at_ = 0;
  Ast ast_;
  ErrorCode error_ = ErrorCode::none;
  std::size_t error_at_ = 0;
  int depth_ = 0;

  constexpr ParseResult failed(ErrorCode c, std::size_t at) {
    ParseResult r;
    r.error = c;
    r.offset = at;
    return r;
  }
  constexpr void fail(ErrorCode c, std::size_t at) {
    if (error_ == ErrorCode::none) {
      error_ = c;
      error_at_ = at;
    }
  }
  constexpr bool more() const { return error_ == ErrorCode::none && at_ < p_.size(); }
  constexpr bool next_is(std::string_view s) const { return p_.substr(at_).starts_with(s); }
  constexpr bool eat(std::string_view s) {
    if (!next_is(s)) return false;
    at_ += s.size();
    return true;
  }
  constexpr std::uint32_t code_point() {
    std::uint32_t cp = 0;
    at_ += static_cast<std::size_t>(utf8_decode(p_, at_, cp));
    return cp;
  }
  constexpr std::uint32_t make(Kind k, std::size_t offset) {
    Node n;
    n.kind = k;
    n.offset = offset;
    ast_.nodes.push_back(n);
    return static_cast<std::uint32_t>(ast_.nodes.size() - 1);
  }
  constexpr std::uint32_t make_set(CodeSet s, std::size_t offset) {
    if (flags_.ignore_case) s = detail::fold_case(s);
    const auto id = make(Kind::set, offset);
    ast_.nodes[id].set = s;
    return id;
  }
  constexpr std::uint32_t make_look(Look l, std::size_t offset) {
    const auto id = make(Kind::look, offset);
    ast_.nodes[id].look = l;
    ast_.has_looks = true;
    return id;
  }
  constexpr std::uint32_t make_list(Kind k, const std::vector<std::uint32_t>& kids, std::size_t at) {
    if (kids.empty()) return make(Kind::empty, at);
    if (kids.size() == 1) return kids[0];
    const auto id = make(k, at);
    ast_.nodes[id].kids = kids;
    return id;
  }

  constexpr std::uint32_t parse_alternation() {
    const Syntax saved = flags_;
    const std::size_t from = at_;
    std::vector<std::uint32_t> kids;
    if (++depth_ > 200) fail(ErrorCode::nesting_too_deep, at_);
    else {
      kids.push_back(parse_intersection());
      while (more() && eat("|")) kids.push_back(parse_intersection());
    }
    --depth_;
    flags_ = saved;
    return make_list(Kind::alternate, kids, from);
  }
  constexpr std::uint32_t parse_intersection() {
    const std::size_t from = at_;
    std::vector<std::uint32_t> kids;
    kids.push_back(parse_concat());
    while (more() && eat("&&")) kids.push_back(parse_concat());
    if (kids.size() > 1) ast_.has_extended = true;
    return make_list(Kind::intersect, kids, from);
  }
  constexpr void skip_verbose() {
    while (flags_.verbose && more()) {
      const char c = p_[at_];
      if (c == ' ' || (c >= '\t' && c <= '\r')) ++at_;
      else if (c == '#') while (at_ < p_.size() && p_[at_] != '\n') ++at_;
      else break;
    }
  }
  constexpr std::uint32_t parse_concat() {
    const std::size_t from = at_;
    std::vector<std::uint32_t> kids;
    for (skip_verbose(); more() && p_[at_] != '|' && p_[at_] != ')' && !next_is("&&");
         skip_verbose()) {
      bool repeatable = true;
      const std::uint32_t atom = parse_atom(repeatable);
      if (error_ != ErrorCode::none) break;
      kids.push_back(parse_repeat(atom, repeatable));
    }
    return make_list(Kind::concat, kids, from);
  }

  // Reads {m}, {m,} or {m,n}. Anything else after '{' is a literal brace.
  constexpr bool braces(std::uint32_t& min, std::uint32_t& max) {
    std::size_t i = at_ + 1;
    const auto number = [&](std::uint32_t& v) {
      const std::size_t start = i;
      v = 0;
      for (; i < p_.size() && p_[i] >= '0' && p_[i] <= '9'; ++i)
        if (v <= 100000) v = v * 10 + static_cast<std::uint32_t>(p_[i] - '0');
      return i > start;
    };
    if (!number(min)) return false;
    max = min;
    if (i < p_.size() && p_[i] == ',') {
      ++i;
      if (!number(max)) max = unbounded;
    }
    if (i >= p_.size() || p_[i] != '}') return false;
    at_ = i + 1;
    return true;
  }
  constexpr bool quantifier(std::uint32_t& min, std::uint32_t& max) {
    if (!more()) return false;
    switch (p_[at_]) {
      case '*': ++at_; min = 0; max = unbounded; return true;
      case '+': ++at_; min = 1; max = unbounded; return true;
      case '?': ++at_; min = 0; max = 1; return true;
      case '{': return braces(min, max);
      default: return false;
    }
  }
  constexpr std::uint32_t parse_repeat(std::uint32_t atom, bool repeatable) {
    skip_verbose();
    const std::size_t from = at_;
    std::uint32_t min = 0, max = 0;
    if (!quantifier(min, max)) return atom;
    if (!repeatable) fail(ErrorCode::nothing_to_repeat, from);
    if (min > max) fail(ErrorCode::bad_repeat_range, from);
    if (min > 1000 || (max != unbounded && max > 1000)) fail(ErrorCode::repeat_too_large, from);
    bool greedy = true, possessive = false;
    if (more() && p_[at_] == '?') { greedy = false; ++at_; }
    else if (more() && p_[at_] == '+') { possessive = true; ++at_; }
    std::uint32_t id = make(Kind::repeat, from);
    Node& n = ast_.nodes[id];
    n.kids.push_back(atom);
    n.min = min;
    n.max = max;
    n.greedy = greedy;
    if (possessive) {
      const std::uint32_t g = make(Kind::group, from);
      ast_.nodes[g].kids.push_back(id);
      ast_.nodes[g].atomic = true;
      id = g;
    }
    skip_verbose();
    const std::size_t again = at_;
    if (quantifier(min, max)) fail(ErrorCode::nested_repeat, again);
    return id;
  }

  constexpr std::uint32_t parse_atom(bool& repeatable) {
    const std::size_t from = at_;
    const char c = p_[at_];
    if (c == '(') return parse_group(repeatable);
    if (c == '[') return make_set(parse_class(), from);
    if (c == '*' || c == '+' || c == '?') {
      fail(ErrorCode::nothing_to_repeat, from);
      return 0;
    }
    if (c == '.') {
      ++at_;
      CodeSet s;
      if (!flags_.dot_all) s.add('\n', '\n');
      return make_set(s.complement(), from);
    }
    if (c == '^' || c == '$') {
      ++at_;
      repeatable = false;
      if (c == '^') return make_look(flags_.multi_line ? Look::line_start : Look::text_start, from);
      return make_look(flags_.multi_line ? Look::line_end : Look::text_end, from);
    }
    if (c == '\\' && at_ + 1 < p_.size()) {
      const char e = p_[at_ + 1];
      const Look looks[] = {Look::word, Look::not_word, Look::text_start, Look::text_end};
      for (int i = 0; i < 4; ++i) {
        if (e == "bBAz"[i]) {
          at_ += 2;
          repeatable = false;
          return make_look(looks[i], from);
        }
      }
    }
    if (c == '\\') {
      CodeSet s;
      parse_escape(s, nullptr);
      return make_set(s, from);
    }
    CodeSet s;
    const std::uint32_t cp = code_point();
    s.add(cp, cp);
    return make_set(s, from);
  }

  constexpr std::uint32_t parse_group(bool& repeatable) {
    const std::size_t from = at_;
    ++at_;
    const Syntax saved = flags_;
    Kind kind = Kind::group;
    int capture = -1;
    bool atomic = false;
    std::string name;
    if (!next_is("?")) {
      capture = ++ast_.captures;
    } else if (eat("?:")) {
    } else if (eat("?>")) {
      atomic = true;
    } else if (eat("?~")) {
      kind = Kind::complement;
      ast_.has_extended = true;
    } else if (next_is("?=") || next_is("?!") || next_is("?<=") || next_is("?<!")) {
      fail(ErrorCode::lookaround_not_regular, from);
    } else if (eat("?P<") || eat("?<")) {
      while (at_ < p_.size() && p_[at_] != '>') name.push_back(p_[at_++]);
      const auto letter = [](char ch) { return side_of(ch) == Side::word; };
      bool valid = !name.empty() && !(name[0] >= '0' && name[0] <= '9') && eat(">");
      for (char ch : name) valid = valid && letter(ch);
      if (!valid) fail(ErrorCode::bad_group_name, from);
      for (const auto& other : ast_.names)
        if (other == name) fail(ErrorCode::duplicate_group_name, from);
      capture = ++ast_.captures;
    } else {
      ++at_;
      bool on = true, any = false;
      for (; more() && p_[at_] != ')' && p_[at_] != ':'; ++at_) {
        any = true;
        switch (p_[at_]) {
          case '-': on = false; break;
          case 'i': flags_.ignore_case = on; break;
          case 'm': flags_.multi_line = on; break;
          case 's': flags_.dot_all = on; break;
          case 'x': flags_.verbose = on; break;
          case 'u': flags_.unicode = on; break;
          default: fail(ErrorCode::bad_group, from);
        }
      }
      if (!any || at_ >= p_.size()) fail(ErrorCode::bad_group, from);
      if (eat(")")) {  // flags until the end of the enclosing group
        repeatable = false;
        return make(Kind::empty, from);
      }
      eat(":");
    }
    if (capture > 0) ast_.names.push_back(name);
    if (error_ != ErrorCode::none) return 0;
    const std::uint32_t body = parse_alternation();
    flags_ = saved;
    if (!eat(")")) fail(ErrorCode::unbalanced_parenthesis, from);
    const std::uint32_t id = make(kind, from);
    ast_.nodes[id].kids.push_back(body);
    ast_.nodes[id].capture = capture;
    ast_.nodes[id].atomic = atomic;
    return id;
  }

  constexpr int hex_digit(char c) const {
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10
         : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
  }
  constexpr std::uint32_t hex(int digits, std::size_t from) {
    std::uint32_t v = 0;
    int n = 0;
    if (eat("{")) {
      for (; more() && hex_digit(p_[at_]) >= 0 && n < 7; ++n)
        v = v * 16 + static_cast<std::uint32_t>(hex_digit(p_[at_++]));
      if (n == 0 || !eat("}")) fail(ErrorCode::bad_escape, from);
    } else {
      for (; n < digits && more() && hex_digit(p_[at_]) >= 0; ++n)
        v = v * 16 + static_cast<std::uint32_t>(hex_digit(p_[at_++]));
      if (n != digits) fail(ErrorCode::bad_escape, from);
    }
    if (v > max_code_point || (v >= 0xD800 && v <= 0xDFFF)) fail(ErrorCode::bad_escape, from);
    return v;
  }

  // Adds the escape to `out`. If `single` is given it receives the code point
  // for one-character escapes, so that classes can build ranges.
  constexpr bool parse_escape(CodeSet& out, std::uint32_t* single) {
    const std::size_t from = at_++;
    if (at_ >= p_.size()) {
      fail(ErrorCode::bad_escape, from);
      return false;
    }
    const char c = p_[at_];
    if (c == 'd' || c == 'w' || c == 's' || c == 'D' || c == 'W' || c == 'S') {
      ++at_;
      CodeSet s = detail::perl_set(static_cast<char>(c | 32), flags_.unicode);
      out.add((c & 32) ? s : s.complement());
      out.normalise();
      return false;
    }
    if (c == 'p' || c == 'P') {
      ++at_;
      std::string_view name = p_.substr(at_, 1);
      if (eat("{")) {
        const std::size_t start = at_;
        while (more() && p_[at_] != '}') ++at_;
        name = p_.substr(start, at_ - start);
        if (!eat("}")) fail(ErrorCode::bad_property, from);
      } else if (at_ < p_.size()) {
        ++at_;
      }
      bool negate = c == 'P', known = false;
      if (name.starts_with("^")) {
        negate = !negate;
        name.remove_prefix(1);
      }
      const CodeSet s = detail::category_set(name, known);
      if (!known) fail(ErrorCode::bad_property, from);
      out.add(negate ? s.complement() : s);
      out.normalise();
      return false;
    }
    std::uint32_t v = 0;
    switch (c) {
      case 'n': v = '\n'; ++at_; break;
      case 't': v = '\t'; ++at_; break;
      case 'r': v = '\r'; ++at_; break;
      case 'f': v = '\f'; ++at_; break;
      case 'v': v = '\v'; ++at_; break;
      case 'a': v = 7; ++at_; break;
      case 'x': ++at_; v = hex(2, from); break;
      case 'u': ++at_; v = hex(4, from); break;
      default:
        if (c >= '1' && c <= '9') {
          fail(ErrorCode::backreference_not_regular, from);
        } else if (side_of(static_cast<std::uint8_t>(c)) == Side::word && c != '_') {
          if (single && c == 'b') { v = 8; ++at_; } else fail(ErrorCode::bad_escape, from);
        } else {
          v = code_point();
        }
    }
    out.add(v, v);
    out.normalise();
    if (single) *single = v;
    return true;
  }

  constexpr CodeSet parse_class() {
    const std::size_t from = at_++;
    const bool negate = eat("^");
    CodeSet set, result;
    bool have_result = false, first = true;
    while (true) {
      if (error_ != ErrorCode::none) return set;
      if (at_ >= p_.size()) {
        fail(ErrorCode::unterminated_class, from);
        return set;
      }
      if (p_[at_] == ']' && !first) break;
      first = false;
      if (eat("&&")) {
        set.normalise();
        result = have_result ? result.intersect(set) : set;
        have_result = true;
        set = CodeSet();
        if (next_is("[")) set.add(parse_class());
        continue;
      }
      if (next_is("[:")) {
        const std::size_t end = p_.find(":]", at_);
        if (end != std::string_view::npos) {
          std::string_view name = p_.substr(at_ + 2, end - at_ - 2);
          const bool neg = name.starts_with("^");
          if (neg) name.remove_prefix(1);
          const CodeSet s = detail::posix_set(name);
          if (s.empty()) fail(ErrorCode::bad_property, at_);
          set.add(neg ? s.complement() : s);
          at_ = end + 2;
          continue;
        }
      }
      const std::size_t item = at_;
      std::uint32_t lo = 0;
      if (p_[at_] == '\\') {
        if (!parse_escape(set, &lo)) continue;
      } else {
        lo = code_point();
      }
      std::uint32_t hi = lo;
      if (next_is("-") && at_ + 1 < p_.size() && p_[at_ + 1] != ']') {
        ++at_;
        if (p_[at_] == '\\') {
          CodeSet ignored;
          if (!parse_escape(ignored, &hi)) fail(ErrorCode::bad_class_range, item);
        } else {
          hi = code_point();
        }
        if (hi < lo) fail(ErrorCode::bad_class_range, item);
      }
      set.add(lo, hi);
    }
    ++at_;
    set.normalise();
    if (have_result) set = result.intersect(set);
    if (flags_.ignore_case) set = detail::fold_case(set);
    if (negate) set = set.complement();
    if (set.empty()) fail(ErrorCode::empty_class, from);
    return set;
  }

  // --- Atomic groups -------------------------------------------------------
  // (?>R)S is accepted when it has the same matches as (?:R)S:
  //  * every match of R has the same length, so there is nothing to give back; or
  //  * R is a greedy repeat of one set C and whatever follows either accepts at
  //    once, tests for the end, or starts with a code point outside C.
  struct Follow {
    CodeSet first;
    bool unsafe_look = false;
  };
  constexpr bool fixed_length(std::uint32_t id, std::uint64_t& len) const {
    const Node& n = ast_.nodes[id];
    std::uint64_t a = 0, b = 0;
    switch (n.kind) {
      case Kind::empty: case Kind::look: len = 0; return true;
      case Kind::set: len = 1; return true;
      case Kind::concat:
        len = 0;
        for (auto k : n.kids) {
          if (!fixed_length(k, a)) return false;
          len += a;
        }
        return true;
      case Kind::alternate: case Kind::intersect:
        if (!fixed_length(n.kids[0], len)) return false;
        for (auto k : n.kids)
          if (!fixed_length(k, b) || b != len) return false;
        return true;
      case Kind::repeat:
        if (n.min != n.max || !fixed_length(n.kids[0], a)) return false;
        len = a * n.min;
        return true;
      case Kind::group: return fixed_length(n.kids[0], len);
      case Kind::complement: return false;
    }
    return false;
  }
  constexpr Follow first_of(std::uint32_t id, const Follow& after) const {
    const Node& n = ast_.nodes[id];
    Follow f;
    const auto merge = [&](const Follow& o) {
      f.first.add(o.first);
      f.first.normalise();
      f.unsafe_look = f.unsafe_look || o.unsafe_look;
    };
    switch (n.kind) {
      case Kind::empty: return after;
      case Kind::set: f.first = n.set; return f;
      case Kind::look:
        f = after;
        if (n.look == Look::text_end) return f;
        if (n.look == Look::line_end) {
          f.first.add('\n', '\n');
          f.first.normalise();
          return f;
        }
        f.unsafe_look = true;
        return f;
      case Kind::concat: {
        f = after;
        for (std::size_t i = n.kids.size(); i-- > 0;) f = first_of(n.kids[i], f);
        return f;
      }
      case Kind::alternate:
        for (auto k : n.kids) merge(first_of(k, after));
        return f;
      case Kind::repeat:
        f = first_of(n.kids[0], after);
        if (n.min == 0) merge(after);
        return f;
      case Kind::group: return first_of(n.kids[0], after);
      case Kind::intersect: case Kind::complement: f.unsafe_look = true; return f;
    }
    return f;
  }
  constexpr void check_atomics(std::uint32_t id, const Follow& after, bool extended) {
    const Node n = ast_.nodes[id];
    if (n.kind == Kind::group && n.atomic) {
      std::uint64_t len = 0;
      bool good = !extended && fixed_length(n.kids[0], len);
      const Node& body = ast_.nodes[n.kids[0]];
      if (!good && !extended && body.kind == Kind::repeat && body.greedy &&
          ast_.nodes[body.kids[0]].kind == Kind::set) {
        const CodeSet& c = ast_.nodes[body.kids[0]].set;
        good = !after.unsafe_look && c.intersect(after.first).empty();
      }
      if (!good) fail(ErrorCode::atomic_not_regular, n.offset);
    }
    if (n.kind == Kind::concat) {
      Follow f = after;
      for (std::size_t i = n.kids.size(); i-- > 0;) {
        check_atomics(n.kids[i], f, extended);
        f = first_of(n.kids[i], f);
      }
    } else if (n.kind == Kind::repeat && n.max > 1) {
      Follow f = first_of(n.kids[0], after);
      f.first.add(after.first);
      f.first.normalise();
      f.unsafe_look = f.unsafe_look || after.unsafe_look;
      check_atomics(n.kids[0], f, extended);
    } else {
      const bool ext = extended || n.kind == Kind::intersect || n.kind == Kind::complement;
      for (auto k : n.kids) check_atomics(k, after, ext);
    }
  }
};

constexpr ParseResult parse(std::string_view pattern, Syntax syntax = {}) {
  return Parser(pattern, syntax).run();
}

}  // namespace derivative
