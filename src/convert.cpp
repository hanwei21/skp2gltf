#include "convert.h"

#include <SketchUpAPI/sketchup.h>

#include <windows.h>

#include <cfloat>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "gltf_writer.h"
#include "png_encode.h"
#include "util.h"

using namespace skp2gltf;

namespace {

const double kInchToMeter = 0.0254;

const char* SuResultName(SUResult r) {
  switch (r) {
    case SU_ERROR_NONE: return "OK";
    case SU_ERROR_NULL_POINTER_INPUT: return "NULL_POINTER_INPUT";
    case SU_ERROR_INVALID_INPUT: return "INVALID_INPUT";
    case SU_ERROR_NULL_POINTER_OUTPUT: return "NULL_POINTER_OUTPUT";
    case SU_ERROR_INVALID_OUTPUT: return "INVALID_OUTPUT";
    case SU_ERROR_OVERWRITE_VALID: return "OVERWRITE_VALID";
    case SU_ERROR_GENERIC: return "GENERIC";
    case SU_ERROR_NO_DATA: return "NO_DATA";
    case SU_ERROR_INSUFFICIENT_SIZE: return "INSUFFICIENT_SIZE";
    case SU_ERROR_UNSUPPORTED: return "UNSUPPORTED";
    case SU_ERROR_SERIALIZATION: return "SERIALIZATION";
    default: return "OTHER";
  }
}

std::string FormatSuError(const char* what, SUResult r) {
  return std::string(what) + " failed (SUResult=" + std::to_string((int)r) + " " + SuResultName(r) + ")";
}

template <typename Fn>
std::string ReadSUString(Fn fn) {
  SUStringRef s = SU_INVALID;
  if (SUStringCreate(&s) != SU_ERROR_NONE) return std::string();
  std::string out;
  if (fn(&s) == SU_ERROR_NONE) {
    size_t len = 0;
    if (SUStringGetUTF8Length(s, &len) == SU_ERROR_NONE && len > 0) {
      std::vector<char> buf(len + 2, '\0');
      size_t got = 0;
      if (SUStringGetUTF8(s, len + 1, buf.data(), &got) == SU_ERROR_NONE)
        out.assign(buf.data(), got);
    }
  }
  SUStringRelease(&s);
  return out;
}

// ---------------------------------------------------------------------------
// Matrices. SketchUp uses row vectors (p' = p * M), 4x4 row-major, translation
// in values[12..14]. glTF stores column-vector matrices as 16 column-major
// numbers. Axis conversion A maps SketchUp (inches, Z-up) to glTF (meters, Y-up):
//   (x, y, z) -> (0.0254 x, 0.0254 z, -0.0254 y)
// For a chain p_w = p * M1 * M2 the glTF local matrices are B * Mi * A where
// B = A^-1.
struct Mat4 {
  double m[16];
};

Mat4 IdentityM() {
  Mat4 r;
  memset(r.m, 0, sizeof(r.m));
  r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.0;
  return r;
}

Mat4 MulM(const Mat4& a, const Mat4& b) {
  Mat4 r;
  for (int i = 0; i < 4; ++i) {
    for (int j = 0; j < 4; ++j) {
      double s = 0.0;
      for (int k = 0; k < 4; ++k) s += a.m[i * 4 + k] * b.m[k * 4 + j];
      r.m[i * 4 + j] = s;
    }
  }
  return r;
}

Mat4 AxisA() {
  Mat4 a;
  memset(a.m, 0, sizeof(a.m));
  a.m[0] = kInchToMeter;            // A[0][0]
  a.m[2 * 4 + 1] = kInchToMeter;    // A[2][1]: y' = s * z
  a.m[1 * 4 + 2] = -kInchToMeter;   // A[1][2]: z' = -s * y
  a.m[15] = 1.0;
  return a;
}

Mat4 AxisB() {
  Mat4 b;
  memset(b.m, 0, sizeof(b.m));
  b.m[0] = 1.0 / kInchToMeter;           // B[0][0]
  b.m[2 * 4 + 1] = -1.0 / kInchToMeter;  // B[2][1]
  b.m[1 * 4 + 2] = 1.0 / kInchToMeter;   // B[1][2]
  b.m[15] = 1.0;
  return b;
}

// Converts a SketchUp transform into the flat 16-value layout used by both:
//  - a row-major row-vector matrix (g): p_parent_row = p_local_row * g
//  - a column-major column-vector glTF matrix: the same flat layout.
void SkpToGltfMatrix(const SUTransformation& t, double outFlat[16]) {
  Mat4 m;
  memcpy(m.m, t.values, sizeof(double) * 16);
  static const Mat4 a = AxisA();
  static const Mat4 b = AxisB();
  Mat4 g = MulM(MulM(b, m), a);
  memcpy(outFlat, g.m, sizeof(double) * 16);
}

SUTransformation IdentitySuXf() {
  SUTransformation t;
  memset(&t, 0, sizeof(t));
  t.values[0] = t.values[5] = t.values[10] = t.values[15] = 1.0;
  return t;
}

std::wstring MakeTempTexturePath(const std::string& ext) {
  static unsigned counter = 0;
  ++counter;
  wchar_t buf[80];
  swprintf_s(buf, L"skp2gltf_%lu_%llu_%u.", (unsigned long)GetCurrentProcessId(),
             (unsigned long long)GetTickCount64(), counter);
  return TempDirPath() + std::wstring(buf) + Utf8ToWide(ext);
}

struct MatKey {
  const void* mat;
  bool doubleSided;
  bool operator<(const MatKey& o) const {
    if (mat != o.mat) return mat < o.mat;
    return doubleSided < o.doubleSided;
  }
};

struct TexKey {
  const void* tex;
  bool colorized;
  bool operator<(const TexKey& o) const {
    if (tex != o.tex) return tex < o.tex;
    return colorized < o.colorized;
  }
};

struct DefKey {
  const void* def;
  const void* inherited;
  bool operator<(const DefKey& o) const {
    if (def != o.def) return def < o.def;
    return inherited < o.inherited;
  }
};

struct PrimBuf {
  int material = -1;
  std::vector<float> pos;
  std::vector<float> nrm;
  std::vector<float> uv;
  std::vector<uint32_t> idx;
};

class Converter {
 public:
  Converter(const ConvertOptions& options, ConvertStats& stats) : opt_(options), stats_(stats) {}

  bool Run(const std::wstring& skpPath, const std::wstring& glbPath, std::string* error);

 private:
  const ConvertOptions& opt_;
  ConvertStats& stats_;
  SUModelRef model_ = SU_INVALID;
  gltf::Document doc_;

  std::map<MatKey, int> matCache_;
  std::map<TexKey, int> imageCache_;
  std::map<DefKey, int> defMeshCache_;

  bool IsVisible(SUDrawingElementRef de) const;
  SUMaterialRef InheritMaterial(SUMaterialRef parent, SUDrawingElementRef de) const;
  bool GetMaterialTexture(SUMaterialRef mat, SUTextureRef* texOut) const;

  int GetOrCreateMaterial(SUMaterialRef mat, bool doubleSided);
  int GetOrCreateImage(SUTextureRef tex, bool colorized);
  bool ExtractOriginalTexture(SUTextureRef tex, std::vector<uint8_t>& bytes, std::string& mime);
  bool EncodeImageRepPng(SUTextureRef tex, bool colorized, std::vector<uint8_t>& bytes);

  void AppendFacesOfEntities(SUEntitiesRef entities, SUMaterialRef inherited,
                             std::vector<PrimBuf>& prims, std::map<MatKey, size_t>& primIndex);
  void AppendFace(SUFaceRef face, SUMaterialRef inherited, std::vector<PrimBuf>& prims,
                  std::map<MatKey, size_t>& primIndex);
  void AddTriangles(PrimBuf& pb, const std::vector<SUPoint3D>& verts, size_t nv,
                    const std::vector<size_t>& idx, size_t triCount, const SUVector3D& nrm,
                    const std::vector<SUPoint3D>* stq, double sScale, double tScale, bool reverse);
  PrimBuf& GetPrim(std::vector<PrimBuf>& prims, std::map<MatKey, size_t>& primIndex, const MatKey& key,
                   int material);
  int FinishMesh(const std::string& name, std::vector<PrimBuf>& prims);

  int GetOrCreateDefMesh(SUComponentDefinitionRef def, SUEntitiesRef defEntities, SUMaterialRef inherited);
  void CollectChildNodes(SUEntitiesRef entities, SUMaterialRef inherited, std::vector<int>& outChildren);
  int BuildInstanceNode(SUComponentDefinitionRef def, SUEntitiesRef defEntities, const SUTransformation& xf,
                        const std::string& name, SUMaterialRef inherited);
  void SetNodeMatrix(gltf::Document::Node& node, const SUTransformation& xf) const;
  void AddCenterOffset(gltf::Document::Node& node, int meshIdx) const;
  void AttachMesh(gltf::Document::Node& node, int meshIdx);
};

// ---------------------------------------------------------------------------

bool Converter::Run(const std::wstring& skpPath, const std::wstring& glbPath, std::string* error) {
  using Clock = std::chrono::steady_clock;
  Clock::time_point t0 = Clock::now();

  std::string skpUtf8 = WideToUtf8(skpPath);
  SUModelLoadStatus loadStatus = SUModelLoadStatus_Success;
  SUResult r = SUModelCreateFromFileWithStatus(&model_, skpUtf8.c_str(), &loadStatus);
  if (r != SU_ERROR_NONE) {
    if (error) *error = FormatSuError("opening SKP file", r);
    return false;
  }
  struct ModelGuard {
    SUModelRef* m;
    ~ModelGuard() {
      if (SUIsValid(*m)) SUModelRelease(m);
    }
  } guard;
  guard.m = &model_;

  if (loadStatus == SUModelLoadStatus_Success_MoreRecent) stats_.modelNewerThanSdk = true;

  int maj = 0, min = 0, bld = 0;
  if (SUModelGetVersion(model_, &maj, &min, &bld) == SU_ERROR_NONE) {
    stats_.modelVersionMajor = maj;
    stats_.modelVersionMinor = min;
    stats_.modelVersionBuild = bld;
  }

  std::string modelName = ReadSUString([&](SUStringRef* s) { return SUModelGetName(model_, s); });
  if (modelName.empty()) modelName = WideToUtf8(FileStem(skpPath));

  SUEntitiesRef root = SU_INVALID;
  r = SUModelGetEntities(model_, &root);
  if (r != SU_ERROR_NONE) {
    if (error) *error = FormatSuError("reading model entities", r);
    return false;
  }

  SUMaterialRef none = SU_INVALID;
  doc_.generator = "skp2gltf 0.1.0";

  int rootMesh = -1;
  {
    std::vector<PrimBuf> prims;
    std::map<MatKey, size_t> primIndex;
    AppendFacesOfEntities(root, none, prims, primIndex);
    rootMesh = FinishMesh(modelName, prims);
  }
  std::vector<int> children;
  CollectChildNodes(root, none, children);

  gltf::Document::Node rootNode;
  rootNode.name = modelName;
  rootNode.children = children;
  SetNodeMatrix(rootNode, IdentitySuXf());
  AttachMesh(rootNode, rootMesh);
  doc_.nodes.push_back(rootNode);
  doc_.sceneNodes.push_back((int)doc_.nodes.size() - 1);

  stats_.nodes = doc_.nodes.size();
  if (!doc_.WriteGlb(glbPath, error)) return false;

  stats_.seconds = std::chrono::duration<double>(Clock::now() - t0).count();
  return true;
}

// ---------------------------------------------------------------------------

bool Converter::IsVisible(SUDrawingElementRef de) const {
  if (opt_.includeHidden) return true;
  bool hidden = false;
  if (SUDrawingElementGetHidden(de, &hidden) == SU_ERROR_NONE && hidden) return false;
  SULayerRef layer = SU_INVALID;
  if (SUDrawingElementGetLayer(de, &layer) == SU_ERROR_NONE && SUIsValid(layer)) {
    bool visible = true;
    if (SULayerGetVisibility(layer, &visible) == SU_ERROR_NONE && !visible) return false;
  }
  return true;
}

SUMaterialRef Converter::InheritMaterial(SUMaterialRef parent, SUDrawingElementRef de) const {
  SUMaterialRef m = SU_INVALID;
  if (SUDrawingElementGetMaterial(de, &m) == SU_ERROR_NONE && SUIsValid(m)) return m;
  return parent;
}

bool Converter::GetMaterialTexture(SUMaterialRef mat, SUTextureRef* texOut) const {
  if (!SUIsValid(mat)) return false;
  SUTextureRef t = SU_INVALID;
  if (SUMaterialGetTexture(mat, &t) == SU_ERROR_NONE && SUIsValid(t)) {
    *texOut = t;
    return true;
  }
  return false;
}

// ---------------------------------------------------------------------------
// Materials and images

int Converter::GetOrCreateImage(SUTextureRef tex, bool colorized) {
  TexKey key;
  key.tex = SUIsValid(tex) ? tex.ptr : nullptr;
  key.colorized = colorized;
  std::map<TexKey, int>::iterator it = imageCache_.find(key);
  if (it != imageCache_.end()) return it->second;

  std::vector<uint8_t> bytes;
  std::string mime;
  if (!colorized) ExtractOriginalTexture(tex, bytes, mime);
  if (bytes.empty()) {
    if (EncodeImageRepPng(tex, colorized, bytes)) mime = "image/png";
  }

  int result = -1;
  if (!bytes.empty() && !mime.empty()) {
    int bv = doc_.AddBlob(bytes.data(), bytes.size(), 0);
    gltf::Document::Image img;
    img.mimeType = mime;
    img.bufferView = bv;
    img.name = ReadSUString([&](SUStringRef* s) { return SUTextureGetFileName(tex, s); });
    doc_.images.push_back(img);
    result = (int)doc_.images.size() - 1;
    ++stats_.images;
  } else {
    ++stats_.failedTextures;
  }
  imageCache_[key] = result;
  return result;
}

bool Converter::ExtractOriginalTexture(SUTextureRef tex, std::vector<uint8_t>& bytes, std::string& mime) {
  std::string fileName = ReadSUString([&](SUStringRef* s) { return SUTextureGetFileName(tex, s); });
  std::string ext;
  size_t dot = fileName.find_last_of('.');
  if (dot != std::string::npos) {
    ext = fileName.substr(dot + 1);
    for (size_t i = 0; i < ext.size(); ++i) ext[i] = (char)tolower((unsigned char)ext[i]);
  }
  if (ext != "jpg" && ext != "jpeg" && ext != "png") return false;

  std::wstring tmp = MakeTempTexturePath(ext);
  std::string tmpUtf8 = WideToUtf8(tmp);
  SUResult r = SUTextureWriteOriginalToFile(tex, tmpUtf8.c_str());
  bool ok = false;
  if (r == SU_ERROR_NONE && ReadFileBytes(tmp, bytes)) {
    if (bytes.size() >= 8 && bytes[0] == 0x89 && bytes[1] == 'P' && bytes[2] == 'N' && bytes[3] == 'G') {
      mime = "image/png";
      ok = true;
    } else if (bytes.size() >= 3 && bytes[0] == 0xFF && bytes[1] == 0xD8 && bytes[2] == 0xFF) {
      mime = "image/jpeg";
      ok = true;
    }
  }
  DeleteFileW(tmp.c_str());
  if (!ok) bytes.clear();
  return ok;
}

bool Converter::EncodeImageRepPng(SUTextureRef tex, bool colorized, std::vector<uint8_t>& bytes) {
  SUImageRepRef img = SU_INVALID;
  if (SUImageRepCreate(&img) != SU_ERROR_NONE) return false;
  SUResult r = colorized ? SUTextureGetColorizedImageRep(tex, &img) : SUTextureGetImageRep(tex, &img);
  bool ok = false;
  if (r == SU_ERROR_NONE) {
    size_t w = 0, h = 0;
    if (SUImageRepGetPixelDimensions(img, &w, &h) == SU_ERROR_NONE && w > 0 && h > 0 &&
        w * h <= ((size_t)1 << 28)) {
      SUImageRepConvertTo32BitsPerPixel(img);
      std::vector<SUColor> colors(w * h);
      if (SUImageRepGetDataAsColors(img, colors.data()) == SU_ERROR_NONE) {
        std::vector<uint8_t> rgba(w * h * 4);
        for (size_t i = 0; i < w * h; ++i) {
          rgba[i * 4 + 0] = colors[i].red;
          rgba[i * 4 + 1] = colors[i].green;
          rgba[i * 4 + 2] = colors[i].blue;
          rgba[i * 4 + 3] = colors[i].alpha;
        }
        ok = EncodePngRgba(rgba.data(), (int)w, (int)h, bytes);
      }
    }
  }
  SUImageRepRelease(&img);
  return ok;
}

int Converter::GetOrCreateMaterial(SUMaterialRef mat, bool doubleSided) {
  MatKey key;
  key.mat = SUIsValid(mat) ? mat.ptr : nullptr;
  key.doubleSided = doubleSided;
  std::map<MatKey, int>::iterator it = matCache_.find(key);
  if (it != matCache_.end()) return it->second;

  gltf::Document::Material gm;
  gm.doubleSided = doubleSided;
  if (!SUIsValid(mat)) {
    gm.name = "Default";
    gm.baseColor[0] = gm.baseColor[1] = gm.baseColor[2] = 0.8f;
    gm.baseColor[3] = 1.0f;
  } else {
    gm.name = ReadSUString([&](SUStringRef* s) { return SUMaterialGetName(mat, s); });
    if (gm.name.empty()) gm.name = "Material";
    SUMaterialType type = SUMaterialType_Colored;
    SUMaterialGetType(mat, &type);

    double opacity = 1.0;
    bool useOpacity = false;
    if (SUMaterialGetUseOpacity(mat, &useOpacity) == SU_ERROR_NONE && useOpacity) {
      if (SUMaterialGetOpacity(mat, &opacity) != SU_ERROR_NONE) opacity = 1.0;
    }
    if (opacity < 0.0) opacity = 0.0;
    if (opacity > 1.0) opacity = 1.0;

    SUTextureRef tex = SU_INVALID;
    bool hasTex = GetMaterialTexture(mat, &tex);
    if (hasTex && opt_.exportTextures) {
      int imageIdx = GetOrCreateImage(tex, type == SUMaterialType_ColorizedTexture);
      if (imageIdx >= 0) {
        gltf::Document::Texture gt;
        gt.source = imageIdx;
        doc_.textures.push_back(gt);
        gm.baseColorTexture = (int)doc_.textures.size() - 1;
        gm.baseColor[0] = gm.baseColor[1] = gm.baseColor[2] = 1.0f;
        gm.baseColor[3] = (float)opacity;
        bool useAlpha = false;
        if (SUTextureGetUseAlphaChannel(tex, &useAlpha) == SU_ERROR_NONE && useAlpha) gm.blend = true;
        ++stats_.textures;
      }
    }
    if (gm.baseColorTexture < 0) {
      SUColor c;
      memset(&c, 0, sizeof(c));
      c.red = c.green = c.blue = c.alpha = 255;
      if (SUMaterialGetColor(mat, &c) == SU_ERROR_NONE) {
        gm.baseColor[0] = c.red / 255.0f;
        gm.baseColor[1] = c.green / 255.0f;
        gm.baseColor[2] = c.blue / 255.0f;
      }
      gm.baseColor[3] = (float)opacity;
    }
    if (opacity < 0.999) gm.blend = true;
  }

  doc_.materials.push_back(gm);
  ++stats_.materials;
  int idx = (int)doc_.materials.size() - 1;
  matCache_[key] = idx;
  return idx;
}

// ---------------------------------------------------------------------------
// Geometry

PrimBuf& Converter::GetPrim(std::vector<PrimBuf>& prims, std::map<MatKey, size_t>& primIndex,
                            const MatKey& key, int material) {
  std::map<MatKey, size_t>::iterator it = primIndex.find(key);
  if (it != primIndex.end()) return prims[it->second];
  size_t idx = prims.size();
  prims.push_back(PrimBuf());
  prims[idx].material = material;
  primIndex[key] = idx;
  return prims[idx];
}

void Converter::AddTriangles(PrimBuf& pb, const std::vector<SUPoint3D>& verts, size_t nv,
                             const std::vector<size_t>& idx, size_t triCount, const SUVector3D& nrm,
                             const std::vector<SUPoint3D>* stq, double sScale, double tScale,
                             bool reverse) {
  const uint32_t base = (uint32_t)(pb.pos.size() / 3);
  const float gx = (float)nrm.x, gy = (float)nrm.z, gz = (float)(-nrm.y);
  const bool fillUv = (stq != nullptr) || !pb.uv.empty();
  for (size_t i = 0; i < nv; ++i) {
    const SUPoint3D& v = verts[i];
    pb.pos.push_back((float)(v.x * kInchToMeter));
    pb.pos.push_back((float)(v.z * kInchToMeter));
    pb.pos.push_back((float)(-v.y * kInchToMeter));
    pb.nrm.push_back(gx);
    pb.nrm.push_back(gy);
    pb.nrm.push_back(gz);
    if (fillUv) {
      if (stq) {
        const SUPoint3D& c = (*stq)[i];
        double q = c.z;
        if (fabs(q) < 1e-12) q = 1.0;
        pb.uv.push_back((float)((c.x / q) * sScale));
        // SketchUp texture V axis points up; glTF V points down.
        pb.uv.push_back((float)(1.0 - (c.y / q) * tScale));
      } else {
        pb.uv.push_back(0.0f);
        pb.uv.push_back(0.0f);
      }
    }
  }
  for (size_t t = 0; t < triCount; ++t) {
    size_t i0 = idx[t * 3 + 0], i1 = idx[t * 3 + 1], i2 = idx[t * 3 + 2];
    if (i0 >= nv || i1 >= nv || i2 >= nv) continue;
    uint32_t a = base + (uint32_t)i0, b = base + (uint32_t)i1, c = base + (uint32_t)i2;
    if (reverse) {
      pb.idx.push_back(a);
      pb.idx.push_back(c);
      pb.idx.push_back(b);
    } else {
      pb.idx.push_back(a);
      pb.idx.push_back(b);
      pb.idx.push_back(c);
    }
  }
  stats_.triangles += triCount;
  stats_.vertices += nv;
}

void Converter::AppendFace(SUFaceRef face, SUMaterialRef inherited, std::vector<PrimBuf>& prims,
                           std::map<MatKey, size_t>& primIndex) {
  SUMaterialRef fmat = SU_INVALID, bmat = SU_INVALID;
  SUFaceGetFrontMaterial(face, &fmat);
  SUFaceGetBackMaterial(face, &bmat);
  const bool frontOwn = SUIsValid(fmat);
  const bool backOwn = SUIsValid(bmat);
  if (!frontOwn) fmat = inherited;
  if (!backOwn) bmat = inherited;

  SUTextureRef ftex = SU_INVALID, btex = SU_INVALID;
  bool hasFTex = opt_.exportTextures && GetMaterialTexture(fmat, &ftex);
  bool hasBTex = opt_.exportTextures && GetMaterialTexture(bmat, &btex);
  const bool distinctBack = SUIsValid(bmat) && (!SUIsValid(fmat) || bmat.ptr != fmat.ptr);

  SUUVHelperRef uv = SU_INVALID;
  if (hasFTex || hasBTex) {
    SUTextureWriterRef noWriter = SU_INVALID;
    if (SUFaceGetUVHelper(face, hasFTex, hasBTex, noWriter, &uv) != SU_ERROR_NONE) SUSetInvalid(uv);
  }
  SUMeshHelperRef mh = SU_INVALID;
  SUResult mr = SUIsValid(uv) ? SUMeshHelperCreateWithUVHelper(&mh, face, uv) : SUMeshHelperCreate(&mh, face);
  if (SUIsValid(uv)) SUUVHelperRelease(&uv);
  if (mr != SU_ERROR_NONE || !SUIsValid(mh)) {
    ++stats_.failedFaces;
    return;
  }

  size_t nv = 0, nt = 0;
  SUMeshHelperGetNumVertices(mh, &nv);
  SUMeshHelperGetNumTriangles(mh, &nt);
  if (nv == 0 || nt == 0) {
    SUMeshHelperRelease(&mh);
    return;
  }

  std::vector<SUPoint3D> verts(nv);
  std::vector<size_t> idx(nt * 3);
  size_t gotV = 0, gotI = 0;
  SUResult rv = SUMeshHelperGetVertices(mh, nv, verts.data(), &gotV);
  SUResult ri = SUMeshHelperGetVertexIndices(mh, nt * 3, idx.data(), &gotI);
  SUVector3D nrm = {0, 0, 0};
  SUFaceGetNormal(face, &nrm);

  std::vector<SUPoint3D> fstq, bstq;
  double fs = 1.0, ft = 1.0, bs = 1.0, bt = 1.0;
  if (hasFTex) {
    fstq.resize(nv);
    size_t sc = 0;
    if (SUMeshHelperGetFrontSTQCoords(mh, nv, fstq.data(), &sc) == SU_ERROR_NONE && sc >= nv) {
      // Material inherited from a group/instance: SDK returns model-space coords;
      // scale them into texture tile units (documented SUTextureGetDimensions use).
      if (!frontOwn) {
        size_t tw = 0, th = 0;
        double ss = 1.0, ts = 1.0;
        if (SUTextureGetDimensions(ftex, &tw, &th, &ss, &ts) == SU_ERROR_NONE) {
          fs = ss;
          ft = ts;
        }
      }
    } else {
      hasFTex = false;
      fstq.clear();
    }
  }
  if (hasBTex) {
    bstq.resize(nv);
    size_t sc = 0;
    if (SUMeshHelperGetBackSTQCoords(mh, nv, bstq.data(), &sc) == SU_ERROR_NONE && sc >= nv) {
      if (!backOwn) {
        size_t tw = 0, th = 0;
        double ss = 1.0, ts = 1.0;
        if (SUTextureGetDimensions(btex, &tw, &th, &ss, &ts) == SU_ERROR_NONE) {
          bs = ss;
          bt = ts;
        }
      }
    } else {
      hasBTex = false;
      bstq.clear();
    }
  }
  SUMeshHelperRelease(&mh);

  if (rv != SU_ERROR_NONE || gotV < nv || ri != SU_ERROR_NONE || gotI < 3) {
    ++stats_.failedFaces;
    return;
  }
  const size_t triCount = gotI / 3;

  {
    MatKey fkey;
    fkey.mat = SUIsValid(fmat) ? fmat.ptr : nullptr;
    fkey.doubleSided = !distinctBack;
    int fm = GetOrCreateMaterial(fmat, !distinctBack);
    PrimBuf& fp = GetPrim(prims, primIndex, fkey, fm);
    AddTriangles(fp, verts, nv, idx, triCount, nrm, hasFTex ? &fstq : nullptr, fs, ft, false);
  }
  if (distinctBack) {
    MatKey bkey;
    bkey.mat = bmat.ptr;
    bkey.doubleSided = false;
    int bm = GetOrCreateMaterial(bmat, false);
    PrimBuf& bp = GetPrim(prims, primIndex, bkey, bm);
    AddTriangles(bp, verts, nv, idx, triCount, nrm, hasBTex ? &bstq : nullptr, bs, bt, true);
  }
  ++stats_.faces;
}

void Converter::AppendFacesOfEntities(SUEntitiesRef entities, SUMaterialRef inherited,
                                      std::vector<PrimBuf>& prims, std::map<MatKey, size_t>& primIndex) {
  size_t nf = 0;
  if (SUEntitiesGetNumFaces(entities, &nf) != SU_ERROR_NONE || nf == 0) return;
  std::vector<SUFaceRef> faces(nf);
  size_t got = 0;
  if (SUEntitiesGetFaces(entities, nf, faces.data(), &got) != SU_ERROR_NONE) return;
  for (size_t i = 0; i < got; ++i) AppendFace(faces[i], inherited, prims, primIndex);
}

int Converter::FinishMesh(const std::string& name, std::vector<PrimBuf>& prims) {
  float mn[3] = {FLT_MAX, FLT_MAX, FLT_MAX};
  float mx[3] = {-FLT_MAX, -FLT_MAX, -FLT_MAX};
  bool anyVert = false;
  for (size_t p = 0; p < prims.size(); ++p) {
    const std::vector<float>& pos = prims[p].pos;
    for (size_t i = 0; i + 2 < pos.size(); i += 3) {
      anyVert = true;
      for (int c = 0; c < 3; ++c) {
        float v = pos[i + c];
        if (v < mn[c]) mn[c] = v;
        if (v > mx[c]) mx[c] = v;
      }
    }
  }
  if (!anyVert) return -1;

  float center[3] = {(float)(0.5 * ((double)mn[0] + mx[0])), (float)(0.5 * ((double)mn[1] + mx[1])),
                     (float)(0.5 * ((double)mn[2] + mx[2]))};

  gltf::Document::Mesh mesh;
  mesh.name = name;
  mesh.center[0] = center[0];
  mesh.center[1] = center[1];
  mesh.center[2] = center[2];

  for (size_t p = 0; p < prims.size(); ++p) {
    PrimBuf& pb = prims[p];
    if (pb.idx.empty()) continue;
    const size_t vcount = pb.pos.size() / 3;
    for (size_t i = 0; i + 2 < pb.pos.size(); i += 3) {
      pb.pos[i + 0] -= center[0];
      pb.pos[i + 1] -= center[1];
      pb.pos[i + 2] -= center[2];
    }
    gltf::Document::Primitive gp;
    gp.position = doc_.AddFloatAccessor(pb.pos.data(), vcount, 3, true);
    gp.normal = doc_.AddFloatAccessor(pb.nrm.data(), vcount, 3, false);
    if (!pb.uv.empty() && pb.uv.size() == vcount * 2)
      gp.texcoord = doc_.AddFloatAccessor(pb.uv.data(), vcount, 2, false);
    gp.indices = doc_.AddIndexAccessor(pb.idx.data(), pb.idx.size());
    gp.material = pb.material;
    mesh.primitives.push_back(gp);
  }
  if (mesh.primitives.empty()) return -1;

  doc_.meshes.push_back(mesh);
  ++stats_.meshes;
  return (int)doc_.meshes.size() - 1;
}

// ---------------------------------------------------------------------------
// Scene graph

int Converter::GetOrCreateDefMesh(SUComponentDefinitionRef def, SUEntitiesRef defEntities,
                                  SUMaterialRef inherited) {
  DefKey key;
  key.def = SUIsValid(def) ? def.ptr : nullptr;
  key.inherited = SUIsValid(inherited) ? inherited.ptr : nullptr;
  std::map<DefKey, int>::iterator it = defMeshCache_.find(key);
  if (it != defMeshCache_.end()) return it->second;

  std::string defName;
  if (SUIsValid(def))
    defName = ReadSUString([&](SUStringRef* s) { return SUComponentDefinitionGetName(def, s); });

  std::vector<PrimBuf> prims;
  std::map<MatKey, size_t> primIndex;
  AppendFacesOfEntities(defEntities, inherited, prims, primIndex);
  int mesh = FinishMesh(defName, prims);
  defMeshCache_[key] = mesh;
  return mesh;
}

void Converter::SetNodeMatrix(gltf::Document::Node& node, const SUTransformation& xf) const {
  double g[16];
  SkpToGltfMatrix(xf, g);
  bool identity = true;
  for (int i = 0; i < 16 && identity; ++i) {
    double want = (i % 5 == 0) ? 1.0 : 0.0;
    if (fabs(g[i] - want) > 1e-12) identity = false;
  }
  node.hasMatrix = !identity;
  memcpy(node.matrix, g, sizeof(g));
}

void Converter::AddCenterOffset(gltf::Document::Node& node, int meshIdx) const {
  // Mesh vertices are stored relative to the mesh center c (defined in the
  // node's local frame). World = (v - c) * g' must equal v * g, so
  // g' = T_row(c) * g: translation' = translation + c * linear(g).
  double g[16];
  if (node.hasMatrix) {
    memcpy(g, node.matrix, sizeof(g));
  } else {
    for (int i = 0; i < 16; ++i) g[i] = (i % 5 == 0) ? 1.0 : 0.0;
  }
  const float* c = doc_.meshes[meshIdx].center;
  double lin[3][3];
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j) lin[i][j] = g[i * 4 + j];
  for (int j = 0; j < 3; ++j) {
    g[12 + j] += (double)c[0] * lin[0][j] + (double)c[1] * lin[1][j] + (double)c[2] * lin[2][j];
  }
  bool identity = true;
  for (int i = 0; i < 16 && identity; ++i) {
    double want = (i % 5 == 0) ? 1.0 : 0.0;
    if (fabs(g[i] - want) > 1e-12) identity = false;
  }
  node.hasMatrix = !identity;
  memcpy(node.matrix, g, sizeof(g));
}

void Converter::AttachMesh(gltf::Document::Node& node, int meshIdx) {
  if (meshIdx < 0) return;
  if (node.children.empty()) {
    node.mesh = meshIdx;
    AddCenterOffset(node, meshIdx);
    return;
  }
  // A node matrix also transforms its children, so the mesh-center offset must
  // live on a dedicated leaf node instead of on a node that has children.
  gltf::Document::Node meshNode;
  meshNode.mesh = meshIdx;
  meshNode.hasMatrix = false;
  for (int i = 0; i < 16; ++i) meshNode.matrix[i] = (i % 5 == 0) ? 1.0 : 0.0;
  AddCenterOffset(meshNode, meshIdx);
  doc_.nodes.push_back(meshNode);
  node.children.push_back((int)doc_.nodes.size() - 1);
}

int Converter::BuildInstanceNode(SUComponentDefinitionRef def, SUEntitiesRef defEntities,
                                 const SUTransformation& xf, const std::string& name,
                                 SUMaterialRef inherited) {
  int mesh = -1;
  std::vector<int> children;
  if (SUIsValid(defEntities)) {
    if (SUIsValid(def)) mesh = GetOrCreateDefMesh(def, defEntities, inherited);
    CollectChildNodes(defEntities, inherited, children);
  }
  if (mesh < 0 && children.empty()) return -1;

  gltf::Document::Node node;
  node.name = name;
  node.children = children;
  SetNodeMatrix(node, xf);
  AttachMesh(node, mesh);
  doc_.nodes.push_back(node);
  return (int)doc_.nodes.size() - 1;
}

void Converter::CollectChildNodes(SUEntitiesRef entities, SUMaterialRef inherited,
                                  std::vector<int>& outChildren) {
  size_t ng = 0;
  if (SUEntitiesGetNumGroups(entities, &ng) == SU_ERROR_NONE && ng > 0) {
    std::vector<SUGroupRef> groups(ng);
    size_t got = 0;
    if (SUEntitiesGetGroups(entities, ng, groups.data(), &got) == SU_ERROR_NONE) {
      for (size_t i = 0; i < got; ++i) {
        SUGroupRef g = groups[i];
        SUDrawingElementRef de = SUGroupToDrawingElement(g);
        if (!IsVisible(de)) {
          ++stats_.skippedHidden;
          continue;
        }
        SUMaterialRef inh = InheritMaterial(inherited, de);
        SUComponentDefinitionRef def = SU_INVALID;
        SUGroupGetDefinition(g, &def);
        SUEntitiesRef gEnt = SU_INVALID;
        SUGroupGetEntities(g, &gEnt);
        SUTransformation xf;
        memset(&xf, 0, sizeof(xf));
        SUGroupGetTransform(g, &xf);
        std::string name = ReadSUString([&](SUStringRef* s) { return SUGroupGetName(g, s); });
        if (name.empty() && SUIsValid(def))
          name = ReadSUString([&](SUStringRef* s) { return SUComponentDefinitionGetName(def, s); });
        int child = BuildInstanceNode(def, gEnt, xf, name, inh);
        if (child >= 0) outChildren.push_back(child);
      }
    }
  }

  size_t ni = 0;
  if (SUEntitiesGetNumInstances(entities, &ni) == SU_ERROR_NONE && ni > 0) {
    std::vector<SUComponentInstanceRef> insts(ni);
    size_t got = 0;
    if (SUEntitiesGetInstances(entities, ni, insts.data(), &got) == SU_ERROR_NONE) {
      for (size_t i = 0; i < got; ++i) {
        SUComponentInstanceRef inst = insts[i];
        SUDrawingElementRef de = SUComponentInstanceToDrawingElement(inst);
        if (!IsVisible(de)) {
          ++stats_.skippedHidden;
          continue;
        }
        SUMaterialRef inh = InheritMaterial(inherited, de);
        SUComponentDefinitionRef def = SU_INVALID;
        SUComponentInstanceGetDefinition(inst, &def);
        SUEntitiesRef dEnt = SU_INVALID;
        if (SUIsValid(def)) SUComponentDefinitionGetEntities(def, &dEnt);
        SUTransformation xf;
        memset(&xf, 0, sizeof(xf));
        SUComponentInstanceGetTransform(inst, &xf);
        std::string name = ReadSUString([&](SUStringRef* s) { return SUComponentInstanceGetName(inst, s); });
        if (name.empty() && SUIsValid(def))
          name = ReadSUString([&](SUStringRef* s) { return SUComponentDefinitionGetName(def, s); });
        int child = BuildInstanceNode(def, dEnt, xf, name, inh);
        if (child >= 0) outChildren.push_back(child);
      }
    }
  }
}

}  // namespace

bool ConvertSkpToGlb(const std::wstring& skpPath, const std::wstring& glbPath,
                     const ConvertOptions& options, ConvertStats& stats, std::string& error) {
  Converter conv(options, stats);
  return conv.Run(skpPath, glbPath, &error);
}
