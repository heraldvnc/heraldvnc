FROM oraclelinux:9
RUN dnf -y -q install dnf-plugins-core >/dev/null && dnf config-manager --set-enabled ol9_codeready_builder && \
    dnf -y -q install gcc-c++ make cmake gettext pixman-devel libjpeg-turbo-devel gnutls-devel nettle-devel gmp-devel \
      libXtst-devel libXdamage-devel libXfixes-devel libXrandr-devel libX11-devel libXext-devel pam-devel systemd-devel \
      libpwquality-devel libuuid-devel glib2-devel qt5-qtbase-devel qt5-qtbase-gui findutils which >/dev/null 2>&1; \
    dnf clean all >/dev/null; rpm -q qt5-qtbase-devel gnutls-devel cmake | tail -3
