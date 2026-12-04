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

    struct Example {int start=-1; double flip=1.0,error=4.0;};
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
    const int due=std::max(1,15-age);
    auto rollout=[&](const Example& ex,double wing,int style,bool base,Action& first) {
        Route path;
        path.us[0]=zcyPose; path.foe[0]={enemyPos,obs.enemyHeading};
        int enemyFire=due;
        for (int k=std::max(1,due-1);k<=std::min(15,due+4);++k) {
            if (at(ex.start+k).shot) {enemyFire=k; break;}
        }
        double movementCost=0.0;
        for (int k=1;k<=horizon;++k) {
            const Pose a=path.us[k-1], b=path.foe[k-1];
            const DuelFrame& action=at(ex.start+k);
            const double target=heading(b.pos-a.pos);
            const int tillShot=k<=ready ? ready-k : ready+15-k;
            const double spare=18.0*std::max(0,tillShot);
            double steer=steerTo(a.angle,target+std::clamp(wing,-spare,spare));
            double throttle=1.0;
            const bool threatened=k>=enemyFire-1 && k<=enemyFire+2;
            if (style==1) throttle=threatened ? -1.0 : 1.0;
            if (style==2) throttle=threatened ? 1.0 : -1.0;
            if (style==3) throttle=k<ready-2 ? -1.0 : 1.0;
            if (base && k==1) {steer=original.turn;throttle=original.forward;}
            if (k==1) first={throttle,steer,false};
            Pose me=advance(a,throttle,steer,b.pos);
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
            if (base && shot==1 && !original.fire) continue;
            const double q=quality(path.us[shot],path.foe,shot);
            if (shot==1 && q>=0.53) first.fire=true;
            gain=std::max(gain,q-0.10*(shot-ready));
        }
        const double loss=quality(path.foe[enemyFire],path.us,enemyFire);
        const int next=std::min(ready,horizon);
        const double distance=(path.us[next].pos-path.foe[next].pos).norm();
        const double space=lateralRoom(path.us[next].pos,path.foe[next].pos,obs.zone,obs.zoneRadius);
        return gain-1.20*loss-movementCost-0.12*std::max(0.0,distance-3.3)+0.12*space;
    };
    auto score=[&](double wing,int style,bool base,Action& use) {
        Action alternatives[2];
        double one=rollout(matches[0],wing,style,base,alternatives[0]);
        double two=rollout(matches[1],wing,style,base,alternatives[1]);
        use=alternatives[0]; use.fire &= alternatives[1].fire;
        return 0.70*std::min(one,two)+0.30*std::max(one,two);
    };
    Action scratch;
    double best=score(0,1,true,scratch)+0.13;
    Action selected=original;
    for (double wing:{-110.0,-65.0,0.0,65.0,110.0}) for (int style=0;style<4;++style) {
        Action candidate;
        const double value=score(wing,style,false,candidate);
        if (value>best && !(ready==1 && original.fire && !candidate.fire)) {
            selected=candidate;best=value;
        }
    }
    return selected;
}
}
