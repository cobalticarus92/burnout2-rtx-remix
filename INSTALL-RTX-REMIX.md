# Installing the RTX Remix mod

There are two ways to install the mod:

1. **[The installer](#option-1-the-installer)**: one download and a few clicks. Use this unless you have a reason not to.
2. **[Building it yourself](#option-2-building-it-yourself)**: slower, but nothing prebuilt is used except Remix Plus.

## What you need

| | |
| --- | --- |
| 64-bit Windows 10 or 11 | |
| A ray tracing graphics card | With a current driver. Tested only on a GeForce RTX 4090. Remix Plus also runs on AMD and Intel cards, without DLSS and Ray Reconstruction. |
| Your own disc image | USA or European Xbox release, as an XISO (`.iso` or `.xiso`). Full-disc dumps must be converted to XISO first. |
| About 2 GB of free space | Plus 3 GB if Setup keeps a copy of your disc image. Building it yourself needs about 10 GB. |

The disc image is not included, and nobody here can provide it.

## Option 1: the installer

1. Download **[Burnout2-RTX-Remix-Setup.exe](https://github.com/cobalticarus92/burnout2-rtx-remix/releases/latest/download/Burnout2-RTX-Remix-Setup.exe)**
   from the [latest release](https://github.com/cobalticarus92/burnout2-rtx-remix/releases/latest).
   You only need this one file.
2. Run it. It is not signed, so Windows may say that it "protected your PC".
   If you downloaded it from this repository, click **More info → Run anyway**.
3. Click **Browse** and select your disc image.
4. Leave **Download RTX Remix Plus** ticked and click **Install**. Setup checks your
   disc, then downloads Remix Plus (about 580 MB) from its official release and checks it too.
5. Click **Play game**, then **Start game**. Path tracing is already on.
   The first start prepares shaders, which can take several minutes. The original
   picture stays on screen until they are ready.

Menus, videos and split screen always keep the original picture. Start a race to see the mod.

**Checking the download (optional):** each release also has
`Burnout2-RTX-Remix-Setup.exe.sha256`. To compare, run this in PowerShell in the download folder:

```powershell
(Get-FileHash .\Burnout2-RTX-Remix-Setup.exe).Hash
```

The result should match the hash in the `.sha256` file. Letter case does not matter.

**No internet on that PC?** On another computer, download `Remix_Plus_v2.2.1_for_x64_games.zip` from the
[Remix Plus release](https://github.com/RemixProjGroup/dxvk-remix/releases/tag/remix-plus-2.2.1).
Put it, still zipped, in the same folder as Setup. Setup then uses that file.

### Controls

| Key | |
| --- | --- |
| **F10** | Path tracing on or off |
| **Esc** | Settings, including the mod's own under Enhancements → RTX Remix |
| **Alt+X** | The Remix menu: quality preset, DLSS and other upscaling |

### If something goes wrong

| What happens | What to do |
| --- | --- |
| Setup rejects the disc image | It must be the USA or European Xbox version, as an XISO, and complete. |
| "RTX Remix Plus is missing" | The download failed or was skipped. Run Setup again with the box ticked and the same folder. Saves and settings are kept. |
| "The runtime in the remix folder is not RTX Remix Plus 2.2 or newer" | Another runtime was put there. Delete `d3d9.dll` from the `remix` folder and run Setup again. |
| Path tracing switches itself off | The reason is written under the setting. |
| The device could not be created | Update the graphics driver. The card must support ray tracing. |
| The picture still looks original | Press **F10**. Shaders may still be preparing, or you are in a menu, a video or split screen. |
| It is too slow | Press **Alt+X** and pick a lower preset or a faster upscaling mode. Turning off **Keep what is behind the camera** also helps. |
| Nights are too dark | Raise **Night exposure** or **Night brightness** in the mod's settings. |
| No sound | Check **Esc → Audio → Mute**, then the Windows volume mixer. |

Still stuck? Open an issue on the repository page. The
[README](README.md#reporting-a-problem) says what to include.

### Updating and removing

- **Update:** download and run the newer Setup. It selects your existing folder and keeps saves,
  settings, imported music and mods.
- **Remove:** uninstall **Burnout 2 RTX Remix** in Windows **Installed apps**. Saves, settings
  and mods stay in the folder, along with the shader cache and logs Remix made.
  If you don't want them, delete the folder (normally `%LOCALAPPDATA%\Programs\Burnout 2 RTX Remix`).
- The original recompilation can stay installed. This mod uses its own folder and name.

## Option 2: building it yourself

Building takes longer, but nothing prebuilt is used except Remix Plus. The controls and
fixes above apply here too.

1. On the [repository page](https://github.com/cobalticarus92/burnout2-rtx-remix),
   click **Code → Download ZIP**. Extract it to a permanent folder with a short
   path, such as `C:\Games\burnout2-rtx-remix`. The game will live inside it.
   (The release's `Installation.zip` is not enough: it has no `Install.cmd`.)
2. Double-click **Install.cmd** and select your disc image. Setup downloads the build
   tools it needs, about 1 GB. If Microsoft's C++ tools (2022 or 2026) are missing,
   Windows asks for permission to install them, which is a bigger download. If it
   asks for a restart, restart and run **Install.cmd** again.
3. Download the file ending in **`_for_x64_games.zip`** from the
   [Remix Plus releases](https://github.com/RemixProjGroup/dxvk-remix/releases), version 2.2.1 or newer.
4. Extract **everything** in it into `build\windows\Release\remix`, where
   `burnout2.conf` and the `weather` folder already are.
5. Start `build\windows\Release\b2.exe`, click **Start game** and press **F10**.

> [!IMPORTANT]
> Remix's own instructions say to put its files next to the game's program. **Not
> here.** They belong in the `remix` folder:

```text
build\windows\Release\
    b2.exe
    remix\
        burnout2.conf      from this mod
        weather\           from this mod
        d3d9.dll           from Remix Plus
        numos\  usd\  ...  everything else from the Remix Plus zip
```

To update a build, download the newer source and run **Install.cmd** again.
[BUILDING.txt](BUILDING.txt) has the details.
