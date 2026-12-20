#include "dll/achievement_update.h"
#include "overlay/achievement_effect.h"
#include <cassert>

int main()
{
    using namespace achievement_percentages;
    const auto definitions = nlohmann::json::parse(R"([
        {"name":"coral","unlock_percentage":"0.4"},
        {"name":"unknown"},
        {"name":"B","unlock_percentage":30},
        {"name":"A","unlock_percentage":30},
        {"name":"zero","unlock_percentage":0},
        {"name":"bad","unlock_percentage":"12%"},
        {"name":"invalid","unlock_percentage":101},
        {"name":"missing","unlock_percentage":-1}
    ])");
    const auto values = parse_response(R"({"achievementpercentages":{"achievements":[
        {"name":"corAL","percent":"1.52"},{"name":"A","percent":0},{"name":"X","percent":true},
        {"name":"Y","percent":102},{"name":"Z","percent":"20foo"},{},null]}})");
    assert(values.size() == 2);
    for (const auto *invalid : {"", "null", "[]", "{}", R"({"achievementpercentages":false})"})
        assert(parse_response(invalid).empty());
    const std::string source = R"([{"name":"coral","displayName":{"spanish":"a\"b","english":"X}"},"unlock_percentage": "4.0"},
        {"name":"A","hidden":0,"icon":"[","progress":[{},[]]}, null, {"name":"unchanged"}])";
    const auto updated = merge(source, values);
    assert(updated && *updated == R"([{"name":"coral","displayName":{"spanish":"a\"b","english":"X}"},"unlock_percentage": 1.52},
        {"name":"A","hidden":0,"icon":"[","progress":[{},[]], "unlock_percentage": 0.0}, null, {"name":"unchanged"}])");
    assert(!merge(*updated, values) && !merge("not json", values));
    assert(!merge(source, {{"no-match", 82}}));
    const auto file = std::filesystem::path("percentages-test.json");
    assert(!std::filesystem::exists(file));
    assert(atomic_file::write(file, source, false));
    assert(update_file(file, values));
    assert(atomic_file::read(file) == updated);
    assert(!atomic_file::write(file, "oops", true, &source));
    assert(!atomic_file::write(file, "oops", false));
    assert(atomic_file::read(file) == updated);
    assert(std::filesystem::remove(file));
    Snapshot stats;
    assert(stats.ranked.empty());
    stats.refresh(definitions);
    assert(stats.ranked.size() == 4 && stats.ranked[0].first == "A" && stats.ranked[1].first == "B");
    assert(stats.by_name.at(key("CORAL")) == 0.4f && stats.ranked[3].second == 0);
    using namespace achievement_effect;
    assert(percentage_text(stats.by_name.at("zero")) == "0.0%");
    assert(percentage_text(0.01f) == "<0.1%");
    assert(percentage_text(1.04f) == "1.04%" && percentage_text(10.03f) == "10.03%");
    assert(percentage_text(1.05f) == "1.05%" && percentage_text(1.005f) == ">1%");
    assert(percentage_text(10.05f) == "10.05%" && percentage_text(10.005f) == ">10%");
    assert(percentage_text(-1).empty() && percentage_text(101).empty());
    stats.refresh(nlohmann::json::array());
    assert(stats.ranked.empty() && stats.by_name.empty());
}
