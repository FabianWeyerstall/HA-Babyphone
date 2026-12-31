# HA-Babyphone

[Deutsch](README.md) · **English**

A do-it-yourself baby monitor for Home Assistant.

A small board with a microphone sits in the nursery, hardly bigger than a matchbox. While your child sleeps, your phone shows “Alles ruhig” (all quiet). When it gets loud, you get a notification. Then you tap **Live mithören** (listen live) and hear for yourself whether it is just babbling in its sleep or needs you.

The sound goes from the baby monitor to your own Home Assistant, and from there to you. There is no third-party service in between, and you need no account and no subscription. Nothing is recorded. Only the time and the volume are stored, so you can check in the morning how the night went.

Over time, that one baby monitor has grown into more: an old tablet as a parent station, small displays for the bedside table, a tunnel home for the night at the grandparents' and its own iPhone app. You don't have to build any of that. Start with the baby monitor itself and add the rest later.

<img src="bilder/ha-handy.png" alt="Four phone screens: all quiet, listening live, noise detected, no connection">

> [!NOTE]
> **The Babyphone page, the displays and the iPhone app are only available in German so far.** This guide therefore gives the German label with its English meaning in brackets. Home Assistant and ESPHome themselves can be used in English, but the screenshots here show the German version.

**You don't need any prior knowledge.** This guide takes you from the shopping list to the first alarm in five steps:

1. [Get the parts](#1-get-the-parts)
2. [Connect the microphone](#2-connect-the-microphone)
3. [Install the firmware with ESPHome](#3-install-the-firmware-with-esphome)
4. [Set it up in Home Assistant](#4-set-it-up-in-home-assistant)
5. [Test it](#5-test-it)

After that: [How to use it](#how-to-use-it) · [Set a picture](#set-a-picture) · [Tablet as a parent station](#tablet-as-a-parent-station) · [Change the Wi-Fi later](#change-the-wi-fi-later) · [Print a case](#print-a-case) · [Full firmware](#full-firmware-for-app-displays-and-wireguard) · [Displays](#displays-as-a-parent-station) · [WireGuard](#away-from-home-with-wireguard) · [iPhone app](#iphone-app) · [Troubleshooting](#troubleshooting)

> [!CAUTION]
> **This is a hobby project, not a medical device and not a certified baby monitor.** Only use it under supervision. It monitors neither breathing nor heartbeat, and it does not replace someone being nearby and checking on the child.
>
> It depends on your Wi-Fi and on Home Assistant. If either of them fails, or the power, or your phone, **there will be no alarm**. So never rely on it alone. Keep cables and batteries out of your child's reach. You build and use it at your own risk.
>
> Run a shop-bought baby monitor alongside it at first and do a few test runs. What has been tested and what hasn't is listed under [Test status](#test-status).

## What it can do

- **Listen live** in the browser or in the Home Assistant app
- **Alarm on your phone** when there is a noise, then every minute for as long as it stays loud. “Verstanden” (got it) stops the repeats. Several phones are possible.
- **Warning** when the baby monitor can't be reached or the microphone delivers no sound
- **“Überwachung” (monitoring) switch** for when you don't need alarms
- **Sensitivity** in three levels or exactly in decibels (dB)
- **History** of the last 24 hours with time and volume, without any audio recording
- **Several baby monitors** on one page
- **A picture for each baby monitor**, for example a photo of your child or one of [ten sample pictures](#set-a-picture)
- **Tablet as a parent station** that plays the sound by itself
- **Card** for your dashboard and entities for your own automations

## 1. Get the parts

| Part | What to look for |
| --- | --- |
| A board, see below | ESP32-S3 Super Mini or ESP32-S3-DevKitC-1 |
| **INMP441** microphone | as a small ready-made module |
| 6 thin wires | under 10 cm (4 in) if possible |
| USB-C cable | It must be able to transfer data. Charge-only cables won't work. |
| USB power supply | a normal phone charger is enough |

You also need:

- **Home Assistant** version 2026.1 or later
- a **computer** with Chrome, Edge or Firefox 151 or later for the first installation. Safari can't do it.
- the **Home Assistant app** on every phone that should get alarms
- a soldering iron if the pin headers aren't already soldered to the board or microphone

**Which board?** Both can do the same.

| | ESP32-S3 Super Mini | ESP32-S3-DevKitC-1 N16R8 |
| --- | --- | --- |
| Size | very small | larger |
| Good if | it should be inconspicuous | it is easier for you to get, or the Wi-Fi is weak where the baby monitor will be |
| When buying | | It must be **N16R8** (16 MB flash, 8 MB PSRAM). The template doesn't fit other variants. |
| Template in step 3 | `babyphone-s3.yaml` | `babyphone-devkit.yaml` |
| Case | [yes](#print-a-case) | [yes](#print-a-case) |

## 2. Connect the microphone

**The board must not be powered while you do this.** Connect the six pins of the microphone like this:

| Microphone | Board | Colour in the picture |
| --- | --- | --- |
| VDD | **3V3**, never 5V | red |
| GND | GND (or “G”) | black |
| L/R | GND (or “G”) | black |
| WS | 4 | blue |
| SCK | 5 | orange |
| SD | 6 | green |

The numbers are the same on both boards, they are just in different places. Always go by the printed labels.

| ESP32-S3 Super Mini | ESP32-S3-DevKitC-1 |
| :---: | :---: |
| <img src="bilder/verkabelung-s3.png" alt="Wiring: ESP32-S3 Super Mini with INMP441" width="400"> | <img src="bilder/verkabelung-devkit.png" alt="Wiring: ESP32-S3-DevKitC-1 with INMP441" width="400"> |

Keep the small opening on the microphone clear. That is where the sound gets in.

## 3. Install the firmware with ESPHome

ESPHome turns a few lines of text into a finished program for your board. You get the lines here and only need to paste them.

### 3.1 Install ESPHome

Do you already have the **ESPHome Device Builder** (2026.12 or later)? Then continue with 3.2.

1. In Home Assistant, open *Settings* and go to the section for apps (formerly “add-ons”).
2. Search the store for **ESPHome Device Builder** and install it.
3. Start it and open its interface.

If you can't find such a section, you are running a type of Home Assistant without apps. In that case, the [ESPHome guide](https://esphome.io/guides/getting_started_hassio) will help.

### 3.2 Store your passwords

Passwords go in a place of their own, the **Secrets**. That keeps them out of the code.

1. Tap the three dots at the top right and then **Secrets**.

   <img src="bilder/schritt-esphome-menue.png" alt="Menu of the ESPHome Device Builder with the Secrets entry" width="300">

2. Use **Add secret** to create these four entries. The name goes on the left, spelled exactly like this, and your value on the right.

   | Name | Your value |
   | --- | --- |
   | `wifi_ssid` | the name of your Wi-Fi |
   | `wifi_password` | the password of your Wi-Fi |
   | `babyphone_api_key` | a key. [This ESPHome page](https://esphome.io/components/api/) generates a new one every time you open it. Take it with *Copy*. |
   | `babyphone_einrichten_passwort` | make one up, at least 8 characters |

   `wifi_ssid` and `wifi_password` may already exist. If so, leave them as they are.

   <img src="bilder/schritt-esphome-secrets.png" alt="Secrets page with the four entries" width="700">

3. Tap **Save** at the bottom right and go back with the arrow at the top left.

> [!TIP]
> Keep the key and the setup password safe and don't share them. Anyone who knows the setup password and is nearby can change the Wi-Fi and the firmware whenever the baby monitor opens its own Wi-Fi. So use a different one for each baby monitor.

### 3.3 Create the baby monitor and paste the code

1. Tap **Create device** at the bottom right, then **Advanced set up options** and **Empty Configuration**.

   <img src="bilder/schritt-esphome-leer.png" alt="Dialog for creating a configuration, empty configuration selected" width="400">

2. Enter `Babyphone` as the device name and tap **Finish setup**.
3. Open **Edit** on the new device. You will see a text field on the right. **Delete everything in it** and paste the code for your board instead. The icon with the two squares at the top right of the box copies it.

   **ESP32-S3 Super Mini:**

   ```yaml
   substitutions:
     name: babyphone
     friendly_name: Babyphone
     api_schluessel: !secret babyphone_api_key
     einrichten_passwort: !secret babyphone_einrichten_passwort

   packages:
     babyphone: github://FabianWeyerstall/HA-Babyphone/firmware/babyphone-s3.yaml@main

   wifi:
     ssid: !secret wifi_ssid
     password: !secret wifi_password
   ```

   **ESP32-S3-DevKitC-1 N16R8:**

   ```yaml
   substitutions:
     name: babyphone
     friendly_name: Babyphone
     api_schluessel: !secret babyphone_api_key
     einrichten_passwort: !secret babyphone_einrichten_passwort

   packages:
     babyphone: github://FabianWeyerstall/HA-Babyphone/firmware/babyphone-devkit.yaml@main

   wifi:
     ssid: !secret wifi_ssid
     password: !secret wifi_password
   ```

   This is what it looks like afterwards. The spaces at the start of the lines are part of the code.

   <img src="bilder/schritt-esphome-code.png" alt="The pasted code in the editor of the ESPHome Device Builder" width="700">

4. Tap **Save** at the bottom right.

The Device Builder may show a note about `name_add_mac_suffix` on the left. You can close it. The baby monitor adds a few characters to its name so that several of them don't get in each other's way.

### 3.4 Install it on the board

1. Connect the board by USB cable to the computer you are sitting at. On the **DevKit**, use the port labelled **USB**, not UART or COM.
2. Tap **Install** and then **Plug into this computer**.

   <img src="bilder/schritt-esphome-installieren.png" alt="Install dialog, plug into this computer selected" width="400">

3. Wait until the firmware has been built. The first time, this can take a long time depending on your computer.
4. Sometimes a new tab opens for the installation. That is fine. Choose your board from the list (often “USB JTAG”) and confirm.
5. When it is done, unplug the cable and plug the baby monitor back in. It connects to your Wi-Fi.

**The board doesn't show up in the list?** Hold down the **BOOT** button, briefly press **RST** and release BOOT. Then try again. If that doesn't help, try a different USB cable.

**Installing from the Device Builder doesn't work?** Under *Install*, open *Advanced options* and choose **Download firmware binary**, then **Factory image**. Open [web.esphome.io](https://web.esphome.io), connect the board and select the file.

You only need the cable to the computer this one time. Install later versions with *Install > On the network*.

## 4. Set it up in Home Assistant

### 4.1 Add the baby monitor

1. Open *Settings > Devices & services*. Your baby monitor is listed under **Discovered**, marked *ESPHome*.

   <img src="bilder/schritt-ha-gefunden.png" alt="Home Assistant has discovered the baby monitor" width="700">

2. Tap **Add** and confirm. If Home Assistant asks for an encryption key, use the value of `babyphone_api_key` from step 3.2.

### 4.2 Download the integration

The integration provides the Babyphone page and the alarms. It comes through **HACS**, a free store for extensions. If you don't have HACS yet, follow the [HACS guide](https://hacs.xyz/docs/use/) first.

1. Tap the button and download **HA-Babyphone**.

   [![Open in HACS](https://my.home-assistant.io/badges/hacs_repository.svg)](https://my.home-assistant.io/redirect/hacs_repository/?owner=FabianWeyerstall&repository=HA-Babyphone&category=integration)

   Without the button: open HACS, tap the three dots at the top right and then *Custom repositories*. Enter `https://github.com/FabianWeyerstall/HA-Babyphone` and choose the type *Integration*.
2. **Restart Home Assistant.** The integration can't be found before that.

### 4.3 Set up the integration

1. Tap the button:

   [![Add integration](https://my.home-assistant.io/badges/config_flow_start.svg)](https://my.home-assistant.io/redirect/config_flow_start/?domain=babyphone)

   Or open *Settings > Devices & services > Add integration* and search for **Babyphone**.

   <img src="bilder/schritt-ha-suchen.png" alt="Searching for the Babyphone integration" width="700">

2. Under **Phones**, select all phones that should get alarms and tap **Submit**.

   <img src="bilder/schritt-ha-einrichten.png" alt="Set up baby monitor: choose baby monitor, phones and notifications" width="600">

If a phone is missing from the list, sign in to the Home Assistant app on it first and allow notifications. You can change your selection later in the same place using the gear icon.

**Babyphone** now appears in the sidebar.

**When a new version comes out**, Home Assistant shows it under *Settings*. Install it and then restart Home Assistant.

## 5. Test it

1. Open the **Babyphone** page. It must say **Verbunden** (connected).
2. Tap **Live mithören** (listen live) and speak into the microphone. The sound arrives about 2 seconds later. If it plays for a while without dropouts, the delay gets shorter.
3. Tap **Probealarm** (test alarm). The baby monitor pretends that your child is crying, while the room stays silent. A notification must appear on your phone.
4. Put the baby monitor in its place and tap **An das Zimmer anpassen** (adjust to the room). Be quiet for 10 seconds while it does so.
5. Pull the plug once. A warning must arrive after about 40 seconds.

## How to use it

**On a computer**

<img src="bilder/ha-desktop.png" alt="Babyphone page on a computer: all quiet" width="800">

<img src="bilder/ha-desktop-einstellungen.png" alt="History and settings on a computer" width="800">

**On a phone**

<img src="bilder/ha-handy-einstellungen.png" alt="History and settings on a phone" width="460">

| What you see | What it means |
| --- | --- |
| Dark blue, “Alles ruhig” (all quiet) | Everything is fine |
| Orange, “Geräusch erkannt” (noise detected) | It is louder than your threshold right now |
| Red, “Keine Verbindung” (no connection) | The baby monitor can't be reached |
| Red, “Mikrofon ohne Ton” (microphone without sound) | The baby monitor is there but hears nothing |
| “Überwachung aus” (monitoring off) | You won't get any alarms |

If you use Home Assistant with the light theme, the quiet screen is light instead of dark blue.

- **Wann soll es sich melden?** (when should it notify you?) *Jeder Laut* (every sound) notifies from 50 dB, *Quengeln und Weinen* (fussing and crying) from 60 dB, *Nur lautes Weinen* (only loud crying) from 70 dB. The slider lets you set it more precisely. The values are approximate, the baby monitor is not a measuring instrument.
- **Überwachung** (monitoring): When it is off, you get no alarms and no warnings, even if the baby monitor is unplugged. When you plug it back in, you only get a short message.
- **Rauschen ausblenden** (hide background noise) mutes the sound while listening live for as long as it is quiet. When there is a noise, you hear the background noise for a few seconds too.

**Dashboard card:** Edit your dashboard, choose *Add card* and pick **Babyphone**. If you don't specify anything else, the card shows your first baby monitor.

If you have several, create a separate card for each one. While editing the card, switch to the **code editor** and enter the name exactly as it appears on the *Babyphone* page. The quotation marks are part of it:

```yaml
type: custom:babyphone-card
name: "Name of the baby monitor"
```

<img src="bilder/ha-karte.png" alt="Two Babyphone cards with pictures on a dashboard" width="700">

### Set a picture

A picture lets you recognise each baby monitor at a glance. It is shown at the top of the page, on the card and on the parent station.

<img src="bilder/ha-bild.png" alt="On the left the selection with sample pictures, on the right the crop with a fox" width="460">

1. Open the **Babyphone** page, select the baby monitor at the top and scroll to **Bild** (picture).
2. Tap **Bild auswählen** (choose picture) and use a photo of your own. Or open **Beispielbilder** (sample pictures) and pick one. There are nursery, animal and forest pictures.
3. Move the picture into place. Use **Größe** (size) to zoom in.
4. Tap **Speichern** (save).

**Löschen** (delete) removes the picture again. It stays in your Home Assistant and is not uploaded to the internet.

The text on the crop shows what the picture will look like on the [round display](#displays-as-a-parent-station). It doesn't appear on the page or on the card.

### Buttons on the baby monitor

| Button | What it does |
| --- | --- |
| **OK** (labelled BOOT on the board and on the lid for the DevKit) | One short press: test sound that triggers an alarm. When [setting up Wi-Fi by Bluetooth](#change-the-wi-fi-later): confirm. |
| **RST** | Restarts the baby monitor |

## Tablet as a parent station

A tablet with the page open replaces the parent unit of a shop-bought baby monitor. While everything is quiet, it stays dark and silent. When it gets loud, it shows the name and picture in large format and plays the sound. If two children are crying, you hear both. About 20 seconds after the last noise it is silent again.

<img src="bilder/ha-tablet.png" alt="Parent station on a tablet: quiet with the time on the left, noise in the nursery on the right">

1. Open the **Babyphone** page on the tablet and scroll to *Elternstation* (parent station). Give the device a name and tap **Elternstation auf diesem Gerät starten** (start parent station on this device). You will hear a test tone.
2. Make sure the screen stays on. In the Home Assistant app on the iPad, you do this in the settings under *Kiosk mode*, on Android in the settings of the *Companion App*.
3. Plug the tablet into its charger and leave the page open.

Good to know:

- Sound only comes from baby monitors whose monitoring is on.
- Only the device on which you started the parent station plays by itself.
- If a baby monitor or Home Assistant fails, the screen turns red and the tablet beeps until you turn it off or everything is running again.
- If it is loud in the child's room but no sound reaches the tablet for about 8 seconds, it beeps as well. It then shows the reason and asks you to check on your child.
- If the tablet isn't heard from for more than 75 seconds, for example because its battery is empty, the phones get a notification.
- Notifications on the phones keep coming. You don't need to select the tablet itself for that.
- The sound starts about 2 to 3 seconds after the noise. You can't hear what came before that.

## Change the Wi-Fi later

New password or a different place? There are three ways. The new Wi-Fi replaces the old one.

### By Bluetooth from Home Assistant

For this, Home Assistant needs Bluetooth or a [Bluetooth proxy](https://esphome.io/components/bluetooth_proxy) near the baby monitor that can open connections. Receivers that only listen are not enough.

1. Plug in the baby monitor and wait about 90 seconds. If it doesn't know any Wi-Fi yet, it is ready after a few seconds.
2. Open *Settings > Devices & services*. A device marked **Improv via BLE** appears under **Discovered**. Tap *Add* and enter the name and password of the Wi-Fi. If it doesn't appear, choose *Add integration > Improv via BLE*.
3. When Home Assistant asks you to, briefly press the **OK** button on the baby monitor once (labelled BOOT on the board). Without this press it accepts no Wi-Fi. That way nobody outside can reconfigure your baby monitor.

Once the Wi-Fi is working, the baby monitor turns Bluetooth off again. Alarms and sound always go over Wi-Fi.

### With your phone

1. Plug in the baby monitor and wait about 90 seconds.
2. On your phone, choose the Wi-Fi **Babyphone einrichten** (set up baby monitor). The password is your `babyphone_einrichten_passwort` from step 3.2.
3. A page opens. Select your Wi-Fi there and enter its password. If the page doesn't open, go to `http://192.168.4.1` in your browser.

### On a computer

Connect the baby monitor by USB cable and open [web.esphome.io](https://web.esphome.io).

## Print a case

You need a 3D printer or someone who has one. There is one file for each board with the base and the lid, already arranged.

This is what it looks like when printed, here for the S3 Super Mini:

| Closed | Open, with board and microphone |
| :---: | :---: |
| <img src="bilder/foto-s3-zu.jpg" alt="Photo: printed case, lid with sound holes and the RST and OK buttons, USB port at the front" width="380"> | <img src="bilder/foto-s3-offen.jpg" alt="Photo: open case, board with USB port at the bottom, round microphone at the top, connected with six wires" width="380"> |

The **OK** button on the lid presses **BOOT** on the board, **RST** restarts the baby monitor.

**The print files:** The case for the T-Display S3 and the soldering jig are [further down](#lilygo-t-display-s3).

| ESP32-S3 Super Mini | ESP32-S3-DevKitC-1 |
| :---: | :---: |
| <img src="bilder/gehaeuse-s3.png" alt="Case for the S3 Super Mini, closed" width="400"> | <img src="bilder/gehaeuse-devkit.png" alt="Case for the DevKit, closed" width="400"> |
| <img src="bilder/gehaeuse-s3-offen.png" alt="Base and lid for the S3 Super Mini" width="400"> | <img src="bilder/gehaeuse-devkit-offen.png" alt="Base and lid for the DevKit" width="400"> |
| [gehaeuse-s3-supermini.3mf](gehaeuse/gehaeuse-s3-supermini.3mf) | [gehaeuse-devkit.3mf](gehaeuse/gehaeuse-devkit.3mf) |
| 50 × 34 × 16 mm | 70 × 38 × 16.6 mm |

**S3 Super Mini with pin headers?** Then the normal base is too shallow. Print the [tall base](gehaeuse/unterteil-hoch-s3-supermini.stl) (22.5 mm) instead, together with the lid from the 3MF file.

<img src="bilder/gehaeuse-s3-unterteile.png" alt="The normal base on the left, the tall base on the right, for the S3 Super Mini" width="500">

| Part | Walls | Infill | Layer height |
| --- | --- | --- | --- |
| Base (Unterteil) | 3 | 20 % | 0.2 mm |
| Lid (Deckel) | 4 | 40 % | 0.2 mm |

These values are stored in the 3MF files. Not every slicer picks them up, so have a quick look. Print the lid with its outside facing down.

Place the board in the base with the USB port towards the opening, and the microphone under the sound holes. Make sure no wire lies under the buttons. The lid snaps in. DevKits from different manufacturers vary in size, so measure yours before printing.

## Full firmware for app, displays and WireGuard

For the baby monitor with Home Assistant, the code from [step 3](#3-install-the-firmware-with-esphome) is enough. If you also want to use the **iPhone app**, a **parent station with a display** or **WireGuard**, use the full firmware instead. It also includes alarms and live listening in Home Assistant.

You build it yourself with ESPHome, just like in step 3. There are deliberately no ready-made files to download, because every device contains your own key.

1. Create the entry `babyphone_api_key` in your **Secrets** if it isn't there yet ([step 3.2](#32-store-your-passwords)). That is all you need here.
2. Create a device as in [step 3.3](#33-create-the-baby-monitor-and-paste-the-code) and paste this code:

   ```yaml
   substitutions:
     name: babyphone
     friendly_name: Babyphone
     api_schluessel: !secret babyphone_api_key

   packages:
     babyphone: github://FabianWeyerstall/HA-Babyphone/firmware-komplett/babyphone-s3.yaml@main
   ```

3. In the last line, replace `babyphone-s3.yaml` with the file for your device:

   | Device | without WireGuard | with WireGuard |
   | --- | --- | --- |
   | ESP32-S3 Super Mini | `babyphone-s3.yaml` | `babyphone-s3-wireguard.yaml` |
   | ESP32-S3-DevKitC-1 N16R8 | `babyphone-devkit.yaml` | `babyphone-devkit-wireguard.yaml` |
   | LilyGO T-Display S3 | `babyphone-tdisplay.yaml` | `babyphone-tdisplay-wireguard.yaml` |
   | Round AMOLED display | `babyphone-amoled.yaml` | `babyphone-amoled-wireguard.yaml` |

   Give each device its own name in `name` and `friendly_name`. Ready-made examples for all of them are in the [beispiele](firmware-komplett/beispiele) folder.
4. Install it by USB cable as in [step 3.4](#34-install-it-on-the-board).
5. **Enter your Wi-Fi.** It isn't part of the code here. Leave the device plugged into the computer, open [web.esphome.io](https://web.esphome.io), connect to it and enter your Wi-Fi there. You can also do it with the [iPhone app](#iphone-app), and on the S3 Super Mini and DevKit [by Bluetooth from Home Assistant](#by-bluetooth-from-home-assistant). This firmware does not open its own “Babyphone einrichten” Wi-Fi.
6. Then continue with [step 4](#4-set-it-up-in-home-assistant).

> [!NOTE]
> This exact version has not been tested on a real DevKit or a real AMOLED display yet. It builds without errors for both.

## Displays as a parent station

A small device with a display sits next to you and shows whether everything is quiet. It connects directly to the baby monitor by Wi-Fi or Bluetooth, even without a phone and without Home Assistant. For this, both the display and the baby monitor must run the [full firmware](#full-firmware-for-app-displays-and-wireguard).

### Round AMOLED display

Waveshare ESP32-S3-Touch-AMOLED-1.75C, with touch and a speaker for listening live. Microphones and speaker are built in, so you don't have to connect anything. A version with a battery is available. Your baby monitor's picture becomes the background here. This version has not been tested on a real AMOLED display yet.

<img src="bilder/display-rund.png" alt="Round display: all quiet, all quiet with a fox as background, noise 78 dB, listening live">

### LilyGO T-Display S3

<img src="bilder/foto-t3-vorn.jpg" alt="Photo: T-Display S3 in a blue case, the display shows 46 dB and all quiet" width="600">

With two buttons and no speaker. It shows noises, but you can't listen live with it. With a small buzzer it beeps as well. When it runs on a battery, you turn it off by holding the top button for 3 seconds. To turn it on, hold it for 2 seconds.

<img src="bilder/display-t3.png" alt="T-Display S3: choice of baby monitor or parent station, all quiet, home screen after a noise at 21:46">

At the top of the home screen you see the display's own signal strength. Below it is the signal strength of the baby monitor, and next to that the time of the last noise. If there hasn't been one yet, it says “Baby”. That way you can see at once whether the baby monitor gets enough Wi-Fi in its place.

<img src="bilder/display-t3-mehr.png" alt="T-Display S3: noise 78 dB, sensitivity from 50 to 100 dB, as a baby monitor with a connected device">

**How to connect everything:** The board must be connected neither to USB nor to the battery while you do this.

<img src="bilder/verkabelung-t3.png" alt="Wiring diagram: T-Display S3 with INMP441 microphone, buzzer (Summer) and battery (Akku)" width="700">

| Part | Pin | T-Display S3 |
| --- | --- | --- |
| INMP441 microphone | VDD | **3V**, never 5V |
| | GND and L/R | GND (or “G”) |
| | WS | 11 |
| | SCK | 12 |
| | SD | 13 |
| Active buzzer, 3.3 V | plus | 2 |
| | minus | GND (or “G”) |
| Battery, 3.7 V (LiPo) | plug | battery connector on the board |

The diagram shows the back of the board. *Summer* means buzzer and *Akku* means battery.

- **Careful, different numbers:** On the T-Display S3 the microphone goes to 11, 12 and 13, not to 4, 5 and 6.
- You only need the **microphone** if the device should also work as a baby monitor in the child's room.
- The **buzzer** is optional. Use an *active* one that draws no more than 30 mA at 3.3 V. Then the two wires are enough.
- The **battery** is optional too. Before plugging it in, check that plus and minus match the connector. Battery plugs are not wired consistently.

**Easier soldering with the soldering jig:** It holds the board, microphone and buzzer while you solder, positioned the way they will sit in the case. That way the wires get the right length and you have both hands free.

<img src="bilder/loethilfe-t3.png" alt="Soldering jig: plate with holders for the board, microphone and buzzer" width="500">

1. Print [loethilfe-t3.3mf](gehaeuse/loethilfe-t3.3mf), preferably in **PETG**. It tolerates more heat than PLA.
2. Place the T-Display S3 in the middle with the display facing down, so that it shows through the window.
3. Put the microphone and buzzer into the holders at the edge.
4. Solder the wires following the wiring diagram. Don't touch the plastic with the soldering tip.
5. Check all connections before you take the parts out.

**Case:** It has room for the microphone, buzzer and battery. This is what it looks like from the back, without the lid:

| With microphone and buzzer | With battery |
| :---: | :---: |
| <img src="bilder/foto-t3-offen.jpg" alt="Photo: case of the T-Display S3 from the back, microphone at the top left, buzzer at the top right, board below" width="380"> | <img src="bilder/foto-t3-akku.jpg" alt="Photo: the same case with a battery inserted, 3000 mAh and 3.7 V" width="380"> |

All parts are in one file: **[gehaeuse-t3.3mf](gehaeuse/gehaeuse-t3.3mf)**. Once assembled, the case measures about 83 × 39 × 25 mm.

<img src="bilder/gehaeuse-t3.png" alt="Printed parts: base and lid, below them the divider plate and the microphone wedge" width="560">

| Part | Purpose | Walls | Infill |
| --- | --- | --- | --- |
| Base (Unterteil) | holds everything | 3 | 20 % |
| Lid (Deckel) | closes the back | 4 | 40 % |
| Divider plate (Zwischenplatte) | separates board and battery | 3 | 100 % |
| Microphone wedge (Mikrofonkeil) | holds the microphone in place | 4 | 100 % |
| Soldering jig (separate file) | only for soldering | 4 | 40 % |

The layer height is 0.2 mm for all parts. The values are stored in the files.

> [!WARNING]
> The battery sits directly above the board. Insulate all solder joints, including the legs of the buzzer, for example with heat-shrink tubing. Put the divider plate between the board and the battery, and don't pinch the battery. If plugged in the wrong way round, it can destroy the board.

### For both displays

Both can also be used as a baby monitor in the child's room, not only as a parent station. From version 0.11.1 of the integration, Home Assistant shows what a display currently is. If a display that is monitoring becomes a parent station, you get the notification **Überwacht nicht mehr** (no longer monitoring).

**What the small icons mean:**

| Icon | Meaning |
| :---: | --- |
| <img src="bilder/symbole/wlan-gruen.svg" alt="Wi-Fi, all three parts green" height="32"> | Wi-Fi connected, good signal |
| <img src="bilder/symbole/wlan-mittel.svg" alt="Wi-Fi, two parts green" height="32"> | Wi-Fi connected, medium signal |
| <img src="bilder/symbole/wlan-schwach.svg" alt="Wi-Fi, only the dot green" height="32"> | Wi-Fi connected, weak signal. Move the device closer to the router. |
| <img src="bilder/symbole/wlan-weg.svg" alt="Wi-Fi crossed out in red" height="32"> | No Wi-Fi |
| <img src="bilder/symbole/bluetooth-gruen.svg" alt="Bluetooth green" height="32"> | A device is connected by Bluetooth |
| <img src="bilder/symbole/bluetooth-grau.svg" alt="Bluetooth grey" height="32"> | Bluetooth is on, but nothing is connected |
| <img src="bilder/symbole/handy-gruen.svg" alt="Phone green" height="32"> | Only as a baby monitor: an app or parent station is connected. A number next to it says how many. |
| <img src="bilder/symbole/handy-grau.svg" alt="Phone grey" height="32"> | Only as a baby monitor: nobody is connected |
| <img src="bilder/symbole/tunnel-gruen.svg" alt="Green shield with a tick" height="32"> | WireGuard: the tunnel home is up |
| <img src="bilder/symbole/tunnel-grau.svg" alt="Grey shield" height="32"> | WireGuard is on but not connected. That is normal at home. |
| <img src="bilder/symbole/akku.svg" alt="Battery" height="32"> | Battery level |
| <img src="bilder/symbole/akku-laedt.svg" alt="Green battery with a bolt" height="32"> | Connected to the charger |
| <img src="bilder/symbole/akku-fehlt.svg" alt="Battery crossed out in red" height="32"> | The battery is missing or faulty |

If an icon is missing altogether, the feature is turned off or not available.

**Battery level in Home Assistant:** It is shown on the Babyphone page. At 20 % and at 10 %, the selected phones each get a notification, as long as monitoring is on and faults are reported.

**How to pair a display and a baby monitor:**

1. Plug in the baby monitor. On the display, choose *Elternstation* (parent station). It then searches by itself.
2. When it has found the baby monitor, confirm on the display.
3. On the baby monitor, briefly press **OK** once within 10 minutes of plugging it in. That way nobody can connect in secret.

## Away from home with WireGuard

When the baby monitor is at the grandparents' or on holiday with you, it is in someone else's Wi-Fi. WireGuard builds an encrypted tunnel from there to your home. Alarms and live listening then go through your Home Assistant as if it were in the nursery.

**What you need:** a WireGuard server at home, for example in your router (UniFi can do this), Home Assistant 2026.10 or later and the [full firmware](#full-firmware-for-app-displays-and-wireguard) in the version **with WireGuard**. Only then do you see the section “Von unterwegs” (away from home).

<img src="bilder/ha-wireguard.png" alt="Away from home section: WireGuard switch, tunnel connected, switch for the tunnel in this Wi-Fi, enter access" width="240">

1. Create a new client on your WireGuard server, just for this baby monitor, and download the configuration file.
2. Open the **Babyphone** page, scroll to **Von unterwegs** (away from home) and open **Zugang eintragen** (enter access).
3. Select the file or paste its text. Tap **Speichern und einschalten** (save and turn on). The baby monitor restarts briefly.
4. When you are away, enter the Wi-Fi available there, using the iPhone app or [a computer](#on-a-computer). After a short while, *Tunnel* says **Verbunden** (connected).

Good to know:

- **You don't need the tunnel at home.** Turn off **Tunnel in diesem WLAN** (tunnel in this Wi-Fi) there. WireGuard then stays off in this Wi-Fi and turns on by itself in any other. This works for up to 6 Wi-Fi networks. Only do this where Home Assistant can be reached without the tunnel.
- Without this setting, it often says “Nicht verbunden” (not connected) at home. That is normal, many routers don't allow the tunnel from inside.
- **Leave WireGuard on when you are away.** If you turn it off, Home Assistant loses the baby monitor. You can then turn it back on by holding the **OK** button on the baby monitor for 5 seconds.
- The configuration file is a key to your network. Don't share it. Home Assistant doesn't store it, it is only kept in the baby monitor.
- If you lose the baby monitor, delete the client on your WireGuard server.

On the displays, you turn WireGuard on and off in the settings. Their access is also entered in Home Assistant or in the iPhone app.

<img src="bilder/display-wireguard.png" alt="WireGuard switch on the round display and on the T-Display S3" width="500">

## iPhone app

The app turns your iPhone into the receiver, entirely without Home Assistant. It connects to the baby monitor directly and encrypted, over your Wi-Fi or nearby by Bluetooth. For this, the baby monitor must run the [full firmware](#full-firmware-for-app-displays-and-wireguard).

| All quiet | Listening live | Noise | Settings |
| :---: | :---: | :---: | :---: |
| <img src="bilder-ios/hauptseite.png" alt="iPhone app: all quiet, battery level, listen live button" width="200"> | <img src="bilder-ios/live-mithoeren.png" alt="iPhone app: listening live" width="200"> | <img src="bilder-ios/geraeusch.png" alt="iPhone app: noise, orange screen" width="200"> | <img src="bilder-ios/einstellungen.png" alt="iPhone app: settings with the list of baby monitors" width="200"> |

**What it can do:**

- listen live and notify you when there is a noise
- monitor several baby monitors and show the battery level
- set up the baby monitor by Bluetooth, enter Wi-Fi networks and set a picture
- set up WireGuard with a QR code
- warn you when your iPhone is on silent or too quiet, while the app is open

**How to get it onto your iPhone:** It isn't in the App Store. You build it on a Mac with Xcode and your Apple Account. You don't need a paid developer account.

1. Download this project and open `ios/Babyphone.xcodeproj` in Xcode.
2. Under *Signing & Capabilities*, choose your team, once for **Babyphone** and once for **BabyphoneWidget**.
3. Connect the iPhone and click **▶**.

**How to pair:** Plug in the baby monitor, open the app, tap **Es steckt** (it's plugged in) and then **Verbinden** (connect). Briefly press **OK** on the baby monitor once and choose your Wi-Fi.

| Found | Press OK | Choose Wi-Fi |
| :---: | :---: | :---: |
| <img src="bilder-ios/koppeln-gefunden.png" alt="iPhone app: baby monitor found, with its ID" width="200"> | <img src="bilder-ios/koppeln-ok.png" alt="iPhone app: press OK on the baby monitor" width="200"> | <img src="bilder-ios/koppeln-wlan.png" alt="iPhone app: list of Wi-Fi networks found" width="200"> |

**What you need to know:**

- With a free Apple Account, the app **expires after 7 days** and then no longer starts. You renew it with Xcode or automatically with the Babyphone-Erneuerer (renewer) for the Mac.
- When the iPhone is locked, only Bluetooth works, so only nearby. For the night, you therefore leave the app open, on the charger and dimmed.

Every step with pictures, plus the renewer and help with problems: **[Detailed guide for the iPhone app](README-ios.en.md)**

## Troubleshooting

| Problem | What helps |
| --- | --- |
| ESPHome reports an error when saving or installing | Check that all four secrets are named exactly as in step 3.2 and that the spaces at the start of the lines are correct. |
| Home Assistant doesn't discover the baby monitor | Wait two minutes. If a Wi-Fi called “Babyphone einrichten” appears on your phone, the Wi-Fi name or password is wrong. [How to change them](#change-the-wi-fi-later). |
| “Mikrofon ohne Ton” (microphone without sound) | Check the wires, especially VDD to 3V3 and SD to 6. |
| The *Babyphone* integration can't be found | Restart Home Assistant after downloading it through HACS. |
| No notification arrives | Is *Überwachung* (monitoring) on? Is the phone selected, and does it allow notifications? The silent switch and Focus on the iPhone apply to these alarms too. |
| A phone is missing or gets nothing | Two phones must not have the same name in the Home Assistant app. |
| The sound stutters | The Wi-Fi is too weak there. Move the baby monitor closer to the router or use the DevKit. |

If you are stuck, [open an issue](https://github.com/FabianWeyerstall/HA-Babyphone/issues). Remove passwords and keys from anything you copy first.

## Good to know

- **If Home Assistant or your internet at home fails, you get no notification.** So don't rely on it alone.
- If the baby monitor can't be reached, the page shows “Keine Verbindung” (no connection) after about 25 seconds. The notification comes after about 40 seconds. Without a microphone or in complete silence it can take up to a minute longer.
- If it was only loud for a short time while the connection was down, you won't hear about it. If the noise continues, the notification comes as soon as the connection is back.
- Faults are reported at once, after one minute and after six minutes, then every 15 minutes.
- If the connection keeps dropping, you only get one notification, “Verbindung instabil” (unstable connection). If the baby monitor stays away for more than five minutes in a row, you are notified again.
- If a notification doesn't get through, Babyphone keeps trying and shows a message under *Repairs*.
- If the baby monitor has power but no Wi-Fi, the page shows that too. For this, Home Assistant needs Bluetooth nearby.
- The baby monitor only opens the audio while someone is listening and closes it at most 90 seconds later. The audio is not encrypted between the baby monitor and Home Assistant, but the key for it is.
- Listening live only works with the page open, and away from home only with access to your Home Assistant, for example through a VPN. If the baby monitor itself is somewhere else, [WireGuard](#away-from-home-with-wireguard) helps.

## Test status

| What | Status |
| --- | --- |
| ESP32-S3 Super Mini with INMP441 microphone | tested |
| T-Display S3 with microphone, buzzer and battery | tested |
| Home Assistant with alarms, live listening, picture and battery level | tested |
| iPhone app | tested |
| WireGuard | tested |
| Case for the S3 Super Mini and T-Display S3 | printed and assembled |
| Round AMOLED display | the current version builds, but hasn't run on a device yet |
| ESP32-S3-DevKitC-1 N16R8 | the firmware builds, but hasn't run on a device yet. The case hasn't been printed yet. |

“Tested” means: it runs on real devices in my home. It is not a test for every home, every Wi-Fi and every night.

The pictures of Home Assistant and ESPHome come from a test environment with made-up names and values. The pictures of the displays and print files were made on a computer, the photos show real devices.

## Thanks and licence

Everything is under the [MIT licence](LICENSE). The integration was developed independently. The firmware is based on [esp32-babyfoon](https://github.com/aukeboskma/esp32-babyfoon) by aukeboskma, also MIT ([licence text](firmware/LICENSE.esp32-babyfoon.md)). Thank you! The font is [Gabarito](https://github.com/naipefoundry/gabarito) under the SIL Open Font License ([licence text](custom_components/babyphone/www/fonts/OFL.txt)).
