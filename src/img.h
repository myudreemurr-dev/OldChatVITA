// Pictures: decoding (JPEG, PNG, WebP) to RGBA, square resizing, JPEG writing.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

struct Image {
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;
    bool ok() const { return w > 0 && h > 0; }
};
Image img_decode(const std::string &data);
Image img_square(const Image &in, int side);        // centre crop, then resize
std::string img_jpeg(const Image &in, int quality); // "" on failure
