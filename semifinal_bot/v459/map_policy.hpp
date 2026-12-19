#pragma once

#include <string_view>

namespace zcy {

// Decisions depend only on the official map. No team or match identifiers.
enum class MapPolicy { Direct, Screen, Bypass };

inline MapPolicy map_policy(std::string_view name) {
    if (name == u8"拓竹·打印工坊") return MapPolicy::Bypass;
    if (name == u8"东九·湖光" || name == u8"光谷·屋顶花园") return MapPolicy::Direct;
    if (name == u8"云端·悬空平台" ||
        name == u8"青年园·月下回廊" || name == u8"珞喻·雨夜车站") return MapPolicy::Bypass;
    if (name == u8"喻家山·梧桐道") return MapPolicy::Bypass;
    return MapPolicy::Screen;
}

}  // namespace zcy
