# OpenKJ 4.0.0

OpenKJ 4.0.0 adds karaoke library management and show analytics, and brings Break Music and sound effects into the main Media Controls. These notes cover changes since 3.4.0.

## Downloads

| Platform | Package | How to use it |
| --- | --- | --- |
| Windows x64 | `OpenKJ-4.0.0-windows-x64.msi` | Run the installer. |
| Windows x64 | `OpenKJ-4.0.0-windows-x64.zip` | Extract the entire archive and run `openkj.exe` with the bundled DLLs and plugins in place. |
| macOS Apple Silicon | `OpenKJ-4.0.0-macos-arm64.dmg` | Open the DMG and copy OpenKJ to Applications. The app is ad hoc signed and has no Apple notarization. |
| Linux x86_64 | `OpenKJ-4.0.0-linux-x86_64.flatpak` | Install with `flatpak install --user ./OpenKJ-4.0.0-linux-x86_64.flatpak`, then launch with `flatpak run org.openkj.OpenKJ//stable`. The KDE runtime is available from Flathub. |
| Fedora 44 x86_64 | `OpenKJ-4.0.0-linux-fedora44-x86_64-portable.tar.gz` | Extract the archive, install the Fedora dependencies listed in the included `LINUX_DEVELOPMENT.md`, and run `./run-openkj.sh`. |

The Windows packages are unsigned. Back up your OpenKJ data before upgrading. Each package has a SHA-256 checksum, and `SHA256SUMS` lists the checksums for all five downloads.

## Karaoke library and search

- Manage tracks from the Library tab and set Company Priority to control how Song IDs sort. [Library management](https://github.com/EquinoxEarth/OpenKJ/commit/21764046)
- Clear search fields in place and use more consistent search controls across karaoke views. [Search fields](https://github.com/EquinoxEarth/OpenKJ/commit/b172df3a) · [Database controls](https://github.com/EquinoxEarth/OpenKJ/commit/e37a250e)

## Analytics and rotation

- See recent turnout, live rotation readiness, and lifetime song play counts in Analytics. [Analytics](https://github.com/EquinoxEarth/OpenKJ/commit/4fe47e8f)
- Session and day activity tracking is opt-in and OpenKJ remembers your choice. When you stop tracking, you can keep or delete the current session. Lifetime song play counts are recorded separately. [Activity tracking](https://github.com/EquinoxEarth/OpenKJ/commit/e0673eba)

## Media Controls

- Control Break Music from the main Media Controls and see the current karaoke track below the preview. Break Music can resume after detecting a quiet CD+G ending. [Media Controls](https://github.com/EquinoxEarth/OpenKJ/commit/b6cd2c54) · [CD+G endings](https://github.com/EquinoxEarth/OpenKJ/commit/b1bb7ada)
- The collapsible Sounds panel replaces Sound Clips. Rename, reorder, or remove sounds, seek or stop playback, and save a separate volume and audio output for the panel. [Sounds panel](https://github.com/EquinoxEarth/OpenKJ/commit/88987e5c)
