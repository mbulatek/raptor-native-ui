#pragma once

#include "raptor_ui/config.hpp"
#include "raptor_ui/ipc.hpp"
#include "raptor_ui/waveshare_shim.h"

#include <cstdint>
#include <string>
#include <vector>

namespace raptor::ui {

// Uses the same packed pixel buffer and fonts as the OLED backend. Waveshare's
// Paint state is global, so frames must be rendered sequentially.
class FrameRenderer {
public:
    explicit FrameRenderer(DisplayConfig config);
    void render(const UiSnapshot& snapshot);
    void clear();
    std::uint16_t width() const { return descriptor_->width; }
    std::uint16_t height() const { return descriptor_->height; }
    const std::string& layout() const { return layout_; }
    std::uint8_t* data() { return framebuffer_.data(); }
    std::vector<std::uint8_t> grayscale() const;

private:
    DisplayConfig config_;
    const waveshare_display_descriptor_t* descriptor_;
    std::string layout_;
    std::vector<std::uint8_t> framebuffer_;
};

} // namespace raptor::ui
