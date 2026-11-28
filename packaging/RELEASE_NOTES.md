# OpenKJ 3.3.0

OpenKJ 3.3.0 is a stable release for Windows, Apple Silicon macOS, and Linux. Organize regular singers by venue, look up their history independently of the rotation, and switch either music player to mono without restarting the app. This release also fixes a startup hang and protects playlist edits and incoming Songbook requests. The changelog covers changes since 3.2.0.

## Downloads

| Platform | Package | How to use it |
| --- | --- | --- |
| Windows x64 | `OpenKJ-3.3.0-windows-x64.msi` | Run the installer. |
| Windows x64 | `OpenKJ-3.3.0-windows-x64.zip` | Extract the entire archive and run `openkj.exe` with the bundled DLLs and plugins in place. |
| macOS Apple Silicon | `OpenKJ-3.3.0-macos-arm64.dmg` | Open the DMG and copy OpenKJ to Applications. The app is ad hoc signed and has no Apple notarization. |
| Linux x86_64 | `OpenKJ-3.3.0-linux-x86_64.flatpak` | Install with `flatpak install --user ./OpenKJ-3.3.0-linux-x86_64.flatpak`, then launch with `flatpak run org.openkj.OpenKJ//stable`. The KDE runtime is available from Flathub. |
| Fedora 44 x86_64 | `OpenKJ-3.3.0-linux-fedora44-x86_64-portable.tar.gz` | Extract the archive, install the Fedora dependencies listed in the included `LINUX_DEVELOPMENT.md`, and run `./run-openkj.sh`. |

The Windows packages are unsigned. Back up your OpenKJ data before upgrading. Each package has a SHA-256 checksum, and `SHA256SUMS` lists the checksums for all five downloads.

## Regular singers and venues

- Create and edit venues in **Regular Singers**, assign a regular to one or several venues, and update those assignments at any time. Filter the list by venue or show only unassigned regulars. Enabling regular tracking now saves the singer immediately, and closing the venue manager returns focus to Regular Singers. [`28d85faa`](https://github.com/EquinoxEarth/OpenKJ/commit/28d85faa)
- Give a venue an optional short tag. Tags appear in muted brackets beside regulars’ names in the Regular Singers list and the main rotation, so venue information is visible at a glance. Multiple tags are grouped together, and saved names still drive singer history and queue matching. [`d6ff149d`](https://github.com/EquinoxEarth/OpenKJ/commit/d6ff149d)
- Include venue definitions and assignments when exporting regulars. Import restores venue information when the backup includes it, including optional tags. Backups without venues still import. [`474701a6`](https://github.com/EquinoxEarth/OpenKJ/commit/474701a6), [`d6ff149d`](https://github.com/EquinoxEarth/OpenKJ/commit/d6ff149d)
- Right-click a regular and choose **View History** to open a separate window without adding them to the rotation. The window uses the main History tab’s sortable columns and search behavior, including progressive search when enabled. It also remembers its size and column widths. [`527454c4`](https://github.com/EquinoxEarth/OpenKJ/commit/527454c4)

## Karaoke and Break Music audio

- **Downmix to Mono** now works independently for Karaoke and Break Music. Enable it in either Audio settings tab to combine the source channels into one signal. A stereo output receives that same mix on both channels. [`19ac8845`](https://github.com/EquinoxEarth/OpenKJ/commit/19ac8845)
- Each toggle takes effect on the next track without restarting OpenKJ. A track already loaded keeps its audio mode through playback, pause, and resume. [`19ac8845`](https://github.com/EquinoxEarth/OpenKJ/commit/19ac8845)

## Startup and data reliability

- Replaced the startup semaphore that could leave the app waiting indefinitely and bouncing in the macOS Dock. OpenKJ still protects the database from concurrent launches, and it can recover an abandoned instance lock after a force quit. [`51bcb3ed`](https://github.com/EquinoxEarth/OpenKJ/commit/51bcb3ed)
- Keep a Songbook request available until the selected song is saved to the queue. Failed saves leave the request available for retry, and a refresh keeps the selected request by its ID when it is still present. [`725afb80`](https://github.com/EquinoxEarth/OpenKJ/commit/725afb80)
- Save Break Music playlist edits as a single transaction. Reordering, shuffling, removing, and adding tracks use the saved playlist entries to preserve playback position where possible. Failed edits are reported without leaving a partial playlist update. [`128bf6f9`](https://github.com/EquinoxEarth/OpenKJ/commit/128bf6f9)
- Protect regular singer history during renames and deletions. Confirmation dialogs retain the original singer record if rows move, and linked rotation and history renames are saved together. Failed edits preserve the existing records. [`757c09f7`](https://github.com/EquinoxEarth/OpenKJ/commit/757c09f7)
- Recognize a regular already in rotation when their name differs only in capitalization. An exact name takes precedence when saved records would make a case-insensitive match ambiguous. [`bb139791`](https://github.com/EquinoxEarth/OpenKJ/commit/bb139791)
