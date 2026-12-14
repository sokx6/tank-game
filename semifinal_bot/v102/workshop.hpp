#pragma once

#include "../common/picojson.h"
#include <memory>

namespace zcy::workshop {
struct Player {
    virtual ~Player() = default;
    virtual picojson::value decide(const picojson::value& message) = 0;
};
std::unique_ptr<Player> create();
}  // namespace zcy::workshop
