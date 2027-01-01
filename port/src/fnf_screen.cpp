#include "fnf_screen.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <random>
#include <span>
#include <utility>
#include <vector>

#include "gfx/gfx.hpp"
#include "mglib.hpp"
#include "render/renderer.hpp"

namespace dc2::fnf::screen {
namespace {

constexpr int   kColumns = 32;
constexpr int   kRows = 48;
constexpr float kTick = 1.0f / 30.0f;

struct Slice {
    float top = 0.0f;
    float height = 0.0f;
    float shift = 0.0f;
};

std::array<std::optional<Look>, 2> looks;
float                              clock = 0.0f;
std::minstd_rand                   dice; // The same every time, which a game replaying its ticks needs.
std::vector<Slice>                 slices;
int                                slices_left = 0;

float Random(float low, float high) {
    return low + (high - low) * static_cast<float>(dice() % 10001) / 10000.0f;
}

std::uint8_t Byte(float value) { return static_cast<std::uint8_t>(std::clamp(value, 0.0f, 255.0f)); }

gfx::Vertex2D Corner(float x, float y, float r, float g, float b, float a) {
    gfx::Vertex2D vertex{};
    vertex.x = x;
    vertex.y = y;
    vertex.color[0] = Byte(r);
    vertex.color[1] = Byte(g);
    vertex.color[2] = Byte(b);
    vertex.color[3] = Byte(a);
    return vertex;
}

/**
 * A rectangle whose opacity may differ between its top and bottom, as two triangles. Triangles stay as wide as they are
 * told, where the renderer carries a plain rectangle on to the window's edge.
 */
void AddBand(std::vector<gfx::Vertex2D> &out, float left, float top, float right, float bottom, float shade, float top_alpha,
             float bottom_alpha) {
    const auto a = Corner(left, top, shade, shade, shade, top_alpha);
    const auto b = Corner(right, top, shade, shade, shade, top_alpha);
    const auto c = Corner(left, bottom, shade, shade, shade, bottom_alpha);
    const auto d = Corner(right, bottom, shade, shade, shade, bottom_alpha);
    out.insert(out.end(), {a, b, c, c, b, d});
}

gfx::DrawState State() {
    gfx::DrawState state = mgPortDrawState();
    state.blend = false;
    state.depth_test = gfx::DepthTest::Always;
    state.depth_write = false;
    state.alpha_test = false;
    state.fog = false;
    state.stencil_test = false;
    state.scissor = false;
    state.cull = gfx::CullMode::None;
    state.texa_aem = false;
    state.texa_ta0 = 0x80;
    return state;
}

// The picture on its glass. Each of its colours is added on its own, so that they can lie apart.
void DrawPicture(const Look &look, gfx::TextureHandle picture, const mgPortExtent &view) {
    const float width = view.right - view.left;
    const float height = view.bottom - view.top;
    const float drift = look.fringe * (1.0f + 0.35f * std::sin(clock * 1.7f));

    gfx::DrawState state = State();
    // What the glass leaves free is black.
    std::vector<gfx::Vertex2D> black;
    AddBand(black, view.left, view.top, view.right, view.bottom, 0.0f, 128.0f, 128.0f);
    mgPortDraw2D(gfx::Primitive::Triangles, black, gfx::TextureBinding{}, state);

    gfx::TextureBinding binding;
    binding.texture = picture;
    binding.ignore_alpha = true;
    state.blend = true;
    state.alpha = gfx::GsBlend{.a = 0, .b = 2, .c = 2, .d = 1, .fix = 0x80};

    const int                  colours = look.fringe > 0.0f ? 3 : 1;
    std::vector<gfx::Vertex2D> grid;
    for (int colour = 0; colour < colours; ++colour) {
        const float apart = drift * static_cast<float>(colour - 1) * static_cast<float>(colours > 1);
        const auto  vertex = [&](int column, int row) {
            const Point at{.x = 2.0f * static_cast<float>(column) / kColumns - 1.0f, .y = 2.0f * static_cast<float>(row) / kRows - 1.0f};
            const Point seen = Bulge(at, look.curve);
            auto        out = Corner(view.left + (seen.x + 1.0f) * 0.5f * width, view.top + (seen.y + 1.0f) * 0.5f * height,
                              colours == 1 || colour == 0 ? 128.0f : 0.0f, colours == 1 || colour == 1 ? 128.0f : 0.0f,
                              colours == 1 || colour == 2 ? 128.0f : 0.0f, 128.0f);
            const float sway = look.wobble * 2.5f * std::sin(at.y * 21.0f + clock * 9.0f) * std::sin(clock * 2.3f + at.y * 3.0f);
            out.u = view.left + (at.x + 1.0f) * 0.5f * width + apart + sway;
            out.v = view.top + (at.y + 1.0f) * 0.5f * height;
            return out;
        };
        grid.clear();
        for (int row = 0; row < kRows; ++row) {
            for (int column = 0; column < kColumns; ++column) {
                const auto a = vertex(column, row);
                const auto b = vertex(column + 1, row);
                const auto c = vertex(column, row + 1);
                const auto d = vertex(column + 1, row + 1);
                grid.insert(grid.end(), {a, b, c, c, b, d});
            }
        }
        mgPortDraw2D(gfx::Primitive::Triangles, grid, binding, state);
    }
}

// Slices of the picture pulled aside, a new set every few ticks.
void DrawTears(const Look &look, gfx::TextureHandle picture, const mgPortExtent &view) {
    if (--slices_left <= 0) {
        slices.clear();
        slices_left = static_cast<int>(Random(2.0f, 6.0f) / std::max(look.speed, 0.1f)) + 1;
        if (Random(0.0f, 1.0f) < 0.35f + 0.4f * look.tear) {
            const int count = static_cast<int>(Random(1.0f, 2.0f + 7.0f * look.tear));
            for (int i = 0; i < count; ++i) {
                slices.push_back({.top = Random(view.top, view.bottom - 8.0f), .height = Random(3.0f, 8.0f + 40.0f * look.tear), .shift = Random(-60.0f, 60.0f) * look.tear});
            }
        }
    }
    if (slices.empty()) {
        return;
    }
    gfx::TextureBinding binding;
    binding.texture = picture;
    binding.ignore_alpha = true;
    std::vector<gfx::Vertex2D> black;
    for (const Slice &slice : slices) {
        AddBand(black, view.left, slice.top, view.right, std::min(slice.top + slice.height, view.bottom), 0.0f, 128.0f, 128.0f);
    }
    gfx::DrawState state = State();
    mgPortDraw2D(gfx::Primitive::Triangles, black, gfx::TextureBinding{}, state);
    state.blend = true;
    state.alpha = gfx::GsBlend{.a = 0, .b = 2, .c = 2, .d = 1, .fix = 0x80};
    std::vector<gfx::Vertex2D> strips;
    for (int colour = 0; colour < 3; ++colour) {
        for (const Slice &slice : slices) {
            const float bottom = std::min(slice.top + slice.height, view.bottom);
            const float shift = slice.shift * (1.0f + 0.25f * static_cast<float>(colour - 1));
            const auto  corner = [&](float x, float y) {
                auto out = Corner(x, y, colour == 0 ? 128.0f : 0.0f, colour == 1 ? 128.0f : 0.0f, colour == 2 ? 128.0f : 0.0f, 128.0f);
                out.u = x - shift;
                out.v = y;
                return out;
            };
            const auto a = corner(view.left, slice.top);
            const auto b = corner(view.right, slice.top);
            const auto c = corner(view.left, bottom);
            const auto d = corner(view.right, bottom);
            strips.insert(strips.end(), {a, b, c, c, b, d});
        }
    }
    mgPortDraw2D(gfx::Primitive::Triangles, strips, binding, state);
}

// What the tube itself adds: its dark corners and trembling light, its lines, the band that wanders down and the snow.
void DrawTube(const Look &look, const mgPortExtent &view) {
    gfx::DrawState state = State();
    state.blend = true;
    state.alpha = gfx::GsBlend{.a = 0, .b = 1, .c = 0, .d = 1, .fix = 0x80};
    std::vector<gfx::Vertex2D> bands;
    const float                dim = 0.07f * look.flicker * (1.0f + std::sin(clock * 110.0f)) * 0.5f;
    if (look.vignette > 0.0f || dim > 0.0f) {
        const auto corner = [&](int column, int row) {
            const Point at{.x = 2.0f * static_cast<float>(column) / kColumns - 1.0f, .y = 2.0f * static_cast<float>(row) / kRows - 1.0f};
            return Corner(view.left + (at.x + 1.0f) * 0.5f * (view.right - view.left), view.top + (at.y + 1.0f) * 0.5f * (view.bottom - view.top),
                          0.0f, 0.0f, 0.0f, 128.0f * (1.0f - Shade(at, look.vignette) * (1.0f - dim)));
        };
        for (int row = 0; row < kRows; ++row) {
            for (int column = 0; column < kColumns; ++column) {
                const auto a = corner(column, row);
                const auto b = corner(column + 1, row);
                const auto c = corner(column, row + 1);
                const auto d = corner(column + 1, row + 1);
                bands.insert(bands.end(), {a, b, c, c, b, d});
            }
        }
    }
    if (look.scanlines > 0.0f) {
        constexpr float kLine = 4.0f; // Rows from one dark line to the next.
        const float     dark = 128.0f * std::min(look.scanlines, 1.0f);
        for (float y = view.top - kLine + std::fmod(clock * 1.2f, kLine); y < view.bottom; y += kLine) {
            AddBand(bands, view.left, y, view.right, y + kLine * 0.5f, 0.0f, 0.0f, dark);
            AddBand(bands, view.left, y + kLine * 0.5f, view.right, y + kLine, 0.0f, dark, 0.0f);
        }
    }
    if (look.roll > 0.0f) {
        const float height = (view.bottom - view.top) * 0.22f;
        const float y = view.top - height + std::fmod(clock * 46.0f, view.bottom - view.top + height);
        AddBand(bands, view.left, y, view.right, y + height * 0.8f, 255.0f, 0.0f, 20.0f * look.roll);
        AddBand(bands, view.left, y + height * 0.8f, view.right, y + height, 255.0f, 20.0f * look.roll, 0.0f);
    }
    if (look.noise > 0.0f) {
        for (int i = 0; i < 70; ++i) {
            const float x = Random(view.left, view.right);
            const float y = Random(view.top, view.bottom);
            const float alpha = Random(4.0f, 46.0f) * look.noise;
            AddBand(bands, x, y, x + Random(1.0f, 9.0f), y + 1.0f, 255.0f, alpha, alpha);
        }
    }
    if (!bands.empty()) {
        mgPortDraw2D(gfx::Primitive::Triangles, bands, gfx::TextureBinding{}, state);
    }
}

} // namespace

Point Bulge(Point point, float curve) {
    const float bend = 0.12f * curve;
    return {.x = point.x * (1.0f - bend * point.y * point.y), .y = point.y * (1.0f - bend * 1.25f * point.x * point.x)};
}

float Shade(Point point, float vignette) {
    const float u = std::clamp((point.x + 1.0f) * 0.5f, 0.0f, 1.0f);
    const float v = std::clamp((point.y + 1.0f) * 0.5f, 0.0f, 1.0f);
    const float glass = std::pow(std::clamp(16.0f * u * v * (1.0f - u) * (1.0f - v), 0.0f, 1.0f), 0.3f);
    return 1.0f + (glass - 1.0f) * std::clamp(vignette, 0.0f, 1.0f);
}

void Set(Layer layer, const std::optional<Look> &look) { looks[static_cast<std::size_t>(layer)] = look; }

void Reset() {
    looks.fill(std::nullopt);
    slices.clear();
    slices_left = 0;
}

void Draw(Layer layer) {
    const auto &scene = looks[static_cast<std::size_t>(Layer::Scene)];
    const auto &all = looks[static_cast<std::size_t>(Layer::All)];
    if ((!scene && !all) || mgPortCurrentTarget() != gfx::kMainTarget) {
        return;
    }
    const mgPortExtent view = mgPortVisibleExtent();
    if (layer == Layer::All) {
        if (all) {
            DrawTube(*all, view);
        }
        return;
    }

    Look look = scene.value_or(all.value_or(Look{}));
    if (scene && all) {
        look.curve = std::max(look.curve, all->curve);
        look.fringe = std::max(look.fringe, all->fringe);
        look.wobble = std::max(look.wobble, all->wobble);
    }
    clock = std::fmod(clock + kTick * look.speed, 3600.0f);
    if (look.curve > 0.0f || look.fringe > 0.0f || look.wobble > 0.0f || look.tear > 0.0f) {
        const gfx::TextureHandle picture = gfx::NamedRenderTarget("fnf screen", static_cast<std::uint32_t>(mgScreenWidth),
                                                                  static_cast<std::uint32_t>(mgScreenHeight), false, false, true);
        if (picture != gfx::kNullTexture && gfx::SnapshotFrame(picture)) {
            if (look.curve > 0.0f || look.fringe > 0.0f || look.wobble > 0.0f) {
                DrawPicture(look, picture, view);
            }
            if (look.tear > 0.0f) {
                DrawTears(look, picture, view);
            }
        }
    }
    if (!all) {
        DrawTube(look, view);
    }
}

bool Bends() {
    const auto &all = looks[static_cast<std::size_t>(Layer::All)];
    return all && all->curve > 0.0f;
}

Point Bend(Point place) {
    const auto &all = looks[static_cast<std::size_t>(Layer::All)];
    if (!all) {
        return place;
    }
    const mgPortExtent view = mgPortVisibleExtent(gfx::kMainTarget);
    const float        width = std::max(view.right - view.left, 1.0f);
    const float        height = std::max(view.bottom - view.top, 1.0f);
    const Point        seen = Bulge({.x = 2.0f * (place.x - view.left) / width - 1.0f, .y = 2.0f * (place.y - view.top) / height - 1.0f}, all->curve);
    return {.x = view.left + (seen.x + 1.0f) * 0.5f * width, .y = view.top + (seen.y + 1.0f) * 0.5f * height};
}

} // namespace dc2::fnf::screen
