FROM ubuntu:24.04
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update -qq && apt-get install -y -qq cmake g++ make ninja-build gettext appstream \
 libfltk1.3-dev fluid libpixman-1-dev libjpeg-turbo8-dev libgnutls28-dev nettle-dev libgmp-dev \
 libxtst-dev libxdamage-dev libxfixes-dev libxrandr-dev libpam-dev libsystemd-dev libpwquality-dev \
 libavcodec-dev libavutil-dev libswscale-dev libpulse-dev uuid-dev libglib2.0-dev libpipewire-0.3-dev \
 libwayland-dev libxkbcommon-dev libgtest-dev qt6-base-dev qtbase5-dev libx11-dev >/dev/null && rm -rf /var/lib/apt/lists/*
