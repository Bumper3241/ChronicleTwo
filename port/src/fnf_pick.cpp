#include "common.h"

#include <algorithm>
#include <cmath>
#include <span>

#include "editmap.hpp"
#include "fnf_pick.hpp"
#include "map.hpp"
#include "mapparts.hpp"
#include "mdslist.hpp"
#include "mg_dataset.hpp"
#include "mg_drawprim.hpp"
#include "mg_frame.hpp"
#include "mg_math.hpp"
#include "mg_visual.hpp"
#include "mglib.hpp"
#include "scenesnd.hpp"

namespace dc2::fnf::pick {

namespace {

constexpr float kFlat = 0.5f; // the least that counts as level
constexpr int   kDeepest = 64;

using Vector = std::array<float, 3>;

Vector Minus(const Vector &a, const Vector &b) {
    return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
}

Vector Cross(const Vector &a, const Vector &b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

float Dot(const Vector &a, const Vector &b) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

/**
 * The line, and the nearest thing on it so far.
 */
struct Search {
    Vector from;
    Vector along;
    bool   flat = false;
    float  best = 1; // of the whole line
    float  up = 0;
    bool   found = false;

    /**
     * Whether the line goes through a box before the nearest thing so far.
     */
    [[nodiscard]] bool Enters(const float *low, const float *high) const {
        float first = 0;
        float last = best;
        for (int axis = 0; axis < 3; ++axis) {
            if (std::abs(along[axis]) < 1e-6f) {
                if (from[axis] < low[axis] || from[axis] > high[axis]) {
                    return false;
                }
                continue;
            }
            float a = (low[axis] - from[axis]) / along[axis];
            float b = (high[axis] - from[axis]) / along[axis];
            if (a > b) {
                std::swap(a, b);
            }
            first = std::max(first, a);
            last = std::min(last, b);
            if (first > last) {
                return false;
            }
        }
        return true;
    }

    void Triangle(const Vector &a, const Vector &b, const Vector &c) {
        const Vector side = Minus(b, a);
        const Vector other = Minus(c, a);
        const Vector normal = Cross(side, other);
        const float  facing = Dot(normal, along);
        const float  size = std::sqrt(Dot(normal, normal));
        if (size < 1e-6f || std::abs(facing) < size * 1e-6f) {
            return;
        }
        const float level = std::abs(normal[1]) / size;
        if (flat && level < kFlat) {
            return;
        }
        const Vector away = Minus(a, from);
        const float  at = Dot(normal, away) / facing;
        if (at < 0 || at >= best) {
            return;
        }
        // How far along both sides, from the turn of each with the line.
        const Vector turn = Cross(away, along);
        const float  u = Dot(other, turn) / facing;
        const float  v = -Dot(side, turn) / facing;
        if (u < 0 || v < 0 || u + v > 1) {
            return;
        }
        best = at;
        up = level;
        found = true;
    }
};

void Visual(mgCVisualMDT &visual, float (*matrix)[4], Search &search) {
    if (visual.vertex == nullptr || visual.vertex_num <= 0) {
        return;
    }
    const std::span points(visual.vertex, static_cast<std::size_t>(visual.vertex_num));
    for (const mgFACE_GROUP *group = visual.face_group; group != nullptr; group = group->next) {
        if (group->vu_program == MG_VU_PROG_SHADOW) {
            continue; // Only its shadow is drawn, and its faces are kept another way.
        }
        for (const mgCFace *face = group->face; face != nullptr; face = face->next) {
            const int kind = face->type & MG_FACE_PRIM_MASK;
            const int stride = face->index_stride;
            const int corners = face->vertex_num;
            if (kind < MG_PRIM_TRIANGLE || kind > MG_PRIM_TRIANGLE_FAN || face->index == nullptr || stride <= 0 ||
                corners * stride > face->index_num) {
                continue;
            }
            const auto corner = [&](int at, Vector &place) {
                const int index = face->index[at * stride];
                if (index < 0 || static_cast<std::size_t>(index) >= points.size()) {
                    return false;
                }
                const float *point = points[static_cast<std::size_t>(index)];
                for (int axis = 0; axis < 3; ++axis) {
                    place[axis] = point[0] * matrix[0][axis] + point[1] * matrix[1][axis] + point[2] * matrix[2][axis] + matrix[3][axis];
                }
                return true;
            };
            const int step = kind == MG_PRIM_TRIANGLE ? 3 : 1;
            for (int first = 0; first + 2 < corners; first += step) {
                Vector a;
                Vector b;
                Vector c;
                if (corner(kind == MG_PRIM_TRIANGLE_FAN ? 0 : first, a) && corner(first + 1, b) && corner(first + 2, c)) {
                    search.Triangle(a, b, c);
                }
            }
        }
    }
}

void Frame(mgCFrame *frame, Search &search, int depth) {
    for (; frame != nullptr && depth < kDeepest; frame = frame->brother) {
        const mgCFrameAttr *attr = frame->attr;
        // What does not write its depth is see-through: light, shadows on the ground, haze.
        const bool solid = attr == nullptr || ((attr->draw & MG_FRAME_DRAW_VISIBLE) != 0 && attr->billboard == 0 && attr->z_write > 0);
        if (solid && frame->visual != nullptr) {
            const int kind = frame->visual->Iam();
            if (kind == MG_VISUAL_KIND_MDT || kind == MG_VISUAL_KIND_FIX_MDT) {
                alignas(16) float matrix[4][4];
                bool              near_enough = true;
                frame->GetLWMatrix(matrix);
                if (frame->bound != nullptr) {
                    mgVu0FBOX box{};
                    mgApplyMatrix(box.max, box.min, matrix, frame->bound->max, frame->bound->min);
                    for (int axis = 0; axis < 3; ++axis) {
                        box.max[axis] += 0.5f; // A floor's box has no height of its own.
                        box.min[axis] -= 0.5f;
                    }
                    near_enough = search.Enters(box.min, box.max);
                }
                if (near_enough) {
                    Visual(*static_cast<mgCVisualMDT *>(frame->visual), matrix, search);
                }
            }
        }
        if (attr == nullptr || (attr->draw & MG_FRAME_DRAW_SKIP_CHILDREN) == 0) {
            Frame(frame->child, search, depth + 1);
        }
        if (depth == 0) {
            break; // A root's brothers are not its own.
        }
    }
}

void Part(CMapParts &part, Search &search) {
    if (part.name[0] == 0 || part.GetShow() == 0) {
        return;
    }
    part.UpDatePosition();
    for (auto *node = part.piece_list; node != nullptr; node = node->next) {
        CMapPiece &piece = node->data;
        mgCFrame  *frame = piece.frame;
        // Odd types are the plain shapes that people and the camera bump into. Bit 1 of draw_off is the wrong time of day.
        if ((piece.type & 1) != 0 || piece.draw_enable == 0 || piece.GetShow() == 0 || (piece.draw_off & 1) != 0 || frame == nullptr ||
            frame->parent != nullptr) {
            continue;
        }
        piece.UpDatePosition();
        frame->SetReference(&part.frame);
        Frame(frame, search, 0);
        frame->DeleteReference();
    }
}

} // namespace

std::optional<Hit> Seen(std::span<CMap *const> maps, const std::array<double, 3> &from, const std::array<double, 3> &to, bool flat) {
    Search search;
    for (int axis = 0; axis < 3; ++axis) {
        search.from[axis] = static_cast<float>(from[axis]);
        search.along[axis] = static_cast<float>(to[axis] - from[axis]);
    }
    search.flat = flat;
    for (CMap *map : maps) {
        if (map == nullptr) {
            continue;
        }
        for (int part = 0; part < map->place_parts_num; ++part) {
            Part(map->place_parts[part], search);
        }
        if (auto *edit = dynamic_cast<CEditMap *>(map); edit != nullptr && edit->edit_parts != nullptr) {
            for (int part = 0; part < edit->edit_parts_max; ++part) {
                if (edit->edit_parts[part].state == EDIT_PARTS_STATE_PLACED) {
                    Part(edit->edit_parts[part], search);
                }
            }
        }
    }
    if (!search.found) {
        return std::nullopt;
    }
    Hit hit;
    for (int axis = 0; axis < 3; ++axis) {
        hit.at[axis] = search.from[axis] + search.along[axis] * search.best;
    }
    hit.up = search.up;
    return hit;
}

std::optional<Hit> Seen(CScene &scene, const std::array<double, 3> &from, const std::array<double, 3> &to, bool flat) {
    CMap     *maps[kSceneMapMax]{};
    const int count = std::clamp(scene.GetActiveMap(maps, kSceneMapMax), 0, kSceneMapMax);
    return Seen(std::span<CMap *const>(maps, static_cast<std::size_t>(count)), from, to, flat);
}

} // namespace dc2::fnf::pick
