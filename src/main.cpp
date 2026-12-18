// skp2gltf - offline SketchUp (.skp) to glTF 2.0 binary (.glb) converter.
#include <windows.h>

#include <SketchUpAPI/sketchup.h>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "convert.h"
#include "util.h"

namespace {

const char* kVersion = "0.1.0";

void PrintUsage() {
  printf(
      "skp2gltf %s - SketchUp (.skp) -> glTF 2.0 二进制 (.glb) 离线转换工具\n"
      "\n"
      "用法:\n"
      "  skp2gltf [选项] <输入.skp | 目录> [...]\n"
      "  skp2gltf [选项] <输入.skp> -o <输出.glb>\n"
      "  把 .skp 文件拖到 skp2gltf.exe 上也可直接转换\n"
      "\n"
      "选项:\n"
      "  -o, --output <路径>   指定输出 .glb 路径（仅限单个输入；默认为输入同目录同名 .glb）\n"
      "      --no-textures     不导出贴图，仅保留材质颜色\n"
      "      --include-hidden  包含隐藏对象与隐藏标签（默认跳过不可见内容）\n"
      "      --verbose         输出更详细的过程信息\n"
      "      --pause           结束前等待按键（拖放/双击运行时便于查看结果）\n"
      "  -h, --help            显示本帮助\n"
      "      --version         显示版本号\n"
      "\n"
      "说明:\n"
      "  - 目录输入会递归查找其中的所有 .skp 文件并批量转换。\n"
      "  - 输出为单文件 GLB：内嵌网格、材质与贴图，单位米、Y 轴向上（glTF 约定）。\n"
      "  - 全程离线运行，不访问网络。\n",
      kVersion);
}

void PrintSummary(const ConvertStats& st, const std::wstring& outPath) {
  double mb = (double)skp2gltf::FileSizeOrZero(outPath) / (1024.0 * 1024.0);
  printf("      完成: 面=%zu 三角=%zu 顶点=%zu | 网格=%zu 材质=%zu 贴图=%zu | %.2f MB | %.2f s\n",
         st.faces, st.triangles, st.vertices, st.meshes, st.materials, st.images, mb, st.seconds);
  if (st.modelNewerThanSdk) {
    printf("      警告: 该 SKP 由更新版本的 SketchUp 保存 (%d.%d.%d)，当前 SDK 可能读不全新增数据\n",
           st.modelVersionMajor, st.modelVersionMinor, st.modelVersionBuild);
  }
  if (st.skippedHidden > 0) {
    printf("      提示: 跳过隐藏对象/隐藏标签 %zu 个（加 --include-hidden 可包含）\n", st.skippedHidden);
  }
  if (st.failedFaces > 0 || st.failedTextures > 0) {
    printf("      警告: 解析失败被跳过的面=%zu 贴图=%zu\n", st.failedFaces, st.failedTextures);
  }
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
  SetConsoleOutputCP(CP_UTF8);

  ConvertOptions opt;
  bool pause = false;
  bool verbose = false;
  std::wstring outputArg;
  bool hasOutput = false;
  std::vector<std::wstring> inputs;
  bool endOfOptions = false;

  for (int i = 1; i < argc; ++i) {
    std::wstring a = argv[i];
    if (!endOfOptions && a == L"--") {
      endOfOptions = true;
      continue;
    }
    if (!endOfOptions && !a.empty() && a[0] == L'-') {
      if (a == L"-h" || a == L"--help" || a == L"/?") {
        PrintUsage();
        return 0;
      }
      if (a == L"--version") {
        printf("skp2gltf %s\n", kVersion);
        return 0;
      }
      if (a == L"-o" || a == L"--output") {
        if (i + 1 >= argc) {
          printf("错误: %ls 需要一个路径参数\n", a.c_str());
          return 2;
        }
        outputArg = argv[++i];
        hasOutput = true;
        continue;
      }
      if (a == L"--no-textures") {
        opt.exportTextures = false;
        continue;
      }
      if (a == L"--include-hidden") {
        opt.includeHidden = true;
        continue;
      }
      if (a == L"--verbose" || a == L"-v") {
        verbose = true;
        continue;
      }
      if (a == L"--pause") {
        pause = true;
        continue;
      }
      printf("错误: 未知选项 %ls（用 --help 查看用法）\n", a.c_str());
      return 2;
    }
    inputs.push_back(a);
  }
  opt.verbose = verbose;

  if (inputs.empty()) {
    PrintUsage();
    return 2;
  }

  // Expand inputs (files as-is, directories recursively for *.skp).
  std::vector<std::wstring> files;
  for (size_t i = 0; i < inputs.size(); ++i) {
    const std::wstring& in = inputs[i];
    if (skp2gltf::IsDirectory(in)) {
      std::vector<std::wstring> found;
      skp2gltf::ListSkpFilesRecursive(in, found);
      if (verbose) printf("目录 %ls: 找到 %zu 个 .skp\n", in.c_str(), found.size());
      files.insert(files.end(), found.begin(), found.end());
    } else if (skp2gltf::FileExists(in)) {
      files.push_back(in);
    } else {
      printf("错误: 输入不存在 %ls\n", in.c_str());
      if (pause) {
        printf("按回车键退出...");
        getchar();
      }
      return 2;
    }
  }
  if (files.empty()) {
    printf("没有找到可转换的 .skp 文件\n");
    if (pause) {
      printf("按回车键退出...");
      getchar();
    }
    return 1;
  }
  if (hasOutput && files.size() > 1) {
    printf("错误: -o/--output 只能用于单个输入文件（当前 %zu 个）\n", files.size());
    return 2;
  }

  SUInitialize();

  int failures = 0;
  for (size_t i = 0; i < files.size(); ++i) {
    const std::wstring& in = files[i];
    std::wstring out;
    if (hasOutput) {
      if (skp2gltf::IsDirectory(outputArg) || outputArg[outputArg.size() - 1] == L'\\' ||
          outputArg[outputArg.size() - 1] == L'/') {
        out = skp2gltf::JoinPath(outputArg, skp2gltf::FileStem(in) + L".glb");
      } else {
        out = outputArg;
      }
    } else {
      std::wstring dir = skp2gltf::ParentDir(in);
      out = (dir.empty() ? std::wstring() : dir + L"\\") + skp2gltf::FileStem(in) + L".glb";
    }

    printf("[%zu/%zu] %ls\n", i + 1, files.size(), in.c_str());
    printf("      输出: %ls\n", out.c_str());

    std::wstring outDir = skp2gltf::ParentDir(out);
    if (!outDir.empty() && !skp2gltf::IsDirectory(outDir)) {
      if (!skp2gltf::EnsureDirectory(outDir)) {
        printf("      失败: 无法创建输出目录 %ls\n", outDir.c_str());
        ++failures;
        continue;
      }
    }

    ConvertStats st;
    std::string err;
    bool ok = ConvertSkpToGlb(in, out, opt, st, err);
    fflush(stdout);
    if (ok) {
      PrintSummary(st, out);
    } else {
      ++failures;
      printf("      失败: %s\n", err.c_str());
    }
    fflush(stdout);
  }

  SUTerminate();

  if (files.size() > 1) {
    printf("\n全部完成: 成功 %zu 个, 失败 %d 个\n", files.size() - (size_t)failures, failures);
  }
  if (pause) {
    printf("按回车键退出...");
    fflush(stdout);
    getchar();
  }
  return failures == 0 ? 0 : 1;
}
