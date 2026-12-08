// PolicyFileLookupTest.cpp - which permutation_test_policies.json palvalidator uses (DESIGN.md 9.3,
// step 9g).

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
      if (const char* old = std::getenv(kPermutationPoliciesEnvironmentVariable))
        mOld = old;
      if (value)
        setenv(kPermutationPoliciesEnvironmentVariable, value->c_str(), 1);
      else
        unsetenv(kPermutationPoliciesEnvironmentVariable);
    }
    ~ScopedPoliciesVariable()
    {
      if (mOld)
        setenv(kPermutationPoliciesEnvironmentVariable, mOld->c_str(), 1);
      else
        unsetenv(kPermutationPoliciesEnvironmentVariable);
    }

  private:
    std::optional<std::string> mOld;
  };

  /// <root>/bin, <root>/share/palvalidator and a working directory <root>/work, made current.
  struct Tree
  {
    fs::path saved = fs::current_path();
    fs::path root = fs::temp_directory_path() / "palvalidator_policy_lookup";
    fs::path bin = root / "bin", work = root / "work", share = root / "share" / "palvalidator";
    Tree()
    {
      fs::remove_all(root);
      fs::create_directories(bin);
      fs::create_directories(work);
      fs::create_directories(share);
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
    static fs::path valid(const fs::path& f)
    {
      fs::copy_file(PALVALIDATOR_POLICIES_FILE, f, fs::copy_options::overwrite_existing);
      return f;
    }
  };

  const std::string kNew = kPermutationPoliciesFileName;
}

TEST_CASE("permutation_test_policies.json: option, variable, working directory, installed, next to the executable",
          "[PolicyFileLookup]")
{
  Tree t;
  const ScopedPoliciesVariable unset(std::nullopt);
  const fs::path given = Tree::touch(t.root / "given.json");
  const fs::path env = Tree::touch(t.root / "env.json");
  Tree::touch(t.work / kNew);
  Tree::touch(t.share / kNew);
  Tree::touch(t.bin / kNew);

  CHECK(locatePolicyFile(given.string(), t.bin).found->source == "--permutation-policy-file");
  {
    const ScopedPoliciesVariable set(env.string());
    CHECK(locatePolicyFile(std::nullopt, t.bin).found->source == "PALVALIDATOR_PERMUTATION_POLICIES");
  }
  CHECK(locatePolicyFile(std::nullopt, t.bin).found->source == "working directory");
  fs::remove(t.work / kNew);
  CHECK(locatePolicyFile(std::nullopt, t.bin).found->file == t.share / kNew);
  fs::remove(t.share / kNew);
  const auto next = locatePolicyFile(std::nullopt, t.bin);
  CHECK(next.found->source == "next to the executable");
  fs::remove(t.bin / kNew);
  const auto none = locatePolicyFile(std::nullopt, t.bin);
  CHECK_FALSE(none.found);   // palvalidator then uses the built-in defaults
  CHECK(none.looked.size() == 5);   // option, variable, and three places

  CHECK_THROWS_WITH(locatePolicyFile((t.root / "typo.json").string(), t.bin),
                    ContainsSubstring("--permutation-policy-file") && ContainsSubstring("does not exist"));
  const ScopedPoliciesVariable stale((t.root / "stale.json").string());
  CHECK_THROWS_WITH(locatePolicyFile(std::nullopt, t.bin), ContainsSubstring("PALVALIDATOR_PERMUTATION_POLICIES="));
}

TEST_CASE("permutation_test_policies.json: a file found must load; the defaults apply only when none is found",
          "[PolicyFileLookup]")
{
  Tree t;
  const ScopedPoliciesVariable unset(std::nullopt);
  std::ostringstream log;

  SECTION("no file anywhere: the built-in defaults, with the places looked")
  {
    const PolicyConfiguration c = loadPolicyConfiguration(std::nullopt, t.bin, log);
    CHECK(c.getDefaultPolicy() == PolicyConfiguration::createDefault().getDefaultPolicy());
    CHECK_THAT(log.str(), ContainsSubstring("No permutation-test policy configuration found (looked at: "
                                            "--permutation-policy-file: not given"));
  }
  SECTION("a valid file: loaded and reported")
  {
    Tree::valid(t.share / kNew);
    loadPolicyConfiguration(std::nullopt, t.bin, log);
    CHECK_THAT(log.str(), ContainsSubstring("Permutation-test policy configuration: " + (t.share / kNew).string() +
                                            " (installed)"));
  }
  SECTION("a file found that does not load is an error, wherever it was found")
  {
    std::ofstream(t.work / kNew) << "{ not json";
    Tree::valid(t.share / kNew);   // a valid later file must not be used instead
    CHECK_THROWS_WITH(loadPolicyConfiguration(std::nullopt, t.bin, log),
                      ContainsSubstring("cannot load the permutation-test policy configuration") &&
                        ContainsSubstring("(working directory)"));
    const fs::path bad = t.root / "bad.json";
    std::ofstream(bad) << "[1, 2";
    CHECK_THROWS_AS(loadPolicyConfiguration(bad.string(), t.bin, log), PolicyFileError);
    CHECK(log.str().find("using defaults") == std::string::npos);
  }
}
