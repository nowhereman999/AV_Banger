# Install and set up AV_Banger on a Raspberry Pi

AV_Banger turns a Raspberry Pi into an HDMI graphics and audio companion for a
CoCo. The image already contains AV_Banger and its dependencies: you do not need
to compile it or install Raspberry Pi OS separately.

**V1.1.0** targets Raspberry Pi 3, 4 and 5. Sequence 10 was tested as a fresh installation and upgrade on Pi 4. Pi 3 development testing included PLAY and SOUND on a CoCo 3.
Pi 5 and some CoCo memory combinations still need physical verification.

**File sharing starts disabled.** Use only a trusted network. Guest sharing permits anyone with access
to change files, including pending software updates. Keep the Pi offline
on shared or public networks. Verify downloads against a trusted checksum.

**Adding your own movies, music, and songs (two easy ways):**
1. **Over your network (Samba):** [Enable sharing](#network-media-share-and-pi-maintenance-console) first. Look at the green AV_Banger ready screen for the exact
   `SMB://<HOST>.LOCAL` and `SMB://<IP>/AVBANGER` addresses and copy files into `movies/`,
   `music/`, `songs/`, `chip/`, or `sfx/`.
2. **Directly on Mac or PC (no network needed):** Send `PRINT #-2,"POWEROFF NOW"` from
   your CoCo, wait for the Pi LED to stop flashing, plug the microSD card into your Mac or
   PC, and drag files straight into the **`AVBANGER`** exFAT drive (`movies/`, `music/`,
   etc.). Safely eject and boot the Pi again.

**Optional read-only Linux root:** Because `/sbdata` lives on its own exFAT partition,
advanced users can optionally protect the 3 GiB Linux OS partition against power cuts via
SSH (`sudo avb-ro-root enable` / `disable` / `status`) while keeping `AVBANGER` writable.

**Signed updates from V1.0.1 onward.** Start with a verified fresh image
if you have V1.0 or earlier. Back up your custom disks and media first.
On a signed installation with writable root, copy a newer official
`avbanger-update.avb` to the root of AVBANGER. Wait for the copy to finish,
then reboot. Check the READY version. See [signed updates](../SIGNED_UPDATES.md).

For the CoCo 3 serial fix, copy the new disks/AVBMIR3.DSK from the
release folder or AVBANGER share to your CoCoSDC or FlashAir. A separate
CoCo disk stays unchanged when the Pi updates. Power-cycle the CoCo 3
and run AVBMIR3 from the new disk.
Rollback restores system files only. It leaves the refreshed disks and
seeded media on AVBANGER.

Always use the manifest/checksums supplied with the particular release; do not assume a
newer source checkout changes an existing `.img` file.

## What you need

- A Raspberry Pi covered by the image release, its suitable power supply, and an
  HDMI display and cable appropriate to that Pi.
- A microSD card of 16 GB or larger, plus a card reader. Writing the image erases
  the selected card. Back up any files you want to keep first.
- A Mac, Windows or Linux computer running Raspberry Pi Imager.
- A USB keyboard connected to the Pi for first-time setup. The CoCo keyboard
  cannot answer the Pi's setup questions.
- For CoCo use: a compatible USB serial adapter and correctly wired CoCo serial
  cable, plus a way to load the supplied CoCo software, such as CoCoSDC.
- Optional: Wi-Fi details or an Ethernet connection, for remote access and file
  transfers. A network connection is not required for normal CoCo operation.

Imager preconfiguration can complete setup without entering local menus. Keep
HDMI and a USB keyboard available for the fallback if provisioning is missing or fails.

Service-start status messages are disabled in the updated recipe so they do not
overwrite setup menus. Expansion progress and errors are still printed explicitly.
Use the Imager-setup candidate for preconfiguration and automatic startup.
The earlier simplified-setup image always shows the local setup menu.

## Choose a USB serial adapter

**We recommend a PL2303-based USB-to-RS-232 adapter for direct connections on
both Raspberry Pi 3 and Raspberry Pi 4.** Use a real RS-232 adapter and a
correctly wired CoCo serial cable, not a bare TTL USB-UART board.

The following results were hardware-tested with the updated CoCo 2 mirror
helper (6 December 2026):

| Adapter | Raspberry Pi 3 | Raspberry Pi 4 |
|---|---|---|
| **PL2303** | Works directly | Works directly |
| **MosChip MCS7715 (`9710:7715`)** | Works directly | Works through a USB hub; direct connection failed |

These results describe the tested adapters and boards, not every product sold
with these chipset names. The MosChip hub test used an Apple keyboard's built-in
USB hub. Direct detection also failed on the tested Pi 4 Rev 1.1 with stock
Raspberry Pi OS kernels 6.6.51 and 6.18.65; it is not specific to AV_Banger.
We do not recommend firmware downgrades as an installation step. Choose the
PL2303 for a direct Pi 4 connection. Pi 5 adapter testing remains pending.
See [serial wiring and electrical levels](../SERIAL.md) for cable details.

## 1. Configure and write with Raspberry Pi Imager

Download the [manifest](https://github.com/nowhereman999/AV_Banger/releases/download/v1.1.0/AV_Banger.rpi-imager-manifest) and follow the [verification instructions](../SIGNED_UPDATES.md).

### Load the manifest in Imager

The manifest tells Raspberry Pi Imager which image to download and enables the
customization pages. Leave the downloaded file in your **Downloads** folder.

1. Launch **Raspberry Pi Imager** directly. On a Mac, open **Finder → Applications → Raspberry Pi Imager**.
2. Click **App Options** in the lower-left corner of Imager.
3. Find **Content Repository** and click **Edit**.
4. Select **Use custom file**. This opens a file picker.
5. Choose **Downloads** in the sidebar, or browse to the folder where you saved the file. On a Mac, press **Option+Command+L** to jump to Downloads.
6. Select `AV_Banger.rpi-imager-manifest` and click **Open**.
7. Click **Apply & Restart**. When Imager reopens, check that the device list shows Raspberry Pi models.

On macOS with Imager 2.0.12, double-clicking the manifest opened Imager with
an empty device list and **Next** disabled during testing. Loading the same
file through **App Options** restored the list. If you see this, start at step 2.

### Choose your Pi and write the card

1. Choose your Pi and **AV_Banger V1.1.0**. Select the spare microSD card. Writing erases it.
2. Set a unique device name, keyboard/layout and timezone, then your own username
   and password. Configure Wi-Fi/country if wanted. Ethernet uses DHCP normally.
3. Enable SSH if wanted and choose an authentication option as described below.
   AV_Banger does not require Raspberry Pi Connect or a network for normal CoCo use.
4. Write and allow verification to finish. Review the **Write complete!** screen
   described below before removing the card.

### Choose SSH authentication in Imager

SSH lets you maintain the Pi from another computer. Leave **Enable SSH** off if
you do not need remote access.

- **Use password authentication:** choose this if you do not already have an SSH
  key or prefer to sign in with a password. Use the username and password you
  entered on Imager's **User** page. You do not need to create an SSH key.
- **Use public key authentication:** choose this if you have an SSH key pair on
  the computer you will connect from. If Imager shows a configured key, click
  **SHOW** and confirm it is your intended public key. If none is listed, add
  your public key (usually a file ending in `.pub`), or choose password
  authentication instead. The matching private key stays on your computer;
  never paste the private key into Imager.

A prefilled key is not guaranteed on another computer. Confirm that you have
its matching private key before selecting public-key authentication. With this
option, SSH uses the key instead of your Pi account password; an encrypted
private key may still ask for its passphrase. Keep the Pi account password for
local login and `sudo` administration.

Click **NEXT** to keep these settings; do not choose **Skip customisation**.
Neither authentication option requires Raspberry Pi Connect.

The public manifest downloads the compressed image directly from GitHub.
You do not need to run any scripts to load it into Imager.

If you instead write the `.img` through **Use custom**, skip customization, or
leave the account incomplete, AV_Banger falls back to the local text setup below.
There is no shared username, password, Wi-Fi profile or SSH key in the image.

### Check the Write complete screen

Imager's **Write complete!** screen lists your chosen Pi model, AV_Banger image
and storage device. Under **Customisations applied**, check that the settings you
selected are listed. With all optional settings enabled, Imager 2.0.12 shows:

- Hostname configured
- Localisation configured
- User account configured
- Wi-Fi configured
- SSH enabled

Wi-Fi and SSH need not appear if you deliberately left them unconfigured or off.
This confirms Imager wrote the configuration to the card; the Pi still needs to
apply it during first boot. It does not yet confirm a working Wi-Fi or SSH connection.

If the screen says **The storage device was ejected automatically. You can now
remove it safely**, click **FINISH** and remove the card. No additional eject is
needed. Otherwise, safely eject it using your computer before removing it.
Insert the card into the powered-off Pi and follow the next section.

## 2. Connect and power on the Pi

With Pi power disconnected, insert the newly written card. Connect the HDMI
monitor, USB keyboard and, if available, the USB serial adapter and Ethernet.
Turn on the monitor and select the correct HDMI input before powering the Pi.

Keep power connected throughout first boot. This boot does more work than
subsequent boots; the duration depends on the card and Pi. There is no fixed
completion time or whole-process percentage countdown.

## 3. Watch the storage setup

Early Linux messages may appear first. AV_Banger then prints:

```text
AV_Banger first boot: Preparing storage.
Keep the power connected until setup finishes.
```

The exact line wrapping may vary. You will see the card capacity in bytes and
these four stages:

| Stage | What the Pi is doing | What you do |
|---|---|---|
| 1/4 | Checking the existing filesystem | Wait. |
| 2/4 | Extending the root partition to fill the card | Wait. |
| 3/4 | Expanding the filesystem | Wait; tool progress appears when available. |
| 4/4 | Checking the expanded filesystem | Wait for the completion message. |

Successful expansion ends with:

```text
AV_Banger first boot: STORAGE READY: ... bytes.
Continuing to account and network setup.
```

The filesystem is expanded before it is mounted for normal use. A marketed
64 GB card has roughly 59.6 GiB of total capacity; the root filesystem is slightly
smaller because of the boot partition and filesystem overhead. Available free
space is smaller again because AV_Banger and Linux occupy some of it.

If you see **STOPPED**, expansion has not completed successfully. Photograph the
message and request support. Do not treat a blank screen or a pause as permission
to unplug power. If a recovery shell is available, follow its safe shutdown
instructions before removing the card.

## 4. Imager configuration and fallback

After storage expansion, first boot prints **Applying Raspberry Pi Imager
settings**. The existing Raspberry Pi OS tools apply the account, hostname,
keyboard/timezone, SSH and Wi-Fi settings. No cloud-init or new runtime packages
are added. If you configured Wi-Fi in Imager, provisioning also enables the saved
Wi-Fi radio state so the profile can connect automatically. Ethernet remains
available. Omitting Wi-Fi does not force the radio on. Successful provisioning prints **Configuration complete** and reboots
automatically once. The following boot starts AV_Banger without repeating the
keyboard/account prompts or showing the setup menu.

If Imager settings are missing, the normal keyboard/account setup and seven-option
menu run instead. If provisioning fails partway through, a brief message explains
that local setup will follow, then the Pi reboots into that fallback. Already
applied settings are preserved; an account that was successfully created is not
requested again. No network connection is required to finish locally.

Use arrow keys, Tab and Enter on the Pi's USB keyboard. The account is for Pi
maintenance, separate from CoCo BASIC. Failed-provisioning diagnostics are saved
root-only in `/var/lib/avbanger/imager-setup.log`; secrets are not printed on HDMI.
An unsupported future Imager script format also falls back safely.

Storage expansion or write errors still stop startup; they do not trigger a
configuration menu over an unhealthy filesystem. Photograph such errors.

## 5. Use the AV_Banger setup menu

The fallback path shows this menu after account setup. Successful Imager
configuration skips it. For later maintenance use **Ctrl+Alt+F3** or `sudo avb-config`.
The first-boot fallback choices are listed below.

| Choice | Displayed option | Action |
|---|---|---|
| 1 | Keyboard layout | Configure the USB keyboard used for Pi setup. |
| 2 | Wi-Fi and network | Set Wi-Fi country, join a network, or edit saved Wi-Fi/Ethernet connections. |
| 3 | SSH remote access | Explicitly enable or disable SSH; shows current status. |
| 4 | Device name | Give this Pi a unique hostname, such as `avb-coco2`. |
| 5 | Network, storage and service status | Show addresses, root capacity/free space, and failed services. |
| 6 | Finish setup and start AV_Banger | Save completion and start AV_Banger. |
| 7 | Shut down safely | Unfinished setup resumes at the next boot. |

Use the arrow keys, Tab and Enter on the Pi's USB keyboard. These are Pi settings,
not the CoCo numbered test menu. Cancel/Back returns without completing setup.
The full Raspberry Pi configuration menu is no longer part of this flow.

### Optional Wi-Fi and SSH

In **2**, first select **Set Wi-Fi country** and enter your two-letter country
code (for example CA, US or GB). Then choose **Join or activate a connection**,
select your network and enter its password in NetworkManager's dialog. Use
**Edit saved Wi-Fi / Ethernet settings** only when you need custom settings.
Ethernet normally connects automatically. Existing Ethernet stays active unless
you explicitly edit or deactivate it in the network tool.

In **3**, select **Enable SSH** for remote administration. SSH is optional and
is not enabled by default. This does not import a key or change your password.
Disabling SSH stops both service and socket activation.

In **4**, choose a distinct name for each Pi; the name takes full effect after
reboot. In **5**, record its addresses. A missing network address does not prevent
CoCo use. The router normally assigns the IP address automatically. Raspberry Pi
Connect is not included or required.

Service-start messages are suppressed both by the image boot setting and while
the setup menu runs. Explicit storage progress/errors remain visible; failed
services are shown in option 5, and detailed logs remain in the system journal.
No additional packages are needed for this menu.

Once SSH is enabled and the Pi is reachable, connect from a terminal on your
computer, replacing the example names:

```sh
ssh yourname@192.0.2.123
```

Use the username configured in Imager or created during local setup. With
password authentication, enter that Pi account password. With public-key
authentication configured in Imager, connect from the computer holding the
matching private key. The local setup menu only enables/disables SSH; it does
not import keys or switch authentication methods.

### Finish setup

Choose **6**. You should see:

```text
SETUP COMPLETE. Starting AV_Banger.
```

AV_Banger then takes over HDMI. No desktop installation is needed.
The bottom left shows the Pi model and installed RAM (for example, `PI 4B 2GB`).
The model appears alone if firmware does not report the memory size.
The software version stays at the bottom right.
The READY screen stays visible during music, sound effects and other
audio-only commands. You can still read the network address and check
the USB serial status while listening. The first graphics command,
movie playback or MIRROR takes over the display. USB serial status
refreshes once per second while the welcome screen is visible. It uses the Pi's offline hardware
database and short model names. Look for PROLIFIC PL2303 067B:2303 or
MOSCHIP MCS7715 9710:7715. The USB SERIAL PORT line and device name
share one colour. Two ports show both labels, more show a count. Colour describes overall readiness, not which adapter is in use.

- Green READY means a USB serial port is visible and AV_Banger reports an open
  non-fallback port. Run MIRROR to verify the CoCo end of the link.
- Yellow NOT READY means a port is still waiting to open, a recognised adapter has
  no port, or status is unavailable. Allow a few seconds for startup.
- Red NO USB SERIAL ADAPTER DETECTED means no supported port or recognised
  unbound adapter was found. A physically connected device may still be
  undetected if USB enumeration fails or its ID is unknown and no driver
  creates a port. GPIO availability is shown separately.

With the RC8 automatic reconnect launcher, turn off the CoCo
before moving its serial cable. Leave the Pi on. Remove the active USB
adapter and connect the replacement. Allow a few seconds for detection,
then start the CoCo and run its mirror program again. A working port stays
selected if you simply plug in a second adapter. An explicit AVB_SERIAL
setting restricts reconnection to that device. The Pi 4 MosChip hub
requirement on the tested board still applies.

## 6. Load the matching CoCo mirror disk

Transfer the appropriate `.DSK` file to the storage used by your CoCoSDC. The
Pi microSD card and the CoCoSDC storage card are separate devices; flashing the
Pi image does not copy anything to CoCoSDC or FlashAir.

The image includes the disks in `/usr/share/avbanger/disks`. With SSH enabled,
you can copy them to the current folder using Terminal on Mac/Linux or
PowerShell with OpenSSH on Windows:

```sh
scp 'yourname@192.0.2.123:/usr/share/avbanger/disks/*.DSK' .
```

Then copy the selected disk to CoCoSDC storage using your normal card-transfer
method. If disks are supplied separately with the release, you can use those
instead; keep the disk and Pi-image versions together.

| CoCo | Disk | BASIC program to run |
|---|---|---|
| CoCo 3, 128K or 512K | `AVBMIR3.DSK` | `AVBMIR3` |
| CoCo 2, 64K / 16K | `M2R64.DSK` / `M2R16.DSK` | `MIRROR` |
| CoCo 1, 64K / 32K / 16K | `M1R64.DSK` / `M1R32.DSK` / `M1R16.DSK` | `MIRROR` |

For a CoCo 3 with CoCoSDC:

```basic
DRIVE 0,"AVBMIR3"
RUN"AVBMIR3"
```

For a 64K CoCo 2:

```basic
DRIVE 0,"M2R64"
RUN"MIRROR"
```

Every mirror disk also includes:
- `RUN"PAIR"` — after starting the mirror, press **P** to scan. Hold Home and Back on the SHIELD remote until the light flashes. Check the device name and press **Y** on the CoCo to accept it or **N** to skip it. Test the buttons and press **Q** to quit. If already connected, the tester opens automatically.
- `RUN"AVBMENU"` — browse and play movies, music, and songs from your `AVBANGER` drive (with live pause/skip/stop controls for movies).
- `RUN"HUD"` — demo that overlays a live CoCo HUD (`TEXT`, `NUM`, `BAR`) on top of the first movie on your `AVBANGER` drive.
- `PRINT #-2,"POWEROFF NOW"` / `PRINT #-2,"REBOOT NOW"` — cleanly shut down or reboot the Pi from CoCo BASIC before removing power or moving the exFAT `AVBANGER` microSD card to a Mac/PC.

**Avoid old disks with the same name.** Use the `.DSK` files supplied beside this
image or copied from this Pi's `/usr/share/avbanger/disks`. An older `M2R64.DSK`
requests 52,000 baud and produces `LINK FAILED 226` with this daemon. Power-cycle the CoCo before changing helper versions. Flashing the Pi alone does
not update an existing CoCoSDC disk. Compare the supplied `disks/SHA256SUMS.txt` if
there is any doubt about which version is installed.

With this updated CoCo 1/2 helper loaded, a Pi reboot does not require a CoCo
reset. Wait for the Pi to finish starting, then enter `RUN"MIRROR"` once.
Startup retries the handshake once automatically if the first wake signal is
misdetected; it does not replay your BASIC commands. If
you selected the Pi's local console, run `sudo avb-display mirror` there first.
If the Pi is still unavailable, wait and retry after it is ready.

Use the **CoCo keyboard** from this point. After successful loading, type:

```basic
PRINT "HELLO FROM MY COCO"
```

Confirm that the text appears on HDMI. Try entering and listing a short BASIC
program. Normal `PRINT #-2` syntax remains available while mirroring.

Current mirror candidates target NTSC machines with Extended Color BASIC and
CoCoSDC/SDC-DOS 1.75. The 64K CoCo 2 has passed the tests listed above; CoCo 1
and 16K/32K CoCo 2 hardware tests remain pending. These helpers mirror
32×16 text, not CoCo 3 40/80-column modes. The loaders reclaim native bitmap
pages; HDMI graphics use Pi memory, but native CoCo bitmap programs may need
those pages reserved again. Follow the addresses shown by your own loader. They vary by model and memory size.

## Later boots and safe shutdown

After successful setup, expansion and the first-boot menu are skipped. Normal
boots use the quiet appliance path. Load the CoCo helper again after resetting
or powering on the CoCo. The Pi USB keyboard is for Linux maintenance; it does
not replace the CoCo keyboard for BASIC editing.

The current candidate has a writable filesystem. Use menu option **7** during
setup, or run this from an SSH session or a logged-in Pi console:

```sh
sudo shutdown -h now
```

Allow shutdown to finish before disconnecting power or removing the microSD.
To restart cleanly instead, use `sudo reboot`. Configuration can be revisited
from a logged-in Pi shell with `sudo /usr/local/libexec/avb-setup`.

## If something goes wrong

| Symptom | Next step |
|---|---|
| Device list is empty and Next is disabled | [Load the manifest through App Options](#load-the-manifest-in-imager) and click **Apply & Restart**. |
| Imager offers no username/Wi-Fi customization | [Load the manifest through App Options](#load-the-manifest-in-imager). Choosing the raw image through **Use custom** skips this setup path. |
| Storage shows STOPPED or filesystem errors | Photograph the full message and report it. Do not continue as though setup succeeded. |
| Black HDMI screen during first boot | Check monitor power, input and cable. Record the last visible message; do not interrupt possible filesystem work. |
| No IP address | Check Ethernet or Wi-Fi settings using menu 2, then inspect menu 5. Network access is optional for CoCo use. |
| SSH connection refused | Check the current address and whether SSH was enabled. Use your own Pi login name. |
| FAST LINK FAILED on the CoCo | Record the displayed status, disk filename, CoCo model/RAM and serial adapter model. Check the serial connection and Pi status. |
| Display works but audio does not | Record the Pi model, HDMI port/display and audio command. Pi 4/5 output selection is not yet hardware-qualified. |

If you can log in to the Pi, these commands collect useful information without
changing configuration:

```sh
avb-status
df -h /
journalctl -b -u avb-setup -u userconfig --no-pager
```

Include the image version, a photograph of any error, and this output in a
support report. Review logs before sharing publicly: they may contain your
username, hostname or network details. `avb-status` reports service state; it
cannot prove the CoCo link or HDMI audio is working.

## CoCo 2 first test with this candidate

Use the included canonical `M2R64.DSK` for a 64K CoCo 2 (or M2R16 for 16K).
The 32K CoCo 2 disk is a separate developer build.
Old 52,000 disks must be replaced when using this daemon. The Pi starts at 38400
and the helper negotiates 57600; do not configure the Pi to start at 57600.

Reset the CoCo to remove an older resident helper, mount the new disk, and run
`MIRROR`. Expect `COCO 2 64K MIRROR - 57600` with an idle cursor on HDMI. Try
text, backspace and LIST. `RUN"MIRTEST"`, key 1 runs 100 CLOCK queries. Graphics /
BREAK deliberately shows only `HDMI GRAPHICS` on a colored background; BREAK
should return to the BASIC text mirror. Repeat startup after power-cycling only
the CoCo while leaving the Pi running. Record any LINK FAILED status before retrying.

A black HDMI screen after finishing Pi setup can be normal until the CoCo starts
the mirror. It does not by itself prove the daemon is ready: `avb-status` and
`systemctl status cocomixer avbvideo` provide diagnostics over SSH or a Pi console.

## Network media share and Pi maintenance console

V1.1.0 starts with sharing off. No extra Imager or first-boot question is required.
Direct card access and CoCo commands work without networking.

1. From READY or the mirror press **Ctrl+Alt+F3** on the Pi USB keyboard (add Fn
   if needed). Wait for **AV_Banger setup** and enter the Pi administrator
   username and password, pressing Enter after each. Neither setup prompt
   has a time limit. The password stays hidden as you type. Enter your Pi password
   again if sudo asks. From an SSH terminal use **`sudo avb-config`** instead.
2. Select **5 Network file sharing**. Finish any file transfers before changing modes.
3. Choose **1 Password protected** and type a separate sharing password twice.
   Use the Pi owner username created in Imager or during first boot. Changing the
   share password leaves Pi login and SSH credentials alone.
4. Use the addresses in the confirmation box. In Finder press **Command-K**,
   enter `smb://YOUR-PI.local/AVBanger` and select **Registered User**.
   On Windows open `\\YOUR-PI.local\AVBanger` in Explorer. Use the local IPv4
   address in place of the hostname if necessary. Disconnect any cached guest
   session before signing in.
5. Select **5 Return to setup**, then **7 Return to AV_Banger**. Local setup
   releases HDMI back to the running renderer. SSH setup leaves HDMI alone.
   The selected sharing mode persists after reboot.

Sharing menu option **4** changes the sharing password. Option **3** stops
sharing and removes its advertisement. Option **2 Guest access** requires
confirmation and lets anyone who can reach the share read, change and delete
media, saved games and pending updates. Use password protection if a client
rejects guest access. Do not lower client security settings.

The authenticated share requires SMB signing and supports SMB3 encryption.
Access is limited to private, link-local and loopback addresses. This still
includes other devices on your home network. Keep TCP 445 off the Internet.
Each Pi needs a unique hostname. The share is limited to the AVBANGER media
volume. Neither sharing mode bypasses software signature checks.

To reach Linux while mirroring, press **Ctrl+Alt+F2 on the Pi USB keyboard**.
The console shortcut service explicitly stops the renderer, releases HDMI and
opens tty2. Log in with the account configured in Imager. This does not stop
cocomixer or bypass login. The listener does not log or store keyboard input.
If the keyboard uses media keys, include Fn. Replugged keyboards are detected.
From SSH the equivalent is `sudo avb-display console`.

To restore HDMI after maintenance, run `sudo avb-display mirror`. The CoCo
mirror state is retained by the daemon. Normal reboot starts HDMI as usual.
Use `sudo shutdown -h now` for safe shutdown. Do not unplug power while copying.
### Pi4 / CoCo2 receive timing candidate

The included CoCo2 disks correct a first-byte receive sampling error observed
with a PL2303 adapter on Pi4. Once loaded, leave the mirror idle for ten minutes,
then test typing/backspace and MIRTEST option 1 (CLOCK 100). This timing change
needs hardware confirmation. Pi4 HDMI audio naming and MosChip USB detection
remain separate unresolved qualification items.

The current CoCo 2 helper also prepares its receiver before transmitting the
request checksum, eliminating the blind transmit-to-receive interval. When
upgrading from an older disk, power-cycle the CoCo once before RUN"MIRROR":
the helper now reserves an additional 64 bytes. Use its printed EXEC addresses.

The latest CoCo 2 disks also reduce transmit preparation overhead while keeping
the prepared receive handoff. Compare typing and LIST responsiveness, then run
MIRTEST option 1 and leave the mirror idle for at least 15 minutes.

### HDMI audio device selection

The image launcher selects an available vc4 HDMI ALSA card by its stable ID
(`vc4hdmi` on Pi 3, `vc4hdmi0` or `vc4hdmi1` on Pi 4), preferring the
connector whose display advertises audio support. If both advertise audio,
HDMI0 is selected. Power on the intended display before starting AV_Banger.
After moving between HDMI connectors, restart `cocomixer` and rerun the CoCo
mirror loader. If no HDMI audio card exists, HDMI audio is disabled for that
launch and a diagnostic is logged; mirroring can still run. Pi 5 hardware
qualification remains pending.


### Changing the attached monitor

With the HDMI recovery update, changing monitors on the **same Pi HDMI port**
does not require rebooting the Pi or rerunning MIRROR. Power on the new monitor,
select its HDMI input, and reconnect the cable. Allow a few seconds for display
identification, mode selection, and the HDMI audio output to reopen. Graphics
and mirrored text are retained; native MODE 4 adopts the new dimensions the next
time MODE 4 is selected. Music continues advancing while the display is absent.

Before the CoCo takes over, the green startup screen shows the monitor name,
active resolution/refresh rate, and active HDMI audio channel count. Unknown or
invalid display identification is shown as unavailable. “AUDIO DEVICE: HDMI INACTIVE”
means an audio-capable sink and an open HDMI output have not both been confirmed;
it does not prove that a monitor lacks speakers. A TV's volume, mute, and input
selection still apply. The status panel yields to normal graphics or mirroring.

The daemon preserves the explicitly configured HDMI audio connector. Moving the
cable between the Pi's HDMI0 and HDMI1 sockets still requires restarting
`cocomixer` to select the new audio connector, then rerunning MIRROR. Two-monitor
routing is not part of automatic same-port monitor recovery.

Local reconnect/state-preservation and silent audio-reopen tests cover the new
logic. Physical Pi 4 hotplug testing and the older Insignia TV's intermittent
EDID problem remain to be checked; this change does not manufacture missing EDID
or audio capabilities. Pi 5 hardware qualification remains pending.

### Insignia identification compatibility

An exact compatibility rule handles the NS-24L240A13 EDID captured during
qualification: the TV sometimes presents a stable base block with an incorrect
checksum. When this specific data is detected twice, the Pi supplies a temporary
checksum-corrected copy to its display driver. The TV is never rewritten.
Other corrupt EDIDs are not accepted. The correction is released when the
monitor changes and is reevaluated on each boot. Normal monitors have no added
startup delay. See `docs/HDMI_EDID_RECOVERY.md` for evidence and test limits.

### Audio plays through HDMI by default

A connected HDMI TV/monitor that reports audio support becomes the automatic
audio destination once ready. You can use `PRINT #-2,"MUSIC 201"` or
`PRINT #-2,"SFX 'BEEP'"` without first issuing ROUTE. When HDMI audio is absent,
automatic audio uses the Pi's built-in 3.5mm headphone output, if available.
A Pi5 has no such jack; audio is silent until an output is available or explicitly
selected. Explicit ROUTE and SFX output choices remain fixed across monitor
changes. Restart AV_Banger to restore automatic choices after manual routing.

## Identifying your build

Starting with RC9, the lower right of the HDMI
welcome screen shows the product version and release in dark green.
The V1.1.0 label identifies the product release. The serial protocol has its own version number.
DEV indicates a development build or unavailable release data. Include
this corner in support photos before running MIRROR.

## Bluetooth remote Power button

Starting with sequence 5, BASIC can read Power as 116 through `REMOTE` on the NVIDIA
SHIELD Remote. The rule covers Bluetooth key devices with “remote” in
their name that Linux does not classify as full keyboards. Keyboard,
HDMI-CEC and physical Pi power controls keep their existing behavior.

**If a remote was connected during the update, reboot the Pi once more
before pressing Power.** Linux can keep watching an already connected
device until it reconnects. A fresh image includes the rules at first boot.
