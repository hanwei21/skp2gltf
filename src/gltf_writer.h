#pragma once

#include <cstdint>
#include <string>
#include <vector>

// Minimal glTF 2.0 binary (.glb) builder: enough for static textured triangle meshes.
namespace gltf {

enum ComponentType {
  kComponentFloat = 5126,
  kComponentUnsignedInt = 5125,
};

enum BufferTarget {
  kTargetArrayBuffer = 34962,
  kTargetElementArrayBuffer = 34963,
};

struct Document {
  struct BufferView {
    size_t byteOffset = 0;
    size_t byteLength = 0;
    int target = 0;  // 0 = unspecified (images)
  };
  struct Accessor {
    int bufferView = -1;
    int componentType = 0;
    size_t count = 0;
    const char* type = "";
    bool hasMinMax = false;
    float mn[3] = {0.0f, 0.0f, 0.0f};
    float mx[3] = {0.0f, 0.0f, 0.0f};
  };
  struct Primitive {
    int position = -1;
    int normal = -1;
    int texcoord = -1;
    int indices = -1;
    int material = -1;
  };
  struct Mesh {
    std::string name;
    std::vector<Primitive> primitives;
    // Mesh vertices are stored relative to this local offset (glTF space) to keep
    // float32 positions precise for models far from the origin.
    float center[3] = {0.0f, 0.0f, 0.0f};
  };
  struct Material {
    std::string name;
    float baseColor[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    int baseColorTexture = -1;
    bool doubleSided = false;
    bool blend = false;
  };
  struct Texture {
    int source = -1;  // image index
  };
  struct Image {
    std::string mimeType;
    std::string name;
    int bufferView = -1;
  };
  struct Node {
    std::string name;
    int mesh = -1;
    std::vector<int> children;
    bool hasMatrix = false;
    double matrix[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};  // column-major
  };

  std::vector<uint8_t> bin;
  std::vector<BufferView> bufferViews;
  std::vector<Accessor> accessors;
  std::vector<Mesh> meshes;
  std::vector<Material> materials;
  std::vector<Texture> textures;
  std::vector<Image> images;
  std::vector<Node> nodes;
  std::vector<int> sceneNodes;
  std::string generator;

  // Appends a 4-byte aligned blob to the binary buffer; returns its bufferView index.
  int AddBlob(const void* data, size_t size, int target);

  // float32 vec3/vec2 accessor from tightly packed floats.
  int AddFloatAccessor(const float* data, size_t count, int components, bool withMinMax);
  // uint32 scalar index accessor.
  int AddIndexAccessor(const uint32_t* data, size_t count);

  bool WriteGlb(const std::wstring& path, std::string* error) const;
  std::string BuildJson() const;
};

}  // namespace gltf
