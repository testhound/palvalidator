#include "ResourceLocator.h"

#include <cstdlib>
#include <system_error>

namespace mkc_palsetup
{

namespace
{
std::filesystem::path normalized(const std::filesystem::path& p)
{
    return std::filesystem::absolute(p).lexically_normal();
}

bool isFile(const std::filesystem::path& p)
{
    std::error_code ec;
    return std::filesystem::is_regular_file(p, ec);
}
} // namespace

std::string ResourceSearch::lookedText() const
{
    std::string text;
    for (const auto& l : looked)
        text += (text.empty() ? "" : "; ") + l;
    return text;
}

ResourceSearch locateResource(const ResourceRequest& request)
{
    ResourceSearch search;
    if (request.optionValue) {
        const auto file = normalized(*request.optionValue);
        if (!isFile(file))
            throw ResourceLocatorError(request.what + ": " + request.optionName + " " + *request.optionValue +
                                       " does not exist");
        search.found = LocatedResource{file, request.optionName};
        return search;
    }
    search.looked.push_back(request.optionName + ": not given");

    if (!request.environmentVariable.empty()) {
        const char* value = std::getenv(request.environmentVariable.c_str());
        if (value && *value) {
            const auto file = normalized(value);
            if (!isFile(file))
                throw ResourceLocatorError(request.what + ": " + request.environmentVariable + "=" + value +
                                           " does not exist");
            search.found = LocatedResource{file, request.environmentVariable};
            return search;
        }
        search.looked.push_back(request.environmentVariable + ": not set");
    }

    for (const auto& place : request.places) {
        const auto file = normalized(place.file);
        if (isFile(file)) {
            search.found = LocatedResource{file, place.source};
            return search;
        }
        search.looked.push_back(file.string() + " (" + place.source + "): not found");
        if (place.oldNameFile) {
            const auto old = normalized(*place.oldNameFile);
            if (isFile(old)) {
                search.found = LocatedResource{old, place.source, true};
                return search;
            }
            search.looked.push_back(old.string() + " (" + place.source + ", old name): not found");
        }
    }
    return search;
}

std::filesystem::path executableDirectory(const char* argv0)
{
    std::error_code ec;
    const auto self = std::filesystem::read_symlink("/proc/self/exe", ec);
    if (!ec && !self.empty())
        return self.parent_path();
    return normalized(argv0 ? argv0 : ".").parent_path();
}

std::filesystem::path installedDataDirectory(const std::filesystem::path& executableDir)
{
    return (executableDir / ".." / "share" / "palvalidator").lexically_normal();
}

} // namespace mkc_palsetup
