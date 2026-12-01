#pragma once

#include <string>
#include <vector>

#include "model.hpp"
#include "overrides.hpp"

namespace rpp {

struct CheckInput {
  const Artifacts* art = nullptr;
  const Policy* policy = nullptr;
  // <repo>/conf/overrides, when the repository has one: it can supply the
  // Priority/Section that a .deb leaves out, so such a package is not blocked.
  const Overrides* overrides = nullptr;
  std::vector<std::string> target_archs;  // binary architectures, may contain "source"
};

std::vector<Issue> run_checks(const CheckInput& in);

// .changes files whose Distribution does not match `dist` (Codename, or the
// unstable / experimental suite name). Empty when everything matches or there
// is no .changes (binary-only upload).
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
