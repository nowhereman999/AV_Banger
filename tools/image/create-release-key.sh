#!/bin/sh
# GPL-2.0-or-later. Run interactively on a trusted signing machine.
set -eu
umask 077
cd "$(dirname "$0")/../.."
pub=deploy/image/files/update-signing.pub
dir="$HOME/.avbanger-signing"
[ ! -e "$pub" ] || { echo "Public key already present. Stopping."; exit 1; }
mkdir -m 700 "$dir" || { echo "Will not overwrite an existing key directory."; exit 1; }
key="$dir/release.pem"
openssl genpkey -algorithm ED25519 -aes-256-cbc -out "$key"
openssl pkey -in "$key" -pubout -out "$dir/release.pub"
cp "$dir/release.pub" "$pub"
chmod 644 "$pub"
openssl dgst -sha256 "$pub"
echo "Public key ready. Keep an offline backup of $key and store the passphrase separately."
