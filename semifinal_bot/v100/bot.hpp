#ifndef ZCY_SEMIFINAL_V100_BOT_HPP
#define ZCY_SEMIFINAL_V100_BOT_HPP

#include "types.hpp"

#ifndef ZCY_TEAM_STRATEGY
#define ZCY_TEAM_STRATEGY 1
#endif

namespace zcy {

class Bot {
    int width = 36, height = 24, side = 0, tick = 0;
    std::string field_name;
    std::vector<Rect> walls, obstacles, grass;
    struct DriveIntent { Vec start, end; int tick = -2; };
    DriveIntent assault_intent;
    int last_hidden_contact = -100;
    Vec hidden_contact;
    std::vector<Cover> covers;
    std::vector<int> cover_cells;
    std::map<int, std::vector<int>> route_covers;
    std::vector<Vec> resource_points, active_resources;
    std::vector<Tank> allies, enemies;
    std::vector<Shot> shots;
    std::vector<Artillery> artillery;
    std::vector<FriendlyFlight> friendly_flights;
    std::map<int, FriendlyFlight> planned_flights;
    std::map<int, History> history;
    std::map<int, History> last_seen_enemy;
    std::map<int, int> enemy_last_fire;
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
    std::map<int, int> opening_cursor;
    std::map<int, const SiegeOpening*> opening_plan;
    std::array<std::array<std::vector<const VolleyStation*>, 4>, 3> station_book;
    std::vector<TowerRound> tower_rounds;
    std::vector<TowerOffer> tower_offers;
    int mortar_window_start = -1;
    std::map<std::pair<int, int>, Interception> interceptions;
    int tracked_sieger = -1;
    int last_grass_probe = -100;
    Vec grass_contact;
    int last_contact = -100;
    int last_progress = -100;
    double tracked_health = 0;

    // World decisions.
    bool free_point(Vec point, double radius = 0.38) const;
    bool clear_path(Vec a, Vec b) const;
    Vec drive_position(Vec start, Vec delta) const;
    double next_move_speed(const Tank& tank, bool boost) const;
    bool clear_shot(Vec a, Vec b, double margin = 0) const;
    bool resource_blocks(Vec origin, Vec contact, double margin = 0.0) const;
    void read_map(const Json& map);
    void update_enemy_reload(const Json& state);
    void read_state(const Json& state);

    // Combat decisions.
    bool lane_intercepted(Vec start, Vec ray, double length, int release, bool check_screen) const;
    TowerShot plan_tower_shot(Vec origin, bool heavy, bool check_units, int release = 1,
                             bool check_screen = false) const;
    double estimated_time(int owner) const;
    double nearby_tower_hit(const Tank& tank) const;
    double tank_incoming_risk(const Tank& attacker, Vec point, int arrival) const;
    bool incoming_mortar_targets(const Tank& ally, int horizon) const;
    bool threatens_sieger(const Tank& enemy, const Tank& ally) const;
    const Tank* siege_pursuer(const Tank& tank) const;
    double pursuit_exposure(const Tank& pursuer, Vec point, double frames) const;
    Vec scout_screen(const Tank& scout, const std::vector<Vec>& assigned) const;
    ScoutCover plan_scout_cover(const Tank& scout, const Tank& sieger) const;
    bool rescue_sieger(const Tank& scout, const Tank& sieger, ScoutCover& escort) const;
    bool cut_off_assault(const Tank& scout, const Tank& enemy, Vec predicted, Vec& waypoint) const;
    bool recover_contact(const Tank& scout, Vec& entry);
    bool screen_assault(const Tank& scout, const Tank& runner, Vec& goal) const;
    ScoutCover intercept_sieger(const Tank& scout);
    Defense plan_defense();
    DuelShot duel_shot(const Tank& tank, Vec origin, const Tank& enemy) const;
    DuelShot escort_shot(const Tank& tank, Vec origin, bool supporting_siege, bool reserve_for_tower) const;
    DuelShot approach_volley(const Tank& tank, Vec origin, Vec waypoint) const;
    const Tank* select_enemy(const Tank& tank) const;

    // Navigation decisions.
    Vec map_lane_point(Vec point) const;
    bool scout_approach(const Tank& tank, Vec& goal) const;
    bool coordinated_opening(const Tank& tank, Vec& goal);
    double tower_hit_time(const Tank& tank, Vec origin, const TowerShot& shot, double travel) const;
    bool approach_assault_lane(const Tank& tank, Vec& goal, double& hit_time);
    double approach_cost(const Tank& tank, const Approach& path, int& join) const;
    bool follow_approach(const Tank& tank, Vec& waypoint);
    const OpeningLane* select_opening(const Tank& tank) const;
    Vec mortar_station(const Tank& tank, Vec point, const std::vector<Vec>& assigned) const;
    Vec after_tower_pulse(Vec point) const;
    bool nearby_firing_lane(const Tank& tank, Vec& goal, double* hit_time = nullptr) const;
    bool scout_interception_pays(const Tank& scout, const ScoutCover& chase,
                                 const Tank* assault, double tower_hit) const;
    bool volley_position(const Tank& tank, Vec& goal) const;
    bool wait_for_mortar_finisher(const Tank& tank, Vec origin, Vec waypoint, Vec direction,
                                  const TowerShot& shot);
    bool stage_direct_volley(const Tank& tank, Vec& goal) const;
    bool stage_mortar_finish(const Tank& tank, Vec& goal) const;
    bool advance_on_tower(const Tank& tank, const std::vector<Vec>& assigned, Vec& goal) const;

    // Movement decisions.
    bool enemy_blocks_path(const Tank& tank, Vec destination) const;
    bool clear_wall_contact(const Tank& tank, Vec& goal) const;
    const Tank* approaching_guard(const Tank& tank) const;
    bool reposition_mortar(const Tank& tank, const Tank& pursuer, Vec& goal) const;
    bool emergency_escape(const Tank& tank, Vec& goal);
    Vec route(const Tank& tank, const Tank* threat, const std::vector<Vec>& assigned,
              std::vector<int>& gates, const Vec* approach_goal) const;
    bool boost_for_move(const Tank& tank, Vec waypoint, const Tank* threat) const;
    std::vector<PredictedShot> predict_close_shots(const Tank& tank) const;
    bool predicted_shot_hits(const PredictedShot& shot, Vec position, int step) const;
    Vec movement(const Tank& tank, Vec waypoint, bool boost, const Tank* pursuer,
                 const Tank* screened, const Tank* close_target) const;
    static Vec drive_step(Vec command, double& heading, double speed);
    bool cover_aim(Vec origin, const Rect& rect, bool heavy, Vec& aim) const;
    const Cover* opening_shot(const Tank& tank, Vec origin, Vec& target) const;
    void check_hidden_blocker(const Tank& tank);
    bool assault_escape_blocker(const Tank& tank, Vec& escape_goal) const;
    bool opening_drive(const Tank& tank, const SiegeOpening& plan, bool& boost,
                       double& turn, double& throttle, Vec& origin) const;

    // Actions decisions.
    Json action(const Tank& tank, const Tank* threat, Vec waypoint, const Tank* cover_target, bool scout_siege);
    void schedule_tower_shots(picojson::array& actions);

public:
    Json decide(const Json& message);
};

int run();

}  // namespace zcy

#endif  // ZCY_SEMIFINAL_V100_BOT_HPP
