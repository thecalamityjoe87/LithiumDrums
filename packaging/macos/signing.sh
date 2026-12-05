# Code signing and notarization helpers, sourced by scripts/package.sh and
# packaging/macos/build-pkg.sh. Each does nothing unless its variable is set:
#   LITHIUM_SIGN_APP="Developer ID Application: Isaac Joseph (TEAMID)"
#   LITHIUM_SIGN_INSTALLER="Developer ID Installer: Isaac Joseph (TEAMID)"
#   LITHIUM_NOTARY_PROFILE=<profile saved with: xcrun notarytool store-credentials>
# Notarization needs both signatures: Apple rejects unsigned code.

# Signs a bundle or a bare executable with the hardened runtime and a secure
# timestamp, both required for notarization. No --deep: each bundle holds a
# single binary, and Apple advises against --deep for signing. The
# standalone app has no audio inputs, so it needs no entitlements.
sign_code() {
    [[ -n "${LITHIUM_SIGN_APP:-}" ]] || return 0
    codesign --force --timestamp --options runtime --sign "$LITHIUM_SIGN_APP" "$@"
    codesign --verify --strict "${@: -1}"
}

# Submits a .pkg, .zip or .dmg for notarization and waits. On rejection it
# prints Apple's log, which names the files at fault, and fails. A .pkg gets
# the ticket stapled to it so it installs offline too; a .zip can't hold one,
# so Gatekeeper fetches its ticket online.
notarize() {
    [[ -n "${LITHIUM_NOTARY_PROFILE:-}" ]] || return 0
    local file="$1" output id
    output="$(xcrun notarytool submit "$file" --keychain-profile "$LITHIUM_NOTARY_PROFILE" --wait 2>&1)" || true
    echo "$output"
    if ! grep -q "status: Accepted" <<< "$output"; then
        id="$(sed -n 's/^ *id: *//p' <<< "$output" | head -n 1)"
        [[ -n "$id" ]] && xcrun notarytool log "$id" --keychain-profile "$LITHIUM_NOTARY_PROFILE" >&2
        echo "Notarization failed for $file" >&2
        return 1
    fi
    if [[ "$file" == *.pkg || "$file" == *.dmg ]]; then
        xcrun stapler staple "$file"
    fi
}
