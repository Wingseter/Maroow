#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iostream>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "marrow/runtime/atlas.hpp"
#include "marrow/runtime/json.hpp"
#include "marrow/runtime/skeleton.hpp"
#include "marrow/runtime/spine_import.hpp"

namespace {

bool expect(bool condition, std::string_view message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        return false;
    }
    return true;
}

bool expect_near(double actual, double expected, double tolerance, std::string_view message) {
    if (std::abs(actual - expected) > tolerance) {
        std::cerr << "FAIL: " << message << " (expected " << expected << ", got " << actual
                  << ")\n";
        return false;
    }
    return true;
}

bool expect_not_contains(
    std::string_view actual,
    std::string_view unexpected_fragment,
    std::string_view message) {
    if (actual.find(unexpected_fragment) != std::string_view::npos) {
        std::cerr << "FAIL: " << message << " (found unexpected '" << unexpected_fragment
                  << "' in '" << actual << "')\n";
        return false;
    }
    return true;
}

bool warnings_include_fragments(
    const std::vector<std::string>& warnings,
    std::initializer_list<std::string_view> fragments) {
    return std::any_of(
        warnings.begin(),
        warnings.end(),
        [&](const std::string& warning) {
            return std::all_of(
                fragments.begin(),
                fragments.end(),
                [&](std::string_view fragment) {
                    return warning.find(fragment) != std::string::npos;
                });
        });
}

bool diagnostics_include_fragments(
    const marrow::runtime::SpineImportReport& report,
    marrow::runtime::SpineImportDiagnosticSeverity severity,
    std::string_view code,
    std::initializer_list<std::string_view> fragments) {
    return std::any_of(
        report.diagnostics.begin(),
        report.diagnostics.end(),
        [&](const marrow::runtime::SpineImportDiagnostic& diagnostic) {
            return diagnostic.severity == severity && diagnostic.code == code &&
                std::all_of(
                    fragments.begin(),
                    fragments.end(),
                    [&](std::string_view fragment) {
                        return diagnostic.path.find(fragment) != std::string::npos ||
                            diagnostic.message.find(fragment) != std::string::npos;
                    });
        });
}

bool expect_optional_near(
    const std::optional<double>& actual,
    double expected,
    double tolerance,
    std::string_view message) {
    if (!actual.has_value()) {
        std::cerr << "FAIL: " << message << " (missing sample)\n";
        return false;
    }
    return expect_near(*actual, expected, tolerance, message);
}

bool expect_vector_sample(
    const std::optional<marrow::runtime::VectorSample>& actual,
    double expected_x,
    double expected_y,
    double tolerance,
    std::string_view message) {
    if (!actual.has_value()) {
        std::cerr << "FAIL: " << message << " (missing sample)\n";
        return false;
    }

    return expect_near(actual->x, expected_x, tolerance, std::string(message) + " x") &&
        expect_near(actual->y, expected_y, tolerance, std::string(message) + " y");
}

bool expect_curve_points(
    const marrow::runtime::Interpolation& interpolation,
    double cx1,
    double cy1,
    double cx2,
    double cy2,
    double tolerance,
    std::string_view message) {
    if (interpolation.kind() != marrow::runtime::InterpolationKind::CubicBezier) {
        std::cerr << "FAIL: " << message << " (expected cubic bezier interpolation)\n";
        return false;
    }

    const auto& bezier = interpolation.cubic_bezier();
    return expect_near(bezier.cx1, cx1, tolerance, std::string(message) + " cx1") &&
        expect_near(bezier.cy1, cy1, tolerance, std::string(message) + " cy1") &&
        expect_near(bezier.cx2, cx2, tolerance, std::string(message) + " cx2") &&
        expect_near(bezier.cy2, cy2, tolerance, std::string(message) + " cy2");
}

marrow::runtime::MeshWorldVertex transform_mesh_vertex(
    const marrow::runtime::BoneWorldTransform& transform,
    double x,
    double y) {
    return {
        transform.a * x + transform.b * y + transform.world_x,
        transform.c * x + transform.d * y + transform.world_y};
}

marrow::runtime::MeshWorldVertex blend_weighted_mesh_vertex(
    const std::vector<marrow::runtime::BoneWorldTransform>& bone_world_transforms,
    const marrow::runtime::MeshGeometry::VertexWeights& vertex_weights) {
    marrow::runtime::MeshWorldVertex world_vertex;
    for (const marrow::runtime::MeshGeometry::VertexWeight& influence : vertex_weights.influences) {
        const marrow::runtime::MeshWorldVertex transformed = transform_mesh_vertex(
            bone_world_transforms[influence.bone_index],
            influence.x,
            influence.y);
        world_vertex.x += transformed.x * influence.weight;
        world_vertex.y += transformed.y * influence.weight;
    }
    return world_vertex;
}

const marrow::runtime::json::Value* find_nested_member(
    const marrow::runtime::json::Value& object,
    std::initializer_list<std::string_view> path) {
    const marrow::runtime::json::Value* current = &object;
    for (const std::string_view key : path) {
        current = marrow::runtime::json::find_member(*current, key);
        if (current == nullptr) {
            return nullptr;
        }
    }
    return current;
}

std::filesystem::path resolve_json_fixture_path(int argc, char** argv) {
    if (argc >= 2) {
        return std::filesystem::path(argv[1]);
    }
    return std::filesystem::path("assets/fixtures/spine_import_sample.json");
}

std::filesystem::path resolve_atlas_fixture_path(int argc, char** argv) {
    if (argc >= 3) {
        return std::filesystem::path(argv[2]);
    }
    return std::filesystem::path("assets/fixtures/spine_import_sample.atlas");
}

bool write_document(
    const marrow::runtime::json::Document& document,
    const std::filesystem::path& path) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        std::cerr << "Failed to open '" << path.string() << "' for writing.\n";
        return false;
    }

    output << marrow::runtime::json::serialize_pretty(document.root);
    return output.good();
}

std::string sanitize_output_component(std::string_view value) {
    std::string sanitized;
    sanitized.reserve(value.size());
    for (const char character : value) {
        if (std::isalnum(static_cast<unsigned char>(character)) != 0 || character == '_' ||
            character == '-') {
            sanitized.push_back(character);
        } else {
            sanitized.push_back('_');
        }
    }
    return sanitized.empty() ? std::string("page") : sanitized;
}

std::string atlas_page_suffix(
    const marrow::runtime::json::Document& document,
    std::size_t page_index) {
    const marrow::runtime::json::Value* atlas =
        marrow::runtime::json::find_member(document.root, "atlas");
    if (atlas == nullptr || !atlas->is_object()) {
        return "page_" + std::to_string(page_index);
    }
    const marrow::runtime::json::Value* image =
        marrow::runtime::json::find_member(*atlas, "image");
    if (image == nullptr || !image->is_string() || image->as_string().empty()) {
        return "page_" + std::to_string(page_index);
    }

    const std::filesystem::path image_path(image->as_string());
    const std::string stem = image_path.stem().string();
    return sanitize_output_component(stem.empty() ? image->as_string() : stem);
}

std::filesystem::path atlas_output_path_for_page(
    std::filesystem::path base_output_path,
    const marrow::runtime::json::Document& document,
    std::size_t page_count,
    std::size_t page_index) {
    if (base_output_path.extension().empty()) {
        base_output_path.replace_extension(".matl");
    }
    if (page_count <= 1) {
        return base_output_path;
    }

    const std::string suffix = atlas_page_suffix(document, page_index);
    return base_output_path.parent_path() /
        (base_output_path.stem().string() + "_" + suffix + base_output_path.extension().string());
}

bool load_atlas_model(
    const std::filesystem::path& path,
    std::shared_ptr<const marrow::runtime::AtlasData>* atlas_out) {
    const auto atlas_result = marrow::runtime::AtlasLoader::load(path);
    if (!atlas_result) {
        std::cerr << atlas_result.error->format() << '\n';
        return false;
    }

    *atlas_out = atlas_result.atlas_data;
    return true;
}

bool compare_atlas_models(
    const marrow::runtime::AtlasData& actual,
    const marrow::runtime::AtlasData& expected,
    std::string_view label) {
    bool ok = true;
    ok &= expect(
        actual.info().name == expected.info().name,
        std::string(label) + ": atlas name");
    ok &= expect(
        actual.info().image == expected.info().image,
        std::string(label) + ": atlas image");
    ok &= expect_near(
        actual.info().width,
        expected.info().width,
        1e-6,
        std::string(label) + ": atlas width");
    ok &= expect_near(
        actual.info().height,
        expected.info().height,
        1e-6,
        std::string(label) + ": atlas height");
    ok &= expect(
        actual.info().filter_min == expected.info().filter_min,
        std::string(label) + ": atlas filter_min");
    ok &= expect(
        actual.info().filter_mag == expected.info().filter_mag,
        std::string(label) + ": atlas filter_mag");
    ok &= expect(
        actual.info().wrap_x == expected.info().wrap_x,
        std::string(label) + ": atlas wrap_x");
    ok &= expect(
        actual.info().wrap_y == expected.info().wrap_y,
        std::string(label) + ": atlas wrap_y");
    ok &= expect(
        actual.info().premultiplied_alpha == expected.info().premultiplied_alpha,
        std::string(label) + ": atlas premultiplied_alpha");
    ok &= expect(
        actual.regions().size() == expected.regions().size(),
        std::string(label) + ": atlas region count");
    if (!ok) {
        return false;
    }

    for (const auto& expected_region : expected.regions()) {
        const auto* actual_region = actual.find_region(expected_region.name);
        ok &= expect(
            actual_region != nullptr,
            std::string(label) + ": missing atlas region " + expected_region.name);
        if (actual_region == nullptr) {
            continue;
        }

        ok &= expect_near(
            actual_region->x,
            expected_region.x,
            1e-6,
            std::string(label) + ": region x");
        ok &= expect_near(
            actual_region->y,
            expected_region.y,
            1e-6,
            std::string(label) + ": region y");
        ok &= expect_near(
            actual_region->width,
            expected_region.width,
            1e-6,
            std::string(label) + ": region width");
        ok &= expect_near(
            actual_region->height,
            expected_region.height,
            1e-6,
            std::string(label) + ": region height");
        ok &= expect_near(
            actual_region->origin_x,
            expected_region.origin_x,
            1e-6,
            std::string(label) + ": region origin_x");
        ok &= expect_near(
            actual_region->origin_y,
            expected_region.origin_y,
            1e-6,
            std::string(label) + ": region origin_y");
        ok &= expect_near(
            actual_region->rotate_degrees,
            expected_region.rotate_degrees,
            1e-6,
            std::string(label) + ": region rotate");
    }

    return ok;
}

const marrow::runtime::AtlasRegion* find_region_across_pages(
    const std::vector<std::shared_ptr<const marrow::runtime::AtlasData>>& atlas_pages,
    std::string_view region_name) {
    for (const auto& atlas : atlas_pages) {
        if (const auto* region = atlas->find_region(region_name)) {
            return region;
        }
    }
    return nullptr;
}

struct SourceMeshInfluence {
    std::size_t source_index{0};
    std::size_t bone_index{0};
    double x{0.0};
    double y{0.0};
    double weight{0.0};
};

using SourceWeightedVertex = std::vector<SourceMeshInfluence>;

struct PruneRegressionExpectation {
    std::filesystem::path source_path;
    std::string skin_name;
    std::string slot_name;
    std::string attachment_name;
    std::size_t expected_affected_vertex_count{0};
    double max_discarded_weight{0.0};
};

const marrow::runtime::json::Value* find_spine_source_attachment(
    const marrow::runtime::json::Document& document,
    std::string_view skin_name,
    std::string_view slot_name,
    std::string_view attachment_name) {
    const auto* skins = marrow::runtime::json::find_member(document.root, "skins");
    if (skins == nullptr) {
        return nullptr;
    }

    if (skins->is_array()) {
        for (const auto& skin : skins->as_array()) {
            if (!skin.is_object()) {
                continue;
            }

            const auto* name = marrow::runtime::json::find_member(skin, "name");
            const std::string_view current_skin =
                name != nullptr && name->is_string() ? std::string_view(name->as_string())
                                                     : std::string_view("default");
            if (current_skin != skin_name) {
                continue;
            }

            const auto* attachments = marrow::runtime::json::find_member(skin, "attachments");
            if (attachments == nullptr || !attachments->is_object()) {
                return nullptr;
            }
            const auto* slot = marrow::runtime::json::find_member(*attachments, slot_name);
            if (slot == nullptr || !slot->is_object()) {
                return nullptr;
            }
            return marrow::runtime::json::find_member(*slot, attachment_name);
        }
        return nullptr;
    }

    if (!skins->is_object()) {
        return nullptr;
    }

    const auto* skin = marrow::runtime::json::find_member(*skins, skin_name);
    if (skin == nullptr || !skin->is_object()) {
        return nullptr;
    }
    const auto* attachments = marrow::runtime::json::find_member(*skin, "attachments");
    const auto* attachment_root =
        attachments != nullptr && attachments->is_object() ? attachments : skin;
    const auto* slot = marrow::runtime::json::find_member(*attachment_root, slot_name);
    if (slot == nullptr || !slot->is_object()) {
        return nullptr;
    }
    return marrow::runtime::json::find_member(*slot, attachment_name);
}

std::optional<std::vector<SourceWeightedVertex>> decode_source_weighted_mesh(
    const marrow::runtime::json::Value& attachment) {
    const auto* vertices = marrow::runtime::json::find_member(attachment, "vertices");
    const auto* uvs = marrow::runtime::json::find_member(attachment, "uvs");
    if (vertices == nullptr || !vertices->is_array() || uvs == nullptr || !uvs->is_array()) {
        return std::nullopt;
    }
    if ((uvs->as_array().size() % 2U) != 0U) {
        return std::nullopt;
    }

    std::vector<double> spine_vertices;
    spine_vertices.reserve(vertices->as_array().size());
    for (const auto& value : vertices->as_array()) {
        if (!value.is_number()) {
            return std::nullopt;
        }
        spine_vertices.push_back(value.as_number());
    }
    if (spine_vertices.size() <= uvs->as_array().size()) {
        return std::nullopt;
    }

    const std::size_t vertex_count = uvs->as_array().size() / 2U;
    std::vector<SourceWeightedVertex> decoded(vertex_count);
    std::size_t cursor = 0;
    for (std::size_t vertex_index = 0; vertex_index < vertex_count; ++vertex_index) {
        if (cursor >= spine_vertices.size()) {
            return std::nullopt;
        }
        const double bone_count_value = spine_vertices[cursor++];
        if (bone_count_value < 1.0 || std::floor(bone_count_value) != bone_count_value) {
            return std::nullopt;
        }

        const std::size_t influence_count = static_cast<std::size_t>(bone_count_value);
        if (cursor + influence_count * 4U > spine_vertices.size()) {
            return std::nullopt;
        }

        SourceWeightedVertex influences;
        influences.reserve(influence_count);
        for (std::size_t influence_index = 0; influence_index < influence_count; ++influence_index) {
            const double bone_index_value = spine_vertices[cursor++];
            if (bone_index_value < 0.0 || std::floor(bone_index_value) != bone_index_value) {
                return std::nullopt;
            }
            influences.push_back(SourceMeshInfluence{
                influence_index,
                static_cast<std::size_t>(bone_index_value),
                spine_vertices[cursor++],
                spine_vertices[cursor++],
                spine_vertices[cursor++]});
        }
        decoded[vertex_index] = std::move(influences);
    }

    if (cursor != spine_vertices.size()) {
        return std::nullopt;
    }
    return decoded;
}

std::optional<std::vector<SourceWeightedVertex>> decode_source_weighted_polygon(
    const marrow::runtime::json::Value& attachment) {
    const auto* vertex_count_value =
        marrow::runtime::json::find_member(attachment, "vertexCount");
    const auto* vertices = marrow::runtime::json::find_member(attachment, "vertices");
    if (vertex_count_value == nullptr || !vertex_count_value->is_number() || vertices == nullptr ||
        !vertices->is_array()) {
        return std::nullopt;
    }

    const double raw_vertex_count = vertex_count_value->as_number();
    if (raw_vertex_count < 0.0 || std::floor(raw_vertex_count) != raw_vertex_count) {
        return std::nullopt;
    }
    const std::size_t vertex_count = static_cast<std::size_t>(raw_vertex_count);

    std::vector<double> spine_vertices;
    spine_vertices.reserve(vertices->as_array().size());
    for (const auto& value : vertices->as_array()) {
        if (!value.is_number()) {
            return std::nullopt;
        }
        spine_vertices.push_back(value.as_number());
    }
    if (spine_vertices.size() <= vertex_count * 2U) {
        return std::nullopt;
    }

    std::vector<SourceWeightedVertex> decoded(vertex_count);
    std::size_t cursor = 0;
    for (std::size_t vertex_index = 0; vertex_index < vertex_count; ++vertex_index) {
        if (cursor >= spine_vertices.size()) {
            return std::nullopt;
        }

        const double bone_count_value = spine_vertices[cursor++];
        if (bone_count_value < 1.0 || std::floor(bone_count_value) != bone_count_value) {
            return std::nullopt;
        }

        const std::size_t influence_count = static_cast<std::size_t>(bone_count_value);
        if (cursor + influence_count * 4U > spine_vertices.size()) {
            return std::nullopt;
        }

        SourceWeightedVertex influences;
        influences.reserve(influence_count);
        for (std::size_t influence_index = 0; influence_index < influence_count; ++influence_index) {
            const double bone_index_value = spine_vertices[cursor++];
            if (bone_index_value < 0.0 || std::floor(bone_index_value) != bone_index_value) {
                return std::nullopt;
            }
            influences.push_back(SourceMeshInfluence{
                influence_index,
                static_cast<std::size_t>(bone_index_value),
                spine_vertices[cursor++],
                spine_vertices[cursor++],
                spine_vertices[cursor++]});
        }
        decoded[vertex_index] = std::move(influences);
    }

    if (cursor != spine_vertices.size()) {
        return std::nullopt;
    }
    return decoded;
}

std::vector<SourceMeshInfluence> select_best_four_source_influences(
    const SourceWeightedVertex& source_vertex) {
    std::vector<SourceMeshInfluence> selected = source_vertex;
    selected.erase(
        std::remove_if(
            selected.begin(),
            selected.end(),
            [](const SourceMeshInfluence& influence) {
                return influence.weight <= 0.0;
            }),
        selected.end());
    if (selected.size() > 4U) {
        std::stable_sort(
            selected.begin(),
            selected.end(),
            [](const SourceMeshInfluence& lhs, const SourceMeshInfluence& rhs) {
                return lhs.weight > rhs.weight;
            });
        selected.resize(4U);
        std::sort(
            selected.begin(),
            selected.end(),
            [](const SourceMeshInfluence& lhs, const SourceMeshInfluence& rhs) {
                return lhs.source_index < rhs.source_index;
            });
    }
    return selected;
}

double sum_source_weights(const SourceWeightedVertex& source_vertex) {
    double total = 0.0;
    for (const SourceMeshInfluence& influence : source_vertex) {
        total += influence.weight;
    }
    return total;
}

double sum_imported_weights(const marrow::runtime::MeshGeometry::VertexWeights& vertex_weights) {
    double total = 0.0;
    for (const auto& influence : vertex_weights.influences) {
        total += influence.weight;
    }
    return total;
}

bool warnings_include_pruned_vertex_count(
    const std::vector<std::string>& warnings,
    std::string_view slot_name,
    std::string_view attachment_name,
    std::size_t affected_vertex_count) {
    const std::string path_fragment =
        std::string(slot_name) + "." + std::string(attachment_name) + ".vertices";
    const std::string count_fragment =
        std::to_string(affected_vertex_count) + " " +
        (affected_vertex_count == 1U ? std::string("vertex") : std::string("vertices"));
    return std::any_of(
        warnings.begin(),
        warnings.end(),
        [&](const std::string& warning) {
            return warning.find(path_fragment) != std::string::npos &&
                warning.find(count_fragment) != std::string::npos;
        });
}

bool verify_best_n_pruning_asset(const PruneRegressionExpectation& expectation) {
    const auto source_load_result = marrow::runtime::json::load_document(expectation.source_path);
    if (!source_load_result) {
        std::cerr << source_load_result.error->format() << '\n';
        return false;
    }

    const auto* source_attachment = find_spine_source_attachment(
        *source_load_result.document,
        expectation.skin_name,
        expectation.slot_name,
        expectation.attachment_name);
    if (!expect(source_attachment != nullptr, "expected real Spine mesh attachment")) {
        return false;
    }

    const auto source_weights = decode_source_weighted_mesh(*source_attachment);
    if (!expect(source_weights.has_value(), "expected weighted mesh data in real Spine asset")) {
        return false;
    }

    const auto raw_import_result =
        marrow::runtime::import_spine_json_file(expectation.source_path);
    bool ok = true;
    const std::string label = expectation.source_path.filename().string();
    ok &= expect(
        warnings_include_pruned_vertex_count(
            raw_import_result.warnings,
            expectation.slot_name,
            expectation.attachment_name,
            expectation.expected_affected_vertex_count),
        label + " raw import should log the pruned vertex count");
    ok &= expect(
        diagnostics_include_fragments(
            raw_import_result.report,
            marrow::runtime::SpineImportDiagnosticSeverity::Warning,
            "weighted_mesh_pruned",
            {
                expectation.slot_name,
                expectation.attachment_name,
                std::to_string(expectation.expected_affected_vertex_count),
            }),
        label + " raw import report should log the pruned vertex count");
    if (raw_import_result.error.has_value()) {
        ok &= expect_not_contains(
            raw_import_result.error->message,
            "mesh vertices support at most 4 bone influences",
            label + " should not fail on the runtime 4-influence cap");
    }
    if (!ok) {
        return false;
    }

    marrow::runtime::json::Document importable_document = *source_load_result.document;
    marrow::runtime::json::Value::Object stub_animations;
    stub_animations.emplace(
        "import_stub",
        marrow::runtime::json::Value(marrow::runtime::json::Value::Object{}, {}));
    importable_document.root.as_object()["animations"] =
        marrow::runtime::json::Value(std::move(stub_animations), {});
    const auto stripped_import_result =
        marrow::runtime::import_spine_json_document(importable_document);
    if (!stripped_import_result) {
        std::cerr << stripped_import_result.error->format() << '\n';
        return false;
    }

    ok &= expect(
        warnings_include_pruned_vertex_count(
            stripped_import_result.warnings,
            expectation.slot_name,
            expectation.attachment_name,
            expectation.expected_affected_vertex_count),
        label + " stripped import should log the pruned vertex count");
    ok &= expect(
        diagnostics_include_fragments(
            stripped_import_result.report,
            marrow::runtime::SpineImportDiagnosticSeverity::Warning,
            "weighted_mesh_pruned",
            {
                expectation.slot_name,
                expectation.attachment_name,
                std::to_string(expectation.expected_affected_vertex_count),
            }),
        label + " stripped import report should log the pruned vertex count");

    const auto load_result = marrow::runtime::load_skeleton_data(*stripped_import_result.document);
    if (!load_result) {
        std::cerr << load_result.error->format() << '\n';
        return false;
    }

    const auto slot_index = load_result.skeleton_data->find_slot_index(expectation.slot_name);
    const auto* imported_attachment = slot_index.has_value()
        ? load_result.skeleton_data->find_attachment(
              expectation.skin_name,
              *slot_index,
              expectation.attachment_name)
        : nullptr;
    ok &= expect(slot_index.has_value(), label + " slot should import");
    ok &= expect(imported_attachment != nullptr, label + " attachment should import");
    ok &= expect(
        imported_attachment != nullptr && imported_attachment->mesh_geometry != nullptr,
        label + " attachment should keep mesh geometry");
    if (!ok) {
        return false;
    }

    const auto& geometry = *imported_attachment->mesh_geometry;
    ok &= expect(
        geometry.weights.size() == source_weights->size(),
        label + " imported mesh should preserve vertex count");
    if (!ok) {
        return false;
    }

    std::size_t affected_vertex_count = 0;
    double observed_max_discarded_weight = 0.0;
    for (std::size_t vertex_index = 0; vertex_index < source_weights->size(); ++vertex_index) {
        const SourceWeightedVertex& original_vertex = (*source_weights)[vertex_index];
        std::size_t positive_influence_count = 0;
        for (const SourceMeshInfluence& influence : original_vertex) {
            if (influence.weight > 0.0) {
                ++positive_influence_count;
            }
        }
        if (positive_influence_count <= 4U) {
            continue;
        }

        ++affected_vertex_count;
        const std::vector<SourceMeshInfluence> selected =
            select_best_four_source_influences(original_vertex);
        const double original_total = sum_source_weights(original_vertex);
        const double selected_total = sum_source_weights(selected);
        const double discarded_weight = original_total - selected_total;
        observed_max_discarded_weight =
            std::max(observed_max_discarded_weight, discarded_weight);

        const auto& imported_vertex = geometry.weights[vertex_index];
        ok &= expect(
            imported_vertex.influences.size() == 4U,
            label + " affected vertex should keep the strongest four influences");
        ok &= expect_near(
            sum_imported_weights(imported_vertex),
            1.0,
            1e-5,
            label + " affected vertex should renormalize to 1.0");
        if (selected_total <= 0.0 || imported_vertex.influences.size() != 4U) {
            continue;
        }

        for (std::size_t influence_index = 0; influence_index < 4U; ++influence_index) {
            const auto& expected = selected[influence_index];
            const auto& imported = imported_vertex.influences[influence_index];
            const std::string influence_label = label + " vertex " + std::to_string(vertex_index) +
                " influence " + std::to_string(influence_index);
            ok &= expect(
                imported.bone_index == expected.bone_index,
                influence_label + " should keep the expected bone");
            ok &= expect_near(
                imported.x,
                expected.x,
                1e-5,
                influence_label + " should keep the expected local x");
            ok &= expect_near(
                imported.y,
                expected.y,
                1e-5,
                influence_label + " should keep the expected local y");
            ok &= expect_near(
                imported.weight,
                expected.weight / selected_total,
                1e-5,
                influence_label + " should renormalize the retained weight");
        }
    }

    ok &= expect(
        affected_vertex_count == expectation.expected_affected_vertex_count,
        label + " should prune the expected number of vertices");
    ok &= expect(
        observed_max_discarded_weight <= expectation.max_discarded_weight,
        label + " should only discard visually small weights");
    return ok;
}

bool verify_curve_regression_fixture() {
    constexpr std::string_view kBezierRegressionFixture = R"json(
{
  "skeleton": {
    "spine": "4.2.22"
  },
  "bones": [
    { "name": "root" },
    { "name": "legacy", "parent": "root" },
    { "name": "spine_scalar", "parent": "root" },
    { "name": "vector", "parent": "root" }
  ],
  "slots": [
    { "name": "body", "bone": "root" }
  ],
  "skins": {
    "default": {}
  },
  "animations": {
    "curve_test": {
      "bones": {
        "legacy": {
          "rotate": [
            { "time": 0.0, "angle": 0.0 },
            { "time": 0.5, "angle": 10.0, "curve": 0.25, "c2": 0.1, "c3": 0.75, "c4": 0.9 },
            { "time": 1.0, "angle": 20.0 }
          ]
        },
        "spine_scalar": {
          "rotate": [
            { "time": 0.0, "value": 0.0 },
            { "time": 0.5, "value": 10.0, "curve": [0.625, 12.0, 0.875, 19.0] },
            { "time": 1.0, "value": 20.0 }
          ]
        },
        "vector": {
          "translate": [
            { "time": 0.0, "x": 0.0, "y": 0.0 },
            {
              "time": 0.5,
              "x": 0.0,
              "y": 10.0,
              "curve": [0.625, 0.0, 0.875, 0.0, 0.625, 12.0, 0.875, 19.0]
            },
            { "time": 1.0, "x": 0.0, "y": 20.0 }
          ]
        }
      }
    }
  }
}
)json";

    const auto document_result = marrow::runtime::json::parse_document(
        kBezierRegressionFixture,
        "<spine-bezier-regression>");
    if (!document_result) {
        std::cerr << document_result.error->format() << '\n';
        return false;
    }

    const auto import_result =
        marrow::runtime::import_spine_json_document(*document_result.document);
    if (!import_result) {
        std::cerr << import_result.error->format() << '\n';
        return false;
    }

    const auto load_result = marrow::runtime::load_skeleton_data(*import_result.document);
    if (!load_result) {
        std::cerr << load_result.error->format() << '\n';
        return false;
    }

    const auto* animation = load_result.skeleton_data->find_animation("curve_test");
    const auto legacy_index = load_result.skeleton_data->find_bone_index("legacy");
    const auto spine_scalar_index =
        load_result.skeleton_data->find_bone_index("spine_scalar");
    const auto vector_index = load_result.skeleton_data->find_bone_index("vector");
    if (!expect(animation != nullptr, "curve regression animation should load") ||
        !expect(legacy_index.has_value(), "legacy regression bone should load") ||
        !expect(spine_scalar_index.has_value(), "spine scalar regression bone should load") ||
        !expect(vector_index.has_value(), "vector regression bone should load")) {
        return false;
    }

    const auto* legacy_timeline = animation->find_rotate_timeline(*legacy_index);
    const auto* scalar_timeline = animation->find_rotate_timeline(*spine_scalar_index);
    const auto* vector_timeline = animation->find_translate_timeline(*vector_index);
    if (!expect(legacy_timeline != nullptr, "legacy rotate timeline should import") ||
        !expect(scalar_timeline != nullptr, "Spine scalar rotate timeline should import") ||
        !expect(vector_timeline != nullptr, "Spine vector timeline should import")) {
        return false;
    }
    if (!expect(legacy_timeline->keyframes.size() == 3, "legacy rotate keyframe count") ||
        !expect(scalar_timeline->keyframes.size() == 3, "Spine scalar rotate keyframe count") ||
        !expect(vector_timeline->keyframes.size() == 3, "Spine vector keyframe count")) {
        return false;
    }

    const marrow::runtime::Interpolation expected_legacy_curve =
        marrow::runtime::Interpolation::cubic_bezier(0.25, 0.1, 0.75, 0.9);
    const marrow::runtime::Interpolation expected_spine_curve =
        marrow::runtime::Interpolation::cubic_bezier(0.25, 0.2, 0.75, 0.9);
    bool ok = true;
    ok &= expect_curve_points(
        legacy_timeline->keyframes[1].interpolation,
        0.25,
        0.1,
        0.75,
        0.9,
        1e-6,
        "legacy bezier curve");
    ok &= expect_curve_points(
        scalar_timeline->keyframes[1].interpolation,
        0.25,
        0.2,
        0.75,
        0.9,
        1e-6,
        "Spine scalar bezier curve");
    ok &= expect_curve_points(
        vector_timeline->keyframes[1].interpolation,
        0.25,
        0.2,
        0.75,
        0.9,
        1e-6,
        "Spine vector bezier curve");

    const double expected_legacy_rotation =
        marrow::runtime::interpolate_value(10.0, 20.0, expected_legacy_curve, 0.5);
    const double expected_scalar_rotation =
        marrow::runtime::interpolate_value(10.0, 20.0, expected_spine_curve, 0.5);
    const double expected_vector_y =
        marrow::runtime::interpolate_value(10.0, 20.0, expected_spine_curve, 0.5);
    ok &= expect_optional_near(
        animation->sample_bone_rotation(*legacy_index, 0.75),
        expected_legacy_rotation,
        1e-5,
        "legacy sampled rotation");
    ok &= expect_optional_near(
        animation->sample_bone_rotation(*spine_scalar_index, 0.75),
        expected_scalar_rotation,
        1e-5,
        "Spine scalar sampled rotation");
    ok &= expect_vector_sample(
        animation->sample_bone_translation(*vector_index, 0.75),
        0.0,
        expected_vector_y,
        1e-5,
        "Spine vector sampled translation");

    return ok;
}

bool verify_unsupported_field_report() {
    constexpr std::string_view kUnsupportedFieldFixture = R"json(
{
  "skeleton": { "spine": "4.2.19" },
  "bones": [
    { "name": "root" }
  ],
  "slots": [
    { "name": "body", "bone": "root" }
  ],
  "skins": [
    {
      "name": "default",
      "attachments": {}
    }
  ],
  "physics": [
    { "name": "hair", "bone": "root" }
  ],
  "animations": {
    "idle": {
      "slots": {
        "body": {
          "twoColor": [
            { "time": 0.0, "light": "ffffffff", "dark": "000000ff" }
          ]
        }
      },
      "physics": {
        "hair": [
          { "time": 0.0, "mix": 1.0 }
        ]
      }
    }
  }
}
)json";

    const auto document_result = marrow::runtime::json::parse_document(
        kUnsupportedFieldFixture,
        "<spine-unsupported-field-report>");
    if (!document_result) {
        std::cerr << document_result.error->format() << '\n';
        return false;
    }

    const auto import_result =
        marrow::runtime::import_spine_json_document(*document_result.document);
    bool ok = true;
    ok &= expect(import_result.document.has_value(), "unsupported report fixture should import");
    ok &= expect(
        import_result.report.status == marrow::runtime::SpineImportStatus::AcceptedWithWarnings,
        "unsupported report fixture should import with warnings");
    ok &= expect(
        import_result.report.spine_version == "4.2.19",
        "unsupported report fixture should record the Spine version");
    ok &= expect(
        diagnostics_include_fragments(
            import_result.report,
            marrow::runtime::SpineImportDiagnosticSeverity::Unsupported,
            "physics_constraints_unsupported",
            {"$.physics", "unsupported Spine physics constraints"}),
        "root physics constraints should be reported as unsupported");
    ok &= expect(
        diagnostics_include_fragments(
            import_result.report,
            marrow::runtime::SpineImportDiagnosticSeverity::Unsupported,
            "two_color_timeline_unsupported",
            {"$.animations.idle.slots.body.twoColor", "twoColor"}),
        "two-color slot timelines should be reported as unsupported");
    ok &= expect(
        diagnostics_include_fragments(
            import_result.report,
            marrow::runtime::SpineImportDiagnosticSeverity::Unsupported,
            "constraint_timelines_skipped",
            {"$.animations.idle", "physics"}),
        "physics animation timelines should be reported as skipped");
    return ok;
}

bool verify_goblins_curve_import() {
    const auto import_result = marrow::runtime::import_spine_json_file(
        "assets/spine-examples/goblins/goblins-pro.json");
    if (!import_result) {
        std::cerr << import_result.error->format() << '\n';
        return false;
    }

    const auto load_result = marrow::runtime::load_skeleton_data(*import_result.document);
    if (!load_result) {
        std::cerr << load_result.error->format() << '\n';
        return false;
    }

    const auto* walk = load_result.skeleton_data->find_animation("walk");
    const auto hip_index = load_result.skeleton_data->find_bone_index("hip");
    const auto right_upper_leg_index =
        load_result.skeleton_data->find_bone_index("right-upper-leg");
    if (!expect(walk != nullptr, "goblins walk animation should import") ||
        !expect(hip_index.has_value(), "goblins hip bone should import") ||
        !expect(
            right_upper_leg_index.has_value(),
            "goblins right-upper-leg bone should import")) {
        return false;
    }

    const auto* hip_timeline = walk->find_translate_timeline(*hip_index);
    const auto* leg_timeline = walk->find_rotate_timeline(*right_upper_leg_index);
    if (!expect(hip_timeline != nullptr, "goblins hip translate timeline should import") ||
        !expect(
            leg_timeline != nullptr,
            "goblins right-upper-leg rotate timeline should import")) {
        return false;
    }
    if (!expect(hip_timeline->keyframes.size() >= 3, "goblins hip keyframe count") ||
        !expect(leg_timeline->keyframes.size() >= 3, "goblins right-upper-leg keyframe count")) {
        return false;
    }

    const double hip_start_time = 0.1333;
    const double hip_end_time = 0.2333;
    const double goblins_sample_time = 0.1833;
    const double hip_alpha = (goblins_sample_time - hip_start_time) /
        (hip_end_time - hip_start_time);
    const marrow::runtime::Interpolation hip_curve =
        marrow::runtime::Interpolation::cubic_bezier(
            (0.166 - hip_start_time) / (hip_end_time - hip_start_time),
            (-8.91 - -9.35) / (-0.59 - -9.35),
            (0.201 - hip_start_time) / (hip_end_time - hip_start_time),
            (-1.14 - -9.35) / (-0.59 - -9.35));

    const double leg_start_time = 0.1333;
    const double leg_end_time = 0.2333;
    const double leg_alpha = (goblins_sample_time - leg_start_time) /
        (leg_end_time - leg_start_time);
    const marrow::runtime::Interpolation leg_curve =
        marrow::runtime::Interpolation::cubic_bezier(
            (0.175 - leg_start_time) / (leg_end_time - leg_start_time),
            (49.86 - 49.86) / (22.51 - 49.86),
            (0.204 - leg_start_time) / (leg_end_time - leg_start_time),
            (22.69 - 49.86) / (22.51 - 49.86));
    const double expected_leg_rotation = leg_timeline->setup_rotation +
        marrow::runtime::interpolate_value(
            leg_timeline->keyframes[1].angle,
            leg_timeline->keyframes[2].angle,
            leg_curve,
            leg_alpha);

    bool ok = true;
    ok &= expect_curve_points(
        hip_timeline->keyframes[1].interpolation,
        (0.166 - hip_start_time) / (hip_end_time - hip_start_time),
        (-8.91 - -9.35) / (-0.59 - -9.35),
        (0.201 - hip_start_time) / (hip_end_time - hip_start_time),
        (-1.14 - -9.35) / (-0.59 - -9.35),
        1e-5,
        "goblins hip bezier");
    ok &= expect_curve_points(
        leg_timeline->keyframes[1].interpolation,
        (0.175 - leg_start_time) / (leg_end_time - leg_start_time),
        (49.86 - 49.86) / (22.51 - 49.86),
        (0.204 - leg_start_time) / (leg_end_time - leg_start_time),
        (22.69 - 49.86) / (22.51 - 49.86),
        1e-5,
        "goblins right-upper-leg bezier");
    ok &= expect_vector_sample(
        walk->sample_bone_translation(*hip_index, goblins_sample_time),
        marrow::runtime::interpolate_value(
            hip_timeline->keyframes[1].x,
            hip_timeline->keyframes[2].x,
            hip_curve,
            hip_alpha),
        marrow::runtime::interpolate_value(
            hip_timeline->keyframes[1].y,
            hip_timeline->keyframes[2].y,
            hip_curve,
            hip_alpha),
        1e-5,
        "goblins hip translation");
    ok &= expect_optional_near(
        walk->sample_bone_rotation(*right_upper_leg_index, goblins_sample_time),
        expected_leg_rotation,
        1e-5,
        "goblins right-upper-leg rotation");
    return ok;
}

bool verify_owl_zero_weight_mesh_import() {
    const auto import_result = marrow::runtime::import_spine_json_file(
        "assets/spine-examples/owl/owl-pro.json");
    if (!import_result) {
        std::cerr << import_result.error->format() << '\n';
        return false;
    }

    const auto* imported_weights = find_nested_member(
        import_result.document->root,
        {"skins", "default", "attachments", "wood", "wood", "weights"});
    if (!expect(
            imported_weights != nullptr && imported_weights->is_array(),
            "owl wood mesh weights should import")) {
        return false;
    }

    bool ok = true;
    ok &= expect(
        imported_weights->as_array().size() > 20,
        "owl wood mesh should preserve its weighted vertices");
    for (std::size_t vertex_index = 0; vertex_index < imported_weights->as_array().size();
         ++vertex_index) {
        const auto& vertex_weights = imported_weights->as_array()[vertex_index];
        const std::string vertex_label =
            "owl wood vertex " + std::to_string(vertex_index) + " imported weights";
        ok &= expect(vertex_weights.is_array(), vertex_label + " should stay arrays");
        if (!vertex_weights.is_array()) {
            continue;
        }

        double total_weight = 0.0;
        for (std::size_t influence_index = 0; influence_index < vertex_weights.as_array().size();
             ++influence_index) {
            const auto& influence = vertex_weights.as_array()[influence_index];
            const std::string influence_label =
                vertex_label + "[" + std::to_string(influence_index) + "]";
            ok &= expect(influence.is_object(), influence_label + " should stay objects");
            if (!influence.is_object()) {
                continue;
            }

            const auto* weight_value = marrow::runtime::json::find_member(influence, "weight");
            ok &= expect(
                weight_value != nullptr && weight_value->is_number(),
                influence_label + " should keep a numeric weight");
            if (weight_value == nullptr || !weight_value->is_number()) {
                continue;
            }

            ok &= expect(
                weight_value->as_number() > 0.0,
                influence_label + " should prune zero weights");
            total_weight += weight_value->as_number();
        }
        ok &= expect_near(total_weight, 1.0, 1e-5, vertex_label + " should normalize to 1.0");
    }
    if (!ok) {
        return false;
    }

    const auto& vertex15 = imported_weights->as_array()[15].as_array();
    const auto& vertex16 = imported_weights->as_array()[16].as_array();
    const auto& vertex20 = imported_weights->as_array()[20].as_array();
    ok &= expect(
        vertex15.size() == 2,
        "owl wood vertex 15 should prune its zero-weight third influence");
    ok &= expect(
        vertex16.size() == 2,
        "owl wood vertex 16 should keep the near-zero influence after pruning zero");
    ok &= expect(
        vertex20.size() == 1,
        "owl wood vertex 20 should collapse to its remaining positive influence");
    if (!ok) {
        return false;
    }

    const auto* vertex15_weight0 = marrow::runtime::json::find_member(vertex15[0], "weight");
    const auto* vertex15_weight1 = marrow::runtime::json::find_member(vertex15[1], "weight");
    const auto* vertex16_weight0 = marrow::runtime::json::find_member(vertex16[0], "weight");
    const auto* vertex16_weight1 = marrow::runtime::json::find_member(vertex16[1], "weight");
    const auto* vertex20_weight0 = marrow::runtime::json::find_member(vertex20[0], "weight");
    if (!expect(
            vertex15_weight0 != nullptr && vertex15_weight1 != nullptr &&
                vertex16_weight0 != nullptr && vertex16_weight1 != nullptr &&
                vertex20_weight0 != nullptr,
            "owl targeted imported weights should expose numeric weight fields")) {
        return false;
    }

    const double vertex15_min_weight =
        std::min(vertex15_weight0->as_number(), vertex15_weight1->as_number());
    const double vertex15_max_weight =
        std::max(vertex15_weight0->as_number(), vertex15_weight1->as_number());
    const double vertex16_min_weight =
        std::min(vertex16_weight0->as_number(), vertex16_weight1->as_number());
    const double vertex16_max_weight =
        std::max(vertex16_weight0->as_number(), vertex16_weight1->as_number());
    ok &= expect_near(
        vertex15_min_weight,
        0.14373,
        1e-5,
        "owl wood vertex 15 should preserve the lighter positive influence");
    ok &= expect_near(
        vertex15_max_weight,
        0.85627,
        1e-5,
        "owl wood vertex 15 should preserve the dominant positive influence");
    ok &= expect_near(
        vertex16_min_weight,
        2.0e-5,
        1e-8,
        "owl wood vertex 16 should keep the near-zero positive influence");
    ok &= expect_near(
        vertex16_max_weight,
        0.99998,
        1e-5,
        "owl wood vertex 16 should preserve the dominant normalized weight");
    ok &= expect_near(
        vertex20_weight0->as_number(),
        1.0,
        1e-6,
        "owl wood vertex 20 should normalize to one rigid influence");
    if (!ok) {
        return false;
    }

    const auto load_result = marrow::runtime::load_skeleton_data(*import_result.document);
    if (!load_result) {
        std::cerr << load_result.error->format() << '\n';
        return false;
    }

    const auto wood_slot_index = load_result.skeleton_data->find_slot_index("wood");
    const auto* wood_attachment =
        wood_slot_index.has_value()
        ? load_result.skeleton_data->find_attachment("default", *wood_slot_index, "wood")
        : nullptr;
    if (!expect(wood_slot_index.has_value(), "owl wood slot should load") ||
        !expect(wood_attachment != nullptr, "owl wood attachment should load") ||
        !expect(
            wood_attachment != nullptr && wood_attachment->mesh_geometry != nullptr,
            "owl wood attachment should keep mesh geometry")) {
        return false;
    }

    const auto& geometry = *wood_attachment->mesh_geometry;
    ok &= expect(
        geometry.weights.size() == imported_weights->as_array().size(),
        "owl wood runtime geometry should match the imported weight count");
    ok &= expect(
        geometry.weights[15].influences.size() == 2,
        "owl wood runtime vertex 15 should keep two influences");
    ok &= expect(
        geometry.weights[16].influences.size() == 2,
        "owl wood runtime vertex 16 should keep the near-zero influence");
    ok &= expect(
        geometry.weights[20].influences.size() == 1,
        "owl wood runtime vertex 20 should reduce to one influence");
    if (!ok) {
        return false;
    }

    marrow::runtime::Skeleton skeleton(load_result.skeleton_data);
    skeleton.bone_poses()[geometry.weights[15].influences[0].bone_index].local_pose.rotation += 18.0f;
    skeleton.bone_poses()[geometry.weights[15].influences[1].bone_index].local_pose.rotation -= 12.0f;
    skeleton.bone_poses()[geometry.weights[16].influences[1].bone_index].local_pose.rotation += 6.0f;
    skeleton.update_world_transforms();

    const auto posed_mesh = skeleton.evaluate_current_mesh_attachment(*wood_slot_index);
    if (!expect(
            posed_mesh.has_value() && posed_mesh->attachment_name == "wood",
            "owl wood mesh should pose after import") ||
        !expect(
            posed_mesh.has_value() && posed_mesh->vertices.size() == geometry.weights.size(),
            "owl wood posed mesh should keep the imported vertex count")) {
        return false;
    }

    const std::vector<marrow::runtime::BoneWorldTransform> world_transforms =
        skeleton.bone_world_transforms().materialize();
    const auto expected_vertex15 = blend_weighted_mesh_vertex(world_transforms, geometry.weights[15]);
    const auto expected_vertex16 = blend_weighted_mesh_vertex(world_transforms, geometry.weights[16]);
    const auto expected_vertex20 = blend_weighted_mesh_vertex(world_transforms, geometry.weights[20]);
    ok &= expect_near(
        posed_mesh->vertices[15].x,
        expected_vertex15.x,
        1e-5,
        "owl wood posed vertex 15 x");
    ok &= expect_near(
        posed_mesh->vertices[15].y,
        expected_vertex15.y,
        1e-5,
        "owl wood posed vertex 15 y");
    ok &= expect_near(
        posed_mesh->vertices[16].x,
        expected_vertex16.x,
        1e-5,
        "owl wood posed vertex 16 x");
    ok &= expect_near(
        posed_mesh->vertices[16].y,
        expected_vertex16.y,
        1e-5,
        "owl wood posed vertex 16 y");
    ok &= expect_near(
        posed_mesh->vertices[20].x,
        expected_vertex20.x,
        1e-5,
        "owl wood posed vertex 20 x");
    ok &= expect_near(
        posed_mesh->vertices[20].y,
        expected_vertex20.y,
        1e-5,
        "owl wood posed vertex 20 y");

    return ok;
}

bool verify_best_n_pruning_real_assets() {
    bool ok = true;
    ok &= verify_best_n_pruning_asset(PruneRegressionExpectation{
        "assets/spine-examples/spineboy/spineboy-pro.json",
        "default",
        "head",
        "head",
        1,
        0.06});
    ok &= verify_best_n_pruning_asset(PruneRegressionExpectation{
        "assets/spine-examples/raptor/raptor-pro.json",
        "default",
        "raptor-body",
        "raptor-body",
        12,
        0.02});
    return ok;
}

bool verify_tank_weighted_clipping_import() {
    const auto source_load_result = marrow::runtime::json::load_document(
        "assets/spine-examples/tank/tank-pro.json");
    if (!source_load_result) {
        std::cerr << source_load_result.error->format() << '\n';
        return false;
    }

    const auto* source_attachment = find_spine_source_attachment(
        *source_load_result.document,
        "default",
        "clipping",
        "clipping");
    if (!expect(source_attachment != nullptr, "tank clipping source attachment should exist")) {
        return false;
    }

    const auto source_polygon = decode_source_weighted_polygon(*source_attachment);
    if (!expect(
            source_polygon.has_value(),
            "tank clipping source attachment should decode as a weighted polygon")) {
        return false;
    }

    const auto raw_import_result = marrow::runtime::import_spine_json_file(
        "assets/spine-examples/tank/tank-pro.json");

    bool ok = true;
    ok &= expect(
        warnings_include_fragments(
            raw_import_result.warnings,
            {"clipping.clipping.vertices", "flattened weighted clipping polygon to static"}),
        "tank import should warn when flattening the weighted clipping polygon");
    if (raw_import_result.error.has_value()) {
        ok &= expect_not_contains(
            raw_import_result.error->message,
            "weighted polygon attachments are not supported",
            "tank import should not fail on the weighted clipping polygon");
    }
    if (!ok) {
        return false;
    }

    marrow::runtime::json::Document importable_document = *source_load_result.document;
    importable_document.root.as_object().erase("path");
    marrow::runtime::json::Value* skins =
        marrow::runtime::json::find_member(importable_document.root, "skins");
    bool removed_weighted_path_attachment = false;
    if (skins != nullptr && skins->is_array()) {
        for (auto& skin : skins->as_array()) {
            if (!skin.is_object()) {
                continue;
            }

            const auto* name = marrow::runtime::json::find_member(skin, "name");
            const std::string_view current_skin =
                name != nullptr && name->is_string() ? std::string_view(name->as_string())
                                                     : std::string_view("default");
            if (current_skin != "default") {
                continue;
            }

            marrow::runtime::json::Value* attachments =
                marrow::runtime::json::find_member(skin, "attachments");
            if (attachments == nullptr || !attachments->is_object()) {
                continue;
            }
            marrow::runtime::json::Value* slot_value =
                marrow::runtime::json::find_member(*attachments, "treads-path");
            if (slot_value == nullptr || !slot_value->is_object()) {
                continue;
            }

            removed_weighted_path_attachment =
                slot_value->as_object().erase("treads-path") > 0U;
        }
    }
    ok &= expect(
        removed_weighted_path_attachment,
        "tank regression fixture should remove the unrelated weighted path attachment");
    marrow::runtime::json::Value::Object stub_animations;
    stub_animations.emplace(
        "import_stub",
        marrow::runtime::json::Value(marrow::runtime::json::Value::Object{}, {}));
    importable_document.root.as_object()["animations"] =
        marrow::runtime::json::Value(std::move(stub_animations), {});
    if (!ok) {
        return false;
    }

    const auto import_result =
        marrow::runtime::import_spine_json_document(importable_document);
    if (!import_result) {
        std::cerr << import_result.error->format() << '\n';
        return false;
    }

    const auto* imported_vertices = find_nested_member(
        import_result.document->root,
        {"skins", "default", "attachments", "clipping", "clipping", "vertices"});
    ok &= expect(
        imported_vertices != nullptr && imported_vertices->is_array(),
        "tank imported clipping vertices should be emitted");
    ok &= expect(
        imported_vertices != nullptr && imported_vertices->is_array() &&
            imported_vertices->as_array().size() == source_polygon->size() * 2U,
        "tank imported clipping vertices should flatten to static x/y pairs");
    if (!ok) {
        return false;
    }

    const auto load_result = marrow::runtime::load_skeleton_data(*import_result.document);
    if (!load_result) {
        std::cerr << load_result.error->format() << '\n';
        return false;
    }

    const auto slot_index = load_result.skeleton_data->find_slot_index("clipping");
    const auto* imported_attachment = slot_index.has_value()
        ? load_result.skeleton_data->find_attachment("default", *slot_index, "clipping")
        : nullptr;
    ok &= expect(slot_index.has_value(), "tank clipping slot should import");
    ok &= expect(imported_attachment != nullptr, "tank clipping attachment should import");
    ok &= expect(
        imported_attachment != nullptr && imported_attachment->clipping_attachment.has_value(),
        "tank clipping attachment should expose runtime clipping data");
    ok &= expect(
        imported_attachment != nullptr && imported_attachment->clipping_attachment.has_value() &&
            imported_attachment->clipping_attachment->end_slot_name == "tank-glow",
        "tank clipping attachment should preserve the end slot");
    ok &= expect(
        imported_attachment != nullptr && imported_attachment->clipping_attachment.has_value() &&
            imported_attachment->clipping_attachment->polygon.size() == source_polygon->size(),
        "tank clipping attachment should keep the source vertex count");
    if (!ok) {
        return false;
    }

    marrow::runtime::Skeleton skeleton(load_result.skeleton_data);
    skeleton.update_world_transforms();
    const auto clip_pose = skeleton.evaluate_current_clipping_attachment(*slot_index);
    ok &= expect(
        clip_pose.has_value() && clip_pose->polygon.size() == source_polygon->size(),
        "tank clipping pose should evaluate with the flattened polygon");
    if (!ok) {
        return false;
    }

    const std::vector<marrow::runtime::BoneWorldTransform> world_transforms =
        skeleton.bone_world_transforms().materialize();
    for (std::size_t vertex_index = 0; vertex_index < source_polygon->size(); ++vertex_index) {
        double total_weight = 0.0;
        marrow::runtime::MeshWorldVertex expected_world;
        for (const SourceMeshInfluence& influence : (*source_polygon)[vertex_index]) {
            if (influence.weight <= 0.0) {
                continue;
            }

            const marrow::runtime::MeshWorldVertex transformed = transform_mesh_vertex(
                world_transforms[influence.bone_index],
                influence.x,
                influence.y);
            expected_world.x += transformed.x * influence.weight;
            expected_world.y += transformed.y * influence.weight;
            total_weight += influence.weight;
        }

        const std::string vertex_label =
            "tank weighted clipping vertex " + std::to_string(vertex_index);
        ok &= expect(total_weight > 0.0, vertex_label + " should preserve positive weight");
        if (total_weight <= 0.0) {
            continue;
        }

        expected_world.x /= total_weight;
        expected_world.y /= total_weight;
        ok &= expect_near(
            clip_pose->polygon[vertex_index].x,
            expected_world.x,
            0.2,
            vertex_label + " x");
        ok &= expect_near(
            clip_pose->polygon[vertex_index].y,
            expected_world.y,
            0.2,
            vertex_label + " y");
    }

    return ok;
}

/// Path timelines, which only the tank has, are the ones that are still skipped.
bool verify_real_asset_constraint_timeline_warnings() {
    bool ok = true;
    for (const std::string name : {"raptor", "spineboy", "tank"}) {
        const auto import_result = marrow::runtime::import_spine_json_file(
            "assets/spine-examples/" + name + "/" + name + "-pro.json");
        ok &= expect(import_result.document.has_value(), name + " should still import");
        const bool reported = diagnostics_include_fragments(
            import_result.report,
            marrow::runtime::SpineImportDiagnosticSeverity::Unsupported,
            "constraint_timelines_skipped",
            {});
        ok &= expect(
            reported == (name == "tank"),
            name + (reported ? " should import" : " should report") + " its constraint timelines");
        if (name == "tank") {
            ok &= expect(
                warnings_include_fragments(
                    import_result.warnings,
                    {"$.animations.drive", "skipped unsupported Spine constraint timelines: path"}),
                "the tank should warn about its path timelines alone");
        }
    }
    return ok;
}

std::optional<marrow::runtime::json::Document> import_text(
    std::string_view text,
    marrow::runtime::SpineImportReport* report_out = nullptr) {
    const auto document_result =
        marrow::runtime::json::parse_document(text, "<spine-import-rules>");
    if (!document_result) {
        std::cerr << document_result.error->format() << '\n';
        return std::nullopt;
    }
    const auto import_result =
        marrow::runtime::import_spine_json_document(*document_result.document);
    if (!import_result) {
        std::cerr << import_result.error->format() << '\n';
        return std::nullopt;
    }
    if (report_out != nullptr) {
        *report_out = import_result.report;
    }
    return *import_result.document;
}

/// A rig of one bone and one slot. `sections` and `animation` end up as they are written.
std::string rule_rig(
    std::string_view bone_members,
    std::string_view sections,
    std::string_view animation) {
    return R"json({"skeleton": {"spine": "4.2.22"},
        "bones": [{"name": "root"}, {"name": "source"}, {"name": "bone", "parent": "root")json" +
        std::string(bone_members) + R"json(}],
        "slots": [{"name": "slot", "bone": "bone"}], "skins": [{"name": "default"}], )json" +
        std::string(sections) + R"json("animations": {"move": {)json" + std::string(animation) +
        "}}}";
}

/// A rig for the timelines of slots and attachments. Both slots are red in the setup pose;
/// `tinted` is transparent and has a blue dark color, `plain` shows the attachment `wing`.
/// The bone `back` points against `front`.
std::string slot_rig(std::string_view skins, std::string_view animation) {
    return R"json({"skeleton": {"spine": "4.2.22"},
        "bones": [{"name": "root"}, {"name": "front"}, {"name": "back", "scaleX": -1, "scaleY": -1}],
        "slots": [{"name": "tinted", "bone": "root", "color": "ff000000", "dark": "0000ff"},
                  {"name": "plain", "bone": "root", "color": "ff0000ff", "attachment": "wing"}],
        "skins": [)json" +
        std::string(skins) + R"json(], "animations": {"move": {)json" + std::string(animation) +
        "}}}";
}

bool expect_json(
    const marrow::runtime::json::Value* actual,
    std::string_view expected,
    std::string_view message) {
    const std::string text = actual == nullptr
        ? std::string("(absent)")
        : marrow::runtime::json::serialize_compact(*actual);
    if (text != expected) {
        std::cerr << "FAIL: " << message << "\n  expected " << expected << "\n  got      "
                  << text << '\n';
        return false;
    }
    return true;
}

bool verify_region_uvs(const marrow::runtime::json::Document& sample) {
    // The corners start at the bottom left, and v is 0 at the top of the art.
    return expect_json(
        find_nested_member(
            sample.root,
            {"skins", "default", "attachments", "body_slot", "hero_region", "uvs"}),
        "[0,1,1,1,1,0,0,0]",
        "an imported region should be the right way up");
}

bool verify_atlas_rotation() {
    const auto import_rotation = [](std::string_view rotate) {
        return marrow::runtime::import_spine_atlas_text(
            "page.png\nsize: 64, 64\nregion\n  bounds: 0, 0, 8, 16\n  rotate: " +
                std::string(rotate) + "\n",
            "<rotation.atlas>");
    };

    bool ok = true;
    for (const std::string_view rotate : {"45", "-30", "90.5", "nan", "inf"}) {
        ok &= expect(
            !import_rotation(rotate),
            "an atlas region with rotate " + std::string(rotate) + " should be refused");
    }
    for (const auto& [rotate, expected] : std::initializer_list<std::pair<const char*, double>>{
             {"true", 90.0}, {"180", 180.0}, {"-90", 270.0}, {"-360", 0.0}, {"450", 90.0}}) {
        const auto result = import_rotation(rotate);
        const std::string label = "rotate " + std::string(rotate);
        ok &= expect(static_cast<bool>(result), label + " should import");
        if (!result) {
            continue;
        }
        const auto atlas = marrow::runtime::AtlasLoader::load(result.documents.front());
        ok &= expect(static_cast<bool>(atlas), label + " should load");
        if (atlas) {
            ok &= expect_near(
                atlas.atlas_data->regions().front().rotate_degrees, expected, 1e-6, label);
        }
    }
    return ok;
}

bool expect_transform_mixes(
    const marrow::runtime::json::Document& document,
    std::string_view name,
    const std::array<double, 4>& expected,
    const std::string& label) {
    const auto load_result = marrow::runtime::load_skeleton_data(document);
    if (!load_result) {
        std::cerr << load_result.error->format() << '\n';
        return false;
    }
    for (const auto& constraint : load_result.skeleton_data->transform_constraints()) {
        if (constraint.name != name) {
            continue;
        }
        bool ok = expect_near(constraint.rotate_mix, expected[0], 1e-6, label + " rotate mix");
        ok &= expect_near(constraint.translate_mix, expected[1], 1e-6, label + " translate mix");
        ok &= expect_near(constraint.scale_mix, expected[2], 1e-6, label + " scale mix");
        ok &= expect_near(constraint.shear_mix, expected[3], 1e-6, label + " shear mix");
        ok &= expect(
            constraint.space == marrow::runtime::TransformConstraintSpace::World,
            label + " should follow its source in world space");
        return ok;
    }
    return expect(false, label + " should import");
}

bool verify_transform_mixes() {
    struct Expectation {
        const char* source_path;
        const char* constraint;
        std::array<double, 4> mixes;
    };
    bool ok = true;
    for (const Expectation& expectation : {
             Expectation{
                 "assets/spine-examples/spineboy/spineboy-pro.json",
                 "shoulder",
                 {0.0, -1.0, 0.0, 0.0}},
             Expectation{
                 "assets/spine-examples/spineboy/spineboy-pro.json",
                 "aim-head-transform",
                 {0.0, 0.0, 0.0, 0.0}},
             Expectation{
                 "assets/spine-examples/tank/tank-pro.json",
                 "wheel-big-transform",
                 {1.0, 0.0, 0.0, 0.0}}}) {
        const auto result = marrow::runtime::import_spine_json_file(expectation.source_path);
        ok &= expect(
            static_cast<bool>(result), std::string(expectation.source_path) + " should import");
        if (result) {
            ok &= expect_transform_mixes(
                *result.document, expectation.constraint, expectation.mixes, expectation.constraint);
        }
    }

    const auto import_mixes = [](std::string_view mixes,
                                 marrow::runtime::SpineImportReport* report) {
        return import_text(
            rule_rig(
                "",
                R"("transform": [{"name": "follow", "bones": ["bone"], "target": "source", )" +
                    std::string(mixes) + "}], ",
                ""),
            report);
    };
    marrow::runtime::SpineImportReport report;
    const auto split = import_mixes(R"("mixX": 1, "mixY": 0.5, "mixScaleX": 0.25)", &report);
    ok &= split.has_value() &&
        expect_transform_mixes(*split, "follow", {1.0, 1.0, 0.25, 1.0}, "split mix");
    ok &= expect(
        report.diagnostics.size() == 1 &&
            diagnostics_include_fragments(
                report,
                marrow::runtime::SpineImportDiagnosticSeverity::Warning,
                "warning",
                {"'follow'", "mixX 1", "mixY 0.5"}),
        "only the differing mixY should be reported, with both values");

    const auto split_scale = import_mixes(R"("mixScaleX": 0.25, "mixScaleY": 0.75)", &report);
    ok &= split_scale.has_value() &&
        expect_transform_mixes(*split_scale, "follow", {1.0, 1.0, 0.25, 1.0}, "split scale mix");
    ok &= expect(
        report.diagnostics.size() == 1 &&
            diagnostics_include_fragments(
                report,
                marrow::runtime::SpineImportDiagnosticSeverity::Warning,
                "warning",
                {"'follow'", "mixScaleX 0.25", "mixScaleY 0.75"}),
        "a differing mixScaleY should be reported, with both values");

    const auto old_names = import_mixes(
        R"("rotateMix": 0.1, "translateMix": 0.2, "scaleMix": 0.3, "shearMix": 0.4)", &report);
    ok &= old_names.has_value() &&
        expect_transform_mixes(*old_names, "follow", {0.1, 0.2, 0.3, 0.4}, "3.8 names");
    ok &= expect(report.diagnostics.empty(), "the 3.8 names should import without a diagnostic");
    const auto both_names = import_mixes(R"("rotateMix": 0.1, "mixRotate": 0.6)", &report);
    ok &= both_names.has_value() &&
        expect_transform_mixes(*both_names, "follow", {0.6, 1.0, 1.0, 1.0}, "both names");
    return ok;
}

bool verify_bone_members() {
    struct Expectation {
        const char* members;
        const char* inherit;
        const char* length;
    };
    bool ok = true;
    for (const Expectation& expectation : {
             Expectation{R"(, "inherit": "onlyTranslation")", R"("onlyTranslation")", "(absent)"},
             Expectation{R"(, "transform": "noScale")", R"("noScale")", "(absent)"},
             Expectation{
                 R"(, "inherit": "noScaleOrReflection", "transform": "noScale")",
                 R"("noScaleOrReflection")",
                 "(absent)"},
             Expectation{R"(, "length": 48.5)", "(absent)", "48.5"},
             Expectation{R"(, "length": 0)", "(absent)", "(absent)"}}) {
        const auto document = import_text(rule_rig(expectation.members, "", ""));
        ok &= document.has_value();
        if (!document.has_value()) {
            continue;
        }
        const auto& bone =
            marrow::runtime::json::find_member(document->root, "bones")->as_array().at(2);
        ok &= expect_json(
            marrow::runtime::json::find_member(bone, "inherit"),
            expectation.inherit,
            "the inherit mode of a bone with" + std::string(expectation.members));
        ok &= expect_json(
            marrow::runtime::json::find_member(bone, "length"),
            expectation.length,
            "the length of a bone with" + std::string(expectation.members));
    }

    const auto wrong = marrow::runtime::json::parse_document(
        rule_rig(R"(, "inherit": "sometimes")", "", ""), "<spine-inherit>");
    const auto refused = marrow::runtime::import_spine_json_document(*wrong.document);
    ok &= expect(
        !refused && refused.error->message.find("$.bones[2].inherit") != std::string::npos,
        "an unknown inherit mode should be refused by the name in the file");
    return ok;
}

/// Lists the constraints of the sample four times, with orders that differ from the file's.
bool verify_constraint_order(const marrow::runtime::json::Document& spine_sample) {
    using marrow::runtime::json::Value;
    bool ok = true;
    for (const char* kind : {"ik", "transform", "path"}) {
        marrow::runtime::json::Document document = spine_sample;
        Value::Array& constraints =
            marrow::runtime::json::find_member(document.root, kind)->as_array();
        const Value original = constraints.front();
        constraints.clear();
        for (const auto& [name, order] : std::initializer_list<std::pair<const char*, int>>{
                 {"a", 1}, {"b", 0}, {"c", 1}, {"unordered", -1}}) {
            Value constraint = original;
            constraint.as_object().insert_or_assign("name", Value(std::string(name), {}));
            if (order >= 0) {
                constraint.as_object().insert_or_assign("order", Value(double(order), {}));
            }
            constraints.push_back(std::move(constraint));
        }

        const auto result = marrow::runtime::import_spine_json_document(document);
        ok &= expect(static_cast<bool>(result), std::string(kind) + " should import");
        if (!result) {
            continue;
        }
        std::string names;
        for (const Value& constraint :
             marrow::runtime::json::find_member(result.document->root, kind)->as_array()) {
            names += marrow::runtime::json::find_member(constraint, "name")->as_string() + ' ' +
                marrow::runtime::json::serialize_compact(
                    *marrow::runtime::json::find_member(constraint, "order")) +
                ' ';
        }
        ok &= expect(
            names == "b 0 unordered 0 a 1 c 1 ",
            std::string(kind) + " constraints should be sorted by order and keep it, got " +
                names);
    }
    return ok;
}

bool verify_constraint_keys() {
    using marrow::runtime::json::parse_document;
    constexpr const char* kConstraints = R"json(
        "ik": [{"name": "reach", "bones": ["bone"], "target": "source",
                "mix": 0.25, "softness": 4, "bendPositive": false, "stretch": true}],
        "transform": [{"name": "follow", "bones": ["bone"], "target": "source",
                "mixRotate": 0.1, "mixX": 0.2, "mixScaleX": 0.3, "mixShearY": 0.4}], )json";
    const auto import_keys = [&](std::string_view keys, marrow::runtime::SpineImportReport* report) {
        return import_text(rule_rig("", kConstraints, keys), report);
    };
    marrow::runtime::SpineImportReport report;
    const auto expect_track = [&](std::string_view keys,
                                  const char* kind,
                                  const char* name,
                                  std::string_view expected,
                                  const char* message) {
        const auto document = import_keys(keys, &report);
        return document.has_value() &&
            expect_json(
                find_nested_member(document->root, {"animations", "move", kind, name}),
                expected,
                message);
    };

    bool ok = expect_track(
        R"("ik": {"reach": [{"time": 1}, {"time": 2, "mix": 0.5, "curve": "stepped"},
            {"time": 3, "softness": 8, "compress": true}]})",
        "ik",
        "reach",
        R"([{"bendPositive":false,"compress":false,"curve":"stepped","mix":0.25,"softness":4,)"
        R"("stretch":true,"time":0},)"
        R"({"bendPositive":true,"compress":false,"curve":"linear","mix":1,"softness":0,)"
        R"("stretch":false,"time":1},)"
        R"({"bendPositive":true,"compress":false,"curve":"stepped","mix":0.5,"softness":0,)"
        R"("stretch":false,"time":2},)"
        R"({"bendPositive":true,"compress":true,"curve":"linear","mix":1,"softness":8,)"
        R"("stretch":false,"time":3}])",
        "an IK key should have Spine's defaults, and the setup values should hold until the first");
    ok &= expect(report.diagnostics.empty(), "IK keys should import without a diagnostic");

    ok &= expect_track(
        R"("transform": {"follow": [
            {"mixRotate": 0, "mixX": 0, "mixScaleX": 0, "mixShearY": 0,
             "curve": [0.25, 0, 0.75, 1, 0.25, 0, 0.75, 1, 0.25, 0, 0.75, 1,
                       0.25, 0, 0.75, 1, 0.25, 0, 0.75, 1, 0.25, 0, 0.75, 1]},
            {"time": 1}]})",
        "transform",
        "follow",
        R"([{"curve":[0.25,0,0.75,1],"rotateMix":0,"scaleMix":0,"shearMix":0,"time":0,)"
        R"("translateMix":0},)"
        R"({"curve":"linear","rotateMix":1,"scaleMix":1,"shearMix":1,"time":1,"translateMix":1}])",
        "a transform key should have Spine's defaults and one curve");
    ok &= expect(report.diagnostics.empty(), "transform keys should import without a diagnostic");

    ok &= expect_track(
        R"("transform": {"follow": [
            {"rotateMix": 0.5, "translateMix": 0.25, "scaleMix": 0.75, "shearMix": 0}]})",
        "transform",
        "follow",
        R"([{"curve":"linear","rotateMix":0.5,"scaleMix":0.75,"shearMix":0,"time":0,)"
        R"("translateMix":0.25}])",
        "the 3.8 names should import");

    // The y mixes and their curves are left out; the curve of x stays as it is.
    ok &= expect_track(
        R"("transform": {"follow": [
            {"mixX": 0, "mixY": 0.5, "mixScaleX": 1,
             "curve": [0, 1, 1, 1, 0.25, 0, 0.75, 1, 0, 0.5, 0, 0.5,
                       0, 1, 1, 1, 0, 1, 1, 1, 0, 1, 1, 1]},
            {"time": 1, "mixY": 0, "mixScaleY": 0.5}]})",
        "transform",
        "follow",
        R"([{"curve":[0.25,0,0.75,1],"rotateMix":1,"scaleMix":1,"shearMix":1,"time":0,)"
        R"("translateMix":0},)"
        R"({"curve":"linear","rotateMix":1,"scaleMix":1,"shearMix":1,"time":1,"translateMix":1}])",
        "a key should take the mixes of x");
    ok &= expect(
        report.diagnostics.size() == 2U &&
            diagnostics_include_fragments(
                report,
                marrow::runtime::SpineImportDiagnosticSeverity::Warning,
                "warning",
                {"transform.follow[0]", "mixX 0", "mixY 0.5"}) &&
            diagnostics_include_fragments(
                report,
                marrow::runtime::SpineImportDiagnosticSeverity::Warning,
                "warning",
                {"transform.follow[1]", "mixScaleX 1", "mixScaleY 0.5"}),
        "a track should report the first key of each split mix");

    const auto nothing = import_keys(R"("ik": {"reach": []})", &report);
    ok &= expect(
        nothing.has_value() &&
            find_nested_member(nothing->root, {"animations", "move", "ik"}) == nullptr,
        "a timeline without keys should give no track");

    const auto unknown = marrow::runtime::import_spine_json_document(
        *parse_document(
             rule_rig("", kConstraints, R"("ik": {"follow": [{}]})"), "<unknown constraint>")
             .document);
    ok &= expect(
        !unknown &&
            unknown.error->message.find("unknown ik constraint 'follow'") != std::string::npos,
        "a key for a constraint of another kind should be refused");
    return ok;
}

bool verify_curve_times() {
    struct Expectation {
        const char* label;
        const char* timeline;
        std::array<double, 4> curve;
        std::optional<std::array<double, 4>> curve_y;
    };
    bool ok = true;
    for (const Expectation& expectation : {
             Expectation{
                 "a first control point after the second",
                 R"("rotate": [{"value": 0, "curve": [0.8, 2, 0.2, 9]}, {"time": 1, "value": 10}])",
                 {0.8, 0.2, 0.2, 0.9},
                 std::nullopt},
             Expectation{
                 "the same in a two-axis track",
                 R"("translate": [{"curve": [0.8, 2, 0.2, 9, 0.8, 4, 0.2, 18]},
                    {"time": 1, "x": 10, "y": 20}])",
                 {0.8, 0.2, 0.2, 0.9},
                 std::nullopt},
             Expectation{
                 "two axes with a curve each",
                 R"("translate": [{"curve": [0.2, 1, 0.8, 9, 0.4, 10, 0.6, 18]},
                    {"time": 1, "x": 10, "y": 20}])",
                 {0.2, 0.1, 0.8, 0.9},
                 std::array<double, 4>{0.4, 0.5, 0.6, 0.9}},
             Expectation{
                 "two axes of which one stays as it is",
                 R"("translate": [{"curve": [0.4, 0, 0.6, 0, 0.2, 2, 0.8, 18]},
                    {"time": 1, "y": 20}])",
                 {0.2, 0.1, 0.8, 0.9},
                 std::nullopt},
             Expectation{
                 "a segment that lies within 0 to 1 second",
                 R"("rotate": [{"time": 0, "value": 0},
                    {"time": 0.5, "value": 10, "curve": [0.8, 12, 0.6, 19]},
                    {"time": 0.9, "value": 20}])",
                 {0.75, 0.2, 0.25, 0.9},
                 std::nullopt},
             Expectation{
                 "a control time that is off by rounding",
                 R"("rotate": [{"value": 0, "curve": [0.3, 2, 0.667, 10]},
                    {"time": 0.6664, "value": 10}])",
                 {0.3 / 0.6664, 0.2, 1.0, 1.0},
                 std::nullopt},
             Expectation{
                 "a curve whose time stands still for a moment",
                 R"("rotate": [{"time": 0.0951, "value": 0, "curve": [1.2537, 2, 0.095, 9]},
                    {"time": 1.2537, "value": 10}])",
                 {1.0, 0.2, 0.0, 0.9},
                 std::nullopt}}) {
        marrow::runtime::SpineImportReport report;
        const auto document = import_text(
            rule_rig("", "", R"("bones": {"bone": {)" + std::string(expectation.timeline) + "}}"),
            &report);
        ok &= document.has_value();
        if (!document.has_value()) {
            continue;
        }
        const auto load_result = marrow::runtime::load_skeleton_data(*document);
        ok &= expect(static_cast<bool>(load_result), expectation.label);
        const auto* animation = load_result.skeleton_data->find_animation("move");
        const std::size_t bone = load_result.skeleton_data->find_bone_index("bone").value();
        const auto* rotate = animation->find_rotate_timeline(bone);
        const auto* translate = animation->find_translate_timeline(bone);
        const marrow::runtime::Interpolation& curve = rotate == nullptr
            ? translate->keyframes.front().interpolation
            : rotate->keyframes[rotate->keyframes.size() - 2U].interpolation;
        ok &= expect_curve_points(
            curve,
            expectation.curve[0],
            expectation.curve[1],
            expectation.curve[2],
            expectation.curve[3],
            1e-5,
            expectation.label);
        const std::string label_y = std::string(expectation.label) + ", y";
        const bool has_curve_y =
            translate != nullptr && translate->keyframes.front().interpolation_y.has_value();
        ok &= expect(
            has_curve_y == expectation.curve_y.has_value(),
            label_y + " should have a curve of its own only when it differs");
        if (has_curve_y && expectation.curve_y.has_value()) {
            const auto& expected = *expectation.curve_y;
            ok &= expect_curve_points(
                *translate->keyframes.front().interpolation_y,
                expected[0],
                expected[1],
                expected[2],
                expected[3],
                1e-5,
                label_y);
        }
        ok &= expect(
            report.diagnostics.empty(),
            std::string(expectation.label) + " should import without a diagnostic");
    }

    const auto one_axis = marrow::runtime::json::parse_document(
        rule_rig(
            "",
            "",
            R"("bones": {"bone": {"translate": [{"curve": [0.2, 1, 0.8, 9]}, {"time": 1, "x": 10}]}})"),
        "<spine-one-axis-curve>");
    const auto refused = marrow::runtime::import_spine_json_document(*one_axis.document);
    ok &= expect(
        !refused && refused.error->message.find("exactly 8 control") != std::string::npos,
        "a two-axis curve with the numbers of one axis should be refused");

    const auto goblins = marrow::runtime::import_spine_json_file(
        "assets/spine-examples/goblins/goblins-pro.json");
    const auto* leg_keys = find_nested_member(
        goblins.document->root,
        {"animations", "walk", "bones", "right-upper-leg", "rotate"});
    for (const auto& key : leg_keys->as_array()) {
        if (std::abs(marrow::runtime::json::find_member(key, "time")->as_number() - 0.7333) >
            1e-6) {
            continue;
        }
        const auto* curve = marrow::runtime::json::find_member(key, "curve");
        const std::array<double, 4> expected{
            (0.795 - 0.7333) / (0.8667 - 0.7333),
            (37.71 - 34.87) / (58.69 - 34.87),
            1.0,
            1.0};
        for (std::size_t index = 0; index < expected.size(); ++index) {
            ok &= expect_near(
                curve->as_array().at(index).as_number(),
                expected[index],
                1e-5,
                "goblins right-upper-leg curve at 0.7333, number " + std::to_string(index));
        }
    }
    return ok;
}

/// Where the time of a Spine curve runs back or past a key, the value jumps. The importer cuts such
/// a curve into keys that Marrow can hold and puts a stepped key right before the jump.
bool verify_cut_curves() {
    using marrow::runtime::json::find_member;
    struct Key {
        double time;
        double angle;
        std::vector<double> curve;
    };
    struct Expectation {
        const char* label;
        const char* rotate;
        /// The key before the last one is stepped where it has no curve.
        std::vector<Key> keys;
        const char* diagnostic;
        /// A time, and the angle that Spine shows then.
        std::array<double, 2> sample;
    };
    bool ok = true;
    for (const Expectation& expectation : {
             Expectation{
                 "both control times far outside",
                 R"([{"value": 0, "curve": [-0.2, 2, 1.4, 9]}, {"time": 1, "value": 10}])",
                 {{0.0, 0.0, {}},
                  {0.00001, 0.930865, {0.116703, 0.261472, 0.78758, 0.724856}},
                  {0.99999, 8.443941, {}},
                  {1.0, 10.0, {}}},
                 "bezier_time_turns_back",
                 {0.5, 4.884513}},
             Expectation{
                 "the same at 200 seconds, where times in 32 bits are 0.000015 apart",
                 R"([{"time": 200, "value": 0, "curve": [199.8, 2, 201.4, 9]},
                     {"time": 201, "value": 10}])",
                 {{0.0, 0.0, {}},
                  {200.0, 0.0, {}},
                  {200.000201, 0.934074, {0.117251, 0.261648, 0.787404, 0.72479}},
                  {200.999799, 8.442083, {}},
                  {201.0, 10.0, {}}},
                 "bezier_time_turns_back",
                 {200.5, 4.884513}},
             Expectation{
                 "a control time outside while the time still rises all the way",
                 R"([{"value": 10, "curve": [0.15, 4, -0.15, -40]}, {"time": 1, "value": -40}])",
                 {{0.0, 10.0, {0.633333, 0.148514, 0.816667, 0.519798}},
                  {0.0560942, 0.431513, {0.035106, 0.366187, 0.070213, 1.0}},
                  {1.0, -40.0, {}}},
                 nullptr,
                 {0.3, -30.112168}},
             Expectation{
                 "a segment that is too short for a jump of its own",
                 R"([{"value": 0, "curve": [-0.2, 2, 1.4, 9]}, {"time": 0.00003, "value": 10}])",
                 {{0.0, 0.0, {0.0, 0.2, 1.0, 0.9}}, {0.00003, 10.0, {}}},
                 "bezier_control_points_clamped",
                 {0.00003, 10.0}},
             Expectation{
                 "a bent curve between equal values",
                 R"([{"value": 5, "curve": [0.25, 9, 0.75, 9]}, {"time": 1, "value": 5}])",
                 {{0.0, 5.0, {0.25, 0.666667, 0.625, 1.0}},
                  {0.5, 8.0, {0.375, 0.0, 0.75, 0.333333}},
                  {1.0, 5.0, {}}},
                 nullptr,
                 {0.25, 7.379187}}}) {
        const std::string label = expectation.label;
        marrow::runtime::SpineImportReport report;
        const auto document = import_text(
            rule_rig(
                "",
                "",
                R"("bones": {"bone": {"rotate": )" + std::string(expectation.rotate) + "}}"),
            &report);
        if (!expect(document.has_value(), label + " should import")) {
            ok = false;
            continue;
        }
        const auto loaded = marrow::runtime::load_skeleton_data(*document);
        ok &= expect(static_cast<bool>(loaded), label + " should give keys that load");
        if (loaded) {
            const auto& [time, angle] = expectation.sample;
            ok &= expect_optional_near(
                loaded.skeleton_data->find_animation("move")->sample_bone_rotation(
                    loaded.skeleton_data->find_bone_index("bone").value(), time),
                angle,
                1e-3,
                label + " at " + std::to_string(time) + " s");
        }
        ok &= expect(
            report.diagnostics.size() == (expectation.diagnostic == nullptr ? 0U : 1U) &&
                (expectation.diagnostic == nullptr ||
                 report.diagnostics.front().code == expectation.diagnostic),
            label + " should give " +
                (expectation.diagnostic == nullptr ? "no diagnostic" : expectation.diagnostic));

        const auto& keys = find_nested_member(
                               document->root, {"animations", "move", "bones", "bone", "rotate"})
                               ->as_array();
        if (!expect(
                keys.size() == expectation.keys.size(),
                label + " should give " + std::to_string(expectation.keys.size()) + " keys")) {
            ok = false;
            continue;
        }
        for (std::size_t index = 0; index < keys.size(); ++index) {
            const Key& expected = expectation.keys[index];
            const std::string key_label = label + ", key " + std::to_string(index);
            ok &= expect_near(
                find_member(keys[index], "time")->as_number(),
                expected.time,
                1e-7,
                key_label + " time");
            ok &= expect_near(
                find_member(keys[index], "angle")->as_number(),
                expected.angle,
                1e-5,
                key_label + " angle");
            const auto& curve = *find_member(keys[index], "curve");
            if (expected.curve.empty()) {
                ok &= expect(
                    curve.is_string() &&
                        curve.as_string() == (index + 1U == keys.size() ? "linear" : "stepped"),
                    key_label + " should be stepped, or linear as the last one");
                continue;
            }
            ok &= expect(curve.is_array(), key_label + " should have a curve");
            for (std::size_t number = 0; curve.is_array() && number < 4U; ++number) {
                ok &= expect_near(
                    curve.as_array().at(number).as_number(),
                    expected.curve[number],
                    1e-5,
                    key_label + " curve number " + std::to_string(number));
            }
        }
    }

    const auto import_translate = [&](const std::string& keys) {
        const auto document =
            import_text(rule_rig("", "", R"("bones": {"bone": {"translate": )" + keys + "}}"));
        const auto loaded = marrow::runtime::load_skeleton_data(*document);
        const auto* timeline = loaded
            ? loaded.skeleton_data->find_animation("move")->find_translate_timeline(
                  loaded.skeleton_data->find_bone_index("bone").value())
            : nullptr;
        ok &= expect(timeline != nullptr, "the two axes should load: " + keys);
        return timeline != nullptr ? *timeline : marrow::runtime::BoneTranslateTimeline{};
    };

    // Two jumps that are less than two stepped keys apart are one: x jumps at 0.84026 and y at
    // 0.84028, both from 30.7 to 99.2.
    const auto close_jumps = import_translate(
        R"([{"curve": [2.1, 20, -0.6, 95, 2.10005, 20, -0.6, 95]},
            {"time": 1, "x": 100, "y": 100}])");
    if (expect(close_jumps.keyframes.size() == 4U, "two jumps beside each other should be one")) {
        const auto& before = close_jumps.keyframes[1];
        const auto& after = close_jumps.keyframes[2];
        ok &= expect_near(before.x, 30.7, 0.5, "x before the jump");
        ok &= expect_near(before.y, 30.7, 0.5, "y before the jump");
        ok &= expect_near(after.x, 99.2, 0.5, "x after the jump");
        ok &= expect_near(after.y, 99.2, 0.5, "y after the jump");
    } else {
        ok = false;
    }

    // The jump of x cuts y 0.000002 before its first value. A curve in shares of so short a way
    // is too coarse in 32 bits.
    const auto short_way = marrow::runtime::sample_translate_timeline(
        import_translate(
            R"([{"time": 0.2635, "x": 14.52, "y": -46.38,
                 "curve": [2.9012, -8.697, 0.5847, 14.015, 1.3911, -47.018, 0.3597, -46.161]},
                {"time": 1.5037, "x": -23.55, "y": -46.38}])"),
        0.7986);
    ok &= expect_near(short_way.value().x, 9.836607, 1e-3, "x that jumps at its end");
    ok &= expect_near(short_way.value().y, -46.620739, 1e-3, "y that ends close to its start");

    // Every other control time of these rigs is inside its segment, or the curve can be cut there.
    for (const auto& [path, count] : {
             std::pair<const char*, std::ptrdiff_t>{
                 "assets/fixtures/spine_rules/spine_rules_curves.json", 1},
             {"assets/spine-examples/raptor/raptor-pro.json", 1},
             {"assets/spine-examples/spineboy/spineboy-pro.json", 2}}) {
        const auto result = marrow::runtime::import_spine_json_file(path);
        const auto count_of = [&](std::string_view code) {
            return std::count_if(
                result.report.diagnostics.begin(),
                result.report.diagnostics.end(),
                [&](const auto& diagnostic) { return diagnostic.code == code; });
        };
        ok &= expect(
            result && count_of("bezier_time_turns_back") == count &&
                count_of("bezier_control_points_clamped") == 0,
            std::string(path) + " should have " + std::to_string(count) +
                " curves that jump and none that are moved");
    }
    return ok;
}

constexpr std::string_view kLateKeysFixture = R"json({
  "skeleton": {"spine": "4.2.22"},
  "bones": [
    {"name": "root"},
    {"name": "bone", "parent": "root", "x": 10, "y": 20, "rotation": 30, "scaleX": 2,
     "scaleY": 0.5, "shearX": 4, "shearY": 5}
  ],
  "slots": [
    {"name": "back", "bone": "bone", "attachment": "art", "color": "ff000080"},
    {"name": "front", "bone": "bone"}
  ],
  "skins": [{"name": "default", "attachments": {
    "back": {"art": {"width": 4, "height": 4}, "other": {"width": 4, "height": 4}},
    "front": {"art": {"width": 4, "height": 4}}
  }}],
  "animations": {"late": {
    "bones": {"bone": {
      "rotate": [{"time": 0.5, "value": 40}],
      "translate": [{"time": 0.5, "x": 3, "y": 4}],
      "scale": [{"time": 0.5, "x": 3, "y": 4}],
      "shear": [{"time": 0.5, "x": 3, "y": 4}]
    }},
    "slots": {
      "back": {
        "attachment": [{"time": 0.5, "name": "other"}],
        "color": [{"time": 0.5, "color": "00ff00ff"}]
      },
      "front": {"attachment": [{"time": 0.5, "name": "art"}]}
    },
    "drawOrder": [{"time": 0.5, "offsets": [{"slot": "back", "offset": 1}]}]
  }}
})json";

bool verify_setup_pose_before_first_key() {
    const auto document = import_text(kLateKeysFixture);
    if (!document.has_value()) {
        return false;
    }
    const auto load_result = marrow::runtime::load_skeleton_data(*document);
    if (!expect(static_cast<bool>(load_result), "the late keys should load")) {
        return false;
    }

    const auto& data = *load_result.skeleton_data;
    marrow::runtime::Skeleton skeleton(load_result.skeleton_data);
    const std::size_t bone = data.find_bone_index("bone").value();
    bool ok = true;
    const auto expect_pose = [&](double time,
                                 const std::array<double, 7>& expected,
                                 std::string_view back,
                                 std::string_view front,
                                 const std::array<double, 4>& color,
                                 std::size_t first_drawn) {
        skeleton.apply_animation(*data.find_animation("late"), time);
        const std::string label = "at " + std::to_string(time) + " ";
        const marrow::runtime::BoneTransform& pose = skeleton.bone_poses()[bone].local_pose;
        const std::array<double, 7> actual{
            pose.rotation, pose.x, pose.y, pose.scale_x, pose.scale_y, pose.shear_x, pose.shear_y};
        for (std::size_t index = 0; index < actual.size(); ++index) {
            ok &= expect_near(
                actual[index], expected[index], 1e-5, label + "pose " + std::to_string(index));
        }
        const auto name = [&](std::size_t slot) {
            const auto* attachment = skeleton.current_attachment(slot);
            return attachment == nullptr ? std::string() : attachment->name;
        };
        ok &= expect(name(0U) == back, label + "the back slot shows '" + name(0U) + "'");
        ok &= expect(name(1U) == front, label + "the front slot shows '" + name(1U) + "'");
        const marrow::runtime::SlotColor& back_color = skeleton.slot_states()[0].color;
        ok &= expect_near(back_color.r, color[0], 1e-5, label + "red");
        ok &= expect_near(back_color.g, color[1], 1e-5, label + "green");
        ok &= expect_near(back_color.b, color[2], 1e-5, label + "blue");
        ok &= expect_near(back_color.a, color[3], 1e-5, label + "alpha");
        ok &= expect(skeleton.draw_order().front() == first_drawn, label + "the draw order");
    };
    const std::array<double, 7> setup_pose{30, 10, 20, 2, 0.5, 4, 5};
    const std::array<double, 4> setup_color{1, 0, 0, 128.0 / 255.0};
    expect_pose(0.0, setup_pose, "art", "", setup_color, 0U);
    expect_pose(0.49, setup_pose, "art", "", setup_color, 0U);
    expect_pose(0.5, {70, 13, 24, 6, 2, 7, 9}, "other", "art", {0, 1, 0, 1}, 1U);

    const auto early = import_text(rule_rig(
        "", "", R"("bones": {"bone": {"rotate": [{"value": 5}, {"time": 1, "value": 6}]}})"));
    ok &= early.has_value() &&
        expect_json(
            find_nested_member(early->root, {"animations", "move", "bones", "bone", "rotate"}),
            R"([{"angle":5,"curve":"linear","time":0},{"angle":6,"curve":"linear","time":1}])",
            "a track that starts at 0 should get no extra key");

    const auto goblins = marrow::runtime::import_spine_json_file(
        "assets/spine-examples/goblins/goblins-pro.json");
    const auto* eyes = find_nested_member(
        goblins.document->root, {"animations", "walk", "slots", "eyes", "attachment"});
    ok &= expect_json(
        eyes == nullptr ? nullptr : &eyes->as_array().front(),
        R"({"attachment":null,"time":0})",
        "the goblin should start to walk with open eyes");
    return ok;
}

bool verify_skipped_timeline_reports() {
    marrow::runtime::SpineImportReport report;
    const auto document = import_text(
        slot_rig(
            R"json({"name": "default", "attachments": {"plain": {
                "clip": {"type": "clipping", "end": "plain", "vertexCount": 3,
                         "vertices": [0, 0, 1, 0, 0, 1]},
                "wing": {"type": "mesh", "uvs": [0, 0, 1, 0, 0, 1], "triangles": [0, 1, 2],
                         "vertices": [0, 0, 1, 0, 0, 1]}}}})json",
            R"json("bones": {
                "back": {"translatex": [{"value": 1}], "inherit": [{"inherit": "noScale"}]},
                "front": {"translatex": [{"value": 1}], "rotate": [{"value": 1}]}},
              "slots": {
                "plain": {"rgb": [{"color": "ffffff"}], "alpha": [{}], "attachment": [{}]},
                "tinted": {"rgba2": [{"light": "ffffffff", "dark": "000000"}]}},
              "attachments": {"default": {"plain": {
                "clip": {"deform": [{"vertices": [1, 2]}]},
                "wing": {"deform": [{"vertices": [1, 2]}], "sequence": [{"delay": 1}]}}}}
            )json"),
        &report);
    bool ok = document.has_value();
    ok &= expect(report.diagnostics.size() == 3, "three kinds of timelines should be reported");
    struct Expectation {
        const char* code;
        const char* path;
        const char* timelines;
    };
    for (const Expectation& expectation : {
             Expectation{"bone_timelines_skipped", "bones", "timelines: inherit (1), translatex (2)"},
             Expectation{"slot_timelines_skipped", "slots", "timelines: alpha (1), rgb (1)"},
             Expectation{
                 "attachment_timelines_skipped",
                 "attachments",
                 "timelines: deform (1), sequence (1)"}}) {
        ok &= expect(
            diagnostics_include_fragments(
                report,
                marrow::runtime::SpineImportDiagnosticSeverity::Unsupported,
                expectation.code,
                {"$.animations.move." + std::string(expectation.path), expectation.timelines}),
            std::string(expectation.code) + " should name " + expectation.timelines);
    }
    return ok;
}

/// Whether the import of a rig is refused with a message that has `fragment` in it.
bool expect_refused(const std::string& rig, std::string_view fragment) {
    const auto document = marrow::runtime::json::parse_document(rig, "<refused rig>");
    if (!expect(static_cast<bool>(document), "the rig should be JSON")) {
        return false;
    }
    const auto result = marrow::runtime::import_spine_json_document(*document.document);
    return expect(
        !result && result.error->format().find(fragment) != std::string::npos,
        "an import should be refused with '" + std::string(fragment) + "'" +
            (result ? "" : ", not with " + result.error->format()));
}

bool verify_color_keys() {
    marrow::runtime::SpineImportReport report;
    const auto import_keys = [&](std::string_view slot, std::string_view timelines) {
        return import_text(
            slot_rig(
                R"({"name": "default"})",
                "\"slots\": {\"" + std::string(slot) + "\": {" + std::string(timelines) + "}}"),
            &report);
    };

    struct Expectation {
        const char* slot;
        const char* timeline;
        const char* color;
        const char* dark;
    };
    constexpr const char* kNoTrack = "(absent)";
    bool ok = true;
    for (const Expectation& expectation : {
             Expectation{
                 "tinted",
                 R"("rgba": [{"time": 1, "color": "00ff00ff", "curve": "stepped"},
                             {"time": 2, "color": "00ffff00"}])",
                 R"([{"a":0,"b":0,"curve":"stepped","g":0,"r":1,"time":0},)"
                 R"({"a":1,"b":0,"curve":"stepped","g":1,"r":0,"time":1},)"
                 R"({"a":0,"b":1,"curve":"linear","g":1,"r":0,"time":2}])",
                 kNoTrack},
             Expectation{
                 "tinted",
                 R"("rgb": [{"color": "00ff00", "curve": [0.25, 0, 0.75, 0, 0.25, 1, 0.75, 1,
                                                          0.25, 0, 0.75, 1]},
                            {"time": 1, "color": "00ffff"}])",
                 R"([{"a":0,"b":0,"curve":[0.25,0,0.75,1],"g":1,"r":0,"time":0},)"
                 R"({"a":0,"b":1,"curve":"linear","g":1,"r":0,"time":1}])",
                 kNoTrack},
             Expectation{
                 "tinted",
                 R"("alpha": [{"curve": [0.25, 0, 0.75, 1]}, {"time": 1, "value": 1}])",
                 R"([{"a":0,"b":0,"curve":[0.25,0,0.75,1],"g":0,"r":1,"time":0},)"
                 R"({"a":1,"b":0,"curve":"linear","g":0,"r":1,"time":1}])",
                 kNoTrack},
             Expectation{
                 "plain",
                 R"("alpha": [{}])",
                 R"([{"a":0,"b":0,"curve":"linear","g":0,"r":1,"time":0}])",
                 kNoTrack},
             // The light and the dark color have a curve of their own.
             Expectation{
                 "tinted",
                 R"("rgba2": [{"light": "000000ff", "dark": "000000",
                               "curve": [0.25, 0, 0.75, 1, 0.25, 0, 0.75, 1, 0.25, 0, 0.75, 1,
                                         0, 1, 1, 1, 0.5, 0, 0.5, 1, 0.5, 0, 0.5, 1,
                                         0.5, 0, 0.5, 1]},
                              {"time": 1, "light": "ffffffff", "dark": "ffffff"}])",
                 R"([{"a":1,"b":0,"curve":[0.25,0,0.75,1],"g":0,"r":0,"time":0},)"
                 R"({"a":1,"b":1,"curve":"linear","g":1,"r":1,"time":1}])",
                 R"([{"b":0,"curve":[0.5,0,0.5,1],"g":0,"r":0,"time":0},)"
                 R"({"b":1,"curve":"linear","g":1,"r":1,"time":1}])"},
             Expectation{
                 "tinted",
                 R"("rgb2": [{"time": 1, "light": "00ff00", "dark": "ff0000",
                              "curve": [1.25, 0, 1.75, 1, 1.25, 1, 1.75, 1, 1.25, 0, 1.75, 0,
                                        1.5, 1, 1.5, 1, 1.5, 0, 1.5, 1, 1.5, 0, 1.5, 0]},
                             {"time": 2, "light": "ffff00", "dark": "ffff00"}])",
                 R"([{"a":0,"b":0,"curve":"stepped","g":0,"r":1,"time":0},)"
                 R"({"a":0,"b":0,"curve":[0.25,0,0.75,1],"g":1,"r":0,"time":1},)"
                 R"({"a":0,"b":0,"curve":"linear","g":1,"r":1,"time":2}])",
                 R"([{"b":1,"curve":"stepped","g":0,"r":0,"time":0},)"
                 R"({"b":0,"curve":[0.5,0,0.5,1],"g":0,"r":1,"time":1},)"
                 R"({"b":0,"curve":"linear","g":1,"r":1,"time":2}])"},
             // Spine 3 has one curve for a key, up to 3.7 as an array.
             Expectation{
                 "tinted",
                 R"("color": [{"color": "00ff00ff", "curve": 0.25, "c3": 0.75},
                              {"time": 1, "color": "ff00ff00"}])",
                 R"([{"a":1,"b":0,"curve":[0.25,0,0.75,1],"g":1,"r":0,"time":0},)"
                 R"({"a":0,"b":1,"curve":"linear","g":0,"r":1,"time":1}])",
                 kNoTrack},
             Expectation{
                 "tinted",
                 R"("twoColor": [{"light": "00ff00ff", "dark": "ff0000",
                                  "curve": [0.25, 0, 0.75, 1]},
                                 {"time": 1, "light": "ff00ff00", "dark": "00ff00"}])",
                 R"([{"a":1,"b":0,"curve":[0.25,0,0.75,1],"g":1,"r":0,"time":0},)"
                 R"({"a":0,"b":1,"curve":"linear","g":0,"r":1,"time":1}])",
                 R"([{"b":0,"curve":[0.25,0,0.75,1],"g":0,"r":1,"time":0},)"
                 R"({"b":0,"curve":"linear","g":1,"r":0,"time":1}])"}}) {
        const auto document = import_keys(expectation.slot, expectation.timeline);
        if (!expect(document.has_value(), "color keys should import")) {
            ok = false;
            continue;
        }
        const std::string label = "the track of " + std::string(expectation.timeline);
        const auto expect_track = [&](const char* member, const char* expected) {
            return expect_json(
                find_nested_member(
                    document->root, {"animations", "move", "slots", expectation.slot, member}),
                expected,
                std::string(member) + ", " + label);
        };
        ok &= expect_track("color", expectation.color);
        ok &= expect_track("dark", expectation.dark);
        ok &= expect(report.diagnostics.empty(), label + " should import without a diagnostic");
    }

    const auto nothing = import_keys("tinted", R"("rgba2": [])");
    ok &= expect(
        nothing.has_value() &&
            find_nested_member(nothing->root, {"animations", "move", "slots"}) == nullptr,
        "a color timeline without keys should give no track");

    const auto undarkened =
        import_keys("plain", R"("rgba2": [{"light": "00ff00ff", "dark": "ff0000"}])");
    ok &= expect(
        undarkened.has_value() && report.diagnostics.size() == 1U &&
            diagnostics_include_fragments(
                report,
                marrow::runtime::SpineImportDiagnosticSeverity::Unsupported,
                "two_color_timeline_unsupported",
                {"$.animations.move.slots.plain.rgba2", "no dark color"}),
        "dark keys of a slot without a dark color should be reported");
    ok &= undarkened.has_value() &&
        expect_json(
              find_nested_member(undarkened->root, {"animations", "move", "slots", "plain"}),
              R"({"color":[{"a":1,"b":0,"curve":"linear","g":1,"r":0,"time":0}]})",
              "a slot without a dark color should take the light keys");

    const auto refused = [](std::string_view timeline, std::string_view fragment) {
        return expect_refused(
            slot_rig(
                R"({"name": "default"})",
                "\"slots\": {\"tinted\": {" + std::string(timeline) + "}}"),
            fragment);
    };
    ok &= refused(R"("rgba": [{"color": "green"}])", "tinted.rgba[0].color");
    ok &= refused(R"("rgba2": [{"light": "ffffffff"}])", "tinted.rgba2[0].dark");
    ok &= refused(R"("alpha": [{"time": 1}, {"time": 1}])", "tinted.alpha[1].time");
    return ok;
}

/// A mesh in the shape of a triangle, or of a square when it has four vertices.
std::string mesh_of(int vertex_count) {
    return vertex_count == 3
        ? R"({"type": "mesh", "uvs": [0, 0, 1, 0, 0, 1], "triangles": [0, 1, 2],
              "vertices": [0, 0, 8, 0, 0, 8]})"
        : R"({"type": "mesh", "uvs": [0, 1, 1, 1, 1, 0, 0, 0], "triangles": [0, 1, 2, 2, 3, 0],
              "vertices": [0, 0, 8, 0, 8, 8, 0, 8]})";
}

bool verify_deform_keys() {
    marrow::runtime::SpineImportReport report;
    const auto skin_with = [](std::string_view attachments) {
        return "{\"name\": \"default\", \"attachments\": {\"plain\": {" +
            std::string(attachments) + "}}}";
    };
    const std::string wing = "\"wing\": " + mesh_of(3);
    constexpr const char* kKeys = R"([{"time": 1, "offset": 3, "vertices": [4, 2],
        "curve": [1.25, 0, 1.75, 1]}, {"time": 2}])";
    constexpr const char* kTrack =
        R"([{"curve":"stepped","time":0,"vertices":[0,0,0,0,0,0]},)"
        R"({"curve":[0.25,0,0.75,1],"time":1,"vertices":[0,0,0,4,2,0]},)"
        R"({"curve":"linear","time":2,"vertices":[0,0,0,0,0,0]}])";

    bool ok = true;
    for (const std::string& timelines :
         {R"("attachments": {"default": {"plain": {"wing": {"deform": )" + std::string(kKeys) + "}}}}",
          // Up to Spine 4.0.
          R"("deform": {"default": {"plain": {"wing": )" + std::string(kKeys) + "}}}"}) {
        const auto document = import_text(slot_rig(skin_with(wing), timelines), &report);
        ok &= expect(
            document.has_value() && report.diagnostics.empty(),
            "deform keys should import without a diagnostic");
        ok &= document.has_value() &&
            expect_json(
                  find_nested_member(document->root, {"animations", "move", "deform"}),
                  "{\"plain\":{\"wing\":" + std::string(kTrack) + "}}",
                  "a deform key should name every vertex, and the setup shape hold until the first");
    }

    // One vertex on the bones `front` and `back`, which point against each other, one with five
    // influences, of which Marrow keeps four, and one on `back` alone.
    const auto weighted = import_text(
        slot_rig(
            skin_with(R"("wing": {"type": "mesh", "uvs": [0, 0, 1, 0, 0, 1],
                "triangles": [0, 1, 2], "vertices": [
                    2, 1, 0, 0, 0.5, 2, 0, 0, 0.5,
                    5, 0, 8, 0, 0.25, 1, 8, 0, 0.25, 0, 8, 0, 0.125, 1, 8, 0, 0.125, 0, 8, 0, 0.0625,
                    1, 2, 0, 8, 1]})"),
            R"("attachments": {"default": {"plain": {"wing": {"deform": [{"vertices": [
                4, 2, 2, 6,
                3, 6, 3, 6, 6, 12, 6, 12, 900, 900,
                5, 7]}]}}}})"),
        &report);
    const auto* weighted_offsets = weighted.has_value()
        ? find_nested_member(weighted->root, {"animations", "move", "deform", "plain", "wing"})
        : nullptr;
    if (expect(weighted_offsets != nullptr, "deform keys of a weighted mesh should import")) {
        const auto& offsets = find_nested_member(weighted_offsets->as_array().front(), {"vertices"})
                                  ->as_array();
        const std::array<double, 6> expected{3.0, 4.0, 4.0, 8.0, 5.0, 7.0};
        ok &= expect(offsets.size() == expected.size(), "every vertex should have one offset");
        for (std::size_t index = 0; index < std::min(offsets.size(), expected.size()); ++index) {
            ok &= expect_near(
                offsets[index].as_number(),
                expected[index],
                1e-9,
                "number " + std::to_string(index) + " of the offsets of a weighted mesh");
        }
        double kept_weight = 0.0;
        for (const auto& influence :
             find_nested_member(
                 weighted->root, {"skins", "default", "attachments", "plain", "wing", "weights"})
                 ->as_array()[1]
                 .as_array()) {
            kept_weight += find_nested_member(influence, {"weight"})->as_number();
        }
        ok &= expect_near(kept_weight, 1.0, 1e-9, "the weights that a vertex keeps");
    } else {
        ok = false;
    }

    const auto refused = [&](std::string_view timelines, std::string_view fragment) {
        return expect_refused(
            slot_rig(
                skin_with(wing),
                R"("attachments": {"default": {"plain": {)" + std::string(timelines) + "}}}"),
            fragment);
    };
    ok &= refused(
        R"("wing": {"deform": [{"offset": 5, "vertices": [1, 2]}]})",
        "plain.wing.deform[0]: deform keys must stay within the vertices of their mesh");
    ok &= refused(R"("wing": {"deform": [{"offset": -1, "vertices": [1]}]})", "plain.wing.deform[0]");
    ok &= refused(R"("wing": {"deform": [{"time": 1}, {"time": 1}]})", "plain.wing.deform[1].time");
    ok &= refused(R"("fin": {"deform": [{}]})", "unknown attachment 'fin'");
    return ok;
}

/// Marrow has one deform track for a slot and an attachment name, Spine one for each skin.
bool verify_deform_keys_of_skins() {
    const auto skin = [](const char* name, const std::string& wing) {
        return std::string(name[0] == 'a' ? "" : ", ") + "{\"name\": \"" + name +
            "\", \"attachments\": {\"plain\": {\"wing\": " + wing + "}}}";
    };
    const auto keys = [](const char* name, const char* attachment = "wing") {
        return "\"" + std::string(name) + "\": {\"plain\": {\"" + attachment +
            R"(": {"deform": [{"vertices": [1, 2]}]}}})";
    };
    const std::string region = R"({"x": 1, "rotation": 90, "width": 8, "height": 4})";
    const std::string linked = R"({"type": "linkedmesh", "skin": "a", "parent": "wing"})";
    const std::string separate =
        R"({"type": "linkedmesh", "skin": "a", "parent": "wing", "timelines": false})";

    struct Expectation {
        const char* label;
        std::string skins;
        std::string timelines;
        /// The skins whose attachment moves.
        std::set<std::string> moving;
        std::size_t ambiguous;
    };
    bool ok = true;
    for (const Expectation& expectation : {
             Expectation{
                 "a mesh and a region",
                 skin("a", region) + skin("b", mesh_of(3)),
                 keys("b"),
                 {"b"},
                 0U},
             Expectation{
                 "a square mesh and a region",
                 skin("a", region) + skin("b", mesh_of(4)),
                 keys("b"),
                 {"b"},
                 0U},
             Expectation{
                 "meshes of different size",
                 skin("a", mesh_of(4)) + skin("b", mesh_of(3)),
                 keys("b"),
                 {"b"},
                 0U},
             Expectation{
                 "meshes of the same size",
                 skin("a", mesh_of(3)) + skin("b", mesh_of(3)),
                 keys("b"),
                 {},
                 1U},
             Expectation{
                 "meshes with keys of their own",
                 skin("a", mesh_of(4)) + skin("b", mesh_of(3)),
                 keys("a") + ", " + keys("b"),
                 {},
                 2U},
             Expectation{
                 "a linked mesh that shares the keys",
                 skin("a", mesh_of(3)) + skin("b", linked),
                 keys("a"),
                 {"a", "b"},
                 0U},
             Expectation{
                 "a linked mesh that does not share the keys",
                 skin("a", mesh_of(3)) + skin("b", separate),
                 keys("a"),
                 {},
                 1U}}) {
        const auto document = marrow::runtime::json::parse_document(
            slot_rig(expectation.skins, "\"attachments\": {" + expectation.timelines + "}"),
            "<skins>");
        if (!expect(static_cast<bool>(document), "the rig should be JSON")) {
            return false;
        }
        const auto result = marrow::runtime::import_spine_json_document(*document.document);
        const auto loaded = result
            ? marrow::runtime::load_skeleton_data(*result.document)
            : marrow::runtime::SkeletonDataResult{};
        if (!expect(
                static_cast<bool>(loaded), std::string(expectation.label) + " should import")) {
            ok = false;
            continue;
        }
        const auto ambiguous = std::count_if(
            result.report.diagnostics.begin(),
            result.report.diagnostics.end(),
            [](const auto& diagnostic) {
                return diagnostic.code == "deform_track_ambiguous_across_skins";
            });
        ok &= expect(
            static_cast<std::size_t>(ambiguous) == expectation.ambiguous &&
                result.report.diagnostics.size() == expectation.ambiguous,
            std::string(expectation.label) + " should leave out " +
                std::to_string(expectation.ambiguous) + " timelines");

        const auto& data = *loaded.skeleton_data;
        const std::size_t slot = data.find_slot_index("plain").value();
        marrow::runtime::Skeleton skeleton(loaded.skeleton_data);
        for (const std::string name : {"a", "b"}) {
            skeleton.set_skin(name);
            skeleton.set_to_setup_pose();
            skeleton.update_world_transforms();
            const auto still = skeleton.evaluate_current_mesh_attachment(slot);
            skeleton.apply_animation(*data.find_animation("move"), 0.0);
            const auto posed = skeleton.evaluate_current_mesh_attachment(slot);
            if (!expect(
                    still.has_value() && posed.has_value(),
                    "skin " + name + " should have a mesh")) {
                return false;
            }
            const bool moves = expectation.moving.count(name) != 0U;
            const double off_x =
                posed->vertices.front().x - still->vertices.front().x - (moves ? 1.0 : 0.0);
            const double off_y =
                posed->vertices.front().y - still->vertices.front().y - (moves ? 2.0 : 0.0);
            ok &= expect(
                std::hypot(off_x, off_y) <= 1e-6,
                std::string(expectation.label) + ": the attachment of skin " + name + " should " +
                    (moves ? "move" : "stay"));
        }
    }

    // A linked mesh with another name can have keys of its own; one that shares the keys of its
    // parent has none that Spine would show.
    marrow::runtime::SpineImportReport report;
    const auto document = import_text(
        slot_rig(
            skin("a", mesh_of(3)) + R"(, {"name": "b", "attachments": {"plain": {"fin": )" +
                separate + ", \"tail\": " + linked + "}}}",
            "\"attachments\": {" + keys("b", "fin").substr(0, keys("b", "fin").size() - 2U) +
                R"(, "tail": {"deform": [{"vertices": [3, 4]}]}}}})"),
        &report);
    ok &= document.has_value() &&
        expect_json(
              find_nested_member(document->root, {"animations", "move", "deform"}),
              R"({"plain":{"fin":[{"curve":"linear","time":0,"vertices":[1,2,0,0,0,0]}]}})",
              "a linked mesh should keep the keys that it does not share");
    ok &= expect(
        report.diagnostics.size() == 1U &&
            diagnostics_include_fragments(
                report,
                marrow::runtime::SpineImportDiagnosticSeverity::Unsupported,
                "attachment_timelines_skipped",
                {"deform (1)"}),
        "keys of a linked mesh that takes those of its parent should be reported");
    return ok;
}

std::shared_ptr<const marrow::runtime::SkeletonData> import_rig(
    const std::filesystem::path& path) {
    const auto import_result = marrow::runtime::import_spine_json_file(path);
    if (!import_result) {
        std::cerr << import_result.error->format() << '\n';
        return nullptr;
    }
    const auto load_result = marrow::runtime::load_skeleton_data(*import_result.document);
    if (!load_result) {
        std::cerr << load_result.error->format() << '\n';
        return nullptr;
    }
    return load_result.skeleton_data;
}

/// The farthest that the bones of a pose are from where Spine has them.
struct PoseError {
    double origin{0.0};
    double axes{0.0};
    std::string bone;

    /// `numbers` holds a, b, c, d, x, y of the bone from `first` on.
    void add(
        const std::string& name,
        const marrow::runtime::BoneWorldTransform& actual,
        const marrow::runtime::json::Value::Array& numbers,
        std::size_t first) {
        const auto number = [&](std::size_t index) {
            return numbers.at(first + index).as_number();
        };
        const double distance =
            std::hypot(actual.world_x - number(4U), actual.world_y - number(5U));
        if (bone.empty() || distance > origin) {
            origin = distance;
            bone = name;
        }
        axes = std::max(
            {axes,
             std::abs(actual.a - number(0U)),
             std::abs(actual.b - number(1U)),
             std::abs(actual.c - number(2U)),
             std::abs(actual.d - number(3U))});
    }
};

/// Poses the rig from its setup pose; a pose without an animation name is the setup pose.
std::vector<marrow::runtime::BoneWorldTransform> pose_rig(
    marrow::runtime::Skeleton* skeleton,
    const marrow::runtime::json::Value& pose) {
    const std::string& animation =
        marrow::runtime::json::find_member(pose, "animation")->as_string();
    skeleton->set_to_setup_pose();
    if (!animation.empty()) {
        skeleton->apply_animation(
            *skeleton->data()->find_animation(animation),
            marrow::runtime::json::find_member(pose, "time")->as_number());
    }
    skeleton->update_world_transforms();
    return skeleton->bone_world_transforms().materialize();
}

std::string pose_label(const marrow::runtime::json::Value& pose) {
    const std::string& animation =
        marrow::runtime::json::find_member(pose, "animation")->as_string();
    if (animation.empty()) {
        return "the setup pose";
    }
    std::ostringstream label;
    label << animation << " at " << marrow::runtime::json::find_member(pose, "time")->as_number();
    return label.str();
}

bool verify_rule_rig(const std::string& kind) {
    const std::string name = "spine_rules_" + kind;
    const auto data = import_rig("assets/fixtures/spine_rules/" + name + ".json");
    const auto expected = marrow::runtime::json::load_document(
        "assets/fixtures/spine_rules/spine_rules_expected.json");
    if (!expect(data != nullptr && expected, name + " should import")) {
        return false;
    }

    marrow::runtime::Skeleton skeleton(data);
    bool ok = true;
    for (const auto& pose :
         marrow::runtime::json::find_member(expected.document->root, name)->as_array()) {
        const auto world = pose_rig(&skeleton, pose);
        PoseError error;
        for (const auto& [bone, numbers] :
             marrow::runtime::json::find_member(pose, "bones")->as_object()) {
            error.add(
                bone, world[data->find_bone_index(bone).value()], numbers.as_array(), 0U);
        }
        ok &= expect(
            error.origin <= 0.02 && error.axes <= 0.002,
            name + ", " + pose_label(pose) + ": '" + error.bone + "' is " +
                std::to_string(error.origin) + " units off, the axes " +
                std::to_string(error.axes));
    }
    return ok;
}

/// The colors and the vertex offsets of the slots.
bool verify_rule_slots() {
    using marrow::runtime::json::find_member;
    const std::string name = "spine_rules_slots";
    const auto data = import_rig("assets/fixtures/spine_rules/" + name + ".json");
    const auto expected = marrow::runtime::json::load_document(
        "assets/fixtures/spine_rules/spine_rules_expected.json");
    if (!expect(data != nullptr && expected, name + " should import")) {
        return false;
    }

    bool ok = true;
    const auto expect_numbers = [&](const std::string& label,
                                    const std::vector<double>& actual,
                                    const marrow::runtime::json::Value& numbers) {
        bool same = actual.size() == numbers.as_array().size();
        for (std::size_t index = 0; same && index < actual.size(); ++index) {
            same = std::abs(actual[index] - numbers.as_array()[index].as_number()) <= 1e-5;
        }
        ok &= expect(
            same,
            label + " should be " + marrow::runtime::json::serialize_compact(numbers));
    };
    marrow::runtime::Skeleton skeleton(data);
    const auto& poses = *find_member(expected.document->root, name);
    for (const auto& pose : find_member(poses, "colors")->as_array()) {
        pose_rig(&skeleton, pose);
        for (const auto& [slot, colors] : find_member(pose, "slots")->as_object()) {
            const std::string label = slot + ", " + pose_label(pose);
            const auto& state = skeleton.slot_states()[data->find_slot_index(slot).value()];
            const auto& color = state.color;
            expect_numbers(
                "the color of " + label,
                {color.r, color.g, color.b, color.a},
                *find_member(colors, "color"));
            const auto* dark = find_member(colors, "dark");
            ok &= expect(
                state.dark_color.has_value() == (dark != nullptr),
                label + ": a dark color belongs to the slots that have one in the setup pose");
            if (dark != nullptr && state.dark_color.has_value()) {
                expect_numbers(
                    "the dark color of " + label,
                    {state.dark_color->r, state.dark_color->g, state.dark_color->b},
                    *dark);
            }
        }
    }
    for (const auto& pose : find_member(poses, "deform")->as_array()) {
        pose_rig(&skeleton, pose);
        for (const auto& [slot, offsets] : find_member(pose, "slots")->as_object()) {
            expect_numbers(
                "the vertex offsets of " + slot + ", " + pose_label(pose),
                skeleton.mesh_deform_states()[data->find_slot_index(slot).value()].vertex_offsets,
                offsets);
        }
    }
    return ok;
}

bool verify_example_poses() {
    struct Expectation {
        const char* name;
        std::size_t right;
    };
    const auto expected =
        marrow::runtime::json::load_document("assets/spine-examples/expected_poses.json");
    if (!expect(static_cast<bool>(expected), "the expected poses should load")) {
        return false;
    }

    bool ok = true;
    for (const Expectation& expectation : {
             Expectation{"goblins", 9U},
             Expectation{"owl", 49U},
             Expectation{"raptor", 41U},
             Expectation{"spineboy", 89U},
             Expectation{"tank", 17U}}) {
        const std::string name = expectation.name;
        const auto data = import_rig("assets/spine-examples/" + name + "/" + name + "-pro.json");
        if (!expect(data != nullptr, name + " should import")) {
            ok = false;
            continue;
        }
        const auto& example = *marrow::runtime::json::find_member(expected.document->root, name);
        const auto& bones = marrow::runtime::json::find_member(example, "bones")->as_array();
        std::set<std::string> skipped;
        for (const auto& bone :
             marrow::runtime::json::find_member(example, "skipped")->as_array()) {
            skipped.insert(bone.as_string());
        }
        const auto& poses = marrow::runtime::json::find_member(example, "poses")->as_array();

        marrow::runtime::Skeleton skeleton(data);
        std::size_t right = 0U;
        PoseError farthest;
        std::string farthest_pose;
        for (const auto& pose : poses) {
            const auto world = pose_rig(&skeleton, pose);
            const auto& numbers = marrow::runtime::json::find_member(pose, "world")->as_array();
            PoseError error;
            for (std::size_t index = 0; index < bones.size(); ++index) {
                const std::string& bone = bones[index].as_string();
                if (skipped.count(bone) == 0U) {
                    error.add(
                        bone, world[data->find_bone_index(bone).value()], numbers, index * 6U);
                }
            }
            right += error.origin <= 0.5 && error.axes <= 0.02 ? 1U : 0U;
            if (farthest.bone.empty() || error.origin > farthest.origin) {
                farthest = error;
                farthest_pose = pose_label(pose);
            }
        }
        std::cout << name << ": " << right << " of " << poses.size()
                  << " poses right; farthest bone '" << farthest.bone << "', " << farthest.origin
                  << " units, in " << farthest_pose << '\n';
        ok &= expect(
            right >= expectation.right,
            name + " should have " + std::to_string(expectation.right) + " poses right");
    }
    return ok;
}

} // namespace

int main(int argc, char** argv) {
    const std::filesystem::path spine_path = resolve_json_fixture_path(argc, argv);
    const std::filesystem::path atlas_path = resolve_atlas_fixture_path(argc, argv);

    const auto import_result = marrow::runtime::import_spine_json_file(spine_path);
    if (!import_result) {
        std::cerr << import_result.error->format() << '\n';
        return 1;
    }

    marrow::runtime::json::Document imported_document = *import_result.document;
    const std::filesystem::path output_path =
        std::filesystem::temp_directory_path() / "marrow_spine_import_sample.mskl";
    imported_document.source_path = output_path;
    if (!write_document(imported_document, output_path)) {
        return 1;
    }

    const auto load_result = marrow::runtime::load_skeleton_data(output_path);
    if (!load_result) {
        std::cerr << load_result.error->format() << '\n';
        return 1;
    }

    const auto& data = *load_result.skeleton_data;
    bool ok = true;

    ok &= expect(
        import_result.report.status == marrow::runtime::SpineImportStatus::Accepted,
        "sample Spine import report should be accepted");
    ok &= expect(
        import_result.report.spine_version == "4.2.19",
        "sample Spine import report should include skeleton.spine");
    ok &= expect(
        import_result.report.diagnostics.empty(),
        "sample Spine import report should not contain diagnostics");

    ok &= expect(data.skins().size() == 1, "expected one imported skin");
    ok &= expect(data.animations().size() == 1, "expected one imported animation");
    ok &= expect(data.ik_constraints().size() == 1, "expected one imported IK constraint");
    ok &= expect(data.path_constraints().size() == 1, "expected one imported path constraint");
    ok &= expect(
        data.transform_constraints().size() == 1,
        "expected one imported transform constraint");

    const auto hip_index = data.find_bone_index("hip");
    const auto chest_index = data.find_bone_index("chest");
    const auto scaler_index = data.find_bone_index("scaler");
    const auto transform_source_index = data.find_bone_index("transform_source");
    const auto body_slot_index = data.find_slot_index("body_slot");
    const auto mesh_slot_index = data.find_slot_index("mesh_slot");
    const auto path_slot_index = data.find_slot_index("path_slot");
    ok &= expect(hip_index.has_value(), "expected hip bone");
    ok &= expect(chest_index.has_value(), "expected chest bone");
    ok &= expect(scaler_index.has_value(), "expected scaler bone");
    ok &= expect(transform_source_index.has_value(), "expected transform_source bone");
    ok &= expect(body_slot_index.has_value(), "expected body_slot");
    ok &= expect(mesh_slot_index.has_value(), "expected mesh_slot");
    ok &= expect(path_slot_index.has_value(), "expected path_slot");
    if (!ok) {
        return 1;
    }

    marrow::runtime::Skeleton skeleton(load_result.skeleton_data);
    skeleton.update_world_transforms();

    const auto& world_transforms = skeleton.bone_world_transforms();
    ok &= expect_near(world_transforms[*hip_index].world_x, 10.0, 1e-6, "hip world x");
    ok &= expect_near(world_transforms[*hip_index].world_y, 20.0, 1e-6, "hip world y");
    ok &= expect_near(world_transforms[*chest_index].world_x, 50.0, 1e-6, "chest world x");
    ok &= expect_near(world_transforms[*chest_index].world_y, 25.0, 1e-6, "chest world y");
    ok &= expect_near(world_transforms[*scaler_index].world_x, 30.0, 1e-6, "scaler world x");
    ok &= expect_near(world_transforms[*scaler_index].world_y, 15.0, 1e-6, "scaler world y");

    const auto* hero_region = data.find_attachment("default", *body_slot_index, "hero_region");
    const auto* weighted_mesh =
        data.find_attachment("default", *mesh_slot_index, "weighted_mesh");
    const auto* plain_mesh = data.find_attachment("default", *mesh_slot_index, "plain_mesh");
    ok &= expect(hero_region != nullptr, "expected imported region attachment");
    ok &= expect(weighted_mesh != nullptr, "expected imported weighted mesh attachment");
    ok &= expect(plain_mesh != nullptr, "expected imported unweighted mesh attachment");
    if (!ok) {
        return 1;
    }

    ok &= expect(
        hero_region->kind == marrow::runtime::AttachmentKind::Mesh,
        "region attachments should import as mesh geometry");
    ok &= expect(hero_region->region_name == "hero_body", "region path should be preserved");
    ok &= expect(
        hero_region->mesh_geometry != nullptr &&
            hero_region->mesh_geometry->vertices.size() == 8 &&
            hero_region->mesh_geometry->weights.size() == 4,
        "region mesh should contain four weighted quad vertices");
    ok &= expect(
        weighted_mesh->mesh_geometry != nullptr &&
            weighted_mesh->mesh_geometry->weights.size() == 4 &&
            weighted_mesh->mesh_geometry->weights.front().influences.size() == 2,
        "weighted mesh should decode two influences per vertex");
    ok &= expect(
        plain_mesh->mesh_geometry != nullptr &&
            plain_mesh->mesh_geometry->weights.size() == 4 &&
            plain_mesh->mesh_geometry->weights.front().influences.size() == 1,
        "unweighted mesh should import as one rigid influence per vertex");

    const auto& ik = data.ik_constraints().front();
    ok &= expect(ik.bone_indices.size() == 2, "IK constraint should target two bones");
    ok &= expect_near(ik.mix, 0.75, 1e-6, "IK mix");
    ok &= expect_near(ik.softness, 2.0, 1e-6, "IK softness");
    ok &= expect(!ik.bend_positive, "IK bendPositive should import");

    const auto& path = data.path_constraints().front();
    ok &= expect(path.slot_index == *path_slot_index, "path constraint target slot");
    ok &= expect(path.bone_indices.size() == 2, "path constraint should target two bones");
    ok &= expect_near(path.position, 0.25, 1e-6, "fixed path position should normalize");
    ok &= expect_near(path.spacing, 0.35, 1e-6, "path spacing");
    ok &= expect(
        path.spacing_mode == marrow::runtime::PathConstraintSpacingMode::Percent,
        "path spacing mode should import");
    ok &= expect_near(path.rotate_mix, 1.0, 1e-6, "path rotate mix");
    ok &= expect_near(path.translate_mix, 0.5, 1e-6, "path translate mix");

    const auto& transform = data.transform_constraints().front();
    ok &= expect(
        transform.source_bone_index == *transform_source_index,
        "transform constraint source bone");
    ok &= expect(
        transform.target_bone_indices.size() == 1,
        "transform constraint target bones");
    ok &= expect_near(transform.rotate_mix, 0.6, 1e-6, "transform rotate mix");
    ok &= expect_near(transform.translate_mix, 0.7, 1e-6, "transform translate mix");
    ok &= expect_near(transform.scale_mix, 0.8, 1e-6, "transform scale mix");
    ok &= expect_near(transform.shear_mix, 0.9, 1e-6, "transform shear mix");
    ok &= expect_near(transform.offsets.rotation, 10.0, 1e-6, "transform offset rotation");
    ok &= expect_near(transform.offsets.x, -5.0, 1e-6, "transform offset x");
    ok &= expect_near(transform.offsets.y, 6.0, 1e-6, "transform offset y");
    ok &= expect_near(transform.offsets.scale_x, 0.2, 1e-6, "transform offset scaleX");
    ok &= expect_near(transform.offsets.scale_y, -0.1, 1e-6, "transform offset scaleY");
    ok &= expect_near(transform.offsets.shear_y, 3.0, 1e-6, "transform offset shearY");

    const auto* animation = data.find_animation("idle");
    ok &= expect(animation != nullptr, "expected idle animation");
    if (!ok) {
        return 1;
    }

    const auto rotation = animation->sample_bone_rotation(*scaler_index, 0.5);
    const auto translation = animation->sample_bone_translation(*scaler_index, 0.5);
    const auto scale = animation->sample_bone_scale(*scaler_index, 0.5);
    const auto color = animation->sample_slot_color(*body_slot_index, 0.5);
    const auto attachment_keyframe = animation->sample_slot_attachment(*mesh_slot_index, 1.0);
    ok &= expect(rotation.has_value(), "expected scaler rotate timeline");
    ok &= expect(translation.has_value(), "expected scaler translate timeline");
    ok &= expect(scale.has_value(), "expected scaler scale timeline");
    ok &= expect(color.has_value(), "expected body slot color timeline");
    ok &= expect(attachment_keyframe != nullptr, "expected mesh slot attachment timeline");
    if (!ok) {
        return 1;
    }

    ok &= expect_near(*rotation, 20.0, 1e-6, "rotate timeline should add setup rotation");
    ok &= expect_near(translation->x, 35.0, 1e-6, "translate timeline should add setup x");
    ok &= expect_near(translation->y, 13.0, 1e-6, "translate timeline should add setup y");
    ok &= expect_near(scale->x, 1.32, 1e-6, "scale timeline should multiply setup scaleX");
    ok &= expect_near(scale->y, 0.72, 1e-6, "scale timeline should multiply setup scaleY");
    ok &= expect_near(color->r, 1.0, 1e-6, "color timeline red");
    ok &= expect_near(color->g, 0.0, 1e-6, "color timeline green");
    ok &= expect_near(color->b, 0.0, 1e-6, "color timeline blue");
    ok &= expect_near(color->a, 1.0, 1e-6, "color timeline alpha");
    ok &= expect(
        attachment_keyframe->attachment_name.has_value() &&
            *attachment_keyframe->attachment_name == "plain_mesh",
        "attachment timeline should preserve attachment names");

    skeleton.apply_animation(*animation, 1.0);
    const auto* current_attachment = skeleton.current_attachment(*mesh_slot_index);
    ok &= expect(current_attachment != nullptr, "runtime should resolve imported attachment");
    ok &= expect(
        current_attachment != nullptr && current_attachment->name == "plain_mesh",
        "runtime should switch to the imported attachment");
    ok &= expect_near(
        skeleton.bone_poses()[*scaler_index].local_pose.rotation,
        20.0,
        1e-6,
        "runtime should apply imported rotate timeline");
    ok &= expect_near(
        skeleton.bone_poses()[*scaler_index].local_pose.x,
        35.0,
        1e-6,
        "runtime should apply imported translate x");
    ok &= expect_near(
        skeleton.bone_poses()[*scaler_index].local_pose.scale_x,
        1.32,
        1e-6,
        "runtime should apply imported scale x");
    const auto spine_document = marrow::runtime::json::load_document(spine_path);
    ok &= verify_region_uvs(imported_document);
    ok &= verify_transform_mixes();
    ok &= verify_bone_members();
    ok &= verify_constraint_order(*spine_document.document);
    ok &= verify_curve_regression_fixture();
    ok &= verify_curve_times();
    ok &= verify_cut_curves();
    ok &= verify_setup_pose_before_first_key();
    ok &= verify_skipped_timeline_reports();
    ok &= verify_atlas_rotation();
    ok &= verify_unsupported_field_report();
    ok &= verify_goblins_curve_import();
    ok &= verify_owl_zero_weight_mesh_import();
    ok &= verify_best_n_pruning_real_assets();
    ok &= verify_tank_weighted_clipping_import();
    ok &= verify_real_asset_constraint_timeline_warnings();
    ok &= verify_constraint_keys();
    ok &= verify_color_keys();
    ok &= verify_deform_keys();
    ok &= verify_deform_keys_of_skins();
    ok &= verify_rule_rig("ik");
    ok &= verify_rule_rig("transform");
    ok &= verify_rule_rig("curves");
    ok &= verify_rule_slots();
    ok &= verify_example_poses();
    if (!ok) {
        return 1;
    }

    const auto atlas_import_result = marrow::runtime::import_spine_atlas_file(atlas_path);
    if (!atlas_import_result) {
        std::cerr << atlas_import_result.error->format() << '\n';
        return 1;
    }

    ok &= expect(
        atlas_import_result.documents.size() == 2,
        "expected two imported atlas pages");
    if (!ok) {
        return 1;
    }

    const std::filesystem::path atlas_output_base =
        std::filesystem::temp_directory_path() / "marrow_spine_import_sample.matl";
    std::vector<std::filesystem::path> generated_atlas_paths;
    generated_atlas_paths.reserve(atlas_import_result.documents.size());
    for (std::size_t page_index = 0; page_index < atlas_import_result.documents.size();
         ++page_index) {
        const std::filesystem::path generated_path = atlas_output_path_for_page(
            atlas_output_base,
            atlas_import_result.documents[page_index],
            atlas_import_result.documents.size(),
            page_index);
        if (!write_document(atlas_import_result.documents[page_index], generated_path)) {
            return 1;
        }
        generated_atlas_paths.push_back(generated_path);
    }

    const std::vector<std::filesystem::path> expected_atlas_paths{
        "assets/fixtures/spine_import_sample_hero_page.matl",
        "assets/fixtures/spine_import_sample_fx_page.matl",
    };
    std::vector<std::shared_ptr<const marrow::runtime::AtlasData>> generated_atlas_pages;
    generated_atlas_pages.reserve(generated_atlas_paths.size());
    for (const auto& generated_path : generated_atlas_paths) {
        std::shared_ptr<const marrow::runtime::AtlasData> atlas_page;
        if (!load_atlas_model(generated_path, &atlas_page)) {
            return 1;
        }
        generated_atlas_pages.push_back(std::move(atlas_page));
    }

    for (std::size_t page_index = 0; page_index < expected_atlas_paths.size(); ++page_index) {
        std::shared_ptr<const marrow::runtime::AtlasData> expected_atlas_page;
        if (!load_atlas_model(expected_atlas_paths[page_index], &expected_atlas_page)) {
            return 1;
        }
        ok &= compare_atlas_models(
            *generated_atlas_pages[page_index],
            *expected_atlas_page,
            "atlas page " + std::to_string(page_index));
    }

    const auto* hero_body_region =
        find_region_across_pages(generated_atlas_pages, hero_region->region_name);
    const auto* weighted_region =
        find_region_across_pages(generated_atlas_pages, weighted_mesh->region_name);
    const auto* plain_region =
        find_region_across_pages(generated_atlas_pages, plain_mesh->region_name);
    ok &= expect(hero_body_region != nullptr, "expected hero_body atlas region lookup");
    ok &= expect(weighted_region != nullptr, "expected weighted_region atlas region lookup");
    ok &= expect(plain_region != nullptr, "expected plain_region atlas region lookup");
    if (!ok) {
        return 1;
    }

    ok &= expect_near(hero_body_region->origin_x, 20.0, 1e-6, "hero_body origin_x");
    ok &= expect_near(hero_body_region->origin_y, 12.0, 1e-6, "hero_body origin_y");
    ok &= expect_near(weighted_region->rotate_degrees, 90.0, 1e-6, "weighted_region rotate");
    ok &= expect_near(plain_region->origin_x, 8.0, 1e-6, "plain_region origin_x");
    ok &= expect_near(plain_region->origin_y, 6.0, 1e-6, "plain_region origin_y");
    if (!ok) {
        return 1;
    }

    std::cout << "Spine import smoke passed for " << spine_path.string() << '\n'
              << "Converted atlas pages: " << generated_atlas_paths[0].filename().string()
              << ", " << generated_atlas_paths[1].filename().string() << '\n'
              << "Resolved regions: " << hero_region->region_name << ", "
              << weighted_mesh->region_name << ", " << plain_mesh->region_name << '\n';
    return 0;
}
