#pragma once

#include <string>

// A film behind an FNF song's arrows, kept in time with the song instead of a clock of its own.
namespace dc2::fnf::film {

/**
 * Where a film is on the screen: the middle and the width of it in parts of the window, 0 to 1. At a size of 1 or more it
 * covers everything, with black around what it does not fill.
 */
struct Window {
    float x = 0.5f;
    float y = 0.5f;
    float size = 1.0f;
    bool  alone = false; /**< Black in place of the scene around a smaller one. */
};

/**
 * Shows an MP4 of the game or a datapack, by its path, as it is at a time of the song in milliseconds. Called each tick; an
 * empty path takes the film away. Reports whether there is a film to show.
 */
bool Show(const std::string &path, double ms, const Window &window = {});

/**
 * Takes the film away.
 */
void Reset();

/**
 * Draws the film over the place and its characters, under a song's arrows and score.
 */
void Draw();

} // namespace dc2::fnf::film
