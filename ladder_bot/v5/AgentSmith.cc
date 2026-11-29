#include "AgentSmith.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace TankTrouble {
namespace {
// SeedCup 2.6, distance units are map cells and time units are observation frames.
constexpr double TANK_RADIUS = 0.38, HIT_RADIUS = 0.42, MUZZLE = 0.5;
constexpr double TANK_STEP = 0.25, SHELL_STEP = 0.2;
constexpr int SUBSTEPS = 6, DODGE_FRAMES = 12;
constexpr double DEG = 3.14159265358979323846 / 180.0;

double bearing(const Vec& d) { return std::atan2(-d.y(), d.x()) / DEG; }
double turnToward(double angle, double target) {
    return std::clamp(std::remainder(angle - target, 360.0) / 18.0, -1.0, 1.0);
}
double squared(const Vec& d) { return d * d; }
}

AgentSmith::AgentSmith(Grid terrain) : grid(std::move(terrain)) { search.init(grid); }
Vec AgentSmith::unit(double angle) { return Vec(std::cos(angle * DEG), -std::sin(angle * DEG)); }
bool AgentSmith::wall(int x, int y) const {
    return y < 0 || y >= int(grid.size()) || x < 0 || x >= int(grid.front().size()) || grid[y][x];
}

bool AgentSmith::free(const Vec& position, const Vec& other) const {
    const double x = position.x(), y = position.y();
    for (int row = std::floor(y - TANK_RADIUS); row <= std::floor(y + TANK_RADIUS); ++row) {
        for (int col = std::floor(x - TANK_RADIUS); col <= std::floor(x + TANK_RADIUS); ++col) {
            if (!wall(col, row)) continue;
            Vec nearest(std::clamp(x, double(col), col + 1.0), std::clamp(y, double(row), row + 1.0));
            if (squared(position - nearest) < TANK_RADIUS * TANK_RADIUS) return false;
        }
    }
    return squared(position - other) >= 4 * TANK_RADIUS * TANK_RADIUS;
}

Pose AgentSmith::advance(const Pose& pose, int motion) const {
    double turn = double(bool(motion & ROTATING_CW)) - double(bool(motion & ROTATING_CCW));
    return advance(pose, (motion & MOVING_BACKWARD) ? -1.0 : 1.0, turn);
}

Pose AgentSmith::advance(const Pose& pose, double speed, double turn) const {
    const double angle = pose.angle - TURN_STEP * turn;
    const double step = TANK_STEP * speed;
    Vec direction = unit(angle);
    Vec target(pose.pos.x() + step * direction.x(), pose.pos.y() + step * direction.y());
    for (const Vec& p : {target, Vec(target.x(), pose.pos.y()), Vec(pose.pos.x(), target.y())}) {
        if (free(p)) return {p, angle};
    }
    return {pose.pos, angle};
}

AgentSmith::Path AgentSmith::trace(const Shell& shell, int frames) const {
    Path path{shell.pos, shell.direction, {}};
    double x = shell.pos.x(), y = shell.pos.y();
    for (int s = 0; s < frames * SUBSTEPS; ++s) {
        x += shell.direction.x() * SHELL_STEP;
        y += shell.direction.y() * SHELL_STEP;
        // SDK maps.cell_x resolves grid lines toward the centre, including the blue side.
        const double edge = std::round(x);
        int col = std::floor(x);
        if (std::abs(x - edge) < 1e-9) col = int(edge) - (edge >= grid.front().size() / 2.0);
        if (wall(col, int(std::floor(y)))) break;
        path.samples.emplace_back(x, y);
        if ((s + 1) * SHELL_STEP >= shell.remaining) break;
    }
    return path;
}

bool AgentSmith::onPath(const Path& path, const Vec& position) const {
    for (const Vec& point : path.samples)
        if (squared(point - position) <= HIT_RADIUS * HIT_RADIUS) return true;
    return false;
}

bool AgentSmith::checkFeasible(uint64_t step, const Pose& pose) const {
    for (const Path& path : paths) {
        const size_t end = std::min<size_t>(step * SUBSTEPS, path.samples.size());
        for (size_t i = (step - 1) * SUBSTEPS; i < end; ++i) {
            if (squared(pose.pos - path.samples[i]) <= HIT_RADIUS * HIT_RADIUS) return false;
        }
    }
    return true;
}

bool AgentSmith::tryMovingStraight(uint64_t step, int motion, const Pose& from, uint64_t* steps) {
    Pose pos = from;
    *steps = 0;
    while (step < DODGE_FRAMES) {
        const Pose next = advance(pos, motion);
        if (next.pos == pos.pos || !checkFeasible(++step, next)) break;
        pos = next;
        ++*steps;
        if (!onPath(*threat, pos.pos)) return true;
    }
    return false;
}

Action AgentSmith::approach(const Vec& target) {
    int sx = int(smithPos.pos.x()), sy = int(smithPos.pos.y());
    int gx = int(target.x()), gy = int(target.y());
    if (wall(gx, gy)) {
        double best = std::numeric_limits<double>::infinity();
        for (int y = 0; y < int(grid.size()); ++y) for (int x = 0; x < int(grid[y].size()); ++x) {
            double d = squared(Vec(x + 0.5, y + 0.5) - target);
            if (!wall(x, y) && d < best) { best = d; gx = x; gy = y; }
        }
    }
    const auto route = search.findRoute(sx, sy, gx, gy);
    if (route.empty()) return {};
    Vec waypoint(gx + 0.5, gy + 0.5);
    if (route.size() > 1) waypoint = Vec(route[1].first + 0.5, route[1].second + 0.5);
    Vec delta = waypoint - smithPos.pos;
    double angle = bearing(delta);
    double diff = std::remainder(smithPos.angle - angle, 360.0);
    // First centre the tank in its cell if the shortcut would clip a corner.
    Vec direction = unit(angle);
    Vec next = smithPos.pos + Vec(direction.x() * TANK_STEP, direction.y() * TANK_STEP);
    if (!free(next) && route.size() > 1) {
        angle = bearing(Vec(sx + 0.5, sy + 0.5) - smithPos.pos);
        diff = std::remainder(smithPos.angle - angle, 360.0);
    }
    return {std::abs(diff) < 45 && squared(delta) > 0.01 ? 1.0 : 0.0, turnToward(smithPos.angle, angle), false};
}


double AgentSmith::dodgeAim(const Observation& obs, const Vec& motion,
                                              const Vec& side, double lead, int ticks) const {
    // The opponent acts once before seeing our shell. Then it can brake, coast or evade.
    constexpr int horizon = 10;
    std::array<std::array<Vec, horizon>, 10> forecasts;
    const Vec start = obs.enemy;
    auto move = [&](Vec pos, Vec step) {
        Vec next = pos + step;
        for (const Vec& p : {next, Vec(next.x(), pos.y()), Vec(pos.x(), next.y())})
            if (free(p, smithPos.pos)) return p;
        return pos;
    };
    ticks = std::min(ticks, horizon);
    for (int strategy = 0; strategy < 10; ++strategy) {
        double angle = obs.enemyHeading;
        Vec pos = start;
        for (int tick = 0; tick < ticks; ++tick) {
            if (tick == 0 || strategy == 0) pos = move(pos, motion);
            else {
                int turn = (strategy - 1) % 3 - 1;
                int speed = (strategy - 1) / 3 - 1;
                angle += TURN_STEP * turn;
                Vec axis = unit(angle);
                pos = move(pos, Vec(axis.x() * TANK_STEP * speed, axis.y() * TANK_STEP * speed));
            }
            forecasts[strategy][tick] = pos;
        }
    }
    double bestScore = -1e9, bestOffset = lead;
    for (int bin = -6; bin <= 6; ++bin) {
        double offset = lead + bin * 0.14;
        Vec ray = unit(bearing(start + Vec(offset * side.x(), offset * side.y()) - smithPos.pos));
        Vec origin = smithPos.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
        auto shell = trace({origin, ray, std::numeric_limits<double>::infinity()}, ticks);
        double score = 0;
        for (int i = 0; i < 10; ++i) {
            bool hit = false;
            for (size_t k = 0; k < shell.samples.size(); ++k) {
                if (squared(shell.samples[k] - forecasts[i][k / SUBSTEPS]) <= HIT_RADIUS * HIT_RADIUS) {
                    hit = true;
                    break;
                }
            }
            // Coasting is the prior. The three in-place turns share the same target position.
            constexpr double weights[] = {2, 1, 1, 1, 0.25, 0.25, 0.25, 1, 1, 1};
            if (hit) score += weights[i];
        }
        double value = score - 0.25 * std::abs(offset - lead);
        if (value > bestScore) {
            bestScore = value;
            bestOffset = offset;
        }
    }
    return bestOffset;
}


Action AgentSmith::evadeBeforeShot(const Observation& obs, const Vec& direction, const Vec& sideways,
                                   Action planned) const {
    double bestScore = -std::numeric_limits<double>::infinity();
    Action best = planned;
    const int untilReady = std::max(0, 14 - (obs.frame - enemyShotFrame));
    const double gap = (enemyPos - smithPos.pos).norm();
    constexpr int steps = 8;
    for (double speed : {-1.0, 1.0}) {
        for (double turn : {-1.0, -0.67, -0.33, 0.0, 0.33, 0.67, 1.0, planned.turn}) {
            for (int curve : {1, 3, steps}) {
                Pose pose = smithPos;
                std::array<Vec, steps + 1> track;
                track[0] = pose.pos;
                for (int k = 0; k < steps; ++k) {
                    pose = advance(pose, speed, k < curve ? turn : 0.0);
                    track[k + 1] = pose.pos;
                }
                // Sample a shot at reload completion and another two ticks later.
                double risk = 0;
                for (int fire : {untilReady, untilReady + 2}) {
                    if (fire >= steps - 1) continue;
                    Vec velocity = fire ? track[fire] - track[fire - 1] : ownVelocity;
                    // Also test the barrel as it already points when the opponent can fire.
                    for (auto [ahead, weight] : {std::pair<double, double>{0.0, 1.0}, {0.55, 0.45}, {-1.0, 0.55}}) {
                        const double ticks = std::max(1.0, (gap - MUZZLE) / (SUBSTEPS * SHELL_STEP));
                        Vec aim = track[fire] + Vec(velocity.x() * ahead * ticks, velocity.y() * ahead * ticks);
                        Vec ray = ahead < 0 ? unit(obs.enemyHeading) : unit(bearing(aim - enemyPos));
                        double nearest = 1.0;
                        for (int k = fire; k < steps; ++k) {
                            const Vec delta = track[k + 1] - enemyPos;
                            double start = MUZZLE + (k - fire) * SUBSTEPS * SHELL_STEP + SHELL_STEP;
                            double end = start + (SUBSTEPS - 1) * SHELL_STEP;
                            double miss = delta * ray - std::clamp(delta * ray, start, end);
                            nearest = std::min(nearest, std::hypot(delta.cross(ray), miss));
                        }
                        risk += weight * std::max(0.0, 0.55 - nearest);
                    }
                }
                const double closeGap = (pose.pos - enemyPos).norm();
                Vec delta = track[4] - track[0];
                double lateral = delta * sideways;
                const bool canFire = planned.fire && turn == planned.turn;
                double score = std::abs(lateral) - 0.65 * (delta * direction)
                             + 0.8 * std::abs((track[1] - track[0]) * sideways) - 7 * risk
                             - 3.0 * std::max(0.0, (pose.pos - obs.zone).norm() - obs.zoneRadius + 0.85)
                             + 0.03 * orbitSign * lateral + (canFire ? 0.18 : 0.0)
                             - 0.5 * std::max(0.0, 2.75 - closeGap);
                if (score > bestScore) {
                    bestScore = score;
                    best = {speed, turn, canFire};
                }
            }
        }
    }
    return best;
}

Action AgentSmith::evadeIncoming(const Observation& obs, Action action, int ticks) const {
    double best = -std::numeric_limits<double>::infinity();
    Action choice = action;
    for (double speed : {-1.0, 1.0, action.forward}) {
        for (double turn : {-1.0, 0.0, 1.0, action.turn}) {
            for (int straighten : {1, 4}) {
                Pose pose = smithPos;
                double minimum = 1.2;
                for (int k = 0; k < ticks; ++k) {
                    pose = advance(pose, speed, k < straighten ? turn : 0.0);
                    for (const Path& path : paths) {
                        size_t end = std::min<size_t>((k + 1) * SUBSTEPS, path.samples.size());
                        for (size_t i = k * SUBSTEPS; i < end; ++i) {
                            double gap = (path.samples[i] - pose.pos).norm();
                            minimum = std::min(minimum, gap);
                        }
                    }
                }
                const bool same = speed == action.forward && turn == action.turn;
                const bool canFire = turn == action.turn && action.fire;
                double score = std::min(0.57, minimum) * 10 + (same ? 0.7 : 0.0) + (canFire ? 0.12 : 0.0);
                score -= 2.5 * std::max(0.0, (pose.pos - obs.zone).norm() - obs.zoneRadius + 0.8);
                if (minimum < HIT_RADIUS + 0.01) score -= 12;
                if (score > best) {
                    best = score;
                    choice = {speed, turn, canFire};
                }
            }
        }
    }
    return choice;
}

bool AgentSmith::edgeAim(const Vec& origin, const Vec& tank, Vec& aimPoint) const {
    Vec delta = tank - origin;
    double distance = delta.norm();
    if (distance < 0.01) return false;
    Vec lateral(-delta.y() / distance, delta.x() / distance);
    const int ticks = int(std::ceil(distance / 1.2)) + 1;
    for (double offset : {0.0, -0.24, 0.24, -0.36, 0.36}) {
        Vec target = tank + Vec(lateral.x() * offset, lateral.y() * offset);
        Vec ray = unit(bearing(target - origin));
        Vec muzzle = origin + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
        if (onPath(trace({muzzle, ray, 40}, ticks), tank)) {
            aimPoint = target;
            return true;
        }
    }
    return false;
}

Vec AgentSmith::findShelter(const Observation& obs) {
    if (obs.frame - shelterFrame < 9 && (shelterEnemy - enemyPos).norm() < 0.9) return shelter;
    shelterFrame = obs.frame;
    shelterEnemy = enemyPos;
    const int width = grid.front().size(), height = grid.size();
    std::vector<int> cost(width * height, -1);
    std::vector<int> cells{int(smithPos.pos.y()) * width + int(smithPos.pos.x())};
    cost[cells[0]] = 0;
    double best = -std::numeric_limits<double>::infinity();
    shelter = obs.zone;
    for (size_t i = 0; i < cells.size(); ++i) {
        const int cell = cells[i], x = cell % width, y = cell / width;
        const Vec pos(x + 0.5, y + 0.5);
        const double radius = (pos - obs.zone).norm(), range = (pos - enemyPos).norm();
        if (radius < obs.zoneRadius - 0.9 && range > 2.1) {
            Vec edge;
            const bool exposed = edgeAim(enemyPos, pos, edge);
            double score = -0.52 * cost[cell] - 0.45 * radius - 0.35 * std::abs(range - 5.8)
                           + (exposed ? 0.0 : 7.0);
            if (!exposed && edgeAim(pos, enemyPos, edge)) score += 4.0;
            if (score > best) { best = score; shelter = pos; }
        }
        if (cost[cell] >= 7) continue;
        for (auto [dx, dy] : {std::pair<int,int>{1,0},{-1,0},{0,1},{0,-1}}) {
            const int nx = x + dx, ny = y + dy;
            if (wall(nx, ny)) continue;
            const int next = ny * width + nx;
            if (cost[next] >= 0) continue;
            cost[next] = cost[cell] + 1;
            cells.push_back(next);
        }
    }
    return shelter;
}

Vec AgentSmith::firingPosition(const Observation& obs, double preferred) {
    if (obs.frame - vantageFrame < 4 && (obs.enemy - vantageEnemy).norm() < 1.0) return vantage;
    vantageEnemy = obs.enemy;
    vantageFrame = obs.frame;
    // Breadth-first distances separate reachable firing cells from cells behind solid walls.
    const int width = grid.front().size(), height = grid.size();
    std::vector<int> cost(width * height, -1);
    std::vector<int> queue{int(smithPos.pos.y()) * width + int(smithPos.pos.x())};
    cost[queue[0]] = 0;
    vantage = (smithPos.pos - obs.zone).norm() >= obs.zoneRadius - 0.65 ? obs.zone : obs.enemy;
    double best = std::numeric_limits<double>::infinity();
    for (size_t i = 0; i < queue.size(); ++i) {
        int cell = queue[i], x = cell % width, y = cell / width;
        Vec p(x + 0.5, y + 0.5);
        Vec delta = obs.enemy - p;
        double gap = delta.norm();
        if (gap >= 2.5 && gap <= 12 && (p - obs.zone).norm() < obs.zoneRadius - 0.6) {
            double score = 0.7 * cost[cell] + 0.45 * std::abs(gap - preferred) + 0.08 * (p - obs.zone).norm();
            if (score < best) {
                Vec dir = delta / gap;
                Vec muzzle = p + Vec(MUZZLE * dir.x(), MUZZLE * dir.y());
                if (onPath(trace({muzzle, dir, 14}, 12), obs.enemy)) {
                    best = score;
                    vantage = p;
                }
            }
        }
        if (cost[cell] >= 12) continue;
        for (auto [dx, dy] : {std::pair<int, int>{1, 0}, {-1, 0}, {0, 1}, {0, -1}}) {
            int nx = x + dx, ny = y + dy;
            if (wall(nx, ny)) continue;
            int next = ny * width + nx;
            if (cost[next] >= 0) continue;
            cost[next] = cost[cell] + 1;
            queue.push_back(next);
        }
    }
    return vantage;
}

double AgentSmith::recallLead(const MotionSample& now, int ticks, double prior) const {
    // Match mirrored lateral movement in the current duel. Prefer earlier shots over unpressured movement.
    std::array<double, 15> votes{};
    std::array<double, 15> support{};
    for (const auto& old : motionSamples) {
        if (old.frame < 0 || old.frame + ticks >= now.frame) continue;
        const auto& later = motionSamples[(old.frame + ticks) % motionSamples.size()];
        if (later.frame != old.frame + ticks) continue;
        const double difference = 0.2 * std::abs(old.range - now.range)
            + 6.0 * std::abs(old.lateralSpeed - now.lateralSpeed) + 3.0 * std::abs(old.drift - now.drift)
            + 3.0 * std::abs(old.radial - now.radial) + std::abs(old.headingSide - now.headingSide)
            + 0.55 * std::abs(old.headingForward - now.headingForward);
        if (difference > 2.4) continue;
        const double scale = 0.45 + difference;
        const double weight = (old.fired ? 16.0 : 0.35) / (scale * scale * scale);
        const double mirror = old.mirror * now.mirror;
        const double offset = ((later.position - old.position) * old.side) * mirror;
        const double historicalAim = old.aimOffset * mirror;
        for (size_t j = 0; j < votes.size(); ++j) {
            const double lead = (int(j) - 7) * 0.15;
            const double match = old.fired ? 0.12 + 1.0 / (1.0 + 5 * std::abs(lead - historicalAim)) : 0.35;
            const double error = std::abs(offset - lead);
            support[j] += weight * match;
            votes[j] += weight * match * std::clamp((0.47 - error) / 0.22, 0.0, 1.0);
        }
    }
    if (support.front() == 0) return prior;
    double best = 0, offset = prior;
    for (size_t j = 0; j < votes.size(); ++j) {
        const double lead = (int(j) - 7) * 0.15;
        const double score = (votes[j] + 3.0 * std::max(0.0, 1.0 - std::abs(lead - prior) / 0.42)) /
                             (3.0 + support[j]) - 0.02 * std::abs(lead - prior);
        if (score > best) {
            best = score;
            offset = lead;
        }
    }
    return prior + 0.8 * (offset - prior);
}

Action AgentSmith::fightClose(const Observation& obs, Vec velocity, Action planned) const {
    const Vec toEnemy = enemyPos - smithPos.pos;
    const double range = toEnemy.norm();
    const double shellSpeed = SUBSTEPS * SHELL_STEP;
    const int flight = std::clamp(int(std::ceil((range - MUZZLE - 0.2) / shellSpeed)), 1, 6);
    const int since = obs.frame - enemyShotFrame;
    const int reload = std::max(0, int(std::lround(obs.reload * 10)) - 1);
    Vec future = enemyPos;
    for (int k = 1; k <= flight; ++k) {
        const Vec p = future + velocity;
        if (!free(p, smithPos.pos)) break;
        future = p;
    }
    const double aim = bearing(future - smithPos.pos);
    const double turn = turnToward(smithPos.angle, aim);
    const bool vulnerable = since >= 12 && unit(obs.enemyHeading)*unit(bearing(smithPos.pos-enemyPos)) > 0.78;
    const double targetGap = vulnerable && reload > 3 ? 2.5 : 1.35;
    const double inf = std::numeric_limits<double>::infinity();
    double best = -inf;
    Action chosen=planned;
    for (double speed : {0.0,-1.0,1.0}) {
        for (double steer : {turn, -1.0, 0.0, 1.0}) {
            Pose pose=advance(smithPos,speed,steer);
            Vec ray=unit(pose.angle);
            Vec muzzle=pose.pos+Vec(MUZZLE*ray.x(),MUZZLE*ray.y());
            Path path=trace({muzzle,ray,inf},flight+2);
            bool hit=onPath(path,future);
            if (range<2.1) hit=hit||onPath(path,enemyPos+velocity)||onPath(path,enemyPos);
            double error=std::abs(std::remainder(bearing(future-pose.pos)-pose.angle,360.0));
            double value=-0.12*error+(reload==0&&hit?8.0:0.0);
            const bool closing = (ownVelocity-velocity)*unit(bearing(toEnemy))>0.1;
            const bool reserve = closing && range>2.8 && range<6.8 && (targetGap<2.0 || range<4.4);
            if (reserve && hit) {
                if (reload==0) value-=8.0;
                hit=false;
            }
            double least=2.0;
            for (int k=1; k<=6; ++k) {
                if (!checkFeasible(k,pose)) value -= 3.5;
                Vec projected=enemyPos+Vec(k*velocity.x(),k*velocity.y());
                Vec diff=pose.pos-projected;
                double gap=diff.norm();
                least=std::min(least,gap);
                if (vulnerable && k<=4) value-=0.45*std::max(0.0,3.2-gap)*
                    std::max(0.0,unit(obs.enemyHeading)*unit(bearing(diff)));
                if (k==3) value-=1.4*std::abs(gap-targetGap);
                value-=0.18*std::max(0.0,(pose.pos-obs.zone).norm()-obs.zoneRadius+0.8);
                const double forwardAim=bearing(projected-pose.pos);
                pose=advance(pose,speed,turnToward(pose.angle,forwardAim));
            }
            value-=3.0*std::max(0.0,1.05-least);
            if (steer==turn) value+=0.22;
            if (value>best) {best=value;chosen={speed,steer,reload==0&&hit};}
        }
    }
    return chosen;
}

Action AgentSmith::decide(const Observation& obs) {
    if (!obs.enemyAlive) return {};
    if (obs.reload > 0.1) loadedSince = -1;
    else if (loadedSince < 0) loadedSince = obs.frame;
    const bool waitingForShot = loadedSince >= 0 && obs.frame - loadedSince >= 6;
    const int span = obs.frame - previousFrame;
    ownVelocity = previousFrame >= 0 && span > 0 && span <= 3 ? (obs.self.pos - smithPos.pos) / span : Vec();
    smithPos = obs.self;
    Vec motion;
    if (previousFrame >= 0 && span > 0 && span <= 3) motion = (obs.enemy - enemyPos) / span;
    stationaryFrames = span == 1 && previousFrame >= 0 && motion.norm() < 0.025 ? std::min(100, stationaryFrames + 1) : 0;
    if (lastShot.arrival >= 0 && obs.frame >= lastShot.arrival) {
        // Score forecasts against the observed lateral movement after a delivered shot.
        if (span > 0 && span <= 3 && obs.reload > 0.1) {
            const Vec atArrival = obs.enemy - Vec(motion.x() * (obs.frame - lastShot.arrival),
                                                  motion.y() * (obs.frame - lastShot.arrival));
            const double travel = (atArrival - lastShot.start) * lastShot.sideways;
            auto& aimScores = aimScoresBySpeed[lastShot.speedBand];
            for (size_t i = 0; i < leadFactors.size(); ++i) {
                double miss = std::abs(travel - lastShot.projectedTravel * leadFactors[i]);
                aimScores[i] = 0.85 * aimScores[i] + std::max(0.0, 1 - miss / HIT_RADIUS);
            }
        }
        lastShot.arrival = -1;
    }
    // A shell deals 10 HP. Zone damage alone is below the threshold over three frames.
    if (span > 3) hitDeadline = -1;
    if (hitDeadline >= 0 && span > 0) {
        if (previousEnemyHp - obs.enemyHp > 5.0) {
            missScore = std::max(0, missScore - 2);
            hitDeadline = -1;
        } else if (obs.frame >= hitDeadline) {
            missScore = std::min(8, missScore + 1);
            hitDeadline = -1;
        }
    }
    previousEnemyHp = obs.enemyHp;
    // A newly fired shell has travelled six substeps from the muzzle in the latest snapshot.
    for (const Shell& shell : obs.incoming) {
        const Vec fromEnemy = shell.pos - obs.enemy;
        const double along = fromEnemy * shell.direction;
        if (std::abs(along - (MUZZLE + SUBSTEPS * SHELL_STEP)) < 0.025 &&
            std::abs(fromEnemy.cross(shell.direction)) < 0.025)
            enemyShotFrame = obs.frame;
    }
    if (span == 1 && previousSelfHp - obs.selfHp > 5 && obs.frame - enemyShotFrame >= 15 &&
        (obs.enemy - obs.self.pos).norm() < 3.0)
        enemyShotFrame = obs.frame;
    previousSelfHp = obs.selfHp;
    previousFrame = obs.frame;
    enemyPos = obs.enemy;
    Vec toEnemy = enemyPos - smithPos.pos;
    const double distance = toEnemy.norm();
    const Vec direction = unit(bearing(toEnemy));
    Vec muzzle = smithPos.pos + Vec(MUZZLE * direction.x(), MUZZLE * direction.y());
    const double unlimited = std::numeric_limits<double>::infinity();
    const int flight = int(std::ceil(distance / (SHELL_STEP * SUBSTEPS))) + 1;
    bool clear = onPath(trace({muzzle, direction, unlimited}, flight), enemyPos);
    const int arrival = std::max(1, int(std::ceil((distance - MUZZLE) / (SHELL_STEP * SUBSTEPS))));
    const Vec sideways(-direction.y(), direction.x());
    const int slot = obs.frame % 3;
    const Vec recentMotion = historyFrames[slot] == obs.frame - 3 ? (enemyPos - enemyHistory[slot]) / 3.0 : motion;
    enemyHistory[slot] = enemyPos;
    historyFrames[slot] = obs.frame;
    const double radialSpeed = motion * direction;
    const double lateralSpeed = motion * sideways;
    const Vec enemyAxis = unit(obs.enemyHeading);
    const double mirror = std::abs(lateralSpeed) > 0.035 ? std::copysign(1.0, lateralSpeed) :
                          (enemyAxis * sideways < 0 ? -1.0 : 1.0);
    auto& sample = motionSamples[obs.frame % motionSamples.size()];
    sample = {obs.frame, distance, lateralSpeed * mirror, (recentMotion * sideways) * mirror,
              radialSpeed, (enemyAxis * sideways) * mirror, enemyAxis * direction, mirror, enemyPos, sideways, false};
    const double shellSpeed = SUBSTEPS * SHELL_STEP;
    const int travelFrames = std::max(1, int(std::ceil((distance - MUZZLE - 0.15) / (shellSpeed - radialSpeed))));
    const double projectedTravel = lateralSpeed * travelFrames;
    if (clear && distance < 12 && span == 1)
        meanLateralSpeed += 0.08 * (std::abs(lateralSpeed) - meanLateralSpeed);
    const bool trackAim = distance >= 2 && distance < 8 && std::abs(projectedTravel) > 0.15;
    const size_t speedBand = std::abs(lateralSpeed) > 0.14 ? 1 : 0;
    const auto& aimScores = aimScoresBySpeed[speedBand];
    Vec target = enemyPos;
    Action action;
    const double zoneMargin = obs.zoneRadius - (smithPos.pos - obs.zone).norm();
    const bool returning = zoneMargin < 1.0;
    // Aim at an opening if the moving opponent can reach it before a shell arrives.
    if (!clear && distance < 18 && edgeAim(smithPos.pos, enemyPos, target)) clear = true;
    if (!clear && distance < 25) {
        const Vec axis = unit(obs.enemyHeading);
        const double sign = motion * axis < 0 ? -1.0 : 1.0;
        for (const Vec& velocity : {motion, Vec(sign * TANK_STEP * axis.x(), sign * TANK_STEP * axis.y()),
                                    Vec(-sign * TANK_STEP * axis.x(), -sign * TANK_STEP * axis.y())}) {
            if (velocity.norm() < 0.04) continue;
            Vec future = enemyPos;
            for (int i = 0; i < std::min(travelFrames + 1, 11); ++i) {
                Vec next = future + velocity;
                if (!free(next, smithPos.pos)) break;
                future = next;
                if (i + 2 < std::min(travelFrames, 10)) continue;
                const Vec ray = unit(bearing(future - smithPos.pos));
                const Vec origin = smithPos.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
                if (onPath(trace({origin, ray, unlimited}, flight + 1), future)) {
                    target = future;
                    clear = true;
                    break;
                }
            }
            if (clear) break;
        }
    }
    const int sinceShot = obs.frame - enemyShotFrame;
    const bool pressing = clear && !returning && missScore >= 2 && distance < 8.5 &&
                          (sinceShot < 10 || unit(obs.enemyHeading) * direction > -0.82 || distance > 4.0);
    if (returning) {
        action = approach(obs.zone);
    } else if (clear) {
        if (target == enemyPos && distance >= 1.0 && distance < 16) {
            auto best = std::max_element(aimScores.begin(), aimScores.end());
            double factor = leadFactors[best - aimScores.begin()];
            if (*best < 0.5) factor = 0.8;
            double offset = projectedTravel * factor;
            if (meanLateralSpeed > 0.1 && std::abs(lateralSpeed) > 0.12 && lateralSpeed * (recentMotion * sideways) > 0)
                offset = 0.85 * projectedTravel;
            if (obs.reload <= 0.1 && distance >= 3.8 && distance < 8 && (meanLateralSpeed < 0.09 || missScore >= 3)) {
                offset = dodgeAim(obs, motion, sideways, offset, flight + 2);
            }
            if (stationaryFrames >= 5 && missScore == 0) offset = 0;
            if (distance < 4.0) {
                const double drift = recentMotion * sideways;
                const double estimate = 0.55 * lateralSpeed + 0.45 * drift;
                offset = std::clamp(0.65 * travelFrames * estimate, -0.25, 0.25);
            }
            if (distance < 10 && obs.reload <= 0.6)
                offset = recallLead(sample, std::min(10, travelFrames), offset);
            Vec predicted = enemyPos + Vec(sideways.x() * offset, sideways.y() * offset);
            double nextAim = bearing(predicted - smithPos.pos);
            Vec ray = unit(nextAim);
            Vec start = smithPos.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
            if (onPath(trace({start, ray, unlimited}, flight), predicted)) {
                target = predicted;
            }
        }
        action.turn = turnToward(smithPos.angle, bearing(target - smithPos.pos));
        double afterTurn = smithPos.angle - action.turn * TURN_STEP;
        Vec firedDirection = unit(afterTurn);
        Vec start = smithPos.pos + Vec(MUZZLE * firedDirection.x(), MUZZLE * firedDirection.y());
        action.fire = obs.reload <= 0.1 && onPath(trace({start, firedDirection, unlimited}, flight), target);
    } else {
        action = approach(firingPosition(obs, 4.1));
    }

    if (clear && !returning && distance < 30) {
        // Close the gap against opponents that sidestep only after a shot.
        const double preferred = pressing ? 1.7 : (missScore >= 1 && meanLateralSpeed < 0.15 ? 3.15 : 4.5);
        if ((!pressing || distance < preferred) && radialSpeed < -0.13 && distance < 4.0) action.forward = -1;
        else if (motion.norm() < 0.04 && missScore < 1 && distance < preferred) action.forward = -1;
        else if (distance > preferred + 0.35) action.forward = 1;
        else if (distance < preferred - 0.35) action.forward = -1;

        if (!pressing && distance < 16 && obs.reload > 0.55 && meanLateralSpeed < 0.15 &&
            (distance > 5.2 || stationaryFrames < 6 || missScore > 0)) {
            if (obs.reload > 1.4) orbitSign *= -1;
            const double angle = std::clamp(90.0 - 25.0 * (distance - preferred), 0.0, 105.0);
            const double turn = turnToward(smithPos.angle, bearing(toEnemy) + orbitSign * angle);
            const Vec dir = unit(smithPos.angle - turn * TURN_STEP);
            if (!free(smithPos.pos + Vec(dir.x() * TANK_STEP, dir.y() * TANK_STEP))) orbitSign *= -1;
            action = {1, turn, false};
        }
    }
    // Back out of close quarters without first turning the front of the tank toward the enemy.
    if (!returning && distance < 4.7 && missScore == 0 && (stationaryFrames >= 6 || (!clear && distance < 3.6)) &&
        (sinceShot < 9 || distance < 3.6)) {
        const double away = bearing(smithPos.pos - enemyPos);
        const double difference = std::remainder(away - smithPos.angle, 360.0);
        const double speed = std::abs(difference) < 90 ? 1 : -1;
        const double turn = turnToward(smithPos.angle, speed > 0 ? away : away + 180);
        const Pose next = advance(smithPos, speed, turn);
        if ((next.pos - enemyPos).norm() > distance + 0.03)
            action = {speed, turn, action.fire && std::abs(turn - action.turn) < 0.02};
    }
    if (clear && distance < 4.6 && sinceShot >= 9 &&
        std::abs(std::remainder(obs.enemyHeading - bearing(smithPos.pos - enemyPos), 360.0)) < 95) {
        action = evadeBeforeShot(obs, direction, sideways, action);
    }
    auto aimAndFire = [&](Action move) {
        move.fire = false;
        if (!clear || (obs.reload > 0.55 && !pressing)) return move;
        const bool ready = obs.reload <= 0.1;
        const Pose planned = advance(smithPos, move.forward, move.turn);
        const double turn = turnToward(smithPos.angle, bearing(target - planned.pos));
        const bool threatened = distance < 4.5 && sinceShot >= 9 &&
                                unit(obs.enemyHeading) * direction < -0.88;
        Action best = move;
        double bestScore = -std::numeric_limits<double>::infinity();
        // Compare the planned dodge with aiming while advancing, reversing or braking.
        for (const Action& test : {move, Action{move.forward, turn}, Action{-1, turn},
                                  Action{1, turn}, Action{0, turn}}) {
            const Pose next = advance(smithPos, test.forward, test.turn);
            const Vec ray = unit(next.angle);
            const Vec start = next.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
            const double miss = std::abs((target - start).cross(ray));
            const bool centred = loadedSince < 0 || obs.frame - loadedSince >= 2 ||
                                 miss < (distance < 4 ? 0.16 : 0.19);
            const bool linedUp = centred && onPath(trace({start, ray, unlimited}, flight + 1), target);
            double score = (linedUp ? 2.4 : 0.0) - (waitingForShot ? 0.08 : 0.016) * std::abs(std::remainder(bearing(target - next.pos) - next.angle, 360.0));
            if (linedUp) score -= 2.5 * miss;
            if (test.forward == move.forward) score += 0.2;
            if (pressing && distance > 1.7) {
                score += 3.6 * (distance - (next.pos - enemyPos).norm());
            }
            if (test.turn == move.turn) score += threatened && !waitingForShot ? 2.3 : 0.15;
            if (returning) score -= 12 * std::max(0.0, (next.pos - obs.zone).norm() - (planned.pos - obs.zone).norm());
            if (!paths.empty() && (test.turn != move.turn || test.forward != move.forward)) {
                Pose pose = next;
                for (int tick = 1; tick <= 9; ++tick) {
                    if (!checkFeasible(tick, pose)) {
                        score -= 12.0;
                        break;
                    }
                    pose = advance(pose, test.forward, 0.0);
                }
            }
            if (score > bestScore) {
                bestScore = score;
                best = {test.forward, test.turn, ready && linedUp};
            }
        }
        if (best.fire) {
            // Store the actual muzzle line so a later comparison can account for how the enemy dodged it.
            sample.fired = true;
            const Pose next = advance(smithPos, best.forward, best.turn);
            const Vec ray = unit(next.angle);
            sample.aimOffset = (next.pos - smithPos.pos) * sideways +
                ((enemyPos - next.pos) * direction) * (ray * sideways) / std::max(0.25, ray * direction);
            if (distance >= 2.0 && distance <= 10) hitDeadline = obs.frame + arrival + 2;
            if (trackAim) lastShot = {obs.frame + travelFrames, enemyPos, sideways, projectedTravel, speedBand};
        }
        return best;
    };
    paths.clear();
    for (const Shell& shell : obs.incoming) paths.push_back(trace(shell, DODGE_FRAMES));
    if (clear && distance >= 7.0 && !returning && !paths.empty()) {
        Action dodge = evadeIncoming(obs, action, 10);
        const Pose next = advance(smithPos, dodge.forward, dodge.turn);
        const Vec ray = unit(next.angle);
        const Vec muzzle = next.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
        dodge.fire = obs.reload <= 0.1 && onPath(trace({muzzle, ray, unlimited}, flight+1), target);
        return dodge;
    }
    if (clear && !returning && stationaryFrames >= 3 && distance < 4.0 && paths.empty()) {
        const double aim = turnToward(smithPos.angle,bearing(enemyPos-smithPos.pos));
        const Pose next = advance(smithPos,0,aim);
        const Vec ray=unit(next.angle);
        const Vec muzzle=next.pos+Vec(MUZZLE*ray.x(),MUZZLE*ray.y());
        return {0,aim,obs.reload<=0.1 && onPath(trace({muzzle,ray,unlimited},flight),enemyPos)};
    }
    if (clear && !returning && distance < 7.0) return fightClose(obs, motion, action);
    const bool leading = obs.selfHp > obs.enemyHp + 3;
    const bool injured = obs.selfHp < 89 && obs.frame < 760 && distance > 3.7;
    if (!returning && (leading || injured)) {
        Vec direct;
        const bool exposed = edgeAim(enemyPos, smithPos.pos, direct);
        if (!exposed && paths.empty() && zoneMargin > 1.1) {
            if (clear) return aimAndFire({0, turnToward(smithPos.angle, bearing(target - smithPos.pos)), false});
            return {};
        }
        const Vec cover = findShelter(obs);
        if ((cover - smithPos.pos).norm() > 0.5) {
            Action retreat = approach(cover);
            if (!paths.empty()) retreat = evadeIncoming(obs, retreat, 8);
            return aimAndFire(retreat);
        }
    }

    if (distance >= 7.0 && !paths.empty()) return aimAndFire(evadeIncoming(obs, action, 9));
    if (distance < 4.9 && !paths.empty()) return aimAndFire(evadeIncoming(obs, action));
    threat = nullptr;
    size_t first = DODGE_FRAMES * SUBSTEPS;
    const double nextHeading = smithPos.angle - action.turn * TURN_STEP;
    Vec step = unit(nextHeading);
    Vec planned = smithPos.pos + Vec(step.x() * action.forward * TANK_STEP, step.y() * action.forward * TANK_STEP);
    for (const Path& path : paths) {
        for (size_t i = 0; i < std::min(first, path.samples.size()); ++i) {
            if (squared(path.samples[i] - smithPos.pos) <= HIT_RADIUS * HIT_RADIUS ||
                (i < SUBSTEPS && squared(path.samples[i] - planned) <= HIT_RADIUS * HIT_RADIUS)) {
                threat = &path;
                first = i;
                break;
            }
        }
    }
    if (threat) {
        auto commands = tryRotatingAndMoving(0);
        if (commands.empty()) commands = tryRotatingWithMoving(0);
        for (const Command& command : commands) {
            if (!command.frames) continue;
            int m = command.motion;
            double forward = double(bool(m & MOVING_FORWARD)) - double(bool(m & MOVING_BACKWARD));
            double turn = double(bool(m & ROTATING_CW)) - double(bool(m & ROTATING_CCW));
            Action escape{forward, turn, false};
            if (clear && obs.reload <= 0.1) {
                Vec pos = forward ? advance(smithPos, m).pos : smithPos.pos;
                double desired = turnToward(smithPos.angle, bearing(target - pos));
                if (std::abs(desired - turn) <= 0.6) {
                    const double angle = smithPos.angle - desired * TURN_STEP;
                    Vec dir = unit(angle);
                    Vec step(dir.x() * TANK_STEP * forward, dir.y() * TANK_STEP * forward);
                    Vec next = smithPos.pos + step;
                    if (free(next) && checkFeasible(1, {next, angle})) {
                        Vec origin = next + Vec(dir.x() * MUZZLE, dir.y() * MUZZLE);
                        if (onPath(trace({origin, dir, unlimited}, flight), target)) {
                            escape.turn = desired;
                            escape.fire = true;
                        }
                    }
                }
            }
            return aimAndFire(escape);
        }
    }
    return aimAndFire(action);
}
}
