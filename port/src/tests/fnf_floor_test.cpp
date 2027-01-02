#include "lua.h"
#include "lualib.h"

#include <gtest/gtest.h>
#include <libvu0.h>

#include <array>
#include <cstring>
#include <memory>
#include <vector>

#include "fnf_editor.hpp"
#include "map.hpp"
#include "mapparts.hpp"
#include "mdslist.hpp"
#include "mg_frame.hpp"
#include "mg_memory.hpp"
#include "mglib.hpp"
#include "platform/arena.hpp"

namespace {

/**
 * Gives a map one piece of floor with a model, as loading a dungeon map does.
 */
void Define(CMap &map, mgCMemory &memory, const char *name) {
    auto *part = dc2::memory::NewObject<CList<CMapParts>>(memory);
    auto *piece = dc2::memory::NewObject<CList<CMapPiece>>(memory);
    auto *frame = dc2::memory::NewObject<mgCFrame>(memory);
    ASSERT_NE(part, nullptr);
    ASSERT_NE(piece, nullptr);
    ASSERT_NE(frame, nullptr);
    std::string text = name;
    part->data.SetName(text.data());
    part->data.SetPartsName(text.data());
    part->data.bound_valid = 1;
    piece->data.frame = frame;
    piece->data.frame_graph = dc2::world::FrameGraph::Capture(memory, frame);
    piece->data.far_dist = 700.0f;
    piece->data.fade = 1;
    part->data.AddPiece(piece);
    const auto view = dc2::world::PieceView::Capture(memory, *piece);
    ASSERT_NE(view.Get(), nullptr);
    std::vector<dc2::world::PieceBinding> bindings;
    bindings.push_back({text, view});
    ASSERT_TRUE(part->data.PublishPieceBindings(std::move(bindings)));
    map.AddParts(part);
}

} // namespace

TEST(FnfFloor, LaysPiecesAgainAndAgainToBeSeenFromAfar) {
    static char   key;
    mgCMemory     memory;
    constexpr int words = 16384;
    memory.stSetBuffer(reinterpret_cast<u_long128 *>(ArenaBlock(&key, words * sizeof(u_long128))), words);
    CMap map;
    ASSERT_TRUE(map.SetPlacePartsBuff(&memory, 8));
    Define(map, memory, "way00");
    Define(map, memory, "room01");
    for (int round = 0; round < 5; ++round) {
        const std::array<dc2::fnf::editor::FloorPiece, 3> floor = {
            {{"way00", 320, 0, -640, 1.5f}, {"room01", 0, 0, 0, 0}, {"none", 0, 0, 0, 0}}
        };
        EXPECT_EQ(dc2::fnf::editor::LayFloor(map, floor), 2);
        const auto parts = map.PlacedParts();
        ASSERT_EQ(map.place_parts_num, 2);
        EXPECT_STREQ(parts[0].name, "way00");
        float place[4];
        float turn[4];
        parts[0].GetPosition(place);
        parts[0].GetRotation(turn);
        EXPECT_FLOAT_EQ(place[0], 320.0f);
        EXPECT_FLOAT_EQ(place[2], -640.0f);
        EXPECT_FLOAT_EQ(turn[1], 1.5f);
        for (int i = 0; i < 2; ++i) {
            ASSERT_NE(parts[static_cast<std::size_t>(i)].piece_list, nullptr);
            EXPECT_NE(parts[static_cast<std::size_t>(i)].piece_list->data.frame, nullptr);
            EXPECT_LT(parts[static_cast<std::size_t>(i)].piece_list->data.far_dist, 0.0f);
            EXPECT_NE(parts[static_cast<std::size_t>(i)].bound_valid, 0);
        }
    }
    EXPECT_EQ(dc2::fnf::editor::LayFloor(map, {}), 0);
    EXPECT_STREQ(map.PlacedParts()[0].name, "");
    // The map's own pieces keep their distance.
    EXPECT_FLOAT_EQ(map.parts_list->data.piece_list->data.far_dist, 700.0f);
}

// Palm Brinks leaves the station out while the player is in the middle of the town, where nothing of it can be seen.
TEST(FnfFloor, AVisitSeesWhatTheStreetHides) {
    static char   key;
    mgCMemory     memory;
    constexpr int words = 16384;
    memory.stSetBuffer(reinterpret_cast<u_long128 *>(ArenaBlock(&key, words * sizeof(u_long128))), words);
    CMap map;
    ASSERT_TRUE(map.SetPlacePartsBuff(&memory, 8));
    Define(map, memory, "house");
    const std::array<dc2::fnf::editor::FloorPiece, 1> floor = {{{"house", 0, 0, 0, 0}}};
    ASSERT_EQ(dc2::fnf::editor::LayFloor(map, floor), 1);
    sceVu0UnitMatrix(mgRenderInfo.world_screen_rel);
    for (int i = 0; i < 4; ++i) {
        mgRenderInfo.screen_box_max[i] = 1000;
        mgRenderInfo.screen_box_min[i] = -1000;
    }
    CList<CMapParts *> hidden;
    hidden.data = &map.PlacedParts()[0];
    map.draw_rect[0].used = 1;
    map.draw_rect[0].parts = &hidden;
    for (int i = 0; i < 4; ++i) {
        map.draw_rect[0].area.max[i] = 100;
        map.draw_rect[0].area.min[i] = -100;
    }
    float street[4] = {0, 0, 0, 1};
    float elsewhere[4] = {500, 0, 0, 1};
    map.PreDraw(street);
    EXPECT_EQ(map.draw_parts_num, 0);
    map.PreDraw(elsewhere);
    EXPECT_EQ(map.draw_parts_num, 1);

    const std::unique_ptr<lua_State, decltype(&lua_close)> lua(luaL_newstate(), lua_close);
    dc2::fnf::editor::Register(lua.get());
    lua_getglobal(lua.get(), "fnfui");
    lua_getfield(lua.get(), -1, "stage");
    lua_pushstring(lua.get(), "m01");
    lua_pushstring(lua.get(), "map/fnf/stage");
    ASSERT_EQ(lua_pcall(lua.get(), 2, 0, 0), 0);
    EXPECT_TRUE(dc2::fnf::editor::TakeStage("m01").has_value());
    map.PreDraw(street);
    EXPECT_EQ(map.draw_parts_num, 1);
    EXPECT_FALSE(dc2::fnf::editor::TakeStage("m01").has_value());
    map.PreDraw(street);
    EXPECT_EQ(map.draw_parts_num, 0);
}

TEST(FnfFloor, AnAreaBorrowsTheMiddlesModels) {
    static char   key;
    mgCMemory     memory;
    constexpr int words = 4096;
    memory.stSetBuffer(reinterpret_cast<u_long128 *>(ArenaBlock(&key, words * sizeof(u_long128))), words);
    const auto add = [&memory](CMdsListSet &set, const char *name) {
        CMdsList &list = set.mds_list[0];
        list.resource_lifetime = dc2::memory::ArenaLifetime::Capture(memory);
        list.name = dc2::memory::CopyText(memory, "pack");
        list.num = 1;
        list.list = dc2::memory::NewArray<CMdsInfo>(memory, 1);
        list.list->resource_lifetime = list.resource_lifetime;
        list.list->AssignName(memory, name);
        return list.list;
    };
    CMdsListSet middle;
    CMdsListSet area;
    const auto *tree = add(middle, "e01t01_01-m.gltf");
    const auto *pond = add(area, "e05a02_01-m.gltf");
    char        tree_name[] = "e01t01_01-m.gltf";
    char        pond_name[] = "e05a02_01-m.gltf";
    char        none[] = "none";
    EXPECT_EQ(area.SearchMDS(pond_name), pond);
    EXPECT_EQ(area.SearchMDS(tree_name), nullptr);
    area.shared = &middle;
    EXPECT_EQ(area.SearchMDS(pond_name), pond);
    EXPECT_EQ(area.SearchMDS(tree_name), tree);
    EXPECT_EQ(area.SearchMDS(none), nullptr);
    EXPECT_EQ(middle.SearchMDS(pond_name), nullptr);
}
