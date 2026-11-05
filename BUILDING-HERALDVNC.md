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

`.github/workflows/heraldvnc.yml` builds a Release bundle on every push to
`main` and `release/**`, on `v*` tags and on pull requests, and runs the unit
tests on a Windows runner. The bundle is kept as the
`heraldvnc-server-windows-x64` artifact. It also builds the Linux servers
(x0vncserver, w0vncserver) and the viewer on Ubuntu and runs their unit tests,
because HeraldVNC changes the code they share with the Windows server, and runs
the agent pipe's fuzz target (`tests/fuzz`) for two minutes. Upstream's own workflows
(`build.yml`, `msvc.yml`) are kept for easy merges but disabled on the
HeraldVNC repository.

## Versions

HeraldVNC has its own version, `HERALDVNC_VERSION` in the top-level
`CMakeLists.txt`. `VERSION` next to it stays upstream's and records the
TigerVNC base, so the server reports e.g. `0.1.0 (based on TigerVNC 1.16.80)`.

- `0.x.y` until the first public release, which will be `1.0.0`.
- Minor (`0.x`): new features or behaviour changes. Patch (`0.x.y`): fixes only.
- Bump `HERALDVNC_VERSION` on `main` right after branching a release, so
  `main` always carries the next version.

## Branches and releases

- `main` is the product. Topic branches (`fix-*` and others) start from `main`
  and are merged back with `--no-ff`. Upstream TigerVNC is merged into `main`
  with `git merge upstream/master`, never rebased, as `main` is published.
- A release starts as `release/x.y`, branched from `main` when it is ready.
  Only fixes go onto a release branch: make them on `main` first and
  cherry-pick them (`git cherry-pick -x`). Upstream merges stay on `main`.
- Tag each release on its release branch as `vx.y.z` (annotated). CI builds
  the tag, and the GitHub release is made from that build.
- Release notes describe what changed for users, in plain terms.
