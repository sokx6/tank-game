#pragma once
#include "Vec.h"
#include "ZcyPathPlanner.h"
#include <array>
#include <cstdint>
#include <utility>
#include <vector>

namespace TankTrouble {
using util::Vec;
using Grid = std::vector<std::vector<int>>;
struct Pose { Vec pos; double angle; }; // Zcy bot uses counterclockwise angles in screen coordinates.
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

enum class MatchType { Unspecified, Practice, Ladder };

class ZcyBot {
public:
    explicit ZcyBot(Grid terrain, MatchType matchType);
    Action decide(const Observation& obs);

private:
    static constexpr int TURN_STEP = 18;
    enum { MOVING_FORWARD=1, MOVING_BACKWARD=2, ROTATING_CW=4, ROTATING_CCW=8 };
    enum { LEFT_SIDE, RIGHT_SIDE };
    struct Command { int motion; uint64_t frames; };
    using DodgeStrategy = std::vector<Command>;
    struct Path {
        Vec start, direction;
        std::vector<Vec> samples; // Positions used by movement forecasts within each tick.
        double length = -1.0;
    };
    Grid grid;
    const MatchType matchType;
    ZcyPathPlanner search;
    Pose zcyPose{Vec(), 0};
    Vec enemyPos;
    bool madeContact = false;
    int previousFrame = -1;
    int loadedSince = -1;
    int missScore = 0;
    int hitDeadline = -1;
    double previousEnemyHp = 0;
    double meanLateralSpeed = 0;
    int enemyShotFrame = -100, selfShotFrame = -100;
    double previousEnemyHeading = 0, enemyTurn = 0;
    std::array<Vec, 4> forecast;
    std::array<Vec, 4> shotForecast;
    struct ForecastHistory {
        int frame = -1;
        double range = 0.0;
        bool valid = false;
        std::array<Vec, 4> baseline;
        std::array<Vec, 4> ladder;
    };
    std::array<ForecastHistory, 4> forecastHistory;
    std::array<double, 4> baselineForecastErrors{};
    std::array<double, 4> ladderForecastErrors{};
    std::array<int, 4> forecastComparisonCounts{};
    std::array<double, 21> motionFeatures(Pose self, Pose target, Vec selfMotion, Vec targetMotion,
        double targetTurn, int sinceOwnShot, int sinceTheirShot, const Shell* outgoing, size_t count) const;
    std::array<Vec, 4> reactionForecast(Pose self, Pose target, Vec selfMotion, Vec targetMotion,
        double targetTurn, int sinceTheirShot, const Shell& visibleShell) const;
    Path observedShot;
    int observedRelease = -1, observedThrough = -1, observedFlight = 0, evadedShots = 0, contestedShots = 0;
    void observeMidRangeEscape(const Observation& obs);
    Action attackAfterEscape(const Observation& obs, Action move);
    Action aimReloadReply(const Observation& obs, Action move) const;
    Action shortenShotFlight(const Observation& obs, Action move) const;
    int replyOnFrame = -1;
    double rangedLead(const Observation& obs, Vec velocity, Vec drift, double prior) const;
    void predictMotion(const Observation& obs, Vec velocity);
    Vec ownVelocity, recentEnemyMotion;
    std::array<unsigned char,16> openingMoves{};
    int rangedContact = -1, lastRangedHit = -100, slowApproachFrames = 0, lateralRuns = 0;
    int lastDamageFrame = -1, lastClearLine = -1;
    int firstDamageDealtFrame = -1, firstDamageTakenFrame = -1;
    int centerShots = 0;
    bool separateShots(const Observation& obs, Vec velocity, Action& action) const;
    int shotsSinceHit = 0, pursueUntil = -1;
    Action closeOnEvader(const Observation& obs, Vec velocity, Action planned) const;
    bool plannedSkirmish = false;
    bool observedLead = false;
    int contactReadyStart = -1;
    bool crossingBeforeEnemyShot(const Observation& obs) const;
    int followFrame=-1;
    Pose followFrom{Vec(),0.0};
    Vec followEnemy;
    Action followAction;
    Action skirmish(const Observation& obs, Vec velocity);
    Action selectAction(const Observation& obs);
    struct DuelFrame {
        int tick=-1, enemyAge=0, ourReload=0;
        double gap=0, enemyAngle=0, ourAngle=0, drive=0, steeringTarget=0;
        bool shot=false;
    };
    std::array<DuelFrame,192> duelFrames{};
    Action readDuelPattern(const Observation& obs, Action original);
    int closingFrames = 0, interceptUntil = -1, lastContactDelay = -100;
    int pressureStart = -100;
    Action interceptApproach(const Observation& obs, Action move);
    Action useReloadAdvantage(const Observation& obs, Action move) const;
    bool losesContactExchange(const Observation& obs, double range) const;
    Action evadePredictedRelease(const Observation& obs, Action move, bool contact = false) const;
    Action planOpeningExchange(const Observation& obs, Action move) const;
    Action contestFirstContact(const Observation& obs, Action baseline, bool close = false) const;
    int learnedReleaseTick(const Observation& obs, double range) const;
    Action dodgeOnRelease(const Observation& obs, Action baseline, int predictedRelease = 0) const;
    Action takeContactShot(const Observation& obs, Action move);
    Action finishContactShot(const Observation& obs, Action move) const;
    Action protectLastReload(const Observation& obs, Action shot);
    Action tradeWithLead(const Observation& obs, Action move) const;
    int tradeExitEnd = -1;
    double tradeExitDrive = 0.0, tradeExitBias = 0.0;
    Action chooseTwoTickShot(const Observation& obs, Action move) const;
    double immediateReturnFire(const Observation& obs, Pose self) const;
    Action aimWithMovement(const Observation& obs, Action move) const;
    std::array<Vec, 7> nextDrivePositions(Pose target, Vec other) const;
    void observeShellEscape(const Observation& obs);
    Path escapeSamplePath;
    int escapeSampleFrame = -1, seenSecondTickHits = 0, missedSecondTickShots = 0;
    double escapeSampleChance = 0.0, expectedSecondTickHits = 0.0;
    Action alignForNextShot(const Observation& obs, Action move, bool seekContact = false) const;
    int openingShotDeadline = -1;
    Action prepareCloseShot(const Observation& obs, Action move);
    Action aimOpeningShot(const Observation& obs, Action move) const;
    Action escapeVisibleShells(const Observation& obs, Action move) const;
    Action enterShotRange(const Observation& obs, Action move);
    double lateralRoom(Vec position, Vec opponent, Vec zone, double radius) const;
    double reachableLateralRoom(Pose start, Vec opponent, Vec zone, double radius) const;
    Action findFiringLane(const Observation& obs, Action move) const;
    struct ShellReaction {
        double time, offset, facing, throttle, steer, mirror;
        bool forwardOpen, backwardOpen;
        int enemyReady = 0;
        double nextDrive=0.0, nextTurn=0.0;
    };
    std::array<ShellReaction,96> reactions{};
    ShellReaction pendingReaction{};
    int reactionCount=0, reactionFrame=-1;
    Vec previousTarget;
    ShellReaction describeShell(Pose opponent, Vec source, Vec ray, double drive, double turn) const;
    Action anticipateReaction(const Observation& obs, Action move);
    struct ShotExample {
        int frame=-1;
        Vec origin{}, ray{};
        double range, lateral, radial, heading, offset, reload, room, wall;
        bool hit=false;
    };
    std::array<ShotExample,36> enemyExamples{};
    Pose lastTargetPose{Vec(),0};
    Vec lastTargetVelocity;
    int lastAimFrame=-1, exampleIndex=0;
    double lastTargetReload=0.0, lastTargetHealth=100.0;
    Action useObservedAim(const Observation& obs, Action move);
    Action aimAtReversal(const Observation& obs, Action move) const;
    Action aimAtCloseReversal(const Observation& obs, Action move) const;
    Action aimFromShotHistory(const Observation& obs, Action move, bool bothLoaded = false);
    int loadedApproachFrame = -100;
    int closeRelease = -100, missedTurnFrames = 0, closeDuelUntil = -1;
    int regularCloseShots = 0;
    Action faceDuringReload(const Observation& obs, Action move) const;
    Action crossBetweenShots(const Observation& obs, Action move) const;
    Action planAction(const Observation& obs);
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
    Vec vantage;
    Vec vantageEnemy;
    int vantageFrame = -100;
    bool vantageForFlank = false;
    Vec zoneGoal;
    bool headingForZone = false;
    Vec safeZoneGoal(const Observation& obs);
    bool edgeAim(const Vec& origin, const Vec& tank, Vec& aimPoint) const;
    bool clearShot(const Vec& origin, const Vec& direction, const Vec& tank, int ticks, double radius) const;
    bool safeEdgeAim(const Vec& origin, const Vec& tank, Vec& aimPoint) const;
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
        Pose beforeFiring{Vec(), 0.0};
        double firingDrive = 0.0;
        double enemyDrive = 0.0;
        double enemySteer = 0.0;
        int enemyReady = 0;
        int ourReload = -1;
        int lateralRun = 0;
        double ourBearingError = 0.0;
        bool clearWithoutOurShell = false;
    };
    std::array<MotionSample, 320> motionSamples{};
    double recallLead(const MotionSample& now, int ticks, double prior, bool shotsOnly = false) const;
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
    Pose advance(const Pose& pose, double speed, double turn, const Vec& other) const;
    Pose advanceOnMap(const Pose& pose, double speed, double turn) const;
    std::pair<Pose, Pose> advanceBoth(Pose first, Action firstMove, Pose second, Action secondMove) const;
    Action evadeIncoming(const Observation& obs, Action planned, int ticks = 5, Action* following = nullptr) const;
    Action clearIncomingLine(const Observation& obs, Action planned, Vec velocity);
    int escapeFrame = -1;
    Pose escapeFrom{Vec(),0};
    Action escapeNext;
    Action dodgeReload(const Observation& obs, Action planned, int reload, int enemyReady) const;
    Action fightClose(const Observation& obs, Vec velocity, Action approachAction) const;
    double wallContact(Vec from, Vec ray, double limit) const;
    Path rayPath(const Shell& shell, int frames, bool fromMuzzle = true) const;
    Path trace(const Shell& shell, int frames, bool fromMuzzle = true) const;
    double frameClearance(const Path& path, int tick, const Vec& position) const;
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
