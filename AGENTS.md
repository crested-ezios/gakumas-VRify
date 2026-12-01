# GakuVRify 仓库指南

本仓库（`main` 分支，位于 `git-work/GakuVRify` 的单分支布局）用于构建基于 GakuLoader 托管的 `GakuVRify.dll` 插件（默认）以及旧版独立代理 `version.dll`（`-Mode Standalone`）。

## 上游与源码归属边界

- **固定上游版本**：`upstream.lock.json` 锁定了 `gkms-localify-dmm`（`sourceLayout: "checkout"`），由 `scripts/fetch-upstream.ps1` 拉取到已被 Git 忽略的 `.upstream/localify/`。
- **暂存构建源码树**：`scripts/source-pipeline.py`（通过 `scripts/prepare-source.ps1` 调用）会将锁定的提交解包到已被 Git 忽略的 `build/source/`，应用来自 `patches/manifest.json` 且经过精确 SHA-256 校验的补丁，覆盖本仓库自研目录树（`src/host`、`src/hooks`、`src/vr`、`deps/openxr`），并写入 `build/source-receipt.json`。
- **禁止编辑生成树或上游树**：切勿将 `.upstream/localify/` 或 `build/source/` 作为维护源码直接编辑，切勿在 `upstream.lock.json` 中添加整文件 `substitutions`，也切勿绕过补丁的 preimage/postimage 校验或源码归属检查。
- **SDK 来源溯源（`sdk/gakuloader/PROVENANCE.md`）**：按 `sdk/gakuloader/LICENSE`（MIT 协议）从 `GakuLoader-API/include/` 引入 7 个未修改的规范 LF 头文件（`GakuApiVersion.h`、`GakuPlugin.h`、`GakuPaths.h`、`GakuCamera.h`、`GakuCameraAuthority.h`、`GakuSharedHooks.h`、`GakuRenderCoordination.h`）。本仓库不得包含私有的 Loader、Localify provider 或 Motion 实现。

## GakuLoader v1 契约

- **渲染与相机协调**：Hosted 版 `GakuVRify.dll` 集成了 `gakuloader.render-frame` v1、`gakuloader.render-coordination` v1 与 `gakuloader.camera` v1，并在缺失 `render-coordination` 时保留 `gakulocalify.camera-render` v1 作为回退路径。
- **相机控制权（`gakuloader.camera-authority` v1）**：注册 provider ID `gaku.vrify`；在通过 X 键模式循环切入 VR 自由相机模式时请求交接 / 获取基础相机控制权租约（lease），并在切回 Off 或被外部抢占时释放。
- **共享 Hook（`gakuloader.shared-hooks` v1）**：在可用时使用 `acquireSwapChain` / `releaseSwapChain` 进行单目标交换链（swapchain）Hook 共享，对其余 Hook 则使用 `acquireBatch`。Plugin 模式下不链接任何 MinHook 实现。
- **VRify 对外发布的服务**：发布 `gaku.vrify.camera-begin` v1（用于与 Motion 共存）、`gaku.vrify.service` v1 与 `gaku.vrify.diagnostics` v1。

## 构建与验证命令

依赖 PowerShell 7（`pwsh`）、Git、Python 3.11+ 与 Visual Studio C++ x64 工具链。

- **构建 Hosted 插件（默认）** -> `build/bin/plugin/x64/Release/GakuVRify.dll`：
  ```powershell
  ./build.ps1 -Mode Plugin -Configuration Release
  ```
  （支持 `-Offline`、`-LoaderSdkDirectory`、`-CompilerProcesses`、`-CompilerVersion`、`-DependencyCompilerVersion`。）
- **构建独立代理（Standalone）** -> `build/bin/x64/Release/version.dll`：
  ```powershell
  ./build.ps1 -Mode Standalone -Configuration Release
  ```
- **源码归属与上游边界检查**：
  ```powershell
  python scripts/check-source-ownership.py
  pwsh -File tests/test-source-layout.ps1
  ```
  `tests/test-source-layout.ps1` 会运行 `scripts/test-upstream-boundary.ps1` 与 `python scripts/source-pipeline.py verify`。
- **生产环境 Hosted DLL 与 Hook 外观（facade）测试**（需先构建 `GakuVRify.dll` 与 `vr-config-migration.exe`）：
  ```powershell
  pwsh -File tests/test-hosted-plugin.ps1
  ```
  运行 `HostedHooks` 单元测试以及 18 个隔离的生产 DLL 生命周期/契约场景。

## 文档与交接规范

- 临时交接说明、会话产物以及已被取代的阶段性日志，请存放在本地 `DevAgents/handoffs/`（通过 `/DevAgents/` 在 Git 中忽略）。
- 长期持久化文档请保留在 `README*.md`、`BUILDING.md`、`UPSTREAM.md`、`THIRD_PARTY_NOTICES.md`、`sdk/gakuloader/PROVENANCE.md` 与 `docs/*.md` 中，并确保所有相对 Markdown 链接有效。

## 部署与 Git 规则

- **禁止自动部署**：构建与测试脚本绝不能自动将二进制文件安装到游戏目录中（`install-plugin.ps1` 与 `install-to-game.ps1` 仅供手动执行）。
- **禁止自动推送**：当被要求提交时，请在 `main` 分支上整洁提交；除非收到明确指令，否则**不要**执行 `git push`。
