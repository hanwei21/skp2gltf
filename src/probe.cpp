// Dev-only diagnostic tool: inspects SDK texture/UV semantics and builds synthetic SKP fixtures.
#include <windows.h>

#include <SketchUpAPI/sketchup.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

static const char* ResName(SUResult r) {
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

template <typename Fn>
static std::string ReadSUString(Fn&& fn) {
  SUStringRef s = SU_INVALID;
  SUStringCreate(&s);
  std::string out;
  if (fn(&s) == SU_ERROR_NONE) {
    size_t len = 0;
    SUStringGetUTF8Length(s, &len);
    std::vector<char> buf(len + 2, '\0');
    size_t got = 0;
    if (SUStringGetUTF8(s, len + 1, buf.data(), &got) == SU_ERROR_NONE)
      out.assign(buf.data(), got);
  }
  SUStringRelease(&s);
  return out;
}

static std::string MatName(SUMaterialRef m) {
  if (!SUIsValid(m)) return "<none>";
  return ReadSUString([&](SUStringRef* s) { return SUMaterialGetName(m, s); });
}

static void DumpMaterial(SUMaterialRef mat) {
  if (!SUIsValid(mat)) return;
  SUMaterialType type = SUMaterialType_Colored;
  SUMaterialGetType(mat, &type);
  SUColor c = {0, 0, 0, 0};
  SUResult cr = SUMaterialGetColor(mat, &c);
  bool useOp = false;
  SUMaterialGetUseOpacity(mat, &useOp);
  double op = 1.0;
  SUMaterialGetOpacity(mat, &op);
  printf("  material '%s' type=%d color(%s)=%d,%d,%d,%d useOp=%d op=%.4f", MatName(mat).c_str(),
         (int)type, ResName(cr), c.red, c.green, c.blue, c.alpha, (int)useOp, op);

  SUTextureRef tex = SU_INVALID;
  if (SUMaterialGetTexture(mat, &tex) == SU_ERROR_NONE && SUIsValid(tex)) {
    size_t w = 0, h = 0;
    double ss = 0, ts = 0;
    SUTextureGetDimensions(tex, &w, &h, &ss, &ts);
    bool useA = false;
    SUTextureGetUseAlphaChannel(tex, &useA);
    std::string fn = ReadSUString([&](SUStringRef* s) { return SUTextureGetFileName(tex, s); });
    printf("\n    tex: file='%s' px=%zux%zu s_scale=%.6f t_scale=%.6f useAlpha=%d", fn.c_str(), w, h,
           ss, ts, (int)useA);

    SUImageRepRef img = SU_INVALID;
    SUImageRepCreate(&img);
    SUResult ir = SUTextureGetImageRep(tex, &img);
    printf("\n    imageRep=%s", ResName(ir));
    if (ir == SU_ERROR_NONE) {
      size_t iw = 0, ih = 0;
      SUImageRepGetPixelDimensions(img, &iw, &ih);
      SUImageRepConvertTo32BitsPerPixel(img);
      size_t ds = 0, bpp = 0;
      SUImageRepGetDataSize(img, &ds, &bpp);
      std::vector<SUColor> cols(iw * ih);
      SUResult gc = SUImageRepGetDataAsColors(img, cols.data());
      printf(" rep=%zux%zu bpp=%zu dataSize=%zu getColors=%s", iw, ih, bpp, ds, ResName(gc));
      if (gc == SU_ERROR_NONE && iw && ih) {
        const SUColor& p00 = cols[0];
        const SUColor& p11 = cols[iw * ih - 1];
        printf("\n      pixel(row0,col0)=%d,%d,%d,%d pixel(rowLast,colLast)=%d,%d,%d,%d", p00.red,
               p00.green, p00.blue, p00.alpha, p11.red, p11.green, p11.blue, p11.alpha);
        for (double uv : {0.05, 0.5, 0.95}) {
          SUColor cc = {0, 0, 0, 0};
          SUResult r = SUImageRepGetColorAtUV(img, uv, uv, false, &cc);
          printf("\n      GetColorAtUV(%.2f,%.2f)=%s -> %d,%d,%d,%d", uv, uv, ResName(r), cc.red,
                 cc.green, cc.blue, cc.alpha);
        }
      }
    }
    SUImageRepRelease(&img);
  }
  printf("\n");
}

static void PrintXf(const char* tag, const SUTransformation& t) {
  printf("  %s=[%g %g %g %g | %g %g %g %g | %g %g %g %g | %g %g %g %g]\n", tag, t.values[0],
         t.values[1], t.values[2], t.values[3], t.values[4], t.values[5], t.values[6], t.values[7],
         t.values[8], t.values[9], t.values[10], t.values[11], t.values[12], t.values[13],
         t.values[14], t.values[15]);
}

static void DumpFace(SUFaceRef face, int depth) {
  SUMaterialRef fm = SU_INVALID, bm = SU_INVALID;
  SUFaceGetFrontMaterial(face, &fm);
  SUFaceGetBackMaterial(face, &bm);
  SUVector3D n = {0, 0, 0};
  SUFaceGetNormal(face, &n);
  auto hasTex = [](SUMaterialRef m) {
    SUTextureRef t = SU_INVALID;
    return SUIsValid(m) && SUMaterialGetTexture(m, &t) == SU_ERROR_NONE && SUIsValid(t);
  };
  bool ftex = hasTex(fm), btex = hasTex(bm);
  printf("%*sface front='%s'%s back='%s'%s normal=(%.3f,%.3f,%.3f)\n", depth * 2, "",
         MatName(fm).c_str(), hasTex(fm) ? "+tex" : "", MatName(bm).c_str(), hasTex(bm) ? "+tex" : "",
         n.x, n.y, n.z);

  SUUVHelperRef uv = SU_INVALID;
  {
    SUTextureWriterRef no_writer = SU_INVALID;
    SUResult r = SUFaceGetUVHelper(face, true, true, no_writer, &uv);
    if (ftex || btex)
      printf("%*s  uvHelper=%s\n", depth * 2, "", ResName(r));
  }
  SUMeshHelperRef mh = SU_INVALID;
  SUResult mr = SU_ERROR_GENERIC;
  if (SUIsValid(uv))
    mr = SUMeshHelperCreateWithUVHelper(&mh, face, uv);
  else
    mr = SUMeshHelperCreate(&mh, face);
  if (mr != SU_ERROR_NONE) {
    printf("%*s  meshHelper FAILED %s\n", depth * 2, "", ResName(mr));
    if (SUIsValid(uv)) SUUVHelperRelease(&uv);
    return;
  }
  size_t nv = 0, nt = 0;
  SUMeshHelperGetNumVertices(mh, &nv);
  SUMeshHelperGetNumTriangles(mh, &nt);
  std::vector<SUPoint3D> verts(nv);
  std::vector<size_t> idx(nt * 3);
  std::vector<SUVector3D> vnorms(nv);
  size_t got = 0;
  SUMeshHelperGetVertices(mh, nv, verts.data(), &got);
  SUMeshHelperGetVertexIndices(mh, nt * 3, idx.data(), &got);
  SUMeshHelperGetNormals(mh, nv, vnorms.data(), &got);
  std::vector<SUPoint3D> fstq(nv), bstq(nv);
  bool gotFront = false, gotBack = false;
  if (SUIsValid(uv)) {
    gotFront = SUMeshHelperGetFrontSTQCoords(mh, nv, fstq.data(), &got) == SU_ERROR_NONE && got == nv;
    gotBack = SUMeshHelperGetBackSTQCoords(mh, nv, bstq.data(), &got) == SU_ERROR_NONE && got == nv;
    if (gotFront || gotBack)
      printf("%*s  stq fetched: front=%d back=%d\n", depth * 2, "", (int)gotFront, (int)gotBack);
  }
  ftex = gotFront;
  btex = gotBack;
  printf("%*s  nv=%zu nt=%zu\n", depth * 2, "", nv, nt);
  for (size_t i = 0; i < nv && i < 8; ++i) {
    printf("%*s  v[%zu]=(%.3f,%.3f,%.3f) n=(%.2f,%.2f,%.2f)", depth * 2, "", i, verts[i].x,
           verts[i].y, verts[i].z, vnorms[i].x, vnorms[i].y, vnorms[i].z);
    if (ftex)
      printf(" frontSTQ=(%.4f,%.4f,%.4f)->uv=(%.4f,%.4f)", fstq[i].x, fstq[i].y, fstq[i].z,
             fstq[i].z != 0 ? fstq[i].x / fstq[i].z : 0, fstq[i].z != 0 ? fstq[i].y / fstq[i].z : 0);
    if (btex)
      printf(" backSTQ=(%.4f,%.4f,%.4f)->uv=(%.4f,%.4f)", bstq[i].x, bstq[i].y, bstq[i].z,
             bstq[i].z != 0 ? bstq[i].x / bstq[i].z : 0, bstq[i].z != 0 ? bstq[i].y / bstq[i].z : 0);
    printf("\n");
  }
  for (size_t t = 0; t < nt && t < 2; ++t) {
    size_t i0 = idx[t * 3], i1 = idx[t * 3 + 1], i2 = idx[t * 3 + 2];
    double ax = verts[i1].x - verts[i0].x, ay = verts[i1].y - verts[i0].y,
           az = verts[i1].z - verts[i0].z;
    double bx = verts[i2].x - verts[i0].x, by = verts[i2].y - verts[i0].y,
           bz = verts[i2].z - verts[i0].z;
    double cx = ay * bz - az * by, cy = az * bx - ax * bz, cz = ax * by - ay * bx;
    printf("%*s  tri[%zu]=(%zu,%zu,%zu) cross=(%.2f,%.2f,%.2f) dot(n)=%.2f\n", depth * 2, "", t, i0,
           i1, i2, cx, cy, cz, cx * n.x + cy * n.y + cz * n.z);
  }
  SUMeshHelperRelease(&mh);
  if (SUIsValid(uv)) SUUVHelperRelease(&uv);
}

static void DumpEntities(SUEntitiesRef entities, int depth);

static void DumpGroup(SUGroupRef g, int depth) {
  SUTransformation t{};
  SUGroupGetTransform(g, &t);
  bool hidden = false;
  SUDrawingElementGetHidden(SUGroupToDrawingElement(g), &hidden);
  std::string gname = ReadSUString([&](SUStringRef* s) { return SUGroupGetName(g, s); });
  printf("%*sgroup '%s' hidden=%d\n", depth * 2, "", gname.c_str(), (int)hidden);
  PrintXf("xf", t);
  SUMaterialRef m = SU_INVALID;
  SUDrawingElementGetMaterial(SUGroupToDrawingElement(g), &m);
  if (SUIsValid(m)) printf("%*s  groupMaterial='%s'\n", depth * 2, "", MatName(m).c_str());
  SUEntitiesRef e = SU_INVALID;
  if (SUGroupGetEntities(g, &e) == SU_ERROR_NONE) DumpEntities(e, depth + 1);
}

static void DumpInstance(SUComponentInstanceRef inst, int depth) {
  SUTransformation t{};
  SUComponentInstanceGetTransform(inst, &t);
  SUComponentDefinitionRef def = SU_INVALID;
  SUComponentInstanceGetDefinition(inst, &def);
  std::string iname = ReadSUString([&](SUStringRef* s) { return SUComponentInstanceGetName(inst, s); });
  std::string dname = ReadSUString([&](SUStringRef* s) { return SUComponentDefinitionGetName(def, s); });
  printf("%*sinstance name='%s' def='%s'\n", depth * 2, "", iname.c_str(), dname.c_str());
  PrintXf("xf", t);
  SUMaterialRef m = SU_INVALID;
  SUDrawingElementGetMaterial(SUComponentInstanceToDrawingElement(inst), &m);
  if (SUIsValid(m)) printf("%*s  instanceMaterial='%s'\n", depth * 2, "", MatName(m).c_str());
  SUEntitiesRef e = SU_INVALID;
  if (SUComponentDefinitionGetEntities(def, &e) == SU_ERROR_NONE) DumpEntities(e, depth + 1);
}

static void DumpEntities(SUEntitiesRef entities, int depth) {
  size_t nf = 0, ng = 0, ni = 0, nim = 0;
  SUEntitiesGetNumFaces(entities, &nf);
  SUEntitiesGetNumGroups(entities, &ng);
  SUEntitiesGetNumInstances(entities, &ni);
  SUEntitiesGetNumImages(entities, &nim);
  printf("%*sentities: faces=%zu groups=%zu instances=%zu images=%zu\n", depth * 2, "", nf, ng, ni,
         nim);
  if (nf) {
    std::vector<SUFaceRef> faces(nf);
    size_t got = 0;
    SUEntitiesGetFaces(entities, nf, faces.data(), &got);
    for (size_t i = 0; i < got; ++i) DumpFace(faces[i], depth + 1);
  }
  if (ng) {
    std::vector<SUGroupRef> groups(ng);
    size_t got = 0;
    SUEntitiesGetGroups(entities, ng, groups.data(), &got);
    for (size_t i = 0; i < got; ++i) DumpGroup(groups[i], depth + 1);
  }
  if (ni) {
    std::vector<SUComponentInstanceRef> insts(ni);
    size_t got = 0;
    SUEntitiesGetInstances(entities, ni, insts.data(), &got);
    for (size_t i = 0; i < got; ++i) DumpInstance(insts[i], depth + 1);
  }
}

static int DumpModel(const char* path) {
  SUModelRef model = SU_INVALID;
  SUModelLoadStatus status = SUModelLoadStatus_Success;
  SUResult r = SUModelCreateFromFileWithStatus(&model, path, &status);
  if (r != SU_ERROR_NONE) {
    printf("open FAILED: %s\n", ResName(r));
    return 1;
  }
  int maj = 0, min = 0, bld = 0;
  SUModelGetVersion(model, &maj, &min, &bld);
  std::string mname = ReadSUString([&](SUStringRef* s) { return SUModelGetName(model, s); });
  printf("model='%s' version=%d.%d.%d loadStatus=%d\n", mname.c_str(), maj, min, bld, (int)status);

  size_t nm = 0;
  SUModelGetNumMaterials(model, &nm);
  printf("materials=%zu\n", nm);
  if (nm) {
    std::vector<SUMaterialRef> mats(nm);
    size_t got = 0;
    SUModelGetMaterials(model, nm, mats.data(), &got);
    for (size_t i = 0; i < got; ++i) DumpMaterial(mats[i]);
  }
  SUEntitiesRef root = SU_INVALID;
  SUModelGetEntities(model, &root);
  DumpEntities(root, 0);
  SUModelRelease(&model);
  return 0;
}

// ---------------------------------------------------------------------------
// Fixture: face with direct textured material + component instanced with
// inherited material (paint applied to instance, not faces).
static SUFaceRef MakeQuad(SUEntitiesRef entities, double x, double y, double size) {
  SUPoint3D pts[4] = {{x, y, 0}, {x + size, y, 0}, {x + size, y + size, 0}, {x, y + size, 0}};
  SULoopInputRef loop = SU_INVALID;
  SULoopInputCreate(&loop);
  for (int i = 0; i < 4; ++i) SULoopInputAddVertexIndex(loop, i);
  SUFaceRef face = SU_INVALID;
  SUResult r = SUFaceCreate(&face, pts, &loop);
  printf("  SUFaceCreate=%s\n", ResName(r));
  SULoopInputRelease(&loop);
  if (r == SU_ERROR_NONE) SUEntitiesAddFaces(entities, 1, &face);
  return face;
}

static void TrySave(SUModelRef model, const char* path, const char* stage) {
  SUResult r = SUModelSaveToFile(model, path);
  printf("  save[%s]=%s\n", stage, ResName(r));
}

static int MakeFixture(const char* outPath, const char* texPath) {
  SUModelRef model = SU_INVALID;
  SUModelCreate(&model);
  SUEntitiesRef root = SU_INVALID;
  SUModelGetEntities(model, &root);

  SUTextureRef tex = SU_INVALID;
  SUResult r = SUTextureCreateFromFile(&tex, texPath, 0.5, 0.5);
  printf("SUTextureCreateFromFile=%s\n", ResName(r));
  SUMaterialRef mat = SU_INVALID;
  SUMaterialCreate(&mat);
  SUMaterialSetName(mat, "TexMat");
  r = SUMaterialSetTexture(mat, tex);
  printf("SUMaterialSetTexture=%s\n", ResName(r));
  r = SUModelAddMaterials(model, 1, &mat);
  printf("SUModelAddMaterials=%s\n", ResName(r));
  TrySave(model, outPath, "empty");

  // 1) direct textured face 10x10 inches at origin (CCW seen from +Z)
  SUFaceRef f1 = MakeQuad(root, 0, 0, 10);
  r = SUFaceSetFrontMaterial(f1, mat);
  printf("SUFaceSetFrontMaterial=%s\n", ResName(r));
  TrySave(model, outPath, "after-face");

  // 2) component with unpainted faces; material painted on the instance
  SUComponentDefinitionRef def = SU_INVALID;
  SUComponentDefinitionCreate(&def);
  SUComponentDefinitionSetName(def, "Comp");
  SUEntitiesRef defEnt = SU_INVALID;
  SUComponentDefinitionGetEntities(def, &defEnt);
  MakeQuad(defEnt, -30, 0, 10);
  MakeQuad(defEnt, -30, -20, 10);
  r = SUModelAddComponentDefinitions(model, 1, &def);
  printf("SUModelAddComponentDefinitions=%s\n", ResName(r));
  TrySave(model, outPath, "after-def");
  SUComponentInstanceRef inst = SU_INVALID;
  SUComponentDefinitionCreateInstance(def, &inst);
  r = SUDrawingElementSetMaterial(SUComponentInstanceToDrawingElement(inst), mat);
  printf("instance setMaterial=%s\n", ResName(r));
  r = SUEntitiesAddInstance(root, inst, nullptr);
  printf("SUEntitiesAddInstance=%s\n", ResName(r));
  SUTransformation xf = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 30, 0, 1};
  SUComponentInstanceSetTransform(inst, &xf);
  TrySave(model, outPath, "after-instance");

  // 3) group with unpainted face, material painted on group
  SUGroupRef grp = SU_INVALID;
  SUGroupCreate(&grp);
  SUGroupSetName(grp, "Grp");
  SUEntitiesRef gEnt = SU_INVALID;
  SUGroupGetEntities(grp, &gEnt);
  MakeQuad(gEnt, 30, 0, 10);
  r = SUEntitiesAddGroup(root, grp);
  printf("SUEntitiesAddGroup=%s\n", ResName(r));
  r = SUDrawingElementSetMaterial(SUGroupToDrawingElement(grp), mat);
  printf("group setMaterial=%s\n", ResName(r));
  TrySave(model, outPath, "after-group");

  r = SUModelSaveToFile(model, outPath);
  printf("SUModelSaveToFile=%s\n", ResName(r));
  SUModelRelease(&model);
  return r == SU_ERROR_NONE ? 0 : 1;
}

static int ResaveModel(const char* inPath, const char* outPath) {
  SUModelRef model = SU_INVALID;
  SUModelLoadStatus status = SUModelLoadStatus_Success;
  SUResult r = SUModelCreateFromFileWithStatus(&model, inPath, &status);
  printf("load=%s\n", ResName(r));
  r = SUModelSaveToFile(model, outPath);
  printf("save=%s\n", ResName(r));
  r = SUModelSaveToFileWithVersion(model, outPath, SUModelVersion_SU2021);
  printf("save-v2021=%s\n", ResName(r));
  SUModelRelease(&model);
  return 0;
}

static void XfPoint(const SUTransformation& t, double x, double y, double z, double out[3]) {
  double v[4] = {x, y, z, 1.0};
  for (int j = 0; j < 3; ++j) {
    double s = 0;
    for (int i = 0; i < 4; ++i) s += v[i] * t.values[i * 4 + j];
    out[j] = s;
  }
}

static bool EntitiesWorldBBox(SUEntitiesRef ent, const SUTransformation& xf, double lo[3], double hi[3]) {
  SUBoundingBox3D bb;
  if (SUEntitiesGetBoundingBox(ent, &bb) != SU_ERROR_NONE) return false;
  lo[0] = lo[1] = lo[2] = 1e300;
  hi[0] = hi[1] = hi[2] = -1e300;
  for (int i = 0; i < 8; ++i) {
    double x = (i & 1) ? bb.max_point.x : bb.min_point.x;
    double y = (i & 2) ? bb.max_point.y : bb.min_point.y;
    double z = (i & 4) ? bb.max_point.z : bb.min_point.z;
    double o[3];
    XfPoint(xf, x, y, z, o);
    for (int c = 0; c < 3; ++c) {
      if (o[c] < lo[c]) lo[c] = o[c];
      if (o[c] > hi[c]) hi[c] = o[c];
    }
  }
  return true;
}

static void PrintBBox(const char* tag, const std::string& name, const double lo[3], const double hi[3]) {
  printf("%s '%s' lo=(%.3f,%.3f,%.3f) hi=(%.3f,%.3f,%.3f) size_m=(%.3f,%.3f,%.3f)\n", tag, name.c_str(),
         lo[0], lo[1], lo[2], hi[0], hi[1], hi[2], (hi[0] - lo[0]) * 0.0254, (hi[1] - lo[1]) * 0.0254,
         (hi[2] - lo[2]) * 0.0254);
}

static int CmdBbox(const char* path) {
  SUModelRef model = SU_INVALID;
  SUModelLoadStatus status = SUModelLoadStatus_Success;
  if (SUModelCreateFromFileWithStatus(&model, path, &status) != SU_ERROR_NONE) {
    printf("open FAILED\n");
    return 1;
  }
  SUEntitiesRef root = SU_INVALID;
  SUModelGetEntities(model, &root);
  SUTransformation ident = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
  double lo[3], hi[3];
  if (EntitiesWorldBBox(root, ident, lo, hi)) PrintBBox("ROOT", "model", lo, hi);
  size_t ng = 0, ni = 0, nf = 0;
  SUEntitiesGetNumGroups(root, &ng);
  SUEntitiesGetNumInstances(root, &ni);
  SUEntitiesGetNumFaces(root, &nf);
  printf("root: faces=%zu groups=%zu instances=%zu\n", nf, ng, ni);
  if (ng) {
    std::vector<SUGroupRef> gs(ng);
    size_t got = 0;
    SUEntitiesGetGroups(root, ng, gs.data(), &got);
    for (size_t i = 0; i < got && i < 4000; ++i) {
      SUEntitiesRef e = SU_INVALID;
      SUGroupGetEntities(gs[i], &e);
      SUTransformation xf = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
      SUGroupGetTransform(gs[i], &xf);
      if (EntitiesWorldBBox(e, xf, lo, hi)) {
        std::string n = ReadSUString([&](SUStringRef* s) { return SUGroupGetName(gs[i], s); });
        PrintBBox("GROUP", n, lo, hi);
      }
    }
  }
  if (ni) {
    std::vector<SUComponentInstanceRef> is(ni);
    size_t got = 0;
    SUEntitiesGetInstances(root, ni, is.data(), &got);
    for (size_t i = 0; i < got && i < 4000; ++i) {
      SUComponentDefinitionRef def = SU_INVALID;
      SUComponentInstanceGetDefinition(is[i], &def);
      SUEntitiesRef e = SU_INVALID;
      SUComponentDefinitionGetEntities(def, &e);
      SUTransformation xf = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
      SUComponentInstanceGetTransform(is[i], &xf);
      if (EntitiesWorldBBox(e, xf, lo, hi)) {
        std::string n = ReadSUString([&](SUStringRef* s) { return SUComponentDefinitionGetName(def, s); });
        PrintBBox("INST", n, lo, hi);
      }
    }
  }
  SUModelRelease(&model);
  return 0;
}

static int MakeNested(const char* outPath) {
  printf("step1\n"); fflush(stdout);
  SUModelRef model = SU_INVALID;
  SUModelCreate(&model);
  SUEntitiesRef root = SU_INVALID;
  SUModelGetEntities(model, &root);

  SUComponentDefinitionRef defA = SU_INVALID;
  SUComponentDefinitionCreate(&defA);
  SUComponentDefinitionSetName(defA, "A");
  SUEntitiesRef aEnt = SU_INVALID;
  SUComponentDefinitionGetEntities(defA, &aEnt);
  MakeQuad(aEnt, 0, 0, 10);
  SUModelAddComponentDefinitions(model, 1, &defA);
  printf("step2\n"); fflush(stdout);

  SUTransformation TA = {0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 1, 0, 20, 0, 0, 1};
  SUTransformation TB = {1, 0, 0, 0, 0, 0, 1, 0, 0, -1, 0, 0, 0, 100, 0, 1};
  SUTransformation TB2 = {1, 0, 0, 0, 0, 0, 1, 0, 0, -1, 0, 0, 0, -100, 0, 1};

  printf("step2b\n"); fflush(stdout);
  SUComponentInstanceRef instA = SU_INVALID;
  SUComponentDefinitionCreateInstance(defA, &instA);
  printf("step3\n"); fflush(stdout);

  SUComponentDefinitionRef defB = SU_INVALID;
  SUComponentDefinitionCreate(&defB);
  SUComponentDefinitionSetName(defB, "B");
  SUEntitiesRef bEnt = SU_INVALID;
  SUComponentDefinitionGetEntities(defB, &bEnt);
  SUEntitiesAddInstance(bEnt, instA, nullptr);
  printf("step3c\n"); fflush(stdout);
  SUComponentInstanceSetTransform(instA, &TA);
  printf("step3d\n"); fflush(stdout);
  SUModelAddComponentDefinitions(model, 1, &defB);
  printf("step4\n"); fflush(stdout);

  SUComponentInstanceRef instB = SU_INVALID;
  SUComponentDefinitionCreateInstance(defB, &instB);
  SUComponentInstanceSetTransform(instB, &TB);
  SUEntitiesAddInstance(root, instB, nullptr);
  printf("step5\n"); fflush(stdout);

  SUGroupRef grp = SU_INVALID;
  SUGroupCreate(&grp);
  SUGroupSetName(grp, "G");
  SUEntitiesRef gEnt = SU_INVALID;
  SUGroupGetEntities(grp, &gEnt);
  MakeQuad(gEnt, 0, 0, 10);
  SUEntitiesAddGroup(root, grp);
  printf("step6\n"); fflush(stdout);
  SUGroupSetTransform(grp, &TB2);
  printf("step7\n"); fflush(stdout);

  MakeQuad(root, 0, 0, 5);
  printf("step8\n"); fflush(stdout);

  SUResult r = SUModelSaveToFile(model, outPath);
  printf("save=%s\n", ResName(r)); fflush(stdout);
  SUModelRelease(&model);
  return r == SU_ERROR_NONE ? 0 : 1;
}

static SUTransformation MatMulRow(const SUTransformation& a, const SUTransformation& b) {
  SUTransformation r;
  memset(&r, 0, sizeof(r));
  for (int i = 0; i < 4; ++i)
    for (int j = 0; j < 4; ++j) {
      double s = 0;
      for (int k = 0; k < 4; ++k) s += a.values[i * 4 + k] * b.values[k * 4 + j];
      r.values[i * 4 + j] = s;
    }
  return r;
}

static SUTransformation IdentXf() {
  SUTransformation t;
  memset(&t, 0, sizeof(t));
  t.values[0] = t.values[5] = t.values[10] = t.values[15] = 1.0;
  return t;
}

static void ExtendBox(double lo[3], double hi[3], double x, double y, double z) {
  if (x < lo[0]) lo[0] = x;
  if (y < lo[1]) lo[1] = y;
  if (z < lo[2]) lo[2] = z;
  if (x > hi[0]) hi[0] = x;
  if (y > hi[1]) hi[1] = y;
  if (z > hi[2]) hi[2] = z;
}

static void XfBox8(const SUTransformation& xf, const double blo[3], const double bhi[3], double lo[3], double hi[3]) {
  for (int i = 0; i < 8; ++i) {
    double x = (i & 1) ? bhi[0] : blo[0];
    double y = (i & 2) ? bhi[1] : blo[1];
    double z = (i & 4) ? bhi[2] : blo[2];
    double o[3];
    XfPoint(xf, x, y, z, o);
    ExtendBox(lo, hi, o[0], o[1], o[2]);
  }
}

static bool DirectFacesBBox(SUEntitiesRef ent, double lo[3], double hi[3]) {
  size_t nf = 0;
  if (SUEntitiesGetNumFaces(ent, &nf) != SU_ERROR_NONE || nf == 0) return false;
  bool any = false;
  for (int di = 0; di < 3; ++di) { lo[di] = 1e300; hi[di] = -1e300; }
  std::vector<SUFaceRef> faces(nf);
  size_t got = 0;
  if (SUEntitiesGetFaces(ent, nf, faces.data(), &got) != SU_ERROR_NONE) return false;
  for (size_t i = 0; i < got; ++i) {
    size_t nv = 0;
    SUFaceGetNumVertices(faces[i], &nv);
    if (nv == 0) continue;
    std::vector<SUVertexRef> vs(nv);
    size_t gv = 0;
    if (SUFaceGetVertices(faces[i], nv, vs.data(), &gv) != SU_ERROR_NONE) continue;
    for (size_t k = 0; k < gv; ++k) {
      SUPoint3D p;
      if (SUVertexGetPosition(vs[k], &p) == SU_ERROR_NONE) {
        ExtendBox(lo, hi, p.x, p.y, p.z);
        any = true;
      }
    }
  }
  return any;
}

static void WalkBBox(SUEntitiesRef ent, const SUTransformation& xf, bool localFirst, int depth, double lo[3], double hi[3]) {
  if (depth > 40) return;
  double blo[3], bhi[3];
  if (DirectFacesBBox(ent, blo, bhi)) XfBox8(xf, blo, bhi, lo, hi);
  size_t ng = 0;
  SUEntitiesGetNumGroups(ent, &ng);
  if (ng) {
    std::vector<SUGroupRef> gs(ng);
    size_t got = 0;
    SUEntitiesGetGroups(ent, ng, gs.data(), &got);
    for (size_t i = 0; i < got; ++i) {
      SUEntitiesRef e = SU_INVALID;
      SUGroupGetEntities(gs[i], &e);
      SUTransformation t = IdentXf();
      SUGroupGetTransform(gs[i], &t);
      SUTransformation child = localFirst ? MatMulRow(t, xf) : MatMulRow(xf, t);
      WalkBBox(e, child, localFirst, depth + 1, lo, hi);
    }
  }
  size_t ni = 0;
  SUEntitiesGetNumInstances(ent, &ni);
  if (ni) {
    std::vector<SUComponentInstanceRef> is(ni);
    size_t got = 0;
    SUEntitiesGetInstances(ent, ni, is.data(), &got);
    for (size_t i = 0; i < got; ++i) {
      SUComponentDefinitionRef def = SU_INVALID;
      SUComponentInstanceGetDefinition(is[i], &def);
      SUEntitiesRef e = SU_INVALID;
      SUComponentDefinitionGetEntities(def, &e);
      SUTransformation t = IdentXf();
      SUComponentInstanceGetTransform(is[i], &t);
      SUTransformation child = localFirst ? MatMulRow(t, xf) : MatMulRow(xf, t);
      WalkBBox(e, child, localFirst, depth + 1, lo, hi);
    }
  }
}

static void TestCompositionOrder(const char* path) {
  SUModelRef model = SU_INVALID;
  SUModelLoadStatus status = SUModelLoadStatus_Success;
  if (SUModelCreateFromFileWithStatus(&model, path, &status) != SU_ERROR_NONE) return;
  SUEntitiesRef root = SU_INVALID;
  SUModelGetEntities(model, &root);
  SUTransformation id = IdentXf();
  double tlo[3], thi[3];
  if (!EntitiesWorldBBox(root, id, tlo, thi)) {
    SUModelRelease(&model);
    return;
  }
  printf("SDK root bbox       : lo=(%.3f,%.3f,%.3f) hi=(%.3f,%.3f,%.3f)\n", tlo[0], tlo[1], tlo[2], thi[0], thi[1], thi[2]);
  for (int lf = 1; lf >= 0; --lf) {
    double lo[3] = {1e300, 1e300, 1e300}, hi[3] = {-1e300, -1e300, -1e300};
    WalkBBox(root, id, lf != 0, 0, lo, hi);
    printf("recomputed (%s): lo=(%.3f,%.3f,%.3f) hi=(%.3f,%.3f,%.3f)\n",
           lf ? "child=local*parent" : "child=parent*local", lo[0], lo[1], lo[2], hi[0], hi[1], hi[2]);
  }
  SUModelRelease(&model);
}

static void PrintXfLine(const char* tag, int depth, const std::string& name, const SUTransformation& t, const double lo[3], const double hi[3]) {
  printf("%s %d", tag, depth);
  printf("|T|");
  for (int i = 0; i < 16; ++i) printf("%s%.6g", i ? "," : "", t.values[i]);
  printf("|B|");
  for (int i = 0; i < 3; ++i) printf("%s%.4f", i ? "," : "", lo[i]);
  printf("|C|");
  for (int i = 0; i < 3; ++i) printf("%s%.4f", i ? "," : "", hi[i]);
  printf("|N|%s\n", name.c_str());
}

static void SubtreeWalk(SUEntitiesRef ent, const SUTransformation& worldXf, int depth, int maxDepth) {
  size_t ng = 0;
  if (SUEntitiesGetNumGroups(ent, &ng) == SU_ERROR_NONE && ng > 0) {
    std::vector<SUGroupRef> gs(ng);
    size_t got = 0;
    SUEntitiesGetGroups(ent, ng, gs.data(), &got);
    for (size_t i = 0; i < got; ++i) {
      SUEntitiesRef e = SU_INVALID;
      SUGroupGetEntities(gs[i], &e);
      SUTransformation t = IdentXf();
      SUGroupGetTransform(gs[i], &t);
      SUTransformation w = MatMulRow(t, worldXf);
      double lo[3], hi[3];
      if (!EntitiesWorldBBox(e, w, lo, hi)) { lo[0] = hi[0] = 0; }
      std::string name = ReadSUString([&](SUStringRef* s) { return SUGroupGetName(gs[i], s); });
      PrintXfLine("GROUP", depth, name, t, lo, hi);
      if (depth + 1 < maxDepth) SubtreeWalk(e, w, depth + 1, maxDepth);
    }
  }
  size_t ni = 0;
  if (SUEntitiesGetNumInstances(ent, &ni) == SU_ERROR_NONE && ni > 0) {
    std::vector<SUComponentInstanceRef> is(ni);
    size_t got = 0;
    SUEntitiesGetInstances(ent, ni, is.data(), &got);
    for (size_t i = 0; i < got; ++i) {
      SUComponentDefinitionRef def = SU_INVALID;
      SUComponentInstanceGetDefinition(is[i], &def);
      SUEntitiesRef e = SU_INVALID;
      SUComponentDefinitionGetEntities(def, &e);
      SUTransformation t = IdentXf();
      SUComponentInstanceGetTransform(is[i], &t);
      SUTransformation w = MatMulRow(t, worldXf);
      double lo[3], hi[3];
      if (!EntitiesWorldBBox(e, w, lo, hi)) { lo[0] = hi[0] = 0; }
      std::string name = ReadSUString([&](SUStringRef* s) { return SUComponentInstanceGetName(is[i], s); });
      if (name.empty()) name = ReadSUString([&](SUStringRef* s) { return SUComponentDefinitionGetName(def, s); });
      PrintXfLine("INST", depth, name, t, lo, hi);
      if (depth + 1 < maxDepth) SubtreeWalk(e, w, depth + 1, maxDepth);
    }
  }
}

static int CmdSubtree(const char* path, int topIndex, int maxDepth) {
  SUModelRef model = SU_INVALID;
  SUModelLoadStatus status = SUModelLoadStatus_Success;
  if (SUModelCreateFromFileWithStatus(&model, path, &status) != SU_ERROR_NONE) return 1;
  SUEntitiesRef root = SU_INVALID;
  SUModelGetEntities(model, &root);
  SUEntitiesRef target = SU_INVALID;
  SUTransformation xf = IdentXf();
  std::string label;
  size_t ng = 0;
  SUEntitiesGetNumGroups(root, &ng);
  std::vector<SUGroupRef> gs(ng);
  size_t got = 0;
  if (ng) SUEntitiesGetGroups(root, ng, gs.data(), &got);
  if (topIndex < (int)got) {
    SUGroupGetEntities(gs[topIndex], &target);
    SUGroupGetTransform(gs[topIndex], &xf);
    label = ReadSUString([&](SUStringRef* s) { return SUGroupGetName(gs[topIndex], s); });
  } else {
    size_t ni = 0;
    SUEntitiesGetNumInstances(root, &ni);
    std::vector<SUComponentInstanceRef> is(ni);
    size_t g2 = 0;
    if (ni) SUEntitiesGetInstances(root, ni, is.data(), &g2);
    int k = topIndex - (int)got;
    if (k < 0 || k >= (int)g2) { SUModelRelease(&model); printf("bad index\n"); return 2; }
    SUComponentDefinitionRef def = SU_INVALID;
    SUComponentInstanceGetDefinition(is[k], &def);
    SUComponentDefinitionGetEntities(def, &target);
    SUComponentInstanceGetTransform(is[k], &xf);
    label = ReadSUString([&](SUStringRef* s) { return SUComponentInstanceGetName(is[k], s); });
    if (label.empty()) label = ReadSUString([&](SUStringRef* s) { return SUComponentDefinitionGetName(def, s); });
  }
  double lo[3], hi[3];
  EntitiesWorldBBox(target, xf, lo, hi);
  PrintXfLine("TOP", 0, label, xf, lo, hi);
  SubtreeWalk(target, xf, 1, maxDepth);
  SUModelRelease(&model);
  return 0;
}

int wmain(int argc, wchar_t** argv) {
  SetConsoleOutputCP(CP_UTF8);
  if (argc < 3) {
    printf("usage: skp_probe dump <model.skp> | make <out.skp> <texture.png>\n");
    return 2;
  }
  // argv are already UTF-8 narrow strings under MSVC when /utf-8 + wmain? Convert explicitly.
  auto narrow = [](const wchar_t* w) {
    std::string out;
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n > 1) {
      out.resize(n);
      WideCharToMultiByte(CP_UTF8, 0, w, -1, &out[0], n, nullptr, nullptr);
      out.pop_back();
    }
    return out;
  };
  std::string cmd = narrow(argv[1]);
  std::string arg2 = argc >= 3 ? narrow(argv[2]) : std::string();
  std::string arg3 = argc >= 4 ? narrow(argv[3]) : std::string();
  SUInitialize();
  int rc = 2;
  if (cmd == "dump" && argc >= 3) {
    rc = DumpModel(arg2.c_str());
  } else if (cmd == "make" && argc >= 4) {
    rc = MakeFixture(arg2.c_str(), arg3.c_str());
  } else if (cmd == "resave" && argc >= 4) {
    rc = ResaveModel(arg2.c_str(), arg3.c_str());
  } else if (cmd == "bbox" && argc >= 3) {
    rc = CmdBbox(arg2.c_str());
  } else if (cmd == "make2" && argc >= 3) {
    rc = MakeNested(arg2.c_str());
  } else if (cmd == "testorder" && argc >= 3) {
    TestCompositionOrder(arg2.c_str());
    rc = 0;
  } else if (cmd == "subtree" && argc >= 4) {
    rc = CmdSubtree(arg2.c_str(), _wtoi(argv[3]), argc >= 5 ? _wtoi(argv[4]) : 3);
  } else {
    printf("unknown command\n");
  }
  SUTerminate();
  return rc;
}
