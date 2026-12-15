# Release files

Forgejo CI (`.forgejo/workflows/heraldvnc.yml`) collects every file a
Windows release publishes in the artifact `heraldvnc-release-windows-x64`:

| File | What it is |
|---|---|
| `heraldvnc-server-<version>.exe` | the server's installer |
| `heraldvnc-viewer-<version>.exe` | the Viewer's installer |
| `heraldvnc-viewer-<version>.zip` | the Viewer, to run without installing |
| `heraldvnc-server-<version>.spdx.json` | the server's bill of materials |
| `heraldvnc-viewer-<version>.spdx.json` | the Viewer's bill of materials |
| `heraldvnc-<version>-third-party-source.tar` | the source of the third-party libraries (tags, release and `ci-*` branches only) |
| `SHA256SUMS` | the SHA-256 of each file above |
| `SHA256SUMS.sig` | its signature, added when the release is signed (below) |

The bills of materials are SPDX 2.3 (JSON), written by `sbom.py` in the
Windows build job from the staged bundle: HeraldVNC at its commit, then every
bundled DLL with the Fedora package it comes from (name, version, licence,
package URL) and the checksums of the DLL as shipped, and the MinGW runtime
linked into every program, and Inno Setup, whose setup and uninstall
programs are in the installers. A library's licence is that of the DLL as
shipped, where Fedora's License tag also covers parts that aren't shipped,
and its download location is its source package on Fedora's build system
(Koji). Their creation time is the commit's, so a rebuild of the same commit
writes the same files.

## Third-party notices and source

The downloads contain Fedora's MinGW builds of GnuTLS, Nettle, GMP, FLTK and
other libraries, several under the GNU GPL or LGPL. Their licenses ask whoever
distributes them to include their notices and license texts and to offer their
complete source from the same place:

- `notices.py` (run by `mingw/build.sh`) writes `THIRD-PARTY-NOTICES.txt` and
  a `licenses` folder into both staged bundles, so both installers and the
  Viewer zip carry them: every bundled DLL with its version, the license
  HeraldVNC uses it under, the license texts from its Fedora package (or from
  `licenses/` here, for the few packages that install none), its source
  package, and the notices of code inside HeraldVNC's own programs that isn't
  under the GPL. The build stops when a bundled DLL has no entry, so add one
  to `PACKAGES` in `notices.py` for each new dependency.
  `inno/build-installer.sh` adds Inno Setup's license.
- `third-party-source.sh` (in the Windows build job, for tags, release
  branches and `ci-*` branches) puts the Fedora source package of every
  bundled DLL and of the MinGW runtime into `heraldvnc-<version>-third-party-source.tar`, fetched
  with dnf (signature checked) in the image that built them, or from Koji
  when the mirrors have moved on. It is published with the release, and
  `SHA256SUMS` covers it. Keep each release's tar available for at least
  three years after that release's last download.

`SHA256SUMS` is in the format `sha256sum -c` reads. On Windows, compare it
with `Get-FileHash <file> -Algorithm SHA256` in PowerShell.

## Signing a release

`SHA256SUMS` is signed with the HeraldVNC release key (Ed25519, `ssh-keygen -Y`,
namespace `file`, signer `HeraldVNC-release`). Its public half is
`allowed_signers` here and in the top-level README. The private key never goes
near CI: it stays offline with the release manager, passphrase-protected.

1. Release builds come from a release tag's CI run (`heraldvnc-x.y.z`).
   Download its `heraldvnc-release-windows-x64` artifact within 7 days,
   before it expires, and unpack it into an empty folder.
2. `sh sign.sh FOLDER [KEY]`: checks every file against `SHA256SUMS` (and that
   nothing unlisted is in the folder), asks for the key's passphrase, writes
   `SHA256SUMS.sig` and checks it against `allowed_signers`.
3. Publish every file in the folder, `SHA256SUMS.sig` included.

Anyone can check a release with `allowed_signers` (see `doc/INSTALL-WINDOWS.md`):

    ssh-keygen -Y verify -f allowed_signers -I HeraldVNC-release -n file \
      -s SHA256SUMS.sig < SHA256SUMS
