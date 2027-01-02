#include "fnf_screen.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <numbers>
#include <random>
#include <span>
#include <utility>
#include <vector>

#include "event_func.hpp"
#include "gfx/gfx.hpp"
#include "mglib.hpp"
#include "render/renderer.hpp"

namespace dc2::fnf::screen {
namespace {

constexpr int   kColumns = 32;
constexpr int   kRows = 48;
constexpr int   kLines = 180; // Rows of a picture whose lines move on their own.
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

// How far GlitchShader1 moves a line sideways, as a part of the width; v is the line's place from 0 to 1.
float Fuzz(float v) {
    return SimplexNoise(clock * 15.0f, v * 80.0f) * 0.003f + SimplexNoise(clock, v * 25.0f) * 0.004f;
}

// The picture on its glass. Each of its colours is added on its own, so that they can lie apart.
void DrawPicture(const Look &look, gfx::TextureHandle picture, const mgPortExtent &view) {
    const float width = view.right - view.left;
    const float height = view.bottom - view.top;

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

    const bool         moving = look.fuzz > 0.0f || look.wobble > 0.0f;
    const int          rows = moving ? kLines : kRows;
    const int          columns = look.curve > 0.0f ? kColumns : 1;
    std::vector<float> aside(static_cast<std::size_t>(rows) + 1);
    for (int row = 0; row <= rows && moving; ++row) {
        const float v = static_cast<float>(row) / static_cast<float>(rows);
        aside[static_cast<std::size_t>(row)] =
            (look.fuzz > 0.0f ? Fuzz(v) * look.fuzz * width : 0.0f) +
            look.wobble * 2.5f * std::sin(v * 42.0f + clock * 9.0f) * std::sin(clock * 2.3f + v * 6.0f);
    }

    const int                         colours = look.fringe != 0.0f ? 3 : 1;
    const std::array<float, 3>        bright = {look.red, look.green, look.blue};
    static std::vector<gfx::Vertex2D> grid;
    for (int colour = 0; colour < colours; ++colour) {
        // A colour read from further right shows further left.
        const float apart = colours > 1 ? look.fringe * 0.001f * width * static_cast<float>(1 - colour) : 0.0f;
        const auto  light = [&](int which) { return colours == 1 || colour == which ? 128.0f * bright[static_cast<std::size_t>(which)] : 0.0f; };
        const auto  vertex = [&](int column, int row) {
            const Point at{.x = 2.0f * static_cast<float>(column) / static_cast<float>(columns) - 1.0f,
                            .y = 2.0f * static_cast<float>(row) / static_cast<float>(rows) - 1.0f};
            const Point seen = Bulge(at, look.curve);
            auto        out = Corner(view.left + (seen.x + 1.0f) * 0.5f * width, view.top + (seen.y + 1.0f) * 0.5f * height, light(0), light(1), light(2), 128.0f);
            out.u = view.left + (at.x + 1.0f) * 0.5f * width + apart + aside[static_cast<std::size_t>(row)];
            out.v = view.top + (at.y + 1.0f) * 0.5f * height;
            return out;
        };
        grid.clear();
        for (int row = 0; row < rows; ++row) {
            for (int column = 0; column < columns; ++column) {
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

// GlitchShader1's static at a point, both from 0 to 1. What it reads of its noise depends on the time alone in three places,
// which are handed in.
struct Snow {
    float height = 0.0f;
    float amount = 0.0f;
    float strength = 0.0f;
};

float SnowAt(const Snow &snow, float u, float v) {
    const float x = 5.0f * clock * clock + std::pow(u * 7.0f, 1.2f);
    const float y = std::pow((std::fmod(clock, 100.0f) + 100.0f) * v * 0.3f + 3.0f, snow.height);
    return SimplexNoise(x, std::fmod(y, 289.0f * 64.0f)) > snow.amount ? snow.strength : 0.0f;
}

void AddSnow(std::vector<gfx::Vertex2D> &out, const Look &look, const mgPortExtent &view) {
    constexpr int kAcross = 40;
    constexpr int kDown = 200;
    const Snow    snow{.height = SimplexNoise(9.0f, clock * 1.2f + 3.0f) * 0.3f + 5.0f,
                       .amount = SimplexNoise(1.0f, clock * 1.2f - 6.0f) * 0.1f + 0.3f,
                       .strength = SimplexNoise(-9.75f, clock * 0.6f - 3.0f) * 2.0f + 2.0f};
    if (snow.strength <= 0.01f) {
        return;
    }
    const float cell_w = (view.right - view.left) / kAcross;
    const float cell_h = (view.bottom - view.top) / kDown;
    for (int row = 0; row < kDown; ++row) {
        const float v = (static_cast<float>(row) + 0.5f) / kDown;
        int         from = 0;
        float       run = 0.0f;
        for (int column = 0; column <= kAcross; ++column) {
            // The shader adds up three lines that lie close together; one of them, as strong as all three, looks the same.
            const float here = column < kAcross ? SnowAt(snow, (static_cast<float>(column) + 0.5f) / kAcross, v) * 0.0975f * look.snow : -1.0f;
            if (here == run) {
                continue;
            }
            if (run > 0.0f) {
                const float alpha = 128.0f * std::min(run, 1.0f);
                AddBand(out, view.left + cell_w * static_cast<float>(from), view.top + cell_h * static_cast<float>(row),
                        view.left + cell_w * static_cast<float>(column), view.top + cell_h * static_cast<float>(row + 1), 255.0f, alpha, alpha);
            }
            from = column;
            run = here;
        }
    }
}

// Noise over every pixel, from one square of it that is laid somewhere else each tick.
void DrawGrain(const Look &look, const mgPortExtent &view) {
    constexpr std::uint32_t   kSide = 256;
    static gfx::TextureHandle square = gfx::kNullTexture;
    if (square == gfx::kNullTexture) {
        std::vector<std::uint8_t> pixels(static_cast<std::size_t>(kSide) * kSide * 4);
        std::minstd_rand          specks;
        for (std::size_t at = 0; at < pixels.size(); at += 4) {
            // Lighter or darker by up to 0.225.
            const int value = static_cast<int>(specks() % 115) - 57;
            pixels[at] = pixels[at + 1] = pixels[at + 2] = value > 0 ? 255 : 0;
            pixels[at + 3] = static_cast<std::uint8_t>(std::abs(value));
        }
        gfx::TextureDesc desc;
        desc.width = kSide;
        desc.height = kSide;
        square = gfx::CreateTexture(desc);
        if (square == gfx::kNullTexture) {
            return;
        }
        gfx::UpdateTextureNow(square, 0, 0, 0, kSide, kSide, pixels.data());
    }
    gfx::TextureBinding binding;
    binding.texture = square;
    binding.wrap_u = gfx::Wrap::Repeat;
    binding.wrap_v = gfx::Wrap::Repeat;
    gfx::DrawState state = State();
    state.blend = true;
    state.alpha = gfx::GsBlend{.a = 0, .b = 1, .c = 0, .d = 1, .fix = 0x80};
    std::vector<gfx::Vertex2D> sheet;
    AddBand(sheet, view.left, view.top, view.right, view.bottom, 128.0f, 128.0f * std::min(look.grain, 1.9f), 128.0f * std::min(look.grain, 1.9f));
    const float u = Random(0.0f, static_cast<float>(kSide));
    const float v = Random(0.0f, static_cast<float>(kSide));
    for (gfx::Vertex2D &corner : sheet) {
        // About a speck for each pixel at 1080p.
        corner.u = u + (corner.x - view.left) * 2.4f;
        corner.v = v + (corner.y - view.top) * 1.92f;
    }
    mgPortDraw2D(gfx::Primitive::Triangles, sheet, binding, state);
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
    const float                dim = look.flicker * (1.0f - std::sin(clock * 110.0f)) * 0.5f;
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
        const float height = view.bottom - view.top;
        const float line = height / std::clamp(look.lines, 10.0f, 480.0f);
        const float dark = 128.0f * std::min(look.scanlines, 1.0f);
        const float moved = std::fmod(clock * look.scroll / (2.0f * std::numbers::pi_v<float>), 1.0f) * line;
        for (float y = view.top - line - moved; y < view.bottom; y += line) {
            AddBand(bands, view.left, y, view.right, y + line * 0.5f, 0.0f, 0.0f, dark);
            AddBand(bands, view.left, y + line * 0.5f, view.right, y + line, 0.0f, dark, 0.0f);
        }
    }
    if (look.snow > 0.0f) {
        AddSnow(bands, look, view);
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
    if (look.grain > 0.0f) {
        DrawGrain(look, view);
    }
}

// What one look leaves for the other to do: two that cover the same picture bend it once and keep both their colours apart.
Look Together(const std::optional<Look> &scene, const std::optional<Look> &all) {
    Look look = scene.value_or(all.value_or(Look{}));
    if (scene && all) {
        look.curve = std::max(look.curve, all->curve);
        look.fringe = std::abs(look.fringe) >= std::abs(all->fringe) ? look.fringe : all->fringe;
        look.wobble = std::max(look.wobble, all->wobble);
        look.red *= all->red;
        look.green *= all->green;
        look.blue *= all->blue;
    }
    return look;
}

bool ChangesPicture(const Look &look) {
    return look.curve > 0.0f || look.fringe != 0.0f || look.wobble > 0.0f || look.fuzz > 0.0f || look.red != 1.0f || look.green != 1.0f || look.blue != 1.0f;
}

} // namespace

float SimplexNoise(float x, float y) {
    // 2D simplex noise by Ian McEwan, Ashima Arts (MIT licence), as in https://github.com/ashima/webgl-noise.
    constexpr float kUnskew = 0.211324865405187f;
    constexpr float kSkew = 0.366025403784439f;
    const auto      wrap = [](float value) { return value - std::floor(value * (1.0f / 289.0f)) * 289.0f; };
    const auto      permute = [&](float value) { return wrap((value * 34.0f + 1.0f) * value); };
    const float     skewed = (x + y) * kSkew;
    float           cell_x = std::floor(x + skewed);
    float           cell_y = std::floor(y + skewed);
    const float     back = (cell_x + cell_y) * kUnskew;
    const float     x0 = x - cell_x + back;
    const float     y0 = y - cell_y + back;
    const float     step_x = x0 > y0 ? 1.0f : 0.0f;
    const float     step_y = 1.0f - step_x;
    cell_x = wrap(cell_x);
    cell_y = wrap(cell_y);
    const std::array<Point, 3> corners = {
        Point{.x = x0,                         .y = y0                        },
        Point{.x = x0 - step_x + kUnskew,      .y = y0 - step_y + kUnskew     },
        Point{.x = x0 - 1.0f + 2.0f * kUnskew, .y = y0 - 1.0f + 2.0f * kUnskew}
    };
    const std::array<Point, 3> offsets = {
        Point{.x = 0.0f,   .y = 0.0f  },
        Point{.x = step_x, .y = step_y},
        Point{.x = 1.0f,   .y = 1.0f  }
    };
    float total = 0.0f;
    for (std::size_t i = 0; i < corners.size(); ++i) {
        const auto &[dx, dy] = corners[i];
        float reach = std::max(0.5f - dx * dx - dy * dy, 0.0f);
        reach *= reach;
        reach *= reach;
        const float hash = permute(permute(cell_y + offsets[i].y) + cell_x + offsets[i].x) * (1.0f / 41.0f);
        const float slope = 2.0f * (hash - std::floor(hash)) - 1.0f;
        const float h = std::abs(slope) - 0.5f;
        const float a = slope - std::floor(slope + 0.5f);
        total += reach * (1.79284291400159f - 0.85373472095314f * (a * a + h * h)) * (a * dx + h * dy);
    }
    return 130.0f * total;
}

Point Bulge(Point point, float curve) {
    // tvcrt tells for each place of the screen which part of the picture it shows; this is the way back.
    const float x = point.x / 0.92f;
    const float y = point.y / 0.92f / (1.0f + (x / 4.0f) * (x / 4.0f));
    const Point seen{.x = x / (1.0f + (y / 5.0f) * (y / 5.0f)) / 1.1f, .y = y / 1.1f};
    return {.x = point.x + (seen.x - point.x) * curve, .y = point.y + (seen.y - point.y) * curve};
}

float Shade(Point point, float vignette) {
    const float u = std::clamp((point.x + 1.0f) * 0.5f, 0.0f, 1.0f);
    const float v = std::clamp((point.y + 1.0f) * 0.5f, 0.0f, 1.0f);
    const float glass = 16.0f * u * v * (1.0f - u) * (1.0f - v);
    return 1.0f - std::clamp(vignette, 0.0f, 1.0f) * (1.0f - std::clamp(glass, 0.0f, 1.0f));
}

std::array<float, 3> Tint() {
    const auto &all = looks[static_cast<std::size_t>(Layer::All)];
    return all ? std::array{all->red, all->green, all->blue} : std::array{1.0f, 1.0f, 1.0f};
}

void Set(Layer layer, const std::optional<Look> &look) { looks[static_cast<std::size_t>(layer)] = look; }

namespace {

bool waving = false;

CRaster &Waves() {
    static CRaster waves;
    return waves;
}

} // namespace

void Wave(float amount, float speed, float pitch, int ticks) {
    if (amount > 0.0f) {
        if (!waving) {
            Waves().Initialize();
            Waves().SetParam(0.0f, 0.0f, pitch);
            waving = true;
        }
        Waves().StartRaster(amount, speed, pitch, ticks);
    } else if (waving) {
        Waves().StopRaster(0.0f, -1.0f, -1.0f, ticks);
    }
}

void Reset() {
    waving = false;
    looks.fill(std::nullopt);
    slices.clear();
    slices_left = 0;
}

void Draw(Layer layer) {
    if (waving && layer == Layer::Scene) {
        Waves().StepRaster();
        Waves().DrawRaster();
        waving = Waves().state != RASTER_OFF;
    }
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

    const Look look = Together(scene, all);
    clock = std::fmod(clock + kTick * look.speed, 3600.0f);
    if (ChangesPicture(look) || look.tear > 0.0f) {
        const gfx::TextureHandle picture = gfx::NamedRenderTarget("fnf screen", static_cast<std::uint32_t>(mgScreenWidth),
                                                                  static_cast<std::uint32_t>(mgScreenHeight), false, false, true);
        if (picture != gfx::kNullTexture && gfx::SnapshotFrame(picture)) {
            if (ChangesPicture(look)) {
                DrawPicture(look, picture, view);
            }
            if (look.tear > 0.0f) {
                DrawTears(look, picture, view);
            }
        }
    }
    // What the scene's own look adds belongs under the arrows; the rest is drawn over everything.
    if (scene) {
        DrawTube(*scene, view);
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
