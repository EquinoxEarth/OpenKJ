# OpenKJ 4.1.0

OpenKJ 4.1.0 adds idle branding for the Singer Display, smoother transitions from Break Music into karaoke, and on-demand karaoke key estimation on macOS. These notes cover changes since 4.0.0.

## Downloads

| Platform | Package | How to use it |
| --- | --- | --- |
| Windows x64 | `OpenKJ-4.1.0-windows-x64.msi` | Run the installer. |
| Windows x64 | `OpenKJ-4.1.0-windows-x64.zip` | Extract the entire archive and run `openkj.exe` with the bundled DLLs and plugins in place. |
| macOS Apple Silicon | `OpenKJ-4.1.0-macos-arm64.dmg` | Open the DMG and copy OpenKJ to Applications. The app is ad hoc signed and has no Apple notarization. |
| Linux x86_64 | `OpenKJ-4.1.0-linux-x86_64.flatpak` | Install with `flatpak install --user ./OpenKJ-4.1.0-linux-x86_64.flatpak`, then launch with `flatpak run org.openkj.OpenKJ//stable`. The KDE runtime is available from Flathub. |
| Fedora 44 x86_64 | `OpenKJ-4.1.0-linux-fedora44-x86_64-portable.tar.gz` | Extract the archive, install the Fedora dependencies listed in the included `LINUX_DEVELOPMENT.md`, and run `./run-openkj.sh`. |

The Windows packages are unsigned. Back up your OpenKJ data before upgrading. Each package has a SHA-256 checksum, and `SHA256SUMS` lists the checksums for all five downloads.

## Playback and hotkeys

- Time the Break Music fade-out to the start of karaoke audio so Break Music can cover quiet intros. Adjust the intro fade in playback settings. [Break Music transitions](https://github.com/EquinoxEarth/OpenKJ/commit/586d160b)
- Assign hotkeys to skip or crossfade Break Music, toggle the Rotation Display, and open Paused Singers. Hotkeys are grouped by function in Settings. [New shortcuts](https://github.com/EquinoxEarth/OpenKJ/commit/2990ff01) · [Hotkey settings](https://github.com/EquinoxEarth/OpenKJ/commit/c266cc68)
- The Sounds panel discovers audio outputs in the background. [Sounds audio outputs](https://github.com/EquinoxEarth/OpenKJ/commit/7770675e)

## Audience displays

- Add an idle logo to the Singer Display between songs, with adjustable size and an optional shadow. Display backgrounds fill the screen with a centered crop that preserves their proportions. [Idle logo](https://github.com/EquinoxEarth/OpenKJ/commit/9402e64d) · [Background scaling](https://github.com/EquinoxEarth/OpenKJ/commit/68e6e79e)
- Find Singer Display and Rotation Display under Display settings. Video aspect ratio and CD+G playback settings apply to the current video, and slideshows start at the saved interval. [Display settings](https://github.com/EquinoxEarth/OpenKJ/commit/a80819ad) · [Video controls](https://github.com/EquinoxEarth/OpenKJ/commit/921f5849)

## Karaoke library

- On macOS, right-click a song in the Database or singer queue and choose **Estimate Key** to analyze the audio. [Key estimation](https://github.com/EquinoxEarth/OpenKJ/commit/f8b11414)
- Library-wide background normalization scans are opt-in under Database → Scanning. OpenKJ still caches track gain at song startup. [Normalization scans](https://github.com/EquinoxEarth/OpenKJ/commit/a5d0a3ed)
- Database settings group Scanning and Search separately, and the manual search button is labeled **Search**. [Database settings](https://github.com/EquinoxEarth/OpenKJ/commit/f963dcd8) · [Search button](https://github.com/EquinoxEarth/OpenKJ/commit/d6942f87)
