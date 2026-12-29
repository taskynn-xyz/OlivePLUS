# OlivePLUS
<p align="center">
  <img src="banner.png" alt="OlivePLUS" width="1280">
</p>

<p align="center">

  
  OlivePLUS is a community fork of [Olive 0.1.2](https://github.com/olive-editor/olive), the open-source non-linear video editor.
Current version: **OlivePLUS 1.2.3 | Alpha** (December 2026).

## What's different from Olive 0.1.2

- GPU acceleration level (Light / Balanced / Aggressive) that also caps preview resolution, a preview thread count, and a GPU picker for multi-adapter machines
- Hardware H.264/H.265 encoding on export for NVIDIA (NVENC), AMD (AMF) and Intel (QuickSync)
- OpenFX (OFX) plug-in support: video OFX effects and generators load from the standard OFX folders or `OFX_PLUGIN_PATH`, with their parameters in the effect controls
- 3D parenting for adjacent tracks, including 3D nulls that pivot their children around the null's own centre
- Layer parenting system
- Camera effect works as a 3D object and can be parented / driven by a 3D null
- Lots of effects
- Refreshed UI

See `Olive/changelog/changelog.html` for the full list.

Note: This fork is vibecoded, don't expect anything to work perfectly lol. (Currently working on improving existing/fixing non functioning features).
It is quite usable.

## Building

Standard CMake build (Qt 5, FFmpeg 4.4):

```bash
mkdir build && cd build
cmake ../Olive
cmake --build . -j
```

Prebuilt Windows, Linux and macOS packages are produced by the GitHub Actions workflow in `.github/workflows/build.yml`. Pushing a version tag such as `v1.2.3` publishes the Windows installer and zip, the Linux tar.gz and the macOS zip with all Qt/FFmpeg dependencies and a `SHA256SUMS.txt` file. Help > Check for Updates uses these packages to update the application on all three platforms.

## Licence

Olive is licensed under the GNU GPL v3 — see `Olive/LICENSE`.
