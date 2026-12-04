#pragma once
#include "Vec.h"
#include <array>
#include <cmath>
#include <cstdlib>
#include <vector>

namespace TankTrouble::practiceModel {
#include "PracticeMotion.h"
}
namespace TankTrouble::ladderModel {
#include "MotionForecast.h"
}

namespace TankTrouble {
struct MotionForest {
    struct Node { int feature, left, right; float threshold; };
    std::vector<Node> nodes;
    std::vector<std::array<float, 8>> leaves;
    const int* roots;
    int treeCount;

    template <size_t Trees>
    MotionForest(int nodeCount, int leafCount, const char* nodeText, const char* leafText,
                 const int (&rootIndices)[Trees])
        : nodes(nodeCount), leaves(leafCount), roots(rootIndices), treeCount(Trees) {
        char* end = nullptr;
        auto integer = [&]() {
            const int value = static_cast<int>(std::strtol(nodeText, &end, 10));
            nodeText = end;
            return value;
        };
        auto number = [&](const char*& text) {
            const float value = std::strtof(text, &end);
            text = end;
            return value;
        };
        for (auto& node : nodes) node = {integer(), integer(), integer(), number(nodeText)};
        for (auto& leaf : leaves)
            for (float& displacement : leaf) displacement = number(leafText);
    }

    template <class T>
    std::array<double, 8> predict(const std::array<T, 21>& features) const {
        std::array<double, 8> offsets{};
        for (int tree = 0; tree < treeCount; ++tree) {
            int i = roots[tree];
            while (nodes[i].feature >= 0) {
                const auto& node = nodes[i];
                i = features[node.feature] <= node.threshold ? node.left : node.right;
            }
            const auto& leaf = leaves[nodes[i].left];
            for (size_t j = 0; j < offsets.size(); ++j) offsets[j] += leaf[j];
        }
        for (double& value : offsets) value /= treeCount;
        return offsets;
    }
};

inline const MotionForest& practiceForest() {
    using namespace practiceModel;
    static const MotionForest forest(motionNodeCount, motionLeafCount, motionNodeText, motionLeafText, forecastRoots);
    return forest;
}

inline const MotionForest& ladderForest() {
    using namespace ladderModel;
    static const MotionForest forest(motionNodeCount, motionLeafCount, motionNodeText, motionLeafText, forecastRoots);
    return forest;
}
}
