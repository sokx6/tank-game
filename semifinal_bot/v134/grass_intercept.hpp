#pragma once

// The runner may disappear behind a grass edge while still 5-10 cells
// away. The scout must enter the connected patch to regain shared vision.
// Walk the open grid to the entry and skip corners only if our hull fits.
inline bool Bot::approach_patch(Vec start, Vec target, Vec& waypoint) const {
    constexpr double budget = 11.5;
    if (distance(start, target) > budget || !free_point(target)) return false;
    if (clear_path(start, target)) { waypoint = target; return true; }
    const int count = width*height;
    std::vector<int> parent(count, -1);
    std::vector<double> cost(count, INF);
    using Item = std::pair<double,int>;
    std::priority_queue<Item,std::vector<Item>,std::greater<Item>> fringe;
    const auto center = [&](int i) { return Vec{i%width+.5, i/width+.5}; };
    for (int y = std::max(0, int(start.y)-1); y <= std::min(height-1, int(start.y)+1); ++y) {
        for (int x = std::max(0, int(start.x)-1); x <= std::min(width-1, int(start.x)+1); ++x) {
            int i = y*width+x;
            const Vec p = center(i);
            if (!clear_path(start,p)) continue;
            cost[i] = distance(start,p);
            fringe.emplace(cost[i]+distance(p,target),i);
        }
    }
    while (!fringe.empty()) {
        auto [estimate,i] = fringe.top();
        fringe.pop();
        if (estimate > budget) break;
        const Vec here = center(i);
        double gap = distance(here,target);
        if (estimate > cost[i]+gap+.001) continue;
        if (gap < 3.5 && clear_path(here,target)) {
            while (i >= 0 && !clear_path(start,center(i))) i = parent[i];
            if (i < 0 || distance(start,center(i)) < .08) return false;
            waypoint = center(i);
            return true;
        }
        for (int dy=-1;dy<=1;++dy) for (int dx=-1;dx<=1;++dx) {
            int x=i%width+dx, y=i/width+dy;
            if (x<0 || y<0 || x>=width || y>=height || (!dx && !dy)) continue;
            int j = y*width+x;
            const Vec next = center(j);
            const double total = cost[i]+distance(here,next);
            const double due = total+distance(next,target);
            if (total >= cost[j] || due > budget || !clear_path(here,next)) continue;
            cost[j]=total;
            parent[j]=i;
            fringe.emplace(due,j);
        }
    }
    return false;
}

inline bool Bot::follow_hidden_runner(const Tank& scout, Vec& waypoint) {
    if (tick < 35 || grass.empty() || scout.hp <= 32 || towers[1-side].locks < 2)
        return false;
    // Slots are scout, assault, heavy. Use only the last team-visible sample.
    const int runner = 3*(1-side)+1;
    auto found = last_seen_enemy.find(runner);
    if (found == last_seen_enemy.end()) return false;
    const History& seen = found->second;
    const int age = tick-seen.tick;
    if (age < 1 || age > 46 || seen.tick <= checked_grass_at ||
        distance(seen.pos,towers[side].pos)>15.5) return false;
    if (distance(scout.pos,seen.pos)<2.8 && age<=16 && tracked_sieger==runner)
        return false; // Existing close-range recovery can also fire on entry.
    if (plan_tower_shot(scout.pos,false,true).impact) return false;
    Vec entry;
    double best = INF;
    for (const Rect& patch : grass) {
        auto inside = [&](Vec p, double inset) {
            return Vec{clamp(p.x,patch.x+inset,patch.x+patch.w-inset),
                       clamp(p.y,patch.y+inset,patch.y+patch.h-inset)};
        };
        // One frame of motion can only carry the target across a nearby edge.
        if (distance(seen.pos,inside(seen.pos,0))>.38) continue;
        const Vec contact = inside(seen.pos+seen.velocity*2.,.08);
        if (distance(contact,seen.pos)>.8) continue;
        if (distance(scout.pos,inside(scout.pos,0)) < .001) {
            checked_grass_at = seen.tick;
            return false;
        }
        for (double shift : {0.,1.,-1.}) {
            const Vec axis = (contact-scout.pos).unit();
            const Vec p = inside(contact+Vec{-axis.y,axis.x}*shift,.22);
            if (!free_point(p)) continue;
            const double score = distance(scout.pos,p)+.25*distance(contact,p);
            if (score < best) { best=score; entry=p; }
        }
    }
    if (best == INF || !approach_patch(scout.pos,entry,waypoint)) return false;
    last_grass_probe = tick;
    grass_contact = entry;
    return true;
}
