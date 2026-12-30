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

## iPhone

Download the 7-iOS-code.ipa release and run the local packager from this checkout with Python 3.11 or newer. The final IPA needs about 7 GB of free disk space in addition to your data. Keep the original data on disk. Supply the directory containing EBOOT.elf, PS3_GAME and dev_flash.

    python package.py 7-iOS-code.ipa "/path/to/data" Seven.ipa

The output includes the local assets and requires signing for your device. Use a paired game controller. Progress is stored in the app Documents directory. Deployment target is iOS 16 or later. This is an experimental port. Device boot, gameplay, audio and frame rate still require hardware validation.

To rebuild the code package run bash ios/build.sh on a Mac with Xcode, CMake and Python. The workflow compiles generated PPU and SPU sources, the ps3recomp SDK, SDL and FFmpeg. The generated workloads are included in ios/workloads.tar.gz. FFmpeg is built from the pinned upstream revision in ios/build.sh with the configuration in ios/media.sh. Rebuild with your modified checkout to relink the decoder libraries.
