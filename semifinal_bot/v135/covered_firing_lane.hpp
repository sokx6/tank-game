#pragma once

// A protected launch point survives a tower pulse if the hull stays outside
// radius nine. Move in the patch to vary flight time, but never give up a
// loaded shot or drive through a visible pursuer to reach a better spot.
inline bool Bot::covered_firing_lane(const Tank& tank, Vec& goal) const {
    if (tank.role != "assault" || grass.empty() || tick < 38) return false;
    const Tower& tower = towers[1-side];
    const double gap = distance(tank.pos,tower.pos);
    if (gap < 8.8 || gap > 18.5 || (!tower.locks && !tower.shield)) return false;
    const TowerShot here = plan_tower_shot(tank.pos,false,true);
    const bool ready = here.impact && tower.shield <= here.impact &&
                       (tank.reload <= 1 || tank.burst);
    double best = INF;
    for (const Rect& r : grass) {
        auto inset = [&](Vec p, double margin) {
            return Vec{clamp(p.x,r.x+margin,r.x+r.w-margin),
                       clamp(p.y,r.y+margin,r.y+r.h-margin)};
        };
        const double edge = distance(tank.pos,inset(tank.pos,0.));
        if (edge > 5.0 || (here.impact && edge > 2.75)) continue;
        bool exposed = false;
        for (const Tank& enemy : enemies) {
            if (distance(enemy.pos,inset(enemy.pos,0.)) < .12 ||
                (enemy.role == "scout" && distance(enemy.pos,tank.pos) < 2.3)) {
                exposed = true;
                break;
            }
        }
        if (exposed) continue;
        auto consider = [&](Vec p) {
            const double travel = distance(tank.pos,p);
            const double range = distance(p,tower.pos);
            if (range < 9.12 || range > 13.8 || travel > 5.6 ||
                (!here.impact && travel > gap-13.8+2.9 && travel > 2.2)) return;
            if (!clear_path(tank.pos,p) || enemy_blocks_path(tank,p)) return;
            const auto shot = plan_tower_shot(p,false,true);
            if (!shot.impact) return;
            if (here.impact && travel > .2) {
                if (!plan_tower_shot((p+tank.pos)*.5,false,true).impact) return;
                if (ready && shot.impact > here.impact) return;
                if (tower.shield && tower.shield <= here.impact && shot.impact < tower.shield) return;
            }
            const int frames = int(std::ceil(travel*4));
            const bool outbound = tower.shield > shot.impact &&
                frames + shot.impact <= tower.shield && tank.reload <= tower.shield-shot.impact+1;
            const double cost = (outbound ? -shot.impact : shot.impact) + .55*travel;
            if (cost < best) { best=cost; goal=p; }
        };
        consider(inset(tank.pos,.14));
        for (double x=r.x+.5; x<r.x+r.w; x+=1.)
            for (double y=r.y+.5; y<r.y+r.h; y+=1.)
                consider({x,y});
    }
    return best < INF;
}
