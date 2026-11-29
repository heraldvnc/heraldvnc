CI on the private Forgejo server (`.forgejo/workflows/heraldvnc.yml`), run by
the `ci-runner` VM. Its jobs run in containers without Docker access, so they
can't build their own images. They run in three images built on the runner
instead:

| Image | Built from | Jobs |
|---|---|---|
| `heraldvnc-ci-mingw:local` | `mingw/Dockerfile` | Windows server build |
| `heraldvnc-ci-inno:local` | `inno/Dockerfile` | Windows installer, Windows unit tests under Wine (`wine-tests.sh`) |
| `heraldvnc-ci-linux:local` | `linux-dev/Dockerfile` | Linux build and unit tests, fuzzing |

`ci/Dockerfile` adds node and git on top of each (and clang for the fuzzer on
the Linux one). Each image records `images-hash.sh` of the Dockerfiles, and
every job checks it first: after a change to any of those Dockerfiles, the
jobs fail until the images are rebuilt on ci-runner from that commit:

    sudo sh contrib/heraldvnc/ci/build-images.sh

The jobs run this checkout's `build.sh` and `build-installer.sh`, so changes to
those need no rebuild.

Not run here yet, because they need a real Windows machine: the installer
engine checks and the MSVC build. They stay in
`.github/workflows/`, which Forgejo ignores while `.forgejo/workflows/` exists.
