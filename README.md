# ScriptSmooth

A `preload-native` mod for Minecraft Bedrock (Windows, via **LeviLauncher**) that reduces frame
stutter and hitching caused by add-on scripts and background work, and logs which thread hitched
so you can find the cause.

It does not hook Minecraft's code, so it doesn't depend on a particular game version and a game
update won't break it.

## How Bedrock uses its threads

These are the thread names Bedrock 1.21 (GDK) uses:

| Thread | Does | Effect when it is late |
|---|---|---|
| `MINECRAFT MAIN THREAD` | client logic, UI, building each frame | **frame-time stutter** |
| `MC_SERVER` | the world tick (20 per second) **and every add-on's scripts** | rubber-banding, mobs/blocks freezing, and stutter when the client waits on it |
| `Rendering Pool(0)` | submitting rendering work to the GPU | frame-time stutter |
| `Streaming Pool(n)`, `IO Thread`, `LevelDB` | chunk generation and loading, disk, world database | slow chunk loading only, as long as they don't take CPU from the threads above |

The game's own design keeps main-thread work and script work on one thread each. Add-on scripts
can't be safely spread across several threads from outside the game, and a tick can't be split
up. What a mod *can* do is make sure those threads never wait for a CPU, keep their data in one
cache, and move everything else out of their way.

## What ScriptSmooth does

| Feature | Effect |
|---|---|
| **Critical threads** | Main, server/script and render threads are boosted, opted out of EcoQoS, and kept on the preferred cores. |
| **Same-CCD placement** | On CPUs with two L3 caches (Ryzen 7900/7950/9950 and X3D models), critical threads stay on one CCD, so the main and server threads share cache instead of passing data between dies. On X3D chips it picks the V-Cache CCD. |
| **Reserved cores** | A few physical cores (up to 1/4 of the CPU; 4 on a 16-core) are off-limits to the worker pools. Chunk generation can use every other core, but it can no longer occupy all of them while a script-heavy tick or a frame is waiting. |
| **P-cores only** (hybrid Intel) | Critical threads never land on E-cores. |
| **1 ms timer, no power throttling** | Waits in frame and tick pacing wake up on time. |
| **Hitch and freeze log** | `[hitch]` = a critical thread worked non-stop for 100 ms or more (stutter). `[freeze]` = more than 1 s (loading, saving, changing dimension). A summary every minute shows hitches per thread. |
| **Bottleneck hint** | If the main thread is busy 90% or more of the time, the log says so. That means the FPS is limited by the CPU, and an FPS cap smooths frame times. |

## Reading the log

- **Hitches mostly on `MC_SERVER`:** the world tick, which includes add-on scripts, entities and
  redstone. To find an add-on, turn off half your behavior packs, play the same way for a few
  minutes, and compare the hitch counts in the `[report]` lines. Keep halving until you find it.
- **Hitches mostly on `MINECRAFT MAIN THREAD`:** frame building, often UI-heavy packs,
  render distance, or the main thread waiting on the server. Lower the render or simulation
  distance, and cap FPS if the bottleneck hint appears.
- **`[freeze]` lines:** usually joining a world or flying into new terrain. Expected, but a lower
  simulation distance shortens them.

## Install

1. Build it (see **Building**) or download the zip from your GitHub Actions run.
2. In LeviLauncher, open your instance → **Mods** → **Import**. Choose **All files (\*.\*)** and
   select `ScriptSmooth.zip`. If you're upgrading, remove the old version first or replace its
   files.
3. Launch the game. `ScriptSmooth.log` appears in `<instance>\mods\ScriptSmooth\`, or in `%TEMP%`
   if that folder can't be written to.

## Configuration

Edit `config.ini` in the mod folder. Every option is explained in the file. The main ones:

* `criticalNames` / `workerNames`: which threads are which. The defaults match Bedrock 1.21. If an
  update renames threads, check the thread list in the log (written about 45 s after start).
* `[cores] reservedCores`: raise it for smoother play, lower it for faster chunk loading.
  0 turns reservation off.
* `[cores] sameCacheForCritical`: turn it off if you'd rather let Windows place the threads.
* `coreLayout = false`: turns off all core placement and keeps the rest of the mod.
* `hitchThresholdMs`: lower it, for example to 60, to catch smaller stutters.

## Building

**On GitHub:** push this folder so that `.github/workflows/build.yml` is at the top level of the
repository. The workflow builds `ScriptSmooth.zip` on the **Actions** tab.

**Locally:** install Visual Studio 2022 with *Desktop development with C++*, then run `build.bat`.

## Uninstall

Remove or disable it in LeviLauncher. Every priority, core and power setting applies only to the
running game process and is gone when the game closes.
