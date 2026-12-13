# OpenKJ 4.2.0

## Rotation and displays

- Set a custom ticker label and adjust the size and shadow of the Rotation Display idle logo.
- Up Next skips the current singer during playback and respects the end-of-night cutoff.
- The Singer and Rotation displays can share background video playback to reduce rendering work.

## Library and queues

- Rescans preserve song edits for filenames containing Unicode characters. CD+G files are matched to audio by filename stem.
- Moving files keeps singer history linked and refreshes queued file paths after a scan. Library edits and missing-song cleanup preserve queue order.
- OpenKJ checks that a selected song and singer are still available before adding the song to a queue.

## Downloads

| Platform | Package | Installation |
| --- | --- | --- |
| Windows x64 | `OpenKJ-4.2.0-windows-x86_64-installer.msi` | Run the installer. |
| Windows x64, portable | `OpenKJ-4.2.0-windows-x86_64-portable.zip` | Extract the entire ZIP and run `openkj.exe` from the extracted folder. |
| macOS Apple Silicon | `OpenKJ-4.2.0-macos-arm64.dmg` | Open the DMG and drag OpenKJ into Applications. The app is ad hoc signed and has no Apple notarization. |
| Linux x86_64 | `OpenKJ-4.2.0-linux-x86_64.flatpak` | From the download folder, run `flatpak install --user ./OpenKJ-4.2.0-linux-x86_64.flatpak`, then `flatpak run org.openkj.OpenKJ//stable`. The KDE runtime is available from Flathub. |
| Fedora 44 x86_64, portable | `OpenKJ-4.2.0-linux-x86_64.tar.gz` | Extract the archive, install the runtime dependencies from the included `LINUX_DEVELOPMENT.md`, and run `./run-openkj.sh`. |

The Windows packages are unsigned.
