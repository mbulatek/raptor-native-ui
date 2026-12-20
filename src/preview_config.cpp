#include "raptor_ui/preview.hpp"

#include "raptor_ui/page_controller.hpp"
#include "raptor_ui/view.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <initializer_list>
#include <set>
#include <stdexcept>
#include <string_view>
#include <yaml-cpp/yaml.h>

namespace raptor::ui {
namespace {

void keys(const YAML::Node& node, const std::string& path, std::initializer_list<std::string_view> allowed) {
    if (!node) return;
    if (!node.IsMap()) throw std::runtime_error(path + " must be a mapping");
    std::set<std::string> seen;
    for (const auto& pair : node) {
        const auto key = pair.first.as<std::string>();
        if (!seen.insert(key).second) throw std::runtime_error("Duplicate key: " + path + "." + key);
        if (std::find(allowed.begin(), allowed.end(), key) == allowed.end())
            throw std::runtime_error("Unknown key: " + path + "." + key);
    }
}

template <typename T>
void read(const YAML::Node& node, const char* key, T& value) {
    if (node && node[key]) value = node[key].as<T>();
}

std::uint32_t integer(const YAML::Node& node, const char* key, std::uint32_t fallback,
                      std::uint32_t minimum, std::uint32_t maximum) {
    if (!node || !node[key]) return fallback;
    const auto value = node[key].as<std::int64_t>();
    if (value < minimum || value > maximum)
        throw std::runtime_error(std::string(key) + " must be in " + std::to_string(minimum) + ".." + std::to_string(maximum));
    return static_cast<std::uint32_t>(value);
}

void sequence(const YAML::Node& node, const char* name) {
    if (node && !node.IsSequence()) throw std::runtime_error(std::string(name) + " must be a list");
}

struct PreviewPage {
    const char* view;
    const char* id;
    const char* title;
    const char* variant;
};

// CLI page numbers map to the engine's semantic page IDs. The actual page
// selection and rendering still use ViewRegistry and the production renderer.
constexpr PreviewPage pages[] = {
    {"song", "song.overview", "Song", "song_overview"},
    {"song", "song.tracks", "Song", "song_tracks"},
    {"track", "track.parameters", "Track", "square"},
    {"track", "track.controllers", "Track", "controller_lanes"},
    {"settings", "settings.main", "Settings", "auto"},
    {"settings", "settings.software", "Software info", "auto"},
    {"chords", "chords.pads", "Chords pad", "auto"},
    {"recording", "recording.main", "Recording", "auto"},
};

const SequencerTrackSummary* active_track(const UiSnapshot& snapshot) {
    const auto& song = snapshot.sequencer.song;
    const auto found = std::find_if(song.tracks.begin(), song.tracks.end(), [&](const auto& track) {
        return track.id == song.active_track_id;
    });
    return found == song.tracks.end() ? nullptr : &*found;
}

std::size_t navigable_count(const UiSnapshot& snapshot) {
    const auto& page = snapshot.sequencer.presentation.page;
    if (page == "song.overview") return 5;
    if (page == "song.tracks") return snapshot.sequencer.song.tracks.size() + 1; // Add Track
    if (page == "track.parameters") return 6;
    if (page == "track.controllers") {
        const auto* track = active_track(snapshot);
        return track ? track->controller_lanes.size() : 0;
    }
    if (page == "settings.main" && snapshot.layout != "compact") return 5;
    if (page == "recording.main") return 1; // Metronome; other rows are read-only.
    return 0;
}

// Mirror the engine's presentation/project_view.cpp option sets. Host device
// choices come from the scene, never from discovery on the machine rendering it.
UiListEditorSummary preview_list_editor(const UiSnapshot& snapshot) {
    const auto& state = snapshot.sequencer;
    const auto& page = state.presentation.page;
    const auto field = state.presentation.focus_index;
    const auto* track = active_track(snapshot);
    UiListEditorSummary editor;
    std::string current;
    bool numeric_order = false;
    const auto add = [&](const std::string& value, const std::string& label) {
        if (std::none_of(editor.options.begin(), editor.options.end(), [&](const auto& option) {
                return option.value == value;
            })) editor.options.push_back({value, label});
    };
    const auto ppqn_options = [&](std::uint32_t value) {
        editor.title = "PPQN";
        for (const auto option : {1, 2, 4, 6, 8, 12, 16, 24, 32, 48, 64, 96, 128, 192, 256, 384, 960}) {
            const auto text = std::to_string(option);
            add(text, text);
        }
        current = std::to_string(value);
        numeric_order = true;
    };
    const auto midi_options = [&](bool input) {
        if (input) {
            add("any", "ANY");
            if (current.empty() || current == "-1") current = "any";
        }
        for (const auto& source : state.song.tracks) {
            const auto& id = input ? source.midi_in_endpoint_id : source.midi_out_endpoint_id;
            const auto& label = input ? source.midi_in_label : source.midi_out_label;
            if (!id.empty() && id != "any" && id != "-1" && id != "auto") add(id, label.empty() ? id : label);
        }
    };

    if (page == "song.overview" && field == 2) {
        editor.title = "Signature";
        for (const auto* value : {"2/4", "3/4", "4/4", "5/4", "6/4", "6/8", "7/8", "9/8", "12/8"}) add(value, value);
        current = std::to_string(state.beats_per_bar.value_or(4)) + "/" + std::to_string(state.beat_unit.value_or(4));
    } else if (page == "song.overview" && field == 4) {
        editor.title = "Count In Bars";
        for (const auto* value : {"1", "2", "4"}) add(value, value);
        current = std::to_string(state.count_in_bars);
    } else if (page == "track.parameters" && track && (field < 2 || field == 5)) {
        if (field == 5) ppqn_options(track->send_sync_ppqn);
        else {
            editor.title = field == 0 ? "In" : "Out";
            current = field == 0 ? track->midi_in_endpoint_id : track->midi_out_endpoint_id;
            midi_options(field == 0);
        }
    } else if (page == "settings.main") {
        switch (field) {
        case 0:
            editor.title = "Clock";
            editor.options = {{"internal", "Internal BPM"}, {"sync_in", "Sync In"}, {"midi_clock_in", "MIDI Clock In"}};
            current = state.clock_source.empty() ? "internal" : state.clock_source;
            break;
        case 1:
            editor.title = "MIDI";
            current = state.clock_midi_source;
            midi_options(true);
            break;
        case 2:
            ppqn_options(state.clock_input_ppqn.value_or(16));
            break;
        case 3:
            editor.title = "Loop Q";
            for (const auto* value : {"off", "1", "1/2", "1/4", "1/8", "1/16", "1/32",
                                      "1/2 triplet", "1/4 triplet", "1/8 triplet", "1/16 triplet"}) add(value, value);
            current = state.loop_quantize.empty() ? "1/16" : state.loop_quantize;
            break;
        case 4:
            editor.title = "Sound";
            add("default", "Default");
            current = state.metronome_alsa_device.empty() ? "default" : state.metronome_alsa_device;
            break;
        default: return editor;
        }
    } else return editor;

    auto selected = std::find_if(editor.options.begin(), editor.options.end(), [&](const auto& option) {
        return option.value == current;
    });
    if (selected == editor.options.end()) {
        // Preserve custom values and devices without changing the YAML state.
        auto position = editor.options.begin();
        if (numeric_order) position = std::lower_bound(editor.options.begin(), editor.options.end(), std::stoul(current),
            [](const auto& option, auto value) { return std::stoul(option.value) < value; });
        selected = editor.options.insert(position, {current, current.empty() || current == "auto" ? "-" : current});
    }
    editor.selected_index = static_cast<std::uint32_t>(std::distance(editor.options.begin(), selected));
    editor.active = true;
    return editor;
}

void apply_interaction(UiSnapshot& snapshot, const PreviewSelection& request) {
    auto& presentation = snapshot.sequencer.presentation;
    const auto count = navigable_count(snapshot);
    const auto validate = [&](const char* name, std::uint32_t index) {
        if (index > count) throw std::runtime_error(std::string(name) + " must be in 0.." +
            std::to_string(count) + " for " + presentation.page + " (0 = none)");
    };
    validate("selection", request.selection);
    validate("edit", request.edit);
    if (request.edit && (presentation.page == "song.tracks" || presentation.page == "track.controllers"))
        throw std::runtime_error(presentation.page + " supports selection, but has no field editor; use edit: 0");
    if (request.edit && presentation.page == "track.parameters" && !active_track(snapshot))
        throw std::runtime_error("Editing track.parameters requires a track in the scene");
    const auto index = request.edit ? request.edit : request.selection;
    snapshot.focus_visible = index != 0;
    presentation.focus_index = index ? index - 1 : 0;
    presentation.editing = request.edit != 0;
    presentation.list_editor = {};
    if (presentation.page == "song.tracks" && index && index <= snapshot.sequencer.song.tracks.size()) {
        // Device rendering follows the active track on this page.
        snapshot.sequencer.song.active_track_id = snapshot.sequencer.song.tracks[index - 1].id;
    }
    if (presentation.editing) presentation.list_editor = preview_list_editor(snapshot);
}

} // namespace

PreviewScene load_preview(const std::filesystem::path& path) {
    const auto root = YAML::LoadFile(path.string());
    if (!root || !root.IsMap()) throw std::runtime_error("Preview YAML must contain a mapping");
    keys(root, "preview", {"display", "render", "song", "tracks", "settings", "software", "recording", "chords"});
    PreviewScene scene;
    scene.display.model = "oled_1in5_b";
    auto& state = scene.snapshot.sequencer;
    state.reachable = true;
    state.service = "raptor-engine";
    state.transport = "stopped";
    state.bpm = 120.0;
    state.bars_total = 8;
    state.beats_per_bar = 4;
    state.beat_unit = 4;
    state.ppqn = 24;
    state.bar = 1;
    state.beat = 1;
    state.song.available = true;
    state.song.id = "song-01";
    state.song.title = "Preview song";
    state.song.slot = 1;

    const auto display = root["display"];
    keys(display, "display", {"model", "layout", "rotation"});
    read(display, "model", scene.display.model);
    read(display, "layout", scene.display.layout);
    scene.display.rotation = integer(display, "rotation", 0, 0, 270);
    if (scene.display.rotation % 90 != 0) throw std::runtime_error("rotation must be 0, 90, 180 or 270");
    const std::set<std::string> layouts {"auto", "compact", "portrait_status", "square_status", "wide_status"};
    if (!layouts.contains(scene.display.layout)) throw std::runtime_error("Unsupported display layout: " + scene.display.layout);

    const auto render = root["render"];
    keys(render, "render", {"view", "page", "track", "selection", "edit", "scale", "frame"});
    read(render, "view", scene.selection.view);
    read(render, "track", scene.selection.track);
    scene.selection.page = integer(render, "page", 1, 1, 2);
    scene.selection.selection = integer(render, "selection", 0, 0, 10000);
    scene.selection.edit = integer(render, "edit", 0, 0, 10000);
    scene.selection.scale = integer(render, "scale", 1, 1, 16);
    scene.selection.frame = integer(render, "frame", 0, 0, 1000000);

    const auto song = root["song"];
    keys(song, "song", {"id", "name", "slot", "bpm", "bars_total", "time_signature", "count_in", "active_track"});
    read(song, "id", state.song.id);
    read(song, "name", state.song.title);
    read(song, "active_track", state.song.active_track_id);
    state.song.slot = integer(song, "slot", 1, 1, 64);
    const auto bpm = song && song["bpm"] ? song["bpm"].as<double>() : 120.0;
    if (!std::isfinite(bpm) || bpm <= 0 || bpm > 1000) throw std::runtime_error("bpm must be in (0, 1000]");
    state.bpm = bpm;
    state.bars_total = integer(song, "bars_total", 8, 1, 1000000);
    if (song && song["time_signature"]) {
        const auto signature = song["time_signature"];
        if (!signature.IsSequence() || signature.size() != 2)
            throw std::runtime_error("time_signature must be [beats_per_bar, beat_unit], e.g. [6, 8]");
        const auto beats = signature[0].as<int>();
        const auto unit = signature[1].as<int>();
        if (beats < 1 || beats > 64 || unit < 1 || unit > 64 || (unit & (unit - 1)) != 0)
            throw std::runtime_error("Invalid time_signature: beats 1..64, beat unit a power of two in 1..64");
        state.beats_per_bar = beats;
        state.beat_unit = unit;
    }
    if (song) {
        const auto count_in = song["count_in"];
        keys(count_in, "song.count_in", {"enabled", "bars"});
        read(count_in, "enabled", state.count_in_enabled);
        state.count_in_bars = integer(count_in, "bars", 1, 1, 64);
    }

    const auto tracks = root["tracks"];
    sequence(tracks, "tracks");
    std::set<std::string> track_ids;
    if (tracks) for (const auto& item : tracks) {
        keys(item, "tracks[]", {"id", "name", "muted", "midi_in", "midi_out", "midi_in_label", "midi_out_label",
                                "channel_in", "channel_out", "send_sync", "send_sync_ppqn", "controllers"});
        SequencerTrackSummary track;
        read(item, "id", track.id);
        if (track.id.empty() || !track_ids.insert(track.id).second)
            throw std::runtime_error("Every track must have a nonempty unique id");
        read(item, "name", track.name);
        read(item, "muted", track.muted);
        track.midi_in_endpoint_id = "any";
        read(item, "midi_in", track.midi_in_endpoint_id);
        read(item, "midi_out", track.midi_out_endpoint_id);
        read(item, "midi_in_label", track.midi_in_label);
        read(item, "midi_out_label", track.midi_out_label);
        track.midi_channel_in = integer(item, "channel_in", 0, 0, 16);
        track.midi_channel_out = integer(item, "channel_out", 1, 1, 16);
        read(item, "send_sync", track.send_sync_enabled);
        track.send_sync_ppqn = integer(item, "send_sync_ppqn", 24, 1, 960);
        const auto lanes = item["controllers"];
        sequence(lanes, "controllers");
        if (lanes) for (const auto& lane : lanes) {
            keys(lane, "controllers[]", {"key", "label", "muted", "event_count"});
            SequencerControllerLaneSummary summary;
            read(lane, "key", summary.key);
            read(lane, "label", summary.label);
            read(lane, "muted", summary.muted);
            summary.event_count = integer(lane, "event_count", 0, 0, 1000000);
            track.controller_lanes.push_back(std::move(summary));
        }
        state.song.tracks.push_back(std::move(track));
    }

    const auto settings = root["settings"];
    keys(settings, "settings", {"clock_source", "clock_midi_source", "clock_input_ppqn", "loop_quantize",
                                "metronome_enabled", "metronome_alsa_device", "recording_quantize"});
    state.clock_source = "internal";
    state.clock_midi_source = "any";
    state.loop_quantize = "1/16";
    state.recording_quantize = "1/16";
    read(settings, "clock_source", state.clock_source);
    read(settings, "clock_midi_source", state.clock_midi_source);
    read(settings, "loop_quantize", state.loop_quantize);
    read(settings, "metronome_enabled", state.metronome_enabled);
    read(settings, "metronome_alsa_device", state.metronome_alsa_device);
    read(settings, "recording_quantize", state.recording_quantize);
    state.clock_input_ppqn = integer(settings, "clock_input_ppqn", 16, 1, 960);

    const auto recording = root["recording"];
    keys(recording, "recording", {"bar", "beat", "tick", "ppqn", "count_in_active"});
    state.bar = integer(recording, "bar", 1, 1, 1000000);
    state.beat = integer(recording, "beat", 1, 1, *state.beats_per_bar);
    state.ppqn = integer(recording, "ppqn", 24, 1, 96000);
    if (recording && recording["tick"]) state.tick = integer(recording, "tick", 0, 0, 1000000000);
    read(recording, "count_in_active", state.count_in_active);

    const auto chords = root["chords"];
    keys(chords, "chords", {"octave", "pressed"});
    state.chord_pad_right_hand_octave = integer(chords, "octave", 4, 0, 9);
    if (chords && chords["pressed"]) {
        sequence(chords["pressed"], "chords.pressed");
        for (const auto& item : chords["pressed"]) {
            const auto pad = item.as<int>();
            if (pad < 1 || pad > 8) throw std::runtime_error("Pressed chord pads must be in 1..8");
            state.chord_pad_pressed[pad - 1] = true;
        }
    }

    const auto software = root["software"];
    keys(software, "software", {"available", "modules"});
    read(software, "available", scene.snapshot.software_info.available);
    if (software && software["modules"]) {
        sequence(software["modules"], "software.modules");
        for (const auto& module : software["modules"]) {
            keys(module, "software.modules[]", {"id", "version", "build_date"});
            EspModuleInfo info;
            read(module, "id", info.id);
            read(module, "version", info.version);
            read(module, "build_date", info.build_date);
            scene.snapshot.software_info.modules.push_back(std::move(info));
        }
    }
    return scene;
}

UiSnapshot preview_snapshot(const PreviewScene& scene, const FrameRenderer& renderer) {
    auto view = scene.selection.view;
    std::transform(view.begin(), view.end(), view.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    ServiceConfig config;
    config.displays.push_back(scene.display);
    for (const auto& page : pages) {
        if (view == page.view) config.pages.push_back({.id = page.id, .type = page.view, .title = page.title,
                                                     .allowed_models = {}, .default_variant = page.variant, .image = {}});
    }
    if (config.pages.empty()) throw std::runtime_error("Unknown view: " + view + "; use song, track, settings, chords or recording");
    if (scene.selection.page == 0 || scene.selection.page > config.pages.size())
        throw std::runtime_error("View " + view + " has pages 1.." + std::to_string(config.pages.size()));
    if (scene.selection.scale == 0 || scene.selection.scale > 16) throw std::runtime_error("scale must be in 1..16");

    auto snapshot = scene.snapshot;
    auto& song = snapshot.sequencer.song;
    if (!scene.selection.track.empty()) song.active_track_id = scene.selection.track;
    if (song.active_track_id.empty() && !song.tracks.empty()) song.active_track_id = song.tracks.front().id;
    if (!song.active_track_id.empty() && std::none_of(song.tracks.begin(), song.tracks.end(), [&](const auto& track) {
            return track.id == song.active_track_id;
        })) throw std::runtime_error("Unknown active track: " + song.active_track_id);
    snapshot.display_id = scene.display.id;
    snapshot.display_driver = "host";
    snapshot.display_model = scene.display.model;
    snapshot.display_width = renderer.width();
    snapshot.display_height = renderer.height();
    snapshot.layout = renderer.layout();
    snapshot.render_count = scene.selection.frame;
    auto& presentation = snapshot.sequencer.presentation;
    presentation.view = view;
    presentation.page = config.pages[scene.selection.page - 1].id;
    presentation.page_index = scene.selection.page - 1;
    presentation.page_count = static_cast<std::uint32_t>(config.pages.size());
    if (view == "recording") snapshot.sequencer.transport = "recording";
    const PageController controller(config);
    const ViewRegistry registry;
    if (!registry.apply_active_view(snapshot, controller)) throw std::runtime_error("Unable to resolve preview view");
    apply_interaction(snapshot, scene.selection);
    return snapshot;
}

} // namespace raptor::ui
