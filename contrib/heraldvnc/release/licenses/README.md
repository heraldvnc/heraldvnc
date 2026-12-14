License texts that `notices.py` ships for libraries whose Fedora package
installs none. Each is copied unchanged from the upstream source in Fedora's
source package:

| File | From |
|---|---|
| `zlib.txt` | `LICENSE` in `zlib-1.3.2.tar.xz`, `mingw-zlib-1.3.2-1.fc44.src.rpm` |
| `bzip2.txt` | `LICENSE` in `bzip2-1.0.8.tar.gz`, `mingw-bzip2-1.0.8-17.fc44.src.rpm` |

When the build image moves to a newer version of one of these, compare the
new source's license file and update the copy.
