#include "raptor_ui/preview.hpp"

#include <charconv>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {
void usage() {
    std::cout << "Usage: raptor-native-ui-render --input scene.yaml --output preview.png [options]\n"
        "  --view song|track|settings|chords|recording\n"
        "  --page N      Page number, starting at 1\n"
        "  --track ID    Active track from the YAML tracks list\n"
        "  --selection N Select field/row N (1-based; 0 or omitted = none)\n"
        "  --edit N      Edit field N (1-based; 0 or omitted = none); overrides selection\n"
        "  --scale N     Integer pixel enlargement (1..16)\n"
        "  --frame N     Fixed animation frame for scrolling text\n"
        "  --list-views  List available pages\n"
        "Options override the YAML render section. No hardware or engine connection is used.\n";
}

std::uint32_t number(const std::string& value, const std::string& option) {
    std::uint32_t result = 0;
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), result);
    if (error != std::errc{} || end != value.data() + value.size())
        throw std::runtime_error(option + " requires a nonnegative integer");
    return result;
}
} // namespace

int main(int argc, char** argv) {
    try {
        std::map<std::string, std::string> options;
        for (int i = 1; i < argc; ++i) {
            const std::string option = argv[i];
            if (option == "--help" || option == "-h") { usage(); return 0; }
            if (option == "--list-views") {
                std::cout << "song:     1 song.overview, 2 song.tracks\n"
                    "track:    1 track.parameters, 2 track.controllers\n"
                    "settings: 1 settings.main, 2 settings.software\n"
                    "chords:   1 chords.pads\nrecording: 1 recording.main\n";
                return 0;
            }
            if (option != "--input" && option != "--output" && option != "--view" && option != "--page" &&
                option != "--track" && option != "--selection" && option != "--edit" &&
                option != "--scale" && option != "--frame")
                throw std::runtime_error("Unknown option: " + option);
            if (++i == argc) throw std::runtime_error("Missing value for " + option);
            if (!options.emplace(option, argv[i]).second) throw std::runtime_error("Duplicate option: " + option);
        }
        if (!options.contains("--input") || !options.contains("--output"))
            throw std::runtime_error("--input and --output are required; use --help for examples");
        auto scene = raptor::ui::load_preview(options.at("--input"));
        auto& selection = scene.selection;
        for (const auto& [key, value] : options) {
            if (key == "--view") selection.view = value;
            else if (key == "--track") selection.track = value;
            else if (key == "--page") selection.page = number(value, key);
            else if (key == "--selection") selection.selection = number(value, key);
            else if (key == "--edit") selection.edit = number(value, key);
            else if (key == "--scale") selection.scale = number(value, key);
            else if (key == "--frame") selection.frame = number(value, key);
        }
        raptor::ui::FrameRenderer renderer(scene.display);
        const auto snapshot = raptor::ui::preview_snapshot(scene, renderer);
        renderer.render(snapshot);
        raptor::ui::write_preview_png(options.at("--output"), renderer, selection.scale);
        std::cout << snapshot.sequencer.presentation.page << " -> " << options.at("--output") << " ("
                  << renderer.width() * selection.scale << 'x' << renderer.height() * selection.scale << ")\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "raptor-native-ui-render: " << error.what() << '\n';
        return 1;
    }
}
