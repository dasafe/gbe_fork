#pragma once

#include "json/json.hpp"
#include <algorithm>
#include <cmath>
#include <locale>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace achievement_percentages {

// Steam API names are identifiers, independent of the game's display language.
inline std::string key(std::string name)
{
    for (char &c : name) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return name;
}

template<class Json>
std::optional<double> number(const Json &value)
{
    double percent{};
    if (value.is_number()) {
        percent = value.template get<double>();
    } else if (value.is_string()) {
        std::istringstream in(value.template get_ref<const std::string &>());
        in.imbue(std::locale::classic());
        if (!(in >> std::noskipws >> percent) || !in.eof()) return {};
    } else {
        return {};
    }
    if (!std::isfinite(percent) || percent < 0 || percent > 100) return {};
    return percent;
}

template<class Json>
std::optional<double> read(const Json &item)
{
    const auto it = item.find("unlock_percentage");
    return it == item.end() ? std::nullopt : number(*it);
}

// Hold one consistent ordering between a game's request and its iterator calls.
struct Snapshot {
    std::map<std::string, float> by_name;
    std::vector<std::pair<std::string, float>> ranked;

    void refresh(const nlohmann::json &definitions)
    {
        by_name.clear();
        ranked.clear();
        for (const auto &entry : definitions) {
            const auto percent = read(entry);
            if (!percent) continue;
            const auto &name = entry.at("name").get_ref<const std::string &>();
            if (by_name.emplace(key(name), static_cast<float>(*percent)).second)
                ranked.emplace_back(name, static_cast<float>(*percent));
        }
        std::sort(ranked.begin(), ranked.end(), [](const auto &a, const auto &b) {
            return a.second != b.second ? a.second > b.second : a.first < b.first;
        });
    }
};

} // namespace achievement_percentages
