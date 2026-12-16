# Installing the RTX Remix mod

There are two parts: building the game from your own disc, then adding the
RTX Remix Plus runtime. No programming knowledge is needed.

## Before you start

| You need | Notes |
| --- | --- |
| 64-bit Windows 10 or 11 | |
| A ray tracing graphics card | With a current driver. Tested only on a GeForce RTX 4090. Remix Plus also runs on AMD and Intel cards, without DLSS and Ray Reconstruction. |
| Your own disc image | USA or European Xbox release, as an XISO (`.iso` or `.xiso`). Full-disc dumps must be converted to XISO first. |
| Several GB of free space | And an internet connection for the first setup. |

This repository does not contain the game, and nobody here can provide it.

## Part 1: build the game

1. On the [repository page](https://github.com/cobalticarus92/burnout2-rtx-remix),
   click **Code → Download ZIP**.
2. Extract it to a permanent folder with a short path, such as `C:\Games\burnout2-rtx-remix`.
   The game will live inside this folder, so don't delete it afterwards.
3. Double-click **Install.cmd** and select your disc image.
   - Setup downloads the build tools it needs. If Microsoft's C++ Build Tools are
     missing, Windows asks for permission to install them.
   - The first build can take a while. The window shows its progress.
4. When it says the installation is complete, click **Launch game** once to check
   that the game runs, then close it.

The finished game is `build\windows\Release\b2.exe`. Make a shortcut to it if you like.

## Part 2: add RTX Remix Plus

1. Open the [Remix Plus releases](https://github.com/RemixProjGroup/dxvk-remix/releases)
   and download the file that ends in **`_for_x64_games.zip`**, version **2.2.1** or
   newer. The one for x86 games does not work.
2. Open the folder `build\windows\Release\remix` inside the folder from Part 1. It
   already contains `burnout2.conf` and a `weather` folder. Keep them.
3. Extract **everything** from the zip into that `remix` folder.

> [!IMPORTANT]
> Remix's own instructions say to put its files next to the game's program. **Not
> here.** They belong in the `remix` folder. If `d3d9.dll` is beside `b2.exe`, it
> is in the wrong place.

It should look like this:

```text
build\windows\Release\
    b2.exe
    remix\
        burnout2.conf      from this mod
        weather\           from this mod
        d3d9.dll           from Remix Plus
        numos\             from Remix Plus
        usd\               from Remix Plus
        ...                everything else from the Remix Plus zip
```

## Part 3: turn it on

1. Start `b2.exe` and press **F10**, or press **Esc** and turn on
   **Enhancements → Path tracing**.
2. The first start prepares shaders, which can take several minutes. The original
   picture stays on screen meanwhile.
3. Start a race. Menus and videos always keep the original picture.

| Key | |
| --- | --- |
| **F10** | Path tracing on or off |
| **Esc** | Settings, including the mod's own under Enhancements → RTX Remix |
| **Alt+X** | The Remix menu: quality preset, DLSS and other upscaling |

## If something goes wrong

| What happens | What to do |
| --- | --- |
| Path tracing switches itself off | The reason is written under the setting. |
| "RTX Remix Plus is missing" | `d3d9.dll` is not directly inside the `remix` folder. Check that the zip was not extracted into another folder within it. |
| "The runtime in the remix folder is not RTX Remix Plus 2.2 or newer" | The runtime is NVIDIA's, an older one, the x86 one or incomplete. Empty the `remix` folder except for `burnout2.conf` and `weather`, then repeat Part 2. |
| The device could not be created | Update the graphics driver. The card must support ray tracing. |
| The picture still looks original | Shaders may still be preparing, or you are in a menu, a video or split screen. |
| It is too slow | Press **Alt+X** and pick a lower preset or a faster upscaling mode. Turning off **Keep what is behind the camera** also helps. |
| Nights are too dark | Raise **Night exposure** or **Night brightness** in the mod's settings. |
| No sound | Check **Esc → Audio → Mute**, then the Windows volume mixer. |
| Setup fails | Open the build log from the setup window. [BUILDING.txt](BUILDING.txt) has more detail. |

Still stuck? Open an issue on the repository page. The
[README](README.md#reporting-a-problem) says what to include.

## Updating and removing

- **New Remix Plus version:** empty the `remix` folder except for `burnout2.conf` and
  `weather`, then extract the new zip there.
- **New mod version:** extract it to a new folder and run **Install.cmd** there. Copy
  `data` and `mods` from the old `build\windows\Release` folder to the new one to keep
  your saves and settings. Then repeat Part 2.
- **Removing only Remix:** turn path tracing off. You can then delete the `remix` folder.
- **Removing everything:** copy `build\windows\Release\data` somewhere if you want your
  saves, then delete the mod's folder.
