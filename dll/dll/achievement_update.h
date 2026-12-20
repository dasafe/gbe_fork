#pragma once

#include "achievement_percentages.h"
#include "common_helpers/atomic_file.hpp"
#include <unordered_map>

namespace achievement_percentages {
using Values = std::unordered_map<std::string, double>;

inline Values parse_response(const std::string &body)
{
    const auto json = nlohmann::json::parse(body, nullptr, false);
    Values values;
    if (!json.is_object()) return values;
    const auto group = json.find("achievementpercentages");
    if (group == json.end() || !group->is_object()) return values;
    const auto list = group->find("achievements");
    if (list == group->end() || !list->is_array()) return values;
    for (const auto &row : *list) {
        const auto id = row.find("name"), pct = row.find("percent");
        if (id == row.end() || !id->is_string() || pct == row.end()) continue;
        const auto &name = id->get_ref<const std::string &>();
        if (name.empty()) continue;
        if (auto value = number(*pct)) values[key(name)] = *value;
    }
    return values;
}

namespace detail {
// Input has already passed the JSON parser. Locate the end of one token or
// composite value so unrelated formatting, escapes and numbers stay byte-exact.
inline size_t end_of_value(const std::string &s, size_t i)
{
    if (s.at(i) != '"' && s[i] != '[' && s[i] != '{')
        return s.find_first_of(",]} \t\n\r", i);
    int depth = 0;
    do {
        const char c = s.at(i++);
        if (c == '"') {
            while (s.at(i) != '"') i += s.at(i) == '\\' ? 2 : 1;
            ++i;
        } else if (c == '{' || c == '[') {
            ++depth;
        } else if (c == '}' || c == ']') {
            --depth;
        }
    } while (depth);
    return i;
}
} // namespace detail

inline std::optional<std::string> merge(const std::string &source, const Values &values)
{
    if (values.empty()) return {};
    auto rows = nlohmann::json::parse(source, nullptr, false);
    if (!rows.is_array()) return {};
    size_t cursor = source.find('[') + 1, copied = 0;
    std::string output;
    for (auto &row : rows) {
        const auto start = source.find_first_not_of(", \t\r\n", cursor);
        cursor = detail::end_of_value(source, start);
        const auto name = row.find("name");
        if (name == row.end() || !name->is_string()) continue;
        const auto item = values.find(key(name->get<std::string>()));
        if (item == values.end() || read(row) == item->second) continue;
        const auto replacement = nlohmann::json(item->second).dump();
        if (!row.contains("unlock_percentage")) {
            const auto insert = source.find_last_not_of(" \t\r\n", cursor - 2) + 1;
            output.append(source, copied, insert - copied);
            output += ", \"unlock_percentage\": " + replacement;
            copied = insert;
        } else {
            auto pos = start + 1;
            while (pos < cursor - 1) {
                const auto k = source.find('"', pos);
                const auto after_key = detail::end_of_value(source, k);
                const auto value = source.find_first_not_of(" \t\r\n:", after_key);
                pos = detail::end_of_value(source, value);
                if (nlohmann::json::parse(source.begin() + k, source.begin() + after_key) == "unlock_percentage") {
                    output.append(source, copied, value - copied);
                    output += replacement;
                    copied = pos;
                    break;
                }
            }
        }
        row["unlock_percentage"] = item->second;
    }
    if (!copied) return {};
    output.append(source, copied, std::string::npos);
    if (nlohmann::json::parse(output, nullptr, false) != rows) return {};
    return output;
}

inline bool update_file(const std::filesystem::path &path, const Values &values)
{
    const auto source = atomic_file::read(path);
    if (!source) return false;
    const auto updated = merge(*source, values);
    return !updated || atomic_file::write(path, *updated, true, &*source);
}

} // namespace achievement_percentages
