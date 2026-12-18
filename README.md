# skp2gltf — SketchUp (.skp) 离线转 glTF 2.0 (.glb) 独立工具

把 SketchUp 模型离线转换为单文件二进制 glTF（`.glb`），供无网络的机器使用。
不依赖 SketchUp 软件、不联网、不写注册表：读取用 Trimble 官方 SketchUp SDK（C API），
导出器自行实现（GLB 写入 + stb PNG 编码，无其他运行时依赖）。

## 目录结构

```
tools/skp2gltf/
├─ src/
│  ├─ main.cpp          命令行入口（wmain，支持中文/Unicode 路径、拖放、批处理）
│  ├─ convert.h/.cpp    SKP → glTF 场景转换（SDK 读取、材质/贴图/层级/矩阵）
│  ├─ gltf_writer.h/.cpp 最小 GLB 2.0 写出器（JSON + BIN 分块）
│  ├─ png_encode.h/.cpp PNG 编码封装（stb_image_write）
│  ├─ util.h/.cpp       UTF-8/UTF-16、路径、文件工具（Win32）
│  └─ probe.cpp         开发用 SDK 诊断探针（dump/bbox/make…，不随包发布）
├─ third_party/
│  ├─ sketchup-sdk/     SketchUp SDK 头文件 + 导入库 + 运行库 DLL（不入库，见下）
│  └─ stb/stb_image_write.h   v1.19，public domain（钉在 commit 21866938）
├─ packaging/           分发包里的 README.txt 与 drag_convert.cmd
├─ test/test.skp        冒烟用样例（来自 zhuzhaoyun/skp2gltf 仓库的示例模型）
├─ build.cmd            构建（MSVC 2015+ 均可；本机实测 VS2015 v140）
└─ make_dist.cmd        组装 dist\skp2gltf-win64\ 并打 zip
```

`third_party/sketchup-sdk/` 布局：`include/SketchUpAPI/...`（头文件）、`lib/SketchUpAPI.lib`、
`SketchUpAPI.dll`、`SketchUpCommonPreferences.dll`。本机此目录当前为 SDK 24.0.594（SketchUp 2024，
VS2022 v143 构建的官方 C API，纯 C ABI，VS2015 编译的 exe 可直接链接调用）。
要支持更新版本的 SKP 文件，用 Trimble Extension Warehouse 下载的最新 SDK zip 替换同名目录后重跑 `build.cmd` 即可
（`SketchUpAPI.dll` 需与 `SketchUpAPI.lib` 配套；README 末尾有版本说明）。

## 构建

```bat
:: 仅构建 exe（输出 build\skp2gltf.exe）
build.cmd

:: 同时构建诊断探针 build\skp_probe.exe
build.cmd --dev

:: 构建并打包：dist\skp2gltf-win64\ + dist\skp2gltf-win64.zip
build.cmd --dist
```

- `build.cmd` 自动寻找 MSVC 环境：优先 `vswhere`（VS2017+ Build Tools / Community），否则回退本机 VS2015 `vcvarsall.bat amd64`。
- exe 用 `/MT` 静态 CRT；`SketchUpAPI.dll` 需要 `msvcp140.dll / msvcp140_codecvt_ids.dll / vcruntime140.dll / vcruntime140_1.dll`，
  `make_dist.cmd` 会把这 4 个运行库一并拷进便携目录（优先取 `VCToolsRedistDir`，否则取 `System32`），离线机无需安装 VC 运行库。
- 本机（2026-12）仅装有 VS2015 编译器（`Microsoft Visual Studio\18` 目录为空，无 Ninja/MSBuild），
  因此构建脚本走的是直接调用 `cl.exe` 的方式，不依赖 CMake。

## 使用

```text
skp2gltf [选项] <输入.skp | 目录> [...]
skp2gltf [选项] <输入.skp> -o <输出.glb>

  -o, --output <路径>   指定输出 .glb（仅限单个输入；默认=输入同目录同名 .glb）
      --no-textures     不导出贴图，仅保留材质颜色
      --include-hidden  包含隐藏对象与隐藏标签（默认跳过）
      --verbose         输出过程信息
      --pause           结束前等待按键
  -h, --help / --version
```

- 目录输入会递归查找 `*.skp` 批量转换；多个文件/目录可混用。退出码：0 全部成功，1 有失败，2 用法错误。
- 拖放：把 `.skp` 或文件夹拖到 `dist\skp2gltf-win64\drag_convert.cmd`（内部 `skp2gltf.exe %* --pause`）或直接拖到 `skp2gltf.exe`。
- 控制台输出 UTF-8 中文：进度、`面/三角/顶点 | 网格/材质/贴图 | 大小 | 耗时`，以及隐藏跳过数、版本偏旧警告、失败面/贴图计数。

## 导出规则

- **坐标**：SKP 内部为英寸、Z-up 右手系 → glTF 米、Y-up：`(x, y, z) → (0.0254x, 0.0254z, -0.0254y)`。
- **层级**：组 / 组件实例镜像为 glTF 节点树；同一组件定义的直接几何只生成一个网格，被多个实例共享（实例化复用）。
  节点矩阵由 SKP `SUTransformation` 经 `B·M·A` 共轭换算（`A` 为上面的轴向+单位变换，`B=A⁻¹`）。
- **网格重定心**：每个网格按包围盒中心平移存储（减少 float32 误差），偏移作为节点平移合并进矩阵
  （`T' = T_row(c)·T`，带旋转/缩放时按线性部分变换）；同时带子节点的节点改为挂一个专用叶子网格节点，避免偏移影响子节点。
- **材质**：`pbrMetallicRoughness`（`metallicFactor=0`、`roughnessFactor=1`）；颜色材质 `baseColorFactor` 取 SKP 材质颜色；
  贴图材质取贴图（`ColorizedTexture` 取 colorized 图像），透明度 <1 或贴图使用 alpha 时 `alphaMode=BLEND`；
  未上色的面用默认灰（0.8）；面正反面材质不同时正面一个图元、反面反向绕序一个图元（单面材质），否则合并为一个 `doubleSided` 图元。
- **贴图**：优先通过 `SUTextureWriteOriginalToFile` 原样提取 `.jpg/.jpeg/.png`（不重编码，体积最小）；否则用 `SUImageRep`
  解出 RGBA 像素后用 stb 编码为 PNG。相同的 SKP 纹理只导出一份图像。
- **UV**：`u = S/Q`、`v = 1 − T/Q`（SketchUp 纹理 V 轴向上，glTF V 轴向下；采样器为 REPEAT）。
  材质继承自组/组件（面本身未上材质）时，SDK 返回的 STQ 为模型坐标，按文档乘 `s_scale/t_scale` 归一化；
  直接贴在面上的材质不乘。`Q≠1`（投影类贴图）按除以 Q 做线性近似。
- **法线**：平面面取 `SUFaceGetNormal` 赋给该面全部顶点（SDK `SUMeshHelper` 三角形绕序与正面法线一致，已验证）。
- **隐藏**：默认跳过 `SUDrawingElementGetHidden` 为真或所在标签不可见的组/实例；`--include-hidden` 关闭过滤。
- **不导出**：边线/曲线、标注文字、剖切面、相机/场景、`SUImage` 图片实体。这些实体可能使 SDK 自带包围盒略大于导出结果（见验证）。

## 验证记录（本机，2026-12）

1. **SDK 语义探针**（`skp_probe`）构造合成模型确认：
   - `SUTransformation` 的 16 个数：平移在 `[12..14]`，节点矩阵按 `B·M·A` 换算后与公式逐项一致；
   - `SUMeshHelper` 三角绕序 = 正面（跨积·法线 > 0）；`SUImageRepGetColorAtUV(0,0)` 取样图像左下 → SketchUp 纹理 V 向上，glTF 需 `1-v`；
   - 材质挂在组/实例上（继承）时 STQ 为英寸坐标，需乘 `s_scale/t_scale`；直接材质已归一化（如 68.27in×1/72 = 0.948 ✓）；
   - 变换链组合顺序：`world = M_子 · M_父`（行向量）/ glTF 列向量层级 `C_父 · C_子` 与 SDK `SUEntitiesGetBoundingBox` 真值一致
     （反向组合会得到 6.7e5 英寸的荒谬值）。
2. **`test/test.skp`**（156 面）：4 网格 / 29 材质 / 2 贴图；自写软件光栅器渲染确认人物竖立、岩石箱贴图、玻璃立方体、红/灰方块位置与贴图朝向正确。
3. **`洪湖学校0421(1).skp`**（161 MB，真实模型）：203,178 面 → 663,655 三角（实例展开 1694 万）/ 1,275 网格 / 130,869 节点 / 377 材质 / 148 贴图，
   输出 160 MB，耗时 38 s（ImageToStl 网页产物为 93.7 MB .gltf + 485 MB .bin ≈ 578 MB）。
   - 世界包围盒与 SDK 真值、ImageToStl 输出**逐位一致**：`min=(-424.381,-2.523,-572.710) max=(745.048,28.150,631.436)`（米）；
   - 顶层 63 个子对象（44 组 + 19 实例）的包围盒全部与 SDK `SUEntitiesGetBoundingBox` 真值吻合（2% 容差）；
   - GLB 结构校验通过（chunk/对齐/accessor 边界/min-max/索引范围/节点可达性/图像签名）。
4. **`测试.skp`**（63 MB，真实模型）：286,485 面 → 380,899 三角 / 100 网格 / 673 节点 / 273 材质 / 2 贴图，输出 26.9 MB，耗时 6.4 s。
   - 顶层 527 个实例包围盒全部与 SDK 真值吻合；整体包围盒与 SDK 真值一致（SDK 全量 bbox 下限多出的 ~450in 来自无边线的边/曲线实体，面几何 bbox 与导出结果完全相同）。
   - `--include-hidden`：洪湖学校 203,178 → 205,870 面（12 个隐藏对象/标签），输出仍通过结构校验。
5. **CLI 回归**：默认输出、目录递归批处理（含中文/空格文件名的 `.skp` 与 `.glb`）、`-o` 嵌套建目录、`--no-textures`、`--include-hidden`、`--pause`、`drag_convert.cmd` 拖放参数、`-o` 多输入报错，均符合预期。

## 已知限制

- 仅导出面带贴图/材质；边线、文字、剖切、相机不导出（因此与 SKP 自带“含边线”包围盒可能有差）。
- 隐藏对象默认不导出；非投影贴图做线性近似；超过 4 GiB 的 GLB 不支持。
- 输出节点可能较多（每个实例一个节点、带子节点的节点多一个网格叶子节点），对大模型在部分查看器里首次加载会稍慢。
- 若用低版本 SDK 读更高版本 SketchUp 保存的文件，会打印警告并可能缺少新增数据（换官方最新 SDK 重编即可）。
- 运行环境要求：Windows 10/11 x64（`SketchUpAPI.dll` 依赖 `api-ms-win-crt-*`，Win10 自带 UCRT）。

## 来源与许可

- `third_party/sketchup-sdk/`：Trimble SketchUp SDK 文件（`SketchUpAPI.dll` 24.0.594、`SketchUpCommonPreferences.dll`、导入库与头文件），
  使用/分发须遵守 Trimble SketchUp SDK 许可协议（从 SketchUp 官网 Extension Warehouse / Developer Center 下载时接受的协议）。
- `third_party/stb/stb_image_write.h`：v1.19（public domain / MIT），commit `21866938dc8288aec83f31bb02e655a0d3847cd7`。
- `test/test.skp`：取自 `zhuzhaoyun/skp2gltf` 仓库（GPLv3 项目）的示例模型，仅作冒烟样例。
- 本工具自身源码为原创实现（未拷贝参考仓库代码）。
