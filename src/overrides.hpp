#pragma once

#include <map>
#include <string>

#include "model.hpp"

namespace rpp {

// One line of <repo>/conf/overrides. reprepro (like the Debian archive) can
// fill in Priority and Section for packages whose control file omits them.
struct OverrideEntry {
  std::string priority;
  std::string section;
};

using Overrides = std::map<std::string, OverrideEntry>;

// <repo>/conf/overrides. The file is optional.
fs::path overrides_path(const fs::path& base);

// Parses "<package> <priority> <section>" lines, '#' comments and blank lines
// ignored. A missing file yields an empty map; a malformed line is skipped and
// reported in `error` (kept as a single string so the caller can show it).
Overrides load_overrides(const fs::path& base, std::string* error = nullptr);

}  // namespace rpp
