#include "ZcyBot.h"
#include <algorithm>
#include <cmath>

namespace TankTrouble {
namespace {
constexpr int horizon=18;
double heading(Vec line) { return std::atan2(-line.y(),line.x())*57.29577951308232; }
double difference(double a,double b) { return std::remainder(a-b,360.0); }
double steerTo(double angle,double target) { return std::clamp(difference(angle,target)/18.0,-1.0,1.0); }
Vec times(Vec v,double scale) { return Vec(v.x()*scale,v.y()*scale); }
}

Action ZcyBot::readDuelPattern(const Observation& obs,Action original) {
    const int slot=(obs.frame+2)%3;
    if (obs.frame<1 || historyFrames[slot]!=obs.frame-1) return original;
    const Vec oldFoe=enemyHistory[slot], oldMine=zcyPose.pos-ownVelocity;
    const Vec line=enemyPos-zcyPose.pos;
    const double gap=line.norm(), view=heading(line);
    const int ready=std::max(1,int(std::lround(obs.reload*10.0)));
    const int age=std::min(30,obs.frame-enemyShotFrame);
    const double drive=std::clamp((enemyPos-oldFoe)*unit(obs.enemyHeading)/0.25,-1.0,1.0);
    auto at=[&](int t)->DuelFrame& {return duelFrames[t%duelFrames.size()];};
    DuelFrame& now=at(obs.frame);
    now={obs.frame,age,ready,gap,difference(obs.enemyHeading,view+180.0),
        difference(zcyPose.angle,view),drive,difference(obs.enemyHeading,heading(oldMine-oldFoe)),
        enemyShotFrame==obs.frame};
    if (gap<0.85 || gap>5.3 || obs.frame-lastClearLine>1 || obs.frame-lastCloseHit>50 ||
        age>22 || obs.selfHp>obs.enemyHp+6.0) return original;
    const Pose initial=advance(zcyPose,original.forward,original.turn);
    if (ready==1 && original.fire && clearShot(initial.pos,unit(initial.angle),enemyPos,1,0.31)) return original;

    const int due = std::max(1, 15 - age);
    struct Example {int start=-1; double flip=1.0,error=4.0; int fire=0;};
    std::array<Example,2> matches;
    for (auto& found:matches) {
        const int oldest=std::max(1,obs.frame-int(duelFrames.size())+1);
        for (int t=obs.frame-horizon-1;t>=oldest;--t) {
            const DuelFrame& sample=at(t);
            if (sample.tick!=t || at(t+horizon).tick!=t+horizon || sample.gap>6 ||
                std::abs(sample.enemyAge-age)>2 ||
                (&found==&matches[1] && std::abs(matches[0].start-t)<10)) continue;
            for (double flip:{-1.0,1.0}) {
                const double error=0.75*std::abs(sample.gap-gap)+0.18*std::abs(sample.enemyAge-age)
                    +0.13*std::abs(sample.ourReload-ready)+0.53*std::abs(sample.drive-drive)
                    +0.018*std::abs(difference(flip*sample.enemyAngle,now.enemyAngle))
                    +0.010*std::abs(difference(flip*sample.ourAngle,now.ourAngle));
                if (error<found.error) found={t,flip,error};
            }
        }
        if (found.start<0) return original;
        for (int k=1;k<=horizon;++k) if (at(found.start+k).tick!=found.start+k) return original;
        found.fire = due;
        for (int k = std::max(1, due - 1); k <= std::min(15, due + 4); ++k) {
            if (at(found.start + k).shot) {
                found.fire = k;
                break;
            }
        }
    }
    struct Route {std::array<Pose,horizon+1> us,foe;};
    auto quality=[&](Pose from,const auto& target,int launch) {
        const Vec ray=unit(from.angle);
        const double wallAt=wallContact(from.pos,ray,8.5)-1e-7;
        double best=0.0;
        for (int i=launch;i<=std::min(horizon,launch+5);++i) {
            const double start=0.5+1.2*(i-launch),end=std::min(start+1.2,wallAt);
            if (end<start) break;
            const Vec rel=target[i].pos-from.pos;
            const double miss=(rel-times(ray,std::clamp(rel*ray,start,end))).norm();
            best=std::max(best,std::clamp((0.46-miss)/0.16,0.0,1.0)/(1.0+0.12*(i-launch)));
        }
        return best;
    };
    auto driveAndTurn = [&](Pose self, Vec opponent, int tick, int enemyFire, double wing, int style) {
        const double target = heading(opponent - self.pos);
        const int untilShot = tick <= ready ? ready - tick : ready + 15 - tick;
        const double available = TURN_STEP * std::max(0, untilShot);
        const double steer = steerTo(self.angle, target + std::clamp(wing, -available, available));
        const bool threatened = tick >= enemyFire - 1 && tick <= enemyFire + 2;
        double throttle = 1.0;
        if (style == 1) throttle = threatened ? -1.0 : 1.0;
        if (style == 2) throttle = threatened ? 1.0 : -1.0;
        if (style == 3) throttle = tick < ready - 2 ? -1.0 : 1.0;
        return Action{throttle, steer, false};
    };
    auto rollout = [&](const Example& ex, double wing, int style, Action first, bool base, bool& canFire) {
        Route path;
        path.us[0]=zcyPose; path.foe[0]={enemyPos,obs.enemyHeading};
        double movementCost=0.0;
        for (int k=1;k<=horizon;++k) {
            const Pose a=path.us[k-1], b=path.foe[k-1];
            const DuelFrame& action=at(ex.start+k);
            const double target=heading(b.pos-a.pos);
            const Action move = k == 1 ? first : driveAndTurn(a, b.pos, k, ex.fire, wing, style);
            Pose me=advance(a,move.forward,move.turn,b.pos);
            const double wanted=target+180.0+action.steeringTarget*ex.flip;
            Pose foe=advance(b,action.drive,steerTo(b.angle,wanted),a.pos);
            if ((me.pos-foe.pos).norm()<0.76) { me.pos=a.pos;foe.pos=b.pos; }
            path.us[k]=me;path.foe[k]=foe;
            if (!checkFeasible(k,me,0.03)) movementCost+= k<=3 ? 2.0 : 0.75;
            const double shrink=(std::clamp(obs.frame+k,400,750)-std::clamp(obs.frame,400,750))*17.0/350.0;
            movementCost+=0.18*std::max(0.0,(me.pos-obs.zone).norm()-obs.zoneRadius+shrink);
        }
        double gain=0.0;
        for (int shot=ready;shot<=std::min(ready+3,horizon-2);++shot) {
            if (base && shot==1 && !first.fire) continue;
            const double q=quality(path.us[shot],path.foe,shot);
            if (shot == 1 && q >= 0.53) canFire = true;
            gain=std::max(gain,q-0.10*(shot-ready));
        }
        const double loss=quality(path.foe[ex.fire],path.us,ex.fire);
        const int next=std::min(ready,horizon);
        const double distance=(path.us[next].pos-path.foe[next].pos).norm();
        const double space=lateralRoom(path.us[next].pos,path.foe[next].pos,obs.zone,obs.zoneRadius);
        return gain-1.20*loss-movementCost-0.12*std::max(0.0,distance-3.3)+0.12*space;
    };
    // Both opponent forecasts must be tested against the same first move.
    auto score = [&](double wing, int style, bool base, Action& first) {
        bool firstHits = false, secondHits = false;
        const double one = rollout(matches[0], wing, style, first, base, firstHits);
        const double two = rollout(matches[1], wing, style, first, base, secondHits);
        first.fire = firstHits && secondHits;
        return 0.70*std::min(one,two)+0.30*std::max(one,two);
    };
    Action scratch = original;
    double best = score(0, 1, true, scratch) + 0.13;
    Action selected = original;
    auto consider = [&](double wing, int style, Action candidate) {
        const double value = score(wing, style, false, candidate);
        if (value > best && !(ready == 1 && original.fire && !candidate.fire)) {
            selected = candidate;
            best = value;
        }
    };
    const int earliest = std::min(matches[0].fire, matches[1].fire);
    const int flight = std::clamp(int(std::ceil((gap - 0.5 - 0.42) / 1.2)), 1, 4);
    for (double wing:{-110.0,-65.0,0.0,65.0,110.0}) for (int style=0;style<4;++style) {
        Action candidate = driveAndTurn(zcyPose, enemyPos, 1, earliest, wing, style);
        consider(wing, style, candidate);
        if (ready != 1 || wing != 0.0) continue;
        const Pose next = advance(zcyPose, candidate.forward, candidate.turn);
        const double aim = steerTo(zcyPose.angle, heading(forecast[flight - 1] - next.pos));
        if (std::abs(aim - candidate.turn) < 1e-6) continue;
        candidate.turn = aim;
        consider(wing, style, candidate);
    }
    return selected;
}
}
