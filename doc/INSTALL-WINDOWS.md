# Installing HeraldVNC Server on Windows

This guide covers installing the HeraldVNC server on one PC with the wizard, and
on many PCs without questions (silent installs, arguments and
`heraldvnc-config.ini`). To use HeraldVNC through Apache Guacamole, read this
guide first, then [`GUACAMOLE.md`](GUACAMOLE.md).

## Requirements

- Windows 10 22H2 or Windows 11, 64-bit (x64). Windows Server 2019, 2022 and
  2025 should work but are tested less.
- Administrator rights to install.
- The installer is `heraldvnc-server-<version>.exe`.

> **Note:** HeraldVNC 1.0 is not code-signed yet, so Windows SmartScreen warns
> that the publisher is unknown ("Windows protected your PC"). Check the
> download first (below), then click **More info** and **Run anyway**. Code
> signing is planned for a later 1.x release.

### Checking the download

Each release lists the SHA-256 of every file in `SHA256SUMS`, and
`SHA256SUMS.sig` is its signature by the HeraldVNC release key. First check
the signature, with the OpenSSH that comes with Windows 10 and 11. In
PowerShell, in the folder you downloaded `SHA256SUMS` and `SHA256SUMS.sig` to,
save the public key from the [README](../README.md#checking-downloads) as
`allowed_signers`, then check:

```powershell
Set-Content allowed_signers -Encoding ascii 'HeraldVNC-release namespaces="file" ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIFYH8j/D6UzGc3mBGJOj41BvcpM2n3lNyq1ucR+38wBI'
cmd /c "ssh-keygen -Y verify -f allowed_signers -I HeraldVNC-release -n file -s SHA256SUMS.sig < SHA256SUMS"
```

It must print `Good "file" signature for HeraldVNC-release` with the key
`SHA256:dC8Ex60Euk0y2Mln32cMvmQ4ZTswxfXRwg6B85Dz4vM`. (`cmd /c` passes the file to `ssh-keygen` unchanged;
PowerShell's own pipe would change its line endings.) Then check the file you
downloaded against `SHA256SUMS`:

```powershell
Get-FileHash .\heraldvnc-server-<version>.exe -Algorithm SHA256
Select-String 'heraldvnc-server-.*\.exe' SHA256SUMS
```

The two hashes must be the same (`Get-FileHash` prints capitals, `SHA256SUMS`
small letters). On Linux, with `allowed_signers` from the README:

```sh
ssh-keygen -Y verify -f allowed_signers -I HeraldVNC-release -n file \
  -s SHA256SUMS.sig < SHA256SUMS
sha256sum -c --ignore-missing SHA256SUMS
```

`heraldvnc-server-<version>.spdx.json` is the release's bill of materials
(SPDX): the HeraldVNC commit it was built from, and every library the
installer brings with its version, for checking against security advisories.

## What the installer does

When the installer finishes, HeraldVNC is ready to use. You don't need to do
anything else. The installer:

1. Copies the programs to `C:\Program Files\HeraldVNC Server`. Only
   administrators can change that folder.
2. Writes the settings that match your answers.
3. Stores the password, if there is one. A HeraldVNC password is stored only as
   a salted hash.
4. Registers and starts the `HeraldVNC` service, or sets up user mode.
5. Adds a Windows Firewall rule for the port, open only to the addresses you
   chose.
6. Checks that the server is listening. The last page shows the address and
   port to connect to.

## Installing with the wizard

Run the installer and answer the questions.

1. **How is this PC used?**
   - *Someone sits at it*: the person at the PC is told about every connection
     and can refuse it.
   - *Nobody sits at it* (a server or kiosk): the Unattended PC mode. Nobody is
     asked, and no notice pops up. The tray icon and the logs still record
     every connection.
   - *Both*.
2. **Who connects, and how should it run?**
   - *Computers on my local network*.
   - *An Apache Guacamole gateway*: enter its address.
   - *Both* (the default).

   The firewall rule follows this answer. It covers the Domain and Private
   network profiles. Public networks stay closed unless you tick them. The same
   page sets the port (5900 unless you change it).

   **How it runs** is asked on this page too:
   - *Always, as a service* (the default): HeraldVNC starts with Windows and
     works before anyone signs in, at the sign-in screen too. Its settings are
     the PC's, and only administrators can change them.
   - *Only when I am signed in* (user mode): HeraldVNC runs in your own session,
     with your own settings, and only while you are signed in. Nobody can
     connect at the sign-in screen or after you sign out. *Start automatically
     with Windows* (ticked) starts it each time you sign in.
3. **How secure?** Pick one of three profiles:

   | | Locked down | **Standard** (default) | Legacy |
   |---|---|---|---|
   | Who decides | The person at the PC must approve each connection; without approval nobody gets in. While the PC is locked or nobody is signed in, a remote user can only watch the lock screen until someone signs in and approves; refused or unanswered, they are disconnected | The remote user can watch at once and gets control after 10 seconds unless the person at the PC refuses | Everyone gets control; the notices say so |
   | Login | Windows accounts only (no shared password) | Windows accounts or the HeraldVNC password | The classic VNC password (8 characters at most) |
   | Encryption | RSA-AES, 256-bit | RSA-AES | **None** |
   | For | PCs with sensitive data | Most PCs | Old viewers that can't do anything else |

   **Advanced** opens every setting the profile chooses (access, notifications,
   remote control, logging). Each control starts at the value the profile gives.
   Only settings you change are written.
4. **Password.** What this page asks depends on the profile:
   - **Standard:** type the HeraldVNC password twice. Long passwords are
     welcome (up to 255 characters).
   - **Locked down:** choose who may connect instead: administrators, the
     "HeraldVNC Users" group, or a group you name.
   - **Legacy:** set the classic password. It is *obfuscated, not secret*, and
     the session isn't encrypted.
5. **Ready to install.** The page sums up your choices in plain words, so check
   them here. Anything risky is shown in red, such as no password at all.

The last page shows the address and port. Its "Open the HeraldVNC settings" box
opens the settings tool, where every setting can be changed later.

### Upgrading

If HeraldVNC is already installed, the wizard asks whether to keep your
settings (the default) or choose them again. Keeping them updates only the
programs. Your settings and password stay as they are.

### Uninstalling

Use *Settings → Apps* or *Control Panel → Programs*. The uninstaller asks
whether to keep the settings (the default) or delete them. Deleting removes the
settings, the stored password, the HeraldVNC Users group, the logs and the
server's key. Keeping them keeps the group and its members too, so a later
install lets the same people in. A silent uninstall keeps the settings unless
you pass `/REMOVESETTINGS`.

## Installing on many PCs

Everything the wizard asks can also be given on the command line or in a file
named `heraldvnc-config.ini`. With `/SILENT` or `/VERYSILENT` nothing is
asked. The defaults are Standard, the service, port 5900 and the local network.
Standard still needs a way to log in (see "Passwords"). A silent install that
gives none fails with exit code 105. It doesn't install without a password.

Precedence, highest first: **arguments, the ini file, the profile, the existing
settings** (on an upgrade).

### Arguments

| Form | Meaning |
|---|---|
| `/Key=value` | An install option (the `[Install]` keys below) |
| `/S:Key=value` | A server setting, by its registry name |
| `/P:Key=value` | A policy value (it wins over the setting, and the settings tool shows it grayed out) |
| `/Key` | An on/off option, turned on |
| `/CONFIG=path` | The ini file to read. A network share is fine. Without it, the installer reads `heraldvnc-config.ini` next to itself, if there is one |

Names are not case-sensitive. The installer's own switches (`/SILENT`,
`/VERYSILENT`, `/DIR=`, `/LOG=`, `/SUPPRESSMSGBOXES`, …) work as usual.

Example: Standard, a service that a Guacamole gateway and the local network can
reach, with one random password per PC:

```bat
heraldvnc-server-1.0.1.exe /VERYSILENT /LOG=C:\Windows\Temp\heraldvnc-install.log ^
  /Profile=Standard /Who=Both /Gateway=10.0.5.20 ^
  /RandomPassword /PasswordDir=\\fileserver\it$\heraldvnc-passwords
```

### `heraldvnc-config.ini`

```ini
[Install]
Profile=Standard          ; Locked, Standard or Legacy
Use=Both                  ; Attended, Unattended or Both
Who=Both                  ; Network, Guacamole or Both
Gateway=10.0.5.20         ; the gateway's addresses (needed for Guacamole or Both)
Port=5900
Mode=Service              ; Service or User
Autostart=1
;Firewall=subnet          ; subnet, any, none, or a list: 10.0.0.0/24, 10.0.5.20
;PublicNetworks=0         ; 1 also opens the rule on public networks
;AllowedGroup=HeraldVNC   ; administrators, HeraldVNC, or a group name
PasswordHash=pbkdf2-sha256$...   ; see "Passwords" below

[Settings]
; any server setting by its registry name
NotificationSeconds=8
BannerSize=Large

[Policy]
; values users can't change in the settings tool
AccessMode=RequireViewOnly
```

The ini file can be saved as UTF-8 or as Notepad's "Unicode" (UTF-16). Lines
starting with `;` or `#` are comments. The settings tool can write your current
settings out as an ini file: run `heraldvnc-setup -export [file]`, or
`heraldvnc-config -export [file]`.

**Install options** (`[Install]`, or `/Key=` on the command line):

| Key | Values | Default |
|---|---|---|
| `Profile` | `Locked`, `Standard`, `Legacy` | `Standard` |
| `Use` | `Attended`, `Unattended`, `Both` | `Both` |
| `Who` | `Network`, `Guacamole`, `Both` | `Both` with a `Gateway`, else `Network` |
| `Gateway` | addresses or ranges, comma-separated | none |
| `Port` | 1–65535 | 5900 |
| `Firewall` | `subnet`, `any`, `none`, or addresses | from `Who` |
| `PublicNetworks` | 0 / 1 | 0 |
| `Mode` | `Service`, `User` | `Service` |
| `Autostart` | 0 / 1 | 1 |
| `AllowedGroup` | `administrators`, `HeraldVNC`, or a group name | administrators and HeraldVNC Users |
| `Reconfigure` | 0 / 1: on an upgrade, apply the profile and answers again | 0 |
| `Password`, `PasswordHash`, `ReadOnlyPasswordHash`, `LegacyPassword`, `RandomPassword`, `AccountsOnly`, `AllowEmptyPassword`, `PasswordDir` | see "Passwords" | |

**Combinations the installer refuses:** `Use=Unattended` with Locked down or a
Require mode, since with nobody at the PC to approve, nobody could ever
connect. `Who=Guacamole` or `Both` without a `Gateway`.

### Passwords

Choose one way per install:

| Way | How | Notes |
|---|---|---|
| Windows accounts only | `AccountsOnly=1` (Standard), or Locked down | No shared secret, so this is best for fleets. Who may log in: `AllowedGroup`. Locked down is accounts only anyway; it accepts `AccountsOnly=1` too, so one script can switch between the two profiles |
| A HeraldVNC password, hashed | `PasswordHash=pbkdf2-sha256$…` | Make the hash once with `heraldvnc-setup -hash` (it asks for the password). The hash is safe in an ini file or on a command line |
| A random password per PC | `RandomPassword=1` `PasswordDir=<folder>` | 20 characters (8 for Legacy). Each PC writes `<hostname>.csv` with its host name, addresses, port, password and time. Needs `Mode=Service` |
| A plain password | `Password=…` | **Avoid on the command line**: Setup's `/LOG` and process lists can see it. In an ini file it is hashed on the spot |
| Legacy's classic password | `LegacyPassword=…` | At most 8 characters, obfuscated, not secret |
| No password | Legacy with `AllowEmptyPassword=1` | Shown in red. Anyone who can reach the port gets in |

For `PasswordDir`, use a folder that only IT can read. The installer warns
when ordinary users can read it.

To put the records of all PCs into one table, run `merge-passwords.ps1` from the
HeraldVNC Server folder (the script isn't signed yet, hence `-ExecutionPolicy Bypass`):

```powershell
powershell -ExecutionPolicy Bypass -File "C:\Program Files\HeraldVNC Server\merge-passwords.ps1" -Folder \\fileserver\it$\heraldvnc-passwords -Out C:\Secure\heraldvnc.csv
```

It sorts the PCs by host name, and names any file that isn't a password record
(exit code 1). Without `-Out` it writes the records to the pipeline, for your
vault's own import command. The table holds every password, so keep it as
restricted as the folder. Move the passwords into your password vault, then
delete the files.

### Only one account

For a PC where exactly one person may connect, and nobody else, administrators
included: choose **Locked down** (Windows accounts only, no shared password)
and name that one account as the only one allowed:

```bat
heraldvnc-server-1.0.1.exe /Profile=Locked /S:PlainUsers=jane
```

or in the ini file, under `[Settings]`, `PlainUsers=jane`. The name is the
Windows account's user name on that PC, as it is typed to sign in to HeraldVNC
(not case-sensitive). Leave `AllowedGroup` out: it always adds the
Administrators group.

This replaces both defaults: neither the Administrators group nor the
"HeraldVNC Users" group can log in, even if someone is added to them later.
To allow a second person, add their name: `PlainUsers=jane,sam`.

### Exit codes

`0` means success. Inno Setup's own codes are 1–8. HeraldVNC's codes:

| Code | Meaning |
|---|---|
| 101 | An argument that isn't one |
| 102 | The ini file is missing or isn't text |
| 103 | An unknown key |
| 104 | A bad value |
| 105 | A password problem (none given where one is needed, too long, …) |
| 106 | Values that can't go together |
| 107 | The service couldn't be set up |
| 108 | The server isn't listening after the install |
| 109 | The password record couldn't be written (`PasswordDir` missing) |
| 110 | The settings couldn't be written (rolled back) |
| 111 | The install folder could be changed by ordinary users |

Unknown keys and bad values are never ignored. The log (`/LOG=`) names the key
and the line, but never a password.

## After installing

- **Settings tool:** *Start → HeraldVNC Server → HeraldVNC settings*. Changing
  the service's settings asks for administrator rights.
- **Tray icon:** it shows that HeraldVNC is running and blinks red while anyone
  is connected. Click it to see who is connected.
- **Logs:** `%ProgramData%\HeraldVNC` (service) or `%LOCALAPPDATA%\HeraldVNC`
  (user mode). Turn on the log file with the `Log` setting, for example
  `*:file:100`.
- **Viewers:** the HeraldVNC Viewer and other current VNC viewers that support
  RSA-AES. Older viewers only work with the Legacy profile. The HeraldVNC
  Viewer is a separate download: `heraldvnc-viewer-<version>.exe` installs it
  for the current user without administrator rights (`/ALLUSERS` installs it
  for everyone, with them), and `heraldvnc-viewer-<version>.zip` holds the
  same files to run without installing. On the first connection to a server
  the viewer shows the server's key fingerprint: compare it with the one on
  the Security page of the server's settings.

How access modes, notifications and logins behave in detail:
[`SERVER-WINDOWS.md`](SERVER-WINDOWS.md).

Apache, Apache Guacamole and Guacamole are trademarks of the Apache Software
Foundation. HeraldVNC is not affiliated with or endorsed by the Apache Software
Foundation.
