# Bounded boot diagnostics

RC6-r2 saves optional diagnostic summaries on the FAT boot partition, readable
on macOS, Windows and Linux. Copy the `AVB_BOOT_LOGS` folder when reporting a
boot problem. `boot-1` is newest; only three boots are retained.

Four JSON snapshots are scheduled at service start and 15, 60 and 180 seconds
later. Each is limited to 32 KiB; all logger-owned files total less than 512 KiB.
Completed captures are not repeated during the same boot. This is a short boot
capture, not continuous logging. Missing/read-only/full media and capture errors
do not block startup. Writes stop when free space is below 2 MiB at startup.

Reports contain model, release revision, uptime, service state/exit codes,
critical executable permissions, free space and counts of known error types.
Raw journal messages, network identifiers, command lines, Wi-Fi credentials and
keys are excluded. These summaries are intentionally less detailed than the
full Linux journal. Unexpected files and symlinks are preserved and disable
capture rather than being deleted.

Create an empty `AVB_NO_BOOT_LOGS` file in the boot partition to disable capture.
Existing logs remain until manually removed. Do not remove the card while the
Pi is powered: writing to FAT still carries a corruption risk on power loss.

The full RC6-r2 image enables the logger during sysinit after local filesystems
and journald. It runs independently of audio/video and provisioning. It cannot
capture firmware failures, failures before boot/root mounts, or guarantee a final
snapshot after a hard hang or power failure.

With the cumulative RC9 package, the systemd updater's completion banner
calls the new updater to install and start optional capture on the same boot.
The first log on older systems therefore begins partway through startup.
Earlier packages waited until the next boot. Later boots start it directly at sysinit. No changes to
serial timing, audio rendering, graphics protocol or the diagnostic disks.

## SSH diagnostics in RC6-r3

Format 2 adds the enabled and active flags for ssh.service, host key presence,
service and socket results, both OS key generators and a count of missing-key
messages. No key material, usernames or authentication logs are exported.
Check the last snapshot after normal startup. An early inactive state during
Imager provisioning is expected. If enabled SSH fails, inspect setup option 3
and the local journal with sudo journalctl -b -u ssh. A running service alone
does not confirm that a remote login succeeds.
