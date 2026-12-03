# OpenKJ 3.4.0

OpenKJ 3.4.0 adds adjustable Break Music crossfades, quicker ways to manage singer queues, and a session end time that helps hosts see who has another turn. The changelog covers changes since 3.3.0.

## Downloads

| Platform | Package | How to use it |
| --- | --- | --- |
| Windows x64 | `OpenKJ-3.4.0-windows-x64.msi` | Run the installer. |
| Windows x64 | `OpenKJ-3.4.0-windows-x64.zip` | Extract the entire archive and run `openkj.exe` with the bundled DLLs and plugins in place. |
| macOS Apple Silicon | `OpenKJ-3.4.0-macos-arm64.dmg` | Open the DMG and copy OpenKJ to Applications. The app is ad hoc signed and has no Apple notarization. |
| Linux x86_64 | `OpenKJ-3.4.0-linux-x86_64.flatpak` | Install with `flatpak install --user ./OpenKJ-3.4.0-linux-x86_64.flatpak`, then launch with `flatpak run org.openkj.OpenKJ//stable`. The KDE runtime is available from Flathub. |
| Fedora 44 x86_64 | `OpenKJ-3.4.0-linux-fedora44-x86_64-portable.tar.gz` | Extract the archive, install the Fedora dependencies listed in the included `LINUX_DEVELOPMENT.md`, and run `./run-openkj.sh`. |

The Windows packages are unsigned. Back up your OpenKJ data before upgrading. Each package has a SHA-256 checksum, and `SHA256SUMS` lists the checksums for all five downloads.

## Break Music and audio

- Break Music can overlap consecutive tracks with an adjustable crossfade. The default is 2 seconds. Set the duration to 0 to disable crossfading. [`b6e17007`](https://github.com/EquinoxEarth/OpenKJ/commit/b6e17007)
- Use the new buttons to skip to the next Break Music track or start a crossfade immediately using the configured duration. [`0883e2d2`](https://github.com/EquinoxEarth/OpenKJ/commit/0883e2d2)
- Karaoke lyrics stay visible while Break Music loads. [`5663e525`](https://github.com/EquinoxEarth/OpenKJ/commit/5663e525)
- Background library audio normalization shows scan progress and saves gain results in batches. [`ea5aa4a8`](https://github.com/EquinoxEarth/OpenKJ/commit/ea5aa4a8)

## Singer rotation and queues

- Set a singing end time for the current session. The rotation dims singers whose next turn is estimated to start at or after the cutoff. The time field accepts shorthand input and applies it with Enter or the checkmark. [`9b2103d6`](https://github.com/EquinoxEarth/OpenKJ/commit/9b2103d6), [`c5c1b541`](https://github.com/EquinoxEarth/OpenKJ/commit/c5c1b541), [`6bc51730`](https://github.com/EquinoxEarth/OpenKJ/commit/6bc51730)
- Move a queued song directly to another singer while keeping its settings. Add a song directly to an existing singer from the karaoke search results. Both menus follow rotation order and group paused singers separately. [`94d7a6e0`](https://github.com/EquinoxEarth/OpenKJ/commit/94d7a6e0), [`ac348dab`](https://github.com/EquinoxEarth/OpenKJ/commit/ac348dab)
- The Add Song dialog lists existing singers in rotation order. Returning focus to the rotation no longer opens a singer's queue or history without a selection. [`926db52c`](https://github.com/EquinoxEarth/OpenKJ/commit/926db52c), [`58904d46`](https://github.com/EquinoxEarth/OpenKJ/commit/58904d46)
