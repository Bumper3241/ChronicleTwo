#include "lua.h"
#include "luacode.h"
#include "lualib.h"

#include <gtest/gtest.h>

#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>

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

TEST(FnfScreen, TheGlassBendsTheCornersInAndLeavesTheMiddle) {
    using namespace dc2::fnf::screen;
    const Point middle = Bulge({.x = 0.0f, .y = 0.0f}, 1.0f);
    EXPECT_FLOAT_EQ(middle.x, 0.0f);
    EXPECT_FLOAT_EQ(middle.y, 0.0f);
    const Point side = Bulge({.x = 1.0f, .y = 0.0f}, 1.0f);
    EXPECT_FLOAT_EQ(side.x, 1.0f);
    const Point corner = Bulge({.x = 1.0f, .y = -1.0f}, 1.0f);
    EXPECT_LT(corner.x, 0.95f);
    EXPECT_GT(corner.y, -0.95f);
    const Point flat = Bulge({.x = 1.0f, .y = -1.0f}, 0.0f);
    EXPECT_FLOAT_EQ(flat.x, 1.0f);
    EXPECT_FLOAT_EQ(Shade({.x = 0.0f, .y = 0.0f}, 1.0f), 1.0f);
    EXPECT_NEAR(Shade({.x = 1.0f, .y = 1.0f}, 1.0f), 0.0f, 0.001f);
    EXPECT_FLOAT_EQ(Shade({.x = 1.0f, .y = 1.0f}, 0.0f), 1.0f);
}

} // namespace
