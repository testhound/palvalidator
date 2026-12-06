// PolicyFileLookupTest.cpp - which policies.json palvalidator uses (DESIGN.md 9.3, step 9g).

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>

#include "PolicyFileLookup.h"

using namespace palvalidator;
using Catch::Matchers::ContainsSubstring;
namespace fs = std::filesystem;

namespace
{
  class ScopedPoliciesVariable
  {
  public:
    explicit ScopedPoliciesVariable(const std::optional<std::string>& value)
    {
      if (const char* old = std::getenv(kPoliciesEnvironmentVariable))
        mOld = old;
      if (value)
        setenv(kPoliciesEnvironmentVariable, value->c_str(), 1);
      else
        unsetenv(kPoliciesEnvironmentVariable);
    }
    ~ScopedPoliciesVariable()
    {
      if (mOld)
        setenv(kPoliciesEnvironmentVariable, mOld->c_str(), 1);
      else
        unsetenv(kPoliciesEnvironmentVariable);
    }

  private:
    std::optional<std::string> mOld;
  };

  /// <root>/bin, <root>/share/palvalidator and a working directory <root>/work, made current.
  struct Tree
  {
    fs::path saved = fs::current_path();
    fs::path root = fs::temp_directory_path() / "palvalidator_policy_lookup";
    fs::path bin = root / "bin", work = root / "work";
    fs::path installed = root / "share" / "palvalidator" / "policies.json";
    Tree()
    {
      fs::remove_all(root);
      fs::create_directories(bin);
      fs::create_directories(work);
      fs::create_directories(installed.parent_path());
      fs::current_path(work);
    }
    ~Tree()
    {
      fs::current_path(saved);
      fs::remove_all(root);
    }
    static fs::path touch(const fs::path& f)
    {
      std::ofstream(f) << "{}";
      return f;
    }
  };
}

TEST_CASE("policies.json: --policies, the variable, the working directory, installed, next to the executable",
          "[PolicyFileLookup]")
{
  Tree t;
  const ScopedPoliciesVariable unset(std::nullopt);
  const fs::path given = Tree::touch(t.root / "given.json");
  const fs::path env = Tree::touch(t.root / "env.json");
  Tree::touch(t.work / "policies.json");
  Tree::touch(t.installed);
  Tree::touch(t.bin / "policies.json");

  CHECK(locatePolicyFile(given.string(), t.bin).found->source == "--policies");
  {
    const ScopedPoliciesVariable set(env.string());
    CHECK(locatePolicyFile(std::nullopt, t.bin).found->source == "PALVALIDATOR_POLICIES");
  }
  // the working directory comes before the installed file, as before step 9g
  CHECK(locatePolicyFile(std::nullopt, t.bin).found->source == "working directory");
  fs::remove(t.work / "policies.json");
  CHECK(locatePolicyFile(std::nullopt, t.bin).found->file == t.installed);
  fs::remove(t.installed);
  CHECK(locatePolicyFile(std::nullopt, t.bin).found->source == "next to the executable");
  fs::remove(t.bin / "policies.json");
  const auto none = locatePolicyFile(std::nullopt, t.bin);
  CHECK_FALSE(none.found);   // palvalidator then uses the built-in defaults
  CHECK(none.looked.size() == 5);

  CHECK_THROWS_WITH(locatePolicyFile((t.root / "typo.json").string(), t.bin),
                    ContainsSubstring("--policies") && ContainsSubstring("does not exist"));
  const ScopedPoliciesVariable stale((t.root / "stale.json").string());
  CHECK_THROWS_WITH(locatePolicyFile(std::nullopt, t.bin), ContainsSubstring("PALVALIDATOR_POLICIES="));
}

TEST_CASE("policies.json: a file found must load; the defaults apply only when none is found",
          "[PolicyFileLookup]")
{
  Tree t;
  const ScopedPoliciesVariable unset(std::nullopt);
  std::ostringstream log;

  SECTION("no file anywhere: the built-in defaults, with the places looked")
  {
    const PolicyConfiguration c = loadPolicyConfiguration(std::nullopt, t.bin, log);
    CHECK(c.getDefaultPolicy() == PolicyConfiguration::createDefault().getDefaultPolicy());
    CHECK_THAT(log.str(), ContainsSubstring("No policy configuration file found (looked at: --policies: not given"));
  }
  SECTION("a valid file: loaded and reported")
  {
    fs::copy_file(PALVALIDATOR_POLICIES_FILE, t.installed);
    loadPolicyConfiguration(std::nullopt, t.bin, log);
    CHECK_THAT(log.str(), ContainsSubstring("Policy configuration: " + t.installed.string() + " (installed)"));
  }
  SECTION("a file found that does not load is an error, wherever it was found")
  {
    std::ofstream(t.work / "policies.json") << "{ not json";
    Tree::touch(t.installed);   // a valid-looking later file must not be used instead
    CHECK_THROWS_AS(loadPolicyConfiguration(std::nullopt, t.bin, log), PolicyFileError);
    CHECK_THROWS_WITH(loadPolicyConfiguration(std::nullopt, t.bin, log),
                      ContainsSubstring("cannot load the policy configuration") &&
                        ContainsSubstring("(working directory)"));
    const fs::path bad = t.root / "bad.json";
    std::ofstream(bad) << "[1, 2";
    CHECK_THROWS_AS(loadPolicyConfiguration(bad.string(), t.bin, log), PolicyFileError);
    CHECK(log.str().find("using defaults") == std::string::npos);
  }
}
