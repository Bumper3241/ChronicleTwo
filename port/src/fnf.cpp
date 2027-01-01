#include "fnf.hpp"

#include <algorithm>
#include <chrono>
#include <deque>

#include "event_func.hpp"
#include "mglib.hpp"
#include "options/rows.hpp"
#include "platform/clock.hpp"
#include "platform/datapacks.hpp"
#include "platform/input.hpp"
#include "present.hpp"

namespace dc2::fnf {
namespace {

constexpr gfx::InterpKey kSpriteKey = 0x464E464E4F544500; // "FNFNOTE", then the sprite's number.
constexpr std::size_t    kPressLimit = 64;

/**
 * Smoothing of one event sprite.
 */
struct SpriteGlide {
    bool          on = false;
    std::uint64_t generation = 0; /**< Renewed by each Glide, so a reused sprite does not slide from its last place. */
};

bool                                       listening = false;
std::array<bool, kFnfLanes>                held{};
std::deque<Press>                          presses;
std::array<SpriteGlide, EVENT_SPRITE2_NUM> glides{};
std::uint64_t                              next_generation = 0;

double Milliseconds(std::chrono::steady_clock::time_point time) {
    return std::chrono::duration<double, std::milli>(time.time_since_epoch()).count();
}

// An unbounded clock has no real time, so a headless run counts ticks.
double Now() {
    return ClockUnbounded() ? static_cast<double>(ClockTickCount()) * 1000.0 / ClockTickRate()
                            : Milliseconds(std::chrono::steady_clock::now());
}

bool ReadLane(std::size_t lane) {
    const Config &config = ConfigGet();
    return std::ranges::any_of(config.fnf_keys[lane], [](const std::string &key) { return InputBindSourceHeld(key); }) ||
           std::ranges::any_of(config.fnf_buttons[lane], [](const std::string &button) { return InputBindSourceHeld("Gamepad:" + button); });
}

} // namespace

bool Installed() { return datapacks::Resolve("scripts/lib/fnf.luau").has_value(); }

void Begin() {
    Finish();
    // A key already down when the song starts is not a press.
    for (std::size_t lane = 0; lane < held.size(); ++lane) {
        held[lane] = ReadLane(lane);
    }
    listening = true;
}

void Finish() {
    listening = false;
    presses.clear();
    held.fill(false);
    for (SpriteGlide &glide : glides) {
        glide.on = false;
    }
}

bool Listening() { return listening; }

void Sample() {
    if (!listening) {
        return;
    }
    const double now = Now();
    for (std::size_t lane = 0; lane < held.size(); ++lane) {
        const bool down = ReadLane(lane);
        if (down && !held[lane] && presses.size() < kPressLimit) {
            presses.push_back({.lane = static_cast<int>(lane), .time = now});
        }
        held[lane] = down;
    }
}

double TickTime() {
    return ClockUnbounded() ? Now() : Now() - ClockTickFraction() * 1000.0 / ClockTickRate();
}

double GlideAhead() {
    const double frame = std::max(mgFrameRate, 1) * 1000.0 / ClockTickRate();
    // Display frames slide a sprite from its last place to its new one over the tick, so its place is where it is at the
    // tick's end. Without them it stays put for the tick, and the middle is the closest.
    return PresentGetSettings().interpolation ? frame : frame / 2;
}

std::optional<Press> TakePress() {
    if (presses.empty()) {
        return std::nullopt;
    }
    const Press press = presses.front();
    presses.pop_front();
    return press;
}

bool LaneHeld(int lane) { return lane >= 0 && lane < kFnfLanes && held[static_cast<std::size_t>(lane)]; }

void Glide(int sprite, bool on) {
    if (sprite >= 0 && sprite < EVENT_SPRITE2_NUM) {
        glides[static_cast<std::size_t>(sprite)] = {.on = on, .generation = ++next_generation};
    }
}

gfx::Interp2D SpriteMotion(int sprite) {
    const SpriteGlide &glide = glides[static_cast<std::size_t>(sprite)];
    if (!listening || !glide.on) {
        return {};
    }
    return {.key = kSpriteKey + static_cast<gfx::InterpKey>(sprite), .generation = glide.generation};
}

std::string PromptName(std::string_view action) {
    // The keyboard's own confirm and cancel keys are usually mouse buttons, so its prompts name Start and Select.
    const bool        keyboard = InputActiveGlyphFamily() == InputGlyphFamily::Keyboard;
    const std::string button = action == "back" ? (keyboard ? "select" : "circle") : (keyboard ? "start" : "cross");
    std::string       name = keyboard ? InputBindingLabel(button) : options::ButtonName(button, ConfigGet());
    name = name.substr(0, name.find(", "));
    return name == "Return" ? "Enter" : name;
}

} // namespace dc2::fnf
