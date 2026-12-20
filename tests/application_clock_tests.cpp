#include "raptor_ui/application.hpp"
#include "raptor_ui/control_server.hpp"
#include "raptor_ui/display_backend.hpp"
#include "raptor_ui/ui_runtime.hpp"

#include <array>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

namespace {
struct LoopFinished {};
int iteration = 0;
bool countdown_mode = false;
bool recording_mode = false;
struct Position { unsigned bar, beat; std::uint64_t tick; };
constexpr std::array<Position, 9> recording_positions {{
    {1, 1, 0}, {1, 1, 12}, {1, 2, 24}, {1, 2, 36}, {1, 4, 72},
    {2, 1, 96}, {3, 1, 192}, {1, 1, 0}, {1, 1, 12},
}};
std::vector<std::pair<int, raptor::ui::UiSnapshot>> rendered;
std::vector<std::pair<int, raptor::ui::UiSnapshot>> published;
std::vector<std::pair<int, raptor::ui::UiSnapshot>> reported;

raptor::ui::UpstreamStatus initial_state() {
    raptor::ui::UpstreamStatus status;
    status.reachable = true;
    status.transport = "recording";
    status.presentation.view = "recording";
    status.presentation.page = "recording.main";
    status.presentation.page_count = 1;
    status.song_revision = 1;
    status.bar = 1;
    status.beat = 1;
    status.count_in_active = !recording_mode;
    status.clock_input_ppqn = 7;
    if (countdown_mode || recording_mode) {
        status.tick = 0;
        status.ppqn = 24;
        status.beats_per_bar = 4;
        status.beat_unit = 4;
    }
    status.song.available = true;
    status.song.id = "song";
    status.song.active_track_id = "track";
    status.song.tracks.push_back({.id = "track", .name = "Bass"});
    return status;
}

class Display final : public raptor::ui::DisplayBackend {
public:
    void initialize() override {}
    void clear() override {}
    void render(const raptor::ui::UiSnapshot& snapshot) override { rendered.emplace_back(iteration, snapshot); }
    std::uint16_t width() const override { return 128; }
    std::uint16_t height() const override { return 128; }
    const std::string& id() const override { return id_; }
    const std::string& model() const override { return model_; }
    const std::string& layout() const override { return layout_; }
private:
    const std::string id_ {"main"}, model_ {"test"}, layout_ {"square_status"};
};

void check(const std::vector<std::pair<int, raptor::ui::UiSnapshot>>& snapshots) {
    for (int frame = 1; frame <= (countdown_mode ? 4 : 3); ++frame) {
        bool found = false;
        for (const auto& [at, snapshot] : snapshots) {
            if (at != frame) continue;
            const auto& state = snapshot.sequencer;
            const auto bar = !countdown_mode && frame == 2 ? 2U : 1U;
            const auto beat = countdown_mode ? static_cast<unsigned>(frame % 4 + 1) : (frame == 1 ? 2U : 1U);
            if (state.bar != bar || state.beat != beat || state.count_in_active != (frame < (countdown_mode ? 4 : 3))) {
                throw std::runtime_error("clock-only update did not reach displayed/published position");
            }
            if (countdown_mode) {
                const auto expected = frame < 4 ? std::optional<std::uint64_t>(4 - frame) : std::nullopt;
                if (raptor::ui::count_in_beats_remaining(state) != expected)
                    throw std::runtime_error("countdown did not change on the beat or disappear at recording start");
            }
            if (snapshot.page_type != "recording" || state.song.tracks.front().name != "Bass") {
                throw std::runtime_error("clock update lost the active view or cached track name");
            }
            found = true;
        }
        if (!found) throw std::runtime_error("periodic display update missing");
    }
}

void check_count_in_beats() {
    auto status = initial_state();
    status.count_in_active = true;
    status.tick = 0;
    status.ppqn = 24;
    status.beats_per_bar = 4;
    status.beat_unit = 4;
    for (const auto [tick, remaining] : {std::pair{0U, 4U}, {23U, 4U}, {24U, 3U}, {48U, 2U}, {72U, 1U}, {95U, 1U}}) {
        status.tick = tick;
        if (raptor::ui::count_in_beats_remaining(status) != remaining)
            throw std::runtime_error("4/4 count-in is not synchronized with beat boundaries");
    }
    status.count_in_bars = 2;
    status.bar = 1; // Song position can wrap before a multi-bar count-in finishes.
    status.tick = 96;
    if (raptor::ui::count_in_beats_remaining(status) != 4)
        throw std::runtime_error("multi-bar count-in restarted at the song boundary");
    status.beat_unit = 8;
    status.beats_per_bar = 6;
    status.tick = 12;
    if (raptor::ui::count_in_beats_remaining(status) != 11)
        throw std::runtime_error("6/8 count-in did not count eighth-note beats");
    status.tick = 132;
    if (raptor::ui::count_in_beats_remaining(status) != 1)
        throw std::runtime_error("6/8 last count-in beat is incorrect");
    status.tick.reset();
    status.bar = 2;
    status.beat = 2;
    if (raptor::ui::count_in_beats_remaining(status) != 5)
        throw std::runtime_error("count-in position fallback is incorrect");
    status.count_in_active = false;
    if (raptor::ui::count_in_beats_remaining(status))
        throw std::runtime_error("countdown remained visible after count-in");
}

void check_recording(const std::vector<std::pair<int, raptor::ui::UiSnapshot>>& snapshots, bool rendered_only) {
    for (std::size_t frame = 1; frame < recording_positions.size(); ++frame) {
        const auto& expected = recording_positions[frame];
        const auto& previous = recording_positions[frame - 1];
        const bool position_changed = expected.bar != previous.bar || expected.beat != previous.beat;
        bool found = false;
        for (const auto& [at, snapshot] : snapshots) {
            if (at != static_cast<int>(frame)) continue;
            if (rendered_only && !position_changed)
                throw std::runtime_error("clock tick without a Bar/Beat change forced a redraw");
            const auto& state = snapshot.sequencer;
            if (state.bar != expected.bar || state.beat != expected.beat || state.tick != expected.tick || state.count_in_active)
                throw std::runtime_error("recording position is stale or mixed across clock updates");
            if (snapshot.page_type != "recording" || state.song.tracks.front().name != "Bass")
                throw std::runtime_error("recording update lost the active view or cached track name");
            found = true;
        }
        if ((!rendered_only || position_changed) && !found)
            throw std::runtime_error("recording Bar/Beat change waited for the periodic refresh");
    }
}
} // namespace

// Run the real application loop with deterministic input and display boundaries.
namespace raptor::ui {
std::unique_ptr<DisplayBackend> DisplayBackend::create(const DisplayConfig&) { return std::make_unique<Display>(); }
EventPublisher::EventPublisher(std::string, std::string) {}
EventPublisher::~EventPublisher() = default;
void EventPublisher::publish_snapshot(const UiSnapshot& snapshot) { published.emplace_back(iteration, snapshot); }
SequencerEventSubscriber::SequencerEventSubscriber(std::string) {}
SequencerEventSubscriber::~SequencerEventSubscriber() = default;
bool SequencerEventSubscriber::poll_once(UpstreamStatus& status, bool& semantic_state_changed) {
    static int last_iteration = -1;
    semantic_state_changed = false;
    if (last_iteration == iteration) return false;
    last_iteration = iteration;
    if (iteration == 0) {
        status = initial_state();
        semantic_state_changed = true;
    } else if (recording_mode) {
        const auto& position = recording_positions.at(iteration);
        status.bar = position.bar;
        status.beat = position.beat;
        status.tick = position.tick;
    } else if (countdown_mode) {
        status.tick = static_cast<std::uint64_t>(iteration * 24);
        status.beat = static_cast<unsigned>(iteration % 4 + 1);
        status.count_in_active = iteration < 4;
    } else {
        status.bar = iteration == 2 ? 2U : 1U;
        status.beat = iteration == 1 ? 2U : 1U;
        status.count_in_active = iteration < 3;
    }
    return true;
}
ControlClient::ControlClient(std::string) {}
ControlClient::~ControlClient() = default;
std::optional<UpstreamStatus> ControlClient::query_status(const std::string&) const { return initial_state(); }
std::optional<SequencerSongSummary> ControlClient::query_project(const std::string&) const { return initial_state().song; }
SoftwareInfoSummary ControlClient::query_software_info(const std::string&) const { return {}; }
struct ControlServer::Impl {};
ControlServer::ControlServer(std::string, const ServiceConfig&, std::shared_ptr<PageController>) {}
ControlServer::~ControlServer() = default;
void ControlServer::set_snapshot(ServiceSnapshot snapshot) {
    for (const auto& display : snapshot.displays) reported.emplace_back(iteration, display);
}
void ControlServer::poll_once() {
    const auto iterations = recording_mode ? static_cast<int>(recording_positions.size()) : (countdown_mode ? 5 : 4);
    if (++iteration == iterations) throw LoopFinished {};
}
} // namespace raptor::ui

int main(int argc, char** argv) {
    countdown_mode = argc > 1 && std::string_view(argv[1]) == "count-in";
    recording_mode = argc > 1 && std::string_view(argv[1]) == "recording";
    raptor::ui::ServiceConfig config;
    config.displays.push_back({.id = "main", .refresh_period_ms = countdown_mode || recording_mode ? 60000U : 0U});
    config.pages.push_back({.id = "recording.main", .type = "recording", .title = "Recording"});
    try {
        check_count_in_beats();
        try {
            raptor::ui::Application application {config};
            application.run();
            throw std::runtime_error("application stopped before the clock sequence completed");
        } catch (const LoopFinished&) {}
        if (recording_mode) {
            check_recording(rendered, true);
            check_recording(published, true);
            check_recording(reported, false);
            std::cout << "Recording Bar/Beat changes bypass the periodic refresh without redrawing on every tick.\n";
            return EXIT_SUCCESS;
        }
        check(rendered);
        check(published);
        check(reported);
        std::cout << (countdown_mode ? "Count-in beats and popup dismissal bypass the periodic refresh delay.\n"
                                    : "Clock-only Bar/Beat updates and count-in reset reach display, events and status.\n");
        return EXIT_SUCCESS;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
