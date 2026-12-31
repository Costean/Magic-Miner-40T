# Costean OS on the Magic Miner 40T: every clamp and trip

The source of truth is `main/mm40t/mm40t_core.{h,c}` (pure C, host tested in `test/costean/test_mm40t.cpp`, run by
`test/costean/run.sh`). The power task is `main/mm40t/mm40t_power.c`. Do not raise any hard limit. The values come from the stock firmware.

## Hard limits (compile-time, checked twice)
| limit | value | where it bites |
|---|---|---|
| PSU output voltage | **10,500 to 11,700 mV** (40t.16, added in this build; was 10,500 to 11,500) (whole hashboard string; about 1.10 V per chip at 11.00 V and about 1.17 V per chip at 11.70 V if the 30 chips are wired as 10 groups of 3, not yet confirmed) | API validation rejects out-of-range values; `mm40t_clamp_volt_mv()` clamps again just before the PSU frame is built; `psuyg_build_set_vout()` refuses to build a frame outside the range. Stock's own check was broken (allowed up to 140 V). |
| ASIC frequency | **400 to 850 MHz** (40t.15, added in this build; was 400 to 675), on the 6.25 MHz PLL grid | API rejects; `mm40t_clamp_freq()` clamps and floors onto the grid before any PLL write |
| Profiles | Power Saving 500 MHz / 11,000 mV / 65 °C (first-boot default); Balanced 600 / 11,500 / 65; Performance 675 / 11,500 / 65 (65 C is the default target for every profile; the slider changes it); Custom stays inside the limits above (up to 850 MHz since 40t.15, up to 11,700 mV since 40t.16) | identical to the stock profile page |
| Target temperature | 35 to 72 °C | API rejects, then clamped |
| Manual fan | 25 to 100 % (when Automatic is off) | API rejects, then clamped |
| Saved settings | NVS values outside the limits (corruption, an old build) | ignored at boot: back to Power Saving with a warning |

## Ramp
- **Frequency:** 6.25 MHz every 300 ms, up or down (stock's ramp). That is about 22 s from idle to 500 MHz.
- **Stopping:** ramp down to 50 MHz before the PSU is switched off.

## Start-up gates (the PSU stays OFF until all pass)
1. **EMC2103 (0x2E) and at least one TMP1075 (0x48/0x49) found on I2C bus 0.** Otherwise: trip `SENSOR`, mining disabled.
2. **PSU answers on I2C bus 1, address 0x01, with a well-formed reply** (header `00 AB 00 CMD 00 LEN … CHK CD`, value under 24 V). Otherwise: trip `INIT`.
3. **PSU set to the clamped voltage, then the readback is within ±3 %.**
4. **Chip enumeration finds all 30 BM1370.** Fewer: trip `CHIP_COUNT`, PSU off, latched.
5. **The PSU readback is checked against 0 while the hashboard should be off.** More than 2 V while off is logged as a warning.

## Trips while running (sampled every 1 to 2 s)
| trip | condition | action |
|---|---|---|
| `ASIC_HOT` | hottest ASIC above **80 °C** | ramp down, PSU off, fans 100 %, **cooling** |
| `BOARD_HOT` | board sensor above **105 °C**: max of TMP1075 0x48 (the sensor stock reads) and 0x49 (only if it answered the boot probe) | same as above |
| `PSU_READ` | **3** PSU read errors in a row | ramp down, PSU off, fans 100 %, **latched fault** |
| `VREADBACK` | PSU readback outside ±3 % of the set point **3** times in a row | latched fault |
| `FAN` | **5** readings in a row with **either** fan tach (GPIO2 or GPIO3) at 0 rpm while duty ≥ 25 % | latched fault |
| `SENSOR` | the ASIC sensor (EMC2103 diode 1) **or** the board sensor (TMP1075) unreadable for **3** samples in a row. Read failures are NaN, never a number (the old -1 sentinel is gone) | latched fault (never mines blind) |

## Start-up settle window (40t.17)
After every hashboard power-up (cold boot and the restart after cooling) the first **10 samples (~10 s)** are a settle window. In it an ASIC reading above 80 °C must repeat on **3 samples in a row** to trip (the EMC2103 keeps a 4-conversion running average that can still hold values from before the chips were powered), and an unreadable ASIC reading, a PSU read error, a LOW voltage readback (rail still rising) and a 0 rpm fan are not counted. Never relaxed: board above 105 °C or unreadable, readback more than 3 % HIGH, 140 A overcurrent. Thresholds are unchanged; after the window every check is as before. An overheat trip inside the window or with the clock idle at 50 MHz restarts at the same frequency and saves nothing (before 40t.17 every such trip saved -25 MHz, so false trips at power-up ratcheted the frequency down).

## Safe shutdown (40t.17, POST /api/costean/shutdown, "Shut down" on the dashboard)
1. clock to 50 MHz, expected hashrate 0; 2. voltage down in 100 mV steps every 300 ms to 10,500 mV through the normal clamped set-VOUT path; 3. chips into reset, PSU OFF, readback must fall below 1.5 V (else latched FAULT "PSU did not switch the hashboard off"); 4. fans 100 % until the board is at or below 45 °C (10 s minimum, 180 s maximum); 5. SAFE TO UNPLUG: fans 25 %, clean-off marker mm40t_clean in NVS. The board never restarts by itself while shut down; a normal restart mines again. Saved frequency, voltage, profile and pools are untouched. FAULT outranks the shutdown screen; the shutdown screen outranks BLOCK FOUND.

## PSU output-off reply and the overheat_mode flag (40t.18)
- While its output is OFF the YeeGo PSU answers the VOUT read (cmd 0x02) with a frame that starts 00 AB 00 02 but is not a voltage frame (seen after the shutdown OFF command and at boot before the PSU is switched on). It is treated as "output off, 0 mV". The rest of that frame is logged once so it can be checked.
- Shutdown rail check: after the OFF command the rail counts as off only after 3 answers in a row that are a reading below 1.5 V or the output-off reply. A reading of 1.5 V or more at any point, or no usable answer, keeps it unconfirmed and latches FAULT "PSU did not switch the hashboard off". While cooling or safe, a reading of 1.5 V or more latches the FAULT.
- 40t.1: while cooling or safe, only readings taken after cooling began count, and the FAULT needs 2 fresh readings of 1.5 V or more in a row. A missing answer never latches there. The power-task iteration that runs the shutdown does not check the rail with the reading taken before the shutdown.
- overheat_mode (NVS + RAM) is only the fan-100 % flag on the 40T. It is cleared in both copies at boot, kept in step afterwards, and never restored from the previous run. Trips are owned by the mm40t safety layer.

## Cooling and restart (copied from stock)
- **Cooling check:** every 5 s, wait for ASIC ≤ **45 °C** and board ≤ **95 °C** on **6** checks in a row.
- **Restart:** at the old frequency minus **25 MHz** (never below 400, on the grid), at the same clamped voltage, through the normal start-up gates.
- **Latched faults:** the PSU stays off until a reboot or an explicit clear from the UI.

## Things the firmware never does
- It never writes eFuses or the bootloader, partition table, factory or ota_0 (stock), and never erases the whole flash.
- It never runs the hashboard above 11,700 mV (11,500 mV before 40t.16) or 850 MHz (675 MHz before 40t.15), whatever the API, NVS or UI ask for.
- It never starts the PSU before the sensors and the PSU link are proven, and never mines with fewer than 30 chips answering.

## Sensors and fans on the 40T (1.0.0-40t.2, confirmed against the stock firmware and a live read-only check)
- ASIC temperature: EMC2103 diode 1 only. Diodes 2 to 4 are not wired (stock reads -1) and are never read or logged.
- Board temperature: TMP1075 at 0x48 (the one stock shows as temp_board), plus 0x49 if the boot probe finds it.
- Note: stock's own 105 °C check uses a "VR temperature" that is held at 0 while running on the 40T, so on stock it never fires. Ours is armed.
- Fans: GPIO12 PWM (LEDC, 25 kHz, 10-bit, not inverted), tachs on GPIO2 and GPIO3 (2 pulses per revolution, counted over 1 s). 70 % at start-up, PID to the target temperature with a 25 % floor, 100 % on any trip. The EMC2103 does not drive the fans.

## Updates for 1.0.0-40t.3
- Overcurrent: PSU output current above 140 A for 3 reads in a row trips and latches (stock limit). An unreadable current never trips by itself.
- PSU off: after every OFF the output voltage is read back for up to 3 s. If it does not fall after a trip, the board is latched FAULT with "PSU did not switch off". The ASIC is stopped first (50 MHz, reset low).
- No pool configured: the hashboard stays off. With a pool it idles at 50 MHz until the pool has connected, then ramps with the stock ramp.
