#pragma once

// Stay in tower range during reload. Test a short arc behind a wall or
// into grass while the other direct-fire vehicle is already pressing.
inline bool Bot::reload_behind_cover(const Tank& tank, Vec& goal) const {
    if (tank.reload < 7 || tank.hp > 84 || !towers[1-side].locks ||
        !shots.empty() || !artillery.empty()) return false;
    const Tower& tower = towers[1-side];
    const double start = distance(tower.pos,tank.pos);
    if (start > 11.5) return false;
    const Tank* marker = nullptr;
    double nearest = 5.5;
    for (const Tank& foe : enemies) {
        if (foe.role == "heavy" || distance(tank.pos,foe.pos) >= nearest ||
            !clear_shot(foe.pos,tank.pos)) continue;
        marker = &foe;
        nearest = distance(tank.pos,foe.pos);
    }
    // A destructible gate can open during the reload. If the current
    // line is already inside the pulse radius, avoid a speculative trip
    // along a gate that can disappear before we arrive.
    if (!marker || (!covers.empty() && start < 9.)) return false;
    const int ready = marker->reload_known ? std::max(1,marker->reload) : 1;
    const int limit = std::min(16,tank.reload-1);
    double best = 0;
    for (int i=0; i<24; ++i) {
        const Vec dir{std::cos(i*PI/12),std::sin(i*PI/12)};
        Vec p = tank.pos;
        double h = tank.heading;
        Vec chase = marker->pos;
        double yaw = marker->heading;
        for (int step=1; step<=limit; ++step) {
            const Vec q = drive_position(p,drive_step(dir,h,2.5));
            const Vec chasing = drive_position(chase,drive_step((p-chase).unit(),yaw,
                std::max(2.5,marker->speed-.05625*step)));
            if (segment_distance(p-chase,q-chasing) < .76) break;
            chase = chasing;
            bool blocked = false;
            for (const auto* group : {&allies,&enemies}) {
                for (const auto& other : *group) {
                    if (other.id == tank.id) continue;
                    const Vec a = other.pos+other.velocity*std::min(3,step-1);
                    const Vec b = other.pos+other.velocity*std::min(3,step);
                    if (segment_distance(p-a,q-b)<.76 ||
                        segment_distance(p-other.pos,q-other.pos)<.76) blocked=true;
                }
            }
            if (blocked || !clear_path(tank.pos,q)) break;
            p=q;
            const double range = distance(p,tower.pos);
            if (range > 11.45 || range > std::max(9.5,start)+.35) continue;
            const Vec next = marker->pos + marker->velocity*std::min(step,4);
            bool cover = !clear_shot(marker->pos,p) && !clear_shot(next,p) && !clear_shot(chase,p);
            if (!cover) {
                for (const Rect& r : grass) {
                    if (p.x<r.x+.1 || p.x>r.x+r.w-.1 || p.y<r.y+.1 || p.y>r.y+r.h-.1) continue;
                    const Vec edge{clamp(next.x,r.x,r.x+r.w),clamp(next.y,r.y,r.y+r.h)};
                    const Vec entry{clamp(chase.x,r.x,r.x+r.w),clamp(chase.y,r.y,r.y+r.h)};
                    if (distance(next,edge) > 1.45 && distance(p,next)>2.5 &&
                        distance(chase,entry) > .8 && distance(chase,p)>1.7) cover=true;
                }
            }
            if (!cover || (range<9 && tower.hp-75*tower.locks<=32 &&
                distance(after_tower_pulse(p),tower.pos)>11.5)) continue;
            const double value = 6 + std::min(4.,distance(p,next)) - .24*step
                + (ready>=step ? 4 : 0) - 2.*std::max(0.,range-9.5);
            if (value > best) { best = value; goal = p; }
        }
    }
    return best > 0;
}
