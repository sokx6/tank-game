#include "ZcyScoringBot.h"

// TankTrouble dodge controller adapted to SeedCup frame actions and circular tanks.
namespace TankTrouble {
    bool ZcyScoringBot::movingCurve(uint64_t globalSteps, int direction, int rotation,
                                    const Pose& cur, int angleGran,
                                    uint64_t* rotatingSteps, uint64_t* straightSteps)
    {
        const auto& segment = *threat;
        Pose tryPos = cur;
        uint64_t step = globalSteps;
        uint64_t maxTryingStep = 0;
        uint64_t bestRotatingStep = 0;
        uint64_t bestStraightStep = 0;
        int cnt = 0;

        for(int i = 0; i < 90 / TURN_STEP; i++)
        {
           step++; cnt++;
           tryPos = advance(tryPos, direction | rotation);
           if(!checkFeasible(step, tryPos))
               break;
           if(step - globalSteps > maxTryingStep) {
               maxTryingStep = step - globalSteps;
               bestRotatingStep = maxTryingStep;
               bestStraightStep = 0;
           }
           if(cnt % angleGran)
               continue;
           if(!onPath(segment, tryPos.pos))
           {
               *rotatingSteps = step - globalSteps;
               return true;
           }
           uint64_t s;
           if(tryMovingStraight(step, direction, tryPos, &s))
           {
               *rotatingSteps = step - globalSteps;
               *straightSteps = s;
               return true;
           }
           else if((step - globalSteps) + s > maxTryingStep)
           {
               maxTryingStep = (step - globalSteps) + s;
               bestRotatingStep = step - globalSteps;
               bestStraightStep = s;
           }
        }
        *rotatingSteps = bestRotatingStep;
        *straightSteps = bestStraightStep;
        return false;
    }

    ZcyScoringBot::DodgeStrategy ZcyScoringBot::tryRotatingWithMoving(uint64_t globalSteps)
    {
        const auto& segment = *threat;
        util::Vec v1 = segment.direction;
        util::Vec vt = unit(zcyPose.angle);
        DodgeStrategy strategy;
        int direction = vt * v1 >= 0 ? MOVING_FORWARD
                :MOVING_BACKWARD;
        uint64_t bestRotatingStep = 0;
        uint64_t bestStraightStep = 0;
        int bestRotationOp;
        int bestMoveOp = (direction == MOVING_FORWARD) ?
                                               MOVING_FORWARD :
                                               MOVING_BACKWARD;
        uint64_t rs = 0;
        uint64_t ms = 0;
        int rotateCwOp = (direction == MOVING_FORWARD) ?
                                                 (MOVING_FORWARD | ROTATING_CW) :
                                                 (MOVING_BACKWARD | ROTATING_CW);
        int rotateCcwOp = (direction == MOVING_FORWARD) ?
                                                   (MOVING_FORWARD | ROTATING_CCW) :
                                                   (MOVING_BACKWARD | ROTATING_CCW);
        bestRotationOp = rotateCwOp;
        if(movingCurve(globalSteps, direction, ROTATING_CW, zcyPose, 2, &rs, &ms))
        {
            strategy.push_back({rotateCwOp, rs});
            if(ms > 0)
                strategy.push_back({bestMoveOp, ms});
            return strategy;
        }
        bestRotatingStep = rs;
        bestStraightStep = ms;
        rs = 0; ms = 0;
        if(movingCurve(globalSteps, direction, ROTATING_CCW, zcyPose, 2, &rs, &ms))
        {
            strategy.push_back({rotateCcwOp, rs});
            if(ms > 0)
                strategy.push_back({bestMoveOp, ms});
            return strategy;
        }
        if(rs + ms > bestRotatingStep + bestStraightStep)
        {
            bestRotationOp = rotateCcwOp;
            bestRotatingStep = rs;
            bestStraightStep = ms;
        }
        strategy.push_back({bestRotationOp, bestRotatingStep});
        if(bestStraightStep > 0)
            strategy.push_back({bestMoveOp, bestStraightStep});
        return strategy;
    }

    ZcyScoringBot::DodgeStrategy ZcyScoringBot::dodgeToSide(uint64_t globalSteps, const Pose& cur,
                                          int witchSide, int angleGran)
    {
        DodgeStrategy strategy;
        Pose tryPos = cur;
        const auto& segment = *threat;
        util::Vec v1 = segment.direction;
        util::Vec vt = unit(tryPos.angle);
        bool pointingToSameSide = (witchSide == RIGHT_SIDE && v1.cross(vt) > 0) ||
                                  (witchSide == LEFT_SIDE && v1.cross(vt) < 0);
        bool stop = false;
        int direction;
        if(v1.cross(vt) != 0)
            direction = pointingToSameSide ? MOVING_FORWARD : MOVING_BACKWARD;
        else direction = v1 * vt >= 0 ? MOVING_FORWARD : MOVING_BACKWARD;
        int moveOp = (direction == MOVING_FORWARD) ?
                                               MOVING_FORWARD: MOVING_BACKWARD;
        uint64_t s;
        if(tryMovingStraight(globalSteps, direction, tryPos, &s))
        {
            strategy.push_back({moveOp, s});
            stop = true;
        }
        if(stop) return strategy;
        uint64_t step = globalSteps;
        int cnt = 0;
        for(int i = 0; i < 90 / TURN_STEP; i++)
        {
            step++; cnt++;
            tryPos.angle = tryPos.angle + TURN_STEP;
            if(!checkFeasible(step, tryPos)) break;
            if(cnt % angleGran) continue;
            util::Vec vn = unit(tryPos.angle);
            if(v1.cross(vn) * v1.cross(vt) > 0)
            {
                moveOp = pointingToSameSide ? MOVING_FORWARD:
                        MOVING_BACKWARD;
                direction = pointingToSameSide ? MOVING_FORWARD : MOVING_BACKWARD;
            }
            else if(v1.cross(vn) * v1.cross(vt) < 0)
            {
                moveOp = pointingToSameSide ? MOVING_BACKWARD:
                         MOVING_FORWARD;
                direction = pointingToSameSide ? MOVING_BACKWARD : MOVING_FORWARD;
            }
            else
            {
                if(v1.cross(vn) == 0)
                    continue;
                else
                {
                    direction = ((witchSide == RIGHT_SIDE && v1.cross(vn) > 0) ||
                            (witchSide == LEFT_SIDE && v1.cross(vn) < 0)) ? MOVING_FORWARD : MOVING_BACKWARD;
                    moveOp = (direction == MOVING_FORWARD) ?
                            MOVING_FORWARD: MOVING_BACKWARD;
                }
            }
            if(tryMovingStraight(step, direction, tryPos, &s))
            {
                strategy.push_back({ROTATING_CCW, step - globalSteps});
                strategy.push_back({moveOp, s});
                stop = true;
                break;
            }
        }
        if(stop) return strategy;
        step = globalSteps; cnt = 0;
        tryPos = cur;
        for(int i = 0; i < 90 / TURN_STEP; i++)
        {
            step++; cnt++;
            tryPos.angle = tryPos.angle - TURN_STEP;
            if(!checkFeasible(step, tryPos)) break;
            if(cnt % angleGran) continue;
            util::Vec vn = unit(tryPos.angle);
            if(v1.cross(vn) * v1.cross(vt) > 0)
            {
                moveOp = pointingToSameSide ? MOVING_FORWARD:
                         MOVING_BACKWARD;
                direction = pointingToSameSide ? MOVING_FORWARD : MOVING_BACKWARD;
            }
            else if(v1.cross(vn) * v1.cross(vt) < 0)
            {
                moveOp = pointingToSameSide ? MOVING_BACKWARD:
                         MOVING_FORWARD;
                direction = pointingToSameSide ? MOVING_BACKWARD : MOVING_FORWARD;
            }
            else
            {
                if(v1.cross(vn) == 0)
                    continue;
                else
                {
                    direction = ((witchSide == RIGHT_SIDE && v1.cross(vn) > 0) ||
                                 (witchSide == LEFT_SIDE && v1.cross(vn) < 0)) ? MOVING_FORWARD : MOVING_BACKWARD;
                    moveOp = (direction == MOVING_FORWARD) ?
                             MOVING_FORWARD: MOVING_BACKWARD;
                }
            }
            if(tryMovingStraight(step, direction, tryPos, &s))
            {
                strategy.push_back({ROTATING_CW, step - globalSteps});
                strategy.push_back({moveOp, s});
                stop = true;
                break;
            }
        }
        return strategy;
    }

    ZcyScoringBot::DodgeStrategy ZcyScoringBot::tryRotatingAndMoving(uint64_t globalSteps)
    {
        const auto& segment = *threat;
        util::Vec v1 = segment.direction;
        util::Vec v2 = zcyPose.pos - segment.start;
        DodgeStrategy strategy;
        if(v1.cross(v2) >= 0)
        {
            strategy = dodgeToSide(globalSteps, zcyPose, RIGHT_SIDE, 2);
            if(strategy.empty())
                strategy = dodgeToSide(globalSteps, zcyPose, LEFT_SIDE, 2);
        }
        else
        {
            strategy = dodgeToSide(globalSteps, zcyPose, LEFT_SIDE, 2);
            if(strategy.empty())
                strategy = dodgeToSide(globalSteps, zcyPose, RIGHT_SIDE, 2);
        }
        return strategy;
    }

}
