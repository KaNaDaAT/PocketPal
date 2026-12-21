# Releasing

Releases are built by GitHub Actions ([release.yml](../.github/workflows/release.yml)) when a
tag that starts with `v` is pushed. Versions follow semantic versioning: `v1.0.0`, then `v1.0.1`
for fixes and `v1.1.0` for new features.

## Steps

1. Write the release notes in `.github/releases/<tag>.md`, for example
   `.github/releases/v1.1.0.md`. The first line is the title, `# PocketPal v1.1`, and the rest is
   the text of the release page. Without the file, the release gets a list of the commits since
   the last tag.
2. Commit everything for the release and push it to `main`.
3. Tag and push the tag:

   ```powershell
   git tag v1.1.0
   ```

   ```powershell
   git push origin v1.1.0
   ```

4. Watch the run under Actions. It takes about 15 minutes. When it is green, the release is on
   the Releases page.

## What the workflow does

| Job | Runs on | Does |
|---|---|---|
| studio | Windows | Runs the Pal Studio tests, builds `PalStudio.exe` with `build-exe.ps1`, zips `dist`, and builds the default packs image |
| firmware | ESP-IDF 6.0.3 container | Builds the firmware with the tag as its version and merges bootloader, partition table and app into one file for new boards |
| release | Linux | Creates the GitHub release with the notes and the four files |

The release files:

| File | What |
|---|---|
| `PalStudio-<tag>-windows.zip` | `PalStudio.exe` with the default packs, the example pictures and the guide |
| `pocketpal-firmware-<tag>.bin` | Bootloader, partition table and app in one file, flashed at `0x0` to set up a board. Clears the saved pet (NVS), leaves the packs alone |
| `pocketpal-app-<tag>.bin` | The app alone, flashed at `0x10000` to update a board. Keeps the saved pet and the packs |
| `pocketpal-packs-<tag>.bin` | The default packs as an image of the `assets` partition, flashed at `0x410000` |

## A failed run

Fix the problem on `main`, then move the tag to the fixed commit and push it again. This
rebuilds the release:

```powershell
git tag -f v1.1.0
```

```powershell
git push -f origin v1.1.0
```

If a release was already created for the tag, delete it on the Releases page first (keep the
tag), or the release job fails because it exists.

Every push to `main` and every pull request also runs [ci.yml](../.github/workflows/ci.yml): the
Pal Studio tests and a firmware build, so a release tag starts from a commit that builds.
