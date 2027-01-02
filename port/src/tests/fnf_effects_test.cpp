#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <vector>

#include "effscript.hpp"
#include "fnf_effects.hpp"
#include "luau_runtime.hpp"
#include "mg_memory.hpp"
#include "mg_texture.hpp"
#include "mglib.hpp"

namespace {

using dc2::fnf::effects::ChangeOf;

// A table with the dust's picture in it, as if its effect had been used before.
void Pictures(mgCMemory &memory, std::vector<u_long128> &storage) {
    memory.stSetBuffer(storage.data(), static_cast<int>(storage.size()));
    mgTexManager.SetTableBuffer(64, 64, &memory);
    mgTexManager.Initialize(0x1000, -1);
    char name[] = "base_eff2";
    ASSERT_NE(mgTexManager.EnterTexture(30, name, nullptr, 64, 64, 32, nullptr, 0, 0), nullptr);
}

} // namespace

// The real script of a cloud of dust, which ends by itself.
TEST(FnfEffects, RunsMovesAndEndsAnEffect) {
    const auto scripts = std::filesystem::path(__FILE__).parent_path().parent_path() / "luau";
    if (!std::filesystem::exists(scripts / "dungeon/eff_script/dust_puff.luau")) {
        GTEST_SKIP();
    }
    luau_runtime::SetScriptsRoot(scripts);
    std::vector<u_long128> storage(16384);
    mgCMemory              memory;
    Pictures(memory, storage);
    dc2::fnf::effects::SetBlocks(32);

    EXPECT_FALSE(dc2::fnf::effects::Load("no_such_effect"));
    ASSERT_TRUE(dc2::fnf::effects::Load("dust_puff"));
    dc2::fnf::effects::Start start;
    start.place.at = {100, 20, -50};
    ASSERT_TRUE(dc2::fnf::effects::Spawn("a", "dust_puff", start));
    ASSERT_TRUE(dc2::fnf::effects::Spawn("b", "dust_puff", start));
    dc2::fnf::effects::Step();
    EXPECT_TRUE(dc2::fnf::effects::Running("a"));
    dc2::fnf::effects::End("b", true);
    EXPECT_FALSE(dc2::fnf::effects::Running("b"));
    EXPECT_EQ(ChangeOf(nullptr), nullptr);

    dc2::fnf::effects::Place place;
    place.at = {0, 0, 0};
    place.size = 2;
    place.turn = {0, 3.14159265F / 2, 0};
    dc2::fnf::effects::Move("a", place);
    int ticks = 0;
    while (dc2::fnf::effects::Running("a") && ticks < 200) {
        dc2::fnf::effects::Step();
        ++ticks;
    }
    EXPECT_GT(ticks, 20);
    EXPECT_LT(ticks, 60);
    dc2::fnf::effects::Clear();
    ASSERT_TRUE(dc2::fnf::effects::Spawn("a", "dust_puff", start)); // again, from nothing
    dc2::fnf::effects::SetBlocks(-1);
    EXPECT_FALSE(dc2::fnf::effects::Running("a"));
    luau_runtime::SetScriptsRoot({});
}

TEST(FnfEffects, TurnsAndSizesAroundWhereItBegan) {
    dc2::fnf::effects::Change change;
    change.from = {100, 20, -50, 1};
    change.to = {0, 5, 0, 1};
    change.place.size = 2;
    float one[4] = {110, 21, -50, 1};
    change.Apply(one);
    EXPECT_NEAR(one[0], 20, 0.001);
    EXPECT_NEAR(one[1], 7, 0.001);
    EXPECT_NEAR(one[2], 0, 0.001);
    change.place.turn = {0, 3.14159265F / 2, 0};
    float two[4] = {110, 20, -50, 1};
    change.Apply(two);
    EXPECT_NEAR(two[0], 0, 0.001);
    EXPECT_NEAR(std::abs(two[2]), 20, 0.001);
}
