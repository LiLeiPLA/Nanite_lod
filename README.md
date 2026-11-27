# UE5 Nanite Viewer 技术说明

## 1. 项目目标

本项目是一个基于 Vulkan 的 Windows 3D 网格查看器，复现 Nanite 风格的几何处理流程：读取 OBJ，构建三角形 Cluster，生成层级 LOD 与 BVH，并通过 GPU compute shader 完成可见性测试和 LOD 选择。查看器包含 Debug、LOD、Main 三种模式。

## 2. 目录与模块

- `program/unified_viewer`：程序入口、窗口循环、ImGui 面板、三种 ViewerMode 和 GLSL shader。
- `mesh`：使用 Assimp 读取 OBJ 等模型，统一为位置和索引数组。
- `mesh_simplify`：基于误差的网格简化，内部使用 Heap、HashTable、BitArray 管理候选边和拓扑状态。
- `virtual_mesh`：Cluster/ClusterGroup 数据结构、分组、父级 LOD、BVH 和导出。
- `vk`：Vulkan 实例、设备、交换链、Buffer/Image、RenderPass、Pipeline、Descriptor 和命令缓冲封装。
- `vk_win`：GLFW 窗口及 Win32 surface 创建。
- `sdk`：项目导出的头文件和静态库；`build-local` 是当前构建输出。

## 3. 数据处理路线

1. `Mesh::load(path)` 调用 Assimp 导入模型，将每个面展开为统一顶点/索引，并保留材质和纹理路径。
2. `cluster_triangles` 按固定三角形数量切分网格，生成 Cluster。每个 Cluster 保存顶点偏移、三角形偏移、包围球、误差和父级信息。
3. `group_clusters` 将 Cluster 组织成 ClusterGroup，记录组内数量、数据偏移和最大父级误差。
4. `MeshSimplifier::simplify(target_num_tri)` 通过优先队列选择低代价边折叠；HashTable 维护边/顶点映射，BitArray 维护删除和有效状态。
5. `build_parent_clusters` 对低层级 Cluster 继续简化，建立父子层级和 LOD 误差。
6. `VirtualMesh::build_bvh` 根据 Cluster 包围球构建 BVH，用于视锥、遮挡和屏幕误差测试。
7. `ExportLODModel` 将 Header、Cluster、ClusterGroup、顶点、三角形索引和组索引写入二进制 `.txt` 数据文件。

文件格式的 Header 为 4 个 `u32`：Cluster 数、保留字段、Group 数据偏移、保留字段。Cluster 为 16 个字段，包含顶点/三角形偏移、包围球、LOD 误差、父级误差、Group ID 和 mip level；ClusterGroup 为 8 个字段。

## 4. Vulkan 初始化与每帧逻辑

`UnifiedViewerApp::run` 依次调用 `init_vulkan`、`init_imgui`，然后进入 `main_loop`。初始化阶段创建 Vulkan instance、选择物理设备和队列、创建 GLFW surface、交换链、深度图、RenderPass、DescriptorSet、Pipeline 和命令池。

每帧流程为：

1. `Window::poll_events` 处理键盘、鼠标和窗口尺寸。
2. 获取交换链图像并等待对应 fence。
3. 当前 ViewerMode 的 `update_and_render` 更新相机、GPU Buffer、Push Constants 和 Dispatch 参数。
4. Compute shader 对 Cluster 做视锥/屏幕误差/遮挡测试，写入可见 Cluster 或间接绘制参数。
5. Graphics pipeline 绘制可见三角形；Debug 模式还可以绘制 Cluster、Group、Sphere、BVH 深度和热力图。
6. ImGui 渲染模式选择、模型加载、日志和调试参数。
7. 提交命令缓冲并 present。

`write_bindless_set` 将 Buffer 或 CombinedImageSampler 批量写入 bindless descriptor，减少每个 Cluster 的绑定开销。Buffer/Image/Barrier 封装负责资源创建、布局转换和同步。

## 5. 三种查看模式

- **Debug Viewer**：加载 OBJ，显示三角形、Cluster、Group、包围球和 BVH 调试结果，并生成同名 LOD 数据文件。
- **LOD Viewer**：读取已生成的 `.txt`，按 GPU 层级选择结果显示 Triangle、Cluster、Group 和 Level。
- **Main Viewer**：执行完整 Nanite 风格管线，包括 BVH 剔除、LOD 选择、间接绘制和最终着色。

`ViewerMode` 是统一接口，核心虚函数包括 `init`、`on_activated`、`update_and_render`、`render_imgui`、`cleanup` 和 `load_model`。`UnifiedViewerApp::switch_mode` 负责停用旧模式、激活新模式并同步 UI 状态。

## 6. Shader 逻辑

`main_culling.comp` 和 `lod_culling.comp` 负责 Cluster 可见性及 LOD 选择；`main_hzb.frag` 生成层级深度缓冲；`main_viewer.vert/frag` 完成主视图绘制；`lod_viewer.vert/frag` 和 `debug_viewer.vert/frag` 用于对应调试显示。CMake 在构建时使用 Vulkan SDK 的 `glslangValidator` 将 GLSL 编译为 `.spv`。

## 7. 当前构建与运行

当前构建目录：`ue5-nanite-core/build-local`。运行文件：`ue5-nanite-core/build-local/program/unified_viewer/Release/nanite-unified-viewer.exe`。运行时 DLL 已复制到 exe 同目录；工作目录必须保持为该 Release 目录，以便找到 `shader/` 和 `program/asset/`。

重新配置时使用 VS 2026 自带 CMake，并指定：

```powershell
cmake -S ue5-nanite-core -B ue5-nanite-core/build-local -G "Visual Studio 18 2026" -A x64 `
  -DCMAKE_PREFIX_PATH="E:/Tools/srcTEX/dependencies/vcpkg_installed/x64-windows" `
  -DVulkan_ROOT="D:/VulkanSDK/1.3.296.0"
cmake --build ue5-nanite-core/build-local --config Release --target nanite-unified-viewer
```

旧的 `ue5-nanite-core/build` 已清除；当前保留 `build-local`、源码、项目 SDK、Vulkan SDK 引用和运行依赖。

## 8. 操作键

WASD 移动相机，鼠标旋转视角，B 切换鼠标锁定，Q 退出，J/K 切换显示模式，U/I 调整 mip，L 切换外轮廓。OBJ 通过 Debug Viewer 加载；生成的 `.txt` 可在 LOD Viewer 或 Main Viewer 中继续加载。

## 9. 已知编译提示

部分源码含中文注释或历史编码，MSVC 可能输出 C4819/C4828 警告；它们不影响当前 Release 链接。`virtual_mesh` 中将指针转换为 `u32` 的代码会产生 64 位截断警告，属于现有数据布局实现，后续若支持更严格的平台可改为显式索引表。

## 10. 代码规范化约定

本次整理保持所有算法、数据布局、资源绑定和输入行为不变，采用以下命名规则：类型使用 PascalCase（如 `VirtualMesh`、`ClusterGroup`），函数使用 snake_case（如 `build_bvh`、`update_and_render`），成员变量使用 snake_case 并以 `_` 结尾（如 `window_`、`current_mode_index_`），常量使用小写 snake_case（如 `cluster_size`）。Vulkan 类型保留 `Vk`/`vk` 前缀，以便区分封装层和原生 API。公共结构体和核心函数已增加用途、输入输出和阶段职责注释；调用方不应依赖内部 vector 的排列以外的未声明行为。

## 11. 调用逻辑（从入口到 GPU 绘制）

```text
main
 └─ UnifiedViewerApp::run
    ├─ init_vulkan
    │  ├─ Window::create / Window::build_vk_surface
    │  ├─ Vulkan instance/device/queue
    │  ├─ swapchain、image view、depth image
    │  └─ command pool、descriptor、pipeline
    ├─ init_imgui
    └─ main_loop
       ├─ Window::poll_events
       ├─ switch_mode（首次或 UI 请求切换）
       ├─ ViewerMode::update_and_render
       │  ├─ 上传相机和模型 Buffer
       │  ├─ dispatch culling compute shader
       │  ├─ barrier：compute 写入 → indirect draw 读取
       │  └─ graphics pass 绘制可见 Cluster
       ├─ ViewerMode::render_imgui
       ├─ ImGuiLayer 绘制界面
       └─ submit/present
```

模型加载调用链为：`ViewerMode::load_model` → `Mesh::load` → `cluster_triangles` → `group_clusters` → `MeshSimplifier::simplify` → `build_parent_clusters` → `VirtualMesh::build_bvh`。Debug Viewer 在最后调用 `ExportLODModel`；LOD/Main Viewer 读取导出的二进制数组并建立 GPU Buffer。

资源生命周期遵循“创建—使用—销毁”顺序：Vulkan 设备和交换链先创建，Buffer/Image/Pipeline 依附设备创建；每帧 fence 保证 CPU 复用资源前 GPU 已完成；退出时先清理 ViewerMode、ImGui 和交换链资源，最后销毁设备和 instance。任何新增函数应在对应头文件说明前置条件、资源所有权和失败返回值。

## 12. 本次代码注释范围

已为 `Cluster`、`ClusterGroup`、`VirtualMesh` 及 Cluster 划分、分组、父级 LOD、BVH 构建接口补充职责注释。后续扩展时应优先在公共头文件注释接口，再在复杂循环（边折叠、BVH 分裂、GPU barrier）旁说明“不变量”和同步原因，避免只描述语句表面含义。

### 13. 分阶段重写记录：virtual_mesh（第一步）

第一步处理 `virtual_mesh` 数据层，未改变任何算法和内存布局。内部辅助函数统一为 snake_case：`update_cluster_bounds`、`add_leaf_node`、`recursive_split`、`recursive_flatten`；原调用点已同步更新。`Cluster`、`ClusterGroup`、`VirtualMesh`、`BVH` 和 `HitInfo` 增加了接口职责注释，说明它们在 Cluster 构建、层级 LOD、BVH 查询和 GPU 上传中的作用。使用独立依赖目录重新配置并编译通过，生成的 Release 可执行文件保持不变。


### 14. �ֽ׶���д��¼��mesh_simplification���ڶ�����

��Ŀ¼ mesh_simplify �淶Ϊ mesh_simplification��ͳһ emaining_vertex_count��emaining_triangle_count��	arget_triangle_count �Ⱥ���������������ͬ������ CMake ������ include/call site���㷨��������ֲ��䣬Release ������ͨ����

### 15. 分阶段重写记录：mesh（第三步）

将 `Mesh::load` 重命名为 `Mesh::load_from_file`，将 `flatten` 重命名为 `flatten_vertices`，使函数名明确表达输入和输出。同步更新 Debug Viewer 调用点，并为模型导入、顶点布局和索引展开增加注释。Assimp 导入、顶点索引、材质数据和渲染行为保持不变；Release 构建已通过。

### 16. 分阶段重写记录：Vulkan 封装与窗口输入（第四步）

将 `vk/write_bindless_set.h/.cpp` 改名为 `vk/descriptor_bindings.h/.cpp`，函数改为 `update_bindless_descriptors`，并更新 CMake、总入口头文件和所有 Viewer 调用点。`Window` API 命名更新为 `create_window`、`create_vulkan_surface`、`poll_window_events`、`is_key_pressed_this_frame`、`is_key_released_this_frame`、`disable_cursor`、`enable_cursor`，所有调用同步更新。补充 Descriptor 和窗口创建接口注释。Descriptor 槽位、窗口输入状态和 Vulkan 同步行为未改；Release 构建成功。
