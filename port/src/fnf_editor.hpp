#pragma once

#include <optional>
#include <span>
#include <string>
#include <string_view>

struct lua_State;
class CMap;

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
 * Reports whether the map's fog is left out, for a floor seen from afar or a scene that wants none.
 */
bool ClearAir();

/**
 * Reports whether the map that is there was opened for a song or an editor. Its camera goes where it likes, so nothing is
 * left out for where the player stands or for walls that hide it from the street.
 */
bool Visiting();

/**
 * One piece of a dungeon floor: its name in the map, where it goes and its turn in radians.
 */
struct FloorPiece {
    std::string name;     /**< Name of the piece in the map's list. */
    float       x = 0;    /**< Place along x. */
    float       y = 0;    /**< Height. */
    float       z = 0;    /**< Place along z. */
    float       turn = 0; /**< Turn around the upright axis. */
};

/**
 * Lays a dungeon floor in place of everything placed on the map, to be seen from any distance; returns how many pieces of
 * it the map has.
 */
int LayFloor(CMap &map, std::span<const FloorPiece> pieces);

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
