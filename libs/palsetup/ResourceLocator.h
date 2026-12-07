#pragma once

// ResourceLocator.h - finds an installed data file (DESIGN.md 9.3, step 9g), for example the
// template catalog or permutation_test_policies.json. It has nothing to do with the setup itself;
// it lives in this library because the programs that need it already link it.
//
// Order: the command-line option, then the environment variable, then the conventional places in
// the order given (typically the working directory, the installed location
// <executable dir>/../share/palvalidator, and the build-tree copy next to the executable). A file
// named by the option or the variable must exist: it is an error, not a reason to look further. If
// no place has the file, the caller gets the list of every place looked and decides (an error for
// the catalog, built-in defaults for the policies).

#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace mkc_palsetup
{

/// A named option or environment variable names a file that does not exist.
class ResourceLocatorError : public std::runtime_error
{
public:
    explicit ResourceLocatorError(const std::string& msg) : std::runtime_error(msg) {}
};

/// One conventional place: where it is (for the report) and the file there. A file renamed in a
/// transition can name its old path: it is looked at only if `file` is not there, and the result
/// says so (LocatedResource::oldName).
struct ResourcePlace
{
    std::string source;              ///< e.g. "installed", "next to the executable"
    std::filesystem::path file;
    std::optional<std::filesystem::path> oldNameFile = std::nullopt;
};

/// What to look for and where: the option and environment variable that can name the file, then
/// the conventional places in order.
struct ResourceRequest
{
    std::string what;                         ///< e.g. "template catalog"
    std::string optionName;                   ///< e.g. "--catalog"
    std::optional<std::string> optionValue;   ///< the option's value, if given
    std::string environmentVariable;          ///< e.g. "PALSEARCH_CATALOG"
    std::vector<ResourcePlace> places;
};

/// The file found and where it came from (for the caller's report).
struct LocatedResource
{
    std::filesystem::path file;   ///< absolute, normalized
    std::string source;           ///< the option name, the variable name, or the place's source
    bool oldName = false;         ///< found under a place's old file name
};

/// The result of locateResource(): the file, if any, and every place looked.
struct ResourceSearch
{
    std::optional<LocatedResource> found;
    std::vector<std::string> looked;   ///< every place looked, with why it was not used
    /// "--catalog: not given; PALSEARCH_CATALOG: not set; /x/pal_template_catalog.json (installed): not found"
    std::string lookedText() const;
};

/**
 * @brief Looks for the file in the request's order.
 * @throws ResourceLocatorError if the option or the environment variable names a file that does
 *         not exist (or is not a regular file)
 */
ResourceSearch locateResource(const ResourceRequest& request);

/// The directory of the running executable: /proc/self/exe, else argv0 made absolute.
std::filesystem::path executableDirectory(const char* argv0);

/// <executable dir>/../share/palvalidator: where `make install` puts the data files.
std::filesystem::path installedDataDirectory(const std::filesystem::path& executableDir);

} // namespace mkc_palsetup
