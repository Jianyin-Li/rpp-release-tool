#include "overrides.hpp"

#include <fstream>
#include <sstream>
#include <vector>

#include "i18n.hpp"

namespace rpp {
namespace {

std::vector<std::string> split_ws(const std::string& line) {
  std::vector<std::string> out;
  std::istringstream is(line);
  std::string token;
  while (is >> token) out.push_back(token);
  return out;
}

}  // namespace

fs::path overrides_path(const fs::path& base) { return base / "conf" / "overrides"; }

Overrides load_overrides(const fs::path& base, std::string* error) {
  Overrides out;
  const fs::path path = overrides_path(base);
  std::error_code ec;
  if (!fs::exists(path, ec)) return out;

  std::ifstream in(path);
  if (!in) {
    if (error != nullptr) *error = trf("err.cannot_read", path.string(), "overrides");
    return out;
  }

  std::string line;
  int lineno = 0;
  std::string bad;
  while (std::getline(in, line)) {
    ++lineno;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    const auto hash = line.find('#');
    if (hash != std::string::npos) line.erase(hash);
    const auto tokens = split_ws(line);
    if (tokens.empty()) continue;
    // The archive format allows the section to be omitted.
    if (tokens.size() < 2) {
      if (bad.empty()) bad = std::to_string(lineno);
      continue;
    }
    OverrideEntry entry;
    entry.priority = tokens[1];
    if (tokens.size() >= 3) entry.section = tokens[2];
    out[tokens[0]] = entry;
  }

  if (!bad.empty() && error != nullptr) {
    *error = trf("override.malformed", path.string(), bad);
  }
  return out;
}

}  // namespace rpp
