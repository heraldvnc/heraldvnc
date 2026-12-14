#!/usr/bin/env python3
"""Writes an SPDX 2.3 bill of materials (JSON) for a staged HeraldVNC bundle:
HeraldVNC itself at its commit, every DLL in the bundle that comes from the
build image (the Fedora package that ships it, its version and licence, and
the checksums of the DLL as bundled), and the MinGW runtime that is linked
into every program.

    sbom.py STAGEDIR NAME VERSION COMMIT [OUTFILE]

STAGEDIR is a folder build.sh stages (build/stage, build/viewer-stage). Run
it in the MinGW build image, where rpm knows the packages. The creation time
is SOURCE_DATE_EPOCH when it is set (the commit's time in CI), so the same
commit gives the same file.
"""

import datetime
import hashlib
import json
import os
import re
import subprocess
import sys
import urllib.parse

SYSROOT = "/usr/x86_64-w64-mingw32/sys-root/mingw/bin"
REPO = "https://github.com/heraldvnc/heraldvnc"
# Linked into every program, not bundled as a DLL
STATIC = ["mingw64-crt"]
# Where the License tag of a Fedora package covers more than the DLL that is
# shipped (command-line tools, other libraries of the same source), the
# licence of the shipped DLL itself
SHIPPED_LICENSE = {
    "mingw64-gnutls": "LGPL-2.1-or-later",
    "mingw64-gettext": "LGPL-2.1-or-later",
    "mingw64-libgcc": "GPL-3.0-or-later WITH GCC-exception-3.1",
    "mingw64-libstdc++": "GPL-3.0-or-later WITH GCC-exception-3.1",
    "mingw64-bzip2": "bzip2-1.0.6",
}
# Fedora's build system keeps every build's source package here
KOJI = "https://kojipkgs.fedoraproject.org/packages/%s/%s/%s/src/%s"
# The installers' setup and uninstall programs
INNO_DOCKERFILE = "contrib/heraldvnc/inno/Dockerfile"
RPM_FORMAT = "%{NAME}\t%{VERSION}-%{RELEASE}\t%{ARCH}\t%{LICENSE}\t%{URL}\t%{SOURCERPM}\n"


def rpm(args):
    try:
        out = subprocess.run(["rpm", "-q", "--qf", RPM_FORMAT] + args,
                             capture_output=True, text=True, check=True)
    except (OSError, subprocess.CalledProcessError):
        return None
    name, evr, arch, lic, url, srpm = out.stdout.splitlines()[0].split("\t")
    return {"name": name, "version": evr, "arch": arch, "license": lic,
            "url": url, "srpm": srpm}


def digests(path):
    sha1 = hashlib.sha1()
    sha256 = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            sha1.update(block)
            sha256.update(block)
    return [{"algorithm": "SHA1", "checksumValue": sha1.hexdigest()},
            {"algorithm": "SHA256", "checksumValue": sha256.hexdigest()}]


def koji_url(srpm):
    """Where Fedora keeps the source package NAME-VERSION-RELEASE.src.rpm."""
    nvr = srpm[:-len(".src.rpm")] if srpm.endswith(".src.rpm") else ""
    parts = nvr.rsplit("-", 2)
    if len(parts) != 3:
        return "NOASSERTION"
    return KOJI % (parts[0], parts[1], parts[2], srpm)


def inno_version():
    src = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..",
                       "..", INNO_DOCKERFILE)
    with open(src) as f:
        m = re.search(r"^ARG INNO_VERSION=(\S+)$", f.read(), re.M)
    if not m:
        sys.exit("sbom.py: no INNO_VERSION in " + INNO_DOCKERFILE)
    return m.group(1)


def spdx_id(text):
    return "SPDXRef-" + re.sub(r"[^A-Za-z0-9.-]", "-", text)


def fedora_release():
    try:
        out = subprocess.run(["rpm", "-E", "%fedora"], capture_output=True,
                             text=True, check=True)
        return out.stdout.strip()
    except (OSError, subprocess.CalledProcessError):
        return "unknown"


def main():
    if len(sys.argv) not in (5, 6):
        sys.exit(__doc__)
    stage, name, version, commit = sys.argv[1:5]
    outfile = sys.argv[5] if len(sys.argv) == 6 else None

    epoch = os.environ.get("SOURCE_DATE_EPOCH")
    when = (datetime.datetime.fromtimestamp(int(epoch), datetime.timezone.utc)
            if epoch else datetime.datetime.now(datetime.timezone.utc))
    distro = "fedora-" + fedora_release()

    main_id = spdx_id(name)
    packages = [{
        "SPDXID": main_id,
        "name": name,
        "versionInfo": version,
        "supplier": "Organization: HeraldVNC",
        "downloadLocation": "git+%s@%s" % (REPO, commit),
        "homepage": "https://heraldvnc.com",
        "sourceInfo": "built from commit %s" % commit,
        "filesAnalyzed": False,
        "licenseConcluded": "NOASSERTION",
        "licenseDeclared": "GPL-2.0-or-later",
        "copyrightText": "NOASSERTION",
        "externalRefs": [{
            "referenceCategory": "PACKAGE-MANAGER",
            "referenceType": "purl",
            "referenceLocator": "pkg:github/heraldvnc/heraldvnc@%s" % commit,
        }],
    }]
    relationships = [{"spdxElementId": "SPDXRef-DOCUMENT",
                      "relationshipType": "DESCRIBES",
                      "relatedSpdxElement": main_id}]

    def add(info, relation, filename=None, checksums=None):
        pid = spdx_id("%s-%s" % (info["name"], filename or "static"))
        pkg = {
            "SPDXID": pid,
            "name": info["name"],
            "versionInfo": info["version"],
            "supplier": "Organization: Fedora Project",
            "downloadLocation": koji_url(info["srpm"]),
            "homepage": info["url"] or "NOASSERTION",
            "sourceInfo": "Fedora package %s-%s.%s, from %s; the source is "
                          "also in the release's third-party source archive" % (
                info["name"], info["version"], info["arch"], info["srpm"]),
            "filesAnalyzed": False,
            "licenseConcluded": "NOASSERTION",
            "licenseDeclared": (SHIPPED_LICENSE.get(info["name"]) or
                                info["license"] or "NOASSERTION"),
            "licenseComments": (
                "The licence of the shipped library; the Fedora package's "
                "License tag, which also covers parts not shipped, is: " +
                info["license"]) if info["name"] in SHIPPED_LICENSE else
                "The Fedora package's License tag",
            "copyrightText": "NOASSERTION",
            "externalRefs": [{
                "referenceCategory": "PACKAGE-MANAGER",
                "referenceType": "purl",
                "referenceLocator": "pkg:rpm/fedora/%s@%s?arch=%s&distro=%s" % (
                    urllib.parse.quote(info["name"], safe=""), info["version"],
                    info["arch"], distro),
            }],
        }
        if filename:
            pkg["packageFileName"] = filename
            pkg["checksums"] = checksums
        packages.append(pkg)
        refs.update(re.findall(r"LicenseRef-[A-Za-z0-9.-]+",
                               pkg["licenseDeclared"]))
        relationships.append({"spdxElementId": main_id,
                              "relationshipType": relation,
                              "relatedSpdxElement": pid})

    refs = set()
    missing = []
    for dll in sorted(f for f in os.listdir(stage) if f.lower().endswith(".dll")):
        info = rpm(["-f", os.path.join(SYSROOT, dll)])
        if info:
            add(info, "CONTAINS", dll, digests(os.path.join(stage, dll)))
        elif not os.path.exists(os.path.join(SYSROOT, dll)):
            continue  # one of HeraldVNC's own (wm_hooks.dll)
        else:
            missing.append(dll)
    if missing:
        sys.exit("sbom.py: no package owns " + ", ".join(missing))
    for pkg in STATIC:
        info = rpm([pkg])
        if not info:
            sys.exit("sbom.py: %s is not installed" % pkg)
        add(info, "STATIC_LINK")

    # Inno Setup: its setup and uninstall programs are in the installer
    inno = inno_version()
    inno_id = spdx_id("InnoSetup-" + inno)
    packages.append({
        "SPDXID": inno_id,
        "name": "Inno Setup",
        "versionInfo": inno,
        "supplier": "Person: Jordan Russell",
        "downloadLocation":
            "https://github.com/jrsoftware/issrc/releases/download/is-%s/"
            "innosetup-%s.exe" % (inno.replace(".", "_"), inno),
        "homepage": "https://jrsoftware.org/isinfo.php",
        "filesAnalyzed": False,
        "licenseConcluded": "NOASSERTION",
        "licenseDeclared": "LicenseRef-InnoSetup",
        "copyrightText": "Copyright (C) 1997-2026 Jordan Russell. Portions "
                         "Copyright (C) 2000-2026 Martijn Laan.",
        "comment": "Only in the installer: its setup and uninstall programs.",
    })
    relationships.append({"spdxElementId": main_id,
                          "relationshipType": "CONTAINS",
                          "relatedSpdxElement": inno_id})

    doc = {
        "spdxVersion": "SPDX-2.3",
        "dataLicense": "CC0-1.0",
        "SPDXID": "SPDXRef-DOCUMENT",
        "name": "%s-%s" % (name, version),
        "documentNamespace": "https://heraldvnc.com/spdx/%s-%s-%s" % (
            name, version, commit),
        "creationInfo": {
            "created": when.strftime("%Y-%m-%dT%H:%M:%SZ"),
            "creators": ["Organization: HeraldVNC",
                         "Tool: heraldvnc-sbom.py"],
        },
        "packages": packages,
        "relationships": relationships,
    }
    # Fedora's own licence names, used in its License tags, and Inno Setup's
    # licence, which has no SPDX identifier
    extracted = [{
        "licenseId": ref,
        "name": ref,
        "extractedText": "Defined by the Fedora Project's licence list.",
        "seeAlsos": ["https://docs.fedoraproject.org/en-US/legal/"],
    } for ref in sorted(refs)]
    with open(os.path.join(os.path.dirname(os.path.abspath(__file__)),
                           "licenses", "InnoSetup.txt")) as f:
        extracted.append({
            "licenseId": "LicenseRef-InnoSetup",
            "name": "Inno Setup License",
            "extractedText": f.read(),
            "seeAlsos": ["https://jrsoftware.org/isinfo.php"],
        })
    doc["hasExtractedLicensingInfos"] = extracted
    text = json.dumps(doc, indent=2) + "\n"
    if outfile:
        with open(outfile, "w") as f:
            f.write(text)
    else:
        sys.stdout.write(text)


if __name__ == "__main__":
    main()
