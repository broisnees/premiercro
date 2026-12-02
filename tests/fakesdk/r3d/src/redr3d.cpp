// The stand-in REDR3D-x64.so: draws the frame.
#include <cstddef>
#include <cstdint>

extern "C" __attribute__((visibility("default"))) int redr3d_decode(size_t index, size_t width, size_t height, uint16_t *out, size_t bytesPerRow)
{
    for (size_t y = 0; y < height; ++y) {
        uint16_t *row = reinterpret_cast<uint16_t *>(reinterpret_cast<uint8_t *>(out) + y * bytesPerRow);
        for (size_t x = 0; x < width; ++x) {
            row[x * 3] = uint16_t((index * 8 % 256) << 8);
            row[x * 3 + 1] = uint16_t((x * 255 / (width > 1 ? width - 1 : 1)) << 8);
            row[x * 3 + 2] = uint16_t((y * 255 / (height > 1 ? height - 1 : 1)) << 8);
        }
    }
    return 0;
}
