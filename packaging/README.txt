skp2gltf 0.1.0 — SketchUp(.skp) 转 glTF 2.0 二进制(.glb) 离线工具
====================================================================

特点
  - 完全离线：不联网、不写注册表、不依赖 SketchUp 软件。
  - 单文件输出：.glb（网格 + 材质 + 贴图全部内嵌），坐标按 glTF 约定：米、Y 轴向上。
  - 保留组/组件层级与实例复用；导出材质颜色、贴图、UV、透明度与双面。
  - 默认跳过隐藏对象与不可见标签（加 --include-hidden 可包含）。

快速使用
  1) 拖放：把 .skp 文件或文件夹拖到 drag_convert.cmd 上，结果 .glb 生成在源文件旁边。
  2) 拖到 skp2gltf.exe 上亦可（默认输出到源文件同目录、同名 .glb）。
  3) 命令行：
       skp2gltf.exe <输入.skp | 目录> [...]          单个/多个文件或目录（目录递归查找 .skp）
       skp2gltf.exe <输入.skp> -o <输出.glb>        指定输出路径（仅限单个输入）
     选项：
       --no-textures     不导出贴图，仅保留材质颜色
       --include-hidden  包含隐藏对象与隐藏标签
       --verbose         输出过程信息
       --pause           结束前等待按键
       -h, --help        帮助
       --version         版本号

文件夹内容
  skp2gltf.exe                        主程序
  drag_convert.cmd                    拖放转换入口（带“按回车退出”）
  SketchUpAPI.dll                     官方 SketchUp SDK 运行库（读取 .skp）
  SketchUpCommonPreferences.dll       SDK 运行库
  msvcp140.dll 等 4 个运行库           SketchUpAPI.dll 依赖的 VC 运行库（随目录加载，无需另装）

已知限制
  - 仅导出面（含贴图/材质）；边线、标注文字、剖切面、相机场景不导出。
  - 隐藏对象/隐藏标签默认不导出。
  - 非投影类贴图（UVQ 里 Q!=1）按 Q 归一化做线性近似。
  - 若 SKP 由比内置 SDK 更新的 SketchUp 保存，转换会完成并给出警告，但可能缺少新增数据。
  - 输出超过 4GB 的模型暂不支持。
