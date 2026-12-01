# GakuVRify Repository Guide

This repository (`main` branch, single-branch layout in `git-work/GakuVRify`) builds the GakuLoader-hosted `GakuVRify.dll` plugin (default) and the legacy `version.dll` standalone proxy (`-Mode Standalone`).

## Upstream & Source Ownership Boundaries

- **Pinned upstream**: `upstream.lock.json` pins `gkms-localify-dmm` (`sourceLayout: "checkout"`), fetched into gitignored `.upstream/localify/` by `scripts/fetch-upstream.ps1`.
- **Staged build tree**: `scripts/source-pipeline.py` (invoked via `scripts/prepare-source.ps1`) unpacks the locked commit into gitignored `build/source/`, applies exact SHA-256 verified patches from `patches/manifest.json`, overlays owned trees (`src/host`, `src/hooks`, `src/vr`, `deps/openxr`), and writes `build/source-receipt.json`.
- **Do not edit generated/upstream trees**: Never edit `.upstream/localify/` or `build/source/` as maintained sources, never add whole-file `substitutions` in `upstream.lock.json`, and never bypass patch preimage/postimage or ownership checks.
- **SDK provenance (`sdk/gakuloader/PROVENANCE.md`)**: Vendors 7 unmodified canonical LF headers from `GakuLoader-API/include/` (`GakuApiVersion.h`, `GakuPlugin.h`, `GakuPaths.h`, `GakuCamera.h`, `GakuCameraAuthority.h`, `GakuSharedHooks.h`, `GakuRenderCoordination.h`) under `sdk/gakuloader/LICENSE` (MIT). No private Loader, Localify provider, or Motion implementation belongs in this repository.

## GakuLoader v1 Contracts

- **Render & camera coordination**: Hosted `GakuVRify.dll` integrates `gakuloader.render-frame` v1, `gakuloader.render-coordination` v1, and `gakuloader.camera` v1, retaining `gakulocalify.camera-render` v1 as fallback when `render-coordination` is absent.
- **Camera authority (`gakuloader.camera-authority` v1)**: Registers provider ID `gaku.vrify`; requests handoff / acquires base camera authority lease when cycling into VR free-camera mode via the X-button mode cycle, and releases on return to Off or external preemption.
- **Shared hooks (`gakuloader.shared-hooks` v1)**: Uses `acquireSwapChain` / `releaseSwapChain` for single-target swapchain hook sharing when available, and `acquireBatch` for remaining hooks. No MinHook implementation is linked in Plugin mode.
- **VRify-published services**: Publishes `gaku.vrify.camera-begin` v1 (for Motion coexistence), `gaku.vrify.service` v1, and `gaku.vrify.diagnostics` v1.

## Build & Verification Commands

Requires PowerShell 7 (`pwsh`), Git, Python 3.11+, and Visual Studio C++ x64 toolchain.

- **Build hosted plugin (default)** -> `build/bin/plugin/x64/Release/GakuVRify.dll`:
  ```powershell
  ./build.ps1 -Mode Plugin -Configuration Release
  ```
  (Supports `-Offline`, `-LoaderSdkDirectory`, `-CompilerProcesses`, `-CompilerVersion`, `-DependencyCompilerVersion`.)
- **Build standalone proxy** -> `build/bin/x64/Release/version.dll`:
  ```powershell
  ./build.ps1 -Mode Standalone -Configuration Release
  ```
- **Source ownership & upstream boundary checks**:
  ```powershell
  python scripts/check-source-ownership.py
  pwsh -File tests/test-source-layout.ps1
  ```
  `tests/test-source-layout.ps1` runs `scripts/test-upstream-boundary.ps1` and `python scripts/source-pipeline.py verify`.
- **Production hosted DLL & hook-facade tests** (requires `GakuVRify.dll` and `vr-config-migration.exe` built first):
  ```powershell
  pwsh -File tests/test-hosted-plugin.ps1
  ```
  Runs `HostedHooks` unit checks and 18 isolated production DLL lifecycle/contract scenarios.

## Documentation & Handoff Conventions

- Store ephemeral handoff notes, session artifacts, and superseded point-in-time logs in local `DevAgents/handoffs/` (gitignored via `/DevAgents/`).
- Keep persistent documentation in `README*.md`, `BUILDING.md`, `UPSTREAM.md`, `THIRD_PARTY_NOTICES.md`, `sdk/gakuloader/PROVENANCE.md`, and `docs/*.md`, and keep all relative Markdown links valid.

## Deployment & Git Rules

- **No auto-deploy**: Build and test scripts must never install binaries into game directories (`install-plugin.ps1` and `install-to-game.ps1` are manual only).
- **No auto-push**: Commit cleanly on `main` when requested, and do **not** run `git push` unless explicitly instructed.
