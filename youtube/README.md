# YouTube

YouTube adds keyword search and audio loading to the deck's SOURCE browser. It
requires XDJ-AZ firmware 2.00 (`ep147-9e9454e357389ece`) and AZ-MODS 1.2.9 or
newer with the public native source service.

## Browse and load

Select **YouTube** in the deck's SOURCE browser. Keyword search returns up to 24
results per query. **Downloads** lists files cached by previous versions on the
mod's installation USB. YouTube account sign-in and remote playlists are
unavailable.

Use **YouTube storage** in the Mod Menu to choose what happens on the next load.

| Mode | What it does |
|---|---|
| **Streaming** (default) | Keeps audio for playback in the core's temporary cache. |
| **Import** | Saves the track and its analysis in the USB's rekordbox library. |

The mod stages a copy of a legacy download or downloads compatible AAC-LC audio
and remuxes it to M4A. The core owns the staged file, native loading and analysis.
For the provider callbacks and storage modes, see the SDK's [Source browser](https://github.com/paixaop/az-mods-sdk/blob/main/docs/API.md#source-browser).

## Build and package

Run from this directory with the SDK at `../../az-mods-sdk`. Build the downloader
from source in an ARM64 Linux environment with a C and C++17 toolchain, CMake
3.16 or newer, Ninja, Python, and static OpenSSL and zlib. The target links the
mod's file publishing code into the downloader for the deck's FUSE exFAT driver.
Get the source from the [ytcui-dl 0.6.1 release](https://github.com/MilkmanAbi/ytcui-dl/releases/tag/v0.6.1).

```sh
make downloader YTCUI_SOURCE=/path/to/ytcui-dl-0.6.1
```

Use the AZ-MODS ARM64 toolchain for `stage`. Keep the same `OUT` as the downloader
build or pass its stripped ARM64 binary as `YTCUI_DL`. Supply a tar archive with
a deck-compatible ARM64 FFmpeg at `libexec/ffmpeg` and the component licenses at
the archive root as `LICENSE.ytcui-dl` and `LICENSE.FFmpeg`.

```sh
make stage HELPER_BUNDLE=/path/to/ytcui-dl-xdj-az-arm64.tar.gz
```

Package the staged directory on the host. Replace `out` if you set a different `OUT`.

```sh
../../az-mods-sdk/tools/azmod-pack package out/package --out dist
```

## Test

Run `make unit` on the host for the provider and catalog checks. Run
`make unit-helper` on Linux for the helper and USB file publishing checks. For a
sanitizer run, set `SAN_FLAGS=-fsanitize=address,undefined` and use a fresh `OUT`.

On a deck with a test USB, search and load a track in **Streaming** mode. Verify
playback and check that the track stays out of the USB library. Switch to
**Import**, load another track, and verify that it appears in the USB library
after reloading the source.

## License

GPL-3.0-only. See [LICENSE](LICENSE). The package also contains the component
licenses for the downloader, FFmpeg and the bundled [cMCP JSON reader](../deck-mcp/vendor/dependencies.mk).
