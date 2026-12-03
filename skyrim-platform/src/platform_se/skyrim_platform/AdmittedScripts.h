#pragma once
#include <cctype>
#include <cstddef>
#include <istream>
#include <string>
#include <unordered_set>

// The admitted-scripts table (ADR-044): Data/Platform/papyrus-scripts.txt,
// laid by the mod layer, read once at Skyrim Platform's load. One line per
// plugin, "<plugin>: <class> <class> ...", a plugin's script class names;
// a line starting with # is a comment. A "<plugin> never: ..." row names
// classes whose events stay blocked in every game whatever admits them,
// because the server owns their one consequence. Names compare without case
// (Papyrus's rule), so the table keeps them lowercase. A "<plugin> host:"
// row was ADR-059's host scope, retired by ADR-062 decision 1: it is
// skipped, and counted, so an older layer file admits nothing through it.
// std only, so the server's T0 build reaches it by path.
namespace AdmittedScriptsTable {

inline std::string Lower(std::string s)
{
  for (auto& c : s) {
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  return s;
}

struct Table
{
  // the classes whose events pass the platform's block
  std::unordered_set<std::string> admitted;
  // the classes whose events stay blocked whatever admits them
  std::unordered_set<std::string> never;
  size_t plugins = 0;
  size_t hostRows = 0;
  size_t neverRows = 0;
};

inline bool EndsWith(const std::string& s, const char* tail, size_t n)
{
  return s.size() > n && s.compare(s.size() - n, n, tail) == 0;
}

// each space-separated name of `rest`, lowercase, into `into`
inline void Names(const std::string& rest,
                  std::unordered_set<std::string>& into)
{
  size_t pos = 0;
  while (pos < rest.size()) {
    auto end = rest.find(' ', pos);
    if (end == std::string::npos) {
      end = rest.size();
    }
    if (end > pos) {
      auto name = rest.substr(pos, end - pos);
      while (!name.empty() && (name.back() == '\r' || name.back() == '\t')) {
        name.pop_back();
      }
      if (!name.empty()) {
        into.insert(Lower(name));
      }
    }
    pos = end + 1;
  }
}

inline Table Parse(std::istream& in)
{
  Table table;
  std::string line;
  while (std::getline(in, line)) {
    if (line.empty() || line[0] == '#') {
      continue;
    }
    auto colon = line.find(": ");
    if (colon == std::string::npos) {
      continue;
    }
    std::string plugin = Lower(line.substr(0, colon));
    while (!plugin.empty() &&
           (plugin.back() == ' ' || plugin.back() == '\t')) {
      plugin.pop_back();
    }
    if (EndsWith(plugin, " host", 5)) {
      ++table.hostRows;
      continue;
    }
    if (EndsWith(plugin, " never", 6)) {
      ++table.neverRows;
      Names(line.substr(colon + 2), table.never);
      continue;
    }
    ++table.plugins;
    Names(line.substr(colon + 2), table.admitted);
  }
  // a class a never row names is never admitted, whichever line admits it
  for (const auto& name : table.never) {
    table.admitted.erase(name);
  }
  return table;
}

}
