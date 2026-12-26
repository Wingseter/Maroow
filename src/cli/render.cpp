#include "render.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <limits>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "agent_dispatch_internal.hpp"
#include "atlas_packer.hpp"
#include "marrow/editor/session.hpp"
#include "marrow/renderer/module.hpp"
#include "offscreen.hpp"

namespace marrow::cli {

namespace json = marrow::runtime::json;
using editor::AgentDispatchResult;
using editor::agent_detail::number_value;
using editor::agent_detail::string_value;

namespace {

using Color = std::array<std::uint8_t, 3>;

constexpr double kTimeTolerance = 1e-6;
constexpr double kFrameMargin = 0.1;
constexpr int kMaxSheetSide = 4096;
// Both stand out on a light and on a dark background.
constexpr Color kBoneColor{{0xD0, 0x00, 0x6F}};
constexpr Color kJointColor{{0x00, 0x57, 0xFF}};

/// The square part of the world that an image shows, y pointing up.
struct Frame {
    double center_x{0.0};
    double center_y{0.0};
    double extent{1.0};
};

struct RenderOptions {
    std::optional<std::string> animation;
    std::vector<double> times;
    int size{512};
    std::optional<std::vector<std::string>> skins;
    Color background{{0x80, 0x88, 0x90}};
    bool bones{false};
    bool sheet{false};
    std::optional<Frame> frame;
    std::filesystem::path out;
};

struct Bounds {
    double min_x{std::numeric_limits<double>::infinity()};
    double min_y{std::numeric_limits<double>::infinity()};
    double max_x{-std::numeric_limits<double>::infinity()};
    double max_y{-std::numeric_limits<double>::infinity()};

    bool empty() const { return min_x > max_x; }

    void include(double x, double y) {
        min_x = std::min(min_x, x);
        min_y = std::min(min_y, y);
        max_x = std::max(max_x, x);
        max_y = std::max(max_y, y);
    }
};

AgentDispatchResult refuse(std::string error_code, std::string message) {
    return editor::agent_detail::make_error(
        std::move(message), "render", nullptr, std::move(error_code));
}

/// Drops float noise from a number that is printed and may be passed back.
double rounded(double value, double steps_per_unit) {
    return std::round(value * steps_per_unit) / steps_per_unit + 0.0;
}

std::optional<Color> parse_color(const std::string& text) {
    if (text.size() != 7U || text.front() != '#' ||
        text.find_first_not_of("0123456789abcdefABCDEF", 1U) != std::string::npos) {
        return std::nullopt;
    }
    const unsigned long value = std::stoul(text.substr(1U), nullptr, 16);
    return Color{{
        static_cast<std::uint8_t>(value >> 16U),
        static_cast<std::uint8_t>((value >> 8U) & 0xFFU),
        static_cast<std::uint8_t>(value & 0xFFU)}};
}

/// Reads arguments that fit the schema of `render`, which the caller has checked.
/// @return What is wrong with a value beyond that, or nothing.
std::string read_options(const json::Value& args, RenderOptions* options) {
    for (const auto& [name, value] : args.as_object()) {
        if (name == "animation") {
            options->animation = value.as_string();
        } else if (name == "times") {
            for (const json::Value& time : value.as_array()) {
                options->times.push_back(time.as_number());
            }
        } else if (name == "size") {
            options->size = static_cast<int>(value.as_number());
        } else if (name == "skins") {
            options->skins.emplace();
            for (const json::Value& skin : value.as_array()) {
                options->skins->push_back(skin.as_string());
            }
        } else if (name == "background") {
            const std::optional<Color> color = parse_color(value.as_string());
            if (!color.has_value()) {
                return "background must be a colour such as #808890.";
            }
            options->background = *color;
        } else if (name == "bones") {
            options->bones = value.as_boolean();
        } else if (name == "sheet") {
            options->sheet = value.as_boolean();
        } else if (name == "frame") {
            const json::Value::Array& numbers = value.as_array();
            options->frame =
                Frame{numbers[0].as_number(), numbers[1].as_number(), numbers[2].as_number()};
            if (options->frame->extent <= 0.0) {
                return "frame must be [centre x, centre y, side length] with a side above 0.";
            }
        } else if (name == "out") {
            if (value.as_string().empty()) {
                return "out must be the path of a directory.";
            }
            options->out = value.as_string();
        }
    }
    if (!options->times.empty() && !options->animation.has_value()) {
        return "times needs an animation; without one the setup pose is drawn.";
    }
    return {};
}

/// What reaches the image: clipped regions count with the part that is left of them.
void include_drawn(const renderer::PreparedScene& scene, Bounds* bounds) {
    const auto include_box = [&](const auto& command) {
        if (command.has_bounds) {
            bounds->include(command.bounds_min.x, command.bounds_min.y);
            bounds->include(command.bounds_max.x, command.bounds_max.y);
        }
    };
    for (const renderer::PreparedDrawCommand& command : scene.draw_commands) {
        if (const auto* region = renderer::region_attachment_command(command)) {
            for (const renderer::RegionAttachmentVertex& vertex : region->masked_vertices) {
                bounds->include(vertex.position.x, vertex.position.y);
            }
        } else if (const auto* mesh = renderer::dynamic_mesh_attachment_command(command)) {
            include_box(*mesh);
        } else if (const auto* stroke = renderer::stroke_command(command)) {
            include_box(*stroke);
        }
    }
}

void include_bones(const renderer::PreparedScene& scene, Bounds* bounds) {
    for (const runtime::BoneWorldTransform& bone : scene.bone_palette) {
        bounds->include(bone.world_x, bone.world_y);
    }
}

Frame frame_around(const std::vector<renderer::PreparedScene>& scenes, bool bones) {
    Bounds bounds;
    for (const renderer::PreparedScene& scene : scenes) {
        include_drawn(scene, &bounds);
    }
    if (bones || bounds.empty()) {
        for (const renderer::PreparedScene& scene : scenes) {
            include_bones(scene, &bounds);
        }
    }
    if (bounds.empty()) {
        return {};
    }
    const double side = std::max(bounds.max_x - bounds.min_x, bounds.max_y - bounds.min_y);
    const double extent = rounded(side * (1.0 + 2.0 * kFrameMargin), 1e3);
    return {
        rounded((bounds.min_x + bounds.max_x) / 2.0, 1e3),
        rounded((bounds.min_y + bounds.max_y) / 2.0, 1e3),
        extent > 0.0 ? extent : 1.0};
}

std::array<float, 16> projection_matrix(const Frame& frame) {
    const double scale = 2.0 / frame.extent;
    std::array<float, 16> matrix{};
    matrix[0] = static_cast<float>(scale);
    matrix[5] = static_cast<float>(scale);
    matrix[10] = -1.0f;
    matrix[12] = static_cast<float>(-frame.center_x * scale);
    matrix[13] = static_cast<float>(-frame.center_y * scale);
    matrix[15] = 1.0f;
    return matrix;
}

/// Draws the bones over a finished image: a line to each parent and a square at each origin.
class BoneOverlay {
public:
    BoneOverlay(const Frame& frame, int size, std::vector<std::uint8_t>* image)
        : frame_(frame), size_(size), image_(image) {}

    void draw(
        const std::vector<runtime::BoneData>& bones,
        const std::vector<runtime::BoneWorldTransform>& transforms) {
        for (std::size_t index = 0U; index < transforms.size(); ++index) {
            if (const auto parent = bones[index].parent_index) {
                draw_line(pixel(transforms[*parent]), pixel(transforms[index]));
            }
        }
        for (const runtime::BoneWorldTransform& transform : transforms) {
            fill(pixel(transform), 5, 5, kJointColor);
        }
    }

private:
    using Point = std::array<double, 2>;

    Point pixel(const runtime::BoneWorldTransform& bone) const {
        const double scale = size_ / frame_.extent;
        return {{
            (bone.world_x - frame_.center_x) * scale + size_ / 2.0,
            (frame_.center_y - bone.world_y) * scale + size_ / 2.0}};
    }

    void draw_line(const Point& from, const Point& to) {
        const std::size_t along = std::abs(to[0] - from[0]) >= std::abs(to[1] - from[1]) ? 0U : 1U;
        const std::size_t across = 1U - along;
        const double first = std::max(std::floor(std::min(from[along], to[along])), 0.0);
        const double last = std::min(std::max(from[along], to[along]), double(size_));
        const double slope = (to[across] - from[across]) / (to[along] - from[along]);
        for (double position = first + 0.5; position < last; position += 1.0) {
            Point center;
            center[along] = position;
            center[across] = from[across] + (position - from[along]) * slope;
            fill(center, along == 0U ? 1 : 2, along == 0U ? 2 : 1, kBoneColor);
        }
    }

    void fill(const Point& center, int width, int height, const Color& color) {
        const double left = std::round(center[0] - width / 2.0);
        const double top = std::round(center[1] - height / 2.0);
        for (int row = 0; row < height; ++row) {
            for (int column = 0; column < width; ++column) {
                const double x = left + column;
                const double y = top + row;
                if (x >= 0.0 && y >= 0.0 && x < size_ && y < size_) {
                    const std::size_t offset =
                        (static_cast<std::size_t>(y) * size_ + static_cast<std::size_t>(x)) * 4U;
                    std::copy(color.begin(), color.end(), image_->begin() + offset);
                }
            }
        }
    }

    Frame frame_;
    int size_;
    std::vector<std::uint8_t>* image_;
};

/// One image with all poses side by side, in reading order.
class Sheet {
public:
    static int columns_for(std::size_t count) {
        return static_cast<int>(std::ceil(std::sqrt(static_cast<double>(count))));
    }

    Sheet(std::size_t count, int size, const Color& background)
        : columns_(columns_for(count)),
          rows_((static_cast<int>(count) + columns_ - 1) / columns_),
          size_(size),
          image_(static_cast<std::size_t>(width()) * height() * 4U, 0xFFU) {
        for (std::size_t pixel = 0U; pixel < image_.size(); pixel += 4U) {
            std::copy(background.begin(), background.end(), image_.begin() + pixel);
        }
    }

    void place(std::size_t index, const std::vector<std::uint8_t>& pose) {
        const std::size_t row_bytes = static_cast<std::size_t>(size_) * 4U;
        const std::size_t top = index / columns_ * size_;
        const std::size_t left = index % columns_ * row_bytes;
        for (std::size_t row = 0U; row < static_cast<std::size_t>(size_); ++row) {
            std::copy_n(
                pose.begin() + row * row_bytes,
                row_bytes,
                image_.begin() + (top + row) * columns_ * row_bytes + left);
        }
    }

    int columns() const { return columns_; }
    int width() const { return columns_ * size_; }
    int height() const { return rows_ * size_; }
    const std::vector<std::uint8_t>& image() const { return image_; }

private:
    int columns_;
    int rows_;
    int size_;
    std::vector<std::uint8_t> image_;
};

/// The part of the file names that says what is drawn.
std::string file_stem(const RenderOptions& options) {
    if (!options.animation.has_value()) {
        return "setup";
    }
    std::string name = *options.animation;
    for (char& character : name) {
        const bool kept = (character >= 'a' && character <= 'z') ||
            (character >= 'A' && character <= 'Z') || (character >= '0' && character <= '9') ||
            character == '_' || character == '-';
        character = kept ? character : '_';
    }
    return name;
}

std::string image_name(const RenderOptions& options, std::size_t index) {
    if (!options.animation.has_value()) {
        return file_stem(options) + ".png";
    }
    std::array<char, 64U> suffix{};
    std::snprintf(
        suffix.data(), suffix.size(), "_%02zu_t%.3f.png", index, options.times[index]);
    return file_stem(options) + suffix.data();
}

std::filesystem::path make_temporary_directory(std::error_code* error) {
    const std::filesystem::path parent =
        std::filesystem::temp_directory_path(*error) / "marrow-render";
    if (!*error) {
        std::filesystem::create_directories(parent, *error);
    }
    std::random_device random;
    while (!*error) {
        std::filesystem::path directory = parent / std::to_string(random());
        if (std::filesystem::create_directory(directory, *error)) {
            return directory;
        }
    }
    return parent;
}

AgentDispatchResult render_poses(editor::EditorSession& session, const json::Value& args) {
    RenderOptions options;
    if (std::string error = read_options(args, &options); !error.empty()) {
        return refuse("invalid_request", std::move(error));
    }
    if (session.atlas_data().empty()) {
        return refuse("invalid_request", "The project has no atlas to draw with.");
    }
    if (options.skins.has_value()) {
        if (const auto applied = session.set_preview_skins(*options.skins); !applied) {
            return refuse("not_found", applied.error->message);
        }
    }

    double duration = 0.0;
    if (options.animation.has_value()) {
        const runtime::AnimationData* animation =
            session.runtime_data()->find_animation(*options.animation);
        if (animation == nullptr) {
            return refuse("not_found", "Animation not found: " + *options.animation);
        }
        duration = editor::agent_detail::runtime_number_value(
            {static_cast<float>(animation->duration())}).as_number();
        for (const double time : options.times) {
            if (time > duration + kTimeTolerance) {
                return refuse(
                    "invalid_request",
                    "times must lie between 0 and " +
                        json::serialize_compact(number_value(duration)) + ", the duration of " +
                        *options.animation + "; " + json::serialize_compact(number_value(time)) +
                        " does not.");
            }
        }
        if (options.times.empty()) {
            for (int quarter = 0; quarter < (duration > 0.0 ? 4 : 1); ++quarter) {
                options.times.push_back(rounded(duration * quarter / 4.0, 1e6));
            }
        }
    } else {
        options.times = {0.0};
    }
    const int sheet_columns = Sheet::columns_for(options.times.size());
    if (options.sheet && sheet_columns * options.size > kMaxSheetSide) {
        return refuse(
            "invalid_request",
            "A sheet of " + std::to_string(options.times.size()) + " poses has " +
                std::to_string(sheet_columns) + " columns and may be " +
                std::to_string(kMaxSheetSide) + " pixels wide, so size may be at most " +
                std::to_string(kMaxSheetSide / sheet_columns) + ", not " +
                std::to_string(options.size) + ".");
    }

    const bool selected = options.animation.has_value()
        ? session.select_animation(*options.animation) && session.set_loop(false)
        : session.select_setup_pose();
    OffscreenRequest request;
    for (const double time : options.times) {
        if (!selected || (options.animation.has_value() && !session.seek(time))) {
            return refuse("render_failed", "The pose could not be evaluated.");
        }
        renderer::PreparedSceneResult prepared = renderer::prepare_setup_pose_scene(
            *session.preview_skeleton(), *session.atlas_data().front());
        if (!prepared) {
            return refuse("render_failed", std::move(prepared.error_message));
        }
        request.scenes.push_back(std::move(*prepared.scene));
    }

    const std::filesystem::path atlas_image =
        (session.project()->resolved_atlas_paths().front().parent_path() /
         request.scenes.front().atlas_image).lexically_normal();
    renderer::TextureImageLoadResult atlas = renderer::load_png_texture_or_white(atlas_image);
    if (!atlas.loaded_from_file) {
        return refuse(
            "atlas_image_missing",
            "The atlas image " + atlas_image.string() + " is missing or is not a readable PNG.");
    }

    const Frame frame = options.frame.value_or(frame_around(request.scenes, options.bones));
    if (!std::isfinite(frame.center_x + frame.center_y + frame.extent)) {
        return refuse("render_failed", "The pose has no finite size.");
    }
    request.projection = projection_matrix(frame);
    request.atlas = std::move(atlas.image);
    request.size = options.size;
    request.background = options.background;
    OffscreenResult drawn = draw_offscreen(request);
    if (!drawn) {
        return refuse(std::move(drawn.error_code), std::move(drawn.error_message));
    }

    std::error_code directory_error;
    const std::filesystem::path directory = options.out.empty()
        ? make_temporary_directory(&directory_error)
        : std::filesystem::absolute(options.out, directory_error).lexically_normal();
    if (directory_error) {
        return refuse(
            "render_failed",
            "Failed to create " + directory.string() + ": " + directory_error.message());
    }
    std::optional<Sheet> sheet;
    if (options.sheet) {
        sheet.emplace(options.times.size(), options.size, options.background);
    }
    json::Value::Array images;
    for (std::size_t index = 0U; index < drawn.images.size(); ++index) {
        std::vector<std::uint8_t>& image = drawn.images[index];
        // Blending leaves the target's alpha below 1 where translucent art was drawn.
        for (std::size_t alpha = 3U; alpha < image.size(); alpha += 4U) {
            image[alpha] = 0xFFU;
        }
        if (options.bones) {
            BoneOverlay(frame, options.size, &image)
                .draw(session.runtime_data()->bones(), request.scenes[index].bone_palette);
        }
        const std::filesystem::path path = directory / image_name(options, index);
        if (auto error = editor::detail::write_rgba_png(path, options.size, options.size, image)) {
            return refuse("render_failed", std::move(*error));
        }
        if (sheet.has_value()) {
            sheet->place(index, image);
        }
        images.push_back(editor::agent_detail::object_value(
            {{"time", number_value(options.times[index])}, {"path", string_value(path.string())}}));
    }

    const std::size_t count = images.size();
    json::Value::Object result;
    result.emplace(
        "animation", options.animation.has_value() ? string_value(*options.animation) : json::Value());
    result.emplace("duration", number_value(duration));
    result.emplace("size", number_value(static_cast<double>(options.size)));
    result.emplace(
        "frame",
        editor::agent_detail::array_value(
            {number_value(frame.center_x), number_value(frame.center_y), number_value(frame.extent)}));
    result.emplace("images", editor::agent_detail::array_value(std::move(images)));
    if (sheet.has_value()) {
        const std::filesystem::path path = directory / (file_stem(options) + "_sheet.png");
        if (auto error = editor::detail::write_rgba_png(
                path, sheet->width(), sheet->height(), sheet->image())) {
            return refuse("render_failed", std::move(*error));
        }
        result.emplace(
            "sheet",
            editor::agent_detail::object_value(
                {{"path", string_value(path.string())},
                 {"columns", number_value(static_cast<double>(sheet->columns()))}}));
    }
    return editor::agent_detail::make_success(
        "Rendered " + std::to_string(count) + (count == 1U ? " image." : " images."),
        "render",
        nullptr,
        editor::agent_detail::object_value(std::move(result)));
}

} // namespace

AgentDispatchResult render(editor::EditorSession& session, const json::Value& args) {
    AgentDispatchResult result = render_poses(session, args);
    result.category = "inspection";
    return result;
}

} // namespace marrow::cli
