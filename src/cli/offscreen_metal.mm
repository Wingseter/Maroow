#include "offscreen.hpp"

#import <Metal/Metal.h>

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "gpu_readback.hpp"
#include "module_internal.hpp"
#include "sokol_gfx.h"
#include "sokol_log.h"

namespace marrow::cli {

namespace {

/// A sokol device with one square target that the poses are drawn to in turn.
class OffscreenTarget {
public:
    OffscreenTarget() = default;
    OffscreenTarget(const OffscreenTarget&) = delete;
    OffscreenTarget& operator=(const OffscreenTarget&) = delete;

    ~OffscreenTarget() {
        if (sg_isvalid()) {
            scene_renderer_.reset();
            sg_shutdown();
        }
    }

    std::optional<std::string> create(id<MTLDevice> device, const OffscreenRequest& request) {
        sg_desc desc{};
        desc.environment.defaults.color_format = SG_PIXELFORMAT_RGBA8;
        desc.environment.defaults.depth_format = SG_PIXELFORMAT_DEPTH_STENCIL;
        desc.environment.defaults.sample_count = 1;
        desc.environment.metal.device = (__bridge const void*)device;
        desc.logger.func = slog_func;
        sg_setup(&desc);
        if (!sg_isvalid()) {
            return "The graphics device could not be set up.";
        }

        size_ = request.size;
        sg_image_desc color{};
        color.usage.color_attachment = true;
        color.usage.immutable = false;
        color.width = size_;
        color.height = size_;
        color.pixel_format = SG_PIXELFORMAT_RGBA8;
        color.sample_count = 1;
        color_ = sg_make_image(&color);
        sg_image_desc depth = color;
        depth.usage.color_attachment = false;
        depth.usage.depth_stencil_attachment = true;
        depth.pixel_format = SG_PIXELFORMAT_DEPTH_STENCIL;
        const sg_image depth_image = sg_make_image(&depth);

        sg_view_desc color_view{};
        color_view.color_attachment.image = color_;
        color_view_ = sg_make_view(&color_view);
        sg_view_desc depth_view{};
        depth_view.depth_stencil_attachment.image = depth_image;
        depth_view_ = sg_make_view(&depth_view);
        if (sg_query_view_state(color_view_) != SG_RESOURCESTATE_VALID ||
            sg_query_view_state(depth_view_) != SG_RESOURCESTATE_VALID) {
            return "The image to draw to could not be created.";
        }

        const renderer::PreparedScene& scene = request.scenes.front();
        renderer::BackendCreateInfo resources;
        resources.atlas_texture = request.atlas;
        resources.atlas_filter_min = scene.atlas_filter_min;
        resources.atlas_filter_mag = scene.atlas_filter_mag;
        resources.atlas_wrap_x = scene.atlas_wrap_x;
        resources.atlas_wrap_y = scene.atlas_wrap_y;
        scene_renderer_ = renderer::internal::make_sokol_scene_renderer();
        return scene_renderer_->create_scene_resources(
            resources, {SG_PIXELFORMAT_RGBA8, SG_PIXELFORMAT_DEPTH_STENCIL, 1});
    }

    std::optional<std::string> draw(
        const renderer::PreparedScene& scene,
        const std::array<float, 16>& projection,
        const std::array<std::uint8_t, 3>& background,
        std::vector<std::uint8_t>* image_out) {
        const renderer::RenderCommandListResult commands =
            renderer::build_render_command_list(scene, projection);
        if (!commands) {
            return commands.error_message;
        }
        if (auto error = scene_renderer_->prepare_command_lists({&*commands.command_list})) {
            return error;
        }

        sg_pass pass{};
        pass.attachments.colors[0] = color_view_;
        pass.attachments.depth_stencil = depth_view_;
        pass.action.colors[0].load_action = SG_LOADACTION_CLEAR;
        pass.action.colors[0].store_action = SG_STOREACTION_STORE;
        pass.action.colors[0].clear_value = {
            background[0] / 255.0f, background[1] / 255.0f, background[2] / 255.0f, 1.0f};
        pass.action.depth.load_action = SG_LOADACTION_CLEAR;
        pass.action.depth.clear_value = 1.0f;
        pass.action.stencil.load_action = SG_LOADACTION_CLEAR;
        pass.action.stencil.clear_value = 0U;
        sg_begin_pass(&pass);
        std::optional<std::string> error =
            scene_renderer_->submit_commands_to_active_pass(*commands.command_list);
        sg_end_pass();
        sg_commit();
        if (error) {
            return error;
        }

        renderer::internal::GpuReadbackResult readback =
            renderer::internal::read_sokol_rgba8_image(color_, size_, size_);
        if (!readback) {
            return std::move(readback.error);
        }
        *image_out = std::move(readback.top_left_rgba8);
        return std::nullopt;
    }

private:
    int size_{0};
    sg_image color_{};
    sg_view color_view_{};
    sg_view depth_view_{};
    std::unique_ptr<renderer::internal::SokolSceneRenderer> scene_renderer_;
};

} // namespace

OffscreenResult draw_offscreen(const OffscreenRequest& request) {
    OffscreenResult result;
    @autoreleasepool {
        id<MTLDevice> device = MTLCreateSystemDefaultDevice();
        if (device == nil) {
            return {{}, "render_unavailable", "This process has no Metal device to draw with."};
        }
        OffscreenTarget target;
        std::optional<std::string> error = target.create(device, request);
        for (const renderer::PreparedScene& scene : request.scenes) {
            if (error) {
                break;
            }
            @autoreleasepool {
                error = target.draw(
                    scene, request.projection, request.background, &result.images.emplace_back());
            }
        }
        if (error) {
            return {{}, "render_failed", std::move(*error)};
        }
    }
    return result;
}

} // namespace marrow::cli
