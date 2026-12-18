#pragma once

#include "../bot.hpp"

namespace zcy {

// Keep the bearing for a short, straight entry into grass. Only the last
// visible motion is used. Limit the forecast to the same patch and a very
// short flight; a wall or another close contact ends the attempt.
inline bool Bot::track_grass_crossing(const Tank& scout, Vec origin, Vec& target) const {
    const auto& last = crossing_runner;
    const int age = tick-last.tick;
    if (age < 1 || age > 4 || scout.reload > 3 || last.velocity.length()<.20 ||
        towers[1-side].locks < 2 || distance(origin,last.pos)>4.) return false;
    for (const auto& other : enemies)
        if (other.role == "assault" || distance(origin,other.pos)<2.2) return false;
    const Vec entry = last.pos+last.velocity;
    for (const auto& patch : grass) {
        auto inside = [&](Vec p) {
            return p.x>=patch.x && p.x<patch.x+patch.w && p.y>=patch.y && p.y<patch.y+patch.h;
        };
        if (inside(last.pos) || !inside(entry)) continue;
        for (int flight=1; flight<=3; ++flight) {
            const Vec predicted = last.pos+last.velocity*(age+flight);
            if (!inside(predicted) || !clear_path(last.pos,predicted)) break;
            if (distance(origin,predicted) > .84+1.2*flight) continue;
            if (!clear_shot(origin,predicted,.02) || resource_blocks(origin,predicted,.02)) break;
            target = predicted;
            return true;
        }
    }
    return false;
}

// A wounded runner moving back through a corner is still one reload away
// from escaping. Cut across the open side before the next shot. Our own
// tower may be far from the contact when the runner is defending.
inline ScoutCover Bot::close_on_wounded(const Tank& scout) {
    const auto& target = towers[1-side];
    if (!target.locks || scout.hp <= 32 || incoming_mortar_targets(scout,5)) return {};
    for (const auto& unit : enemies) {
        if (unit.role != "assault" || unit.hp > 16 || unit.shielded) continue;
        const Vec to = unit.pos-scout.pos;
        if (to.length() > 4.5 || resource_blocks(scout.pos,unit.pos,.02)) continue;
        wounded_pos = unit.pos;
        wounded_velocity = unit.velocity;
        wounded_tick = tick;
        for (const Shot& shot : shots)
            if (!scout.shielded && !scout.skill_ready &&
                segment_distance(shot.pos-scout.pos,shot.pos+shot.dir*3.6-scout.pos)<.8)
                return {};
        Vec point = unit.pos;
        for (int dt=std::min(5,scout.reload+1); dt>0; --dt) {
            Vec p = unit.pos+unit.velocity*dt;
            if (clear_path(unit.pos,p) && clear_path(scout.pos,p)) {
                point = p;
                break;
            }
        }
        if (!clear_path(scout.pos,point)) {
            // On a tower pulse the scout can land behind a wall. Take
            // the closest visible corner even if we need to turn again.
            double best = to.length()+1.6;
            Vec bend;
            for (const Rect& wall : obstacles) {
                for (double x : {wall.x-.4,wall.x+wall.w+.4}) {
                    for (double y : {wall.y-.4,wall.y+wall.h+.4}) {
                        const Vec p{x,y};
                        const double cost = distance(scout.pos,p)+distance(p,unit.pos);
                        if (cost >= best || !clear_path(scout.pos,p) ||
                            !clear_shot(p,unit.pos) || distance(p,scout.pos)<.12) continue;
                        best = cost;
                        bend = p;
                    }
                }
            }
            if (bend.length() < .1) continue;
            point = bend;
        }
        for (const Tank& ally : allies)
            if (ally.id != scout.id &&
                segment_distance(scout.pos-ally.pos,point-ally.pos)<.78) return {};
        pin_tick = last_contact = last_progress = tick;
        tracked_sieger = unit.id;
        tracked_health = unit.hp;
        return {&unit,point};
    }
    return {};
}

// During a single missing observation a runner may still be reachable
// at the near edge of its grass patch. Test the contact point on the hull
// instead of rejecting a shot because a wall hides the centre.
inline bool Bot::hit_grass_edge(const Tank& scout, Vec origin, Vec& target) const {
    if (tick != wounded_tick+1 || scout.reload > 1 || !towers[1-side].locks ||
        distance(origin,wounded_pos)>2.55 || wounded_velocity.length()<.12) return false;
    for (const Tank& foe : enemies)
        if (foe.role == "assault") return false;
    const Vec entry = wounded_pos+wounded_velocity;
    if (std::none_of(grass.begin(),grass.end(),[&](const Rect& r) {
        // The last step may curve as the driver rounds the corner.
        return entry.x>=r.x-.07 && entry.x<r.x+r.w+.07 &&
               entry.y>=r.y-.07 && entry.y<r.y+r.h+.07;
    })) return false;
    const Vec next = entry+wounded_velocity;
    if (!clear_path(wounded_pos,next)) return false;
    const Vec axis = (next-origin).unit();
    const Vec offset{-axis.y,axis.x};
    for (double d : {0.,.10,-.10,.20,-.20,.28,-.28,.34,-.34}) {
        const Vec ray = (next+offset*d-origin).unit();
        if (std::abs(angle_difference(std::atan2(ray.y,ray.x),scout.turret)) > PI/5) continue;
        for (int step : {0,1}) {
            const Vec center = next+wounded_velocity*step;
            const Vec p = origin+ray*clamp(dot(center-origin,ray),.5+1.2*step,1.7+1.2*step);
            if (distance(p,center)>.39 || !clear_shot(origin,p,.01) ||
                resource_blocks(origin,p,.02)) continue;
            target = p;
            return true;
        }
    }
    return false;
}

// Meet the heavy before it can settle at full damage range. A nearby
// runner still has priority, particularly if it is already firing at home.
// With a working pair attacking, keep the mark through the first reloads
// instead of switching repeatedly between opponents on opposite wings.
inline ScoutCover Bot::press_heavy(const Tank& scout) {
    const Tower& goal = towers[1-side];
    const Tower& home = towers[side];
    if (tick < 35 || scout.hp <= 32 || goal.locks < 1 || tick > 255) return {};
    const Tank *heavy = nullptr, *runner = nullptr;
    for (const auto& foe : enemies) {
        if (foe.role == "heavy") heavy = &foe;
        if (foe.role == "assault") runner = &foe;
    }
    if (!heavy || heavy->shielded) return {};
    const double gap = distance(heavy->pos,scout.pos);
    const Vec homeward = home.pos-heavy->pos;
    const bool pressing = tick-heavy_mark.seen <= 3;
    const double rival_gap = runner ? distance(scout.pos,runner->pos) : INF;
    // A full-health runner takes seven scout hits. If a heavy is already
    // pinned, remove its next volley before moving on to the runner.
    const bool finish = heavy->hp <= 32 && scout.hp > 48 && goal.locks >= 2 &&
        gap <= (pressing ? 3.2 : 1.7) && homeward.length() <= 13. &&
        clear_shot(scout.pos,heavy->pos) && !resource_blocks(scout.pos,heavy->pos,.02) &&
        (!runner || (runner->hp > 32 && rival_gap > gap+1.2)) &&
        !plan_tower_shot(scout.pos,false,true).impact;
    // Intercept the lead vehicle before our scout turns across a gap in
    // the floor to meet the runner. The runner must be on a separate lane.
    const bool column = !pressing && tick < 70 && goal.locks==3 && scout.hp>80 &&
        runner && rival_gap>gap && gap<=9. && homeward.length()<=17.5 &&
        std::abs(heavy->pos.y-scout.pos.y)<.95 && std::abs(runner->pos.y-scout.pos.y)>3.5 &&
        dot(heavy->velocity,(scout.pos-heavy->pos).unit())>.17 &&
        clear_shot(scout.pos,heavy->pos) &&
        !clear_path(scout.pos,runner->pos) &&
        std::any_of(enemies.begin(),enemies.end(),[&](const Tank& unit){
            return unit.role=="scout" && distance(unit.pos,heavy->pos)<3.2;
        });
    if (!finish && runner && (rival_gap < 3.6 || (rival_gap < 6.2 &&
        (runner->hp <= 32 || distance(runner->pos,home.pos)<13.85)))) return {};
    if (pressing) {
        if (gap > (tick<70 ? 9. : 8.) || tick-heavy_mark.start > 125 || tick-heavy_mark.progress > 35) return {};
    } else if (!finish && !column) {
        if (tick-heavy_mark.seen < 18 || gap > 6.25 || homeward.length()>16. ||
            goal.locks < 2 || tick > 165 || plan_tower_shot(scout.pos,false,true).impact)
            return {};
        if (runner && (rival_gap < gap+1.6 || rival_gap < 6.25 ||
            dot(heavy->velocity,homeward.unit()) < .06)) return {};
        if (!runner && homeward.length()>12.8) return {};
    }
    if (goal.locks == 1 && heavy->hp > 32) return {};
    // Avoid leaving the attack entirely to respawning allies.
    if (allies.size() < 2 && heavy->hp > 32) return {};
    Vec contact = heavy->pos;
    for (int i=std::min(7,int(gap*3)); i>0; --i) {
        const Vec predicted = heavy->pos+heavy->velocity*i;
        if (clear_path(heavy->pos,predicted)) {
            contact = predicted;
            break;
        }
    }
    if (gap <= 1.35) contact = heavy->pos;
    if (!clear_path(scout.pos,contact)) {
        std::vector<int> gates;
        contact = route(scout,heavy,{},gates,&contact);
        if (distance(scout.pos,contact)<.15 || !clear_path(scout.pos,contact) ||
            distance(scout.pos,contact)+distance(contact,heavy->pos)>gap+3.) return {};
    }
    for (const Tank& ally : allies) {
        if (ally.id == scout.id) continue;
        if (segment_distance(scout.pos-ally.pos,contact-ally.pos)<.78 &&
            distance(ally.pos,scout.pos)<2.) return {};
    }
    if (!pressing) heavy_mark.start = tick;
    if (!pressing || heavy->hp < heavy_mark.hp) heavy_mark.progress = tick;
    heavy_mark.seen = tick;
    heavy_mark.hp = heavy->hp;
    bool exposed = incoming_mortar_targets(scout,6);
    for (const auto& shot : shots)
        if (segment_distance(shot.pos-scout.pos,shot.pos+shot.dir*3.6-scout.pos)<.9)
            exposed = true;
    if (scout.shielded || !exposed) pin_tick = tick;
    return {heavy,contact};
}

}  // namespace zcy
