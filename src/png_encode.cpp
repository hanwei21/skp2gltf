#include "png_encode.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#include "stb_image_write.h"

namespace skp2gltf {

namespace {
void AppendToVector(void* context, void* data, int size) {
  if (!context || !data || size <= 0) return;
  std::vector<uint8_t>* out = static_cast<std::vector<uint8_t>*>(context);
  const uint8_t* p = static_cast<const uint8_t*>(data);
  out->insert(out->end(), p, p + size);
}
}  // namespace

bool EncodePngRgba(const uint8_t* rgba, int width, int height, std::vector<uint8_t>& out) {
  out.clear();
  if (!rgba || width <= 0 || height <= 0) return false;
  out.reserve((size_t)width * (size_t)height / 2 + 1024);
  int rc = stbi_write_png_to_func(&AppendToVector, &out, width, height, 4, rgba, width * 4);
  if (rc == 0 || out.empty()) {
    out.clear();
    return false;
  }
  return true;
}

}  // namespace skp2gltf
