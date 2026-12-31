# Burnout 2: Point of Impact, path traced

An RTX Remix compatibility mod for the
[Burnout 2 static recompilation](https://github.com/timftw21/burnout2-recompilation).
It hands each race to [RTX Remix Plus](https://github.com/RemixProjGroup/dxvk-remix)
through the Remix API, which draws it with path-traced sunlight, sky, shadows,
lamps and reflections.

**RTX Remix Plus 2.2 or newer is required.** NVIDIA's own RTX Remix runtime does
not work, because the mod uses materials, sky and weather that only Remix Plus has.
Setup downloads it for you. Your own disc image of the game is needed too.

This is an experimental, unofficial fan project. It is not affiliated with the
game's owners, NVIDIA, the Remix Plus team or the author of the recompilation.

| | |
| --- | --- |
| ![Overtaking a tanker on the freeway by day, path traced](screenshots/rtx-freeway.jpg) | ![Rain at the airport at night, path traced](screenshots/rtx-airport.jpg) |

## Installing

**[Full installation guide](INSTALL-RTX-REMIX.md)**, with the folder layout and fixes for common problems.

You need 64-bit Windows 10 or 11, a ray tracing graphics card, and **your own copy**
of the USA or European Xbox release as an XISO disc image.

1. Download **[Burnout2-RTX-Remix-Setup.exe](https://github.com/cobalticarus92/burnout2-rtx-remix/releases/latest/download/Burnout2-RTX-Remix-Setup.exe)**
   from the [latest release](https://github.com/cobalticarus92/burnout2-rtx-remix/releases/latest) and run it.
2. Select your disc image and click **Install**. Setup also downloads RTX Remix Plus
   from its official release and checks it.
3. Click **Play game**. The first start prepares shaders, which can take several
   minutes. **F10** switches path tracing on and off.

You can also [build it yourself](INSTALL-RTX-REMIX.md#option-2-building-it-yourself). The installer
of the original recompilation does not contain this mod. The mod was developed on an
RTX 4090 with Remix Plus 2.2.0 and has not been tested on other cards.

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

### Driving, takedowns and new modes

These work with path tracing on or off. The driving style and the options under
**Esc → Enhancements → Driving** are off at first, which gives you the original game.

| | |
| --- | --- |
| **Driving style** | At the top of the Esc panel: Burnout 2 (original) or Burnout Paradise, with its drifts, handbrake turns and boost for clean landings, flat spins and barrel rolls. |
| **Takedowns** | Slam rivals into walls and traffic, in the style of Burnout 3. Each takedown makes your boost bar longer, up to x4. |
| **Traffic checking** | Boost above 75 mph with a bar of x2 or longer to knock cars and vans going your way aside, and into rivals. |
| **Cameras** | Paradise-style chase, bumper, crash and look-back views with adjustable shake, and a takedown camera. |
| **Road Rage** | In the main menu: three minutes to take down as many rivals as you can. Rivals stay close to you at any speed. |
| **Crashbreaker** | In the main menu: hit traffic to fill your boost, then blow up your wreck with it (Left Shift or Q, or B or Y on a controller) and steer it while it flies. More boost makes a bigger blast. |
| **Steering a wreck** | After a crash, W, A, S and D or the left stick push your wreck about, into rivals or to a better landing. Hold boost to slow time. Needs Takedowns, Road Rage or Crashbreaker. |
| **Boost flames** | A small pulse at each exhaust pipe, in a colour of your choice. |

### RTX Remix settings

These are under **Esc → Enhancements → RTX Remix** and apply at once.

- **Weather**, **Time of day** and **Fog amount**: follow the track, or choose your own.
- **Night brightness** and **Night exposure**: nights are physically dark by default.
- **Street lamp** and **Car light brightness**, and the glows drawn around lamps.
- **Car paint**, now under **Esc → Cars**: Showroom follows the car select screen.
  Original, Gloss, Metallic, Pearl, Matte and Chrome are among the others, with a
  strength for the paint's reflections.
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
- Medals won in Crashbreaker are shown but not saved.
- Boost flames show in one-player games only, and glow only faintly at dusk and night
  with path tracing on.
- Replays of a race with takedowns do not show the same traffic as the race.
- **Esc → Cars** also lists remastered car models. Their files are not included, so
  the original cars are drawn whatever is chosen there.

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
