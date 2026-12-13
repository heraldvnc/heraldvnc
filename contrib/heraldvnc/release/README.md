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
| `SHA256SUMS` | the SHA-256 of each file above |
| `SHA256SUMS.sig` | its signature, added when the release is signed (below) |

The bills of materials are SPDX 2.3 (JSON), written by `sbom.py` in the
Windows build job from the staged bundle: HeraldVNC at its commit, then every
bundled DLL with the Fedora package it comes from (name, version, licence,
package URL) and the checksums of the DLL as shipped, and the MinGW runtime
linked into every program. Their creation time is the commit's, so a rebuild
of the same commit writes the same files.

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
