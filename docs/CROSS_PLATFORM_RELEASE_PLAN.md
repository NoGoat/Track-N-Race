# Build Track N Race from one PC

## Release experience

Start one manual GitHub Actions run from Windows. Select the reviewed branch or tag and enter a version such as `1.8.0`. Every job checks out the same commit. You can turn off your PC while [GitHub-hosted runners](https://docs.github.com/en/actions/concepts/runners/github-hosted-runners) build the packages.

When the run succeeds, use one local PowerShell command to collect the run by ID, verify it, sign Android and prepare `release/<version>/`. Review the summary before publishing once with the existing publisher. Keep the Android keystore, update signing key and publishing credentials on your PC. No second desktop or always-on build server is required.

## 1. Prove clean builds

Add a manual workflow at `.github/workflows/build-release.yml`. Validate the version as three numeric components before invoking scripts. Pass it through an environment variable. Use read-only repository access, pinned actions and explicit runner OS versions and architectures. Run these jobs in parallel and let successful jobs finish if another fails.

| Job | Existing entry point or proposed invocation | Expected output |
| --- | --- | --- |
| Windows x64 | `./build-release-windows.ps1 -VersionNumber $env:VERSION -Components Electron,Qt,Minimal` in PowerShell | Electron and Qt installers with ZIPs, Minimal ZIP |
| Linux x64 | `bash build-release-linux.sh "$VERSION"` | Three AppImages and Electron and Qt ZIPs |
| macOS Intel and Apple silicon, one job each | `bash build-release-macos.sh "$VERSION"` | Electron and Minimal DMGs plus Electron ZIP per architecture |
| Android on Linux | Gradle wrapper in `android_frontend` with `:app:assembleRelease`, `-PtnrVersionName` and `-PtnrVersionCode` | One unsigned universal APK for local signing |

This covers the existing product combinations and proposes both Mac architectures. The current macOS release script has no Qt target. Treat a Qt Mac port as separate work.

Start with the Windows and Linux Qt builds because they depend on a separately built KDE Breeze stack. Run once without caches before enabling them.

- **Desktop** — Pin a compatible Node version meeting the Electron minimum of 22.12.0. Run `npm ci` in `electron-frontend`. Install CMake and the native compiler. Keep the native bridge enabled and verify its architecture inside each package.
- **Windows** — Install MSVC, matching Qt MSVC libraries, NSIS and the gettext/iconv runtime. Build `qt_frontend/breeze_stack` against that Qt. Set `QT_PREFIX` and pass the actual runtime directory through the installer wrapper instead of assuming the developer's vcpkg path. Pass all three component names to avoid the prompt.
- **Linux** — Choose the oldest supported distribution that satisfies Qt and compiler requirements. Install Qt development tools, Wayland dependencies, ZIP and AppImage packaging tools. Build Breeze against the same Qt. Pin and checksum the linuxdeploy downloads currently using continuous releases. Test the AppImages on a clean system without the build dependencies.
- **macOS** — Use native Intel and ARM runners with Xcode tools. Check both app binaries and their bundled native libraries. Keep existing unsuffixed Intel filenames and append `-arm64` before each ARM file extension, including the ZIP. Check the updater requests the matching architecture. The publisher defaults unsuffixed files to x64. If Developer ID signing and notarization are required, perform those on the Mac runners with restricted credentials before packaging the final ZIPs. Update manifest signing is separate.
- **Android** — Install JDK 21, SDK 37, NDK 27.0.12077973 and CMake 3.22.1. Reuse the signed APK script's version calculation and bounds. Check that the version code increases. Leave signing properties unset and reject a debug-signed APK. Extract the local signing and verification steps into a helper that accepts an already built APK. Keep the existing local build scripts working.

Cache dependencies and the Breeze install by OS, architecture, compiler, Qt version and dependency inputs. Never cache the release directory or signing material. Run full packaging on demand to limit runner usage.

## 2. Collect and verify one release

Each job uploads only its expected files plus a separate inventory with commit, version, architecture, filenames, sizes and SHA-256 hashes. Give each upload a unique platform and architecture name. Preserve the existing Linux ZIP contents and executable permissions. A final job checks all inventories against an explicit expected file list and prepares one downloadable bundle. Reject duplicate names, missing files, stale versions and mixed commits. A failed run must never publish.

Add `tools/collect-release.ps1 -RunId <id> -Version <version>` as the local entry point. Use GitHub CLI to verify the repository, workflow, successful status and expected source commit before downloading to a fresh temporary directory. Verify hashes before assembling the release. Refuse to overwrite an existing release. Keep build inventories outside the publish directory.

Align the APK if needed, sign with the existing Android release key, verify with apksigner and compare the certificate fingerprint against the known release certificate. Write `Track-N-Race-Android.apk` and its SHA-256 sidecar. With both Mac architectures the final folder should contain 17 distributable files plus the APK checksum before manifest generation. Show the version, commit and complete package list.

## 3. Rehearse, then publish

1. Run a build from a clean commit with empty caches. Repeat with warm caches and compare the file lists. Simulate one missing package and confirm collection stops. Retry failed jobs for the same commit and revalidate the whole set.
2. Check each package opens, loads its native dependencies and can read a sample recording where supported. Verify Android installs over the previous signed version. Test update selection for both Mac architectures and each desktop product.
3. Use `node publish-release.mjs publish <version> --local --no-github` with the local Worker to rehearse. Inspect all manifest entries, verify signatures and test downloads. Keep rehearsal output separate from production.
4. For a fresh version, run `node publish-release.mjs publish <version>` once from Windows. The publisher merges previous R2 entries, so stop and inspect any existing version before retrying a partial upload. Confirm the GitHub draft and R2 files match the verified inventory.
5. Run `node publish-release.mjs promote <version> staging`. Test an upgrade from the previous release. Publish the GitHub draft and run `node publish-release.mjs promote <version> stable` only after review. If problems appear, point stable back to the last good version to stop offering the bad update. Already upgraded clients may need a higher-version fix.

Keep the local build scripts as a fallback. The first milestone is a complete downloadable build with no publishing access. The second is collection and local signing. The final milestone is a successful staging upgrade without rebuilding any package.
