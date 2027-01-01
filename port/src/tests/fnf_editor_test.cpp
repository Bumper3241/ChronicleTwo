#include "lua.h"
#include "luacode.h"
#include "lualib.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>

#include "fnf_editor.hpp"
#include "fnf_screen.hpp"
#include "platform/paths.hpp"

namespace {

using dc2::fnf::editor::FileNameAllowed;

TEST(FnfEditor, KeepsItsFilesInItsOwnFolder) {
    for (const char *name : {"scenes/isotope", "a", "scenes/Ski 2", "charts/v1.2-b_c"}) {
        EXPECT_TRUE(FileNameAllowed(name)) << name;
    }
    for (const char *name : {"", "/etc/x", "scenes/", "../x", "scenes/../../x", "a//b", ".hidden", "a/.b", "a\\b", "C:x", "a\nb", " a"}) {
        EXPECT_FALSE(FileNameAllowed(name)) << name;
    }
}

// Runs a script with fnfui; returns its error, or nothing.
std::string RunScript(const std::string &source) {
    const std::unique_ptr<lua_State, decltype(&lua_close)> lua(luaL_newstate(), lua_close);
    luaL_openlibs(lua.get());
    dc2::fnf::editor::Register(lua.get());
    std::size_t size = 0;
    char       *bytecode = luau_compile(source.data(), source.size(), nullptr, &size);
    const int   loaded = luau_load(lua.get(), "=test", bytecode, size, 0);
    std::free(bytecode);
    if (loaded != 0 || lua_pcall(lua.get(), 0, 0, 0) != 0) {
        return lua_tostring(lua.get(), -1);
    }
    return {};
}

TEST(FnfEditor, KeepsTablesAcrossScripts) {
    EXPECT_EQ(RunScript(R"(fnfui.keep("t", { n = 1.25, s = "立ち", yes = true, list = { 1, 2, { a = -3 } }, none = {} }))"), "");
    EXPECT_EQ(RunScript(R"(
        local t = fnfui.kept("t")
        assert(t.n == 1.25 and t.s == "立ち" and t.yes == true and #t.list == 3 and t.list[3].a == -3 and next(t.none) == nil)
        fnfui.keep("t")
        assert(fnfui.kept("t") == nil))"),
              "");
}

TEST(FnfEditor, SavesAndLoadsItsFiles) {
    const auto folder = std::filesystem::temp_directory_path() / "fnf_editor_test";
    const auto previous = PathsDataRoot();
    std::filesystem::remove_all(folder);
    PathsSetDataRoot(folder / "data");
    EXPECT_EQ(RunScript(R"(
        assert(fnfui.load("scenes/a") == nil and #fnfui.files("scenes") == 0)
        assert(fnfui.save("scenes/b", { x = 1 / 3 }) and fnfui.save("scenes/a", { name = "立ち" }))
        assert(fnfui.save("scenes/b", { x = 2 / 3, cast = { { s = -11 } } }))
        local b = fnfui.load("scenes/b")
        assert(math.abs(b.x - 2 / 3) < 0.001 and b.cast[1].s == -11 and fnfui.load("scenes/a").name == "立ち")
        local files = fnfui.files("scenes")
        assert(#files == 2 and files[1] == "a" and files[2] == "b"))"),
              "");
    EXPECT_TRUE(std::filesystem::exists(folder / "fnf" / "scenes" / "b.json"));
    PathsSetDataRoot(previous);
    std::filesystem::remove_all(folder);
}

TEST(FnfEditor, RefusesWhatCannotBeKept) {
    EXPECT_NE(RunScript("local t = {} t.t = t fnfui.keep('t', t)"), "");
    EXPECT_NE(RunScript("fnfui.save('../x', {})"), "");
    EXPECT_NE(RunScript("fnfui.load('/etc/passwd')"), "");
}

TEST(FnfEditor, OnlyTheNamedMapTakesItsScript) {
    EXPECT_EQ(dc2::fnf::editor::TakeStage("s01"), std::nullopt);
}

// The tvcrt shader's own words: which part of the picture a place of the screen shows, both from 0 to 1.
std::pair<float, float> Tvcrt(float u, float v) {
    u = (u - 0.5f) * 2.0f * 1.1f;
    v = (v - 0.5f) * 2.0f * 1.1f;
    u *= 1.0f + std::pow(std::abs(v) / 5.0f, 2.0f);
    v *= 1.0f + std::pow(std::abs(u) / 4.0f, 2.0f);
    return {(u / 2.0f + 0.5f) * 0.92f + 0.04f, (v / 2.0f + 0.5f) * 0.92f + 0.04f};
}

TEST(FnfScreen, TheGlassIsTheShadersOwn) {
    using namespace dc2::fnf::screen;
    for (const float x : {-1.0f, -0.6f, 0.0f, 0.3f, 1.0f}) {
        for (const float y : {-1.0f, -0.2f, 0.0f, 0.7f, 1.0f}) {
            const Point seen = Bulge({.x = x, .y = y}, 1.0f);
            const auto [u, v] = Tvcrt((seen.x + 1.0f) / 2.0f, (seen.y + 1.0f) / 2.0f);
            EXPECT_NEAR(u, (x + 1.0f) / 2.0f, 0.0001f) << x << " " << y;
            EXPECT_NEAR(v, (y + 1.0f) / 2.0f, 0.0001f) << x << " " << y;
            const Point flat = Bulge({.x = x, .y = y}, 0.0f);
            EXPECT_FLOAT_EQ(flat.x, x);
            EXPECT_FLOAT_EQ(flat.y, y);
        }
    }
    EXPECT_FLOAT_EQ(Shade({.x = 0.0f, .y = 0.0f}, 0.5f), 1.0f);
    EXPECT_FLOAT_EQ(Shade({.x = 1.0f, .y = 1.0f}, 0.5f), 0.5f);
}

TEST(FnfScreen, TheNoiseIsSmoothAndBounded) {
    using dc2::fnf::screen::SimplexNoise;
    float low = 0.0f;
    float high = 0.0f;
    for (int i = 0; i < 20000; ++i) {
        const float x = static_cast<float>(i) * 0.173f;
        const float y = static_cast<float>(i % 211) * 0.391f;
        const float here = SimplexNoise(x, y);
        low = std::min(low, here);
        high = std::max(high, here);
        EXPECT_NEAR(SimplexNoise(x + 0.0005f, y), here, 0.02f);
    }
    EXPECT_GT(low, -1.05f);
    EXPECT_LT(low, -0.7f);
    EXPECT_LT(high, 1.05f);
    EXPECT_GT(high, 0.7f);
}

} // namespace
