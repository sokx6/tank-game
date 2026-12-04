#include "ZcyBot.h"
#include "picojson.h"
#include <iostream>
#include <limits>
#include <memory>
#include <string>

using namespace TankTrouble;
using Json = picojson::value;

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
            const auto& kind = message.get("kind");
            const bool ladderMatch = kind.is<std::string>() && kind.get<std::string>() == "ladder";
            bot = std::make_unique<ZcyBot>(std::move(grid), ladderMatch);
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
