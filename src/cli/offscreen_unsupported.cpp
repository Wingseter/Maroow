#include "offscreen.hpp"

namespace marrow::cli {

OffscreenResult draw_offscreen(const OffscreenRequest&) {
    return {{}, "render_unsupported", "render is not supported on this platform yet."};
}

} // namespace marrow::cli
