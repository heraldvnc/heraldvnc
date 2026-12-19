# Using HeraldVNC with Apache Guacamole

HeraldVNC works with Apache Guacamole's standard VNC support. You don't need an
extension. This guide sets up a Windows PC so that Guacamole users reach it
through guacd, with their own names shown to the person at the PC.

Install HeraldVNC first: [`INSTALL-WINDOWS.md`](INSTALL-WINDOWS.md).

## How the login works

guacd's VNC client can't use RSA-AES, HeraldVNC's default login. It can send a
user name and password inside **anonymous TLS** (the VeNCrypt `TLSPlain`
type). The session is encrypted (HeraldVNC on Windows agrees only to TLS 1.2
with AES-GCM there, which stock guacd 1.6 uses), but guacd can't check which
server it's talking to. So:

- Only use HeraldVNC's TLSPlain on a path you trust between guacd and the
  PC: the same host, an isolated network or VLAN, or a VPN or tunnel.
- Let only guacd reach the PC on its port (the installer's firewall rule and
  the server's `Hosts` setting do this for you, below).

There are two ways to log in over TLSPlain:

| Guacamole connection | What HeraldVNC checks | Name the person at the PC sees |
|---|---|---|
| user name `${GUAC_USERNAME}`, password `${GUAC_PASSWORD}` | A **Windows account** allowed by `PlainUsers` (by default Administrators and the HeraldVNC Users group) | The user's own name, **verified** |
| user name `heraldvnc`, password: the HeraldVNC password | The **HeraldVNC password** (one shared password) | Not a verified name |

The first way is the recommended one. It works when Guacamole signs users in
against the same directory as Windows (for example Active Directory through
Guacamole's LDAP support). Each person logs in as themselves, the person at
the PC sees who it is, and no shared password is stored in Guacamole.

The classic VNC password (`TLSVnc`) also works with guacd, but it is at most
8 characters and has no user name. Use it only with the Legacy profile.

## 1. Install with the gateway's address

In the wizard, under **Who connects**, choose *An Apache Guacamole gateway* and
enter guacd's address. Choose *Both* if people on the local network also connect
directly with a VNC viewer.

Or without the wizard:

```bat
heraldvnc-server-1.0.0.exe /VERYSILENT /Profile=Standard /Who=Guacamole ^
  /Gateway=10.0.5.20 /AccountsOnly
```

`Gateway=` takes one or more addresses or ranges (`10.0.5.20, 10.0.5.0/28`), for
example when guacd runs on several hosts.

With a gateway, the installer:

| | `Who=Guacamole` | `Who=Both` |
|---|---|---|
| Adds TLSPlain to the login types | yes (`TLSVnc` for Legacy) | yes |
| Firewall rule | the gateway's addresses only | the local subnet and the gateway |
| `Hosts` (the server's own address filter) | the gateway only; everyone else is refused | open; the firewall rule restricts |
| `TrustedGateways` | the gateway | the gateway |

`TrustedGateways` matters because every Guacamole user connects from guacd's
address. Without it, one user's wrong passwords could get that address blocked
for everyone. Through a trusted gateway a failed login is answered slowly
instead, and the per-address limit on connections doesn't apply.

To change an existing install, use the settings tool's Security page, or set
`SecurityTypes`, `Hosts` and `TrustedGateways` yourself. For example:
`SecurityTypes=RA2_256,RA2,TLSPlain`, `Hosts=+10.0.5.20,-`,
`TrustedGateways=10.0.5.20`.

## 2. Create the Guacamole connection

In Guacamole's administration, add a connection:

| Parameter | Value |
|---|---|
| Protocol | VNC |
| Hostname | the PC's address or name, as guacd reaches it |
| Port | 5900 (or the port you installed with) |
| Username | `${GUAC_USERNAME}` |
| Password | `${GUAC_PASSWORD}` |

For the shared HeraldVNC password instead, set Username to `heraldvnc` and the
password to the HeraldVNC password.

Leave the color depth and the other display parameters at Guacamole's
defaults. For encodings, the next section says when to change them.

## Speed

Measured on a physical Windows 11 PC with a stock guacd 1.6.0 on the same
wired network (a change on the PC until it reaches the browser side):

| | An office-sized change (800x450) | The whole 2736x1824 screen |
|---|---|---|
| Typical (median) | about 36–39 ms | about 120–150 ms |
| Slow (95th percentile) | about 50–100 ms | about 150–200 ms |

Most of that is guacd's own work: it decodes what HeraldVNC sends and encodes
it again as images for the browser, and its work grows with the number of
changed pixels. HeraldVNC's part is about 3 ms for an office-sized change and
7–10 ms for a whole 1080p screen.

What helps, and what doesn't:

- **A guacd built with optimization.** The official `guacamole/guacd:1.6.0`
  Docker image is compiled without compiler optimization: its build script
  (`src/guacd-docker/bin/autobuild.sh`) sets `CFLAGS` to an include path
  only, which replaces the usual `-O2`. The same guacd built with `-O2` was
  5–53 ms faster in our tests (more for larger changes) and used a quarter
  to a third less processor time. To build the image that way, change that
  line to `export CFLAGS="-O2 -I${PREFIX_DIR}/include"` before
  `docker build`. A guacd built from source with `./configure`'s defaults is
  already optimized.
- **Encodings: Guacamole's default, or Hextile when guacd is on the PCs'
  network.** Guacamole's default, ZRLE, was as fast as Hextile on a wired
  network. Tight costs guacd three times the processor time, and zlib and raw
  are three to five times slower on a large change.

  guacd 1.6 looks for content that has moved, such as scrolled text, and
  sends it to the browser as a copy instead of a new image. With ZRLE it
  almost never finds it, because libvncclient leaves undefined bytes in
  each pixel it decodes. With the connection parameter `encodings` set to
  `copyrect hextile raw` it does: on a whole-screen scroll guacd then sent
  61–74 % less image data to the browser and used about 45 % less processor
  time. The scroll didn't reach our test client sooner; the saving should
  matter where the link to the browser or the browser itself is the limit,
  which we haven't measured. The cost: Hextile has no zlib compression, so
  more data crosses between the PC and guacd (over Wi-Fi in our tests, 8–11 ms
  more per scroll). Use it when guacd sits on the same fast network as the
  PCs; otherwise keep the default.
- **Compression level and quality level: leave them unset.**
  `compress-level` 1 or 9 made no measurable difference. `quality-level` only
  applies to Tight with JPEG, which is slower here anyway.
- **Screen resolution is the lever.** guacd's time grows with the pixels that
  change. A very high-resolution screen (such as a 3K laptop panel) is a lot
  of pixels for guacd; a lower Windows resolution makes large changes reach
  the browser sooner. Display scaling alone doesn't help, because it doesn't
  reduce the pixel count.
- **HeraldVNC's `FrameRate`: leave it at 60.** 30 and 120 gave the same
  latency through guacd. guacd asks for the next update only after the
  previous one has arrived, so it sets the pace, not the server. 30 saves a
  little server CPU, at the cost of smoothness when much is moving.
- **Cursor: keep the default (`cursor` unset, "local").** The browser draws
  the pointer itself from the shape HeraldVNC sends, so the pointer moves
  without waiting for guacd.

guacd's VNC client (libvncclient) supports neither the Fence nor the
ContinuousUpdates extension, which HeraldVNC's own viewer uses to keep
updates flowing. So the HeraldVNC Viewer, connecting directly, is faster:
about 22–25 ms for the same changes.

## What people see

When a Guacamole user connects:

- The person at the PC sees a notice, "This computer is being remotely
  controlled by: *name* at *address*", and a banner across the top of every
  monitor for as long as anyone is connected. The tray icon blinks red.
- The address shown is **guacd's** address, not the remote user's browser.
- The access mode decides who gets control. With the Standard profile the
  remote user can watch at once and gets control after 10 seconds unless the
  person at the PC refuses. The banner also appears in the remote view, so the
  remote user sees what the local user sees.

Things to know with a gateway:

- After a refusal, that same user is refused for `CooldownSeconds` (10 s). Users
  without a verified name are told apart only by their address, and through
  Guacamole that is guacd's, so one refusal holds them all off for a while.
  Verified names (`${GUAC_USERNAME}`) avoid this.
- `RequireNamedUsers=1` refuses logins without a user name.
- With the Require modes and nobody at the PC, nobody gets in. Use
  `Unattended` for PCs nobody sits at.

## Troubleshooting

| Symptom | Check |
|---|---|
| Guacamole says the connection failed at once | Is TLSPlain in `SecurityTypes`? Is guacd's address in `Hosts` (or is `Hosts` open)? Does the firewall rule cover guacd's address? Is the PC's network one Windows calls *Public* (Settings → Network & internet; a new adapter often starts that way)? The installer's rule leaves public networks closed: make the network Private, or install with `/PublicNetworks=1` |
| Login refused with the right password | With `${GUAC_USERNAME}`: is the account in `PlainUsers` (Administrators or HeraldVNC Users by default)? With the shared password: is the user name exactly `heraldvnc`? |
| Everyone through Guacamole is refused for a while | A refusal cooldown, see above. Is guacd in `TrustedGateways`? |
| No notice appears | Notices appear on the signed-in user's desktop. On the lock or sign-in screen the server asks there instead |

The server's log is in `%ProgramData%\HeraldVNC` (service). Set `Log` to
`*:file:100` for detail. Every access decision is also written to the
Application event log.

## Coming later

A HeraldVNC extension for Guacamole is planned. It will pair the gateway and the
PC with mutual TLS, use one-time credentials instead of passwords, pass the
Guacamole user's name and browser address to the notices, and show whether
each PC is up. Until then, the setup above is the supported way.

Apache, Apache Guacamole and Guacamole are trademarks of the Apache Software
Foundation. HeraldVNC is not affiliated with or endorsed by the Apache Software
Foundation.
