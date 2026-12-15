#pragma once

// At hull contact even a sideways turn can lose every translation. Test
// both a following scout and one which leads our movement before contact.
inline Vec Bot::flank_marker(const Tank& heavy, Vec drive, bool boost) {
    const Vec tower = towers[1-side].pos;
    const double range = distance(heavy.pos,tower);
    const bool turning = tick < flank_until;
    if (range <= 11.5 || range > 18 || tick > 165 || towers[1-side].locks < 2 ||
        tick < slip_until[1] || stalled_ticks[heavy.id] >= 3) return drive;
    const Vec ahead = (tower-heavy.pos).unit();
    const Tank* scout = nullptr;
    for (const Tank& other : enemies) {
        const Vec offset = other.pos-heavy.pos;
        const double gap = offset.length();
        if (other.role != "scout" || gap > 4.6 || gap < 1.1 ||
            dot(offset,ahead) < (turning ? -.5 : .55) ||
            (!turning && dot(other.velocity,offset.unit()) > -.11) ||
            !clear_path(heavy.pos,other.pos)) continue;
        scout = &other;
    }
    if (!scout) return drive;
    const double speed = next_move_speed(heavy,boost);
    struct Path { double value; int stalls; };
    const auto trace = [&](Vec entry, int leg, bool cut) {
        Vec a=heavy.pos, b=scout->pos, v=heavy.velocity;
        double yaw=heavy.heading, chase=scout->heading;
        int stalls=0, first=16;
        for (int j=0; j<15; ++j) {
            const Vec command = j<leg ? entry : (tower-a).unit();
            const double gap = distance(a,b);
            const Vec pursuit = a-b + v*(cut && gap>1.3 ? std::min(6.,(gap-1)*4) : 0.);
            Vec p = drive_position(a,drive_step(command,yaw,std::max(2.5,speed-.05625*j)));
            Vec q = drive_position(b,drive_step(pursuit,chase,
                std::max(2.5,scout->speed-.05625*(j+1))));
            if (segment_distance(a-b,p-q)<.761) { p=a; q=b; ++stalls; }
            for (const auto* team : {&allies,&enemies})
                for (const auto& t : *team) {
                    if (t.id==heavy.id || t.id==scout->id) continue;
                    const Vec start=t.pos+t.velocity*std::min(3,j);
                    const Vec end=t.pos+t.velocity*std::min(3,j+1);
                    if (segment_distance(a-start,p-end)<.76) return Path{-100.,15};
                }
            v=p-a;
            a=p;
            b=q;
            if (distance(a,tower)<=11.47) first=std::min(first,j+1);
        }
        const double progress=range-distance(a,tower);
        const double pass=clamp(dot(a-b,ahead),-1.,1.);
        return Path{4*progress+2*pass-.55*stalls+(first<=15 ? 8-.25*first : 0.),stalls};
    };
    const auto follow=trace(drive,6,false), lead=trace(drive,6,true);
    // A passing scout need not be chasing us. Do not abandon a usable
    // entrance on a single speculative intercept. Verify both paths
    // before the initial turn and keep checking for a free straight lane.
    if (!turning && (std::min(follow.stalls,lead.stalls)<3 ||
                     follow.value<=-100. || lead.value<=-100.)) return drive;
    if (turning && follow.stalls==0 && lead.stalls==0 && dot(drive,ahead)>.85)
        return drive;
    const auto grade=[](Path p,Path q) {return std::min(p.value,q.value)+.3*std::max(p.value,q.value);};
    double best=grade(follow,lead)+(turning ? 0. : 1.);
    Vec choice=drive;
    const Vec normal{-ahead.y,ahead.x};
    for (int sign : {-1,1})
        for (double bend : {.30,.55,.8,1.05,1.3,1.57,1.9}) {
            const Vec axis=ahead*std::cos(bend)+normal*(sign*std::sin(bend));
            for (int leg : {3,6,10}) {
                const Path p=trace(axis,leg,false), q=trace(axis,leg,true);
                if (std::max(p.stalls,q.stalls)>3) continue;
                if (!turning && (p.value<=follow.value || q.value<=lead.value)) continue;
                const double score=grade(p,q)+(turning ? 1.6*dot(axis,flank_axis) : 0.);
                if (score>best) { best=score; choice=axis; }
            }
        }
    if (!turning && distance(choice,drive)>.05) {
        flank_axis=choice;
        flank_until=tick+5;
    }
    return choice;
}
