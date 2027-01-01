#pragma once

#include <string>

// A film behind an FNF song's arrows, kept in time with the song instead of a clock of its own.
namespace dc2::fnf::film {

/**
 * Shows an MP4 of the game or a datapack, by its path, as it is at a time of the song in milliseconds. Called each tick; an
 * empty path takes the film away. Reports whether there is a film to show.
 */
bool Show(const std::string &path, double ms);

/**
 * Takes the film away.
 */
void Reset();

/**
 * Draws the film over the place and its characters, as large as fits, with black around it.
 */
void Draw();

} // namespace dc2::fnf::film
