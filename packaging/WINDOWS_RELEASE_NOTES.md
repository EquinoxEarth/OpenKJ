# OpenKJ 4.2.0 Windows

## Rotation and displays

- Set a custom ticker label and adjust the size and shadow of the Rotation Display idle logo.
- Up Next skips the current singer during playback and respects the end-of-night cutoff.
- The Singer and Rotation displays can share background video playback to reduce rendering work.

## Library and queues

- Rescans preserve song edits for filenames containing Unicode characters. CD+G files are matched to audio by filename stem.
- Moving files keeps singer history linked and refreshes queued file paths after a scan. Library edits and missing-song cleanup preserve queue order.
- OpenKJ checks that a selected song and singer are still available before adding the song to a queue.

Run the MSI to install OpenKJ on Windows x64. For portable use, extract the
entire ZIP and run `openkj.exe` from the extracted folder. The packages are
unsigned.
