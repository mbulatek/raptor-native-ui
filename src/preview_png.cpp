#include "raptor_ui/preview.hpp"

#include <array>
#include <fstream>
#include <stdexcept>
#include <string_view>
#include <vector>
#include <zlib.h>

namespace raptor::ui {
namespace {

void append_u32(std::vector<std::uint8_t>& bytes, std::uint32_t value) {
    for (int shift : {24, 16, 8, 0}) bytes.push_back(static_cast<std::uint8_t>(value >> shift));
}

void chunk(std::ostream& output, std::string_view type, const std::vector<std::uint8_t>& data) {
    std::vector<std::uint8_t> bytes;
    append_u32(bytes, static_cast<std::uint32_t>(data.size()));
    bytes.insert(bytes.end(), type.begin(), type.end());
    bytes.insert(bytes.end(), data.begin(), data.end());
    const auto crc = crc32(0, bytes.data() + 4, static_cast<uInt>(bytes.size() - 4));
    append_u32(bytes, static_cast<std::uint32_t>(crc));
    output.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

} // namespace

void write_preview_png(const std::filesystem::path& path, const FrameRenderer& renderer, std::uint32_t scale) {
    if (scale == 0 || scale > 16) throw std::runtime_error("scale must be in 1..16");
    const std::uint32_t width = renderer.width() * scale;
    const std::uint32_t height = renderer.height() * scale;
    const auto pixels = renderer.grayscale();
    std::vector<std::uint8_t> rows(static_cast<std::size_t>(width + 1) * height);
    for (std::uint32_t y = 0; y < height; ++y) {
        const auto row = static_cast<std::size_t>(y) * (width + 1);
        rows[row] = 0; // PNG filter: None. Integer scaling preserves OLED pixels.
        for (std::uint32_t x = 0; x < width; ++x)
            rows[row + 1 + x] = pixels[static_cast<std::size_t>(y / scale) * renderer.width() + x / scale];
    }
    uLongf size = compressBound(static_cast<uLong>(rows.size()));
    std::vector<std::uint8_t> compressed(size);
    if (compress2(compressed.data(), &size, rows.data(), static_cast<uLong>(rows.size()), Z_BEST_COMPRESSION) != Z_OK)
        throw std::runtime_error("PNG compression failed");
    compressed.resize(size);
    std::ofstream output(path, std::ios::binary);
    if (!output) throw std::runtime_error("Cannot open PNG output: " + path.string());
    constexpr std::array<std::uint8_t, 8> signature {137, 80, 78, 71, 13, 10, 26, 10};
    output.write(reinterpret_cast<const char*>(signature.data()), signature.size());
    std::vector<std::uint8_t> header;
    append_u32(header, width);
    append_u32(header, height);
    header.insert(header.end(), {8, 0, 0, 0, 0}); // 8-bit grayscale, no interlacing.
    chunk(output, "IHDR", header);
    chunk(output, "IDAT", compressed);
    chunk(output, "IEND", {});
    output.close();
    if (!output) throw std::runtime_error("Failed writing PNG output: " + path.string());
}

} // namespace raptor::ui
