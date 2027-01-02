#pragma once

#include <array>
#include <optional>
#include <span>

class CMap;
class CScene;

// What a line meets first of what a map shows, rather than of the plain shapes that its people walk on. The two are not the
// same everywhere: most of a map that nobody can reach has no such shapes, or has them far below what is seen.
namespace dc2::fnf::pick {

/**
 * Where a line meets something that is drawn.
 */
struct Hit {
    std::array<float, 3> at{};   /**< Place. */
    float                up = 0; /**< How level it is there: 1 for a floor, 0 for a wall. */
};

/**
 * Gives the first place of the maps' models that a line from one point to another meets, or nothing. Beams of light and
 * other see-through things are left out, and with flat anything that is steeper than a roof.
 */
std::optional<Hit> Seen(std::span<CMap *const> maps, const std::array<double, 3> &from, const std::array<double, 3> &to, bool flat);

/**
 * The same for the maps that a scene has there now.
 */
std::optional<Hit> Seen(CScene &scene, const std::array<double, 3> &from, const std::array<double, 3> &to, bool flat);

} // namespace dc2::fnf::pick
