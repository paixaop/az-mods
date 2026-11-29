# AZ-MODS community mods

Community mods for the AlphaTheta XDJ-AZ. Each directory has its own mod, `azmod.json`,
build instructions and license.

| Mod | What it does |
|---|---|
| [Anchor](anchor/README.md) | Shows when to press PLAY or loop EXIT to time a transition. |
| [Beatport Remember](beatport-remember/README.md) | Saves and reuses a Beatport Streaming login on the deck. |
| [Cues](cues/README.md) | Places hot cues, memory cues and saved loops from rules. |
| [Deck MCP](deck-mcp/README.md) | Exposes deck data and approved controls to MCP clients over HTTPS. |
| [Set Planner](set-planner/README.md) | Orders a USB playlist by key, tempo and track energy. |
| [YouTube](youtube/README.md) | Adds YouTube search and audio loading to the deck's source browser. |

## Build and install

Place the [AZ-MODS SDK](https://github.com/paixaop/az-mods-sdk) next to this checkout. Run the
build commands in the mod's directory. Deck MCP and YouTube have additional build dependencies.
See each mod's guide for its minimum core version and required services.

These mods use ABI 2. The on-deck repository importer accepts ABI 1 packages. For an ABI 2
build, unpack the `.azmod` onto the installation USB and approve the build on the deck.
Follow the SDK's [Installing by copying to the USB](https://github.com/paixaop/az-mods-sdk/blob/main/docs/04-testing.md#by-copying-it-to-the-usb).

## Contributing

Use the public SDK and follow its [Guidelines](https://github.com/paixaop/az-mods-sdk/blob/main/docs/GUIDELINES.md).
See the [API reference](https://github.com/paixaop/az-mods-sdk/blob/main/docs/API.md) for service
requirements and examples. Write documentation in plain US English, with short sentences and no
em dashes. Run the mod's host checks and ARM64 build before submitting a change. For deck behavior,
include the firmware and AZ-MODS version, the steps you tried, and the results.
