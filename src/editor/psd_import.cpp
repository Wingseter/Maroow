#include "marrow/editor/psd_import.hpp"

#include "atlas_packer.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string_view>
#include <utility>
#include <vector>

#include "marrow/runtime/json.hpp"
#include "marrow/runtime/skeleton.hpp"

namespace marrow::editor {
namespace {

using marrow::runtime::json::Document;
using marrow::runtime::json::SourceLocation;
using marrow::runtime::json::Value;

constexpr SourceLocation kGeneratedLocation{};
constexpr std::uint16_t kPsdVersion = 1U;
constexpr std::uint16_t kPsdRgbColorMode = 3U;
constexpr std::uint16_t kPsdDepth8 = 8U;
constexpr std::int16_t kPsdChannelRed = 0;
constexpr std::int16_t kPsdChannelGreen = 1;
constexpr std::int16_t kPsdChannelBlue = 2;
constexpr std::int16_t kPsdChannelAlpha = -1;
constexpr std::int16_t kPsdChannelMask = -2;
constexpr std::int16_t kPsdChannelRealUserMask = -3;
// Bit 0, "position relative to layer" in Adobe's specification, only says that the mask is not
// linked to its layer. Its rectangle is in canvas coordinates either way.
constexpr std::uint8_t kPsdMaskDisabled = 0x02U;
constexpr std::uint8_t kPsdMaskInverted = 0x04U;
constexpr std::uint8_t kPsdMaskFromOtherData = 0x08U;
constexpr std::uint8_t kPsdMaskHasParameters = 0x10U;
constexpr std::uint8_t kPsdVectorMaskInverted = 0x01U;
constexpr std::uint8_t kPsdVectorMaskDisabled = 0x04U;
// 56 times the 300,000 pixels of the large document format. Keeps every sum of two
// coordinates inside an int.
constexpr int kPsdMaxCoordinate = 1 << 24;
constexpr std::uint32_t kPsdSectionTypeOpenFolder = 1U;
constexpr std::uint32_t kPsdSectionTypeClosedFolder = 2U;
constexpr std::uint32_t kPsdSectionTypeBounding = 3U;

enum class LayerSectionType {
    Regular,
    GroupStart,
    GroupEnd,
};

struct Cursor {
    const std::vector<std::uint8_t>* bytes{nullptr};
    std::size_t offset{0};
};

struct LayerChannelDescriptor {
    std::int16_t id{0};
    std::uint32_t data_length{0};
};

/// One mask of a layer record: a rectangle of values and one value for all the rest. As it is
/// here, empty and white, it hides nothing.
struct Mask {
    int top{0};
    int left{0};
    int bottom{0};
    int right{0};
    std::uint8_t default_color{255U};
    bool inverted{false};
    /// Such a mask is left empty and white, whatever its channel holds.
    bool switched_off{false};
    /// One value for each pixel of the rectangle, row by row.
    std::vector<std::uint8_t> values;
};

/// The mask block of a layer record.
struct MaskBlock {
    /// Channel -2: the user mask, or, if `rendered`, the vector mask as Photoshop drew it,
    /// multiplied by the user mask when there is one.
    Mask mask;
    /// Channel -3: the user mask alone, when channel -2 holds both.
    Mask real_user;
    bool rendered{false};
    std::uint8_t user_density{255U};
    double user_feather{0.0};
    std::uint8_t vector_density{255U};
    double vector_feather{0.0};
};

/// What the import applies to a layer, or to every layer below a group.
struct AppliedMask {
    Mask mask;
    std::uint8_t density{255U};
    /// Why the import cannot show what Photoshop shows. Empty when it can.
    std::string refusal;
};

struct LayerRecord {
    std::string name;
    int top{0};
    int left{0};
    int bottom{0};
    int right{0};
    bool visible{true};
    /// A fill or shape layer: its pixels are drawn from a colour, a gradient or a pattern.
    bool fill_layer{false};
    /// The record has the path of a vector mask that is switched on and hides something.
    bool has_vector_path{false};
    MaskBlock mask_block;
    AppliedMask applied_mask;
    LayerSectionType section_type{LayerSectionType::Regular};
    std::vector<LayerChannelDescriptor> channels;
    std::vector<std::uint8_t> rgba8;
    std::size_t stack_order{0};
};

struct GroupRecord {
    std::string original_name;
    std::optional<std::size_t> parent_group_index;
    std::vector<std::string> path;
    int left{0};
    int top{0};
    int right{0};
    int bottom{0};
    bool has_bounds{false};
    std::string bone_name;
};

struct ParsedLayer {
    std::string original_name;
    std::optional<std::size_t> parent_group_index;
    std::vector<std::string> group_path;
    int left{0};
    int top{0};
    int width{0};
    int height{0};
    std::vector<std::uint8_t> rgba8;
    std::size_t stack_order{0};
    std::string slot_name;
    std::string attachment_name;
    std::filesystem::path extracted_image_path;
};

struct ParsedPsdDocument {
    int width{0};
    int height{0};
    std::vector<GroupRecord> groups;
    std::vector<ParsedLayer> layers;
};

Value make_number_value(double value) {
    return Value(value, kGeneratedLocation);
}

Value make_string_value(std::string value) {
    return Value(std::move(value), kGeneratedLocation);
}

Value make_array_value(Value::Array values = {}) {
    return Value(std::move(values), kGeneratedLocation);
}

Value make_object_value(Value::Object values = {}) {
    return Value(std::move(values), kGeneratedLocation);
}

std::optional<std::string> read_bytes(
    Cursor* cursor,
    std::size_t length,
    const std::uint8_t** bytes_out) {
    if (cursor == nullptr || cursor->bytes == nullptr) {
        return "PSD reader cursor was not initialized.";
    }
    if (cursor->offset > cursor->bytes->size() || length > cursor->bytes->size() - cursor->offset) {
        return "PSD file ended unexpectedly.";
    }

    *bytes_out = cursor->bytes->data() + static_cast<std::ptrdiff_t>(cursor->offset);
    cursor->offset += length;
    return std::nullopt;
}

std::optional<std::string> skip_bytes(Cursor* cursor, std::size_t length) {
    const std::uint8_t* ignored = nullptr;
    return read_bytes(cursor, length, &ignored);
}

std::optional<std::string> read_u16(Cursor* cursor, std::uint16_t* value_out) {
    const std::uint8_t* bytes = nullptr;
    if (const auto error = read_bytes(cursor, 2U, &bytes)) {
        return error;
    }
    *value_out = static_cast<std::uint16_t>(
        (static_cast<std::uint16_t>(bytes[0]) << 8U) |
        static_cast<std::uint16_t>(bytes[1]));
    return std::nullopt;
}

std::optional<std::string> read_i16(Cursor* cursor, std::int16_t* value_out) {
    std::uint16_t bits = 0U;
    if (const auto error = read_u16(cursor, &bits)) {
        return error;
    }
    *value_out = static_cast<std::int16_t>(bits);
    return std::nullopt;
}

std::optional<std::string> read_u32(Cursor* cursor, std::uint32_t* value_out) {
    const std::uint8_t* bytes = nullptr;
    if (const auto error = read_bytes(cursor, 4U, &bytes)) {
        return error;
    }
    *value_out =
        (static_cast<std::uint32_t>(bytes[0]) << 24U) |
        (static_cast<std::uint32_t>(bytes[1]) << 16U) |
        (static_cast<std::uint32_t>(bytes[2]) << 8U) |
        static_cast<std::uint32_t>(bytes[3]);
    return std::nullopt;
}

std::optional<std::string> read_i32(Cursor* cursor, std::int32_t* value_out) {
    std::uint32_t bits = 0U;
    if (const auto error = read_u32(cursor, &bits)) {
        return error;
    }
    *value_out = static_cast<std::int32_t>(bits);
    return std::nullopt;
}

std::optional<std::string> read_u8(Cursor* cursor, std::uint8_t* value_out) {
    const std::uint8_t* bytes = nullptr;
    if (const auto error = read_bytes(cursor, 1U, &bytes)) {
        return error;
    }
    *value_out = bytes[0];
    return std::nullopt;
}

std::optional<std::string> read_f64(Cursor* cursor, double* value_out) {
    const std::uint8_t* bytes = nullptr;
    if (const auto error = read_bytes(cursor, 8U, &bytes)) {
        return error;
    }
    std::uint64_t bits = 0U;
    for (std::size_t index = 0; index < 8U; ++index) {
        bits = (bits << 8U) | bytes[index];
    }
    std::memcpy(value_out, &bits, sizeof(bits));
    return std::nullopt;
}

std::optional<std::string> read_signature(Cursor* cursor, std::string* value_out) {
    const std::uint8_t* bytes = nullptr;
    if (const auto error = read_bytes(cursor, 4U, &bytes)) {
        return error;
    }
    value_out->assign(reinterpret_cast<const char*>(bytes), 4U);
    return std::nullopt;
}

std::string trim_trailing_nuls(std::string value) {
    while (!value.empty() && value.back() == '\0') {
        value.pop_back();
    }
    return value;
}

std::optional<std::string> read_pascal_string(Cursor* cursor, std::string* value_out) {
    const std::uint8_t* length_byte = nullptr;
    if (const auto error = read_bytes(cursor, 1U, &length_byte)) {
        return error;
    }

    const std::size_t length = length_byte[0];
    const std::uint8_t* string_bytes = nullptr;
    if (const auto error = read_bytes(cursor, length, &string_bytes)) {
        return error;
    }

    value_out->assign(reinterpret_cast<const char*>(string_bytes), length);
    const std::size_t padded_length = ((1U + length + 3U) / 4U) * 4U;
    const std::size_t padding = padded_length - (1U + length);
    return skip_bytes(cursor, padding);
}

std::optional<std::string> decode_packbits_row(
    const std::uint8_t* encoded,
    std::size_t encoded_length,
    std::size_t expected_length,
    std::vector<std::uint8_t>* row_out) {
    row_out->clear();
    row_out->reserve(expected_length);

    std::size_t offset = 0U;
    while (offset < encoded_length && row_out->size() < expected_length) {
        const std::int8_t header = static_cast<std::int8_t>(encoded[offset++]);
        if (header >= 0) {
            const std::size_t literal_length = static_cast<std::size_t>(header) + 1U;
            if (literal_length > encoded_length - offset) {
                return "PSD RLE literal run exceeded the encoded row.";
            }
            row_out->insert(
                row_out->end(),
                encoded + static_cast<std::ptrdiff_t>(offset),
                encoded + static_cast<std::ptrdiff_t>(offset + literal_length));
            offset += literal_length;
            continue;
        }

        if (header == -128) {
            continue;
        }

        if (offset >= encoded_length) {
            return "PSD RLE repeat run was missing its source byte.";
        }
        const std::size_t repeat_count = static_cast<std::size_t>(1 - static_cast<int>(header));
        row_out->insert(row_out->end(), repeat_count, encoded[offset]);
        ++offset;
    }

    if (row_out->size() != expected_length) {
        return "PSD RLE row did not expand to the expected width.";
    }
    return std::nullopt;
}

/// Reads one channel of `width` x `height` values. `data_length` is what the record declares
/// for it, compression word included. A size that this much data, or the rest of the file,
/// cannot hold is refused before memory is reserved for it.
std::optional<std::string> decode_channel(
    Cursor* cursor,
    int width,
    int height,
    std::uint32_t data_length,
    std::vector<std::uint8_t>* bytes_out) {
    std::uint16_t compression = 0U;
    if (const auto error = read_u16(cursor, &compression)) {
        return error;
    }
    if (compression > 1U) {
        return "PSD channel compression must be raw or PackBits RLE.";
    }

    const std::uint64_t columns = static_cast<std::uint64_t>(width);
    const std::uint64_t rows = static_cast<std::uint64_t>(height);
    const std::uint64_t pixel_count = columns * rows;
    // PackBits takes two bytes for the length of a row and two for every 128 equal values.
    const std::uint64_t least_data =
        compression == 0U ? pixel_count : rows * (2U + 2U * ((columns + 127U) / 128U));
    if (least_data + 2U > data_length || least_data > cursor->bytes->size() - cursor->offset) {
        return "the channel data is too short for its " + std::to_string(width) + " x " +
            std::to_string(height) + " pixels.";
    }
    bytes_out->assign(static_cast<std::size_t>(pixel_count), 0U);

    if (compression == 0U) {
        if (pixel_count == 0U) {
            return std::nullopt;
        }
        const std::uint8_t* channel_bytes = nullptr;
        if (const auto error =
                read_bytes(cursor, static_cast<std::size_t>(pixel_count), &channel_bytes)) {
            return error;
        }
        std::copy(
            channel_bytes,
            channel_bytes + static_cast<std::ptrdiff_t>(pixel_count),
            bytes_out->begin());
        return std::nullopt;
    }

    std::vector<std::uint16_t> row_lengths(static_cast<std::size_t>(height), 0U);
    for (int row = 0; row < height; ++row) {
        if (const auto error = read_u16(cursor, &row_lengths[static_cast<std::size_t>(row)])) {
            return error;
        }
    }

    std::vector<std::uint8_t> row;
    for (int row_index = 0; row_index < height; ++row_index) {
        const std::size_t encoded_length = row_lengths[static_cast<std::size_t>(row_index)];
        const std::uint8_t* encoded = nullptr;
        if (const auto error = read_bytes(cursor, encoded_length, &encoded)) {
            return error;
        }
        if (const auto error = decode_packbits_row(
                encoded,
                encoded_length,
                static_cast<std::size_t>(width),
                &row)) {
            return error;
        }
        std::copy(
            row.begin(),
            row.end(),
            bytes_out->begin() +
                static_cast<std::ptrdiff_t>(
                    static_cast<std::size_t>(row_index) * static_cast<std::size_t>(width)));
    }
    return std::nullopt;
}

bool is_fully_transparent(const std::vector<std::uint8_t>& rgba8) {
    for (std::size_t index = 3U; index < rgba8.size(); index += 4U) {
        if (rgba8[index] != 0U) {
            return false;
        }
    }
    return true;
}

bool coordinates_in_range(int top, int left, int bottom, int right) {
    for (const int value : {top, left, bottom, right}) {
        if (value < -kPsdMaxCoordinate || value > kPsdMaxCoordinate) {
            return false;
        }
    }
    return true;
}

/// Names a record in a message.
std::string describe(const LayerRecord& layer) {
    return std::string("PSD ") +
        (layer.section_type == LayerSectionType::Regular ? "layer" : "group") + " '" +
        layer.name + "'";
}

bool is_empty(const Mask& mask) {
    return mask.bottom <= mask.top || mask.right <= mask.left;
}

bool can_hide(const Mask& mask) {
    return !is_empty(mask) || mask.default_color != 255U;
}

/// The value of a mask at a pixel of the canvas.
std::uint8_t mask_value(const Mask& mask, int x, int y) {
    if (x < mask.left || x >= mask.right || y < mask.top || y >= mask.bottom) {
        return mask.default_color;
    }
    const std::size_t width = static_cast<std::size_t>(mask.right - mask.left);
    return mask.values[(static_cast<std::size_t>(y - mask.top) * width) +
                       static_cast<std::size_t>(x - mask.left)];
}

std::optional<std::string> read_rectangle(
    Cursor* cursor,
    int* top,
    int* left,
    int* bottom,
    int* right) {
    for (int* side : {top, left, bottom, right}) {
        std::int32_t value = 0;
        if (const auto error = read_i32(cursor, &value)) {
            return error;
        }
        *side = value;
    }
    return std::nullopt;
}

/// Reads the mask block of a layer record, its length included. Files hold it as: rectangle,
/// default colour, flags; then, only when the record lists channel -3, the flags, default
/// colour and rectangle of the "real" user mask; then, only when the flags say so, one byte
/// that tells which of user density, user feather, vector density and vector feather follow;
/// then padding. (Adobe's specification lists the parameters before the real mask.)
std::optional<std::string> read_mask_block(
    Cursor* cursor,
    bool has_real_channel,
    MaskBlock* block_out) {
    std::uint32_t length = 0U;
    if (const auto error = read_u32(cursor, &length)) {
        return error;
    }
    if (length == 0U) {
        return std::nullopt;
    }
    const std::size_t block_end = cursor->offset + static_cast<std::size_t>(length);
    if (length < 20U || block_end > cursor->bytes->size()) {
        return "PSD layer mask data had an unexpected size.";
    }

    Mask& mask = block_out->mask;
    std::uint8_t flags = 0U;
    if (const auto error =
            read_rectangle(cursor, &mask.top, &mask.left, &mask.bottom, &mask.right)) {
        return error;
    }
    if (const auto error = read_u8(cursor, &mask.default_color)) {
        return error;
    }
    if (const auto error = read_u8(cursor, &flags)) {
        return error;
    }
    Mask& real = block_out->real_user;
    std::uint8_t real_flags = 0U;
    if (has_real_channel && length >= 36U) {
        if (const auto error = read_u8(cursor, &real_flags)) {
            return error;
        }
        if (const auto error = read_u8(cursor, &real.default_color)) {
            return error;
        }
        if (const auto error =
                read_rectangle(cursor, &real.top, &real.left, &real.bottom, &real.right)) {
            return error;
        }
    }
    if ((flags & kPsdMaskHasParameters) != 0U && cursor->offset < block_end) {
        std::uint8_t present = 0U;
        if (const auto error = read_u8(cursor, &present)) {
            return error;
        }
        if ((present & 0x01U) != 0U) {
            if (const auto error = read_u8(cursor, &block_out->user_density)) {
                return error;
            }
        }
        if ((present & 0x02U) != 0U) {
            if (const auto error = read_f64(cursor, &block_out->user_feather)) {
                return error;
            }
        }
        if ((present & 0x04U) != 0U) {
            if (const auto error = read_u8(cursor, &block_out->vector_density)) {
                return error;
            }
        }
        if ((present & 0x08U) != 0U) {
            if (const auto error = read_f64(cursor, &block_out->vector_feather)) {
                return error;
            }
        }
    }
    if (cursor->offset > block_end) {
        return "PSD layer mask data overran its block.";
    }
    cursor->offset = block_end;

    block_out->rendered = (flags & kPsdMaskFromOtherData) != 0U;
    mask.inverted = (flags & kPsdMaskInverted) != 0U;
    real.inverted = (real_flags & kPsdMaskInverted) != 0U;
    if ((flags & kPsdMaskDisabled) != 0U) {
        mask = Mask{};
        mask.switched_off = true;
    }
    if ((real_flags & kPsdMaskDisabled) != 0U) {
        real = Mask{};
        real.switched_off = true;
    }
    return std::nullopt;
}

/// Whether the block of a vector mask hides anything: a version, flags, and records of 26
/// bytes that hold its path. It does not when it is switched off, nor when the path has no
/// subpath (selectors 0 to 5) and says that the mask starts out filled (selector 8).
bool vector_mask_hides(const std::uint8_t* block, std::size_t length) {
    const std::uint8_t flags = block[7];
    bool has_subpath = false;
    bool filled = false;
    for (std::size_t offset = 8U; offset + 26U <= length; offset += 26U) {
        const std::uint8_t selector = block[offset + 1U];
        if (selector <= 5U) {
            has_subpath = true;
        } else if (selector == 8U) {
            filled = block[offset + 3U] != 0U;
        }
    }
    const bool inverted = (flags & kPsdVectorMaskInverted) != 0U;
    return (flags & kPsdVectorMaskDisabled) == 0U && (has_subpath || filled == inverted);
}

/// The mask that a channel of a record holds, if the import reads it. Channel -3 only counts
/// beside the pixels of a fill layer: for the others, channel -2 holds the same mask.
Mask* mask_of_channel(LayerRecord* layer, std::int16_t channel_id) {
    Mask* mask = nullptr;
    if (channel_id == kPsdChannelMask) {
        mask = &layer->mask_block.mask;
    } else if (channel_id == kPsdChannelRealUserMask && layer->fill_layer) {
        mask = &layer->mask_block.real_user;
    }
    return mask != nullptr && !mask->switched_off ? mask : nullptr;
}

/// Whether the pixels of a fill layer are cut by its vector mask already. Photoshop writes
/// them so, while ImageReady wrote the full rectangle: then they are more opaque than the
/// vector mask somewhere. It shows where channel -2, the product of both masks, is 0, because
/// the vector mask is below 255 / user there.
bool pixels_hold_vector_mask(const LayerRecord& layer) {
    // Files have at most 1 where the pixels hold the mask, and 255 where they do not.
    constexpr int kFaintAlpha = 8;
    if (layer.rgba8.empty()) {
        return true;
    }
    std::size_t alpha_index = 3U;
    for (int y = layer.top; y < layer.bottom; ++y) {
        for (int x = layer.left; x < layer.right; ++x) {
            const int user = mask_value(layer.mask_block.real_user, x, y);
            if (mask_value(layer.mask_block.mask, x, y) == 0U &&
                (layer.rgba8[alpha_index] - kFaintAlpha) * user > 255) {
                return false;
            }
            alpha_index += 4U;
        }
    }
    return true;
}

/// Chooses what the import applies for a record whose channels are read. A density lifts a
/// mask towards white, which works only where a channel holds just the mask that it belongs
/// to. Whatever would leave a layer different from what Photoshop shows is a `refusal`.
AppliedMask choose_mask(LayerRecord* layer) {
    MaskBlock& block = layer->mask_block;
    Mask& user_mask = block.rendered ? block.real_user : block.mask;
    const bool has_user_mask = can_hide(user_mask);
    // The parameters of a mask that is not there do not count.
    if (!has_user_mask) {
        block.user_density = 255U;
        block.user_feather = 0.0;
    }
    if (!block.rendered && !layer->has_vector_path) {
        block.vector_density = 255U;
        block.vector_feather = 0.0;
    }

    AppliedMask applied;
    bool density_lost = false;
    if (block.rendered && !(layer->fill_layer && pixels_hold_vector_mask(*layer))) {
        applied.mask = std::move(block.mask);
        applied.density = block.vector_density;
        density_lost =
            has_user_mask && (block.user_density < 255U || block.vector_density < 255U);
    } else {
        applied.mask = std::move(user_mask);
        applied.density = block.user_density;
        density_lost = block.vector_density < 255U;
    }

    std::string reason;
    if (!block.rendered && layer->has_vector_path && !layer->fill_layer) {
        reason = "a vector mask that the file holds only as a path, which the import does not "
                 "draw. Save the file with \"Maximize Compatibility\" or rasterize the vector "
                 "mask in Photoshop, then import again.";
    } else if (applied.mask.inverted) {
        reason = "a mask that is marked as inverted, an old flag that the import does not "
                 "read. Apply the mask in Photoshop, then import again.";
    } else if (!(block.user_feather <= 0.0) || !(block.vector_feather <= 0.0)) {
        reason = "a mask with a feather, which the import does not reproduce. Set the "
                 "feather to 0 or apply the mask in Photoshop, then import again.";
    } else if (density_lost) {
        reason = "a mask with a density below 100 % that the import cannot reproduce. Set "
                 "the density to 100 % or apply the mask in Photoshop, then import again.";
    }
    if (!reason.empty()) {
        applied.refusal = describe(*layer) + " has " + reason;
    }
    return applied;
}

/// Multiplies the alpha of a layer's pixels by a mask, or says why the import cannot.
std::optional<std::string> apply_mask(const AppliedMask& applied, LayerRecord* layer) {
    if (!applied.refusal.empty()) {
        return applied.refusal;
    }
    if (!can_hide(applied.mask)) {
        return std::nullopt;
    }
    std::size_t alpha_index = 3U;
    for (int y = layer->top; y < layer->bottom; ++y) {
        for (int x = layer->left; x < layer->right; ++x) {
            const unsigned hidden = 255U - mask_value(applied.mask, x, y);
            const unsigned value = 255U - (((hidden * applied.density) + 127U) / 255U);
            std::uint8_t& alpha = layer->rgba8[alpha_index];
            alpha = static_cast<std::uint8_t>(((alpha * value) + 127U) / 255U);
            alpha_index += 4U;
        }
    }
    return std::nullopt;
}

std::optional<std::string> parse_layer_records(
    Cursor* cursor,
    std::uint32_t layer_info_length,
    std::vector<LayerRecord>* layers_out) {
    const std::size_t layer_info_end = cursor->offset + static_cast<std::size_t>(layer_info_length);
    if (layer_info_end > cursor->bytes->size()) {
        return "PSD layer info section overran the file.";
    }

    std::int16_t layer_count = 0;
    if (const auto error = read_i16(cursor, &layer_count)) {
        return error;
    }
    const std::size_t layer_total = static_cast<std::size_t>(std::abs(layer_count));

    std::vector<LayerRecord> layers;
    layers.reserve(layer_total);
    for (std::size_t layer_index = 0; layer_index < layer_total; ++layer_index) {
        LayerRecord layer;
        if (const auto error =
                read_rectangle(cursor, &layer.top, &layer.left, &layer.bottom, &layer.right)) {
            return error;
        }

        std::uint16_t channel_count = 0U;
        if (const auto error = read_u16(cursor, &channel_count)) {
            return error;
        }
        layer.channels.reserve(channel_count);
        for (std::size_t channel_index = 0; channel_index < channel_count; ++channel_index) {
            LayerChannelDescriptor channel;
            if (const auto error = read_i16(cursor, &channel.id)) {
                return error;
            }
            if (const auto error = read_u32(cursor, &channel.data_length)) {
                return error;
            }
            layer.channels.push_back(channel);
        }

        std::string blend_signature;
        std::string blend_mode;
        if (const auto error = read_signature(cursor, &blend_signature)) {
            return error;
        }
        if (const auto error = read_signature(cursor, &blend_mode)) {
            return error;
        }
        if (blend_signature != "8BIM") {
            return "PSD layer record used an unexpected blend signature.";
        }

        const std::uint8_t* misc_bytes = nullptr;
        if (const auto error = read_bytes(cursor, 4U, &misc_bytes)) {
            return error;
        }
        layer.visible = (misc_bytes[2] & 0x02U) == 0U;

        std::uint32_t extra_length = 0U;
        if (const auto error = read_u32(cursor, &extra_length)) {
            return error;
        }
        const std::size_t extra_end = cursor->offset + static_cast<std::size_t>(extra_length);
        if (extra_end > cursor->bytes->size()) {
            return "PSD layer record extra data overran the file.";
        }

        const bool has_real_channel = std::any_of(
            layer.channels.begin(),
            layer.channels.end(),
            [](const LayerChannelDescriptor& channel) {
                return channel.id == kPsdChannelRealUserMask;
            });
        if (const auto error = read_mask_block(cursor, has_real_channel, &layer.mask_block)) {
            return error;
        }

        std::uint32_t blending_ranges_length = 0U;
        if (const auto error = read_u32(cursor, &blending_ranges_length)) {
            return error;
        }
        if (const auto error = skip_bytes(cursor, blending_ranges_length)) {
            return error;
        }

        if (const auto error = read_pascal_string(cursor, &layer.name)) {
            return error;
        }
        layer.name = trim_trailing_nuls(std::move(layer.name));

        while (cursor->offset < extra_end) {
            std::string signature;
            std::string key;
            if (const auto error = read_signature(cursor, &signature)) {
                return error;
            }
            if (const auto error = read_signature(cursor, &key)) {
                return error;
            }
            if (signature != "8BIM" && signature != "8B64") {
                return "PSD layer info block used an unexpected signature.";
            }

            std::uint32_t block_length = 0U;
            if (const auto error = read_u32(cursor, &block_length)) {
                return error;
            }
            const std::size_t padded_length =
                static_cast<std::size_t>(block_length) +
                static_cast<std::size_t>(block_length % 2U);
            const std::size_t block_end = cursor->offset + padded_length;
            if (block_end > extra_end) {
                return "PSD additional layer info block overran its layer record.";
            }

            if (key == "lsct" && block_length >= 4U) {
                Cursor block_cursor{cursor->bytes, cursor->offset};
                std::uint32_t section_type = 0U;
                if (const auto error = read_u32(&block_cursor, &section_type)) {
                    return error;
                }
                if (section_type == kPsdSectionTypeOpenFolder ||
                    section_type == kPsdSectionTypeClosedFolder) {
                    layer.section_type = LayerSectionType::GroupStart;
                } else if (section_type == kPsdSectionTypeBounding) {
                    layer.section_type = LayerSectionType::GroupEnd;
                }
            } else if (key == "SoCo" || key == "GdFl" || key == "PtFl" || key == "vscg") {
                layer.fill_layer = true;
            } else if ((key == "vmsk" || key == "vsms") && block_length >= 8U) {
                layer.has_vector_path = vector_mask_hides(
                    cursor->bytes->data() + static_cast<std::ptrdiff_t>(cursor->offset),
                    block_length);
            }

            cursor->offset = block_end;
        }

        if (cursor->offset != extra_end) {
            return "PSD layer record extra data did not parse cleanly.";
        }

        if (!coordinates_in_range(layer.top, layer.left, layer.bottom, layer.right)) {
            return describe(layer) + " lies outside the supported coordinates.";
        }
        for (const std::int16_t channel_id : {kPsdChannelMask, kPsdChannelRealUserMask}) {
            const Mask* mask = mask_of_channel(&layer, channel_id);
            if (mask != nullptr &&
                !coordinates_in_range(mask->top, mask->left, mask->bottom, mask->right)) {
                return describe(layer) + " has a mask outside the supported coordinates.";
            }
        }
        layers.push_back(std::move(layer));
    }

    for (LayerRecord& layer : layers) {
        const int width = std::max(layer.right - layer.left, 0);
        const int height = std::max(layer.bottom - layer.top, 0);
        const std::size_t pixel_count =
            static_cast<std::size_t>(width) * static_cast<std::size_t>(height);

        for (const LayerChannelDescriptor& channel : layer.channels) {
            const std::size_t channel_start = cursor->offset;
            Mask* mask = mask_of_channel(&layer, channel.id);
            const auto channel_error = [&](const std::string& reason) {
                return describe(layer) + (mask != nullptr ? ", mask: " : ": ") + reason;
            };
            const bool is_color = channel.id == kPsdChannelRed ||
                channel.id == kPsdChannelGreen ||
                channel.id == kPsdChannelBlue ||
                channel.id == kPsdChannelAlpha;
            const int channel_width =
                mask != nullptr ? std::max(mask->right - mask->left, 0) : width;
            const int channel_height =
                mask != nullptr ? std::max(mask->bottom - mask->top, 0) : height;
            // Without pixels, some programs leave out even the compression word.
            const bool is_absent =
                channel.data_length == 0U && (channel_width == 0 || channel_height == 0);
            if ((mask == nullptr && !is_color) || is_absent) {
                if (const auto error = skip_bytes(cursor, channel.data_length)) {
                    return channel_error(*error);
                }
                continue;
            }

            std::vector<std::uint8_t> channel_bytes;
            if (const auto error = decode_channel(
                    cursor,
                    channel_width,
                    channel_height,
                    channel.data_length,
                    &channel_bytes)) {
                return channel_error(*error);
            }
            // Some programs pad a channel to an even length.
            const std::size_t used = cursor->offset - channel_start;
            if (channel.data_length != used && channel.data_length != used + (used % 2U)) {
                return channel_error("the channel length did not match its declared size.");
            }
            cursor->offset = channel_start + channel.data_length;
            if (mask != nullptr) {
                mask->values = std::move(channel_bytes);
                continue;
            }

            // Reserved only now that one channel of this size was read from the file.
            if (layer.rgba8.empty()) {
                layer.rgba8.assign(pixel_count * 4U, 0U);
                for (std::size_t pixel_index = 0U; pixel_index < pixel_count; ++pixel_index) {
                    layer.rgba8[(pixel_index * 4U) + 3U] = 255U;
                }
            }
            const std::size_t rgba_component =
                channel.id == kPsdChannelRed   ? 0U :
                channel.id == kPsdChannelGreen ? 1U :
                channel.id == kPsdChannelBlue  ? 2U :
                                                 3U;
            for (std::size_t pixel_index = 0U; pixel_index < pixel_count; ++pixel_index) {
                layer.rgba8[(pixel_index * 4U) + rgba_component] = channel_bytes[pixel_index];
            }
        }

        for (const std::int16_t channel_id : {kPsdChannelMask, kPsdChannelRealUserMask}) {
            const Mask* mask = mask_of_channel(&layer, channel_id);
            if (mask != nullptr && !is_empty(*mask) && mask->values.empty()) {
                return describe(layer) + " has a mask but not the channel that holds it.";
            }
        }
        layer.applied_mask = choose_mask(&layer);
    }

    if (cursor->offset > layer_info_end) {
        return "PSD layer image data exceeded the layer info section.";
    }
    cursor->offset = layer_info_end;
    layers_out->swap(layers);
    return std::nullopt;
}

std::string fallback_name(std::string_view prefix, std::size_t index) {
    return std::string(prefix) + "_" + std::to_string(index);
}

std::string join_path(
    const std::vector<std::string>& segments,
    std::string_view leaf = {}) {
    std::string joined;
    for (std::size_t index = 0; index < segments.size(); ++index) {
        if (!joined.empty()) {
            joined += '/';
        }
        joined += segments[index];
    }
    if (!leaf.empty()) {
        if (!joined.empty()) {
            joined += '/';
        }
        joined += leaf;
    }
    return joined;
}

std::string make_unique_name(
    std::string base_name,
    std::set<std::string>* used_names) {
    if (base_name.empty()) {
        base_name = "item";
    }
    if (used_names->insert(base_name).second) {
        return base_name;
    }

    for (std::size_t suffix = 2U;; ++suffix) {
        const std::string candidate = base_name + "_" + std::to_string(suffix);
        if (used_names->insert(candidate).second) {
            return candidate;
        }
    }
}

std::string sanitize_file_component(std::string_view value) {
    std::string sanitized;
    sanitized.reserve(value.size());
    for (const char character : value) {
        const unsigned char byte = static_cast<unsigned char>(character);
        if (std::isalnum(byte) != 0U || character == '_' || character == '-') {
            sanitized.push_back(static_cast<char>(byte));
        } else {
            sanitized.push_back('_');
        }
    }
    return sanitized.empty() ? std::string("layer") : sanitized;
}

std::optional<std::string> parse_psd_document(
    const std::vector<std::uint8_t>& bytes,
    ParsedPsdDocument* document_out) {
    Cursor cursor{&bytes, 0U};

    std::string signature;
    if (const auto error = read_signature(&cursor, &signature)) {
        return error;
    }
    if (signature != "8BPS") {
        return "PSD files must begin with the 8BPS signature.";
    }

    std::uint16_t version = 0U;
    if (const auto error = read_u16(&cursor, &version)) {
        return error;
    }
    if (version != kPsdVersion) {
        return "Only PSD version 1 files are supported.";
    }
    if (const auto error = skip_bytes(&cursor, 6U)) {
        return error;
    }

    std::uint16_t channel_count = 0U;
    std::uint32_t height = 0U;
    std::uint32_t width = 0U;
    std::uint16_t depth = 0U;
    std::uint16_t color_mode = 0U;
    if (const auto error = read_u16(&cursor, &channel_count)) {
        return error;
    }
    if (const auto error = read_u32(&cursor, &height)) {
        return error;
    }
    if (const auto error = read_u32(&cursor, &width)) {
        return error;
    }
    if (const auto error = read_u16(&cursor, &depth)) {
        return error;
    }
    if (const auto error = read_u16(&cursor, &color_mode)) {
        return error;
    }

    if (width == 0U || height == 0U) {
        return "PSD canvas dimensions must be greater than zero.";
    }
    if (depth != kPsdDepth8) {
        return "Only 8-bit PSD files are supported.";
    }
    if (color_mode != kPsdRgbColorMode) {
        return "Only RGB PSD files are supported.";
    }
    if (channel_count < 3U || channel_count > 4U) {
        return "PSD files must provide RGB or RGBA image channels.";
    }

    std::uint32_t color_mode_length = 0U;
    if (const auto error = read_u32(&cursor, &color_mode_length)) {
        return error;
    }
    if (const auto error = skip_bytes(&cursor, color_mode_length)) {
        return error;
    }

    std::uint32_t image_resources_length = 0U;
    if (const auto error = read_u32(&cursor, &image_resources_length)) {
        return error;
    }
    if (const auto error = skip_bytes(&cursor, image_resources_length)) {
        return error;
    }

    std::uint32_t layer_and_mask_length = 0U;
    if (const auto error = read_u32(&cursor, &layer_and_mask_length)) {
        return error;
    }
    const std::size_t layer_and_mask_end =
        cursor.offset + static_cast<std::size_t>(layer_and_mask_length);
    if (layer_and_mask_end > bytes.size()) {
        return "PSD layer and mask section overran the file.";
    }

    std::uint32_t layer_info_length = 0U;
    if (const auto error = read_u32(&cursor, &layer_info_length)) {
        return error;
    }

    std::vector<LayerRecord> records;
    if (const auto error = parse_layer_records(&cursor, layer_info_length, &records)) {
        return error;
    }
    // Photoshop stores the bottom layer first, and a group as divider, contents, header.
    std::reverse(records.begin(), records.end());
    for (std::size_t index = 0; index < records.size(); ++index) {
        records[index].stack_order = index;
    }

    if (cursor.offset < layer_and_mask_end) {
        if (const auto error = skip_bytes(&cursor, layer_and_mask_end - cursor.offset)) {
            return error;
        }
    }

    ParsedPsdDocument parsed;
    parsed.width = static_cast<int>(width);
    parsed.height = static_cast<int>(height);

    std::vector<std::size_t> active_groups;
    // The mask of each group of `parsed.groups`.
    std::vector<const AppliedMask*> group_masks;
    // Counts the open groups from the outermost hidden one on. Nothing in it is imported.
    std::size_t hidden_group_depth = 0U;
    for (std::size_t record_index = 0; record_index < records.size(); ++record_index) {
        LayerRecord& record = records[record_index];
        if (record.section_type == LayerSectionType::GroupEnd) {
            if (hidden_group_depth > 0U) {
                --hidden_group_depth;
                continue;
            }
            if (active_groups.empty()) {
                return "PSD group header appeared before its layers; Photoshop stores it after them.";
            }
            active_groups.pop_back();
            continue;
        }

        if (record.section_type == LayerSectionType::GroupStart) {
            if (hidden_group_depth > 0U || !record.visible) {
                ++hidden_group_depth;
                continue;
            }
            GroupRecord group;
            group.original_name = record.name.empty() ? fallback_name("group", record_index) : record.name;
            group.parent_group_index =
                active_groups.empty() ? std::nullopt
                                      : std::optional<std::size_t>(active_groups.back());
            if (group.parent_group_index.has_value()) {
                group.path = parsed.groups[*group.parent_group_index].path;
            }
            group.path.push_back(group.original_name);
            parsed.groups.push_back(std::move(group));
            group_masks.push_back(&record.applied_mask);
            active_groups.push_back(parsed.groups.size() - 1U);
            continue;
        }

        const int layer_width = std::max(record.right - record.left, 0);
        const int layer_height = std::max(record.bottom - record.top, 0);
        const bool visible = record.visible && hidden_group_depth == 0U;
        if (layer_width == 0 || layer_height == 0 || record.rgba8.empty() || !visible ||
            is_fully_transparent(record.rgba8)) {
            continue;
        }
        if (const auto error = apply_mask(record.applied_mask, &record)) {
            return error;
        }
        for (const std::size_t group_index : active_groups) {
            if (const auto error = apply_mask(*group_masks[group_index], &record)) {
                return error;
            }
        }
        if (is_fully_transparent(record.rgba8)) {
            continue;
        }

        ParsedLayer layer;
        layer.original_name = record.name.empty() ? fallback_name("layer", record_index) : record.name;
        layer.parent_group_index =
            active_groups.empty() ? std::nullopt
                                  : std::optional<std::size_t>(active_groups.back());
        if (layer.parent_group_index.has_value()) {
            layer.group_path = parsed.groups[*layer.parent_group_index].path;
        }
        layer.left = record.left;
        layer.top = record.top;
        layer.width = layer_width;
        layer.height = layer_height;
        layer.rgba8 = std::move(record.rgba8);
        layer.stack_order = record.stack_order;
        parsed.layers.push_back(std::move(layer));

        for (const std::size_t group_index : active_groups) {
            GroupRecord& group = parsed.groups[group_index];
            if (!group.has_bounds) {
                group.left = record.left;
                group.top = record.top;
                group.right = record.right;
                group.bottom = record.bottom;
                group.has_bounds = true;
                continue;
            }
            group.left = std::min(group.left, record.left);
            group.top = std::min(group.top, record.top);
            group.right = std::max(group.right, record.right);
            group.bottom = std::max(group.bottom, record.bottom);
        }
    }

    if (!active_groups.empty() || hidden_group_depth > 0U) {
        return "PSD folder markers were unbalanced.";
    }
    if (parsed.layers.empty()) {
        return "PSD import requires at least one visible pixel layer.";
    }

    std::set<std::string> used_bone_names;
    used_bone_names.insert("root");
    for (GroupRecord& group : parsed.groups) {
        group.bone_name = make_unique_name(join_path(group.path), &used_bone_names);
        // A group without a shown layer sits on the root bone.
        if (!group.has_bounds) {
            group.left = 0;
            group.top = parsed.height;
            group.right = 0;
            group.bottom = parsed.height;
        }
    }

    std::map<std::string, std::size_t, std::less<>> duplicate_layer_names;
    for (const ParsedLayer& layer : parsed.layers) {
        ++duplicate_layer_names[layer.original_name];
    }

    std::set<std::string> used_slot_names;
    for (ParsedLayer& layer : parsed.layers) {
        std::string base_name = duplicate_layer_names[layer.original_name] > 1U
            ? join_path(layer.group_path, layer.original_name)
            : layer.original_name;
        layer.slot_name = make_unique_name(base_name, &used_slot_names);
        layer.attachment_name = layer.slot_name;
    }

    document_out->width = parsed.width;
    document_out->height = parsed.height;
    document_out->groups = std::move(parsed.groups);
    document_out->layers = std::move(parsed.layers);
    return std::nullopt;
}

std::optional<std::string> read_binary_file(
    const std::filesystem::path& path,
    std::vector<std::uint8_t>* bytes_out) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        return "failed to open the input file";
    }
    input.seekg(0, std::ios::end);
    const std::streamoff size = input.tellg();
    if (size < 0) {
        return "failed to determine the input file size";
    }
    bytes_out->resize(static_cast<std::size_t>(size));
    input.seekg(0, std::ios::beg);
    if (!bytes_out->empty()) {
        input.read(reinterpret_cast<char*>(bytes_out->data()), size);
    }
    if (!input) {
        return "failed to read the input file";
    }
    return std::nullopt;
}

std::optional<std::string> write_text_file(
    const std::filesystem::path& path,
    std::string_view text) {
    const std::filesystem::path parent_path = path.parent_path();
    if (!parent_path.empty()) {
        std::error_code directory_error;
        std::filesystem::create_directories(parent_path, directory_error);
        if (directory_error) {
            return directory_error.message();
        }
    }

    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        return "failed to open the output file";
    }
    output << text;
    if (!output.good()) {
        return "failed to write the output file";
    }
    return std::nullopt;
}

std::optional<std::string> write_binary_file(
    const std::filesystem::path& path,
    const std::vector<std::uint8_t>& bytes) {
    const std::filesystem::path parent_path = path.parent_path();
    if (!parent_path.empty()) {
        std::error_code directory_error;
        std::filesystem::create_directories(parent_path, directory_error);
        if (directory_error) {
            return directory_error.message();
        }
    }

    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        return "failed to open the output file";
    }
    if (!bytes.empty()) {
        output.write(
            reinterpret_cast<const char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
    }
    if (!output.good()) {
        return "failed to write the output file";
    }
    return std::nullopt;
}

std::string extracted_layers_directory_name(
    const std::filesystem::path& atlas_output_path) {
    const std::string stem = atlas_output_path.stem().string();
    return (stem.empty() ? std::string("psd_layers") : stem) + "_layers";
}

std::filesystem::path default_extracted_layers_directory(
    const PsdImportOptions& options) {
    const std::filesystem::path parent =
        options.atlas_output_path.has_parent_path()
            ? options.atlas_output_path.parent_path()
            : std::filesystem::path(".");
    return (parent / extracted_layers_directory_name(options.atlas_output_path)).lexically_normal();
}

std::filesystem::path effective_existing_skeleton_path(const PsdImportOptions& options) {
    if (options.existing_skeleton_path.has_value()) {
        return options.existing_skeleton_path->lexically_normal();
    }
    return options.skeleton_output_path.lexically_normal();
}

std::string existing_string_member(
    const Value& object,
    std::string_view key,
    std::string fallback) {
    const Value* value = marrow::runtime::json::find_member(object, key);
    if (value == nullptr || !value->is_string() || value->as_string().empty()) {
        return fallback;
    }
    return value->as_string();
}

Value::Object* ensure_root_object(Document* document) {
    if (!document->root.is_object()) {
        document->root = make_object_value();
    }
    return &document->root.as_object();
}

struct CanvasPoint {
    int x{0};
    int y{0};
};

/// Where the bone of a group sits on the canvas: at the group's top left corner. Without a
/// group it is the root bone, at the bottom left corner of the canvas.
CanvasPoint bone_canvas_position(
    const ParsedPsdDocument& parsed,
    const std::optional<std::size_t>& group_index) {
    if (!group_index.has_value()) {
        return {0, parsed.height};
    }
    const GroupRecord& group = parsed.groups[*group_index];
    return {group.left, group.top};
}

Value build_bones_value(const ParsedPsdDocument& parsed) {
    Value::Array bones;
    bones.reserve(parsed.groups.size() + 1U);

    Value::Object root_bone;
    root_bone.emplace("name", make_string_value("root"));
    bones.push_back(make_object_value(std::move(root_bone)));

    for (const GroupRecord& group : parsed.groups) {
        Value::Object bone;
        bone.emplace("name", make_string_value(group.bone_name));
        bone.emplace(
            "parent",
            make_string_value(
                group.parent_group_index.has_value()
                    ? parsed.groups[*group.parent_group_index].bone_name
                    : std::string("root")));
        const CanvasPoint parent = bone_canvas_position(parsed, group.parent_group_index);
        bone.emplace("x", make_number_value(static_cast<double>(group.left - parent.x)));
        bone.emplace("y", make_number_value(static_cast<double>(parent.y - group.top)));
        bones.push_back(make_object_value(std::move(bone)));
    }

    return make_array_value(std::move(bones));
}

Value build_slots_value(const ParsedPsdDocument& parsed) {
    std::vector<const ParsedLayer*> ordered_layers;
    ordered_layers.reserve(parsed.layers.size());
    for (const ParsedLayer& layer : parsed.layers) {
        ordered_layers.push_back(&layer);
    }
    std::sort(
        ordered_layers.begin(),
        ordered_layers.end(),
        [](const ParsedLayer* lhs, const ParsedLayer* rhs) {
            return lhs->stack_order > rhs->stack_order;
        });

    Value::Array slots;
    slots.reserve(ordered_layers.size());
    for (const ParsedLayer* layer : ordered_layers) {
        Value::Object slot;
        slot.emplace("name", make_string_value(layer->slot_name));
        slot.emplace(
            "bone",
            make_string_value(
                layer->parent_group_index.has_value()
                    ? parsed.groups[*layer->parent_group_index].bone_name
                    : std::string("root")));
        slot.emplace("attachment", make_string_value(layer->attachment_name));
        slots.push_back(make_object_value(std::move(slot)));
    }
    return make_array_value(std::move(slots));
}

Document build_skeleton_document(
    const ParsedPsdDocument& parsed,
    const PsdImportOptions& options,
    const Document* existing_document) {
    Document document;
    if (existing_document != nullptr) {
        document = *existing_document;
    }

    Value::Object* root = ensure_root_object(&document);
    (*root)["marrow"] = make_string_value("1.0");
    (*root)["version"] = make_number_value(1.0);

    Value skeleton_value = make_object_value();
    if (const Value* existing_skeleton = marrow::runtime::json::find_member(document.root, "skeleton");
        existing_skeleton != nullptr && existing_skeleton->is_object()) {
        skeleton_value = *existing_skeleton;
    }
    if (!skeleton_value.is_object()) {
        skeleton_value = make_object_value();
    }
    skeleton_value.as_object()["name"] = make_string_value(
        existing_string_member(
            skeleton_value,
            "name",
            options.psd_path.stem().empty() ? std::string("psd_import") : options.psd_path.stem().string()));
    skeleton_value.as_object()["width"] = make_number_value(static_cast<double>(parsed.width));
    skeleton_value.as_object()["height"] = make_number_value(static_cast<double>(parsed.height));
    (*root)["skeleton"] = std::move(skeleton_value);

    (*root)["bones"] = build_bones_value(parsed);
    (*root)["slots"] = build_slots_value(parsed);
    root->erase("skins");

    Value* animations = marrow::runtime::json::find_member(document.root, "animations");
    if (animations == nullptr || !animations->is_object() || animations->as_object().empty()) {
        Value::Object default_animations;
        default_animations.emplace("idle", make_object_value());
        (*root)["animations"] = make_object_value(std::move(default_animations));
    }

    document.source_path = options.skeleton_output_path;
    return document;
}

bool is_safe_generated_directory(const std::filesystem::path& path) {
    if (path.empty()) {
        return false;
    }

    const std::filesystem::path normalized = path.lexically_normal();
    if (normalized.empty() || normalized == normalized.root_path()) {
        return false;
    }

    const std::string filename = normalized.filename().string();
    return !filename.empty() && filename != "." && filename != "..";
}

std::optional<std::string> write_imported_layers(
    ParsedPsdDocument* parsed,
    const std::filesystem::path& extracted_layers_directory) {
    if (!is_safe_generated_directory(extracted_layers_directory)) {
        return "refusing to clear an unsafe extracted layer output directory";
    }

    std::error_code remove_error;
    std::filesystem::remove_all(extracted_layers_directory, remove_error);
    if (remove_error) {
        return remove_error.message();
    }

    std::set<std::string> used_file_stems;
    for (ParsedLayer& layer : parsed->layers) {
        const std::string file_stem =
            make_unique_name(sanitize_file_component(layer.slot_name), &used_file_stems);
        layer.extracted_image_path =
            (extracted_layers_directory / (file_stem + ".png")).lexically_normal();
        if (const auto error = marrow::editor::detail::write_rgba_png(
                layer.extracted_image_path,
                layer.width,
                layer.height,
                layer.rgba8)) {
            return *error;
        }
    }

    return std::nullopt;
}

detail::PackedAtlasArtifactResult build_imported_atlas(
    const ParsedPsdDocument& parsed,
    const PsdImportOptions& options) {
    ProjectData project;
    project.source_path = options.atlas_output_path;

    AtlasPackDefinition definition;
    definition.atlas_path = options.atlas_output_path;
    definition.atlas_name =
        options.atlas_name.empty() ? options.atlas_output_path.stem().string() : options.atlas_name;
    definition.trim = false;
    definition.padding = 2;
    definition.bleed = 1;

    for (const ParsedLayer& layer : parsed.layers) {
        const CanvasPoint bone = bone_canvas_position(parsed, layer.parent_group_index);
        AtlasPackSprite sprite;
        sprite.region_name = layer.attachment_name;
        sprite.image_path = layer.extracted_image_path;
        sprite.origin_x = static_cast<double>(bone.x - layer.left);
        sprite.origin_y = static_cast<double>(bone.y - layer.top);
        definition.sprites.push_back(std::move(sprite));
    }

    return detail::build_packed_atlas_artifact(
        project,
        definition,
        options.atlas_output_path.lexically_normal());
}

void populate_result_metadata(
    const ParsedPsdDocument& parsed,
    const std::filesystem::path& extracted_layers_directory,
    PsdImportResult* result_out) {
    result_out->extracted_layers_directory = extracted_layers_directory;
    result_out->layers.clear();
    result_out->layers.reserve(parsed.layers.size());
    for (const ParsedLayer& layer : parsed.layers) {
        PsdImportedLayer imported_layer;
        imported_layer.name = layer.original_name;
        imported_layer.group_path = layer.group_path;
        imported_layer.slot_name = layer.slot_name;
        imported_layer.attachment_name = layer.attachment_name;
        imported_layer.bone_name =
            layer.parent_group_index.has_value()
                ? parsed.groups[*layer.parent_group_index].bone_name
                : std::string("root");
        imported_layer.extracted_image_path = layer.extracted_image_path;
        imported_layer.left = layer.left;
        imported_layer.top = layer.top;
        imported_layer.width = layer.width;
        imported_layer.height = layer.height;
        result_out->layers.push_back(std::move(imported_layer));
    }

    result_out->bones.clear();
    result_out->bones.push_back(PsdBoneHint{"root", std::nullopt, 0.0, 0.0});
    for (const GroupRecord& group : parsed.groups) {
        const CanvasPoint parent = bone_canvas_position(parsed, group.parent_group_index);
        result_out->bones.push_back(PsdBoneHint{
            group.bone_name,
            group.parent_group_index.has_value()
                ? std::optional<std::string>(parsed.groups[*group.parent_group_index].bone_name)
                : std::optional<std::string>(std::string("root")),
            static_cast<double>(group.left - parent.x),
            static_cast<double>(parent.y - group.top),
        });
    }
}

PsdImportResult make_error_result(
    const std::filesystem::path& path,
    std::string message) {
    PsdImportResult result;
    result.error = PsdImportError{path, std::move(message)};
    return result;
}

} // namespace

std::string PsdImportError::format() const {
    if (path.empty()) {
        return "PSD import failed: " + message;
    }
    return "PSD import failed for '" + path.string() + "': " + message;
}

PsdImportResult import_psd_to_runtime_bundle(const PsdImportOptions& requested) {
    PsdImportOptions options = requested;
    // The atlas packer takes the paths of the layer images as relative to the atlas.
    for (std::filesystem::path* output :
         {&options.skeleton_output_path,
          &options.atlas_output_path,
          &options.extracted_layers_directory}) {
        if (!output->empty()) {
            *output = std::filesystem::absolute(*output);
        }
    }

    if (options.psd_path.empty()) {
        return make_error_result(options.psd_path, "input PSD path must not be empty");
    }
    if (options.skeleton_output_path.empty()) {
        return make_error_result(options.skeleton_output_path, "output skeleton path must not be empty");
    }
    if (options.atlas_output_path.empty()) {
        return make_error_result(options.atlas_output_path, "output atlas path must not be empty");
    }

    std::vector<std::uint8_t> bytes;
    if (const auto error = read_binary_file(options.psd_path, &bytes)) {
        return make_error_result(options.psd_path, *error);
    }

    ParsedPsdDocument parsed;
    if (const auto error = parse_psd_document(bytes, &parsed)) {
        return make_error_result(options.psd_path, *error);
    }

    const std::filesystem::path extracted_layers_directory =
        options.extracted_layers_directory.empty()
            ? default_extracted_layers_directory(options)
            : options.extracted_layers_directory.lexically_normal();
    if (extracted_layers_directory.empty()) {
        return make_error_result(
            options.atlas_output_path,
            "extracted layer output directory must not be empty");
    }

    if (const auto error = write_imported_layers(&parsed, extracted_layers_directory)) {
        return make_error_result(extracted_layers_directory, *error);
    }

    std::optional<Document> existing_document;
    const std::filesystem::path existing_skeleton_path = effective_existing_skeleton_path(options);
    if (!existing_skeleton_path.empty() && std::filesystem::exists(existing_skeleton_path)) {
        const auto load_result = marrow::runtime::load_skeleton_document(existing_skeleton_path);
        if (!load_result) {
            return make_error_result(existing_skeleton_path, load_result.error->format());
        }
        existing_document = std::move(*load_result.document);
    }

    const auto atlas_result = build_imported_atlas(parsed, options);
    if (!atlas_result) {
        return make_error_result(options.atlas_output_path, atlas_result.error_message);
    }
    if (const auto error = write_binary_file(
            atlas_result.artifact->image_path,
            atlas_result.artifact->image_bytes)) {
        return make_error_result(atlas_result.artifact->image_path, *error);
    }
    if (const auto error = write_text_file(
            atlas_result.artifact->atlas_path,
            atlas_result.artifact->atlas_text)) {
        return make_error_result(atlas_result.artifact->atlas_path, *error);
    }

    const Document skeleton_document =
        build_skeleton_document(parsed, options, existing_document ? &*existing_document : nullptr);
    if (const auto error = write_text_file(
            options.skeleton_output_path,
            marrow::runtime::json::serialize_pretty(skeleton_document.root))) {
        return make_error_result(options.skeleton_output_path, *error);
    }

    PsdImportResult result;
    result.skeleton_path = options.skeleton_output_path.lexically_normal();
    result.atlas_path = atlas_result.artifact->atlas_path;
    result.texture_path = atlas_result.artifact->image_path;
    populate_result_metadata(parsed, extracted_layers_directory, &result);
    return result;
}

} // namespace marrow::editor
