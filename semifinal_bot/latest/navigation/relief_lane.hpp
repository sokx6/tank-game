#pragma once

#include "../bot.hpp"

namespace zcy {

// Use position along the lane so an evasive move can skip a blocked
// bend. Yield immediately to an open shot, close contact or incoming fire.
inline Vec Bot::relief_lane(const Tank& tank, Vec drive, bool boost) const {
    // A shot visible to another car need not interrupt this turn.
    // Project the selected crossing for half a second before committing.
    const bool bridge = field_name == u8"云端·悬空平台";
    const bool gate = field_name == u8"拓竹·双闸货站";
    const bool priority =
        (tank.role == "assault" && (bridge || gate)) ||
        (tank.role == "heavy" && side && (gate || field_name == u8"珞喻·雨夜车站")) ||
        (tank.role == "scout" && !side && field_name == u8"东九·湖光");
    if (tick > 101 || tank.hp <= 32 || towers[1-side].locks != 3 ||
        incoming_mortar_targets(tank, 6) ||
        plan_tower_shot(tank.pos, tank.role == "heavy", true).impact) return drive;
    for (const Tank& enemy : enemies)
        if (distance(tank.pos, enemy.pos) < 1.8) return drive;
    const auto follow = [&](const auto& path, bool rotate) {
        const auto point = [&](Vec p) {
            if (!side) return p;
            return Vec{width - p.x, rotate ? height - p.y : p.y};
        };
        int at = -1;
        double best = 1.8;
        const int count = int(std::size(path));
        for (int j = 0; j < count; ++j) {
            const double gap = distance(tank.pos, point(path[j]));
            if (gap < best) { best = gap; at = j; }
        }
        if (at < 0) return drive;
        for (int j = std::min(at + (priority ? 5 : 3), count - 1); j > at; --j) {
            const Vec goal = point(path[j]);
            if (!clear_path(tank.pos, goal) || enemy_blocks_path(tank, goal)) continue;
            if (priority) {
                Vec cmd = (goal - tank.pos).unit();
                double yaw = tank.heading;
                Vec pos = tank.pos;
                for (int t = 0; t < 5; ++t) {
                    Vec next = drive_position(pos, drive_step(cmd, yaw, next_move_speed(tank, boost)));
                    for (const Shot& shot : shots) {
                        const Vec q = shot.pos + shot.dir * (1.2 * t);
                        if (segment_distance(q - pos, q + shot.dir * 1.2 - next) < .6) return drive;
                    }
                    for (const auto* group : {&allies, &enemies})
                        for (const Tank& other : *group)
                            if (other.id != tank.id && segment_distance(pos-other.pos-other.velocity*t,
                                next-other.pos-other.velocity*(t+1)) < .79) return drive;
                    pos = next;
                }
                return cmd;
            }
            return steer_flank(tank, goal, drive, boost);
        }
        return drive;
    };
    if (gate && tank.role == "assault") {
        constexpr Vec north[] = {{2.5,8.},{5.86,8.34},{8.7,8.93},{10.94,9.93},
            {13.23,10.53},{14.77,9.65},{15.49,8.34},{15.52,6.65},{15.47,4.42},
            {16.94,3.54},{19.5,3.56},{21.86,4.35},{25.58,4.5}};
        return follow(north, false);
    }
    if (field_name == u8"喻家山·梧桐道") {
        if (tank.role == "heavy") {
            constexpr Vec lane[] = {
                {2.50, 16.00}, {4.25, 16.18}, {5.86, 16.34}, {7.32, 16.48},
                {8.65, 16.63}, {9.87, 16.87}, {11.09, 17.14}, {12.34, 17.21},
                {13.59, 17.27}, {14.84, 17.33}, {16.08, 17.39}, {17.33, 17.45},
                {18.53, 17.29}, {19.60, 16.64}, {20.67, 16.00}, {21.50, 15.50},
                {21.99, 15.44}
            };
            return follow(lane, true);
        }
        if (tank.role == "scout" && side == 1) {
            constexpr Vec lane[] = {
                {3.50, 12.00}, {4.62, 13.16}, {6.08, 13.80}, {7.52, 14.13},
                {8.82, 14.43}, {10.04, 14.71}, {11.25, 14.98}, {12.47, 15.26},
                {13.45, 15.49}, {12.91, 14.71}, {12.64, 13.49}, {12.58, 12.24},
                {12.52, 10.99}, {13.23, 10.00}, {13.86, 8.98}, {13.99, 7.75},
                {14.36, 8.03}, {15.11, 7.90}, {15.99, 7.91}
            };
            return follow(lane, true);
        }
    }
    if (field_name == u8"东九·湖光") {
        if (tank.role == "assault" && side == 1) {
            constexpr Vec lane[] = {
                {2.50, 8.00}, {3.32, 9.16}, {3.58, 10.75}, {4.13, 12.12},
                {4.78, 13.26}, {5.71, 14.10}, {6.64, 14.93}, {7.57, 15.77},
                {8.32, 16.76}, {8.71, 17.95}, {9.08, 19.14}, {9.49, 20.27},
                {10.65, 20.43}, {11.89, 20.28}, {13.13, 20.14}, {14.38, 19.99},
                {15.62, 19.95}, {16.87, 19.92}, {18.12, 19.90}, {19.37, 19.95},
                {20.62, 20.04}, {21.86, 20.14}
            };
            return follow(lane, false);
        }
        if (tank.role == "heavy") {
            constexpr Vec lane[] = {
                {2.50, 16.00}, {4.23, 15.68}, {5.81, 15.38}, {7.26, 15.11},
                {8.57, 14.86}, {9.77, 14.53}, {10.92, 14.03}, {12.07, 13.54},
                {13.22, 13.05}, {14.43, 12.74}, {15.66, 12.57}, {16.91, 12.55},
                {18.14, 12.41}, {19.39, 12.41}, {20.44, 12.11}, {21.27, 11.61},
                {22.16, 12.40}, {22.90, 13.23}, {22.90, 14.02}, {23.59, 14.11},
                {23.99, 14.40}, {25.00, 15.14}
            };
            return follow(lane, false);
        }
        if (tank.role == "scout") {
            constexpr Vec lane[] = {
                {3.50, 12.00}, {4.65, 10.85}, {5.66, 9.60}, {6.55, 8.42},
                {7.35, 7.35}, {8.10, 6.35}, {8.97, 5.48}, {10.02, 4.80},
                {11.25, 4.57}, {11.99, 4.48}, {10.83, 4.55}, {10.46, 5.59},
                {10.48, 6.84}, {10.49, 8.09}, {11.29, 8.96}, {12.23, 9.78},
                {13.21, 10.54}, {13.52, 11.70}, {13.36, 12.17}, {13.15, 12.87},
                {13.35, 13.79}
            };
            return follow(lane, false);
        }
    }
    if (bridge && tank.role == "assault") {
        constexpr Vec crossing[] = {
            {2.50,8.0},{5.9,7.9},{8.7,7.8},{11.2,7.7},{13.64,7.38},
            {14.48,7.27},{15.36,8.36},{14.44,9.78},{13.36,11.38},
            {13.18,13.42},{13.54,15.46},{15.6,16.08},{17.5,16.55},{20.52,16.48}
        };
        return follow(crossing, false);
    }
    if (bridge) {
        if (tank.role == "heavy") {
            constexpr Vec lane[] = {
                {2.50, 16.00}, {4.25, 15.92}, {5.87, 15.85}, {7.34, 15.78},
                {8.68, 15.72}, {9.92, 15.66}, {11.17, 15.61}, {12.40, 15.65},
                {13.07, 16.65}, {13.91, 17.41}, {15.16, 17.42}, {16.41, 17.43},
                {17.63, 17.61}, {18.74, 18.17}, {19.97, 18.16}, {21.18, 17.84},
                {22.39, 17.53}
            };
            return follow(lane, false);
        }
    }
    if (field_name == u8"青年园·月下回廊") {
        if (tank.role == "assault" && side == 1) {
            constexpr Vec lane[] = {
                {2.50, 8.00}, {4.25, 8.12}, {5.86, 8.24}, {7.33, 8.35},
                {8.67, 8.44}, {9.79, 8.93}, {10.87, 9.57}, {11.94, 10.21},
                {13.02, 10.84}, {14.09, 11.48}, {15.13, 12.17}, {16.22, 12.78},
                {17.18, 13.54}, {17.93, 14.52}, {18.73, 15.11}, {19.25, 15.54},
                {20.50, 15.53}, {21.75, 15.53}, {23.00, 15.52}, {24.25, 15.52},
                {25.50, 15.51}, {26.75, 15.51}
            };
            return follow(lane, true);
        }
        if (tank.role == "heavy" && side == 0) {
            constexpr Vec lane[] = {
                {2.50, 16.00}, {4.25, 15.90}, {5.87, 15.81}, {7.34, 15.74},
                {8.67, 15.68}, {9.92, 15.62}, {11.17, 15.56}, {12.39, 15.71},
                {13.48, 16.32}, {14.72, 16.46}, {15.90, 16.81}, {17.06, 17.28},
                {18.22, 17.75}, {19.38, 18.23}, {20.54, 18.70}, {21.71, 19.13},
                {22.93, 19.38}, {24.18, 19.48}
            };
            return follow(lane, true);
        }
        if (tank.role == "scout" && side == 0) {
            constexpr Vec lane[] = {
                {3.50, 12.00}, {4.62, 13.16}, {6.06, 13.85}, {7.42, 14.42},
                {8.72, 14.71}, {9.52, 14.76}, {10.77, 14.67}, {12.02, 14.62},
                {13.09, 15.24}, {13.50, 15.50}, {12.84, 15.15}, {11.78, 14.56},
                {11.60, 13.35}, {11.56, 12.10}, {11.57, 11.00}, {12.01, 9.83},
                {12.49, 8.72}, {12.69, 10.24}, {13.54, 11.00}
            };
            return follow(lane, true);
        }
    }
    if (field_name == u8"光谷·屋顶花园") {
        if (tank.role == "assault" && side == 1) {
            constexpr Vec lane[] = {
                {2.50, 8.00}, {4.25, 7.90}, {5.87, 7.81}, {7.34, 7.73},
                {8.67, 7.66}, {9.92, 7.59}, {11.15, 7.38}, {12.38, 7.13},
                {13.60, 6.88}, {14.83, 6.64}, {16.07, 6.57}, {17.32, 6.55},
                {18.57, 6.53}, {19.82, 6.51}, {21.03, 6.83}, {22.24, 7.14},
                {23.41, 7.58}, {24.63, 7.76}, {25.84, 8.03}, {27.00, 8.49},
                {27.55, 9.54}, {27.89, 10.74}
            };
            return follow(lane, true);
        }
        if (tank.role == "scout") {
            constexpr Vec lane[] = {
                {3.50, 12.00}, {4.62, 13.16}, {5.99, 14.02}, {7.26, 14.77},
                {8.44, 15.36}, {9.69, 15.43}, {10.94, 15.46}, {12.19, 15.49},
                {12.31, 16.39}, {13.46, 16.83}, {14.66, 17.16}, {15.89, 17.39},
                {17.12, 17.57}, {18.36, 17.60}, {19.61, 17.56}, {20.86, 17.52},
                {21.61, 16.93}, {21.57, 15.69}, {21.53, 14.44}
            };
            return follow(lane, true);
        }
    }
    if (field_name == u8"珞喻·雨夜车站") {
        if (tank.role == "assault" && side == 1) {
            constexpr Vec lane[] = {
                {2.50, 8.00}, {4.25, 8.07}, {5.87, 8.14}, {7.34, 8.20},
                {8.68, 8.26}, {9.93, 8.31}, {11.17, 8.36}, {12.42, 8.46},
                {13.66, 8.58}, {14.82, 8.14}, {16.03, 8.42}, {17.25, 8.63},
                {18.50, 8.61}, {19.26, 8.53}, {19.26, 9.02}, {19.70, 9.61},
                {20.47, 9.69}
            };
            return follow(lane, true);
        }
        if (tank.role == "heavy" && side == 1) {
            constexpr Vec lane[] = {
                {2.50, 16.00}, {4.25, 16.10}, {5.87, 16.18}, {7.34, 16.25},
                {8.67, 16.32}, {9.92, 16.38}, {11.17, 16.42}, {12.41, 16.53},
                {13.52, 16.83}, {14.56, 16.15}, {15.41, 15.93}, {16.00, 15.33},
                {17.08, 14.94}, {18.26, 14.54}, {19.45, 14.16}, {20.55, 14.22},
                {21.41, 15.12}, {21.85, 16.26}, {22.37, 17.36}
            };
            return follow(lane, true);
        }
        if (tank.role == "scout" && side == 0) {
            constexpr Vec lane[] = {
                {3.50, 12.00}, {4.64, 13.15}, {6.08, 13.80}, {7.52, 14.10},
                {8.83, 14.36}, {10.08, 14.43}, {11.33, 14.46}, {12.57, 14.51},
                {13.81, 14.70}, {15.01, 15.00}, {16.23, 15.26}, {17.47, 15.37},
                {18.72, 15.42}, {19.96, 15.55}, {20.45, 16.48}, {20.03, 17.51},
                {18.99, 18.20}, {17.79, 18.48}, {16.58, 18.81}, {15.37, 19.12},
                {14.15, 19.37}, {12.90, 19.45}
            };
            return follow(lane, true);
        }
    }
    if (gate) {
        if (tank.role == "heavy" && side == 1) {
            constexpr Vec lane[] = {
                {2.50, 16.00}, {4.25, 15.89}, {5.87, 15.79}, {7.34, 15.70},
                {8.67, 15.61}, {9.86, 15.27}, {11.01, 14.79}, {12.21, 14.46},
                {13.44, 14.24}, {14.67, 14.01}, {15.90, 13.79}, {17.13, 13.57},
                {18.38, 13.53}, {19.60, 13.74}, {20.40, 14.55}, {21.38, 15.30},
                {22.18, 16.26}, {22.41, 17.47}, {22.47, 18.72}, {22.82, 19.60},
                {24.04, 19.56}, {24.50, 19.50}
            };
            return follow(lane, false);
        }
    }
    if (field_name == u8"喻园·折线草廊") {
        if (tank.role == "assault" && side == 0) {
            constexpr Vec lane[] = {
                {2.50, 8.00}, {4.25, 8.10}, {5.87, 8.19}, {7.34, 8.26},
                {8.67, 8.32}, {9.92, 8.38}, {11.17, 8.40}, {12.42, 8.42},
                {13.67, 8.44}, {14.82, 7.98}, {16.02, 8.06}, {17.21, 8.41},
                {18.18, 8.62}, {19.43, 8.63}, {18.92, 8.61}, {20.12, 8.94},
                {21.30, 9.37}, {21.77, 9.51}, {20.56, 9.22}, {19.34, 8.93}
            };
            return follow(lane, true);
        }
    }
    return drive;
}

}  // namespace zcy
