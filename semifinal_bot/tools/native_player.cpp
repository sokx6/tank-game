// Local benchmarking adapter. Strategy sources and decisions remain unchanged.
#include <exception>
#include <string>

#define main zcy_original_cli_main
#include ZCY_STRATEGY_ENTRY
#undef main

#ifdef _WIN32
#define ZCY_EXPORT extern "C" __declspec(dllexport)
#else
#define ZCY_EXPORT extern "C" __attribute__((visibility("default")))
#endif

namespace {
struct LocalPlayer {
    zcy::Bot bot;
    std::string output;
    std::string error;
};
}

ZCY_EXPORT void* zcy_create() noexcept {
    try { return new LocalPlayer; }
    catch (...) { return nullptr; }
}

ZCY_EXPORT void zcy_destroy(void* handle) noexcept {
    delete static_cast<LocalPlayer*>(handle);
}

ZCY_EXPORT const char* zcy_decide(void* handle, const char* input) noexcept {
    auto& player = *static_cast<LocalPlayer*>(handle);
    try {
        zcy::Json message;
        player.error = picojson::parse(message, input);
        if (!player.error.empty()) return nullptr;
        player.output = player.bot.decide(message).serialize();
        return player.output.c_str();
    } catch (const std::exception& exception) {
        player.error = exception.what();
    } catch (...) {
        player.error = "Unknown native strategy exception";
    }
    return nullptr;
}

ZCY_EXPORT const char* zcy_error(void* handle) noexcept {
    return static_cast<LocalPlayer*>(handle)->error.c_str();
}
