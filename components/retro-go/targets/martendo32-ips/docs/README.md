
# Martendo32-IPS
- Build Guide & BOM: https://github.com/hagbardZ/Martendo32
- Status: Complete

Command to build (ESP-IDF v5.5.4 or newer): `python rg_tool.py --target martendo32-IPS build-img --no-networking`

python rg_tool.py --target martendo32 build-img launcher snes9x retro-core gwenesis sm64-go --no-networking
python rg_tool.py --target martendo32 release launcher snes9x retro-core gwenesis sm64-go --no-networking
Flash size: 15.688 MB


## Hardware
- Martendo32
- Wireless-Tag ESP32-P4 WT0132P4-A1-N16R32
- Display: https://de.aliexpress.com/item/1005005797273047.html?spm=a2g0o.order_list.order_list_main.23.4af05c5fI1S7JY&gatewayAdapt=glo2deu
- ST7789V 320*240 2.8" SPI Display - IPS full view screen RGB565
- SD card over SDMMC (4 bits)
- NS4168 DAC
- TP4056 charge chip
- 2.5mm audio jack
- Volume wheel
- USB-C for charging and firmware updates
- USB OTG host support: up to two USB HID joysticks/gamepads via a USB hub (player 1/player 2)
- USB HID mouse support: drives the Amiga mouse in amiga-go
- USB HID keyboard support: usable as a gamepad in the launcher, or as a real Amiga keyboard in amiga-go (F12 opens the menu)


## Bluetooth audio
- The ESP32-WROOM-32 companion module acts as an I2S-to-Bluetooth bridge
  (A2DP source): audio played by the ESP32-P4 over I2S can be sent to a
  Bluetooth speaker/headphone instead of the local DAC.
- P4-side command link: UART2 at 115200 8N1 — P4 IO8 (TX) → WROOM GPIO18,
  P4 IO9 (RX) ← WROOM GPIO23 (`RG_BLUETOOTH_WROOM` in `config.h`; UART0
  remains the P4 console/download port).
- Usage: Launcher → Options → **Bluetooth** (between Brightness and Volume) →
  put the target device in pairing mode → *Search devices* → select it in the
  list to connect. *Disconnect* / *Reconnect last* are also available there;
  the last connected device is remembered by the WROOM module and reconnected
  automatically on boot.


## Input
- The directional pad (Up/Down/Left/Right) is driven by an Adafruit 2765
  Mini 2-Axis Analog Thumbstick over the ADC (`RG_GAMEPAD_ADC_MAP`), wired
  X = GPIO52 and Y = GPIO53 (potentiometers between +3V3 and GND).
  The up/down/left/right buttons are therefore not used.

- The d-pad source can be selected with `RG_GAMEPAD_DPAD_SOURCE_STICK`
  (1 = Adafruit 2765 analog thumbstick over ADC, default; 0 = d-pad buttons
  over GPIO).


## Images
<img width="1718" height="1050" alt="Martendo32" src="https://github.com/user-attachments/assets/e1ad5767-983e-4a02-aa00-4a6fad012994" />

