#pragma once

// The "exits" section of the settings file (DESIGN.md 8.6, 9.1): how trades exit, beyond their
// target and stop. The search (palsearch) writes the values it used; palvalidator is to read the
// same section (step 9f), so the two cannot disagree. The values are palvalidator's "same day
// exits" and "max holding period" answers (StrategyOptions):
//
//   "exits": {
//     "sameDayExits": false,        stop and target active on the entry bar
//     "maxHoldingBarsLong": 8,      a long still open this many bars after its entry bar exits at
//                                   the next open; 0 = no limit
//     "maxHoldingBarsShort": 8      the same for shorts
//   }
//
// The names differ on purpose from the settings file's "holdingPeriod", which is palsetup's ROC
// period for the target/stop bootstrap, not a time limit on trades.

#include <optional>
#include <stdexcept>
#include <string>

#include <rapidjson/document.h>

namespace mkc_palsetup
{

struct TradeExitSettings
{
    bool sameDayExits = false;
    unsigned int maxHoldingBarsLong = 8;
    unsigned int maxHoldingBarsShort = 8;

    friend bool operator==(const TradeExitSettings& a, const TradeExitSettings& b)
    {
        return a.sameDayExits == b.sameDayExits && a.maxHoldingBarsLong == b.maxHoldingBarsLong &&
               a.maxHoldingBarsShort == b.maxHoldingBarsShort;
    }

    /// The section as a JSON object.
    rapidjson::Value toJson(rapidjson::Document::AllocatorType& alloc) const
    {
        rapidjson::Value v(rapidjson::kObjectType);
        v.AddMember("sameDayExits", sameDayExits, alloc);
        v.AddMember("maxHoldingBarsLong", maxHoldingBarsLong, alloc);
        v.AddMember("maxHoldingBarsShort", maxHoldingBarsShort, alloc);
        return v;
    }

    /**
     * @brief The "exits" section of a settings file's root object; nothing if the file has none
     *        (palsetup alone does not write it).
     * @throws std::runtime_error if the section is malformed
     */
    static std::optional<TradeExitSettings> fromSettings(const rapidjson::Value& root)
    {
        if (!root.IsObject() || !root.HasMember("exits"))
            return std::nullopt;
        const rapidjson::Value& e = root["exits"];
        auto fail = [](const std::string& what) {
            return std::runtime_error("settings file: \"exits\": " + what);
        };
        if (!e.IsObject())
            throw fail("not an object");
        TradeExitSettings s;
        if (!e.HasMember("sameDayExits") || !e["sameDayExits"].IsBool())
            throw fail("\"sameDayExits\" must be true or false");
        s.sameDayExits = e["sameDayExits"].GetBool();
        for (auto [name, field] : {std::make_pair("maxHoldingBarsLong", &s.maxHoldingBarsLong),
                                   std::make_pair("maxHoldingBarsShort", &s.maxHoldingBarsShort)}) {
            if (!e.HasMember(name) || !e[name].IsUint())
                throw fail(std::string("\"") + name + "\" must be a whole number of bars (0 = no limit)");
            *field = e[name].GetUint();
        }
        return s;
    }
};

} // namespace mkc_palsetup
