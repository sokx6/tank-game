#include "ZcyBot.h"
#include "picojson.h"
#include <iostream>
#include <limits>
#include <memory>
#include <string>

using namespace TankTrouble;
using Json = picojson::value;

MatchType matchType(const Json& start) {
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

Vec point(const Json& object) {
    return Vec(object.get("x").get<double>(), object.get("y").get<double>());
}

int main() {
    std::unique_ptr<ZcyBot> bot;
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
            bot = std::make_unique<ZcyBot>(std::move(grid), matchType(message));
        } else if (type == "obs" && bot) {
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
            Action action = bot->decide(obs);
            std::cout << "{\"type\":\"action\",\"frame\":" << int(message.get("frame").get<double>())
                      << ",\"forward\":" << action.forward << ",\"turn\":" << action.turn
                      << ",\"fire\":" << (action.fire ? "true" : "false") << "}" << std::endl;
        }
    }
}
