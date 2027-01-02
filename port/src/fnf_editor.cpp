#include "fnf_editor.hpp"
#include "lua.h"
#include "lualib.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "arena_root.hpp"
#include "audio/mixer.hpp"
#include "audio/pcm.hpp"
#include "audio/stream.hpp"
#include "audio_assets.hpp"
#include "character.hpp"
#include "drawwin.hpp"
#include "event.hpp"
#include "event_func.hpp"
#include "fnf_effects.hpp"
#include "fnf_pick.hpp"
#include "font.hpp"
#include "gameutil.hpp"
#include "log/log.hpp"
#include "map.hpp"
#include "mapjump.hpp"
#include "mapparts.hpp"
#include "mapselect.hpp"
#include "menu_mouse.hpp"
#include "mg_drawprim.hpp"
#include "mg_frame.hpp"
#include "mg_memory.hpp"
#include "mg_texture.hpp"
#include "mglib.hpp"
#include "nd_meswin.hpp"
#include "nlohmann/json.hpp"
#include "npccfg.hpp"
#include "platform/arena.hpp"
#include "platform/config.hpp"
#include "platform/datapacks.hpp"
#include "platform/input.hpp"
#include "platform/legacy_encoding.hpp"
#include "platform/mouse.hpp"
#include "platform/paths.hpp"
#include "platform/ttffont.hpp"
#include "platform/window.hpp"
#include "render/renderer.hpp"
#include "scenesnd.hpp"
#include "scenevillager.hpp"
#include "text/lettering.hpp"
#include "text/outline.hpp"
#include "title.hpp"
#include "vlgr_info.hpp"

namespace dc2::fnf::editor {
namespace {

using Json = nlohmann::ordered_json;

constexpr std::size_t kMostShapes = 6000;
constexpr int         kMostDepth = 32; // Nesting of tables in a file.

/**
 * One thing on the screen, in the units of the 512 by 480 frame; a wide window shows more at its sides.
 */
struct Shape {
    enum class Kind {
        Box,
        Text,
        Picture,
        Image,
        Frame
    };

    Kind                        kind = Kind::Box;
    float                       x = 0;
    float                       y = 0;
    float                       w = 0;
    float                       h = 0;
    std::array<std::uint8_t, 4> color{}; // 128 is full brightness and opacity, as everywhere in the game.
    int                         size = 0;
    int                         block = 0;
    std::array<float, 4>        cut{};
    gfx::TextureHandle          image = gfx::kNullTexture;
    std::string                 text; // A text's letters or a picture's texture.
};

bool                        open = false;
bool                        typing = false;
bool                        clear_air = false; // No fog.
bool                        visiting = false;  // The map was opened by a stage script.
std::vector<Shape>          shapes;
float                       pointer_x = 256.0f;
float                       pointer_y = 240.0f;
std::uint32_t               pointer_held = 0;
std::map<std::string, Json> kept;
std::string                 stage_map;
std::string                 stage_script;

std::uint8_t ColorOf(lua_State *lua, int index, double otherwise) {
    return static_cast<std::uint8_t>(std::clamp(luaL_optnumber(lua, index, otherwise), 0.0, 255.0) * 128.0 / 255.0 + 0.5);
}

float NumberOf(lua_State *lua, int index) {
    const double value = luaL_checknumber(lua, index);
    return std::isfinite(value) ? static_cast<float>(std::clamp(value, -1.0e6, 1.0e6)) : 0.0f;
}

void Add(Shape shape) {
    if (shapes.size() < kMostShapes) {
        shapes.push_back(std::move(shape));
    }
}

CFont FontOf(int size) {
    CFont font;
    font.SetDrawSize(size, size + 4);
    font.SetClearance(size, size + 5);
    return font;
}

int WidthOf(const std::string &text, int size) {
    CFont       font = FontOf(size);
    std::string line = text.substr(0, FONT_STR_MAX - 1);
    int         w = 0;
    int         h = 0;
    font.CalcDrawWH(line.data(), &w, &h);
    return w;
}

// Values of a script and of a JSON file. A table with a first element is a list.
Json FromLua(lua_State *lua, int index, int depth = 0) {
    if (depth > kMostDepth) {
        luaL_error(lua, "tables are nested too deeply");
    }
    index = lua_absindex(lua, index);
    switch (lua_type(lua, index)) {
        case LUA_TBOOLEAN:
            return lua_toboolean(lua, index) != 0;
        case LUA_TNUMBER: {
            const double value = lua_tonumber(lua, index);
            if (!std::isfinite(value)) {
                return 0;
            }
            if (value == std::floor(value) && std::abs(value) < 9.0e15) {
                return static_cast<std::int64_t>(value);
            }
            return std::round(value * 10000.0) / 10000.0;
        }
        case LUA_TSTRING: {
            std::size_t length = 0;
            const char *text = lua_tolstring(lua, index, &length);
            return std::string(text, length);
        }
        case LUA_TTABLE: {
            const int length = lua_objlen(lua, index);
            if (length > 0) {
                Json list = Json::array();
                for (int i = 1; i <= length; ++i) {
                    lua_rawgeti(lua, index, i);
                    list.push_back(FromLua(lua, -1, depth + 1));
                    lua_pop(lua, 1);
                }
                return list;
            }
            // Tables have no order, so names go to the file sorted.
            std::map<std::string, Json> sorted;
            lua_pushnil(lua);
            while (lua_next(lua, index) != 0) {
                if (lua_type(lua, -2) == LUA_TSTRING) {
                    sorted.emplace(lua_tostring(lua, -2), FromLua(lua, -1, depth + 1));
                }
                lua_pop(lua, 1);
            }
            Json object = Json::object();
            for (auto &[name, value] : sorted) {
                object[name] = std::move(value);
            }
            return object;
        }
        default:
            return nullptr;
    }
}

void ToLua(lua_State *lua, const Json &value) {
    luaL_checkstack(lua, 4, "nested too deeply");
    if (value.is_boolean()) {
        lua_pushboolean(lua, value.get<bool>() ? 1 : 0);
    } else if (value.is_number()) {
        lua_pushnumber(lua, value.get<double>());
    } else if (value.is_string()) {
        const auto &text = value.get_ref<const std::string &>();
        lua_pushlstring(lua, text.data(), text.size());
    } else if (value.is_array()) {
        lua_createtable(lua, static_cast<int>(value.size()), 0);
        int at = 0;
        for (const auto &element : value) {
            ToLua(lua, element);
            lua_rawseti(lua, -2, ++at);
        }
    } else if (value.is_object()) {
        lua_createtable(lua, 0, static_cast<int>(value.size()));
        for (const auto &[name, element] : value.items()) {
            lua_pushlstring(lua, name.data(), name.size());
            ToLua(lua, element);
            lua_rawset(lua, -3);
        }
    } else {
        lua_pushnil(lua);
    }
}

// The editor's own folder, beside datapacks. Rebuilding the datapack leaves it alone.
std::filesystem::path Folder() {
    const std::filesystem::path &root = PathsDataRoot();
    return (root.has_filename() ? root : root.parent_path()).parent_path() / "fnf";
}

std::string NameOf(lua_State *lua, int index) {
    std::string name = luaL_checkstring(lua, index);
    if (!FileNameAllowed(name)) {
        luaL_error(lua, "a file cannot be called %s", name.c_str());
    }
    return name;
}

/**
 * A recording that plays from any point, for hearing a song while its notes are placed.
 */
struct Recording {
    ::audio::StreamChannel                   channel;
    std::shared_ptr<const ::audio::PcmTrack> track;
    std::string                              name;
};

/** Whether a recording was opened that is still to be closed. */
bool recording_open = false;

Recording &Player() {
    static Recording      player;
    static std::once_flag attached;
    std::call_once(attached, [] { ::audio::DefaultMixer().AddStreamChannel(&player.channel); });
    return player;
}

CCharacter2 *CharacterOf(lua_State *lua, int index) {
    return EventScene != nullptr ? EventScene->GetCharacter(static_cast<int>(luaL_checkinteger(lua, index))) : nullptr;
}

void PushReadable(lua_State *lua, const char *text) {
    const std::string readable = legacy_encoding::ReadableText(text).value_or(text);
    lua_pushlstring(lua, readable.data(), readable.size());
}

// Moves the pointer by what the mouse moved, in the frame's units, within the window.
void MovePointer(float dx, float dy) {
    const auto &config = ConfigGet();
    const float gain = MouseCaptured() ? MenuMouseGain(dx, dy, config.menu_pointer_speed, config.menu_pointer_acceleration) : 1.0f;
    float       units_x = gain;
    float       units_y = gain;
    if (mgPortRendererReady()) {
        const auto mapping = gfx::GetUiMapping(gfx::kMainTarget);
        int        width = static_cast<int>(mapping.pixel_width);
        int        height = static_cast<int>(mapping.pixel_height);
        WindowSize(width, height);
        units_x = gain * MenuMouseUnits(mapping.scale_x, mapping.pixel_width, width);
        units_y = gain * MenuMouseUnits(mapping.scale_y, mapping.pixel_height, height);
    }
    const auto edges = mgPortVisibleUiExtent(gfx::kMainTarget);
    if (std::isfinite(dx) && std::isfinite(dy)) {
        pointer_x = std::clamp(pointer_x + dx * units_x, edges.left, std::max(edges.left, edges.right - 1.0f));
        pointer_y = std::clamp(pointer_y + dy * units_y, edges.top, std::max(edges.top, edges.bottom - 1.0f));
    }
}

/**
 *
 * fnfui.open: takes the pointer and the keyboard, or gives them back.
 *
 */
int UiOpen(lua_State *lua) {
    const bool on = lua_toboolean(lua, 1) != 0;
    if (on && !open) {
        pointer_x = 256.0f;
        pointer_y = 240.0f;
        InputSetMenuMouse(true);
        pointer_held = InputTakeMenuMouse().buttons;
    } else if (!on && open) {
        InputSetMenuMouse(false);
        MouseSetPointerCursor(false);
    }
    open = on;
    return 0;
}

/**
 *
 * fnfui.input: what the pointer did since the last tick: x, y, dx, dy, wheel, held, pressed and released (bit 1 left, 2
 * right, 4 middle), and the text typed while typing is on.
 *
 */
int UiInput(lua_State *lua) {
    const InputMenuMouse mouse = InputTakeMenuMouse();
    const float          from_x = pointer_x;
    const float          from_y = pointer_y;
    MovePointer(mouse.dx, mouse.dy);
    const std::uint32_t before = std::exchange(pointer_held, mouse.buttons);
    InputSetTextEntry(typing);
    const std::string text = typing ? InputTakeText() : std::string();
    lua_createtable(lua, 0, 9);
    const auto number = [&](const char *name, double value) {
        lua_pushnumber(lua, value);
        lua_setfield(lua, -2, name);
    };
    number("x", pointer_x);
    number("y", pointer_y);
    number("dx", pointer_x - from_x);
    number("dy", pointer_y - from_y);
    number("wheel", std::isfinite(mouse.wheel) ? mouse.wheel : 0.0f);
    number("held", mouse.buttons);
    number("pressed", mouse.buttons & ~before);
    number("released", before & ~mouse.buttons);
    lua_pushlstring(lua, text.data(), text.size());
    lua_setfield(lua, -2, "text");
    return 1;
}

/**
 *
 * fnfui.typing: while on, letters go to fnfui.input's text instead of pressing buttons.
 *
 */
int UiTyping(lua_State *lua) {
    typing = lua_toboolean(lua, 1) != 0;
    InputSetTextEntry(typing);
    return 0;
}

/**
 *
 * fnfui.key: whether a key is held, by its name ("W", "Left Shift").
 *
 */
int UiKey(lua_State *lua) {
    lua_pushboolean(lua, InputBindSourceHeld(luaL_checkstring(lua, 1)) ? 1 : 0);
    return 1;
}

/**
 *
 * fnfui.clear: takes everything off the screen. What is drawn after it stays until the next one.
 *
 */
int UiClear(lua_State * /*lua*/) {
    shapes.clear();
    return 0;
}

/**
 *
 * fnfui.box: x, y, width, height, red, green, blue and opacity, 0 to 255.
 *
 */
int UiBox(lua_State *lua) {
    Shape shape;
    shape.x = NumberOf(lua, 1);
    shape.y = NumberOf(lua, 2);
    shape.w = NumberOf(lua, 3);
    shape.h = NumberOf(lua, 4);
    shape.color = {ColorOf(lua, 5, 255), ColorOf(lua, 6, 255), ColorOf(lua, 7, 255), ColorOf(lua, 8, 255)};
    Add(std::move(shape));
    return 0;
}

/**
 *
 * fnfui.text: text, x, y, size, red, green, blue, opacity and the width it has to fit in, if any. Returns its width.
 *
 */
int UiText(lua_State *lua) {
    Shape shape;
    shape.kind = Shape::Kind::Text;
    shape.text = luaL_checkstring(lua, 1);
    shape.x = NumberOf(lua, 2);
    shape.y = NumberOf(lua, 3);
    shape.size = std::clamp(static_cast<int>(luaL_checknumber(lua, 4)), 4, 64);
    shape.color = {ColorOf(lua, 5, 255), ColorOf(lua, 6, 255), ColorOf(lua, 7, 255), ColorOf(lua, 8, 255)};
    shape.text.resize(std::min<std::size_t>(shape.text.size(), FONT_STR_MAX - 4));
    int       width = WidthOf(shape.text, shape.size);
    const int room = static_cast<int>(luaL_optnumber(lua, 9, 0));
    if (room > 0 && width > room) {
        while (!shape.text.empty() && width > room) {
            shape.text.pop_back();
            width = WidthOf(shape.text + "..", shape.size);
        }
        shape.text += "..";
    }
    if (!shape.text.empty()) {
        Add(std::move(shape));
    }
    lua_pushinteger(lua, width);
    return 1;
}

/**
 *
 * fnfui.width: how wide a text of a size is.
 *
 */
int UiWidth(lua_State *lua) {
    lua_pushinteger(lua, WidthOf(luaL_checkstring(lua, 1), std::clamp(static_cast<int>(luaL_checknumber(lua, 2)), 4, 64)));
    return 1;
}

/**
 *
 * fnfui.picture: a part of an event image: its texture's name and block, the part's x, y, width and height, where it goes,
 * and its colour.
 *
 */
int UiPicture(lua_State *lua) {
    Shape shape;
    shape.kind = Shape::Kind::Picture;
    shape.text = luaL_checkstring(lua, 1);
    shape.block = static_cast<int>(luaL_checkinteger(lua, 2));
    for (int i = 0; i < 4; ++i) {
        shape.cut[i] = NumberOf(lua, 3 + i);
    }
    shape.x = NumberOf(lua, 7);
    shape.y = NumberOf(lua, 8);
    shape.w = NumberOf(lua, 9);
    shape.h = NumberOf(lua, 10);
    shape.color = {ColorOf(lua, 11, 255), ColorOf(lua, 12, 255), ColorOf(lua, 13, 255), ColorOf(lua, 14, 255)};
    Add(std::move(shape));
    return 0;
}

/**
 *
 * fnfui.project: where a point of the scene is on the screen, x and y, and whether it is in front of the camera.
 *
 */
int UiProject(lua_State *lua) {
    alignas(16) float point[4] = {NumberOf(lua, 1), NumberOf(lua, 2), NumberOf(lua, 3), 1.0f};
    alignas(16) int   screen[4]{};
    const int         visible = mgTransWorldScreen(screen, point);
    lua_pushnumber(lua, screen[0] / 16.0);
    lua_pushnumber(lua, screen[1] / 16.0);
    lua_pushboolean(lua, visible != 0 ? 1 : 0);
    return 3;
}

/**
 *
 * fnfui.hit: the first place where a line from one point to another meets the ground or a wall, x, y and z, or nothing.
 *
 */
int UiHit(lua_State *lua) {
    constexpr float             kStep = 80.0f; // A short box keeps the walls it has to look through few.
    constexpr int               kMostSteps = 256;
    static std::vector<CCPoly>  polys(2048);
    const std::array<double, 3> from = {NumberOf(lua, 1), NumberOf(lua, 2), NumberOf(lua, 3)};
    const std::array<double, 3> to = {NumberOf(lua, 4), NumberOf(lua, 5), NumberOf(lua, 6)};
    if (EventScene == nullptr) {
        return 0;
    }
    const double length = std::sqrt((to[0] - from[0]) * (to[0] - from[0]) + (to[1] - from[1]) * (to[1] - from[1]) +
                                    (to[2] - from[2]) * (to[2] - from[2]));
    const int    steps = std::clamp(static_cast<int>(length / kStep) + 1, 1, kMostSteps);
    for (int step = 0; step < steps; ++step) {
        alignas(16) float a[4];
        alignas(16) float b[4];
        alignas(16) float place[4]{};
        mgVu0FBOX         box{};
        for (int axis = 0; axis < 3; ++axis) {
            a[axis] = static_cast<float>(from[axis] + (to[axis] - from[axis]) * step / steps);
            b[axis] = static_cast<float>(from[axis] + (to[axis] - from[axis]) * (step + 1) / steps);
            box.max[axis] = std::max(a[axis], b[axis]) + 2.0f;
            box.min[axis] = std::min(a[axis], b[axis]) - 2.0f;
        }
        a[3] = b[3] = box.max[3] = box.min[3] = 1.0f;
        const int room = static_cast<int>(polys.size());
        const int count = std::min(EventScene->GetColPoly(polys.data(), box, room), room);
        if (count > 0 && CheckHit(polys.data(), count, a, b, place, 1, 0) >= 0) {
            lua_pushnumber(lua, place[0]);
            lua_pushnumber(lua, place[1]);
            lua_pushnumber(lua, place[2]);
            return 3;
        }
    }
    return 0;
}

/**
 *
 * fnfui.see: the first place where a line from one point to another meets something that is drawn, x, y and z, and how level
 * it is there from 0 to 1, or nothing. With a true after the points only level things count.
 *
 */
int UiSee(lua_State *lua) {
    if (EventScene == nullptr) {
        return 0;
    }
    const auto hit = pick::Seen(*EventScene, {NumberOf(lua, 1), NumberOf(lua, 2), NumberOf(lua, 3)},
                                {NumberOf(lua, 4), NumberOf(lua, 5), NumberOf(lua, 6)}, lua_toboolean(lua, 7) != 0);
    if (!hit) {
        return 0;
    }
    for (const float value : hit->at) {
        lua_pushnumber(lua, value);
    }
    lua_pushnumber(lua, hit->up);
    return 4;
}

/**
 *
 * fnfui.maps: every map in the game's table, each with its name, title, type and category.
 *
 */
int UiMaps(lua_State *lua) {
    lua_newtable(lua);
    int at = 0;
    for (const auto &map : dc2::world::MapTable()) {
        lua_createtable(lua, 0, 4);
        lua_pushlstring(lua, map.name.data(), map.name.size());
        lua_setfield(lua, -2, "name");
        PushReadable(lua, map.title.c_str());
        lua_setfield(lua, -2, "title");
        lua_pushinteger(lua, map.type);
        lua_setfield(lua, -2, "type");
        lua_pushinteger(lua, map.category);
        lua_setfield(lua, -2, "category");
        lua_rawseti(lua, -2, ++at);
    }
    return 1;
}

/**
 *
 * fnfui.stage: names the map the script is about to jump to and, if any, the script that runs there instead of its own.
 *
 */
int UiStage(lua_State *lua) {
    const std::string map = luaL_checkstring(lua, 1);
    stage_map = map;
    stage_script = luaL_optstring(lua, 2, "");
    dc2::world::ChooseMap(map); // So that a map missing from the table is found too.
    return 0;
}

/**
 *
 * fnfui.keep: keeps a value under a name until the program ends, for the script of the next map.
 *
 */
int UiKeep(lua_State *lua) {
    const std::string name = luaL_checkstring(lua, 1);
    if (lua_isnoneornil(lua, 2)) {
        kept.erase(name);
    } else {
        kept[name] = FromLua(lua, 2);
    }
    return 0;
}

/**
 *
 * fnfui.kept: the value kept under a name, or nil.
 *
 */
int UiKept(lua_State *lua) {
    const auto found = kept.find(luaL_checkstring(lua, 1));
    if (found == kept.end()) {
        return 0;
    }
    ToLua(lua, found->second);
    return 1;
}

/**
 *
 * fnfui.save: writes a table to one of the editor's files; false when it cannot.
 *
 */
int UiSave(lua_State *lua) {
    const std::string name = NameOf(lua, 1);
    const std::string text = FromLua(lua, 2).dump(1, '\t', false, Json::error_handler_t::replace) + "\n";
    const auto        path = Folder() / (name + ".json");
    auto              part = path;
    part += ".part";
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    bool written = false;
    {
        std::ofstream file(part, std::ios::binary | std::ios::trunc);
        file << text;
        file.flush();
        written = file.good();
    }
    // The old file stays until the new one is whole.
    if (written) {
        std::filesystem::rename(part, path, error);
        written = !error;
    }
    lua_pushboolean(lua, written ? 1 : 0);
    return 1;
}

/**
 *
 * fnfui.load: reads one of the editor's files as a table, or nil when there is none that can be read.
 *
 */
int UiLoad(lua_State *lua) {
    std::ifstream file(Folder() / (NameOf(lua, 1) + ".json"), std::ios::binary);
    if (!file) {
        return 0;
    }
    const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    const Json        value = Json::parse(text, nullptr, false);
    if (value.is_discarded()) {
        return 0;
    }
    ToLua(lua, value);
    return 1;
}

/**
 *
 * fnfui.files: the names of the editor's files in one of its folders, sorted.
 *
 */
int UiFiles(lua_State *lua) {
    std::vector<std::string> names;
    std::error_code          error;
    for (std::filesystem::directory_iterator entry(Folder() / NameOf(lua, 1), error), end; !error && entry != end; entry.increment(error)) {
        if (entry->path().extension() == ".json") {
            names.push_back(entry->path().stem().generic_string());
        }
    }
    std::ranges::sort(names);
    lua_createtable(lua, static_cast<int>(names.size()), 0);
    int at = 0;
    for (const auto &name : names) {
        lua_pushlstring(lua, name.data(), name.size());
        lua_rawseti(lua, -2, ++at);
    }
    return 1;
}

/**
 *
 * fnfui.motions: a character's motions in its own order, each with its name, how many ticks it takes and its usual step.
 *
 */
int UiMotions(lua_State *lua) {
    lua_newtable(lua);
    const CCharacter2 *character = CharacterOf(lua, 1);
    if (character == nullptr) {
        return 1;
    }
    std::vector<std::string> seen;
    int                      at = 0;
    for (std::size_t list = 0; list < std::size(character->key_list); ++list) {
        const CHRINFO_KEY_SET *motion = character->key_list[list];
        for (int i = 0; motion != nullptr && i < character->key_num[list] && motion[i].name[0] != 0; ++i) {
            const std::string name(motion[i].name, strnlen(motion[i].name, sizeof motion[i].name));
            if (std::ranges::find(seen, name) != seen.end()) {
                continue;
            }
            seen.push_back(name);
            lua_createtable(lua, 0, 2);
            PushReadable(lua, name.c_str());
            lua_setfield(lua, -2, "name");
            const double step = motion[i].step > 0.0f ? motion[i].step : 1.0;
            lua_pushnumber(lua, std::max(0.0, (motion[i].end_frame - motion[i].start_frame) / step));
            lua_setfield(lua, -2, "ticks");
            lua_pushnumber(lua, step);
            lua_setfield(lua, -2, "step");
            lua_rawseti(lua, -2, ++at);
        }
    }
    return 1;
}

/**
 *
 * fnfui.mount: puts one bone of a character where another bone is, theirs or that of a second character, as the game does
 * with the Ridepod's arms for the body it has. False when one of them is missing.
 *
 */
int UiMount(lua_State *lua) {
    CCharacter2      *character = CharacterOf(lua, 1);
    const std::string name = luaL_checkstring(lua, 2);
    const std::string like = luaL_checkstring(lua, 3);
    CCharacter2      *second = lua_isnoneornil(lua, 4) ? character : CharacterOf(lua, 4);
    const auto        find = [](CCharacter2 *in, const std::string &bone) {
        mgCFrame *root = in != nullptr ? in->CObjectFrame::frame : nullptr;
        return root != nullptr ? root->SearchFrame(bone.c_str()) : nullptr;
    };
    mgCFrame *bone = find(character, name);
    mgCFrame *other = find(second, like);
    if (bone != nullptr && other != nullptr) {
        sceVu0FMATRIX place;
        sceVu0CopyMatrix(place, other->trans_matrix);
        bone->SetTransMatrix(place);
    }
    lua_pushboolean(lua, static_cast<int>(bone != nullptr && other != nullptr));
    return 1;
}

/**
 *
 * fnfui.bones: the names of a character's bones, from the root out.
 *
 */
int UiBones(lua_State *lua) {
    lua_newtable(lua);
    CCharacter2 *character = CharacterOf(lua, 1);
    if (character == nullptr) {
        return 1;
    }
    std::vector<const mgCFrame *> left;
    if (character->CObjectFrame::frame != nullptr) {
        left.push_back(character->CObjectFrame::frame);
    }
    int at = 0;
    while (!left.empty() && at < 1024) {
        const mgCFrame *frame = left.back();
        left.pop_back();
        if (frame->name != nullptr && frame->name[0] != 0) {
            PushReadable(lua, frame->name);
            lua_rawseti(lua, -2, ++at);
        }
        if (frame->brother != nullptr) {
            left.push_back(frame->brother);
        }
        if (frame->child != nullptr) {
            left.push_back(frame->child);
        }
    }
    return 1;
}

/**
 *
 * fnfui.people: who the game itself has put on this map: each one's slot, number, model and name, where they stand and which
 * way they face.
 *
 */
int UiPeople(lua_State *lua) {
    lua_newtable(lua);
    if (EventScene == nullptr) {
        return 1;
    }
    int at = 0;
    for (int slot = SCENE_VILLAGER_SLOT_TOP; slot < SCENE_VILLAGER_SLOT_TOP + SCENE_VILLAGER_SLOT_NUM + SCENE_SUB_VILLAGER_SLOT_NUM; ++slot) {
        CCharacter2 *character = EventScene->GetCharacter(slot);
        if (character == nullptr) {
            continue;
        }
        alignas(16) float place[4]{};
        alignas(16) float turn[4]{};
        character->GetPosition(place);
        character->GetRotation(turn);
        const int number = EventScene->GetCharaNo(slot);
        // Party members keep their number from 1000 up while they stand in a town.
        const int         known = number >= 1000 ? number - 1000 : number;
        const std::string model = GetVillagerModelName(number).value_or(GetVillagerModelName(known).value_or(""));
        const char       *name = GetNPCName(known);
        lua_createtable(lua, 0, 9);
        const auto value = [&](const char *field, double amount) {
            lua_pushnumber(lua, amount);
            lua_setfield(lua, -2, field);
        };
        value("slot", slot);
        value("number", number);
        value("x", place[0]);
        value("y", place[1]);
        value("z", place[2]);
        value("turn", turn[1]);
        lua_pushlstring(lua, model.data(), model.size());
        lua_setfield(lua, -2, "model");
        if (name != nullptr && name[0] != 0) {
            PushReadable(lua, name);
            lua_setfield(lua, -2, "name");
        }
        lua_pushboolean(lua, EventScene->IsActive(SCENE_DATA_CHARA, slot) != 0 ? 1 : 0);
        lua_setfield(lua, -2, "shown");
        lua_rawseti(lua, -2, ++at);
    }
    return 1;
}

/**
 *
 * fnfui.villagers: puts the people of a point of the story on the map, by its number in the game (3 is chapter 1, 4 to 10 are
 * 2 to 8) and whether it is night, in place of those that were there. The save stays as it is. With a true after those
 * nobody changes. Returns how many there are then.
 *
 */
int UiVillagers(lua_State *lua) {
    CSaveData *save = GetSaveData();
    if (EventScene == nullptr || save == nullptr) {
        return 0;
    }
    constexpr int   kMainBlock = 0x4E; // where the game keeps their textures
    constexpr int   kSubBlock = 0x5E;
    constexpr float kNoon = 12.0f;
    constexpr float kMidnight = 0.0f;
    const auto      progress = save->game_progress;
    const float     time = EventScene->time;
    const int       main = ::GetMainMapNo();
    const int       sub = ::GetSubMapNo();
    const bool      as_saved = lua_isnoneornil(lua, 1);
    if (!as_saved) {
        save->game_progress = static_cast<decltype(save->game_progress)>(NumberOf(lua, 1));
        EventScene->time = lua_toboolean(lua, 2) != 0 ? kMidnight : kNoon;
    }
    int count = 0;
    if (lua_toboolean(lua, 3) != 0) {
        std::array<int, 32>                  people{};
        std::array<CVillagerPlaceInfo *, 32> places{};
        count = EventScene->GetLoadVillagerList(main, people.data(), places.data());
        count += EventScene->GetLoadVillagerList(sub, people.data(), places.data());
    } else {
        EventScene->skip_load_villager = 0;
        EventScene->skip_load_sub_villager = 0;
        count = EventScene->LoadVillager(main, kMainBlock);
        if (sub >= 0) {
            count += EventScene->LoadSubVillager(sub, kSubBlock);
        }
        EventScene->SetActiveVillager();
    }
    save->game_progress = progress;
    EventScene->time = time;
    lua_pushinteger(lua, count);
    return 1;
}

/**
 *
 * fnfui.person: shows or hides one of the map's own people, by their slot, until the map is left.
 *
 */
int UiPerson(lua_State *lua) {
    const int slot = static_cast<int>(luaL_checkinteger(lua, 1));
    if (EventScene != nullptr && slot >= SCENE_VILLAGER_SLOT_TOP &&
        slot < SCENE_VILLAGER_SLOT_TOP + SCENE_VILLAGER_SLOT_NUM + SCENE_SUB_VILLAGER_SLOT_NUM && EventScene->GetCharacter(slot) != nullptr) {
        if (lua_toboolean(lua, 2) != 0) {
            EventScene->SetActive(SCENE_DATA_CHARA, slot);
        } else {
            EventScene->ResetActive(SCENE_DATA_CHARA, slot);
        }
    }
    return 0;
}

/**
 *
 * fnfui.pieces: the pieces that a dungeon floor is built from, on a map that only brings them along: each one's name, how
 * far it reaches from its middle on each side, and its closed sides, 1 west, 2 north, 4 east and 8 south.
 *
 */
int UiPieces(lua_State *lua) {
    lua_newtable(lua);
    CMap *map = EventScene != nullptr ? EventScene->GetMap(0) : nullptr;
    if (map == nullptr) {
        return 1;
    }
    int at = 0;
    for (CList<CMapParts> *entry = map->parts_list; entry != nullptr && at < 1024; entry = entry->next) {
        CMapParts &piece = entry->data;
        if (piece.name[0] == 0) {
            continue;
        }
        lua_createtable(lua, 0, 7);
        PushReadable(lua, piece.name);
        lua_setfield(lua, -2, "name");
        lua_pushinteger(lua, static_cast<int>(piece.move_flag));
        lua_setfield(lua, -2, "walls");
        if (piece.bound_valid != 0) {
            constexpr std::array<std::pair<const char *, int>, 3> axes = {
                {{"x", 0}, {"y", 1}, {"z", 2}}
            };
            for (const auto &[axis, which] : axes) {
                lua_pushnumber(lua, piece.bound_box.min[which]);
                lua_setfield(lua, -2, axis);
                lua_pushnumber(lua, piece.bound_box.max[which]);
                lua_setfield(lua, -2, (std::string(axis) + "2").c_str());
            }
        }
        lua_rawseti(lua, -2, ++at);
    }
    return 1;
}

/**
 *
 * fnfui.floor: lays a dungeon floor from a list of its pieces, each with its name, x, y, z and turn in radians, in place of
 * any before it. Returns how many were laid.
 *
 */
int UiFloor(lua_State *lua) {
    luaL_checktype(lua, 1, LUA_TTABLE);
    std::vector<FloorPiece> pieces;
    const int               wanted = std::min(lua_objlen(lua, 1), 300);
    for (int i = 1; i <= wanted; ++i) {
        lua_rawgeti(lua, 1, i);
        if (lua_istable(lua, -1)) {
            const auto number = [&](const char *name) {
                lua_getfield(lua, -1, name);
                const double value = lua_tonumber(lua, -1);
                lua_pop(lua, 1);
                return std::isfinite(value) ? static_cast<float>(std::clamp(value, -1.0e5, 1.0e5)) : 0.0f;
            };
            lua_getfield(lua, -1, "name");
            std::string name = lua_isstring(lua, -1) != 0 ? lua_tostring(lua, -1) : "";
            lua_pop(lua, 1);
            pieces.push_back({std::move(name), number("x"), number("y"), number("z"), number("turn")});
        }
        lua_pop(lua, 1);
    }
    CMap *map = EventScene != nullptr ? EventScene->GetMap(0) : nullptr;
    lua_pushinteger(lua, map != nullptr ? LayFloor(*map, pieces) : 0);
    return 1;
}

/**
 *
 * fnfui.clear_air: takes the map's fog and the distance at which its things vanish away, or gives them back.
 *
 */
int UiClearAir(lua_State *lua) {
    clear_air = lua_toboolean(lua, 1) != 0;
    return 0;
}

/**
 *
 * fnfui.areas: shows some of the four outer parts of Palm Brinks, a bit for each from 1 for m02 to 8 for m05, loading
 * those that are not there, and hides the others. All of them without a number. Returns the bits of those there are.
 *
 */
int UiAreas(lua_State *lua) {
    const auto wanted = static_cast<unsigned>(luaL_optinteger(lua, 1, 0xF));
    lua_pushinteger(lua, EventScene != nullptr ? static_cast<int>(dc2::world::LoadTownAreas(*EventScene, wanted)) : 0);
    return 1;
}

fnf::effects::Place PlaceOf(lua_State *lua, int index) {
    fnf::effects::Place place;
    for (int i = 0; i < 3; ++i) {
        place.at[static_cast<std::size_t>(i)] = NumberOf(lua, index + i);
        place.turn[static_cast<std::size_t>(i)] = static_cast<float>(luaL_optnumber(lua, index + 4 + i, 0.0));
    }
    place.size = static_cast<float>(luaL_optnumber(lua, index + 3, 1.0));
    return place;
}

/**
 *
 * fnfui.effect_load: loads one of the game's effects by its script's name, so that it starts at once. False without it.
 *
 */
int UiEffectLoad(lua_State *lua) {
    lua_pushboolean(lua, static_cast<int>(fnf::effects::Load(luaL_checkstring(lua, 1))));
    return 1;
}

/**
 *
 * fnfui.effect: starts an effect: a name of its own, its script's name, a table with what its script wants (owner, a
 * character's slot; second, three numbers; values, { number, value, whether it is a fraction }), then place, size and turns
 * as for effect_move. For one with an owner the place is how far it is from them.
 *
 */
int UiEffect(lua_State *lua) {
    const std::string   id = luaL_checkstring(lua, 1);
    const std::string   script = luaL_checkstring(lua, 2);
    fnf::effects::Start start;
    start.place = PlaceOf(lua, 4);
    if (lua_istable(lua, 3)) {
        lua_getfield(lua, 3, "owner");
        start.owner = lua_isnumber(lua, -1) != 0 ? std::clamp(static_cast<int>(lua_tonumber(lua, -1)), -1, 127) : -1;
        lua_pop(lua, 1);
        lua_getfield(lua, 3, "second");
        for (int i = 0; lua_istable(lua, -1) && i < 3; ++i) {
            lua_rawgeti(lua, -1, i + 1);
            start.second[static_cast<std::size_t>(i)] = static_cast<float>(lua_tonumber(lua, -1));
            lua_pop(lua, 1);
        }
        lua_pop(lua, 1);
        lua_getfield(lua, 3, "values");
        for (int i = 1; lua_istable(lua, -1) && i <= lua_objlen(lua, -1); ++i) {
            lua_rawgeti(lua, -1, i);
            if (lua_istable(lua, -1)) {
                lua_rawgeti(lua, -1, 1);
                lua_rawgeti(lua, -2, 2);
                lua_rawgeti(lua, -3, 3);
                const int    number = static_cast<int>(lua_tonumber(lua, -3));
                const double value = lua_tonumber(lua, -2);
                if (lua_toboolean(lua, -1) != 0) {
                    start.values.emplace_back(number, static_cast<float>(value));
                } else {
                    start.values.emplace_back(number, static_cast<int>(value));
                }
                lua_pop(lua, 3);
            }
            lua_pop(lua, 1);
        }
        lua_pop(lua, 1);
    }
    lua_pushboolean(lua, static_cast<int>(fnf::effects::Spawn(id, script, start)));
    return 1;
}

/**
 *
 * fnfui.effect_move: puts a running effect at x, y and z, in a size and turned around x, y and z.
 *
 */
int UiEffectMove(lua_State *lua) {
    fnf::effects::Move(luaL_checkstring(lua, 1), PlaceOf(lua, 2));
    return 0;
}

/** Whether it rains because a script here asked for it. */
bool raining = false;

void StopRain() {
    if (std::exchange(raining, false)) {
        EventRain.Stop();
        EventRain.SetGround(0.0f);
    }
}

/**
 *
 * fnfui.rain: the rain of the game's opening, on ground at a height, or none of it.
 *
 */
int UiRain(lua_State *lua) {
    if (lua_toboolean(lua, 1) == 0) {
        StopRain();
        return 0;
    }
    raining = true;
    EventRain.SetGround(static_cast<float>(luaL_optnumber(lua, 2, 0.0)));
    EventRain.SetCharNo(-1);
    EventRain.Start();
    return 0;
}

/**
 *
 * fnfui.effect_runs: whether an effect has not ended yet.
 *
 */
int UiEffectRuns(lua_State *lua) {
    lua_pushboolean(lua, static_cast<int>(fnf::effects::Running(luaL_checkstring(lua, 1))));
    return 1;
}

/**
 *
 * fnfui.effect_end: ends an effect by its name, at once with a true after it, or all of them without a name.
 *
 */
int UiEffectEnd(lua_State *lua) {
    if (lua_isnoneornil(lua, 1)) {
        fnf::effects::Clear();
    } else {
        fnf::effects::End(luaL_checkstring(lua, 1), lua_toboolean(lua, 2) != 0);
    }
    return 0;
}

/**
 *
 * fnfui.song: opens a WAV or Ogg file of a datapack to play; its length in milliseconds, or nil.
 *
 */
int UiSong(lua_State *lua) {
    const std::string name = luaL_checkstring(lua, 1);
    Recording        &player = Player();
    if (player.name != name || player.track == nullptr) {
        std::string error;
        player.channel.Close();
        player.track = nullptr;
        player.name = name;
        player.track = LoadAudioTrack(name, error);
        if (player.track == nullptr || player.track->rate <= 0) {
            CT_LOG_WARN(Audio, "fnf: {}: {}", name, error);
            player.track = nullptr;
            return 0;
        }
        recording_open = true;
        player.channel.Open(player.track);
        player.channel.SetLoop(false);
        player.channel.SetVolume(1.0f, 1.0f);
    }
    lua_pushnumber(lua, player.track->Frames() * 1000.0 / player.track->rate);
    return 1;
}

/**
 *
 * fnfui.play: plays the open song from a time in milliseconds, or stops it without one.
 *
 */
int UiPlay(lua_State *lua) {
    Recording &player = Player();
    player.channel.Stop();
    if (player.track != nullptr && !lua_isnoneornil(lua, 1)) {
        const double at = std::clamp(luaL_checknumber(lua, 1) * player.track->rate / 1000.0, 0.0, static_cast<double>(player.track->Frames()));
        player.channel.Seek(static_cast<std::int64_t>(at));
        player.channel.Play();
    }
    return 0;
}

/**
 *
 * fnfui.playing: how far the song is in milliseconds, or nil while it does not play.
 *
 */
int UiPlaying(lua_State *lua) {
    const Recording &player = Player();
    if (player.track == nullptr || player.channel.State() != ::audio::StreamState::Playing) {
        return 0;
    }
    lua_pushnumber(lua, player.channel.Position() * 1000.0 / player.track->rate);
    return 1;
}

/**
 *
 * fnfui.loudness: how loud the song is, 0 to 1, in each of a number of equal parts between two times.
 *
 */
int UiLoudness(lua_State *lua) {
    const Recording &player = Player();
    const double     from = luaL_checknumber(lua, 1);
    const double     to = luaL_checknumber(lua, 2);
    const int        parts = std::clamp(static_cast<int>(luaL_checkinteger(lua, 3)), 1, 2000);
    lua_createtable(lua, parts, 0);
    for (int part = 0; part < parts; ++part) {
        int peak = 0;
        if (player.track != nullptr) {
            const auto &samples = player.track->samples;
            const auto  frame = [&](double at) {
                return static_cast<std::int64_t>(std::clamp(at * player.track->rate / 1000.0, 0.0, static_cast<double>(player.track->Frames())));
            };
            const std::int64_t first = frame(from + (to - from) * part / parts);
            const std::int64_t last = frame(from + (to - from) * (part + 1) / parts);
            const std::int64_t stride = std::max<std::int64_t>(1, (last - first) / 64);
            for (std::int64_t at = first; at < last; at += stride) {
                peak = std::max(peak, std::abs(static_cast<int>(samples[static_cast<std::size_t>(at) * 2])));
            }
        }
        lua_pushnumber(lua, peak / 32768.0);
        lua_rawseti(lua, -2, part + 1);
    }
    return 1;
}

/**
 *
 * fnfui.debug: whether the developer menu is unlocked, which these editors go with.
 *
 */
int UiDebug(lua_State *lua) {
    lua_pushboolean(lua, Unlocked() ? 1 : 0);
    return 1;
}

/**
 *
 * fnfui.frame: one of the game's window borders around the place for what is in it, x, y, width and height. The small
 * one suits a place under 60 rows.
 *
 */
int UiFrame(lua_State *lua) {
    Shape shape;
    shape.kind = Shape::Kind::Frame;
    shape.x = NumberOf(lua, 1);
    shape.y = NumberOf(lua, 2);
    shape.w = NumberOf(lua, 3);
    shape.h = NumberOf(lua, 4);
    shape.size = lua_toboolean(lua, 5); // Small.
    shape.color = {128, 128, 128, ColorOf(lua, 6, 255)};
    Add(std::move(shape));
    return 0;
}

/**
 * A PNG of a datapack, kept once it is read.
 */
struct Image {
    gfx::TextureHandle texture = gfx::kNullTexture;
    std::uint32_t      width = 0;
    std::uint32_t      height = 0;
};

const Image &ImageOf(const std::string &name) {
    static std::map<std::string, Image> images;
    const auto [found, added] = images.try_emplace(name);
    Image &image = found->second;
    if (!added || !mgPortRendererReady()) {
        return image;
    }
    std::vector<std::uint8_t> bytes;
    std::vector<std::uint8_t> pixels;
    std::string               error;
    const auto                file = datapacks::Asset(std::filesystem::path(name));
    if (!file || !datapacks::ReadFileBytes(*file, bytes) || !datapacks::DecodePng(bytes, image.width, image.height, pixels, error)) {
        return image;
    }
    gfx::TextureDesc desc;
    desc.width = image.width;
    desc.height = image.height;
    image.texture = gfx::CreateTexture(desc);
    if (image.texture != gfx::kNullTexture) {
        gfx::UpdateTextureNow(image.texture, 0, 0, 0, desc.width, desc.height, pixels.data());
    }
    return image;
}

/**
 *
 * fnfui.image: a PNG of a datapack, by its path, at x and y with a width and height, and its opacity; then, if only a part
 * of it is wanted, that part's x, y, width and height, and a red, green and blue to tint it. Returns the PNG's own width and
 * height, or nothing when it cannot be read.
 *
 */
int UiImage(lua_State *lua) {
    const Image &image = ImageOf(luaL_checkstring(lua, 1));
    if (image.texture == gfx::kNullTexture) {
        return 0;
    }
    if (lua_gettop(lua) >= 5) {
        Shape shape;
        shape.kind = Shape::Kind::Image;
        shape.image = image.texture;
        shape.cut = {0.0f, 0.0f, static_cast<float>(image.width), static_cast<float>(image.height)};
        shape.x = NumberOf(lua, 2);
        shape.y = NumberOf(lua, 3);
        shape.w = NumberOf(lua, 4);
        shape.h = NumberOf(lua, 5);
        shape.color = {ColorOf(lua, 11, 255), ColorOf(lua, 12, 255), ColorOf(lua, 13, 255), ColorOf(lua, 6, 255)};
        if (lua_gettop(lua) >= 10) {
            for (int i = 0; i < 4; ++i) {
                shape.cut[static_cast<std::size_t>(i)] = NumberOf(lua, 7 + i);
            }
        }
        Add(std::move(shape));
    }
    lua_pushnumber(lua, image.width);
    lua_pushnumber(lua, image.height);
    return 2;
}

/**
 * A line of text in a font of the user's own, drawn once for the window's size: the letters, and their black rim.
 */
struct Letters {
    std::string        key;
    gfx::TextureHandle letters = gfx::kNullTexture;
    gfx::TextureHandle rim = gfx::kNullTexture;
    int                width = 0; // Of both pictures, in the window's pixels.
    int                height = 0;
    int                left = 0; // From the pen to the pictures' left edge, and from the baseline to their top.
    int                top = 0;
    float              advance = 0; // How far the text goes, in the window's pixels.
};

const ttffont::Face *FontOf(const std::string &name) {
    static std::map<std::string, ttffont::Face> faces;
    const auto [found, added] = faces.try_emplace(name);
    const auto      file = Folder() / "fonts" / (name + ".ttf");
    std::error_code error;
    if (added && std::filesystem::is_regular_file(file, error) && !found->second.Load(file)) {
        CT_LOG_WARN(Script, "fnf: {} is not a font that can be used", file.string());
    }
    return found->second.Loaded() ? &found->second : nullptr;
}

gfx::TextureHandle AlphaPicture(const std::vector<std::uint8_t> &alpha, int width, int height) {
    std::vector<std::uint8_t> pixels(alpha.size() * 4, 255);
    for (std::size_t i = 0; i < alpha.size(); ++i) {
        pixels[i * 4 + 3] = alpha[i];
    }
    gfx::TextureDesc desc;
    desc.width = static_cast<std::uint32_t>(width);
    desc.height = static_cast<std::uint32_t>(height);
    const gfx::TextureHandle texture = gfx::CreateTexture(desc);
    if (texture != gfx::kNullTexture) {
        gfx::UpdateTextureNow(texture, 0, 0, 0, desc.width, desc.height, pixels.data());
    }
    return texture;
}

// em and rim are in the window's pixels.
const Letters *LettersOf(const std::string &font, const std::string &text, float em, float rim) {
    static std::list<Letters> made; // The last one used first.
    std::string               key = font + "|" + std::to_string(em) + "|" + text;
    for (auto one = made.begin(); one != made.end(); ++one) {
        if (one->key == key) {
            made.splice(made.begin(), made, one);
            return &made.front();
        }
    }
    const ttffont::Face *face = FontOf(font);
    if (face == nullptr || !mgPortRendererReady()) {
        return nullptr;
    }

    struct Mark {
        std::vector<unsigned char> alpha;
        int                        x = 0;
        int                        y = 0;
        int                        width = 0;
        int                        height = 0;
    };

    std::vector<Mark> marks;
    float             pen = 0;
    int               left = 0;
    int               top = 0;
    int               right = 1;
    int               low = 1;
    for (std::size_t at = 0; at < text.size();) {
        const char32_t letter = text::NextCharacter(text, at);
        float          advance = 0.5f;
        face->GetAdvance(letter, advance);
        Mark        mark;
        const float whole = std::floor(pen);
        if (letter != U' ' && face->RenderGlyph(letter, em, em, pen - whole, 0.0f, mark.alpha, mark.width, mark.height, mark.x, mark.y) &&
            mark.width > 0 && mark.height > 0) {
            mark.x += static_cast<int>(whole);
            left = std::min(left, mark.x);
            top = std::min(top, mark.y);
            right = std::max(right, mark.x + mark.width);
            low = std::max(low, mark.y + mark.height);
            marks.push_back(std::move(mark));
        }
        pen += advance * em;
    }
    const int                 width = std::min(right - left, 4096);
    const int                 height = std::min(low - top, 1024);
    std::vector<std::uint8_t> alpha(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
    for (const Mark &mark : marks) {
        for (int y = 0; y < mark.height; ++y) {
            for (int x = 0; x < mark.width; ++x) {
                const int to_x = mark.x - left + x;
                const int to_y = mark.y - top + y;
                if (to_x < width && to_y < height) {
                    auto &pixel = alpha[static_cast<std::size_t>(to_y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(to_x)];
                    pixel = std::max(pixel, mark.alpha[static_cast<std::size_t>(y) * static_cast<std::size_t>(mark.width) + static_cast<std::size_t>(x)]);
                }
            }
        }
    }
    // The letters are put in the middle of a picture of the rim's size, so that both go in the same place.
    const text::OutlineImage  around = text::OutlineRimOf(alpha, width, height, 1.0f, 1.0f, std::max(rim, 0.5f));
    const int                 wide = width + around.margin_x * 2;
    const int                 tall = height + around.margin_y * 2;
    std::vector<std::uint8_t> letters(static_cast<std::size_t>(wide) * static_cast<std::size_t>(tall));
    for (int y = 0; y < height; ++y) {
        std::copy_n(alpha.begin() + static_cast<std::ptrdiff_t>(y) * width, width,
                    letters.begin() + static_cast<std::ptrdiff_t>(y + around.margin_y) * wide + around.margin_x);
    }
    if (made.size() >= 48) {
        gfx::DestroyTexture(made.back().letters);
        gfx::DestroyTexture(made.back().rim);
        made.pop_back();
    }
    Letters &one = made.emplace_front();
    one.key = std::move(key);
    one.width = wide;
    one.height = tall;
    one.left = left - around.margin_x;
    one.top = top - around.margin_y;
    one.advance = pen;
    if (!marks.empty()) {
        one.letters = AlphaPicture(letters, wide, tall);
        one.rim = AlphaPicture(around.alpha, wide, tall);
    }
    return &one;
}

/**
 *
 * fnfui.letters: a text in one of the fonts in the editor's own fonts folder, by the font's name, the text, where its pen
 * starts and its baseline is, its size in rows, red, green, blue and opacity, and how thick its black rim is in rows.
 * Returns its width, or nothing when there is no such font.
 *
 */
int UiLetters(lua_State *lua) {
    const std::string font = NameOf(lua, 1);
    const std::string text = luaL_checkstring(lua, 2);
    const float       x = NumberOf(lua, 3);
    const float       base = NumberOf(lua, 4);
    if (!mgPortRendererReady()) {
        return 0;
    }
    const auto     mapping = gfx::GetUiMapping(gfx::kMainTarget);
    const float    across = mapping.scale_x > 0 ? mapping.scale_x : 1.0f;
    const float    down = mapping.scale_y > 0 ? mapping.scale_y : 1.0f;
    const float    em = std::clamp(NumberOf(lua, 5) * down, 6.0f, 256.0f);
    const Letters *letters = LettersOf(font, text, em, NumberOf(lua, 10) * down);
    if (letters == nullptr) {
        return 0;
    }
    Shape shape;
    shape.kind = Shape::Kind::Image;
    shape.cut = {0.0f, 0.0f, static_cast<float>(letters->width), static_cast<float>(letters->height)};
    shape.x = x + static_cast<float>(letters->left) / across;
    shape.y = base + static_cast<float>(letters->top) / down;
    shape.w = static_cast<float>(letters->width) / across;
    shape.h = static_cast<float>(letters->height) / down;
    if (letters->letters != gfx::kNullTexture && letters->rim != gfx::kNullTexture) {
        shape.image = letters->rim;
        shape.color = {0, 0, 0, ColorOf(lua, 9, 255)};
        Add(Shape(shape));
        shape.image = letters->letters;
        shape.color = {ColorOf(lua, 6, 255), ColorOf(lua, 7, 255), ColorOf(lua, 8, 255), ColorOf(lua, 9, 255)};
        Add(std::move(shape));
    }
    lua_pushnumber(lua, letters->advance / across);
    return 1;
}

void Prepare(mgCDrawPrim &prim, mgCTexture *texture) {
    prim.Initialize(nullptr, nullptr);
    prim.DepthTestEnable(1);
    prim.DepthTest(MG_DEPTH_TEST_ALWAYS);
    prim.ZMask(MG_Z_MASK_MASKED);
    prim.TextureMapEnable(texture != nullptr ? 1 : 0);
    prim.AlphaBlendEnable(1);
    prim.AlphaBlend(MG_ALPHA_BLEND_NORMAL);
    prim.AlphaTestEnable(0);
    prim.Bilinear(1);
    prim.Coord(0);
}

// As two triangles: a plain rectangle that reaches the edge of the 4:3 frame is carried on to the window's.
void DrawCorners(mgCDrawPrim &prim, const Shape &shape, bool textured) {
    const float u[2] = {shape.cut[0], shape.cut[0] + shape.cut[2]};
    const float v[2] = {shape.cut[1], shape.cut[1] + shape.cut[3]};
    const float x[2] = {shape.x, shape.x + shape.w};
    const float y[2] = {shape.y, shape.y + shape.h};
    for (const auto &[right, low] : {
             std::pair{0, 0},
             std::pair{1, 0},
             std::pair{0, 1},
             std::pair{0, 1},
             std::pair{1, 0},
             std::pair{1, 1}
    }) {
        if (textured) {
            prim.TextureCrd(static_cast<int>(u[right]), static_cast<int>(v[low]));
        }
        prim.Vertex(x[right], y[low], 0.0f);
    }
}

void DrawBox(float x, float y, float w, float h, const std::array<std::uint8_t, 4> &color) {
    mgCDrawPrim prim;
    Prepare(prim, nullptr);
    prim.Begin(MG_PRIM_TRIANGLE);
    prim.Color(color[0], color[1], color[2], color[3]);
    DrawCorners(prim, {.x = x, .y = y, .w = w, .h = h}, false);
    prim.End();
}

void DrawImage(const Shape &shape) {
    gfx::DrawState state = mgPortDrawState();
    state.blend = true;
    state.alpha = gfx::GsBlend{.a = 0, .b = 1, .c = 0, .d = 1, .fix = 0x80};
    state.depth_test = gfx::DepthTest::Always;
    state.depth_write = false;
    state.alpha_test = false;
    state.fog = false;
    state.stencil_test = false;
    state.scissor = false;
    state.cull = gfx::CullMode::None;
    gfx::TextureBinding binding;
    binding.texture = shape.image;
    std::array<gfx::Vertex2D, 6> corners{};
    std::size_t                  at = 0;
    for (const auto &[right, low] : {
             std::pair{0.0f, 0.0f},
             std::pair{1.0f, 0.0f},
             std::pair{0.0f, 1.0f},
             std::pair{0.0f, 1.0f},
             std::pair{1.0f, 0.0f},
             std::pair{1.0f, 1.0f}
    }) {
        gfx::Vertex2D &corner = corners[at++];
        corner.x = shape.x + shape.w * right;
        corner.y = shape.y + shape.h * low;
        corner.u = shape.cut[0] + shape.cut[2] * right;
        corner.v = shape.cut[1] + shape.cut[3] * low;
        std::ranges::copy(shape.color, corner.color);
    }
    mgPortDraw2D(gfx::Primitive::Triangles, corners, binding, state);
}

// The border of the game's own windows, in nine pieces of which the middle stays free. Its opening is where the contents
// are, so the border itself lies outside them.
void DrawFrame(const Shape &shape) {
    struct Cut {
        int x;
        int y;
        int w;
        int h;
    };

    const auto part = [](VersatileWinPart which) { return Cut{.x = data[which][0], .y = data[which][1], .w = data[which][2], .h = data[which][3]}; };
    // A small one is that of the windows that float over a list.
    const bool               small = shape.size != 0;
    const std::array<Cut, 8> cuts = small ? std::array<Cut, 8>{
                                                Cut{0x70, 0,    7,    9   },
                                                Cut{0x77, 0,    0x22, 9   },
                                                Cut{0x99, 0,    7,    9   },
                                                Cut{0x70, 9,    7,    0x1E},
                                                Cut{0x99, 9,    7,    0x1E},
                                                Cut{0x70, 0x27, 7,    9   },
                                                Cut{0x77, 0x27, 0x22, 9   },
                                                Cut{0x99, 0x27, 7,    9   }
    }
                                          : std::array<Cut, 8>{part(VWIN_TOP4_L), part(VWIN_TOP4_C), part(VWIN_TOP4_R), part(VWIN_SIDE_L), part(VWIN_SIDE_R), part(VWIN_BOTTOM_L), part(VWIN_BOTTOM_C), part(VWIN_BOTTOM_R)};
    const int                out_x = small ? 3 : 13;
    const int                out_top = small ? 4 : 12;
    const int                out_low = small ? 4 : 10;
    const int                side = small ? 7 : 0x17;
    const int                end = small ? 9 : 0x19;
    const int                left = static_cast<int>(std::lround(shape.x)) - out_x;
    const int                top = static_cast<int>(std::lround(shape.y)) - out_top;
    const int                width = std::max(static_cast<int>(std::lround(shape.w)) + 2 * out_x - (small ? 0 : 2), 2 * side);
    const int                height = std::max(static_cast<int>(std::lround(shape.h)) + out_top + out_low, 2 * end);

    for (const bool shadow : {true, false}) {
        RGBAQ_TYPE color{};
        color.r = color.g = color.b = shadow ? 0 : 0x80;
        color.a = static_cast<unsigned char>(shadow ? shape.color[3] / 2 : shape.color[3]);
        const int   x = left + (shadow ? 4 : 0);
        const int   y = top + (shadow ? 4 : 0);
        mgCDrawPrim prim;
        MySetPrim(&prim, 1, 0); // Plain sprites.
        const auto piece = [&](const Cut &cut, int px, int py, int pw, int ph) {
            char name[] = "gaiji";
            if (pw > 0 && ph > 0) {
                _set2DSprite(name, &prim, mgRect<int>(px, py, pw, ph), mgRect<int>(cut.x, cut.y, cut.w, cut.h), &color);
            }
        };
        piece(cuts[0], x, y, side, end);
        piece(cuts[1], x + side, y, width - 2 * side, end);
        piece(cuts[2], x + width - side, y, side, end);
        piece(cuts[3], x, y + end, side, height - 2 * end);
        piece(cuts[4], x + width - side, y + end, side, height - 2 * end);
        piece(cuts[5], x, y + height - end, side, end);
        piece(cuts[6], x + side, y + height - end, width - 2 * side, end);
        piece(cuts[7], x + width - side, y + height - end, side, end);
    }
}

void DrawPicture(const Shape &shape) {
    mgTexManager.ReloadTexture(shape.block, static_cast<sceVif1Packet *>(nullptr));
    std::string name = shape.text;
    mgCTexture *texture = mgTexManager.GetTexture(name.data(), -1);
    if (texture == nullptr) {
        return;
    }
    mgCDrawPrim prim;
    Prepare(prim, texture);
    prim.Begin(MG_PRIM_TRIANGLE);
    prim.Texture(texture);
    prim.Color(shape.color[0], shape.color[1], shape.color[2], shape.color[3]);
    DrawCorners(prim, shape, true);
    prim.End();
}

void DrawText(const Shape &shape) {
    CFont font = FontOf(shape.size);
    font.SetFuchi(FUCHI_SHADOW_BLACK);
    font.SetColor(shape.color[0], shape.color[1], shape.color[2], shape.color[3]);
    std::string line = shape.text;
    font.DrawDirect(line.data(), static_cast<int>(std::lround(shape.x)), static_cast<int>(std::lround(shape.y)));
}

// An arrow, in rows from its tip down.
void DrawPointer() {
    constexpr int kRows = 11;
    for (const auto &[inset, color] : {
             std::pair{0.0f, std::array<std::uint8_t, 4>{0, 0, 0, 128}      },
             std::pair{1.0f, std::array<std::uint8_t, 4>{255, 255, 255, 128}}
    }) {
        for (int row = 0; row < kRows; ++row) {
            const float width = (static_cast<float>(row) + 1.0f) * 0.75f - 1.6f * inset;
            if (width > 0.0f && static_cast<float>(row) + inset < kRows) {
                DrawBox(pointer_x + 0.8f * inset, pointer_y + static_cast<float>(row) + 0.5f * inset, width, 1.0f, color);
            }
        }
    }
}

} // namespace

int LayFloor(CMap &map, std::span<const FloorPiece> pieces) {
    if (map.place_parts == nullptr) {
        return 0;
    }
    // The pieces' own copies are kept here, apart from the map's memory, which has no room to lay them again and again.
    constexpr int     kRoom = 0x40000; // Quadwords.
    static u_long128 *room = nullptr;
    static mgCMemory  memory;
    map.ClearPlaceParts();
    memory.stSetBuffer(ArenaRoot(&room, kRoom, "FnfFloor"), kRoom * kArenaHeadroom);
    int laid = 0;
    for (const FloorPiece &piece : pieces) {
        alignas(16) float place[4] = {piece.x, piece.y, piece.z, 1.0f};
        alignas(16) float turn[4] = {0.0f, piece.turn, 0.0f, 1.0f};
        alignas(16) float size[4] = {1.0f, 1.0f, 1.0f, 1.0f};
        std::string       name = piece.name;
        CMapParts        *part = map.PlaceParts(name.data(), place, turn, size, &memory);
        if (part == nullptr) {
            CT_LOG_WARN(Script, "fnf: the piece {} could not be laid", name);
            continue;
        }
        // A dungeon only shows what is near the player; a stage is looked at from anywhere.
        part->far_dist = -1.0f;
        part->fade = 0;
        for (CList<CMapPiece> *one = part->piece_list; one != nullptr; one = one->next) {
            one->data.far_dist = -1.0f;
            one->data.fade = 0;
        }
        ++laid;
    }
    map.PlacePartsEnd();
    return laid;
}

bool Open() { return open; }

bool ClearAir() { return clear_air; }

bool Visiting() { return visiting; }

bool Unlocked() { return ConfigGet().debug_mode || MasterDebugModeOn != 0; }

void Draw() {
    for (const Shape &shape : shapes) {
        switch (shape.kind) {
            case Shape::Kind::Box:
                DrawBox(shape.x, shape.y, shape.w, shape.h, shape.color);
                break;
            case Shape::Kind::Text:
                DrawText(shape);
                break;
            case Shape::Kind::Picture:
                DrawPicture(shape);
                break;
            case Shape::Kind::Image:
                DrawImage(shape);
                break;
            case Shape::Kind::Frame:
                DrawFrame(shape);
                break;
        }
    }
    if (open) {
        MouseSetPointerCursor(true);
        DrawPointer();
    }
}

void Reset() {
    StopRain();
    shapes.clear();
    clear_air = false;
    if (typing) {
        typing = false;
        InputSetTextEntry(false);
    }
    if (open) {
        open = false;
        InputSetMenuMouse(false);
        MouseSetPointerCursor(false);
    }
    if (std::exchange(recording_open, false)) {
        Recording &player = Player();
        player.channel.Close();
        player.track = nullptr;
    }
}

std::optional<std::string> TakeStage(std::string_view map) {
    visiting = stage_map == map && !stage_script.empty();
    if (stage_map != map) {
        return std::nullopt;
    }
    stage_map.clear();
    std::string script = std::exchange(stage_script, {});
    return script.empty() ? std::nullopt : std::optional(std::move(script));
}

bool FileNameAllowed(std::string_view name) {
    if (name.empty() || name.size() > 120 || name.front() == '/' || name.back() == '/' || name.find("//") != std::string_view::npos) {
        return false;
    }
    bool first = true; // Of a folder or the file: no dot there, so no "..", and no space.
    for (const char letter : name) {
        const bool plain = (letter >= 'a' && letter <= 'z') || (letter >= 'A' && letter <= 'Z') || (letter >= '0' && letter <= '9') ||
                           letter == '_' || letter == '-';
        if (!(plain || letter == '/' || (!first && (letter == ' ' || letter == '.')))) {
            return false;
        }
        first = letter == '/';
    }
    return true;
}

void Register(lua_State *lua) {
    constexpr std::pair<const char *, lua_CFunction> functions[] = {
        {"open",        UiOpen      },
        {"input",       UiInput     },
        {"typing",      UiTyping    },
        {"key",         UiKey       },
        {"clear",       UiClear     },
        {"box",         UiBox       },
        {"text",        UiText      },
        {"width",       UiWidth     },
        {"picture",     UiPicture   },
        {"image",       UiImage     },
        {"frame",       UiFrame     },
        {"debug",       UiDebug     },
        {"people",      UiPeople    },
        {"person",      UiPerson    },
        {"villagers",   UiVillagers },
        {"pieces",      UiPieces    },
        {"floor",       UiFloor     },
        {"clear_air",   UiClearAir  },
        {"areas",       UiAreas     },
        {"rain",        UiRain      },
        {"effect_load", UiEffectLoad},
        {"effect",      UiEffect    },
        {"effect_move", UiEffectMove},
        {"effect_runs", UiEffectRuns},
        {"effect_end",  UiEffectEnd },
        {"letters",     UiLetters   },
        {"project",     UiProject   },
        {"hit",         UiHit       },
        {"see",         UiSee       },
        {"maps",        UiMaps      },
        {"stage",       UiStage     },
        {"keep",        UiKeep      },
        {"kept",        UiKept      },
        {"save",        UiSave      },
        {"load",        UiLoad      },
        {"files",       UiFiles     },
        {"motions",     UiMotions   },
        {"mount",       UiMount     },
        {"bones",       UiBones     },
        {"song",        UiSong      },
        {"play",        UiPlay      },
        {"playing",     UiPlaying   },
        {"loudness",    UiLoudness  },
    };
    lua_createtable(lua, 0, static_cast<int>(std::size(functions)));
    for (const auto &[name, function] : functions) {
        lua_pushcfunction(lua, function, name);
        lua_setfield(lua, -2, name);
    }
    lua_pushliteral(lua, "FnfBuild10"); // What the pack's tool looks for in the program, to tell whether it is new enough.
    lua_setfield(lua, -2, "build");
    lua_setreadonly(lua, -1, 1);
    lua_setglobal(lua, "fnfui");
}

} // namespace dc2::fnf::editor
