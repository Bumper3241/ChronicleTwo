#pragma once

#include <optional>

// Looks of a whole picture for FNF songs, such as an old television's, made by drawing the finished picture over itself.
namespace dc2::fnf::screen {

/**
 * How a picture is changed. Everything is off at 0, and 1 is a strong amount of each unless told otherwise.
 */
struct Look {
    float curve = 0.0f;     /**< Bulges the picture like a television's glass. */
    float fringe = 0.0f;    /**< Pulls red and blue apart, in units of the 512 wide picture. */
    float scanlines = 0.0f; /**< Darkens every other line. */
    float roll = 0.0f;      /**< A brighter band that wanders down the picture. */
    float vignette = 0.0f;  /**< Darkens the corners. */
    float flicker = 0.0f;   /**< Makes the brightness tremble. */
    float noise = 0.0f;     /**< Short bright streaks. */
    float tear = 0.0f;      /**< Pulls slices of the picture aside now and then. */
    float wobble = 0.0f;    /**< Sways the picture's lines. */
    float speed = 1.0f;     /**< How fast all of it moves. */
};

/**
 * What a look covers.
 */
enum class Layer {
    Scene, /**< The place and its characters, under a song's arrows and score. */
    All,   /**< Everything, the arrows and the score too. */
};

/**
 * Gives a layer a look, or takes it away.
 */
void Set(Layer layer, const std::optional<Look> &look);

/**
 * Takes every look away.
 */
void Reset();

/**
 * Draws a layer's part: under the event's sprites the picture of the place, bent and pulled apart, and over them the lines
 * and shadows of the glass. The picture is a copy made once a tick, so the sprites stay out of it and are bent as they are
 * drawn, which leaves a song's notes sliding as smoothly as without a look.
 */
void Draw(Layer layer);

/**
 * Where the glass of a television puts a point of the picture, both from -1 to 1.
 */
struct Point {
    float x = 0.0f;
    float y = 0.0f;
};

Point Bulge(Point point, float curve);

/**
 * Reports whether sprites are to be bent, and where the glass puts a place of the screen.
 */
bool  Bends();
Point Bend(Point place);

/**
 * How bright the glass leaves a point of the picture, from 0 to 1.
 */
float Shade(Point point, float vignette);

} // namespace dc2::fnf::screen
