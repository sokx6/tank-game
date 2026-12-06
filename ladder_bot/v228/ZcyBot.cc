#include "ZcyBot.h"
#include "ZcyMotionModel.h"
#include "LateralForecast.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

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
constexpr double WALL_EPS = 1e-9;
double distanceToSegmentSquared(Vec start, Vec end, Vec point) {
    const Vec delta = end - start;
    const double length = squared(delta);
    if (length == 0.0) return squared(point - start);
    const double t = std::clamp((point - start) * delta / length, 0.0, 1.0);
    return squared(point - start - Vec(t * delta.x(), t * delta.y()));
}

bool crossesWallCell(Vec start, Vec end, int x, int y) {
    const Vec delta = end - start;
    // A square expanded by a circular hull is two rectangles and four disks.
    static const double clearance = std::sqrt(TANK_RADIUS * TANK_RADIUS - WALL_EPS);
    auto crossesBox = [&](double left, double top, double right, double bottom) {
        double enter = 0.0, leave = 1.0;
        auto clip = [&](double coordinate, double travel, double low, double high) {
            if (travel == 0.0) return coordinate >= low && coordinate <= high;
            const double a = (low - coordinate) / travel, b = (high - coordinate) / travel;
            enter = std::max(enter, std::min(a, b));
            leave = std::min(leave, std::max(a, b));
            return enter <= leave;
        };
        return clip(start.x(), delta.x(), left, right) && clip(start.y(), delta.y(), top, bottom);
    };
    if (crossesBox(x - clearance, y, x + 1 + clearance, y + 1) ||
        crossesBox(x, y - clearance, x + 1, y + 1 + clearance)) return true;
    for (int cx : {x, x + 1}) for (int cy : {y, y + 1}) {
        if (distanceToSegmentSquared(start, end, Vec(cx, cy)) <= TANK_RADIUS * TANK_RADIUS - WALL_EPS) return true;
    }
    return false;
}

bool hullsMeet(Vec firstStart, Vec firstEnd, Vec secondStart, Vec secondEnd) {
    return distanceToSegmentSquared(firstStart - secondStart, firstEnd - secondEnd, Vec()) <
        4 * TANK_RADIUS * TANK_RADIUS - WALL_EPS;
}
}

ZcyBot::ZcyBot(Grid terrain, MatchType matchType) : grid(std::move(terrain)), matchType(matchType) {
    search.init(grid);
    if (closeCombatActive()) ladderForest();
    else scoringForest();
}
Vec ZcyBot::unit(double angle) { return Vec(std::cos(angle * DEG), -std::sin(angle * DEG)); }
bool ZcyBot::wall(int x, int y) const {
    return y < 0 || y >= int(grid.size()) || x < 0 || x >= int(grid.front().size()) || grid[y][x];
}

bool ZcyBot::free(const Vec& position, const Vec& other) const {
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

Pose ZcyBot::advance(const Pose& pose, int motion) const {
    double turn = double(bool(motion & ROTATING_CW)) - double(bool(motion & ROTATING_CCW));
    return advance(pose, (motion & MOVING_BACKWARD) ? -1.0 : 1.0, turn);
}

Pose ZcyBot::advance(const Pose& pose, double speed, double turn) const {
    return advance(pose,speed,turn,enemyPos);
}

Pose ZcyBot::advance(const Pose& pose, double speed, double turn,const Vec& other) const {
    Pose next = advanceOnMap(pose, speed, turn);
    if (hullsMeet(pose.pos, next.pos, other, other)) next.pos = pose.pos;
    return next;
}

Pose ZcyBot::advanceOnMap(const Pose& pose, double speed, double turn) const {
    const double angle = pose.angle - TURN_STEP * turn;
    if (speed == 0.0) return {pose.pos, angle};
    const double step = TANK_STEP * speed;
    Vec direction = unit(angle);
    Vec target(pose.pos.x() + step * direction.x(), pose.pos.y() + step * direction.y());
    auto clearRoute = [&](Vec end) {
        const int left = int(std::floor(std::min(pose.pos.x(), end.x()) - TANK_RADIUS));
        const int right = int(std::floor(std::max(pose.pos.x(), end.x()) + TANK_RADIUS));
        const int top = int(std::floor(std::min(pose.pos.y(), end.y()) - TANK_RADIUS));
        const int bottom = int(std::floor(std::max(pose.pos.y(), end.y()) + TANK_RADIUS));
        for (int y = top; y <= bottom; ++y) for (int x = left; x <= right; ++x)
            if (wall(x, y) && crossesWallCell(pose.pos, end, x, y)) return false;
        return true;
    };
    for (Vec p : {target, Vec(target.x(), pose.pos.y()), Vec(pose.pos.x(), target.y())}) {
        if (clearRoute(p)) return {p, angle};
    }
    return {pose.pos, angle};
}

std::pair<Pose, Pose> ZcyBot::advanceBoth(Pose first, Action firstMove, Pose second, Action secondMove) const {
    Pose a = advanceOnMap(first, firstMove.forward, firstMove.turn);
    Pose b = advanceOnMap(second, secondMove.forward, secondMove.turn);
    if (hullsMeet(first.pos, a.pos, second.pos, b.pos)) {
        a.pos = first.pos;
        b.pos = second.pos;
    }
    return {a, b};
}

// The 2.7 game treats wall faces and corners as closed. Visit crossed cells in
// distance order, including both neighbours when a ray follows a grid line.
double ZcyBot::wallContact(Vec from, Vec ray, double limit) const {
    constexpr double eps = 1e-9;
    const double inf = std::numeric_limits<double>::infinity();
    const bool onX = std::abs(from.x() - std::round(from.x())) <= eps;
    const bool onY = std::abs(from.y() - std::round(from.y())) <= eps;
    const double x = onX ? std::round(from.x()) : from.x();
    const double y = onY ? std::round(from.y()) : from.y();
    int col = int(std::floor(x)), row = int(std::floor(y));
    if (wall(col,row) || (onX && wall(col-1,row)) || (onY && wall(col,row-1)) ||
        (onX && onY && wall(col-1,row-1))) return 0;
    const int sx = (ray.x() > eps) - (ray.x() < -eps);
    const int sy = (ray.y() > eps) - (ray.y() < -eps);
    const double dx = sx ? 1.0 / std::abs(ray.x()) : inf;
    const double dy = sy ? 1.0 / std::abs(ray.y()) : inf;
    double tx = sx ? (sx > 0 ? col + 1 - x : x - col) * dx : inf;
    double ty = sy ? (sy > 0 ? row + 1 - y : y - row) * dy : inf;
    while (std::min(tx,ty) <= limit + eps) {
        const double distance = std::min(tx,ty);
        const bool crossX = tx <= distance + eps, crossY = ty <= distance + eps;
        if (crossX && crossY && (wall(col+sx,row) || wall(col,row+sy))) return distance;
        if (crossX) { col += sx; tx += dx; }
        if (crossY) { row += sy; ty += dy; }
        if (wall(col,row) || (!sx && onX && wall(col-1,row)) ||
            (!sy && onY && wall(col,row-1))) return distance;
    }
    return inf;
}

ZcyBot::Path ZcyBot::rayPath(const Shell& shell, int frames, bool fromMuzzle) const {
    Path path{shell.pos,shell.direction,{}};
    const double offset = fromMuzzle ? MUZZLE : 0.0;
    const Vec origin(shell.pos.x()-offset*shell.direction.x(), shell.pos.y()-offset*shell.direction.y());
    const double limit = std::min(frames * SUBSTEPS * SHELL_STEP, shell.remaining);
    const double contact = wallContact(origin,shell.direction,offset+limit) - offset;
    if (contact <= 1e-9) return path;
    path.length = std::min(limit,contact - 1e-8);
    return path;
}

ZcyBot::Path ZcyBot::trace(const Shell& shell, int frames, bool fromMuzzle) const {
    Path path=rayPath(shell,frames,fromMuzzle);
    const int steps = std::max(0,int(std::ceil(path.length / SHELL_STEP - 1e-10)));
    path.samples.reserve(steps);
    for (int i=1; i<=steps; ++i) {
        const double t = std::min(i*SHELL_STEP,path.length);
        path.samples.emplace_back(shell.pos.x()+t*shell.direction.x(),shell.pos.y()+t*shell.direction.y());
    }
    return path;
}

bool ZcyBot::onPath(const Path& path, const Vec& position) const {
    if (path.length < 0) return false;
    const Vec delta = position - path.start;
    const double along = std::clamp(delta * path.direction,0.0,path.length);
    return squared(delta - Vec(along*path.direction.x(),along*path.direction.y())) <= HIT_RADIUS*HIT_RADIUS;
}

double ZcyBot::frameClearance(const Path& path,int tick,const Vec& position) const {
    const double begin=tick*SUBSTEPS*SHELL_STEP;
    if (path.length<begin) return std::numeric_limits<double>::infinity();
    const double end=std::min(path.length,begin+SUBSTEPS*SHELL_STEP);
    const Vec delta=position-path.start;
    const double along=std::clamp(delta*path.direction,begin,end);
    return (delta-Vec(along*path.direction.x(),along*path.direction.y())).norm();
}

bool ZcyBot::checkFeasible(uint64_t step, const Pose& pose, double extraMargin) const {
    const double radius = HIT_RADIUS + extraMargin;
    const double begin = (step-1) * SUBSTEPS * SHELL_STEP;
    const double end = step * SUBSTEPS * SHELL_STEP;
    for (const Path& path : paths) {
        if (path.length < begin) continue;
        const Vec delta = pose.pos - path.start;
        const double along = std::clamp(delta * path.direction, begin, std::min(end,path.length));
        if (squared(delta - Vec(along*path.direction.x(),along*path.direction.y())) <= radius*radius)
            return false;
    }
    return true;
}

bool ZcyBot::tryMovingStraight(uint64_t step, int motion, const Pose& from, uint64_t* steps) {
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

Action ZcyBot::driveTo(Vec waypoint) const {
    const Vec delta=waypoint-zcyPose.pos;
    const double distance=delta.norm();
    if (distance < 0.05) return {};
    const double course=bearing(delta);
    const double reverseCourse=std::remainder(course+180.0,360.0);
    const double aim=bearing(enemyPos-zcyPose.pos);
    auto cost=[&](double heading) {
        return std::abs(std::remainder(heading-zcyPose.angle,360.0))+
               0.35*std::abs(std::remainder(heading-aim,360.0));
    };
    const bool reverse=cost(reverseCourse)<cost(course);
    const double heading=reverse ? reverseCourse : course;
    const double turn=turnToward(zcyPose.angle,heading);
    const double error=std::abs(std::remainder(heading-zcyPose.angle+turn*TURN_STEP,360.0));
    double speed=error < 30 ? std::min(1.0,distance/TANK_STEP) : 0.0;
    if (reverse) speed=-speed;
    const Pose next=advance(zcyPose,speed,turn);
    if ((next.pos-waypoint).norm() >= distance) speed=0;
    return {speed,turn,false};
}

void ZcyBot::observeCornerShot(const Observation& obs, int span) {
    if (rangedContact < 0 || lateralRuns < 7) return;
    if (cornerArrival >= 0 && obs.frame >= cornerArrival) {
        const Vec travel = obs.enemy - cornerOrigin;
        if (obs.frame <= cornerArrival + 1 && cornerTargetHp - obs.enemyHp < 4.0 &&
            travel.norm() > 0.11 && travel.norm() < 1.65) {
            if (obs.frame - lastCornerMiss > 44 || cornerDodge * travel <= 0.0) {
                consecutiveCornerMisses = 1;
                cornerDodge = travel;
            } else {
                ++consecutiveCornerMisses;
                cornerDodge = Vec(0.4*cornerDodge.x()+0.6*travel.x(), 0.4*cornerDodge.y()+0.6*travel.y());
            }
            lastCornerMiss = obs.frame;
        } else {
            consecutiveCornerMisses = 0;
        }
        cornerArrival = -1;
    }
    if (span != 1 || obs.reload < 1.49 || stationaryFrames < 3) return;
    const double gap = (obs.self.pos-enemyPos).norm();
    if (gap < 3.0 || gap > 8.0) return;
    cornerOrigin = enemyPos;
    cornerTargetHp = previousEnemyHp;
    cornerArrival = obs.frame + int(std::ceil((gap-MUZZLE) / (SHELL_STEP*SUBSTEPS)));
}

bool ZcyBot::cornerShot(const Observation& obs, Action& action) const {
    Vec aim;
    const Vec line=enemyPos-zcyPose.pos;
    const double gap=line.norm();
    if (gap<2.5 || gap>15 || stationaryFrames<3) return false;
    const double enemyAim=std::abs(std::remainder(bearing(zcyPose.pos-enemyPos)-obs.enemyHeading,360.0));
    const Vec direct=unit(bearing(zcyPose.pos-enemyPos));
    const Vec enemyMuzzle(enemyPos.x()+MUZZLE*direct.x(),enemyPos.y()+MUZZLE*direct.y());
    const int flight=int(std::ceil(gap/1.2))+2;
    const bool exposed=onPath(rayPath({enemyMuzzle,direct,40},flight),zcyPose.pos);
    if (exposed && (obs.frame-enemyShotFrame<18 || enemyAim<28)) return false;
    for (int k=1;k<=9;++k) if (!checkFeasible(k,zcyPose)) return false;
    Vec target=enemyPos;
    Vec predicted(enemyPos.x()+0.8*cornerDodge.x(),enemyPos.y()+0.8*cornerDodge.y());
    bool predictingDodge = consecutiveCornerMisses>=2 && obs.frame-lastCornerMiss<36 &&
        (enemyPos-cornerOrigin).norm()<2.5 && free(predicted,zcyPose.pos);
    if (!predictingDodge && gap<8.0 && lateralRuns>=7) {
        // Compare earlier responses to our shots in similar relative positions.
        // A parked tank that has repeatedly dodged can move before this shell arrives.
        const Vec side(-line.y()/gap,line.x()/gap);
        const int arrival=std::clamp(int(std::ceil((gap-MUZZLE)/1.2)),1,8);
        const double lead=recallLead(motionSamples[obs.frame % motionSamples.size()],arrival,0.0,true);
        predicted=enemyPos+Vec(lead*side.x(),lead*side.y());
        predictingDodge=std::abs(lead)>0.08 && free(predicted,zcyPose.pos);
    }
    if (predictingDodge) target=predicted;
    auto firingLine=[&](const Vec& position, Vec& opening) {
        if (!predictingDodge) return safeEdgeAim(position,enemyPos,opening);
        const Vec ray=unit(bearing(target-position));
        if (clearShot(position,ray,target,flight+3,0.23)) {opening=target;return true;}
        return false;
    };
    if (firingLine(zcyPose.pos,aim)) {
        const double turn=turnToward(zcyPose.angle,bearing(aim-zcyPose.pos));
        const Vec ray=unit(zcyPose.angle-turn*TURN_STEP);
        action={0,turn,obs.reload<=0.1 &&
            clearShot(zcyPose.pos,ray,target,flight+1,HIT_RADIUS-0.04)};
        return true;
    }
    if (stationaryFrames<5) return false;
    double best=std::numeric_limits<double>::infinity();
    Vec waypoint=zcyPose.pos;
    for (int angle=0;angle<360;angle+=30) {
        const Vec direction=unit(angle);
        for (double step=0.25;step<=2.5;step+=0.25) {
            const Vec candidate(zcyPose.pos.x()+step*direction.x(),zcyPose.pos.y()+step*direction.y());
            if (!free(candidate)) break;
            if (!firingLine(candidate,aim)) continue;
            const Vec enemyRay=unit(bearing(candidate-enemyPos));
            const Vec source(enemyPos.x()+MUZZLE*enemyRay.x(),enemyPos.y()+MUZZLE*enemyRay.y());
            const bool visible=onPath(rayPath({source,enemyRay,40},flight+2),candidate);
            const double cost=step+2.3*visible+0.24*(candidate-obs.zone).norm();
            if (cost<best) { best=cost; waypoint=candidate; }
            break;
        }
    }
    if (!std::isfinite(best)) return false;
    action=driveTo(waypoint);
    return true;
}

Action ZcyBot::approach(const Vec& target) {
    int sx = int(zcyPose.pos.x()), sy = int(zcyPose.pos.y());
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
    if (rangedContact >= 0 || !madeContact) {
        // Pathfind by cells, then use the farthest waypoint the whole tank can reach.
        // This avoids turning back to a cell centre after rounding a wall.
        Vec waypoint(sx+0.5,sy+0.5);
        for (const auto& cell : route) {
            const Vec candidate(cell.first+0.5,cell.second+0.5);
            const Vec step = candidate - zcyPose.pos;
            const double length = step.norm();
            if (length > 4.5) break;
            bool clear = true;
            for (int i=1, n=std::max(1,int(std::ceil(length/0.12))); i<=n; ++i) {
                const Vec pos(zcyPose.pos.x()+step.x()*i/n, zcyPose.pos.y()+step.y()*i/n);
                if (!free(pos)) { clear=false; break; }
            }
            if (clear) waypoint=candidate;
        }
        Action drive = driveTo(waypoint);
        if (!madeContact && drive.forward == 0 && (waypoint-zcyPose.pos).norm() > 0.45) {
            // Gain ground during the turn when the next pose moves us along the route.
            const Vec toWaypoint = waypoint - zcyPose.pos;
            const Vec heading = unit(zcyPose.angle - TURN_STEP * drive.turn);
            const double speed = heading * toWaypoint >= 0 ? 1.0 : -1.0;
            const Pose next = advance(zcyPose,speed,drive.turn);
            if ((next.pos - waypoint).norm() + 0.10 < toWaypoint.norm()) drive.forward = speed;
        }
        return drive;
    }
    Vec waypoint(gx + 0.5, gy + 0.5);
    if (route.size() > 1) waypoint = Vec(route[1].first + 0.5, route[1].second + 0.5);
    Vec delta = waypoint - zcyPose.pos;
    double angle = bearing(delta);
    double diff = std::remainder(zcyPose.angle - angle, 360.0);
    // First centre the tank in its cell if the shortcut would clip a corner.
    Vec direction = unit(angle);
    Vec next = zcyPose.pos + Vec(direction.x() * TANK_STEP, direction.y() * TANK_STEP);
    if (!free(next) && route.size() > 1) {
        angle = bearing(Vec(sx + 0.5, sy + 0.5) - zcyPose.pos);
        diff = std::remainder(zcyPose.angle - angle, 360.0);
    }
    return {std::abs(diff) < 45 && squared(delta) > 0.01 ? 1.0 : 0.0, turnToward(zcyPose.angle, angle), false};
}


double ZcyBot::dodgeAim(const Observation& obs, const Vec& motion,
                                              const Vec& side, double lead, int ticks) const {
    // The opponent acts once before seeing our shell. Then it can brake, coast or evade.
    constexpr int horizon = 10;
    std::array<std::array<Vec, horizon>, 10> forecasts;
    const Vec start = obs.enemy;
    auto move = [&](Vec pos, Vec step) {
        Vec next = pos + step;
        for (const Vec& p : {next, Vec(next.x(), pos.y()), Vec(pos.x(), next.y())})
            if (free(p, zcyPose.pos)) return p;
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
        Vec ray = unit(bearing(start + Vec(offset * side.x(), offset * side.y()) - zcyPose.pos));
        Vec origin = zcyPose.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
        const auto shell = rayPath({origin, ray, std::numeric_limits<double>::infinity()}, ticks);
        double score = 0;
        for (int i = 0; i < 10; ++i) {
            bool hit = false;
            for (int k=0;k<ticks;++k) {
                if (frameClearance(shell,k,forecasts[i][k])<=HIT_RADIUS) {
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


Action ZcyBot::evadeBeforeShot(const Observation& obs, const Vec& direction, const Vec& sideways,
                                   Action planned) const {
    double bestScore = -std::numeric_limits<double>::infinity();
    Action best = planned;
    const int untilReady = std::max(0, 14 - (obs.frame - enemyShotFrame));
    const double gap = (enemyPos - zcyPose.pos).norm();
    constexpr int steps = 8;
    for (double speed : {-1.0, 1.0}) {
        for (double turn : {-1.0, -0.67, -0.33, 0.0, 0.33, 0.67, 1.0, planned.turn}) {
            for (int curve : {1, 3, steps}) {
                Pose pose = zcyPose;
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

Action ZcyBot::evadeIncoming(const Observation& obs, Action action, int ticks, Action* following) const {
    double best = -std::numeric_limits<double>::infinity();
    Action choice = action;
    for (double speed : {-1.0, 1.0, action.forward}) {
        for (double turn : {-1.0, 0.0, 1.0, action.turn}) {
            for (int straighten : {1, 4}) {
                Pose pose = zcyPose;
                double minimum = 1.2;
                double delayedClearance = 1.2;
                for (int k = 0; k < ticks; ++k) {
                    const Vec previous = pose.pos;
                    pose = advance(pose, speed, k < straighten ? turn : 0.0);
                    for (const Path& path : paths) {
                        minimum=std::min(minimum,frameClearance(path,k,pose.pos));
                        if (following) delayedClearance=std::min(delayedClearance,frameClearance(path,k,previous));
                    }
                }
                const bool same = speed == action.forward && turn == action.turn;
                const bool canFire = turn == action.turn && action.fire;
                double score = std::min(0.57, minimum) * 10 + (same ? 0.7 : 0.0) + (canFire ? 0.12 : 0.0);
                score -= 2.5 * std::max(0.0, (pose.pos - obs.zone).norm() - obs.zoneRadius + 0.8);
                if (minimum < HIT_RADIUS + 0.01) score -= 12;
                if (following) score += 4.0*std::min(0.57,delayedClearance);
                if (score > best) {
                    best = score;
                    choice = {speed, turn, canFire};
                    if (following) *following = {speed,straighten>1 ? turn : 0.0,false};
                }
            }
        }
    }
    return choice;
}

Action ZcyBot::clearIncomingLine(const Observation& obs, Action planned, Vec velocity) {
    // Near a wall, lining up the next shot can leave a tank parked on a shell's
    // path. Follow the second step of a verified dodge when the first was applied.
    Action move = planned;
    const bool following = escapeFrame==obs.frame && (zcyPose.pos-escapeFrom.pos).norm()<0.08 &&
        std::abs(std::remainder(zcyPose.angle-escapeFrom.angle,360.0))<2.0 &&
        checkFeasible(1,advance(zcyPose,escapeNext.forward,escapeNext.turn),0.025);
    if (following) {
        move = escapeNext;
    } else {
        Pose next = zcyPose;
        for (int k=1; k<=9; ++k) {
            next = advance(next,planned.forward,k==1 ? planned.turn : 0.0);
            if (checkFeasible(k,next,0.07)) continue;
            move=evadeIncoming(obs,planned,10,&escapeNext);
            escapeFrom=advance(zcyPose,move.forward,move.turn);
            escapeFrame=obs.frame+1;
            break;
        }
    }
    if (move.forward==planned.forward && move.turn==planned.turn) return planned;
    const Pose next=advance(zcyPose,move.forward,move.turn);
    const Vec ray=unit(next.angle);
    const Vec muzzle(next.pos.x()+MUZZLE*ray.x(),next.pos.y()+MUZZLE*ray.y());
    const int flight=std::max(1,int(std::ceil((enemyPos-next.pos).norm()/1.2)));
    Vec target=enemyPos;
    for (int k=0; k<std::min(flight,4) && free(target+velocity,zcyPose.pos); ++k) target=target+velocity;
    move.fire=obs.reload<=0.1 && onPath(rayPath({muzzle,ray,40},flight+2),target);
    return move;
}

bool ZcyBot::edgeAim(const Vec& origin, const Vec& tank, Vec& aimPoint) const {
    Vec delta = tank - origin;
    double distance = delta.norm();
    if (distance < 0.01) return false;
    Vec lateral(-delta.y() / distance, delta.x() / distance);
    const int ticks = int(std::ceil(distance / 1.2)) + 1;
    for (double offset : {0.0, -0.24, 0.24, -0.36, 0.36}) {
        Vec target = tank + Vec(lateral.x() * offset, lateral.y() * offset);
        Vec ray = unit(bearing(target - origin));
        Vec muzzle = origin + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
        if (onPath(rayPath({muzzle, ray, 40}, ticks), tank)) {
            aimPoint = target;
            return true;
        }
    }
    return false;
}


bool ZcyBot::clearShot(const Vec& origin, const Vec& direction, const Vec& tank,
                           int ticks, double radius) const {
    const Vec delta = tank - origin;
    const double side = std::abs(delta.cross(direction));
    if (side > radius) return false;
    const double along = delta * direction;
    const double halfChord = std::sqrt(std::max(0.0,radius*radius-side*side));
    if (along + halfChord < MUZZLE) return false;
    const double contact = std::max(MUZZLE,along-halfChord);
    if (contact > MUZZLE + ticks * SUBSTEPS * SHELL_STEP) return false;
    return wallContact(origin,direction,contact) > contact+1e-9;
}

bool ZcyBot::safeEdgeAim(const Vec& origin, const Vec& tank, Vec& aimPoint) const {
    const Vec delta = tank - origin;
    const double distance = delta.norm();
    if (distance < 0.01) return false;
    const Vec lateral(-delta.y() / distance, delta.x() / distance);
    const int ticks = int(std::ceil(distance / 1.2)) + 2;
    for (double offset : {0.0, -0.10, 0.10, -0.20, 0.20, -0.30, 0.30}) {
        const Vec target = tank + Vec(lateral.x() * offset, lateral.y() * offset);
        const Vec direction = unit(bearing(target - origin));
        if (clearShot(origin, direction, tank, ticks, HIT_RADIUS - 0.04)) {
            aimPoint = target;
            return true;
        }
    }
    return false;
}

Vec ZcyBot::safeZoneGoal(const Observation& obs) {
    const int sx = int(zcyPose.pos.x()), sy = int(zcyPose.pos.y());
    Vec bestPoint = obs.zone;
    double bestCost = std::numeric_limits<double>::infinity();
    for (int y = int(obs.zone.y()) - 3; y <= int(obs.zone.y()) + 3; ++y) {
        for (int x = int(obs.zone.x()) - 3; x <= int(obs.zone.x()) + 3; ++x) {
            const Vec cell(x + 0.5, y + 0.5);
            const double radius = (cell - obs.zone).norm();
            if (wall(x, y) || radius > 2.75) continue;
            const auto route = search.findRoute(sx, sy, x, y);
            if (route.empty()) continue;
            const double cost = route.size() + 0.45 * radius;
            if (cost < bestCost) { bestCost = cost; bestPoint = cell; }
        }
    }
    return bestPoint;
}

Action ZcyBot::followZoneRoute(const Observation& obs, Action fallback) {
    const Vec goal = headingForZone ? zoneGoal : safeZoneGoal(obs);
    const int sx = int(zcyPose.pos.x()), sy = int(zcyPose.pos.y());
    const auto route = search.findRoute(sx, sy, int(goal.x()), int(goal.y()));
    if (route.empty()) return fallback;

    Vec waypoint(sx + 0.5, sy + 0.5);
    for (const auto& cell : route) {
        const Vec candidate(cell.first + 0.5, cell.second + 0.5);
        const Vec delta = candidate - zcyPose.pos;
        const double distance = delta.norm();
        if (distance > 4.5) break;
        const int steps = std::max(1, int(std::ceil(distance / TANK_STEP)));
        const double throttle = distance / (steps * TANK_STEP);
        const double course = bearing(delta);
        Pose pose{zcyPose.pos, course};
        for (int step = 0; step < steps; ++step) pose = advance(pose, throttle, 0.0);
        if ((pose.pos - candidate).norm() < 0.02) waypoint = candidate;
    }
    if ((waypoint - zcyPose.pos).norm() < 0.05) return fallback;

    auto steerToWaypoint = [&](const Pose& pose, double direction) {
        const Vec delta = waypoint - pose.pos;
        const double distance = delta.norm();
        if (distance < 0.04) return Action{};
        const double heading = bearing(delta) + (direction < 0.0 ? 180.0 : 0.0);
        const double turn = turnToward(pose.angle, heading);
        const double throttle = direction * std::min(1.0, distance / TANK_STEP);
        const Pose next = advance(pose, throttle, turn);
        return Action{(next.pos - waypoint).norm() < distance ? throttle : 0.0, turn, false};
    };
    struct RouteScore { double value; int hits; };
    auto score = [&](Action first, double direction) {
        Pose pose = zcyPose;
        int hits = 0, outside = 0;
        for (int tick = 1; tick <= 6; ++tick) {
            const Action action = tick == 1 ? first : steerToWaypoint(pose, direction);
            pose = advance(pose, action.forward, action.turn);
            hits += !checkFeasible(tick, pose, 0.02);
            const int shrink = std::clamp(obs.frame + tick, 400, 750) - std::clamp(obs.frame, 400, 750);
            const double radius = std::max(3.0, obs.zoneRadius - shrink * 17.0 / 350.0);
            outside += (pose.pos - obs.zone).norm() > radius;
        }
        return RouteScore{-(pose.pos - waypoint).norm() - 1.8 * hits - 0.06 * outside, hits};
    };

    Action selected;
    double best = -std::numeric_limits<double>::infinity();
    auto consider = [&](Action first, double direction) {
        const auto result = score(first, direction);
        if (result.value > best) {
            best = result.value;
            selected = first;
        }
        return result.hits;
    };
    int minimumHits = 6;
    for (double direction : {1.0, -1.0})
        minimumHits = std::min(minimumHits, consider(steerToWaypoint(zcyPose, direction), direction));
    if (minimumHits > 0) {
        // A shell may cut across the route. Compare a short detour followed by
        // a return to the same waypoint, including turning in place.
        for (double direction : {1.0, -1.0})
            for (double drive : {-1.0, 0.0, 1.0})
                for (double turn : {-1.0, 0.0, 1.0})
                    consider({drive, turn, false}, direction);
    }

    const auto& motion = motionSamples[obs.frame % motionSamples.size()];
    if (obs.reload > 0.1 || motion.range > 5.0) return selected;
    const Pose enemy{enemyPos, obs.enemyHeading};
    if (coversContactShot(zcyPose, selected, enemy)) {
        selected.fire = true;
        return selected;
    }
    const Pose self = advance(zcyPose, selected.forward, selected.turn);
    const Vec ray = unit(self.angle);
    const Vec muzzle = self.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
    const Path shot = rayPath({muzzle, ray, 40.0}, int(forecast.size()));
    Pose target = enemy;
    double predictedMiss = std::numeric_limits<double>::infinity(), continuedMiss = predictedMiss;
    for (size_t tick = 0; tick < forecast.size(); ++tick) {
        target = advance(target, motion.enemyDrive, tick < 2 ? motion.enemySteer : 0.0, self.pos);
        predictedMiss = std::min(predictedMiss, frameClearance(shot, int(tick), forecast[tick]));
        continuedMiss = std::min(continuedMiss, frameClearance(shot, int(tick), target.pos));
    }
    selected.fire = predictedMiss < HIT_RADIUS - 0.06 && continuedMiss < HIT_RADIUS - 0.04;
    return selected;
}

Vec ZcyBot::firingPosition(const Observation& obs, double preferred, bool flank) {
    const int reuseFrames = flank ? 10 : 4;
    if (vantageForFlank == flank && obs.frame - vantageFrame < reuseFrames &&
        (obs.enemy - vantageEnemy).norm() < 1.0) return vantage;
    vantageEnemy = obs.enemy;
    vantageFrame = obs.frame;
    vantageForFlank = flank;
    // Breadth-first distances separate reachable firing cells from cells behind solid walls.
    const int width = grid.front().size(), height = grid.size();
    std::vector<int> cost(width * height, -1);
    std::vector<int> queue{int(zcyPose.pos.y()) * width + int(zcyPose.pos.x())};
    cost[queue[0]] = 0;
    vantage = flank ? zcyPose.pos :
        ((zcyPose.pos - obs.zone).norm() >= obs.zoneRadius - 0.65 ? obs.zone : obs.enemy);
    double best = std::numeric_limits<double>::infinity();
    for (size_t i = 0; i < queue.size(); ++i) {
        int cell = queue[i], x = cell % width, y = cell / width;
        Vec p(x + 0.5, y + 0.5);
        Vec delta = obs.enemy - p;
        double gap = delta.norm();
        if (gap >= (flank ? 3.1 : 2.5) && gap <= 12 && (p - obs.zone).norm() < obs.zoneRadius - 0.6) {
            double score = 0.7 * cost[cell] + 0.45 * std::abs(gap - preferred) + 0.08 * (p - obs.zone).norm();
            if (score < best) {
                Vec dir = delta / gap;
                Vec muzzle = p + Vec(MUZZLE * dir.x(), MUZZLE * dir.y());
                Vec opening;
                const bool hasLine = stationaryFrames >= 3
                    ? safeEdgeAim(p, obs.enemy, opening)
                    : onPath(rayPath({muzzle, dir, 14}, 12), obs.enemy);
                if (hasLine) {
                    if (flank) {
                        const Vec cross(-dir.y(),dir.x());
                        // Keep a usable opening as the target moves to either side.
                        for (double offset : {-0.35, 0.35}) {
                            const Vec target = obs.enemy + Vec(offset*cross.x(),offset*cross.y());
                            if (!free(target,p)) continue;
                            const Vec ray = unit(bearing(target-p));
                            const Vec start = p + Vec(MUZZLE*ray.x(),MUZZLE*ray.y());
                            if (!onPath(rayPath({start,ray,14},12),target)) score += 2.0;
                        }
                    }
                    if (score < best) {
                        best = score;
                        vantage = p;
                    }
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

double ZcyBot::recallLead(const MotionSample& now, int ticks, double prior, bool shotsOnly) const {
    // Match mirrored lateral movement in the current duel. Prefer earlier shots over unpressured movement.
    std::array<double, 15> votes{};
    std::array<double, 15> support{};
    int matchingShots = 0;
    for (const auto& old : motionSamples) {
        if (old.frame < 0 || old.frame + ticks >= now.frame || (shotsOnly && !old.fired)) continue;
        const auto& later = motionSamples[(old.frame + ticks) % motionSamples.size()];
        if (later.frame != old.frame + ticks) continue;
        const double difference = 0.2 * std::abs(old.range - now.range)
            + 6.0 * std::abs(old.lateralSpeed - now.lateralSpeed) + 3.0 * std::abs(old.drift - now.drift)
            + 3.0 * std::abs(old.radial - now.radial) + std::abs(old.headingSide - now.headingSide)
            + 0.55 * std::abs(old.headingForward - now.headingForward);
        if (difference > 2.4) continue;
        if (old.fired) ++matchingShots;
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
    if (support.front() == 0 || (shotsOnly && matchingShots < 3)) return prior;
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

std::array<double, 21> ZcyBot::motionFeatures(Pose self, Pose enemy, Vec selfStep, Vec enemyStep,
    double turn, int enemyReady, int sinceOurShot, const Shell* shells, size_t shellCount) const {
    const Vec axis = unit(enemy.angle);
    const Vec view = self.pos - enemy.pos;
    const double gap = std::max(0.001, view.norm());
    const double sign = axis.cross(view) >= 0 ? 1.0 : -1.0;
    const Vec us = unit(self.angle);
    double arrival = 20, shellSide = 2, shellDirection = 0;
    for (size_t i = 0; i < shellCount; ++i) {
        const Shell& shot = shells[i];
        const Vec rel = enemy.pos - shot.pos;
        const double along = rel * shot.direction;
        const double side = shot.direction.cross(rel);
        if (along < 0 || std::abs(side)>1.1 || along/1.2>=arrival) continue;
        arrival = along / 1.2;
        shellSide = side * sign;
        shellDirection = axis.cross(shot.direction) * sign;
    }
    std::array<double,21> features{gap, axis*view/gap, axis.cross(view)*sign/gap, axis*us, axis.cross(us)*sign,
        axis*enemyStep, axis.cross(enemyStep)*sign, axis*selfStep, axis.cross(selfStep)*sign,
        -turn*sign/TURN_STEP, enemyReady/15.0, std::min(20, sinceOurShot)/15.0,
        arrival, shellSide, shellDirection};
    int feature=15;
    for (double angle : {0.0,45.0,-45.0,90.0,-90.0,180.0}) {
        const Vec dir=unit(enemy.angle-angle*sign);
        double blocked=2.0;
        for(double length:{0.5,1.0,1.5}) {
            const Vec p=enemy.pos+Vec(dir.x()*length,dir.y()*length);
            if(wall(int(std::floor(p.x())),int(std::floor(p.y())))) {blocked=length;break;}
        }
        features[feature++]=blocked;
    }
    return features;
}

void ZcyBot::predictMotion(const Observation& obs, Vec velocity) {
    const Vec axis = unit(obs.enemyHeading);
    const double sign = axis.cross(zcyPose.pos - enemyPos) >= 0 ? 1.0 : -1.0;
    const auto features = motionFeatures(zcyPose, {enemyPos, obs.enemyHeading}, ownVelocity, velocity,
        enemyTurn, std::clamp(15 - (obs.frame - enemyShotFrame), 0, 15), obs.frame - selfShotFrame,
        obs.outgoing.data(), obs.outgoing.size());
    if (closeCombatActive()) {
        std::array<float, 21> inputs;
        std::copy(features.begin(), features.end(), inputs.begin());
        const auto predicted = ladderForest().predict(inputs);
        for (int k = 0; k < 4; ++k) {
            const double forward = predicted[2*k], side = predicted[2*k+1] * sign;
            forecast[k] = enemyPos + Vec(axis.x()*forward - axis.y()*side, axis.y()*forward + axis.x()*side);
        }
        return;
    }
    const auto prediction = scoringForest().predict(features);
    for (int k=0;k<4;++k) {
        const double forward=prediction[2*k], side=prediction[2*k+1]*sign;
        forecast[k]=enemyPos+Vec(axis.x()*forward-axis.y()*side,axis.y()*forward+axis.x()*side);
    }
}

Action ZcyBot::guardShot(const Observation& obs, Vec velocity, Action planned) const {
    constexpr int horizon=5;
    const double gap=(enemyPos-zcyPose.pos).norm();
    const bool closeTrade = rangedContact<0 && obs.selfHp<=90 && obs.frame-lastCloseHit<=45 && gap<3.6;
    if ((!closeTrade && (rangedContact<0 || lateralRuns<7)) || gap>7.0 || gap<0.1) return planned;
    const int due=std::max(0,14-(obs.frame-enemyShotFrame));
    const double enemyAngle=std::abs(std::remainder(bearing(zcyPose.pos-enemyPos)-obs.enemyHeading,360.0));
    const bool forecastShot=due<=1 && enemyAngle<62 && gap<6.0 &&
        !(closeTrade && obs.enemyHp<=10.0 && planned.fire);
    bool incoming=false;
    for (const Path& shell:paths) {
        const auto end=std::min(shell.samples.size(),size_t(horizon*SUBSTEPS));
        for (size_t j=0;j<end;++j) {
            if ((shell.samples[j]-zcyPose.pos).norm()<0.65+TANK_STEP*(1+j/SUBSTEPS)) {
                incoming=true;
                break;
            }
        }
    }
    if (!incoming && !forecastShot) return planned;
    std::array<Vec,3> foe{enemyPos,enemyPos,enemyPos};
    for (int k=1;k<3;++k) {
        const Vec next=foe[k-1]+velocity;
        if (free(next,zcyPose.pos)) foe[k]=next; else foe[k]=foe[k-1];
    }
    auto leadPath=[&](int fire,Vec position,Vec previous) {
        const Vec source=foe[fire+1], direct=position-source;
        const double distance=std::max(0.01,direct.norm());
        const double ticks=closeTrade ? 0.37*distance :
            std::clamp(1.08*(distance-MUZZLE)/(1.2-previous*(direct/distance)),1.0,8.0);
        const Vec aim(position.x()+ticks*previous.x(),position.y()+ticks*previous.y());
        const double angle=bearing(aim-source);
        if (std::abs(std::remainder(angle-obs.enemyHeading,360.0))>TURN_STEP*(fire+1)+9.0)
            return Path{source,Vec(),{}};
        const Vec ray=unit(angle), muzzle(source.x()+MUZZLE*ray.x(),source.y()+MUZZLE*ray.y());
        return trace({muzzle,ray,40},horizon-fire);
    };
    const Path now=forecastShot && due==0 ? leadPath(0,zcyPose.pos,ownVelocity) : Path{Vec(),Vec(),{}};
    auto clearance=[&](const Path& shell,const std::array<Pose,horizon+1>& path,int fire,double margin) {
        const auto end=std::min(shell.samples.size(),size_t((horizon-fire)*SUBSTEPS));
        for (size_t j=0;j<end;++j)
            margin=std::min(margin,(shell.samples[j]-path[fire+1+j/SUBSTEPS].pos).norm());
        return margin;
    };
    auto quality=[&](Action first) {
        std::array<Pose,horizon+1> track;
        track[0]=zcyPose;
        track[1]=advance(zcyPose,first.forward,first.turn);
        const Path next=forecastShot ? leadPath(1,track[1].pos,track[1].pos-zcyPose.pos) : Path{Vec(),Vec(),{}};
        double best=0;
        for (double drive:{-1.0,0.0,1.0}) for (double turn:{-1.0,0.0,1.0}) {
            for (int k=2;k<=horizon;++k) track[k]=advance(track[k-1],drive,turn);
            double real=0.58;
            for (const Path& shell:paths) real=clearance(shell,track,0,real);
            const double current=clearance(now,track,0,0.62), upcoming=clearance(next,track,1,0.62);
            const double escape=std::min(1.0,(track[2].pos-foe[2]).norm()/3.0);
            const double score=2.0*real/0.58+(0.72*current+0.28*upcoming)/0.62+0.05*escape;
            best=std::max(best,score);
        }
        return best;
    };
    const double initial=quality(planned);
    if (initial>=3.02) return planned;
    const double aim=turnToward(zcyPose.angle,bearing(foe[2]-zcyPose.pos));
    double best=initial;
    Action selected=planned;
    for (double drive:{-1.0,0.0,1.0}) for (double turn:{planned.turn,aim,-1.0,-0.5,0.0,0.5,1.0}) {
        const Pose next=advance(zcyPose,drive,turn);
        const Vec ray=unit(next.angle),start(next.pos.x()+MUZZLE*ray.x(),next.pos.y()+MUZZLE*ray.y());
        const Path shot=rayPath({start,ray,40},horizon+1);
        const bool fire=obs.reload<=0.1 && (onPath(shot,foe[2]) || onPath(shot,enemyPos));
        const Action candidate{drive,turn,fire};
        const double score=quality(candidate)-0.04*std::abs(turn-planned.turn)
            -0.035*std::abs(drive-planned.forward)-0.16*(planned.fire&&!fire);
        if (score>best+0.001) {best=score; selected=candidate;}
    }
    return best>initial+0.08 ? selected : planned;
}

Action ZcyBot::closeShot(const Observation& obs, Action movement, Vec velocity) const {
    const double gap=(enemyPos-zcyPose.pos).norm();
    if (obs.reload>0.45 || gap>4.9 || movement.fire) return movement;
    Vec edge=enemyPos;
    if (!edgeAim(zcyPose.pos,enemyPos,edge)) return movement;
    const bool ready=obs.reload<=0.1;
    const Pose intended=advance(zcyPose,movement.forward,movement.turn);
    constexpr double inf=std::numeric_limits<double>::infinity();
    std::array<Vec,5> future;
    Vec target=enemyPos;
    for (int k=0;k<5;++k) {
        const double weight=k==0 ? 0.8 : 0.33;
        const Vec next=target+Vec(weight*velocity.x(),weight*velocity.y());
        if (free(next,zcyPose.pos)) target=next;
        future[k]=target;
    }
    auto collisionRisk=[&](Action a) {
        Pose p=zcyPose;
        double risk=0;
        for (int k=1;k<=5;++k) {
            p=advance(p,a.forward,k==1?a.turn:0.0);
            if (!checkFeasible(k,p)) risk+=7.0-k;
        }
        return risk;
    };
    const double plannedRisk=collisionRisk(movement);

    const int arrival=std::clamp(int(std::ceil((gap-MUZZLE)/1.2)),1,5);
    Action best=movement;
    double bestValue=-inf;
    Action track=movement;
    double bestTracking=-inf;
    const bool behindSchedule=loadedSince>=0 && obs.frame-loadedSince>=2;
    const double remainingTurn=18.0*std::max(0,int(std::lround(obs.reload*10))-1);
    for (double speed: {movement.forward,0.0,-1.0,1.0}) {
        for (double angle: {zcyPose.angle-18.0*movement.turn,bearing(edge-zcyPose.pos),
                            bearing(future[arrival-1]-zcyPose.pos)}) {
            const double steer=turnToward(zcyPose.angle,angle);
            Action shot{speed,steer,ready};
            if (collisionRisk(shot)>plannedRisk+0.01) continue;
            const Pose next=advance(zcyPose,speed,steer);
            const double err=std::abs(std::remainder(bearing(future[arrival-1]-next.pos)-next.angle,360.0));
            const double tracking=-0.09*err-3.0*(next.pos-intended.pos).norm()-0.15*collisionRisk(shot);
            if (tracking>bestTracking) {bestTracking=tracking;track={speed,steer,false};}
            const Vec ray=unit(next.angle), muzzle=next.pos+Vec(ray.x()*MUZZLE,ray.y()*MUZZLE);
            const Path path=rayPath({muzzle,ray,inf},5);
            double miss=1.0;
            for (int k=0;k<5;++k)
                miss=std::min(miss,frameClearance(path,k,future[k]));
            if (!ready || miss>HIT_RADIUS-0.015) continue;
            const double value=-miss-0.18*std::abs(speed-movement.forward)-0.14*std::abs(steer-movement.turn);
            if (value>bestValue) {bestValue=value;best=shot;}
        }
    }
    if (bestValue>-inf) return best;
    const double turning=std::abs(std::remainder(bearing(future[arrival-1]-intended.pos)-intended.angle,360.0));
    if (bestTracking>-inf && (behindSchedule || turning>remainingTurn+9.0)) return track;
    return movement;
}

bool ZcyBot::crossingBeforeEnemyShot(const Observation& obs) const {
    const Vec line=zcyPose.pos-enemyPos;
    const double gap=line.norm();
    if (rangedContact<0 || lateralRuns<7 || gap<2.5 || gap>6.7) return false;
    const int since=obs.frame-enemyShotFrame;
    if (since<10 || since>20 || (loadedSince>=0 && obs.frame-loadedSince>=3)) return false;
    const int due=std::max(0,14-since);
    const int reload=std::max(0,int(std::lround(obs.reload*10))-1);
    const double aimError=std::abs(std::remainder(bearing(line)-obs.enemyHeading,360.0));
    return reload<=due+3 && aimError<25.0+18.0*due;
}

double ZcyBot::rangedLead(const Observation& obs, Vec velocity, Vec drift, double prior) const {
    const Vec line = enemyPos - zcyPose.pos;
    const double range = line.norm();
    const Vec axis = line / range, lateral(-axis.y(), axis.x());
    const Vec heading = unit(obs.enemyHeading), ownHeading = unit(zcyPose.angle);
    const double transverse = velocity * lateral;
    const double sign = std::copysign(1.0, std::abs(transverse) > 0.055 ? transverse : heading*lateral);
    const Vec side(lateral.x()*sign, lateral.y()*sign);
    const Vec centre = obs.zone-enemyPos;
    std::array<double,19> features{
        range, velocity*axis, velocity*side, drift*axis, drift*side, heading*axis, heading*side,
        -enemyTurn*sign/TURN_STEP, ownVelocity*axis, ownVelocity*side, ownHeading*axis, ownHeading*side,
        std::min(20,obs.frame-enemyShotFrame)/15.0, centre*axis, centre*side
    };
    int feature = 15;
    for (Vec dir : {axis,Vec(-axis.x(),-axis.y()),side,Vec(-side.x(),-side.y())}) {
        double clearance = 3.0;
        for (double step=0.5; step<3.0; step+=0.5) {
            if (wall(int(std::floor(enemyPos.x()+step*dir.x())),int(std::floor(enemyPos.y()+step*dir.y())))) {
                clearance=step;
                break;
            }
        }
        features[feature++]=clearance;
    }
    std::array<int,15> votes{};
    for (int node : lateralRoots) {
        while (lateralNodes[node].feature>=0) {
            const auto& next=lateralNodes[node];
            node=features[next.feature]<=next.cut ? next.left : next.right;
        }
        const auto& leaf=lateralVotes[lateralNodes[node].left];
        for (size_t i=0; i<votes.size(); ++i) votes[i]+=leaf[i];
    }
    const int priorBin=std::clamp(int(std::lround(sign*prior/0.18))+7,0,14);
    const int best=std::max_element(votes.begin(),votes.end())-votes.begin();
    const double gain=double(votes[best]-std::max(votes[7],votes[priorBin]))/(255.0*std::size(lateralRoots));
    return gain>=0.10 ? sign*(best-7)*0.18 : prior;
}

Action ZcyBot::skirmish(const Observation& obs, Vec velocity) {
    constexpr int horizon=11;
    const Vec line=enemyPos-zcyPose.pos;
    const double range=std::max(0.01,line.norm());
    const Vec axis=line/range, side(-axis.y(),axis.x());
    const int reload=std::max(0,int(std::lround(obs.reload*10))-1);
    const int since=obs.frame-enemyShotFrame, due=std::max(0,14-since);
    const double enemyAngle=std::abs(std::remainder(bearing(zcyPose.pos-enemyPos)-obs.enemyHeading,360.0));
    const double lead=range<3.4 ? 0.8*(velocity*side) : 0.55*(range/1.2)*(velocity*side);
    double offset=reload<4 ? dodgeAim(obs,velocity,side,lead,8) : lead;
    if (reload < 4 && range >= 3.2 && range < 8.0) {
        const int flight = std::clamp(int(std::ceil((range-MUZZLE) /
            (SUBSTEPS*SHELL_STEP-velocity*axis))), 1, 8);
        offset = recallLead(motionSamples[obs.frame % motionSamples.size()], flight, offset);
    }
    if (reload < 4 && range >= 5.0 && range < 8.0) {
        offset = rangedLead(obs,velocity,recentEnemyMotion,offset);
    }
    const Vec target(enemyPos.x()+offset*side.x(),enemyPos.y()+offset*side.y());
    if (range >= 3.0 && followFrame==obs.frame && (zcyPose.pos-followFrom.pos).norm()<0.08 &&
        std::abs(std::remainder(zcyPose.angle-followFrom.angle,360.0))<3.0 &&
        (enemyPos-followEnemy).norm()<0.40) {
        const Pose next=advance(zcyPose,followAction.forward,followAction.turn);
        if (checkFeasible(1,next)) {
            const Vec ray=unit(next.angle);
            const Vec start(next.pos.x()+MUZZLE*ray.x(),next.pos.y()+MUZZLE*ray.y());
            followAction.fire=followAction.fire && reload==0 && onPath(rayPath({start,ray,40},9),target);
            return followAction;
        }
    }
    followFrame=-1;
    std::array<Vec,horizon+1> foe;
    foe[0]=enemyPos;
    for (int k=1;k<=horizon;++k) {
        const double factor=k<=4 ? 1.0 : 0.5;
        const Vec next=foe[k-1]+Vec(velocity.x()*factor,velocity.y()*factor);
        foe[k]=free(next,zcyPose.pos) ? next : foe[k-1];
    }

    double best=-std::numeric_limits<double>::infinity();
    Action selected;
    const int delayed=std::max(reload,std::min(due+2,6));
    // A straight reverse leaves too little room to turn if a pursuer pins us against a wall.
    // Pick the open side while our gun reloads, then turn back in time to fire.
    Vec exitDirection;
    if (range < 5.2 && obs.enemyHp > 10.0) {
        auto runway = [&](const Vec& lane) {
            double length = 0.0;
            for (int step = 1; step <= 12; ++step) {
                const double along = step * TANK_STEP;
                if (!free(zcyPose.pos + Vec(along * lane.x(), along * lane.y()))) break;
                length = along;
            }
            return length;
        };
        const Vec away(-axis.x(), -axis.y());
        if (runway(away) < 1.75) {
            double longest = 1.75;
            for (double angle : {-90.0, 90.0, -52.0, 52.0}) {
                const Vec lane = unit(bearing(away) + angle);
                const double length = runway(lane);
                if (length > longest) {
                    longest = length;
                    exitDirection = lane;
                }
            }
        }
    }
    const bool canWait = loadedSince < 0 || obs.frame-loadedSince < 3;
    const bool recentlyHit = obs.selfHp <= 90 && obs.frame-lastCloseHit <= 50 && obs.enemyHp > 10;
    // Avoid spending an opponent's reload window closing into point-blank range
    // when that opponent is already driving toward us.
    const bool pressuredAtCloseRange = range < 3.4 && velocity * axis < -0.04;
    for (int window=0; window<2; ++window) {
        if (window && (delayed==reload || since<=3 || !canWait)) continue;
        const int fireAt=window ? delayed : reload;
        const bool firstShot = fireAt + (recentlyHit ? 8 : 5) < due && exitDirection.norm() < 0.5;
        for (double wing : {0.0,-47.0,47.0,-76.0,76.0}) {
            for (double drive : {-1.0,1.0,0.0}) {
                // Either continue the manoeuvre, weave while broadside, or reverse
                // when the opponent fires at our previously observed velocity.
                for (int pattern : {0,1,2}) {
                    if (drive==0 && pattern) continue;
                    std::array<Pose,horizon+1> path;
                    path[0]=zcyPose;
                    Action first, second;
                    double value=0;
                    for (int k=1;k<=horizon;++k) {
                        const int t=k-1;
                        double swing=0;
                        if (t<fireAt) swing=std::min(std::abs(wing),18.0*(fireAt-t));
                        if (t>fireAt) swing=std::min(std::abs(wing),18.0*(t-fireAt));
                        const Vec aimAt=t==0 ? target : foe[k];
                        const double aim=bearing(aimAt-path[t].pos);
                        const double turn=turnToward(path[t].angle,aim+std::copysign(swing,wing));
                        const bool reverse=pattern==1 ? (t%2!=0) : pattern==2 && t>=due+1;
                        const double speed=reverse ? -drive : drive;
                        path[k]=advance(path[t],speed,turn);
                        if (k==2) second={speed,turn,fireAt==1};
                        if (due<=6 && enemyAngle<60 && range<=6.5 && k>=due-2 && k<=due+1) {
                            // The opponent leads using the velocity from the preceding frame.
                            const double lateral=std::abs((path[k].pos-path[t].pos)*side);
                            value+=5.8*std::min(1.0,lateral/0.18);
                        }
                        const double gap=(path[k].pos-foe[k]).norm();
                        // Close during the opponent's reload, leaving enough time to open the gap again.
                        const double room = firstShot && !pressuredAtCloseRange
                            ? std::clamp(0.18*(due-t-3),0.0,1.05) : 0.0;
                        const double close=std::max(0.0,3.65+(recentlyHit ? 0.6 : 0.0)-room-gap);
                        value-=2.4*close*close+(firstShot ? 1.2 : 0.48)*std::max(0.0,gap-(4.35-room));
                        if (k<=5) {
                            const double worstGap=(path[k].pos-enemyPos).norm()-0.25*k;
                            value-=3.0*std::max(0.0,3.15-room-worstGap);
                        }
                        const double center=(path[k].pos-obs.zone).norm();
                        value-=0.28*std::max(0.0,center-6.0)+2.0*std::max(0.0,center-obs.zoneRadius+1.0);
                        if (t==fireAt || t==0) {
                            const Vec ray=unit(path[k].angle);
                            const Vec start(path[k].pos.x()+MUZZLE*ray.x(),path[k].pos.y()+MUZZLE*ray.y());
                            const bool aimed=onPath(rayPath({start,ray,40.0},9),aimAt);
                            if (t==fireAt && aimed) value+=5.0-0.38*t;
                            if (t==0) {
                                first={speed,turn,fireAt==0 && aimed};
                                if (first.fire) value += due==0 && enemyAngle<32 && range<4.5 && obs.enemyHp>10
                                    ? 2.0 : (enemyAngle<32 || since<=3 || range<3.3 ? 10.0 : 4.0);
                            }
                        }
                    }
                    if (reload >= 3) {
                        const int travel = std::min(8, reload);
                        value += 10.0 * ((path[travel].pos - zcyPose.pos) * exitDirection);
                    }
                    for (const auto& shell : paths) {
                        double miss=1.0;
                        const auto count=std::min(shell.samples.size(),size_t(horizon*SUBSTEPS));
                        for(size_t j=0;j<count;++j)
                            miss=std::min(miss,(shell.samples[j]-path[1+j/SUBSTEPS].pos).norm());
                        value-=55.0*std::clamp((0.64-miss)/0.29,0.0,1.0);
                    }
                    double risk=0;
                    for (int fire=due;fire<=std::min(due+3,horizon-3);++fire) {
                        const Vec source=foe[fire+1];
                        const Vec distance=path[fire].pos-source;
                        const double d=std::max(0.01,distance.norm());
                        const Vec previous=fire==0 ? ownVelocity : path[fire].pos-path[fire-1].pos;
                        const double ahead=std::clamp(1.08*(d-MUZZLE)/(1.2-previous*(distance/d)),1.0,9.0);
                        const Vec projected(path[fire].pos.x()+ahead*previous.x(),path[fire].pos.y()+ahead*previous.y());
                        const double angle=bearing(projected-source);
                        if (std::abs(std::remainder(angle-obs.enemyHeading,360.0))>TURN_STEP*(fire+1)+9) continue;
                        const Vec ray=unit(angle);
                        const Vec start(source.x()+MUZZLE*ray.x(),source.y()+MUZZLE*ray.y());
                        const Path shell=rayPath({start,ray,40.0},horizon-fire);
                        double miss=1.0;
                        for (int k=0;k<horizon-fire;++k)
                            miss=std::min(miss,frameClearance(shell,k,path[fire+1+k].pos));
                        const double weight=1.0/(1.0+0.40*(fire-due));
                        risk=std::max(risk,weight*std::clamp((0.68-miss)/0.32,0.0,1.0));
                    }
                    value-=31.0*risk;
                    if (value>best) {
                        best=value;
                        selected=first;
                        if (due<=6 && range<6.5) {
                            followFrame=obs.frame+1;
                            followAction=second;
                            followFrom=path[1];
                            followEnemy=foe[1];
                        }
                    }
                }
            }
        }
    }
    if (range > 1.05 && range < 3.4 && pressuredAtCloseRange && reload <= 2 &&
        due <= 4 && enemyAngle < 60.0) {
        // At point-blank range, a reload-ready opponent can hit before a
        // reactive dodge. Select the move against its predicted shot first.
        Action evasive = dodgeReload(obs, selected, reload, due);
        const Pose next = advance(zcyPose, evasive.forward, evasive.turn);
        const Vec ray = unit(next.angle);
        const Vec muzzle = next.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
        evasive.fire = reload == 0 && onPath(rayPath({muzzle, ray, 40.0}, 9), target);
        return evasive;
    }
    return selected;
}

Action ZcyBot::rangedDuel(const Observation& obs, Vec velocity, double preferred) const {
    constexpr int horizon = 13;
    const double range = (enemyPos - zcyPose.pos).norm();
    const int flight = std::clamp(int(std::ceil((range - MUZZLE) / 1.2)), 1, 26);
    Vec target = enemyPos;
    for (int k = 0; k < flight; ++k) {
        const double weight = lateralRuns>=7 && range<8 ? (k==0 ? 1.0 : 0.15) : (k<4 ? 1.0 : 0.65);
        const Vec kinematicGuess = target + Vec(weight*velocity.x(), weight*velocity.y());
        const Vec guess = range >= 5.0 && range < 10.0 && k < int(forecast.size())
            ? forecast[k] : kinematicGuess;
        if (!free(guess, zcyPose.pos)) break;
        target = guess;
    }
    Vec opening;
    const Vec predictedDirection = unit(bearing(target - zcyPose.pos));
    const Vec muzzle = zcyPose.pos + Vec(MUZZLE * predictedDirection.x(), MUZZLE * predictedDirection.y());
    const bool predictedClear = stationaryFrames >= 3
        ? clearShot(zcyPose.pos,predictedDirection,target,flight+3,HIT_RADIUS-0.04)
        : onPath(rayPath({muzzle,predictedDirection,40.0},flight+3),target);
    const bool openingClear = stationaryFrames >= 3
        ? safeEdgeAim(zcyPose.pos,enemyPos,opening)
        : edgeAim(zcyPose.pos,enemyPos,opening);
    if (!predictedClear && openingClear) target = opening;
    const double aim = bearing(target - zcyPose.pos);
    const int reload = std::max(0, int(std::lround(obs.reload * 10)) - 1);
    const bool ready = reload == 0;
    const int enemyReady = std::max(0, 14 - (obs.frame - enemyShotFrame));
    const double inf = std::numeric_limits<double>::infinity();
    constexpr double sightWeight = 4.0;
    constexpr int minStill = 9;
    constexpr double shotRange = 9.0;
    const bool parked = stationaryFrames >= minStill &&
        (lateralRuns<7 || stationaryFrames>=12);
    const int shotStep = std::min(horizon, reload+1);
    auto seesTank = [&](const Vec& pos, const Vec& tank) {
        const Vec dir = unit(bearing(tank-pos));
        const Vec start = pos + Vec(MUZZLE*dir.x(), MUZZLE*dir.y());
        return onPath(rayPath({start,dir,40.0},flight+4),tank);
    };
    if (stationaryFrames>=15 && range>=7.5 && obs.frame-lastRangedHit<34 &&
        (!parked || paths.empty()) &&
        safeEdgeAim(zcyPose.pos,enemyPos,opening)) {
        // An established firing lane survives small aim corrections. Interrupt
        // it for a real incoming shell, then reacquire the same stationary tank.
        const double turn=turnToward(zcyPose.angle,bearing(opening-zcyPose.pos));
        const Vec ray=unit(zcyPose.angle-TURN_STEP*turn);
        const Vec muzzle(zcyPose.pos.x()+MUZZLE*ray.x(),zcyPose.pos.y()+MUZZLE*ray.y());
        return {0,turn,ready && clearShot(zcyPose.pos,ray,enemyPos,flight+2,HIT_RADIUS-0.04)};
    }
    Action best;
    double bestScore = -inf;
    for (double drive : {-1.0, 0.0, 1.0}) {
        for (double offset : {0.0, -50.0, 50.0, -90.0, 90.0}) {
            std::array<Pose,horizon+1> track;
            track[0]=zcyPose;
            double minClearance=1.0, risk=0.0, firstTurn=0;
            for (int k=1; k<=horizon; ++k) {
                const double availableTurn = TURN_STEP * std::max(0, reload-k-(lateralRuns>=7 ? 1 : 0));
                const double steer = turnToward(track[k-1].angle, aim + std::clamp(offset,-availableTurn,availableTurn));
                if (k==1) firstTurn=steer;
                track[k]=advance(track[k-1],drive,steer);
                for (const Path& shell: paths) {
                    const int end=std::min(int(shell.samples.size()), k*SUBSTEPS);
                    for (int j=(k-1)*SUBSTEPS; j<end; ++j) {
                        minClearance=std::min(minClearance,(shell.samples[j]-track[k].pos).norm());
                    }
                }
                // A stopped opponent keeps aiming while it can see us. Keep the barrel
                // and the opponent in sight through a dodge, especially when our reload ends.
                if (parked && (k==3 || k==8 || k==shotStep)) {
                    if (!seesTank(track[k].pos,enemyPos)) risk += sightWeight*(k==shotStep ? 1.5 : 1.0);
                    if (!seesTank(enemyPos,track[k].pos)) risk += 0.55*sightWeight;
                }
                risk += 0.20*std::max(0.0,(track[k].pos-obs.zone).norm()-obs.zoneRadius+1.1);
            }
            if (enemyReady < horizon-2) {
                const Vec source=enemyPos + Vec(velocity.x()*std::min(3,enemyReady),velocity.y()*std::min(3,enemyReady));
                const Vec ray=unit(bearing(track[enemyReady].pos-source));
                double nearest=1.0;
                for (int k=enemyReady+1; k<=horizon; ++k) {
                    const Vec diff=track[k].pos-source;
                    const double start=MUZZLE+1.2*(k-enemyReady-1)+SHELL_STEP, along=diff*ray;
                    nearest=std::min(nearest,std::hypot(diff.cross(ray),along-std::clamp(along,start,start+1.0)));
                }
                risk += 2.0*std::max(0.0,0.65-nearest);
            }
            const Pose& next=track[1];
            const Vec ray=unit(next.angle);
            const Vec start=next.pos+Vec(MUZZLE*ray.x(),MUZZLE*ray.y());
            const bool aimed = stationaryFrames >= 3
                ? clearShot(next.pos,ray,enemyPos,flight+3,HIT_RADIUS-0.04)
                : onPath(rayPath({start,ray,inf},flight+3),target);
            const double nextRange=(enemyPos-track[horizon].pos).norm();
            if (lateralRuns>=7 && range<9) {
                const Vec projected=enemyPos+Vec(4*velocity.x(),4*velocity.y());
                for (int k=1;k<=6;++k) risk+=0.85*std::max(0.0,3.3-(track[k].pos-projected).norm());
            }
            const double guardRange=parked ? std::min(preferred,shotRange) : preferred;
            double score= -risk -1.4*std::max(0.0,guardRange-nextRange)
                          -0.42*std::max(0.0,nextRange-guardRange-1.0);
            score -= 22.0*std::clamp((0.66-minClearance)/0.25,0.0,1.0);
            if (ready && aimed) score += 6.8;
            Vec opening;
            if (!edgeAim(track[8].pos,enemyPos,opening)) score-=3.0;
            if (drive==0) score+=0.03;
            if (score>bestScore) { bestScore=score; best={drive,firstTurn,ready&&aimed}; }
        }
    }
    if (lateralRuns < 7 && stationaryFrames >= 5 && range < 6.5 && range > 2.6) {
        const Vec toward = (enemyPos-zcyPose.pos)/range;
        const Vec across(-toward.y(),toward.x());
        const int last = obs.frame-enemyShotFrame;
        const bool inSight = unit(obs.enemyHeading)*toward < -0.87;
        if (inSight && last<30 && enemyReady<=4)
            best = evadeBeforeShot(obs,toward,across,best);
        Pose next=zcyPose;
        for (int tick=1; tick<=8 && !paths.empty(); ++tick) {
            next=advance(next,best.forward,tick==1 ? best.turn : 0.0);
            if (!checkFeasible(tick,next)) {best=evadeIncoming(obs,best,9);break;}
        }
        next=advance(zcyPose,best.forward,best.turn);
        const Vec dir=unit(next.angle);
        const Vec start(next.pos.x()+MUZZLE*dir.x(),next.pos.y()+MUZZLE*dir.y());
        best.fire=ready && clearShot(next.pos,dir,enemyPos,flight+2,HIT_RADIUS-0.04);
    }
    return best;
}

Action ZcyBot::dodgeReload(const Observation& obs, Action planned, int reload, int enemyReady) const {
    constexpr int horizon = 9;
    const Vec toEnemy = enemyPos - zcyPose.pos;
    const double range = toEnemy.norm();
    const double direct = bearing(toEnemy);
    const double enemyAngle = std::abs(std::remainder(obs.enemyHeading - bearing(zcyPose.pos-enemyPos),360.0));
    const bool facingUs = enemyAngle < TURN_STEP*(enemyReady+1) + 18.0;
    const bool underFire = obs.selfHp<=80 && obs.frame-lastCloseHit <= 45 && obs.enemyHp > 10.0;
    Action choice = planned;
    double best = -std::numeric_limits<double>::infinity();
    // Model discrete movement before the next enemy shot and compare the clearance
    // at the exact frame when the observed shell or the predicted shot can reach us.
    for (double offset : {0.0, -55.0, 55.0, -90.0, 90.0}) {
        for (double speed : {-1.0, 1.0}) {
            for (bool reverse : {false, true}) {
                std::array<Pose, horizon + 1> track;
                track[0] = zcyPose;
                double firstTurn = 0, firstSpeed = speed, cost = 0;
                for (int k = 1; k <= horizon; ++k) {
                    const Vec target = forecast[std::min(k, 4) - 1];
                    const bool prepareShot = k >= reload - 2;
                    const double heading = prepareShot ? bearing(target - track[k-1].pos) : direct + offset;
                    const double steer = turnToward(track[k-1].angle, heading);
                    const double drive = reverse && k > enemyReady ? -speed : speed;
                    track[k] = advance(track[k-1], drive, steer);
                    if (k == 1) { firstTurn = steer; firstSpeed = drive; }
                    if (!checkFeasible(k, track[k])) cost += 11.0;
                    cost += 0.8 * std::max(0.0, (track[k].pos - obs.zone).norm() - obs.zoneRadius + 0.65);
                    const double gap = (track[k].pos-target).norm();
                    if (facingUs && k >= enemyReady-2 && k <= enemyReady+2)
                        cost += 2.8 * std::max(0.0,(underFire ? 3.35 : 2.65)-gap);
                    if (k == std::min(horizon,reload+1)) {
                        const Vec line = target - track[k].pos;
                        cost += 0.035 * std::abs(std::remainder(bearing(line) - track[k].angle, 360.0));
                        cost += 1.6 * std::abs(line.norm() - (underFire ? 2.8 : 2.3));
                    }
                }
                for (int fire : {enemyReady, enemyReady + 1}) {
                    if (fire >= horizon-1) continue;
                    const Vec origin = forecast[std::min(fire,3)];
                    const Vec speedBefore = fire ? track[fire].pos - track[fire-1].pos : ownVelocity;
                    const double lead = 0.37 * range;
                    const Vec aim = track[fire].pos + Vec(lead*speedBefore.x(), lead*speedBefore.y());
                    const double angle = bearing(aim - origin);
                    const double reach = (fire+1) * TURN_STEP;
                    if (std::abs(std::remainder(angle-obs.enemyHeading,360.0)) > reach+6.0) continue;
                    const Vec ray = unit(angle);
                    double miss = 1;
                    for (int k=fire+1; k<=horizon; ++k) {
                        const Vec delta = track[k].pos-origin;
                        const double begin = MUZZLE + (k-1-fire)*1.2 + SHELL_STEP;
                        const double along = delta*ray;
                        miss = std::min(miss, std::hypot(delta.cross(ray), along-std::clamp(along,begin,begin+1.0)));
                    }
                    cost += (fire==enemyReady ? 13.0 : 5.0) * std::clamp((0.62-miss)/0.38,0.0,1.0);
                }
                double value = -cost;
                if (firstSpeed==planned.forward && std::abs(firstTurn-planned.turn)<0.1) value += 0.2;
                if (value > best) { best=value; choice={firstSpeed, firstTurn, false}; }
            }
        }
    }
    return choice;
}

Action ZcyBot::fightClose(const Observation& obs, Vec velocity, Action planned) const {
    const Vec toEnemy = enemyPos - zcyPose.pos;
    const double range = toEnemy.norm();
    const double shellSpeed = SUBSTEPS * SHELL_STEP;
    const int flight = std::clamp(int(std::ceil((range - MUZZLE - 0.2) / shellSpeed)), 1, 6);
    const int since = obs.frame - enemyShotFrame;
    const int reload = std::max(0, int(std::lround(obs.reload * 10)) - 1);
    Vec future = enemyPos;
    for (int k = 1; k <= flight; ++k) {
        const Vec p = future + velocity;
        if (!free(p, zcyPose.pos)) break;
        future = p;
    }
    if (range < 8) future=forecast[std::min(4,flight)-1];
    const double aim = bearing(future - zcyPose.pos);
    const double turn = turnToward(zcyPose.angle, aim);
    const double inf = std::numeric_limits<double>::infinity();
    const int untilEnemy = std::max(0, 14 - since);
    if (range > 1.05 && range < 4.6 && reload >= 3 &&
        (untilEnemy <= std::min(6,reload-1) || (!paths.empty() && since <= 2)))
        return dodgeReload(obs, planned, reload, untilEnemy);
    // Use the time before our next shot to cross the opponent's line of fire.
    // The chassis needs five frames for a right-angle turn back to its firing heading.
    if (range > 5.25 && reload > 5 && untilEnemy <= 2) {
        return evadeBeforeShot(obs, toEnemy / range, Vec(-toEnemy.y()/range, toEnemy.x()/range), planned);
    }
    const Vec enemyRay = unit(obs.enemyHeading);
    const double broadside = std::abs(enemyRay.cross(toEnemy / range));
    // Through the middle of a reload an opponent can already be moving sideways.
    // Carry a loaded shot forward until its chassis lines up for the next shot.
    const bool hold = range > 3.0 && range < 7 && since >= 3 && since <= 11
                      && broadside > 0.34 && (ownVelocity - velocity) * (toEnemy / range) > -0.06;
    const double closing = (ownVelocity - velocity) * (toEnemy / range);
    const bool aboutToReach = range > 2.6 && range < 6.5 &&
                              (range - 2.35) < 13.5 * std::max(0.17, closing);
    const bool canCashShot = range <= 2.95 && (untilEnemy >= 4 || obs.enemyHp <= 10.0);
    const bool saveShot = obs.enemyHp>10.0 && !canCashShot && (hold || aboutToReach);
    // Cross the line at an angle before the enemy next fires. Test both sides
    // because a wall can prevent a diagonal move that looks clear in open space.
    if (range > 3.25 && range < 7.0 && untilEnemy <= 3 && since >= 8 && (saveShot || reload > 2)) {
        const double direct = bearing(toEnemy);
        const Vec across(-toEnemy.y()/range, toEnemy.x()/range);
        Action cross = planned;
        double bestCross = -inf;
        for (double sign : {-1.0, 1.0}) {
            const double goal = direct + sign * 58.0;
            Pose pose = zcyPose;
            const double initial = turnToward(zcyPose.angle, goal);
            double risk = 0;
            for (int k = 1; k <= 4; ++k) {
                pose = advance(pose, 1.0, turnToward(pose.angle, goal));
                if (!checkFeasible(k, pose)) risk += 7.0;
            }
            const Vec travel = pose.pos - zcyPose.pos;
            double value = 1.2 * std::abs(travel * across) + 0.8 * (travel * (toEnemy / range)) - risk;
            value += 0.15 * (ownVelocity * across) * (travel * across);
            if (value > bestCross) { bestCross = value; cross = {1, initial, false}; }
        }
        return cross;
    }
    // Compare short-term motion hypotheses when deciding whether to spend a
    // loaded shot during an approach. All trajectories use engine substeps.
    std::array<Vec, 4> linearForecast;
    Vec projected = enemyPos;
    for (size_t k = 0; k < linearForecast.size(); ++k) {
        const Vec next = projected + velocity;
        if (free(next, zcyPose.pos)) projected = next;
        linearForecast[k] = projected;
    }
    double best = -inf;
    Action chosen = planned;
    for (double speed : {-1.0, 0.0, 1.0}) {
        auto movingAim = [&](const Vec& target) {
            double result = turnToward(zcyPose.angle, bearing(target - zcyPose.pos));
            for (int iteration = 0; iteration < 3; ++iteration) {
                const Pose next = advance(zcyPose, speed, result);
                result = turnToward(zcyPose.angle, bearing(target - next.pos));
            }
            return result;
        };
        const double movingForecastTurn = movingAim(future);
        const double movingDirectTurn = movingAim(enemyPos);
        const double movingLinearTurn = movingAim(linearForecast[std::min(4, flight) - 1]);
        for (double steer : {turn, movingForecastTurn, movingDirectTurn, movingLinearTurn, -1.0, 0.0, 1.0}) {
            Pose pose = advance(zcyPose, speed, steer);
            const Vec ray = unit(pose.angle);
            const Vec muzzle = pose.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
            const Path shot = rayPath({muzzle, ray, inf}, 5);
            double miss = 1.5, stationaryMiss = 1.5, linearMiss = 1.5;
            for (int i=0;i<5;++i) {
                const int step=std::min(i,3);
                miss = std::min(miss, frameClearance(shot,i,forecast[step]));
                stationaryMiss = std::min(stationaryMiss, frameClearance(shot,i,enemyPos));
                linearMiss = std::min(linearMiss, frameClearance(shot,i,linearForecast[step]));
            }
            const double presentMiss = std::abs((enemyPos - muzzle).cross(ray));
            const bool turningOntoTarget = range < 2.65 && presentMiss > 0.23
                && std::abs(std::remainder(bearing(enemyPos - pose.pos) - pose.angle, 360.0)) > 13.0;
            const bool hit = miss < (turningOntoTarget ? 0.24 : HIT_RADIUS);
            const int consistentHits = int(miss < 0.30) + int(stationaryMiss < 0.30) + int(linearMiss < 0.30);
            const bool fire = reload == 0 && hit && (!saveShot || consistentHits >= 2);
            const double error = std::abs(std::remainder(bearing(future - pose.pos) - pose.angle, 360.0));
            double value = (fire ? 6.0 : 0.0) - 1.4 * miss - 0.035 * error;
            // A close pass is valuable while our gun can score a hit. Leave room
            // for lateral movement by the time the other tank can shoot back.
            const bool firstShot = untilEnemy > reload + 3 || obs.enemyHp <= 10.0;
            const bool underFire = obs.selfHp<=80 && obs.frame-lastCloseHit <= 45 && obs.enemyHp > 10.0;
            const double preferred = firstShot ? 1.95 : (underFire ? 3.2 : 2.55);
            for (int k = 1; k <= 5; ++k) {
                if (!checkFeasible(k, pose)) value -= 9.0;
                const Vec target = forecast[std::min(k, 4) - 1];
                const double gap = (target - pose.pos).norm();
                if (k == 4) value -= 2.8 * std::abs(gap - preferred);
                if (range < 2.7 && reload <= 5) {
                    const double angleError = std::abs(std::remainder(bearing(target - pose.pos) - pose.angle, 360.0));
                    if (k <= reload + 1) value -= 0.025 * angleError;
                    value -= (firstShot ? 1.4 : 3.1) * std::max(0.0, (firstShot ? 1.5 : 2.2) - gap);
                }
                value -= 0.35 * std::max(0.0, (pose.pos - obs.zone).norm() - obs.zoneRadius + 0.6);
                pose = advance(pose, speed, turnToward(pose.angle, bearing(target - pose.pos)));
            }
            if (steer == turn) value += 0.09;
            if (value > best) {
                best = value;
                chosen = {speed, steer, fire};
            }
        }
    }
    if (range > 3.0 && !paths.empty()) {
        Pose pose = zcyPose;
        for (int k = 1; k <= 5; ++k) {
            pose = advance(pose, chosen.forward, k == 1 ? chosen.turn : 0.0);
            if (checkFeasible(k, pose)) continue;
            const Action dodge = evadeIncoming(obs, chosen, 7);
            const Pose next = advance(zcyPose, dodge.forward, dodge.turn);
            const Vec ray = unit(next.angle);
            const Vec muzzle = next.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
            const bool linedUp = onPath(rayPath({muzzle, ray, inf}, flight + 1), future);
            return {dodge.forward, dodge.turn, reload == 0 && !saveShot && linedUp};
        }
    }
    return chosen;
}

Action ZcyBot::closeOnEvader(const Observation& obs, Vec velocity, Action planned) const {
    const Vec line = enemyPos - zcyPose.pos;
    const double range = line.norm();
    const int enemyReady = std::max(0, 14 - (obs.frame - enemyShotFrame));
    const int ourReady = std::max(0, int(std::lround(obs.reload * 10)) - 1);
    const double facing = std::abs(std::remainder(bearing(zcyPose.pos - enemyPos) - obs.enemyHeading, 360.0));
    // Count the turns the other hull needs before it can cover our current position.
    const int turnDelay = std::max(0, int(std::ceil((facing - 8.0) / TURN_STEP)) - 1);
    const int dangerIn = std::max(enemyReady, turnDelay);
    // Budget the time to turn broadside and regain separation before their next shot.
    const int turnOut = int(std::ceil(90.0 / TURN_STEP));
    const int leave = int(std::ceil(std::max(0.0, 4.0 - range) / TANK_STEP)) + turnOut;
    if (obs.enemyHp > 10.0 && (dangerIn <= leave + 1 || ourReady + leave > dangerIn))
        return planned;

    const int arrival = std::clamp(int(std::ceil((range - MUZZLE - HIT_RADIUS) / 1.2)), 1, 8);
    Vec target = enemyPos;
    for (int k = 0; k < arrival; ++k) {
        const Vec projected = target + velocity;
        if (!free(projected, zcyPose.pos)) break;
        target = projected;
    }
    if (range < 10.0 && arrival <= 4 && stationaryFrames < 4) target = forecast[arrival - 1];
    const double turn = turnToward(zcyPose.angle, bearing(target - zcyPose.pos));
    // Arrive with the hull aimed. Braking just before contact preserves a shot on a reversing target.
    const double drive = std::clamp((range - 1.35) / TANK_STEP, -1.0, 1.0);
    Action move{drive, turn, false};
    const Pose next = advance(zcyPose, drive, turn);
    if ((next.pos - obs.zone).norm() > obs.zoneRadius - 0.25 ||
        (range > 2.0 && (next.pos - enemyPos).norm() > range + 0.02)) return planned;
    Pose route = next;
    for (int tick = 1; tick <= 7 && !paths.empty(); ++tick) {
        if (!checkFeasible(tick, route, 0.035)) {
            move = evadeIncoming(obs, move, 8);
            break;
        }
        route = advance(route, drive, 0);
    }
    const Pose shotPose = advance(zcyPose, move.forward, move.turn);
    const Vec ray = unit(shotPose.angle);
    const Vec muzzle = shotPose.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
    const Path shot = rayPath({muzzle, ray, 20}, arrival + 2);
    move.fire = ourReady == 0 && onPath(shot, target);
    if (!move.fire && ourReady == 0 && stationaryFrames >= 3) move.fire = onPath(shot, enemyPos);
    return move;
}

bool ZcyBot::separateShots(const Observation& obs, Vec velocity, Action& action) const {
    const Vec line = enemyPos - zcyPose.pos;
    const double gap = line.norm();
    const int since = obs.frame - enemyShotFrame;
    if (centerShots < 2 || since > 24 || gap < 1.1 || gap > 6.5 ||
        obs.frame - lastClearLine > 1 || obs.selfHp >= 99.9 ||
        obs.selfHp > obs.enemyHp + 1.0 || (action.fire && obs.enemyHp <= 10.0)) return false;

    const int due = std::max(0,14-since);
    const int flight = std::clamp(int(std::ceil((gap-MUZZLE-HIT_RADIUS)/1.2)),1,5);
    const bool incomingWindow = since < flight;
    const bool firingWindow = !incomingWindow && (due >= 6 || since >= 21);
    if (firingWindow) {
        if (obs.reload > 0.45) return false;
        const Vec target = forecast[std::min(4,flight)-1];
        const double turn = turnToward(zcyPose.angle,bearing(target-zcyPose.pos));
        Action attack{gap > 2.6 ? 1.0 : -1.0,turn,false};
        const Pose next = advance(zcyPose,attack.forward,attack.turn);
        if (!checkFeasible(1,next,0.035) || (next.pos-obs.zone).norm() > obs.zoneRadius-0.08)
            return false;
        const Vec ray = unit(next.angle);
        attack.fire = obs.reload<=0.1 && clearShot(next.pos,ray,target,flight+2,HIT_RADIUS-0.03);
        action = closeShot(obs,attack,velocity);
        return true;
    }

    constexpr int horizon = 10;
    const Vec axis = line / gap;
    const Vec side(-axis.y(),axis.x());
    double best = -std::numeric_limits<double>::infinity();
    Action selected = action;
    // Turn across the observed firing line before it is fired. During the
    // other tank's reload the hull can turn back to take its own shot.
    for (double wing : {-115.0,-85.0,-55.0,55.0,85.0,115.0}) {
        for (double drive : {-1.0,1.0}) {
            std::array<Pose,horizon+1> track;
            track[0]=zcyPose;
            double cost=0.0, firstTurn=0.0;
            for (int k=1;k<=horizon;++k) {
                const Pose& old = track[k-1];
                const double target = bearing(enemyPos-old.pos) + wing + (drive<0 ? 180.0 : 0.0);
                const double turn = turnToward(old.angle,target);
                track[k] = advance(old,drive,turn);
                if (k==1) firstTurn=turn;
                if (!checkFeasible(k,track[k],0.045)) cost+=28.0;
                const double range = (track[k].pos-enemyPos).norm();
                cost += 1.2*std::max(0.0,2.95-range) + 0.45*std::max(0.0,range-4.4);
                cost += 8.0*std::max(0.0,(track[k].pos-obs.zone).norm()-obs.zoneRadius+0.20);
            }
            if (!incomingWindow) {
                for (int fire=due;fire<=std::min(horizon-2,due+2);++fire) {
                    const Vec source = enemyPos + Vec(velocity.x()*std::min(3,fire+1),
                                                      velocity.y()*std::min(3,fire+1));
                    const Vec shotLine = track[fire].pos-source;
                    const Vec ray = unit(bearing(shotLine));
                    const double wallDistance=wallContact(source,ray,14.0);
                    double clearance=1.0;
                    for (int k=fire+1;k<=horizon;++k) {
                        const double begin=MUZZLE+1.2*(k-fire-1), end=std::min(begin+1.2,wallDistance);
                        if (end<begin) break;
                        const Vec delta=track[k].pos-source;
                        const double along=std::clamp(delta*ray,begin,end);
                        clearance=std::min(clearance,(delta-Vec(along*ray.x(),along*ray.y())).norm());
                    }
                    cost += (fire==due ? 36.0 : 13.0)*std::clamp((0.63-clearance)/0.32,0.0,1.0);
                }
            }
            const double travel=(track[3].pos-zcyPose.pos)*side;
            const double score=-cost+1.9*std::abs(travel)+0.8*travel*(ownVelocity*side)
                               -0.06*std::abs(firstTurn-action.turn);
            if (score>best) { best=score; selected={drive,firstTurn,false}; }
        }
    }
    const Pose next=advance(zcyPose,selected.forward,selected.turn);
    const Vec ray=unit(next.angle);
    const Vec expected=forecast[std::min(4,flight)-1];
    selected.fire=obs.reload<=0.1 && clearShot(next.pos,ray,expected,flight+2,HIT_RADIUS-0.04);
    action=selected;
    return true;
}

bool ZcyBot::closeCombatActive() const {
    // The entrypoint resolves player identity before the first action.
    return matchType == MatchType::Ladder;
}

Action ZcyBot::decide(const Observation& obs) {
    if (!obs.enemyAlive) return {};
    Action move = selectAction(obs);
    const double gap=(obs.enemy-obs.self.pos).norm();
    if (enemyShotFrame==obs.frame && gap<4.25) {
        const int interval=obs.frame-closeRelease;
        if (interval>=14 && interval<=20) regularCloseShots=std::min(5,regularCloseShots+1);
        else if (interval>24) regularCloseShots=0;
        closeRelease=obs.frame;
    }
    const double zoneMargin = obs.zoneRadius - (zcyPose.pos - obs.zone).norm();
    const double returnMargin = urgentZoneRoute ? 2.8 : 1.8;
    urgentZoneRoute = closeCombatActive() && obs.frame >= 400 && (headingForZone || zoneMargin < 0.0)
        && (zoneMargin < 0.38 || (obs.zoneRadius >= 5.0 && zoneMargin < returnMargin));
    if (urgentZoneRoute) {
        pressingTrade = false;
        return followZoneRoute(obs, move);
    }
    move = aimAtReversal(obs,move);
    const auto& motion = motionSamples[obs.frame % motionSamples.size()];
    const bool releaseDuel = closeCombatActive() && gap >= 1.15 && gap <= 7.0 &&
        motion.enemyReady <= (gap < 3.0 ? 5 : 3) && obs.frame - lastClearLine <= 2;
    if (gap>0.8 && gap<4.35 && lastClearLine==obs.frame) {
        const double angularRadius=std::asin(HIT_RADIUS/gap)/DEG;
        const double error=std::abs(std::remainder(bearing(enemyPos-zcyPose.pos)-zcyPose.angle,360.0));
        // Accumulate lost opportunities only while a close target is visible.
        // Switch when our normal dodges are costing ready shots during a losing exchange.
        if (obs.reload<=0.3 && error>TURN_STEP+angularRadius)
            missedTurnFrames=std::min(15,missedTurnFrames+1);
        if (obs.reload>=1.49) missedTurnFrames=std::max(0,missedTurnFrames-1);
        const bool losingExchange=obs.enemyHp-obs.selfHp>=9.0;
        if (losingExchange && obs.frame-closeRelease<70 &&
            (missedTurnFrames>=3 || (shotsSinceHit>=2 && obs.enemyHp-obs.selfHp>=19.0)))
            closeDuelUntil=obs.frame+70;
        // Recover the next firing angle during reload, including while ahead.
        // Waiting for lost HP here gives away the initiative we just earned.
        if ((closeCombatActive() && obs.reload>0.1) || obs.frame<=closeDuelUntil)
            move=faceDuringReload(obs,move);
        if (regularCloseShots>=1 && obs.selfHp<=obs.enemyHp+0.1 && obs.selfHp<=90.0)
            move=crossBetweenShots(obs,move);
    } else if (gap>6.0) {
        missedTurnFrames=0;
    }
    move=enterShotRange(obs,interceptApproach(obs,findFiringLane(obs,move)));
    const Action closeAim = takeContactShot(obs,useObservedAim(obs,anticipateReaction(obs,move)));
    move=readDuelPattern(obs,closeAim);
    if (!closeCombatActive()) move = useReloadAdvantage(obs, move);
    if (!closeCombatActive()) move = evadePredictedRelease(obs, move);
    move = aimFromShotHistory(obs, planOpeningExchange(obs, move));
    move = avoidLosingContact(obs, move);
    move = escapeVisibleShells(obs, finishContactShot(obs, move));
    pressingTrade = closeCombatActive() && sustainWinningContact(obs, move);
    const Action contactAction = move;
    const int ready = std::max(1, int(std::lround(obs.reload * 10)));
    if (closeCombatActive() && !pressingTrade && motion.enemyReady <= ready + 3)
        move = leaveLosingExchange(obs, move);
    if (closeCombatActive() && !releaseDuel) move = evadePredictedRelease(obs, move);
    move = escapeVisibleShells(obs, move);
    if (closeCombatActive() && !pressingTrade && !releaseDuel) {
        move = recoverCloseAim(obs, move);
        move = useReloadAdvantage(obs, move);
    }
    if (matchType != MatchType::Practice) move = finishCloseAim(obs, move, closeAim);
    // A different turn also changes the muzzle, collision and first impact.
    // Keep a winning exchange only for the action that was actually checked.
    if (pressingTrade && (std::abs(move.forward - contactAction.forward) > 1e-6 ||
        std::abs(move.turn - contactAction.turn) > 1e-6 || move.fire != contactAction.fire) &&
        !sustainWinningContact(obs, move, false)) {
        if (hasVisibleEscape(obs, contactAction)) move = contactAction;
        else {
            pressingTrade = false;
            if (!releaseDuel) move = evadePredictedRelease(obs, move);
            move = escapeVisibleShells(obs, move);
        }
    }
    if (releaseDuel) {
        if (!pressingTrade) return evadeRelease(obs, move);
        if (gap < 4.25 && ready > std::max(1, motion.enemyReady)) {
            Action escape = evadeRelease(obs, move, true);
            if ((escape.forward != move.forward || escape.turn != move.turn) &&
                sustainWinningContact(obs, escape, false)) return escape;
        }
    }
    if (closeCombatActive() && !pressingTrade) move = closeBeforeFiring(obs, move);
    return move;
}

Action ZcyBot::recoverCloseAim(const Observation& obs, Action move) const {
    const auto& motion = motionSamples[obs.frame % motionSamples.size()];
    const int ready = std::max(1, int(std::lround(10 * obs.reload)));
    if (move.fire || motion.range < 0.9 || motion.range > 3.25 || ready > 4 ||
        motion.enemyReady <= ready + 2 || lastClearLine != obs.frame) return move;

    const int flight = std::clamp(int(std::ceil((motion.range - MUZZLE - HIT_RADIUS) /
        (SUBSTEPS * SHELL_STEP - TANK_STEP))), 1, int(forecast.size()));
    auto turnRemaining = [&](Pose pose) {
        const Vec toImpact = forecast[flight - 1] - pose.pos;
        const double hitAngle = std::asin(std::min(1.0, HIT_RADIUS / std::max(0.01, toImpact.norm()))) / DEG;
        const double error = std::abs(std::remainder(bearing(toImpact) - pose.angle, 360.0));
        return std::max(0.0, error - hitAngle);
    };
    const Pose original = advance(zcyPose, move.forward, move.turn);
    const double originalTurn = turnRemaining(original);
    if (originalTurn <= (ready - 1) * TURN_STEP) return move;

    // The enemy is still reloading. Use that time to recover the shot after
    // later movement planners have had a chance to change the hull angle.
    const Action candidate = faceDuringReload(obs, move);
    const Pose next = advance(zcyPose, candidate.forward, candidate.turn);
    const double zoneLimit = std::max(obs.zoneRadius - 0.1, (original.pos - obs.zone).norm());
    if (turnRemaining(next) >= originalTurn - 1.0 || (next.pos - obs.zone).norm() > zoneLimit ||
        !checkFeasible(1, next, 0.02) || !hasVisibleEscape(obs, candidate)) return move;
    return candidate;
}

Action ZcyBot::leaveLosingExchange(const Observation& obs, Action baseline) const {
    const auto& motion = motionSamples[obs.frame % motionSamples.size()];
    if (motion.range > 4.25 || lastClearLine != obs.frame) return baseline;
    const int ready = std::max(1, int(std::lround(obs.reload * 10)));
    const int due = std::max(1, motion.enemyReady);
    const int ourHits = int(std::ceil(obs.enemyHp / 10.0)), theirHits = int(std::ceil(obs.selfHp / 10.0));
    // Competitive contact was already checked shot by shot. Nominal reload
    // arithmetic cannot excuse exposure after that check rejected the trade.
    if (!closeCombatActive() && ready + (ourHits - 1) * 15 < due + (theirHits - 1) * 15)
        return baseline;

    const Pose shooter{enemyPos, obs.enemyHeading};
    const double direct = bearing(enemyPos - zcyPose.pos);
    constexpr int maxHorizon = 20;
    const int horizon = std::min(maxHorizon, due + 5);
    const double initialRadius = (zcyPose.pos - obs.zone).norm();
    // Keep a shot if it fits the same movement. A dead-end firing position
    // concedes the next hit even if we land the first one.
    auto evaluate = [&](double drive, double wing, Action first) {
        double worst = std::numeric_limits<double>::infinity();
        bool hit = true;
        for (bool chase : {true, false}) {
            std::array<Pose, maxHorizon + 1> own, enemy;
            std::array<Action, maxHorizon + 1> actions;
            own[0] = zcyPose;
            enemy[0] = shooter;
            double minClearance = 2.0, nextDistance = motion.range, launchHit = 0;
            for (int k = 1; k <= horizon; ++k) {
                const Pose& self = own[k - 1];
                const Pose& foe = enemy[k - 1];
                const Action step = k == 1 ? first :
                    Action{drive, turnToward(self.angle, bearing(foe.pos - self.pos) + wing), false};
                const Action reply = chase ? Action{1.0, turnToward(foe.angle, bearing(self.pos - foe.pos)), false} :
                    Action{motion.enemyDrive, k <= 2 ? motion.enemySteer : 0, false};
                const auto [next, other] = advanceBoth(self, step, foe, reply);
                const int shrink = std::clamp(obs.frame + k, 400, 750) - std::clamp(obs.frame, 400, 750);
                const double radius = obs.zoneRadius - shrink * 17.0 / 350.0;
                if (!checkFeasible(k, next, 0.01) ||
                    (next.pos - obs.zone).norm() > std::max(initialRadius, radius) + 0.01)
                    return std::pair<double, bool>{-1000, false};
                own[k] = next;
                enemy[k] = other;
                actions[k] = step;
                if (k == 1 && ready == 1) {
                    launchHit = clearShot(next.pos, unit(next.angle), other.pos, 1, HIT_RADIUS - 0.02) ||
                        clearShot(next.pos, unit(next.angle), forecast[1], 2, HIT_RADIUS - 0.055);
                }
                if (k == due) nextDistance = (next.pos - other.pos).norm();
            }
            // A retreat or crossing can dodge the first segment yet move
            // back into that shell one or two frames after the release.
            for (int release = due; release <= due + 2; ++release) {
                const Pose& self = own[release - 1];
                const Pose& foe = enemy[release - 1];
                const Vec velocity = release == 1 ? ownVelocity : self.pos - own[release - 2].pos;
                for (Vec target : {self.pos, self.pos + velocity}) {
                    const auto [exposed, gun] = advanceBoth(self, actions[release], foe,
                        {chase ? 1.0 : motion.enemyDrive, turnToward(foe.angle,
                            bearing(target - enemy[release].pos)), false});
                    const Vec ray = unit(gun.angle);
                    const Vec muzzle = gun.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
                    const Path shell = rayPath({muzzle, ray, 40.0}, 4);
                    double clearance = frameClearance(shell, 0, exposed.pos);
                    for (int offset = 1; offset < 4; ++offset)
                        clearance = std::min(clearance, frameClearance(shell, offset, own[release + offset].pos));
                    minClearance = std::min(minClearance, clearance + 0.07 * (release - due));
                }
            }
            hit &= launchHit > 0;
            const double score = 4.0 * std::min(0.8, minClearance) +
                std::min(3.6, nextDistance) + 1.2 * launchHit;
            worst = std::min(worst, score);
        }
        return std::pair<double, bool>{worst, hit};
    };
    const bool certainKill = ourHits == 1 && ready == 1 && coversContactShot(zcyPose, baseline, shooter);
    if (certainKill) return {baseline.forward, baseline.turn, true};
    Action best = baseline;
    double value = evaluate(baseline.forward, 0, baseline).first + 0.03;
    for (double drive : {-1.0, 1.0}) for (double wing : {0.0, -55.0, 55.0, -95.0, 95.0}) {
        // On a loaded frame, try shooting while reversing before turning broadside.
        const Action step{drive, turnToward(zcyPose.angle, direct + (ready == 1 ? 0.0 : wing)), false};
        const auto [score, hit] = evaluate(drive, wing, step);
        if (score > value) {
            best = {drive, step.turn, hit};
            value = score;
        }
    }
    return best;
}

// Replay actual movement, legal gun turns and shell arrivals through a contact
// exchange. Every credited hit needs a trajectory and its own reload cycle.
bool ZcyBot::sustainWinningContact(const Observation& obs, Action& move, bool select) const {
    constexpr int reloadTicks = 15;
    constexpr double oneTick = MUZZLE + SUBSTEPS * SHELL_STEP + HIT_RADIUS;
    const auto& motion = motionSamples[obs.frame % motionSamples.size()];
    const int ownLives = int(std::ceil(obs.selfHp / 10.0));
    const int foeLives = int(std::ceil(obs.enemyHp / 10.0));
    if (lastClearLine != obs.frame || motion.range > oneTick + 10 * TANK_STEP) return false;

    const int ready = std::max(1, int(std::lround(obs.reload * 10)));
    const int enemyReady = std::max(1, motion.enemyReady);
    const int horizon = std::max(ready, enemyReady) + std::max(ownLives, foeLives) * reloadTicks + 4;
    std::vector<Path> outbound;
    for (const Shell& shell : obs.outgoing) outbound.push_back(rayPath(shell, horizon, false));

    struct Contact {
        bool safe = false, wins = false, freeShot = false, firesNow = false;
        double value = 0;
    };
    enum class Response { Observed, Withdraw, Chase, OrbitLeft, OrbitRight };
    auto assess = [&](Action first, Response response) {
        std::vector<Pose> self(horizon + 1), foe(horizon + 1);
        std::vector<Action> steps(horizon + 1);
        self[0] = zcyPose;
        foe[0] = {enemyPos, obs.enemyHeading};
        double room = 0.0, approach = 0.0;
        int limit = horizon;
        for (int tick = 1; tick <= horizon; ++tick) {
            Action step = tick == 1 ? first : Action{1.0,
                turnToward(self[tick - 1].angle, bearing(foe[tick - 1].pos - self[tick - 1].pos)), false};
            const double towardUs = bearing(self[tick - 1].pos - foe[tick - 1].pos);
            const Action reply = response == Response::Observed ?
                Action{motion.enemyDrive, tick <= 2 ? motion.enemySteer : 0.0, false} :
                response == Response::Withdraw ? Action{-1.0, turnToward(foe[tick - 1].angle, towardUs), false} :
                response == Response::Chase ? Action{1.0, turnToward(foe[tick - 1].angle, towardUs), false} :
                Action{1.0, turnToward(foe[tick - 1].angle,
                    towardUs + (response == Response::OrbitLeft ? 90.0 : -90.0)), false};
            if (tick > 1) {
                const Pose target = advanceOnMap(foe[tick - 1], reply.forward, reply.turn);
                const Pose origin = advanceOnMap(self[tick - 1], step.forward, step.turn);
                step.turn = turnToward(self[tick - 1].angle, bearing(target.pos - origin.pos));
            }
            const auto [next, other] = advanceBoth(self[tick - 1], step, foe[tick - 1], reply);
            const int shrink = std::clamp(obs.frame + tick, 400, 750) - std::clamp(obs.frame, 400, 750);
            const double radius = std::max(3.0, obs.zoneRadius - shrink * 17.0 / 350.0);
            if ((next.pos - obs.zone).norm() > std::max(radius, (self[tick - 1].pos - obs.zone).norm()) + 0.001) {
                if (tick == 1) return Contact{};
                limit = tick - 1;
                break;
            }
            const double gap = (next.pos - other.pos).norm();
            if (tick == 1) approach = (next.pos - self[0].pos) * ((foe[0].pos - self[0].pos) / motion.range);
            if (tick <= 12) room += std::clamp(oneTick - gap, -1.0, 1.0) / 12.0;
            self[tick] = next;
            foe[tick] = other;
            steps[tick] = step;
        }
        std::vector<int> incoming(horizon + 1), outgoing(horizon + 1);
        auto record = [&](const std::vector<Path>& shells, const std::vector<Pose>& tanks,
                          std::vector<int>& impacts) {
            for (const Path& shell : shells) for (int tick = 1; tick <= limit; ++tick) {
                if (frameClearance(shell, tick - 1, tanks[tick].pos) <= HIT_RADIUS) {
                    ++impacts[tick];
                    break;
                }
            }
        };
        record(paths, self, incoming);
        record(outbound, foe, outgoing);
        auto arrival = [&](Pose gun, const std::vector<Pose>& targets, int tick, double margin) {
            const Vec ray = unit(gun.angle);
            const Vec muzzle = gun.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
            const Path shell = rayPath({muzzle, ray, 40.0}, 4);
            for (int offset = 0; offset < 4 && tick + offset <= limit; ++offset)
                if (frameClearance(shell, offset, targets[tick + offset].pos) <= HIT_RADIUS - margin)
                    return tick + offset;
            return horizon + 1;
        };
        int nextOwn = ready, nextEnemy = enemyReady;
        int ownRemaining = ownLives, foeRemaining = foeLives;
        int firstHit = horizon + 1, firstThreat = horizon + 1;
        bool fire = false, wins = false;
        for (int tick = 1; tick <= limit; ++tick) {
            if (tick >= nextOwn && (tick != 1 || select || first.fire)) {
                const bool contact = coversContactShot(self[tick - 1], steps[tick], foe[tick - 1]);
                const int hit = arrival(self[tick], foe, tick, 0.035);
                // Only the opening round may rely on a short flight forecast.
                // Sustained exchange damage requires coverage of legal moves.
                if (hit <= horizon && (contact || (nextOwn == ready && hit <= ready + 3))) {
                    ++outgoing[hit];
                    nextOwn = tick + reloadTicks;
                    fire |= tick == 1;
                }
            }
            if (tick >= nextEnemy) {
                int hit = arrival(foe[tick], self, tick, -0.015);
                // A loaded opponent may turn toward us on this release tick.
                // Account for the corresponding movement and hull collision.
                const Vec velocity = self[tick].pos - self[tick - 1].pos;
                const double flight = std::clamp(((self[tick].pos - foe[tick].pos).norm() - MUZZLE) / 1.2, 0.0, 3.0);
                for (double lead : {0.0, flight}) {
                    const Vec target = self[tick].pos + Vec(lead * velocity.x(), lead * velocity.y());
                    const Action reply{response == Response::Observed ? motion.enemyDrive :
                        response == Response::Withdraw ? -1.0 : 1.0,
                        turnToward(foe[tick - 1].angle, bearing(target - foe[tick - 1].pos)), false};
                    const auto exposed = advanceBoth(self[tick - 1], steps[tick], foe[tick - 1], reply);
                    const Vec ray = unit(exposed.second.angle);
                    const Vec muzzle = exposed.second.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
                    const Path shell = rayPath({muzzle, ray, 40.0}, 4);
                    for (int offset = 0; offset < 4 && tick + offset <= limit; ++offset) {
                        const Vec targetPos = offset == 0 ? exposed.first.pos : self[tick + offset].pos;
                        if (frameClearance(shell, offset, targetPos) <= HIT_RADIUS + 0.015) {
                            hit = std::min(hit, tick + offset);
                            break;
                        }
                    }
                }
                if (hit <= horizon) {
                    ++incoming[hit];
                    nextEnemy = tick + reloadTicks;
                }
            }
            if (outgoing[tick]) firstHit = std::min(firstHit, tick);
            if (incoming[tick]) firstThreat = std::min(firstThreat, tick);
            ownRemaining -= incoming[tick];
            foeRemaining -= outgoing[tick];
            if (ownRemaining <= 0 || foeRemaining <= 0) {
                wins = foeRemaining <= 0 && ownRemaining > 0;
                break;
            }
        }
        const bool freeShot = ownRemaining > 0 && firstHit <= std::min(limit, ready + 6) &&
            firstHit < firstThreat;
        const double value = room - 0.3 * (firstHit - ready) + 2.0 * approach +
            0.4 * (ownRemaining - foeRemaining);
        return Contact{true, wins, freeShot, fire, value};
    };

    const double direct = bearing(enemyPos - zcyPose.pos);
    const double intercept = bearing(forecast[0] - zcyPose.pos);
    double best = -std::numeric_limits<double>::infinity();
    const Action original = move;
    const std::array<double, 4> drives{original.forward, select ? 1.0 : original.forward,
        select ? 0.0 : original.forward, select ? -1.0 : original.forward};
    const std::array<double, 3> turns{original.turn, select ? turnToward(zcyPose.angle, direct) : original.turn,
        select ? turnToward(zcyPose.angle, intercept) : original.turn};
    for (auto d = drives.begin(); d != drives.end(); ++d) {
        if (std::find(drives.begin(), d, *d) != d) continue;
        for (auto t = turns.begin(); t != turns.end(); ++t) {
            if (std::find(turns.begin(), t, *t) != t) continue;
            const double drive = *d, turn = *t;
            const Action candidate{drive, turn, !select && original.fire};
            const Contact observed = assess(candidate, Response::Observed);
            if (!observed.wins && !observed.freeShot) continue;
            const Contact retreat = assess(candidate, Response::Withdraw);
            const Contact chase = assess(candidate, Response::Chase);
            const Contact orbitLeft = assess(candidate, Response::OrbitLeft);
            const Contact orbitRight = assess(candidate, Response::OrbitRight);
            if (!chase.safe || !retreat.safe || !orbitLeft.safe || !orbitRight.safe) continue;
            const bool sustain = observed.wins && chase.wins && retreat.wins &&
                orbitLeft.wins && orbitRight.wins;
            // A validated first hit creates a one-shell lead at parity and
            // closes a one-shell deficit before the opponent can reply.
            const bool takeInitiative = observed.freeShot && chase.freeShot && retreat.freeShot &&
                orbitLeft.freeShot && orbitRight.freeShot &&
                (observed.wins || ownLives + 1 >= foeLives);
            if (!sustain && !takeInitiative) continue;
            const bool fire = observed.firesNow && retreat.firesNow && chase.firesNow &&
                orbitLeft.firesNow && orbitRight.firesNow;
            // One action is sent for all responses. A withheld round cannot
            // contribute damage to a branch that assumed we fired it now.
            if (!fire && (observed.firesNow || retreat.firesNow || chase.firesNow ||
                orbitLeft.firesNow || orbitRight.firesNow)) continue;
            if (!select && original.fire != fire) continue;
            if (ready == 1 && !fire && original.fire && coversContactShot(zcyPose, original, {enemyPos, obs.enemyHeading}))
                continue;
            const double value = observed.value + 0.4 * chase.value + 0.25 * retreat.value +
                (retreat.wins ? 0.5 : 0.0) + (fire ? 2.0 : 0.0);
            if (value > best) {
                best = value;
                move = {drive, turn, fire};
            }
        }
    }
    return std::isfinite(best);
}

Action ZcyBot::avoidLosingContact(const Observation& obs, Action move) const {
    constexpr int reloadTicks = 15;
    constexpr double hullContact = 2.0 * TANK_RADIUS;
    constexpr double contactRange = hullContact + 2.0 * TANK_STEP;
    constexpr double immediateReach = MUZZLE + SUBSTEPS * SHELL_STEP + HIT_RADIUS;
    const auto& motion = motionSamples[obs.frame % motionSamples.size()];
    const double gap = motion.range;
    const int ready = std::max(1, int(std::lround(obs.reload * 10.0)));
    if (lastClearLine != obs.frame || headingForZone) return move;
    if (!closeCombatActive()) {
        if (ready < 2 || gap > immediateReach + TANK_STEP || enemyShotFrame < 0 ||
            motion.headingForward > -0.45 || (gap > contactRange && motion.enemyDrive < 0.5)) return move;
    } else {
        const double ourApproach = ownVelocity * ((enemyPos - zcyPose.pos) / std::max(0.01, gap));
        const bool closing = motion.radial < -0.07 && gap + 6 * (motion.radial - ourApproach) <= immediateReach;
        if (gap > immediateReach + 6 * TANK_STEP || (gap > immediateReach && !closing)) return move;
        if (gap > contactRange && !closing && motion.headingForward > -0.45) return move;
    }

    const int enemyReady = std::max(1, motion.enemyReady);
    const int ourFinish = ready + reloadTicks * (int(std::ceil(obs.enemyHp / 10.0)) - 1);
    const int theirFinish = enemyReady + reloadTicks * (int(std::ceil(obs.selfHp / 10.0)) - 1);
    if (!closeCombatActive() && ourFinish <= theirFinish) return move;

    const Pose foe{enemyPos, obs.enemyHeading};
    const int horizon = !closeCombatActive() ? std::clamp(ready, 3, 6) :
        std::clamp(std::max(ready, enemyReady), 5, 8);
    const double startingRadius = (zcyPose.pos - obs.zone).norm();
    auto safe = [&](int tick, const Pose& pose) {
        const int shrink = std::clamp(obs.frame + tick, 400, 750) - std::clamp(obs.frame, 400, 750);
        const double radius = std::max(3.0, obs.zoneRadius - shrink * 17.0 / 350.0);
        return checkFeasible(tick, pose, 0.02) &&
               (pose.pos - obs.zone).norm() <= std::max(radius, startingRadius) + 0.01;
    };
    struct Route {
        double exposure = 0;
        double shot = 0;
        bool safe = true;
    };
    // The engine cancels both displacements when the swept hulls collide.
    // Test a continuing chase even when the other tank just appeared stopped.
    auto assess = [&](Action first, double wing) {
        Route route;
        for (bool chase : {true, false}) {
            Pose self = zcyPose, enemy = foe;
            double exposure = 0.0, shot = 0.0;
            for (int tick = 1; tick <= horizon; ++tick) {
                const double bearingToFoe = bearing(enemy.pos - self.pos);
                const double spare = TURN_STEP * std::max(0, ready - tick);
                const double aim = bearingToFoe + std::clamp(wing, -spare, spare);
                const Action step = tick == 1 ? first :
                    Action{first.forward, turnToward(self.angle, aim), false};
                const double enemyTurn = chase ? turnToward(enemy.angle, bearing(self.pos - enemy.pos)) :
                    motion.enemySteer;
                const auto [next, other] = advanceBoth(self, step, enemy,
                    {chase ? 1.0 : motion.enemyDrive, enemyTurn, false});
                if (!safe(tick, next)) return Route{0, 0, false};

                const double range = (other.pos - next.pos).norm();
                const bool exposed = clearShot(other.pos, unit(other.angle), next.pos, 1, HIT_RADIUS);
                const double contact = std::clamp((contactRange - range) / (contactRange - hullContact), 0.0, 1.0);
                // Before either tank fires again, leave room to cross its next
                // shot. Once loaded, keeping a point-blank shot matters most.
                const double contactCost = exposed ? contact : 0.25 * contact;
                const bool canFire = tick >= enemyReady;
                exposure += contactCost + (canFire && exposed ? 1.0 : 0.0);

                if (tick == std::min(ready, horizon)) {
                    const double roomToTurn = TURN_STEP * std::max(0, ready - tick);
                    const double turn = std::clamp(std::remainder(bearing(other.pos - next.pos) - next.angle, 360.0),
                                                   -roomToTurn, roomToTurn);
                    const Vec ray = unit(next.angle + turn);
                    if (clearShot(next.pos, ray, other.pos, 1, HIT_RADIUS - 0.035)) shot = 1.0;
                    else if (clearShot(next.pos, ray, other.pos, 2, HIT_RADIUS - 0.07)) shot = 0.55;
                }
                self = next;
                enemy = other;
            }
            const double weight = chase ? 0.7 : 0.3;
            route.exposure += weight * exposure / horizon;
            route.shot += weight * shot;
        }
        return route;
    };
    const Route original = assess(move, 0.0);
    if (original.safe && original.exposure < 0.3 && (!closeCombatActive() || original.shot >= 0.7))
        return move;
    Action selected = move;
    double best = original.safe ? original.shot - 1.6 * original.exposure + 0.08 : -10.0;
    const double direct = bearing(enemyPos - zcyPose.pos);
    for (double wing : {0.0, -45.0, 45.0, -90.0, 90.0}) {
        const double turn = turnToward(zcyPose.angle, direct + wing);
        for (double drive : {-1.0, 1.0, 0.0}) {
            const Action action{drive, turn, false};
            const Route route = assess(action, wing);
            if (!route.safe || (original.safe && route.exposure >= original.exposure &&
                (!closeCombatActive() || route.shot <= original.shot))) continue;
            const double value = route.shot - 1.6 * route.exposure;
            if (value > best) {
                if (move.fire && ready == 1 && route.shot < original.shot) continue;
                best = value;
                selected = action;
                selected.fire = ready == 1 && route.shot >= 0.7;
            }
        }
    }
    return selected;
}

Action ZcyBot::closeBeforeFiring(const Observation& obs, Action move) const {
    const Vec line = enemyPos - zcyPose.pos;
    const double gap = line.norm();
    const int ready = std::max(1, int(std::lround(10 * obs.reload)));
    const int loadedFor = loadedSince < 0 ? 0 : obs.frame - loadedSince;
    if (gap < 2.45 || gap > 4.25 || ready > 4 || loadedFor > 3 ||
        lastClearLine != obs.frame) return move;
    const auto& sample = motionSamples[obs.frame % motionSamples.size()];
    constexpr int horizon = 7;
    const int lastImpact = std::min(horizon, sample.enemyReady - 1);
    const int latestShot = std::min(ready + 3 - loadedFor, lastImpact);
    if (latestShot < std::max(2, ready)) return move;
    if (ready == 1 && move.fire && coversContactShot(zcyPose, move, {enemyPos, obs.enemyHeading})) return move;
    const Vec axis = line / gap;
    const Vec side(-axis.y(), axis.x());
    const double openingRadius = (zcyPose.pos - obs.zone).norm();
    const Pose enemy{enemyPos, obs.enemyHeading};
    struct Position { Pose self, foe; };
    using Routes = std::array<Position, 3>;
    const Routes initial{{{zcyPose, enemy}, {zcyPose, enemy}, {zcyPose, enemy}}};
    const std::array<double, 3> drives{sample.enemyDrive, 0.0, -sample.enemyDrive};
    constexpr std::array<double, 3> weights{0.50, 0.20, 0.30};
    auto enemyAction = [&](size_t route, int tick) {
        return Action{drives[route], tick <= 2 ? sample.enemySteer : 0.0, false};
    };
    auto advanceRoutes = [&](Routes& routes, Action action, int tick) {
        for (size_t i = 0; i < routes.size(); ++i) {
            const auto [self, foe] = advanceBoth(routes[i].self, action, routes[i].foe, enemyAction(i, tick));
            routes[i] = {self, foe};
        }
    };
    // Test the launch position before the target sees the shell, then let it
    // keep moving, stop, or reverse during flight. A first-frame hit wins the
    // exchange without giving the target time to respond to the shell.
    auto shotQuality = [&](const Routes& routes, int release) {
        double coverage = 0.0;
        for (size_t i = 0; i < routes.size(); ++i) {
            const auto& [self, start] = routes[i];
            const Vec ray = unit(self.angle);
            const Vec muzzle = self.pos + Vec(ray.x() * MUZZLE, ray.y() * MUZZLE);
            const Path shell = rayPath({muzzle, ray, 40.0}, lastImpact - release + 1);
            const auto hitAt = [&](int flight, Vec target) {
                const double margin = HIT_RADIUS - frameClearance(shell, flight, target);
                return std::clamp(margin / 0.13, 0.0, 1.0) / (1.0 + 0.22 * flight);
            };
            const double immediate = hitAt(0, start.pos);
            double hit = immediate;
            if (immediate < 1.0 && shell.length > SUBSTEPS * SHELL_STEP) {
                // A stopped release can be followed by moving in either direction.
                const double continuing = i == 1 ? sample.enemyDrive : drives[i];
                hit = 0.0;
                for (double drive : {continuing, 0.0, -continuing}) {
                    Pose target = start;
                    double response = immediate;
                    for (int flight = 1; release + flight <= lastImpact; ++flight) {
                        target = advance(target, drive, flight == 1 ? sample.enemySteer : 0.0, self.pos);
                        response = std::max(response, hitAt(flight, target.pos));
                    }
                    hit += response / 3.0;
                }
            }
            coverage += weights[i] * hit;
        }
        return coverage;
    };

    auto steer = [&](const Routes& routes, int tick, double drive, double offset) {
        const auto& [self, foe] = routes.front();
        const Action reply = enemyAction(0, tick);
        const Vec target = advanceOnMap(foe, reply.forward, reply.turn).pos +
            Vec(side.x() * offset, side.y() * offset);
        const double turn = turnToward(self.angle, bearing(target - self.pos));
        const Pose origin = advanceOnMap(self, drive, turn);
        return Action{drive, turnToward(self.angle, bearing(target - origin.pos)), false};
    };

    double best = 0.0;
    Action selected = move;
    auto evaluate = [&](double offset, bool original) {
        Routes routes = initial;
        Action first;
        for (int tick = 1; tick <= latestShot; ++tick) {
            const Action approach = original && tick == 1 ? move :
                steer(routes, tick, original ? move.forward : 1.0, offset);
            advanceRoutes(routes, approach, tick);
            const int shrink = std::clamp(obs.frame + tick, 400, 750) - std::clamp(obs.frame, 400, 750);
            const double radius = std::max(3.0, obs.zoneRadius - shrink * 17.0 / 350.0);
            if (std::any_of(routes.begin(), routes.end(), [&](const Position& route) {
                return !checkFeasible(tick, route.self, 0.025) ||
                    (route.self.pos - obs.zone).norm() > std::max(openingRadius, radius - 0.08);
            })) break;
            if (tick == 1) {
                first = approach;
                if (!hasVisibleEscape(obs, first)) break;
            }
            if (tick < ready || (tick == 1 && (!original || !move.fire))) continue;
            if (!original && (routes.front().foe.pos - routes.front().self.pos).norm() >
                std::min(2.65, gap - 0.32)) continue;
            const double value = shotQuality(routes, tick) - 0.08 * (tick - ready);
            if (value > best) {
                best = value;
                if (!original) selected = first;
            }
            // The baseline has already fired and would be reloading on later ticks.
            if (original && tick == 1) break;
        }
    };
    evaluate(0.0, true);
    best = std::max(0.57, best + 0.17);
    for (double offset : {-0.33, 0.0, 0.33}) evaluate(offset, false);
    return selected;
}

bool ZcyBot::hasVisibleEscape(const Observation& obs, Action first) const {
    if (paths.empty()) return true;
    constexpr int horizon = 4;
    auto withinReach = [&](Vec position, int first) {
        for (int k = first; k <= horizon; ++k) {
            const double limit = HIT_RADIUS + 0.025 + (k - first + 1) * TANK_STEP;
            for (const auto& path : paths)
                if (frameClearance(path, k - 1, position) <= limit) return true;
        }
        return false;
    };
    if (!withinReach(zcyPose.pos, 1)) return true;
    const auto& motion = motionSamples[obs.frame % motionSamples.size()];
    const Pose opponent{enemyPos, obs.enemyHeading};
    // Each root action gets its own search budget. A failed branch must not
    // consume the budget for a later action that can still escape.
    int remaining = 600;
    auto canEscape = [&](auto&& again, Pose self, Pose foe, int tick, double drive, double turn) -> bool {
        if (remaining <= 0) return false;
        --remaining;
        auto [next, other] = advanceBoth(self, {drive, turn, false}, foe,
            {motion.enemyDrive, tick <= 2 ? motion.enemySteer : 0.0, false});
        if (!checkFeasible(tick, next, 0.015)) return false;
        const int shrink = std::clamp(obs.frame + tick, 400, 750) - std::clamp(obs.frame, 400, 750);
        const double radius = obs.zoneRadius - shrink * 17.0 / 350.0;
        if ((next.pos - obs.zone).norm() > std::max(radius, (self.pos - obs.zone).norm()) + 0.025) return false;
        if (tick == horizon || !withinReach(next.pos, tick + 1)) return true;
        const double direction = drive < 0.0 ? -1.0 : 1.0;
        for (double nextDrive : {direction, -direction, 0.0}) {
            for (double nextTurn : {0.0, -1.0, 1.0})
                if (again(again, next, other, tick + 1, nextDrive, nextTurn)) return true;
        }
        return false;
    };
    return canEscape(canEscape, zcyPose, opponent, 1, first.forward, first.turn);
}

Action ZcyBot::escapeVisibleShells(const Observation& obs, Action move) const {
    if (hasVisibleEscape(obs, move)) return move;

    Action selected = move;
    double best = -std::numeric_limits<double>::infinity();
    const Vec line = enemyPos - zcyPose.pos;
    const double range = line.norm();
    const int flight = std::clamp(int(std::ceil((range - MUZZLE - 0.15) / 1.2)), 1, 4);
    auto consider = [&](double drive, double turn) {
        if (!hasVisibleEscape(obs, {drive, turn, false})) return;
        const Pose next = advance(zcyPose, drive, turn);
        const Vec ray = unit(next.angle);
        const bool aimed = range < 10.0 && (clearShot(next.pos, ray, enemyPos, 1, HIT_RADIUS - 0.04) ||
            clearShot(next.pos, ray, forecast[flight - 1], flight, HIT_RADIUS - 0.04));
        // Changing throttle moves the muzzle. Test the shot from the new pose.
        const bool fire = obs.reload <= 0.1 && (aimed ||
            coversContactShot(zcyPose, {drive, turn, false}, {enemyPos, obs.enemyHeading}));
        const double merit = (fire ? 2.0 : 0.0) - 0.32 * std::abs(turn - move.turn) -
            0.12 * std::abs(drive - move.forward) - 0.004 * std::abs(std::remainder(
                bearing(enemyPos - next.pos) - next.angle, 360.0));
        if (merit > best) {
            best = merit;
            selected = {drive, turn, fire};
        }
    };
    const double aim = turnToward(zcyPose.angle, bearing(line));
    for (double drive : {move.forward, -1.0, 0.0, 1.0}) {
        for (double turn : {move.turn, aim, 0.0, -1.0, 1.0})
            consider(drive, turn);
    }
    // Full throttle can put the hull outside the zone or into a second ray.
    // The engine also accepts a shorter step and an intermediate hull angle.
    if (!std::isfinite(best) && closeCombatActive() && range < 5.0) {
        for (double drive : {-1.0, -0.5, 0.0, 0.5, 1.0})
            for (double turn : {-0.5, 0.5})
                consider(drive, turn);
        for (double drive : {-0.5, 0.5})
            for (double turn : {aim, -1.0, 0.0, 1.0})
                consider(drive, turn);
    }
    return selected;
}

bool ZcyBot::coversContactShot(const Pose& self, Action move, const Pose& foe) const {
    // Forward, reverse and partial throttle all end inside this rectangle.
    // Its axis projections include sliding along a wall on either coordinate.
    const Vec forward = unit(foe.angle);
    const Vec side(-forward.y(), forward.x());
    const double across = TANK_STEP * std::sin(TURN_STEP * DEG);
    std::array<Vec, 12> corners;
    int count = 0;
    for (double along : {-TANK_STEP, TANK_STEP}) {
        for (double lateral : {-across, across}) {
            const Vec end(forward.x() * along + side.x() * lateral,
                          forward.y() * along + side.y() * lateral);
            corners[count++] = foe.pos + end;
            corners[count++] = foe.pos + Vec(end.x(), 0);
            corners[count++] = foe.pos + Vec(0, end.y());
        }
    }
    auto covers = [&](const Pose& hull) {
        const Vec ray = unit(hull.angle);
        const Vec muzzle = hull.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
        const Path shell = rayPath({muzzle, ray, 40.0}, 1);
        // Distance to the wall-clipped segment is convex. If every corner is
        // inside the hit radius, every possible intermediate position is too.
        for (const Vec& target : corners) {
            if (frameClearance(shell, 0, target) > HIT_RADIUS - 0.01) return false;
        }
        return true;
    };
    // The wall-constrained move and the cancelled move are both possible.
    const Pose hull = closeCombatActive() ? advanceOnMap(self, move.forward, move.turn) :
        advance(self, move.forward, move.turn, foe.pos);
    if (!covers(hull)) return false;
    const double near = 2 * TANK_RADIUS + TANK_STEP;
    const bool canCollide = closeCombatActive() ?
        distanceToSegmentSquared(self.pos, hull.pos, foe.pos) <= near * near : (foe.pos - hull.pos).norm() <= near;
    return !canCollide || covers({self.pos, hull.angle});
}

Action ZcyBot::finishContactShot(const Observation& obs, Action move) const {
    const Vec line = enemyPos - zcyPose.pos;
    const double reach = MUZZLE + SUBSTEPS * SHELL_STEP + HIT_RADIUS;
    if (obs.reload > 0.1 || line.norm() > reach + TANK_STEP) return move;
    const Pose foe{enemyPos, obs.enemyHeading};
    const Pose planned = advance(zcyPose, move.forward, move.turn);
    if (coversContactShot(zcyPose, move, foe)) return {move.forward, move.turn, true};

    const bool enemyLoaded = obs.frame - enemyShotFrame >= 14;
    const bool exposed = (planned.pos - enemyPos).norm() <= reach + TANK_STEP;
    const double zoneLimit = std::max(obs.zoneRadius, (planned.pos - obs.zone).norm());
    const double turn = turnToward(zcyPose.angle, bearing(line));
    for (double drive : {move.forward, 1.0, 0.0, -1.0}) {
        const Pose hull = advance(zcyPose, drive, turn);
        if ((hull.pos - obs.zone).norm() > zoneLimit + 1e-6 ||
            !checkFeasible(1, hull, 0.02) || !coversContactShot(zcyPose, {drive, turn, false}, foe)) continue;
        if (enemyLoaded && !exposed && obs.enemyHp > 10.0) continue;
        if (!paths.empty() && !checkFeasible(2, advance(hull, drive, 0), 0.02)) continue;
        return {drive, turn, true};
    }
    return move;
}

// Resolve the final hull movement and gun direction together. Earlier shot
// planners can suggest an angle, but only this final action reaches the engine.
Action ZcyBot::finishCloseAim(const Observation& obs, Action move, Action earlier) const {
    const auto& motion = motionSamples[obs.frame % motionSamples.size()];
    const bool confirmedDuel = closeCombatActive();
    if (obs.reload > 0.1 || motion.range < 0.01 ||
        motion.range > (confirmedDuel ? 4.45 : 3.45)) return move;
    const int horizon = confirmedDuel ? std::clamp(int(std::ceil(
        (motion.range + TANK_STEP - MUZZLE) / (SUBSTEPS * SHELL_STEP - TANK_STEP))), 2, 4) : 2;
    // Keep legacy shot selection for explicitly identified practice matches.
    if (!confirmedDuel && !move.fire) return move;
    const Pose opponent{enemyPos, obs.enemyHeading};
    if (confirmedDuel && coversContactShot(zcyPose, move, opponent) &&
        checkFeasible(1, advance(zcyPose, move.forward, move.turn), 0.02))
        return {move.forward, move.turn, true};

    // Release-frame movement happens before the opponent can see our shell.
    // It can still anticipate when we are loaded. Learn that first change
    // from comparable frames in this game, including frames where we held fire.
    constexpr std::array<double, 3> drives{-1.0, 0.0, 1.0};
    std::array<double, drives.size()> releaseDrive{};
    const auto driveIndex = [](double drive) { return drive < -0.20 ? 0 : drive > 0.20 ? 2 : 1; };
    const int activeDrive = driveIndex(motion.enemyDrive);
    const bool movingAcross = confirmedDuel && activeDrive != 1 && motion.lateralSpeed >= 0.075;
    for (int i = 0; i < int(drives.size()); ++i)
        releaseDrive[i] = 0.75 + 2.0 * std::exp(-2.0 * std::abs(drives[i] - motion.enemyDrive));
    if (movingAcross) {
        for (const MotionSample& old : motionSamples) {
            if (old.frame < 0 || old.frame + 1 > obs.frame ||
                std::abs(old.range - motion.range) > 1.1 ||
                driveIndex(old.enemyDrive) != activeDrive || old.ourReady > 4) continue;
            const auto& next = motionSamples[(old.frame + 1) % motionSamples.size()];
            if (next.frame != old.frame + 1) continue;
            const double reflection = old.mirror * motion.mirror;
            const double difference = std::abs(old.range - motion.range) +
                4.0 * std::abs(old.lateralSpeed - motion.lateralSpeed) +
                4.0 * std::abs(old.radial - motion.radial) +
                std::abs(old.headingForward - motion.headingForward) +
                0.7 * std::abs(old.headingSide - motion.headingSide) +
                0.7 * std::abs(old.enemySteer * reflection - motion.enemySteer) +
                0.12 * std::abs(old.driveRun - motion.driveRun);
            if (difference > 2.6) continue;
            const double similarity = 1.0 + difference;
            const double phase = old.ourReady <= 1 ? 1.0 : 0.35;
            releaseDrive[driveIndex(next.enemyDrive)] += phase / (similarity * similarity);
        }
    }
    const double normalizer = releaseDrive[0] + releaseDrive[1] + releaseDrive[2];
    for (double& value : releaseDrive) value /= normalizer;

    struct Release {
        const MotionSample* shot = nullptr;
        double error = 2.1;
    };
    std::array<Release, 5> releases;
    if (confirmedDuel) {
        // The first response can anticipate our reload. Learn it from confirmed
        // releases in this match, including the move before a shell is visible.
        for (const auto& shot : motionSamples) {
            if (!shot.fired || shot.frame + horizon > obs.frame ||
                std::abs(shot.range - motion.range) > 1.25) continue;
            const auto& first = motionSamples[(shot.frame + 1) % motionSamples.size()];
            const auto& second = motionSamples[(shot.frame + 2) % motionSamples.size()];
            const auto& last = motionSamples[(shot.frame + horizon) % motionSamples.size()];
            if (first.frame != shot.frame + 1 || second.frame != shot.frame + 2 ||
                last.frame != shot.frame + horizon) continue;
            const double reflection = shot.mirror * motion.mirror;
            const double error = 0.5 * std::abs(shot.range - motion.range) +
                4.0 * std::abs(shot.lateralSpeed - motion.lateralSpeed) +
                4.0 * std::abs(shot.radial - motion.radial) +
                std::abs(shot.headingForward - motion.headingForward) +
                0.7 * std::abs(shot.headingSide - motion.headingSide) +
                0.4 * std::abs(shot.enemySteer * reflection - motion.enemySteer) +
                0.06 * std::abs(shot.enemyReady - motion.enemyReady);
            auto worst = std::max_element(releases.begin(), releases.end(), [](const Release& a, const Release& b) {
                return a.error < b.error;
            });
            if (error < worst->error) *worst = {&shot, error};
        }
    }
    struct Shot {
        double coverage = 0.0, margin = 0.0, predicted = 0.0, risk = 0.0;
    };
    const bool enemyCanReply = motion.enemyReady <= horizon;
    auto shellFrom = [&](Pose pose) {
        const Vec ray = unit(pose.angle);
        const Vec muzzle = pose.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
        return rayPath({muzzle, ray, horizon * 1.2}, horizon);
    };
    auto quality = [&](Action action) {
        Shot result;
        double releaseWeight = 0.0;
        // The opponent chooses its first move before seeing this shot. On the
        // next tick it may reverse or turn in response to the visible shell.
        for (double drive : drives) for (double turn : {-1.0, 0.0, 1.0}) {
            const double weight = movingAcross ? releaseDrive[driveIndex(drive)] *
                (0.35 + std::exp(-0.9 * std::abs(turn - motion.enemySteer))) : confirmedDuel ? 0.30 + std::exp(
                -2.0 * std::abs(drive - motion.enemyDrive) - 0.6 * std::abs(turn - motion.enemySteer)) : 1.0;
            releaseWeight += weight;
            const auto [self, foe] = advanceBoth(zcyPose, action, opponent, {drive, turn, false});
            const Vec ray = unit(self.angle);
            const Vec muzzle = self.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
            const Path shell = rayPath({muzzle, ray, horizon * 1.2}, horizon);
            const double immediateMiss = frameClearance(shell, 0, foe.pos);
            if (immediateMiss <= HIT_RADIUS - 0.015) {
                result.coverage += weight;
                result.margin += weight * std::clamp((HIT_RADIUS - immediateMiss) / HIT_RADIUS, 0.0, 1.0);
                continue;
            }
            int catches = 0;
            double worstMiss = 0.0, responseHits = 0.0, responseWeight = 0.0;
            for (double nextDrive : {-1.0, 0.0, 1.0}) for (double nextTurn : {-1.0, 0.0, 1.0}) {
                const auto next = advanceBoth(self, {action.forward, 0.0, false},
                    foe, {nextDrive, nextTurn, false});
                const double miss = std::min(immediateMiss, frameClearance(shell, 1, next.second.pos));
                if (miss <= HIT_RADIUS - 0.015) ++catches;
                // At three to four cells the shell is still travelling after
                // the first evasive response. Include sustained movement,
                // braking and a second reversal up to its actual arrival.
                const int continuations = confirmedDuel && horizon > 2 ? 3 : 1;
                for (int route = 0; route < continuations; ++route) {
                    Pose me = next.first, other = next.second;
                    double closest = miss;
                    for (int tick = 2; tick < horizon; ++tick) {
                        const double throttle = route == 1 ? -nextDrive : route == 2 ? 0.0 : nextDrive;
                        const auto step = advanceBoth(me, {action.forward, 0.0, false}, other,
                            {throttle, route == 2 ? 0.0 : nextTurn, false});
                        me = step.first;
                        other = step.second;
                        closest = std::min(closest, frameClearance(shell, tick, other.pos));
                    }
                    const double replyWeight = 0.35 + std::exp(-1.2 * std::abs(nextDrive - drive) -
                        0.4 * std::abs(nextTurn - turn));
                    responseWeight += replyWeight;
                    responseHits += replyWeight * (closest <= HIT_RADIUS - 0.015 ? 1.0 : 0.0);
                    worstMiss = std::max(worstMiss, closest);
                }
            }
            // After seeing the shell an opponent can choose its best escape.
            // A shot covering every response is worth more than an average
            // over responses that include knowingly driving into the shell.
            result.coverage += confirmedDuel ? weight * responseHits / responseWeight :
                (catches == 9 ? 0.88 : 0.35 * catches / 9.0);
            result.margin += weight * std::clamp((HIT_RADIUS - worstMiss) / HIT_RADIUS, -1.0, 1.0);
        }
        result.coverage /= releaseWeight;
        result.margin /= releaseWeight;

        const auto [self, foe] = advanceBoth(zcyPose, action, opponent,
            {motion.enemyDrive, motion.enemySteer, false});
        const Path shell = shellFrom(self);
        auto centered = [](double miss) {
            return std::clamp((HIT_RADIUS - miss) / 0.12, 0.0, 1.0);
        };
        double modelMiss = std::numeric_limits<double>::infinity();
        for (int tick = 0; tick < horizon; ++tick)
            modelMiss = std::min(modelMiss, frameClearance(shell, tick, forecast[tick]));

        const double shellStep = SUBSTEPS * SHELL_STEP;
        const double releaseMiss = frameClearance(shell, 0, foe.pos);
        if (confirmedDuel && horizon >= 3 && shell.length > shellStep && releaseMiss > HIT_RADIUS) {
            // Once the first move has happened the opponent can see this ray.
            // Give the model the shot that this candidate actually sends.
            const Vec step(shellStep * shell.direction.x(), shellStep * shell.direction.y());
            const Shell launched{shell.start + step, shell.direction, shell.length - shellStep};
            const auto features = motionFeatures(self, foe, self.pos - zcyPose.pos, foe.pos - opponent.pos,
                std::remainder(foe.angle - opponent.angle, 360.0), std::max(0, motion.enemyReady - 1),
                0, &launched, 1);
            if (features[12] < 20.0) {
                std::array<float, 21> inputs;
                std::copy(features.begin(), features.end(), inputs.begin());
                const auto response = ladderForest().predict(inputs);
                const Vec axis = unit(foe.angle);
                const double sign = axis.cross(self.pos - foe.pos) >= 0 ? 1.0 : -1.0;
                modelMiss = releaseMiss;
                for (int tick = 1; tick < horizon; ++tick) {
                    const double forward = response[2 * (tick - 1)], side = response[2 * (tick - 1) + 1] * sign;
                    const Vec target = foe.pos + Vec(axis.x() * forward - axis.y() * side,
                        axis.y() * forward + axis.x() * side);
                    modelMiss = std::min(modelMiss, frameClearance(shell, tick, target));
                }
            }
        }

        // Use the opponent's actual throttle and steer, then test a reversal
        // after release and a turn back into its own firing angle.
        double motionHit = 0.0, motionWeight = 0.0;
        const int pathsToTry = confirmedDuel ? (horizon > 2 && reactionCount >= 6 ? 4 : 3) : 1;
        for (int track = 0; track < pathsToTry; ++track) {
            const double releaseSteer = track == 2 ? turnToward(opponent.angle, bearing(zcyPose.pos - opponent.pos))
                : motion.enemySteer;
            auto [me, target] = advanceBoth(zcyPose, action, opponent, {motion.enemyDrive, releaseSteer, false});
            const Path trajectory = shellFrom(me);
            double miss = frameClearance(trajectory, 0, target.pos);
            double weight = track == 3 ? 0.0 : (track == 2 && !enemyCanReply ? 0.55 : 1.0);
            double drive = motion.enemyDrive, steer = releaseSteer;
            for (int tick = 1; tick < horizon; ++tick) {
                if (track == 1) drive = -motion.enemyDrive;
                if (track == 2) steer = turnToward(target.angle, bearing(me.pos - target.pos));
                if (track == 3) {
                    // Query reactions using the actual visible shell of this
                    // candidate, including the movement still open to the target.
                    const double travel = tick * SUBSTEPS * SHELL_STEP;
                    if (travel >= trajectory.length || miss <= HIT_RADIUS - 0.015) break;
                    const Vec ray = trajectory.direction;
                    const Vec source = trajectory.start + Vec(travel * ray.x(), travel * ray.y());
                    auto state = describeShell(target, source, ray, drive, -steer);
                    if (state.time <= 0.0 || std::abs(state.offset) > 1.35) break;
                    state.enemyReady = std::max(0, motion.enemyReady - tick);
                    const auto match = similarShellReactions(state).front();
                    if (match.sample) {
                        weight = std::max(weight, 1.5 / (1.0 + 0.3 * match.distance));
                        drive = match.sample->nextDrive;
                        steer = -match.sample->nextTurn * state.mirror;
                    }
                }
                const auto [next, other] = advanceBoth(me, {action.forward, 0.0, false}, target,
                    {drive, steer, false});
                miss = std::min(miss, frameClearance(trajectory, tick, other.pos));
                me = next;
                target = other;
            }
            motionHit += weight * centered(miss);
            motionWeight += weight;
        }
        result.predicted = 0.5 * (motionHit / motionWeight + centered(modelMiss));

        double rememberedHits = 0.0, rememberedWeight = 0.0;
        for (const auto& example : releases) {
            if (!example.shot) continue;
            const auto& old = *example.shot;
            const double reflection = old.mirror * motion.mirror;
            const auto& first = motionSamples[(old.frame + 1) % motionSamples.size()];
            const auto shot = advanceBoth(zcyPose, action, opponent,
                {first.enemyDrive, first.enemySteer * reflection, false});
            const Vec shotRay = unit(shot.first.angle);
            const Vec shotMuzzle = shot.first.pos + Vec(MUZZLE * shotRay.x(), MUZZLE * shotRay.y());
            const Path trajectory = rayPath({shotMuzzle, shotRay, horizon * 1.2}, horizon);
            const Vec axis = (enemyPos - zcyPose.pos) / motion.range;
            const double along = shotRay * axis;
            if (along < 0.5) continue;
            const double aim = (shot.first.pos - zcyPose.pos) * motion.side +
                ((enemyPos - shot.first.pos) * axis) * (shotRay * motion.side) / along;
            const double weight = 1.0 / ((0.6 + example.error) *
                (1.0 + 1.4 * std::abs(old.aimOffset * reflection - aim)));
            Pose replaySelf = shot.first, replayFoe = shot.second;
            double hit = frameClearance(trajectory, 0, replayFoe.pos) <= HIT_RADIUS - 0.015 ? 1.0 : 0.0;
            for (int tick = 1; tick < horizon && hit == 0.0; ++tick) {
                const auto& response = motionSamples[(old.frame + tick + 1) % motionSamples.size()];
                const auto next = advanceBoth(replaySelf, {action.forward, 0.0, false}, replayFoe,
                    {response.enemyDrive, response.enemySteer * reflection, false});
                replaySelf = next.first;
                replayFoe = next.second;
                if (frameClearance(trajectory, tick, replayFoe.pos) <= HIT_RADIUS - 0.015)
                    hit = 1.0 - 0.12 * tick;
            }
            rememberedHits += weight * hit;
            rememberedWeight += weight;
        }
        // Keep a broad legal-move prior. A few remembered responses adjust the
        // release distribution without making one old reversal deterministic.
        result.coverage = (3.0 * result.coverage + rememberedHits) / (3.0 + rememberedWeight);
        if (confirmedDuel) {
            const double modelWeight = movingAcross ? 0.17 : 0.28;
            result.coverage = (1.0 - modelWeight) * result.coverage + modelWeight * result.predicted;
        }

        if (motion.enemyReady <= 2) {
            // Changing the gun angle also changes our movement. Preserve the
            // release-time dodge unless the new shot actually ends the game.
            const Pose following = advance(self, action.forward, 0.0, foe.pos);
            const double flight = std::clamp((motion.range - MUZZLE) / 1.2, 1.0, 2.0);
            for (double lead : {0.0, flight}) {
                const Vec target = zcyPose.pos + Vec(lead * ownVelocity.x(), lead * ownVelocity.y());
                const auto [me, gun] = advanceBoth(zcyPose, action, opponent, {motion.enemyDrive,
                    turnToward(opponent.angle, bearing(target - foe.pos)), false});
                const Vec enemyRay = unit(gun.angle);
                const Vec enemyMuzzle = gun.pos + Vec(MUZZLE * enemyRay.x(), MUZZLE * enemyRay.y());
                const Path incoming = rayPath({enemyMuzzle, enemyRay, 4.0}, 2);
                const double miss = std::min(frameClearance(incoming, 0, me.pos),
                    frameClearance(incoming, 1, following.pos));
                result.risk = std::max(result.risk, std::clamp((0.50 - miss) / 0.12, 0.0, 1.0));
            }
        }
        return result;
    };
    const Pose original = advance(zcyPose, move.forward, move.turn);
    const bool originalSafe = checkFeasible(1, original, 0.02);
    const double zoneLimit = std::max(obs.zoneRadius - 0.05, (zcyPose.pos - obs.zone).norm());
    const Shot baseline = quality(move);
    Action selected = move;
    Shot selectedShot = baseline;
    double best = baseline.coverage + 0.08 * baseline.margin - 0.65 * baseline.risk;
    const bool originalEscapes = hasVisibleEscape(obs, move);

    auto consider = [&](Action candidate) {
        if (!confirmedDuel && std::abs(candidate.forward - move.forward) > 1e-6) return;
        if (pressingTrade && std::abs(candidate.forward - move.forward) > 1e-6) return;
        const Pose next = advance(zcyPose, candidate.forward, candidate.turn);
        if ((next.pos - obs.zone).norm() > zoneLimit + 0.01 ||
            (originalSafe && !checkFeasible(1, next, 0.02))) return;
        if (checkFeasible(2, advance(original, move.forward, 0.0), 0.02) &&
            !checkFeasible(2, advance(next, candidate.forward, 0.0), 0.02)) return;
        const Shot shot = quality(candidate);
        if (!confirmedDuel && (shot.coverage < 0.82 ||
            shot.coverage <= baseline.coverage + 0.012 || shot.risk > baseline.risk)) return;
        const bool lethal = obs.enemyHp <= 10.0 && coversContactShot(zcyPose, candidate, opponent);
        if (!lethal && shot.risk > baseline.risk + 0.08) return;
        const double value = shot.coverage + 0.08 * shot.margin - (lethal ? 0.0 : 0.65 * shot.risk) -
            0.018 * std::abs(candidate.forward - move.forward);
        // Prefer coverage of legal responses. A point forecast can break a
        // close tie, but cannot overrule an angle covering more escape routes.
        if (value > best + 0.012 || (std::abs(value - best) <= 0.012 &&
            shot.predicted > selectedShot.predicted + 0.12)) {
            if (originalEscapes && !hasVisibleEscape(obs, candidate)) return;
            best = value;
            selected = candidate;
            selectedShot = shot;
        }
    };
    consider(earlier);
    for (double drive : {move.forward, 1.0, 0.0, -1.0}) {
        if (!confirmedDuel && drive != move.forward) continue;
        consider({drive, move.turn, false});
        consider({drive, earlier.turn, false});
        for (int targetIndex = -1; targetIndex < horizon; ++targetIndex) {
            const Vec& target = targetIndex < 0 ? enemyPos : forecast[targetIndex];
            // The muzzle is on the moving hull. Recompute the bearing from
            // its destination instead of aiming from the observation position.
            double turn = turnToward(zcyPose.angle, bearing(target - zcyPose.pos));
            for (int i = 0; i < 2; ++i) {
                const Pose next = advance(zcyPose, drive, turn);
                turn = turnToward(zcyPose.angle, bearing(target - next.pos));
            }
            consider({drive, turn, false});
        }
        for (const auto& example : releases) {
            if (!example.shot) continue;
            const auto& old = *example.shot;
            const double reflection = old.mirror * motion.mirror;
            Pose target = opponent;
            for (int tick = 1; tick <= horizon; ++tick) {
                const auto& step = motionSamples[(old.frame + tick) % motionSamples.size()];
                target = advance(target, step.enemyDrive, step.enemySteer * reflection, zcyPose.pos);
                double turn = turnToward(zcyPose.angle, bearing(target.pos - zcyPose.pos));
                for (int i = 0; i < 2; ++i) {
                    const Pose next = advance(zcyPose, drive, turn);
                    turn = turnToward(zcyPose.angle, bearing(target.pos - next.pos));
                }
                consider({drive, turn, false});
            }
        }
        // Legal enemy moves define angular hit intervals. Their overlap
        // midpoints offer centered shots even when the target reverses.
        const Pose origin = advance(zcyPose, drive, selected.turn);
        std::vector<double> boundaries{-double(TURN_STEP), double(TURN_STEP)};
        for (double enemyDrive : {-1.0, 0.0, 1.0}) for (double steer : {-1.0, 0.0, 1.0}) {
            Pose foe = opponent;
            for (int tick = 1; tick <= horizon; ++tick) {
                foe = advance(foe, enemyDrive, steer, origin.pos);
                const Vec delta = foe.pos - origin.pos;
                const double distance = delta.norm();
                if (distance < 0.1 || distance > MUZZLE + 1.2 * tick + HIT_RADIUS) continue;
                const double centre = std::remainder(bearing(delta) - zcyPose.angle, 360.0);
                const double radius = std::asin(std::min(1.0, (HIT_RADIUS - 0.03) / distance)) / DEG;
                for (double edge : {centre - radius, centre + radius}) {
                    if (edge > -TURN_STEP && edge < TURN_STEP) boundaries.push_back(edge);
                }
            }
        }
        std::sort(boundaries.begin(), boundaries.end());
        for (size_t index = 1; index < boundaries.size(); ++index) {
            if (boundaries[index] - boundaries[index - 1] < 0.1) continue;
            const double angle = 0.5 * (boundaries[index] + boundaries[index - 1]);
            consider({drive, -angle / TURN_STEP, false});
        }
    }
    if (confirmedDuel)
        selected.fire = selectedShot.coverage >= 0.55 ||
            (selectedShot.coverage >= 0.42 && selectedShot.predicted >= 0.60) ||
            (loadedSince >= 0 && obs.frame - loadedSince >= 3 &&
                selectedShot.coverage >= 0.38 && selectedShot.predicted >= 0.45);
    else
        selected.fire = move.fire;
    return selected;
}

Action ZcyBot::aimFromShotHistory(const Observation& obs, Action baseline) const {
    if (!baseline.fire || obs.reload > 0.1 || lastClearLine != obs.frame) return baseline;
    const auto& now = motionSamples[obs.frame % motionSamples.size()];
    if (now.range < 2.75 || now.range > 4.8 || now.lateralSpeed < 0.065) return baseline;

    constexpr int flight = 4;
    struct Example {
        const MotionSample* shot = nullptr;
        double error = 2.1;
    };
    std::array<Example, 5> matches;
    for (const auto& shot : motionSamples) {
        if (!shot.fired || shot.frame + flight > obs.frame || std::abs(shot.range - now.range) > 1.4) continue;
        const double reflection = shot.mirror * now.mirror;
        const double error = 0.5 * std::abs(shot.range - now.range)
            + 4.0 * std::abs(shot.lateralSpeed - now.lateralSpeed)
            + 4.0 * std::abs(shot.radial - now.radial)
            + std::abs(shot.headingForward - now.headingForward)
            + 0.7 * std::abs(shot.headingSide - now.headingSide)
            + 0.4 * std::abs(shot.enemySteer * reflection - now.enemySteer)
            + 0.06 * std::abs(shot.enemyReady - now.enemyReady);
        auto worst = std::max_element(matches.begin(), matches.end(), [](const Example& a, const Example& b) {
            return a.error < b.error;
        });
        if (error >= worst->error) continue;
        bool consecutive = true;
        for (int tick = 1; tick <= flight; ++tick) {
            const int frame = shot.frame + tick;
            consecutive &= motionSamples[frame % motionSamples.size()].frame == frame;
        }
        if (consecutive) *worst = {&shot, error};
    }

    struct Trajectory {
        std::array<Vec, flight> positions;
        double weight = 0.0;
        double historicalAim = 0.0;
        bool historical = false;
    };
    std::vector<Trajectory> tracks;
    const Pose base = advance(zcyPose, baseline.forward, baseline.turn);
    for (const Example& example : matches) {
        if (!example.shot) continue;
        const MotionSample& shot = *example.shot;
        const double reflection = shot.mirror * now.mirror;
        Trajectory route;
        route.weight = 1.0 / (0.6 + example.error);
        route.historicalAim = shot.aimOffset * reflection;
        route.historical = true;
        Pose target{enemyPos, obs.enemyHeading};
        for (int tick = 0; tick < flight; ++tick) {
            const auto& action = motionSamples[(shot.frame + tick + 1) % motionSamples.size()];
            target = advance(target, action.enemyDrive, action.enemySteer * reflection, tick == 0 ? zcyPose.pos : base.pos);
            route.positions[tick] = target.pos;
        }
        tracks.push_back(route);
    }
    if (tracks.size() < 3) return baseline;
    for (double drive : {now.enemyDrive, -now.enemyDrive}) {
        Trajectory route;
        route.weight = 0.55;
        Pose target{enemyPos, obs.enemyHeading};
        for (int tick = 0; tick < flight; ++tick) {
            target = advance(target, drive, tick <= 1 ? now.enemySteer : 0.0, tick == 0 ? zcyPose.pos : base.pos);
            route.positions[tick] = target.pos;
        }
        tracks.push_back(route);
    }

    const Vec axis = (enemyPos - zcyPose.pos) / now.range;
    auto score = [&](Pose shooter) {
        const Vec ray = unit(shooter.angle);
        const double along = ray * axis;
        if (along < 0.5) return 0.0;
        const double aim = (shooter.pos - zcyPose.pos) * now.side +
            ((enemyPos - shooter.pos) * axis) * (ray * now.side) / along;
        const Vec muzzle = shooter.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
        const Path shell = rayPath({muzzle, ray, 40.0}, flight);
        double hits = 0.0, support = 0.0;
        for (const Trajectory& track : tracks) {
            const double similarity = track.historical ? 1.0 + 1.4 * std::abs(track.historicalAim - aim) : 1.0;
            const double weight = track.weight / similarity;
            double hit = 0.0;
            for (int tick = 0; tick < flight; ++tick) {
                const double miss = frameClearance(shell, tick, track.positions[tick]);
                hit = std::max(hit, std::clamp((HIT_RADIUS + 0.01 - miss) / 0.12, 0.0, 1.0) / (1.0 + tick * 0.08));
            }
            hits += weight * hit;
            support += weight;
        }
        return hits / support;
    };

    const double baseScore = score(base);
    if (baseScore >= 0.76) return baseline;
    const bool canEvadeNext = checkFeasible(2, advance(base, baseline.forward, 0.0), 0.025);
    const double zoneLimit = std::max(obs.zoneRadius - 0.10, (base.pos - obs.zone).norm());
    double best = std::max(0.47, baseScore + 0.14);
    Action selected = baseline;
    for (const Trajectory& track : tracks) {
        for (const Vec target : track.positions) {
            const double turn = turnToward(zcyPose.angle, bearing(target - base.pos));
            const Pose candidate = advance(zcyPose, baseline.forward, turn);
            if ((candidate.pos - obs.zone).norm() > zoneLimit + 0.01 ||
                !checkFeasible(1, candidate, 0.025) ||
                (canEvadeNext && !checkFeasible(2, advance(candidate, baseline.forward, 0.0), 0.025))) continue;
            const double value = score(candidate);
            if (value > best) {
                best = value;
                selected.turn = turn;
            }
        }
    }
    return selected;
}

Action ZcyBot::planOpeningExchange(const Observation& obs, Action baseline) const {
    const Vec line = enemyPos - zcyPose.pos;
    const double range = line.norm();
    const int age = obs.frame - enemyShotFrame;
    const int due = std::max(1, 15 - age);
    const int ready = std::max(1, int(std::lround(obs.reload * 10)));
    if (range < 2.7 || range > 5.6 || age > 17 || due > 7 || ready > 9 ||
        lastClearLine != obs.frame || obs.selfHp < 99.0 || obs.enemyHp < 99.0) return baseline;

    const Vec axis = line / range;
    const double radial = recentEnemyMotion * axis;
    const double transverse = std::abs(recentEnemyMotion.cross(axis));
    if (radial >= -0.11 && (lateralRuns < 7 || transverse < 0.11)) return baseline;

    constexpr int horizon = 12;
    using Track = std::array<Pose, horizon + 1>;
    const double enemyDrive = std::clamp(recentEnemyMotion * unit(obs.enemyHeading) / TANK_STEP, -1.0, 1.0);
    const double enemySteer = std::clamp(-enemyTurn / TURN_STEP, -1.0, 1.0);
    auto confidence = [&](Pose shooter, const Track& target, int release, Vec ray) {
        const Vec muzzle = shooter.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
        const Path shell = rayPath({muzzle, ray, 40.0}, 4);
        double result = 0.0;
        for (int tick = release; tick <= std::min(horizon, release + 3); ++tick) {
            const double miss = frameClearance(shell, tick - release, target[tick].pos);
            const double hit = std::clamp((0.47 - miss) / 0.15, 0.0, 1.0);
            result = std::max(result, hit / (1.0 + 0.18 * (tick - release)));
        }
        return result;
    };
    struct Plan { double value = 0.0, threat = 0.0, firesNow = 1.0; };
    auto evaluate = [&](Action first, double wing, bool keep) {
        Plan result;
        for (bool follows : {false, true}) {
            Track own, enemy;
            own[0] = zcyPose;
            enemy[0] = {enemyPos, obs.enemyHeading};
            for (int tick = 1; tick <= horizon; ++tick) {
                const Pose self = own[tick - 1], foe = enemy[tick - 1];
                const double spare = TURN_STEP * std::max(0, ready - tick);
                const double wanted = bearing(foe.pos - self.pos) + std::clamp(wing, -spare, spare);
                const double approach = (foe.pos - self.pos).norm() > 2.3 ? 1.0 : 0.0;
                const double throttle = tick <= due ? first.forward : approach;
                const Action action = tick == 1 ? first : Action{throttle, turnToward(self.angle, wanted), false};
                const double track = turnToward(foe.angle, bearing(self.pos - foe.pos));
                const double steer = follows || tick >= due ? track : enemySteer;
                const double drive = follows || tick <= std::min(ready, due) ? enemyDrive : -enemyDrive;
                auto [me, other] = advanceBoth(self, action, foe, {drive, steer, false});
                own[tick] = me;
                enemy[tick] = other;
                if (!checkFeasible(tick, me, 0.025)) result.value -= tick == 1 ? 3.0 : 0.55;
                const int shrinking = std::clamp(obs.frame + tick, 400, 750) - std::clamp(obs.frame, 400, 750);
                const double boundary = std::max(3.0, obs.zoneRadius - shrinking * 17.0 / 350.0);
                result.value -= 0.42 * std::max(0.0, (me.pos - obs.zone).norm() - boundary);
            }
            double incoming = 0.0;
            for (int launch = due; launch <= due + 2; ++launch) {
                const Vec prior = own[launch - 1].pos;
                const Vec velocity = launch == 1 ? ownVelocity : prior - own[launch - 2].pos;
                const Pose from = enemy[launch];
                const double flight = std::clamp(((prior - from.pos).norm() - MUZZLE) /
                    (SUBSTEPS * SHELL_STEP), 1.0, 4.0);
                for (double lead : {0.0, flight}) {
                    const Vec target = prior + Vec(lead * velocity.x(), lead * velocity.y());
                    const double previousAngle = enemy[launch - 1].angle;
                    const Vec ray = unit(previousAngle - TURN_STEP * turnToward(previousAngle, bearing(target - from.pos)));
                    incoming = std::max(incoming, confidence(from, own, launch, ray) / (1.0 + 0.23 * (launch - due)));
                }
            }
            double opening = 0.0;
            for (int launch = ready; launch <= std::min(horizon - 1, ready + 2); ++launch) {
                if (keep && launch == 1 && !first.fire) continue;
                const double hit = confidence(own[launch], enemy, launch, unit(own[launch].angle));
                if (launch == 1) result.firesNow = std::min(result.firesNow, hit);
                opening = std::max(opening, hit / (1.0 + 0.22 * (launch - ready)));
            }
            const double gap = (own[due].pos - enemy[due].pos).norm();
            const double room = lateralRoom(own[due].pos, enemy[due].pos, obs.zone, obs.zoneRadius);
            result.value += 0.5 * (1.25 * opening - 1.38 * incoming - 0.19 * std::max(0.0, gap - 3.3) + 0.16 * room);
            result.threat = std::max(result.threat, incoming);
        }
        return result;
    };
    const Plan original = evaluate(baseline, 0.0, true);
    if (original.threat < 0.42 || (ready == 1 && baseline.fire && original.firesNow >= 0.80)) return baseline;
    double best = original.value + 0.20;
    Action selected = baseline;
    for (double wing : {-88.0, -48.0, 0.0, 48.0, 88.0}) {
        const double spare = TURN_STEP * (ready - 1);
        const double turn = turnToward(zcyPose.angle, bearing(line) + std::clamp(wing, -spare, spare));
        for (double drive : {-1.0, 0.0, 1.0}) {
            const Plan candidate = evaluate({drive, turn, false}, wing, false);
            const bool fire = ready == 1 && candidate.firesNow >= 0.73;
            if (candidate.value <= best || candidate.threat > original.threat - 0.15 ||
                (ready == 1 && baseline.fire && !fire)) continue;
            best = candidate.value;
            selected = {drive, turn, fire};
        }
    }
    return selected;
}

Action ZcyBot::evadeRelease(const Observation& obs, Action baseline, bool preserveTrade) const {
    const auto& motion = motionSamples[obs.frame % motionSamples.size()];
    const Pose opponent{enemyPos, obs.enemyHeading};
    const double direct = bearing(enemyPos - zcyPose.pos);
    const bool close = motion.range < 4.25;
    const double shellStep = SUBSTEPS * SHELL_STEP;
    const int due = std::max(1, motion.enemyReady);
    const int ready = std::max(1, int(std::lround(obs.reload * 10)));
    const int flight = int(std::ceil((motion.range + 2 * due * TANK_STEP + HIT_RADIUS - MUZZLE) /
        (shellStep - TANK_STEP)));
    constexpr int maxHorizon = 14;
    const int horizon = std::min(maxHorizon, std::max(due + 2 + flight - 1, close ? ready + flight + 2 : 0));
    const double zoneLimit = (zcyPose.pos - obs.zone).norm();

    struct Route {
        double exposure = 0.0;
        double firstShotRisk = 0.0;
        double aim = 0.0;
        double alignment = 0.0;
        int visibleHits = 0, outside = 0;
        bool fire = false;
    };
    auto evaluate = [&](Action first, double crossingHeading, int crossingTicks, int reverseAt,
                        double crossingDrive) {
        Route route;
        std::array<Pose, maxHorizon + 1> own, enemy;
        std::array<Action, maxHorizon + 1> actions;
        own[0] = zcyPose;
        enemy[0] = opponent;
        for (int tick = 1; tick <= horizon; ++tick) {
            const Pose& self = own[tick - 1];
            const Pose& foe = enemy[tick - 1];
            const bool crossing = tick <= crossingTicks;
            const int impact = tick + std::max(0, int(std::ceil(((foe.pos - self.pos).norm() -
                MUZZLE - HIT_RADIUS) / shellStep)) - 1);
            const bool canForecast = close && impact <= int(forecast.size());
            const Vec target = canForecast ? forecast[impact - 1] : foe.pos;
            const double aim = bearing(target - self.pos);
            const double direction = tick >= reverseAt ? -crossingDrive : crossingDrive;
            const double drive = close || crossing ? direction : baseline.forward;
            const Action action = tick == 1 ? first : Action{
                drive,
                turnToward(self.angle, crossing ? crossingHeading : aim), false};
            const Action reply{motion.enemyDrive,
                turnToward(foe.angle, bearing(self.pos - foe.pos)), false};
            auto [next, other] = advanceBoth(self, action, foe, reply);
            actions[tick] = action;
            own[tick] = next;
            enemy[tick] = other;
            route.visibleHits += !checkFeasible(tick, next, 0.015);
            const int shrink = std::clamp(obs.frame + tick, 400, 750) - std::clamp(obs.frame, 400, 750);
            const double radius = std::max(3.0, obs.zoneRadius - shrink * 17.0 / 350.0);
            route.outside += (next.pos - obs.zone).norm() > std::max(radius, zoneLimit) + 0.025;
            if (!close && tick >= ready) {
                const Vec line = other.pos - next.pos;
                const double error = std::abs(std::remainder(bearing(line) - next.angle, 360.0));
                route.aim = std::max(route.aim, std::max(0.0, 1.0 - error / TURN_STEP) /
                    (1.0 + 0.35 * (tick - ready)));
            }
        }

        for (int release = due; release <= due + 2; ++release) {
            const Pose& shooter = enemy[release - 1];
            const Vec target = own[release - 1].pos;
            const Vec velocity = release == 1 ? ownVelocity : target - own[release - 2].pos;
            const Vec line = target - shooter.pos;
            const double range = std::max(0.01, line.norm());
            const double travel = std::max(1.0, (range - MUZZLE) /
                (shellStep - (close ? velocity * (line / range) : 0.0)));
            const double weight = 1.0 / (1.0 + 1.5 * (release - due));
            auto riskAtTurn = [&](double turn) {
                const auto [self, firing] = advanceBoth(own[release - 1], actions[release], shooter,
                    {motion.enemyDrive, turn, false});
                const Vec ray = unit(firing.angle);
                const Vec muzzle = firing.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
                const Path shell = rayPath({muzzle, ray, 40.0}, horizon - release + 1);
                const double onRelease = frameClearance(shell, 0, self.pos);
                double clearance = onRelease;
                for (int tick = release + 1; tick <= horizon; ++tick)
                    clearance = std::min(clearance, frameClearance(shell, tick - release, own[tick].pos));
                // A same-frame hit offers no chance to react to the visible
                // shell. Give that risk priority while our own gun is empty.
                const double instant = close && ready > release ? std::max(0.0, HIT_RADIUS - onRelease) : 0.0;
                return std::max(0.0, HIT_RADIUS + 0.05 - clearance) + instant;
            };
            auto shotRisk = [&](double lead) {
                const Vec expected = target + Vec(lead * velocity.x(), lead * velocity.y());
                const double firstTurn = turnToward(shooter.angle, bearing(expected - shooter.pos));
                const auto firing = advanceBoth(own[release - 1], actions[release], shooter,
                    {motion.enemyDrive, firstTurn, false}).second;
                return riskAtTurn(turnToward(shooter.angle, bearing(expected - firing.pos)));
            };
            const double directRisk = shotRisk(0.0);
            const double leadRisk = shotRisk(travel);
            if (close) {
                // Some opponents hold their firing angle or lead against a reversal.
                // Evaluate those rays even if turning directly toward us would miss.
                const double reversalRisk = shotRisk(-1.0);
                const double heldGunRisk = riskAtTurn(motion.enemySteer);
                const double oneStepRisk = shotRisk(1.0);
                if (release == due)
                    route.firstShotRisk = std::max({directRisk, leadRisk, oneStepRisk, reversalRisk, heldGunRisk});
                route.exposure += weight * (0.50 * directRisk + 0.50 * oneStepRisk +
                    0.35 * leadRisk + 0.65 * std::max(reversalRisk, heldGunRisk));
            } else {
                route.exposure += weight * (directRisk + leadRisk);
            }
        }
        if (!close && ready == 1) {
            const Vec ray = unit(own[1].angle);
            const Vec muzzle = own[1].pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
            const Path shot = rayPath({muzzle, ray, 40.0}, horizon);
            for (int tick = 1; tick <= std::min(horizon, int(forecast.size())); ++tick)
                route.fire |= frameClearance(shot, tick - 1, forecast[tick - 1]) < HIT_RADIUS - 0.04 &&
                    frameClearance(shot, tick - 1, enemy[tick].pos) < HIT_RADIUS;
        }
        if (close) {
            // Test the first available countershot from the simulated moving
            // muzzle. A route that keeps turning away delays the next hit.
            const int aimTick = std::min(ready, horizon);
            const Vec counterLine = enemy[aimTick].pos - own[aimTick].pos;
            const double angle = std::abs(std::remainder(bearing(counterLine) - own[aimTick].angle, 360.0));
            const double hitAngle = std::asin(std::min(1.0, HIT_RADIUS / std::max(0.01, counterLine.norm()))) / DEG;
            route.alignment = 1.0 - std::clamp((angle - hitAngle) / (4 * TURN_STEP), 0.0, 1.0);
            for (int launch = ready; launch <= std::min(horizon, ready + 4); ++launch) {
                const Vec ray = unit(own[launch].angle);
                const Vec muzzle = own[launch].pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
                const int travel = std::min(4, horizon - launch + 1);
                const Path shot = rayPath({muzzle, ray, 40.0}, travel);
                double continuedMiss = std::numeric_limits<double>::infinity();
                double predictedMiss = continuedMiss, reversalMiss = continuedMiss;
                Pose alternative = enemy[launch - 1];
                for (int tick = launch; tick < launch + travel; ++tick) {
                    alternative = advance(alternative, -motion.enemyDrive, motion.enemySteer, own[tick].pos);
                    continuedMiss = std::min(continuedMiss, frameClearance(shot, tick - launch, enemy[tick].pos));
                    reversalMiss = std::min(reversalMiss, frameClearance(shot, tick - launch, alternative.pos));
                    if (tick <= int(forecast.size()))
                        predictedMiss = std::min(predictedMiss, frameClearance(shot, tick - launch, forecast[tick - 1]));
                }
                const auto coverage = [](double miss) {
                    return std::clamp((HIT_RADIUS + 0.06 - miss) / 0.16, 0.0, 1.0);
                };
                double quality = 0.60 * coverage(continuedMiss) + 0.40 * coverage(reversalMiss);
                if (launch + travel - 1 <= int(forecast.size()))
                    quality = 0.60 * quality + 0.40 * coverage(predictedMiss);
                if (launch == 1) route.fire = quality >= 0.55;
                route.aim = std::max(route.aim, quality / (1.0 + 0.55 * (launch - ready)));
            }
        }
        return route;
    };

    const Route original = evaluate(baseline, direct, 0, maxHorizon + 1, baseline.forward);
    if (preserveTrade && original.firstShotRisk <= 0.0) return baseline;
    if (original.exposure <= 0.0 && (!close || original.aim >= 0.6)) return baseline;
    auto cost = [&](const Route& route, bool fire) {
        return route.exposure - (close ? 0.56 : 0.10) * route.aim - 0.20 * route.alignment -
            (fire ? (close ? 0.22 : 0.16) : 0.0);
    };
    Action selected = baseline;
    double best = cost(original, original.fire && baseline.fire);
    auto consider = [&](Action first, double heading, int cross, int reverseAt,
                        std::optional<double> followDrive = std::nullopt) {
        const Route candidate = evaluate(first, heading, cross, reverseAt, followDrive.value_or(first.forward));
        if (candidate.visibleHits > original.visibleHits || candidate.outside > original.outside) return;
        if (close) {
            if (candidate.exposure > original.exposure + 1e-6) return;
        } else if (candidate.exposure >= original.exposure) return;
        if (preserveTrade && candidate.firstShotRisk >= original.firstShotRisk) return;
        const double value = cost(candidate, candidate.fire);
        if (value >= best || !hasVisibleEscape(obs, first)) return;
        selected = {first.forward, first.turn, candidate.fire};
        best = value;
    };
    for (double wing : {-90.0, -45.0, 45.0, 90.0}) {
        const double heading = direct + wing;
        const double turn = turnToward(zcyPose.angle, heading);
        for (double drive : {-1.0, 1.0}) for (int cross : {due + 1, due + 3, due + flight - 1}) {
            consider({drive, turn, false}, heading, cross, maxHorizon + 1);
            if (close && due > 1)
                consider({drive, turn, false}, heading, cross, due);
        }
        if (close) for (double drive : {-1.0, 1.0})
            consider({drive, turn, false}, heading, std::max(1, due - 1), maxHorizon + 1);
        if (close && due >= 2 && ready > due) for (double drive : {-1.0, 1.0}) {
            // Turn first when taking a full step would slide along the wall or
            // close into one-frame range. Drive across on the following tick.
            consider({0.0, turn, false}, heading, due + 1, maxHorizon + 1, drive);
        }
    }
    if (close) {
        // Check a countershot from either driving direction along a safer route.
        const int arrival = std::clamp(int(std::ceil((motion.range - MUZZLE - HIT_RADIUS) /
            (shellStep - TANK_STEP))), 1, int(forecast.size()));
        for (double drive : {-1.0, 0.0, 1.0}) {
            const Vec target = forecast[arrival - 1];
            const double approachTurn = turnToward(zcyPose.angle, bearing(target - zcyPose.pos));
            const Pose next = advance(zcyPose, drive, approachTurn);
            const double aim = bearing(target - next.pos);
            consider({drive, turnToward(zcyPose.angle, aim), false}, aim, 1, maxHorizon + 1);
            consider({drive, baseline.turn, baseline.fire}, zcyPose.angle - TURN_STEP * baseline.turn,
                1, maxHorizon + 1);
            consider({drive, 0.0, false}, zcyPose.angle, due, maxHorizon + 1);
        }
    }
    return selected;
}

Action ZcyBot::evadePredictedRelease(const Observation& obs, Action baseline) const {
    const Vec line = enemyPos - zcyPose.pos;
    const double range = line.norm();
    const bool duel = closeCombatActive();
    const int age = obs.frame - enemyShotFrame;
    const int due = std::max(1, 15 - age);
    const int ready = std::max(1, int(std::lround(obs.reload * 10)));
    if (range < 1.15 || range > 4.65 ||
        obs.frame - lastClearLine > 2) return baseline;
    if (!duel && (age < 9 || age > 20 || obs.frame - lastCloseHit > 45 ||
        obs.selfHp > obs.enemyHp + 5.0)) return baseline;
    // A favorable exchange should preserve the return shot, while still
    // allowing a lower-risk move through an incoming firing line. Only hold
    // the checked action when its shot defeats the enemy on this frame.
    const bool lethalTrade = duel && pressingTrade && ready == 1 && baseline.fire &&
        obs.enemyHp <= 10.0 && coversContactShot(zcyPose, baseline, {enemyPos, obs.enemyHeading});
    if (lethalTrade)
        return baseline;

    double leadSum = 0.0;
    double leadWeight = 0.0;
    int hits = 0;
    for (const auto& shot : enemyExamples) {
        if (!shot.hit || obs.frame - shot.frame > 80) continue;
        ++hits;
        const double displacement = shot.lateral * std::max(1.0, (shot.range - MUZZLE) / (SUBSTEPS * SHELL_STEP));
        if (std::abs(displacement) < 0.10) continue;
        leadSum += std::clamp(shot.offset / displacement, -0.4, 1.8);
        ++leadWeight;
    }
    if (!closeCombatActive() && hits < 2) return baseline;
    const double measuredLead = leadWeight > 0.0 ? leadSum / leadWeight : 0.6;
    const Pose original = advance(zcyPose, baseline.forward, baseline.turn);
    if (!closeCombatActive() && ready == 1 && baseline.fire &&
        clearShot(original.pos, unit(original.angle), enemyPos, 1, HIT_RADIUS - 0.12)) return baseline;
    const int horizon = std::min(9, std::max(ready + 1, due + 2));
    const double observedDrive = std::clamp(recentEnemyMotion * unit(obs.enemyHeading) / TANK_STEP, -1.0, 1.0);
    const double observedTurn = std::clamp(-enemyTurn / TURN_STEP, -1.0, 1.0);
    auto zoneAt = [&](int tick) {
        const int shrinking = std::clamp(obs.frame + tick, 400, 750) - std::clamp(obs.frame, 400, 750);
        return std::max(3.0, obs.zoneRadius - shrinking * 17.0 / 350.0);
    };
    auto hostileRisk = [&](Pose foe, Pose projectedFoe, Pose self, Vec prior, Vec velocity, int tick) {
        const Vec direct = prior - projectedFoe.pos;
        const double flight = std::clamp((direct.norm() - MUZZLE) / (SUBSTEPS * SHELL_STEP), 1.0, 3.0);
        double worst = 0.0;
        for (double lead : {0.0, measuredLead}) {
            const Vec aim = prior + Vec(flight * lead * velocity.x(), flight * lead * velocity.y());
            const double turn = turnToward(foe.angle, bearing(aim - projectedFoe.pos));
            const Pose shooter = advance(foe, observedDrive, turn, prior);
            const Vec ray = unit(shooter.angle);
            const Vec muzzle = shooter.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
            const int travel = duel ? std::clamp(int(std::ceil(
                (direct.norm() + TANK_STEP - MUZZLE) / 0.95)), 2, 4) : 2;
            const Path shell = rayPath({muzzle, ray, 40.0}, travel);
            const double immediate = frameClearance(shell, 0, self.pos);
            double escape = frameClearance(shell, 1, self.pos);
            if (duel) {
                // Plan the response before the enemy fires. At this range a
                // safe second tick can still be hit by the third tick segment.
                // Keep a complete wall- and zone-constrained escape route.
                escape = 0.0;
                for (double drive : {-1.0, 0.0, 1.0}) for (double steer : {-1.0, 0.0, 1.0}) {
                    Pose tank = self, enemy = shooter;
                    double margin = immediate;
                    for (int offset = 1; offset < travel; ++offset) {
                        const auto next = advanceBoth(tank, {drive, steer, false}, enemy,
                            {observedDrive, observedTurn, false});
                        const double boundary = std::max(zoneAt(tick + offset), (tank.pos - obs.zone).norm());
                        if ((next.first.pos - obs.zone).norm() > boundary + 1e-6 ||
                            !checkFeasible(tick + offset, next.first)) {
                            margin = 0.0;
                            break;
                        }
                        tank = next.first;
                        enemy = next.second;
                        margin = std::min(margin, frameClearance(shell, offset, tank.pos));
                    }
                    escape = std::max(escape, margin);
                }
            } else if (escape < HIT_RADIUS + 0.12) {
                const double boundary = std::max(zoneAt(tick + 1), (self.pos - obs.zone).norm());
                for (double drive : {-1.0, 1.0}) {
                    for (double steer : {-1.0, 0.0, 1.0}) {
                        const Pose next = advance(self, drive, steer, shooter.pos);
                        if ((next.pos - obs.zone).norm() <= boundary + 1e-6 && checkFeasible(tick + 1, next))
                            escape = std::max(escape, frameClearance(shell, 1, next.pos));
                    }
                }
            }
            const double miss = std::min(immediate, escape);
            worst = std::max(worst, std::clamp((0.52 - miss) / 0.16, 0.0, 1.0));
        }
        return worst;
    };
    struct Exchange {
        double value = 0.0;
        double risk = 0.0;
        bool fire = true;
    };
    auto evaluate = [&](Action first, double angle, int reverseAt, bool baselineRoute, int delay) {
        Exchange result;
        if (delay > 0) result.fire = false;
        for (bool trackUs : {false, true}) {
            Pose self = zcyPose;
            Pose foe{enemyPos, obs.enemyHeading};
            Vec velocity = ownVelocity;
            double risk = 0.0, opportunity = 0.0, cost = 0.0;
            int nextShot = ready + delay;
            for (int tick = 1; tick <= horizon; ++tick) {
                // A fired shell frees the hull to turn during the next reload.
                // Reserve enough turning time to face the target at that shot.
                const int aimTick = closeCombatActive() ? nextShot : ready;
                const double spare = TURN_STEP * std::max(0, aimTick - tick);
                const bool returningToShot = reverseAt > 0 && tick >= reverseAt;
                const double wing = returningToShot ? 0.0 : std::clamp(angle, -spare, spare);
                const double aim = bearing(foe.pos - self.pos) + wing;
                double drive = first.forward;
                if (returningToShot) {
                    drive = tick <= due ? -first.forward : 1.0;
                }
                const Action action = tick == 1 ? first : Action{drive, turnToward(self.angle, aim), false};
                const double foeTurn = trackUs || tick >= due ?
                    turnToward(foe.angle, bearing(self.pos - foe.pos)) : observedTurn;
                auto [next, other] = advanceBoth(self, action, foe, {observedDrive, foeTurn, false});
                if (tick >= due && tick <= due + (duel ? 3 : 1))
                    risk = std::max(risk, hostileRisk(foe, other, next, self.pos, velocity, tick));
                if (tick >= aimTick && !(baselineRoute && tick == 1 && !first.fire)) {
                    const Vec ray = unit(next.angle);
                    const bool instant = clearShot(next.pos, ray, other.pos, 1, HIT_RADIUS - 0.08);
                    const Vec muzzle = next.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
                    const int travel = duel ? std::clamp(int(std::ceil(
                        ((other.pos - next.pos).norm() + TANK_STEP - MUZZLE) / 0.95)), 2, 4) : 2;
                    const Path shell = rayPath({muzzle, ray, 40.0}, travel);
                    Pose following = other;
                    bool followThrough = false;
                    for (int offset = 1; offset < travel; ++offset) {
                        following = advance(following, observedDrive, foeTurn, next.pos);
                        followThrough |= frameClearance(shell, offset, following.pos) < HIT_RADIUS - 0.08;
                    }
                    const double quality = instant ? 1.0 : followThrough ? 0.65 : 0.0;
                    opportunity = std::max(opportunity, quality / (1.0 + 0.20 * (tick - ready)));
                    if (tick == 1) result.fire &= instant || followThrough;
                    if (closeCombatActive() && quality > 0.0) nextShot = tick + 15;
                }
                if (!checkFeasible(tick, next, 0.025)) cost += tick == 1 ? 4.0 : 0.8;
                cost += 0.55 * std::max(0.0, (next.pos - obs.zone).norm() - zoneAt(tick));
                // Preserve two usable lateral exits through the incoming-shot window.
                // A route with one open side is easier to track after the first dodge.
                if (duel && tick >= std::max(1, due - 1) && tick <= due + 3) {
                    const double escapeRoom = lateralRoom(next.pos, other.pos, obs.zone, zoneAt(tick));
                    cost += 0.55 * (1.0 - escapeRoom);
                }
                velocity = next.pos - self.pos;
                self = next;
                foe = other;
            }
            const double gap = (self.pos - foe.pos).norm();
            result.value += 0.5 * (1.55 * opportunity - 1.65 * risk - cost -
                0.34 * std::max(0.0, gap - std::clamp(range, 2.30, 3.20)));
            result.risk = std::max(result.risk, risk);
        }
        result.fire &= ready == 1;
        return result;
    };
    const Exchange originalRoute = evaluate(baseline, 0.0, 0, true, 0);
    // Once reload is almost complete, also recover the firing angle when the
    // preceding dodge left the gun outside its one-tick turning range.
    if (originalRoute.risk < 0.35 && (!duel || ready > 4)) return baseline;
    Action selected = baseline;
    double best = originalRoute.value + 0.12;
    for (int delay : {0, 2}) {
        if (delay > 0 && (!duel || ready > 1 ||
            (baseline.fire && originalRoute.risk < 0.75))) continue;
        for (double angle : {-90.0, -45.0, 0.0, 45.0, 90.0}) {
            const double spare = TURN_STEP * (ready + delay - 1);
            const double turn = turnToward(zcyPose.angle, bearing(line) + std::clamp(angle, -spare, spare));
            for (double drive : {-1.0, 1.0}) {
                // A direction change around enemy release can remove the lead it had
                // on us and leave our hull facing the target when our reload ends.
                for (int reverseAt : {0, std::max(2, due - 1), std::max(3, due)}) {
                    const Action first{drive, turn, false};
                    const Exchange candidate = evaluate(first, angle, reverseAt, false, delay);
                    if (candidate.value <= best || candidate.risk > originalRoute.risk + 0.02 ||
                        (originalRoute.risk >= 0.35 && candidate.risk >= originalRoute.risk - 0.03) ||
                        (!closeCombatActive() && ready == 1 && baseline.fire && !candidate.fire)) continue;
                    selected = {first.forward, first.turn, candidate.fire};
                    best = candidate.value;
                }
            }
        }
    }
    return selected;
}

Action ZcyBot::useReloadAdvantage(const Observation& obs, Action baseline) const {
    const Vec line = enemyPos - zcyPose.pos;
    const double range = line.norm();
    const int ready = std::max(1, int(std::lround(obs.reload * 10)));
    const int enemyDue = 15 - (obs.frame - enemyShotFrame);
    if (range < 2.25 || range > 4.8 || lastClearLine != obs.frame ||
        enemyDue < ready + 3 || enemyDue > 15) return baseline;
    const bool duel = closeCombatActive();
    if (!duel && (regularCloseShots < 2 ||
        obs.frame - lastCloseHit > 70 || obs.enemyHp <= 10.0)) return baseline;

    constexpr int horizon = 10;
    const int limit = std::min(7, enemyDue - 2);
    const int lastImpact = duel ? std::min(horizon, enemyDue - 1) : limit;
    if (ready > limit) return baseline;
    const Vec side(-line.y() / range, line.x() / range);
    const Vec forward = unit(obs.enemyHeading);
    const double throttle = std::clamp(recentEnemyMotion * forward / TANK_STEP, -1.0, 1.0);
    const double steer = std::clamp(-enemyTurn / TURN_STEP, -1.0, 1.0);
    std::array<std::array<Pose, horizon + 1>, 3> opponent;
    for (std::size_t track = 0; track < opponent.size(); ++track) {
        opponent[track][0] = {enemyPos, obs.enemyHeading};
        for (int tick = 1; tick <= lastImpact; ++tick) {
            const double drive = tick == 1 || track == 0 ? throttle : track == 1 ? 0.0 : -throttle;
            const double turn = tick <= 2 ? steer : 0.0;
            opponent[track][tick] = advance(opponent[track][tick - 1], drive, turn, zcyPose.pos);
        }
    }
    const auto confidence = [&](Pose shot, int tick) {
        constexpr std::array<double, 3> weights{0.50, 0.25, 0.25};
        const Vec ray = unit(shot.angle);
        const Vec muzzle = shot.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
        const int travel = duel ? std::min(4, lastImpact - tick + 1) : 1;
        const Path shell = rayPath({muzzle, ray, 40.0}, travel);
        double result = 0.0;
        for (std::size_t track = 0; track < opponent.size(); ++track) {
            for (int flight = 0; flight < travel; ++flight) {
                const Vec target = opponent[track][tick + flight].pos;
                if ((shot.pos - target).norm() < 2.0 * TANK_RADIUS ||
                    frameClearance(shell, flight, target) > HIT_RADIUS - 0.015) continue;
                result += weights[track];
                break;
            }
        }
        return result;
    };
    const Pose original = advance(zcyPose, baseline.forward, baseline.turn);
    if (ready == 1 && baseline.fire && confidence(original, 1) >= 0.75) return baseline;

    const double currentRadius = (zcyPose.pos - obs.zone).norm();
    auto evaluate = [&](double drive, double offset, bool originalRoute, Action& first) {
        Pose pose = zcyPose;
        double best = -10.0;
        for (int tick = 1; tick <= limit; ++tick) {
            const Vec target = opponent[0][tick].pos;
            // Lead the target at impact. A shot at three cells generally
            // crosses its target on the second or third frame of flight.
            const int travel = std::clamp(int(std::ceil(((target - pose.pos).norm() - MUZZLE - HIT_RADIUS) /
                (SUBSTEPS * SHELL_STEP - TANK_STEP))), 1, 4);
            const Vec impact = duel ? opponent[0][std::min(lastImpact, tick + travel - 1)].pos : target;
            const double turn = originalRoute && tick == 1 ? baseline.turn :
                turnToward(pose.angle, bearing(impact + Vec(offset * side.x(), offset * side.y()) - pose.pos));
            pose = advance(pose, drive, turn, opponent[0][tick - 1].pos);
            const double shrink = (std::clamp(obs.frame + tick, 400, 750) - std::clamp(obs.frame, 400, 750)) * 17.0 / 350.0;
            const double boundary = std::max(3.0, obs.zoneRadius - shrink);
            if (!checkFeasible(tick, pose, 0.025) ||
                (pose.pos - obs.zone).norm() > std::max(boundary - 0.08, currentRadius)) break;
            if (tick == 1) first = {drive, turn, false};
            if (tick < ready || (originalRoute && tick == 1 && !baseline.fire)) continue;
            const double hit = confidence(pose, tick);
            if (hit < 0.75) continue;
            const double room = reachableLateralRoom(pose, target, obs.zone, boundary);
            const double value = hit - 0.10 * (tick - ready) + 0.16 * room;
            if (value > best) {
                best = value;
                first.fire = tick == 1;
            }
        }
        return best;
    };
    Action scratch;
    double best = std::max(0.65, evaluate(baseline.forward, 0.0, true, scratch) + 0.12);
    Action selected = baseline;
    for (double drive : {-1.0, 1.0}) {
        for (double offset : {-0.28, 0.0, 0.28}) {
            Action candidate;
            const double value = evaluate(drive, offset, false, candidate);
            if (value > best) {
                best = value;
                selected = candidate;
            }
        }
    }
    if (duel && selected.fire && !hasVisibleEscape(obs, selected)) return baseline;
    return selected;
}

double ZcyBot::lateralRoom(Vec position, Vec opponent, Vec zone, double radius) const {
    const Vec line=opponent-position;
    const double gap=line.norm();
    if (gap<0.01) return 0.0;
    const Vec side(-line.y()/gap,line.x()/gap);
    const double zoneLimit=std::max(radius,(position-zone).norm());
    std::array<double,2> clearance{};
    for (int i=0;i<2;++i) {
        const double sign=i==0 ? -1.0 : 1.0;
        for (int step=1;step<=6;++step) {
            const double across=sign*0.125*step;
            const Vec p=position+Vec(side.x()*across,side.y()*across);
            if (!free(p,opponent) || (p-zone).norm()>zoneLimit+1e-7) break;
            clearance[i]=step/6.0;
        }
    }
    // Balance both escape directions instead of treating one clear side as
    // equivalent to two. Replays show substantially higher hit rates when a
    // wall blocks one of the two lateral exits.
    return 0.5 * (clearance[0] + clearance[1]);
}

double ZcyBot::reachableLateralRoom(Pose start, Vec opponent, Vec zone, double radius) const {
    const Vec line = opponent - start.pos;
    const double range = line.norm();
    if (range < 2.0 * TANK_RADIUS) return 0.0;
    const Vec lateral(-line.y() / range, line.x() / range);
    const double aim = bearing(line);
    const double limit = std::max(radius, (start.pos - zone).norm());
    std::array<double, 2> clearance{};
    for (double side : {-1.0, 1.0}) {
        for (double throttle : {-1.0, 1.0}) {
            Pose pose = start;
            double displacement = 0.0;
            bool inside = true;
            for (int tick = 1; tick <= 6; ++tick) {
                const double heading = tick <= 3 ? aim + 80.0 * side : bearing(opponent - pose.pos);
                pose = advance(pose, throttle, turnToward(pose.angle, heading), opponent);
                if ((pose.pos - zone).norm() > limit + 1e-7) {
                    inside = false;
                    break;
                }
                const double across = (pose.pos - start.pos) * lateral;
                if (std::abs(across) > std::abs(displacement)) displacement = across;
            }
            if (!inside) continue;
            const double turnBack = turnToward(pose.angle, bearing(opponent - pose.pos));
            const Pose firing = advance(pose, 0.0, turnBack, opponent);
            if (!clearShot(firing.pos, unit(firing.angle), opponent, 7, HIT_RADIUS - 0.06)) continue;
            double& room = clearance[displacement > 0.0];
            room = std::max(room, std::min(1.0, std::abs(displacement) / 0.65));
        }
    }
    return 0.5 * (clearance[0] + clearance[1]);
}

Action ZcyBot::findFiringLane(const Observation& obs, Action move) const {
    const double range=(enemyPos-zcyPose.pos).norm();
    const int reload=std::max(1,int(std::lround(10*obs.reload)));
    if (range<2.05 || range>6.0 || reload<4 || move.fire || lastClearLine!=obs.frame) return move;
    const bool losingExchange=obs.frame-lastCloseHit<=48 && obs.selfHp<=obs.enemyHp;
    const bool missingInCover=shotsSinceHit>=3 && lateralRuns>=6 &&
        lateralRoom(zcyPose.pos,enemyPos,obs.zone,obs.zoneRadius)<0.78;
    if (enemyShotFrame<0 || !(losingExchange || missingInCover)) return move;
    const int horizon=std::min(10,reload);
    std::array<Vec,11> forecastPos;
    forecastPos[0]=enemyPos;
    for (int tick=1;tick<=horizon;++tick) {
        const Vec wanted=tick<=4 ? forecast[tick-1] : forecastPos[tick-1]+recentEnemyMotion;
        forecastPos[tick]=free(wanted,zcyPose.pos) ? wanted : forecastPos[tick-1];
    }
    const auto radiusAt=[&](int tick) {
        return std::max(3.0,obs.zoneRadius-17.0/350.0*std::clamp(obs.frame+tick-400,0,tick));
    };
    const int enemyDue=std::max(1,15-(obs.frame-enemyShotFrame));
    auto evaluate=[&](double wing,double drive,bool baseline,Action& first,double& advantage,double& exposure) {
        Pose hull=zcyPose;
        std::array<Pose,14> route;
        route[0]=hull;
        double cost=0.0;
        advantage=0.0;
        exposure=0.0;
        for (int tick=1;tick<=horizon;++tick) {
            const Vec enemy=forecastPos[tick];
            const double direct=bearing(enemy-hull.pos);
            const double spare=TURN_STEP*std::max(0,reload-tick);
            const double steer=baseline && tick==1 ? move.turn :
                turnToward(hull.angle,direct+std::clamp(wing,-spare,spare));
            const double speed=baseline ? move.forward : drive;
            const Pose next=advance(hull,speed,steer);
            if (!checkFeasible(tick,next,0.025)) return 1e4;
            if (tick==1) first={speed,steer,false};
            hull=next;
            route[tick]=next;
            cost+=2.0*std::max(0.0,(hull.pos-obs.zone).norm()-radiusAt(tick));
            if (tick==enemyDue) {
                const double space=lateralRoom(hull.pos,enemy,obs.zone,radiusAt(tick));
                cost+=3.0*(1.0-space);
                advantage+=0.35*space;
            }
        }
        const Vec target=forecastPos[horizon], rel=target-hull.pos;
        const double gap=rel.norm();
        if (gap<0.05 || wallContact(hull.pos,rel/gap,gap)<gap-HIT_RADIUS) return 1e4;
        const double error=std::abs(std::remainder(bearing(rel)-hull.angle,360.0));
        const double radius=radiusAt(horizon);
        const double geometricRoom = lateralRoom(hull.pos, target, obs.zone, radius);
        const double ours = geometricRoom >= 0.99 ? geometricRoom :
            0.4 * geometricRoom + 0.6 * reachableLateralRoom(hull, target, obs.zone, radius);
        const double theirs=lateralRoom(target,hull.pos,obs.zone,radius);
        advantage+=0.65*ours-theirs;
        cost+=3.0*(1.0-ours)+5.6*theirs;
        cost+=0.08*std::max(0.0,error-TURN_STEP*(reload-horizon)-6.0);
        cost+=1.8*std::max(0.0,gap-std::clamp(range,2.1,3.15));
        if (enemyDue<=horizon) {
            for (int k=horizon+1;k<=horizon+3;++k) route[k]=advance(route[k-1],drive,0.0);
            for (int fire=enemyDue;fire<=std::min(horizon,enemyDue+2);++fire) {
                const Vec origin=forecastPos[fire], prior=route[fire-1].pos;
                const Vec velocity=fire==1 ? ownVelocity : prior-route[fire-2].pos;
                const double flight=std::max(1.0,((prior-origin).norm()-MUZZLE)/1.2);
                for (double lag : {0.0,0.5,1.0}) {
                    const Vec offset(flight*lag*velocity.x(),flight*lag*velocity.y());
                    const double heading=bearing(prior+offset-origin);
                    if (std::abs(std::remainder(heading-obs.enemyHeading,360.0))>TURN_STEP*fire+8.0) continue;
                    const Vec ray=unit(heading);
                    const double wallAt=wallContact(origin,ray,7.0)-0.001;
                    for (int dt=0;dt<4;++dt) {
                        const Vec rel=route[fire+dt].pos-origin;
                        const double start=MUZZLE+dt*1.2,end=std::min(start+1.2,wallAt);
                        if (end<start) break;
                        const double along=std::clamp(rel*ray,start,end);
                        const double miss=(rel-Vec(along*ray.x(),along*ray.y())).norm();
                        const double risk=std::clamp((0.55-miss)/0.23,0.0,1.0);
                        exposure=std::max(exposure,(dt==0 ? 1.3 : 1.0)*risk);
                    }
                }
            }
        }
        cost+=7.0*exposure;
        return cost;
    };
    Action ignored;
    double originalSpace,originalRisk;
    const double originalCost=evaluate(0.0,move.forward,true,ignored,originalSpace,originalRisk);
    if (originalCost>=1e4) return move;
    double best=originalCost-0.30;
    Action selected=move;
    for (double wing : {-95.0,-52.0,0.0,52.0,95.0}) for (double speed : {1.0,-1.0}) {
        Action candidate;
        double advantage,risk;
        const double cost=evaluate(wing,speed,false,candidate,advantage,risk);
        if (cost<best && advantage>originalSpace+0.10 && risk<=originalRisk+0.025) {
            best=cost;
            selected=candidate;
        }
    }
    return selected;
}

Action ZcyBot::enterShotRange(const Observation& obs, Action move) {
    const Vec line=enemyPos-zcyPose.pos;
    const double gap=line.norm();
    if (gap<1.75 || gap>4.8 || lastClearLine!=obs.frame) return move;
    if (!closeCombatActive() && obs.enemyHp<=10.0) return move;
    const int ready=std::max(1,int(std::lround(obs.reload*10)));
    if (ready>5 || obs.frame<2) return move;
    const Vec axis=line/gap;
    const double alignment=std::abs(std::remainder(bearing(line)-zcyPose.angle,360.0));
    if (alignment>65.0) return move;
    const Vec side(-axis.y(),axis.x());
    if (!closeCombatActive() && std::abs(recentEnemyMotion*side)<0.075 && gap>2.6) return move;
    const int enemyDue=std::max(1,15-(obs.frame-enemyShotFrame));
    const bool pressing=obs.frame-pressureStart<=4;
    if (!closeCombatActive() && !pressing && (obs.frame-pressureStart<=12 ||
        (enemyDue<=3 && obs.frame-enemyShotFrame<22) ||
        (obs.selfHp>=obs.enemyHp && shotsSinceHit<2))) return move;
    // Pursue the point where our forward motion can enter one-tick reach
    // during the enemy reload. Both plausible exits have to remain hittable.
    const Pose original=advance(zcyPose,move.forward,move.turn);
    const int observe=(obs.frame+2)%3;
    if (historyFrames[observe]!=obs.frame-1) return move;
    Vec velocity=enemyPos-enemyHistory[observe];
    if (velocity.norm()>TANK_STEP+0.01) return move;
    const double zoneLimit=std::max(obs.zoneRadius-0.12,(original.pos-obs.zone).norm());
    double best=-1e4;
    Action choice=move;
    for (double across : {-0.45,0.0,0.45}) {
        Pose hull=zcyPose;
        Vec foe=enemyPos;
        Action first;
        for (int k=1;k<=5;++k) {
            const Vec nextFoe=foe+velocity;
            if (free(nextFoe,hull.pos)) foe=nextFoe;
            const Vec contact=foe+Vec(across*side.x(),across*side.y());
            const double turn=turnToward(hull.angle,bearing(contact-hull.pos));
            const Pose next=advance(hull,1.0,turn);
            if (!checkFeasible(k,next,0.03) || (next.pos-obs.zone).norm()>zoneLimit+0.02 ||
                squared(next.pos-foe)<4*TANK_RADIUS*TANK_RADIUS) break;
            if (k==1) first={1.0,turn,false};
            hull=next;
            if (k<ready) continue;
            const Vec rel=foe-hull.pos;
            const Vec ray=unit(hull.angle);
            if (!clearShot(hull.pos,ray,foe,1,HIT_RADIUS-0.13)) continue;
            const Vec braked=enemyPos+velocity;
            if (k>1 && !clearShot(hull.pos,ray,free(braked,hull.pos) ? braked : enemyPos,2,HIT_RADIUS-0.04))
                continue;
            const double miss=std::abs(rel.cross(ray));
            const double value=9.0-k-5.0*miss-1.2*std::abs(across);
            if (value>best) {
                best=value;
                choice=first;
                choice.fire=k==1;
            }
            break;
        }
    }
    if (best<-100 || (ready==1 && !choice.fire && obs.frame-pressureStart==4)) return move;
    if (move.fire && ready==1 &&
        clearShot(original.pos,unit(original.angle),enemyPos,1,HIT_RADIUS-0.15)) return move;
    if (!pressing) pressureStart=obs.frame;
    return choice;
}

Action ZcyBot::interceptApproach(const Observation& obs, Action move) {
    const Vec delta=enemyPos-zcyPose.pos;
    const double range=delta.norm();
    if (range<0.8 || range>11.0 || obs.enemyHp<99.0 || obs.selfHp<99.0) return move;
    const Vec axis=delta/range;
    const Vec heading=unit(obs.enemyHeading);
    const bool approaching=recentEnemyMotion*axis < -0.11 &&
        -(heading*axis)>0.70 && recentEnemyMotion*heading>0.12;
    closingFrames=approaching ? std::min(20,closingFrames+1) : 0;
    if (closingFrames>=3 && obs.frame-enemyShotFrame>20) interceptUntil=obs.frame+8;
    if (obs.frame>interceptUntil || !obs.incoming.empty() || obs.frame-enemyShotFrame<10) return move;

    // A charging tank can continue, brake, or steer away after seeing our
    // shell. Test interceptions on each frame of flight, including walls.
    constexpr int horizon=8, alternatives=6;
    std::array<std::array<Vec,horizon+1>,alternatives> tracks;
    for (int mode=0;mode<alternatives;++mode) {
        Pose opponent{enemyPos,obs.enemyHeading};
        tracks[mode][0]=enemyPos;
        for (int k=1;k<=horizon;++k) {
            double steer=0.0, drive=1.0;
            if (mode==1) steer=turnToward(opponent.angle,bearing(zcyPose.pos-opponent.pos));
            if (mode==2) drive=k==1 ? 1.0 : 0.0;
            if (mode==3 || mode==4) steer=k==1 ? 0.0 : (mode==3 ? 1.0 : -1.0);
            if (mode==5) steer=std::clamp(-enemyTurn/TURN_STEP,-1.0,1.0);
            opponent.angle-=steer*TURN_STEP;
            const Vec forward=unit(opponent.angle);
            const Vec end=opponent.pos+Vec(TANK_STEP*drive*forward.x(),TANK_STEP*drive*forward.y());
            for (const Vec& next : {end,Vec(end.x(),opponent.pos.y()),Vec(opponent.pos.x(),end.y())})
                if (free(next,zcyPose.pos)) { opponent.pos=next; break; }
            tracks[mode][k]=opponent.pos;
        }
    }
    const int ready=std::max(0,int(std::lround(obs.reload*10))-1);
    const int arrival=std::clamp(int(std::ceil((range-MUZZLE)/(1.2-recentEnemyMotion*axis))),1,horizon);
    const Vec side(-axis.y(),axis.x());
    const double zoneLimit=std::max(obs.zoneRadius-0.1,(zcyPose.pos-obs.zone).norm());
    const std::array<double,alternatives> weights{0.22,0.23,0.12,0.14,0.14,0.15};
    double best=-1e6, bestCoverage=0.0;
    const Pose original=advance(zcyPose,move.forward,move.turn);
    Action selected=move;
    for (int aim : {0,1,2,3,4,5}) {
        const Vec target=tracks[aim][arrival];
        const double turn=turnToward(zcyPose.angle,bearing(target-zcyPose.pos));
        for (double drive : {move.forward,1.0,0.0}) {
            const Pose p=advance(zcyPose,drive,turn);
            if (!checkFeasible(1,p,0.025) || (p.pos-obs.zone).norm()>zoneLimit+0.01) continue;
            const Vec ray=unit(p.angle);
            const double wallAt=wallContact(p.pos,ray,MUZZLE+horizon*1.2)-1e-6;
            double coverage=0.0;
            for (int mode=0;mode<alternatives;++mode) {
                for (int k=1;k<=horizon;++k) {
                    const double from=MUZZLE+(k-1)*1.2, to=std::min(wallAt,from+1.2);
                    if (from>to) break;
                    const Vec rel=tracks[mode][k]-p.pos;
                    const double along=std::clamp(rel*ray,from,to);
                    if (squared(rel-Vec(along*ray.x(),along*ray.y()))<0.39*0.39) {
                        coverage+=weights[mode]; break;
                    }
                }
            }
            const double error=std::abs(std::remainder(bearing(target-p.pos)-p.angle,360.0));
            const double score=16.0*coverage-0.055*error+0.65*((p.pos-original.pos)*axis)
                -0.2*std::abs((p.pos-original.pos)*side);
            if (score>best) {
                best=score; bestCoverage=coverage;
                selected={drive,turn,ready==0};
            }
        }
    }
    if (bestCoverage>=0.67 && ready<=3) return selected;
    // If the enemy will close during a reload, save a low-coverage shot
    // and face the entry line. A wall between both routes can still prevent it.
    const bool contactSoon=range<3.0+15*std::max(0.0,(ownVelocity-recentEnemyMotion)*axis);
    if (contactSoon && best>-1e5 && range<8.0 && lastClearLine==obs.frame && ready<=4) {
        selected.fire=bestCoverage>=0.42 && range<=4.3 && ready==0;
        return selected;
    }
    return move;
}

Action ZcyBot::takeContactShot(const Observation& obs, Action move) {
    const Vec line=enemyPos-zcyPose.pos;
    const double gap=line.norm();
    const int ready=std::max(0,int(std::lround(obs.reload*10))-1);
    if (gap<0.75 || gap>3.45 || ready>2) return move;

    // Build the target's legal next positions before our shot is visible,
    // then let it choose a new drive and turn after seeing the shot.
    auto stepEnemy=[&](Pose from, double drive, double turn) {
        return advance(from, drive, -turn, zcyPose.pos);
    };
    std::array<Pose,9> first;
    std::array<std::array<Vec,9>,9> second;
    size_t i=0;
    for (double steer : {-1.0,0.0,1.0}) for (double speed : {-1.0,0.0,1.0}) {
        first[i]=stepEnemy({enemyPos,obs.enemyHeading},speed,steer);
        size_t j=0;
        for (double nextSteer : {-1.0,0.0,1.0}) for (double drive : {-1.0,0.0,1.0})
            second[i][j++]=stepEnemy(first[i],drive,nextSteer).pos;
        ++i;
    }
    const Vec side(-line.y()/gap,line.x()/gap);
    const Pose original=advance(zcyPose,move.forward,move.turn);
    auto coverageAt=[&](const Pose& next) {
        const Vec ray=unit(next.angle);
        const double wallAt=wallContact(next.pos,ray,4.0);
        auto intersects=[&](Vec tank, int tick) {
            const double left=MUZZLE+1.2*(tick-1), right=std::min(wallAt-1e-6,left+1.2);
            if (right<left) return false;
            const Vec delta=tank-next.pos;
            const double along=std::clamp(delta*ray,left,right);
            return squared(delta-Vec(ray.x()*along,ray.y()*along))<0.415*0.415;
        };
        double coverage=0.0;
        for (size_t n=0;n<first.size();++n) {
            if (intersects(first[n].pos,1)) { coverage+=1.0; continue; }
            int catches=0;
            for (const Vec& future : second[n]) catches+=intersects(future,2);
            coverage+=catches==9 ? 1.0 : 0.35*catches/9.0;
        }
        return coverage/first.size();
    };
    const double originalCoverage=coverageAt(original);
    if (move.fire && ready==0 && originalCoverage>=0.995) return move;
    const double zoneLimit=std::max(obs.zoneRadius-0.10,(original.pos-obs.zone).norm());
    const bool nextSafe=checkFeasible(2,advance(original,move.forward,0.0),0.025);
    double best=-std::numeric_limits<double>::infinity(), bestCoverage=0.0;
    Action attack=move;
    for (double offset : {0.0,-0.15,0.15,-0.30,0.30}) {
        const double angle=bearing(line+Vec(side.x()*offset,side.y()*offset));
        const double turn=turnToward(zcyPose.angle,angle);
        for (double drive : {move.forward,1.0,0.0,-1.0}) {
            const Pose next=advance(zcyPose,drive,turn);
            if (!checkFeasible(1,next,0.025) || (next.pos-obs.zone).norm()>zoneLimit+1e-6) continue;
            if (nextSafe && !checkFeasible(2,advance(next,drive,0.0),0.025)) continue;
            const double coverage=coverageAt(next);
            const double error=std::abs(std::remainder(bearing(enemyPos-next.pos)-next.angle,360.0));
            const double value=22.0*coverage-0.035*error-0.18*std::abs(drive-move.forward);
            if (value>best) {
                best=value; bestCoverage=coverage;
                attack={drive,turn,ready==0};
            }
        }
    }
    if (bestCoverage>=0.82 && (!move.fire || bestCoverage>originalCoverage+0.07)) {
        if (ready==0 || obs.frame-enemyShotFrame<=10) return attack;
    }
    // At contact range the target can cross our nose before the hull can
    // turn through the last few degrees. Compare the shot now with the
    // next turn conditioned on each possible observed enemy position.
    if (gap>2.9 || bestCoverage>=0.82 || best<-1e5 || obs.frame-lastContactDelay<=2) return move;
    if (ready==0 && obs.selfHp<=10.0 && obs.frame-enemyShotFrame>=14 && move.fire) return move;
    const Pose aligned=advance(zcyPose,attack.forward,attack.turn);
    double nextWindow=0.0;
    for (size_t n=0;n<first.size();++n) {
        const Vec target=first[n].pos;
        const double steer=turnToward(aligned.angle,bearing(target-aligned.pos));
        const Pose next=advance(aligned,1.0,steer);
        if (!checkFeasible(2,next,0.025) || (next.pos-obs.zone).norm()>zoneLimit+0.01) continue;
        const Vec ray=unit(next.angle);
        int covered=0;
        for (const Vec& endpoint : second[n])
            covered+=clearShot(next.pos,ray,endpoint,1,HIT_RADIUS-0.015);
        nextWindow+=double(covered)/second[n].size();
    }
    nextWindow/=first.size();
    if (nextWindow>=0.79 && nextWindow>std::max(bestCoverage,originalCoverage)+0.15) {
        if (ready==0) lastContactDelay=obs.frame;
        attack.fire=false;
        return attack;
    }
    return move;
}

Action ZcyBot::crossBetweenShots(const Observation& obs, Action move) const {
    constexpr int horizon=12;
    const int since=obs.frame-closeRelease;
    const int until=std::max(1,15-since);
    const int ready=std::max(1,int(std::lround(obs.reload*10)));
    const Vec delta=enemyPos-zcyPose.pos;
    const double gap=delta.norm();
    if (since<7 || since>18 || gap<1.75 || gap>3.9 || ready+2<until ||
        (obs.enemyHp<=10.0 && move.fire && ready==1)) return move;
    if (std::abs(std::remainder(bearing(zcyPose.pos-enemyPos)-obs.enemyHeading,360.0))>
        TURN_STEP*(until+1)+12.0) return move;

    std::array<Vec,horizon+1> foe;
    foe[0]=enemyPos;
    for (int k=1;k<=horizon;++k) {
        const Vec next=foe[k-1]+recentEnemyMotion;
        foe[k]=k<=4 && free(next,zcyPose.pos) ? next : foe[k-1];
    }
    auto score=[&](double wing, double drive, int returnAt, bool baseline, Action& first) {
        std::array<Pose,horizon+1> route;
        route[0]=zcyPose;
        int firstOpportunity=horizon+4;
        double value=0.0;
        for (int k=1;k<=horizon;++k) {
            const Pose& last=route[k-1];
            const bool crossing=!baseline && k<returnAt;
            const double range=(foe[k]-last.pos).norm();
            const int flight=std::clamp(int(std::ceil((range-MUZZLE-0.2)/1.2)),1,4);
            const Vec target=foe[std::min(horizon,k+flight-1)];
            const double heading=bearing(target-last.pos)+(crossing ? wing : 0.0);
            double speed=crossing ? drive : (range>2.1 ? 1.0 : 0.0);
            double turn=turnToward(last.angle,heading);
            if (baseline && k==1) { speed=move.forward; turn=move.turn; }
            route[k]=advance(last,speed,turn);
            const Vec ray=unit(route[k].angle);
            const bool aimed=clearShot(route[k].pos,ray,target,flight+1,HIT_RADIUS-0.08);
            if (k>=ready && aimed) firstOpportunity=std::min(firstOpportunity,k);
            if (k==1) first={speed,turn,ready==1 && aimed};
            if (!checkFeasible(k,route[k],0.03)) value-=24.0;
            value-=3.4*std::max(0.0,(route[k].pos-obs.zone).norm()-obs.zoneRadius+0.12);
            value-=0.75*std::max(0.0,range-3.1)+0.75*std::max(0.0,1.35-range);
        }
        value-=1.20*std::max(0,firstOpportunity-ready);
        if (firstOpportunity<=horizon) value+=4.5;
        double risk=0.0;
        for (int fire=until;fire<=std::min(until+2,horizon-2);++fire) {
            const Vec source=foe[fire];
            const Vec observed=route[fire-1].pos;
            const Vec velocity=fire==1 ? ownVelocity : observed-route[fire-2].pos;
            const double flight=std::max(1.0,((observed-source).norm()-MUZZLE)/1.2);
            for (double factor : {0.0,0.85}) {
                const Vec target=observed+Vec(flight*factor*velocity.x(),flight*factor*velocity.y());
                const Vec ray=unit(bearing(target-source));
                const double wallAt=wallContact(source,ray,8.0);
                double clearance=1.0;
                for (int k=fire;k<=std::min(horizon,fire+4);++k) {
                    const double left=MUZZLE+1.2*(k-fire),right=std::min(left+1.2,wallAt-1e-6);
                    if (right<left) break;
                    const Vec rel=route[k].pos-source;
                    const double along=std::clamp(rel*ray,left,right);
                    clearance=std::min(clearance,(rel-Vec(ray.x()*along,ray.y()*along)).norm());
                }
                const double weight=(fire==until ? 1.0 : 0.68)*(factor==0 || centerShots==0 ? 1.0 : 0.55);
                risk=std::max(risk,weight*std::clamp((0.55-clearance)/0.22,0.0,1.0));
            }
        }
        return value-35.0*risk;
    };
    Action ignored;
    double best=score(0.0,0.0,0,true,ignored)+0.8;
    Action selected=move;
    for (double wing : {-100.0,-72.0,-48.0,48.0,72.0,100.0}) {
        for (double drive : {-1.0,1.0}) for (int resume : {until,until+1,until+2,until+3}) {
            Action candidate;
            const double value=score(wing,drive,resume,false,candidate);
            if (value>best) {best=value; selected=candidate;}
        }
    }
    return selected;
}

Action ZcyBot::faceDuringReload(const Observation& obs, Action move) const {
    constexpr int horizon=5;
    const int ready=std::max(0,int(std::lround(obs.reload*10))-1);
    const int due=std::max(0,14-(obs.frame-enemyShotFrame));
    const Vec line=enemyPos-zcyPose.pos;
    const double gap=line.norm();
    const Vec side(-line.y()/gap,line.x()/gap);
    const double direct=bearing(line);
    const double opponentError=std::abs(std::remainder(obs.enemyHeading-bearing(zcyPose.pos-enemyPos),360.0));
    const int flight=std::clamp(int(std::ceil((gap-MUZZLE-0.15)/1.2)),1,horizon);
    const double lateral=recentEnemyMotion*side;
    const double inf=std::numeric_limits<double>::infinity();

    // Both moves in a tick are simultaneous. Test the shot against staying
    // still, carrying the current motion, and changing drive in either direction.
    std::array<std::array<Vec,horizon>,7> targets;
    constexpr std::array<double,7> weights{2.0,2.0,1.2,1.2,1.0,1.0,1.5};
    for (int track=0;track<7;++track) {
        Vec p=enemyPos;
        for (int k=0;k<horizon;++k) {
            const double steer=track==4 ? -TURN_STEP : track==5 ? TURN_STEP : 0;
            const Vec heading=unit(obs.enemyHeading+steer*std::min(k+1,2));
            Vec step;
            if (track==1) step=recentEnemyMotion;
            if (track>=2 && track<=5) {
                const double drive=track==2 ? 1.0 : track==3 ? -1.0 :
                    (recentEnemyMotion*heading>=0.0 ? 1.0 : -1.0);
                step=Vec(drive*TANK_STEP*heading.x(),drive*TANK_STEP*heading.y());
            }
            if (track==6) step=Vec(-recentEnemyMotion.x(),-recentEnemyMotion.y());
            if (free(p+step,zcyPose.pos)) p=p+step;
            targets[track][k]=p;
        }
    }
    auto clearance=[&](Vec origin, Vec ray, double wallAt, Vec center, int tick) {
        const double start=MUZZLE+(tick-1)*1.2, end=std::min(start+1.2,wallAt-1e-6);
        if (end<start) return 4.0;
        const Vec delta=center-origin;
        const double along=std::clamp(delta*ray,start,end);
        return (delta-Vec(ray.x()*along,ray.y()*along)).norm();
    };
    const double swing=std::min(72.0,12.0*ready);
    const Vec lead=Vec(side.x()*lateral*flight,side.y()*lateral*flight);
    const double bestBearing=bearing(forecast[std::min(4,flight)-1]-zcyPose.pos);
    const double aimWindow=8.0+std::min(5,ready)*13.0;
    struct Response {
        std::array<Vec,horizon> positions;
        double weight, originalAim;
    };
    std::vector<Response> responses;
    const auto& now=motionSamples[obs.frame%motionSamples.size()];
    const Vec axis=line/gap;
    if (ready<=3) {
        for (const auto& old : motionSamples) {
            if (!old.fired || old.frame+horizon>=obs.frame || std::abs(old.range-gap)>2.2) continue;
            const double difference=0.4*std::abs(old.range-gap)+
                4.0*std::abs(old.lateralSpeed-now.lateralSpeed)+
                std::abs(old.headingSide-now.headingSide)+0.6*std::abs(old.headingForward-now.headingForward)+
                2.0*std::abs(old.radial-now.radial);
            if (difference>2.1) continue;
            const Vec oldAxis(old.side.y(),-old.side.x());
            Response response;
            response.weight=1.0/((0.5+difference)*(0.5+difference));
            response.originalAim=old.aimOffset*old.mirror*now.mirror;
            for (int k=1;k<=horizon;++k) {
                const auto& later=motionSamples[(old.frame+k)%motionSamples.size()];
                if (later.frame!=old.frame+k) { response.weight=0.0; break; }
                const Vec travelled=later.position-old.position;
                const double along=travelled*oldAxis;
                const double across=(travelled*old.side)*old.mirror*now.mirror;
                response.positions[k-1]=enemyPos+
                    Vec(axis.x()*along+side.x()*across,axis.y()*along+side.y()*across);
            }
            if (response.weight>0.0) responses.push_back(response);
        }
    }
    std::vector<double> angles{direct,bestBearing,bearing(line+lead),bearing(line-lead),
                              zcyPose.angle-TURN_STEP*move.turn,direct-swing,direct+swing};
    if (responses.size()>=2) {
        for (double offset : {-0.72,-0.48,-0.24,0.24,0.48,0.72})
            angles.push_back(bearing(line+Vec(side.x()*offset,side.y()*offset)));
    }
    double best=-inf;
    Action selected=move;
    for (double angle : angles) {
        const double turn=turnToward(zcyPose.angle,angle);
        for (double drive : {-1.0,0.0,1.0}) {
            std::array<Pose,horizon+1> route;
            route[0]=zcyPose;
            route[1]=advance(zcyPose,drive,turn);
            for (int k=2;k<=horizon;++k)
                route[k]=advance(route[k-1],drive,turnToward(route[k-1].angle,angle));
            const Vec ray=unit(route[1].angle);
            const double wallAt=wallContact(route[1].pos,ray,9.0);
            double coverage=0.0;
            for (int n=0;n<7;++n) {
                double miss=inf;
                for (int k=1;k<=horizon;++k)
                    miss=std::min(miss,clearance(route[1].pos,ray,wallAt,targets[n][k-1],k));
                coverage+=weights[n]*std::clamp((HIT_RADIUS+0.015-miss)/0.14,0.0,1.0);
            }
            coverage/=9.9;
            if (responses.size()>=2 && ray*axis>0.5) {
                const double rangeOnAxis=(enemyPos-route[1].pos)*axis;
                const double aimOffset=(route[1].pos-zcyPose.pos)*side+
                    rangeOnAxis*(ray*side)/(ray*axis);
                double hits=0.0, support=0.0;
                for (const Response& response : responses) {
                    // Dodging can depend on where we shot. Similar launch
                    // angles carry more weight than counterfactual ones.
                    const double weight=response.weight/
                        (1.0+1.3*std::abs(aimOffset-response.originalAim));
                    double miss=inf;
                    for (int k=1;k<=horizon;++k)
                        miss=std::min(miss,clearance(route[1].pos,ray,wallAt,response.positions[k-1],k));
                    hits+=weight*std::clamp((HIT_RADIUS-miss)/0.16,0.0,1.0);
                    support+=weight;
                }
                coverage=(1.5*coverage+hits)/(1.5+support);
            }
            const double nextError=std::abs(std::remainder(
                bearing(targets[1][0]-route[1].pos)-route[1].angle,360.0));
            double value=-0.70*std::max(0.0,nextError-aimWindow);
            value+=coverage*(ready==0 ? 32.0 : ready<=3 ? 12.0 : 2.0);
            const bool fire=ready==0 && coverage>0.33;
            const double preferred=ready<=3 ? 1.95 : 2.65;
            value-=2.6*std::abs((targets[1][2]-route[3].pos).norm()-preferred);
            for (int k=1;k<=horizon;++k) {
                if (!checkFeasible(k,route[k],0.025)) value-=25.0/(0.5+k*0.5);
                value-=3.5*std::max(0.0,(route[k].pos-obs.zone).norm()-obs.zoneRadius+0.15);
            }
            if (due<=2 && opponentError<42.0+due*TURN_STEP) {
                // Every possible enemy shot is aimed using positions from before
                // that move. This rewards crossing its line during the reload.
                const Vec source=targets[1][due];
                const Vec old=route[due].pos;
                const Vec velocity=due==0 ? ownVelocity : old-route[due-1].pos;
                for (double factor : {0.0,0.8}) {
                    const Vec aim=old+Vec(velocity.x()*flight*factor,velocity.y()*flight*factor);
                    const Vec direction=unit(bearing(aim-source));
                    const double stop=wallContact(source,direction,8.0);
                    double margin=1.0;
                    for (int k=due+1;k<=horizon;++k)
                        margin=std::min(margin,clearance(source,direction,stop,route[k].pos,k-due));
                    const double weight=factor==0.0 ? 1.0 : 0.65;
                    value-=weight*13.0*std::clamp((0.53-margin)/0.24,0.0,1.0);
                }
            }
            value+=0.18*(turn==move.turn)+0.12*(drive==move.forward);
            if (value>best) {best=value; selected={drive,turn,fire};}
        }
    }
    return selected;
}

Action ZcyBot::aimAtReversal(const Observation& obs, Action move) const {
    const auto& now = motionSamples[obs.frame % motionSamples.size()];
    if (now.frame != obs.frame || now.range < 1.35 || now.range > 6.0 ||
        obs.reload > 0.2 || !lateralRuns || now.lateralSpeed < 0.055 ||
        std::abs(now.headingSide) < 0.30 || lastClearLine != obs.frame) return move;

    // Compare the lateral landing positions of our confirmed shots in this game.
    // Mirror right and left passes so that a reversal has the same sign on either side.
    constexpr std::array<double, 7> factors{-1.15, -0.85, -0.60, -0.30, 0.0, 0.45, 0.9};
    std::array<double, factors.size()> votes{};
    int reversals = 0;
    for (const MotionSample& old : motionSamples) {
        if (!old.fired || old.range < 1.25 || old.range > 6.25 || old.lateralSpeed < 0.045 ||
            std::abs(old.headingSide) < 0.3) continue;
        const int flight = std::clamp(int(std::ceil((old.range - MUZZLE - 0.15) /
                                             (1.2 - old.radial))), 1, 6);
        const int arrive = old.frame + flight;
        if (arrive > obs.frame) continue;
        const auto& later = motionSamples[arrive % motionSamples.size()];
        if (later.frame != arrive) continue;
        const double travel = ((later.position - old.position) * old.side) * old.mirror;
        if (travel < -0.12) ++reversals;
        const double weight = 1.0 / (1.0 + 0.25 * std::abs(old.range - now.range) +
            3.0 * std::abs(old.lateralSpeed - now.lateralSpeed) +
            std::abs(old.headingSide - now.headingSide));
        for (size_t j = 0; j < factors.size(); ++j) {
            const double miss = std::abs(travel - flight * old.lateralSpeed * factors[j]);
            votes[j] += weight * std::clamp((HIT_RADIUS - miss) / 0.24, 0.0, 1.0);
        }
    }
    if (reversals == 0 && shotsSinceHit < 2) return move;
    const int flight = std::clamp(int(std::ceil((now.range - MUZZLE - 0.15) /
                                         (1.2 - now.radial))), 1, 6);
    size_t best = 0;
    double bestScore = -1.0;
    for (size_t j = 0; j < factors.size(); ++j) {
        const double score = votes[j] + 0.32 * (1.0 - std::abs(factors[j] + 0.55));
        if (score > bestScore) { bestScore = score; best = j; }
    }
    const Vec axis = (enemyPos - zcyPose.pos) / now.range;
    const double across = factors[best] * now.lateralSpeed * now.mirror * flight;
    const double along = 0.5 * now.radial * flight;
    const Vec target = enemyPos + Vec(axis.x()*along + now.side.x()*across,
                                      axis.y()*along + now.side.y()*across);
    if (!free(target,zcyPose.pos)) return move;
    const double turn = turnToward(zcyPose.angle,bearing(target-zcyPose.pos));
    Pose candidate = advance(zcyPose,move.forward,turn);
    const Vec ray = unit(candidate.angle);
    if (!clearShot(candidate.pos,ray,target,flight+1,HIT_RADIUS-0.10)) return move;
    const Pose original = advance(zcyPose,move.forward,move.turn);
    if ((candidate.pos-obs.zone).norm() > std::max(obs.zoneRadius-0.15,(original.pos-obs.zone).norm()))
        return move;
    Pose baseline = original;
    for (int tick = 1; tick <= flight && !paths.empty(); ++tick) {
        if (!checkFeasible(tick,candidate,0.025) && checkFeasible(tick,baseline,0.025)) return move;
        candidate = advance(candidate,move.forward,0.0);
        baseline = advance(baseline,move.forward,0.0);
    }
    return {move.forward,turn,obs.reload<=0.1};
}

Action ZcyBot::selectAction(const Observation& obs) {
    if (!obs.enemyAlive) return {};
    const int span=obs.frame-previousFrame;
    const Vec motion=previousFrame>=0 && span>0 && span<=3 ? (obs.enemy-enemyPos)/span : Vec();
    plannedSkirmish=false;
    Action action=planAction(obs);
    const double gap=(obs.enemy-obs.self.pos).norm();
    if (span == 1 && obs.reload >= 1.49) ++shotsSinceHit;
    if (lastDamageFrame == obs.frame) shotsSinceHit = 0;
    if (separateShots(obs,motion,action)) return action;
    if (shotsSinceHit >= 3 && lateralRuns >= 3 && gap < 11.0)
        pursueUntil = obs.frame + 65;
    if (obs.frame <= pursueUntil && !headingForZone && obs.frame == lastClearLine && gap < 11.0)
        return closeOnEvader(obs, motion, action);
    if (!paths.empty() && rangedContact>=0 && (lateralRuns<7 || stationaryFrames>=12) && gap>=6.5)
        return clearIncomingLine(obs,action,motion);
    if (!action.fire && obs.reload>0.1 && obs.reload<=0.3 && stationaryFrames>=6 &&
        gap>=6.5 && (lateralRuns<7 || stationaryFrames>=15)) {
        // Repeating a lined-up fire command during the last two reload ticks lets
        // the server fire on time if it has to reuse the preceding action.
        const Pose next=advance(zcyPose,action.forward,action.turn);
        const Vec ray=unit(next.angle);
        const Vec start=next.pos+Vec(MUZZLE*ray.x(),MUZZLE*ray.y());
        if (onPath(rayPath({start,ray,40.0},int(std::ceil(gap/1.2))+3),enemyPos))
            return {action.forward,action.turn,true};
    }
    if (plannedSkirmish) return guardShot(obs,motion,action);
    const double contactRange = rangedContact<0 ? 4.25 : 3.25;
    if (gap>=contactRange || obs.reload>0.1) contactReadyStart=-1;
    else if (contactReadyStart<0) contactReadyStart=obs.frame;
    const int maxHold = rangedContact<0 ? 5 : 20;
    const bool overdue=contactReadyStart>=0 && obs.frame-contactReadyStart>=maxHold;
    if (headingForZone && rangedContact>=0) return guardShot(obs,motion,action);
    if (crossingBeforeEnemyShot(obs) && !action.fire) return guardShot(obs,motion,action);
    if (rangedContact>=0 || overdue) return guardShot(obs,motion,closeShot(obs,action,motion));
    if (rangedContact<0 && obs.selfHp<=90 && obs.frame-lastCloseHit<=45 && gap<3.6)
        return guardShot(obs,motion,action);
    return action;
}

Action ZcyBot::planAction(const Observation& obs) {
    if (!obs.enemyAlive) return {};
    if (obs.reload > 0.1) loadedSince = -1;
    else if (loadedSince < 0) loadedSince = obs.frame;
    const bool waitingForShot = loadedSince >= 0 && obs.frame - loadedSince >= 6;
    const int span = obs.frame - previousFrame;
    observeCornerShot(obs, span);
    if (span == 1 && previousFrame >= 0 && obs.reload > 1.49) {
        // The observed reload confirms that the server applied the shot.
        auto& previous = motionSamples[previousFrame % motionSamples.size()];
        const Vec line = previous.position - zcyPose.pos;
        if (previous.frame == previousFrame && line.norm() > 0.1) {
            const Vec axis = line / line.norm();
            const Vec ray = unit(obs.self.angle);
            previous.fired = ray * axis > 0.5;
            if (previous.fired)
                previous.aimOffset = (obs.self.pos-zcyPose.pos)*previous.side +
                    ((previous.position-obs.self.pos)*axis)*(ray*previous.side)/(ray*axis);
        }
    }
    paths.clear();
    for (const Shell& shell : obs.incoming) paths.push_back(trace(shell, DODGE_FRAMES, false));
    threat=nullptr;
    const Vec positionBeforeShot=zcyPose.pos;
    const Vec velocityBeforeShot=ownVelocity;
    ownVelocity = previousFrame >= 0 && span > 0 && span <= 3 ? (obs.self.pos - zcyPose.pos) / span : Vec();
    zcyPose = obs.self;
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
    const bool dealtDamage = previousEnemyHp - obs.enemyHp > 5.0 && previousFrame >= 0;
    if (dealtDamage) lastDamageFrame = obs.frame;
    previousEnemyHp = obs.enemyHp;
    // A newly fired shell has travelled six substeps from the muzzle in the latest snapshot.
    for (const Shell& shell : obs.incoming) {
        const Vec fromEnemy = shell.pos - obs.enemy;
        const double along = fromEnemy * shell.direction;
        if (std::abs(along - (MUZZLE + SUBSTEPS * SHELL_STEP)) < 0.025 &&
            std::abs(fromEnemy.cross(shell.direction)) < 0.025) {
            enemyShotFrame = obs.frame;
            const Vec line=positionBeforeShot-obs.enemy;
            const double gap=line.norm();
            if (span == 1 && previousFrame >= 1 && gap >= 1.25 && gap <= 7.0 && line * shell.direction > 0) {
                const double miss = std::abs(line.cross(shell.direction));
                if (miss < 0.27) centerShots = std::min(8, centerShots + 1);
                if (miss > 0.48) centerShots = std::max(0, centerShots - 2);
            }
            if (!observedLead && obs.frame<=55 && previousFrame>=1 && span==1 && gap>10.0) {
                const double radial=velocityBeforeShot*(line/gap);
                const double lead=std::min(24.0,1.08*(gap-MUZZLE)/(1.2-radial));
                const Vec projected(line.x()+lead*velocityBeforeShot.x(),line.y()+lead*velocityBeforeShot.y());
                const double directMiss=std::abs(line.cross(shell.direction));
                const double leadMiss=std::abs(projected.cross(shell.direction));
                if (line*shell.direction>0 && directMiss>0.70 && leadMiss<std::min(0.40,0.5*directMiss))
                    observedLead=true;
            }
        }
    }
    if (span == 1 && previousSelfHp - obs.selfHp > 5 && (obs.enemy-obs.self.pos).norm() < 4.0) {
        lastCloseHit = obs.frame;
        if (obs.frame-enemyShotFrame >= 15 && (obs.enemy-obs.self.pos).norm() < 3.0)
            enemyShotFrame = obs.frame;
    }
    previousSelfHp = obs.selfHp;
    enemyTurn = previousFrame >= 0 && span > 0 && span <= 3 ? std::remainder(obs.enemyHeading - previousEnemyHeading, 360.0) / span : 0.0;
    previousEnemyHeading = obs.enemyHeading;
    previousFrame = obs.frame;
    enemyPos = obs.enemy;
    Vec toEnemy = enemyPos - zcyPose.pos;
    const double distance = toEnemy.norm();
    const Vec direction = unit(bearing(toEnemy));
    Vec muzzle = zcyPose.pos + Vec(MUZZLE * direction.x(), MUZZLE * direction.y());
    const double unlimited = std::numeric_limits<double>::infinity();
    const int flight = int(std::ceil(distance / (SHELL_STEP * SUBSTEPS))) + 1;
    bool clear = onPath(rayPath({muzzle, direction, unlimited}, flight), enemyPos);
    if (clear) lastClearLine = obs.frame;
    const int arrival = std::max(1, int(std::ceil((distance - MUZZLE) / (SHELL_STEP * SUBSTEPS))));
    const Vec sideways(-direction.y(), direction.x());
    const int slot = obs.frame % 3;
    const Vec recentMotion = historyFrames[slot] == obs.frame - 3 ? (enemyPos - enemyHistory[slot]) / 3.0 : motion;
    recentEnemyMotion = recentMotion;
    enemyHistory[slot] = enemyPos;
    historyFrames[slot] = obs.frame;
    if (dealtDamage && distance >= 6.5) lastRangedHit = obs.frame;
    const Vec observedHeading=unit(obs.enemyHeading);
    const double forwardSpeed=motion*observedHeading;
    if (matchType == MatchType::Unspecified) {
        // A room or ladder label in a saved replay may be absent in the live
        // process. Switch only on driving patterns visible in successive observations.
        const bool pursuit = span == 1 && distance > 1.25 && distance < 4.2 && forwardSpeed > 0.18 &&
            std::abs(std::remainder(bearing(zcyPose.pos - enemyPos) - obs.enemyHeading, 360.0)) < 22.0;
        pursuingTicks = pursuit ? pursuingTicks + 1 : 0;
        const bool straightTrack = span == 1 && std::abs(motion.x()) > 0.016 && std::abs(motion.y()) > 0.016 &&
            std::abs(motion.cross(observedHeading)) < 0.013;
        if (straightTrack && forwardSpeed < -0.045 && forwardSpeed > -0.205) ++partialReverseTicks;
        if (straightTrack && std::abs(enemyTurn) < 0.2 && std::abs(forwardSpeed) > 0.04 &&
            std::abs(forwardSpeed) < 0.22) ++partialStraightTicks;
        if (obs.frame <= 75) {
            if (obs.frame <= 15 && enemyShotFrame == obs.frame) earlyRelease = true;
            const bool curve = span == 1 && forwardSpeed > 0.203 && std::abs(enemyTurn) > 0.25 &&
                std::abs(enemyTurn) < 8.0;
            const int sign = curve ? (enemyTurn > 0 ? 1 : -1) : 0;
            if (curve) ++openingCurves;
            if (sign * lastCurve < 0) ++curveReversals;
            lastCurve = sign;
        }
        if (pursuingTicks >= 8 || partialReverseTicks >= 12 || partialStraightTicks >= 4 ||
            openingCurves >= 32 || (earlyRelease && openingCurves >= 12 && curveReversals >= 1))
            matchType = MatchType::Ladder;
    }
    const bool measuredThrottle=span==1 && forwardSpeed>0.035 && forwardSpeed<0.216 &&
                                std::abs(motion.cross(observedHeading))<0.006;
    slowApproachFrames=measuredThrottle ? slowApproachFrames+1 : 0;
    // The observed turn and travel distinguish a throttled turn from a full-speed
    // move that slid along a wall. This is also visible after a missed opening frame.
    const bool throttledTurn = span == 1 && std::abs(enemyTurn) > 17.6 &&
        forwardSpeed > 0.145 && forwardSpeed < 0.218 &&
        std::abs(motion.cross(observedHeading)) < 0.006 &&
        std::abs(motion.x()) > 0.01 && std::abs(motion.y()) > 0.01;
    if (throttledTurn) {
        if (rangedContact < 0) rangedContact = obs.frame;
        lateralRuns = std::max(lateralRuns, 7);
    }
    if (span==1 && distance<20 && motion.norm()>0.218 && std::abs(motion*sideways)>0.125)
        lateralRuns=std::min(30,lateralRuns+1);
    // A tank that follows a line behind a wall can reach us before its first shot.
    // Recognize the sustained straight approach while there is still room to withdraw.
    if (rangedContact<0 && obs.frame<=70 && enemyShotFrame<0) {
        if (span!=1) openingMoves.fill(0);
        const double rotation=std::abs(enemyTurn);
        const bool fullForward=forwardSpeed>0.21 && std::abs(motion.cross(observedHeading))<0.014;
        openingMoves[obs.frame%openingMoves.size()] = (fullForward ? 1 : 0) | (rotation<0.24 ? 2 : 0) |
                                                     (rotation>2.5 && rotation<16.0 ? 4 : 0);
        if (obs.frame>=16 && distance<20.0) {
            int forward=0, straight=0, steering=0;
            for (const auto step:openingMoves) {
                forward+=bool(step&1);straight+=bool(step&2);steering+=bool(step&4);
            }
            if (forward>=13 && straight>=14 && steering>=1) rangedContact=obs.frame;
        }
    }
    if (rangedContact<0 && ((enemyShotFrame==obs.frame && obs.frame<=12) || slowApproachFrames>=3))
        rangedContact=obs.frame;
    // Some opponents fire from cover without an observable throttled turn. Use
    // their measured lead line before committing to a point-blank exchange.
    if (rangedContact<0 && observedLead && (distance<12.0 || obs.frame>=55)) {
        rangedContact=obs.frame;
        lateralRuns=std::max(lateralRuns,7);
    }
    const double radialSpeed = motion * direction;
    const double lateralSpeed = motion * sideways;
    const Vec enemyAxis = unit(obs.enemyHeading);
    const double mirror = std::abs(lateralSpeed) > 0.035 ? std::copysign(1.0, lateralSpeed) :
                          (enemyAxis * sideways < 0 ? -1.0 : 1.0);
    auto& sample = motionSamples[obs.frame % motionSamples.size()];
    sample = {obs.frame, distance, lateralSpeed * mirror, (recentMotion * sideways) * mirror,
              radialSpeed, (enemyAxis * sideways) * mirror, enemyAxis * direction, mirror, enemyPos, sideways, false};
    sample.enemyDrive = std::clamp(motion * enemyAxis / TANK_STEP, -1.0, 1.0);
    sample.enemySteer = std::clamp(-enemyTurn / TURN_STEP, -1.0, 1.0);
    sample.enemyReady = std::clamp(15 - (obs.frame - enemyShotFrame), 0, 15);
    sample.ourReady = int(std::lround(obs.reload * 10));
    const auto& earlier = motionSamples[(obs.frame + motionSamples.size() - 1) % motionSamples.size()];
    sample.driveRun = earlier.frame == obs.frame - 1 && earlier.enemyDrive * sample.enemyDrive > 0.08 ?
        std::min(12, earlier.driveRun + 1) : 1;
    const double shellSpeed = SUBSTEPS * SHELL_STEP;
    const int travelFrames = std::max(1, int(std::ceil((distance - MUZZLE - 0.15) / (shellSpeed - radialSpeed))));
    const double projectedTravel = lateralSpeed * travelFrames;
    if (clear && distance < 12 && span == 1)
        meanLateralSpeed += 0.08 * (std::abs(lateralSpeed) - meanLateralSpeed);
    if (obs.reload > 1.4) selfShotFrame=obs.frame;
    if (distance < 10) predictMotion(obs,motion);
    const bool trackAim = distance >= 2 && distance < 8 && std::abs(projectedTravel) > 0.15;
    const size_t speedBand = std::abs(lateralSpeed) > 0.14 ? 1 : 0;
    const auto& aimScores = aimScoresBySpeed[speedBand];
    Vec target = enemyPos;
    Action action;
    const double zoneMargin = obs.zoneRadius - (zcyPose.pos - obs.zone).norm();
    const double centerDistance = (zcyPose.pos - obs.zone).norm();
    const bool reachedInnerZone = rangedContact>=0 && centerDistance<2.15 &&
        zoneMargin>0.65;
    if (headingForZone && ((zcyPose.pos-zoneGoal).norm()<0.48 || reachedInnerZone))
        headingForZone=false;
    const bool shrinkingDuel = rangedContact >= 0 && lateralRuns >= 7 &&
        obs.zoneRadius < 16.0 && centerDistance > 3.2 && zoneMargin < 5.7;
    if (!headingForZone && centerDistance > 2.7 && (shrinkingDuel || zoneMargin < 1.3 ||
        (obs.zoneRadius < 19.99 && zoneMargin < 4.2))) {
        zoneGoal = safeZoneGoal(obs);
        headingForZone = true;
    }
    const bool returning = headingForZone || zoneMargin < 0.45;
    // Aim at an opening if the moving opponent can reach it before a shell arrives.
    if (!clear && distance < 18 && edgeAim(zcyPose.pos, enemyPos, target)) clear = true;
    if (!clear && distance < 25) {
        const Vec axis = unit(obs.enemyHeading);
        const double sign = motion * axis < 0 ? -1.0 : 1.0;
        for (const Vec& velocity : {motion, Vec(sign * TANK_STEP * axis.x(), sign * TANK_STEP * axis.y()),
                                    Vec(-sign * TANK_STEP * axis.x(), -sign * TANK_STEP * axis.y())}) {
            if (velocity.norm() < 0.04) continue;
            Vec future = enemyPos;
            for (int i = 0; i < std::min(travelFrames + 1, 11); ++i) {
                Vec next = future + velocity;
                if (!free(next, zcyPose.pos)) break;
                future = next;
                if (i + 2 < std::min(travelFrames, 10)) continue;
                const Vec ray = unit(bearing(future - zcyPose.pos));
                const Vec origin = zcyPose.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
                if (onPath(rayPath({origin, ray, unlimited}, flight + 1), future)) {
                    target = future;
                    clear = true;
                    break;
                }
            }
            if (clear) break;
        }
    }
    // Start from a reachable cell with a view of the opponent. Re-evaluate the
    // lane as the target travels instead of committing to a direction at spawn.
    if (clear || enemyShotFrame >= 0 || !obs.incoming.empty()) madeContact = true;
    if (!madeContact && !returning && distance > 6.0) {
        return approach(firingPosition(obs,6.0));
    }
    const int sinceShot = obs.frame - enemyShotFrame;
    const bool pressing = clear && !returning && missScore >= 2 && distance < 8.5 &&
                          (sinceShot < 10 || unit(obs.enemyHeading) * direction > -0.82 || distance > 4.0);
    if (returning) {
        action = approach(headingForZone ? zoneGoal : obs.zone);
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
            double nextAim = bearing(predicted - zcyPose.pos);
            Vec ray = unit(nextAim);
            Vec start = zcyPose.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
            if (onPath(rayPath({start, ray, unlimited}, flight), predicted)) {
                target = predicted;
            }
        }
        action.turn = turnToward(zcyPose.angle, bearing(target - zcyPose.pos));
        double afterTurn = zcyPose.angle - action.turn * TURN_STEP;
        Vec firedDirection = unit(afterTurn);
        Vec start = zcyPose.pos + Vec(MUZZLE * firedDirection.x(), MUZZLE * firedDirection.y());
        action.fire = obs.reload <= 0.1 && onPath(rayPath({start, firedDirection, unlimited}, flight), target);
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
            const double turn = turnToward(zcyPose.angle, bearing(toEnemy) + orbitSign * angle);
            const Vec dir = unit(zcyPose.angle - turn * TURN_STEP);
            if (!free(zcyPose.pos + Vec(dir.x() * TANK_STEP, dir.y() * TANK_STEP))) orbitSign *= -1;
            action = {1, turn, false};
        }
    }
    // Back out of close quarters without first turning the front of the tank toward the enemy.
    if (!returning && distance < 4.7 && missScore == 0 && (stationaryFrames >= 6 || (!clear && distance < 3.6)) &&
        (sinceShot < 9 || distance < 3.6)) {
        const double away = bearing(zcyPose.pos - enemyPos);
        const double difference = std::remainder(away - zcyPose.angle, 360.0);
        const double speed = std::abs(difference) < 90 ? 1 : -1;
        const double turn = turnToward(zcyPose.angle, speed > 0 ? away : away + 180);
        const Pose next = advance(zcyPose, speed, turn);
        if ((next.pos - enemyPos).norm() > distance + 0.03)
            action = {speed, turn, action.fire && std::abs(turn - action.turn) < 0.02};
    }
    if (!returning && clear && distance < 4.6 && sinceShot >= 9 &&
        std::abs(std::remainder(obs.enemyHeading - bearing(zcyPose.pos - enemyPos), 360.0)) < 95) {
        action = evadeBeforeShot(obs, direction, sideways, action);
    }
    auto aimAndFire = [&](Action move) {
        move.fire = false;
        if (!clear || (obs.reload > 0.55 && !pressing)) return move;
        const bool ready = obs.reload <= 0.1;
        const Pose planned = advance(zcyPose, move.forward, move.turn);
        if (distance >= 7.0 && !paths.empty()) {
            const Vec ray = unit(planned.angle);
            const Vec start = planned.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
            const double miss = std::abs((target - start).cross(ray));
            const bool centred = loadedSince < 0 || obs.frame - loadedSince >= 2 || miss < 0.19;
            const bool linedUp = centred && onPath(rayPath({start, ray, unlimited}, flight + 1), target);
            move.fire = ready && linedUp;
            return move;
        }
        const double turn = turnToward(zcyPose.angle, bearing(target - planned.pos));
        const bool threatened = distance < 4.5 && sinceShot >= 9 &&
                                unit(obs.enemyHeading) * direction < -0.88;
        Action best = move;
        double bestScore = -std::numeric_limits<double>::infinity();
        // Compare the planned dodge with aiming while advancing, reversing or braking.
        for (const Action& test : {move, Action{move.forward, turn}, Action{-1, turn},
                                  Action{1, turn}, Action{0, turn}}) {
            const Pose next = advance(zcyPose, test.forward, test.turn);
            const Vec ray = unit(next.angle);
            const Vec start = next.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
            const double miss = std::abs((target - start).cross(ray));
            const bool centred = loadedSince < 0 || obs.frame - loadedSince >= 2 ||
                                 miss < (distance < 4 ? 0.16 : 0.19);
            const bool linedUp = centred && onPath(rayPath({start, ray, unlimited}, flight + 1), target);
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
            if (distance >= 2.0 && distance <= 10) hitDeadline = obs.frame + arrival + 2;
            if (trackAim) lastShot = {obs.frame + travelFrames, enemyPos, sideways, projectedTravel, speedBand};
        }
        return best;
    };
    if (returning) {
        // Finish a low-HP opponent inside the zone while it is safe to turn.
        // A route waypoint can point away from a target less than one cell away.
        const int remainingShots=int(std::ceil(obs.enemyHp/10.0));
        const double shotTicks=15.0*std::max(0,remainingShots-1)+10.0*obs.reload+6.0;
        const double radiusAtFinish=std::max(3.0,obs.zoneRadius-shotTicks*17.0/350.0);
        if ((remainingShots==1 || (rangedContact>=0 && lateralRuns>=7 && remainingShots<=4)) &&
            obs.reload<=0.4 &&
            distance<5.1 && centerDistance+0.60<radiusAtFinish) {
            Vec open;
            if (stationaryFrames>=3 && cornerShot(obs,action)) return action;
            const bool hasOpening = stationaryFrames >= 3
                ? safeEdgeAim(zcyPose.pos,enemyPos,open)
                : edgeAim(zcyPose.pos,enemyPos,open);
            if (hasOpening) {
                const double flightFrames=std::clamp((distance-MUZZLE)/1.2,0.7,3.0);
                const Vec expected(enemyPos.x()+motion.x()*flightFrames,enemyPos.y()+motion.y()*flightFrames);
                if (open==enemyPos && free(expected,zcyPose.pos)) open=expected;
                const double turn=turnToward(zcyPose.angle,bearing(open-zcyPose.pos));
                const Vec ray=unit(zcyPose.angle-turn*TURN_STEP);
                const Vec start(zcyPose.pos.x()+MUZZLE*ray.x(),zcyPose.pos.y()+MUZZLE*ray.y());
                const bool hit=onPath(rayPath({start,ray,unlimited},flight+2),open);
                const Action track{0,turn,obs.reload<=0.1 && hit};
                return closeShot(obs,track,motion);
            }
        }
        // Once committed to the zone route, only a shell that crosses it warrants a detour.
        Pose along = zcyPose;
        for (int k=1; k<=7 && !paths.empty(); ++k) {
            along = advance(along,action.forward,k==1 ? action.turn : 0.0);
            if (!checkFeasible(k,along)) {action=evadeIncoming(obs,action,8);break;}
        }
        const Pose next = advance(zcyPose, action.forward, action.turn);
        const Vec ray = unit(next.angle);
        const Vec muzzle = next.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
        action.fire = obs.reload <= 0.1 && onPath(rayPath({muzzle, ray, unlimited}, flight + 1), target);
        return action;
    }
    if (rangedContact>=0) {
        const bool mobile=lateralRuns>=7;
        const bool longShotsWork=obs.frame-std::max(rangedContact,lastRangedHit)<55 ||
                                 stationaryFrames>=4 || slowApproachFrames>=4;
        const double preferred=mobile && obs.frame-rangedContact>42 ? 4.05 : (longShotsWork ? 7.5 : 5.8);
        Vec opening;
        const bool seeTarget = stationaryFrames >= 3
            ? safeEdgeAim(zcyPose.pos,enemyPos,opening)
            : edgeAim(zcyPose.pos,enemyPos,opening);
        if (mobile && obs.selfHp >= 90.0 && obs.selfHp-obs.enemyHp >= 10.0 &&
            distance > 3.4 && distance < 9.0 && obs.frame-lastClearLine >= 9 &&
            obs.frame-std::max(rangedContact,lastDamageFrame) >= 65) {
            const Vec flank = firingPosition(obs,3.8,true);
            if ((flank-zcyPose.pos).norm() > 0.45) {
                const Action travel = approach(flank);
                Pose next = zcyPose;
                for (int k=1; k<=8 && !paths.empty(); ++k) {
                    next=advance(next,travel.forward,k==1 ? travel.turn : 0.0);
                    if (!checkFeasible(k,next)) return evadeIncoming(obs,travel,8);
                }
                return travel;
            }
        }
        Action corner;
        if (mobile && cornerShot(obs,corner)) return corner;
        if (seeTarget) {
            const double hostileAim=std::abs(std::remainder(bearing(zcyPose.pos-enemyPos)-obs.enemyHeading,360.0));
            const bool imminent=mobile && distance<5.5 && hostileAim<42 &&
                obs.frame-enemyShotFrame>=9 && obs.frame-enemyShotFrame<=22;
            if (stationaryFrames>=4 && distance<9.0 && !imminent) return rangedDuel(obs,motion,9.5);
            if (mobile && distance<9.5) {
                plannedSkirmish=true;
                return skirmish(obs,motion);
            }
            const Action pursuit=rangedDuel(obs,motion,preferred);
            return pursuit;
        }
        const Action travel=approach(firingPosition(obs,preferred));
        Pose next=zcyPose;
        for (int k=1; k<=10 && !paths.empty(); ++k) {
            next=advance(next,travel.forward,k==1 ? travel.turn : 0.0);
            if (!checkFeasible(k,next)) return evadeIncoming(obs,travel,11);
        }
        return travel;
    }
    if (clear && distance >= 7.0 && stationaryFrames >= 6 && lateralRuns < 7)
        return rangedDuel(obs, motion, 9.0);
    if (clear && distance >= 7.0 && !returning && !paths.empty()) {
        Action dodge = evadeIncoming(obs, action, 10);
        const Pose next = advance(zcyPose, dodge.forward, dodge.turn);
        const Vec ray = unit(next.angle);
        const Vec muzzle = next.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
        dodge.fire = obs.reload <= 0.1 && onPath(rayPath({muzzle, ray, unlimited}, flight+1), target);
        return dodge;
    }
    if (clear && !returning && distance < 7.0) return fightClose(obs, motion, action);
    if (distance >= 7.0 && !paths.empty()) return aimAndFire(evadeIncoming(obs, action, 9));
    if (distance < 4.9 && !paths.empty()) return aimAndFire(evadeIncoming(obs, action));
    threat = nullptr;
    size_t first = DODGE_FRAMES * SUBSTEPS;
    const double nextHeading = zcyPose.angle - action.turn * TURN_STEP;
    Vec step = unit(nextHeading);
    Vec planned = zcyPose.pos + Vec(step.x() * action.forward * TANK_STEP, step.y() * action.forward * TANK_STEP);
    for (const Path& path : paths) {
        for (size_t i = 0; i < std::min(first, path.samples.size()); ++i) {
            if (squared(path.samples[i] - zcyPose.pos) <= HIT_RADIUS * HIT_RADIUS ||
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
                Vec pos = forward ? advance(zcyPose, m).pos : zcyPose.pos;
                double desired = turnToward(zcyPose.angle, bearing(target - pos));
                if (std::abs(desired - turn) <= 0.6) {
                    const double angle = zcyPose.angle - desired * TURN_STEP;
                    Vec dir = unit(angle);
                    Vec step(dir.x() * TANK_STEP * forward, dir.y() * TANK_STEP * forward);
                    Vec next = zcyPose.pos + step;
                    if (free(next) && checkFeasible(1, {next, angle})) {
                        Vec origin = next + Vec(dir.x() * MUZZLE, dir.y() * MUZZLE);
                        if (onPath(rayPath({origin, dir, unlimited}, flight), target)) {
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
