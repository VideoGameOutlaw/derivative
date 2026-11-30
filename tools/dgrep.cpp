// dgrep: search files for lines that match a pattern.
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <thread>

#include "derivative/regex.hpp"

namespace fs = std::filesystem;
using namespace derivative;

namespace {

struct Settings {
  std::string pattern;
  Options options;
  std::vector<std::string> paths;
  bool recursive = false, line_numbers = false, invert = false, count = false, names_only = false;
  bool only_matching = false, whole_word = false, whole_line = false, hidden = false;
  int file_names = -1;  // -1: when there is more than one file
  int colour = -1;      // -1: when the output is a terminal
  unsigned jobs = 0;
};

constexpr const char* usage =
    "usage: dgrep [options] PATTERN [PATH...]\n"
    "  -r, --recursive        search directories (the default when no path is given)\n"
    "  -i, --ignore-case      fold case\n"
    "  -v, --invert-match     lines that do not match\n"
    "  -n, --line-number      print line numbers\n"
    "  -c, --count            print the number of matching lines per file\n"
    "  -l, --files-with-matches  print only file names\n"
    "  -o, --only-matching    print only the matching parts\n"
    "  -w, --word-regexp      match whole words\n"
    "  -x, --line-regexp      match whole lines\n"
    "  -h, -H                 never / always print file names\n"
    "  -u                     Unicode \\w \\d \\s\n"
    "      --posix            leftmost-longest matches\n"
    "      --hidden           also search hidden files and directories\n"
    "      --color=WHEN       always, never or auto\n"
    "  -j N                   number of threads\n"
    "      --explain          print the search strategy and exit\n"
    "Exit status: 0 if a line matched, 1 if none did, 2 on error.\n";

struct File {
  const char* data = nullptr;
  std::size_t size = 0;
  std::string buffer;
  bool mapped = false, ok = false;
  explicit File(const std::string& path) {
    const int fd = path == "-" ? 0 : open(path.c_str(), O_RDONLY);
    if (fd < 0) return;
    struct stat st {};
    if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0) {
      size = static_cast<std::size_t>(st.st_size);
      void* p = mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0);
      if (p != MAP_FAILED) {
        data = static_cast<const char*>(p);
        mapped = ok = true;
      }
    }
    if (!ok) {
      char chunk[65536];
      ssize_t n = 0;
      while ((n = read(fd, chunk, sizeof chunk)) > 0) buffer.append(chunk, static_cast<std::size_t>(n));
      ok = n == 0;
      data = buffer.data();
      size = buffer.size();
    }
    if (fd != 0) close(fd);
  }
  ~File() {
    if (mapped) munmap(const_cast<char*>(data), size);
  }
  File(const File&) = delete;
  File& operator=(const File&) = delete;
};

class Searcher {
 public:
  Searcher(const Settings& s, bool names, bool colour)
      : s_(s), names_(names), colour_(colour), re_(s.pattern, s.options) {
    // A whole-buffer scan is only safe if no match can span lines and no
    // zero-width test can tell a line end from a text end.
    whole_buffer_ = !re_.ast().has_looks && !re_.ast().has_extended && !s.invert && !can_match_newline();
  }
  // Returns the number of matching lines and appends output to `out`.
  std::size_t run(const std::string& path, std::string& out) {
    const File f(path);
    if (!f.ok) {
      std::fprintf(stderr, "dgrep: %s: %s\n", path.c_str(), std::strerror(errno));
      failed = true;
      return 0;
    }
    const std::string_view all(f.data, f.size);
    const bool binary = std::memchr(f.data, 0, std::min<std::size_t>(f.size, 8192)) != nullptr;
    const std::string shown = path == "-" ? "(standard input)" : path;
    std::size_t hits = 0, line = 1, counted = 0;
    for (std::size_t at = 0; at < all.size();) {
      std::size_t begin = at;
      if (whole_buffer_) {
        const auto m = re_.find(all, at);
        if (!m) break;
        // An empty match at the very end of the file is not on any line.
        if (m->begin >= all.size()) break;
        const auto nl = m->begin == 0 ? std::string_view::npos : all.rfind('\n', m->begin - 1);
        begin = nl == std::string_view::npos || nl < at ? at : nl + 1;
      }
      const void* e = std::memchr(all.data() + begin, '\n', all.size() - begin);
      const std::size_t end = e ? static_cast<std::size_t>(static_cast<const char*>(e) - all.data()) : all.size();
      const std::string_view text = all.substr(begin, end - begin);
      at = end + 1;
      if (!whole_buffer_ && re_.is_match(text) == s_.invert) continue;
      ++hits;
      if (s_.names_only) break;
      if (s_.count) continue;
      if (binary) {
        out += "Binary file " + shown + " matches\n";
        return hits;
      }
      if (s_.line_numbers) {
        line += static_cast<std::size_t>(std::count(all.begin() + static_cast<std::ptrdiff_t>(counted),
                                                    all.begin() + static_cast<std::ptrdiff_t>(begin), '\n'));
        counted = begin;
      }
      print(shown, line, text, out);
    }
    if (s_.count) {
      if (names_) out += paint("35", shown) + paint("36", ":");
      out += std::to_string(hits) + "\n";
    } else if (s_.names_only && hits) {
      out += paint("35", shown) + "\n";
    }
    return hits;
  }
  std::string explain() { return re_.explain(); }
  bool failed = false;

 private:
  const Settings& s_;
  bool names_, colour_, whole_buffer_ = false;
  Regex re_;

  bool can_match_newline() const {
    for (const auto& n : re_.ast().nodes)
      if (n.kind == Kind::set && n.set.contains('\n')) return true;
    return false;
  }
  std::string paint(const char* code, std::string_view s) const {
    if (!colour_) return std::string(s);
    return "\x1b[" + std::string(code) + "m" + std::string(s) + "\x1b[0m";
  }
  void prefix(const std::string& name, std::size_t line, std::string& out) const {
    if (names_) out += paint("35", name) + paint("36", ":");
    if (s_.line_numbers) out += paint("32", std::to_string(line)) + paint("36", ":");
  }
  void print(const std::string& name, std::size_t line, std::string_view text, std::string& out) {
    if (s_.only_matching && !s_.invert) {
      for (const Span& m : re_.find_all(text)) {
        if (m.begin == m.end) continue;
        prefix(name, line, out);
        out += paint("1;34", text.substr(m.begin, m.end - m.begin)) + "\n";
      }
      return;
    }
    prefix(name, line, out);
    if (colour_ && !s_.invert) {
      std::size_t done = 0;
      for (const Span& m : re_.find_all(text)) {
        if (m.begin == m.end) continue;
        out += text.substr(done, m.begin - done);
        out += paint("1;34", text.substr(m.begin, m.end - m.begin));
        done = m.end;
      }
      out += text.substr(done);
    } else {
      out += text;
    }
    out += '\n';
  }
};

std::vector<std::string> collect(const Settings& s, bool& failed) {
  std::vector<std::string> files;
  for (const auto& p : s.paths) {
    std::error_code ec;
    if (p == "-" || !fs::is_directory(p, ec)) {
      files.push_back(p);
      continue;
    }
    if (!s.recursive) {
      std::fprintf(stderr, "dgrep: %s: is a directory\n", p.c_str());
      failed = true;
      continue;
    }
    std::vector<std::string> found;
    auto it = fs::recursive_directory_iterator(p, fs::directory_options::skip_permission_denied, ec);
    for (; it != fs::recursive_directory_iterator(); it.increment(ec)) {
      if (ec) break;
      const std::string name = it->path().filename().string();
      if (!s.hidden && name.size() > 1 && name[0] == '.') {
        if (it->is_directory(ec)) it.disable_recursion_pending();
        continue;
      }
      if (it->is_regular_file(ec) && !it->is_symlink(ec)) found.push_back(it->path().string());
    }
    std::sort(found.begin(), found.end());
    files.insert(files.end(), found.begin(), found.end());
  }
  return files;
}

// Returns false on a usage error.
bool parse_arguments(int argc, char** argv, Settings& s, bool& explain) {
  bool have_pattern = false, only_paths = false;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if (only_paths || a.size() < 2 || a[0] != '-') {
      if (have_pattern) s.paths.push_back(a);
      else s.pattern = a, have_pattern = true;
      continue;
    }
    if (a == "--") { only_paths = true; continue; }
    if (a.starts_with("--")) {
      if (a == "--recursive") s.recursive = true;
      else if (a == "--ignore-case") s.options.syntax.ignore_case = true;
      else if (a == "--invert-match") s.invert = true;
      else if (a == "--line-number") s.line_numbers = true;
      else if (a == "--count") s.count = true;
      else if (a == "--files-with-matches") s.names_only = true;
      else if (a == "--only-matching") s.only_matching = true;
      else if (a == "--word-regexp") s.whole_word = true;
      else if (a == "--line-regexp") s.whole_line = true;
      else if (a == "--posix") s.options.semantics = Semantics::leftmost_longest;
      else if (a == "--hidden") s.hidden = true;
      else if (a == "--color" || a == "--color=always") s.colour = 1;
      else if (a == "--color=never") s.colour = 0;
      else if (a == "--color=auto") s.colour = -1;
      else if (a == "--explain") explain = true;
      else return false;
      continue;
    }
    for (std::size_t k = 1; k < a.size(); ++k) {
      const auto value = [&]() -> std::string {
        std::string v = a.substr(k + 1);
        if (v.empty() && i + 1 < argc) v = argv[++i];
        k = a.size();
        return v;
      };
      switch (a[k]) {
        case 'r': case 'R': s.recursive = true; break;
        case 'i': s.options.syntax.ignore_case = true; break;
        case 'v': s.invert = true; break;
        case 'n': s.line_numbers = true; break;
        case 'c': s.count = true; break;
        case 'l': s.names_only = true; break;
        case 'o': s.only_matching = true; break;
        case 'w': s.whole_word = true; break;
        case 'x': s.whole_line = true; break;
        case 'h': s.file_names = 0; break;
        case 'H': s.file_names = 1; break;
        case 'u': s.options.syntax.unicode = true; break;
        case 'j': s.jobs = static_cast<unsigned>(std::strtoul(value().c_str(), nullptr, 10)); break;
        case 'e': s.pattern = value(); have_pattern = true; break;
        default: return false;
      }
    }
  }
  return have_pattern;
}

}  // namespace

int main(int argc, char** argv) {
  Settings s;
  bool explain = false;
  if (!parse_arguments(argc, argv, s, explain)) {
    std::fputs(usage, stderr);
    return 2;
  }
  if (s.whole_line) s.pattern = "^(?:" + s.pattern + ")$";
  else if (s.whole_word) s.pattern = "\\b(?:" + s.pattern + ")\\b";
  if (s.paths.empty()) {
    const bool stdin_is_file = !isatty(0) && !s.recursive;
    s.paths.push_back(stdin_is_file ? "-" : ".");
    if (!stdin_is_file) s.recursive = true;
  }
  const bool colour = s.colour == 1 || (s.colour == -1 && isatty(1) && !std::getenv("NO_COLOR"));
  bool failed = false;
  try {
    if (explain) {
      std::printf("%s\n", Searcher(s, false, false).explain().c_str());
      return 0;
    }
    Searcher probe(s, false, false);  // report syntax errors before starting threads
  } catch (const SyntaxError& e) {
    std::fprintf(stderr, "dgrep: %s\n  %s\n  %*s^\n", e.what(), s.pattern.c_str(), static_cast<int>(e.offset), "");
    return 2;
  }
  const auto files = collect(s, failed);
  const bool names = s.file_names == 1 || (s.file_names == -1 && (s.recursive || s.paths.size() > 1));
  const std::size_t threads = std::clamp<std::size_t>(s.jobs ? s.jobs : std::thread::hardware_concurrency(), 1,
                                                      std::max<std::size_t>(1, files.size()));
  // Workers finish files in any order; output is written in file order.
  std::vector<std::string> results(files.size());
  std::vector<char> done(files.size(), 0);
  std::mutex lock;
  std::condition_variable ready;
  std::atomic<std::size_t> next{0};
  std::atomic<bool> any{false}, error{false};
  std::vector<std::thread> pool;
  for (std::size_t t = 0; t < threads; ++t)
    pool.emplace_back([&] {
      Searcher searcher(s, names, colour);
      for (std::size_t i; (i = next++) < files.size();) {
        std::string out;
        try {
          if (searcher.run(files[i], out)) any = true;
        } catch (const ResourceLimit& e) {
          std::fprintf(stderr, "dgrep: %s: %s\n", files[i].c_str(), e.what());
          error = true;
        }
        const std::lock_guard guard(lock);
        results[i] = std::move(out);
        done[i] = 1;
        ready.notify_one();
      }
      if (searcher.failed) error = true;
    });
  for (std::size_t i = 0; i < files.size(); ++i) {
    std::unique_lock guard(lock);
    ready.wait(guard, [&] { return done[i] != 0; });
    const std::string out = std::move(results[i]);
    guard.unlock();
    std::fwrite(out.data(), 1, out.size(), stdout);
  }
  for (auto& t : pool) t.join();
  return error || failed ? 2 : any ? 0 : 1;
}
