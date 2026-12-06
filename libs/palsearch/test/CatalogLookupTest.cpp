// CatalogLookupTest.cpp - DESIGN.md 9.3, step 9g: palsearch finds the installed catalog without
// --catalog, and records which file it used.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>

#include <rapidjson/document.h>

#include "SearchCommandLine.h"

using namespace mkc_palsearch;
using Catch::Matchers::ContainsSubstring;
namespace fs = std::filesystem;

namespace
{
  const std::string kFixtureDir = PALSEARCH_FIXTURE_DIR;
  const std::string kCatalogFile = PALSEARCH_CATALOG_FILE;
  const std::string kDatasetDir = PALSEARCH_DATASET_DIR;
  const std::string kFingerprint = "fb34fbc0421a3684";   // fixtures/reference_output/catalog_fingerprint.txt

  class ScopedCatalogVariable
  {
  public:
    explicit ScopedCatalogVariable(const std::optional<std::string>& value)
    {
      if (const char* old = std::getenv(kCatalogEnvironmentVariable))
        mOld = old;
      if (value)
        setenv(kCatalogEnvironmentVariable, value->c_str(), 1);
      else
        unsetenv(kCatalogEnvironmentVariable);
    }
    ~ScopedCatalogVariable()
    {
      if (mOld)
        setenv(kCatalogEnvironmentVariable, mOld->c_str(), 1);
      else
        unsetenv(kCatalogEnvironmentVariable);
    }

  private:
    std::optional<std::string> mOld;
  };

  /// An install-like tree: <root>/bin (the executable's directory) and <root>/share/palvalidator.
  struct Tree
  {
    fs::path root, bin, installed, nextToExe;
    explicit Tree(const std::string& name)
      : root(fs::temp_directory_path() / ("palsearch_catalog_lookup_" + name)), bin(root / "bin"),
        installed(root / "share" / "palvalidator" / "pal_template_catalog.json"),
        nextToExe(bin / "pal_template_catalog.json")
    {
      fs::remove_all(root);
      fs::create_directories(bin);
      fs::create_directories(installed.parent_path());
    }
    ~Tree() { fs::remove_all(root); }
  };

  SearchCommand command(const std::string& catalog, const fs::path& exeDir)
  {
    std::vector<std::string> args{"--data", kFixtureDir + "/DIA_IS.txt", "--long", "1.08202,1.394308"};
    if (!catalog.empty())
      {
        args.push_back("--catalog");
        args.push_back(catalog);
      }
    SearchCommand c = parseSearchCommandLine(args);
    c.executableDir = exeDir.string();
    return c;
  }
}

TEST_CASE("Catalog lookup: --catalog, PALSEARCH_CATALOG, installed, next to the executable", "[cli][catalog]")
{
  Tree t("order");
  const ScopedCatalogVariable unset(std::nullopt);
  fs::copy_file(kCatalogFile, t.installed);
  fs::copy_file(kCatalogFile, t.nextToExe);

  // --catalog is optional now
  CHECK(command("", t.bin).catalogFile.empty());

  CHECK(locateCatalog(command(kCatalogFile, t.bin)).source == "--catalog");
  {
    const ScopedCatalogVariable set(t.nextToExe.string());
    const auto c = locateCatalog(command("", t.bin));
    CHECK(c.source == "PALSEARCH_CATALOG");
    CHECK(c.file == t.nextToExe);
  }
  const auto installed = locateCatalog(command("", t.bin));
  CHECK(installed.source == "installed");
  CHECK(installed.file == t.installed);
  fs::remove(t.installed);
  const auto build = locateCatalog(command("", t.bin));
  CHECK(build.source == "next to the executable");
  CHECK(build.file == t.nextToExe);
}

TEST_CASE("Catalog lookup: a named but missing catalog is an error; none found lists every place",
          "[cli][catalog]")
{
  Tree t("errors");
  fs::copy_file(kCatalogFile, t.installed);   // present, but must not be used instead
  {
    const ScopedCatalogVariable unset(std::nullopt);
    CHECK_THROWS_WITH(locateCatalog(command((t.root / "typo.json").string(), t.bin)),
                      ContainsSubstring("--catalog") && ContainsSubstring("typo.json does not exist"));
  }
  {
    const ScopedCatalogVariable stale((t.root / "stale.json").string());
    CHECK_THROWS_WITH(locateCatalog(command("", t.bin)),
                      ContainsSubstring("PALSEARCH_CATALOG=") && ContainsSubstring("stale.json does not exist"));
  }
  const ScopedCatalogVariable unset(std::nullopt);
  fs::remove(t.installed);
  try
    {
      locateCatalog(command("", t.bin));
      FAIL("no error");
    }
  catch (const std::runtime_error& e)
    {
      const std::string m = e.what();
      CHECK_THAT(m, ContainsSubstring("no template catalog found"));
      CHECK_THAT(m, ContainsSubstring("--catalog: not given"));
      CHECK_THAT(m, ContainsSubstring("PALSEARCH_CATALOG: not set"));
      CHECK_THAT(m, ContainsSubstring(t.installed.string() + " (installed): not found"));
      CHECK_THAT(m, ContainsSubstring(t.nextToExe.string() + " (next to the executable): not found"));
    }
  // without an executable directory, only the option and the variable are looked at
  CHECK_THROWS_WITH(locateCatalog(command("", "")), ContainsSubstring("looked at: --catalog: not given; "
                                                                      "PALSEARCH_CATALOG: not set."));
}

TEST_CASE("Catalog lookup: the summary and the settings file record the file, its source and fingerprint",
          "[cli][catalog][setup]")
{
  Tree t("record");
  const ScopedCatalogVariable unset(std::nullopt);
  fs::copy_file(kCatalogFile, t.installed);
  const fs::path out = t.root / "out";
  fs::create_directories(out);
  SearchCommand c = parseSearchCommandLine(
    {"--setup", "--data", kDatasetDir + "/QQQ.txt", "--split", "60,30,10", "--modes", "Close", "--side", "long",
     "--output-dir", out.string(), "--settings", (out / "s.json").string(), "--single-threaded"});
  c.executableDir = t.bin.string();
  std::ostringstream log;
  const SearchSummary s = runSearchCommand(c, log);
  CHECK(s.catalogFile == t.installed.string());
  CHECK(s.catalogSource == "installed");
  CHECK(s.catalogHash == kFingerprint);
  CHECK(s.catalogTemplates == 521);
  CHECK_THAT(log.str(), ContainsSubstring("catalog: " + t.installed.string() + " (installed), FNV-1a 64 " +
                                          kFingerprint + ", 521 templates ("));

  std::ifstream in(out / "s.json");
  std::stringstream text;
  text << in.rdbuf();
  rapidjson::Document d;
  d.Parse(text.str().c_str());
  REQUIRE_FALSE(d.HasParseError());
  const auto& catalog = d["search"]["catalog"];
  CHECK(std::string(catalog["file"].GetString()) == t.installed.string());
  CHECK(std::string(catalog["source"].GetString()) == "installed");
  CHECK(std::string(catalog["contentHashFnv1a64"].GetString()) == kFingerprint);
}
