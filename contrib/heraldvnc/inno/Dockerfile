# Builds the HeraldVNC Windows installer: Inno Setup under Wine (D74).
# docker build -t heraldvnc-inno src/contrib/heraldvnc/inno
# docker run --rm -u $(id -u):$(id -g) -v $PWD/src:/work/src:ro \
#   -v $PWD/build-win:/work/build -v $PWD/out:/out heraldvnc-inno \
#   build-installer.sh /work/build/stage /out [x.y.z] [build-label]
FROM fedora:44
RUN dnf -y install --setopt=install_weak_deps=False \
      wine-core wine-common xorg-x11-server-Xvfb curl cabextract \
    && dnf clean all

# Inno Setup, from the author's GitHub release, checked against its
# published SHA-256 (the one GitHub shows for the asset)
ARG INNO_VERSION=6.7.4
ARG INNO_SHA256=a549929319f9120716677c685535ca4671e4b937b5fdc87e2585f32d8eb30e8c
ENV WINEPREFIX=/opt/wineprefix WINEDEBUG=-all \
    WINEDLLOVERRIDES="mscoree,mshtml=" WINEARCH=win64
RUN curl -fsSL -o /tmp/is.exe \
      https://github.com/jrsoftware/issrc/releases/download/is-${INNO_VERSION//./_}/innosetup-${INNO_VERSION}.exe \
    && echo "${INNO_SHA256}  /tmp/is.exe" | sha256sum -c - \
    && xvfb-run -a sh -c 'wineboot -i; wine /tmp/is.exe /VERYSILENT /SUPPRESSMSGBOXES /NORESTART /SP- /DIR=C:\\InnoSetup; wineserver -w' \
    && rm /tmp/is.exe \
    && test -f /opt/wineprefix/drive_c/InnoSetup/ISCC.exe

COPY build-installer.sh /usr/local/bin/build-installer.sh
RUN chmod +x /usr/local/bin/build-installer.sh
WORKDIR /work
