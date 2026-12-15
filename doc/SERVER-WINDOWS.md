# HeraldVNC Server on Windows in detail

How the Windows server is set up, how people log in, and how access modes,
notices, logs and screen capture behave, with the settings for each. To
install it, see [`INSTALL-WINDOWS.md`](INSTALL-WINDOWS.md); to use it with
Apache Guacamole, [`GUACAMOLE.md`](GUACAMOLE.md).

## Programs and settings

On Windows the server is `heraldvnc-server.exe` (service name `HeraldVNC`) and the
settings tool is `heraldvnc-config.exe`. Settings live under
`HKLM\SOFTWARE\HeraldVNC\Server` (service mode) or
`HKCU\Software\HeraldVNC\Server` (user mode). `heraldvnc-config` edits the
service's settings when the service is installed (asking for administrator
rights), and the user's own otherwise; `-service` or `-user` picks one.
HeraldVNC starts with its own
defaults: it doesn't read or change TigerVNC's settings, and it can be installed
next to TigerVNC (only one can listen on a given port).

## Setting up the service by hand

To set up the service by hand (the installer does it for you), install it in
a folder only administrators can change, such as
`C:\Program Files\HeraldVNC Server`, and register it from there
(`heraldvnc-server.exe -register`). Before it starts the server, each time, the
service checks that only SYSTEM, Administrators and TrustedInstaller can change
or own that folder, the programs and DLLs in it and the folders above it, and
that no link is in the way; if not, it writes why to the Application event log
and stops. A folder made directly under `C:\` fails this, since every user may
change it. `-register` warns about such a folder straight away, and makes the
service's settings key readable by administrators only (the service does that
again each time it starts, as it holds the password).

## Logins

How people log in (the config tool's Security page): a fresh install offers
only RSA-AES (`SecurityTypes` `RA2_256,RA2`), which encrypts the session and has
a key the viewer can check; the server makes that key itself the first time
it's needed (`Keys\rsa-key.pem` next to the log, for SYSTEM and Administrators
only in the service), unless `RSAKey` names one. The viewer is asked for a user
name and password: a Windows account allowed by `PlainUsers` logs in, and its
name is shown as verified; otherwise the HeraldVNC password is accepted and the
name is shown "(unverified)" (`RA2Login`, `Account,VncPassword` by default;
`RequireUsername` means accounts only). `PlainUsers` takes accounts and groups
(`@group`, a name or a SID); by default Administrators and the local group
"HeraldVNC Users", which `-register` creates. VncAuth and None are off unless an
administrator turns them on; older viewers without RSA-AES need that.

The HeraldVNC password can be up to 255 characters and is kept only as a salted
PBKDF2-HMAC-SHA256 hash (`PasswordHash`, `ReadOnlyPasswordHash` for one that only
lets the user watch), set from the config tool's Security page. It is checked for
the RSA-AES login (any user name, or none) and for TLSPlain with the user name
`heraldvnc`. While a hash is set, the RSA-AES login uses it and no longer the
classic password. The classic VNC password (`Password`) holds at most 8
characters, a limit of the old challenge-response login; it is only obfuscated,
not secret, and is for VncAuth and TLSVnc.

## With Apache Guacamole

With Apache Guacamole, guacd can only send a user name and password over
anonymous TLS: turn on TLSPlain (Windows account) or TLSVnc (VNC password) on
the Security page, put guacd's address in `Hosts` and `TrustedGateways`, and
protect the path between guacd and this computer (the same machine, an isolated
network, or a tunnel), since anonymous TLS doesn't check who is at the other end.
The session itself is encrypted: HeraldVNC on Windows agrees only to TLS 1.2 or
1.3 with forward secrecy and AES-GCM or ChaCha20 ciphers, and guacd 1.6 gets
TLS 1.2 with AES-GCM.
In the Guacamole connection, a user name of `${GUAC_USERNAME}` and a password of
`${GUAC_PASSWORD}` pass on the Guacamole user's own login: when Guacamole signs
users in against the same directory as Windows, HeraldVNC shows each one's
verified name.

## Connections that haven't logged in

Connections that haven't logged in yet are limited, so idle or slow ones can't
take every place: at most `MaxUnauthenticated` (16) at once, the one that has
waited longest dropped to make room; at most `MaxUnauthenticatedPerAddress` (4)
from one address (an IPv6 /64 counts as one), more refused; the VNC handshake
must start within `FirstBytesTimeout` (10 s) and the login be done within
`LoginTimeout` (30 s), not counting the wait for the local user to accept it.
Gateways that many users connect through, such as Apache Guacamole's guacd, go
in `TrustedGateways` (addresses or prefixes, e.g. `192.0.2.10, 10.0.0.0/24`):
they skip the per-address limit and the blacklist of failed logins, so one
user's wrong passwords don't lock out everyone behind the gateway; a failed
login through one is answered after two seconds instead.

## The tray icon and the agent

With the service, the tray icon and the connections list run in a separate process
as the signed-in user (`heraldvnc-server.exe -agent`, started by the server and
logging to `%LOCALAPPDATA%\HeraldVNC\HeraldVNC-agent.log`). It talks to the
server over the pipe `\\.\pipe\HeraldVNC\control\<session>`, which only that
user's processes in that session can use. `-connect` and `-disconnect` use the
same pipe, in user mode too.

## Notices

While anyone is connected, HeraldVNC says so on the local desktop. When someone
connects, a notification appears at the bottom right for `NotificationSeconds`
(5 by default, 3 to 10): "This computer is being remotely controlled by: *name*
at *address*" ("viewed" for view-only connections, "Unknown Remote User" when
there is no user name). A banner with the same text runs across the top of every
monitor for as long as anyone is connected (`ShowBanner`, on by default); it
takes its space like the taskbar, so windows don't go under it. Both offer
Disconnect. They're HeraldVNC's own windows, not Windows notifications, so
Windows' notification settings and "Do not disturb" don't hide them. The tray
icon blinks red while anyone is connected.

## Access modes

Who decides whether a remote user gets control is the access mode
(`AccessMode`), from the least strict:

- `Unattended`: no prompts, no notification popup (the banner and tray still
  show it), for machines nobody watches.
- `NotifyOnly`: everyone gets control; the notifications say so.
- `AllowUnlessRefused` (the default): the remote user can watch at once, and gets
  control when the local user clicks Approve or after `AllowSeconds` (10, 3 to
  60); Refuse disconnects them.
- `RequireViewOnly` / `RequireReject`: the local user must approve, within
  `PromptSeconds` (30, 10 to 120); until then the remote user can only watch, or
  isn't let in at all. An approval lasts `ApprovalMinutes` (60) unless the local
  user picks another period (15 minutes to 4 hours, or up to 24 hours), and the
  local user is asked again two minutes before it ends.

The prompt lists everyone waiting and never takes the keyboard focus, so it
can't be answered by someone typing. With the service it appears on the user's
desktop from the agent, and in `AllowUnlessRefused` also on the lock and logon
screens, from the server itself. The `Require` modes don't ask there: while
the PC is locked or nobody is signed in, the remote user can only watch the
lock or logon screen, and is asked about when someone unlocks or signs in;
refused or unanswered, they are disconnected. The prompt's countdown stops while a UAC prompt covers it. While watching only,
a remote user gets no keyboard, mouse or clipboard. After a refusal, the same
user is refused for `CooldownSeconds` (10; at most 60 for connections without a
user name, which through Guacamole without the HeraldVNC extension all share
guacd's address). The same user's connections share one answer, and one who
reconnects within a minute keeps control. `RequireNamedUsers` refuses logins
without a user name; `RemoteSecureDesktop` (on) lets remote users use UAC
prompts and the lock screen. The local user can make remote access stricter for their
own session from the tray menu ("Control Session Access", until they
sign out; `AllowRaiseMode`, on), refuse new connections from there, and give
control to a remote user who wasn't approved in time. One click on the tray
icon opens the connections list: who is connected (the name, marked
"(unverified)" when it wasn't checked), from where, since when, and with what
control. The tray has no "Add new client" (connecting out to a listening
viewer) unless `ShowAddNewClient` is on, and with the service no Close: an
administrator stops the service. The settings are on the Access and
Notifications pages of `heraldvnc-config`; each can also be set by policy
under `HKLM\SOFTWARE\Policies\HeraldVNC\Server`,
which wins and shows the setting grayed out. Every decision is written to the
Application event log.

## The indicator stays on

No setting turns the indicator off: not the settings tool, not a policy value,
not the installer. While anyone is connected the tray icon blinks red. The banner
can be turned off (`ShowBanner`), and a machine nobody sits at can use the
Unattended PC mode, which asks nothing and shows no notice; the tray icon and the
logs still record every connection. The PC's administrators are outside this
protection: an administrator can remove or replace any program on the PC,
HeraldVNC included.

## Privacy

HeraldVNC never sends anything to its makers: no usage data, no crash reports, no
update check. What it records stays on the PC: every access decision (who, from
which address, when, and what the person at the PC answered) goes to the Windows
Application event log; the log file, if you turn it on, has names and addresses
too; crash dumps may contain whatever was on screen or in memory, passwords
included (the service's are for administrators only; in user mode they are in
the user's own `%LOCALAPPDATA%\HeraldVNC`). The HeraldVNC Viewer
keeps the servers you used and their keys in `%APPDATA%\HeraldVNC`, and shares
the clipboard in both directions unless you turn that off in its options.

Viewing or controlling someone else's computer is regulated in many places, for
example by laws on monitoring employees. If you run HeraldVNC on computers other
people use, tell them, and check what the law requires where you are.
HeraldVNC's notices help with that, but don't replace it.

## Logs and crash dumps

Logs and crash dumps go to `%ProgramData%\HeraldVNC` for the service (only
SYSTEM and Administrators can change that folder) and to
`%LOCALAPPDATA%\HeraldVNC` in user mode. Turn on the log file with the `Log`
setting, e.g. `*:file:100`. Each target in `Log` replaces the one before it for
the same log names, so `*:file:100,*:EventLog:0` sends everything to the Event
Log only. If the server crashes, a minidump lands in `Dumps\` (the newest five
are kept) and the service records the exit code in the Application event log
before it starts the server again. The service's `Dumps\` folder is for
SYSTEM and Administrators only, since a dump holds whatever was in memory. The
log never says which keys a remote user pressed, at any level.

## Screen capture

The Windows server captures the screen with DXGI Desktop Duplication
(`UpdateMethod 3`, the default), which reports changes as Windows draws them. If
duplication isn't available it falls back to polling with GDI (`UpdateMethod 0`).
With a hardware cursor, DXGI also reports the cursor's position and shape, so a
pointer moving over a still screen reaches viewers at once. With a software
cursor, which many virtual machines use, Windows draws the cursor into the
captured image instead; viewers then see it there as well as their own.
Updates are sent at most as often as the fastest monitor refreshes, and never more
often than `FrameRate`. While someone is connected, the server runs at above-normal
priority and keeps the display from turning off; both go back to normal when the
last client leaves.

## Latency statistics

To see where update time goes, set `LatencyStats` to a number of seconds (e.g.
`-LatencyStats 5`, with a `Log` level of at least 30 for the file). Every that
many seconds the server logs min/avg/p50/p95/max under the `Latency` log name for
each stage of an update: waiting for the frame clock, grabbing, comparing, the
time between updates, and per client the wait for its request, encoding, writing
to the socket, and the total. It's off (0) by default.
