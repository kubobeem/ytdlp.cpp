# Packaging

Status as of v0.1.4: **none of the channels below is live.** The only
package-manager path that exists today is the winget manifest in
`packaging/winget/` (submission to microsoft/winget-pkgs is still a
manual PR), plus the `install.sh` / `install.ps1` one-liners and the
GitHub Release assets (linux-x86_64 / linux-arm64 tar.gz,
windows-x86_64 zip; there is no macOS asset). Do not document
`brew install`, `scoop install`, `choco install` or an AUR package
as available until the corresponding submission below has actually
been accepted/published.

These are templates kept in-tree so a release bump is a mechanical
edit. `scripts/update-packaging-manifests.sh VERSION SHA256` bumps
the Scoop and Chocolatey templates from the windows zip hash in the
release `SHA256SUMS` (winget has its own
`scripts/update-winget-manifest.sh`).

| Channel | Template | State | What publishing takes |
|---|---|---|---|
| Scoop (Windows) | `scoop/ytdlp-cpp.json` | Complete for v0.1.4 (real zip hash) | Own bucket repo `kubobeem/scoop-bucket` with this file under `bucket/`, or a PR to ScoopInstaller/Extras. Users then run `scoop bucket add kubobeem https://github.com/kubobeem/scoop-bucket` + `scoop install ytdlp-cpp`. `checkver`/`autoupdate` in the manifest let Scoop's excavator bump it from GitHub Releases + `SHA256SUMS`. |
| AUR (Arch) | `aur/PKGBUILD` | Source build; `sha256sums` is a placeholder | AUR account + SSH key, clone `ssh://aur@aur.archlinux.org/ytdlp-cpp.git`, copy PKGBUILD, run `updpkgsums` (fills the source-tarball hash), `makepkg --printsrcinfo > .SRCINFO`, build-test with `makepkg -si`, push. A `-bin` variant from the linux tar.gz is possible later; its hash must come from the release `SHA256SUMS`. |
| Homebrew (macOS/Linux) | `homebrew/ytdlp-cpp.rb` | Source build (no macOS release asset exists); `sha256` is a placeholder | Own tap repo `kubobeem/homebrew-tap` with this file under `Formula/`, fill `sha256` from the source tarball (`brew fetch --build-from-source` prints it, or `curl -L <url> \| shasum -a 256`), `brew install --build-from-source kubobeem/tap/ytdlp-cpp` to test. homebrew-core additionally requires notability criteria this project does not meet yet; do not submit there. |
| Chocolatey (Windows) | `chocolatey/` | Complete for v0.1.4 (real zip hash) | Chocolatey account, `choco pack` + `choco push`, then moderation review. Deferred on purpose: winget + Scoop already cover Windows, and Chocolatey adds a moderated third channel to keep in sync. Publish only if users ask. |

Assessed and not templated:

- **nixpkgs / Nix flake**: a flake in this repo would work without
  any external submission, but it is a build-system addition, not a
  package-manager template; do it as its own change if wanted.
- **Debian/RPM (apt/dnf repos)**: needs hosted signed repositories
  or distro submission; the tar.gz + install one-liner cover Linux
  until there is demand. Local .deb/.rpm generation via CPack and
  distro templates exist (see "Linux packaging" above); publishing
  them as release assets or a hosted repo is a separate decision.
- **Flatpak / Snap**: poor fit for a CLI that shells out to ffmpeg
  and reads browser cookie stores (sandboxing fights both).

Notes for whoever publishes:

- The windows zip is flat (`ytdlp-cpp.exe` + DLLs side by side), so
  Scoop/Chocolatey must keep the whole zip contents together; only
  the exe gets a shim.
- ffmpeg is a runtime recommendation (merging/extraction), never a
  hard dependency: Scoop `suggest`, AUR `optdepends`, Homebrew
  caveat.
- Source builds need CMake + OpenSSL headers; libcurl is dlopen'ed
  at runtime (curl CLI fallback), so it is a runtime dependency
  where the platform does not ship it.
- Bump order per release: publish Release -> winget script ->
  `update-packaging-manifests.sh` -> copy templates to the
  bucket/tap/AUR repos. The placeholder hashes in the Homebrew/AUR
  templates are intentional: they must be filled from the actual
  source tarball at publish time, never guessed.

## Linux packaging

## Quick binary packages (CPack)

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target ytdlp-cpp
(cd build && cpack -G DEB)   # or: cpack -G RPM
```

Only the `ytdlp-cpp` target is needed: the default target also
builds 149 test binaries and `bench_aes`, none of which are
installed. `cmake --install build --prefix /usr` (honouring
`DESTDIR`) installs exactly `bin/ytdlp-cpp` plus `LICENSE` and
`README.md` under the doc dir. The static `ytdlp_cpp` library
and its headers are deliberately not installed: there is no
stable ABI/API promise yet, so distro packages ship the CLI only.

Runtime dependencies are derived, not hard-coded: DEB uses
`dpkg-shlibdeps` (`CPACK_DEBIAN_PACKAGE_SHLIBDEPS`), RPM uses
autoreq. That covers OpenSSL (`libcrypto`, the only link-time
dependency). `libcurl` is dlopened at runtime and `ffmpeg` /
the `curl` command are external tools, so all three are
Recommends/optdepends, never hard Depends.

## Distro templates

| Route | Files | Build |
|---|---|---|
| Debian/Ubuntu | `debian/` | copy to `./debian`, then `dpkg-buildpackage -us -uc -b` |
| Fedora/RHEL | `rpm/ytdlp-cpp.spec` | `rpmbuild -ba packaging/rpm/ytdlp-cpp.spec` |
| Arch/AUR | `aur/PKGBUILD` | `cd packaging/aur && makepkg -si` |

Before first use, replace the `TODO@example.invalid`
maintainer placeholder (Debian `control`/`changelog`, RPM spec,
Arch `PKGBUILD`) and fill in the Arch `sha256sums` (currently a
placeholder) from the published release tarball. The spec/PKGBUILD
`Source` URLs assume the GitHub tag archive
`v<version>.tar.gz`; if the tar-distribution work publishes a
differently named asset, update those two lines only.

## Version bump checklist

`PROJECT_VERSION` in `CMakeLists.txt` is the source of truth
for the binary and CPack. Also bump, in the same commit:
`debian/changelog`, `rpm/ytdlp-cpp.spec` (`Version:`),
`aur/PKGBUILD` (`pkgver=`, reset `pkgrel=1`), the `winget/`
manifests, and the Scoop/Chocolatey/Homebrew templates
(`scripts/update-packaging-manifests.sh` bumps Scoop/Chocolatey
from the windows zip hash; Homebrew/AUR hashes are filled from
the source tarball at publish time).
