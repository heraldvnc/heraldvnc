# CentOS 7 build image (its mirrors are gone: everything from the vault).
# Newer GCC from the devtoolset; EPEL for cmake3. Qt is 4.8 (qt-devel).
FROM centos:7
RUN sed -i 's|^mirrorlist=|#mirrorlist=|; s|^#[[:space:]]*baseurl=http://mirror.centos.org/centos/[^/]*|baseurl=https://archive.kernel.org/centos-vault/7.9.2009|' /etc/yum.repos.d/CentOS-*.repo && \
    yum -y -q install centos-release-scl epel-release && \
    sed -i 's|^mirrorlist=|#mirrorlist=|; s|^#[[:space:]]*baseurl=http://mirror.centos.org/centos/[^/]*|baseurl=https://archive.kernel.org/centos-vault/7.9.2009|' /etc/yum.repos.d/CentOS-*.repo && \
    sed -i 's|^metalink=|#metalink=|; s|^#baseurl=http://[^/]*/pub|baseurl=http://archives.fedoraproject.org/pub/archive|' /etc/yum.repos.d/epel*.repo && \
    yum -y -q install devtoolset-11-gcc-c++ devtoolset-11-make cmake3 make gettext qt-devel \
      libX11-devel libXtst-devel libXdamage-devel libXfixes-devel libXrandr-devel libXext-devel \
      pixman-devel libjpeg-turbo-devel zlib-devel which && yum clean all
