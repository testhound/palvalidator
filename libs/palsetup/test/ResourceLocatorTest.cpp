// ResourceLocatorTest.cpp - the lookup of installed data files (DESIGN.md 9.3, step 9g).

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>

#include "ResourceLocator.h"

using namespace mkc_palsetup;
using Catch::Matchers::ContainsSubstring;
namespace fs = std::filesystem;

namespace
{
  constexpr const char* kVariable = "PALSETUP_RESOURCE_LOCATOR_TEST";

  /// Sets or clears an environment variable for one scope.
  class ScopedEnvironment
  {
  public:
    ScopedEnvironment(const char* name, const std::optional<std::string>& value) : mName(name)
    {
      if (const char* old = std::getenv(name))
        mOld = old;
      if (value)
        setenv(name, value->c_str(), 1);
      else
        unsetenv(name);
    }
    ~ScopedEnvironment()
    {
      if (mOld)
        setenv(mName, mOld->c_str(), 1);
      else
        unsetenv(mName);
    }

  private:
    const char* mName;
    std::optional<std::string> mOld;
  };

  fs::path touch(const fs::path& file)
  {
    fs::create_directories(file.parent_path());
    std::ofstream(file) << "{}";
    return file;
  }

  struct Places
  {
    fs::path root = fs::temp_directory_path() / "palsetup_resource_locator_test";
    fs::path first = root / "a" / "data.json";
    fs::path second = root / "b" / "data.json";
    Places() { fs::remove_all(root); }
    ~Places() { fs::remove_all(root); }

    ResourceRequest request(std::optional<std::string> option = std::nullopt) const
    {
      return ResourceRequest{"test file", "--file", option, kVariable,
                             {{"first place", first}, {"second place", second}}};
    }
  };
}

TEST_CASE("locateResource: option, then variable, then the places in order", "[ResourceLocator]")
{
  Places p;
  const ScopedEnvironment unset(kVariable, std::nullopt);
  const fs::path given = touch(p.root / "given.json");
  const fs::path fromEnv = touch(p.root / "env.json");
  touch(p.first);
  touch(p.second);

  CHECK(locateResource(p.request(given.string())).found->source == "--file");
  {
    const ScopedEnvironment set(kVariable, fromEnv.string());
    // the option wins over the variable
    CHECK(locateResource(p.request(given.string())).found->file == given);
    const auto r = locateResource(p.request());
    CHECK(r.found->source == kVariable);
    CHECK(r.found->file == fromEnv);
  }
  {
    const ScopedEnvironment empty(kVariable, std::string());   // set but empty = not set
    CHECK(locateResource(p.request()).found->source == "first place");
  }
  CHECK(locateResource(p.request()).found->file == p.first);
  fs::remove(p.first);
  const auto r = locateResource(p.request());
  CHECK(r.found->source == "second place");
  CHECK(r.found->file == p.second);
  CHECK_THAT(r.lookedText(), ContainsSubstring("--file: not given"));
  CHECK_THAT(r.lookedText(), ContainsSubstring(std::string(kVariable) + ": not set"));
  CHECK_THAT(r.lookedText(), ContainsSubstring(p.first.string() + " (first place): not found"));
}

TEST_CASE("locateResource: a named but missing file is an error; nothing found lists every place",
          "[ResourceLocator]")
{
  Places p;
  touch(p.first);
  {
    const ScopedEnvironment unset(kVariable, std::nullopt);
    CHECK_THROWS_WITH(locateResource(p.request((p.root / "typo.json").string())),
                      ContainsSubstring("test file: --file") && ContainsSubstring("typo.json does not exist"));
    // a directory is not a file
    CHECK_THROWS_AS(locateResource(p.request(p.root.string())), ResourceLocatorError);
  }
  {
    const ScopedEnvironment stale(kVariable, (p.root / "stale.json").string());
    CHECK_THROWS_WITH(locateResource(p.request()), ContainsSubstring(std::string(kVariable) + "=") &&
                                                       ContainsSubstring("stale.json does not exist"));
  }
  const ScopedEnvironment unset(kVariable, std::nullopt);
  fs::remove(p.first);
  const auto r = locateResource(p.request());
  CHECK_FALSE(r.found);
  REQUIRE(r.looked.size() == 4);
  CHECK(r.lookedText() == "--file: not given; " + std::string(kVariable) + ": not set; " + p.first.string() +
                              " (first place): not found; " + p.second.string() + " (second place): not found");
}

TEST_CASE("executableDirectory and installedDataDirectory", "[ResourceLocator]")
{
  // this test binary's own directory
  const fs::path dir = executableDirectory("ignored");
  CHECK(fs::exists(dir / "palsetup_unit_tests"));
  CHECK(installedDataDirectory("/opt/pal/bin") == fs::path("/opt/pal/share/palvalidator"));
}

TEST_CASE("locateResource: a place's old file name is used only when the new one is not there",
          "[ResourceLocator]")
{
  Places p;
  const ScopedEnvironment unset(kVariable, std::nullopt);
  const fs::path oldFirst = p.root / "a" / "old.json";
  ResourceRequest r = p.request();
  r.places[0].oldNameFile = oldFirst;
  touch(oldFirst);
  touch(p.second);
  touch(p.first);
  CHECK_FALSE(locateResource(r).found->oldName);   // the new name at the same place wins
  fs::remove(p.first);
  const auto old = locateResource(r);   // the old name at an earlier place wins over a later place
  CHECK(old.found->file == oldFirst);
  CHECK(old.found->oldName);
  CHECK(old.found->source == "first place");
  fs::remove(oldFirst);
  const auto later = locateResource(r);
  CHECK(later.found->file == p.second);
  CHECK_THAT(later.lookedText(), ContainsSubstring(oldFirst.string() + " (first place, old name): not found"));
}
