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

Download the 7-iOS-code.ipa release and run the local packager from this checkout with Python 3.11 or newer. Allow about 9 GB in addition to your local game and Net Disc files. Keep the original data on disk. Supply the directory containing EBOOT.elf, PS3_GAME and dev_flash.

    python package.py 7-iOS-code.ipa "/path/to/data" Seven.ipa --disc "/path/to/Net Disc 2"

Use the same Net Disc 2 directory that sits beside the Windows launcher. It must contain the 40 looped WAV files and tracks.json. The packager can omit this directory when the optional --disc argument is absent. Build 10 compiles the Windows metadata into the guest catalog. Run `python windows/test_music.py "/path/to/preview" "/path/to/Work"` with the local Windows development files to check the catalog, playback loops and shuffle behavior.

The output includes the local assets and requires signing for your device. Use a paired game controller. Progress stays in the app's Documents directory. Build 12 keeps the same save paths and bundle ID as Build 11. It disables Open in Place and document browsing to keep that directory out of the iPhone Files app. File sharing stays enabled for trusted computer access, including Apple Devices or Finder. Preserve those settings when signing. [Apple documents these controls](https://developer.apple.com/documentation/fileprovider). Deployment target is iOS 16 or later. This is an experimental port. Device boot, gameplay, audio and frame rate still require hardware validation.

To rebuild the code package run bash ios/build.sh on a Mac with Xcode, CMake and Python. The workflow compiles generated PPU and SPU sources, the ps3recomp SDK, SDL and FFmpeg. The generated workloads are included in ios/workloads.tar.gz. FFmpeg is built from the pinned upstream revision in ios/build.sh with the configuration in ios/media.sh. Rebuild with your modified checkout to relink the decoder libraries.

### iPhone startup and controls

The Home Screen name is Ridge Racer 7. Use the same signing identity and bundle ID when updating to preserve the app container. The screen stays black until the game presents an image. Three startup logos and the rating sequence call their original completion scripts early. The save prompts and title input remain unchanged.

DualSense Options sends Start. Create/Share or a touchpad click sends Select. The four face buttons, D-pad, shoulders, triggers, stick axes and stick clicks follow the corresponding PlayStation controls.

### Windows behavior on iPhone

The measured Windows version is the reference for game behavior. Keep game rules, menu text, controller actions and settings portable. Platform code supplies display dimensions, rendering, input devices, audio and storage. The earlier Windows release remains available. The local Build 10 preview combines the split-rows1228 renderer with the paint, nitrous, audio, music and startup changes. Its performance still needs a fresh measurement.

Build 10 uses the split-rows1228 Windows benchmark as its behavior reference. The pinned test binary begins with 10cc8aac. The source comparison tool checks that benchmark's link inputs. The iOS package recompiles guest code for ARM64 and uses Metal. The Windows benchmark numbers do not describe phone performance.

Options > Save uses the same menu transition and guest save command as the measured build. Delete Data schedules a progress reset at the next launch. Replay and ghost deletion operate on the selected recording only. Build 10 also includes the Windows SPU receive-event service, bounded audio queuing, a wakeup for new GPU commands and a guarded race-load slot lookup. Check the phone log for a resumed queue, non-silent samples, actual scaled target dimensions and any invalid event slots.

The port uses the Windows Graphics fields, font and layout in `shared/`. Open Options > Graphics. Resolution Scale defaults to 100% and changes in 1% steps between 25% and 200%. Apply commits changes. Reset Defaults stages the original settings until Apply. Back discards unapplied changes. On a fixed display, Window Mode reads Borderless and Output Size reports the screen pixels. The scaler applies to the full-size world color target at 0x10000. The menu display and HUD use the physical output resolution. Shadow and reflection targets retain their own dimensions.

The offline main menu, controller presets and direct Arcade and Time Attack navigation use the Windows guest script changes. Run `python windows/check_shared.py <path-to-Work/analysis>` with the measured build sources to check the extracted code. The build also tests simulated guest input and rendering math. These checks do not test the physical display, Metal shader output or the full menu flow. Build 11 adds the name keyboard under Options > Player Profile > Edit Player Name, text for the Net Disc 2 and AV Player help strips, screen-edge HUD placement and revised audio buffering. The case of the announcer filename now matches the disc. Machine Select, audio quality, race frame times and the replay and ghost workflows need device testing.

### Read diagnostics over USB

Connect one unlocked iPhone and trust the PC in Apple Devices. Launch the app. Run these from the checkout with uv installed.

    uv run diagnose.py
    uv run diagnose.py --previous
    uv run diagnose.py --live 90
    uv run diagnose.py --access

The first two commands read the current or previous launch from Documents over USB file sharing. The third listens for live RR7 messages for 90 seconds. The fourth command checks whether the trusted computer can reach the app's Documents directory and shows the installed settings when iOS returns them. Start the live listener before launching the game. If iOS filters live messages, read the saved log. Use --wait 120 to wait for the connection or --out filename.log to save a new local copy. Do not post logs without reviewing them.

To preserve progress, replays, and ghosts, finish saving, close the app, then run `uv run diagnose.py --backup --out "%USERPROFILE%\Downloads\RR7-saves.zip"` in Command Prompt. In PowerShell use `uv run diagnose.py --backup --out "$HOME\Downloads\RR7-saves.zip"`. Choose a new filename for each backup. The command reads only the game's save slots and verifies the archive locally. It leaves the phone and earlier backups untouched. Graphics preferences and the name override are in iOS preferences outside the exported directory. The archive is separate from the Windows testing profile. Keep the current installation and its `gamedata` and `dev_hdd0` folders intact.

A nonzero Metal result means graphics initialization failed. If ticks increase with no flips, the game has not requested its first frame. If flips increase with no drawables, inspect Metal presentation. A scheduled drawable alone cannot prove that the correct image appeared. Logs are bounded and rotated on launch. Compare output and resolutionScale against source dimensions. Consecutive frame samples cover both display buffers. displayDraws counts work bound to the selected target, visibleDraws counts draws passing the visibility test, and peak and lit measure seven sampled scanlines before presentation. A nonzero sample still needs a visual check on the device.

Build 13 keeps up to seven small game-only previews in the app's Documents directory. Retrieve them before restarting the app. They cover the machine preview, a consecutive pair after the initial fade, full-screen video, AV Player, pause and resume. A missing file can mean that the scene was too brief or did not match the expected draw sequence. Each command needs a new output file.

    uv run diagnose.py --frame machine --out machine.png
    uv run diagnose.py --frame race-a --out race-a.png
    uv run diagnose.py --frame race-b --out race-b.png
    uv run diagnose.py --frame movie --out movie.png
    uv run diagnose.py --frame av --out av.png
    uv run diagnose.py --frame pause --out pause.png
    uv run diagnose.py --frame resume --out resume.png

Check the entire car silhouette and both side margins. Compare the two race frames for a leftover menu, an abrupt brightness change and HUD position. The previews sample the final color buffer after the brightness check. They cannot capture screen behavior outside the renderer. The GPU log reports sampled command times and counts of withheld frames. Check the audio counters for gaps, stalls and output peaks. A device listening test is still needed.

Run `python report.py Startup.log` on a saved log to compare frame times, sampled GPU time, brightness swings, withheld frames, announcer file failures and the audio counters. The scheduled rate uses complete 300-frame intervals between log timestamps. For build 13 and later, the separate screen table uses Metal presentation timestamps and groups intervals by detected scene. Each window covers up to 120 intervals. Scene changes end the previous window and start a new measurement. Windows shorter than 12 intervals are omitted unless they include a dropped or out-of-order presentation. Percentiles use 1 ms bins capped at 250 ms, and the worst time is uncapped. The screen rate includes held pictures. Check the black and white hold counters and the sampled world visibility alongside the rate. Verify smooth motion and sound on the device.

### Build 17 AV Player test

Use the same phone, camera and graphics settings as the last test. Follow Laketop Parkway, Midtown Parkway, Mist Falls, Old Central and Seaside Route 765 in one session. Watch the trees by the excavator and both road edges at Mist Falls. Listen to a sustained engine sound during acceleration and check track changes, especially the transition into Old Central.

The renderer separates 2D transfers from 3D state. Inline copies used to overwrite the opacity test for foliage. The renderer also matches the Windows threshold for fully opaque leaves and smooths the two scenery materials and their reflections. The test uses the existing draw order, resolution setting and frame clock.

Each SPU context owns its DMA queue and tag state. Short jobs can reuse an idle worker and its cleared allocation. Disc audio reads from a 64 KiB window. Guest streams retain submitted data in pages for loop playback. This avoids allocating a complete song during a course change.

The USB report separates the guest interval, command buffer wait, Metal encoding, drawable acquisition, queue time and GPU execution. Complete thread samples split the guest interval into CPU time on the submitting thread and time off that CPU, including waits and preemption. These stages can overlap. Use displayed frame intervals for FPS. The report counts missed audio notifications, missing blocks and effects jobs over their 5.33 ms budget. It also records the device's thermal state.

Play each built-in course for about 65 seconds after the picture and AV controls appear. Keep the camera, graphics settings and controller input consistent across runs. The first 60 seconds of displayed frames form one sample. Once playback starts, hiding the controls keeps the timer running. Exiting early produces a separate partial sample. A new visit gets its own number even if you select the same course again.

Read the log over USB before relaunching the app and run `python report.py Startup.log`. Each course report includes FPS, median, 95th and 99th percentile intervals, worst frame, and counts above 20 and 40 ms. GPU samples count submitted and visible body transforms, which can include multiple parts per car. The built-in Laketop Parkway recording contains two cars including the player. Midtown Parkway, Mist Falls, Old Central and Seaside Route 765 each contain eight.

Each course keeps two extra game previews from around 4 and 25 seconds. Use `laketop`, `midtown`, `mist-falls`, `old-central` or `seaside` with `-early` or `-late`. For example, run the following commands before relaunching.

    uv run diagnose.py --frame mist-falls-early --out mist-early.png
    uv run diagnose.py --frame mist-falls-late --out mist-late.png

Check the paint and reflections, cars moving through the edges of the picture, and the controls scrolling and fading as one line. Listen for gaps in the engine and effect sounds separately from music. Use the device for these checks since a single preview cannot capture motion or audio.
