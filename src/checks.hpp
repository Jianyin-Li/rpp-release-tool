#pragma once

#include <string>
#include <vector>

#include "model.hpp"

namespace rpp {

struct CheckInput {
  const Artifacts* art = nullptr;
  const Policy* policy = nullptr;
  std::vector<std::string> target_archs;  // binary architectures, may contain "source"
};

std::vector<Issue> run_checks(const CheckInput& in);

// Artifacts whose Distribution field does not match `dist` (Suite, Codename
// or AlsoAcceptFor). Empty when everything matches or there is nothing to
// check (binary-only upload); reprepro applies the same rule.
std::vector<fs::path> distribution_mismatches(const Distribution& dist,
                                              const Artifacts& art);

// Shared mapping of the policy strings ("error" / "warn" / "ignore").
inline Severity policy_severity(const std::string& v, Severity fallback) {
  if (v == "error") return Severity::Block;
  if (v == "warn") return Severity::Warn;
  if (v == "ignore") return Severity::Ok;
  return fallback;
}

bool has_blocking(const std::vector<Issue>& issues);
int count_issues(const std::vector<Issue>& issues, Severity sev);

}  // namespace rpp
