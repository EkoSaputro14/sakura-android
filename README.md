# Eternal Palace Sakura for Android (Native Port)

An Android app that runs **your own legally dumped copy** of **Eternal Palace Sakura** (Nintendo Switch, Title ID `0100BC402704C000`, update `1.0.1`, build ID `DA9E18B82606D9B7`, Unity `6000.0.75f1` IL2CPP + NVN) natively on `arm64-v8a` Android phones and tablets.

Switch OS services (HLE), audio (`AAudio`), input (touch + physical controllers), and the NVN graphics API (backed by Vulkan) are implemented natively, while the game's own AArch64 machine code runs directly on the device CPU via Native Code Execution (NCE).

**No PC needed:** install the APK, pick your base game (`.xci` or `.nsp`), update `1.0.1` (`.nsp`), and `prod.keys` inside the launcher, let the one-time setup prepare the game data and translate its shaders for your GPU, and press **Play**.

> [!IMPORTANT]
> **No game files are included in this repository or its releases.** Neither the source tree nor prebuilt APKs contain any game code, assets, shaders, keys, or firmware. You must provide your own legally dumped copy of Eternal Palace Sakura (base game + update `1.0.1`) and your own console keys (`prod.keys`). Console dumping guides are **not** provided here; do not ask for game dumps or keys.

This is an unofficial fan/technical compatibility project and is not affiliated with or endorsed by the game's developers/publishers or Nintendo.

## Features & Options

- **On-device setup (`:import` process)**: Extracts `exefs/` + `extract/romfs/` from your `.xci`/`.nsp` + update `1.0.1` and translates shaders to SPIR-V into `Internal storage/Eternal Palace Sakura/` using [Ryujinx / Ryubing](https://github.com/Ryubing/Ryujinx)'s shader translator (`libspirvharness.so`).
- **Graphics & Performance controls**:
  - Resolution (`360p` to `1080p`), Aspect / Stretch toggle, Graphics preset (`Low` / `Medium` / `High` mip LOD bias), `30` / `60` fps target, Shadows, Bloom toggle, and FPS counter (`NX_SHOW_FPS`).
  - Cached host upload/write-back ring enabled by default (`NX_RING_CACHED=1`) alongside an Adreno `6xx` Turnip fragment quad-shuffle SPIR-V pass (`patch_fs_quad_shuffle`) to prevent GPU hangs in combat skills (`ZR` / `R2`).
  - Custom Vulkan driver loading via [libadrenotools](https://github.com/bylaws/libadrenotools) (Mesa Turnip supported).
- **Controls, Saves & Mods**:
  - Customizable on-screen touch controls (`ControlsEditor`, including `L3`/`R3` and drag-to-position layout).
  - Physical gamepad layout selector (Nintendo or Xbox / PC button mapping) and analog sensitivity tuning.
  - Save import/export (`Download/Sakura-saves-<date>.zip`) and RomFS/`.cpk` mod management.
  - Debug log export (`logcat` tag `sakura`) to `Download/sakura-log.txt`.

## Install

1. Copy your legally dumped **base game** (`.xci` or `.nsp`), **update 1.0.1** (`.nsp`), and `prod.keys` (plus `title.keys` if required) onto the phone.
2. Download and install the APK from [Releases](../../releases) (or GitHub Actions artifacts) and grant **All files access** (`MANAGE_EXTERNAL_STORAGE`).
3. In the launcher, choose **Base game**, **Update 1.0.1**, and **Keys**.
4. Tap **Prepare the game** and keep the app open while it writes data to `Internal storage/Eternal Palace Sakura` and translates shaders (one-time step).
5. Tap **Play**.

## Requirements

- **Architecture**: `arm64-v8a` (64-bit ARM) Android device.
- **OS & GPU API**: Android 10 (API 29) or newer with Vulkan 1.1+ (`VK_KHR_surface`, Adreno / Turnip recommended).
- **Memory & Storage**: 6–8 GB RAM recommended; sufficient internal storage for the prepared game data and temporary import headroom.

## How It Works

- **Native Execution (`runtime/src/nce/`)**: Maps and links the Switch `main` and `sdk` NSO binaries from `exefs/` directly in process memory with SVC/TLS patching.
- **Horizon HLE & NVN → Vulkan (`runtime/src/`)**: Implements Horizon OS IPC/sync/filesystem/HID/audio services and translates NVN commands + Maxwell/SPIR-V shaders to Vulkan graphics/compute pipelines with runtime SPIR-V patches (`runtime/src/nvn/nvn_spirv_patch.cpp`).
- **Sakura Glue & Importer (`games/sakura/`)**: Game-specific hooks (`games/sakura/game.cpp`), Android Java launcher/save/mod UI (`games/sakura/java/io/github/sakurarecomp/`), and native on-device importer (`games/sakura/import/`).

## Building the APK

### Automated Build (GitHub Actions)

Workflow [.github/workflows/build-sakura.yml](.github/workflows/build-sakura.yml) builds `libspirvharness.so` (.NET 10 NativeAOT), native libraries (`NX_GAME=sakura`, `NX_NCE=ON`, `NX_RELEASE=ON`), and signs `sakura-android-apk` (`sakura.apk`) automatically on pushes to `main`.

### Local Build (Linux / NDK)

Prerequisites: Android SDK + NDK `28.2` (or `26.1`), CMake + Ninja, JDK 17, `.NET 10 SDK`, `zip`/`apksigner`, plus `Vulkan-Headers`, `opus-1.5.2`, and the Ryubing shader translator under `private/third_party/`:

```bash
# 1. Build libspirvharness.so (.NET 10 NativeAOT for linux-bionic-arm64)
dotnet publish tools/maxwell/spirv_harness/SpirvHarness.csproj -c Release -r linux-bionic-arm64 \
  -p:NxBuildDir=spirv_harness_android_sakura -p:PublishAot=true -p:NativeLib=Shared -p:OutputType=Library \
  -p:DisableUnsupportedError=true -p:PublishAotUsingRuntimePack=true \
  -p:CppCompilerAndLinker=aarch64-linux-android29-clang -p:ObjCopyName=llvm-objcopy \
  -p:StripSymbols=true -o private/build/spirv_harness_android_sakura/publish

# 2. Configure & build native libraries
cmake -S . -B build-android -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-29 -DANDROID_STL=c++_static \
  -DNX_GAME=sakura -DNX_NCE=ON -DNX_RELEASE=ON
cmake --build build-android --target sakura sakuraimport hook_impl main_hook file_redirect_hook gsl_alloc_hook
```

See [.github/workflows/build-sakura.yml](.github/workflows/build-sakura.yml) for the complete `aapt2` + `javac` + `d8` + `zipalign` + `apksigner` packaging steps.

## Credits & License

- **Runtime base**: SwitchGamesRecomp / [Super Mario Bros. Wonder Recomp](https://github.com/BelmanteGu/SuperMarioWonderRecomp) (MIT).
- **Shader translation**: Ryujinx shader translator ([Ryubing](https://github.com/Ryubing/Ryujinx), MIT).
- **Custom GPU driver loader**: [libadrenotools](https://github.com/bylaws/libadrenotools).

Licensed under the MIT License — see [LICENSE](LICENSE) and [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
