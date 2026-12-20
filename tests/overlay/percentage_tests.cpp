#include "dll/achievement_percentages.h"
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
