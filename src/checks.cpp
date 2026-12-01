#include "checks.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <sstream>

#include "exec.hpp"
#include "i18n.hpp"
#include "reprepro_conf.hpp"
#include "scan.hpp"

namespace rpp {
namespace {

bool is_binary_arch(const std::string& a) { return !a.empty() && a != "source"; }

std::vector<std::string> dsc_binaries(const DscInfo& d) {
  std::string raw = d.field("Binary");
  std::vector<std::string> out;
  std::string cur;
  for (char c : raw) {
    if (c == ',' || std::isspace(static_cast<unsigned char>(c))) {
      if (!cur.empty()) {
        out.push_back(cur);
        cur.clear();
      }
    } else {
      cur.push_back(c);
    }
  }
  if (!cur.empty()) out.push_back(cur);
  return out;
}

bool is_source_artifact_for(const fs::path& p, const DscInfo& d) {
  auto name = p.filename().string();
  if (name.find(".orig.tar") != std::string::npos ||
      name.find(".debian.tar") != std::string::npos) {
    return true;
  }
  // Native source packages use <source>_<version>.tar.*; a binary release
  // bundle such as foo_1.0_linux_amd64.tar.gz does not match this.
  // dpkg-source writes filenames without the epoch ("1:2.0" -> "foo_2.0").
  auto src = dsc_source_name(d);
  auto ver = d.field("Version");
  auto colon = ver.find(':');
  if (colon != std::string::npos) ver = ver.substr(colon + 1);
  if (!src.empty() && !ver.empty()) {
    auto native = src + "_" + ver + ".tar.";
    if (name.rfind(native, 0) == 0) return true;
  }
  return false;
}

}  // namespace

int count_issues(const std::vector<Issue>& issues, Severity sev) {
  return static_cast<int>(std::count_if(issues.begin(), issues.end(),
                                        [&](const Issue& i) { return i.sev == sev; }));
}

bool has_blocking(const std::vector<Issue>& issues) {
  return count_issues(issues, Severity::Block) > 0;
}

std::vector<fs::path> distribution_mismatches(const Distribution& dist,
                                              const Artifacts& art) {
  std::vector<fs::path> out;
  auto check = [&](const fs::path& file, const std::string& value) {
    std::istringstream is(value);
    std::string one;
    while (is >> one) {
      if (distribution_accepts(dist, one)) return;
    }
    out.push_back(file);
  };
  // Distribution is a .changes field (Debian Policy 5.6.14); .dsc files do
  // not carry one.
  for (const auto& p : art.changes) check(p, control_distribution(p));
  return out;
}

std::vector<Issue> run_checks(const CheckInput& in) {
  std::vector<Issue> r;
  const Artifacts& a = *in.art;
  const Policy& pol = *in.policy;

  std::set<std::string> targets;
  for (const auto& x : in.target_archs) {
    if (is_binary_arch(x)) targets.insert(x);
  }

  // ---- scene -------------------------------------------------------------
  switch (a.scene) {
    case Scene::Both:
      r.push_back({Severity::Ok, "scene.both", tr("scan.scene.both"), {}, a.dir});
      break;
    case Scene::BinaryOnly:
      r.push_back({Severity::Warn, "scene.binary", tr("scan.scene.binary"), {}, a.dir});
      break;
    case Scene::SourceOnly:
      r.push_back({Severity::Warn, "scene.source", tr("scan.scene.source"), {}, a.dir});
      break;
    case Scene::Empty:
      r.push_back({Severity::Block, "scene.empty", tr("scan.scene.empty"), {}, a.dir});
      break;
  }

  // ---- source package ----------------------------------------------------
  std::set<std::string> listed_files;
  for (const auto& d : a.dscs) {
    if (!d.has("Priority")) {
      r.push_back({Severity::Warn, "dsc.no_priority", tr("check.dsc.no_priority"), {}, d.path});
    }
    if (!d.has("Version") || d.field("Version").empty()) {
      r.push_back({Severity::Block, "dsc.no_version", tr("check.dsc.no_version"), {}, d.path});
    } else {
      r.push_back({Severity::Ok, "dsc.version", trf("scan.source_version", d.field("Version")), {}, d.path});
    }
    if (dsc_source_name(d).empty()) {
      r.push_back({Severity::Block, "dsc.no_source", tr("check.dsc.no_source"), {}, d.path});
    }
    if (!d.has_files_block) {
      r.push_back({Severity::Block, "dsc.no_files", tr("check.dsc.no_files"), {}, d.path});
    }
    for (const auto& f : d.files) {
      listed_files.insert(f.name);
      fs::path fp = d.path.parent_path() / f.name;
      std::error_code ec;
      if (!fs::exists(fp, ec)) {
        r.push_back({Severity::Block, "file.missing", trf("check.file.missing", f.name), {}, fp});
        continue;
      }
      auto actual = file_size_of(fp);
      if (f.size != 0 && actual != f.size) {
        r.push_back({Severity::Block, "file.size",
                     trf("check.file.size", f.name, f.size, actual), {}, fp});
        continue;
      }
      if (!f.md5.empty()) {
        auto got = md5_file(fp);
        if (got != f.md5) {
          r.push_back({Severity::Block, "file.md5", trf("check.file.md5", f.name), {}, fp});
          continue;
        }
      }
      if (!f.sha256.empty()) {
        auto got = sha256_file(fp);
        if (got != f.sha256) {
          auto sev = policy_severity(pol.sha256, Severity::Block);
          if (sev != Severity::Ok) {
            r.push_back({sev, "file.sha256", trf("check.file.sha256", f.name), {}, fp});
          }
          continue;
        }
      }
      r.push_back({Severity::Ok, "file.ok", trf("check.file.ok", f.name), {}, fp});
    }
  }

  // ---- orphan source artifacts ------------------------------------------
  // A bundle may ship several source packages, each with its own tarballs, so
  // every directory holding a .dsc is inspected against the .dsc files it
  // contains.
  if (!a.dscs.empty()) {
    std::map<fs::path, std::vector<const DscInfo*>> by_dir;
    for (const auto& d : a.dscs) by_dir[d.path.parent_path()].push_back(&d);
    std::error_code ec;
    for (const auto& [dir, dscs] : by_dir) {
      for (auto& e : fs::directory_iterator(dir,
                                            fs::directory_options::skip_permission_denied, ec)) {
        if (!e.is_regular_file(ec)) continue;
        auto name = e.path().filename().string();
        auto ext = e.path().extension().string();
        if (ext == ".deb" || ext == ".dsc" || ext == ".changes" || ext == ".buildinfo" ||
            ext == ".asc" || ext == ".sig")
          continue;
        bool referenced = false;
        for (const auto* d : dscs) {
          if (is_source_artifact_for(e.path(), *d)) {
            referenced = true;
            break;
          }
        }
        if (!referenced) continue;
        if (!listed_files.count(name)) {
          r.push_back({Severity::Warn, "file.unlisted", trf("check.file.unlisted", name), {}, e.path()});
        }
      }
    }
  }

  // ---- binary packages ---------------------------------------------------
  // A directory can hold several independent packages (one source package per
  // package build).  Group them by (Source, Version) and match every .deb to
  // its own group through the control fields instead of assuming a single
  // global source.
  struct SrcGroup {
    const DscInfo* dsc = nullptr;
    std::set<std::string> binaries;  // declared in the .dsc Binary field
    std::set<std::string> packages;  // .deb files present
    std::set<std::string> archs;
    std::size_t debs = 0;
  };
  std::map<std::pair<std::string, std::string>, SrcGroup> groups;
  for (const auto& d : a.dscs) {
    auto name = dsc_source_name(d);
    auto version = d.field("Version");
    if (name.empty() || version.empty()) continue;  // already reported
    auto key = std::make_pair(name, version);
    auto [it, inserted] = groups.emplace(key, SrcGroup{});
    auto& g = it->second;
    if (!inserted && g.dsc != nullptr) {
      r.push_back({Severity::Block, "dsc.duplicate",
                   trf("check.dsc.duplicate", name, version,
                       g.dsc->path.filename().string(), d.path.filename().string()),
                   {}, d.path});
      continue;
    }
    g.dsc = &d;
    for (const auto& b : dsc_binaries(d)) g.binaries.insert(b);
  }

  std::string known_sources;
  for (const auto& [key, g] : groups) {
    (void)g;
    if (!known_sources.empty()) known_sources += ", ";
    known_sources += key.first;
  }

  auto group_of = [&](const DebInfo& d) -> SrcGroup* {
    auto name = deb_source_name(d);
    auto exact = groups.find({name, d.version});
    if (exact != groups.end()) return &exact->second;
    for (auto& [key, g] : groups) {
      if (key.first == name) return &g;
    }
    return nullptr;
  };

  std::set<std::string> buildinfo_archs;
  for (const auto& b : a.buildinfos) {
    auto stem = b.stem().string();  // foo_1.0_amd64
    auto us = stem.rfind('_');
    if (us != std::string::npos) buildinfo_archs.insert(stem.substr(us + 1));
  }

  for (const auto& d : a.debs) {
    if (d.package.empty() || d.version.empty() || d.arch.empty()) {
      r.push_back({Severity::Block, "deb.unreadable",
                   trf("err.cannot_read", d.path.filename().string(), "dpkg-deb -f"), {}, d.path});
      continue;
    }

    SrcGroup* g = group_of(d);
    if (g != nullptr) {
      g->packages.insert(d.package);
      g->archs.insert(d.arch);
      ++g->debs;
      if (g->dsc != nullptr && !g->dsc->field("Version").empty() &&
          d.version != g->dsc->field("Version")) {
        r.push_back({Severity::Block, "deb.version",
                     trf("check.deb.version", d.path.filename().string(), d.version,
                         g->dsc->field("Version")),
                     {}, d.path});
      }
      if (!g->binaries.empty() && !g->binaries.count(d.package)) {
        r.push_back({Severity::Warn, "deb.binary", trf("check.deb.binary", d.package), {}, d.path});
      }
    } else if (!a.dscs.empty()) {
      // Source packages were shipped, but none of them builds this binary.
      r.push_back({Severity::Block, "deb.source",
                   trf("check.deb.source", d.path.filename().string(), deb_source_name(d),
                       known_sources),
                   {}, d.path});
    }

    if (d.arch != "all" && !targets.empty() && !targets.count(d.arch)) {
      r.push_back({Severity::Warn, "deb.arch",
                   trf("check.deb.arch", d.path.filename().string(), d.arch), {}, d.path});
    }
    if (d.priority.empty()) {
      const OverrideEntry* ov = nullptr;
      if (in.overrides != nullptr) {
        auto it = in.overrides->find(d.package);
        if (it != in.overrides->end() && !it->second.priority.empty()) ov = &it->second;
      }
      if (ov != nullptr) {
        r.push_back({Severity::Ok, "deb.priority_override",
                     trf("check.deb.priority_override", d.path.filename().string(),
                         ov->priority),
                     {}, d.path});
      } else {
        r.push_back({Severity::Block, "deb.no_priority",
                     trf("check.deb.no_priority", d.path.filename().string()), {}, d.path});
      }
    }
    if (d.arch == "all") {
      r.push_back({Severity::Ok, "deb.all", trf("check.deb.all", d.package), {}, d.path});
    } else {
      r.push_back({Severity::Ok, "deb", d.package + " " + d.version + " (" + d.arch + ")", {}, d.path});
    }

    auto bi_sev = policy_severity(pol.buildinfo, Severity::Warn);
    if (bi_sev != Severity::Ok && !buildinfo_archs.count(d.arch)) {
      r.push_back({bi_sev, "buildinfo.missing", trf("check.buildinfo.missing", d.path.filename().string()),
                   {}, d.path});
    }
  }

  // Binaries declared by a .dsc but not shipped next to it.  This is
  // legitimate when only a subset is being published, so it stays a warning;
  // a source-only publish is not flagged at all.
  for (const auto& [key, g] : groups) {
    (void)key;
    if (g.dsc == nullptr || g.debs == 0) continue;
    for (const auto& b : g.binaries) {
      if (!g.packages.count(b)) {
        r.push_back({Severity::Warn, "deb.declared_missing",
                     trf("check.deb.declared_missing", b), {}, g.dsc->path});
      }
    }
  }

  // Architecture coverage, per package group: one source may only build for a
  // subset of the target architectures even though another one builds them all.
  if (!targets.empty() && !a.debs.empty() && !a.dscs.empty()) {
    auto miss_sev = policy_severity(pol.missing_arch, Severity::Block);
    for (const auto& [key, g] : groups) {
      if (g.dsc == nullptr || g.debs == 0) continue;
      bool only_all = g.archs.size() == 1 && g.archs.count("all") != 0;
      for (const auto& t : targets) {
        if (!g.archs.count(t) && !only_all && miss_sev != Severity::Ok) {
          r.push_back({miss_sev, "arch.missing",
                       trf("check.arch.missing_source", key.first, t), {}, a.dir});
        }
      }
      for (const auto& h : g.archs) {
        if (h != "all" && !targets.count(h)) {
          r.push_back({Severity::Warn, "arch.extra",
                       trf("check.arch.extra_source", key.first, h), {}, a.dir});
        }
      }
    }
  }

  // Binary-only consistency.
  if (a.dscs.empty() && a.debs.size() > 1) {
    std::set<std::string> versions, sources;
    for (const auto& d : a.debs) {
      if (!d.version.empty()) versions.insert(d.version);
      auto s = deb_source_name(d);
      if (!s.empty()) sources.insert(s);
    }
    if (versions.size() > 1) {
      r.push_back({Severity::Block, "binary.version_drift",
                   trf("check.binary.version_drift", *versions.begin(), *versions.rbegin()), {}, a.dir});
    }
    if (sources.size() > 1) {
      r.push_back({Severity::Block, "binary.source_drift",
                   trf("check.binary.source_drift", a.debs.front().path.filename().string(), *sources.begin()),
                   {}, a.dir});
    }
  }

  return r;
}

}  // namespace rpp
