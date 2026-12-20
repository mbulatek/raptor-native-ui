"""Exercise the real host CLI and independently decode its PNG output (stdlib only)."""
import pathlib
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib

BINARY = pathlib.Path(sys.argv.pop(1))
EXAMPLE = pathlib.Path(sys.argv.pop(1)).read_text()


def decode_png(path):
    data = path.read_bytes()
    if data[:8] != b'\x89PNG\r\n\x1a\n':
        raise AssertionError('Invalid PNG signature')
    offset, compressed, dimensions = 8, bytearray(), None
    chunks = []
    while offset < len(data):
        length = struct.unpack_from('>I', data, offset)[0]
        kind = data[offset + 4:offset + 8]
        payload = data[offset + 8:offset + 8 + length]
        crc = struct.unpack_from('>I', data, offset + 8 + length)[0]
        if zlib.crc32(kind + payload) != crc:
            raise AssertionError('Invalid PNG CRC')
        chunks.append(kind)
        if kind == b'IHDR':
            width, height, depth, color, compression, filtering, interlace = struct.unpack('>IIBBBBB', payload)
            if (depth, color, compression, filtering, interlace) != (8, 0, 0, 0, 0):
                raise AssertionError('Expected 8-bit grayscale PNG')
            dimensions = width, height
        if kind == b'IDAT':
            compressed.extend(payload)
        offset += length + 12
    if chunks[0] != b'IHDR' or chunks[-1] != b'IEND':
        raise AssertionError('PNG is missing required chunks')
    width, height = dimensions
    rows = zlib.decompress(compressed)
    if len(rows) != (width + 1) * height or any(rows[y * (width + 1)] for y in range(height)):
        raise AssertionError('Invalid PNG scanlines')
    pixels = b''.join(rows[y * (width + 1) + 1:(y + 1) * (width + 1)] for y in range(height))
    return width, height, pixels


class PreviewTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = pathlib.Path(self.temp.name)
        self.serial = 0

    def render(self, *options, yaml=EXAMPLE, success=True):
        self.serial += 1
        source = self.root / 'scene.yaml'
        source.write_text(yaml)
        output = self.root / f'preview-{self.serial}.png'
        result = subprocess.run([str(BINARY), '--input', str(source), '--output', str(output), *options],
                                capture_output=True, text=True, timeout=5)
        if success:
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertTrue(output.is_file())
            return output, result.stdout
        self.assertNotEqual(result.returncode, 0)
        self.assertTrue(result.stderr.strip())
        self.assertFalse(output.exists(), 'Invalid input created a PNG')

    def test_semantic_pages_and_deterministic_output(self):
        images = set()
        for view, pages in [('song', ['overview', 'tracks']), ('track', ['parameters', 'controllers']),
                            ('settings', ['main', 'software']), ('chords', ['pads']), ('recording', ['main'])]:
            for page, name in enumerate(pages, 1):
                with self.subTest(view=view, page=page):
                    path, message = self.render('--view', view, '--page', str(page), '--scale', '1')
                    self.assertIn(f'{view}.{name} ->', message)
                    width, height, pixels = decode_png(path)
                    self.assertEqual((width, height), (128, 128))
                    self.assertEqual(set(pixels), {0, 255})
                    repeated, _ = self.render('--view', view, '--page', str(page), '--scale', '1')
                    self.assertEqual(path.read_bytes(), repeated.read_bytes())
                    images.add(pixels)
        self.assertEqual(len(images), 8, 'Different pages rendered the same image')

    def test_yaml_parameters_reach_native_views(self):
        cases = [
            ('song', 1, 'bpm: 126', 'bpm: 91'),
            ('song', 1, 'time_signature: [4, 4]', 'time_signature: [7, 8]'),
            ('song', 1, 'enabled: true', 'enabled: false'),
            ('song', 2, 'Drum Machine', 'New Drums'),
            ('track', 1, 'channel_out: 2', 'channel_out: 9'),
            ('track', 2, 'event_count: 24', 'event_count: 42'),
            ('settings', 1, 'clock_input_ppqn: 16', 'clock_input_ppqn: 48'),
            ('settings', 2, 'version: 0.4.0', 'version: 2.1.0'),
            ('recording', 1, 'count_in_active: false', 'count_in_active: true'),
        ]
        for view, page, before, after in cases:
            with self.subTest(view=view, field=before):
                first, _ = self.render('--view', view, '--page', str(page))
                changed, _ = self.render('--view', view, '--page', str(page), yaml=EXAMPLE.replace(before, after))
                self.assertNotEqual(decode_png(first)[2], decode_png(changed)[2])

    def test_cli_overrides_yaml_selection(self):
        bass, message = self.render('--view', 'Track', '--page', '1', '--scale', '1')
        self.assertIn('track.parameters', message)
        drums, _ = self.render('--view', 'track', '--page', '1', '--track', 'drums', '--scale', '1')
        edited, _ = self.render('--view', 'track', '--page', '1', '--edit', '3', '--scale', '1')
        self.assertNotEqual(decode_png(bass)[2], decode_png(drums)[2])
        self.assertNotEqual(decode_png(bass)[2], decode_png(edited)[2])

    def test_integer_scaling_preserves_every_pixel(self):
        native, _ = self.render('--scale', '1')
        enlarged, _ = self.render('--scale', '3')
        width, height, pixels = decode_png(native)
        scaled_width, scaled_height, scaled = decode_png(enlarged)
        self.assertEqual((scaled_width, scaled_height), (width * 3, height * 3))
        expected = b''.join(b''.join(bytes([pixel]) * 3 for pixel in pixels[y * width:(y + 1) * width]) * 3
                            for y in range(height))
        self.assertEqual(scaled, expected)

    def test_yaml_scale_when_overwriting_the_same_png(self):
        native, _ = self.render('--scale', '1')
        width, height, pixels = decode_png(native)
        source = self.root / 'scale.yaml'
        output = self.root / 'same-name.png'
        # Exercise the reported workflow: edit YAML and overwrite an existing
        # larger PNG, without a CLI scale override. Verify every row, including
        # the bottom half, and check the file itself rather than a viewer cache.
        for scale in [4, 2, 1, 4, 2]:
            with self.subTest(scale=scale):
                source.write_text(EXAMPLE.replace('scale: 4', f'scale: {scale}'))
                result = subprocess.run([str(BINARY), '--input', str(source), '--output', str(output)],
                                        capture_output=True, text=True, timeout=5)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertIn(f'({width * scale}x{height * scale})', result.stdout)
                scaled_width, scaled_height, scaled = decode_png(output)
                self.assertEqual((scaled_width, scaled_height), (width * scale, height * scale))
                expected = b''.join(
                    b''.join(bytes([pixel]) * scale for pixel in pixels[y * width:(y + 1) * width]) * scale
                    for y in range(height))
                self.assertEqual(scaled, expected)

    def pixels(self, *options, yaml=EXAMPLE):
        path, _ = self.render(*options, '--scale', '1', yaml=yaml)
        return decode_png(path)[2]

    def test_zero_and_omitted_interaction_have_no_highlight(self):
        omitted = EXAMPLE.replace('  selection: 0', '  # selection: 0').replace('  edit: 0', '  # edit: 0')
        for view, page, rows in [('song', 1, [24, 42, 60, 78, 96]), ('song', 2, [20, 35, 50]),
                                 ('track', 1, [24, 41, 58, 75, 92, 109]), ('track', 2, [20, 35, 50]),
                                 ('settings', 1, [24, 42, 60, 78, 96]), ('recording', 1, [78])]:
            with self.subTest(view=view, page=page):
                options = ['--view', view, '--page', str(page)]
                empty = self.pixels(*options, yaml=omitted)
                self.assertEqual(empty, self.pixels(*options, '--selection', '0', '--edit', '0'))
                # Left edge of each row is filled white only when highlighted.
                for y in rows:
                    self.assertEqual(empty[y * 128], 0)
                highlighted = self.pixels(*options, '--selection', '1')
                self.assertEqual(highlighted[rows[0] * 128], 255)
                self.assertNotEqual(empty, highlighted)

    def test_selection_uses_one_based_page_fields(self):
        for view, rows in [('song', [24, 42, 60, 78, 96]), ('track', [24, 41, 58, 75, 92, 109]),
                           ('settings', [24, 42, 60, 78, 96])]:
            for selected in range(1, len(rows) + 1):
                with self.subTest(view=view, selected=selected):
                    pixels = self.pixels('--view', view, '--selection', str(selected))
                    self.assertEqual([pixels[y * 128] for y in rows],
                                     [255 if row == selected else 0 for row in range(1, len(rows) + 1)])
        # Track ID must not silently override a requested Song list selection.
        for selected in [1, 2, 3]:
            pixels = self.pixels('--page', '2', '--track', 'bass', '--selection', str(selected))
            self.assertEqual([pixels[y * 128] for y in [20, 35, 50]],
                             [255 if row == selected else 0 for row in [1, 2, 3]])
        plain = self.pixels('--page', '2')
        add_track = self.pixels('--page', '2', '--selection', '4')
        self.assertNotEqual(plain, add_track)
        self.assertEqual(add_track[66 * 128 + 1], 255)

    def test_yaml_and_cli_edit_precedence_and_clearing(self):
        selected = EXAMPLE.replace('selection: 0', 'selection: 2')
        edited = selected.replace('edit: 0', 'edit: 3')
        self.assertEqual(self.pixels(yaml=selected), self.pixels('--selection', '2'))
        self.assertEqual(self.pixels(yaml=edited), self.pixels('--edit', '3'))
        self.assertEqual(self.pixels('--selection', '0', yaml=selected), self.pixels())
        self.assertEqual(self.pixels('--edit', '0', yaml=edited), self.pixels('--selection', '2'))
        self.assertEqual(self.pixels('--edit', '0', '--selection', '0', yaml=edited), self.pixels())
        inline = self.pixels('--edit', '2')
        self.assertNotEqual(inline, self.pixels('--selection', '2'))
        # Length editor: selected label, outlined (not filled) value cell.
        self.assertEqual(inline[42 * 128], 255)
        self.assertEqual(inline[41 * 128 + 60], 255)
        self.assertEqual(inline[43 * 128 + 120], 0)

    def test_list_fields_open_real_popup_with_current_value(self):
        cases = [('song', 3), ('song', 5), ('track', 1), ('track', 2), ('track', 6),
                 ('settings', 1), ('settings', 2), ('settings', 3), ('settings', 4), ('settings', 5)]
        for view, field in cases:
            with self.subTest(view=view, field=field):
                popup = self.pixels('--view', view, '--edit', str(field))
                self.assertNotEqual(popup, self.pixels('--view', view, '--selection', str(field)))
                # Waveshare's one-pixel pen draws the border at x=5..120, y=22..103.
                self.assertEqual(popup[22 * 128 + 5:22 * 128 + 121], bytes([255]) * 116)
                self.assertEqual(popup[103 * 128 + 5:103 * 128 + 121], bytes([255]) * 116)
        # The highlighted option corresponds to the YAML value, not always the first item.
        for bars in [1, 2, 4]:
            pixels = self.pixels('--edit', '5', yaml=EXAMPLE.replace('bars: 2', f'bars: {bars}'))
            self.assertEqual([pixels[y * 128 + 10] for y in [48, 66, 84]],
                             [255 if value == bars else 0 for value in [1, 2, 4]])
        # Different current values change the popup's selected row/window.
        for view, field, before, after in [
            ('song', 3, '[4, 4]', '[7, 8]'),
            ('song', 3, '[4, 4]', '[11, 8]'),  # Preserve a custom signature.
            ('song', 5, 'bars: 2', 'bars: 4'),
            ('track', 6, 'send_sync_ppqn: 24', 'send_sync_ppqn: 25'),
            ('settings', 3, 'clock_input_ppqn: 16', 'clock_input_ppqn: 20'),
            ('settings', 1, 'clock_source: internal', 'clock_source: sync_in'),
        ]:
            with self.subTest(view=view, field=field, value=after):
                original = self.pixels('--view', view, '--edit', str(field))
                changed = self.pixels('--view', view, '--edit', str(field), yaml=EXAMPLE.replace(before, after))
                # Compare popup contents only, excluding the underlying parameter rows.
                crop = lambda pixels: b''.join(pixels[y * 128 + 7:y * 128 + 121] for y in range(24, 104))
                self.assertNotEqual(crop(original), crop(changed))

    def test_long_lists_scroll_and_validate_their_own_rows(self):
        tracks = 'tracks:\n' + ''.join(f'  - {{id: t{i}, name: Track {i}}}\n' for i in range(1, 13))
        first = self.pixels('--page', '2', '--selection', '1', yaml=tracks)
        last = self.pixels('--page', '2', '--selection', '12', yaml=tracks)
        self.assertNotEqual(first, last)
        self.assertEqual(last[95 * 128], 255)  # Track 12, followed by Add Track.
        self.render('--page', '2', '--selection', '13', yaml=tracks)
        self.render('--page', '2', '--selection', '14', yaml=tracks, success=False)
        lanes = 'tracks:\n  - id: t1\n    controllers:\n' + ''.join(
            f'      - {{key: "cc:{i}", label: "CC {i}"}}\n' for i in range(1, 13))
        first = self.pixels('--view', 'track', '--page', '2', '--selection', '1', yaml=lanes)
        last = self.pixels('--view', 'track', '--page', '2', '--selection', '12', yaml=lanes)
        self.assertNotEqual(first, last)
        self.assertEqual(last[110 * 128], 255)
        self.render('--view', 'track', '--page', '2', '--selection', '13', yaml=lanes, success=False)

    def test_models_rotations_and_font_boundaries(self):
        for model, dimensions in [('oled_0in91', (128, 32)), ('oled_1in3', (64, 128)), ('oled_1in32', (128, 96)),
                                  ('oled_1in5', (128, 128)), ('oled_1in5_b', (128, 128)),
                                  ('oled_1in51', (64, 128)), ('oled_1in54', (64, 128)), ('oled_2in42', (64, 128))]:
            for rotation in [0, 90, 180, 270]:
                with self.subTest(model=model, rotation=rotation):
                    scene = EXAMPLE.replace('model: oled_1in5_b', f'model: {model}').replace('rotation: 0', f'rotation: {rotation}')
                    scene = scene.replace('Midnight Drive', 'Żółć\t' + 'Long title ' * 15)
                    output, _ = self.render('--scale', '1', yaml=scene)
                    self.assertEqual(decode_png(output)[:2], dimensions)
                    popup, _ = self.render('--scale', '1', '--edit', '3', yaml=scene)
                    self.assertEqual(decode_png(popup)[:2], dimensions)

    def test_invalid_cli_values_are_rejected(self):
        for options in [('--view', 'unknown'), ('--page', '0'), ('--page', '3'), ('--page', '-1'),
                        ('--page', '1abc'), ('--view', 'chords', '--page', '2'), ('--scale', '0'), ('--scale', '17'),
                        ('--track', 'missing'), ('--selection', '-1'), ('--edit', '-1'),
                        ('--selection', '6'), ('--edit', '6'), ('--selection', '1abc'), ('--edit', '4294967296'),
                        ('--view', 'chords', '--selection', '1'), ('--view', 'settings', '--page', '2', '--edit', '1'),
                        ('--view', 'song', '--page', '2', '--edit', '1'),
                        ('--view', 'track', '--page', '2', '--edit', '1'),
                        ('--selection', '1', '--selection', '2'), ('--edit',), ('--bogus', '1')]:
            with self.subTest(options=options):
                self.render(*options, success=False)

    def test_invalid_yaml_is_reported(self):
        for scene in ['', '[]', 'song: [', 'song: {}\nsong: {}', 'settings: []', 'tracks: false',
                      'song: {bpm: .nan}', 'song: {time_signature: [4, 3]}', 'song: {time_signature: "4/4"}',
                      'song: {count_in: {bars: -1}}', 'song: {tempoo: 120}', 'display: {rotation: 45}',
                      'display: {model: missing}', 'tracks: [{id: bass}, {id: bass}]', 'tracks: [{}]',
                      'tracks: [{id: bass, channel_out: 17}]', 'render: {page: -1}',
                      'render: {selection: -1}', 'render: {edit: -1}', 'render: {edit: true}',
                      'render: {selection: 1.5}', 'render: {edit: 6}',
                      'render: {view: track, page: 2, selection: 1}',
                      'render: {view: track, edit: 1}',
                      'display: {layout: compact}\nrender: {view: settings, selection: 1}']:
            with self.subTest(yaml=scene):
                self.render(yaml=scene, success=False)

    def test_missing_files_and_help(self):
        for options in [[], ['--input'], ['--input', str(self.root / 'missing'), '--output', str(self.root / 'x.png')],
                        ['--input', str(self.root / 'scene.yaml'), '--output', str(self.root / 'missing/x.png')]]:
            (self.root / 'scene.yaml').write_text(EXAMPLE)
            result = subprocess.run([str(BINARY), *options], capture_output=True, text=True, timeout=5)
            self.assertNotEqual(result.returncode, 0)
        for option in ['--help', '--list-views']:
            result = subprocess.run([str(BINARY), option], capture_output=True, text=True, timeout=5)
            self.assertEqual(result.returncode, 0)
            self.assertIn('song', result.stdout)


if __name__ == '__main__':
    unittest.main(verbosity=2)
