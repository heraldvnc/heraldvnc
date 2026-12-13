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

The bills of materials are SPDX 2.3 (JSON), written by `sbom.py` in the
Windows build job from the staged bundle: HeraldVNC at its commit, then every
bundled DLL with the Fedora package it comes from (name, version, licence,
package URL) and the checksums of the DLL as shipped, and the MinGW runtime
linked into every program. Their creation time is the commit's, so a rebuild
of the same commit writes the same files.

`SHA256SUMS` is in the format `sha256sum -c` reads. On Windows, compare it
with `Get-FileHash <file> -Algorithm SHA256` in PowerShell.

Release builds come from a tag's CI run (`v*`). Download its
`heraldvnc-release-windows-x64` artifact within 7 days, before it expires.
