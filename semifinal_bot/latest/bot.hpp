#pragma once

#include "types.hpp"

namespace zcy {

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
    struct GuardBypass {
        struct Step { Vec start, command; };
        int tick = -100;
        std::array<Step, 12> steps{};
    } guard_bypass;
    Vec pass_hidden_guard(const Tank& tank, Vec drive, bool boost);
    DriveIntent scout_intent;
    DriveIntent heavy_intent;
    int guard_end = -1;
    Vec guard_bend, guard_entry, guard_exit;
    int heavy_blocked_steps = 0;
    int last_hidden_contact = -100;
    Vec hidden_contact;
    struct ContactSample { Vec step; int tick = -100; };
    std::vector<ContactSample> hidden_samples;
    Vec hidden_anchor;
    int hidden_started = -100;
    GuardBypass hidden_escape;
    bool passing_concealed_screen = false;
    Vec leave_hidden_contact(const Tank& tank, Vec drive, bool boost);
    Vec sidestep_blocker(const Tank& tank, Vec drive, Vec waypoint, bool boost) const;
    std::vector<Cover> covers;
    struct PairedGate {
        bool active = false;
        Vec near_panel, far_panel;
    } paired_gate;
    bool scout_gate_exit(const Tank& tank, Vec& goal);
    int gate_cross_until=-1, gate_cross_tick=-1;
    Vec gate_cross_goal;
    void plan_gate_entry();
    Vec steer_gate_entry(const Tank& tank, Vec drive, bool boost) const;
    int gate_slot_until=-1;
    Vec take_gate_slot(const Tank& runner, Vec drive, bool boost);
    int station_lower_until=-1;
    int lake_join_until=-1;
    Vec lake_join(const Tank& runner, Vec drive, bool boost);
    Vec station_counterflow(const Tank& runner, Vec drive, bool boost) const;
    int roof_center_until=-1;
    int far_support_until=-1, support_step=-1;
    Vec support_bend;
    bool support_far_pair(const Tank& scout, Vec& point);
    ScoutCover intercept_top_exit(const Tank& scout);
    bool open_bridge_cycle(const Tank& heavy, Vec origin) const;
    Vec roof_relay(const Tank& runner, Vec drive, bool boost);
    int print_exit_until=-1, print_north_until=-1;
    int upper_return_until=-1;
    Vec print_exit(const Tank& heavy, Vec drive, bool boost);
    int gate_upper_until=-1, gate_yield_until=-1;
    Vec gate_upper(const Tank& runner, Vec drive, bool boost);
    int spool_pass_until=-1;
    Vec spool_pass(const Tank& runner, Vec drive, bool boost);
    Vec lower_station_pass(const Tank& runner, Vec drive, bool boost);
    int moon_outer_until=-1;
    bool moon_outer_shot(const Tank& scout, const Tank* runner, Vec& lane);
    const Cover* assigned_panel(const Tank& tank, Vec origin, Vec& aim) const;
    std::vector<int> cover_cells;
    std::vector<int> pocket_exit, steps_to_siege;
    void find_heavy_pockets();
    Vec avoid_heavy_pocket(const Tank& tank, Vec preferred, bool boost) const;
    bool pass_outside_pocket(const Tank& tank, Vec& direction, bool boost);
    int outside_until = -1;
    Vec outside_corner, outside_exit;
    Vec open_final_lane(const Tank& tank, Vec preferred, bool boost) const;
    Vec pass_last_screen(const Tank& tank, Vec drive, bool boost);
    int screen_deadline=-1;
    Vec screen_exit;
    std::map<int, std::vector<int>> route_covers;
    std::vector<Vec> resource_points, active_resources, lane_packs;
    std::vector<Tank> allies, enemies;
    std::vector<Shot> shots;
    std::vector<Artillery> artillery;
    std::vector<FriendlyFlight> friendly_flights;
    std::map<int, FriendlyFlight> planned_flights;
    struct BurstTarget {
        int until = -1, enemy = -1, seen = -100;
        Tank observed;
    } burst_target;
    bool follow_burst_target(const Tank& tank, Vec origin, DuelShot& shot) const;
    bool uncover_burst(const Tank& tank, Vec& direction, bool boost) const;
    bool finish_crossing_runner(const Tank& tank, Vec origin, const DuelShot& shot) const;
    bool burst_at_interceptor(const Tank& tank, Vec origin, Vec direction, bool boost,
                              const DuelShot& shot) const;
    int crossing_target = -1, crossing_deadline = -1;
    bool refine_crossing_shot(const Tank& heavy, Vec origin, DuelShot& shot);
    bool burst_before_pass(const Tank& tank, Vec origin, const DuelShot& shot) const;
    DuelShot help_pinned_ally(const Tank& scout, Vec origin) const;
    bool finish_passing_scout(const Tank& scout, Vec origin, DuelShot& shot);
    bool bypass_side_cover(const Tank& tank, Vec origin, Vec opening, Vec direction, bool boost) const;
    int scout_hold_end=-100;
    std::map<int, History> history;
    std::map<int, History> last_seen_enemy;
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
    int last_tower_hit = -100;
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
    struct HeavyMark {
        int start = -1000, seen = -1000, progress = -1000;
        double hp = 0;
    } heavy_mark;
    ScoutCover press_heavy(const Tank& scout);
    int support_until = -1;
    int reinforce_until = -1, reinforce_refresh = -1;
    Vec reinforce_bend;
    bool reinforce_siege(const Tank& scout, Vec& lane);
    bool join_open_attack(const Tank& scout, const Tank* runner, Vec& lane);
    ScoutCover close_on_wounded(const Tank& scout);
    int wounded_tick = -100;
    Vec wounded_pos, wounded_velocity;
    bool hit_grass_edge(const Tank& scout, Vec origin, Vec& target) const;
    History crossing_runner;
    bool wait_for_runner_turn(const Tank& scout, Vec origin, const DuelShot& shot) const;
    Vec cover_runner_stop(const Tank& scout, Vec origin, const DuelShot& shot) const;
    Vec prepare_scout_pulse(const Tank& scout, Vec drive, bool boost) const;
    bool wait_for_scout_clearance(const Tank& tank, Vec origin, const DuelShot& shot) const;
    bool track_grass_crossing(const Tank& scout, Vec origin, Vec& target) const;
    bool complete_pair_phase(const Tank& scout, const Tank* runner, Vec& lane) const;
    int outer_lane_until = -1, outer_lane_tick = -1;
    int rim_until = -1, rim_tick = -1;
    Vec rim_position;
    bool open_station_lane(const Tank& scout, const Tank* runner, Vec& lane);
    bool keep_siege_lane(const Tank& scout, const Tank* runner, Vec& lane);
    Vec clear_station(const Tank& tank, Vec drive, bool boost) const;
    bool save_last_burst(const Tank& tank, const DuelShot& shot) const;
    bool wait_for_double(const Tank& tank, Vec origin, const TowerShot& shot) const;
    bool hold_for_unlock(const Tank& tank, int impact) const;
    int partner_until = -1;
    bool join_lone_heavy(const Tank& scout, const Json& state);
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
    ScoutCover intercept_column(const Tank& scout);
    struct ColumnIntercept {
        int start = -100, seen = -100, planned = -100;
        Vec bend;
    } column_intercept;
    bool cross_to_runner(const Tank& scout, Vec& point, ScoutCover& chase);
    bool roof_intercept(const Tank& scout, Vec& point, ScoutCover& chase);
    ScoutCover hold_narrow_gap(const Tank& scout);
    ScoutCover block_bend(const Tank& scout);
    bool screen_grass_burst(const Tank& scout, Vec& point, ScoutCover& chase);
    int screen_grass_step=-1, screen_grass_seen=-100;
    Vec screen_grass_point;
    int lake_barrage_until=-1;
    Vec lake_barrage(const Tank& tank, Vec drive, bool boost);
    bool roof_inside=false;
    int moon_cover_until=-1;
    Vec moon_cover(const Tank& tank, Vec drive, bool boost);
    Vec roof_inside_pass(const Tank& tank, Vec drive, bool boost);
    Vec roof_unpin(const Tank& tank, Vec drive, bool boost) const;
    Vec safe_mortar_steer(const Tank& tank, Vec goal, Vec drive, bool boost) const;
    int shutter_until=-1;
    Vec shelter_mortar(const Tank& tank, Vec drive, bool boost);
    int moon_return_until=-1;
    Vec moon_return(const Tank& tank, Vec drive, bool boost);
    ScoutCover finish_home_mortar(const Tank& scout);
    int finish_mortar_until=-1, finish_mortar_seen=-100;
    int bend_seen=-100, bend_damage=-100, bend_contact=-100;
    double bend_hp=0;
    bool cover_bridge(const Tank& scout, Vec& point, ScoutCover& chase);
    int bridge_seen=-100, bridge_step=-100;
    Vec bridge_turn;
    bool cross_grove(const Tank& scout, const Tank* runner, Vec& goal, ScoutCover& chase);
    int grove_until=-1, grove_step=-1;
    Vec grove_turn;
    int gap_mark_seen=-100, gap_mark_hit=-100;
    double gap_mark_hp=0;
    int roof_seen = -100, roof_tick = -100;
    Vec roof_bend;
    DuelShot free_heavy(const Tank& assault, Vec origin) const;
    DuelShot blocked_response(const Tank& tank, Vec origin, Vec waypoint) const;
    bool press_siege(const Tank& tank, Vec& goal, bool supporting);
    bool cycle_station(const Tank& tank, Vec& goal) const;
    bool stage_heavy_pair(const Tank& heavy) const;
    int wire_flight_until=-1;
    bool wire_flight_released=false;
    Vec wire_flight(const Tank& heavy, Vec drive, bool boost);
    int scout_sync_deadline = -1;
    bool sync_with_scout(const Tank& tank, Vec origin, const TowerShot& hit);
    bool await_full_blast(const Tank& tank, Vec origin);
    int full_blast_deadline = -1;
    bool recover_volley(const Tank& tank, Vec& waypoint) const;
    bool improve_first_blast(const Tank& tank, Vec origin, Vec direction, const TowerShot& shot);
    int blast_deadline = -1, pair_until = -1;
    std::map<int, std::pair<int, Vec>> slip_memory;
    Vec escape_contact(const Tank& tank, Vec preferred, bool boost);
    Vec escape_visible_contact(const Tank& tank, Vec drive, bool boost,
                               const Tank* assigned_threat = nullptr);
    int contact_turn_until = -1;
    Vec contact_turn;
    int contact_escape_tick = -1;
    struct PassLine { int until = -1; Vec exit; int last_move = -1; } pass_line;
    Vec run_rail(const Tank& tank, Vec drive, bool boost);
    PassLine pair_pass;
    Vec pass_column(const Tank& tank, Vec drive, bool boost);
    Vec enter_grass_edge(const Tank& tank, Vec drive, bool boost) const;
    PassLine straight_pass;
    Vec skip_lane_reversal(const Tank& tank, Vec drive, bool boost);
    Vec cover_last_volley(const Tank& tank, Vec drive, bool boost) const;
    Vec return_bend;
    int return_until=-1;
    bool partner_can_lock(const Tank& heavy, const TowerShot& shot) const;
    bool rejoin_siege_pair(const Tank& tank, Vec& bend);
    struct CornerAim { int tick = -10, id = -1; Vec origin; } corner_aim;
    void keep_corner_aim(Vec origin, const DuelShot& duel, bool engage, Vec& target);
    void prepare_reload_aim(const Tank& tank, Vec origin, Vec direction, bool boost,
                            const DuelShot& duel, Vec& target) const;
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
    bool first_firing_bend(const Tank& tank, Vec& waypoint, bool racing, bool crossing,
                           double heavy_clearance=.8, double* first_hit=nullptr) const;
    int bypass_deadline = -1, bypass_attempt = -100;
    Vec bypass_turn, bypass_exit;
    Vec bypass_intercept(const Tank& tank, Vec drive, bool boost);
    Vec pass_gap(const Tank& tank, Vec drive, bool boost);
    Vec gap_lane, gap_exit, gap_forward;
    int gap_deadline = -1;
    Vec cross_screen(const Tank& tank, Vec drive, bool boost);
    Vec crossing_axis;
    int crossing_until = -1;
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
    Vec clear_tangent(const Tank& tank, Vec drive, bool boost) const;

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

    // Aim for the approach to our tower. Replan from actual observations on
    // every tick, especially as the assault rounds a wall or passes the scout.
    bool cut_off_assault(const Tank& scout, const Tank& enemy, Vec predicted, Vec& waypoint) const;

    // A close target can disappear by crossing a grass edge one step away.
    // Enter the same patch beside its last position instead of chasing a screen.
    bool recover_contact(const Tank& scout, Vec& entry);

    // A close scout on the wrong side of an assault still leaves the entire
    // tower exposed. Stay on the home side and slide around a crossing runner.
    bool screen_assault(const Tank& scout, const Tank& runner, Vec& goal) const;

    // Continue a productive mark across reloads. A nearby second attacker can
    // be reached during a tower shield without abandoning a finishing shot.
    bool scout_can_end_phase(const Tank& scout, Vec& lane) const;
    bool hold_opening(const Tank& runner, const Tank* foe, Vec origin,
                      const TowerShot& shot, const DuelShot& duel) const;
    bool save_corner_burst(const Tank& runner, Vec origin, const DuelShot& duel) const;
    bool take_open_bridge(const Tank& scout, Vec& lane);
    int open_bridge_until = -1;
    bool finish_with_heavy(const Tank& scout, const Tank* runner, Vec& lane);
    bool restore_scout_pressure(const Tank& scout, Vec& lane);
    int scout_finish_until = -1;
    Vec scout_finish_bend;
    int siege_pair_tick = -100, siege_pair_end = -1;
    bool reserve_phase_finish(const Tank& scout, Vec& lane) const;
    int finish_lane_tick = -1;
    bool scout_replaces_runner(const Tank& scout, const Tank* runner, Vec& lane);
    Vec scout_push_goal;
    int scout_push_until = -1;

    int return_start = -1, return_seen = -100, return_turn = -100;
    double return_health = 0;
    Vec return_goal;
    int switch_start = -100, switch_seen = -100, switch_turn = -100;
    Vec switch_goal, switch_target;
    int sweep_start = -100, sweep_update = -100, sweep_found = -100;
    Vec sweep_leg, sweep_point;
    Vec break_screen(const Tank& heavy, Vec fallback, bool boost) const;
    Vec unpin_heavy(const Tank& tank, Vec drive, bool boost);
    Vec skirt_grass(const Tank& tank, Vec drive, bool boost);
    struct GrassPass {
        Vec turn, exit;
        int until = -1;
        bool aligned = false;
    } grass_pass;
    Vec share_corridor(const Tank& heavy, Vec drive, bool boost);
    Vec approach_past_mortar(const Tank& heavy, Vec drive, bool boost);
    int mortar_lane_end = -1;
    double mortar_lane_y = 0.;
    bool scout_outer_shot(const Tank& scout, Vec& goal);
    Vec scout_outer_goal;
    int scout_outer_until = -1, scout_outer_tick = -1;
    Vec pass_runner(const Tank& heavy, Vec drive, bool boost);
    Vec pass_opening_screen(const Tank& heavy, Vec drive, bool boost);
    int heavy_screen_until = -1;
    double heavy_screen_lane = 0;
    struct RunnerPass {
        double lane = 0;
        int until = -1;
    } runner_pass;
    Vec corridor_turn, corridor_exit;
    int corridor_until = -1, corridor_tick = -100;
    bool blocked_at_grass(const Tank& tank, Vec& center) const;
    bool plan_unpin(const Tank& tank, Vec blocker);
    int unpin_end = -1, unpin_retry = -1;
    std::vector<Vec> unpin_path;
    Vec unpin_blocker;
    Vec cross_grass(const Tank& heavy, Vec drive, bool boost);
    Vec grass_turn, grass_departure;
    int grass_cross_until = -1, grass_cross_retry = -1;
    int column_start = -1;
    bool contest_strip(const Tank& scout, const Tank* ally, Vec& goal, ScoutCover& chase);
    bool guard_strip_exit(const Tank& scout, const Tank* ally, Vec& goal, ScoutCover& chase);
    Vec strip_goal, strip_bend, strip_back, strip_front;
    Vec take_strip(const Tank& tank, Vec drive, bool boost);
    int strip_tick = -1, strip_end = -1;
    ScoutCover cross_partition(const Tank& scout);
    Vec partition_entry, partition_exit;
    int partition_tick = -100, partition_end = -1;
    bool partition_inside = false;
    bool pressure_open_wing(const Tank& scout);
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
    DuelShot crossing_barrage(const Tank& heavy, Vec origin, double heading) const;

    const Tank* select_enemy(const Tank& tank) const;

    Vec map_lane_point(Vec point) const;

    // Follow an intact three-vehicle opening using spatial progress. A vehicle
    // that was delayed may still join the next corner even if its timing differs.
    bool team_approach(const Tank& tank, Vec& goal);
    Vec line_up_grass_burst(const Tank& tank, Vec direction, bool boost) const;
    void cover_marked_ally(const Tank& tank, const Tank*& threat, const Tank*& cover_target,
                           Vec& waypoint, bool& phase_priority) const;
    bool scout_cutoff(const Tank& scout, const Tank*& threat, const Tank*& cover,
                      Vec& waypoint, bool& phase_priority) const;
    void mark_sieger(const Tank& tank, const Tank*& threat, const Tank*& cover_target,
                     Vec& waypoint, bool& phase_priority) const;
    Vec pass_pursuer(const Tank& tank, Vec drive, bool& boost) const;
    Vec keep_lane(const Tank& tank, Vec drive, bool boost) const;
    Vec run_shoulder(const Tank& tank, Vec drive, bool boost) const;
    Vec attack_crossing(const Tank& tank, Vec drive, bool boost) const;
    Vec relief_lane(const Tank& tank, Vec drive, bool boost) const;
    bool opening_flank(const Tank& tank, Vec& goal) const;
    Vec clear_mortar_pass(const Tank& tank, Vec drive, bool boost) const;
    Vec steer_flank(const Tank& tank, Vec goal, Vec drive, bool boost) const;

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
    int pair_locks = -1;
    bool clear_partner(const Tank& scout, Vec& command) const;
    struct ReloadRun {
        int release = -1;
        std::array<Vec,16> from{}, command{};
    } reload_run;
    Vec close_final_lane(const Tank& tank, Vec drive, bool boost);
    bool stage_last_burst(const Tank& tank, Vec& drive);
    Vec rush_last_burst(const Tank& tank, Vec drive, bool boost) const;
    Vec burst_station;
    int launch_tick = -1;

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

    void check_hidden_blocker(const Tank& tank);

    // Find a two-leg route past a moving screen. A safe backward step alone
    // may leave the runner pinned in the same corner after the next reload.
    bool pass_screen(const Tank& tank, const Tank& marker, Vec& goal) const;

    bool rejoin_lane(const Tank& tank, Vec& goal);

    bool assault_escape_blocker(const Tank& tank, Vec waypoint, Vec& escape_goal) const;

    Json action(const Tank& tank, const Tank* threat, Vec waypoint, const Tank* cover_target,
                bool phase_priority);

    void schedule_tower_shots(picojson::array& actions);

public:
    Json decide(const Json& message);
};

}  // namespace zcy
