#pragma once
#include "Vec.h"
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <vector>

namespace TankTrouble {
struct MotionForest {
    struct Node { std::int32_t feature, left, right; float threshold; };
    std::vector<Node> nodes;
    std::vector<std::array<float, 8>> leaves;
    std::vector<std::int32_t> roots;

    explicit MotionForest(const char* filename) {
        static_assert(sizeof(Node) == 16 && sizeof(float) == 4);
        std::ifstream file(std::filesystem::path(__FILE__).parent_path() / filename, std::ios::binary);
        if (!file.is_open()) file.open(filename, std::ios::binary);
        std::array<char, 4> magic{};
        std::array<std::uint32_t, 3> counts{};
        file.read(magic.data(), magic.size());
        file.read(reinterpret_cast<char*>(counts.data()), sizeof(counts));
        if (!file || magic != std::array<char, 4>{'Z','M','F','1'} || counts[0] != 24)
            throw std::runtime_error(filename);
        roots.resize(counts[0]);
        nodes.resize(counts[1]);
        leaves.resize(counts[2]);
        auto read = [&](auto& records) {
            file.read(reinterpret_cast<char*>(records.data()), records.size() * sizeof(records[0]));
        };
        read(roots);
        read(nodes);
        read(leaves);
        if (!file) throw std::runtime_error(filename);
    }

    template <class T>
    std::array<double, 8> predict(const std::array<T, 21>& features) const {
        std::array<double, 8> offsets{};
        for (int root : roots) {
            int i = root;
            while (nodes[i].feature >= 0) {
                const auto& node = nodes[i];
                i = features[node.feature] <= node.threshold ? node.left : node.right;
            }
            const auto& leaf = leaves[nodes[i].left];
            for (size_t j = 0; j < offsets.size(); ++j) offsets[j] += leaf[j];
        }
        for (double& value : offsets) value /= roots.size();
        return offsets;
    }
};

inline const MotionForest& ladderForest() {
    static const MotionForest forest("MotionForecast.weights");
    return forest;
}

inline const MotionForest& scoringForest() {
    static const MotionForest forest("ScoringMotionForecast.weights");
    return forest;
}
}
