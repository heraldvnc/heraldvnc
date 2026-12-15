#!/usr/bin/env python3
"""Writes THIRD-PARTY-NOTICES.txt and the licenses folder into a staged
HeraldVNC bundle: every DLL the bundle carries from the build image, with
its version, the license HeraldVNC uses it under, that license's text (from
the Fedora package, or from licenses/ here where the package installs none)
and the source package it was built from; the notices of code inside
HeraldVNC's own programs that isn't under the GPL; and Inno Setup, which
makes the installers.

    notices.py STAGEDIR server|viewer VERSION SRCDIR

Run it in the MinGW build image, where rpm knows the packages (build.sh does,
for build/stage and build/viewer-stage). It stops with an error when a DLL in
the bundle has no entry in PACKAGES below, so a new dependency can't ship
without its notice.
"""

import os
import re
import shutil
import textwrap
import subprocess
import sys

SYSROOT = "/usr/x86_64-w64-mingw32/sys-root/mingw/bin"
RELEASES = "https://github.com/heraldvnc/heraldvnc/releases/tag/heraldvnc-%s"
HERE = os.path.dirname(os.path.abspath(__file__))

GPL2 = "the GNU General Public License, version 2 or later"
LGPL21 = "the GNU Lesser General Public License, version 2.1 or later"

# Fedora package -> what it is, the license HeraldVNC uses it under (where
# the package offers a choice, the option compatible with HeraldVNC's
# GPL-2.0-or-later), and which of its license files to ship. "texts" names
# files the package installs (rpm -qL); "own" names files in licenses/ here,
# for packages that install none; "same" points at another entry's texts.
PACKAGES = {
    "mingw64-gnutls": {
        "name": "GnuTLS", "license": LGPL21,
        "texts": ["COPYING.LESSERv2"]},
    "mingw64-nettle": {
        "name": "Nettle",
        "license": GPL2 + " (it is offered under a choice of two licenses)",
        "gpl": True},
    "mingw64-gmp": {
        "name": "GNU MP (GMP)",
        "license": GPL2 + " (it is offered under a choice of two licenses)",
        "gpl": True},
    "mingw64-libtasn1": {
        "name": "libtasn1", "license": LGPL21,
        "texts": ["COPYING.LESSERv2"]},
    "mingw64-gettext": {
        "name": "libintl, from GNU gettext", "license": LGPL21,
        "same": "mingw64-gnutls"},
    "mingw64-libgcc": {
        "name": "GCC runtime library (libgcc)",
        "license": "the GNU General Public License, version 3 or later, with "
                   "the GCC Runtime Library Exception, version 3.1",
        "texts": ["COPYING3", "COPYING.RUNTIME"]},
    "mingw64-libstdc++": {
        "name": "GCC C++ standard library (libstdc++)",
        "license": "the GNU General Public License, version 3 or later, with "
                   "the GCC Runtime Library Exception, version 3.1",
        "same": "mingw64-libgcc"},
    "mingw64-winpthreads": {
        "name": "MinGW-w64 winpthreads",
        "license": "the MIT and BSD-3-Clause licenses (in the text below)",
        "texts": ["COPYING"]},
    "mingw64-zlib": {
        "name": "zlib", "license": "the zlib license",
        "own": ["zlib.txt"]},
    "mingw64-libjpeg-turbo": {
        "name": "libjpeg-turbo",
        "license": "the IJG license, BSD-3-Clause and the zlib license",
        "texts": ["LICENSE.md"],
        "note": "This software is based in part on the work of the "
                "Independent JPEG Group."},
    "mingw64-pixman": {
        "name": "pixman", "license": "the MIT license",
        "texts": ["COPYING"]},
    "mingw64-win-iconv": {
        "name": "win-iconv", "license": "none needed: it is in the public domain"},
    "mingw64-fltk": {
        "name": "FLTK",
        "license": "the GNU Library General Public License, version 2, with "
                   "FLTK's exceptions",
        "texts": ["COPYING", "COPYING.xutf8"]},
    "mingw64-cairo": {
        "name": "cairo",
        "license": "the GNU Lesser General Public License, version 2.1 (it is "
                   "offered under a choice of two licenses)",
        "texts": ["COPYING", "COPYING-LGPL-2.1"]},
    "mingw64-freetype": {
        "name": "FreeType",
        "license": GPL2 + " (it is offered under a choice of two licenses)",
        "texts": ["LICENSE.TXT"], "gpl": True,
        "note": "Portions of this software are copyright (C) The FreeType "
                "Project (https://freetype.org). All rights reserved."},
    "mingw64-fontconfig": {
        "name": "Fontconfig", "license": "the MIT-style license below",
        "texts": ["COPYING"]},
    "mingw64-expat": {
        "name": "Expat", "license": "the MIT license",
        "texts": ["COPYING"]},
    "mingw64-libpng": {
        "name": "libpng", "license": "the libpng license",
        "texts": ["LICENSE"]},
    "mingw64-bzip2": {
        "name": "bzip2 (libbzip2)", "license": "the bzip2 license",
        "own": ["bzip2.txt"]},
}
# Linked into every program instead of shipped as a DLL
STATIC = {
    "mingw64-crt": {
        "name": "MinGW-w64 runtime (start-up code linked into every program)",
        "license": "the Zope Public License 2.1, and public domain",
        "texts": ["COPYING", "DISCLAIMER", "DISCLAIMER.PD"]},
}

# Code inside HeraldVNC's own programs whose notice isn't the GPL's:
# (file, a line in the comment that holds the notice, which bundles)
IN_TREE = [
    ("common/rfb/KeysymStr.c", "The Open Group", ("server", "viewer")),
    ("common/rfb/keysymdef.h", "Digital Equipment", ("server", "viewer")),
    ("common/rfb/d3des.c", "Richard Outerbridge", ("server", "viewer")),
    ("vncviewer/EmulateMB.cxx", "Thomas Roell", ("viewer",)),
    ("vncviewer/keysym2ucs.c", "public domain", ("viewer",)),
]
# The viewer's FLTK widgets, under the MIT license: every copyright line of
# vncviewer/fltk, then the license text from one of them
MIT_DIR = "vncviewer/fltk"
MIT_MARK = "Permission is hereby granted, free of charge"


def rpm_query(fmt, args):
    out = subprocess.run(["rpm", "-q", "--qf", fmt] + args,
                         capture_output=True, text=True)
    return out.stdout if out.returncode == 0 else None


def package_of(dll):
    out = rpm_query("%{NAME}\n", ["-f", os.path.join(SYSROOT, dll)])
    return out.splitlines()[0] if out else None


def comment_with(path, mark):
    """The C comment in PATH that contains MARK, without its decoration."""
    text = open(path, encoding="utf-8", errors="replace").read()
    for m in re.finditer(r"/\*(.*?)\*/", text, re.S):
        if mark in m.group(1):
            lines = []
            for line in m.group(1).split("\n"):
                line = re.sub(r"^\s*\*+ ?", "", line.rstrip())
                lines.append("" if set(line) <= {"*"} else line)
            while lines and not lines[0].strip():
                lines.pop(0)
            while lines and not lines[-1].strip():
                lines.pop()
            return "\n".join(lines)
    sys.exit("notices.py: no comment with %r in %s" % (mark, path))


def indent(text, by="    "):
    return "\n".join((by + l) if l.strip() else "" for l in text.split("\n"))


def main():
    if len(sys.argv) != 5:
        sys.exit(__doc__)
    stage, kind, version, src = sys.argv[1:5]
    product = {"server": "HeraldVNC Server",
               "viewer": "HeraldVNC Viewer"}[kind]
    licdir = os.path.join(stage, "licenses")
    shutil.rmtree(licdir, ignore_errors=True)
    os.makedirs(licdir)

    # Which packages the bundle's DLLs come from
    used = {}
    unknown = []
    for dll in sorted(f for f in os.listdir(stage) if f.lower().endswith(".dll")):
        if not os.path.exists(os.path.join(SYSROOT, dll)):
            continue  # one of HeraldVNC's own (wm_hooks.dll)
        pkg = package_of(dll)
        if pkg not in PACKAGES:
            unknown.append("%s (%s)" % (dll, pkg))
            continue
        used.setdefault(pkg, []).append(dll)
    if unknown:
        sys.exit("notices.py: no notice entry for " + ", ".join(unknown) +
                 "; add it to PACKAGES in " + __file__)

    def ship(pkg, entry):
        """Copies the entry's license texts; returns their paths."""
        if "same" in entry:
            return ship(entry["same"], PACKAGES[entry["same"]])
        folder = re.sub(r"^mingw64-", "", pkg)
        paths = []
        if entry.get("texts"):
            have = {os.path.basename(p): p for p in
                    (rpm_query("[%{FILENAMES}\n]", ["-L", pkg]) or "").split()}
            for name in entry["texts"]:
                if name not in have:
                    sys.exit("notices.py: %s has no %s" % (pkg, name))
                paths.append((have[name], name))
        for name in entry.get("own", []):
            paths.append((os.path.join(HERE, "licenses", name), name))
        shipped = []
        for path, name in paths:
            rel = "licenses/%s/%s" % (folder, name)
            if not rel.lower().endswith(".txt"):
                rel += ".txt"
            dest = os.path.join(stage, *rel.split("/"))
            os.makedirs(os.path.dirname(dest), exist_ok=True)
            shutil.copyfile(path, dest)
            shipped.append(rel)
        return shipped

    out = []
    title = "%s %s: third-party software" % (product, version)
    out += [title, "=" * len(title), ""]
    out += [
        "HeraldVNC is free software under the GNU General Public License,",
        "version 2 or (at your option) any later version: see LICENCE.TXT. It",
        "comes with no warranty, to the extent the law allows; see sections 11",
        "and 12 of the license.",
        "",
        "HeraldVNC is based on TigerVNC. The copyright list of TigerVNC and the",
        "projects before it is in README.rst, %s." % (
            "next to this file" if kind == "server" else
            "in HeraldVNC's source code"),
        "",
        "This download also contains the libraries below, each under its own",
        "license, which is in the licenses folder next to this file. They are",
        "Fedora's builds for Windows. Their complete source code, the Fedora",
        "source packages named below, is published on the release page, next",
        "to this download, as heraldvnc-%s-third-party-source.tar:" % version,
        RELEASES % version,
        "",
    ]

    def entry_text(pkg, entry, files):
        info = rpm_query("%{VERSION}\t%{SOURCERPM}\n", [pkg])
        if not info:
            sys.exit("notices.py: %s is not installed" % pkg)
        ver, srpm = info.split("\n")[0].split("\t")
        lines = ["%s %s%s" % (entry["name"], ver,
                              " (%s)" % ", ".join(files) if files else "")]
        lines += textwrap.wrap("License: %s." % entry["license"], 72,
                               break_on_hyphens=False, initial_indent="    ",
                               subsequent_indent="      ")
        shipped = ship(pkg, entry)
        if entry.get("gpl"):
            shipped = ["LICENCE.TXT"] + shipped
        if shipped:
            lines += textwrap.wrap("Text: " + ", ".join(shipped), 72,
                                   break_on_hyphens=False, initial_indent="    ",
                                   subsequent_indent="      ")
        if entry.get("note"):
            lines += textwrap.wrap(entry["note"], 72, initial_indent="    ",
                                   subsequent_indent="    ")
        lines.append("    Source: %s" % srpm)
        return "\n".join(lines) + "\n"

    for pkg in sorted(used, key=lambda p: PACKAGES[p]["name"].lower()):
        out.append(entry_text(pkg, PACKAGES[pkg], used[pkg]))
    for pkg, entry in STATIC.items():
        out.append(entry_text(pkg, entry, None))

    out += ["",
            "Code inside HeraldVNC's programs under other licenses",
            "-----------------------------------------------------",
            ""]
    for path, mark, kinds in IN_TREE:
        if kind in kinds:
            out += ["From %s:" % path, "",
                    indent(comment_with(os.path.join(src, path), mark)), ""]
    # D3DES itself, credited in TigerVNC's README.rst
    readme = open(os.path.join(src, "README.rst"), encoding="utf-8").read()
    des = re.search(r"This distribution contains public domain DES software.*?"
                    r"Graven Imagery, 1992\.", readme, re.S)
    if not des:
        sys.exit("notices.py: README.rst has no DES credit")
    out += ["From README.rst:", "", indent(des.group(0)), ""]
    if kind == "viewer":
        folder = os.path.join(src, MIT_DIR)
        holders, licence = set(), None
        for name in sorted(os.listdir(folder)):
            text = open(os.path.join(folder, name), encoding="utf-8",
                        errors="replace").read()
            if MIT_MARK not in text:
                continue
            block = comment_with(os.path.join(folder, name), MIT_MARK)
            holders.update(l.strip() for l in block.split("\n")
                           if l.strip().startswith("Copyright"))
            licence = licence or "\n".join(
                l for l in block.split("\n")
                if not l.strip().startswith("Copyright")).strip()
        out += ["From %s (the viewer's own FLTK widgets):" % MIT_DIR, ""]
        out += [indent("\n".join(sorted(holders)) + "\n\n" + licence), ""]

    out += ["",
            "The installer",
            "-------------",
            "",
            "The installers are made with Inno Setup, copyright (C) Jordan Russell,",
            "portions copyright (C) Martijn Laan (https://jrsoftware.org). Its",
            "license is in licenses/inno-setup/license.txt.",
            ""]

    with open(os.path.join(stage, "THIRD-PARTY-NOTICES.txt"), "w",
              newline="\r\n") as f:
        f.write("\n".join(out))
    print("notices.py: %d libraries, %d license files in %s" % (
        len(used) + len(STATIC),
        sum(len(fs) for _, _, fs in os.walk(licdir)), stage))


if __name__ == "__main__":
    main()
