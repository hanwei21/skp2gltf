#pragma once

#include <cstdint>
#include <vector>

namespace skp2gltf {

// Encodes straight-alpha RGBA8 pixels into a PNG byte stream.
bool EncodePngRgba(const uint8_t* rgba, int width, int height, std::vector<uint8_t>& out);

}  // namespace skp2gltf
