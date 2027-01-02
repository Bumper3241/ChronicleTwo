#include "fnf_video.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <utility>

#include "gfx/gfx.hpp"
#include "log/log.hpp"
#include "mglib.hpp"
#include "render/renderer.hpp"
#include "video/player.hpp"

namespace dc2::fnf::film {
namespace {

struct Film {
    std::string                           path;
    std::unique_ptr<::video::MoviePlayer> player; // None when the path cannot be played.
    gfx::TextureHandle                    texture = gfx::kNullTexture;
    std::uint32_t                         width = 0;
    std::uint32_t                         height = 0;
    double                                last = 0.0;
    bool                                  started = false;
    Window                                window;
};

Film film;

void Open(const std::string &path) {
    Reset();
    film.path = path;
    auto player = std::make_unique<::video::MoviePlayer>();
    // No set size: pictures keep their own.
    if (player->Open(std::filesystem::path(path), false)) {
        film.player = std::move(player);
    } else {
        CT_LOG_WARN(Movie, "fnf: {} not found or not a playable MP4", path);
    }
}

void Upload() {
    const auto width = static_cast<std::uint32_t>(film.player->Width());
    const auto height = static_cast<std::uint32_t>(film.player->Height());
    if (!mgPortRendererReady() || width == 0 || height == 0) {
        return;
    }
    if (film.texture == gfx::kNullTexture || film.width != width || film.height != height) {
        if (film.texture != gfx::kNullTexture) {
            gfx::DestroyTexture(film.texture);
        }
        gfx::TextureDesc desc;
        desc.width = width;
        desc.height = height;
        film.texture = gfx::CreateTexture(desc);
        film.width = width;
        film.height = height;
    }
    if (film.texture != gfx::kNullTexture) {
        gfx::UpdateTexture(film.texture, 0, 0, 0, width, height, film.player->Rgba().data(), width);
    }
}

} // namespace

bool Show(const std::string &path, double ms, const Window &window) {
    if (path.empty() || !std::isfinite(ms)) {
        Reset();
        return false;
    }
    if (path != film.path || (film.player != nullptr && film.started && ms < film.last - 250.0)) {
        Open(path); // Another film, or the song has gone back.
    }
    if (film.player == nullptr) {
        return false;
    }
    film.last = ms;
    film.window = window;
    film.started = true;
    if (film.player->Advance(std::llround(std::max(ms, 0.0) * 90.0)) && film.player->HasPicture()) {
        Upload();
    }
    return !film.player->Ended();
}

void Reset() {
    if (film.texture != gfx::kNullTexture) {
        gfx::DestroyTexture(film.texture);
    }
    film = {};
}

void Draw() {
    if (film.player == nullptr || mgPortCurrentTarget() != gfx::kMainTarget) {
        return;
    }
    const mgPortExtent view = mgPortVisibleExtent();
    gfx::DrawState     state = mgPortDrawState();
    state.blend = false;
    state.depth_test = gfx::DepthTest::Always;
    state.depth_write = false;
    state.alpha_test = false;
    state.fog = false;
    state.stencil_test = false;
    state.scissor = false;
    state.cull = gfx::CullMode::None;
    const auto fill = [&](float left, float top, float right, float bottom, gfx::TextureHandle texture, std::uint8_t light) {
        std::array<gfx::Vertex2D, 6> corners{};
        std::size_t                  at = 0;
        for (const auto &[x, y] : {
                 std::pair{0.0f, 0.0f},
                 std::pair{1.0f, 0.0f},
                 std::pair{0.0f, 1.0f},
                 std::pair{0.0f, 1.0f},
                 std::pair{1.0f, 0.0f},
                 std::pair{1.0f, 1.0f}
        }) {
            gfx::Vertex2D &corner = corners[at++];
            corner.x = left + (right - left) * x;
            corner.y = top + (bottom - top) * y;
            corner.u = static_cast<float>(film.width) * x;
            corner.v = static_cast<float>(film.height) * y;
            corner.color[0] = corner.color[1] = corner.color[2] = light;
            corner.color[3] = 128;
        }
        gfx::TextureBinding binding;
        binding.texture = texture;
        mgPortDraw2D(gfx::Primitive::Triangles, corners, binding, state);
    };
    const Window window = film.window;
    const bool   whole = window.size >= 1.0f;
    if (whole || window.alone) {
        fill(view.left, view.top, view.right, view.bottom, gfx::kNullTexture, 0);
    }
    if (film.texture == gfx::kNullTexture) {
        return;
    }
    // A unit across is 4/3 * 480/512 as wide as a row is tall.
    constexpr float kUnit = 1.25f;
    const float     width = view.right - view.left;
    const float     height = view.bottom - view.top;
    const float     across = width * kUnit / static_cast<float>(film.width);
    const float     scale = whole ? std::min(across, height / static_cast<float>(film.height)) : across * std::max(window.size, 0.02f);
    const float     half_w = static_cast<float>(film.width) * scale / kUnit * 0.5f;
    const float     half_h = static_cast<float>(film.height) * scale * 0.5f;
    const float     x = view.left + width * (whole ? 0.5f : window.x);
    const float     y = view.top + height * (whole ? 0.5f : window.y);
    fill(x - half_w, y - half_h, x + half_w, y + half_h, film.texture, 128);
}

} // namespace dc2::fnf::film
