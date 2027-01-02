#pragma once

#include <array>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

struct _EFF_SCRIPT;

// The game's own effects, as an FNF song's events call for them. They have a manager, memory and texture blocks of their
// own, apart from those of the map's events, and can be moved, turned and sized as they run.
namespace dc2::fnf::effects {

inline constexpr int kBlocks = 24;    /**< Texture blocks kept for them. */
inline constexpr int kTextures = 200; /**< Textures kept for them. */

/**
 * Where an effect goes: a place, or how far from its character one that follows a character is, its size and its turns.
 */
struct Place {
    std::array<float, 3> at{};     /**< Place. */
    std::array<float, 3> turn{};   /**< Turns around x, y and z in radians. */
    float                size = 1; /**< Size, 1 as the game has it. */
};

/**
 * What an effect is started with.
 */
struct Start {
    Place                                                 place;      /**< Where it goes at first. */
    std::array<float, 3>                                  second{};   /**< Second vector of its script: a place or sizes. */
    int                                                   owner = -1; /**< Scene character it belongs to, or -1. */
    std::vector<std::pair<int, std::variant<int, float>>> values;     /**< Values its script asks for. */
};

/**
 * Sets the first of the texture blocks kept for them, in a new texture table.
 */
void SetBlocks(int first);

/**
 * Loads an effect by the name of its script, so that it can start without a wait. False when it cannot be had.
 */
bool Load(std::string_view script);

/**
 * Starts an effect under a name of the song's own, in place of any that has it.
 */
bool Spawn(const std::string &id, std::string_view script, const Start &start);

/**
 * Moves, turns and sizes a running effect.
 */
void Move(const std::string &id, const Place &place);

/**
 * Reports whether an effect still runs; most end by themselves.
 */
bool Running(const std::string &id);

/**
 * Ends an effect the way its script does, or at once.
 */
void End(const std::string &id, bool now);

/**
 * Takes all of them away, with what they loaded.
 */
void Clear();

void Step();
void Draw();

/**
 * How one effect is changed from where its script draws it.
 */
struct Change {
    std::array<float, 4> from{}; /**< What it is sized and turned around. */
    std::array<float, 4> to{};   /**< Where that goes. */
    Place                place;  /**< The size and turns. */

    /**
     * Gives the place something at a place goes to.
     */
    void Apply(float *position) const;
};

/**
 * Gives the change of an effect that an FNF song started, or null for any other.
 */
const Change *ChangeOf(const _EFF_SCRIPT *script);

} // namespace dc2::fnf::effects
