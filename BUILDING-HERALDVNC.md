# Building and releasing HeraldVNC

This covers the HeraldVNC Windows server. The upstream TigerVNC build notes
are in [`BUILDING.txt`](BUILDING.txt).

## Build

The Windows server is cross-compiled with MinGW-w64 in a container, the same
way CI does it:

```sh
docker build -t heraldvnc-mingw contrib/heraldvnc/mingw
mkdir -p ../build-win
docker run --rm -u "$(id -u):$(id -g)" \
  -v "$PWD:/work/src:ro" -v "$PWD/../build-win:/work/build" \
  heraldvnc-mingw build.sh Debug    # or Release
```

The runnable bundle (`heraldvnc-server.exe`, `heraldvnc-config.exe`,
`wm_hooks.dll` and the DLLs they need) lands in `build-win/stage`, and the
unit tests with their DLLs in `build-win/test-bin`. Run the tests on Windows,
or under Wine with `WINEDLLOVERRIDES="mscoree,mshtml="`.

## CI

The main CI is `.forgejo/workflows/heraldvnc.yml`. On every push to `main` and
`release/**`, on release tags and on pull requests it builds a Release bundle of
the Windows server and the Viewer, both installers, and the release files with
their checksums and bills of materials (the `heraldvnc-release-windows-x64`
artifact, see [`contrib/heraldvnc/release/README.md`](contrib/heraldvnc/release/README.md)).
It runs the Windows unit tests under Wine, builds the Linux servers
(`heraldvnc-x0`, `heraldvnc-w0`) and the viewer and runs their unit tests, because
HeraldVNC changes the code they share with the Windows server, and runs the
fuzz targets (`tests/fuzz`) for a few minutes each; `fuzz-nightly.yml` runs
them for longer every night.

`.github/workflows/heraldvnc.yml` does only what needs real Windows or
Microsoft's compiler: the MSVC build, the installer engine's checks and the
unit tests built with MSVC. Upstream's own workflows (`build.yml`, `msvc.yml`)
are kept for easy merges but disabled on the HeraldVNC repository.

## Versions

HeraldVNC has its own version, `HERALDVNC_VERSION` in the top-level
`CMakeLists.txt`. `VERSION` next to it stays upstream's and records the
TigerVNC base, so the server reports e.g. `1.0.0 (based on TigerVNC 1.16.80)`.

- `0.x.y` was used before the first public release, `1.0.0`.
- Minor (`1.x`): new features or behavior changes. Patch (`1.x.y`): fixes only.
- Bump `HERALDVNC_VERSION` on `main` right after branching a release, so
  `main` always carries the next version.

## Branches and releases

- `main` is the product. Topic branches (`fix-*` and others) start from `main`
  and are merged back with `--no-ff`. Upstream TigerVNC is merged into `main`
  with `git merge upstream/master`, never rebased, as `main` is published.
  Upstream's `AI_POLICY.md`, TigerVNC's policy for contributions to TigerVNC,
  isn't part of HeraldVNC: if a merge brings a change to it, remove it again.
- A release starts as `release/x.y`, branched from `main` when it is ready.
  Only fixes go onto a release branch: make them on `main` first and
  cherry-pick them (`git cherry-pick -x`). Upstream merges stay on `main`.
- Tag each release on its release branch as `heraldvnc-x.y.z` (annotated).
  Not `vx.y.z`: those are upstream TigerVNC's tags, which come with every
  merge of upstream, and its `v1.0.0` to `v1.16.x` would clash. CI builds
  the tag, and the GitHub release is made from that build's release files,
  signed as [`contrib/heraldvnc/release/README.md`](contrib/heraldvnc/release/README.md)
  describes.
- Release notes describe what changed for users, in plain terms.
- Copyright lines: a new HeraldVNC file starts with `/* Copyright 2026 Mike Brady`
  (the current year) and the GPL-2.0-or-later notice. When a change is made to
  one of TigerVNC's files, add ` * Copyright 2026 Mike Brady` under its other
  copyright lines, once per file and year, as the GPL asks of changed files;
  keep every existing line.
