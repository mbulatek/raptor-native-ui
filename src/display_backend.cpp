#include "raptor_ui/display_backend.hpp"
#include "raptor_ui/frame_renderer.hpp"

#include <stdexcept>
#include <utility>
#include <spdlog/spdlog.h>

namespace raptor::ui {
namespace {

class WaveshareDisplayBackend final : public DisplayBackend {
public:
    explicit WaveshareDisplayBackend(DisplayConfig config)
        : config_(std::move(config)), renderer_(config_) {}

    void initialize() override {
        spdlog::debug("display init id={} model={} spi={} speed_hz={}", config_.id, config_.model, config_.hardware.spi_device, config_.hardware.spi_speed_hz);
        spdlog::debug("display init step=apply_hardware id={}", config_.id);
        apply_hardware();
        spdlog::debug("display init step=waveshare_display_initialize begin id={}", config_.id);
        const int rc = waveshare_display_initialize(config_.model.c_str());
        spdlog::debug("display init step=waveshare_display_initialize end id={} rc={}", config_.id, rc);
        if (rc != 0) {
            throw std::runtime_error("Failed to initialize Waveshare display backend");
        }
        spdlog::debug("display init step=clear begin id={}", config_.id);
        clear();
        spdlog::debug("display init step=clear end id={}", config_.id);
    }

    void render(const UiSnapshot& snapshot) override {
        spdlog::trace("display render id={} page_type={}", config_.id, snapshot.page_type);
        apply_hardware();
        if (config_.force_clear_each_frame) {
            spdlog::trace("display render id={} force_clear_each_frame=1", config_.id);
            waveshare_display_clear_panel(config_.model.c_str());
        }
        renderer_.render(snapshot);
        waveshare_display_present(config_.model.c_str(), renderer_.data());
    }

    void clear() override {
        apply_hardware();
        renderer_.clear();
        waveshare_display_clear_panel(config_.model.c_str());
    }

    std::uint16_t width() const override { return renderer_.width(); }
    std::uint16_t height() const override { return renderer_.height(); }
    const std::string& id() const override { return config_.id; }
    const std::string& model() const override { return config_.model; }
    const std::string& layout() const override { return renderer_.layout(); }

private:
    void apply_hardware() const {
        const waveshare_hardware_config_t hw = {
            .gpiochip = config_.hardware.gpiochip,
            .spi_device = config_.hardware.spi_device,
            .spi_channel = config_.hardware.spi_channel,
            .spi_speed_hz = config_.hardware.spi_speed_hz,
            .spi_flags = config_.hardware.spi_flags,
            .cs_gpio = config_.hardware.cs_gpio,
            .reset_gpio = config_.hardware.reset_gpio,
            .dc_gpio = config_.hardware.dc_gpio,
        };
        waveshare_display_set_hardware_config(&hw);
    }

    DisplayConfig config_;
    FrameRenderer renderer_;
};

}  // namespace

std::unique_ptr<DisplayBackend> DisplayBackend::create(const DisplayConfig& config) {
    if (config.driver == "waveshare") {
        return std::make_unique<WaveshareDisplayBackend>(config);
    }
    throw std::runtime_error("Unsupported display driver: " + config.driver);
}

}  // namespace raptor::ui
