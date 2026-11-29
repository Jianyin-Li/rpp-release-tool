#pragma once

#include <map>
#include <string>
#include <vector>

#include "model.hpp"

namespace rpp {

struct RepoConf {
  std::vector<Distribution> distributions;
  std::map<std::string, std::string> options;
  std::string error;
  bool ok = false;
};

fs::path resolve_distributions_path(const fs::path& conf);
RepoConf parse_repo_conf(const fs::path& distributions_path);
const Distribution* find_dist(const RepoConf& conf, const std::string& codename);

// True when `name` is the distribution's Codename, or -- for Debian's
// unstable / experimental suites -- its Suite name. This follows the Debian
// Developer's Reference 5.5, not reprepro's own AlsoAcceptFor extension.
bool distribution_accepts(const Distribution& dist, const std::string& name);

// Reads the Distribution field of a .changes / .dsc file. Returns an empty
// string when the field is missing. The value may list several distributions.
std::string control_distribution(const fs::path& file);
const Distribution* find_dist_for_repo(const RepoConf& conf, const Repo& repo);
fs::path effective_base(const Repo& repo, const RepoConf& conf);

}  // namespace rpp
