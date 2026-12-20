#pragma once

#include "raptor_ui/frame_renderer.hpp"

#include <cstdint>
#include <filesystem>
#include <string>

namespace raptor::ui {

struct PreviewSelection {
    std::string view {"song"};
    std::uint32_t page {1}; // User-facing page numbers start at 1.
    std::string track;
    std::uint32_t selection {0}; // 1-based field/row; 0 hides the focus.
    std::uint32_t edit {0}; // 1-based field; takes precedence over selection.
    std::uint32_t scale {1};
    std::uint64_t frame {0};
};

struct PreviewScene {
    DisplayConfig display;
    UiSnapshot snapshot;
    PreviewSelection selection;
};

PreviewScene load_preview(const std::filesystem::path& path);
UiSnapshot preview_snapshot(const PreviewScene& scene, const FrameRenderer& renderer);
void write_preview_png(const std::filesystem::path& path, const FrameRenderer& renderer, std::uint32_t scale);

} // namespace raptor::ui
