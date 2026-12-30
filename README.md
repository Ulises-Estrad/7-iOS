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
