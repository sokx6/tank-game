#include "ZcyBot.h"
#include "ZcyScoringBot.h"
#include "picojson.h"
#include <iostream>
#include <limits>
#include <memory>
#include <string>

using namespace TankTrouble;
using Json = picojson::value;

MatchType legacyMatchType(const Json& start) {
    const auto& kind = start.get("kind");
    if (kind.is<std::string>()) {
        const auto& value = kind.get<std::string>();
        if (value == "ladder") return MatchType::Ladder;
        if (value == "evaluation") return MatchType::Practice;
    }
    const auto& ranked = start.get("rank_challenge");
    if (ranked.is<bool>() && ranked.get<bool>()) return MatchType::Ladder;
    const auto& opponent = start.get("opponent");
    if (opponent.is<picojson::object>() && opponent.get("bot").is<bool>())
        return opponent.get("bot").get<bool>() ? MatchType::Practice : MatchType::Ladder;
    if (start.get("evaluation_room").is<bool>() && start.get("evaluation_room").get<bool>())
        return MatchType::Practice;
    if (opponent.is<std::string>() && kind.is<std::string>() &&
        (kind.get<std::string>() == "practice" || kind.get<std::string>() == "room")) {
        const auto& name = opponent.get<std::string>();
        if (name == "入门人机" || name == "基础人机" || name == "进阶人机" || name == "终极人机" ||
            name == "rookie" || name == "mid" || name == "strong" || name == "boss") return MatchType::Practice;
    }
    return MatchType::Unspecified;
}

MatchType matchType(const Json& start) {
    const MatchType explicitType = legacyMatchType(start);
    if (explicitType != MatchType::Unspecified) return explicitType;
    const auto& opponent = start.get("opponent");
    const Json& name = opponent.is<picojson::object>() ? opponent.get("name") : opponent;
    if (name.is<std::string>()) {
        const auto& value = name.get<std::string>();
        // Formal evaluation may identify itself only through this name.
        if (value == "官方人机" || value == "入门人机" || value == "基础人机" ||
            value == "进阶人机" || value == "终极人机" || value == "rookie" ||
            value == "mid" || value == "strong" || value == "boss") return MatchType::Practice;
        if (!value.empty()) return MatchType::Ladder;
    }
    return MatchType::Unspecified;
}

Vec point(const Json& object) {
    return Vec(object.get("x").get<double>(), object.get("y").get<double>());
}

int main() {
    std::unique_ptr<ZcyBot> bot;
    std::unique_ptr<ZcyScoringBot> scoringBot;
    std::string line;
    while (std::getline(std::cin, line)) {
        Json message;
        if (!picojson::parse(message, line).empty()) return 1;
        const auto& type = message.get("type").get<std::string>();
        if (type == "match_end") break;
        if (type == "match_start") {
            Grid grid;
            for (const Json& row : message.get("map").get("grid").get<picojson::array>()) {
                std::vector<int> cells;
                for (const Json& cell : row.get<picojson::array>()) cells.push_back(int(cell.get<double>()));
                grid.push_back(std::move(cells));
            }
            bot.reset();
            scoringBot.reset();
            if (matchType(message) == MatchType::Ladder) {
                bot = std::make_unique<ZcyBot>(std::move(grid), MatchType::Ladder);
            } else {
                // Keep V212's scoring behaviour for every original metadata layout.
                scoringBot = std::make_unique<ZcyScoringBot>(std::move(grid), legacyMatchType(message));
            }
        } else if (type == "obs" && (bot || scoringBot)) {
            const auto& me = message.get("self");
            const auto& enemy = message.get("enemy");
            const auto& zone = message.get("zone");
            Observation obs{{point(me), -me.get("heading").get<double>()}, point(enemy), point(zone),
                            enemy.get("alive").get<bool>(), me.get("reload").get<double>(), zone.get("radius").get<double>(), {},
                            int(message.get("frame").get<double>()), {}, enemy.get("hp").get<double>(),
                            -enemy.get("heading").get<double>(), me.get("hp").get<double>()};
            for (const auto& shell : message.get("shells").get<picojson::array>()) {
                auto& relevant = shell.get("mine").get<bool>() ? obs.outgoing : obs.incoming;
                double range = std::numeric_limits<double>::infinity();
                if (shell.contains("range_left")) range = shell.get("range_left").get<double>();
                relevant.push_back({point(shell), Vec(shell.get("dx").get<double>(), shell.get("dy").get<double>()), range});
            }
            Action action = bot ? bot->decide(obs) : scoringBot->decide(obs);
            std::cout << "{\"type\":\"action\",\"frame\":" << int(message.get("frame").get<double>())
                      << ",\"forward\":" << action.forward << ",\"turn\":" << action.turn
                      << ",\"fire\":" << (action.fire ? "true" : "false") << "}" << std::endl;
        }
    }
}
