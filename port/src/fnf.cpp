#include "fnf.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <deque>
#include <utility>

#include "character.hpp"
#include "event.hpp"
#include "event_func.hpp"
#include "fnf_editor.hpp"
#include "fnf_screen.hpp"
#include "fnf_video.hpp"
#include "mglib.hpp"
#include "options/rows.hpp"
#include "platform/audio.hpp"
#include "platform/clock.hpp"
#include "platform/datapacks.hpp"
#include "platform/input.hpp"
#include "present.hpp"
#include "scenesnd.hpp"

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
std::array<bool, kFnfInputs>               held{};
std::deque<Press>                          presses;
std::array<SpriteGlide, EVENT_SPRITE2_NUM> glides{};
bool                                       reset_pressed = false;
bool                                       blackout = false;
float                                      hud_opacity = 1.0f;
std::uint64_t                              next_generation = 0;
std::array<bool, EVENT_SPRITE2_NUM>        sharp{};
std::optional<double>                      paused_at;         // RealTime of the pause under way.
double                                     time_paused = 0.0; // Milliseconds this song has spent paused.

double Milliseconds(std::chrono::steady_clock::time_point time) {
    return std::chrono::duration<double, std::milli>(time.time_since_epoch()).count();
}

// An unbounded clock has no real time, so a headless run counts ticks.
double RealTime() {
    return ClockUnbounded() ? static_cast<double>(ClockTickCount()) * 1000.0 / ClockTickRate()
                            : Milliseconds(std::chrono::steady_clock::now());
}

// The song clock stands still while the game is paused.
double Now() { return paused_at.value_or(RealTime()) - time_paused; }

// The first key of a game action, passing over mouse buttons, or nothing.
std::string KeyName(std::string_view action) {
    std::string names = InputBindingLabel(action);
    while (!names.empty()) {
        const std::size_t end = names.find(", ");
        std::string       name = names.substr(0, end);
        if (!name.starts_with("Mouse")) {
            return name == "Return" ? "Enter" : name;
        }
        names = end == std::string::npos ? "" : names.substr(end + 2);
    }
    return {};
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
    Pause(false);
    time_paused = 0.0;
    listening = false;
    presses.clear();
    reset_pressed = false;
    held.fill(false);
    for (SpriteGlide &glide : glides) {
        glide.on = false;
    }
}

void Reset() {
    Finish();
    Blackout(false);
    SetHudOpacity(1.0f);
    screen::Reset();
    film::Reset();
    editor::Reset();
    sharp.fill(false);
}

void Pause(bool on) {
    if (on == paused_at.has_value() || (on && !listening)) {
        return;
    }
    AudioOutputPause(on);
    if (on) {
        paused_at = RealTime();
        return;
    }
    time_paused += RealTime() - *paused_at;
    paused_at.reset();
    // Keys pressed on the pause screen are not notes.
    for (std::size_t lane = 0; lane < held.size(); ++lane) {
        held[lane] = ReadLane(lane);
    }
}

bool Listening() { return listening; }

void Sample() {
    if (!listening || paused_at) {
        return;
    }
    const double now = Now();
    for (std::size_t lane = 0; lane < held.size(); ++lane) {
        const bool down = ReadLane(lane);
        if (down && !held[lane]) {
            if (lane == kFnfReset) {
                reset_pressed = ConfigGet().fnf_reset;
            } else if (presses.size() < kPressLimit) {
                presses.push_back({.lane = static_cast<int>(lane), .time = now});
            }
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
    // tick's end, and a little later as they show ticks late. Without them it stays put for the tick, and the middle is
    // the closest.
    return PresentGetSettings().interpolation ? frame * (1.0 + PresentSteadyLag()) : frame / 2;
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

bool TakeReset() { return std::exchange(reset_pressed, false); }

void Blackout(bool on) {
    blackout = on;
    if (on) {
        mgSetBackGround(0.0f, 0.0f, 0.0f, 128.0f);
    }
}

bool BlackedOut() { return blackout; }

void SetHudOpacity(float opacity) { hud_opacity = std::isfinite(opacity) ? std::clamp(opacity, 0.0f, 1.0f) : 1.0f; }

float HudOpacity() { return hud_opacity; }

void SetCharacterOpacity(int character_no, double opacity) {
    CCharacter2 *character = EventScene != nullptr ? EventScene->GetCharacter(character_no) : nullptr;
    if (character == nullptr) {
        return;
    }
    // The game's own fade, held still on its way.
    const bool between = opacity > 0.0 && opacity < 1.0;
    character->Show(opacity > 0.0 ? 1 : 0);
    character->fade = between ? 1 : 0;
    character->fade_speed = 0.0f;
    character->fade_alpha = between ? static_cast<float>(opacity) : -1.0f;
}

mgPortExtent ScreenEdges() {
    // A script's sprite positions start 32 rows down the screen.
    constexpr float kTop = 32.0f;
    mgPortExtent    edges = mgPortVisibleUiExtent(gfx::kMainTarget);
    edges.top -= kTop;
    edges.bottom -= kTop;
    return edges;
}

void Glide(int sprite, bool on) {
    if (sprite >= 0 && sprite < EVENT_SPRITE2_NUM) {
        glides[static_cast<std::size_t>(sprite)] = {.on = on, .generation = ++next_generation};
    }
}

void Sharpen(int sprite, bool on) {
    if (sprite >= 0 && sprite < EVENT_SPRITE2_NUM) {
        sharp[static_cast<std::size_t>(sprite)] = on;
    }
}

bool SpriteSharp(const CEventSprite2 *sprite) {
    const std::ptrdiff_t index = sprite - EventSprite2;
    return index >= 0 && index < EVENT_SPRITE2_NUM && sharp[static_cast<std::size_t>(index)];
}

gfx::Interp2D SpriteMotion(int sprite) {
    const SpriteGlide &glide = glides[static_cast<std::size_t>(sprite)];
    if (!listening || !glide.on) {
        return {};
    }
    return {.key = kSpriteKey + static_cast<gfx::InterpKey>(sprite), .generation = glide.generation};
}

std::string PromptName(std::string_view action) {
    const bool back = action == "back";
    if (InputActiveGlyphFamily() != InputGlyphFamily::Keyboard) {
        return options::ButtonName(back ? "circle" : "cross", ConfigGet());
    }
    // Circle is often only on the mouse, and Select goes back too.
    std::string name = KeyName(back ? "circle" : "cross");
    if (name.empty() && back) {
        name = KeyName("select");
    }
    return name.empty() ? back ? "Circle" : "Cross" : name;
}

} // namespace dc2::fnf
