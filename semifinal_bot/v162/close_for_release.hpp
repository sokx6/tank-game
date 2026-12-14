#pragma once

// The runner has slipped past the screen. Match its velocity while
// reloading and close on the same side so the shot lands immediately.
inline bool Bot::close_for_release(const Tank& scout, const Tank& runner,
                                   Vec& direction, bool boost) const {
    if (runner.role!="assault" || runner.shielded || towers[1-side].locks==0 ||
        scout.reload>7 || scout.hp<=24 || tick>210 || !artillery.empty() ||
        !shots.empty() || runner.id!=tracked_sieger) return false;
    const Vec offset = runner.pos - scout.pos;
    const Vec ahead = (towers[side].pos - runner.pos).unit();
    if (offset.length()>3.5 || offset.length()<1.25 || dot(offset,ahead)<.4 ||
        !clear_path(scout.pos,runner.pos) || resource_blocks(scout.pos,runner.pos)) return false;
    const double ready = std::max(1,scout.reload);
    const double stride = .1*next_move_speed(scout,boost);
    double best = INF;
    Vec drive;
    for (double lead : {0.,1.,2.,4.,6.}) {
        const Vec goal = runner.pos + runner.velocity*lead;
        if (!clear_path(runner.pos,goal)) continue;
        Vec trial = (goal-scout.pos).unit();
        Vec p=scout.pos, q=runner.pos;
        double h=scout.heading;
        bool blocked=false;
        for (int n=1; n<=ready; ++n) {
            const Vec next=drive_position(p,drive_step(trial,h,10*stride));
            const Vec future=drive_position(q,runner.velocity);
            for (const auto* group : {&allies,&enemies})
                for (const Tank& t : *group) {
                    if (t.id==scout.id || t.id==runner.id) continue;
                    if (segment_distance(p-t.pos-t.velocity*(n-1),next-t.pos-t.velocity*n)<.76)
                        blocked=true;
                }
            if (segment_distance(p-q,next-future)<.76) break;
            p=next;
            q=future;
        }
        if (blocked || !clear_shot(p,q) || resource_blocks(p,q)) continue;
        const double cost=distance(p,q)+.25*distance(p,runner.pos);
        if (cost<best) {best=cost;drive=trial;}
    }
    if (best==INF) return false;
    direction=drive;
    return true;
}
