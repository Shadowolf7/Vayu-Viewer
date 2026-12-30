---
layout: default
---

<p align="center">
  <img alt="Vayu Logo" src="assets/vayu_logo.png" width="200">
</p>

Vayu is a third-party client for [Second Life](https://secondlife.com), forked from [Alchemy Viewer](https://www.alchemyviewer.org), which is itself forked from the official [Linden Lab viewer](https://github.com/secondlife/viewer). See [FEATURES.md](https://github.com/Shadowolf7/Vayu-Viewer/blob/develop/FEATURES.md) for what's already shipped.

Please pardon the ugliness of this page, if this project takes off I may bother with a proper website.

My upstream, Alchemy, is moving at an incredible pace of development, so many potential features are on hold pending those changes. Vayu should be regarded as being in a state of perpetual Beta.

Vayu is primarily focused on QOL features for drivers and other vehicle enthusiasts. I've merged the best sim-crossing protection features from Firestorm and CoolVL courtesy of the amazing work by Animats and Henri Beauchamp respectively, and added my own improvements—including mouselook camera stabilization with horizon roll lock, bumpy-pitch smoothing, and optional Look-to-Apex steering.

Perhaps my most notable unique feature is Block Compression. Textures are decoded from JPEG 2000 and cached in their respective BC format according to type. This enables radical savings on VRAM use, and as long as textures stay in cache they don't need to be decoded from JPEG 2000 again. Instead, BC textures are immediately consumable by the GPU, cutting down on decoding work and letting cached textures load nearly instantaneously. By default this feature is on, encoding full-detail textures at high quality and lower detail levels quickly so streaming stays responsive. Because macOS OpenGL 4.1 doesn't support BC7, macOS falls back to BC3 for those textures (slightly lower quality, though still big VRAM savings). Compressed textures now live in the single unified texture cache—there is no longer a second cache to manage—so giving your normal texture cache plenty of room keeps more BC textures cached on disk.

## Download

- **Windows** — [Vayu Beta 26.5.1.69125 Setup](https://github.com/Shadowolf7/Vayu-Viewer/releases/download/Vayu_Beta_2/Vayu_Beta_26_5_1_69125_x86_64_Setup.exe): `_Setup.exe` to install.
- **Windows Portable** — [Vayu Beta 26.5.1.69125 Portable](https://github.com/Shadowolf7/Vayu-Viewer/releases/download/Vayu_Beta_2/Vayu_Beta_26_5_1_69125_x86_64_Portable.zip): `_Portable.zip` to run without installing.
- **macOS (Apple Silicon)** — [Vayu Beta 26.5.1.69125 arm64](https://github.com/Shadowolf7/Vayu-Viewer/releases/download/Vayu_Beta_2/Vayu_Beta_26_5_1_69125_arm64.dmg): `_arm64.dmg` for M-series Macs.
- **macOS (Intel)** — [Vayu Beta 26.5.1.69125 Intel](https://github.com/Shadowolf7/Vayu-Viewer/releases/download/Vayu_Beta_2/Vayu_Beta_26_5_1_69125_x86_64.dmg): `_x86_64.dmg` for Intel Macs.
- **Linux (x86_64)** — [AppImage](https://github.com/Shadowolf7/Vayu-Viewer/releases/download/Vayu_Beta_2/Vayu_Beta_26_5_1_69125_x86_64.AppImage) | [.tar.xz](https://github.com/Shadowolf7/Vayu-Viewer/releases/download/Vayu_Beta_2/Vayu_Beta_26_5_1_69125_x86_64.tar.xz)
- **Linux (ARM64)** — [AppImage](https://github.com/Shadowolf7/Vayu-Viewer/releases/download/Vayu_Beta_2/Vayu_Beta_26_5_1_69125_arm64.AppImage) | [.tar.xz](https://github.com/Shadowolf7/Vayu-Viewer/releases/download/Vayu_Beta_2/Vayu_Beta_26_5_1_69125_arm64.tar.xz)

See the [releases page](https://github.com/Shadowolf7/Vayu-Viewer/releases) for all versions.

## Building from source

Vayu uses CMake with vcpkg for dependency management. Platform setup, presets, build options, tests, packaging, and troubleshooting all live in [doc/BUILD.md](https://github.com/Shadowolf7/Vayu-Viewer/blob/develop/doc/BUILD.md).

```
git clone --recurse-submodules https://github.com/Shadowolf7/Vayu-Viewer.git vayu-viewer
cd vayu-viewer
python3 -m venv .venv && source .venv/bin/activate   # Windows: .\.venv\Scripts\Activate.ps1
pip install -r requirements.txt
dotnet tool restore                                  # packaging only
cmake -S indra --preset <preset>                     # see BUILD.md for presets
cmake --build build-<OS>-<preset> --config Release
```

## Contribute

File bug reports, suggest enhancements, or open a pull request — see [CONTRIBUTING](https://github.com/Shadowolf7/Vayu-Viewer/blob/develop/CONTRIBUTING.md) for guidelines.

## Acknowledgements

Vayu stands on the work of:

- [Alchemy Viewer](https://www.alchemyviewer.org), the project this is forked from
- [Linden Lab](https://www.lindenlab.com/) and the [Second Life Viewer](https://github.com/secondlife/viewer) contributors

[View on GitHub](https://github.com/Shadowolf7/Vayu-Viewer)
