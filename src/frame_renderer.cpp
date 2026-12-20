#include "raptor_ui/frame_renderer.hpp"

#include "raptor_ui/ui_runtime.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>
#include <spdlog/spdlog.h>

extern "C" {
#include "GUI_Paint.h"
#include "fonts.h"
#include "raptor_ui/waveshare_shim.h"
}

namespace raptor::ui {
namespace {

std::string trim_text(const std::string& value, std::size_t max_chars);

#pragma pack(push, 1)
struct BmpFileHeader {
    std::uint16_t type;
    std::uint32_t size;
    std::uint16_t reserved1;
    std::uint16_t reserved2;
    std::uint32_t offset;
};

struct BmpInfoHeader {
    std::uint32_t size;
    std::int32_t width;
    std::int32_t height;
    std::uint16_t planes;
    std::uint16_t bit_count;
    std::uint32_t compression;
    std::uint32_t image_size;
    std::int32_t x_ppm;
    std::int32_t y_ppm;
    std::uint32_t clr_used;
    std::uint32_t clr_important;
};

struct BmpPaletteEntry {
    std::uint8_t blue;
    std::uint8_t green;
    std::uint8_t red;
    std::uint8_t reserved;
};
#pragma pack(pop)

std::size_t framebuffer_bytes(const waveshare_display_descriptor_t& descriptor) {
    if (descriptor.scale == 16) {
        return static_cast<std::size_t>((descriptor.width / 2) * descriptor.height);
    }
    return static_cast<std::size_t>(((descriptor.width + 7) / 8) * descriptor.height);
}

std::string choose_layout(const DisplayConfig& config, const waveshare_display_descriptor_t& descriptor) {
    if (config.layout != "auto") {
        return config.layout;
    }
    if (descriptor.height <= 32) {
        return "compact";
    }
    if (descriptor.width <= 64 && descriptor.height >= 96) {
        return "portrait_status";
    }
    if (descriptor.width == descriptor.height) {
        return "square_status";
    }
    return "wide_status";
}

std::string resolve_page_layout(const UiSnapshot& snapshot, const std::string& display_layout) {
    const auto& variant = snapshot.page_variant;
    if (variant.empty() || variant == "auto") {
        return display_layout;
    }
    if (variant == "compact" || variant == "portrait_status" || variant == "square_status" || variant == "wide_status") {
        return variant;
    }
    if (variant == "portrait") {
        return "portrait_status";
    }
    if (variant == "square") {
        return "square_status";
    }
    if (variant == "wide") {
        return "wide_status";
    }
    return display_layout;
}

bool draw_monochrome_bmp(const UiSnapshot& snapshot) {
    if (snapshot.page_image_path.empty()) {
        return false;
    }

    std::ifstream file(snapshot.page_image_path, std::ios::binary);
    if (!file) {
        spdlog::debug("bmp open failed path={}", snapshot.page_image_path);
        return false;
    }

    BmpFileHeader file_header {};
    BmpInfoHeader info_header {};
    file.read(reinterpret_cast<char*>(&file_header), sizeof(file_header));
    file.read(reinterpret_cast<char*>(&info_header), sizeof(info_header));
    if (!file || file_header.type != 0x4D42 || info_header.size < sizeof(BmpInfoHeader)) {
        return false;
    }
    if (info_header.planes != 1 || info_header.bit_count != 1 || info_header.compression != 0) {
        return false;
    }

    BmpPaletteEntry palette[2] {};
    file.read(reinterpret_cast<char*>(palette), sizeof(palette));
    if (!file) {
        return false;
    }

    const bool top_down = info_header.height < 0;
    const int width = info_header.width;
    const int height = top_down ? -info_header.height : info_header.height;
    if (width <= 0 || height <= 0) {
        return false;
    }

    const std::size_t row_bytes = static_cast<std::size_t>((width + 7) / 8);
    const std::size_t padded_row_bytes = ((row_bytes + 3u) / 4u) * 4u;
    std::vector<std::uint8_t> row(padded_row_bytes, 0);

    const bool palette_zero_is_white = palette[0].red == 0xFF && palette[0].green == 0xFF && palette[0].blue == 0xFF;
    const auto set_pixel_from_bit = [&](int x, int y, bool bit_set) {
        const auto color = bit_set ? (palette_zero_is_white ? BLACK : WHITE)
                                   : (palette_zero_is_white ? WHITE : BLACK);
        Paint_SetPixel(snapshot.page_image_x + static_cast<std::uint16_t>(x), snapshot.page_image_y + static_cast<std::uint16_t>(y), color);
    };

    file.seekg(static_cast<std::streamoff>(file_header.offset), std::ios::beg);
    if (!file) {
        return false;
    }

    for (int source_row = 0; source_row < height; ++source_row) {
        file.read(reinterpret_cast<char*>(row.data()), static_cast<std::streamsize>(padded_row_bytes));
        if (!file) {
            return false;
        }
        const int y = top_down ? source_row : (height - 1 - source_row);
        for (int x = 0; x < width; ++x) {
            const auto byte = row[static_cast<std::size_t>(x / 8)];
            const bool bit_set = (byte & (0x80u >> (x % 8))) != 0;
            set_pixel_from_bit(x, y, bit_set);
        }
    }

    return true;
}

void draw_status_page(const UiSnapshot& snapshot, const std::string& layout) {
    if (layout == "compact") {
        char line1[48];
        char line2[48];
        std::snprintf(line1, sizeof(line1), "%s %s", snapshot.page_title.c_str(), snapshot.sequencer.reachable ? "SEQ" : "OFF");
        if (snapshot.last_midi.available) {
            std::snprintf(line2, sizeof(line2), "%s %s", trim_text(snapshot.last_midi.endpoint_id, 12).c_str(), snapshot.last_midi.bytes_hex.c_str());
        } else {
            std::snprintf(line2, sizeof(line2), "waiting");
        }
        Paint_DrawString_EN(0, 0, line1, &Font8, WHITE, BLACK);
        Paint_DrawString_EN(0, 12, line2, &Font8, WHITE, BLACK);
        return;
    }

    if (layout == "portrait_status") {
        char line1[48];
        char line2[48];
        char line3[48];
        std::snprintf(line1, sizeof(line1), "%s", snapshot.page_title.c_str());
        std::snprintf(line2, sizeof(line2), "SEQ %s", snapshot.sequencer.reachable ? "UP" : "DOWN");
        if (snapshot.last_midi.available) {
            std::snprintf(line3, sizeof(line3), "%s %s", trim_text(snapshot.last_midi.endpoint_id, 12).c_str(), snapshot.last_midi.bytes_hex.c_str());
        } else {
            std::snprintf(line3, sizeof(line3), "MIDI idle");
        }
        Paint_DrawString_EN(0, 0, line1, &Font12, WHITE, BLACK);
        Paint_DrawString_EN(0, 20, line2, &Font12, WHITE, BLACK);
        Paint_DrawString_EN(0, 40, line3, &Font8, WHITE, BLACK);
        return;
    }

    if (layout == "wide_status") {
        char line1[64];
        char line2[64];
        char line3[64];
        std::snprintf(line1, sizeof(line1), "%s %s", snapshot.display_id.c_str(), snapshot.display_model.c_str());
        std::snprintf(line2, sizeof(line2), "SEQ: %s", snapshot.sequencer.reachable ? snapshot.sequencer.service.c_str() : "offline");
        if (snapshot.last_midi.available) {
            std::snprintf(line3, sizeof(line3), "MIDI %s %s", trim_text(snapshot.last_midi.endpoint_id, 16).c_str(), snapshot.last_midi.bytes_hex.c_str());
        } else {
            std::snprintf(line3, sizeof(line3), "MIDI waiting for data");
        }
        waveshare_display_draw_status(snapshot.page_title.c_str(), line1, line2, line3);
        return;
    }

    char line1[64];
    char line2[64];
    char line3[64];
    std::snprintf(line1, sizeof(line1), "SEQ %s", snapshot.sequencer.reachable ? "UP" : "DOWN");
    if (snapshot.last_midi.available) {
        std::snprintf(line2, sizeof(line2), "%s %s", trim_text(snapshot.last_midi.endpoint_id, 16).c_str(), snapshot.last_midi.bytes_hex.c_str());
    } else {
        std::snprintf(line2, sizeof(line2), "MIDI idle");
    }
    std::snprintf(line3, sizeof(line3), "%s #%llu", snapshot.display_id.c_str(), static_cast<unsigned long long>(snapshot.render_count));
    waveshare_display_draw_status(snapshot.page_title.c_str(), line1, line2, line3);
}

std::optional<std::uint8_t> parse_first_hex_byte(const std::string& hex) {
    auto hex_value = [](char c) -> int {
        if (c >= '0' && c <= '9') {
            return c - '0';
        }
        if (c >= 'a' && c <= 'f') {
            return 10 + (c - 'a');
        }
        if (c >= 'A' && c <= 'F') {
            return 10 + (c - 'A');
        }
        return -1;
    };

    int hi = -1;
    for (char c : hex) {
        const int v = hex_value(c);
        if (v < 0) {
            continue;
        }
        if (hi < 0) {
            hi = v;
            continue;
        }
        const int lo = v;
        return static_cast<std::uint8_t>((hi << 4) | lo);
    }
    return std::nullopt;
}

int midi_channel_from_status(std::uint8_t status) {
    if (status >= 0x80 && status <= 0xEF) {
        return static_cast<int>((status & 0x0F) + 1);
    }
    return -1;
}

int clip_index_from_active_pattern(const std::string& pattern) {
    // Expect patterns like A01/B12; fall back to 1.
    int value = 0;
    bool any = false;
    for (char c : pattern) {
        if (c >= '0' && c <= '9') {
            any = true;
            value = (value * 10) + (c - '0');
        }
    }
    if (!any || value <= 0) {
        return 1;
    }
    return value;
}

std::string trim_text(const std::string& value, std::size_t max_chars) {
    if (value.size() <= max_chars) {
        return value;
    }
    if (max_chars <= 3) {
        return value.substr(0, max_chars);
    }
    return value.substr(0, max_chars - 3) + "...";
}

std::size_t chars_for_width(const UWORD width_px, const sFONT& font) {
    if (font.Width == 0) {
        return 1;
    }
    return std::max<std::size_t>(1U, static_cast<std::size_t>(width_px / font.Width));
}

std::string scroll_text_window(const std::string& value, const std::size_t visible_chars, const std::uint64_t render_count) {
    if (visible_chars == 0 || value.size() <= visible_chars) {
        return value;
    }

    constexpr std::uint64_t frames_per_step = 2;
    constexpr std::uint64_t hold_steps = 4;
    const std::uint64_t range = static_cast<std::uint64_t>(value.size() - visible_chars);
    const std::uint64_t cycle = (hold_steps * 2U) + (range * 2U);
    const std::uint64_t phase = cycle == 0 ? 0 : ((render_count / frames_per_step) % cycle);

    std::uint64_t offset = 0;
    if (phase < hold_steps) {
        offset = 0;
    } else if (phase < hold_steps + range) {
        offset = phase - hold_steps;
    } else if (phase < (hold_steps * 2U) + range) {
        offset = range;
    } else {
        offset = range - (phase - ((hold_steps * 2U) + range));
    }

    return value.substr(static_cast<std::size_t>(offset), visible_chars);
}

std::string display_midi_port(const std::string& token, const std::string& label) {
    if (!label.empty()) {
        return label;
    }
    if (token.empty()) {
        return "-";
    }
    if (token == "-1" || token == "any") {
        return "ANY";
    }
    if (token == "auto") {
        return "-";
    }
    return token;
}

std::string display_midi_channel(const int channel) {
    if (channel == 0) {
        return "ANY";
    }
    if (channel < 0) {
        return "-";
    }
    return std::to_string(channel);
}

std::string display_clock_source(const std::string& value) {
    if (value == "sync_in") {
        return "Sync In";
    }
    if (value == "midi_clock_in") {
        return "MIDI Clock In";
    }
    return "Internal BPM";
}

std::string display_clock_midi_source(const std::string& value) {
    if (value.empty() || value == "any" || value == "-1") {
        return "Any";
    }
    return value;
}

std::string display_audio_device(const std::string& value) {
    if (value.empty()) {
        return "default";
    }
    return value;
}

std::string display_checkbox(const bool enabled) {
    return enabled ? "[x]" : "[ ]";
}

struct DisplayField {
    std::string label;
    std::string value;
};

void draw_editable_field_rows(const std::vector<DisplayField>& fields,
                              const std::size_t selected,
                              const bool focus_visible,
                              const bool editing,
                              const bool compact,
                              const UWORD label_width,
                              const std::uint64_t render_count) {
    sFONT* font = compact ? &Font8 : &Font12;
    const UWORD row_h = compact ? 11 : (fields.size() > 5 ? 17 : 18);
    const UWORD y0 = compact ? 20 : 24;
    const UWORD text_pad_y = compact ? 1 : 2;
    const std::size_t max_chars = std::min<std::size_t>(compact ? 20U : 21U, chars_for_width(126U, *font));
    const UWORD value_x = static_cast<UWORD>(label_width + 3U);

    for (std::size_t i = 0; i < fields.size(); ++i) {
        const UWORD y = static_cast<UWORD>(y0 + static_cast<UWORD>(i) * row_h);
        const bool active = focus_visible && i == selected;

        if (active && editing) {
            Paint_DrawRectangle(0, y, label_width, static_cast<UWORD>(y + row_h - 1), WHITE, DOT_PIXEL_1X1, DRAW_FILL_FULL);
            Paint_DrawString_EN(
                2,
                static_cast<UWORD>(y + text_pad_y),
                trim_text(fields[i].label, 8).c_str(),
                font,
                BLACK,
                WHITE);
            Paint_DrawRectangle(value_x, y, 127, static_cast<UWORD>(y + row_h - 1), WHITE, DOT_PIXEL_1X1, DRAW_FILL_EMPTY);
            Paint_DrawString_EN(
                static_cast<UWORD>(value_x + 2U),
                static_cast<UWORD>(y + text_pad_y),
                trim_text(fields[i].value, compact ? 12U : 13U).c_str(),
                font,
                WHITE,
                BLACK);
            continue;
        }

        if (active) {
            Paint_DrawRectangle(0, y, 127, static_cast<UWORD>(y + row_h - 1), WHITE, DOT_PIXEL_1X1, DRAW_FILL_FULL);
        }

        // Navigation keeps the inline label/value layout; only editing splits the row.
        const std::string prefix = fields[i].label + ": ";
        const std::size_t value_chars = max_chars - std::min(prefix.size(), max_chars);
        const std::string line = prefix + (active
            ? scroll_text_window(fields[i].value, value_chars, render_count)
            : fields[i].value);
        Paint_DrawString_EN(
            2,
            static_cast<UWORD>(y + text_pad_y),
            trim_text(line, max_chars).c_str(),
            font,
            active ? BLACK : WHITE,
            active ? WHITE : BLACK);
    }
}

std::size_t scroll_start_index(const std::uint32_t offset, const std::size_t total, const std::size_t visible) {
    if (total <= visible) {
        return 0;
    }
    return std::min<std::size_t>(static_cast<std::size_t>(offset), total - visible);
}

const SequencerTrackSummary* find_focused_track(const UiSnapshot& snapshot) {
    if (!snapshot.sequencer.song.available || snapshot.sequencer.song.tracks.empty()) {
        return nullptr;
    }

    if (!snapshot.sequencer.song.active_track_id.empty()) {
        for (const auto& track : snapshot.sequencer.song.tracks) {
            if (track.id == snapshot.sequencer.song.active_track_id) {
                return &track;
            }
        }
    }

    const auto& out_endpoint = snapshot.sequencer.midi_out_endpoint_id;
    const auto out_ch = snapshot.sequencer.midi_out_channel.value_or(-1);
    if (!out_endpoint.empty()) {
        for (const auto& track : snapshot.sequencer.song.tracks) {
            if (track.midi_out_endpoint_id == out_endpoint && (out_ch <= 0 || track.midi_channel_out == out_ch)) {
                return &track;
            }
        }
    }

    const auto& in_endpoint = snapshot.sequencer.midi_in_endpoint_id;
    const auto in_ch = snapshot.sequencer.midi_in_channel.value_or(-1);
    if (!in_endpoint.empty()) {
        for (const auto& track : snapshot.sequencer.song.tracks) {
            if ((track.midi_in_endpoint_id == "any" || track.midi_in_endpoint_id == in_endpoint) &&
                (in_ch <= 0 || track.midi_channel_in == in_ch)) {
                return &track;
            }
        }
    }

    return &snapshot.sequencer.song.tracks.front();
}

void draw_song_page(const UiSnapshot& snapshot, const std::string& /*layout*/) {
    const bool tracks_variant =
        snapshot.page_variant == "tracks" ||
        snapshot.page_variant == "song_tracks";

    const std::string title = snapshot.sequencer.song.available && !snapshot.sequencer.song.title.empty()
        ? snapshot.sequencer.song.title
        : snapshot.page_title;
    Paint_DrawString_EN(0, 0, trim_text(title, 18).c_str(), &Font12, WHITE, BLACK);
    Paint_DrawLine(0, 16, 127, 16, WHITE, DOT_PIXEL_1X1, LINE_STYLE_SOLID);

    if (!tracks_variant) {
        char bpm_value[24];
        char length_value[24];
        char signature_value[24];
        std::snprintf(bpm_value, sizeof(bpm_value), "%.0f BPM", snapshot.sequencer.bpm.value_or(120.0));
        std::snprintf(length_value, sizeof(length_value), "%u bars", snapshot.sequencer.bars_total.value_or(8U));
        std::snprintf(
            signature_value,
            sizeof(signature_value),
            "%u/%u",
            snapshot.sequencer.beats_per_bar.value_or(4U),
            snapshot.sequencer.beat_unit.value_or(4U));

        std::vector<DisplayField> fields {
            DisplayField {"Tempo", bpm_value},
            DisplayField {"Length", length_value},
            DisplayField {"Signature", signature_value},
            DisplayField {"Count In", display_checkbox(snapshot.sequencer.count_in_enabled)},
            DisplayField {"Count In Bars", std::to_string(snapshot.sequencer.count_in_bars)},
        };
        const std::size_t selected = fields.empty()
            ? 0U
            : static_cast<std::size_t>(snapshot.sequencer.presentation.focus_index % fields.size());
        draw_editable_field_rows(
            fields,
            selected,
            snapshot.focus_visible,
            snapshot.sequencer.presentation.editing && !snapshot.sequencer.presentation.list_editor.active,
            false,
            58U,
            snapshot.render_count);
        return;
    }

    if (!snapshot.sequencer.song.available) {
        Paint_DrawString_EN(0, 28, "No tracks", &Font12, WHITE, BLACK);
        return;
    }

    sFONT* row_font = snapshot.display_width == 128 && snapshot.display_height == 128 ? &Font12 : &Font8;
    const std::size_t max_rows = 7;
    const std::size_t track_count = snapshot.sequencer.song.tracks.size();
    const std::size_t item_count = track_count + 1U;
    std::size_t selected = snapshot.focus_visible
        ? std::min<std::size_t>(snapshot.sequencer.presentation.focus_index, track_count) : 0U;
    if (snapshot.focus_visible && selected < track_count && !snapshot.sequencer.song.active_track_id.empty()) {
        for (std::size_t i = 0; i < snapshot.sequencer.song.tracks.size(); ++i) {
            if (snapshot.sequencer.song.tracks[i].id == snapshot.sequencer.song.active_track_id) {
                selected = i;
                break;
            }
        }
    }
    const std::size_t first = scroll_start_index(static_cast<std::uint32_t>(selected), item_count, max_rows);
    if (snapshot.focus_visible && item_count > max_rows) {
        char pos[32];
        std::snprintf(pos, sizeof(pos), "%zu/%zu", selected + 1U, item_count);
        Paint_DrawString_EN(94, 3, pos, &Font8, WHITE, BLACK);
    }
    for (std::size_t row = 0; row < max_rows && first + row < item_count; ++row) {
        const bool active = snapshot.focus_visible && first + row == selected;
        const int y = 20 + static_cast<int>(row * 15);
        if (first + row == track_count) {
            if (active) {
                Paint_DrawRectangle(0, static_cast<UWORD>(y - 1), 127, static_cast<UWORD>(y + std::max<int>(11, row_font->Height)),
                                    WHITE, DOT_PIXEL_1X1, DRAW_FILL_FULL);
            }
            Paint_DrawString_EN(static_cast<UWORD>((128 - 9 * row_font->Width) / 2), static_cast<UWORD>(y),
                                "Add Track", row_font, active ? BLACK : WHITE, active ? WHITE : BLACK);
            if (!active) {
                Paint_DrawRectangle(0, static_cast<UWORD>(y - 1), 127, static_cast<UWORD>(y + std::max<int>(11, row_font->Height)),
                                    WHITE, DOT_PIXEL_1X1, DRAW_FILL_EMPTY);
            }
            continue;
        }
        const auto& track = snapshot.sequencer.song.tracks[first + row];
        if (active) {
            Paint_DrawRectangle(0, static_cast<UWORD>(y - 1), 127, static_cast<UWORD>(y + std::max<int>(11, row_font->Height)), WHITE, DOT_PIXEL_1X1, DRAW_FILL_FULL);
        }

        const std::string name = trim_text(track.name.empty() ? track.id : track.name, chars_for_width(100U, *row_font));
        Paint_DrawString_EN(2, static_cast<UWORD>(y), name.c_str(), row_font, active ? BLACK : WHITE, active ? WHITE : BLACK);
        Paint_DrawString_EN(104, static_cast<UWORD>(y), track.muted ? "[M]" : "[ ]", row_font, active ? BLACK : WHITE, active ? WHITE : BLACK);
    }
}

void draw_track_page(const UiSnapshot& snapshot, const std::string& layout) {
    const auto* track = find_focused_track(snapshot);
    const std::string fallback_title = snapshot.page_title.empty() ? std::string {"Track"} : snapshot.page_title;
    const std::string track_title = track != nullptr
        ? (track->name.empty() ? track->id : track->name)
        : fallback_title;

    Paint_DrawString_EN(0, 0, trim_text(track_title, 18).c_str(), &Font12, WHITE, BLACK);
    Paint_DrawLine(0, 16, 127, 16, WHITE, DOT_PIXEL_1X1, LINE_STYLE_SOLID);

    const bool controller_lanes_variant =
        snapshot.page_variant == "controller_lanes" ||
        snapshot.page_variant == "track_controller_lanes";
    if (controller_lanes_variant) {
        if (track == nullptr || track->controller_lanes.empty()) {
            Paint_DrawString_EN(0, 28, "No CC lanes", &Font12, WHITE, BLACK);
            return;
        }

        const auto& lanes = track->controller_lanes;
        sFONT* row_font = snapshot.display_width == 128 && snapshot.display_height == 128 ? &Font12 : &Font8;
        const std::size_t max_rows = layout == "compact" || snapshot.display_height <= 64 ? 3U : 7U;
        const std::size_t selected = snapshot.focus_visible
            ? static_cast<std::size_t>(snapshot.sequencer.presentation.focus_index % lanes.size()) : 0U;
        const std::size_t first = scroll_start_index(static_cast<std::uint32_t>(selected), lanes.size(), max_rows);
        if (snapshot.focus_visible && lanes.size() > max_rows) {
            char pos[32];
            std::snprintf(pos, sizeof(pos), "%zu/%zu", selected + 1U, lanes.size());
            Paint_DrawString_EN(94, 3, pos, &Font8, WHITE, BLACK);
        }

        for (std::size_t row = 0; row < max_rows && first + row < lanes.size(); ++row) {
            const auto& lane = lanes[first + row];
            const bool active = snapshot.focus_visible && first + row == selected;
            const int y = 20 + static_cast<int>(row * 15);
            if (active) {
                Paint_DrawRectangle(0, static_cast<UWORD>(y - 1), 127, static_cast<UWORD>(y + std::max<int>(11, row_font->Height)), WHITE, DOT_PIXEL_1X1, DRAW_FILL_FULL);
            }

            const std::string count = std::to_string(lane.event_count);
            const UWORD count_x = static_cast<UWORD>(100U - count.size() * row_font->Width);
            const std::string label = trim_text(lane.label.empty() ? lane.key : lane.label, chars_for_width(count_x - 4U, *row_font));
            Paint_DrawString_EN(2, static_cast<UWORD>(y), label.c_str(), row_font, active ? BLACK : WHITE, active ? WHITE : BLACK);
            Paint_DrawString_EN(count_x, static_cast<UWORD>(y), count.c_str(), row_font, active ? BLACK : WHITE, active ? WHITE : BLACK);
            Paint_DrawString_EN(104, static_cast<UWORD>(y), lane.muted ? "[M]" : "[ ]", row_font, active ? BLACK : WHITE, active ? WHITE : BLACK);
        }
        return;
    }

    std::string midi_in = "-";
    std::string midi_out = "-";
    std::string midi_in_label;
    std::string midi_out_label;
    int ch_in = -1;
    int ch_out = -1;
    bool send_sync_enabled = false;
    std::uint32_t send_sync_ppqn = 24;
    if (track != nullptr) {
        midi_in = track->midi_in_endpoint_id.empty() ? "-" : track->midi_in_endpoint_id;
        midi_out = track->midi_out_endpoint_id.empty() ? "-" : track->midi_out_endpoint_id;
        midi_in_label = track->midi_in_label;
        midi_out_label = track->midi_out_label;
        ch_in = track->midi_channel_in;
        ch_out = track->midi_channel_out;
        send_sync_enabled = track->send_sync_enabled;
        send_sync_ppqn = track->send_sync_ppqn;
    } else {
        if (!snapshot.sequencer.midi_in_endpoint_id.empty()) midi_in = snapshot.sequencer.midi_in_endpoint_id;
        if (!snapshot.sequencer.midi_out_endpoint_id.empty()) midi_out = snapshot.sequencer.midi_out_endpoint_id;
        ch_in = snapshot.sequencer.midi_in_channel.value_or(-1);
        ch_out = snapshot.sequencer.midi_out_channel.value_or(-1);
    }

    std::vector<DisplayField> fields {
        DisplayField {"In", display_midi_port(midi_in, midi_in_label)},
        DisplayField {"Out", display_midi_port(midi_out, midi_out_label)},
        DisplayField {"Ch In", display_midi_channel(ch_in)},
        DisplayField {"Ch Out", display_midi_channel(ch_out)},
        DisplayField {"Send sync", display_checkbox(send_sync_enabled)},
        DisplayField {"PPQN", std::to_string(send_sync_ppqn)},
    };

    const bool compact = layout == "compact" || snapshot.display_height <= 64;
    const std::size_t selected = fields.empty()
        ? 0U
        : static_cast<std::size_t>(snapshot.sequencer.presentation.focus_index % fields.size());
    draw_editable_field_rows(
        fields,
        selected,
        snapshot.focus_visible,
        snapshot.sequencer.presentation.editing && !snapshot.sequencer.presentation.list_editor.active,
        compact,
        compact ? 34U : 45U,
        snapshot.render_count);
}

void draw_settings_page(const UiSnapshot& snapshot, const std::string& layout) {
    if (snapshot.sequencer.presentation.page == "settings.software") {
        const auto width = snapshot.display_width == 0 ? 128U : snapshot.display_width;
        const auto height = snapshot.display_height == 0 ? 128U : snapshot.display_height;
        const bool compact = height <= 64;
        sFONT* font = compact ? &Font8 : &Font12;
        const auto chars = chars_for_width(static_cast<UWORD>(width), *font);
        Paint_DrawString_EN(0, 0, "Software info", font, WHITE, BLACK);
        const auto top = compact ? 10U : 20U;
        const auto row_height = compact ? 10U : 18U;
        const auto visible = std::max<std::size_t>(1U, (height > top ? height - top : 0U) / row_height);
        const auto lines = software_info_lines(snapshot.software_info);
        const auto first = std::min<std::size_t>(snapshot.sequencer.presentation.focus_index,
            lines.size() > visible ? lines.size() - visible : 0U);
        for (std::size_t row = 0; row < visible && first + row < lines.size(); ++row) {
            const auto text = scroll_text_window(lines[first + row], chars, snapshot.render_count);
            Paint_DrawString_EN(0, static_cast<UWORD>(top + row * row_height), text.c_str(), font, WHITE, BLACK);
        }
        return;
    }
    if (layout == "compact") {
        Paint_DrawString_EN(0, 0, "Settings", &Font8, WHITE, BLACK);
        const std::string clock = snapshot.sequencer.clock_source.empty() ? "internal" : snapshot.sequencer.clock_source;
        Paint_DrawString_EN(0, 12, trim_text(display_clock_source(clock), 16).c_str(), &Font8, WHITE, BLACK);
        return;
    }

    Paint_DrawString_EN(0, 0, "Settings", &Font12, WHITE, BLACK);
    Paint_DrawLine(0, 16, 127, 16, WHITE, DOT_PIXEL_1X1, LINE_STYLE_SOLID);

    const std::string clock = snapshot.sequencer.clock_source.empty() ? "internal" : snapshot.sequencer.clock_source;
    const std::string midi_source = snapshot.sequencer.clock_midi_source.empty() ? "any" : snapshot.sequencer.clock_midi_source;
    char ppqn_value[16];
    std::snprintf(ppqn_value, sizeof(ppqn_value), "%u", snapshot.sequencer.clock_input_ppqn.value_or(16U));
    const std::string loop_quantize = snapshot.sequencer.loop_quantize.empty() ? "1/16" : snapshot.sequencer.loop_quantize;

    std::vector<DisplayField> fields {
        DisplayField {"Clock", display_clock_source(clock)},
        DisplayField {"MIDI", display_clock_midi_source(midi_source)},
        DisplayField {"PPQN", ppqn_value},
        DisplayField {"Loop Q", loop_quantize},
        DisplayField {"Sound", display_audio_device(snapshot.sequencer.metronome_alsa_device)},
    };

    const bool compact = snapshot.display_height <= 64;
    const std::size_t selected = fields.empty()
        ? 0U
        : static_cast<std::size_t>(snapshot.sequencer.presentation.focus_index % fields.size());
    draw_editable_field_rows(
        fields,
        selected,
        snapshot.focus_visible,
        snapshot.sequencer.presentation.editing && !snapshot.sequencer.presentation.list_editor.active,
        compact,
        compact ? 40U : 50U,
        snapshot.render_count);
}

void draw_recording_page(const UiSnapshot& snapshot, const std::string& /*layout*/) {
    const int width = snapshot.display_width == 0 ? 128 : snapshot.display_width;
    const int height = snapshot.display_height == 0 ? 128 : snapshot.display_height;
    const bool compact = height <= 64 || width <= 96;
    const bool minimal = height <= 32;
    sFONT* font = compact ? &Font8 : &Font12;
    const auto text_chars = chars_for_width(static_cast<UWORD>(std::max(1, width - 4)), *font);
    const auto* track = find_focused_track(snapshot);
    const std::string title = track ? (track->name.empty() ? track->id : track->name)
                                    : (snapshot.sequencer.song.active_track_id.empty() ? "Track" : snapshot.sequencer.song.active_track_id);
    const std::string badge = snapshot.sequencer.count_in_active ? "PRE" : "REC";
    const int badge_x = width - 3 * Font8.Width - 2;
    Paint_DrawString_EN(0, 0, trim_text(title, chars_for_width(static_cast<UWORD>(std::max(1, badge_x - 3)), *font)).c_str(), font, WHITE, BLACK);
    Paint_DrawString_EN(badge_x, compact ? 0 : 2, badge.c_str(), &Font8, WHITE, BLACK);
    if (!minimal) {
        const int separator_y = compact ? 12 : 16;
        Paint_DrawLine(0, separator_y, width - 1, separator_y, WHITE, DOT_PIXEL_1X1, LINE_STYLE_SOLID);
    }

    const auto bar = snapshot.sequencer.bar.value_or(1U);
    const auto bars = snapshot.sequencer.count_in_active ? snapshot.sequencer.count_in_bars
                                                       : snapshot.sequencer.bars_total.value_or(1U);
    const auto beat = snapshot.sequencer.beat.value_or(1U);
    const auto beats = snapshot.sequencer.beats_per_bar.value_or(4U);
    char bpm[24];
    std::snprintf(bpm, sizeof(bpm), "BPM: %.0f", snapshot.sequencer.bpm.value_or(120.0));
    std::vector<std::string> rows;
    if (minimal) {
        rows.push_back("Bar:" + std::to_string(bar) + " Beat:" + std::to_string(beat));
    } else {
        rows.push_back("Bar: " + std::to_string(bar) + "/" + std::to_string(bars));
        rows.push_back("Beat: " + std::to_string(beat) + "/" + std::to_string(beats));
    }
    rows.push_back(bpm);
    rows.push_back(std::string(compact ? "Metro: " : "Metronome: ") + display_checkbox(snapshot.sequencer.metronome_enabled));
    const int y0 = minimal ? 8 : (compact ? 17 : 24);
    const int row_h = minimal ? 8 : (compact ? 11 : 18);
    for (std::size_t row = 0; row < rows.size(); ++row) {
        const int y = y0 + static_cast<int>(row) * row_h;
        // Position and tempo are informational; the only selectable field is the checkbox.
        const bool selected = snapshot.focus_visible && row + 1U == rows.size() &&
            snapshot.sequencer.presentation.page == "recording.main";
        if (selected) Paint_DrawRectangle(0, y, width - 1, y + row_h - 1, WHITE, DOT_PIXEL_1X1, DRAW_FILL_FULL);
        Paint_DrawString_EN(2, y + (minimal ? 0 : 1), trim_text(rows[row], text_chars).c_str(), font,
                            selected ? BLACK : WHITE, selected ? WHITE : BLACK);
    }
    const int footer_y = y0 + static_cast<int>(rows.size()) * row_h + 6;
    if (footer_y + Font8.Height <= height) {
        const auto quantize = snapshot.sequencer.recording_quantize.empty() ? "off" : snapshot.sequencer.recording_quantize;
        const auto footer = std::string(snapshot.sequencer.count_in_active ? "Count-in Q:" : "Q: ") + quantize;
        Paint_DrawString_EN(2, footer_y, trim_text(footer, chars_for_width(width - 4, Font8)).c_str(), &Font8, WHITE, BLACK);
    }
}

void draw_playback_details_page(const UiSnapshot& snapshot, const std::string& layout) {
    if (layout == "compact") {
        Paint_DrawString_EN(0, 0, "REC", &Font8, WHITE, BLACK);
        Paint_DrawString_EN(0, 12, snapshot.last_midi.available ? snapshot.last_midi.bytes_hex.c_str() : "NO MIDI", &Font8, WHITE, BLACK);
        return;
    }

    const int clip_index = snapshot.sequencer.active_clip_index.has_value() && *snapshot.sequencer.active_clip_index > 0
                               ? static_cast<int>(*snapshot.sequencer.active_clip_index)
                               : clip_index_from_active_pattern(snapshot.sequencer.active_pattern);

    const auto status_byte = snapshot.last_midi.available ? parse_first_hex_byte(snapshot.last_midi.bytes_hex) : std::nullopt;
    const int midi_ch = status_byte.has_value() ? midi_channel_from_status(*status_byte) : -1;

    // Prefer sequencer-derived musical position when available; otherwise fall back to prototype mapping.
    const std::uint64_t tick = snapshot.sequencer.tick.value_or(0);
    const std::uint32_t step = snapshot.sequencer.active_step.value_or(static_cast<std::uint32_t>(tick % 16ULL));

    const std::uint32_t bar = snapshot.sequencer.bar.value_or(static_cast<std::uint32_t>((tick / 16ULL) + 1ULL));
    const std::uint32_t bars_total = snapshot.sequencer.bars_total.value_or(8U);
    const std::uint32_t beat = snapshot.sequencer.beat.value_or(static_cast<std::uint32_t>((step / 4U) + 1U));
    const std::uint32_t beats_per_bar = snapshot.sequencer.beats_per_bar.value_or(4U);

    char clip_line[32];
    char in_line[48];
    char out_line[48];
    char bar_line[32];
    char beat_line[32];

    std::snprintf(clip_line, sizeof(clip_line), "Clip %d", clip_index);

    const std::string in_endpoint = snapshot.sequencer.midi_in_endpoint_id;
    const int in_ch = snapshot.sequencer.midi_in_channel.value_or(-1);
    if (!in_endpoint.empty()) {
        if (in_ch > 0) {
            std::snprintf(in_line, sizeof(in_line), "IN  %s CH%d", trim_text(in_endpoint, 12).c_str(), in_ch);
        } else {
            std::snprintf(in_line, sizeof(in_line), "IN  %s", trim_text(in_endpoint, 16).c_str());
        }
    } else if (snapshot.last_midi.available) {
        if (midi_ch > 0) {
            std::snprintf(in_line, sizeof(in_line), "IN  %s CH%d", trim_text(snapshot.last_midi.endpoint_id, 12).c_str(), midi_ch);
        } else {
            std::snprintf(in_line, sizeof(in_line), "IN  %s", trim_text(snapshot.last_midi.endpoint_id, 16).c_str());
        }
    } else {
        std::snprintf(in_line, sizeof(in_line), "IN  ---");
    }

    const std::string out_endpoint = snapshot.sequencer.midi_out_endpoint_id;
    const int out_ch = snapshot.sequencer.midi_out_channel.value_or(-1);
    if (!out_endpoint.empty()) {
        if (out_ch > 0) {
            std::snprintf(out_line, sizeof(out_line), "OUT %s CH%d", trim_text(out_endpoint, 12).c_str(), out_ch);
        } else {
            std::snprintf(out_line, sizeof(out_line), "OUT %s", trim_text(out_endpoint, 16).c_str());
        }
    } else {
        std::snprintf(out_line, sizeof(out_line), "OUT ---");
    }

    std::snprintf(bar_line, sizeof(bar_line), "Bar: %u/%u", bar, bars_total);
    std::snprintf(beat_line, sizeof(beat_line), "Beat: %u/%u", beat, beats_per_bar);

    Paint_DrawString_EN(0, 0, snapshot.page_title.c_str(), &Font12, WHITE, BLACK);
    Paint_DrawString_EN(0, 18, clip_line, &Font16, WHITE, BLACK);
    Paint_DrawString_EN(0, 44, in_line, &Font12, WHITE, BLACK);
    Paint_DrawString_EN(0, 60, out_line, &Font12, WHITE, BLACK);
    Paint_DrawString_EN(0, 84, bar_line, &Font16, WHITE, BLACK);
    Paint_DrawString_EN(0, 108, beat_line, &Font16, WHITE, BLACK);
}

void draw_playing_page(const UiSnapshot& snapshot, const std::string& layout) {
    if (layout == "compact") {
        Paint_DrawString_EN(0, 0, "PLAY", &Font8, WHITE, BLACK);
        Paint_DrawString_EN(0, 12, snapshot.last_midi.available ? snapshot.last_midi.bytes_hex.c_str() : "NO MIDI", &Font8, WHITE, BLACK);
        return;
    }
    draw_playback_details_page(snapshot, layout);
}

void draw_midi_page(const UiSnapshot& snapshot, const std::string& layout) {
    if (layout == "compact") {
        char line1[48];
        char line2[48];
        std::snprintf(line1, sizeof(line1), "%s", snapshot.page_title.c_str());
        std::snprintf(line2, sizeof(line2), "%s", snapshot.last_midi.available ? snapshot.last_midi.bytes_hex.c_str() : "NO MIDI");
        Paint_DrawString_EN(0, 0, line1, &Font8, WHITE, BLACK);
        Paint_DrawString_EN(0, 12, line2, &Font8, WHITE, BLACK);
        return;
    }

    char line1[64];
    char line2[64];
    std::snprintf(line1, sizeof(line1), "%s", trim_text(snapshot.last_midi.endpoint_id, 20).c_str());
    std::snprintf(line2, sizeof(line2), "%s", snapshot.last_midi.available ? snapshot.last_midi.bytes_hex.c_str() : "NO MIDI");
    Paint_DrawString_EN(0, 0, snapshot.page_title.c_str(), &Font12, WHITE, BLACK);
    Paint_DrawString_EN(0, 20, line1, &Font16, WHITE, BLACK);
    Paint_DrawString_EN(0, 44, line2, &Font12, WHITE, BLACK);
}

void draw_transport_page(const UiSnapshot& snapshot, const std::string& layout) {
    if (layout == "compact") {
        char line1[48];
        char line2[48];
        std::snprintf(line1, sizeof(line1), "%s", snapshot.page_title.c_str());
        std::snprintf(line2, sizeof(line2), "%s", snapshot.sequencer.reachable ? snapshot.sequencer.summary.c_str() : "SEQ OFF");
        Paint_DrawString_EN(0, 0, line1, &Font8, WHITE, BLACK);
        Paint_DrawString_EN(0, 12, line2, &Font8, WHITE, BLACK);
        return;
    }

    char line1[64];
    char line2[64];
    char line3[64];
    std::snprintf(line1, sizeof(line1), "%s", snapshot.sequencer.reachable ? "Sequencer online" : "Sequencer offline");
    std::snprintf(line2, sizeof(line2), "%s", snapshot.sequencer.summary.c_str());
    std::snprintf(line3, sizeof(line3), "Last MIDI: %s", snapshot.last_midi.available ? snapshot.last_midi.bytes_hex.c_str() : "idle");
    waveshare_display_draw_status(snapshot.page_title.c_str(), line1, line2, line3);
}

void draw_boot_page(const UiSnapshot& snapshot, const std::string& layout) {
    if (draw_monochrome_bmp(snapshot)) {
        spdlog::debug("boot bmp drawn display={} path={}", snapshot.display_id, snapshot.page_image_path);
        return;
    }

    if (layout == "compact") {
        Paint_DrawString_EN(0, 0, "Raptor UI", &Font8, WHITE, BLACK);
        Paint_DrawString_EN(0, 12, snapshot.display_id.c_str(), &Font8, WHITE, BLACK);
        return;
    }

    char line1[64];
    char line2[64];
    char line3[64];
    std::snprintf(line1, sizeof(line1), "Display %s", snapshot.display_id.c_str());
    std::snprintf(line2, sizeof(line2), "%s", snapshot.display_model.c_str());
    std::snprintf(line3, sizeof(line3), "%s", snapshot.sequencer.reachable ? "ready" : "waiting for sequencer");
    waveshare_display_draw_status(snapshot.page_title.c_str(), line1, line2, line3);
}

void draw_chords_page(const UiSnapshot& snapshot, const std::string& layout) {
    const int width = static_cast<int>(snapshot.display_width == 0 ? 128 : snapshot.display_width);
    const int height = static_cast<int>(snapshot.display_height == 0 ? 128 : snapshot.display_height);
    const bool compact = layout == "compact" || height <= 64;
    const std::string title = "Chords pad";
    char octave_label[16];
    std::snprintf(
        octave_label,
        sizeof(octave_label),
        "Oct %u",
        static_cast<unsigned int>(snapshot.sequencer.chord_pad_right_hand_octave));

    if (compact) {
        Paint_DrawString_EN(0, 0, title.c_str(), &Font8, WHITE, BLACK);
        Paint_DrawString_EN(static_cast<UWORD>(std::max(0, width - 32)), 0, octave_label, &Font8, WHITE, BLACK);
    } else {
        Paint_DrawString_EN(0, 0, title.c_str(), &Font12, WHITE, BLACK);
        Paint_DrawString_EN(static_cast<UWORD>(std::max(0, width - 32)), 3, octave_label, &Font8, WHITE, BLACK);
        Paint_DrawLine(0, 16, static_cast<UWORD>(std::max(0, width - 1)), 16, WHITE, DOT_PIXEL_1X1, LINE_STYLE_SOLID);
    }

    const int margin = compact ? 2 : 7;
    const int gap = compact ? 2 : 5;
    const int grid_top_min = compact ? 12 : 25;
    const int available_width = std::max(1, width - (margin * 2));
    const int available_height = std::max(1, height - grid_top_min - margin);
    const int cell_by_width = (available_width - (gap * 3)) / 4;
    const int cell_by_height = (available_height - gap) / 2;
    const int cell = std::max(4, std::min(cell_by_width, cell_by_height));
    const int grid_width = (cell * 4) + (gap * 3);
    const int grid_height = (cell * 2) + gap;
    const int grid_x = std::max(0, (width - grid_width) / 2);
    const int grid_y = std::max(grid_top_min, grid_top_min + ((available_height - grid_height) / 2));

    for (int index = 0; index < 8; ++index) {
        const int row = index / 4;
        const int col = index % 4;
        const int x = grid_x + (col * (cell + gap));
        const int y = grid_y + (row * (cell + gap));
        const bool pressed =
            static_cast<std::size_t>(index) < snapshot.sequencer.chord_pad_pressed.size() &&
            snapshot.sequencer.chord_pad_pressed[static_cast<std::size_t>(index)];

        Paint_DrawRectangle(
            static_cast<UWORD>(x),
            static_cast<UWORD>(y),
            static_cast<UWORD>(std::min(width - 1, x + cell - 1)),
            static_cast<UWORD>(std::min(height - 1, y + cell - 1)),
            WHITE,
            DOT_PIXEL_1X1,
            pressed ? DRAW_FILL_FULL : DRAW_FILL_EMPTY);
    }
}

void draw_count_in_popup(const UiSnapshot& snapshot) {
    if (snapshot.page_type != "recording") return;
    const auto remaining = count_in_beats_remaining(snapshot.sequencer);
    if (!remaining) return;

    const int width = snapshot.display_width == 0 ? 128 : snapshot.display_width;
    const int height = snapshot.display_height == 0 ? 128 : snapshot.display_height;
    const bool minimal = height <= 32;
    const int padding = minimal ? 2 : 6;
    const int popup_w = std::min(width - 4, 112);
    const int popup_h = std::min(height - 2, height <= 64 ? 56 : 80);
    const int x0 = (width - popup_w) / 2;
    const int y0 = (height - popup_h) / 2;
    sFONT* title_font = minimal || popup_w < 80 ? &Font8 : &Font12;
    const int number_y0 = y0 + padding + title_font->Height + (minimal ? 1 : 8);
    const int number_height = y0 + popup_h - padding - number_y0;
    const std::string number = std::to_string(*remaining);
    sFONT* number_font = &Font8;
    for (auto* candidate : {&Font24, &Font20, &Font16, &Font12, &Font8}) {
        if (candidate->Height <= number_height &&
            number.size() * candidate->Width <= static_cast<std::size_t>(popup_w - 2 * padding)) {
            number_font = candidate;
            break;
        }
    }

    Paint_DrawRectangle(x0, y0, x0 + popup_w - 1, y0 + popup_h - 1, BLACK, DOT_PIXEL_1X1, DRAW_FILL_FULL);
    Paint_DrawRectangle(x0, y0, x0 + popup_w - 1, y0 + popup_h - 1, WHITE, DOT_PIXEL_1X1, DRAW_FILL_EMPTY);
    Paint_DrawString_EN(x0 + (popup_w - 8 * title_font->Width) / 2, y0 + padding,
                        "Count-in", title_font, WHITE, BLACK);
    Paint_DrawString_EN(x0 + (popup_w - static_cast<int>(number.size() * number_font->Width)) / 2,
                        number_y0 + (number_height - number_font->Height) / 2,
                        number.c_str(), number_font, WHITE, BLACK);
}

void draw_list_editor_popup(const UiSnapshot& snapshot) {
    const auto& presentation = snapshot.sequencer.presentation;
    const auto& editor = presentation.list_editor;
    if (!presentation.editing || !editor.active || presentation.confirmation.active) return;

    const int width = snapshot.display_width == 0 ? 128 : snapshot.display_width;
    const int height = snapshot.display_height == 0 ? 128 : snapshot.display_height;
    const bool compact = height <= 64;
    const bool minimal = height <= 32;
    sFONT* font = compact ? &Font8 : &Font12;
    const int padding = minimal ? 0 : 4;
    const int row_h = minimal ? 8 : (compact ? 11 : 18);
    const int title_h = minimal ? 8 : (compact ? 13 : 20);
    const int popup_h = (padding * 2) + title_h + (row_h * 3);
    const int x0 = width <= 96 ? 2 : 6;
    const int x1 = width - x0 - 1;
    const int y0 = std::max(0, (height - popup_h) / 2);
    const int y1 = std::min(height - 1, y0 + popup_h - 1);
    const int text_x = x0 + padding + (minimal ? 0 : 2);
    const auto visible_chars = chars_for_width(static_cast<UWORD>(std::max(1, x1 - text_x - padding + 1)), *font);

    Paint_DrawRectangle(x0, y0, x1, y1, BLACK, DOT_PIXEL_1X1, DRAW_FILL_FULL);
    if (!minimal) {
        Paint_DrawRectangle(x0, y0, x1, y1, WHITE, DOT_PIXEL_1X1, DRAW_FILL_EMPTY);
        Paint_DrawLine(x0 + padding, y0 + padding + title_h - 2, x1 - padding,
                       y0 + padding + title_h - 2, WHITE, DOT_PIXEL_1X1, LINE_STYLE_SOLID);
    }
    Paint_DrawString_EN(text_x, y0 + padding, trim_text(editor.title, visible_chars).c_str(), font, WHITE, BLACK);

    if (editor.options.empty()) {
        Paint_DrawString_EN(text_x, y0 + padding + title_h + row_h,
                            trim_text("No options", visible_chars).c_str(), font, WHITE, BLACK);
        return;
    }
    const std::size_t selected = std::min<std::size_t>(editor.selected_index, editor.options.size() - 1U);
    const std::size_t first = std::min(selected > 0 ? selected - 1U : 0U,
                                      editor.options.size() > 3U ? editor.options.size() - 3U : 0U);
    for (std::size_t row = 0; row < 3U && first + row < editor.options.size(); ++row) {
        const bool active = first + row == selected;
        const int y = y0 + padding + title_h + static_cast<int>(row) * row_h;
        if (active) {
            Paint_DrawRectangle(x0 + padding, y, x1 - padding, y + row_h - 1,
                                WHITE, DOT_PIXEL_1X1, DRAW_FILL_FULL);
        }
        const auto& option = editor.options[first + row];
        const auto& label = option.label.empty() ? option.value : option.label;
        const auto text = active ? scroll_text_window(label, visible_chars, snapshot.render_count)
                                 : trim_text(label, visible_chars);
        Paint_DrawString_EN(text_x, y + (row_h - font->Height) / 2, text.c_str(), font,
                            active ? BLACK : WHITE, active ? WHITE : BLACK);
    }
}

void draw_confirmation_button(const int x,
                              const int y,
                              const int w,
                              const int h,
                              const std::string& label,
                              const bool selected) {
    const UWORD fg = selected ? BLACK : WHITE;
    const UWORD bg = selected ? WHITE : BLACK;
    Paint_DrawRectangle(
        static_cast<UWORD>(x),
        static_cast<UWORD>(y),
        static_cast<UWORD>(x + w),
        static_cast<UWORD>(y + h),
        WHITE,
        DOT_PIXEL_1X1,
        selected ? DRAW_FILL_FULL : DRAW_FILL_EMPTY);
    Paint_DrawString_EN(
        static_cast<UWORD>(x + 4),
        static_cast<UWORD>(y + 4),
        trim_text(label, static_cast<std::size_t>(std::max(1, (w - 8) / 7))).c_str(),
        &Font12,
        fg,
        bg);
}

void draw_confirmation_popup(const UiSnapshot& snapshot) {
    const auto& confirmation = snapshot.sequencer.presentation.confirmation;
    if (!confirmation.active) {
        return;
    }

    const int x0 = snapshot.display_width <= 96 ? 2 : 6;
    const int display_height = static_cast<int>(snapshot.display_height == 0 ? 128 : snapshot.display_height);
    const bool compact = display_height <= 64;
    const int y0 = compact ? 4 : 16;
    const int x1 = static_cast<int>(snapshot.display_width == 0 ? 128 : snapshot.display_width) - x0 - 1;
    const int y1 = display_height - y0 - 1;

    Paint_DrawRectangle(
        static_cast<UWORD>(x0),
        static_cast<UWORD>(y0),
        static_cast<UWORD>(x1),
        static_cast<UWORD>(y1),
        BLACK,
        DOT_PIXEL_1X1,
        DRAW_FILL_FULL);
    Paint_DrawRectangle(
        static_cast<UWORD>(x0),
        static_cast<UWORD>(y0),
        static_cast<UWORD>(x1),
        static_cast<UWORD>(y1),
        WHITE,
        DOT_PIXEL_1X1,
        DRAW_FILL_EMPTY);

    const std::string title = confirmation.title.empty() ? std::string {"Confirm"} : confirmation.title;
    const std::string message = confirmation.message.empty() ? std::string {"Remove selected item"} : confirmation.message;
    Paint_DrawString_EN(static_cast<UWORD>(x0 + 6), static_cast<UWORD>(y0 + 8), trim_text(title, 16).c_str(), &Font12, WHITE, BLACK);
    Paint_DrawLine(
        static_cast<UWORD>(x0 + 4),
        static_cast<UWORD>(y0 + 24),
        static_cast<UWORD>(x1 - 4),
        static_cast<UWORD>(y0 + 24),
        WHITE,
        DOT_PIXEL_1X1,
        LINE_STYLE_SOLID);
    if (!compact) {
        Paint_DrawString_EN(static_cast<UWORD>(x0 + 6), static_cast<UWORD>(y0 + 34), trim_text(message, 18).c_str(), &Font8, WHITE, BLACK);
    }

    const int button_h = compact ? 14 : 18;
    const int button_gap = compact ? 2 : 4;
    const int button_w = std::max(44, x1 - x0 - 12);
    const int first_button_y = y1 - (button_h * 2) - button_gap - (compact ? 4 : 6);
    const int button_x = x0 + 6;
    draw_confirmation_button(
        button_x,
        first_button_y,
        button_w,
        button_h,
        confirmation.cancel_label.empty() ? "Cancel" : confirmation.cancel_label,
        !confirmation.confirm_selected);
    draw_confirmation_button(
        button_x,
        first_button_y + button_h + button_gap,
        button_w,
        button_h,
        confirmation.confirm_label.empty() ? "Remove" : confirmation.confirm_label,
        confirmation.confirm_selected);
}

void draw_page(const UiSnapshot& snapshot, const std::string& layout) {
    if (snapshot.page_type == "boot") {
        draw_boot_page(snapshot, layout);
    } else if (snapshot.page_type == "song") {
        draw_song_page(snapshot, layout);
    } else if (snapshot.page_type == "track") {
        draw_track_page(snapshot, layout);
    } else if (snapshot.page_type == "settings") {
        draw_settings_page(snapshot, layout);
    } else if (snapshot.page_type == "chords") {
        draw_chords_page(snapshot, layout);
    } else if (snapshot.page_type == "transport") {
        draw_transport_page(snapshot, layout);
    } else if (snapshot.page_type == "midi_monitor") {
        draw_midi_page(snapshot, layout);
    } else if (snapshot.page_type == "playing") {
        draw_playing_page(snapshot, layout);
    } else if (snapshot.page_type == "recording") {
        draw_recording_page(snapshot, layout);
    } else {
        draw_status_page(snapshot, layout);
    }
}

} // namespace

FrameRenderer::FrameRenderer(DisplayConfig config)
    : config_(std::move(config))
    , descriptor_(waveshare_display_get_descriptor(config_.model.c_str())) {
    if (!descriptor_) throw std::runtime_error("Unsupported display model: " + config_.model);
    if (config_.rotation != 0 && config_.rotation != 90 && config_.rotation != 180 && config_.rotation != 270)
        throw std::runtime_error("Display rotation must be 0, 90, 180 or 270");
    layout_ = choose_layout(config_, *descriptor_);
    framebuffer_.resize(framebuffer_bytes(*descriptor_));
}

void FrameRenderer::render(const UiSnapshot& snapshot) {
    waveshare_display_prepare_frame(config_.model.c_str(), framebuffer_.data(), config_.rotation);
    draw_page(snapshot, resolve_page_layout(snapshot, layout_));
    draw_list_editor_popup(snapshot);
    draw_count_in_popup(snapshot);
    draw_confirmation_popup(snapshot);
}

void FrameRenderer::clear() {
    std::fill(framebuffer_.begin(), framebuffer_.end(), 0);
}

std::vector<std::uint8_t> FrameRenderer::grayscale() const {
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(width()) * height());
    for (std::size_t y = 0; y < height(); ++y) {
        for (std::size_t x = 0; x < width(); ++x) {
            if (descriptor_->scale == 16) {
                const auto packed = framebuffer_[y * (width() / 2) + x / 2];
                pixels[y * width() + x] = ((packed >> (x % 2 == 0 ? 4 : 0)) & 0x0f) * 17;
            } else {
                const auto packed = framebuffer_[y * ((width() + 7) / 8) + x / 8];
                pixels[y * width() + x] = (packed & (0x80 >> (x % 8))) ? 255 : 0;
            }
        }
    }
    return pixels;
}

} // namespace raptor::ui
