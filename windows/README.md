# Windows development backup

Use the release ZIP for recovery of the measured Windows executable. This directory preserves the current host-side development changes. It may include experiments made after the measured binary.

1. Clone https://github.com/sp00nznet/ps3recomp and check out a679051ef304555291de2eb3ec8a3dbf64a761a8 in a separate SDK directory.
2. From the SDK root run `git apply --check /path/to/windows/runtime.patch` and then `git apply /path/to/windows/runtime.patch`. Overlay the contents of additions/ on that directory.
3. host/ holds the title-specific C++ adapters and CMake project. launcher/ holds the Windows preflight and asset size manifest. Use a separate working copy for compilation. Supply your own generated PPU and SPU sources, native_dsp_fma workloads, FFmpeg headers, and local game inputs. The host snapshot alone cannot rebuild the executable.
4. To restore the packaged Windows build, download the asset from the windows-v0.1.0 release. Verify its SHA-256 against the repository's SHA256SUMS before extraction. The checksum identifies the ZIP. Existing user settings, local data and progress require separate backups.

The SDK license applies to upstream code. See the bundled notices for runtime dependencies.
