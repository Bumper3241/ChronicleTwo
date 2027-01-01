#pragma once

#include <optional>
#include <string>
#include <string_view>

struct lua_State;

/**
 * Tools the FNF datapack's own editors are made with: a pointer, typing, boxes and text, files of its own, the bones and
 * motions of a character, recordings that can be heard from any point, and its scripts on any map.
 */
namespace dc2::fnf::editor {

/**
 * Reports whether an editor has the pointer and the keyboard, which keeps Start from pausing the game.
 */
bool Open();

/**
 * Reports whether the developer menu is unlocked, which these editors go with.
 */
bool Unlocked();

/**
 * Draws what an editor put on the screen in this tick, above an event's sprites, and its pointer.
 */
void Draw();

/**
 * Gives the pointer and keyboard back and clears the screen; an event is starting or ending.
 */
void Reset();

/**
 * Takes the script that is to run on a map in place of the map's own, as a path without extension, or nothing.
 */
std::optional<std::string> TakeStage(std::string_view map);

/**
 * Creates the global fnfui table for scripts.
 */
void Register(lua_State *lua);

/**
 * Reports whether a file of an editor may have this name: folders and names of plain letters, digits, spaces, dots, dashes
 * and underscores, never leading out of its own folder.
 */
bool FileNameAllowed(std::string_view name);

} // namespace dc2::fnf::editor
