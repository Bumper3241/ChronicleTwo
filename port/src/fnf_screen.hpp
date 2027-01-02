#pragma once

#include <array>
#include <optional>

// Looks of a whole picture for FNF songs, such as an old television's, made by drawing the finished picture over itself.
namespace dc2::fnf::screen {

/**
 * How a picture is changed. What is 0 is off. The first group are the parts of the shaders that the mod's songs came with
 * (tvcrt, GlitchShader1 and static), in the numbers those shaders use; the second is free to play with, 1 being a lot.
 */
struct Look {
    float curve = 0.0f;     /**< Bulges the picture; 1 is tvcrt's glass. */
    float fringe = 0.0f;    /**< Moves red left and blue right, in thousandths of the picture's width; below 0 the other way. */
    float vignette = 0.0f;  /**< How dark the edges get; tvcrt's are half as bright as the middle. */
    float scanlines = 0.0f; /**< How dark the darkest part of a line is. */
    float lines = 111.4f;   /**< Number of lines down the picture. */
    float scroll = 0.0f;    /**< How fast the lines move, in radians a second. */
    float flicker = 0.0f;   /**< How much the brightness trembles. */
    float red = 1.0f;       /**< Brightness of each colour. */
    float green = 1.0f;
    float blue = 1.0f;
    float fuzz = 0.0f;  /**< Shakes each line sideways; 1 is GlitchShader1's. */
    float snow = 0.0f;  /**< Streaks of static; 1 is GlitchShader1's. */
    float grain = 0.0f; /**< Noise over every pixel; 1 is static's. */

    float roll = 0.0f;   /**< A brighter band that wanders down the picture. */
    float noise = 0.0f;  /**< Short bright streaks. */
    float tear = 0.0f;   /**< Pulls slices of the picture aside now and then. */
    float wobble = 0.0f; /**< Sways the picture's lines. */
    float speed = 1.0f;  /**< How fast all of it moves. */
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
 * Waves the picture of the place from side to side as the game does in its cutscenes, getting there over some ticks: how far
 * in pixels of a picture 512 wide, and how fast and how close together the waves are, both in radians. 0 calms it again.
 */
void Wave(float amount, float speed, float pitch, int ticks);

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
 * How bright each colour of a sprite is under the looks: red, green and blue.
 */
std::array<float, 3> Tint();

/**
 * How bright the glass leaves a point of the picture, from 0 to 1.
 */
float Shade(Point point, float vignette);

/**
 * Smooth noise from -1 to 1 over a plane, as GlitchShader1 makes it.
 */
float SimplexNoise(float x, float y);

} // namespace dc2::fnf::screen
