# Raptor Native UI

`raptor-native-ui` is a background UI daemon for Raspberry Pi that renders sequencer and MIDI state onto one or more small OLED displays.

## Architecture

The service is built around four concepts:

- `display`: a physical screen with its own model, GPIO and SPI wiring
- `page`: a renderer for a semantic page selected by `raptor-engine/session`
- `layout`: a geometry-aware rendering variant chosen for the physical display
- `assignment`: the current runtime binding between a display and a page

Application navigation belongs to `raptor-engine`. It publishes a
`presentation` containing stable identifiers such as `song.overview`,
`song.tracks` or `track.controllers`. Native UI maps that page identifier to a
compatible local renderer and never derives the active page from a numeric
offset. Boot, diagnostics and auxiliary-display pages can still be assigned or
swapped through the Native UI control API.

Entering recording activates `recording.main`. It shows the active track name,
bar, beat, BPM and a metronome checkbox, toggled by one edit-button press.
Bar and beat changes redraw immediately on engine clock updates, independently of the display refresh period.
The footer shows recording quantization; `PRE` marks count-in and `REC` actual
recording. During count-in, a popup counts down the remaining beats in a larger
font and disappears when recording begins. Leaving recording restores the
previous page and field selection.
View buttons remain locked during recording; chord pads retain their input context.
Existing `recording` page presets are reused when `recording.main` is not configured.

Settings PPQN displays `clock_input_ppqn`, the runtime divisor for external
clock input. Internal BPM ignores it. Changing it never rescales song events;
the separate song `ppqn` metadata remains the tick unit for position/count-in.
The popup previews choices until Edit confirms; leaving it cancels the choice.

## Hardware backend

The rendering path uses the Waveshare vendor library, but the project replaces the original hard-coded `DEV_Config` with a configurable GPIO/SPI shim. Each display instance may use its own:

- GPIO chip
- SPI device and channel
- SPI speed and flags
- CS, RESET and DC GPIO lines

The current backend uses `libgpiod` for GPIO control and Linux `spidev` for SPI transfers.

Multiple displays are rendered sequentially. This is deliberate because the vendor stack keeps global drawing state.

## Configuration

[The example configuration](config/raptor-native-ui.example.yaml) enables one
`oled_1in5_b` on SPI0 CE0 at 400 kHz. The OLED and the ESP32 on CE1 use SPI
mode 0. Omitting `hardware.spi_flags` selects mode 0. To add displays, adapt
the commented wiring and enable the corresponding assignments in each scene.

The runtime YAML defines:

- `displays`: physical screens and hardware wiring
- `pages`: logical UI pages and compatibility limits
- `assignments`: current page-to-display mapping
- `scenes`: named assignment sets such as `performance`, `maintenance`, `boot`, `standby`
- `initial_scene`: scene activated during startup
- `ipc`: ZeroMQ endpoints

Supported page types in the current implementation:

- `boot`
- `transport`
- `playing`
- `recording`
- `song`
- `track`
- `settings`
- `chords`
- `midi_monitor`
- `status`

If `pages` is omitted, the service creates a default `status` page. If `assignments` is omitted, the service derives them from `initial_scene`, or from the first scene, or from the first compatible page per display.

### Page variants

Each page may set `default_variant`.

Supported values:

- `auto`
- `compact`
- `portrait_status`
- `square_status`
- `wide_status`
- aliases: `portrait`, `square`, `wide`

`default_variant` may override the display's geometry-derived base layout for that page. This lets the same physical display show different pages in different visual arrangements.

### Page images

Pages may also declare an optional monochrome BMP image:

```yaml
image:
  path: /usr/share/raptor-native-ui/images/boot-main.bmp
  x: 0
  y: 0
```

Current support is intentionally simple:

- uncompressed `1-bit BMP`
- drawn directly into the page framebuffer
- best suited for boot splash screens and logos
- if loading fails, the service falls back to the normal text rendering path

At the moment the most useful target is the `boot` page type, which will prefer the image over the textual fallback.

## Scene profiles

The example YAML now contains named scenes. Each scene is a full set of display-to-page assignments.

Built-in examples:

- `performance`
- `maintenance`
- `boot`
- `standby`

This lets you switch the whole UI personality with one control command instead of issuing several `assign-page` calls.

### Recommended scene usage

`performance`
- the main screen starts on `song.overview` and follows the engine's active page
- the optional sidecar shows MIDI activity
- the optional mini display shows compact stage status

`maintenance`
- all screens emphasize diagnostics and service health

`boot`
- startup-oriented pages for bring-up and recovery
- optional monochrome BMP splash on the configured boot pages

`standby`
- calm informational layout for idle operation

## IPC

The service mirrors the JSON + ZeroMQ style used by `raptor-engine`.

At startup Native UI hydrates once from the sequencer control endpoint. Runtime
state then arrives through `sequencer.state` and `sequencer.clock` on the
sequencer event endpoint. Project details are fetched only when the published
song revision changes.

### Published topics

- `ui.snapshot.<display_id>`

Example event payload fields:

- `display.id`, `display.model`, `display.layout`
- `page.id`, `page.type`, `page.title`, `page.variant`
- `page.image_path`, `page.image_x`, `page.image_y`
- `last_midi`
- `sequencer`

### Control commands

Requests are JSON objects.

`ping`
```json
{ "command": "ping", "request_id": "req-1" }
```

`status`
```json
{ "command": "status", "request_id": "req-2" }
```

`list-pages`
```json
{ "command": "list-pages", "request_id": "req-3" }
```

`list-assignments`
```json
{ "command": "list-assignments", "request_id": "req-4" }
```

`list-scenes`
```json
{ "command": "list-scenes", "request_id": "req-5" }
```

`assign-page`
```json
{
  "command": "assign-page",
  "request_id": "req-6",
  "data": {
    "display_id": "main",
    "page_id": "perf_midi_main"
  }
}
```

`swap-pages`
```json
{
  "command": "swap-pages",
  "request_id": "req-7",
  "data": {
    "display_a": "main",
    "display_b": "sidecar"
  }
}
```

`activate-scene`
```json
{
  "command": "activate-scene",
  "request_id": "req-8",
  "data": {
    "scene_id": "maintenance"
  }
}
```

`status` and `list-scenes` report the current `active_scene`. Manual page reassignment clears the active scene and moves the service into a custom assignment state until another scene is activated.

## Software info

In Settings, use Page Next to open **Software info** (`settings.software`).
It shows each ESP module's firmware version and UTC build date from the engine's
SPI firmware-info cache, refreshed every two seconds while Settings is open.
Long values scroll horizontally; Scroll Up/Down exposes remaining rows on small
displays or with multiple modules. Missing metadata is shown as `Unavailable`.
The page is read-only and also works with existing `settings.main` configurations.
Deploy the updated engine with the UI to enable the additional Settings page
and the `list-modules` firmware fields on the MIDI control endpoint.

## Build

### Host preview: YAML to PNG

`raptor-native-ui-render` renders a single native UI frame from a standalone YAML
scene. It uses the production page renderers, Waveshare fonts and packed
framebuffer, including selection, editing and scrolling. It runs without an
engine, GPIO/SPI devices, a display server, `libgpiod` or ZeroMQ.

On a Linux host, install CMake, a C/C++ compiler, `yaml-cpp`, `spdlog`,
`nlohmann_json` and zlib development packages. Python 3 is used for tests.
For example, on Ubuntu:

```bash
sudo apt-get install cmake build-essential libyaml-cpp-dev libspdlog-dev nlohmann-json3-dev zlib1g-dev python3
cmake --preset host-renderer
cmake --build --preset host-renderer -j 4
ctest --preset host-renderer
```

Use [config/preview.example.yaml](config/preview.example.yaml) as the scene:

```bash
build/host-renderer/raptor-native-ui-render \
  --input config/preview.example.yaml --view song --page 2 --output song-tracks.png

build/host-renderer/raptor-native-ui-render \
  --input config/preview.example.yaml --view track --page 1 --track bass --output track.png

build/host-renderer/raptor-native-ui-render \
  --input config/preview.example.yaml --view settings --page 1 --output settings.png
```

`--input` and `--output` are required. The output directory must already exist.
The YAML `render` section supplies the defaults; CLI options override them.
View names are case insensitive. Pages, `selection` and `edit` start at **1**.
For selection and editing, **0** or an omitted YAML key means none. CLI options
override YAML independently, including `--selection 0` and `--edit 0`.

| View | Page 1 | Page 2 |
| --- | --- | --- |
| `song` | Song parameters (`song.overview`) | Track list (`song.tracks`) |
| `track` | MIDI ports, channels, sync (`track.parameters`) | CC/controller lanes (`track.controllers`) |
| `settings` | Runtime settings (`settings.main`) | Firmware versions (`settings.software`) |
| `chords` | Chord pads (`chords.pads`) | — |
| `recording` | Recording position/count-in (`recording.main`) | — |

Use `--list-views` to print this mapping. Other options are `--selection N`,
`--edit N`, `--scale N` (1–16), and `--frame N`. Frame numbers fix the marquee
animation position, so identical inputs produce identical PNGs.

```bash
# Highlight Length (the second field on Song page 1).
build/host-renderer/raptor-native-ui-render \
  --input config/preview.example.yaml --view Song --page 1 --selection 2 --output song-selection.png

# Edit Length inline.
build/host-renderer/raptor-native-ui-render \
  --input config/preview.example.yaml --view Song --page 1 --edit 2 --output song-edit.png

# Open the Signature list popup, with the YAML's current time signature selected.
build/host-renderer/raptor-native-ui-render \
  --input config/preview.example.yaml --view Song --page 1 --edit 3 --output song-signature.png
```

Positive `edit` also selects that field and takes precedence over `selection`.
Without either, no row is highlighted. Indices refer to the entire current
page's navigable list; long track/controller lists scroll to reveal the selected
row. Song page 2 uses `selection` independently of `track` (the final row is
Add Track). Track/controller rows support selection only. Software info and
chord pads have no navigable fields; the compact Settings layout also has none.
Invalid indices or editing a list row without a field editor produce an error.

| Page | Field order (1-based) | Popup fields |
| --- | --- | --- |
| Song 1 | Tempo, Length, Signature, Count In, Count In Bars | 3, 5 |
| Track 1 | In, Out, Ch In, Ch Out, Send sync, PPQN | 1, 2, 6 |
| Settings 1 | Clock, MIDI, PPQN, Loop Q, Sound | 1–5 |
| Recording 1 | Metronome (other rows are informational) | — |

List choices follow the engine's UI options and select the current YAML value.
MIDI choices use unique endpoints and labels from `tracks`, plus ANY for inputs.
Sound choices use Default and the configured ALSA device. Custom values remain
visible in the popup. Device lists are deterministic and do not query the host.

The scene supports these sections (all optional):

| YAML section | Data |
| --- | --- |
| `display` | OLED `model`, `layout`, `rotation` |
| `render` | `view`, `page`, active `track` ID, `selection`, `edit`, `scale`, `frame` |
| `song` | `id`, `name`, `slot`, `bpm`, `bars_total`, `time_signature: [4, 4]`, `count_in: {enabled: true, bars: 1}`, `active_track` |
| `tracks` | List of unique IDs, names, mute states, MIDI endpoint IDs/labels, channels, sync settings and controller lanes |
| `settings` | `clock_source`, `clock_midi_source`, `clock_input_ppqn`, `loop_quantize`, `metronome_enabled`, `metronome_alsa_device`, `recording_quantize` |
| `software` | `available` and ESP `modules` with `id`, `version`, `build_date` |
| `recording` | `bar`, `beat`, optional absolute `tick`, song `ppqn`, `count_in_active` |
| `chords` | `octave` and a list of `pressed` pad numbers (1–8) |

Settings use the same field order and labels as the device UI. `render.track`
and `--track` select a track by ID; without either, `song.active_track` or the
first track is used. Track input channel 0 means omni; output channels are 1–16.
Unknown keys, invalid page numbers, duplicate track IDs and malformed values
produce an error and a nonzero exit status.

The default model is the 128×128 monochrome `oled_1in5_b`. The example enlarges
it to 512×512 with `scale: 4`; `--scale 1` produces the native panel resolution.
PNG files show the panel framebuffer in its physical orientation, with integer
nearest-neighbor scaling. Model rotation defaults match the hardware backend
(a rotation of 0 uses the model default). Other models retain their existing
device layouts and clipping. The current fonts cover printable ASCII;
unsupported character bytes render as `?`.

The host target can also be enabled in a normal build with
`-DRAPTOR_UI_BUILD_RENDERER=ON`. To configure only the host target without the
preset, additionally set `RAPTOR_UI_BUILD_SERVICE=OFF` and
`RAPTOR_UI_BUILD_SPLASH=OFF`. The preset does not change the default service build.

### Device service

The service uses:

- `yaml-cpp`
- `nlohmann_json`
- `libzmq`
- `libgpiod`

The Windows host build is not treated as the primary target. The intended build targets are Yocto and Linux environments with the required packages installed.
