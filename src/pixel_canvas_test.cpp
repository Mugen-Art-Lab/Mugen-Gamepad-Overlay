// SPDX-FileCopyrightText: 2026 Mugen Art Lab
// SPDX-License-Identifier: GPL-2.0-or-later

#include "pixel_canvas.hpp"

#include <cstdint>
#include <iostream>
#include <vector>

namespace {

void reference_blit(std::vector<uint8_t> &destination, uint32_t destination_width,
                    uint32_t destination_height, const uint8_t *source,
                    uint32_t source_width, uint32_t source_height,
                    int source_x, int source_y, int width, int height,
                    int dest_x, int dest_y)
{
    for (int row = 0; row < height; ++row) {
        const int sy = source_y + row;
        const int dy = dest_y + row;
        if (sy < 0 || sy >= static_cast<int>(source_height) ||
            dy < 0 || dy >= static_cast<int>(destination_height))
            continue;

        for (int col = 0; col < width; ++col) {
            const int sx = source_x + col;
            const int dx = dest_x + col;
            if (sx < 0 || sx >= static_cast<int>(source_width) ||
                dx < 0 || dx >= static_cast<int>(destination_width))
                continue;

            const size_t source_index =
                (static_cast<size_t>(sy) * source_width + static_cast<uint32_t>(sx)) * 4U;
            const size_t destination_index =
                (static_cast<size_t>(dy) * destination_width + static_cast<uint32_t>(dx)) * 4U;
            const uint32_t alpha = source[source_index + 3U];
            if (alpha == 0U)
                continue;

            const uint32_t inverse_alpha = 255U - alpha;
            if (alpha == 255U) {
                destination[destination_index + 0U] = source[source_index + 0U];
                destination[destination_index + 1U] = source[source_index + 1U];
                destination[destination_index + 2U] = source[source_index + 2U];
                destination[destination_index + 3U] = 255U;
                continue;
            }

            for (size_t channel = 0; channel < 3U; ++channel) {
                destination[destination_index + channel] = static_cast<uint8_t>(
                    (static_cast<uint32_t>(source[source_index + channel]) * alpha +
                     static_cast<uint32_t>(destination[destination_index + channel]) *
                         inverse_alpha) / 255U);
            }
            destination[destination_index + 3U] = static_cast<uint8_t>(
                alpha + (static_cast<uint32_t>(destination[destination_index + 3U]) *
                         inverse_alpha) / 255U);
        }
    }
}

bool run_case(const std::vector<uint8_t> &source, uint32_t source_width,
              uint32_t source_height, int source_x, int source_y, int width, int height,
              int dest_x, int dest_y, const char *name)
{
    constexpr uint32_t destination_width = 9;
    constexpr uint32_t destination_height = 7;
    mugen::PixelCanvas canvas(destination_width, destination_height);
    canvas.clear({37, 83, 129, 137});

    const size_t byte_count =
        static_cast<size_t>(destination_width) * destination_height * 4U;
    std::vector<uint8_t> expected(canvas.data(), canvas.data() + byte_count);

    reference_blit(expected, destination_width, destination_height, source.data(),
                   source_width, source_height, source_x, source_y, width, height,
                   dest_x, dest_y);
    canvas.blit_rgba(source.data(), source_width, source_height, source_x, source_y,
                     width, height, dest_x, dest_y);

    for (size_t i = 0; i < byte_count; ++i) {
        if (canvas.data()[i] != expected[i]) {
            std::cerr << "Pixel mismatch in " << name << " at byte " << i
                      << ": got " << static_cast<unsigned int>(canvas.data()[i])
                      << ", expected " << static_cast<unsigned int>(expected[i]) << '\n';
            return false;
        }
    }
    return true;
}

} // namespace

int main()
{
    constexpr uint32_t source_width = 7;
    constexpr uint32_t source_height = 6;
    std::vector<uint8_t> source(
        static_cast<size_t>(source_width) * source_height * 4U);
    for (size_t pixel = 0; pixel < source.size() / 4U; ++pixel) {
        source[pixel * 4U + 0U] = static_cast<uint8_t>((pixel * 29U + 11U) & 0xFFU);
        source[pixel * 4U + 1U] = static_cast<uint8_t>((pixel * 47U + 23U) & 0xFFU);
        source[pixel * 4U + 2U] = static_cast<uint8_t>((pixel * 71U + 41U) & 0xFFU);
        source[pixel * 4U + 3U] = static_cast<uint8_t>((pixel * 37U + 3U) & 0xFFU);
    }

    if (!run_case(source, source_width, source_height, 0, 0, 7, 6, 1, 1,
                  "fully-contained mixed alpha"))
        return 1;
    if (!run_case(source, source_width, source_height, -2, -1, 8, 7, 0, 0,
                  "negative source origin"))
        return 2;
    if (!run_case(source, source_width, source_height, 1, 1, 7, 5, -2, 3,
                  "negative destination origin"))
        return 3;
    if (!run_case(source, source_width, source_height, 0, 0, 7, 6, 7, 5,
                  "bottom-right clipping"))
        return 4;
    if (!run_case(source, source_width, source_height, 100, 100, 3, 3, 0, 0,
                  "source completely outside"))
        return 5;
    if (!run_case(source, source_width, source_height, 0, 0, 7, 6, 30, 30,
                  "destination completely outside"))
        return 6;

    std::cout << "PixelCanvas blit_rgba clipping and alpha tests passed.\n";
    return 0;
}
