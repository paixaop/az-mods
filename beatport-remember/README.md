# Beatport Remember

Beatport Remember saves the Beatport Streaming login you enter on the XDJ-AZ.
It fills and submits the next empty login screen. It requires **AZ-MODS 1.2.8 or
newer** with the Beatport login service. The service supports XDJ-AZ firmware 2.00
(`ep147-9e9454e357389ece`).

## Use

1. Enable Beatport Remember and log in through the deck's Beatport screen.
   With **Remember a login typed on the deck** enabled, pressing **LOG IN**
   saves the username and password you submit. Confirm on the Beatport screen
   that your login succeeds.
2. Open **Mod Menu > Community Mods > Installed > Beatport Remember > Settings** to
   check the result. **Updating saved login...** means storage work is still
   pending. **Saved login: ...** appears only for a pair committed to storage.
   A storage failure is shown on this page.
3. With **Auto login** enabled, the next empty Beatport login screen is filled.
   Submission waits 45 seconds by default so the streaming device can start.
   A field you edit is not automatically submitted, and a **LOG OUT** button
   is never pressed automatically.
4. Use **Forget saved login** to remove it. Deletion is asynchronous; check
   that the page reports **No saved login**. If storage fails, the page reports
   the error and leaves Forget available to retry.

Turning off Remember stops new capture. Turning off Auto login stops automatic
fill and submission. Use **Forget saved login** to remove the stored credentials.
The advanced settings are `delay-sec` (0 to 600 seconds, default 45) and
`attempts` (1 to 4, default 1).

## Installation and upgrade

Unpack the `.azmod` package to `<USB>/MODS/community-mods/beatport-remember/` and
set `community-mods.beatport-remember = on` in `<USB>/MODS/azmods.cfg`. Start the
deck with that USB inserted. Open Beatport Remember in **Community Mods > Installed**
and choose **Allow**, then **Reload now** when asked to approve the build. See the
SDK's [USB installation steps](https://github.com/paixaop/az-mods-sdk/blob/main/docs/04-testing.md#by-copying-it-to-the-usb).

Upgrade the core along with this mod. An older core cannot supply the service
and the mod refuses initialization with a clear log message. The manifest
uses `"firmware": ["any"]` because the mod uses only the public SDK;
the core still checks whether its native Beatport service supports the
running firmware. A missing or unsupported service does not activate the mod.

The mod checks the service's ABI version, table size and required methods before
using it. A core update can extend the version 1 service table while preserving
the entries the mod calls.

## Credential storage

The core stores the login in this file.

```text
/home/root/settings/azmod-community/beatport-remember.dat
```

Existing valid saved credentials are read from this file, so the upgrade does
not require entering them again. The file uses the existing two hex-encoded
lines (`user=...`, `pass=...`) and is readable only by root (`0600`). Hex is an
encoding, not encryption; anyone with root access to the deck can read it.
Use Forget before handing the deck to another owner. Uninstalling AZ-MODS
does not erase the settings partition.

The mod sets login options, reads save status and requests deletion through
`beatport_login_service`. The core handles the credentials and native login
screen. See the SDK's [Beatport login service reference](https://github.com/paixaop/az-mods-sdk/blob/main/docs/API.md#beatport-login-service).

## Build and test

From the Beatport Remember directory, with the SDK at `../../az-mods-sdk`.

```sh
../../az-mods-sdk/tools/azmod-pack build .
../../az-mods-sdk/tools/azmod-pack package .
```

See [Testing](TESTING.md) for host and physical-deck checks.

## License

GPL-3.0-only. See [LICENSE](LICENSE). Not affiliated with AlphaTheta, Pioneer DJ or Beatport.
Trademarks belong to their owners.
