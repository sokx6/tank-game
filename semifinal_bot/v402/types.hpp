#pragma once

#include "../common/picojson.h"
#include "core/map_policy.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <queue>
#include <string>
#include <utility>
#include <vector>

namespace zcy {

constexpr double PI = 3.14159265358979323846;
constexpr double INF = 1e30;
using Json = picojson::value;

inline const Json& member(const Json& value, const char* key) {
    static const Json empty;
    return value.is<picojson::object>() ? value.get(key) : empty;
}

inline const Json& item(const Json& value, size_t index) {
    static const Json empty;
    return value.is<picojson::array>() ? value.get(index) : empty;
}

inline const picojson::array& array(const Json& value) {
    static const picojson::array empty;
    return value.is<picojson::array>() ? value.get<picojson::array>() : empty;
}

inline double number(const Json& value, double fallback = 0) {
    return value.is<double>() ? value.get<double>() : fallback;
}

inline double number(const Json& value, const char* key, double fallback = 0) {
    return number(member(value, key), fallback);
}

inline bool boolean(const Json& value, const char* key) {
    const Json& field = member(value, key);
    return field.is<bool>() && field.get<bool>();
}

inline std::string string(const Json& value, const char* key) {
    const Json& field = member(value, key);
    return field.is<std::string>() ? field.get<std::string>() : "";
}

struct Vec {
    double x = 0;
    double y = 0;
    Vec operator+(Vec other) const { return {x + other.x, y + other.y}; }
    Vec operator-(Vec other) const { return {x - other.x, y - other.y}; }
    Vec operator*(double scale) const { return {x * scale, y * scale}; }
    double length() const { return std::hypot(x, y); }
    Vec unit() const { double n = length(); return n > 1e-8 ? *this * (1 / n) : Vec{}; }
};

#include "data/replay_lanes.hpp"
#include "data/approaches.hpp"
#include "data/team_approaches.hpp"
#include "data/siege_openings.hpp"
#include "data/assault_routes.hpp"
#include "data/scout_routes.hpp"
#include "data/volley_stations.hpp"
#include "data/team_lanes.hpp"
#include "data/phase_routes.hpp"
// Candidate leg of a virtual vehicle's rejoin after leaving the opening path.
// Maintain the chosen corner briefly while it remains clear.
struct Rejoin {
    Vec corner;
    int until = -1;
    int next = 0;
};

inline double dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y; }
inline double distance(Vec a, Vec b) { return (a - b).length(); }
inline double clamp(double x, double lo, double hi) { return std::max(lo, std::min(hi, x)); }
inline double angle_difference(double a, double b) { return std::remainder(a - b, 2 * PI); }
inline Vec position(const Json& value) { return {number(value, "x"), number(value, "y")}; }

inline double segment_distance(Vec a, Vec b) {
    Vec delta = b - a;
    double denominator = dot(delta, delta);
    double t = denominator > 1e-10 ? clamp(-dot(a, delta) / denominator, 0, 1) : 0;
    return (a + delta * t).length();
}

struct Rect { double x, y, w, h; };
struct Cover { Rect rect; double hp; };

inline bool segment_intersects(Vec a, Vec b, const Rect& r) {
    double lo = 0, hi = 1;
    Vec d = b - a;
    const double p[] = {-d.x, d.x, -d.y, d.y};
    const double q[] = {a.x - r.x, r.x + r.w - a.x, a.y - r.y, r.y + r.h - a.y};
    for (int i = 0; i < 4; ++i) {
        if (std::abs(p[i]) < 1e-10) {
            if (q[i] < 0) return false;
        } else {
            double t = q[i] / p[i];
            if (p[i] < 0) lo = std::max(lo, t);
            else hi = std::min(hi, t);
            if (lo > hi) return false;
        }
    }
    return true;
}

struct Tank {
    int id = -1, side = 0, reload = 0, burst = 0, boost_cooldown = 2;
    std::string role, carried;
    Vec pos, velocity;
    double hp = 0, heading = 0, turret = 0, speed = 2.5, shield_hp = 0;
    int skill_cooldown = 999;
    bool skill_ready = false, shielded = false, reload_known = false, reversed = false;
};

struct Tower {
    Vec pos;
    double hp = 300;
    int shield = 0, locks = 3;
};

struct TowerShot {
    Vec aim;
    int impact = 0;  // Frames from the observed state. Zero means no shot.
};

struct TowerOffer {
    int tank_id, arrival, reload;
    double damage;
    bool burst;
};

struct TowerRound { int arrival; double damage; };

struct DuelShot {
    Vec aim;
    double damage = 0;
    int impact = 0;
    double total_damage = 0;
    int target_id = -1;
};

inline double mortar_damage_at(double gap) {
    if (gap > 2.5) return 0;
    return clamp(32.0 - 8.0 * std::max(0.0, gap - 0.5), 16.0, 32.0);
}

struct Defense {
    int defender_id = -1;
    const Tank* target = nullptr;
};

struct ScoutCover {
    const Tank* target = nullptr;
    Vec waypoint;
};

struct Interception {
    int assigned = -100, damaged = 0, retry_after = 0;
    double lowest_hp = 0;
};

struct Shot { Vec pos, dir; };
struct Artillery { Vec pos; int ticks; };
struct FriendlyFlight { Vec pos; int impact; };

struct History { Vec pos, velocity; int tick = -100; };

}  // namespace zcy
