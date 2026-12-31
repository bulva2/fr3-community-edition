# FR3 Community Edition

*Ford Racing 3* (2004) for modern devices: 64-bit, with a Vulkan renderer, widescreen, high frame rates, and a native Linux version.

This is an unofficial fan project. It isn't made, endorsed, or supported by Ford, Razorworks, Empire Interactive, or anyone who holds rights to the game.
**It has no game files. You need your own copy of *Ford Racing 3*.** Please read [the legal part](#legal) before you use, share or build on it.

## Versions

| Version | Graphics | State |
| --- | --- | --- |
| Windows, 64-bit | Our own Vulkan renderer | Playable |
| Windows, 32-bit | Direct3D 9 | Playable |
| Linux, 64-bit | Our own Vulkan renderer | Playable |

It works with the Czech retail files or the Steam international version. The international version will lack Czech and Russian language options. It is your obligation to obtain those files legally.

The Linux version has been tested in Ubuntu 26.04 (VM + WSL2) and NixOS with real NVIDIA hardware. The game ran well without any obvious issues.

## What is improved in this build?

**Image**
- A Vulkan renderer written for this game, with no translation layer in between
- Any resolution, full screen, borderless, or a window
- Real widescreen: wider screens see more of the track, menus, texts and the HUD keep their proportions
- Anti-aliasing (2x, 4x, 8x or SSAA) and anisotropic texture filtering up to 16x
- Finer car shadows

**Game**
- A frame rate limit up to 240 fps that doesn't speed the game up on screens with high refresh rates.
- The language can be changed in the options: English, French, German, Italian, Spanish, Czech, or Russian, as long as your copy has the files.
- No administrator rights needed (the game now only asks to read the registry)

**Bug fixes**
- Fixed an unsigned integer underflow when switching between two Windows clocks, which made the game think a frame took 5 days and turn off its FPS limit. This would make the game physics run faster than it should.

**Linux**
- A native binary, no Wine required, the game should be close to identical. Please report any bugs!

## How to play

There are no downloads: build the program first, see [BUILDING.md](BUILDING.md). Then you need the files of your own copy of the game.

### Windows

Copy `fr3_de64.exe` into the folder of your installed game and start it there.

The 32-bit version is called `fr3.exe`, like the original. Rename it first if you want to keep your original.

### Linux

1. Copy the folder `fr3_de-linux` to the Linux computer's own disk.
2. Copy all folders of your installed game (`3DDATA`, `ANIMS`, `CONFIG` and so on) into it.
3. Install a Vulkan driver if there is none (`mesa-vulkan-drivers` on Ubuntu).
4. In that folder: `chmod +x fr3_de nixos.sh`, only the first time, then `./fr3_de`

**Wayland:** the game uses XWayland. `SDL_VIDEO_DRIVER=wayland ./fr3_de` uses Wayland directly; on GNOME the window then has no title bar.

**NixOS:** start it with `./nixos.sh`, which gets SDL 3 and the Vulkan loader from Nixpkgs. I might change it to Nix Flakes in the future.

**Older systems:** the included libraries need glibc 2.43 or newer

## Planned

- More options in the game

## Contributing

Bug reports and pull requests are welcome. Please say which version of the game and which system you use, and attach `debug.log`. Never attach or commit
files of the game: no executables, models, textures, sounds, music, films or keys.

## Legal

**The game isn't ours.** *Ford Racing 3* was developed by Razorworks and published by Empire Interactive in 2004. The rights to the game belong to its
rights holders. Ford and the names and shapes of its cars are trademarks of the Ford Motor Company. They are named here only to say which game this is for.

**The code.** The source is based on the original game's program, and the rights to those parts stay with their holders. This project isn't affiliated with
or authorised by them. That's why the repository has no open source licence.

**No game files.** There are no models, textures, sounds, music, films, executables or keys here. Use the files of a copy you own, and don't ask for them or
share them here.

**No money.** The project is free, for keeping the game playable. It isn't for sale and takes no donations.

**For rights holders:** if you want something changed or removed, please open an issue, and it will be dealt with promptly.

**Parts by others**, under their own licences:

| | |
| --- | --- |
| [zlib](https://zlib.net) 1.1.3 by Jean-loup Gailly and Mark Adler, altered | zlib licence, see `src/zlib` |
| [SDL 3](https://libsdl.org) (Linux; not in this repository) | zlib licence |
| [FFmpeg](https://ffmpeg.org) (Linux; not in this repository) | LGPL 2.1 or later |
| [Vulkan loader](https://github.com/KhronosGroup/Vulkan-Loader) (Linux; not in this repository) | Apache 2.0 |

The software comes as it is, without any warranty. Use it at your own risk.
