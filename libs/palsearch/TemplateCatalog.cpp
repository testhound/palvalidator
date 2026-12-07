// TemplateCatalog.cpp

#include "TemplateCatalog.h"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <map>
#include <stdexcept>
#include <tuple>

#include <rapidjson/document.h>
#include <rapidjson/error/en.h>

namespace mkc_palsearch
{
  const char* searchModeName(SearchMode mode)
  {
    switch (mode)
      {
      case SearchMode::Close:     return "Close";
      case SearchMode::HighLow:   return "HighLow";
      case SearchMode::Mixed:     return "Mixed";
      case SearchMode::OpenClose: return "OpenClose";
      }
    throw std::invalid_argument("searchModeName: unknown mode");
  }

  SearchMode searchModeFromName(const std::string& name)
  {
    for (SearchMode m : allSearchModes())
      {
        if (name == searchModeName(m))
          return m;
      }
    throw std::invalid_argument("unknown search mode '" + name + "'");
  }

  const std::set<SearchMode>& allSearchModes()
  {
    static const std::set<SearchMode> modes{SearchMode::Close, SearchMode::HighLow,
                                            SearchMode::Mixed, SearchMode::OpenClose};
    return modes;
  }

  SearchMode classifySearchMode(const std::vector<PricePoint>& points)
  {
    // Fields used on each bar, as a bit set per offset.
    std::map<std::uint32_t, unsigned> fieldsPerBar;
    for (const auto& p : points)
      fieldsPerBar[p.offset] |= 1u << static_cast<unsigned>(p.field);

    const unsigned O = 1u << static_cast<unsigned>(PriceField::Open);
    const unsigned H = 1u << static_cast<unsigned>(PriceField::High);
    const unsigned L = 1u << static_cast<unsigned>(PriceField::Low);
    const unsigned C = 1u << static_cast<unsigned>(PriceField::Close);

    auto everyBarIs = [&](unsigned set) {
      return std::all_of(fieldsPerBar.begin(), fieldsPerBar.end(),
                         [set](const auto& kv) { return kv.second == set; });
    };
    if (everyBarIs(C))
      return SearchMode::Close;
    if (everyBarIs(H | L))
      return SearchMode::HighLow;
    if (everyBarIs(O | C))
      return SearchMode::OpenClose;
    return SearchMode::Mixed;
  }

  TemplateCatalog::TemplateCatalog(std::vector<Template> templates)
    : mTemplates(std::move(templates))
  {
    for (auto& t : mTemplates)
      {
        const std::string id = std::string(searchModeName(t.mode)) + " " + std::to_string(t.index);
        if (t.points.size() < 2 || t.points.size() > kMaxPoints)
          throw std::invalid_argument("TemplateCatalog: template " + id + " has " +
                                      std::to_string(t.points.size()) + " points");
        std::uint32_t minOffset = t.points.front().offset;
        std::uint32_t maxOffset = 0;
        for (std::size_t i = 0; i < t.points.size(); ++i)
          {
            minOffset = std::min(minOffset, t.points[i].offset);
            maxOffset = std::max(maxOffset, t.points[i].offset);
            for (std::size_t j = 0; j < i; ++j)
              {
                if (t.points[i] == t.points[j])
                  throw std::invalid_argument("TemplateCatalog: template " + id + " repeats a point");
              }
          }
        if (minOffset != 0)
          throw std::invalid_argument("TemplateCatalog: template " + id + " has smallest offset " +
                                      std::to_string(minOffset) + " (must be 0)");
        t.maxOffset = maxOffset;
      }

    std::sort(mTemplates.begin(), mTemplates.end(), [](const Template& a, const Template& b) {
      return std::make_tuple(a.mode, a.index) < std::make_tuple(b.mode, b.index);
    });
    for (std::size_t i = 1; i < mTemplates.size(); ++i)
      {
        if (mTemplates[i].mode == mTemplates[i - 1].mode && mTemplates[i].index == mTemplates[i - 1].index)
          throw std::invalid_argument(std::string("TemplateCatalog: duplicate template ") +
                                      searchModeName(mTemplates[i].mode) + " " +
                                      std::to_string(mTemplates[i].index));
      }
  }

  TemplateCatalog TemplateCatalog::loadFromFile(const std::string& path)
  {
    std::ifstream in(path, std::ios::binary);
    if (!in)
      throw std::runtime_error("TemplateCatalog: cannot open " + path);
    const std::string json((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    try
      {
        return fromJson(json);
      }
    catch (const std::exception& e)
      {
        throw std::runtime_error(path + ": " + e.what());
      }
  }

  TemplateCatalog TemplateCatalog::fromJson(const std::string& json)
  {
    rapidjson::Document doc;
    doc.Parse(json.c_str(), json.size());
    if (doc.HasParseError())
      throw std::runtime_error(std::string("TemplateCatalog: JSON error: ") +
                               rapidjson::GetParseError_En(doc.GetParseError()) + " at offset " +
                               std::to_string(doc.GetErrorOffset()));
    if (!doc.IsObject() || !doc.HasMember("templates") || !doc["templates"].IsArray())
      throw std::runtime_error("TemplateCatalog: expected an object with a \"templates\" array");

    std::vector<Template> templates;
    std::size_t position = 0;
    for (const auto& e : doc["templates"].GetArray())
      {
        const std::string where = "TemplateCatalog: templates[" + std::to_string(position++) + "]";
        if (!e.IsObject() || !e.HasMember("mode") || !e["mode"].IsString() ||
            !e.HasMember("index") || !e["index"].IsUint() ||
            !e.HasMember("points") || !e["points"].IsArray())
          throw std::runtime_error(where + ": expected \"mode\" (string), \"index\" (unsigned) and \"points\" (array)");

        Template t;
        try
          {
            t.mode = searchModeFromName(e["mode"].GetString());
          }
        catch (const std::invalid_argument& ex)
          {
            throw std::runtime_error(where + ": " + ex.what());
          }
        t.index = e["index"].GetUint();
        t.maxOffset = 0;
        for (const auto& p : e["points"].GetArray())
          {
            if (!p.IsArray() || p.Size() != 2 || !p[0].IsString() || p[0].GetStringLength() != 1 ||
                !p[1].IsUint())
              throw std::runtime_error(where + ": a point must be [\"O|H|L|C\", offset]");
            PriceField field;
            switch (p[0].GetString()[0])
              {
              case 'O': field = PriceField::Open;  break;
              case 'H': field = PriceField::High;  break;
              case 'L': field = PriceField::Low;   break;
              case 'C': field = PriceField::Close; break;
              default:
                throw std::runtime_error(where + ": unknown field '" + p[0].GetString() + "'");
              }
            t.points.push_back(PricePoint{field, p[1].GetUint()});
          }
        templates.push_back(std::move(t));
      }

    try
      {
        return TemplateCatalog(std::move(templates));
      }
    catch (const std::invalid_argument& ex)
      {
        throw std::runtime_error(ex.what());
      }
  }

  TemplateCatalog TemplateCatalog::restrictedTo(const std::set<SearchMode>& modes) const
  {
    std::vector<Template> subset;
    for (const auto& t : mTemplates)
      {
        if (modes.count(t.mode))
          subset.push_back(t);
      }
    return TemplateCatalog(std::move(subset));
  }
} // namespace mkc_palsearch
