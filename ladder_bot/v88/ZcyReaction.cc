#include "ZcyBot.h"
#include <algorithm>
#include <cmath>

namespace TankTrouble {

ZcyBot::ShellReaction ZcyBot::describeShell(Pose opponent, Vec source, Vec ray,
                                            double drive, double turn) const {
    const Vec rel=opponent.pos-source, axis=unit(opponent.angle), side(-ray.y(),ray.x());
    const double mirror=axis*side<0.0 ? -1.0 : 1.0;
    const Vec span(0.40*axis.x(),0.40*axis.y());
    return {rel*ray/1.2,(rel*side)*mirror,axis*ray,drive,turn*mirror,mirror,
            free(opponent.pos+span,zcyPose.pos),free(opponent.pos-span,zcyPose.pos)};
}

Action ZcyBot::anticipateReaction(const Observation& obs, Action move) {
    const Pose enemy{enemyPos,obs.enemyHeading};
    const Vec facing=unit(enemy.angle);
    const int prior=(obs.frame+2)%3;
    const bool continuous=historyFrames[prior]==obs.frame-1 && obs.frame>0;
    const double throttle=continuous ?
        std::clamp((enemyPos-enemyHistory[prior])*facing/0.25,-1.0,1.0) : 0.0;
    const double steer=std::clamp(enemyTurn/TURN_STEP,-1.0,1.0);
    if (reactionFrame==obs.frame-1 && continuous) {
        const Vec displacement=enemyPos-previousTarget;
        if (displacement.norm()<=0.264) {
            pendingReaction.nextDrive=throttle;
            pendingReaction.nextTurn=steer*pendingReaction.mirror;
            reactions[reactionCount++%reactions.size()]=pendingReaction;
        }
    }
    reactionFrame=-1;
    double soonest=5.0;
    for (const Shell& bullet : obs.outgoing) {
        auto state=describeShell(enemy,bullet.pos,bullet.direction,throttle,steer);
        if (state.time<=0.0 || state.time>=soonest || std::abs(state.offset)>1.35) continue;
        if (wallContact(bullet.pos,bullet.direction,state.time*1.2)<state.time*1.2-0.42) continue;
        soonest=state.time;
        pendingReaction=state;
        reactionFrame=obs.frame;
        previousTarget=enemyPos;
    }
    const Vec line=enemyPos-zcyPose.pos;
    const double range=line.norm();
    if (!move.fire || obs.reload>0.1 || range<2.5 || range>5.6 || reactionCount<8 ||
        shotsSinceHit<1 || lastClearLine!=obs.frame) return move;
    auto step=[&](Pose tank,double drive,double turn,Vec other) {
        tank.angle+=turn*TURN_STEP;
        const Vec axis=unit(tank.angle);
        const Vec end=tank.pos+Vec(0.25*drive*axis.x(),0.25*drive*axis.y());
        for (const Vec& p : {end,Vec(end.x(),tank.pos.y()),Vec(tank.pos.x(),end.y())})
            if (free(p,other)) {tank.pos=p; break;}
        return tank;
    };
    const int n=std::min(reactionCount,int(reactions.size()));
    auto coverage=[&](Pose hull) {
        const Vec ray=unit(hull.angle);
        const double wall=wallContact(hull.pos,ray,7.5)-0.001;
        double total=0.0;
        for (int first=0;first<3;++first) for (int choice=0;choice<2;++choice) {
            double drive=first==0 ? throttle : first==1 ? -throttle : 0.0;
            double turn=steer;
            Pose opponent=enemy;
            double hit=0.0,confidence=1.0;
            for (int tick=0;tick<5;++tick) {
                const double left=0.5+1.2*tick,right=std::min(left+1.2,wall);
                if (right<=left) break;
                opponent=step(opponent,drive,turn,hull.pos);
                const Vec rel=opponent.pos-hull.pos;
                const double along=std::clamp(rel*ray,left,right);
                const double miss=(rel-Vec(along*ray.x(),along*ray.y())).norm();
                hit=std::max(hit,confidence*std::clamp((0.43-miss)/0.12,0.0,1.0));
                if (hit>0.98 || rel*ray<right-0.42) break;
                const Vec head=hull.pos+Vec(right*ray.x(),right*ray.y());
                const auto state=describeShell(opponent,head,ray,drive,turn);
                int best=-1,second=-1;
                double bestDistance=3.2,secondDistance=3.2;
                for (int i=0;i<n;++i) {
                    const auto& old=reactions[i];
                    const double difference=0.50*std::abs(old.time-state.time)+
                        2.2*std::abs(old.offset-state.offset)+std::abs(old.facing-state.facing)+
                        0.55*std::abs(old.throttle-state.throttle)+0.30*std::abs(old.steer-state.steer)+
                        0.55*(old.forwardOpen!=state.forwardOpen)+0.55*(old.backwardOpen!=state.backwardOpen);
                    if (difference<bestDistance) {
                        second=best; secondDistance=bestDistance;
                        best=i; bestDistance=difference;
                    } else if (difference<secondDistance) {
                        second=i; secondDistance=difference;
                    }
                }
                const int which=choice && second>=0 ? second : best;
                if (which>=0) {
                    drive=reactions[which].nextDrive;
                    turn=reactions[which].nextTurn*state.mirror;
                    confidence=std::min(confidence,1.0/(1.0+0.16*(which==best ? bestDistance : secondDistance)));
                } else confidence*=0.72;
            }
            total+=(first==0 ? 0.56 : first==1 ? 0.27 : 0.17)*0.5*hit;
        }
        return total;
    };
    const Pose original=advance(zcyPose,move.forward,move.turn);
    const double initial=coverage(original);
    if (initial>0.88) return move;
    const Vec side(-line.y()/range,line.x()/range);
    constexpr double degrees=57.29577951308232;
    double best=initial+0.13;
    for (double offset : {-0.78,-0.53,-0.27,0.0,0.27,0.53,0.78}) {
        const Vec point=line+Vec(side.x()*offset,side.y()*offset);
        const double heading=std::atan2(-point.y(),point.x())*degrees;
        const double turn=std::clamp(std::remainder(zcyPose.angle-heading,360.0)/TURN_STEP,-1.0,1.0);
        const Pose hull=advance(zcyPose,move.forward,turn);
        if (!checkFeasible(1,hull,0.03) || (hull.pos-obs.zone).norm()>
            std::max(obs.zoneRadius-0.1,(original.pos-obs.zone).norm())+0.01) continue;
        const double result=coverage(hull);
        if (result>best && result>=0.52) {best=result;move.turn=turn;}
    }
    return move;
}

Action ZcyBot::useObservedAim(const Observation& obs, Action move) {
    const bool followed=lastAimFrame==obs.frame-1 && lastAimFrame>=0;
    const bool hurt=followed && lastTargetHealth-obs.selfHp>5.0;
    if (followed && enemyShotFrame==obs.frame) {
        const Vec line=lastTargetPose.pos-enemyPos;
        const double range=line.norm();
        if (range>=1.6 && range<=6.0) {
            const Vec axis=line/range, side(-axis.y(),axis.x()), ray=unit(obs.enemyHeading);
            const double lateral=lastTargetVelocity*side;
            const double mirror=std::copysign(1.0,std::abs(lateral)>0.035 ? lateral : unit(lastTargetPose.angle)*side);
            if (ray*axis>0.75) {
                auto& sample=enemyExamples[exampleIndex++%enemyExamples.size()];
                sample={obs.frame,enemyPos,ray,range,lateral*mirror,lastTargetVelocity*axis,
                    unit(lastTargetPose.angle)*axis,range*(ray*side)/(ray*axis)*mirror,
                    lastTargetReload,lateralRoom(lastTargetPose.pos,enemyPos,obs.zone,obs.zoneRadius),
                    wallContact(enemyPos,ray,8.0),false};
            }
        }
    }
    if (hurt) for (auto& s : enemyExamples) {
        const int age=obs.frame-s.frame;
        if (s.frame<0 || age<0 || age>5) continue;
        const double left=0.5+age*1.2,right=std::min(s.wall-0.001,left+1.2);
        if (right<left) continue;
        const Vec rel=zcyPose.pos-s.origin;
        const double along=std::clamp(rel*s.ray,left,right);
        if ((rel-Vec(along*s.ray.x(),along*s.ray.y())).norm()<0.435) s.hit=true;
    }
    lastAimFrame=obs.frame; lastTargetPose=zcyPose; lastTargetVelocity=ownVelocity;
    lastTargetReload=obs.reload; lastTargetHealth=obs.selfHp;
    const Vec line=enemyPos-zcyPose.pos;
    const double range=line.norm();
    if (obs.reload>0.1 || !move.fire || range<2.15 || range>5.2 || shotsSinceHit<1 ||
        lastClearLine!=obs.frame || !followed) return move;
    const int prior=(obs.frame+2)%3;
    if (historyFrames[prior]!=obs.frame-1) return move;
    const Vec velocity=enemyPos-enemyHistory[prior],axis=line/range,side(-axis.y(),axis.x());
    const Vec targetAxis=unit(obs.enemyHeading);
    const double lateral=velocity*side,radial=velocity*axis;
    const double mirror=std::copysign(1.0,std::abs(lateral)>0.035 ? lateral : targetAxis*side);
    const double reload=std::clamp(15-(obs.frame-enemyShotFrame),0,15)/10.0;
    const double room=lateralRoom(enemyPos,zcyPose.pos,obs.zone,obs.zoneRadius);
    double support=0.0;
    std::array<double,11> votes{};
    for (const auto& s : enemyExamples) {
        if (!s.hit || obs.frame-s.frame<2 || std::abs(s.offset)>1.2) continue;
        const double difference=0.5*std::abs(range-s.range)+3.5*std::abs(lateral*mirror-s.lateral)+
            3.0*std::abs(radial-s.radial)+0.8*std::abs(targetAxis*axis-s.heading)+
            0.7*std::abs(reload-s.reload)+0.65*std::abs(room-s.room);
        const double weight=1.0/((0.55+difference)*(0.55+difference));
        support+=weight;
        for (int i=0;i<11;++i) {
            const double offset=(i-5)*0.16;
            votes[i]+=weight*std::clamp((0.43-std::abs(offset-s.offset))/0.23,0.0,1.0);
        }
    }
    if (support<1.6) return move;
    const Pose base=advance(zcyPose,move.forward,move.turn);
    const Vec baseRay=unit(base.angle);
    if (baseRay*axis<=0.6 || clearShot(base.pos,baseRay,enemyPos,1,0.24)) return move;
    const double original=mirror*((base.pos-zcyPose.pos)*side+
        ((enemyPos-base.pos)*axis)*(baseRay*side)/(baseRay*axis));
    const int originalBin=std::clamp(int(std::lround(original/0.16))+5,0,10);
    const int winner=int(std::max_element(votes.begin(),votes.end())-votes.begin());
    if (votes[winner]<votes[originalBin]+0.18*support || votes[winner]<0.53*support) return move;
    const double lead=(winner-5)*0.16*mirror;
    const Vec target=enemyPos+Vec(lead*side.x(),lead*side.y());
    const Vec aim=target-zcyPose.pos;
    const double angle=std::atan2(-aim.y(),aim.x())*57.29577951308232;
    const double turn=std::clamp(std::remainder(zcyPose.angle-angle,360.0)/TURN_STEP,-1.0,1.0);
    const Pose next=advance(zcyPose,move.forward,turn);
    if (checkFeasible(1,next,0.025) && clearShot(next.pos,unit(next.angle),target,5,0.32) &&
        (next.pos-obs.zone).norm()<=std::max((base.pos-obs.zone).norm(),obs.zoneRadius-0.1)+0.01)
        move.turn=turn;
    return move;
}
}
