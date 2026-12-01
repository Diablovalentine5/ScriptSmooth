# ScriptSmooth

A `preload-native` mod for Minecraft Bedrock (Windows, via **LeviLauncher**) that reduces frame
stutter and hitching caused by add-on scripts, and tells you which moments hitched so you can find
the add-on responsible.

It does not hook Minecraft's code, so it doesn't depend on a particular game version and a game
update won't break it.

## Why add-ons cause hitches

In single-player and LAN worlds, the client runs a built-in server on its own thread. Every
behavior pack's scripts (`@minecraft/server`) run on that thread, one after another, inside the
game tick. When several add-ons subscribe to the same events, run `system.runInterval` loops, or
do heavy work at once, one tick can take 100–500 ms instead of 50 ms. You see that as a hitch.

Windows makes it worse when it:

* moves that thread onto a slow **E-core** (Intel 12th gen and newer),
* puts the game into **Efficiency mode / EcoQoS** (very common on laptops),
* lets background worker threads take the CPU the script thread needs, or
* wakes sleeping threads late because of the default 15.6 ms timer.

## What ScriptSmooth does

| Feature | Effect |
|---|---|
| **Hot-thread governor** | Every 50 ms it measures the CPU use of every game thread and finds the busiest few: the main, render, and world/script threads. It raises them to *above normal* priority, so background threads can't take their CPU. |
| **Performance-core preference** | On hybrid CPUs, it keeps those hot threads on P-cores so script-heavy ticks don't land on an E-core and run about 2× slower. |
| **High QoS** | Opts the hot threads, and the whole process, out of Windows power throttling (EcoQoS). |
| **1 ms timer** | Makes timed waits in the game's frame and tick pacing wake up on time. |
| **Hitch detector** | Logs every stretch where a hot thread worked non-stop for longer than the threshold (100 ms by default), with which thread it was. It also writes a summary every minute. |

It never uses *realtime* or *time-critical* priorities, and it only undoes changes it made itself.

## What it can't do

No outside mod can make a slow script run faster. If one add-on does 400 ms of work in a single
tick, that tick still takes 400 ms. ScriptSmooth gives the thread running the scripts the best
conditions possible and helps you find the add-on that's doing it. Use the log to find it (below),
then replace that add-on, lower its settings, or report it to its author.

## Install

1. Build it, or download the zip from the GitHub Actions run (see **Building**).
2. In LeviLauncher, open your instance → **Mods** → **Import**. Choose **All files (\*.\*)** in
   the file picker and select `ScriptSmooth.zip`.
3. Launch the game. A `ScriptSmooth.log` file appears in the mod's folder
   (`<instance>\mods\ScriptSmooth\`). If that folder can't be written to, the log goes to `%TEMP%`.

The zip contains `manifest.json` with `"type": "preload-native"`, so LeviLauncher's native loader
(or a LeviLamina PreLoader, if one is installed) loads it.

## Finding the add-on that causes hitches

1. Play normally for a few minutes, then close the game.
2. Open `ScriptSmooth.log`. Look for lines like:
   ```
   [hitch] ~312 ms of non-stop work on 'Server' (tid 18244) (its normal load is 22%)
   [report] last 60s: 7 hitch(es), longest ~312 ms on 'Server' (tid 18244). ...
   ```
   The thread names come from the game, so the exact names depend on your version. The thread
   list written about 45 seconds after start shows them all.
3. If the hitches are on the world/server thread, scripts or other world simulation are the
   cause. Turn off half of your behavior packs, play the same way, and compare the hitch counts.
   Keep halving until you find the add-on.
4. Hitches on the render thread point to resource packs or shaders, not scripts.

## Configuration

Edit `config.ini` in the mod folder. Every option is explained in the file. These are the useful
ones:

* `hotThreadCount`: 3 by default. Lower it to 2 on 4-core CPUs.
* `preferPerformanceCores`: turn it off if you'd rather let Windows' Thread Director decide.
* `boostNames` / `lowerNames`: after checking the thread list in the log, you can pin a thread as
  hot, or push noisy background threads to *below normal*, by part of its name.
* `hitchThresholdMs`: lower it, for example to 60, to catch smaller stutters.
* `logLevel = debug`: also writes a "no hitches" line every interval.

## Building

**GitHub, no local tools needed:** push this folder to a GitHub repository. The included workflow
(`.github/workflows/build.yml`) builds it on Windows and uploads `ScriptSmooth.zip` as an artifact
on the Actions tab.

**Locally:** install Visual Studio 2022 with *Desktop development with C++* (it includes CMake),
then run `build.bat`. The output is `ScriptSmooth.zip`, and the unzipped mod folder is in
`build\package\ScriptSmooth\`.

## Uninstall

Remove or disable it in LeviLauncher. It changes nothing on disk except its own log. All priority
and power settings apply only to the running game process and reset when the game closes.
