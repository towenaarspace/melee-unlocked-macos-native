#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Only for a fresh, GitHub-hosted Mac. Local signing uses sign_notarize.py directly.
set -euo pipefail
set +x
if [[ "${GITHUB_ACTIONS:-}" != true || "${RUNNER_ENVIRONMENT:-}" != github-hosted ||
      "${RUNNER_OS:-}" != macOS || "${GITHUB_REPOSITORY:-}" != Hero88go/melee-unlocked ]]; then
    echo "This step requires the project's hosted Mac release runner." >&2
    exit 1
fi
: "${MAC_CERTIFICATE_B64:?Missing signing certificate}"
: "${MAC_CERTIFICATE_PASSWORD:?Missing certificate passphrase}"
: "${MAC_NOTARY_KEY_B64:?Missing notarization API key}"
: "${MAC_NOTARY_KEY_ID:?Missing key ID}"
: "${MAC_NOTARY_ISSUER:?Missing issuer ID}"
umask 077
work=$(mktemp -d "$RUNNER_TEMP/mac-sign.XXXXXXXX")
keychain="$work/release.keychain-db"
password=$(/usr/bin/uuidgen)
previous=$(/usr/bin/security default-keychain -d user | sed 's/^ *"//;s/"$//')
cleanup() {
    if [[ -n "$previous" ]]; then
        /usr/bin/security default-keychain -d user -s "$previous" || true
        /usr/bin/security list-keychains -d user -s "$previous" || true
    fi
    if [[ -f "$keychain" ]]; then /usr/bin/security delete-keychain "$keychain" || true; fi
    /bin/rm -f "$work/signing.p12" "$work/notarization.p8"
    /bin/rmdir "$work" 2>/dev/null || true
}
trap cleanup EXIT
printf '%s' "$MAC_CERTIFICATE_B64" | /usr/bin/base64 -D > "$work/signing.p12"
printf '%s' "$MAC_NOTARY_KEY_B64" | /usr/bin/base64 -D > "$work/notarization.p8"
unset MAC_CERTIFICATE_B64 MAC_NOTARY_KEY_B64
/usr/bin/security create-keychain -p "$password" "$keychain"
/usr/bin/security set-keychain-settings -lut 7200 "$keychain"
/usr/bin/security unlock-keychain -p "$password" "$keychain"
/usr/bin/security import "$work/signing.p12" -P "$MAC_CERTIFICATE_PASSWORD" -k "$keychain" -T /usr/bin/codesign >/dev/null
unset MAC_CERTIFICATE_PASSWORD
/usr/bin/security set-key-partition-list -S apple-tool:,apple:,codesign: -s -k "$password" "$keychain" >/dev/null
unset password
/usr/bin/security list-keychains -d user -s "$keychain"
/usr/bin/security default-keychain -d user -s "$keychain"
/usr/bin/xcrun notarytool store-credentials mac-release --key "$work/notarization.p8" \
    --key-id "$MAC_NOTARY_KEY_ID" --issuer "$MAC_NOTARY_ISSUER" >/dev/null
unset MAC_NOTARY_KEY_ID MAC_NOTARY_ISSUER
/bin/rm -f "$work/signing.p12" "$work/notarization.p8"
python3 -B port/mac/sign_notarize.py --profile mac-release
