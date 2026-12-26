#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "marrow/renderer/module.hpp"

namespace marrow::cli {

struct OffscreenRequest {
    std::vector<renderer::PreparedScene> scenes;
    std::array<float, 16> projection{};
    renderer::TextureImage atlas;
    /// Width and height of every image, in pixels.
    int size{0};
    std::array<std::uint8_t, 3> background{};
};

struct OffscreenResult {
    /// One RGBA8 image per scene, first row at the top.
    std::vector<std::vector<std::uint8_t>> images;
    std::string error_code;
    std::string error_message;

    explicit operator bool() const { return error_code.empty(); }
};

/// @brief Draws every scene on the GPU, each into its own image, without a window.
OffscreenResult draw_offscreen(const OffscreenRequest& request);

} // namespace marrow::cli
