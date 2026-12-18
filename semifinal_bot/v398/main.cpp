#define ZCY_TEAM_STRATEGY 1
#include "strategy.hpp"

int main() {
    zcy::Bot bot;
    std::string line;
    while (std::getline(std::cin, line)) {
        zcy::Json input;
        std::string error = picojson::parse(input, line);
        if (!error.empty() || !input.is<picojson::object>()) continue;
        std::cout << bot.decide(input).serialize() << std::endl;
    }
    return 0;
}
