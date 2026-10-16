# HeraldVNC

**HeraldVNC** is a hardened, cross-platform fork of [TigerVNC](https://tigervnc.org),
built to be the most secure and reliable VNC server to pair with
[Apache Guacamole](https://guacamole.apache.org).

> **Status: early development.** HeraldVNC is under active work and is not yet
> ready for production use. Current work targets the **Windows** server (WinVNC);
> the Linux server and the cross-platform notification system are planned (see
> Roadmap). Interfaces, binary names, and defaults may change.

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

- **Windows server (WinVNC)** — *active.* The bug fixes and hardening are landing
  here first.
- **Linux server** (`x0vncserver` and the Wayland server, which share an existing
  session) — *planned.* Bring the connection-notification system and the
  Guacamole-oriented optimizations to Linux.
- **Clients** are inherited from TigerVNC and tracked upstream.

## Relationship to TigerVNC

HeraldVNC is a friendly fork, not a replacement. Bug fixes and improvements that
make sense for everyone are offered back to the upstream TigerVNC project as
pull requests; HeraldVNC carries them (and its own additions) on a faster
release cadence than upstream can always provide.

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
