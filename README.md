# ESP32 Fresnel Guard

[![Platform](https://img.shields.io/badge/Platform-ESP32%20%7C%20ESP8266-00979D?style=flat-square&logo=espressif&logoColor=white)](https://www.espressif.com/)
[![Framework](https://img.shields.io/badge/Framework-Arduino%20IDE-00979D?style=flat-square&logo=arduino&logoColor=white)](https://www.arduino.cc/)
[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg?style=flat-square)](LICENSE)

A DIY, camera-free motion/crossing detector built with an **ESP32** and a **NodeMCU (ESP8266)**. It detects when someone crosses between the two boards using Wi-Fi signal strength (**RSSI**), logs timestamps to an onboard **EEPROM**, shows live status on a **16×2 LCD**, and acts as a wireless **Bluetooth (BLE) keyboard** to switch browser tabs (`Ctrl + 1`) on Windows 11.

<p align = "center">
   <img src = "media/setup_photo1.jpg" width = "48%" alt = "Hardware Setup 1" />
   <img src = "media/setup_photo2.jpg" width = "48%" alt = "Hardware Setup 2" />
</p>


## Features
- **Wi-Fi Crossing Detection:** NodeMCU broadcasts a `FresnelTX` Wi-Fi network; ESP32 tracks signal drops (smoothed to avoid false alarms).
- **Wireless Boss Key (BLE):** Sends `Ctrl + 1` to Windows 11 over Bluetooth when a crossing happens—no USB cable or extra software needed.
- **Persistent Logging:** Saves up to **60 crossing timestamps** in the RTC module's `AT24C32` EEPROM so logs survive power cuts.
- **Recalibration Button:** Press the button on `GPIO 18` to re-baseline the signal without rebooting or dropping Bluetooth.
- **Local Alerts:** 16×2 I²C LCD readout, active buzzer beep, and onboard blue LED.

## How It Works

Instead of using a camera or PIR motion sensor, **Fresnel Guard** detects people using changes in the Wi-Fi signal between the two boards:

1. **Continuous Wi-Fi Signal (Transmitter):** The **NodeMCU (ESP8266)** creates a local Wi-Fi network (`FresnelTX`) and continuously sends UDP packets across the room.
2. **Baseline Calibration (Receiver):** When the **ESP32** boots up (or when you press the recalibration button on `GPIO 18`), it measures the empty-path signal strength (**RSSI**) for 4 seconds to save a baseline.
3. **Smoothing & Drop Detection:** As the ESP32 monitors the live signal, it smooths out random noise using a moving average. When someone walks between the two boards, their body absorbs and scatters the Wi-Fi signal—causing a noticeable **RSSI drop** below the baseline.
4. **Crossing Alerts & Logging:** As soon as the drop crosses the threshold, the ESP32:
   - Updates the **16×2 LCD** to `CROSSING!`, beeps the buzzer (`GPIO 19`), and lights the onboard blue LED (`GPIO 2`).
   - Saves the current Unix timestamp from the **DS3231 RTC** into the onboard **`AT24C32` EEPROM** (holds up to 60 crossings even after power loss).
   - Sends **`Ctrl + 1`** over **Bluetooth LE** to Windows 11 to instantly switch your active browser tab.
5. **Resetting to Ready:** Once the path clears and the signal recovers past the hysteresis buffer, the status returns to `CLEAR`—preventing rapid false triggers.


<p align = "center">
   <img src = "media/rssi_plot.png" width = "50%" alt = "Serial Plotter Graph" />
</p>
<!-- ![Serial Plotter Graph](media/rssi_plot.png) -->



https://github.com/user-attachments/assets/9390ded6-af82-4f73-8724-946d01717561



## Hardware Used
- ESP32 DevKit (Receiver)
- NodeMCU V3 / ESP8266 (Transmitter)
- JHD 162A 16×2 LCD with HW-61 I²C adapter (`0x27`)
- HW-084 DS3231 RTC module with `AT24C32` EEPROM (`0x57`)
- Active buzzer + tactile push button
- Steady 5V supply (USB or 5V power bank)

![Wiring Diagram](media/wiring_diagram.png)
[View interactive circuit on Cirkit Designer](https://app.cirkitdesigner.com/project/2e8148c3-20d8-4cbd-8bfd-0cd3d7611a5a)

## Wiring (ESP32 Receiver)

| Component | Module Pin | ESP32 Pin |
| :--- | :--- | :--- |
| **16×2 I²C LCD** | `VCC` / `GND` | `VIN` (5V) / `GND` |
| | `SDA` / `SCL` | `GPIO 21` / `GPIO 22` |
| **DS3231 RTC** | `VCC` / `GND` | `3V3` / `GND` |
| | `SDA` / `SCL` | `GPIO 21` / `GPIO 22` |
| **Active Buzzer** | `+` / `-` | `GPIO 19` / `GND` |
| **Recalibration Button** | Pin 1 / Pin 2 | `GPIO 18` / `GND` |
| **Status LED** | Built-in | `GPIO 2` |

*The NodeMCU transmitter needs no extra wiring—just plug it into 5V USB power across the path.*

## Setup & Required Fixes

### 1. Windows USB Drivers
Make sure you use a **USB data cable**, then install:
- **NodeMCU (CH340G):** WCH CH340 / CH341 driver
- **ESP32 (CP2102):** Silicon Labs CP210x Universal Windows Driver

### 2. Board Packages (Arduino IDE)
Go to **File → Preferences → Additional boards manager URLs** and paste:
```text
http://arduino.esp8266.com/stable/package_esp8266com_index.json
```
Then open **Tools → Board → Boards Manager**:
- Install **`esp8266`** → select **NodeMCU 1.0 (ESP-12E Module)**.
- Install **`esp32`** → select **ESP32 Dev Module** *(version **`2.0.17`** is recommended for reliable BLE keyboard support on Windows 11).*

### 3. Libraries
- `LiquidCrystal I2C` (Frank de Brabander) — *safe to ignore the AVR warning on ESP32.*
- `RTClib` (Adafruit)
- `ESP32 BLE Keyboard` (T-vK)

### 4. Common Fixes
- **`Sketch too big` error:** Go to **Tools → Partition Scheme** and select **`Huge APP (3MB No OTA/1MB SPIFFS)`**.
- **`std::string` to `String` error (ESP32 core 3.x):** Downgrade `esp32` to **`2.0.17`**, or wrap `deviceName.c_str()` and `deviceManufacturer.c_str()` in `String(...)` on lines 106 and 117 of `BleKeyboard.cpp`.
- **LCD blinking on battery:** A single 3.7V Li-ion cell drops under Wi-Fi spikes. Power via a **5V power bank** or add a **5V boost converter** (like an MT3608) before the 5V rail.
- **BLE paired but not typing:** Remove `ESP32 FresnelGuard` in Windows Bluetooth settings, press `EN` on the ESP32, and re-pair until it says **Connected**.

## How to Use
1. Upload `transmitter_nodemcu/transmitter_nodemcu.ino` to the NodeMCU and power it across the doorway or desk.
2. Upload `receiver_esp32/receiver_esp32.ino` to the ESP32 and keep the path clear for the 4-second calibration.
3. Pair **`ESP32 FresnelGuard`** in Windows 11 Bluetooth settings.
4. Open **Serial Monitor** at **`115200` baud** to use commands:
   - `LOG` — print all saved crossing timestamps from EEPROM.
   - `CLEAR` — reset the saved log count to `0`.

## Credits & License
Inspired by Adrian Cubas's *Fresnel Guard* Wi-Fi sensing concept. Released under the [MIT License](LICENSE).
