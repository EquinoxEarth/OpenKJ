# OpenKJ 4.3.0

## Singer rotation

- The rotation now keeps singers in place by default and marks the current position.
- Resume or delete a paused singer directly from the Paused Singers window. Taller rows make the controls easier to use.

## Playback

- Break Music returns after two seconds of quiet audio at the end of a CD+G song, even if the closing graphics continue.
- Fixed a crash when enabling file logging for audio diagnostics.

## macOS

- OpenKJ keeps playback on your selected audio device. If the device disconnects, playback pauses and keeps your place. Retry the connection, choose another output, or stop playback.
- OpenKJ preserves compatible window layouts across updates. On first launch, the main window opens maximized with equal space for Database and Queue.

## Downloads

| Platform | Package | Installation |
| --- | --- | --- |
| Windows x64 | `OpenKJ-4.3.0-windows-x86_64-installer.msi` | Run the installer. |
| Windows x64, portable | `OpenKJ-4.3.0-windows-x86_64-portable.zip` | Extract the entire ZIP and run `openkj.exe` from the extracted folder. |
| macOS Apple Silicon | `OpenKJ-4.3.0-macos-arm64.dmg` | Open the DMG and drag OpenKJ into Applications. The app is ad hoc signed and has no Apple notarization. |
| Linux x86_64 | `OpenKJ-4.3.0-linux-x86_64.flatpak` | From the download folder, run `flatpak install --user ./OpenKJ-4.3.0-linux-x86_64.flatpak`, then `flatpak run org.openkj.OpenKJ//stable`. The KDE runtime is available from Flathub. |
| Fedora 44 x86_64, portable | `OpenKJ-4.3.0-linux-x86_64.tar.gz` | Extract the archive, install the runtime dependencies from the included `LINUX_DEVELOPMENT.md`, and run `./run-openkj.sh`. |

The Windows packages are unsigned.
