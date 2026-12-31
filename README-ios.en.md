# Babyphone app for the iPhone

[Deutsch](README-ios.md) · **English**

[Back to the main page](README.en.md)

This app turns your iPhone into the receiver for your homemade baby monitor. You see whether the nursery is quiet, can listen in and get a notification when there is a noise. You don't need Home Assistant for this, and nothing goes over the internet.

| Main page | Several baby monitors | Pairing |
| --- | --- | --- |
| <img src="bilder-ios/hauptseite.png" alt="Main page with picture: all quiet, battery 76 percent, listen live button" width="240"> | <img src="bilder-ios/auswahl.png" alt="List of your baby monitors with picture, status and a button to add one" width="240"> | <img src="bilder-ios/koppeln-ok.png" alt="Hint: press OK on the baby monitor" width="240"> |

> [!CAUTION]
> **This is a hobby project, not a medical device and not a certified baby monitor.** Only use it under supervision and never rely on it alone. The app needs Wi-Fi or Bluetooth. If the connection drops, the battery is empty or the app has been closed, **there will be no alarm**. Try everything out thoroughly and run a shop-bought baby monitor alongside it at first.

> [!NOTE]
> The app is only available in German so far. This guide gives the German label with its English meaning in brackets.

**Contents:** [What you need](#what-you-need) · [Install the app](#install-the-app) · [Pair the baby monitor](#pair-the-baby-monitor) · [How to use the app](#how-to-use-the-app) · [Picture](#set-a-picture) · [Another Wi-Fi](#add-another-wi-fi) · [WireGuard](#away-from-home-with-wireguard) · [Renew every 7 days](#renew-every-7-days) · [Troubleshooting](#troubleshooting)

## What you need

- an iPhone with iOS 17 or later
- a Mac with Xcode 16 or later (free in the App Store)
- your Apple Account, a paid developer account is not required
- a USB cable for the iPhone
- a baby monitor with the **[full firmware](README.en.md#full-firmware-for-app-displays-and-wireguard)**

> **Important:** The app can't be paired with the simple firmware from step 3 of the main guide. That one is only for Home Assistant. You need the full firmware.

The app isn't in the App Store. You build it yourself with Xcode, which takes about half an hour the first time.

## Install the app

### 1. Download the project

On the [main page](README.en.md), click the green **Code** button and then **Download ZIP**. Double-click the file on your Mac to open it.

### 2. Add your Apple Account to Xcode

1. Open Xcode. The first time it starts, it downloads some components. Include **iOS**.
2. In the menu at the top, open **Xcode > Settings > Accounts**.
3. Click **+**, choose **Apple Account** and sign in.

### 3. Open the project and choose your team

1. In the downloaded `ios` folder, open the file `Babyphone.xcodeproj`.
2. Click the blue **Babyphone** icon at the very top left.
3. In the middle, under **Targets**, choose **Babyphone** and then **Signing & Capabilities** at the top.
4. Under **Team**, choose your name marked *(Personal Team)*.
5. Do the same for **BabyphoneWidget**. That is the display on the lock screen.

You don't have to enter a bundle ID of your own, it is created from your team.

### 4. Get it onto the iPhone

1. Connect the iPhone by cable and unlock it. Tap **Trust** if it asks.
2. In Xcode, choose your iPhone at the top centre and click **▶**.
3. The first time, the iPhone asks for Developer Mode: turn on **Settings > Privacy & Security > Developer Mode**, and the iPhone restarts. Then click **▶** again.
4. If the iPhone says “Untrusted Developer”: open **Settings > General > VPN & Device Management**, tap your Apple Account and choose **Trust**.

On the iPhone, the app is called **Babyphone**.

## Pair the baby monitor

During pairing, the iPhone and the baby monitor get to know each other by Bluetooth. After that, the connection is encrypted and other people's iPhones can't listen in. You pair each iPhone once.

1. **Plug it in:** Plug in the baby monitor and put the iPhone next to it. You then have 10 minutes to pair.
2. **Open the app** and tap **Es steckt** (it's plugged in). Allow Bluetooth, the local network and notifications when the iPhone asks. It won't work without these permissions.
3. **Connect:** The app shows “Babyphone gefunden” (baby monitor found) together with its ID. That way you know which one it is if you have several. Tap **Verbinden** (connect).
4. **Press the button:** When it says “Drück am Babyphone auf OK” (press OK on the baby monitor), briefly press the **OK** button on the case once. Without a case, that is the **BOOT** button on the board. It then continues by itself.
5. **Choose the Wi-Fi:** Take the Wi-Fi your iPhone is in and enter the password. You can also copy it from the **Passwords** app and insert it with **Einsetzen** (paste). The baby monitor only supports 2.4 GHz Wi-Fi.
6. **Give it a name**, for example “Nursery”.
7. **Test alarm:** Clap a few times. The app shows you whether everything arrives.

| Found | Press OK | Choose Wi-Fi | Password |
| --- | --- | --- | --- |
| <img src="bilder-ios/koppeln-gefunden.png" alt="Baby monitor found with its ID, connect button" width="200"> | <img src="bilder-ios/koppeln-ok.png" alt="Press OK on the baby monitor" width="200"> | <img src="bilder-ios/koppeln-wlan.png" alt="List of Wi-Fi networks found" width="200"> | <img src="bilder-ios/koppeln-passwort.png" alt="Type the password or insert it from the Passwords app" width="200"> |

**Second iPhone:** Install the app there too and repeat the steps. If the baby monitor has been plugged in for a while, unplug it briefly and plug it back in.

**Second baby monitor:** Tap the name at the top of the main page and then **Babyphone hinzufügen** (add baby monitor).

## How to use the app

| Listening live | Noise | Parent station | iPhone on silent |
| --- | --- | --- | --- |
| <img src="bilder-ios/live-mithoeren.png" alt="You are listening, volume and stop button" width="200"> | <img src="bilder-ios/geraeusch.png" alt="Noise, orange screen, 79 dB" width="200"> | <img src="bilder-ios/elternstation.png" alt="Hint: living room is currently a parent station and not monitoring" width="200"> | <img src="bilder-ios/hinweis-lautlos.png" alt="Hint: your iPhone is on silent, test alarm below" width="200"> |

- **Alles ruhig** (all quiet) means: connected, and it is quiet. When there is a noise, the screen turns orange.
- **Live mithören** (listen live) plays the sound from the room. Monitoring also runs without it.
- **Several baby monitors:** Tap the name at the top. There you see for each one whether it is connected, and you can turn monitoring on or off. You can only listen live to one at a time.
- **Battery:** If the baby monitor or a connected parent station has a battery, you see its level on the main page. You get a notification at 20 % and at 10 %.
- **Elternstation** (parent station): If one of your devices with a display is currently a parent station, the page says so in large letters. Its microphone is then off, so it isn't monitoring. If it should monitor again, switch it to **Babyphone** (baby monitor) on the device.
- **Too quiet?** If your iPhone is on silent or the volume is very low, the app points it out. This only works while the app is open and monitoring. The **Probealarm** (test alarm) lets you hear whether it is loud enough.
- **Einstellungen** (settings): Your baby monitors are listed at the top. Tap one to change the settings of just that one. Below are the settings that apply to all: the volume and the hint when a baby monitor is plugged in.

  <img src="bilder-ios/einstellungen.png" alt="Settings: list of baby monitors, add baby monitor, volume, hint when plugged in" width="240">

- **Wann soll es sich melden?** (when should it notify you?) is set for each baby monitor, from a faint sound to loud crying. The slider goes up to 100 dB. From 90 dB the app warns you, because it will then hardly ever notify you.
- **Stop monitoring:** with the on/off symbol at the bottom right. After that, no more notifications come.

### Set a picture

1. Open **Einstellungen** (settings), tap your baby monitor and then **Bild** (picture).
2. Choose a photo of your own or one of the ten sample pictures.
3. Move it into place and tap **Speichern** (save).

<img src="bilder-ios/bild-zuschneiden.png" alt="Choosing the crop, fox as the sample picture" width="240">

The picture then appears next to the name, in Home Assistant and as the background on the round display. It is only stored in the baby monitor, on the paired iPhones and in your Home Assistant. To change it, the iPhone must be connected by Wi-Fi.

### Add another Wi-Fi

The baby monitor remembers up to 6 Wi-Fi networks and picks the right one by itself. Open **Einstellungen** (settings), tap your baby monitor and then **Gespeicherte WLANs** (saved Wi-Fi networks). There are two ways:

- **WLANs scannen** (scan for Wi-Fi) shows what the baby monitor receives in its place. Pick yours and enter the password.
- **Namen selbst eingeben** (enter the name yourself) is for another place, for example before a trip to the grandparents. Make sure the spelling is exact.

<img src="bilder-ios/wlans.png" alt="Wi-Fi page with options to scan or enter the name yourself" width="240">

If the baby monitor is already there and can't find a Wi-Fi, use **WLAN neu einrichten** (set up Wi-Fi again) there. This works by Bluetooth.

### Away from home with WireGuard

With WireGuard, the baby monitor reaches your Home Assistant from someone else's Wi-Fi too. What it is and what you need for it is explained in the [main guide](README.en.md#away-from-home-with-wireguard).

1. Create a new client on your WireGuard server, just for the baby monitor.
2. In the app, open **Einstellungen** (settings), tap your baby monitor, then **Von unterwegs (WireGuard)** (away from home) and **QR-Code scannen** (scan QR code). You can also take the code from your photos or paste the text.
3. Wait 10 to 30 seconds. The app shows you what is happening at every step.

<img src="bilder-ios/von-unterwegs.png" alt="Away from home: steps with progress, WireGuard switch, tunnel" width="240">

After that, you turn WireGuard on and off on the same page.

**Heimnetze** (home networks): There you can also choose up to 6 Wi-Fi networks in which WireGuard stays off, for example your Wi-Fi at home. In all others, the tunnel turns on by itself. In a home network, *Tunnel* then says **Pausiert im Heimnetz** (paused in home network).

<img src="bilder-ios/heimnetze.png" alt="Away from home: tunnel paused in the home network, switch for the home Wi-Fi" width="240">

### For the night

**Safest:** Put the iPhone on its charger, leave the app open, turn on **Display anlassen** (keep display on) and tap **Abdunkeln** (dim). Everything then runs over Wi-Fi.

**When the iPhone is locked**, iOS doesn't allow the app a Wi-Fi connection. The baby monitor then only reaches you by Bluetooth, so only nearby. Through walls, that is often just a few metres. If it isn't enough, you get the notification “Überwachung pausiert” (monitoring paused) or “Keine Verbindung” (no connection).

<img src="bilder-ios/abgedunkelt.png" alt="Dimmed screen with the time and all quiet" width="240">

- Don't swipe the app up and away, or monitoring will stop.
- If the iPhone is muted or a Focus such as Do Not Disturb is on, you won't hear the notifications either.

## Renew every 7 days

With a free Apple Account, every app you install yourself [expires after 7 days](https://developer.apple.com/support/compare-memberships/). It then no longer starts, **not even at night**. So check in good time. Apple also allows no more than 3 such apps per iPhone. With a paid developer account, the app lasts a year.

Pairing, names and settings are kept when you renew, as long as you don't delete the app first.

### Option 1: By hand with Xcode

Connect the iPhone, open the project and click **▶**. That is all.

### Option 2: Automatically with the Babyphone-Erneuerer

The Babyphone-Erneuerer (renewer) is a small app for the Mac. It renews the iPhone app by itself before it expires. It is in German too.

<img src="bilder-ios/erneuerer.png" alt="Window of the Babyphone-Erneuerer on the Mac" width="480">

> **Open the app again afterwards!** Renewing closes the app on the iPhone. It only monitors again once you open it.

**What you need:** macOS 15 or later and Xcode with your Apple Account. The Babyphone app must have been installed on the iPhone with Xcode once before, see [Install the app](#install-the-app).

**Set it up:**

1. Open **Terminal** on your Mac. Type `cd ` followed by a space, drag the downloaded project folder into the window and press Return.
2. Enter `sh mac-app/bauen.sh` and press Return.
3. Drag the finished app from the `mac-app/build` folder into **Applications** and open it.
4. Select the project folder, add your iPhone and turn on the switch. The **Einrichtung** (setup) list shows what is still missing.

**How it works:**

- It checks every hour between 12:00 and 18:00 each day and renews the app when it is valid for less than 4 more days. For this, the Mac must be on and logged in, and the iPhone must be in the same Wi-Fi, unlocked and without a VPN.
- If the app is running on the iPhone, it waits. If less than 2 days are left, it renews from 16:00 anyway.
- If it fails, the Mac tells you at most once a day. With less than 2 days left, the message starts with “DRINGEND” (urgent).
- If you have downloaded a new version of the app, it asks first. It only uses it after you choose **Übernehmen** (apply).

### Option 3: SideStore

[SideStore](https://sidestore.io) is an app from another project. It renews self-installed apps directly on the iPhone, without a Mac. You still need a computer once.

1. **Build the file:** For this you need the app as an IPA file. Open **Terminal** on your Mac, type `cd ` followed by a space, drag the `ios` folder into the window and press Return. Then paste these lines:

   ```sh
   xcodebuild -project Babyphone.xcodeproj -scheme Babyphone -configuration Release \
     -sdk iphoneos -derivedDataPath build CODE_SIGNING_ALLOWED=NO build
   mkdir -p build/Payload
   cp -R build/Build/Products/Release-iphoneos/Babyphone.app build/Payload/
   (cd build && zip -qry Babyphone.ipa Payload)
   ```

   You will then find the finished file at `ios/build/Babyphone.ipa`.
2. **Install SideStore:** Follow the [SideStore guide](https://docs.sidestore.io/docs/installation/prerequisites).
3. **Add the app:** Send the IPA file to the iPhone, for example with AirDrop, turn on SideStore's VPN and add the file in SideStore under **My Apps**.

Good to know:

- SideStore's VPN must be on while installing and renewing. Any other VPN is off during that time.
- SideStore itself counts as one of the 3 apps.
- Renew during the day and not while the app is monitoring.
- Stick to one option. The app from Xcode and the one from SideStore may be two separate apps, and you would then get every notification twice.
- I haven't tried this option with the current app yet.

## Troubleshooting

| Problem | Solution |
| --- | --- |
| The app can't find a baby monitor | Is Bluetooth on and allowed for the app? Hold the iPhone right next to it. Unplug the baby monitor briefly and plug it back in. |
| “Zum Koppeln ist es zu spät” (too late to pair) | The 10 minutes are over. Plug it in again, then briefly press OK once. |
| Nothing happens after pressing OK | The press is valid for 2 minutes and for one device. Press again. |
| Your Wi-Fi isn't in the list | The baby monitor only supports 2.4 GHz. On some routers this network has its own name. |
| “Keine Verbindung” (no connection), although the baby monitor is lit | Is the iPhone in the same Wi-Fi? Turn off any VPN on the iPhone as a test. Allow the Babyphone app under **Settings > Privacy & Security > Local Network**. |
| “Die Software auf dem Babyphone ist zu alt” (the baby monitor's software is too old) | Install the new firmware on the baby monitor first. |
| The app no longer starts | The 7 days are over, see [Renew every 7 days](#renew-every-7-days). |
| Xcode says “No account” or “requires a development team” | Choose the team for both **Babyphone** and **BabyphoneWidget**, see step 3. |

## Test status

This guide is for app 4.6.1. It runs on a real iPhone. The pictures show made-up names, and some are from the previous version.

## For the curious

- The app is written in Swift and needs no third-party libraries. Encryption uses Apple's CryptoKit.
- Wi-Fi comes first, Bluetooth steps in. There is one connection per baby monitor.
- The source code of the iPhone app is in [`ios`](ios), that of the renewer in [`mac-app`](mac-app).
- The Gabarito font is under the [SIL Open Font License](ios/Shared/Fonts/OFL.txt). The rest of the code is under the [project licence](LICENSE).
