#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "gfx/gfx.hpp"
#include "platform/config.hpp"
#include "render/renderer.hpp"

class CEventSprite2;

// Host side of the FNF datapack's rhythm battles: lanes with keys and buttons of their own, presses timed between
// game ticks, and notes that display frames slide between ticks. Its scripts reach it as the fnfhost table.
namespace dc2::fnf {

inline constexpr std::array<std::string_view, kFnfLanes> kLaneNames{"left", "down", "up", "right"};

/**
 * Reports whether an enabled datapack brings the FNF scripts.
 */
bool Installed();

/**
 * Starts timing the lanes, dropping earlier presses and glides.
 */
void Begin();

/**
 * Stops timing the lanes and gliding sprites; does nothing when no song runs.
 */
void Finish();

/**
 * Returns everything to how an event without songs expects it.
 */
void Reset();

/**
 * Holds a running song still, its music and its clock, while the game is paused; does nothing when no song runs.
 */
void Pause(bool on);

/**
 * Reports whether a song is timing the lanes.
 */
bool Listening();

/**
 * Reads the lanes' and reset button's keys and buttons, noting the time of each new lane press. Runs after every poll
 * of the input devices.
 */
void Sample();

/**
 * Returns the milliseconds at which the current tick began, on the clock that times presses.
 */
double TickTime();

/**
 * Returns how many milliseconds past TickTime a gliding sprite should be placed to show where it is when it is seen.
 */
double GlideAhead();

/**
 * One press of a lane.
 */
struct Press {
    int    lane = 0;   /**< Lane, from 0 for left to 3 for right. */
    double time = 0.0; /**< Milliseconds of the press. @see TickTime */
};

/**
 * Takes the oldest press not taken yet.
 */
std::optional<Press> TakePress();

/**
 * Reports whether a lane's key or button is held.
 */
bool LaneHeld(int lane);

/**
 * Reports whether the reset button was pressed since the last call, which it never is with its setting off.
 */
bool TakeReset();

/**
 * Leaves the characters and sprites alone on a black screen, without the map, its sky, fog and weather, or shows them
 * again.
 */
void Blackout(bool on);

/**
 * Reports whether the map and everything around it is hidden.
 */
bool BlackedOut();

/**
 * Fades every event sprite on the screen: 1 shows them as they are, 0 hides them.
 */
void  SetHudOpacity(float opacity);
float HudOpacity();

/**
 * Makes an event's character solid at 1, hidden at 0 or see-through in between, at once.
 */
void SetCharacterOpacity(int character, double opacity);

/**
 * Returns the edges of the window in the units of an event sprite's position in a script, which grow with a wide window.
 */
mgPortExtent ScreenEdges();

/**
 * Makes display frames slide an event sprite between ticks, starting afresh where it is drawn next, or stops it.
 */
void Glide(int sprite, bool on);

/**
 * Draws an event sprite with hard pixel edges, as the game draws its own status display, or smoothed.
 */
void Sharpen(int sprite, bool on);

/**
 * Reports whether an event sprite is drawn with hard pixel edges.
 */
bool SpriteSharp(const CEventSprite2 *sprite);

/**
 * Returns the tag an event sprite's draw is recorded with.
 */
gfx::Interp2D SpriteMotion(int sprite);

/**
 * Names the key or button that confirms ("confirm") or goes back ("back") in the song menu, on the device last used.
 */
std::string PromptName(std::string_view action);

} // namespace dc2::fnf
