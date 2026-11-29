#pragma once
#include "Vec.h"
#include "AStar.h"
#include <array>
#include <cstdint>
#include <utility>
#include <vector>

namespace TankTrouble {
using util::Vec;
using Grid = std::vector<std::vector<int>>;
struct Pose { Vec pos; double angle; }; // Smith uses counterclockwise angles in screen coordinates.
struct Action { double forward = 0, turn = 0; bool fire = false; };
struct Shell { Vec pos, direction; double remaining; };
struct Observation {
    Pose self;
    Vec enemy, zone;
    bool enemyAlive;
    double reload, zoneRadius;
    std::vector<Shell> incoming;
    int frame;
    std::vector<Shell> outgoing;
    double enemyHp, enemyHeading, selfHp; // Heading uses the same convention as self.angle.
};

class AgentSmith {
public:
    explicit AgentSmith(Grid terrain);
    Action decide(const Observation& obs);

private:
    static constexpr int TURN_STEP = 18;
    enum { MOVING_FORWARD=1, MOVING_BACKWARD=2, ROTATING_CW=4, ROTATING_CCW=8 };
    enum { LEFT_SIDE, RIGHT_SIDE };
    struct Command { int motion; uint64_t frames; };
    using DodgeStrategy = std::vector<Command>;
    struct Path {
        Vec start, direction;
        std::vector<Vec> samples; // six engine substeps per observation frame
    };
    Grid grid;
    AStar search;
    Pose smithPos{Vec(), 0};
    Vec enemyPos;
    Vec openingLane;
    int openingUntil = -1;
    int previousFrame = -1;
    int loadedSince = -1;
    int missScore = 0;
    int unansweredShots = 0;
    int hitDeadline = -1;
    double previousEnemyHp = 0;
    double meanLateralSpeed = 0;
    int enemyShotFrame = -100, selfShotFrame = -100;
    double previousEnemyHeading = 0, enemyTurn = 0;
    std::array<Vec, 4> forecast;
    double rangedLead(const Observation& obs, Vec velocity, Vec drift, double prior) const;
    void predictMotion(const Observation& obs, Vec velocity);
    Vec ownVelocity, recentEnemyMotion;
    std::array<unsigned char,16> openingMoves{};
    int rangedContact = -1, lastRangedHit = -100, slowApproachFrames = 0, lateralRuns = 0;
    int lastDamageFrame = -1, lastClearLine = -1;
    bool repairingInCover = false;
    bool plannedSkirmish = false;
    bool observedLead = false;
    int contactReadyStart = -1;
    bool crossingBeforeEnemyShot(const Observation& obs) const;
    int followFrame=-1;
    Pose followFrom{Vec(),0.0};
    Vec followEnemy;
    Action followAction;
    Action skirmish(const Observation& obs, Vec velocity);
    int refugeFrame = -100;
    Vec refuge, refugeEnemy;
    Action planAction(const Observation& obs);
    Action chooseAction(const Observation& obs, Vec motion);
    Action refineShot(const Observation& obs, Vec motion, Action planned) const;
    Action pressDuringReload(const Observation& obs, Vec motion, Action planned) const;
    Action prepareSideStep(const Observation& obs, Vec motion, Action planned) const;
    Action useLateCover(const Observation& obs, Action planned);
    int lateCoverFrame = -100;
    bool hasLateCover = false;
    Vec lateCover, lateCoverEnemy;
    bool findRepairCover(const Observation& obs, Vec& destination);
    Action driveTo(Vec waypoint) const;
    int cornerArrival = -1, lastCornerMiss = -100, consecutiveCornerMisses = 0;
    Vec cornerOrigin, cornerDodge;
    double cornerTargetHp = 0;
    void observeCornerShot(const Observation& obs, int span);
    bool cornerShot(const Observation& obs, Action& action) const;
    Action guardShot(const Observation& obs, Vec velocity, Action planned) const;
    Action closeShot(const Observation& obs, Action movement, Vec velocity) const;
    Action rangedDuel(const Observation& obs, Vec velocity, double preferred) const;
    double previousSelfHp = 100;
    int lastCloseHit = -100;
    int lastHitWhileReloading = -100;
    int hitsWhileReloading = 0;
    Vec vantage;
    Vec vantageEnemy;
    int vantageFrame = -100;
    bool vantageForFlank = false;
    int shelterFrame = -100;
    Vec shelter = Vec(), shelterEnemy = Vec();
    Vec zoneGoal;
    bool headingForZone = false;
    Vec safeZoneGoal(const Observation& obs);
    Vec findShelter(const Observation& obs);
    bool edgeAim(const Vec& origin, const Vec& tank, Vec& aimPoint) const;
    Vec firingPosition(const Observation& obs, double preferred, bool flank = false);
    std::array<Vec, 3> enemyHistory;
    std::array<int, 3> historyFrames{-1, -1, -1};
    int stationaryFrames = 0;
    int orbitSign = 1;
    struct MotionSample {
        int frame = -1;
        double range, lateralSpeed, drift, radial, headingSide, headingForward, mirror;
        Vec position{}, side{};
        bool fired = false;
        double aimOffset = 0;
    };
    std::array<MotionSample, 320> motionSamples{};
    double recallLead(const MotionSample& now, int ticks, double prior) const;
    struct AimTrial {
        int arrival;
        Vec start, sideways;
        double projectedTravel;
        size_t speedBand;
    };
    AimTrial lastShot{-1, Vec(), Vec(), 0, 0};
    static constexpr std::array<double, 7> leadFactors{0.85, 0, 0.35, 1.05, -0.5, -0.9, 0.6};
    std::array<std::array<double, leadFactors.size()>, 2> aimScoresBySpeed{};
    std::vector<Path> paths;
    const Path* threat = nullptr;
    static Vec unit(double angle);
    bool wall(int x, int y) const;
    bool free(const Vec& position, const Vec& other) const;
    bool free(const Vec& position) const { return free(position, enemyPos); }
    Action evadeBeforeShot(const Observation& obs, const Vec& direction, const Vec& sideways, Action planned) const;
    double dodgeAim(const Observation& obs, const Vec& motion, const Vec& side, double lead, int ticks) const;
    Pose advance(const Pose& pose, int motion) const;
    Pose advance(const Pose& pose, double speed, double turn) const;
    Action evadeIncoming(const Observation& obs, Action planned, int ticks = 5, Action* following = nullptr) const;
    Action clearIncomingLine(const Observation& obs, Action planned, Vec velocity);
    int escapeFrame = -1;
    Pose escapeFrom{Vec(),0};
    Action escapeNext;
    Action dodgeReload(const Observation& obs, Action planned, int reload, int enemyReady) const;
    Action fightClose(const Observation& obs, Vec velocity, Action approachAction) const;
    Path trace(const Shell& shell, int frames) const;
    bool onPath(const Path& path, const Vec& position) const;
    bool checkFeasible(uint64_t step, const Pose& pose, double extraMargin = 0.0) const;
    bool tryMovingStraight(uint64_t step, int direction, const Pose& pose, uint64_t* steps);
    bool movingCurve(uint64_t step, int direction, int rotation, const Pose& pose, int granularity,
                     uint64_t* rotationSteps, uint64_t* straightSteps);
    DodgeStrategy tryRotatingWithMoving(uint64_t step);
    DodgeStrategy dodgeToSide(uint64_t step, const Pose& pose, int side, int granularity);
    DodgeStrategy tryRotatingAndMoving(uint64_t step);
    Action approach(const Vec& goal);
};
}
