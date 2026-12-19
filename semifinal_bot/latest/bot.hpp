#ifndef ZCY_SEMIFINAL_LATEST_BOT_HPP
#define ZCY_SEMIFINAL_LATEST_BOT_HPP

#include "../common/picojson.h"
#include "map_policy.hpp"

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

const Json& member(const Json& value, const char* key) {
    static const Json empty;
    return value.is<picojson::object>() ? value.get(key) : empty;
}

const Json& item(const Json& value, size_t index) {
    static const Json empty;
    return value.is<picojson::array>() ? value.get(index) : empty;
}

const picojson::array& array(const Json& value) {
    static const picojson::array empty;
    return value.is<picojson::array>() ? value.get<picojson::array>() : empty;
}

double number(const Json& value, double fallback = 0) {
    return value.is<double>() ? value.get<double>() : fallback;
}

double number(const Json& value, const char* key, double fallback = 0) {
    return number(member(value, key), fallback);
}

bool boolean(const Json& value, const char* key) {
    const Json& field = member(value, key);
    return field.is<bool>() && field.get<bool>();
}

std::string string(const Json& value, const char* key) {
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
#include "navigation/rejoin.hpp"

double dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y; }
double distance(Vec a, Vec b) { return (a - b).length(); }
double clamp(double x, double lo, double hi) { return std::max(lo, std::min(hi, x)); }
double angle_difference(double a, double b) { return std::remainder(a - b, 2 * PI); }
Vec position(const Json& value) { return {number(value, "x"), number(value, "y")}; }

double segment_distance(Vec a, Vec b) {
    Vec delta = b - a;
    double denominator = dot(delta, delta);
    double t = denominator > 1e-10 ? clamp(-dot(a, delta) / denominator, 0, 1) : 0;
    return (a + delta * t).length();
}

struct Rect { double x, y, w, h; };
struct Cover { Rect rect; double hp; };

bool segment_intersects(Vec a, Vec b, const Rect& r) {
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
};

double mortar_damage_at(double gap) {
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

struct SmokePlan {
    Vec point;
    double range = 0;
    double value = 0;
    bool valid = false;
};

struct Interception {
    int assigned = -100, damaged = 0, retry_after = 0;
    double lowest_hp = 0;
};

struct Shot { Vec pos, dir; };
struct Artillery { Vec pos; int ticks; };
struct FriendlyFlight { Vec pos; int impact; };

struct History { Vec pos, velocity; int tick = -100; };

class Bot {
    int width = 36, height = 24, side = 0, tick = 0;
    std::string field_name;
    MapPolicy policy = MapPolicy::Screen;
    const TeamLane* team_lane = nullptr;
    int lane_cursor[3] = {};
    int corner_tick = -1;
    bool round_lane_corner(const Tank& tank, int index, Vec& goal) const;
    Rejoin rejoin;
    Vec heavy_heading;
    int heavy_heading_tick = -100;
    std::vector<Rect> walls, obstacles, grass;
    struct DriveIntent { Vec start, end; int tick = -2; };
    DriveIntent assault_intent;
    DriveIntent scout_intent;
    int last_hidden_contact = -100;
    Vec hidden_contact;
    Vec hidden_detour;
    int detour_until = -1;
    std::vector<Cover> covers;
    std::vector<int> cover_cells;
    std::vector<int> pocket_exit, steps_to_siege;
    void find_heavy_pockets();
    Vec avoid_heavy_pocket(const Tank& tank, Vec preferred, bool boost) const;
    bool pass_outside_pocket(const Tank& tank, Vec& direction, bool boost);
    int outside_until = -1;
    Vec outside_corner, outside_exit;
    Vec open_final_lane(const Tank& tank, Vec preferred, bool boost) const;
    std::map<int, std::vector<int>> route_covers;
    std::vector<Vec> resource_points, active_resources, lane_packs;
    std::vector<Tank> allies, enemies;
    std::vector<Shot> shots;
    std::vector<Artillery> artillery;
    std::vector<FriendlyFlight> friendly_flights;
    std::map<int, FriendlyFlight> planned_flights;
    std::map<int, History> history;
    std::map<int, History> last_seen_enemy;
    int burst_contact_id = -1, burst_contact_due = -1;
    Tower towers[2];
    double damage_rate[2] = {0, 0};
    double previous_hp[2] = {-1, -1};
    int previous_tick = -1;
    std::map<int, Vec> waypoints;
    std::map<int, int> path_ticks;
    std::map<int, bool> path_defending;
    std::map<int, bool> close_escape_active;
    std::map<int, std::pair<int, Vec>> committed_escape;
    std::map<int, int> stalled_ticks;
    std::map<int, int> bypass_until;
    std::map<int, Vec> bypass_point;
    Vec assault_progress_pos;
    int assault_progress_tick = -1;
    std::map<int, int> race_push_until;
    std::map<int, const Approach*> approach_plan;
    std::map<int, int> approach_index;
    const AssaultRoute* assault_route = nullptr;
    int assault_cursor = 0;
    std::array<std::array<std::vector<const VolleyStation*>, 4>, 3> station_book;
    std::vector<TowerRound> tower_rounds;
    std::vector<TowerOffer> tower_offers;
    std::map<std::pair<int, int>, Interception> interceptions;
    int tracked_sieger = -1;
    int last_grass_probe = -100;
    Vec grass_contact;
    int last_contact = -100;
    int last_progress = -100;
    double tracked_health = 0;
    int runner_seen = -1000, runner_close = -1000, counter_until = -1;
    bool counterattack = false;
    int relief_until = -1;
    bool replace_early_loss(const Tank& scout, const Tank* assault);
    bool release_scout(const Tank& scout);
    bool isolated_round(const Tank& scout, Vec next) const;
    int marked_assault_tick = -10, second_mark_until = -1, second_mark_seen = -10;
    Vec marked_assault_pos, second_mark_goal;
    int relief_start = -1, relief_turn = -100;
    Vec relief_target;
    ScoutCover guard_last_heavy(const Tank& scout);
    ScoutCover second_mark(const Tank& scout, const Json& state);
    ScoutCover mark_split_heavy(const Tank& scout);
    int split_start = -1000, split_progress = -1000;
    double split_health = 0;
    int crossing_start = -100, crossing_seen = -100, crossing_turn = -100;
    Vec crossing_goal, crossing_mark;
    int middle_start = -100, middle_seen = -100, middle_turn = -100;
    Vec middle_goal;
    ScoutCover meet_center(const Tank& scout);
    bool cross_to_runner(const Tank& scout, Vec& point, ScoutCover& chase);
    DuelShot free_heavy(const Tank& assault, Vec origin) const;
    DuelShot blocked_response(const Tank& tank, Vec origin, Vec waypoint) const;
    bool press_siege(const Tank& tank, Vec& goal, bool supporting);
    bool cycle_station(const Tank& tank, Vec& goal) const;
    bool await_full_blast(const Tank& tank, Vec origin);
    int full_blast_deadline = -1;
    bool recover_volley(const Tank& tank, Vec& waypoint) const;
    bool improve_first_blast(const Tank& tank, Vec origin, Vec direction, const TowerShot& shot);
    int blast_deadline = -1, pair_until = -1;
    std::map<int, std::pair<int, Vec>> slip_memory;
    Vec escape_contact(const Tank& tank, Vec preferred, bool boost);
    Vec lane_step(const Tank& tank, Vec move, bool boost) const;
    Vec slip_marker(const Tank& tank, Vec drive, bool boost);
    std::array<Vec,2> slip_axis{};
    std::array<int,2> slip_until{{-1,-1}};
    Vec screened_crossing(const Tank& tank, Vec drive, bool boost) const;
    Vec slip_aim(const Tank& tank, Vec preferred, bool boost) const;
    int passing_until = -1;
    Vec passing_axis;
    Vec pass_heavy(const Tank& tank, Vec fallback, bool boost);
    Vec split_screen(const Tank& tank, Vec drive, bool boost);
    Vec reach_first_volley(const Tank& tank, Vec drive, bool boost);
    Vec round_siege_corner(const Tank& tank, Vec drive, bool boost);
    Vec siege_turn, siege_exit, siege_steps[20];
    int siege_turn_start = -100, siege_bend_tick = -1;
    int siege_turn_until = -1;
    int reaching_volley = -1;
    Vec screen_pos, screen_side;
    int screen_seen = -100, split_until = -1;
    int trail_tick = -100, trail_step = -100;
    Vec trail_pos, trail_velocity;
    int reentry_tick = -100;
    Vec grass_reentry;
    bool reenter_patch(const Tank& scout, Vec& waypoint);
    bool clear_grass_edge(const Tank& scout, Vec& waypoint);
    int edge_seen = -100, edge_step = -100;
    int edge_blocked = -100;
    Vec edge_anchor, blocked_bearing;
    Vec edge_pos, edge_course, edge_aim, edge_goal;
    bool follow_grass_exit(const Tank& scout, Vec& waypoint);
    bool finish_approach(const Tank& tank, Vec& waypoint, bool crossing = false) const;
    bool first_firing_bend(const Tank& tank, Vec& waypoint, bool racing, bool crossing) const;
    int bypass_deadline = -1, bypass_attempt = -100;
    Vec bypass_turn, bypass_exit;
    Vec bypass_intercept(const Tank& tank, Vec drive, bool boost);
    bool release_idle_scout(const Tank& scout, Vec& waypoint);
    int idle_scout_until = -1;
    Vec idle_scout_bend;
    int crossing_exit_until = -1;
    bool assault_started_siege = false;
    std::array<Vec, 7> bridge_positions{};
    int bridge_last_tick = -100, bridge_sample_count = 0;
    Vec crossing_exit;
    Vec resume_bridge(const Tank& tank, Vec preferred, bool boost);
    ScoutCover shadow_turn(const Tank& scout);
    ScoutCover pin_runner(const Tank& scout);
    ScoutCover intercept_mortar(const Tank& scout);
    int mortar_contact = -100, mortar_progress = -100;
    double mortar_health = 0;
    ScoutCover finish_runner(const Tank& scout);
    int pursuit_until = -100, pursuit_seen = -100;
    ScoutCover finish_in_grass(const Tank& scout);
    int gate_wait_until = -1;
    bool stage_gate(const Tank& tank, Vec& goal);
    int grass_watch = -100, grass_deadline = -1;
    int pin_tick = -1;

    bool free_point(Vec point, double radius = 0.38) const;

    bool clear_path(Vec a, Vec b) const;

    Vec drive_position(Vec start, Vec delta) const;

    double next_move_speed(const Tank& tank, bool boost) const;

    bool clear_shot(Vec a, Vec b, double margin = 0) const;

    bool resource_blocks(Vec origin, Vec contact, double margin = 0.0) const;

    // Movement resolves before contact on every tick, including the launch tick.
    // Test only the part of the ray traversed on that tick, up to the tower rim.
    bool lane_intercepted(Vec start, Vec ray, double length, int release) const;

    TowerShot plan_tower_shot(Vec origin, bool heavy, bool check_units, int release = 1,
                              const Tank* launching = nullptr, int planned_flight = 0) const;

    void read_map(const Json& map);

    void read_state(const Json& state);

    double estimated_time(int owner) const;

    double nearby_tower_hit(const Tank& tank) const;

    double tank_incoming_risk(const Tank& attacker, Vec point, int arrival) const;

    bool incoming_mortar_targets(const Tank& ally, int horizon) const;

    bool threatens_sieger(const Tank& enemy, const Tank& ally) const;

    const Tank* siege_pursuer(const Tank& tank) const;

    double pursuit_exposure(const Tank& pursuer, Vec point, double frames) const;

    bool enemy_blocks_path(const Tank& tank, Vec destination) const;

    bool clear_wall_contact(const Tank& tank, Vec& goal) const;

    Vec scout_screen(const Tank& scout, const std::vector<Vec>& assigned) const;

    ScoutCover plan_scout_cover(const Tank& scout) const;

    SmokePlan defensive_smoke(const Tank& heavy, Vec origin) const;

    // Aim for the approach to our tower. Replan from actual observations on
    // every tick, especially as the assault rounds a wall or passes the scout.
    bool cut_off_assault(const Tank& scout, const Tank& enemy, Vec predicted, Vec& waypoint) const;

    // A close target can disappear by crossing a grass edge one step away.
    // Enter the same patch beside its last position instead of chasing a screen.
    bool recover_contact(const Tank& scout, Vec& entry);

    // A close scout on the wrong side of an assault still leaves the entire
    // tower exposed. Stay on the home side and slide around a crossing runner.
    bool screen_assault(const Tank& scout, const Tank& runner, Vec& goal) const;

    // Break an enemy scout's close pressure on the assault hull before the
    // scouting tank commits to a distant runner or tower lane. The support is
    // deliberately limited to an active close-range threat.
    ScoutCover protect_assault_from_scout(const Tank& scout);

    // Let the scout harass an assault that has entered the home-side lane,
    // while the assault and heavy keep attacking the enemy tower.
    ScoutCover pressure_close_assault(const Tank& scout) const;

    // Continue a productive mark across reloads. A nearby second attacker can
    // be reached during a tower shield without abandoning a finishing shot.
    bool scout_can_end_phase(const Tank& scout, Vec& lane) const;
    bool reserve_phase_finish(const Tank& scout, Vec& lane) const;
    int finish_lane_tick = -1;
    bool scout_replaces_runner(const Tank& scout, const Tank* runner, Vec& lane);
    Vec scout_push_goal;
    int scout_push_until = -1;
    int protected_assault_scout = -1;
    int scout_support_return_until = -1;

    int return_start = -1, return_seen = -100, return_turn = -100;
    double return_health = 0;
    Vec return_goal;
    int switch_start = -100, switch_seen = -100, switch_turn = -100;
    Vec switch_goal, switch_target;
    int sweep_start = -100, sweep_update = -100, sweep_found = -100;
    Vec sweep_leg, sweep_point;
    bool sweep_fork(const Tank& scout, Vec& waypoint, ScoutCover& chase);
    bool switch_lane(const Tank& scout, Vec& goal, ScoutCover& chase);
    bool return_to_runner(const Tank& scout, Vec& goal, ScoutCover& chase);

    ScoutCover cut_runner(const Tank& scout);

    ScoutCover maintain_mark(const Tank& scout);

    ScoutCover intercept_sieger(const Tank& scout);

    Defense plan_defense();

    DuelShot duel_shot(const Tank& tank, Vec origin, const Tank& enemy) const;

    DuelShot escort_shot(const Tank& tank, Vec origin, bool supporting_siege, bool reserve_for_tower) const;

    // Spend one reload on the approach when it fits before the first tower volley.
    // The heavy can reach the tower edge earlier but needs to close to 9.5 for full damage.
    DuelShot approach_volley(const Tank& tank, Vec origin, Vec waypoint) const;

    const Tank* select_enemy(const Tank& tank) const;

    Vec map_lane_point(Vec point) const;

    // Follow an intact three-vehicle opening using spatial progress. A vehicle
    // that was delayed may still join the next corner even if its timing differs.
    bool team_approach(const Tank& tank, Vec& goal);

    bool scout_approach(const Tank& tank, Vec& goal) const;

    bool coordinated_opening(const Tank& tank, Vec& goal) const;

    double tower_hit_time(const Tank& tank, Vec origin, const TowerShot& shot, double travel) const;

    bool approach_assault_lane(const Tank& tank, Vec& goal, double& hit_time);

    // Compare paths up to their first usable tower shot. A runner can join a
    // different recorded approach only by driving to a visible, passable point.
    double approach_cost(const Tank& tank, const Approach& path, int& join) const;

    bool follow_approach(const Tank& tank, Vec& waypoint);

    const OpeningLane* select_opening(const Tank& tank) const;

    Vec mortar_station(const Tank& tank, Vec point, const std::vector<Vec>& assigned) const;

    Vec after_tower_pulse(Vec point) const;

    // Look for a reachable firing station before pursuing a recorded route into traffic.
    bool nearby_firing_lane(const Tank& tank, Vec& goal, double* hit_time = nullptr) const;

    bool volley_position(const Tank& tank, Vec& goal) const;

    bool wait_for_mortar_finisher(const Tank& tank, Vec origin, Vec waypoint, Vec direction,
                                  const TowerShot& shot) const;

    // During a shield, launch from far enough away to begin the next reload early.
    // After release, drive down the same line so the second round has a shorter flight.
    int pair_release = -1;
    Vec pair_station;
    bool final_pair(const Tank& scout, Vec& command, bool& boost);

    bool stage_direct_volley(const Tank& tank, Vec& goal) const;

    // Move along a firing lane while reloading. Inside the pulse radius, only
    // use positions whose approach and post-pulse position retain the lane.
    bool advance_on_tower(const Tank& tank, const std::vector<Vec>& assigned, Vec& goal) const;

    const Tank* approaching_guard(const Tank& tank) const;

    bool reposition_mortar(const Tank& tank, const Tank& pursuer, Vec& goal) const;
    bool advance_heavy(const Tank& tank, Vec& goal);

    bool emergency_escape(const Tank& tank, Vec& goal);

    Vec route(const Tank& tank, const Tank* threat, const std::vector<Vec>& assigned,
              std::vector<int>& gates, const Vec* approach_goal) const;

    bool boost_for_move(const Tank& tank, Vec waypoint, const Tank* threat) const;

    Vec movement(const Tank& tank, Vec waypoint, bool boost, const Tank* pursuer,
                 const Tank* screened) const;

    static Vec drive_step(Vec command, double& heading, double speed);

    bool cover_aim(Vec origin, const Rect& rect, bool heavy, Vec& aim) const;

    const Cover* opening_shot(const Tank& tank, Vec origin, Vec& target) const;

    // If a legal step repeatedly makes no progress just outside grass,
    // use the last visible contact to bound the possible blocking positions.
    void check_hidden_blocker(const Tank& tank);

    // Find a two-leg route past a moving screen. A safe backward step alone
    // may leave the runner pinned in the same corner after the next reload.
    bool pass_screen(const Tank& tank, const Tank& marker, Vec& goal) const;

    bool rejoin_lane(const Tank& tank, Vec& goal);

    bool assault_escape_blocker(const Tank& tank, Vec waypoint, Vec& escape_goal) const;

    Json action(const Tank& tank, const Tank* threat, Vec waypoint, const Tank* cover_target,
                bool phase_priority);

    void schedule_tower_shots(picojson::array& actions);
    void time_finishing_blast(picojson::array& actions, int selected);

public:
    Json decide(const Json& message);
};

#include "combat/aim.hpp"
#include "combat/blocked_response.hpp"
#include "combat/free_heavy.hpp"
#include "combat/isolated_round.hpp"
#include "combat/slip_aim.hpp"
#include "combat/threats.hpp"
#include "coordination/cross_to_runner.hpp"
#include "coordination/defense.hpp"
#include "coordination/finish_runner.hpp"
#include "coordination/guard_last_heavy.hpp"
#include "coordination/idle_scout.hpp"
#include "coordination/interception.hpp"
#include "coordination/mark_split_heavy.hpp"
#include "coordination/meet_center.hpp"
#include "coordination/pin_runner.hpp"
#include "coordination/intercept_mortar.hpp"
#include "coordination/replace_early_loss.hpp"
#include "coordination/return_to_runner.hpp"
#include "coordination/scout.hpp"
#include "coordination/smoke_screen.hpp"
#include "coordination/scout_race.hpp"
#include "coordination/second_mark.hpp"
#include "coordination/shadow_turn.hpp"
#include "coordination/sweep_fork.hpp"
#include "coordination/switch_lane.hpp"
#include "core/actions.hpp"
#include "core/decision.hpp"
#include "core/state.hpp"
#include "navigation/approach.hpp"
#include "navigation/bypass.hpp"
#include "navigation/bypass_intercept.hpp"
#include "navigation/cover.hpp"
#include "navigation/escape.hpp"
#include "navigation/escape_contact.hpp"
#include "navigation/finish_approach.hpp"
#include "navigation/gate_transit.hpp"
#include "navigation/geometry.hpp"
#include "navigation/grass_edge.hpp"
#include "navigation/grass_exit.hpp"
#include "navigation/heavy_pocket.hpp"
#include "navigation/heavy_transit.hpp"
#include "navigation/lane_corner.hpp"
#include "navigation/lane_step.hpp"
#include "navigation/movement.hpp"
#include "navigation/openings.hpp"
#include "navigation/outside_pocket.hpp"
#include "navigation/pass_heavy.hpp"
#include "navigation/phase_reentry.hpp"
#include "navigation/resume_bridge.hpp"
#include "navigation/round_siege_corner.hpp"
#include "navigation/routing.hpp"
#include "navigation/screened_crossing.hpp"
#include "navigation/slip_marker.hpp"
#include "navigation/split_screen.hpp"
#include "siege/cycle_station.hpp"
#include "siege/final_pair.hpp"
#include "siege/finishing_blast.hpp"
#include "siege/open_final_lane.hpp"
#include "siege/push.hpp"
#include "siege/reach_first_volley.hpp"
#include "siege/scheduler.hpp"
#include "siege/siege_cycle.hpp"
#include "siege/tower_aim.hpp"
#include "siege/volley.hpp"

int run() {
    Bot bot;
    std::string line;
    while (std::getline(std::cin, line)) {
        Json input;
        std::string error = picojson::parse(input, line);
        if (!error.empty() || !input.is<picojson::object>()) continue;
        std::cout << bot.decide(input).serialize() << std::endl;
    }
    return 0;
}

}  // namespace zcy
#endif
