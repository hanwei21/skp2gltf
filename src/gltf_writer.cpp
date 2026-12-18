#include "gltf_writer.h"

#include <windows.h>

#include <fcntl.h>
#include <io.h>

#include <cmath>
#include <cstdio>
#include <cstring>

#include "util.h"

namespace gltf {

namespace {

void AppendEscaped(std::string& out, const std::string& s) {
  out += '"';
  for (size_t i = 0; i < s.size(); ++i) {
    unsigned char c = (unsigned char)s[i];
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\b': out += "\\b"; break;
      case '\f': out += "\\f"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (c < 0x20) {
          char buf[8];
          snprintf(buf, sizeof(buf), "\\u%04x", (unsigned)c);
          out += buf;
        } else {
          out += (char)c;
        }
    }
  }
  out += '"';
}

void AppendNum(std::string& out, double v, int prec) {
  if (!(v == v) || v > 1e300 || v < -1e300) v = 0.0;  // NaN / inf guard
  char buf[64];
  snprintf(buf, sizeof(buf), "%.*g", prec, v);
  out += buf;
}

void AppendUint(std::string& out, size_t v) {
  char buf[32];
  snprintf(buf, sizeof(buf), "%llu", (unsigned long long)v);
  out += buf;
}

}  // namespace

int Document::AddBlob(const void* data, size_t size, int target) {
  while (bin.size() % 4 != 0) bin.push_back(0);
  BufferView bv;
  bv.byteOffset = bin.size();
  bv.byteLength = size;
  bv.target = target;
  if (size > 0) {
    const uint8_t* p = static_cast<const uint8_t*>(data);
    bin.insert(bin.end(), p, p + size);
  }
  bufferViews.push_back(bv);
  return (int)bufferViews.size() - 1;
}

int Document::AddFloatAccessor(const float* data, size_t count, int components, bool withMinMax) {
  int bv = AddBlob(data, count * (size_t)components * sizeof(float), kTargetArrayBuffer);
  Accessor a;
  a.bufferView = bv;
  a.componentType = kComponentFloat;
  a.count = count;
  a.type = components == 3 ? "VEC3" : "VEC2";
  a.hasMinMax = withMinMax;
  if (withMinMax && components == 3 && count > 0) {
    float mn[3] = {data[0], data[1], data[2]};
    float mx[3] = {data[0], data[1], data[2]};
    for (size_t i = 1; i < count; ++i) {
      for (int c = 0; c < 3; ++c) {
        float v = data[i * 3 + c];
        if (v < mn[c]) mn[c] = v;
        if (v > mx[c]) mx[c] = v;
      }
    }
    for (int c = 0; c < 3; ++c) {
      a.mn[c] = mn[c];
      a.mx[c] = mx[c];
    }
  }
  accessors.push_back(a);
  return (int)accessors.size() - 1;
}

int Document::AddIndexAccessor(const uint32_t* data, size_t count) {
  int bv = AddBlob(data, count * sizeof(uint32_t), kTargetElementArrayBuffer);
  Accessor a;
  a.bufferView = bv;
  a.componentType = kComponentUnsignedInt;
  a.count = count;
  a.type = "SCALAR";
  accessors.push_back(a);
  return (int)accessors.size() - 1;
}

std::string Document::BuildJson() const {
  std::string j;
  j.reserve(4096);
  j += "{\"asset\":{\"version\":\"2.0\",\"generator\":";
  AppendEscaped(j, generator);
  j += "},\"scene\":0,\"scenes\":[{\"nodes\":[";
  for (size_t i = 0; i < sceneNodes.size(); ++i) {
    if (i) j += ',';
    AppendNum(j, sceneNodes[i], 12);
  }
  j += "]}],\"nodes\":[";
  for (size_t i = 0; i < nodes.size(); ++i) {
    const Node& n = nodes[i];
    if (i) j += ',';
    j += '{';
    bool first = true;
    if (!n.name.empty()) {
      j += "\"name\":";
      AppendEscaped(j, n.name);
      first = false;
    }
    if (n.mesh >= 0) {
      if (!first) j += ',';
      j += "\"mesh\":";
      AppendNum(j, n.mesh, 12);
      first = false;
    }
    if (!n.children.empty()) {
      if (!first) j += ',';
      j += "\"children\":[";
      for (size_t c = 0; c < n.children.size(); ++c) {
        if (c) j += ',';
        AppendNum(j, n.children[c], 12);
      }
      j += ']';
      first = false;
    }
    if (n.hasMatrix) {
      if (!first) j += ',';
      j += "\"matrix\":[";
      for (int k = 0; k < 16; ++k) {
        if (k) j += ',';
        AppendNum(j, n.matrix[k], 10);
      }
      j += ']';
    }
    j += '}';
  }
  j += "],\"meshes\":[";
  for (size_t i = 0; i < meshes.size(); ++i) {
    const Mesh& m = meshes[i];
    if (i) j += ',';
    j += '{';
    if (!m.name.empty()) {
      j += "\"name\":";
      AppendEscaped(j, m.name);
      j += ',';
    }
    j += "\"primitives\":[";
    for (size_t p = 0; p < m.primitives.size(); ++p) {
      const Primitive& pr = m.primitives[p];
      if (p) j += ',';
      j += "{\"attributes\":{\"POSITION\":";
      AppendNum(j, pr.position, 12);
      if (pr.normal >= 0) {
        j += ",\"NORMAL\":";
        AppendNum(j, pr.normal, 12);
      }
      if (pr.texcoord >= 0) {
        j += ",\"TEXCOORD_0\":";
        AppendNum(j, pr.texcoord, 12);
      }
      j += '}';
      if (pr.indices >= 0) {
        j += ",\"indices\":";
        AppendNum(j, pr.indices, 12);
      }
      if (pr.material >= 0) {
        j += ",\"material\":";
        AppendNum(j, pr.material, 12);
      }
      j += ",\"mode\":4}";
    }
    j += "]}";
  }
  j += "],\"materials\":[";
  for (size_t i = 0; i < materials.size(); ++i) {
    const Material& m = materials[i];
    if (i) j += ',';
    j += "{\"name\":";
    AppendEscaped(j, m.name);
    j += ",\"pbrMetallicRoughness\":{\"baseColorFactor\":[";
    for (int c = 0; c < 4; ++c) {
      if (c) j += ',';
      AppendNum(j, m.baseColor[c], 7);
    }
    j += ']';
    if (m.baseColorTexture >= 0) {
      j += ",\"baseColorTexture\":{\"index\":";
      AppendNum(j, m.baseColorTexture, 12);
      j += '}';
    }
    j += ",\"metallicFactor\":0,\"roughnessFactor\":1}";
    if (m.doubleSided) j += ",\"doubleSided\":true";
    if (m.blend) j += ",\"alphaMode\":\"BLEND\"";
    j += '}';
  }
  j += "],\"textures\":[";
  for (size_t i = 0; i < textures.size(); ++i) {
    if (i) j += ',';
    j += "{\"source\":";
    AppendNum(j, textures[i].source, 12);
    j += ",\"sampler\":0}";
  }
  j += "],\"images\":[";
  for (size_t i = 0; i < images.size(); ++i) {
    const Image& im = images[i];
    if (i) j += ',';
    j += "{\"bufferView\":";
    AppendNum(j, im.bufferView, 12);
    j += ",\"mimeType\":";
    AppendEscaped(j, im.mimeType);
    if (!im.name.empty()) {
      j += ",\"name\":";
      AppendEscaped(j, im.name);
    }
    j += '}';
  }
  j += "],\"samplers\":[{\"magFilter\":9729,\"minFilter\":9987,\"wrapS\":10497,\"wrapT\":10497}]";

  j += ",\"accessors\":[";
  for (size_t i = 0; i < accessors.size(); ++i) {
    const Accessor& a = accessors[i];
    if (i) j += ',';
    j += "{\"bufferView\":";
    AppendNum(j, a.bufferView, 12);
    j += ",\"componentType\":";
    AppendNum(j, a.componentType, 12);
    j += ",\"count\":";
    AppendUint(j, a.count);
    j += ",\"type\":\"";
    j += a.type;
    j += '"';
    if (a.hasMinMax) {
      j += ",\"min\":[";
      for (int c = 0; c < 3; ++c) {
        if (c) j += ',';
        AppendNum(j, a.mn[c], 9);
      }
      j += "],\"max\":[";
      for (int c = 0; c < 3; ++c) {
        if (c) j += ',';
        AppendNum(j, a.mx[c], 9);
      }
      j += ']';
    }
    j += '}';
  }
  j += "],\"bufferViews\":[";
  for (size_t i = 0; i < bufferViews.size(); ++i) {
    const BufferView& bv = bufferViews[i];
    if (i) j += ',';
    j += "{\"buffer\":0,\"byteOffset\":";
    AppendUint(j, bv.byteOffset);
    j += ",\"byteLength\":";
    AppendUint(j, bv.byteLength);
    if (bv.target != 0) {
      j += ",\"target\":";
      AppendNum(j, bv.target, 12);
    }
    j += '}';
  }
  j += "],\"buffers\":[{\"byteLength\":";
  AppendUint(j, bin.size());
  j += "}]}";
  return j;
}

bool Document::WriteGlb(const std::wstring& path, std::string* error) const {
  std::string json = BuildJson();
  size_t jsonLen = (json.size() + 3) & ~(size_t)3;
  size_t binLen = (bin.size() + 3) & ~(size_t)3;
  uint64_t total = 12 + 8 + (uint64_t)jsonLen + 8 + (uint64_t)binLen;
  if (total > 0xFFFFFFFFull) {
    if (error) *error = "output exceeds 4 GiB GLB limit";
    return false;
  }

  HANDLE handle =
      CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (handle == INVALID_HANDLE_VALUE) {
    if (error)
      *error = "cannot open output file for writing (winerr=" + std::to_string((unsigned long)GetLastError()) + ")";
    return false;
  }
  int fd = _open_osfhandle((intptr_t)handle, _O_BINARY);
  FILE* f = fd >= 0 ? _fdopen(fd, "wb") : nullptr;
  if (!f) {
    if (fd >= 0) _close(fd); else CloseHandle(handle);
    if (error) *error = "cannot open output file for writing";
    return false;
  }

  uint8_t header[12];
  uint32_t u32[2];
  u32[0] = 0x46546C67u;  // "glTF"
  u32[1] = 2;
  memcpy(header, u32, 8);
  uint32_t total32 = (uint32_t)total;
  memcpy(header + 8, &total32, 4);
  bool ok = fwrite(header, 1, 12, f) == 12;

  uint32_t jsonChunk[2] = {(uint32_t)jsonLen, 0x4E4F534Au};  // "JSON"
  if (ok) ok = fwrite(jsonChunk, 1, 8, f) == 8;
  if (ok) ok = fwrite(json.data(), 1, json.size(), f) == json.size();
  if (ok) {
    size_t pad = jsonLen - json.size();
    if (pad) {
      const char spaces[4] = {' ', ' ', ' ', ' '};
      ok = fwrite(spaces, 1, pad, f) == pad;
    }
  }
  uint32_t binChunk[2] = {(uint32_t)binLen, 0x004E4942u};  // "BIN\0"
  if (ok) ok = fwrite(binChunk, 1, 8, f) == 8;
  if (ok && !bin.empty()) ok = fwrite(bin.data(), 1, bin.size(), f) == bin.size();
  if (ok) {
    size_t pad = binLen - bin.size();
    if (pad) {
      const uint8_t zeros[4] = {0, 0, 0, 0};
      ok = fwrite(zeros, 1, pad, f) == pad;
    }
  }
  if (fclose(f) != 0) ok = false;
  if (!ok && error) *error = "failed writing output file";
  return ok;
}

}  // namespace gltf
