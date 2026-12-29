# Ultimate 2 Bluetooth — 2.4G USB Receiver Custom Firmware

[← Back to README](../README.md) · Related: [Ultimate 2 Bluetooth Controller](u2bt-controller.md)

Unofficial open-source firmware patch for the **8BitDo Ultimate 2 Bluetooth 2.4G USB Receiver** (`PID 0x6011`, stock **v1.03**, JieLi BR22). It adds **D-Input with gyro, rumble and all 4 extra buttons**, **125 Hz Switch Pro mode** and **switching modes while you play**.

> [!WARNING]
> - **Supported hardware ONLY:** **8BitDo Ultimate 2 Bluetooth 2.4G USB Receiver** (logical PID `0x6011`, type 98, JieLi BR22).
> - **Do NOT flash** onto the *Ultimate 2 Bluetooth controller*, the *Ultimate 2 Wireless controller*, or the *Ultimate 2 Wireless 2.4G receiver*. The flasher checks `CMD_IDENTIFY == 0x6011` and aborts on any other hardware.
> - Unlike the controller, the 2.4G receiver has **no hardware recovery button**. The flasher never touches the bootloader or config blocks, verifies the device's first-4K CRC before rebooting, and supports `--restore` (or 8BitDo's official updater) as long as the receiver can enter `2dc8:3208` boot mode.
> - No proprietary 8BitDo binaries are distributed; `--fetch` downloads stock public v1.03 directly from 8BitDo's API, verifies its SHA-256, and patches it locally.

## Features

- **D-Input mode** (not available in stock): gyro, rumble and all 4 extra buttons (`L4`, `R4`, `PL`, `PR`), recognised by Steam Input right away. Gyro runs at **~238 Hz** with the [custom controller firmware](u2bt-controller.md), or 100 Hz with a stock controller.
- **Square as an extra button in D-Input:** Steam does not show it, but remapping apps can use it, for example for screenshots. See [Using the Square Button](square-button.md).
- **125 Hz Switch Pro mode** (stock: 83 Hz), the same as a wired Switch Pro Controller.
- **Switch modes while connected**, with a button combo. The receiver remembers your choice. Stock has no way to choose a mode: it picks XInput or Switch Pro by itself.
- **Wake the PC with the controller** (experimental): see [Waking the PC](#waking-the-pc).

All of this works with a stock Ultimate 2 Bluetooth controller too.

## Controls (Switching Modes)

Hold for **2 seconds** while connected over 2.4G:

| Combo | Mode (remembered) |
| --- | --- |
| `SELECT + B` | **D-Input** with gyro (`2dc8:6012`) |
| `SELECT + X` | **XInput** (`2dc8:310b`, or `2dc8:3109` when the controller is off) |
| `SELECT + Y` | **Switch Pro** (`057e:2009`) |
| `SELECT + START` | **Default** (automatic XInput / Switch, as in stock) |

> **Why not `Home` + button, as over Bluetooth?** Over 2.4G, the receiver decides the mode, not the controller. It only sees your buttons once the controller is connected. This also means you can switch without turning the controller off.

## Waking the PC

> [!WARNING]
> Experimental. Tested on one Windows 11 PC with S3 sleep: it woke once in D-Input and once in Switch mode, and the controller worked afterwards. Not tested yet: XInput after sleep, long sleep, unwanted wakes, and PCs with Modern Standby (S0).

Turning the controller on wakes a sleeping PC. You can put the PC to sleep with the controller on: turn the controller off afterwards, or let it turn itself off, and turn it on again to wake the PC. Wait a few seconds after the PC wakes up, until the controller reconnects. It does not start a PC that is shut down.

In **XInput** mode, turn the controller off **before** the PC goes to sleep. The receiver does not ask for permission to wake the PC in that mode.

### Allow It in Windows

By default, Windows lets keyboards and mice wake the PC, but not controllers. You have to allow it once for each mode you use, and once for the receiver with the controller off. Windows remembers it.

1. Connect the controller in the mode you want to allow.
2. Open **Device Manager** and expand **Human Interface Devices**.
3. Open **HID-compliant game controller**. If there are several, look for `VID_2DC8&PID_6012` (D-Input) or `VID_057E&PID_2009` (Switch) under **Details → Hardware Ids**.
4. On the **Power Management** tab, tick **Allow this device to wake the computer**.
5. Turn the controller off, wait 15 seconds and do the same for the device with `VID_2DC8&PID_3109`. Its name can be an odd one: on the tested PC Windows calls it a HID barcode device.

To turn it off again, clear the same box.

<details>
<summary>The same in Terminal</summary>

Open Terminal as administrator. This allows it for the mode the receiver is in right now:

```powershell
Get-CimInstance -Namespace root/wmi -ClassName MSPower_DeviceWakeEnable | Where-Object InstanceName -match 'VID_2DC8&PID_(6012|3109)|VID_057E&PID_2009' | Set-CimInstance -Property @{Enable=$true}
```

`powercfg /devicequery wake_armed` lists the devices that can wake the PC.

</details>

## Flashing Instructions

Requires **Python 3.10+** and `pip install hidapi`. Plug in your **Ultimate 2 Bluetooth 2.4G receiver** (unplug other 8BitDo devices first, or pass `--path`).

### 1. Dry-Run First (No USB Writes)
```bash
python3 tools/u2bt_flash.py --fetch
```
Downloads stock v1.03 from 8BitDo, checks it, and looks for your receiver. Nothing is written to the receiver.

### 2. Flash the Receiver
```bash
python3 tools/u2bt_flash.py --fetch --execute
```
The receiver restarts into boot mode by itself, gets flashed and checked, and restarts again. To upgrade later, run the same command again.

### Alternative: 8BitDo's Updater (Windows)

Flashing also worked with the updater that 8BitDo ships next to its `.dat` files (`8BitDo Update v2.15`). Create the patched file first; this writes nothing to the receiver:

```bash
python3 tools/u2bt_flash.py --fetch -o backups/u2bt-dongle-patched.dat
```

Then click **USB Update** in the updater and select this file. Keep a `.dat` of your current firmware, so you can try to go back the same way (not tested yet).

### 3. Restore Stock Public v1.03
```bash
python3 tools/u2bt_flash.py --fetch --restore --execute
```
*(Or pass `--base backups/u2bt-dongle-stock-v1.03.dat --restore --execute` offline, or use 8BitDo's official Firmware Updater.)*

### Optional Flags
- `--pid 0x6011` — Use the receiver's own PID in D-Input mode instead of `0x6012`. A/B/X/Y then match the controller in Steam, but fewer programs support it. See the [comparison](u2bt-controller.md#optional-d-input-product-id---pid).
- `--name "8BitDo UM 2 Receiver"` — Custom 20-character ASCII USB product string for D-Input mode.
- `--base <path/to/stock.dat>` — Use a local stock public v1.03 `.dat` instead of `--fetch`.

---

<details>
<summary><strong>Technical details</strong></summary>

- **Hardware & flash safety:** JieLi BR22-family SoC (`pi32v2`, firmware type `98`, `JL-BR22`/`br22xx` SDK strings). Only the application region (`>= 0x4000`) is written; `uboot.boot` and `isd_config.ini` are untouched, and JLFS/BANKCB/app CRCs plus the first-4K CRC are verified before rebooting. [`dist/u2bt-dongle-v1.03-dinput-gyro.patch.json`](../dist/u2bt-dongle-v1.03-dinput-gyro.patch.json) contains our compiled `pi32v2` sections and HID descriptor.
- **D-Input 34-byte report & rumble:** Replaces stock v1.03's unused 145-byte D-Input HID descriptor with a 136-byte Ultimate 2 descriptor preserving stock `0x02`/`0x81` vendor report IDs (`Report ID 0x01`, 34 bytes: hat, sticks, analog/hair-trigger snapped triggers, 24 buttons, battery, 12-byte 6-axis IMU via the shared [`patches/u2bt_common/dinput_34b.h`](../patches/u2bt_common/dinput_34b.h) packer). Automatically sends `[a1 a5 dd 00]` to start IMU streaming and forwards `Report ID 0x05` rumble with keep-alive refresh.
- **125 Hz Switch Pro fix:** Lowers `sys_hi_timer` Switch Pro report interval (`0x1e008b4`) from `12 ms` (83.33 Hz, alternating 8/16 ms) to `8 ms` (125.00 Hz) and lowers `EP 1 IN` `bInterval` (`0x1e11496`) from `8` → `4` (4 ms USB polling) to eliminate USB SOF drift slips.
- **Remote wakeup ([`wake.c`](../patches/u2bt_dongle/wake.c)):** The idle (`0x1e11063`) and D-Input (`0x1e1106c`) configuration descriptors declare remote wakeup; the Switch one already does in stock, and the XInput one is unchanged. Stock never checks for USB suspend or signals resume, and re-enumerates whenever the controller connects or disconnects, which drops the host's permission. The mode switch call (`0x1e06eb2`) is hooked. If the host set the remote wakeup feature and the USB frame number stands still, the switch is postponed until the bus has run for 0.5 s (at most 15 s once the controller is on). When the controller connects, the receiver first signals resume for 10-12 ms, and it re-enumerates afterwards even if the mode did not change. Without that permission the switch happens at once, as in stock. This also covers Windows suspending an idle receiver while the PC is awake.
- **USB interrupt-IN deadlock fix (`usb_g_intr_write` @ `0x1e02384`):** Stock v1.03 calls `usb_g_intr_write()` from Priority-3 `sys_hi_timer` (IRQ 5) using a Priority-1 `jiffies` timeout while blocking Priority-3 USB ISR (IRQ 9), and never clears `usb_configured` on re-enumeration. Stock does not expose this because it cannot switch modes while connected. With runtime mode switching active, switching modes (especially XInput → Switch) could hang until a ~4 s watchdog reset or fail `SET_CONFIGURATION #1` (`-110`). The replacement gates IN writes on `USB_CON0` bit 2 and `USB_STATE_CONFIGURED` (`4`), and replaces the Priority-1 timeout with Priority-6 Timer0 (`2 ms`) plus per-endpoint non-blocking backoff that recovers as soon as the host polls.

</details>

<details>
<summary><strong>Building from source (Developers)</strong></summary>

Requires the JieLi `pi32v2` LLVM toolchain (install to `~/.local/opt/pi32v2` from `https://pkgman.jieliapp.com/s/linux-toolchain`, or set `PI32V2_BIN=/path/to/pi32v2/bin`):

```bash
# Run host unit tests (C report packer, hotkeys, USB TX fix + Python JLFS/repack tests)
cc -std=gnu99 -Wall -Wextra -Werror -DHOST_TEST \
    patches/u2bt_dongle/dinput_gyro.c \
    patches/u2bt_dongle/usb_tx_fix.c \
    patches/u2bt_dongle/wake.c \
    patches/u2bt_dongle/test_u2bt_dongle.c -o /tmp/test_u2bt_dongle
/tmp/test_u2bt_dongle
python3 patches/u2bt_dongle/test_u2bt_tools.py

# Rebuild patched .dat and regenerate dist/
python3 patches/u2bt_dongle/build.py \
    --fetch \
    --export-patch dist/u2bt-dongle-v1.03-dinput-gyro.patch.json
```

</details>

<details>
<summary><strong>Credits &amp; references</strong></summary>

- [kagaimiq/jielie](https://kagaimiq.github.io/jielie/datafmt/newfw.html) & [kagaimiq/jl-misctools](https://github.com/kagaimiq/jl-misctools) — JieLi BR22 JLFS/BANKCB container format, ENC/SFC scrambling, and chip-key derivation
- [JieLi `pi32v2` Linux LLVM toolchain](https://pkgman.jieliapp.com/s/linux-toolchain) — Compiler, linker, and disassembler for JieLi `pi32v2`
- [libsdl-org/SDL](https://github.com/libsdl-org/SDL) (`SDL_hidapi_8bitdo.c`) — Ultimate 2 34-byte D-Input report layout and IMU format

</details>
