//
// Created by zr on 23-2-24.
//

#ifndef TANK_TROUBLE_A_STAR_H
#define TANK_TROUBLE_A_STAR_H
#include <functional>
#include <utility>
#include <unordered_map>
#include <unordered_set>
#include <queue>
#include <vector>
#include <memory>

namespace TankTrouble
{
    const static int HORIZON_VERTICAL_COST = 10;
    const static int DIAGONAL_COST = 14;

    class ZcyPathPlanner
    {
    public:
        typedef std::deque<std::pair<int, int>> ZcyPathPlannerResult;
        ZcyPathPlanner() = default;
        void init(std::vector<std::vector<int>> grid) { map = std::move(grid); }
        ZcyPathPlannerResult findRoute(int sx, int sy, int ex, int ey);

    private:
        struct ZcyPathPlannerNode
        {
            int x, y;
            int id, parentId;
            int G, H, F;
            ZcyPathPlannerNode(int _x, int _y, int gridId):
                x(_x), y(_y), id(gridId),
                parentId(-1), G(0), H(0), F(0){}
        };
        int getGridId(int x, int y) const;

        int getRoute(int sx, int sy, int ex, int ey);
        void addToOpenList(std::unique_ptr<ZcyPathPlannerNode>&& node);
        std::vector<ZcyPathPlannerNode> getReachable(int x, int y);
        static int calcG(ZcyPathPlannerNode* parent, ZcyPathPlannerNode* cur);
        static int calcH(ZcyPathPlannerNode* cur, int ex, int ey);

        std::vector<std::vector<int>> map;

        typedef std::pair<int, int> Entry;
        typedef std::priority_queue<Entry, std::vector<Entry>, std::greater<>> EntryList;
        EntryList entryList;
        std::unordered_set<int> openSet;
        std::unordered_set<int> closedSet;
        std::unordered_map<int, std::unique_ptr<ZcyPathPlannerNode>> nodes;
    };
}

#endif //TANK_TROUBLE_A_STAR_H
