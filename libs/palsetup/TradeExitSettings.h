#pragma once

// The "exits" section of the settings file (DESIGN.md 8.6, 9.1): how trades exit, beyond their
// target and stop. The search (palsearch --setup) writes the exit rules it searched with (by
// default PAL's: same-day exits, no holding limit). palvalidator --settings reads the section only
// to show it for reference: it asks for the validation exit rules itself, so validation may use
// different rules from the search (ExitRulesPrompt.h; DESIGN.md 9.2, decision 2 reversed). The
// fields mean the same as palvalidator's "same day exits" and "max holding period" answers
// (StrategyOptions):
//
//   "exits": {
//     "sameDayExits": true,         stop and target active on the entry bar
//     "maxHoldingBarsLong": 0,      a long still open this many bars after its entry bar exits at
//                                   the next open; 0 = no limit
//     "maxHoldingBarsShort": 0      the same for shorts
//   }
//
// The struct's defaults (no, 8, 8) are palvalidator's, as in ExitRules.h.
//
// The names differ on purpose from the settings file's "holdingPeriod", which is the ROC period of
// the target/stop bootstrap, not a time limit on trades.

#include <optional>
#include <stdexcept>
#include <string>

#include <rapidjson/document.h>

namespace mkc_palsetup
{

/// The "exits" section: same-day exits and the maximum holding period per side (see above).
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
     *        (it is written only when a search gives its exit rules).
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
