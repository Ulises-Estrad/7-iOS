# 7-iOS

Recovery repository for the Windows x64 port and the iOS porting work. [Releases](../../releases) contains packaged builds. Back up your own game data and saves separately.

## Windows

Extract the Windows ZIP into a writable folder. Place your existing BLUS30001 01.02 data beside RR7Performance.exe as follows.

    data/EBOOT.elf
    data/PS3_GAME/USRDIR/...
    data/dev_flash/data/font/...

Alternatively edit the four data paths in rr7-launcher.ini to point at your existing installation. Run `RR7Performance.exe --dry-run` in PowerShell with a leading `.\` to validate the files. Open RR7Performance.exe to play. Saves live in userdata. Close the game before copying your own userdata into a new build. Keep your backup outside the installation.

## Performance

The Windows release uses the existing texture-restart1216 executable. The recorded 22-course AV Player sweep averaged 59.81 FPS with 80 gaps longer than two frames. A repeat on the same binary averaged 59.48 FPS with 367 such gaps. See [per-course results](performance.csv). These were chase-camera runs with the racing HUD. The package leaves normal AV camera controls available. Results depend on cache state and hardware. A locked 60 FPS across all courses remains open.

Retail files, firmware, custom music, personal saves and driver caches are local inputs. The Windows package preserves the compiled runtime. The iOS work requires a separate ARM64 build.

## iOS device runtime

The unsigned IPA is a development test for iOS 16+ arm64. It initializes the SDK Metal backend on a UIKit layer and checks local file sizes on activation. It requires local signing. Place your files under Documents/data in the same tree as Windows using Files. The build reports missing inputs and the GPU name. No race can start with this runtime alone.

The missing component is the statically linked game module. The Windows executable uses x64 machine code, Direct3D 12, Win32 audio and DLLs. To reach playable iOS, provide an ARM64 implementation of seven_start, link the locally generated workloads, adapt the media and input paths, and validate guest memory allocation and Metal shader rendering on hardware. The current workflow cannot produce the game module from the Windows ZIP.

Run `bash ios/build.sh` from a clean checkout with Xcode and CMake on macOS, or run the iOS runtime workflow. It uses pinned ps3recomp and SDL2 sources. It validates the Mach-O device platform, Metal entry point and ZIP before publishing. The iPhone runtime has no measured course performance.
