#!/bin/bash
# Builds Velvet for TestFlight and uploads it to App Store Connect.
# Usage: ./testflight.sh <version> <build-number>      (requires Xcode; installs XcodeGen via Homebrew if needed)
# Uploads only if ASC_KEY_ID, ASC_ISSUER_ID, ASC_KEY_P8 and APPLE_TEAM_ID are set; otherwise it only checks that the app builds.
#
# The logs on GitHub are public and Xcode writes the developer's legal name into its output, so that output stays in a file.
set -euo pipefail
cd "$(dirname "$0")"

VERSION="${1:?version}"
BUILD_NUMBER="${2:?build number}"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

# Runs a command quietly. If it fails, shows only the errors, without names.
quietly() {
  local what="$1"; shift
  echo "$what..."
  if ! "$@" >"$WORK/log" 2>&1; then
    echo "$what failed:"
    grep -i -E "error|failed" "$WORK/log" | sort -u | head -40 | sed -E \
      -e 's/(Apple|iPhone|iOS) (Distribution|Development|Developer): [^"]*\([A-Z0-9]{10}\)/[signing name]/g' \
      -e 's/[Tt]eam "[^"]*"/team [name]/g' || true
    return 1
  fi
}

command -v xcodegen >/dev/null || quietly "Installing XcodeGen" brew install xcodegen
quietly "Creating the project" xcodegen generate

# Signing happens when exporting, so that no development certificate is needed.
# STORE leaves out the advice for people who install Velvet with a free Apple ID.
quietly "Building Velvet $VERSION ($BUILD_NUMBER)" xcodebuild archive \
  -project Velvet.xcodeproj \
  -scheme Velvet \
  -configuration Release \
  -destination "generic/platform=iOS" \
  -archivePath "$WORK/Velvet.xcarchive" \
  MARKETING_VERSION="$VERSION" \
  CURRENT_PROJECT_VERSION="$BUILD_NUMBER" \
  SWIFT_ACTIVE_COMPILATION_CONDITIONS="STORE" \
  CODE_SIGNING_ALLOWED=NO

APP="$WORK/Velvet.xcarchive/Products/Applications/Velvet.app"
[ -f "$APP/PrivacyInfo.xcprivacy" ] || { echo "The privacy file is missing from the app."; exit 1; }
for key in CFBundleIdentifier CFBundleShortVersionString CFBundleVersion DTSDKName ITSAppUsesNonExemptEncryption; do
  echo "  $key: $(/usr/libexec/PlistBuddy -c "Print :$key" "$APP/Info.plist")"
done

if [ -z "${ASC_KEY_ID:-}" ] || [ -z "${ASC_ISSUER_ID:-}" ] || [ -z "${ASC_KEY_P8:-}" ] || [ -z "${APPLE_TEAM_ID:-}" ]; then
  echo "The app builds. Not uploaded: there is no App Store Connect key here."
  if [ "${REQUIRE_UPLOAD:-}" = 1 ]; then exit 1; fi
  exit 0
fi

(umask 077 && printf '%s\n' "$ASC_KEY_P8" >"$WORK/key.p8")
cat >"$WORK/options.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>method</key><string>app-store-connect</string>
	<key>destination</key><string>upload</string>
	<key>signingStyle</key><string>automatic</string>
	<key>teamID</key><string>$APPLE_TEAM_ID</string>
	<key>manageAppVersionAndBuildNumber</key><false/>
</dict>
</plist>
PLIST

quietly "Signing and uploading" xcodebuild -exportArchive \
  -archivePath "$WORK/Velvet.xcarchive" \
  -exportPath "$WORK/export" \
  -exportOptionsPlist "$WORK/options.plist" \
  -allowProvisioningUpdates \
  -authenticationKeyPath "$WORK/key.p8" \
  -authenticationKeyID "$ASC_KEY_ID" \
  -authenticationKeyIssuerID "$ASC_ISSUER_ID"
echo "Uploaded. Apple needs a few minutes before it shows up in TestFlight."
