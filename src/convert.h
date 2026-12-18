#pragma once

#include <cstddef>
#include <string>

struct ConvertOptions {
  bool includeHidden = false;  // export hidden entities / invisible tags too
  bool exportTextures = true;
  bool verbose = false;
};

struct ConvertStats {
  size_t faces = 0;
  size_t triangles = 0;
  size_t vertices = 0;
  size_t failedFaces = 0;
  size_t failedTextures = 0;
  size_t skippedHidden = 0;
  size_t meshes = 0;
  size_t nodes = 0;
  size_t materials = 0;
  size_t textures = 0;
  size_t images = 0;
  bool modelNewerThanSdk = false;
  int modelVersionMajor = 0;
  int modelVersionMinor = 0;
  int modelVersionBuild = 0;
  double seconds = 0.0;
};

// Converts one SketchUp .skp file into a single-file binary glTF (.glb).
// Requires SUInitialize() to have been called by the caller.
bool ConvertSkpToGlb(const std::wstring& skpPath, const std::wstring& glbPath,
                     const ConvertOptions& options, ConvertStats& stats, std::string& error);
