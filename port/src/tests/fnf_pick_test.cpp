#include "common.h"

#include <gtest/gtest.h>

#include <array>
#include <cstring>

#include "../fnf_pick.hpp"
#include "map.hpp"
#include "mapparts.hpp"
#include "mdslist.hpp"
#include "mg_drawenv.hpp"
#include "mg_drawprim.hpp"
#include "mg_frame.hpp"
#include "mg_visual.hpp"

namespace {

/**
 * A map of one piece: a floor of 20 by 20 at a height of 5 and a wall across it at z 4, 10 high.
 */
struct Room {
    alignas(16) sceVu0FVECTOR points[8]{
        {-10, 0,  -10, 1},
        {10,  0,  -10, 1},
        {-10, 0,  10,  1},
        {10,  0,  10,  1},
        {-10, 0,  4,   1},
        {10,  0,  4,   1},
        {-10, 10, 4,   1},
        {10,  10, 4,   1}
    };
    int              floor[4]{0, 1, 2, 3};
    int              wall[6]{4, 5, 6, 5, 7, 6};
    mgCFace          faces[2]{};
    mgFACE_GROUP     group{};
    mgCVisualMDT     visual;
    mgCFrame         frame;
    CList<CMapPiece> piece{};
    CMapParts        part;
    CMap             map;

    Room() {
        faces[0].type = MG_PRIM_TRIANGLE_STRIP;
        faces[0].index = floor;
        faces[0].index_num = faces[0].vertex_num = 4;
        faces[1].type = MG_PRIM_TRIANGLE;
        faces[1].index = wall;
        faces[1].index_num = faces[1].vertex_num = 6;
        faces[0].index_stride = faces[1].index_stride = 1;
        faces[0].next = &faces[1];
        group.face = &faces[0];
        visual.vertex = points;
        visual.vertex_num = 8;
        visual.face_group = &group;
        frame.Initialize();
        frame.visual = &visual;
        piece.data.frame = &frame;
        piece.data.SetPosition(0.0f, 5.0f, 0.0f);
        part.name[0] = 'a';
        part.name[1] = 0;
        part.Show(1);
        piece.data.Show(1);
        part.piece_list = &piece;
        map.place_parts = &part;
        map.place_parts_num = 1;
    }

    ~Room() {
        map.place_parts = nullptr;
        map.place_parts_num = 0;
        part.piece_list = nullptr;
    }

    auto Seen(const std::array<double, 3> &from, const std::array<double, 3> &to, bool flat = false) {
        std::array<CMap *, 1> maps{&map};
        return dc2::fnf::pick::Seen(maps, from, to, flat);
    }
};

TEST(FnfPick, FindsWhatIsSeenFirst) {
    Room room;
    // Straight down on both halves of the floor.
    for (const double x : {-7.0, 7.0}) {
        const auto hit = room.Seen({x, 50, -3}, {x, -50, -3});
        ASSERT_TRUE(hit.has_value());
        EXPECT_NEAR(hit->at[0], x, 1e-3);
        EXPECT_NEAR(hit->at[1], 5, 1e-3);
        EXPECT_NEAR(hit->at[2], -3, 1e-3);
        EXPECT_NEAR(hit->up, 1, 1e-3);
    }
    // Level, into the wall, from either side.
    for (const double z : {-30.0, 30.0}) {
        const auto hit = room.Seen({2, 9, z}, {2, 9, -z});
        ASSERT_TRUE(hit.has_value());
        EXPECT_NEAR(hit->at[2], 4, 1e-3);
        EXPECT_NEAR(hit->up, 0, 1e-3);
    }
    // A slanted line behind the wall sees the wall first, and the floor when only level things count.
    const auto wall = room.Seen({0, 15, 0}, {0, -5, 10});
    ASSERT_TRUE(wall.has_value());
    EXPECT_NEAR(wall->up, 0, 1e-3);
    const auto floor = room.Seen({0, 15, 0}, {0, -5, 10}, true);
    ASSERT_TRUE(floor.has_value());
    EXPECT_NEAR(floor->at[1], 5, 1e-3);
    // Beside everything, short of the floor, and with the piece turned off.
    EXPECT_FALSE(room.Seen({30, 50, 0}, {30, -50, 0}).has_value());
    EXPECT_FALSE(room.Seen({0, 50, 0}, {0, 6, 0}).has_value());
    // A beam of light writes no depth.
    mgCFrameAttr attr;
    attr.z_write = MG_ZBUF_NO_WRITE;
    room.frame.attr = &attr;
    EXPECT_FALSE(room.Seen({0, 50, 0}, {0, -50, 0}).has_value());
    attr.z_write = MG_ZBUF_WRITE;
    EXPECT_TRUE(room.Seen({0, 50, 0}, {0, -50, 0}).has_value());
    room.frame.attr = nullptr;
    room.piece.data.draw_enable = 0;
    EXPECT_FALSE(room.Seen({0, 50, 0}, {0, -50, 0}).has_value());
    EXPECT_EQ(room.frame.parent, nullptr);
}

} // namespace
