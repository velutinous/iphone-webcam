# Velvet on TestFlight

With TestFlight, people install Velvet from a link. They don't need Developer Mode, iloader or their Apple ID's password. This page is for whoever publishes Velvet.

## Once

### 1. Join Apple's developer programme

Enrol at [developer.apple.com/programs/enroll](https://developer.apple.com/programs/enroll/). It costs 99 US dollars a year. As an individual you must use your legal name, and **Apple shows it publicly** as the app's developer.

### 2. Make the app

1. At [developer.apple.com/account](https://developer.apple.com/account), open **Identifiers**, click **+**, then **App IDs → App**. Description: `Velvet`. Bundle ID, *Explicit*: `io.github.velutinous.velvet`. No capabilities are needed.
2. In [App Store Connect](https://appstoreconnect.apple.com), open **Apps → + → New App**. Platform iOS, the bundle ID from step 1, and any SKU, for example `velvet`. The name must be unique in the whole App Store, so `Velvet` alone is probably taken. Try `Velvet Webcam`.

### 3. Give GitHub a key

1. In App Store Connect, open **Users and Access → Integrations → App Store Connect API → Team Keys** and make a key with the **Admin** role. Signing without a Mac needs that role. The key file can be downloaded only once.
2. On GitHub, open **Settings → Environments → New environment** and call it `testflight`. Under *Deployment branches and tags*, allow only `main`.
3. Add these **environment secrets**:

| Secret | What |
|---|---|
| `ASC_KEY_ID` | Key ID, next to the key |
| `ASC_ISSUER_ID` | Issuer ID, above the list of keys |
| `ASC_KEY_P8` | Everything in the `.p8` file |
| `APPLE_TEAM_ID` | Team ID, at developer.apple.com under *Membership details* |
| `APPLE_LEGAL_NAME` | Your name exactly as Apple shows it, so GitHub hides it in its public logs |

Never put the key in a file in this project, an email or a chat. If it gets out, revoke it in App Store Connect.

## For each new version

1. On GitHub: **Actions → TestFlight → Run workflow**, on `main`. It uses the newest version tag.
2. After a few minutes the build shows up in App Store Connect under **TestFlight**. Try it yourself first, as an internal tester.
3. Add it to an external group and turn on the **public link**. Apple reviews the first build; later ones are often quicker.

A build stops working after 90 days, so upload a new one before that.

## What to tell Apple

**Beta app description**

> Velvet turns your iPhone into a webcam for your Windows 11 PC, in Discord, Zoom, Teams and every other video app. You need the free Velvet program on your PC: https://github.com/velutinous/iphone-webcam/releases/latest

**What to test**

> Connect over Wi-Fi and over the cable, and use Velvet in a video call. Tell us if the picture stutters, the iPhone gets hot, or the PC can't find it.

**Review notes**

> Velvet needs a Windows 11 PC with our free program, on the same Wi-Fi or connected by USB. There is no account or sign-in. Without a PC, the app shows the camera picture and waits for a connection. A video of the whole setup: (add a link)
>
> The microphone is only used after the user turns it on in the PC program. Video and sound go straight to the user's own PC. Nothing is recorded or sent to us.

**Feedback email:** dev@noface.cc
**Privacy policy:** https://github.com/velutinous/iphone-webcam/blob/main/docs/PRIVACY.md
