# Publishing OpenKJ releases

Windows, macOS, and Linux build independently when you push one version tag.
Windows produces an MSI and a portable ZIP, macOS produces an Apple Silicon
DMG, and Linux produces a Fedora 44 portable tarball and a Flatpak.

## Build a release

1. Update the version and channel in `src/okjversion.h`, both release notes
   under `packaging/`, and the newest release entry in
   `src/org.openkj.OpenKJ.metainfo.xml`. For stable releases, use the `stable`
   source channel, a `stable` AppStream entry and a tag of the form `vX.Y.Z`.
   For `vX.Y.Z-beta.N`, use channel `beta`. For `vX.Y.Z-preview.N` or
   `vX.Y.Z-prerelease.N`, use channel `prerelease`. Both preview channels
   use a `development` AppStream entry.
2. Commit and push to `master`, then push an annotated tag at that commit.
   Wait for successful **Windows**, **macOS**, and **Linux** runs of that tag
   in Actions. Confirm all three show the tagged commit. If a run fails,
   rerun that platform and use its successful result.
3. Review the packaged licenses and test the installers and portable builds on
   their target systems. Windows packages are unsigned. The macOS app is
   ad hoc signed and has no Apple notarization.

## Stage the packages

Run the commands from a checkout of the release tag. Set the tag and the three
successful Actions run IDs before running this example. The release helper
requires Python 3.11 or newer.

```sh
tag=vX.Y.Z
windows_run=WINDOWS_RUN_ID
macos_run=MACOS_RUN_ID
linux_run=LINUX_RUN_ID
downloads=$(mktemp -d)

gh run download "$windows_run" -n OpenKJ-Windows-x64-msi -D "$downloads/windows-msi"
gh run download "$windows_run" -n OpenKJ-Windows-x64-portable -D "$downloads/windows-zip"
gh run download "$macos_run" -n OpenKJ-macos-arm64 -D "$downloads/macos"
gh run download "$linux_run" -n OpenKJ-Fedora44-x86_64-portable -D "$downloads/linux-portable"
gh run download "$linux_run" -n OpenKJ-Linux-x86_64-flatpak -D "$downloads/linux"

python3 packaging/prepare_release.py stage --tag "$tag" \
  --artifacts "$downloads" --output "$downloads/release"
ls "$downloads/release"
```

The helper verifies the tag, source commits and package checksums. The output
directory contains the five files to upload and `RELEASE_NOTES.md` with the
source commit and SHA-256 checksums. Build manifests, diagnostic logs and
individual checksum files are available in Actions.

## Publish on GitHub

1. In **Releases**, draft a new release and select the existing tag.
2. Paste the contents of the generated `RELEASE_NOTES.md` into the description.
   Upload these five packages from the staging directory, using the actual
   numeric version in place of `x.y.z`.

   - `openkj-x.y.z-windows-x86_64-installer.msi`
   - `openkj-x.y.z-windows-x86_64-portable.zip`
   - `openkj-x.y.z-macos-applesilicon.dmg`
   - `openkj-x.y.z-linux-x86_64.tar.gz`
   - `openkj-x.y.z-linux-x86_64.flatpak`

3. Review the five uploads and the checksum lines, then publish. For stable
   releases, select **Set as latest release**. For preview builds, select
   **This is a pre-release**.

OpenKJ 4.1.1 is the bridge release. After staging, give the Windows MSI,
macOS DMG, and Linux Flatpak the three legacy names listed in the 4.1.1
release notes. Update the filenames in the generated SHA-256 section to match
the uploads. Renaming keeps the hash values the same. The portable packages
use the regular names. Starting with the release after 4.1.1, publish all five
files using the names shown above.

Platform-only `windows-v*` and `macos-v*` tags still publish a prerelease
through their own workflow, with that platform's packages and inline hashes.
