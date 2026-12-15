# HeraldVNC

**HeraldVNC** is a hardened, cross-platform fork of [TigerVNC](https://tigervnc.org),
built to be a secure and reliable VNC server to pair with
[Apache Guacamole](https://guacamole.apache.org).

> **HeraldVNC 1.0** is the first release: the Windows server with its
> installer, and the HeraldVNC Viewer for Windows (an installer, or a zip to
> run without installing). It runs on Windows 10 22H2 and Windows 11, 64-bit.
> Get it from the [Releases](https://github.com/heraldvnc/heraldvnc/releases/latest)
> page, and [check the download](#checking-downloads) first: the installers
> aren't code-signed yet, so Windows SmartScreen warns about them. The
> [install guide](doc/INSTALL-WINDOWS.md) covers installing, and the
> [Guacamole guide](doc/GUACAMOLE.md) setting a PC up behind Apache Guacamole.
> The Linux servers are planned for HeraldVNC 1.1.

## Why HeraldVNC

TigerVNC is excellent but has seen little maintenance on some components in
recent years, particularly the Windows server. HeraldVNC picks it up with three
goals:

- **Secure by default** — harden the server for exposure through a Guacamole
  gateway: strong transport and authentication, a safer service/privilege model,
  and locked-down defaults.
- **Reliable** — fix the long-standing bugs that bite real deployments
  (framebuffer stalls, UAC disconnects, startup races, display scaling).
- **Transparent** — HeraldVNC *heralds* remote access: on the machine being
  accessed it shows a notice, a banner across the top of every monitor and a
  blinking tray icon whenever a remote user is connected, so the people at the
  PC can see when someone is watching. This is a cross-platform goal, on both Windows
  and Linux.

## What the Windows server does

- **The person at the PC sees when someone is connected:** a notice when
  someone connects, a banner across the top of every monitor for as long as
  anyone is connected, and a tray icon that blinks red. No setting switches the
  indicator off.
- **The person at the PC decides who gets control.** Four access modes, from no
  questions (for PCs nobody sits at) to approving every connection. The
  default lets the remote user watch at once and gives control after 10
  seconds unless the person at the PC refuses.
- **Strong logins by default.** RSA-AES encrypts the whole session and lets the
  viewer check the server's key. People log in with their Windows account,
  shown to the person at the PC by name as checked, or with a HeraldVNC
  password of up to 255 characters, kept only as a salted hash. The old
  8-character VNC password and logins without a password are off unless an
  administrator turns them on. Where TLS is used, it is TLS 1.2 or 1.3 with
  forward secrecy and AEAD ciphers only.
- **Limits on connections that haven't logged in yet,** in all and per address,
  and repeated wrong passwords from one address are blocked for a while.
- **The service:** the tray icon and its windows run as the signed-in user, and
  changing the service's settings asks for administrator rights (UAC). The
  service doesn't start the server from a folder that ordinary users can
  change.
- **Works with Apache Guacamole** through its standard VNC support, with each
  Guacamole user's own Windows login; no extension is needed.
- **Faster updates:** screen changes come from DXGI Desktop Duplication as
  Windows draws them, and with a hardware pointer, pointer movements are sent
  on their own.
- **Fixes for long-standing bugs in TigerVNC's Windows server:** hangs at
  startup, updates that stall, disconnects at UAC prompts, display scaling and
  several monitors.

How each of these works, with its settings:
[`doc/SERVER-WINDOWS.md`](doc/SERVER-WINDOWS.md).

## Platforms and roadmap

HeraldVNC forks the whole TigerVNC source tree, so the Windows server, the Linux
server, and the shared cross-platform code all live here together.

- **Windows server** — *released* (1.0), for Windows 10 22H2 and Windows 11,
  64-bit; Windows Server 2019, 2022 and 2025 should work but are tested less.
  There is no 32-bit version. Code signing is planned for a 1.x release.
- **The HeraldVNC Viewer** for Windows, based on TigerVNC's viewer, is a
  separate download. It checks the server's key on the first connection and
  warns if it ever changes. It installs for the current user without
  administrator rights, or runs from the zip. The other clients are inherited
  from TigerVNC.
- **Linux server** (`heraldvnc-x0` for X11 and `heraldvnc-w0` for Wayland, which
  share an existing session) — *planned.* Bring the connection-notification system and the
  Guacamole-oriented optimizations to Linux.

## Installing

The server's installer asks how the PC is used, who connects (the local
network, a Guacamole gateway, or both) and how strict to be (**Locked down**,
**Standard** or **Legacy**). It adds a Windows Firewall rule open only to the
addresses you chose, and checks that the server is listening before it
finishes. It can also install on many PCs without questions, from arguments or
a `heraldvnc-config.ini`, and upgrading keeps the settings. HeraldVNC doesn't
read or change TigerVNC's settings, and it can be installed next to TigerVNC
(only one can listen on a given port).

## Documentation

- [`doc/INSTALL-WINDOWS.md`](doc/INSTALL-WINDOWS.md): installing the server and
  the Viewer, on one PC or many, and checking the download.
- [`doc/GUACAMOLE.md`](doc/GUACAMOLE.md): setting a PC up behind Apache
  Guacamole, with each user's own Windows login, and the Guacamole settings
  that help speed.
- [`doc/SERVER-WINDOWS.md`](doc/SERVER-WINDOWS.md): the Windows server in
  detail, with every setting, and what it records
  ([privacy](doc/SERVER-WINDOWS.md#privacy)).
- [`BUILDING-HERALDVNC.md`](BUILDING-HERALDVNC.md): building it, and how
  versions, branches and releases work.

## Checking downloads

Every release lists the SHA-256 of its files in `SHA256SUMS`, signed with the
HeraldVNC release key (`SHA256SUMS.sig`, made with `ssh-keygen -Y sign`). The
public key, also in
[`contrib/heraldvnc/release/allowed_signers`](contrib/heraldvnc/release/allowed_signers):

```
HeraldVNC-release namespaces="file" ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIFYH8j/D6UzGc3mBGJOj41BvcpM2n3lNyq1ucR+38wBI
```

Its fingerprint is `SHA256:dC8Ex60Euk0y2Mln32cMvmQ4ZTswxfXRwg6B85Dz4vM`. How to check a download on
Windows or Linux: [`doc/INSTALL-WINDOWS.md`](doc/INSTALL-WINDOWS.md#checking-the-download).

Each product also comes with an SPDX bill of materials (`*.spdx.json`): the
exact HeraldVNC commit it was built from and every library inside it, with its
version, to check against security advisories.

## Reporting a security problem

Please don't open a public issue. Report it privately through this
repository's **Security** tab
([Report a vulnerability](https://github.com/heraldvnc/heraldvnc/security/advisories/new));
see [`SECURITY.md`](SECURITY.md).

## Relationship to TigerVNC

HeraldVNC is an independent fork, developed separately from TigerVNC. It keeps
up with the upstream TigerVNC project by merging its changes regularly, so the
shared protocol code, the Linux servers and the clients stay current, while
HeraldVNC carries its own fixes and additions on its own release cadence.

This is **not** an official TigerVNC product, and it is not affiliated with or
endorsed by the TigerVNC project, the Apache Software Foundation, or RealVNC Ltd.
"VNC" is a trademark of RealVNC Ltd.; "Apache" and "Guacamole" are trademarks of
the Apache Software Foundation. HeraldVNC merely interoperates with Guacamole.
Windows is a trademark of the Microsoft group of companies.

## License

HeraldVNC is free software, released under the **GNU General Public License,
version 2 or (at your option) any later version**, like its TigerVNC upstream. See
[`LICENCE.TXT`](LICENCE.TXT) for the full text, and [`README.rst`](README.rst),
TigerVNC's original documentation, for its copyright list. HeraldVNC comes with
no warranty, to the extent the law allows; see sections 11 and 12 of the
license.

The source of each release is its tag (`heraldvnc-x.y.z`) in this repository.
The downloads also contain third-party libraries: their licenses are in
`THIRD-PARTY-NOTICES.txt` inside each download, and their complete source code
is in `heraldvnc-x.y.z-third-party-source.tar` on the release's page.

## Credits

HeraldVNC stands on the work of the TigerVNC developers and the projects it
descends from (TightVNC, RealVNC 4, and X.org). All original copyrights are
retained.
