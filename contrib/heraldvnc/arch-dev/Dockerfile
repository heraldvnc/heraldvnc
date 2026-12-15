# Throwaway Arch build image for the Wayland server (heraldvnc-w0) and the
# agent with Qt 6 and LayerShellQt, as on CachyOS with Plasma 6. Mount the
# source read-only at /src and a build folder at /build:
#   docker build -t heraldvnc-arch-dev contrib/heraldvnc/arch-dev
# Arch moves fast: build close to when the test machine was last updated,
# or its glibc and Qt may be older than what the binaries want.
FROM archlinux:base-devel
RUN pacman -Syu --noconfirm --needed cmake gettext pixman libjpeg-turbo \
      gnutls nettle gmp pam systemd-libs libxtst libxdamage libxfixes \
      libxrandr libx11 libxext glib2 libpipewire util-linux-libs \
      libxkbcommon wayland wayland-protocols qt6-base qt6-wayland \
      layer-shell-qt fltk ffmpeg \
      && pacman -Scc --noconfirm
