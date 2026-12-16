# Burnout 2: Point of Impact, path traced

An RTX Remix compatibility mod for the
[Burnout 2 static recompilation](https://github.com/timftw21/burnout2-recompilation).
It hands each race to [RTX Remix Plus](https://github.com/RemixProjGroup/dxvk-remix)
through the Remix API, which draws it with path-traced sunlight, sky, shadows,
lamps and reflections.

**RTX Remix Plus 2.2 or newer is required.** NVIDIA's own RTX Remix runtime does
not work, because the mod uses materials, sky and weather that only Remix Plus has.
Neither the runtime nor the game is included here.

This is an experimental, unofficial fan project. It is not affiliated with the
game's owners, NVIDIA, the Remix Plus team or the author of the recompilation.

## What you need

- 64-bit Windows 10 or 11.
- A ray tracing graphics card with a current driver. The mod has been tested only
  on a GeForce RTX 4090.
- **Remix Plus 2.2 or newer**, the download for x64 games. The mod was developed on 2.2.0.
- **Your own copy** of the USA or European Xbox release, as an XISO disc image.
- Room for a build: the game is compiled on your PC from your own disc.

## Installing

1. Download this repository (**Code → Download ZIP**) and extract it to a permanent
   folder. Run **Install.cmd** and select your disc image. Setup downloads the
   build tools that are missing and compiles the game, which can take a while the
   first time. [BUILDING.txt](BUILDING.txt) has the details.
2. Download `Remix_Plus_v2.2.1_for_x64_games.zip`, or the x64 file of a newer version, from the
   [Remix Plus releases](https://github.com/RemixProjGroup/dxvk-remix/releases).
3. Extract everything in it into `build\windows\Release\remix`, so that `d3d9.dll`
   lies next to the `burnout2.conf` file and the `weather` folder already there.
4. Start the game and press **F10**, or turn on **Path tracing** under
   **Esc → Enhancements**. The first start prepares shaders, which can take several
   minutes. The original picture stays on screen until they are ready.

The installer of the original recompilation does not contain this mod.

If path tracing turns itself off, the reason is shown under the same setting.

## What it does

| | |
| --- | --- |
| **Materials** | Energy-conserving OpenPBR shading throughout. The original road textures' specular maps set how shiny each road is. |
| **Car paint** | A clear coat over the paint, with a choice of finishes. Traffic keeps its most detailed model and its reflections at any distance. |
| **Sky and weather** | The Remix Plus NUMOS sky, with a look for each track in its ordinary and bad-weather version. Sun and moon stand where the game lights the track from. |
| **Lamps** | Street lamps, runway lights, tunnel lamps, headlights, brake lights, indicators and beacons are real lights, some with light patterns (gobos). |
| **Scenery** | What is behind the camera stays in the scene, so it still casts shadows and shows up in reflections. |
| **Original effects** | Rain, splashes, snow, start and finish signs and rival markers are kept. |

### Settings

All of these are under **Esc → Enhancements → RTX Remix** and apply at once.

- **Weather**, **Time of day** and **Fog amount**: follow the track, or choose your own.
- **Night brightness** and **Night exposure**: nights are physically dark by default.
- **Street lamp** and **Car light brightness**, and the glows drawn around lamps.
- **Car paint**: Showroom follows the car select screen. Original, Gloss and
  Metallic are there too, with a strength for the paint's reflections.
- **Keep what is behind the camera**: turn it off for more speed.
- Wet roads, tunnel lamps, glowing car lamps, rain and markers can each be switched.

**Alt+X** opens the Remix menu for quality, upscaling and everything else the
runtime offers. The looks of the tracks are plain text files in `remix\weather`.

## Known limits

- Menus, videos and split screen keep the original renderer.
- Windows only. The recompilation's other platforms run without path tracing.
- The same options as in the original recompilation still apply, but its
  antialiasing and ambient occlusion have no effect on the path traced picture.
- Not every track and mode has been checked.

## Reporting a problem

Say which track and event it was, and add a screenshot. For rendering faults,
create an empty file named `diagnostics.on` in the `remix` folder, reproduce the
problem, and attach `remix\diagnostics.log` and `rtx-remix\logs\remix-dxvk.log`.
Read them first: the second one describes your PC and contains folder names.

## How it works

The recompilation already turns the Xbox game's drawing into Direct3D 11. The mod
reads those draws before they are rasterized and sends the meshes, textures,
materials, cameras and lights to Remix through its C API. It does not depend on
Remix guessing the scene from Direct3D calls. [BUILDING.txt](BUILDING.txt)
describes the source files, under "RTX Remix".

For everything else about the game, such as controls, saves, music, mods and
achievements, see the [original README](README-recompilation.md).

## Credits and licence

- [timftw21](https://github.com/timftw21/burnout2-recompilation) made the static
  recompilation that this mod is built on.
- [RTX Remix Plus](https://github.com/RemixProjGroup/dxvk-remix) by RemixProjGroup,
  a community fork of NVIDIA RTX Remix, is the path tracer.
- The RTX Remix integration was written with the help of AI (Claude). The original
  project's AI disclosure is in its README.

[GNU GPL version 3 or later](LICENSE), like the original. See the
[notices](NOTICE.md) and [third-party licences](THIRD_PARTY_NOTICES.txt).
