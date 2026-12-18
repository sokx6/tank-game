#pragma once

#include "../bot.hpp"

namespace zcy {

// Cancelled translations hide a marker's drive input. In addition to a
// stationary hull and a pursuer, test both signs of its current heading.
// Run after route overrides so a selected pass survives to the final action.
inline Vec Bot::escape_visible_contact(const Tank& tank, Vec drive, bool boost,
                                       const Tank* assigned_threat) {
    if (tank.burst || incoming_mortar_targets(tank, 6)) return drive;
    const bool committed = tick < contact_turn_until;
    const bool urgent_duel = assigned_threat && tank.role == "assault" && tank.hp <= 64 &&
        assigned_threat->role == "scout" && distance(tank.pos, assigned_threat->pos) < 2.15 &&
        clear_shot(tank.pos, assigned_threat->pos) && threatens_sieger(*assigned_threat, tank) &&
        (!assigned_threat->reload_known || assigned_threat->reload <= std::max(1, tank.reload));
    if (!committed && stalled_ticks[tank.id] < 3 && !urgent_duel) return drive;
    const Tank* marker = nullptr;
    if (assigned_threat) {
        if (urgent_duel) marker = assigned_threat;
    } else {
        for (const Tank& enemy : enemies)
            if (distance(enemy.pos, tank.pos) < 1.3 && clear_shot(tank.pos, enemy.pos) &&
                (!marker || distance(enemy.pos,tank.pos) < distance(marker->pos,tank.pos)))
                marker = &enemy;
    }
    if (!marker) { contact_turn_until = -1; return drive; }
    // In a losing exchange, a turret-width gap to the tower does not
    // justify repeating the same cancelled step until the runner dies.
    const bool trapped = marker->role=="scout" && !marker->shielded &&
        stalled_ticks[tank.id]>=5 && distance(marker->pos,tank.pos)<.93 &&
        std::ceil(tank.hp/16.)<=std::ceil(marker->hp/24.) && tank.reload>1;
    if (!urgent_duel && !trapped && plan_tower_shot(tank.pos,false,true).impact) return drive;
    const Vec tower = towers[1-side].pos;
    const double speed = next_move_speed(tank, boost);
    // A close-contact dodge should not casually throw away a loaded,
    // aligned tower shot that can already pass the current shield window.
    // Keep this a small path cost so an imminent hit still takes priority.
    const TowerShot current_lane = tank.role == "assault" && !tank.burst && tank.reload <= 1
        ? plan_tower_shot(tank.pos, false, true, 1, &tank) : TowerShot{};
    const bool ready_tower_round = current_lane.impact &&
        towers[1-side].shield <= current_lane.impact &&
        std::abs(angle_difference(std::atan2(current_lane.aim.y-tank.pos.y,
                                             current_lane.aim.x-tank.pos.x),
                                  tank.turret)) <= PI/5 + 1e-5;
    struct Rollout { double value; int blocked, hits; double moved; };
    const auto roll = [&](Vec command, int leg, int model) {
        Vec p = tank.pos, q = marker->pos;
        double yaw = tank.heading, mark_yaw = marker->heading;
        int blocked = 0, marker_blocks = 0, hits = 0;
        std::vector<bool> struck(shots.size(), false);
        double travelled = 0, incoming_risk = 0, lost_ready_shot = 0;
        for (int j=0; j<12; ++j) {
            const Vec input = j < leg ? command : (tower-p).unit();
            Vec next = drive_position(p,drive_step(input,yaw,std::max(2.5,speed-.05625*j)));
            if (j == 0 && ready_tower_round) {
                const TowerShot lane = plan_tower_shot(next, false, true, 1, &tank);
                const bool still_ready = lane.impact && towers[1-side].shield <= lane.impact &&
                    std::abs(angle_difference(std::atan2(lane.aim.y-next.y,
                                                         lane.aim.x-next.x),
                                             tank.turret)) <= PI/5 + 1e-5;
                if (!still_ready) lost_ready_shot = 1.25;
            }
            Vec other = q;
            const double rival_speed = std::max(2.5,marker->speed-.05625*(j+1));
            if (model == 1)
                other = drive_position(q,drive_step((p-q).unit(),mark_yaw,rival_speed));
            else if (model >= 2) {
                const Vec heading{std::cos(mark_yaw),std::sin(mark_yaw)};
                other = drive_position(q,heading*(.1*rival_speed*(model==2 ? 1. : -1.)));
            }
            // Match the engine's swept relative-centre test. Both
            // translations are cancelled, while body turns remain applied.
            if (segment_distance(p-q,next-other) < .76-1e-6) {
                next=p;
                other=q;
                ++blocked;
                ++marker_blocks;
            }
            for (const auto* group : {&allies,&enemies})
                for (const Tank& u : *group) {
                    if (u.id==tank.id || u.id==marker->id) continue;
                    const Vec a=u.pos+u.velocity*std::min(j,3);
                    const Vec b=u.pos+u.velocity*std::min(j+1,3);
                    if (segment_distance(p-a,next-b) < .76-1e-6) {
                        next=p;
                        ++blocked;
                    }
                }
            for (size_t i=0;i<shots.size();++i) {
                const Shot& s=shots[i];
                const Vec a=s.pos+s.dir*(1.2*j);
                const Vec b=a+s.dir*1.2;
                if (!struck[i] && segment_distance(a-next,b-next)<.44 && clear_shot(a,next)) {
                    struck[i]=true;
                    ++hits;
                }
            }
            incoming_risk = std::max(incoming_risk,
                tank_incoming_risk(*marker, next, j + 1));
            travelled += distance(next,p);
            p=next;
            q=other;
        }
        const double progress=distance(tank.pos,tower)-distance(p,tower);
        const double separation=std::min(2.5,distance(p,q));
        double value=3.*progress+separation+.5*travelled-1.8*blocked-incoming_risk-
            lost_ready_shot;
        if (plan_tower_shot(p,false,true,12).impact) value+=8.;
        return Rollout{value,marker_blocks,hits,travelled};
    };
    const auto evaluate = [&](Vec command,int leg) {
        double worst=INF, average=0., moved=INF;
        int blocked=0,hits=0;
        for (int model=0;model<4;++model) {
            const auto r=roll(command,leg,model);
            worst=std::min(worst,r.value);
            average+=r.value*.25;
            moved=std::min(moved,r.moved);
            blocked=std::max(blocked,r.blocked);
            hits=std::max(hits,r.hits);
        }
        return Rollout{.7*worst+.3*average,blocked,hits,moved};
    };
    const auto normal=evaluate(drive,12);
    if (!committed && !trapped && !urgent_duel && normal.blocked<3) return drive;
    Vec best=drive;
    double value=normal.value+.25;
    for (int i=-2;i<24;++i) {
        const Vec candidate=i==-2 ? (tank.pos-marker->pos).unit() :
            i==-1 && committed ? contact_turn :
            Vec{std::cos(i*PI/12),std::sin(i*PI/12)};
        for (int leg : {3,6,10}) {
            const auto r=evaluate(candidate,leg);
            if (r.hits>normal.hits || r.moved<.5 || r.blocked>=normal.blocked) continue;
            const double score=r.value+(committed ? .8*dot(candidate,contact_turn) : 0.);
            if (score>value) { value=score; best=candidate; }
        }
    }
    if (trapped && normal.blocked>=8) {
        // At bumper contact the opponent can cancel every candidate
        // in one of the four models. Try the shoulder that advances
        // against the most plausible headings, then observe again.
        double gain=-INF;
        Vec escape=drive;
        for (int i=0;i<24;++i) {
            const Vec command{std::cos(i*PI/12),std::sin(i*PI/12)};
            for (int leg : {3,5,7}) {
                const auto candidate=evaluate(command,leg);
                if (candidate.moved < normal.moved+.35) continue;
                const double score=candidate.value+2.0*candidate.moved;
                if (score>gain) { gain=score; escape=command; }
            }
        }
        if (gain>-INF) best=escape;
    }
    if (trapped && normal.blocked>=8) contact_escape_tick=tick;
    if (distance(best,drive)>.05) {
        contact_turn=best;
        contact_turn_until=tick+3;
    }
    return best;
}

}  // namespace zcy
