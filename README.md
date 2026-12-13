# HeraldVNC

**HeraldVNC** is a hardened, cross-platform fork of [TigerVNC](https://tigervnc.org),
built to be the most secure and reliable VNC server to pair with
[Apache Guacamole](https://guacamole.apache.org).

> **HeraldVNC 1.0** is the first release: the Windows server with its
> installer, and the HeraldVNC Viewer for Windows. Get them from the
> [Releases](https://github.com/heraldvnc/heraldvnc/releases) page. The
> [install guide](doc/INSTALL-WINDOWS.md) covers installing and checking the
> download, and the [Guacamole guide](doc/GUACAMOLE.md) setting a PC up behind
> Apache Guacamole. The Linux servers aren't released yet.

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
  accessed it shows an on-screen toast and a tray indicator whenever a remote
  user is connected, so local users always know when someone is watching. This
  is a cross-platform goal, on both Windows and Linux.

## Platforms and roadmap

HeraldVNC forks the whole TigerVNC source tree, so the Windows server, the Linux
server, and the shared cross-platform code all live here together.

- **Windows server** — *released* (1.0), with an installer:
  [`doc/INSTALL-WINDOWS.md`](doc/INSTALL-WINDOWS.md), and with Apache Guacamole:
  [`doc/GUACAMOLE.md`](doc/GUACAMOLE.md).
- **Linux server** (`x0vncserver` and the Wayland server, which share an existing
  session) — *planned.* Bring the connection-notification system and the
  Guacamole-oriented optimizations to Linux.
- **The HeraldVNC Viewer** for Windows, based on TigerVNC's viewer, is a
  separate download. The other clients are inherited from TigerVNC.

How the Windows server works, with its settings (logins, access modes,
notices, logs, screen capture): [`doc/SERVER-WINDOWS.md`](doc/SERVER-WINDOWS.md).

To build the Windows server, see [`BUILDING-HERALDVNC.md`](BUILDING-HERALDVNC.md),
which also describes versions, branches and releases.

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

## Relationship to TigerVNC

HeraldVNC is an independent fork, developed separately from TigerVNC. It keeps
up with the upstream TigerVNC project by merging its changes regularly, so the
shared protocol code, the Linux servers and the clients stay current, while
HeraldVNC carries its own fixes and additions on its own release cadence.

This is **not** an official TigerVNC product, and it is not affiliated with or
endorsed by the TigerVNC project, the Apache Software Foundation, or RealVNC Ltd.
"VNC" is a trademark of RealVNC Ltd.; "Apache" and "Guacamole" are trademarks of
the Apache Software Foundation. HeraldVNC merely interoperates with Guacamole.

## License

HeraldVNC is free software, released under the **GNU General Public License,
version 2** (the same license as its TigerVNC upstream). See
[`LICENCE.TXT`](LICENCE.TXT) for the full text and the upstream copyright
history. The original TigerVNC documentation is preserved in
[`README.rst`](README.rst).

## Credits

HeraldVNC stands on the work of the TigerVNC developers and the projects it
descends from (TightVNC, RealVNC 4, and X.org). All original copyrights are
retained.
