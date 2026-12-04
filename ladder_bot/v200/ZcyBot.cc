#include "ZcyBot.h"
#include "ZcyMotionModel.h"
#include "LateralForecast.h"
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
    practiceForest();
    ladderForest();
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
    Vec opponent = enemyPos;
    for (int tick = 0; tick < 5; ++tick) {
        const Vec next = opponent + recentEnemyMotion;
        if (!free(next, zcyPose.pos)) break;
        opponent = next;
    }
    const bool contested = obs.zoneRadius < 19.99 && (opponent - obs.zone).norm() < 8.0;
    const auto angleGap = [](double first, double second) {
        return std::abs(std::remainder(first - second, 360.0));
    };
    Vec bestPoint = obs.zone;
    double bestCost = std::numeric_limits<double>::infinity();
    for (int y = int(obs.zone.y()) - 3; y <= int(obs.zone.y()) + 3; ++y) {
        for (int x = int(obs.zone.x()) - 3; x <= int(obs.zone.x()) + 3; ++x) {
            const Vec cell(x + 0.5, y + 0.5);
            const double radius = (cell - obs.zone).norm();
            if (wall(x, y) || radius > 2.75) continue;
            const auto route = search.findRoute(sx, sy, x, y);
            if (route.empty()) continue;
            double cost = route.size() + 0.45 * radius;
            if (contested) {
                if (!free(cell, opponent)) continue;
                // Estimate the arrival heading with the same forward/reverse
                // choice used by driveTo. A good cell can still be a poor
                // firing position when it takes a long turn to face the lane.
                Vec prior = zcyPose.pos;
                double heading = zcyPose.angle;
                double travelTicks = 0.0;
                for (const auto& [column, row] : route) {
                    const Vec waypoint(column + 0.5, row + 0.5);
                    const Vec step = waypoint - prior;
                    const double length = step.norm();
                    if (length < 0.05) continue;
                    const double course = bearing(step);
                    const double aim = bearing(opponent - prior);
                    const double reverse = course + 180.0;
                    const double forwardCost = angleGap(course, heading) + 0.35 * angleGap(course, aim);
                    const double reverseCost = angleGap(reverse, heading) + 0.35 * angleGap(reverse, aim);
                    const double nextHeading = reverseCost < forwardCost ? reverse : course;
                    travelTicks += std::max(length / TANK_STEP, angleGap(nextHeading, heading) / TURN_STEP);
                    prior = waypoint;
                    heading = nextHeading;
                }
                const int arrival = obs.frame + int(std::ceil(travelTicks));
                const int shrink = std::clamp(arrival + 6, 400, 750) - std::clamp(obs.frame, 400, 750);
                const double nextRadius = std::max(3.0, obs.zoneRadius - shrink * 17.0 / 350.0);
                const double range = (opponent - cell).norm();
                Vec aim = opponent;
                const bool canShoot = range < 7.0 && safeEdgeAim(cell, opponent, aim);
                const double exitHeading = canShoot ? bearing(aim - cell) : heading;
                const double room = reachableLateralRoom({cell, exitHeading}, opponent, obs.zone, nextRadius);
                cost = travelTicks * TANK_STEP + 0.45 * radius + 1.25 * (1.0 - room);
                cost += canShoot ? 0.16 * angleGap(exitHeading, heading) / TURN_STEP : 1.1;
            }
            if (cost < bestCost) { bestCost = cost; bestPoint = cell; }
        }
    }
    return bestPoint;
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

std::array<double, 21> ZcyBot::motionFeatures(Pose self, Pose target, Vec selfMotion, Vec targetMotion,
        double targetTurn, int sinceOwnShot, int sinceTheirShot, const Shell* outgoing, size_t count) const {
    const Vec axis = unit(target.angle);
    const Vec view = self.pos - target.pos;
    const double gap = std::max(0.001, view.norm());
    const double sign = axis.cross(view) >= 0 ? 1.0 : -1.0;
    const Vec us = unit(self.angle);
    double arrival = 20, shellSide = 2, shellDirection = 0;
    for (size_t index = 0; index < count; ++index) {
        const Shell& shot = outgoing[index];
        Vec rel = target.pos - shot.pos;
        const double along = rel * shot.direction;
        const double side = shot.direction.cross(rel);
        if (along < 0 || std::abs(side)>1.1 || along/1.2>=arrival) continue;
        arrival = along / 1.2;
        shellSide = side * sign;
        shellDirection = axis.cross(shot.direction) * sign;
    }
    std::array<double,21> features{gap, axis*view/gap, axis.cross(view)*sign/gap, axis*us, axis.cross(us)*sign,
        axis*targetMotion, axis.cross(targetMotion)*sign, axis*selfMotion, axis.cross(selfMotion)*sign,
        -targetTurn*sign/18.0, std::clamp(15-sinceTheirShot,0,15)/15.0,
        std::min(20,sinceOwnShot)/15.0, arrival, shellSide, shellDirection};
    int feature=15;
    for (double angle : {0.0,45.0,-45.0,90.0,-90.0,180.0}) {
        const Vec dir=unit(target.angle-angle*sign);
        double blocked=2.0;
        for(double length:{0.5,1.0,1.5}) {
            const Vec p=target.pos+Vec(dir.x()*length,dir.y()*length);
            if(wall(int(std::floor(p.x())),int(std::floor(p.y())))) {blocked=length;break;}
        }
        features[feature++]=blocked;
    }
    return features;
}

static std::array<Vec, 4> worldForecast(const std::array<double, 8>& prediction, Vec origin, Vec axis, Vec view) {
    const double sign = axis.cross(view) >= 0 ? 1.0 : -1.0;
    std::array<Vec, 4> positions;
    for (int k=0;k<4;++k) {
        const double forward = prediction[2*k], side = prediction[2*k+1]*sign;
        positions[k] = origin + Vec(axis.x()*forward-axis.y()*side,axis.y()*forward+axis.x()*side);
    }
    return positions;
}

void ZcyBot::predictMotion(const Observation& obs, Vec velocity) {
    const double range = (enemyPos - zcyPose.pos).norm();
    const bool compareForecasts = range >= 2.7 && range <= 5.0;
    if (compareForecasts) {
        for (int horizon = 1; horizon <= 4; ++horizon) {
            const int predictionFrame = obs.frame - horizon;
            if (predictionFrame < 0) continue;
            const auto& previous = forecastHistory[predictionFrame % forecastHistory.size()];
            if (!previous.valid || previous.frame != predictionFrame ||
                previous.range < 2.7 || previous.range > 5.0) continue;

            const size_t index = static_cast<size_t>(horizon - 1);
            const double baselineError = (enemyPos - previous.baseline[index]).norm();
            const double ladderError = (enemyPos - previous.ladder[index]).norm();
            if (forecastComparisonCounts[index] == 0) {
                baselineForecastErrors[index] = baselineError;
                ladderForecastErrors[index] = ladderError;
            } else {
                baselineForecastErrors[index] = 0.75 * baselineForecastErrors[index] + 0.25 * baselineError;
                ladderForecastErrors[index] = 0.75 * ladderForecastErrors[index] + 0.25 * ladderError;
            }
            forecastComparisonCounts[index] = std::min(12, forecastComparisonCounts[index] + 1);
        }
    } else {
        forecastComparisonCounts.fill(0);
        baselineForecastErrors.fill(0.0);
        ladderForecastErrors.fill(0.0);
    }

    const auto features = motionFeatures(zcyPose, {enemyPos, obs.enemyHeading}, ownVelocity, velocity,
        enemyTurn, obs.frame-selfShotFrame, obs.frame-enemyShotFrame, obs.outgoing.data(), obs.outgoing.size());
    forecast = worldForecast(practiceForest().predict(features), enemyPos, unit(obs.enemyHeading), zcyPose.pos-enemyPos);
    shotForecast = forecast;
    if (compareForecasts) {
        std::array<float, 21> shotFeatures;
        std::copy(features.begin(), features.end(), shotFeatures.begin());
        const auto ladderForecast = worldForecast(ladderForest().predict(shotFeatures), enemyPos,
                                                  unit(obs.enemyHeading), zcyPose.pos-enemyPos);
        for (size_t horizon = 0; horizon < shotForecast.size(); ++horizon) {
            if (forecastComparisonCounts[horizon] >= 2 &&
                ladderForecastErrors[horizon] < baselineForecastErrors[horizon])
                shotForecast[horizon] = ladderForecast[horizon];
        }
        auto& history = forecastHistory[obs.frame % forecastHistory.size()];
        history.frame = obs.frame;
        history.range = range;
        history.valid = true;
        history.baseline = forecast;
        history.ladder = ladderForecast;
    } else {
        auto& history = forecastHistory[obs.frame % forecastHistory.size()];
        history.frame = obs.frame;
        history.range = range;
        history.valid = false;
    }
}

std::array<Vec, 4> ZcyBot::reactionForecast(Pose self, Pose target, Vec selfMotion, Vec targetMotion,
        double targetTurn, int sinceTheirShot, const Shell& visibleShell) const {
    const auto state = motionFeatures(self, target, selfMotion, targetMotion, targetTurn,
        0, sinceTheirShot, &visibleShell, 1);
    // The exported league trees were fitted to sklearn's float32 inputs.
    std::array<float, 21> features;
    std::copy(state.begin(), state.end(), features.begin());
    return worldForecast(ladderForest().predict(features), target.pos, unit(target.angle), self.pos-target.pos);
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
    Vec target(enemyPos.x()+offset*side.x(),enemyPos.y()+offset*side.y());
    if (range >= 2.7 && range <= 5.0 && reload < 4) {
        const int flight = std::clamp(int(std::ceil((range-MUZZLE-0.15) /
            (SUBSTEPS*SHELL_STEP-velocity*axis))), 1, 4);
        const Vec learned = shotForecast[std::min(4, flight+reload)-1];
        if (free(learned, zcyPose.pos)) {
            target = Vec(0.45*target.x()+0.55*learned.x(),
                         0.45*target.y()+0.55*learned.y());
        }
    }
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
        const Vec guess = range >= 2.7 && range <= 5.0 && k < int(shotForecast.size())
            ? shotForecast[k] : range >= 5.0 && range < 10.0 && k < int(forecast.size())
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
    const auto& aimForecast = range >= 2.7 && range <= 5.0 ? shotForecast : forecast;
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
    if (range < 8) future=aimForecast[std::min(4,flight)-1];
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
                miss = std::min(miss, frameClearance(shot,i,aimForecast[step]));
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

Action ZcyBot::decide(const Observation& obs) {
    if (!obs.enemyAlive) return {};
    Action move = selectAction(obs);
    observeShellEscape(obs);
    observeMidRangeEscape(obs);
    move = aimAtReversal(obs,move);
    const double gap=(obs.enemy-obs.self.pos).norm();
    if (enemyShotFrame==obs.frame && gap<4.25) {
        const int interval=obs.frame-closeRelease;
        if (interval>=14 && interval<=20) regularCloseShots=std::min(5,regularCloseShots+1);
        else if (interval>24) regularCloseShots=0;
        closeRelease=obs.frame;
    }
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
        if (regularCloseShots>=1 && obs.selfHp<=obs.enemyHp+0.1 && obs.selfHp<=90.0)
            move=crossBetweenShots(obs,move);
    } else if (gap>6.0) {
        missedTurnFrames=0;
    }
    move=enterShotRange(obs,interceptApproach(obs,findFiringLane(obs,move)));
    move=readDuelPattern(obs,takeContactShot(obs,useObservedAim(obs,anticipateReaction(obs,move))));
    move = planOpeningExchange(obs, move);
    if (gap < 3.0) move = aimFromShotHistory(obs, move);
    move = aimOpeningShot(obs, move);
    if (gap > 0.8 && gap < 4.35 && lastClearLine == obs.frame && obs.frame <= closeDuelUntil)
        move = faceDuringReload(obs, move);
    move = useReloadAdvantage(obs, move);
    const bool losingContact = losesContactExchange(obs, gap);
    move = finishContactShot(obs, move);
    if (!losingContact) move = evadePredictedRelease(obs, move);
    move = contestFirstContact(obs, move);
    const int predictedRelease = learnedReleaseTick(obs, gap);
    if (!predictedRelease) move = dodgeOnRelease(obs, move);
    move = aimAtCloseReversal(obs, move);
    move = chooseTwoTickShot(obs, move);
    move = prepareCloseShot(obs, move);
    const bool bothLoaded = gap >= 3.0 && gap < 4.35 && obs.reload <= 0.1 &&
        obs.frame - enemyShotFrame >= 14 && paths.empty() && !headingForZone;
    if (gap >= 3.0 && !bothLoaded) move = aimFromShotHistory(obs, move);
    if (gap <= 3.15) move = contestFirstContact(obs, move, true);
    const int ready = int(std::lround(obs.reload * 10));
    const auto& motion = motionSamples[obs.frame % motionSamples.size()];
    const bool alignAfterDodge = ready >= 2 && ready <= 5 && motion.frame == obs.frame &&
        motion.enemyReady > ready && paths.empty() && gap >= 1.6 && gap <= 3.2;
    constexpr double launchReach = MUZZLE + SUBSTEPS * SHELL_STEP + HIT_RADIUS;
    const bool seekContact = matchType != MatchType::Practice && ready <= 6 &&
        gap >= 1.6 && gap <= 4.25 && gap <= launchReach + 2 * TANK_STEP * std::max(1, ready) &&
        motion.frame == obs.frame && enemyShotFrame >= 0 &&
        motion.enemyReady >= std::max(1, ready) + 3 && lastClearLine == obs.frame &&
        paths.empty() && !headingForZone;
    if (!alignAfterDodge) move = alignForNextShot(obs, move);
    move = aimWithMovement(obs, move);
    if (predictedRelease) move = dodgeOnRelease(obs, move, predictedRelease);
    if (losingContact || (obs.selfHp <= 10.0 && gap < 3.3 && lastClearLine == obs.frame &&
                          obs.frame - enemyShotFrame < 18 &&
                          std::lround(obs.reload * 10) > std::max(1, 15 - (obs.frame - enemyShotFrame))))
        move = evadePredictedRelease(obs, move, true);
    move = aimReloadReply(obs, attackAfterEscape(obs, escapeVisibleShells(obs, move)));
    // Later dodge decisions can change both the steering and the throttle.
    // Align the resulting position only after it is safe through our reload.
    if (alignAfterDodge) move = alignForNextShot(obs, move);
    if (bothLoaded || (obs.frame == loadedApproachFrame + 1 && gap >= 2.7 && gap < 4.35 &&
                       paths.empty() && !headingForZone)) move = aimFromShotHistory(obs, move, true);
    move = shortenShotFlight(obs, move);
    if (seekContact) move = alignForNextShot(obs, move, true);
    if (matchType == MatchType::Ladder) return tradeWithLead(obs, protectLastReload(obs, move));
    // Some strategy processes omit the mode. A one-shot finish under
    // immediate pressure is worth contesting even without a ladder marker.
    if (matchType == MatchType::Unspecified && obs.enemyHp > 0 && obs.enemyHp <= 10 &&
        obs.selfHp > 10 && obs.selfHp <= 20 && obs.frame - enemyShotFrame <= 30)
        return tradeWithLead(obs, move);
    return move;
}

Action ZcyBot::shortenShotFlight(const Observation& obs, Action move) const {
    const auto& now = motionSamples[obs.frame % motionSamples.size()];
    if (!move.fire || obs.reload > 0.1 || now.frame != obs.frame || now.range < 3.0 ||
        now.range > 4.35 || lastClearLine != obs.frame || headingForZone ||
        matchType == MatchType::Practice) return move;

    // The launch move is simultaneous. Once the shell is visible the target
    // can drive either way and can turn again on the following tick.
    struct Launch {
        Vec first;
        std::array<Vec, 7> second;
        double weight;
    };
    const Pose foe{enemyPos, obs.enemyHeading};
    std::array<Launch, 3> launches;
    std::array<double, 3> weights{1.0, 1.0, 1.0};
    auto bin = [](double drive) { return 1 + (drive > 0.35) - (drive < -0.35); };
    for (const auto& old : motionSamples) {
        if (old.frame < 0 || old.frame >= obs.frame || !old.clearWithoutOurShell ||
            std::abs(now.range - old.range) > 1.0 || bin(old.enemyDrive) != bin(now.enemyDrive)) continue;
        const auto& next = motionSamples[(old.frame + 1) % motionSamples.size()];
        if (next.frame != old.frame + 1) continue;
        const double difference = std::abs(old.headingForward - now.headingForward) +
            std::abs(old.headingSide - now.headingSide) + 0.20 * std::abs(old.enemyReady - now.enemyReady) +
            0.25 * std::abs(old.ourReload - now.ourReload);
        weights[bin(next.enemyDrive)] += 1.0 / ((1.0 + difference) * (1.0 + difference));
    }
    const double total = weights[0] + weights[1] + weights[2];
    for (int i = 0; i < 3; ++i) {
        const double drive = i == bin(now.enemyDrive) ? now.enemyDrive : i - 1.0;
        const Pose first = advance(foe, drive, now.enemySteer, zcyPose.pos);
        launches[i] = {first.pos, nextDrivePositions(first, zcyPose.pos), weights[i] / total};
    }

    auto coverage = [&](Pose hull) {
        const Vec direction = unit(hull.angle);
        const Vec muzzle = hull.pos + Vec(MUZZLE * direction.x(), MUZZLE * direction.y());
        const Path shot = rayPath({muzzle, direction, 4.0}, 3);
        auto hit = [](double miss) { return std::clamp((HIT_RADIUS - miss) / 0.04, 0.0, 1.0); };
        double value = 0.0;
        for (const Launch& launch : launches) {
            const double first = hit(frameClearance(shot, 0, launch.first));
            double worst = 1.0, sum = 0.0;
            for (Vec position : launch.second) {
                const double second = hit(frameClearance(shot, 1, position));
                // A disk of one tank step bounds the target's next displacement.
                const double third = hit(frameClearance(shot, 2, position) + TANK_STEP);
                const double covered = std::max({first, second, third});
                worst = std::min(worst, covered);
                sum += covered;
            }
            value += launch.weight * (worst + sum / launch.second.size()) * 0.5;
        }
        return value;
    };
    const Pose base = advance(zcyPose, move.forward, move.turn);
    const double original = coverage(base);
    if (original >= 0.98) return move;
    const bool threatened = !paths.empty() || now.enemyReady <= 2;
    const double radius = std::max(obs.zoneRadius, (base.pos - obs.zone).norm());
    const double crossing = (base.pos - zcyPose.pos) * now.side;
    const double room = threatened ? lateralRoom(base.pos, enemyPos, obs.zone, obs.zoneRadius) : 0.0;
    Action best = move;
    double bestValue = original + 0.08;
    auto tryShot = [&](double drive, double turn) {
        const Pose hull = advance(zcyPose, drive, turn);
        if ((hull.pos - obs.zone).norm() > radius + 0.01 || !checkFeasible(1, hull, 0.025) ||
            !checkFeasible(2, advance(hull, drive, 0.0), 0.025)) return;
        if (threatened) {
            const double nextCrossing = (hull.pos - zcyPose.pos) * now.side;
            if ((std::abs(crossing) > 0.04 && nextCrossing * crossing <= 0.0) ||
                std::abs(nextCrossing) + 0.025 < std::abs(crossing) ||
                lateralRoom(hull.pos, enemyPos, obs.zone, obs.zoneRadius) + 0.04 < room) return;
        }
        const double value = coverage(hull);
        if (value > bestValue) {
            bestValue = value;
            best = {drive, turn, true};
        }
    };
    const double spread = 2.0 * TANK_STEP;
    const int arrival = std::clamp(int(std::ceil((now.range - MUZZLE) / (SHELL_STEP * SUBSTEPS))), 1, 4);
    for (double drive : {move.forward, 0.0, 1.0}) {
        tryShot(drive, move.turn);
        for (double offset : {-spread, -TANK_STEP, 0.0, TANK_STEP, spread}) {
            const Vec target = enemyPos + Vec(now.side.x() * offset, now.side.y() * offset);
            tryShot(drive, turnToward(zcyPose.angle, bearing(target - zcyPose.pos)));
        }
        tryShot(drive, turnToward(zcyPose.angle, bearing(shotForecast[arrival - 1] - zcyPose.pos)));
    }
    return best;
}

Action ZcyBot::tradeWithLead(const Observation& obs, Action move) const {
    const double range = (enemyPos - zcyPose.pos).norm();
    if (lastClearLine != obs.frame || range > 4.2 || range < 0.1) return move;
    const int ownHits = int(std::ceil(obs.selfHp / 10.0));
    const int enemyHits = int(std::ceil(obs.enemyHp / 10.0));
    const int ready = std::max(1, int(std::lround(obs.reload * 10)));
    const int due = std::max(1, 15 - (obs.frame - enemyShotFrame));
    if (ownHits <= enemyHits) return move;

    // Include shells already in flight. With a one-hit lead the tank can
    // absorb one simultaneous shot, but two converging shells change the race.
    int incoming = 0;
    for (const auto& path : paths) {
        const Vec rel = zcyPose.pos - path.start;
        if (rel * path.direction >= -HIT_RADIUS && rel * path.direction <= path.length + HIT_RADIUS &&
            std::abs(rel.cross(path.direction)) <= HIT_RADIUS + TANK_STEP) ++incoming;
    }
    const int hitsLeft = int(std::ceil((obs.selfHp - 10.0 * incoming) / 10.0));
    if (hitsLeft <= 0) return move;
    const int ourFinish = ready + 15 * (enemyHits - 1);
    const int theirFinish = due + 15 * (hitsLeft - 1);
    if (ourFinish >= theirFinish) return move;

    const Pose foe{enemyPos, obs.enemyHeading};
    const auto& motion = motionSamples[obs.frame % motionSamples.size()];
    const Vec axis = (enemyPos - zcyPose.pos) / range;
    const double safeRadius = std::max(obs.zoneRadius - 0.03, (zcyPose.pos - obs.zone).norm());
    struct Choice { Action action; double value = -1000.0; };
    auto evaluate = [&](Action candidate) {
        const Pose hull = advance(zcyPose, candidate.forward, candidate.turn);
        if ((hull.pos - obs.zone).norm() > safeRadius + 0.01) return Choice{move};
        const Vec ray = unit(hull.angle);
        const Vec muzzle = hull.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
        const Path shell = rayPath({muzzle, ray, 4.0}, 3);
        double hits = 0.0, firstHits = 0.0, alignment = 0.0;
        for (double drive : {-1.0, 0.0, 1.0}) {
            const Pose first = advance(foe, drive, motion.enemySteer, hull.pos);
            const double instant = frameClearance(shell, 0, first.pos);
            firstHits += instant <= HIT_RADIUS - 0.015;
            for (double nextDrive : {-1.0, 0.0, 1.0}) {
                const Pose second = advance(first, nextDrive, motion.enemySteer, hull.pos);
                const Pose third = advance(second, nextDrive, 0.0, hull.pos);
                const double miss = std::min({instant, frameClearance(shell, 1, second.pos),
                                              frameClearance(shell, 2, third.pos)});
                hits += std::clamp((HIT_RADIUS - miss) / 0.055, 0.0, 1.0);
            }
            alignment += std::abs(std::remainder(bearing(first.pos - hull.pos) - hull.angle, 360.0));
        }
        const double chance = hits / 9.0;
        const bool fire = ready == 1 && (chance >= 0.50 || (candidate.fire && chance > 0.0));
        const double advanceDistance = (hull.pos - zcyPose.pos) * axis;
        const double value = (ready <= 2 ? 3.0 : 0.75) * chance + firstHits / 3.0 +
            1.8 * advanceDistance - alignment / 90.0 + (fire ? 1.0 : 0.0);
        return Choice{{candidate.forward, candidate.turn, fire}, value};
    };
    Choice best = evaluate(move);
    // Keep a shot the original planner can already take while seeking a
    // strictly better launch or an advance with the hull facing the target.
    best.action = move;
    for (double angle : {bearing(enemyPos - zcyPose.pos), bearing(shotForecast[1] - zcyPose.pos)}) {
        for (double drive : {1.0, 0.0, move.forward}) {
            const Choice option = evaluate({drive, turnToward(zcyPose.angle, angle), false});
            if (move.fire && ready == 1 && !option.action.fire) continue;
            if (option.value > best.value + 0.01 ||
                (!best.action.fire && option.action.fire && option.value >= best.value))
                best = option;
        }
    }
    return best.action;
}

Action ZcyBot::protectLastReload(const Observation& obs, Action shot) {
    const int due = 15 - (obs.frame - enemyShotFrame);
    const double range = (enemyPos - zcyPose.pos).norm();
    if (obs.frame <= tradeExitEnd) {
        if (due > 1 && obs.reload > 0.1 && obs.enemyHp <= 10.0 && paths.empty() &&
            !headingForZone && lastClearLine == obs.frame) {
            const double spare = TURN_STEP * std::max(0.0, std::round(obs.reload * 10) - 1);
            const double heading = bearing(enemyPos - zcyPose.pos) + std::clamp(tradeExitBias, -spare, spare);
            const Action exit{tradeExitDrive, turnToward(zcyPose.angle, heading), false};
            const Pose next = advance(zcyPose, exit.forward, exit.turn);
            const double limit = std::max(obs.zoneRadius, (zcyPose.pos - obs.zone).norm());
            if ((next.pos - obs.zone).norm() <= limit + 0.01 &&
                (next.pos - zcyPose.pos).norm() > 0.02) return exit;
        }
        tradeExitEnd = -1;
    }
    if (!shot.fire || obs.reload > 0.1 || obs.selfHp > 10.0 || obs.enemyHp <= 10.0 ||
        obs.enemyHp > 20.0 || due < 2 || due >= 15 || range > 2.85 ||
        lastClearLine != obs.frame || headingForZone || !paths.empty()) return shot;

    // A hit leaves both tanks one shot from defeat. Compare shots that land
    // immediately, using the time until the opponent can return fire.
    const Pose target{enemyPos, obs.enemyHeading};
    const auto& motion = motionSamples[obs.frame % motionSamples.size()];
    const Vec aim = enemyPos - zcyPose.pos;
    const double zoneLimit = (zcyPose.pos - obs.zone).norm();
    auto inZone = [&](Pose hull, int tick) {
        const int shrinking = std::clamp(obs.frame + tick, 400, 750) - std::clamp(obs.frame, 400, 750);
        const double radius = std::max(3.0, obs.zoneRadius - shrinking * 17.0 / 350.0);
        return (hull.pos - obs.zone).norm() <= std::max(radius, zoneLimit) + 0.01;
    };
    struct Trade { double hit = 0.0, clearance = 0.0, drive = 0.0, bias = 0.0; };
    auto assess = [&](Action candidate) {
        Trade value;
        for (double firstDrive : {-1.0, 0.0, 1.0}) {
            const auto [launch, foe] = advanceBoth(zcyPose, candidate, target,
                {firstDrive, motion.enemySteer, false});
            if (!inZone(launch, 1)) return Trade{};
            const Vec ray = unit(launch.angle);
            if (clearShot(launch.pos, ray, foe.pos, 1, HIT_RADIUS - 0.025)) value.hit += 1.0 / 3.0;
            double bestExit = -1.0;
            // Keep sight of the opponent, moving sideways on either diagonal.
            // It can pursue and aim, or continue its previously observed drive.
            for (double bias : {-65.0, 0.0, 65.0}) {
                for (double drive : {-1.0, 1.0}) {
                    double worst = 2.0;
                    for (bool pursues : {false, true}) {
                        Pose self = launch, other = foe;
                        for (int tick = 2; tick <= due + 1; ++tick) {
                            const double backToAim = TURN_STEP * std::max(0, 15 - tick);
                            const double heading = bearing(other.pos - self.pos) +
                                std::clamp(bias, -backToAim, backToAim);
                            const Action us{drive, turnToward(self.angle, heading), false};
                            const double theirTurn = turnToward(other.angle, bearing(self.pos - other.pos));
                            if (tick >= due) {
                                for (double throttle : {-1.0, 0.0, 1.0}) {
                                    const auto [next, shooter] = advanceBoth(self, us, other,
                                        {throttle, theirTurn, false});
                                    const Vec direction = unit(shooter.angle);
                                    const Vec muzzle = shooter.pos + Vec(MUZZLE * direction.x(), MUZZLE * direction.y());
                                    const Path shell = rayPath({muzzle, direction, 4.0}, 2);
                                    double afterSeeing = 0.0;
                                    for (const Vec& escape : nextDrivePositions(next, shooter.pos))
                                        if ((escape - obs.zone).norm() <= std::max(zoneLimit, obs.zoneRadius) + 0.01)
                                            afterSeeing = std::max(afterSeeing, frameClearance(shell, 1, escape));
                                    worst = std::min({worst, frameClearance(shell, 0, next.pos), afterSeeing});
                                }
                            }
                            const auto next = advanceBoth(self, us, other,
                                {pursues ? 1.0 : firstDrive, theirTurn, false});
                            self = next.first;
                            other = next.second;
                            if (!inZone(self, tick)) { worst = -1.0; break; }
                        }
                    }
                    if (worst > bestExit) {
                        bestExit = worst;
                        if (firstDrive == (motion.enemyDrive > 0.35 ? 1.0 : motion.enemyDrive < -0.35 ? -1.0 : 0.0)) {
                            value.drive = drive;
                            value.bias = bias;
                        }
                    }
                }
            }
            value.clearance += std::clamp(bestExit, 0.0, HIT_RADIUS + TANK_STEP) / 3.0;
        }
        return value;
    };
    const Trade original = assess(shot);
    if (original.hit < 0.65 || original.clearance >= HIT_RADIUS + 0.03) return shot;
    double best = original.clearance + 0.03;
    Action selected = shot;
    Trade chosen = original;
    for (double drive : {-1.0, 0.0, 1.0}) {
        for (double turn : {shot.turn, turnToward(zcyPose.angle, bearing(aim))}) {
            if (turn == shot.turn && drive == shot.forward) continue;
            const Action alternative{drive, turn, true};
            const Trade trade = assess(alternative);
            if (trade.hit >= original.hit && trade.clearance > best) {
                selected = alternative;
                best = trade.clearance;
                chosen = trade;
            }
        }
    }
    if (chosen.drive != 0.0) {
        tradeExitDrive = chosen.drive;
        tradeExitBias = chosen.bias;
        tradeExitEnd = obs.frame + due - 2;
    }
    return selected;
}

Action ZcyBot::aimReloadReply(const Observation& obs, Action move) const {
    const int sinceShot = obs.frame + 1 - enemyShotFrame;
    const MotionSample& sample = motionSamples[obs.frame % motionSamples.size()];
    const bool twoTickReply = sample.frame == obs.frame && sample.range >= 1.85 &&
        sample.range <= 2.95 && sample.enemyReady >= 2 && missedSecondTickShots >= 2 &&
        expectedSecondTickHits > seenSecondTickHits + 0.5;
    if (!move.fire || obs.reload > 0.1 || !paths.empty() || headingForZone || lastClearLine != obs.frame ||
        sample.frame != obs.frame || sample.range < 1.75 || sample.range > 4.0 ||
        (!twoTickReply && (sinceShot < 2 || sinceShot > 10)))
        return move;

    const Pose foe{enemyPos, obs.enemyHeading};
    const Pose base = advance(zcyPose, move.forward, move.turn);
    const double zoneLimit = std::max(obs.zoneRadius, (base.pos - obs.zone).norm());
    // Read how this opponent actually drove after its earlier close-range
    // shots. Each key describes two more ticks of throttle, including a turn
    // from reverse to forward on the launch or first visible shell tick.
    std::array<std::array<double, 3>, 3> transitions{};
    for (auto& row : transitions) row.fill(1.0);
    std::array<double, 3> launchMass{1.0, 1.0, 1.0};
    double observedMass = 0.0;
    auto bin = [](double drive) { return 1 + (drive > 0.35) - (drive < -0.35); };
    for (const MotionSample& past : motionSamples) {
        if (past.frame < 0 || past.frame + 2 > obs.frame || past.range > 4.2 ||
            bin(past.enemyDrive) != bin(sample.enemyDrive)) continue;
        const int phaseGap = std::abs(past.enemyReady - sample.enemyReady);
        if (twoTickReply) {
            if (!past.clearWithoutOurShell || past.enemyReady < 2 || phaseGap > 2 ||
                std::abs(past.range - sample.range) > 0.85) continue;
        } else if (phaseGap != 0) continue;
        const auto& first = motionSamples[(past.frame + 1) % motionSamples.size()];
        const auto& next = motionSamples[(past.frame + 2) % motionSamples.size()];
        if (first.frame != past.frame + 1 || next.frame != past.frame + 2) continue;
        const double weight = 1.0 / (1.0 + std::abs(past.headingForward - sample.headingForward) +
                                    std::abs(past.enemySteer - sample.enemySteer) + phaseGap);
        const int launch = bin(first.enemyDrive);
        if (twoTickReply) {
            // The launch input is chosen before seeing our shell. Only actual shots
            // reveal the response once the shell is visible on the following tick.
            launchMass[launch] += weight;
            observedMass += weight;
            if (!past.fired) continue;
        }
        transitions[launch][bin(next.enemyDrive)] += weight;
    }
    auto coverage = [&](Action shot) {
        // At this range an opponent's first move precedes sight of our shot.
        // Allow either throttle on launch and a new throttle on the next tick.
        double coverageSum = 0.0, totalWeight = 0.0, leastCovered = 1.0;
        for (double firstDrive : {-1.0, 0.0, 1.0}) {
            double branch = 0.0, branchWeight = 0.0;
            for (double firstTurn : {sample.enemySteer, 0.0}) {
                const auto [hull, target] = advanceBoth(zcyPose, shot, foe, {firstDrive, firstTurn, false});
                const Vec ray = unit(hull.angle);
                if ((hull.pos - obs.zone).norm() > zoneLimit + 0.001) return -1.0;
                const Vec muzzle = hull.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
                const Path shell = rayPath({muzzle, ray, 4.0}, 3);
                const double atLaunch = frameClearance(shell, 0, target.pos);
                for (double drive : {-1.0, 0.0, 1.0}) for (double steer : {-1.0, 1.0}) {
                    const Pose next = advance(target, drive, steer, hull.pos);
                    const Pose last = advance(next, drive, steer, hull.pos);
                    const double margin = std::min(frameClearance(shell, 1, next.pos),
                                                   frameClearance(shell, 2, last.pos));
                    const double immediate = std::clamp((HIT_RADIUS - atLaunch) / 0.09, 0.0, 1.0);
                    const double later = std::clamp((HIT_RADIUS - margin) / 0.09, 0.0, 1.0);
                    const double weight = transitions[bin(firstDrive)][bin(drive)];
                    branch += weight * std::max(immediate, (twoTickReply ? 0.9 : 1.0) * later);
                    branchWeight += weight;
                }
            }
            const double fraction = branch / branchWeight;
            const double mass = twoTickReply ? launchMass[bin(firstDrive)] : branchWeight;
            coverageSum += mass * fraction;
            totalWeight += mass;
            leastCovered = std::min(leastCovered, fraction);
        }
        const double expected = coverageSum / totalWeight;
        // With little evidence keep the worst launch direction influential.
        // Repeated, comparable observations shift that weight to the measured mix.
        return expected + (leastCovered - expected) / (2.0 + observedMass);
    };

    double best = coverage(move) + 0.045;
    const double originalDrive = move.forward;
    const double center = bearing(enemyPos - base.pos);
    const Pose launch = advance(foe, sample.enemyDrive, sample.enemySteer, base.pos);
    const Pose following = advance(launch, sample.enemyDrive, sample.enemySteer, base.pos);
    const Pose reverse = advance(launch, -sample.enemyDrive, -sample.enemySteer, base.pos);
    auto tryAngle = [&](double angle, double drive) {
        const double turn = turnToward(zcyPose.angle, angle);
        const Action shot{drive, turn, true};
        const double merit = coverage(shot);
        if (merit > best) { best = merit; move = shot; }
    };
    for (double angle : {center, center - 5.0, center + 5.0, bearing(forecast[1] - base.pos),
                         bearing(launch.pos - base.pos), bearing(following.pos - base.pos),
                         bearing(reverse.pos - base.pos)}) tryAngle(angle, originalDrive);
    if (twoTickReply) {
        // Two possible endpoints can share one hit circle's angular margin.
        // Test the bisector with a stopped target, on both sides of its old center.
        // A quarter-cell advance at launch can convert a shot that the enemy
        // can dodge on tick two into a hit before it observes the shell.
        for (double drive : {originalDrive, 1.0, 0.0}) {
            const Pose hull = advance(zcyPose, drive, turnToward(zcyPose.angle, center));
            if (drive != originalDrive && (drive < originalDrive ||
                (hull.pos - enemyPos).norm() + 0.02 >= (base.pos - enemyPos).norm() ||
                (sample.enemyReady <= 2 && lateralRoom(hull.pos, enemyPos, obs.zone, obs.zoneRadius) + 0.01 <
                                           lateralRoom(base.pos, enemyPos, obs.zone, obs.zoneRadius)))) continue;
            tryAngle(bearing(enemyPos - hull.pos), drive);
            for (double foeDrive : {-1.0, 1.0}) {
                const Pose first = advance(foe, foeDrive, sample.enemySteer, hull.pos);
                const Pose next = advance(first, foeDrive, sample.enemySteer, hull.pos);
                tryAngle(bearing((enemyPos + next.pos) / 2.0 - hull.pos), drive);
            }
        }
    }
    return move;
}

void ZcyBot::observeMidRangeEscape(const Observation& obs) {
    if (observedRelease >= 0) {
        const int age = obs.frame - observedRelease;
        if (obs.frame != observedThrough + 1) {
            observedRelease = -1;
        } else {
            observedThrough = obs.frame;
            const double miss = frameClearance(observedShot, age - 1, enemyPos);
            if (lastDamageFrame == obs.frame || miss <= HIT_RADIUS || age == observedFlight) {
                ++contestedShots;
                if (lastDamageFrame != obs.frame && miss > HIT_RADIUS) ++evadedShots;
                observedRelease = -1;
            }
        }
    }
    const double range = (zcyPose.pos - enemyPos).norm();
    if (obs.reload < 1.49 || range < 2.75 || range > 4.5) return;
    const Vec ray = unit(zcyPose.angle);
    const double travelled = MUZZLE + SUBSTEPS * SHELL_STEP;
    const Vec tip = zcyPose.pos + Vec(travelled * ray.x(), travelled * ray.y());
    for (const Shell& shell : obs.outgoing) {
        if ((shell.pos - tip).norm() > 0.025 || shell.direction * ray < 0.999) continue;
        Path path = rayPath(shell, 3, false);
        if (!onPath(path, enemyPos)) return;
        const double along = (enemyPos - shell.pos) * ray;
        observedFlight = std::clamp(int(std::ceil((along + HIT_RADIUS) / (SUBSTEPS * SHELL_STEP))), 1, 3);
        observedShot = std::move(path);
        observedRelease = observedThrough = obs.frame;
        return;
    }
}

Action ZcyBot::attackAfterEscape(const Observation& obs, Action move) {
    const MotionSample& now = motionSamples[obs.frame % motionSamples.size()];
    const bool replyDue = replyOnFrame == obs.frame;
    replyOnFrame = -1;
    if (evadedShots < 2 || evadedShots * 2 < contestedShots || obs.reload > 0.1 ||
        now.frame != obs.frame || now.range < (replyDue ? 2.45 : 2.9) || now.range > 4.3) return move;
    Vec opening;
    if (lastClearLine != obs.frame && !safeEdgeAim(zcyPose.pos, enemyPos, opening)) return move;

    // Estimate only the opponent's launch-frame action from prior shots.
    // The projectile cannot yet have influenced that action.
    std::array<double, 3> mass{0.5, 0.5, 0.5};
    auto driveBin = [](double drive) { return 1 + (drive > 0.3) - (drive < -0.3); };
    ++mass[driveBin(now.enemyDrive)];
    for (const MotionSample& old : motionSamples) {
        if (!old.fired || old.frame < 0 || old.frame >= obs.frame || std::abs(old.range - now.range) > 1.0) continue;
        const auto& launch = motionSamples[(old.frame + 1) % motionSamples.size()];
        if (launch.frame != old.frame + 1) continue;
        const double difference = std::abs(old.enemyDrive - now.enemyDrive) +
            std::abs(old.headingForward - now.headingForward) + 0.08 * std::abs(old.enemyReady - now.enemyReady);
        mass[driveBin(launch.enemyDrive)] += 1.0 / ((1.0 + difference) * (1.0 + difference));
    }
    const Pose target{enemyPos, obs.enemyHeading};
    const double stride = SUBSTEPS * SHELL_STEP;
    auto quality = [&](Pose before, Pose enemy, Action command, int elapsed) {
        const Pose shooter = advance(before, command.forward, command.turn, enemy.pos);
        const Vec ray = unit(shooter.angle);
        const Vec muzzle = shooter.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
        const Path path = rayPath({muzzle, ray, 5 * stride}, 5);
        if (path.length < 0.0) return 0.0;
        const Shell visible{muzzle + Vec(stride * ray.x(), stride * ray.y()), ray, path.length - stride};
        double sum = 0.0;
        for (int bin = 0; bin < 3; ++bin) {
            const double drive = bin == driveBin(now.enemyDrive) ? now.enemyDrive : bin - 1.0;
            const Pose first = advance(enemy, drive, now.enemySteer, shooter.pos);
            double miss = frameClearance(path, 0, first.pos);
            if (miss > HIT_RADIUS - 0.08 && visible.remaining > 0.0) {
                const auto predictions = reactionForecast(shooter, first, shooter.pos - before.pos,
                    first.pos - enemy.pos, std::remainder(first.angle - enemy.angle, 360.0),
                    obs.frame - enemyShotFrame + elapsed + 1, visible);
                Pose previous = first;
                for (int age = 1; age <= 4 && path.length > age * stride; ++age) {
                    // Keep the projected trajectory reachable, including wall sliding.
                    Pose nearest = previous;
                    double error = squared(nearest.pos - predictions[age - 1]);
                    for (double throttle : {-1.0, 1.0}) for (double steer : {-1.0, 0.0, 1.0}) {
                        const Pose next = advance(previous, throttle, steer, shooter.pos);
                        const double candidate = squared(next.pos - predictions[age - 1]);
                        if (candidate < error) { nearest = next; error = candidate; }
                    }
                    previous = nearest;
                    miss = std::min(miss, frameClearance(path, age, nearest.pos));
                }
            }
            sum += mass[bin] * std::clamp((HIT_RADIUS - miss) / 0.10, 0.0, 1.0);
        }
        return sum / (mass[0] + mass[1] + mass[2]);
    };
    const Pose baseline = advance(zcyPose, move.forward, move.turn);
    const double original = quality(zcyPose, target, move, 0);
    // Under incoming fire keep the exact escape route; the fire bit is independent.
    if (!paths.empty() || headingForZone) {
        if (original >= 0.76) move.fire = true;
        return move;
    }
    const int shrink = std::clamp(obs.frame + 1, 400, 750) - std::clamp(obs.frame, 400, 750);
    const double radius = obs.zoneRadius - shrink * 17.0 / 350.0;
    const double zoneLimit = std::max(radius, (baseline.pos - obs.zone).norm());
    const double baselineRoom = lateralRoom(baseline.pos, enemyPos, obs.zone, radius);
    const double crossing = (baseline.pos - zcyPose.pos) * now.side;
    auto safe = [&](Pose next) {
        if ((next.pos - obs.zone).norm() > zoneLimit + 0.01 ||
            lateralRoom(next.pos, enemyPos, obs.zone, radius) + 0.04 < baselineRoom) return false;
        const double across = (next.pos - zcyPose.pos) * now.side;
        return now.enemyReady > 2 || std::abs(crossing) < 0.05 ||
            (across * crossing > 0.0 && std::abs(across) + 0.025 >= std::abs(crossing));
    };
    if (original >= 0.78) return {move.forward, move.turn, true};
    const int flight = std::clamp(int(std::ceil((now.range - MUZZLE) / stride)), 1, 4);
    const Vec predicted = forecast[flight - 1];
    Action selected = move;
    double best = move.fire ? original : std::max(original, 0.58);
    for (Vec point : {predicted, enemyPos, predicted + now.side / 3.0, predicted - now.side / 3.0}) {
        const double turn = turnToward(zcyPose.angle, bearing(point - zcyPose.pos));
        Action shot{move.forward, turn, true};
        const Pose next = advance(zcyPose, shot.forward, turn);
        if (!safe(next)) continue;
        const double chance = quality(zcyPose, target, shot, 0);
        if (chance > best + 0.04) { best = chance; selected = shot; }
    }
    // When the opponent just shot, compare a single step into two-tick reach
    // with the shot now. Reobserve before releasing; never extend the deadline.
    if (replyDue || best >= 0.68 || now.enemyReady < 5 || enemyShotFrame < 0 ||
        (loadedSince >= 0 && obs.frame - loadedSince > 1)) return selected;
    Action press{1.0, turnToward(zcyPose.angle, bearing(enemyPos - zcyPose.pos)), false};
    const auto [next, other] = advanceBoth(zcyPose, press, target, {now.enemyDrive, now.enemySteer, false});
    if (!safe(next) || (other.pos-next.pos).norm() > now.range-0.09) return selected;
    const Action reply{1.0, turnToward(next.angle, bearing(other.pos-next.pos)), true};
    if (quality(next, other, reply, 1) > std::max(0.72, best + 0.18)) {
        replyOnFrame = obs.frame + 1;
        return press;
    }
    return selected;
}

Action ZcyBot::alignForNextShot(const Observation& obs, Action move, bool seekContact) const {
    const int ready = std::max(1, int(std::lround(obs.reload * 10)));
    const auto& motion = motionSamples[obs.frame % motionSamples.size()];
    if ((!seekContact && (ready < 2 || ready > 5)) || motion.range < 1.6 || motion.range > 4.4 ||
        enemyShotFrame < 0 || lastClearLine != obs.frame || headingForZone)
        return move;
    const bool preparingEarly = ready > 3 || motion.range > 4.1 || motion.enemyReady < ready + 2;
    const bool contested = motion.enemyReady < ready + 2;
    if (preparingEarly && !seekContact) {
        const Pose next = advance(zcyPose, move.forward, move.turn);
        const Vec predicted = forecast[std::min(ready, 4) - 1] - next.pos;
        const double halfWidth = std::asin(HIT_RADIUS / std::max(1.0, predicted.norm())) / DEG;
        const double error = std::abs(std::remainder(bearing(predicted) - next.angle, 360.0));
        if (error <= (ready - 1) * TURN_STEP + halfWidth) return move;
    }
    const Pose enemy{enemyPos, obs.enemyHeading};
    const double zoneDistance = (zcyPose.pos - obs.zone).norm();
    auto safe = [&](Pose self, int tick) {
        const int shrinking = std::clamp(obs.frame + tick, 400, 750) - std::clamp(obs.frame, 400, 750);
        const double radius = obs.zoneRadius - shrinking * 17.0 / 350.0;
        return (self.pos - obs.zone).norm() <= std::max(radius, zoneDistance) + 0.01 && checkFeasible(tick, self, 0.02);
    };
    // A hit on the launch tick leaves no opportunity to dodge a visible shell.
    struct Coverage { double twoTicks = 0.0, launchTick = 0.0; };
    auto value = [&](Coverage c) { return c.twoTicks + (seekContact ? c.launchTick : 0.0); };
    auto releaseCoverage = [&](Pose self, Pose other, double seenDrive, Action shot) {
        const double drive = std::abs(seenDrive) > 0.3 ? seenDrive : 1.0;
        const std::array<double, 3> responses{drive, -drive, 0.0};
        const std::array<double, 3> weights = std::abs(seenDrive) > 0.3 ?
            std::array<double, 3>{0.44, 0.40, 0.16} : std::array<double, 3>{0.25, 0.25, 0.50};
        Coverage result;
        for (size_t k = 0; k < responses.size(); ++k) {
            const auto [shooter, foe] = advanceBoth(self, shot, other, {responses[k], motion.enemySteer, false});
            if (!safe(shooter, ready)) {
                if (seekContact) return Coverage{};
                continue;
            }
            const Vec ray = unit(shooter.angle);
            const Vec muzzle = shooter.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
            const Path shell = rayPath({muzzle, ray, 4.0}, 2);
            auto hit = [&](int age, Vec point) {
                return std::clamp((HIT_RADIUS - frameClearance(shell, age, point)) / 0.07, 0.0, 1.0);
            };
            const double first = hit(0, foe.pos);
            const double keep = hit(1, advance(foe, drive, 0.0, shooter.pos).pos);
            const double flip = hit(1, advance(foe, -drive, 0.0, shooter.pos).pos);
            const double second = 0.75 * std::min(keep, flip) + 0.25 * (keep + flip) / 2.0;
            result.twoTicks += weights[k] * (first + 0.92 * (1.0 - first) * second);
            result.launchTick += weights[k] * first;
        }
        return result;
    };
    // Once the preceding movement is visible, all launch hypotheses must
    // share a single steering and throttle command.
    auto bestRelease = [&](Pose self, Pose other, double seenDrive, Action& shot, Coverage best, bool firingNow) {
        const double drive = std::abs(seenDrive) > 0.3 ? seenDrive : 1.0;
        const Vec ahead = advanceOnMap(other, drive, motion.enemySteer).pos;
        const Vec back = advanceOnMap(other, -drive, motion.enemySteer).pos;
        const Coverage original = best;
        for (Vec target : {(ahead + back) / 2.0, ahead, back}) {
            const double turn = turnToward(self.angle, bearing(target - self.pos));
            for (double throttle : {1.0, 0.0}) {
                const Action candidate{throttle, turn, true};
                const Coverage test = releaseCoverage(self, other, seenDrive, candidate);
                if (firingNow && (test.launchTick < 0.65 || test.twoTicks < original.twoTicks ||
                                  test.launchTick < original.launchTick + 0.10)) continue;
                if (value(test) > value(best)) {
                    best = test;
                    shot = candidate;
                }
            }
        }
        return best;
    };
    if (ready == 1) {
        const Coverage original = move.fire ? releaseCoverage(zcyPose, enemy, motion.enemyDrive, move) : Coverage{};
        if (original.launchTick < 0.9)
            bestRelease(zcyPose, enemy, motion.enemyDrive, move, original, true);
        return move;
    }
    struct Lane { Coverage shot; double incoming = 0.0; };
    auto evaluate = [&](Action candidate) {
        const double drive = std::abs(motion.enemyDrive) > 0.3 ? motion.enemyDrive : 1.0;
        const std::array<double, 3> weights = std::abs(motion.enemyDrive) > 0.3 ?
            std::array<double, 3>{0.45, 0.35, 0.20} : std::array<double, 3>{0.25, 0.25, 0.50};
        const std::array<double, 3> branches{drive, -drive, 0.0};
        Lane lane;
        for (size_t i = 0; i < branches.size(); ++i) {
            const Action foeMove{branches[i], motion.enemySteer, false};
            Pose self = zcyPose, foe = enemy;
            Vec velocity = ownVelocity;
            double danger = 0.0;
            for (int tick = 1; tick < ready; ++tick) {
                const double steer = tick == 1 ? candidate.turn :
                    turnToward(self.angle, bearing(foe.pos - self.pos));
                const Action step{candidate.forward, steer, false};
                const auto [next, other] = advanceBoth(self, step, foe, foeMove);
                if (!safe(next, tick)) return Lane{{-1.0, 0.0}, 1.0};
                if (contested && tick >= std::max(1, motion.enemyReady)) {
                    // Test a shot at the current hull and one leading its last move.
                    // Only count travel before we can react independently to the shell.
                    for (double lead : {0.0, 2.0}) {
                        const Vec aim = self.pos + Vec(lead * velocity.x(), lead * velocity.y());
                        const auto [exposed, shooter] = advanceBoth(self, step, foe,
                            {branches[i], turnToward(foe.angle, bearing(aim - foe.pos)), false});
                        const Vec ray = unit(shooter.angle);
                        const Vec muzzle = shooter.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
                        const Path path = rayPath({muzzle, ray, 4.0}, 2);
                        const double instant = frameClearance(path, 0, exposed.pos);
                        double escape = 0.0;
                        for (const Vec& pos : nextDrivePositions(exposed, shooter.pos))
                            escape = std::max(escape, frameClearance(path, 1, pos));
                        const double margin = std::min(instant, escape);
                        danger = std::max(danger, std::clamp((HIT_RADIUS - margin) / 0.09, 0.0, 1.0));
                    }
                }
                velocity = next.pos - self.pos;
                self = next;
                foe = other;
            }
            Action shot;
            const Coverage covered = bestRelease(self, foe, branches[i], shot, {}, false);
            lane.shot.twoTicks += weights[i] * covered.twoTicks;
            lane.shot.launchTick += weights[i] * covered.launchTick;
            lane.incoming += weights[i] * danger;
        }
        return lane;
    };
    const Lane base = evaluate(move);
    if (base.shot.twoTicks >= 0.83 && (!seekContact || base.shot.launchTick >= 0.90)) return move;
    double best = std::max(0.58, value(base.shot) + 0.12);
    Action selected = move;
    const double direct = bearing(enemy.pos - zcyPose.pos);
    const std::array<double, 4> drives{move.forward, 1.0, -1.0, 0.0};
    const int count = seekContact ? 4 : (preparingEarly ? 3 : 2);
    for (int i = 0; i < count; ++i) {
        const double drive = drives[i];
        if (i > 0 && drive == move.forward) continue;
        for (double angle : {direct, direct - TURN_STEP, direct + TURN_STEP, zcyPose.angle}) {
            Action candidate{drive, turnToward(zcyPose.angle, angle), false};
            const Lane lane = evaluate(candidate);
            if (seekContact && (lane.shot.twoTicks < base.shot.twoTicks ||
                                lane.shot.launchTick < base.shot.launchTick + 0.12)) continue;
            if (lane.incoming <= base.incoming + 0.02 && value(lane.shot) > best) {
                selected = candidate;
                best = value(lane.shot);
            }
        }
    }
    return selected;
}

std::array<Vec, 7> ZcyBot::nextDrivePositions(Pose target, Vec other) const {
    std::array<Vec, 7> points;
    points[0] = target.pos;
    size_t i = 1;
    for (double drive : {-1.0, 1.0})
        for (double turn : {-1.0, 0.0, 1.0})
            points[i++] = advance(target, drive, turn, other).pos;
    return points;
}

void ZcyBot::observeShellEscape(const Observation& obs) {
    if (obs.frame == escapeSampleFrame) {
        const double miss = frameClearance(escapeSamplePath, 0, enemyPos);
        if (std::abs(miss - HIT_RADIUS) > 0.012) {
            expectedSecondTickHits += escapeSampleChance;
            seenSecondTickHits += miss < HIT_RADIUS;
            missedSecondTickShots += miss > HIT_RADIUS;
        }
    }
    escapeSampleFrame = -1;
    const double range = (enemyPos - zcyPose.pos).norm();
    if (obs.reload < 1.49 || range < 1.85 || range > 3.1) return;
    const Vec ray = unit(zcyPose.angle);
    const double distanceTravelled = MUZZLE + SUBSTEPS * SHELL_STEP;
    const Vec tip = zcyPose.pos + Vec(distanceTravelled * ray.x(), distanceTravelled * ray.y());
    for (const auto& shell : obs.outgoing) {
        if ((shell.pos - tip).norm() > 0.025 || shell.direction * ray < 0.999) continue;
        const Path next = rayPath(shell, 1, false);
        int hits = 0, escapes = 0;
        for (const Vec& pos : nextDrivePositions({enemyPos, obs.enemyHeading}, zcyPose.pos)) {
            const double miss = frameClearance(next, 0, pos);
            hits += miss < HIT_RADIUS - 0.012;
            escapes += miss > HIT_RADIUS + 0.012;
        }
        if (hits && escapes) {
            escapeSampleFrame = obs.frame + 1;
            escapeSamplePath = next;
            escapeSampleChance = double(hits) / (hits + escapes);
        }
        break;
    }
}

Action ZcyBot::aimWithMovement(const Observation& obs, Action move) const {
    const auto& now = motionSamples[obs.frame % motionSamples.size()];
    if (obs.reload > 0.1 || now.range < 1.85 || now.range > 3.7 ||
        lastClearLine != obs.frame || now.lateralSpeed < 0.06) return move;

    constexpr int flight = 3;
    const Pose start{enemyPos, obs.enemyHeading};
    const Pose hull = advance(zcyPose, move.forward, move.turn);
    const Vec axis = (enemyPos - zcyPose.pos) / now.range;
    struct Track {
        double weight, previousOffset;
        bool observedShot;
        std::array<Vec, flight> positions;
    };
    std::vector<Track> tracks;
    // Use only this game's observed replies to shots that offered both a hit
    // and an escape. Forced hits and shots outside reach reveal no preference.
    const double evasion = now.range <= 3.1 ?
        std::clamp((expectedSecondTickHits - seenSecondTickHits) / (0.75 + expectedSecondTickHits), 0.0, 1.0) : 0.0;
    struct Release {
        Pose first;
        std::array<Vec, 7> next;
        double weight;
    };
    std::vector<Release> releases;
    auto record = [&](const std::array<double, flight>& throttles, const std::array<double, flight>& turns,
                      double weight, double offset, bool confirmed) {
        Track track;
        track.weight = weight;
        track.previousOffset = offset;
        track.observedShot = confirmed;
        Pose target = start;
        for (int tick = 0; tick < flight; ++tick) {
            target = advance(target, throttles[tick], turns[tick], tick == 0 ? zcyPose.pos : hull.pos);
            track.positions[tick] = target.pos;
            if (tick == 0 && evasion > 0.0) {
                auto same = std::find_if(releases.begin(), releases.end(), [&](const Release& known) {
                    return squared(target.pos - known.first.pos) < 1e-10 &&
                        std::abs(target.angle - known.first.angle) < 1e-5;
                });
                if (same == releases.end()) releases.push_back({target, nextDrivePositions(target, hull.pos), weight});
                else same->weight += weight;
            }
        }
        tracks.push_back(track);
    };
    const double drive = now.enemyDrive, steer = now.enemySteer;
    for (double first : {drive, -drive}) {
        for (double next : {first, -first}) {
            const double weight = next == first ? 0.32 : 0.14;
            record({first, next, next}, {steer, steer, 0.0}, weight, 0.0, false);
        }
    }
    record({0.0, 0.0, 0.0}, {steer, 0.0, 0.0}, 0.08, 0.0, false);
    double evidence = 0.0;
    constexpr std::array<double, 5> leads{-1.0, -0.5, 0.0, 0.5, 1.0};
    std::array<double, leads.size()> hits{}, support{};
    auto flightTime = [&](const MotionSample& sample) {
        return std::clamp((sample.range - MUZZLE) / (SUBSTEPS * SHELL_STEP - sample.radial), 1.0, 3.0);
    };
    for (const auto& old : motionSamples) {
        if (!old.fired || old.frame < 0 || old.frame + flight > obs.frame || old.lateralRun == 0 ||
            std::abs(old.range - now.range) > 1.2) continue;
        const double sign = old.enemyDrive * drive < 0.0 ? -1.0 : 1.0;
        const double mirror = old.mirror * now.mirror;
        const double difference = 0.7 * std::abs(old.range - now.range)
            + 0.55 * std::abs(std::min(4, old.lateralRun) - std::min(4, now.lateralRun))
            + std::abs(old.headingForward * sign - now.headingForward)
            + 2.0 * std::abs(old.lateralSpeed - now.lateralSpeed)
            + 0.07 * std::abs(old.enemyReady - now.enemyReady)
            + 0.45 * (old.ourReload != now.ourReload);
        const double weight = 1.0 / ((1.0 + difference) * (1.0 + difference));
        std::array<double, flight> throttles, turns;
        bool continuous = true;
        for (int tick = 0; tick < flight; ++tick) {
            const int frame = old.frame + tick + 1;
            const auto& sample = motionSamples[frame % motionSamples.size()];
            continuous &= sample.frame == frame;
            throttles[tick] = sign * sample.enemyDrive;
            turns[tick] = mirror * sample.enemySteer;
        }
        if (!continuous) continue;
        const auto& first = motionSamples[(old.frame + 1) % motionSamples.size()];
        const double offset = (old.aimOffset - (first.position - old.position) * old.side) * mirror;
        record(throttles, turns, weight, offset, true);
        evidence += weight;
        // Test the other possible aims against the actual observed target
        // positions after that shot. The first position cannot depend on the
        // shot. Later observations are most relevant to a similar shell line.
        const Vec oldAxis(old.side.y(), -old.side.x());
        const double lateral = old.lateralSpeed * old.mirror;
        const Vec velocity(old.radial * oldAxis.x() + lateral * old.side.x(),
                           old.radial * oldAxis.y() + lateral * old.side.y());
        const double time = flightTime(old);
        for (size_t i = 0; i < leads.size(); ++i) {
            const double ahead = time * leads[i];
            const Vec target = old.position + Vec(ahead * velocity.x(), ahead * velocity.y());
            const Pose shooter = advance(old.beforeFiring, old.firingDrive,
                turnToward(old.beforeFiring.angle, bearing(target - old.beforeFiring.pos)), old.position);
            const Vec ray = unit(shooter.angle);
            if (ray * oldAxis < 0.5) continue;
            const Vec muzzle = shooter.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
            const Path shell = rayPath({muzzle, ray, 5.0}, flight);
            double firstHit = 0.0, laterHit = 0.0;
            for (int tick = 0; tick < flight; ++tick) {
                const Vec pos = motionSamples[(old.frame + tick + 1) % motionSamples.size()].position;
                const double margin = HIT_RADIUS - frameClearance(shell, tick, pos);
                const double hit = std::clamp(margin / 0.035, 0.0, 1.0);
                if (tick == 0) firstHit = hit;
                else laterHit = std::max(laterHit, hit);
            }
            const Vec rel = old.position - shooter.pos;
            const double aim = (rel * oldAxis) * (ray * old.side) / (ray * oldAxis) - rel * old.side;
            const double similarity = 1.0 / (1.0 + 2.5 * std::abs(aim - old.aimOffset));
            hits[i] += weight * (firstHit + (1.0 - firstHit) * similarity * laterHit);
            support[i] += weight * (firstHit + (1.0 - firstHit) * similarity);
        }
    }
    // Before we have fired often enough, the opponent's recent lane changes
    // still reveal how it moves when it can see our barrel coming around.
    // An unfired frame supplies only its next action. Once the shell would
    // be visible, branch again instead of reusing movements from a quiet lane.
    std::array<int, 3> selectedFrames{-1000, -1000, -1000};
    double quietEvidence = 0.0;
    for (int& selected : selectedFrames) {
        const MotionSample* example = nullptr;
        double best = 1.8;
        for (int frame = obs.frame - 1; frame >= std::max(1, obs.frame - 95); --frame) {
            const auto& old = motionSamples[frame % motionSamples.size()];
            if (old.frame != frame || old.fired || !old.clearWithoutOurShell || old.lateralRun == 0 ||
                old.ourReload > 5 || std::abs(old.range - now.range) > 1.15 ||
                std::any_of(selectedFrames.begin(), selectedFrames.end(), [&](int used) { return std::abs(frame - used) < 3; }))
                continue;
            if (motionSamples[(frame + 1) % motionSamples.size()].frame != frame + 1) continue;
            const double sign = old.enemyDrive * drive < 0.0 ? -1.0 : 1.0;
            const double error = 0.5 * std::abs(old.range - now.range)
                + 0.50 * std::abs(std::min(4, old.lateralRun) - std::min(4, now.lateralRun))
                + std::abs(sign * old.headingForward - now.headingForward)
                + 0.30 * std::abs(old.enemySteer * old.mirror - steer * now.mirror)
                + 0.025 * std::abs(std::remainder(old.ourBearingError - now.ourBearingError, 360.0))
                + 0.11 * std::abs(old.ourReload - now.ourReload) + 0.06 * std::abs(old.enemyReady - now.enemyReady);
            if (error < best) { best = error; example = &old; }
        }
        if (!example) break;
        selected = example->frame;
        const auto& first = motionSamples[(selected + 1) % motionSamples.size()];
        const double sign = example->enemyDrive * drive < 0.0 ? -1.0 : 1.0;
        const double mirror = example->mirror * now.mirror;
        const double firstDrive = sign * first.enemyDrive, firstTurn = mirror * first.enemySteer;
        const double weight = 1.0 / ((1.0 + best) * (1.0 + best));
        const double moving = std::abs(firstDrive) > 0.35 ? firstDrive : (drive < 0.0 ? -1.0 : 1.0);
        record({firstDrive, moving, moving}, {firstTurn, firstTurn, 0.0}, 0.4 * weight, 0.0, false);
        record({firstDrive, -moving, -moving}, {firstTurn, firstTurn, 0.0}, 0.4 * weight, 0.0, false);
        record({firstDrive, 0.0, 0.0}, {firstTurn, 0.0, 0.0}, 0.2 * weight, 0.0, false);
        quietEvidence += weight;
    }
    if (evidence < 0.40 && quietEvidence < 0.8 && evasion < 0.25) return move;
    const double currentTravel = flightTime(now) * now.lateralSpeed * now.mirror;

    auto utility = [&](Pose self) {
        const Vec ray = unit(self.angle);
        if (ray * axis < 0.5) return 0.0;
        const Vec muzzle = self.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
        const Path path = rayPath({muzzle, ray, 5.0}, flight);
        double immediate = 0.0, later = 0.0, laterWeight = 0.0, total = 0.0;
        for (const Track& track : tracks) {
            auto hit = [&](int tick) {
                const double margin = HIT_RADIUS - frameClearance(path, tick, track.positions[tick]);
                return std::clamp(margin / 0.065, 0.0, 1.0);
            };
            const double first = hit(0);
            const Vec delta = track.positions[0] - self.pos;
            const double offset = (delta * axis) * (ray * now.side) / (ray * axis) - delta * now.side;
            const double weight = track.weight * (1.0 - first) /
                (1.0 + (track.observedShot ? 3.0 * std::abs(offset - track.previousOffset) : 0.0));
            immediate += track.weight * first;
            later += weight * std::max(0.96 * hit(1), 0.90 * hit(2));
            laterWeight += weight;
            total += track.weight;
        }
        const double physical = (immediate + (total - immediate) * (laterWeight > 0.0 ? later / laterWeight : 0.0)) / total;
        const Vec relative = enemyPos - self.pos;
        const double aim = (relative * axis) * (ray * now.side) / (ray * axis) - relative * now.side;
        const double factor = aim / currentTravel;
        double value = physical;
        if (evidence >= 1.0 && std::abs(factor) <= 1.35) {
            const double index = std::clamp(2.0 * (factor + 1.0), 0.0, 4.0);
            const int low = std::min(3, int(index));
            const double part = index - low;
            const double mass = support[low] * (1.0 - part) + support[low + 1] * part;
            const double successes = hits[low] * (1.0 - part) + hits[low + 1] * part;
            value = std::max(immediate / total, (1.6 * physical + successes) / (1.6 + mass));
        }
        if (releases.empty()) return value;
        auto hit = [&](int tick, Vec pos) {
            return std::clamp((HIT_RADIUS - frameClearance(path, tick, pos)) / 0.045, 0.0, 1.0);
        };
        double covering = 0.0;
        for (const Release& release : releases) {
            const double first = hit(0, release.first.pos);
            double afterSeeing = 1.0;
            if (first < 1.0) {
                for (const Vec& pos : release.next) {
                    // The target now sees the actual shell. It can choose its
                    // next drive for this angle, then brake if the shell passes.
                    afterSeeing = std::min(afterSeeing, std::max(0.96 * hit(1, pos), 0.90 * hit(2, pos)));
                    if (afterSeeing == 0.0) break;
                }
            }
            covering += release.weight * (first + (1.0 - first) * afterSeeing);
        }
        return (1.0 - evasion) * value + evasion * covering / total;
    };
    const double original = utility(hull);
    if (move.fire && original >= 0.93) return move;
    // Respect a planned hold unless the shot already covers most responses.
    double best = move.fire ? original + 0.045 : (openingShotDeadline > obs.frame ? 0.89 : 0.72);
    Action selected = move;
    if (!move.fire && original > best) {
        selected.fire = true;
        best = original;
    }
    const bool aboutToFire = now.enemyReady <= 2;
    const double originalLateral = (hull.pos - zcyPose.pos) * now.side;
    const double zoneLimit = std::max(obs.zoneRadius, (hull.pos - obs.zone).norm());
    const double originalRisk = aboutToFire ? immediateReturnFire(obs, hull) : 0.0;
    auto tryAngle = [&](double angle, double drive) {
        const double turn = std::clamp(-angle / TURN_STEP, -1.0, 1.0);
        const Pose candidate = advance(zcyPose, drive, turn);
        if ((candidate.pos - obs.zone).norm() > zoneLimit + 0.01 || !checkFeasible(1, candidate, 0.02)) return;
        const double lateral = (candidate.pos - zcyPose.pos) * now.side;
        if (aboutToFire && (std::abs(lateral) + 0.025 < std::abs(originalLateral) ||
            (std::abs(originalLateral) > 0.06 && lateral * originalLateral < 0.0))) return;
        const bool changedDrive = drive != move.forward;
        const double value = utility(candidate) - (changedDrive ? 0.045 : 0.0);
        if (value > best) {
            if (changedDrive && aboutToFire && obs.enemyHp > 10.0 &&
                immediateReturnFire(obs, candidate) > originalRisk + 0.05) return;
            selected = {drive, turn, true};
            best = value;
        }
    };
    const Vec velocity(now.radial * axis.x() + now.lateralSpeed * now.mirror * now.side.x(),
                       now.radial * axis.y() + now.lateralSpeed * now.mirror * now.side.y());
    for (double factor : leads) {
        const double ahead = factor * flightTime(now);
        const Vec aim = enemyPos + Vec(ahead * velocity.x(), ahead * velocity.y());
        tryAngle(std::remainder(bearing(aim - zcyPose.pos) - zcyPose.angle, 360.0), move.forward);
    }
    constexpr double radius = HIT_RADIUS - 0.035, shellStep = SUBSTEPS * SHELL_STEP;
    auto searchThrottle = [&](double drive) {
        std::vector<double> edges{-double(TURN_STEP), double(TURN_STEP)};
        std::vector<double> angles{-TURN_STEP * selected.turn};
        const double travel = drive * TANK_STEP;
        for (const Track& track : tracks) {
            for (int tick = 0; tick < flight; ++tick) {
                const Vec delta = track.positions[tick] - zcyPose.pos;
                const double gap = delta.norm(), near = travel + MUZZLE + tick * shellStep, far = near + shellStep;
                if (gap < near - radius || gap > far + radius || gap <= radius) continue;
                const double along = std::clamp(std::sqrt(gap * gap - radius * radius), near, far);
                const double limit = (gap * gap + along * along - radius * radius) / (2.0 * gap * along);
                const double half = std::acos(std::clamp(limit, -1.0, 1.0)) / DEG;
                const double center = std::remainder(bearing(delta) - zcyPose.angle, 360.0);
                if (std::abs(center) > TURN_STEP + half) continue;
                edges.push_back(std::max(-double(TURN_STEP), center - half));
                edges.push_back(std::min(double(TURN_STEP), center + half));
                angles.push_back(std::clamp(center, -double(TURN_STEP), double(TURN_STEP)));
            }
        }
        std::sort(edges.begin(), edges.end());
        for (size_t i = 1; i < edges.size(); ++i)
            if (edges[i] - edges[i - 1] > 0.04) angles.push_back((edges[i] + edges[i - 1]) * 0.5);
        std::sort(angles.begin(), angles.end());
        angles.erase(std::unique(angles.begin(), angles.end()), angles.end());
        for (double angle : angles) tryAngle(angle, drive);
    };
    searchThrottle(move.forward);
    // One cell of travel takes four frames. On a close shot the extra quarter
    // cell on the firing tick can remove the opponent's entire response window.
    if (evasion >= 0.25 && !headingForZone) {
        for (double drive : {1.0, -1.0, 0.0})
            if (drive != move.forward) searchThrottle(drive);
    }
    return selected;
}

double ZcyBot::immediateReturnFire(const Observation& obs, Pose self) const {
    if (obs.frame - enemyShotFrame < 14) return 0.0;
    const Pose enemy{enemyPos, obs.enemyHeading};
    const double turn = turnToward(enemy.angle, bearing(self.pos - enemyPos));
    double danger = 0.0;
    for (int drive : {-1, 0, 1}) {
        const Pose other = advance(enemy, drive, turn, self.pos);
        const Vec ray = unit(other.angle);
        const Vec muzzle = other.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
        const double miss = frameClearance(rayPath({muzzle, ray, 2.0}, 1), 0, self.pos);
        danger = std::max(danger, std::clamp((HIT_RADIUS - miss) / 0.075, 0.0, 1.0));
    }
    return danger;
}

Action ZcyBot::chooseTwoTickShot(const Observation& obs, Action move) const {
    const Vec line = enemyPos - zcyPose.pos;
    const double range = line.norm();
    if (obs.reload > 0.1 || range < 1.85 || range > 3.35 || lastClearLine != obs.frame) return move;
    const Vec axis = line / range, side(-axis.y(), axis.x());
    const double facing = std::abs(std::remainder(bearing(line) - zcyPose.angle, 360.0));
    if (facing > TURN_STEP + 22.0) return move;

    // Both orders are submitted before this tick moves either tank. Learn the
    // other tank's first throttle at comparable releases. Once our shell is
    // visible, give it a free choice of evasive action on the second tick.
    const auto& now = motionSamples[obs.frame % motionSamples.size()];
    std::array<double, 3> throttleMass{1.0, 0.7, 1.0};
    const int currentThrottle = 1 + (now.enemyDrive > 0.35) - (now.enemyDrive < -0.35);
    throttleMass[currentThrottle] += 1.0;
    for (const auto& old : motionSamples) {
        if (!old.fired || old.frame < 0 || old.frame >= obs.frame ||
            std::abs(old.range - range) > 1.1) continue;
        const auto& next = motionSamples[(old.frame + 1) % motionSamples.size()];
        if (next.frame != old.frame + 1) continue;
        const double distance = std::abs(now.enemyDrive - old.enemyDrive) +
            std::abs(now.headingForward - old.headingForward) +
            0.07 * std::abs(now.enemyReady - old.enemyReady);
        const int throttle = 1 + (next.enemyDrive > 0.35) - (next.enemyDrive < -0.35);
        throttleMass[throttle] += 1.0 / ((1.0 + distance) * (1.0 + distance));
    }

    struct Response {
        Pose first;
        std::array<Vec, 9> second;
        double weight;
    };
    const Pose enemy{enemyPos, obs.enemyHeading};
    std::array<Response, 9> responses;
    size_t index = 0;
    double weightSum = 0.0;
    for (int drive : {-1, 0, 1}) {
        for (double turn : {-1.0, 0.0, 1.0}) {
            auto& response = responses[index++];
            response.first = advance(enemy, drive, turn, zcyPose.pos);
            response.weight = throttleMass[drive + 1] / (1.0 + std::abs(turn - now.enemySteer));
            weightSum += response.weight;
            size_t next = 0;
            for (int secondDrive : {-1, 0, 1})
                for (double secondTurn : {-1.0, 0.0, 1.0})
                    response.second[next++] = advance(response.first, secondDrive, secondTurn, zcyPose.pos).pos;
        }
    }
    // Recover joint two-tick responses. Reversing on the launch tick and
    // reversing only after seeing the shell produce different impact points.
    struct RecordedResponse {
        Vec first, second;
        double weight, visibleOffset;
    };
    std::vector<RecordedResponse> recorded;
    double support = 0.0;
    for (const auto& old : motionSamples) {
        if (!old.fired || old.frame < 0 || old.frame + 2 > obs.frame ||
            std::abs(old.range - range) > 1.4) continue;
        const auto& first = motionSamples[(old.frame + 1) % motionSamples.size()];
        const auto& second = motionSamples[(old.frame + 2) % motionSamples.size()];
        if (first.frame != old.frame + 1 || second.frame != old.frame + 2) continue;
        const double reflection = now.mirror * old.mirror;
        const double difference = 0.65 * std::abs(old.range - range)
            + std::abs(old.enemyDrive - now.enemyDrive)
            + std::abs(old.headingSide - now.headingSide)
            + std::abs(old.headingForward - now.headingForward)
            + 0.05 * std::abs(old.enemyReady - now.enemyReady);
        const double weight = 1.0 / ((1.0 + difference) * (1.0 + difference));
        const Pose one = advance(enemy, first.enemyDrive, reflection * first.enemySteer, zcyPose.pos);
        const Pose two = advance(one, second.enemyDrive, reflection * second.enemySteer, zcyPose.pos);
        // The target first sees the shell after both tanks have moved.
        const double offset = (old.aimOffset - (first.position - old.position) * old.side) * reflection;
        recorded.push_back({one.pos, two.pos, weight, offset});
        support += weight;
    }
    auto hit = [](double miss) { return std::clamp((HIT_RADIUS - miss) / 0.075, 0.0, 1.0); };
    auto coverage = [&](Pose self) {
        const Vec ray = unit(self.angle);
        const Vec muzzle = self.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
        const Path path = rayPath({muzzle, ray, 4.0}, 2);
        double total = 0.0;
        for (const auto& response : responses) {
            const double first = hit(frameClearance(path, 0, response.first.pos));
            double worstMiss = 0.0;
            if (first < 1.0) {
                for (Vec next : response.second)
                    worstMiss = std::max(worstMiss, frameClearance(path, 1, next));
            }
            const double second = first < 1.0 ? 0.90 * hit(worstMiss) : 0.0;
            total += response.weight * std::max(first, second);
        }
        const double robust = total / weightSum;
        if (recorded.size() < 2 || support < 0.60 || ray * axis < 0.5) return robust;
        double learned = 0.0, learnedMass = 0.0;
        for (const auto& example : recorded) {
            const Vec relative = example.first - self.pos;
            const double offset = (relative * axis) * (ray * side) / (ray * axis) - relative * side;
            // The first action precedes the shot. Condition only the response
            // after launch on where the target saw the shell pass.
            const double sameLine = 1.0 / (1.0 + 3.0 * std::abs(offset - example.visibleOffset));
            const double first = hit(frameClearance(path, 0, example.first));
            const double second = hit(frameClearance(path, 1, example.second));
            learned += example.weight * (first + (1.0 - first) * sameLine * 0.90 * second);
            learnedMass += example.weight * (first + (1.0 - first) * sameLine);
        }
        return (total / weightSum + learned) / (1.0 + learnedMass);
    };
    const Pose base = advance(zcyPose, move.forward, move.turn);
    const double original = coverage(base);
    if (move.fire && original >= 0.92) return move;
    const double baseRisk = immediateReturnFire(obs, base);
    const double zoneLimit = std::max(obs.zoneRadius, (base.pos - obs.zone).norm());
    double best = move.fire ? original + 0.10 : 0.74;
    Action selected = move;
    for (double drive : {move.forward, 1.0, 0.0}) {
        for (double lateral : {0.0, -0.16, 0.16, -0.32, 0.32, -0.48, 0.48}) {
            if (std::abs(lateral) > 0.32 && support < 0.60) continue;
            const Vec target = enemyPos + Vec(side.x() * lateral, side.y() * lateral);
            const double turn = turnToward(zcyPose.angle, bearing(target - zcyPose.pos));
            const Pose self = advance(zcyPose, drive, turn);
            if (!checkFeasible(1, self, 0.025) || (self.pos - obs.zone).norm() > zoneLimit + 0.01) continue;
            const double gain = coverage(self);
            if (gain <= best) continue;
            const double extraRisk = std::max(0.0, immediateReturnFire(obs, self) - baseRisk);
            const double value = gain - extraRisk * (obs.enemyHp <= 10.0 ? 0.22 : 0.95);
            if (value > best) {
                best = value;
                selected = {drive, turn, true};
            }
        }
    }
    if (!selected.fire || obs.frame != loadedSince || now.enemyReady < 4 ||
        enemyShotFrame < 0 || range > 2.85 || !paths.empty()) return selected;
    const auto& previous = motionSamples[(obs.frame + motionSamples.size() - 1) % motionSamples.size()];
    if (previous.frame != obs.frame - 1 || previous.range < range + 0.04) return selected;
    const double shootNow = coverage(advance(zcyPose, selected.forward, selected.turn));
    if (shootNow >= 0.83) return selected;

    const double turnIn = turnToward(zcyPose.angle, bearing(line));
    const Pose approach = advance(zcyPose, 1.0, turnIn);
    const double shrinkPerTick = 17.0 / 350.0;
    auto zoneAt = [&](int tick) {
        const int shrinking = std::clamp(obs.frame + tick, 400, 750) - std::clamp(obs.frame, 400, 750);
        return std::max(obs.zoneRadius - shrinkPerTick * shrinking, (zcyPose.pos - obs.zone).norm());
    };
    if ((approach.pos - obs.zone).norm() > zoneAt(1) + 0.01 ||
        (enemyPos - approach.pos).norm() > range - 0.08) return selected;

    // After one move we see the target's new heading. For each such observation
    // find a shot that still hits if the target reverses on the release tick.
    double nextCoverage = 0.0;
    for (const auto& response : responses) {
        const Vec direction = response.first.pos - approach.pos;
        const double turn = turnToward(approach.angle, bearing(direction));
        double bestFollowup = 0.0;
        for (double drive : {1.0, 0.0}) {
            const Pose hull = advance(approach, drive, turn, response.first.pos);
            if ((hull.pos - obs.zone).norm() > zoneAt(2) + 0.01) continue;
            const Vec ray = unit(hull.angle);
            const Vec muzzle = hull.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
            const Path shell = rayPath({muzzle, ray, 2.0}, 1);
            double worstMiss = 0.0;
            for (const Vec& target : response.second)
                worstMiss = std::max(worstMiss, frameClearance(shell, 0, target));
            bestFollowup = std::max(bestFollowup, hit(worstMiss));
        }
        nextCoverage += response.weight * bestFollowup;
    }
    if (nextCoverage / weightSum > std::max(0.72, shootNow + 0.14))
        return {1.0, turnIn, false};
    return selected;
}

Action ZcyBot::aimOpeningShot(const Observation& obs, Action move) const {
    if (!move.fire || obs.reload > 0.1 || obs.selfHp < 99.5 || obs.enemyHp < 99.5 ||
        lastDamageFrame >= 0 || lastCloseHit >= 0 || obs.frame < 2) return move;
    const auto& sample = motionSamples[obs.frame % motionSamples.size()];
    if (sample.range < 2.65 || std::abs(sample.enemyDrive) < 0.42 || stationaryFrames >= 3) return move;

    // Draw a loaded shot into the first close engagement. Check moving targets
    // along several legal routes before committing to the full reload.
    constexpr int maxFlight = 12;
    constexpr double shellTravel = SUBSTEPS * SHELL_STEP;
    const Pose start = advance(zcyPose, move.forward, move.turn);
    const int flight = std::clamp(int(std::ceil((sample.range + 1.0) / (shellTravel - TANK_STEP))), 2, maxFlight);
    if (sample.range > MUZZLE + flight * (shellTravel + TANK_STEP) + HIT_RADIUS) {
        move.fire = false;
        return move;
    }

    struct Motion {
        double weight;
        double turn;
        double laterDrive;
    };
    const double drive = sample.enemyDrive;
    const std::array<Motion, 5> alternatives{{
        {0.32, sample.enemySteer, drive},
        {0.22, 0.0, drive},
        {0.14, -1.0, drive},
        {0.14, 1.0, drive},
        {0.18, sample.enemySteer, drive > 0.0 ? -0.4 : 0.4}
    }};
    std::array<std::array<Vec, maxFlight>, alternatives.size()> target;
    for (size_t model = 0; model < alternatives.size(); ++model) {
        const auto& pattern = alternatives[model];
        Pose foe{enemyPos, obs.enemyHeading};
        for (int tick = 0; tick < flight; ++tick) {
            foe = advance(foe, tick == 0 ? drive : pattern.laterDrive,
                          tick < 3 ? pattern.turn : 0.0, start.pos);
            target[model][tick] = foe.pos;
        }
    }

    auto coverage = [&](Pose hull) {
        const Vec ray = unit(hull.angle);
        const Vec muzzle = hull.pos + Vec(ray.x() * MUZZLE, ray.y() * MUZZLE);
        const Path bullet = rayPath({muzzle, ray, 40.0}, flight);
        double score = 0.0;
        for (size_t model = 0; model < target.size(); ++model) {
            double certainty = 0.0;
            for (int tick = 0; tick < flight; ++tick) {
                const double miss = frameClearance(bullet, tick, target[model][tick]);
                const double hit = std::clamp((HIT_RADIUS - miss) / 0.12, 0.0, 1.0);
                certainty = std::max(certainty, hit / (1.0 + 0.07 * tick));
            }
            score += alternatives[model].weight * certainty;
        }
        return score;
    };

    const bool close = sample.range < 3.7;
    const double required = close ? 0.39 : 0.62;
    double best = coverage(start);
    if (best >= required) return move;
    const double zoneLimit = std::max(obs.zoneRadius - 0.1, (start.pos - obs.zone).norm());
    const bool nextIsSafe = checkFeasible(2, advance(start, move.forward, 0.0), 0.025);
    Action selected{move.forward, move.turn, false};
    const int arrival = std::clamp(int(std::ceil((sample.range - MUZZLE) / shellTravel)), 1, flight);
    for (const auto& track : target) {
        const double turn = turnToward(zcyPose.angle, bearing(track[arrival - 1] - start.pos));
        const Pose aimed = advance(zcyPose, move.forward, turn);
        if (!checkFeasible(1, aimed, 0.025) || (aimed.pos - obs.zone).norm() > zoneLimit + 0.01 ||
            (nextIsSafe && !checkFeasible(2, advance(aimed, move.forward, 0.0), 0.025))) continue;
        const double chance = coverage(aimed);
        if (chance < required || chance <= best) continue;
        selected = {move.forward, turn, true};
        best = chance;
    }
    return selected;
}

Action ZcyBot::prepareCloseShot(const Observation& obs, Action move) {
    const Vec line = enemyPos - zcyPose.pos;
    const double gap = line.norm();
    if (obs.reload > 0.1) openingShotDeadline = -1;
    if (gap < 2.12 || gap > 5.2 || lastClearLine != obs.frame || headingForZone ||
        enemyShotFrame < 0 || (move.fire && obs.enemyHp <= 10.0)) return move;

    constexpr int flightTicks = 3;
    constexpr double shellStep = SHELL_STEP * SUBSTEPS;
    constexpr double instantReach = MUZZLE + HIT_RADIUS + shellStep;
    const Vec axis = line / gap;
    const double closing = (ownVelocity - recentEnemyMotion) * axis;
    const bool opening = firstDamageDealtFrame < 0 && firstDamageTakenFrame < 0 && closing > 0.09 &&
                         gap - instantReach <= 7 * closing + TANK_STEP;
    if (!opening && gap > 4.4) return move;
    const int ownReady = std::max(1, int(std::lround(obs.reload * 10.0)));
    const int due = std::max(1, 15 - (obs.frame - enemyShotFrame));
    const int safeThrough = due - 2;
    const int heldTicks = loadedSince < 0 ? 0 : obs.frame - loadedSince;
    const int decisionTicks = openingShotDeadline < 0 ? 7 : std::max(1, openingShotDeadline - obs.frame + 1);
    const int latestRelease = opening ? std::min(due, decisionTicks) : std::min(safeThrough, 5 - heldTicks);
    if (latestRelease < ownReady || (!opening && latestRelease == ownReady)) return move;

    const auto& sample = motionSamples[obs.frame % motionSamples.size()];
    if (!opening && sample.lateralSpeed < 0.08 && sample.radial >= -0.07) return move;

    const Vec lateral(-axis.y(), axis.x());
    const Pose enemy{enemyPos, obs.enemyHeading};
    const double moving = sample.enemyDrive;
    const std::array<double, 4> drives{moving, 0.0, opening ? moving : -moving, moving};
    const std::array<double, 4> afterShot{moving, 0.0, -moving, -moving};
    const std::array<double, 4> weights = opening ? std::array<double, 4>{0.40, 0.15, 0.25, 0.20} :
                                                   std::array<double, 4>{0.50, 0.20, 0.30, 0.0};
    const size_t count = opening ? 4 : 3;
    const double currentRadius = (zcyPose.pos - obs.zone).norm();
    using Poses = std::array<Pose, drives.size()>;

    auto chance = [&](const Poses& hulls, const Poses& targets, int release) {
        const int flight = opening ? flightTicks : std::min(flightTicks, safeThrough - release + 1);
        double quality = 0.0;
        for (size_t track = 0; track < count; ++track) {
            const Pose& hull = hulls[track];
            Pose target = targets[track];
            // Even an aligned opponent must first reload and then cover the gap.
            // Use its earliest possible impact, allowing both tanks to close at full speed.
            const double launchGap = (target.pos - hull.pos).norm() - 2 * TANK_STEP * (due - release);
            const int counterImpact = due + std::max(0, int(std::ceil((launchGap - instantReach) / (shellStep + TANK_STEP))));
            const Vec ray = unit(hull.angle);
            const Vec muzzle = hull.pos + Vec(ray.x() * MUZZLE, ray.y() * MUZZLE);
            const Path shell = rayPath({muzzle, ray, 40.0}, flight);
            double hit = 0.0;
            for (int age = 0; age < flight; ++age) {
                if (opening && release + age > counterImpact) break;
                const double margin = HIT_RADIUS - frameClearance(shell, age, target.pos);
                const double trade = opening && release + age == counterImpact ? 0.62 : 1.0;
                hit = std::max(hit, trade * std::clamp(margin / 0.10, 0.0, 1.0) / (1.0 + 0.22 * age));
                if (hit >= 1.0) break;
                const double steer = release + age < 2 ? sample.enemySteer : 0.0;
                target = advance(target, afterShot[track], steer, hull.pos);
            }
            quality += weights[track] * hit;
        }
        return quality;
    };

    // Compare movement through the reload with the shot already requested by
    // the policy. A route must still work when the target brakes or reverses.
    struct Plan { Action first; double value = -1.0; int release = 0; };
    auto evaluate = [&](double drive, double offset, bool useOriginalFirst, bool baseline) {
        Poses hulls{zcyPose, zcyPose, zcyPose, zcyPose};
        Poses targets{enemy, enemy, enemy, enemy};
        Plan plan;
        const bool firesNow = baseline && ownReady == 1 && move.fire;
        const int end = firesNow ? 1 : latestRelease;
        for (int tick = 1; tick <= end; ++tick) {
            const double foeTurn = tick <= 2 ? sample.enemySteer : 0.0;
            const Pose& nominal = hulls[0];
            const Pose projected = advanceOnMap(targets[0], drives[0], foeTurn);
            const Vec aim = projected.pos + Vec(lateral.x() * offset, lateral.y() * offset);
            const double initialTurn = turnToward(nominal.angle, bearing(aim - nominal.pos));
            const Pose shifted = advance(nominal, drive, initialTurn, targets[0].pos);
            const Action tracking{drive, turnToward(nominal.angle, bearing(aim - shifted.pos)), false};
            const Action action = tick == 1 && useOriginalFirst ? move : tracking;
            if (tick == 1) plan.first = {action.forward, action.turn, false};

            const int shrink = std::clamp(obs.frame + tick, 400, 750) - std::clamp(obs.frame, 400, 750);
            const double radius = std::max(3.0, obs.zoneRadius - shrink * 17.0 / 350.0);
            const double zoneLimit = std::max(radius - 0.08, currentRadius);
            bool safe = true;
            // On this branch the opponent keeps approaching until the tick we fire.
            const auto reversal = opening ? advanceBoth(hulls[2], action, targets[2], {-moving, foeTurn, false}) :
                                           std::pair<Pose, Pose>{hulls[2], targets[2]};
            for (size_t track = 0; track < count; ++track) {
                auto [hull, foe] = advanceBoth(hulls[track], action, targets[track], {drives[track], foeTurn, false});
                hulls[track] = hull;
                targets[track] = foe;
                safe &= checkFeasible(tick, hull, 0.025) && (hull.pos - obs.zone).norm() <= zoneLimit;
            }
            if (!safe) break;
            if (tick < ownReady || (baseline && tick == 1 && !firesNow)) continue;

            Poses launchHulls = hulls, launchTargets = targets;
            if (opening) {
                if (!checkFeasible(tick, reversal.first, 0.025) || (reversal.first.pos - obs.zone).norm() > zoneLimit)
                    continue;
                launchHulls[2] = reversal.first;
                launchTargets[2] = reversal.second;
            }
            const double quality = chance(launchHulls, launchTargets, tick);
            const double room = lateralRoom(hulls[0].pos, targets[0].pos, obs.zone, radius);
            const double value = quality - 0.085 * (tick - ownReady) + 0.07 * room;
            if (value > plan.value) {
                plan.value = value;
                plan.release = tick;
                plan.first.fire = tick == 1;
            }
        }
        return plan;
    };
    const Plan normal = evaluate(move.forward, 0.0, true, true);
    if (move.fire && ownReady == 1 && normal.value >= 0.78) return move;

    Plan selected{move, std::max(0.64, normal.value + 0.14), 0};
    const Plan hold = evaluate(move.forward, 0.0, true, false);
    if (hold.value > selected.value) selected = hold;
    for (double drive : {1.0, 0.0, -1.0}) {
        for (double offset : {0.0, -0.24, 0.24}) {
            const Plan candidate = evaluate(drive, offset, false, false);
            if (candidate.value > selected.value) selected = candidate;
        }
    }
    if (opening && ownReady == 1 && selected.release > 1 && openingShotDeadline < 0)
        openingShotDeadline = obs.frame + selected.release - 1;
    return selected.first;
}

Action ZcyBot::escapeVisibleShells(const Observation& obs, Action move) const {
    if (paths.empty()) return move;
    const double gap = (enemyPos - zcyPose.pos).norm();
    if (paths.size() == 1 && obs.selfHp > 10 && gap >= 1.6 && gap <= 4.0 &&
        obs.reload <= 0.2 && lastClearLine == obs.frame && !headingForZone) {
        // The reachable offsets include continuous steering, sliding on either
        // wall axis, and both hulls stopping on contact. If all vertices are
        // inside the swept shell capsule, every legal move takes this hit.
        const Vec forward = unit(zcyPose.angle), side(-forward.y(), forward.x());
        const double lateral = TANK_STEP * std::sin(TURN_STEP * DEG);
        const Path& shell = paths.front();
        auto struck = [&](Vec offset) {
            return frameClearance(shell, 0, zcyPose.pos + offset) < HIT_RADIUS - 0.025;
        };
        bool unavoidable = struck(Vec());
        for (double along : {-TANK_STEP, TANK_STEP}) for (double cross : {-lateral, lateral}) {
            const Vec delta(forward.x()*along + side.x()*cross, forward.y()*along + side.y()*cross);
            unavoidable = unavoidable && struck(delta) && struck(Vec(delta.x(), 0)) && struck(Vec(0, delta.y()));
        }
        if (unavoidable) {
            const int arrival = std::clamp(int(std::ceil((gap - MUZZLE) / (SHELL_STEP * SUBSTEPS))), 1, 3);
            const Vec target = forecast[std::min(3, arrival - 1 + int(obs.reload > 0.1))];
            const Pose planned = advance(zcyPose, move.forward, move.turn);
            const double turn = turnToward(zcyPose.angle, bearing(target - planned.pos));
            const Pose aligned = advance(zcyPose, move.forward, turn);
            const double zoneLimit = std::max(obs.zoneRadius, (planned.pos - obs.zone).norm());
            if ((aligned.pos - obs.zone).norm() <= zoneLimit &&
                clearShot(aligned.pos, unit(aligned.angle), target, arrival + 1, HIT_RADIUS - 0.04))
                return {move.forward, turn, obs.reload <= 0.1};
        }
    }
    constexpr int horizon = 4;
    auto withinReach = [&](Vec position, int first) {
        for (int k = first; k <= horizon; ++k) {
            const double limit = HIT_RADIUS + 0.025 + (k - first + 1) * TANK_STEP;
            for (const auto& path : paths)
                if (frameClearance(path, k - 1, position) <= limit) return true;
        }
        return false;
    };
    if (!withinReach(zcyPose.pos, 1)) return move;
    const auto& motion = motionSamples[obs.frame % motionSamples.size()];
    const Pose opponent{enemyPos, obs.enemyHeading};
    int remaining = 900;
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
    if (canEscape(canEscape, zcyPose, opponent, 1, move.forward, move.turn) || remaining == 0) return move;

    Action selected = move;
    double best = -std::numeric_limits<double>::infinity();
    const Vec line = enemyPos - zcyPose.pos;
    const double range = line.norm();
    const int flight = std::clamp(int(std::ceil((range - MUZZLE - 0.15) / 1.2)), 1, 4);
    for (double drive : {move.forward, -1.0, 0.0, 1.0}) {
        for (double turn : {move.turn, turnToward(zcyPose.angle, bearing(line)), 0.0, -1.0, 1.0}) {
            if (!canEscape(canEscape, zcyPose, opponent, 1, drive, turn)) continue;
            const Pose next = advance(zcyPose, drive, turn);
            const Vec ray = unit(next.angle);
            const bool aimed = range < 10.0 && (clearShot(next.pos, ray, enemyPos, 1, HIT_RADIUS - 0.04) ||
                clearShot(next.pos, ray, forecast[flight - 1], flight, HIT_RADIUS - 0.04));
            const bool fire = obs.reload <= 0.1 && (aimed || (move.fire && turn == move.turn));
            const double merit = (fire ? 2.0 : 0.0) - 0.32 * std::abs(turn - move.turn) -
                0.12 * std::abs(drive - move.forward) - 0.004 * std::abs(std::remainder(
                    bearing(enemyPos - next.pos) - next.angle, 360.0));
            if (merit > best) {
                best = merit;
                selected = {drive, turn, fire};
            }
        }
    }
    return selected;
}

Action ZcyBot::finishContactShot(const Observation& obs, Action move) const {
    const Vec line = enemyPos - zcyPose.pos;
    const double reach = MUZZLE + SUBSTEPS * SHELL_STEP + HIT_RADIUS;
    if (obs.reload > 0.1 || line.norm() > reach + TANK_STEP) return move;

    // Forward, reverse and partial throttle all end inside this rectangle.
    // Its axis projections include sliding along a wall on either coordinate.
    const Vec forward = unit(obs.enemyHeading);
    const Vec side(-forward.y(), forward.x());
    const double across = TANK_STEP * std::sin(TURN_STEP * DEG);
    std::array<Vec, 12> corners;
    int count = 0;
    for (double along : {-TANK_STEP, TANK_STEP}) {
        for (double lateral : {-across, across}) {
            const Vec end(forward.x() * along + side.x() * lateral,
                          forward.y() * along + side.y() * lateral);
            corners[count++] = enemyPos + end;
            corners[count++] = enemyPos + Vec(end.x(), 0);
            corners[count++] = enemyPos + Vec(0, end.y());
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
    auto coversAfterMove = [&](const Pose& hull) {
        if (!covers(hull)) return false;
        // Both simultaneous moves may be cancelled when the hulls meet.
        return (enemyPos - hull.pos).norm() > 2 * TANK_RADIUS + TANK_STEP ||
               covers({zcyPose.pos, hull.angle});
    };
    const Pose planned = advance(zcyPose, move.forward, move.turn);
    if (coversAfterMove(planned)) return {move.forward, move.turn, true};

    const bool enemyLoaded = obs.frame - enemyShotFrame >= 14;
    const bool exposed = (planned.pos - enemyPos).norm() <= reach + TANK_STEP;
    const double zoneLimit = std::max(obs.zoneRadius, (planned.pos - obs.zone).norm());
    const double turn = turnToward(zcyPose.angle, bearing(line));
    for (double drive : {move.forward, 1.0, 0.0, -1.0}) {
        const Pose hull = advance(zcyPose, drive, turn);
        if ((hull.pos - obs.zone).norm() > zoneLimit + 1e-6 ||
            !checkFeasible(1, hull, 0.02) || !coversAfterMove(hull)) continue;
        if (enemyLoaded && !exposed && obs.enemyHp > 10.0) continue;
        if (!paths.empty() && !checkFeasible(2, advance(hull, drive, 0), 0.02)) continue;
        return {drive, turn, true};
    }
    return move;
}

Action ZcyBot::aimFromShotHistory(const Observation& obs, Action baseline, bool bothLoaded) {
    const bool followUp = bothLoaded && obs.frame == loadedApproachFrame + 1;
    if ((!baseline.fire && !followUp) || obs.reload > 0.1 || lastClearLine != obs.frame) return baseline;
    const auto& now = motionSamples[obs.frame % motionSamples.size()];
    if (now.range < 2.75 || now.range > 4.8 || (!bothLoaded && now.lateralSpeed < 0.065)) return baseline;

    constexpr int flight = 4;
    struct Example {
        const MotionSample* shot = nullptr;
        double error = 2.1;
    };
    std::array<Example, 5> matches;
    for (const auto& shot : motionSamples) {
        if (!shot.fired || shot.frame + flight > obs.frame || std::abs(shot.range - now.range) > 1.4) continue;
        if (bothLoaded && shot.enemyReady > 1) continue;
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
        double visibleOffset = 0.0;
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
        const auto& first = motionSamples[(shot.frame + 1) % motionSamples.size()];
        route.visibleOffset = (shot.aimOffset - (first.position - shot.position) * shot.side) * reflection;
        route.historical = true;
        Pose target{enemyPos, obs.enemyHeading};
        for (int tick = 0; tick < flight; ++tick) {
            const auto& action = motionSamples[(shot.frame + tick + 1) % motionSamples.size()];
            target = advance(target, action.enemyDrive, action.enemySteer * reflection, tick == 0 ? zcyPose.pos : base.pos);
            route.positions[tick] = target.pos;
        }
        tracks.push_back(route);
    }
    const bool midRange = now.range >= 3.0 && now.range <= 4.35;
    if (tracks.size() < 3 && !midRange) return baseline;
    // The opponent can reverse before seeing our shell, or react one tick later.
    auto addResponse = [&](double firstDrive, double nextDrive, double weight) {
        Trajectory route;
        route.weight = weight;
        Pose target{enemyPos, obs.enemyHeading};
        for (int tick = 0; tick < flight; ++tick) {
            target = advance(target, tick == 0 ? firstDrive : nextDrive,
                             tick <= 1 ? now.enemySteer : 0.0, tick == 0 ? zcyPose.pos : base.pos);
            route.positions[tick] = target.pos;
        }
        tracks.push_back(route);
    };
    if (bothLoaded) {
        // The launch move is chosen before the shell is visible. Only a
        // confirmed shot provides an example of the response one tick later.
        std::array<double, 3> launchWeight{1.0, 1.0, 1.0};
        std::array<std::array<double, 3>, 3> responseWeight;
        for (auto& row : responseWeight) row.fill(1.0);
        auto driveBin = [](double drive) { return 1 + (drive > 0.35) - (drive < -0.35); };
        for (const MotionSample& past : motionSamples) {
            if (past.frame < 0 || past.frame >= obs.frame || !past.clearWithoutOurShell ||
                past.ourReload > 1 || past.enemyReady > 1 || std::abs(past.range - now.range) > 1.0) continue;
            const auto& launch = motionSamples[(past.frame + 1) % motionSamples.size()];
            if (launch.frame != past.frame + 1) continue;
            const double difference = 2.0 * std::abs(past.enemyDrive - now.enemyDrive) +
                std::abs(past.headingForward - now.headingForward) +
                std::abs(past.range - now.range) + std::abs(past.lateralSpeed - now.lateralSpeed);
            const double weight = 1.0 / ((1.0 + difference) * (1.0 + difference));
            const int first = driveBin(launch.enemyDrive);
            launchWeight[first] += weight;
            const auto& reply = motionSamples[(past.frame + 2) % motionSamples.size()];
            if (past.fired && reply.frame == past.frame + 2 && reply.frame <= obs.frame)
                responseWeight[first][driveBin(reply.enemyDrive)] += weight;
        }
        const double total = launchWeight[0] + launchWeight[1] + launchWeight[2];
        for (int first = 0; first < 3; ++first) {
            const auto& row = responseWeight[first];
            const double rowTotal = row[0] + row[1] + row[2];
            for (int next = 0; next < 3; ++next)
                addResponse(first - 1.0, next - 1.0, 2.0 * launchWeight[first] / total * row[next] / rowTotal);
        }
    } else {
        const double moving = now.enemyDrive;
        addResponse(moving, moving, 0.55);
        addResponse(-moving, -moving, 0.55);
        addResponse(moving, -moving, 0.40);
        addResponse(moving, 0.0, 0.30);
    }

    const Vec axis = (enemyPos - zcyPose.pos) / now.range;
    auto score = [&](Pose shooter) {
        const Vec ray = unit(shooter.angle);
        const double along = ray * axis;
        if (along < 0.5) return 0.0;
        const Vec muzzle = shooter.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
        const Path shell = rayPath({muzzle, ray, 40.0}, flight);
        double hits = 0.0, support = 0.0;
        for (const Trajectory& track : tracks) {
            const Vec target = track.positions.front() - shooter.pos;
            const double offset = (target * axis) * (ray * now.side) / along - target * now.side;
            const double similarity = track.historical ?
                1.0 / (1.0 + 3.0 * std::abs(offset - track.visibleOffset)) : 1.0;
            const double first = std::clamp((HIT_RADIUS - frameClearance(shell, 0, track.positions[0])) / 0.10, 0.0, 1.0);
            double later = 0.0;
            for (int tick = 1; tick < flight; ++tick) {
                const double miss = frameClearance(shell, tick, track.positions[tick]);
                later = std::max(later, std::clamp((HIT_RADIUS - miss) / 0.10, 0.0, 1.0) / (1.0 + tick * 0.08));
            }
            hits += track.weight * (first + (1.0 - first) * similarity * later);
            support += track.weight * (first + (1.0 - first) * similarity);
        }
        return hits / support;
    };

    const double baseScore = score(base);
    if (baseScore >= 0.76) return {baseline.forward, baseline.turn, true};
    const bool canEvadeNext = checkFeasible(2, advance(base, baseline.forward, 0.0), 0.025);
    const double zoneLimit = std::max(obs.zoneRadius - 0.10, (base.pos - obs.zone).norm());
    const double baseRoom = bothLoaded ? lateralRoom(base.pos, enemyPos, obs.zone, obs.zoneRadius) : 0.0;
    double best = std::max(0.47, baseScore + 0.14);
    Action selected = baseline;
    if (followUp && baseScore >= 0.47) selected.fire = true;
    auto tryHeading = [&](double relativeAngle) {
        const double turn = std::clamp(-relativeAngle / TURN_STEP, -1.0, 1.0);
        const Pose candidate = advance(zcyPose, baseline.forward, turn);
        if ((candidate.pos - obs.zone).norm() > zoneLimit + 0.01 || !checkFeasible(1, candidate, 0.025) ||
            (canEvadeNext && !checkFeasible(2, advance(candidate, baseline.forward, 0.0), 0.025))) return;
        if (bothLoaded && lateralRoom(candidate.pos, enemyPos, obs.zone, obs.zoneRadius) + 0.04 < baseRoom) return;
        const double value = score(candidate);
        if (value > best) {
            best = value;
            selected.turn = turn;
            selected.fire = true;
        }
    };

    // A ray between two predicted centers can still intersect both hit circles.
    // Clip each circle to the shell's travel during that particular tick.
    constexpr double radius = HIT_RADIUS - 0.05;
    constexpr double shellStep = SHELL_STEP * SUBSTEPS;
    std::vector<double> edges{-double(TURN_STEP), double(TURN_STEP)};
    if (bothLoaded) {
        for (const Vec& prediction : shotForecast)
            tryHeading(std::remainder(bearing(prediction - base.pos) - zcyPose.angle, 360.0));
    }
    for (const Trajectory& track : tracks) {
        for (int tick = 0; tick < flight; ++tick) {
            const Vec delta = track.positions[tick] - base.pos;
            const double length = delta.norm();
            const double near = MUZZLE + tick * shellStep, far = near + shellStep;
            if (length + radius < near || length - radius > far || length <= radius) continue;
            const double along = std::clamp(std::sqrt(length * length - radius * radius), near, far);
            const double cosine = (length * length + along * along - radius * radius) / (2.0 * length * along);
            const double half = std::acos(std::clamp(cosine, -1.0, 1.0)) / DEG;
            const double center = std::remainder(bearing(delta) - zcyPose.angle, 360.0);
            if (std::abs(center) > TURN_STEP + half) continue;
            edges.push_back(std::max(-double(TURN_STEP), center - half));
            edges.push_back(std::min(double(TURN_STEP), center + half));
            tryHeading(center);
        }
    }
    std::sort(edges.begin(), edges.end());
    for (size_t i = 1; i < edges.size(); ++i) {
        if (edges[i] > edges[i - 1] + 0.05) tryHeading(0.5 * (edges[i - 1] + edges[i]));
    }
    if (!bothLoaded || !selected.fire || loadedSince <= loadedApproachFrame || !paths.empty()) return selected;

    // If neither direction of the opponent's strafe is covered, price the
    // option of observing its next move before committing a 15-tick reload.
    const double shootNow = score(advance(zcyPose, selected.forward, selected.turn));
    if (shootNow >= 0.70) return selected;
    const Pose enemy{enemyPos, obs.enemyHeading};
    const Action approach{1.0, turnToward(zcyPose.angle, bearing(enemyPos - zcyPose.pos)), false};
    double nextChance = 0.0;
    for (double firstDrive : {-1.0, 0.0, 1.0}) {
        const auto [self, target] = advanceBoth(zcyPose, approach, enemy, {firstDrive, now.enemySteer, false});
        if ((self.pos - enemyPos).norm() + 0.08 >= now.range ||
            (self.pos - obs.zone).norm() > zoneLimit + 0.01 ||
            lateralRoom(self.pos, target.pos, obs.zone, obs.zoneRadius) + 0.04 < baseRoom) return selected;
        // Bound the enemy's two turns and movement from the observed heading;
        // a loaded opponent that can already cover the approach gets no delay.
        const Vec toUs = self.pos - enemyPos;
        const double margin = std::asin(std::min(1.0, (HIT_RADIUS + 3.0 * TANK_STEP) / toUs.norm())) / DEG;
        if (std::abs(std::remainder(bearing(toUs) - enemy.angle, 360.0)) <= 2.0 * TURN_STEP + margin)
            return selected;

        std::array<std::array<Vec, 3>, 3> routes;
        for (int drive = -1; drive <= 1; ++drive) {
            Pose other = target;
            for (Vec& point : routes[drive + 1]) {
                other = advance(other, drive, now.enemySteer, self.pos);
                point = other.pos;
            }
        }
        double bestReply = 0.0;
        for (const auto& route : routes) {
            const double turn = turnToward(self.angle, bearing(route[1] - self.pos));
            const Pose shooter = advance(self, 1.0, turn, target.pos);
            if ((shooter.pos - obs.zone).norm() > zoneLimit + 0.01) continue;
            const Vec ray = unit(shooter.angle);
            const Vec muzzle = shooter.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
            const Path shell = rayPath({muzzle, ray, 5.0}, 3);
            double hits = 0.0;
            for (const auto& response : routes) {
                double miss = std::numeric_limits<double>::infinity();
                for (int tick = 0; tick < 3; ++tick)
                    miss = std::min(miss, frameClearance(shell, tick, response[tick]));
                hits += std::clamp((HIT_RADIUS - miss) / 0.10, 0.0, 1.0);
            }
            bestReply = std::max(bestReply, hits / routes.size());
        }
        nextChance += bestReply / 3.0;
    }
    if (nextChance > shootNow + 0.12) {
        loadedApproachFrame = obs.frame;
        return approach;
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

Action ZcyBot::contestFirstContact(const Observation& obs, Action baseline, bool close) const {
    constexpr int flight = 4, reloadCycle = 15;
    constexpr double instantReach = MUZZLE + SUBSTEPS * SHELL_STEP + HIT_RADIUS;
    const Vec line = enemyPos - zcyPose.pos;
    const double range = line.norm();
    const int ready = std::max(1, int(std::lround(obs.reload * 10)));
    const int foeReady = std::max(1, 15 - (obs.frame - enemyShotFrame));
    if (range < 0.75 || range > 6.2 || lastClearLine != obs.frame || obs.frame < 2 ||
        (!close && (range <= instantReach || std::max(ready, foeReady) > 6))) return baseline;
    const auto& motion = motionSamples[obs.frame % motionSamples.size()];
    const bool enemyWindow = foeReady <= 6 && ready >= foeReady + 3;
    std::array<double, 2> enemyOffsets{};
    bool measuredAim = false;
    if (close) {
        if (ready != 1 && !enemyWindow) return baseline;
        // A lost shot must have had time to arrive. Check failures at comparable ranges.
        bool missedAtContact = false;
        if (ready == 1 && motion.lateralSpeed > 0.07) {
            for (const auto& shot : motionSamples) {
                if (shot.fired && shot.frame > lastDamageFrame && obs.frame - shot.frame >= flight &&
                    obs.frame - shot.frame <= 45 && std::abs(shot.range - range) < 0.7) {
                    missedAtContact = true;
                    break;
                }
            }
        }
        std::vector<double> offsets;
        int centered = 0, centerHits = 0, movingTargets = 0;
        for (const auto& shot : enemyExamples) {
            if (shot.frame < 0 || obs.frame - shot.frame > 100 || shot.range > 3.65) continue;
            offsets.push_back(shot.offset);
            if (std::abs(shot.offset) > HIT_RADIUS / 2) continue;
            ++centered;
            centerHits += shot.hit;
            movingTargets += std::abs(shot.lateral) > 0.07;
        }
        measuredAim = centered >= 2 && centerHits > 0 && movingTargets > 0 &&
                      2 * centered > int(offsets.size());
        if (!missedAtContact && !(enemyWindow && measuredAim)) return baseline;
        if (measuredAim) {
            std::sort(offsets.begin(), offsets.end());
            const size_t last = offsets.size() - 1;
            enemyOffsets = {offsets[last / 4], offsets[(3 * last + 3) / 4]};
        }
    }
    const int ourLast = close ? std::min(ready + 2, reloadCycle) : 6;
    const int theirLast = close ? std::min(foeReady + 1, reloadCycle) : 6;
    const int lastRelease = std::max(ourLast, theirLast);
    const int horizon = lastRelease + flight - 1;

    // An opponent can hold a loaded shot until we enter its sights. Start
    // turning while there is still time to win the first close-range hit.
    const Vec axis = line / range;
    const double closing = (ownVelocity - recentEnemyMotion) * axis;
    const double foeError = std::abs(std::remainder(bearing(zcyPose.pos - enemyPos) - obs.enemyHeading, 360.0));
    if ((range > 3.6 && closing < 0.10) || (!close && foeError > 85.0)) return baseline;
    const Pose normal = advance(zcyPose, baseline.forward, baseline.turn);
    if (!close && baseline.fire && clearShot(normal.pos, unit(normal.angle), enemyPos, 1, HIT_RADIUS - 0.10))
        return baseline;

    using Track = std::array<Pose, reloadCycle + flight>;
    auto hitValue = [&](Pose shooter, Vec ray, const Track& target, int release, int firstReady) {
        const Vec muzzle = shooter.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
        const Path shell = rayPath({muzzle, ray, 40.0}, flight);
        double best = 0.0;
        for (int age = 0; age < flight; ++age) {
            const double margin = HIT_RADIUS - frameClearance(shell, age, target[release + age].pos);
            const double confidence = std::clamp(margin / 0.13, 0.0, 1.0);
            best = std::max(best, confidence / (1.0 + 0.15 * (release - firstReady + age)));
        }
        return best;
    };

    const int flightToUs = std::clamp(int(std::ceil((range - MUZZLE - HIT_RADIUS) / (SUBSTEPS * SHELL_STEP))), 1, flight);
    const double aimMargin = std::max(std::abs(enemyOffsets[0]), std::abs(enemyOffsets[1]));
    const double crossAngle = std::asin(std::min(1.0, (HIT_RADIUS + aimMargin) / (flightToUs * TANK_STEP))) / DEG;
    struct Contact { Action action; double score = 0.0, immediate = 0.0, exposure = 0.0, countershot = 0.0; };
    const bool wantsFirst = obs.selfHp <= obs.enemyHp && (firstDamageDealtFrame < 0 ||
        (firstDamageTakenFrame >= 0 && firstDamageTakenFrame < firstDamageDealtFrame));
    const int models = close ? 4 : 3;
    auto evaluate = [&](double drive, double wing, double leadScale, bool changeDrive, bool keep) {
        Contact plan{baseline};
        double laterOpportunity = 0.0;
        // Lock the first action before branching on the opponent's response.
        const double lead = std::clamp((range - MUZZLE) / (SUBSTEPS * SHELL_STEP), 1.0, 3.0);
        const Vec aim = enemyPos + Vec(leadScale * lead * recentEnemyMotion.x(), leadScale * lead * recentEnemyMotion.y());
        if (!keep) plan.action = {drive, turnToward(zcyPose.angle, bearing(aim - zcyPose.pos) + wing), false};
        for (int model = 0; model < models; ++model) {
            Track us, foe;
            std::array<Action, reloadCycle + flight> moves;
            std::array<double, reloadCycle + flight> throttles{};
            us[0] = zcyPose;
            foe[0] = {enemyPos, obs.enemyHeading};
            double cost = 0.0;
            for (int tick = 1; tick <= horizon; ++tick) {
                const Pose self = us[tick - 1], other = foe[tick - 1];
                double enemyDrive = motion.enemyDrive;
                if (close) {
                    // The opponent can reverse on release or after seeing our shell.
                    if (model == 1 && tick >= ready) enemyDrive = -enemyDrive;
                    if (model == 2 && tick > ready) enemyDrive = -enemyDrive;
                    if (model == 3 && tick >= ready) enemyDrive = 0.0;
                } else if (tick > 1 && model != 0) {
                    enemyDrive = model == 1 ? 0.0 : -enemyDrive;
                }
                const Vec velocity = tick == 1 ? recentEnemyMotion : other.pos - foe[tick - 2].pos;
                const Vec target = other.pos + Vec(lead * velocity.x(), lead * velocity.y());
                const double spare = TURN_STEP * std::max(0, ready - tick);
                const bool shellPassed = enemyWindow && tick >= foeReady + flightToUs;
                const double offset = close ? (shellPassed ? 0.0 : std::clamp(wing, -spare, spare)) :
                                              (tick < ready ? wing : 0.0);
                double ourDrive = drive;
                if (changeDrive && tick >= foeReady)
                    ourDrive = tick <= foeReady + 1 ? -drive : 1.0;
                const Action next = tick == 1 ? plan.action : Action{ourDrive,
                    turnToward(self.angle, bearing(target - self.pos) + offset), false};
                moves[tick] = next;
                throttles[tick] = enemyDrive;
                const double steer = tick == 1 && model == 0 ? motion.enemySteer :
                    turnToward(other.angle, bearing(self.pos - other.pos));
                auto [ours, theirs] = advanceBoth(self, next, other, {enemyDrive, steer, false});
                us[tick] = ours;
                foe[tick] = theirs;
                if (!checkFeasible(tick, ours, 0.02)) cost += tick == 1 ? 4.0 : 0.8;
                const int shrink = std::clamp(obs.frame + tick, 400, 750) - std::clamp(obs.frame, 400, 750);
                const double radius = obs.zoneRadius - shrink * 17.0 / 350.0;
                cost += 0.3 * std::max(0.0, (ours.pos - obs.zone).norm() - radius);
            }
            double later = 0.0, incoming = 0.0;
            for (int tick = ready; tick <= ourLast; ++tick) {
                const double value = hitValue(us[tick], unit(us[tick].angle), foe, tick, close ? ready : 1);
                if (tick == 1) plan.immediate += value / models;
                else later = std::max(later, value);
            }
            laterOpportunity += later / models;
            for (int tick = foeReady; tick <= theirLast; ++tick) {
                const Pose other = foe[tick];
                const Vec velocity = tick == 1 ? ownVelocity : us[tick - 1].pos - us[tick - 2].pos;
                for (int guess = 0; guess < 2; ++guess) {
                    const Vec prior = us[tick - 1].pos;
                    const double prediction = guess == 0 ? 0.0 : lead;
                    Vec target = prior + Vec(prediction * velocity.x(), prediction * velocity.y());
                    if (measuredAim) {
                        const Vec direction = prior - other.pos;
                        const double distance = std::max(0.01, direction.norm());
                        const Vec across(-direction.y() / distance, direction.x() / distance);
                        const double speed = velocity * across;
                        const double mirror = std::copysign(1.0, std::abs(speed) > 0.035 ? speed : unit(us[tick-1].angle) * across);
                        const double offset = mirror * enemyOffsets[guess];
                        target = prior + Vec(offset * across.x(), offset * across.y());
                    }
                    const double angle = foe[tick - 1].angle;
                    const double turn = turnToward(angle, bearing(target - other.pos));
                    if (!close) {
                        incoming = std::max(incoming, hitValue(other, unit(angle - TURN_STEP * turn), us, tick, 1));
                        continue;
                    }
                    // Changing the opponent's firing angle also changes its move and any hull contact.
                    auto [hull, shooter] = advanceBoth(us[tick - 1], moves[tick], foe[tick - 1],
                                                       {throttles[tick], turn, false});
                    const Vec ray = unit(shooter.angle);
                    const Vec muzzle = shooter.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
                    const Path shell = rayPath({muzzle, ray, 40.0}, flight);
                    for (int age = 0; age < flight && shell.length >= age * SUBSTEPS * SHELL_STEP; ++age) {
                        const double miss = frameClearance(shell, age, hull.pos);
                        const double hit = std::clamp((HIT_RADIUS - miss) / 0.10, 0.0, 1.0);
                        incoming = std::max(incoming, hit / (1.0 + 0.15 * (tick - 1 + age)));
                        if (hit >= 1.0 || age + 1 == flight) break;
                        const int step = tick + age + 1;
                        const double steer = turnToward(shooter.angle, bearing(hull.pos - shooter.pos));
                        const auto next = advanceBoth(hull, moves[step], shooter, {throttles[step], steer, false});
                        hull = next.first;
                        shooter = next.second;
                    }
                }
            }
            const double lastGap = (us[lastRelease].pos - foe[lastRelease].pos).norm();
            const double escape = lateralRoom(us[lastRelease].pos, foe[lastRelease].pos, obs.zone, obs.zoneRadius);
            plan.score += (-(wantsFirst ? 1.35 : 1.05) * incoming - cost +
                0.12 * escape - 0.10 * std::max(0.0, lastGap - 3.3)) / models;
            plan.exposure += incoming / models;
        }
        if (!keep) plan.action.fire = ready == 1 && plan.immediate >= 0.61 &&
            plan.immediate + 0.08 >= laterOpportunity;
        plan.countershot = plan.action.fire && ready == 1 ? plan.immediate : laterOpportunity;
        plan.score += 1.55 * plan.countershot;
        return plan;
    };
    const Contact original = evaluate(baseline.forward, 0.0, 1.0, false, true);
    if (close && ready == 1 && baseline.fire && original.immediate >= 0.86 &&
        (original.exposure < 0.25 || (range <= instantReach && obs.enemyHp <= 10.0))) return baseline;
    Action selected = baseline;
    double best = original.score + 0.10;
    auto consider = [&](const Contact& plan) {
        if (plan.score <= best || (baseline.fire && original.immediate > 0.60 && !plan.action.fire)) return;
        if (close) {
            if (plan.exposure > original.exposure) return;
            if (enemyWindow && (plan.exposure > original.exposure - 0.12 ||
                                plan.countershot + 0.08 < original.countershot)) return;
            if (ready == 1 && (!plan.action.fire || (baseline.fire &&
                 plan.immediate < original.immediate + 0.12))) return;
        }
        best = plan.score;
        selected = plan.action;
    };
    for (double drive : {1.0, 0.0, -1.0}) {
        if (close && ready == 1) {
            for (double leadScale : {-1.0, 0.0, 1.0})
                consider(evaluate(drive, 0.0, leadScale, false, false));
            continue;
        }
        const double wingAngle = close ? crossAngle : 42.0;
        for (double wing : {0.0, -wingAngle, wingAngle}) {
            const double spare = TURN_STEP * (ready - 1);
            const double angle = close ? std::clamp(wing, -spare, spare) : wing;
            consider(evaluate(drive, angle, 1.0, false, false));
            if (close && drive != 0.0 && foeReady >= 2 && foeReady < ready)
                consider(evaluate(drive, angle, 1.0, true, false));
        }
    }
    return selected;
}

Action ZcyBot::aimAtCloseReversal(const Observation& obs, Action move) const {
    const auto& now = motionSamples[obs.frame % motionSamples.size()];
    if (!move.fire || obs.reload > 0.1 || lastClearLine != obs.frame || now.range < 1.9 ||
        now.range > 3.35 || now.lateralSpeed < 0.09 || shotsSinceHit == 0) return move;
    const Pose base = advance(zcyPose, move.forward, move.turn);
    if (clearShot(base.pos, unit(base.angle), enemyPos, 1, HIT_RADIUS - 0.07)) return move;
    constexpr int flight = 3;
    double reversed = 0.0, carried = 0.0;
    std::array<double, flight> distances{};
    int examples = 0;
    for (const auto& shot : motionSamples) {
        if (!shot.fired || shot.frame + flight > obs.frame || shot.lateralSpeed < 0.07 ||
            std::abs(shot.range - now.range) > 1.2 || std::abs(shot.headingSide - now.headingSide) > 0.85) continue;
        std::array<double, flight> movement;
        bool complete = true;
        for (int tick = 0; tick < flight; ++tick) {
            const int frame = shot.frame + tick + 1;
            const auto& next = motionSamples[frame % motionSamples.size()];
            if (next.frame != frame) { complete = false; break; }
            movement[tick] = (next.position - shot.position) * shot.side * shot.mirror;
        }
        if (!complete || std::abs(movement[0]) < 0.06) continue;
        const double scale = 1.0 + 0.70 * std::abs(shot.range - now.range) +
            2.5 * std::abs(shot.radial - now.radial) + 0.09 * std::abs(shot.enemyReady - now.enemyReady);
        const double weight = 1.0 / (scale * scale);
        ++examples;
        if (movement[0] >= 0.0) { carried += weight; continue; }
        reversed += weight;
        for (int tick = 0; tick < flight; ++tick) distances[tick] += weight * movement[tick];
    }
    if (examples < 2 || reversed < 0.5 || reversed <= 1.6 * carried) return move;
    const Vec axis(now.side.y(), -now.side.x());
    std::array<Vec, flight> reverseTrack, continuing;
    Pose other{enemyPos, obs.enemyHeading};
    for (int tick = 0; tick < flight; ++tick) {
        other = advance(other, now.enemyDrive, tick == 0 ? now.enemySteer : 0.0, base.pos);
        continuing[tick] = other.pos;
        const double lateral = now.mirror * distances[tick] / reversed;
        const double radial = (other.pos - enemyPos) * axis;
        const Vec target = enemyPos + Vec(now.side.x() * lateral + axis.x() * radial,
                                          now.side.y() * lateral + axis.y() * radial);
        reverseTrack[tick] = free(target, base.pos) ? target : (tick == 0 ? enemyPos : reverseTrack[tick - 1]);
    }
    auto confidence = [&](Pose hull) {
        const Vec ray = unit(hull.angle);
        const Vec muzzle = hull.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
        const Path shell = rayPath({muzzle, ray, 10.0}, flight);
        double reverseHit = 0.0, carryHit = 0.0;
        for (int tick = 0; tick < flight; ++tick) {
            auto hit = [&](Vec target) {
                return std::clamp((HIT_RADIUS - frameClearance(shell, tick, target)) / 0.10, 0.0, 1.0);
            };
            reverseHit = std::max(reverseHit, hit(reverseTrack[tick]));
            carryHit = std::max(carryHit, hit(continuing[tick]));
        }
        return ((reversed + 0.5) * reverseHit + (carried + 0.5) * carryHit) /
            (1.0 + reversed + carried);
    };
    double best = confidence(base) + 0.09;
    Action selected = move;
    for (const Vec& expected : reverseTrack) {
        const Vec shift = expected - enemyPos;
        for (double fraction : {0.55, 0.80, 1.0}) {
            const Vec target = enemyPos + Vec(shift.x() * fraction, shift.y() * fraction);
            const double turn = turnToward(zcyPose.angle, bearing(target - base.pos));
            const Pose aimed = advance(zcyPose, move.forward, turn);
            if (!checkFeasible(1, aimed, 0.025) || (aimed.pos - obs.zone).norm() >
                std::max(obs.zoneRadius, (base.pos - obs.zone).norm()) + 0.01) continue;
            const double chance = confidence(aimed);
            if (chance > best) { best = chance; selected.turn = turn; }
        }
    }
    return selected;
}

int ZcyBot::learnedReleaseTick(const Observation& obs, double range) const {
    const int ready = int(std::lround(obs.reload * 10));
    const int earliest = std::max(1, 15 - (obs.frame - enemyShotFrame));
    if (ready < 3 || ready > 13 || earliest > 4 || enemyShotFrame < 0 ||
        range < 1.85 || range > 3.7 || lastClearLine != obs.frame || headingForZone ||
        obs.frame - lastCloseHit > 65) return 0;
    // A rival may wait until a particular point in our own reload. Infer
    // that phase from its observed shots, including the ones that missed.
    std::array<int, 16> shots{}, hits{};
    int count = 0;
    for (const auto& shot : enemyExamples) {
        if (shot.frame < 0 || obs.frame - shot.frame > 155 || std::abs(shot.range - range) > 1.15) continue;
        const int phase = std::clamp(int(std::lround(shot.reload * 10)), 0, 15);
        ++shots[phase];
        hits[phase] += shot.hit;
        ++count;
    }
    int phase = 0, support = 0;
    for (int i = 2; i <= 12; ++i) {
        const int nearby = shots[i-1] + shots[i] + shots[i+1];
        const int landed = hits[i-1] + hits[i] + hits[i+1];
        if (nearby < 3 || landed < 2 || 3 * nearby < 2 * count) continue;
        const int weight = 2 * shots[i] + shots[i-1] + shots[i+1];
        if (weight > support) { phase = i; support = weight; }
    }
    if (!phase) return 0;
    const int expected = ready - phase + 1;
    if (expected < earliest - 1 || expected > 4 || ready <= earliest) return 0;
    return std::max(earliest, expected);
}

Action ZcyBot::dodgeOnRelease(const Observation& obs, Action baseline, int predictedRelease) const {
    const bool planNextShot = predictedRelease > 0;
    const Vec line = enemyPos - zcyPose.pos;
    const double range = line.norm();
    const int age = obs.frame - enemyShotFrame;
    const int due = planNextShot ? predictedRelease : std::max(1, 15 - age);
    if (range < 1.35 || range > 4.5 || due > 4 || lastClearLine != obs.frame ||
        (!planNextShot && obs.frame - lastCloseHit > 60) || obs.frame < 3) return baseline;
    const int ready = std::max(1, int(std::lround(obs.reload * 10)));
    if (std::abs(std::remainder(bearing(zcyPose.pos - enemyPos) - obs.enemyHeading, 360.0)) >
        TURN_STEP * due + 40.0) return baseline;
    const auto& motion = motionSamples[obs.frame % motionSamples.size()];
    double sum = 0.0, samples = 0.0;
    for (const auto& sample : enemyExamples) {
        if (!sample.hit || std::abs(sample.lateral) < 0.08 || obs.frame - sample.frame > 130) continue;
        const double travel = std::max(1.0, (sample.range - MUZZLE) / (SUBSTEPS * SHELL_STEP));
        sum += std::clamp(sample.offset / (travel * sample.lateral), -1.0, 1.5);
        ++samples;
    }
    const double lead = (sum + 0.45) / (samples + 1.0);
    auto insideZone = [&](Pose p, int tick) {
        const int shrink = std::clamp(obs.frame + tick, 400, 750) - std::clamp(obs.frame, 400, 750);
        const double radius = obs.zoneRadius - shrink * 17.0 / 350.0;
        return (p.pos - obs.zone).norm() <= std::max(radius, (zcyPose.pos - obs.zone).norm()) + 0.01;
    };
    auto reactionMargin = [&](const Path& ray, Pose self, Pose foe, Action launch, int release) {
        const double first = frameClearance(ray, 0, self.pos);
        if (first < HIT_RADIUS) return first;
        // The shell direction is visible next frame. Each possible incoming
        // ray gets its own best legal response after that observation.
        auto escape = [&](auto&& again, Pose hull, Pose other, int tick, double drive, double steer) -> double {
            auto [next, enemy] = advanceBoth(hull, {drive, steer, false}, other,
                {motion.enemyDrive, turnToward(other.angle, bearing(hull.pos - other.pos)), false});
            if (!insideZone(next, release + tick) || !checkFeasible(release + tick, next, 0.018)) return 0.0;
            const double margin = frameClearance(ray, tick, next.pos);
            if (margin < HIT_RADIUS || tick == 3 || ray.length <= (tick + 1) * SUBSTEPS * SHELL_STEP ||
                (next.pos - ray.start) * ray.direction < (tick + 1) * SUBSTEPS * SHELL_STEP - HIT_RADIUS - TANK_STEP)
                return margin;
            double best = 0.0;
            for (double followDrive : {drive, -drive, 0.0}) {
                for (double followTurn : {0.0, steer, -1.0, 1.0}) {
                    best = std::max(best, again(again, next, enemy, tick + 1, followDrive, followTurn));
                    if (best >= 0.54) return std::min(margin, best);
                }
            }
            return std::min(margin, best);
        };
        double best = 0.0;
        for (double drive : {launch.forward, -1.0, 1.0, 0.0}) {
            for (double turn : {launch.turn, -1.0, 1.0, 0.0}) {
                best = std::max(best, escape(escape, self, foe, 1, drive, turn));
                if (best >= 0.54) return std::min(first, best);
            }
        }
        return std::min(first, best);
    };
    // Reach a firing position on our first loaded tick. Pick one turn before
    // the opponent moves, then test the same shot against both throttle choices.
    auto nextShot = [&](Pose self, Pose foe) {
        const double moving = std::abs(motion.enemyDrive) > 0.25 ? motion.enemyDrive : 1.0;
        const double turn = turnToward(self.angle, bearing(foe.pos - self.pos));
        double best = 0.0;
        for (double drive : {1.0, 0.0}) {
            double total = 0.0;
            for (double theirDrive : {moving, -moving, 0.0}) {
                const auto [ours, target] = advanceBoth(self, {drive, turn, true}, foe,
                    {theirDrive, motion.enemySteer, false});
                if (!insideZone(ours, ready) || !checkFeasible(ready, ours, 0.018)) continue;
                const Vec ray = unit(ours.angle);
                const Vec muzzle = ours.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
                const Path shell = rayPath({muzzle, ray, 4.0}, 2);
                const double instant = frameClearance(shell, 0, target.pos);
                const Vec keep = advance(target, moving, 0.0, ours.pos).pos;
                const Vec flip = advance(target, -moving, 0.0, ours.pos).pos;
                const double second = std::max(frameClearance(shell, 1, keep), frameClearance(shell, 1, flip));
                auto hit = [](double miss) { return std::clamp((HIT_RADIUS - miss) / 0.07, 0.0, 1.0); };
                total += std::max(hit(instant), 0.85 * hit(second));
            }
            best = std::max(best, total / 3.0);
        }
        return best;
    };
    const int lastRelease = planNextShot ? std::min(ready - 1, due + 1) : due;
    struct Choice { double risk = 0.0, value = 0.0, counter = 0.0; Action action; };
    auto evaluate = [&](double drive, double turn, double wing, bool reverseOnRelease) {
        Choice choice{0.0, 0.0, 0.0, {drive, turn, false}};
        Pose self = zcyPose, foe{enemyPos, obs.enemyHeading};
        Vec velocity = ownVelocity;
        const int end = planNextShot ? ready - 1 : due;
        for (int tick = 1; tick <= end; ++tick) {
            const double angle = bearing(foe.pos - self.pos);
            const double spare = TURN_STEP * std::max(0, ready - tick);
            const bool returnToAim = tick > lastRelease;
            const double crossingDrive = reverseOnRelease && tick >= due ? -drive : drive;
            const Action action{returnToAim ? 1.0 : crossingDrive, tick == 1 ? turn :
                turnToward(self.angle, angle + (returnToAim ? 0.0 : std::clamp(wing, -spare, spare))), false};
            const double foeTurn = turnToward(foe.angle, bearing(self.pos - foe.pos));
            auto [next, other] = advanceBoth(self, action, foe, {motion.enemyDrive, foeTurn, false});
            if (!insideZone(next, tick) || !checkFeasible(tick, next, 0.018)) {
                choice.risk = 1.0;
                choice.value = -4.0;
                return choice;
            }
            if (tick == 1 && ready == 1) {
                const Vec ray = unit(next.angle);
                const Pose future = advance(other, motion.enemyDrive, motion.enemySteer, next.pos);
                choice.action.fire = clearShot(next.pos, ray, other.pos, 1, HIT_RADIUS - 0.04) ||
                    clearShot(next.pos, ray, future.pos, 2, HIT_RADIUS - 0.10);
            }
            if (tick >= due && tick <= lastRelease) {
                double risk = 0.0;
                const double flight = std::clamp(((self.pos - other.pos).norm() - MUZZLE) /
                    (SUBSTEPS * SHELL_STEP), 1.0, 3.0);
                for (double prediction : {0.0, lead, 1.0}) {
                    const Vec aim = self.pos + Vec(prediction * flight * velocity.x(), prediction * flight * velocity.y());
                    const double shootTurn = turnToward(foe.angle, bearing(aim - other.pos));
                    const auto pair = advanceBoth(self, action, foe, {motion.enemyDrive, shootTurn, false});
                    const Vec ray = unit(pair.second.angle);
                    const Vec muzzle = pair.second.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
                    const Path shell = rayPath({muzzle, ray, 30.0}, 4);
                    const double margin = reactionMargin(shell, pair.first, pair.second, action, tick);
                    risk += std::clamp((0.54 - margin) / 0.24, 0.0, 1.0) / 3.0;
                }
                choice.risk += risk / (lastRelease - due + 1);
            }
            velocity = next.pos - self.pos;
            self = next;
            foe = other;
        }
        const double aimError = std::abs(std::remainder(bearing(foe.pos - self.pos) - self.angle, 360.0));
        const double remainingTurn = TURN_STEP * std::max(0, ready - end) + 9.0;
        if (planNextShot) choice.counter = nextShot(self, foe);
        choice.value = -2.2 * choice.risk - 0.015 * std::max(0.0, aimError - remainingTurn) -
            0.13 * std::max(0.0, (foe.pos - self.pos).norm() - 3.4) + 0.48 * choice.action.fire + choice.counter;
        return choice;
    };
    const Choice original = evaluate(baseline.forward, baseline.turn, 0.0, false);
    if (original.risk < 0.28 || (obs.enemyHp <= 10.0 && original.action.fire && baseline.fire)) return baseline;
    double best = original.value + 0.08;
    Action selected = baseline;
    const double direct = bearing(line);
    for (double drive : {-1.0, 1.0, 0.0}) {
        for (double wing : {-85.0, -40.0, 0.0, 40.0, 85.0}) {
            const double spare = TURN_STEP * (ready - 1);
            const double turn = turnToward(zcyPose.angle, direct + std::clamp(wing, -spare, spare));
            const int alternatives = planNextShot && due > 1 && drive != 0.0 ? 2 : 1;
            for (int reverse = 0; reverse < alternatives; ++reverse) {
                const Choice candidate = evaluate(drive, turn, wing, reverse != 0);
                if (candidate.value <= best || candidate.risk > original.risk - 0.12 ||
                    (planNextShot && candidate.counter + 0.1 < original.counter) ||
                    (ready == 1 && baseline.fire && !candidate.action.fire)) continue;
                best = candidate.value;
                selected = candidate.action;
            }
        }
    }
    return selected;
}

bool ZcyBot::losesContactExchange(const Observation& obs, double range) const {
    const int age = obs.frame - enemyShotFrame;
    if (range > 3.1 || lastClearLine != obs.frame || age > 18 ||
        regularCloseShots < 1 || obs.frame - lastCloseHit > 32) return false;
    constexpr int cycle = 15;
    const int ourFinish = std::max(1, int(std::lround(obs.reload * 10))) +
        cycle * (int(std::ceil(obs.enemyHp / 10.0)) - 1);
    const int theirFinish = std::max(1, cycle - age) +
        cycle * (int(std::ceil(obs.selfHp / 10.0)) - 1);
    if (theirFinish != ourFinish) return theirFinish < ourFinish;
    return firstDamageTakenFrame >= 0 &&
        (firstDamageDealtFrame < 0 || firstDamageTakenFrame < firstDamageDealtFrame);
}

Action ZcyBot::evadePredictedRelease(const Observation& obs, Action baseline, bool contact) const {
    const Vec line = enemyPos - zcyPose.pos;
    const double range = line.norm();
    const int age = obs.frame - enemyShotFrame;
    const int due = std::max(1, 15 - age);
    const int ready = std::max(1, int(std::lround(obs.reload * 10)));
    const bool foeHitFirst = firstDamageTakenFrame >= 0 &&
        (firstDamageDealtFrame < 0 || firstDamageTakenFrame < firstDamageDealtFrame);
    const int ourHitsLeft = int(std::ceil(obs.selfHp / 10.0));
    const int foeHitsLeft = int(std::ceil(obs.enemyHp / 10.0));
    const bool lastLife = contact && ourHitsLeft == 1 && due < ready;
    const bool losingTrade = contact || (regularCloseShots >= 1 && std::abs(ready - due) <= 3 &&
        (ourHitsLeft < foeHitsLeft || (ourHitsLeft == foeHitsLeft && (foeHitFirst || due < ready))));
    if (!contact && (range < 1.15 || range > 4.65 || age < (losingTrade ? 5 : 9) || age > 20 ||
        obs.frame - lastClearLine > 2 || obs.frame - lastCloseHit > 45 ||
        obs.selfHp > obs.enemyHp + 5.0)) return baseline;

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
    // A contact hit can disappear from the observation before a shell is recorded.
    if (!contact && hits < (losingTrade ? 1 : 2)) return baseline;
    const double measuredLead = leadWeight > 0.0 ? leadSum / leadWeight : 0.6;
    const Pose original = advance(zcyPose, baseline.forward, baseline.turn);
    if (ready == 1 && baseline.fire && (contact || !losingTrade || obs.enemyHp <= 10.0) &&
        clearShot(original.pos, unit(original.angle), enemyPos, 1, HIT_RADIUS - 0.12)) return baseline;
    constexpr int maxHorizon = 18;
    constexpr int flightTicks = 4;
    using Route = std::array<Pose, maxHorizon + 1>;
    const int horizon = std::min(maxHorizon, std::max(ready + (losingTrade ? 3 : 1), due + flightTicks));
    const double observedDrive = std::clamp(recentEnemyMotion * unit(obs.enemyHeading) / TANK_STEP, -1.0, 1.0);
    const double observedTurn = std::clamp(-enemyTurn / TURN_STEP, -1.0, 1.0);
    auto zoneAt = [&](int tick) {
        const int shrinking = std::clamp(obs.frame + tick, 400, 750) - std::clamp(obs.frame, 400, 750);
        return std::max(3.0, obs.zoneRadius - shrinking * 17.0 / 350.0);
    };
    auto hostileRisk = [&](const Route& us, const Route& other, int tick, double drive) {
        const Pose foe = other[tick - 1];
        const Pose projectedFoe = other[tick];
        const Vec prior = us[tick - 1].pos;
        const Vec velocity = tick == 1 ? ownVelocity : prior - us[tick - 2].pos;
        const Vec direct = prior - projectedFoe.pos;
        const double flight = std::clamp((direct.norm() - MUZZLE) / (SUBSTEPS * SHELL_STEP), 1.0, 3.0);
        double worst = 0.0;
        for (double lead : {0.0, measuredLead}) {
            const Vec aim = prior + Vec(flight * lead * velocity.x(), flight * lead * velocity.y());
            const double turn = turnToward(foe.angle, bearing(aim - projectedFoe.pos));
            const Pose shooter = advance(foe, drive, turn, prior);
            const Vec ray = unit(shooter.angle);
            const Vec muzzle = shooter.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
            const Path shell = rayPath({muzzle, ray, 40.0}, flightTicks);
            double miss = std::numeric_limits<double>::infinity();
            for (int flightAge = 0; flightAge < flightTicks && tick + flightAge <= horizon; ++flightAge)
                miss = std::min(miss, frameClearance(shell, flightAge, us[tick + flightAge].pos));
            double risk = std::clamp((0.52 - miss) / 0.16, 0.0, 1.0);
            if (contact && frameClearance(shell, 0, us[tick].pos) < HIT_RADIUS) {
                // Even when every route takes this shot, compare how far the hull
                // must move before a later shell would allow a reaction tick.
                const double instantReach = MUZZLE + SUBSTEPS * SHELL_STEP + HIT_RADIUS;
                risk += 0.45 * std::clamp(instantReach - (shooter.pos - us[tick].pos).norm(), 0.0, 1.4);
            }
            worst = std::max(worst, risk);
        }
        return worst;
    };
    struct Exchange {
        double value = 0.0;
        double risk = 0.0;
        double counter = 1.0;
        bool fire = true;
    };
    auto evaluate = [&](Action first, double angle, int reverseAt, int aimDelay, bool baselineRoute) {
        Exchange result;
        for (bool trackUs : {false, true}) {
            // A stationary observation can be two advancing hulls blocking each other.
            const double drive = contact && trackUs ? 1.0 : observedDrive;
            Route us, opponent;
            us[0] = zcyPose;
            opponent[0] = {enemyPos, obs.enemyHeading};
            double risk = 0.0, opportunity = 0.0, cost = 0.0;
            for (int tick = 1; tick <= horizon; ++tick) {
                const Pose self = us[tick - 1], foe = opponent[tick - 1];
                const double spare = TURN_STEP * std::max(0, ready + aimDelay - tick);
                const bool returningToShot = reverseAt > 0 && tick >= reverseAt;
                const double wing = returningToShot ? 0.0 : std::clamp(angle, -spare, spare);
                const double aim = bearing(foe.pos - self.pos) + wing;
                double ourDrive = first.forward;
                if (returningToShot) {
                    ourDrive = tick <= due ? -first.forward : 1.0;
                }
                const Action action = tick == 1 ? first : Action{ourDrive, turnToward(self.angle, aim), false};
                const double foeTurn = trackUs || tick >= due ?
                    turnToward(foe.angle, bearing(self.pos - foe.pos)) : observedTurn;
                auto [next, other] = advanceBoth(self, action, foe, {drive, foeTurn, false});
                us[tick] = next;
                opponent[tick] = other;
                if (tick >= ready && !(baselineRoute && tick == 1 && !first.fire)) {
                    const Vec ray = unit(next.angle);
                    const bool instant = clearShot(next.pos, ray, other.pos, 1, HIT_RADIUS - 0.08);
                    const Vec muzzle = next.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
                    const Path shell = rayPath({muzzle, ray, 40.0}, 2);
                    const Pose following = advance(other, drive, foeTurn, next.pos);
                    const bool followThrough = frameClearance(shell, 1, following.pos) < HIT_RADIUS - 0.08;
                    const double quality = instant ? 1.0 : followThrough ? 0.65 : 0.0;
                    opportunity = std::max(opportunity, quality / (1.0 + 0.20 * (tick - ready)));
                    if (tick == 1) result.fire &= instant || followThrough;
                }
                if (!checkFeasible(tick, next, 0.025)) cost += tick == 1 ? 4.0 : 0.8;
                cost += 0.55 * std::max(0.0, (next.pos - obs.zone).norm() - zoneAt(tick));
            }
            for (int release = due; release <= due + 1; ++release)
                risk = std::max(risk, hostileRisk(us, opponent, release, drive));
            if (lastLife) {
                // A lethal shot on launch leaves no reaction tick. Test whether
                // the opponent can cover the future position within its turn
                // limit even when it advances or reverses on the release tick.
                for (int release = due; release <= due + 1; ++release) {
                    const Pose foe = opponent[release - 1], target = us[release];
                    const double turn = turnToward(foe.angle, bearing(target.pos - foe.pos));
                    for (double throttle : {-1.0, 0.0, 1.0}) {
                        const Pose shooter = advance(foe, throttle, turn, target.pos);
                        const Vec ray = unit(shooter.angle);
                        const Vec muzzle = shooter.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
                        const double clearance = frameClearance(rayPath({muzzle, ray, 40.0}, 1), 0, target.pos);
                        risk = std::max(risk, std::clamp(1.0 + (HIT_RADIUS - clearance) / HIT_RADIUS, 0.0, 2.0));
                    }
                }
            }
            const double gap = (us[horizon].pos - opponent[horizon].pos).norm();
            const double survivingOpportunity = lastLife && risk >= 1.0 ? 0.0 : opportunity;
            result.value += 0.5 * (1.55 * survivingOpportunity - 1.65 * risk - cost -
                0.34 * std::max(0.0, gap - std::clamp(range, 2.30, 3.20)));
            result.counter = std::min(result.counter, opportunity);
            if (contact && !lastLife) result.risk += 0.5 * risk;
            else result.risk = std::max(result.risk, risk);
        }
        result.fire &= ready == 1;
        return result;
    };
    const Exchange originalRoute = evaluate(baseline, 0.0, 0, 0, true);
    if (originalRoute.risk < 0.35) return baseline;
    Action selected = baseline;
    double best = originalRoute.value + 0.12;
    for (int aimDelay = 0; aimDelay <= (losingTrade ? 3 : 0); aimDelay += 3) {
      for (double angle : {-90.0, -45.0, 0.0, 45.0, 90.0}) {
        const double spare = TURN_STEP * (ready + aimDelay - 1);
        const double turn = turnToward(zcyPose.angle, bearing(line) + std::clamp(angle, -spare, spare));
        for (double drive : {-1.0, 1.0}) {
            // A direction change around enemy release can remove the lead it had
            // on us and leave our hull facing the target when our reload ends.
            for (int reverseAt : {0, std::max(2, due - 1), std::max(3, due)}) {
                const Action first{drive, turn, false};
                const Exchange candidate = evaluate(first, angle, reverseAt, aimDelay, false);
                if (candidate.value <= best || candidate.risk >= originalRoute.risk ||
                    (contact && !lastLife && candidate.counter + 0.12 < originalRoute.counter) ||
                    ((contact || !losingTrade) && ready == 1 && baseline.fire && !candidate.fire)) continue;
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

    const Pose original = advance(zcyPose, baseline.forward, baseline.turn);
    const double targetAngle = bearing(enemyPos - original.pos);
    const double error = std::abs(std::remainder(targetAngle - original.angle, 360.0));
    const double targetWidth = std::asin(HIT_RADIUS / range) / DEG;
    const bool exchange = regularCloseShots >= 2 && obs.frame - lastCloseHit <= 70;
    if (!exchange && error <= targetWidth + TURN_STEP * (ready - 1)) return baseline;

    constexpr int horizon = 7;
    constexpr int flightTicks = 4;
    const int limit = std::min(horizon, enemyDue - 2);
    if (ready > limit) return baseline;
    const Vec side(-line.y() / range, line.x() / range);
    const Vec forward = unit(obs.enemyHeading);
    const double throttle = std::clamp(recentEnemyMotion * forward / TANK_STEP, -1.0, 1.0);
    const double steer = std::clamp(-enemyTurn / TURN_STEP, -1.0, 1.0);
    std::array<std::array<Pose, horizon + flightTicks>, 3> opponent;
    for (std::size_t track = 0; track < opponent.size(); ++track) {
        opponent[track][0] = {enemyPos, obs.enemyHeading};
        for (int tick = 1; tick < limit + flightTicks; ++tick) {
            const double drive = tick == 1 || track == 0 ? throttle : track == 1 ? 0.0 : -throttle;
            const double turn = tick <= 2 ? steer : 0.0;
            opponent[track][tick] = advance(opponent[track][tick - 1], drive, turn, zcyPose.pos);
        }
    }
    const auto confidence = [&](Pose shot, int tick) {
        constexpr std::array<double, 3> weights{0.50, 0.25, 0.25};
        const Vec ray = unit(shot.angle);
        const Vec muzzle = shot.pos + Vec(MUZZLE * ray.x(), MUZZLE * ray.y());
        const Path shell = rayPath({muzzle, ray, 40.0}, flightTicks);
        double result = 0.0;
        for (std::size_t track = 0; track < opponent.size(); ++track) {
            if ((shot.pos - opponent[track][tick].pos).norm() < 2.0 * TANK_RADIUS) continue;
            double hit = 0.0;
            for (int age = 0; age < flightTicks && tick + age < enemyDue; ++age) {
                const double miss = frameClearance(shell, age, opponent[track][tick + age].pos);
                hit = std::max(hit, std::clamp((HIT_RADIUS - miss) / 0.10, 0.0, 1.0) /
                                    (1.0 + 0.045 * age));
            }
            result += weights[track] * hit;
        }
        return result;
    };
    if (ready == 1 && baseline.fire && confidence(original, 1) >= 0.6) return baseline;

    const double currentRadius = (zcyPose.pos - obs.zone).norm();
    auto evaluate = [&](double drive, double offset, bool originalRoute, Action& first) {
        Pose pose = zcyPose;
        double best = -10.0;
        for (int tick = 1; tick <= limit; ++tick) {
            const Vec target = opponent[0][tick].pos;
            const int arrival = std::clamp(int(std::ceil(((target - pose.pos).norm() - MUZZLE) /
                (SUBSTEPS * SHELL_STEP))), 1, flightTicks);
            const Vec aim = opponent[0][tick + arrival - 1].pos + Vec(offset * side.x(), offset * side.y());
            const double turn = originalRoute && tick == 1 ? baseline.turn :
                turnToward(pose.angle, bearing(aim - pose.pos));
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
    for (double drive : {-1.0, 0.0, 1.0}) {
        for (double offset : {-0.28, 0.0, 0.28}) {
            Action candidate;
            const double value = evaluate(drive, offset, false, candidate);
            if (value > best) {
                best = value;
                selected = candidate;
            }
        }
    }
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
    return 0.8*std::max(clearance[0],clearance[1])+0.2*std::min(clearance[0],clearance[1]);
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
    return 0.8 * std::max(clearance[0], clearance[1]) + 0.2 * std::min(clearance[0], clearance[1]);
}

Action ZcyBot::findFiringLane(const Observation& obs, Action move) const {
    const double range=(enemyPos-zcyPose.pos).norm();
    const int reload=std::max(1,int(std::lround(10*obs.reload)));
    if (range<2.05 || range>6.0 || reload<4 || move.fire || lastClearLine!=obs.frame) return move;
    const bool losingExchange=obs.frame-lastCloseHit<=48 && obs.selfHp<=obs.enemyHp;
    const double currentRoom=lateralRoom(zcyPose.pos,enemyPos,obs.zone,obs.zoneRadius);
    const bool pinned=range<=4.8 && currentRoom<0.91 && obs.frame-lastCloseHit<=60;
    const bool missingInCover=shotsSinceHit>=3 && lateralRuns>=6 &&
        currentRoom<0.78;
    if (enemyShotFrame<0 || !(losingExchange || missingInCover || pinned)) return move;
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
    auto evaluate=[&](double wing,double drive,int reverseAt,bool baseline,Action& first,double& advantage,double& exposure) {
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
            const double speed=reverseAt>0 && tick>=reverseAt ? -drive : drive;
            const Pose next=advance(hull,speed,steer,forecastPos[tick-1]);
            if (!checkFeasible(tick,next,0.025)) return 1e4;
            if (reverseAt>0 && (next.pos-obs.zone).norm()>
                std::max(radiusAt(tick),(hull.pos-obs.zone).norm())+0.01) return 1e4;
            if (tick==1) first={speed,steer,false};
            hull=next;
            route[tick]=next;
            cost+=2.0*std::max(0.0,(hull.pos-obs.zone).norm()-radiusAt(tick));
            if (tick==enemyDue) {
                const double room=lateralRoom(hull.pos,enemy,obs.zone,radiusAt(tick));
                const double space=pinned ? std::min(room,reachableLateralRoom(hull,enemy,obs.zone,radiusAt(tick))) : room;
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
            const double exitDrive=reverseAt>0 ? -drive : drive;
            for (int k=horizon+1;k<=horizon+3;++k) route[k]=advance(route[k-1],exitDrive,0.0,target);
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
    const double originalCost=evaluate(0.0,move.forward,0,true,ignored,originalSpace,originalRisk);
    const bool originalValid=originalCost<1e4;
    if (!originalValid && !pinned) return move;
    double best=originalCost-0.30;
    Action selected=move;
    for (double wing : {-95.0,-52.0,0.0,52.0,95.0}) for (double speed : {1.0,-1.0}) {
        // At a wall the drive used to leave cover may lead straight into the
        // opponent's shot. Test a reversal before release with the same first turn.
        const int reverseAt=std::max(2,enemyDue-1);
        for (int change : {0,reverseAt}) {
            if (change && (!pinned || change>horizon)) continue;
            Action candidate;
            double advantage,risk;
            const double cost=evaluate(wing,speed,change,false,candidate,advantage,risk);
            if (cost>=best || cost>=1e4) continue;
            if (originalValid && (advantage<=originalSpace+0.10 || risk>originalRisk+0.025)) continue;
            if (!originalValid && risk>0.5) continue;
            best=cost;
            selected=candidate;
        }
    }
    return selected;
}

Action ZcyBot::enterShotRange(const Observation& obs, Action move) {
    const Vec line=enemyPos-zcyPose.pos;
    const double gap=line.norm();
    if (gap<1.75 || gap>4.8 || lastClearLine!=obs.frame || obs.enemyHp<=10.0) return move;
    const int ready=std::max(1,int(std::lround(obs.reload*10)));
    if (ready>5 || obs.frame<2) return move;
    const Vec axis=line/gap;
    const double alignment=std::abs(std::remainder(bearing(line)-zcyPose.angle,360.0));
    if (alignment>65.0) return move;
    const Vec side(-axis.y(),axis.x());
    if (std::abs(recentEnemyMotion*side)<0.075 && gap>2.6) return move;
    const int enemyDue=std::max(1,15-(obs.frame-enemyShotFrame));
    const bool pressing=obs.frame-pressureStart<=4;
    if (!pressing && (obs.frame-pressureStart<=12 || (enemyDue<=3 && obs.frame-enemyShotFrame<22) ||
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
            if (previous.fired) {
                previous.beforeFiring = zcyPose;
                previous.firingDrive = std::clamp((obs.self.pos - zcyPose.pos) * ray / TANK_STEP, -1.0, 1.0);
                previous.aimOffset = (obs.self.pos-zcyPose.pos)*previous.side +
                    ((previous.position-obs.self.pos)*axis)*(ray*previous.side)/(ray*axis);
                const int travel = std::max(1, int(std::ceil((previous.range - MUZZLE - 0.15) /
                    (SUBSTEPS * SHELL_STEP - previous.radial))));
                if (previous.range >= 2.0 && previous.range <= 10.0)
                    hitDeadline = previousFrame + travel + 2;
                const double lateral = previous.lateralSpeed * previous.mirror;
                if (previous.range >= 2.0 && previous.range < 8.0 && std::abs(lateral * travel) > 0.15)
                    lastShot = {previousFrame + travel, previous.position, previous.side,
                                lateral * travel, std::abs(lateral) > 0.14 ? 1u : 0u};
            }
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
    if (previousFrame >= 0 && span > 0 && span <= 3) {
        if (firstDamageDealtFrame < 0 && dealtDamage) firstDamageDealtFrame = obs.frame;
        if (firstDamageTakenFrame < 0 && previousSelfHp - obs.selfHp > 5.0)
            firstDamageTakenFrame = obs.frame;
    }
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
    sample.ourReload = int(std::lround(obs.reload * 10.0));
    sample.ourBearingError = std::remainder(zcyPose.angle - bearing(toEnemy), 360.0) * mirror;
    sample.clearWithoutOurShell = clear && obs.outgoing.empty();
    if (std::abs(lateralSpeed) >= 0.06) {
        sample.lateralRun = 1;
        if (obs.frame > 0) {
            const auto& last = motionSamples[(obs.frame - 1) % motionSamples.size()];
            if (last.frame == obs.frame - 1 && last.mirror == mirror)
                sample.lateralRun += std::min(6, last.lateralRun);
        }
    }
    const double shellSpeed = SUBSTEPS * SHELL_STEP;
    const int travelFrames = std::max(1, int(std::ceil((distance - MUZZLE - 0.15) / (shellSpeed - radialSpeed))));
    const double projectedTravel = lateralSpeed * travelFrames;
    if (clear && distance < 12 && span == 1)
        meanLateralSpeed += 0.08 * (std::abs(lateralSpeed) - meanLateralSpeed);
    if (obs.reload > 1.4) selfShotFrame=obs.frame;
    if (distance < 10) predictMotion(obs,motion);
    const size_t speedBand = std::abs(lateralSpeed) > 0.14 ? 1 : 0;
    const auto& aimScores = aimScoresBySpeed[speedBand];
    Vec target = enemyPos;
    Action action;
    const double zoneMargin = obs.zoneRadius - (zcyPose.pos - obs.zone).norm();
    const double centerDistance = (zcyPose.pos - obs.zone).norm();
    const bool reachedInnerZone = rangedContact>=0 && centerDistance<2.15 && zoneMargin>0.65 &&
        (distance >= 7.0 || (clear && lateralRoom(zcyPose.pos, enemyPos, obs.zone, obs.zoneRadius) >= 0.60));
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

