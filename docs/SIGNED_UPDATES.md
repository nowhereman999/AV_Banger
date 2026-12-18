# Signed software updates

## Installing an update

V1.0.1 is the first image with a trusted public key. Back up custom media and disks.
Use a verified fresh image for an older card. A V1.0 or RC installer cannot authenticate
the new format. Never rename a signed file to the old archive name or put an unsigned
bootstrap on the guest share. Keep older cards isolated from untrusted clients.

On a signed installation with writable root, copy one newer official
`avbanger-update.avb` to the top level of AVBANGER. Wait for copying to finish,
then reboot. Keep power connected until READY returns. Confirm the new version
at bottom right. A separate CoCoSDC card still needs manual disk updates.

Check `sudo journalctl -u avb-updater -b` on the Pi after a rejection.
The shared UPDATE_RESULT.txt is convenient but anyone with share access can edit it.
Unsigned legacy archives are ignored at boot. A missing key, invalid signature,
older release or repeated update fails verification before software replacement.
The updater stages local and HTTPS requests for the next boot. It backs up
system files and records an unfinished transaction before replacing anything.
A power cut during installation triggers restoration on the next boot. Missing
or stalled service heartbeats during the initial check trigger automatic system
rollback. With USB absent, the check accepts a stable adapter-waiting launcher
and renderer. This does not verify actual media playback. Check UPDATE_RESULT.txt
for the outcome. If the backup is corrupt, use the previous card. The release
counter stays advanced even after automatic recovery. Rollback leaves
the highest installed counter and user data in place. To reinstall after rollback
use a newer signed release or a verified fresh card.

Signing protects software authenticity. It leaves the contents readable. It does
not protect user media from guest writes, secure a compromised Pi, or authenticate
the initial card image. Keep guest shares on trusted networks only.

## Release maintainers

Use OpenSSL 3 or later. The encrypted Ed25519 private key belongs on a trusted
signing machine outside the checkout. Back it up offline and keep the passphrase
separately. Never include either in CI, a Pi, an archive or a support message.
Do not regenerate the official key for each release. Independent forks need their
own key pair and fresh trust provisioning. The interactive create-release-key.sh
script refuses an existing public key or key directory.

Review the build inputs, set VERSION and increase deploy/image/files/update-sequence
once per release. Commit the public key and sequence before preparing the image.
The first V1.0.1 test image used sequence 1. Sequence 2 is reserved for the
private signed boot test. Sequence 3 was the initial signed candidate. Sequence 4 added hardware defaults. Sequence 5 added remote Power handling. V1.0.1 sequence 6 adds PAIR.BAS to all six mirror disks. Sequence 7 removes the local setup login timer. Sequence 8 was a V1.0.2 test build. The V1.0.2 release uses sequence 9. V1.1.0 uses sequence 10. V1.2.0 uses sequence 11. V1.3.0 uses sequence 12. Increment the counter for every subsequent signed update.
Use tools/image/make_update.py with the complete cumulative inputs, --version final,
--sequence matching the image, --signing-key pointing to the encrypted private file,
and --out pointing to avbanger-update.avb. Enter the passphrase only at the local
OpenSSL prompt. The builder verifies against the checked-in public key before
publishing the output file. Never sign user-submitted payloads without review.

The wire format is ASCII AVB-SIGNED-1 plus LF, an unsigned 64-bit big-endian
sequence, a 64-byte Ed25519 signature, then the gzip tar payload. The signed message
is the header including sequence followed by the raw SHA-256 digest of the payload.
The verifier snapshots bytes privately, checks authenticity before opening tar,
then checks architecture, allowed destinations and file hashes. The trust files in
/etc/avb-update are outside the share and package destination list.
Keep the private key recoverable. In case of compromise, suspend distribution
and provision a replacement trust anchor independently on clean cards.

## Verify the initial image

The V1.0.1 through V1.3.0 release key file `update-signing.pub` has SHA-256
`ca755b546730a8f6431253c75fc239a23041d6a7f5b13c43575fadc40dc390af`.
Use `openssl dgst -sha256 update-signing.pub` to check it.


Obtain the public key through a separately trusted channel. Compare its SHA-256
fingerprint with the one you saved independently. Download the image, Imager
manifest, SHA256SUMS.txt and SHA256SUMS.txt.sig. With OpenSSL 3 or later run

```sh
openssl pkeyutl -verify -rawin -pubin -inkey update-signing.pub -in SHA256SUMS.txt -sigfile SHA256SUMS.txt.sig
```

Stop on any error. Compare the hashes of the image and manifest against the
verified list with `openssl dgst -sha256` before use. With a complete release
directory the equivalent combined check is
`python3 tools/image/release_signature.py DIRECTORY --public TRUSTED_KEY`.
The checksum inventory authenticates the entire compressed image and manifest.
Imager checks the extracted bytes against the manifest. It does not perform
the Ed25519 check. Do not edit the manifest after signing.
