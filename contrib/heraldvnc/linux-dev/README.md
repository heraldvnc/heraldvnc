Throwaway Linux build image (Ubuntu 24.04, Qt 5 and 6 for heraldvnc-agent):
`docker build -t heraldvnc-linux-dev src/contrib/heraldvnc/linux-dev`, then
mount the source read-only at /src and a build folder at /build.
The `ol9-dev` image does the same on Oracle Linux 9 (glibc 2.34, Qt 5.15),
whose binaries run on the OL 9 test machines. The `arch-dev` image builds
heraldvnc-w0 and the agent with Qt 6 and LayerShellQt, as on CachyOS
(Plasma 6, Wayland).
