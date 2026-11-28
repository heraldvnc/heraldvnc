# Adds what a Forgejo Actions job needs (node for the checkout and artifact
# actions, git) on top of one of the HeraldVNC build images. Built on the
# runner by build-images.sh; never pulled from a registry.
ARG BASE
FROM ${BASE}
ARG HASH
RUN if command -v dnf >/dev/null; then \
      dnf -y install --setopt=install_weak_deps=False nodejs git && dnf clean all; \
    else \
      apt-get update -qq \
      && DEBIAN_FRONTEND=noninteractive apt-get install -y -qq --no-install-recommends \
           nodejs git ca-certificates clang libclang-rt-18-dev >/dev/null \
      && rm -rf /var/lib/apt/lists/*; \
    fi \
    && echo "${HASH}" > /etc/heraldvnc-ci-hash
WORKDIR /work
