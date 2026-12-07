# OpenKJ

OpenKJ is free, open-source karaoke hosting software for macOS, Windows, and Linux. Run a live singer rotation, manage your song library, and control karaoke playback, Break Music, and audience displays from one app.

**This is an actively maintained fork by EquinoxEarth.** OpenKJ was created and originally maintained by **T. Isaac Lightburn**. Thank you to Isaac for building OpenKJ, and to Phillip Kirk for his earlier work updating it. [Original OpenKJ repository](https://github.com/OpenKJ/OpenKJ) · [T. Isaac Lightburn](https://github.com/ILightburn) · [Phillip Kirk’s fork](https://github.com/kirkphillip1/OpenKJ)

## Download and install

**[Download the latest release here](https://github.com/EquinoxEarth/OpenKJ/releases/latest)**

Under **Assets**, choose the package for your platform.

| Platform | Package | Installation |
| --- | --- | --- |
| macOS (Apple Silicon) | `.dmg` | Open the disk image, drag OpenKJ into **Applications**, then open it from there. The app is ad hoc signed and has no Apple notarization. |
| Windows (x64) | `.msi` | Run the MSI and follow the installer prompts. The installer is unsigned. |
| Windows (x64), portable | `.zip` | Extract the entire ZIP to a folder and run `openkj.exe` from that folder. |
| Linux (x86_64) | `.flatpak` | Install using the Flatpak commands below. |
| Fedora 44 (x86_64), portable | `.tar.gz` | Extract the archive, install the runtime dependencies listed in the included `LINUX_DEVELOPMENT.md`, then run `./run-openkj.sh` from the extracted folder. |

On Linux, with Flatpak installed, open a terminal in your download folder. Replace `YOUR-FILE.flatpak` with the filename you downloaded. Flathub provides the KDE runtime used by the bundle.

```sh
flatpak remote-add --user --if-not-exists flathub https://flathub.org/repo/flathub.flatpakrepo
flatpak install --user ./YOUR-FILE.flatpak
flatpak run org.openkj.OpenKJ//stable
```

## Features

- **Singer rotation and queues.** Manage each singer’s song queue, move songs between singers, pause singers, and use autoplay to advance through the rotation. Set an end time for the session to see which singers are projected to miss their next turn.
- **Regular singers and history.** Save regulars, organize them by venue, and search their performance history to bring past songs back into the queue.
- **Karaoke playback and audio controls.** Play audio+CD+G ZIPs, paired MP3 and CDG files, and video tracks such as MP4 and MKV. Shift pitch and adjust tempo, route audio to your chosen outputs, and tune separate 10-band EQs for karaoke and Break Music. On macOS, estimate a track’s musical key from the Database or singer queue.
- **Break Music and sound effects.** Crossfade between tracks and automatically fade Break Music around karaoke performances. Adjust how Break Music covers quiet intros, and trigger sound clips from the Sounds panel with its own volume and audio output.
- **Audience displays.** Show lyrics and a rotation ticker on the Singer Display or list upcoming singers on a separate Rotation Display. Customize the idle Singer Display with a background, slideshow, or venue logo.
- **Song library management.** Scan local and external folders into a searchable database, use custom filename patterns to extract song details, compare versions, verify exact copies, and set brand priority for Song ID sorting. Optional background loudness scans prepare tracks for volume normalization.
- **Song requests and recording.** Connect a compatible request server so singers can browse the songbook and submit requests remotely. Record performances using a microphone input.
- **Show analytics and shortcuts.** See which singers are ready in the current rotation, track session and daily activity when enabled, and review lifetime song play counts. Assign hotkeys for common playback and rotation actions.

## Development and support

The `master` branch uses C++20, CMake, Qt 6.8 or newer, and GStreamer with the SoundTouch pitch plugin. See the platform guides for dependencies, builds, and tests.

- [macOS development](packaging/MACOS_DEVELOPMENT.md)
- [Windows development](packaging/WINDOWS_DEVELOPMENT.md)
- [Linux development](packaging/LINUX_DEVELOPMENT.md)
- [Release process](packaging/RELEASING.md)

[![macOS Apple Silicon](https://github.com/EquinoxEarth/OpenKJ/actions/workflows/macos-build.yml/badge.svg?branch=master)](https://github.com/EquinoxEarth/OpenKJ/actions/workflows/macos-build.yml)
[![Windows x64](https://github.com/EquinoxEarth/OpenKJ/actions/workflows/windows-test.yml/badge.svg?branch=master)](https://github.com/EquinoxEarth/OpenKJ/actions/workflows/windows-test.yml)
[![Linux Flatpak](https://github.com/EquinoxEarth/OpenKJ/actions/workflows/linux-test.yml/badge.svg?branch=master)](https://github.com/EquinoxEarth/OpenKJ/actions/workflows/linux-test.yml)
[![CodeQL](https://github.com/EquinoxEarth/OpenKJ/actions/workflows/codeql-analysis.yml/badge.svg?branch=master)](https://github.com/EquinoxEarth/OpenKJ/actions/workflows/codeql-analysis.yml)

For help with this fork or to report a bug, include your OpenKJ version and operating system. [Open an issue](https://github.com/EquinoxEarth/OpenKJ/issues)

OpenKJ is licensed under the GNU General Public License v3.0 or later. [License](LICENSE)
