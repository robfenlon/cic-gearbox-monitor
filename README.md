# Gearbox Monitor

A full-screen app for [CFW](https://github.com/josemalm32/cic-plugin-framework) on the BMW CIC. It shows live values of
the ZF 8HP automatic gearbox: the gear, the selector, the ATF temperature, the converter lock-up, the shaft speeds and the
slip of the torque converter. It reads them from the gearbox control unit (the EGS) and the engine rpm from the diesel
engine control unit (the DDE).

![Main page, 800x480](docs/preview-800x480.png)

![Main page, 1280x480](docs/preview-1280x480.png)

The pictures are host previews with sample values, not photos from a car.

## What it shows

**Page 1** has four panels:

| Panel | Shows |
|---|---|
| Gear | The gear in a 7-segment digit: `P`, `r`, `n`, `d` or `1` to `8`. Under it the P R N D strip, `SPORT` in S mode, and the KICKDOWN and BRAKE lights. |
| ATF temperature | A 0 to 150 °C gauge with cold, normal, warm and hot zones. Under it the highest ATF temperature of the session and the engine oil temperature from the EGS. |
| Speeds | Engine, turbine (converter output) and output shaft rpm, and the slip: engine minus turbine rpm. The caption shows the highest slip of the session while driving. Under it the state of the converter lock-up clutch. |
| Time in | The shares of time in D, S and M that the EGS has counted. |

The gear is not read from the EGS. The app works it out from the turbine and output speeds: in D, with the output shaft
at 100 rpm or more, the ratio of the two must be within 3 % of an 8HP70 gear ratio (4.714, 3.143, 2.106, 1.667, 1.285,
1.000, 0.839, 0.667). During a shift no ratio matches; the last gear stays on screen for 1 s, then the digit shows `d`.

A value that the app has not read, or that is too old, shows `--`. Values read on each cycle expire after 3 s,
temperatures after 15 s and the time shares after 3 min. The gauge has no needle without a temperature.

**Page 2** lists the raw reads:

![Raw page, 800x480](docs/preview-raw-800x480.png)

Each row shows the request, its status, the counts of good and failed answers, the age of the last good answer and its
data bytes after the DID. The line under the table shows how the engine rpm is read.

| Status | Meaning |
|---|---|
| `OK` | the last answer was good |
| `NRC xx` | the control unit refused the request with this code; the app tries again on the next cycle |
| `off, NRC xx` | the control unit does not have this read (NRC 11, 12 or 31); the app stops asking until you open the screen again |
| `no answer` | no answer within 1.5 s |
| `bad reply` | an answer of the wrong length or for another DID |
| `no car` | CFW has no connection to the car |

The header shows `Gearbox answering`, `Gearbox not answering`, `No connection to the car` or `Diagnosis service
missing`.

## Keys

| Key | Action |
|---|---|
| Turn the controller right | raw page |
| Turn the controller left | page 1 |
| Press the controller on page 1 | reset the session maxima (ATF temperature and slip) |
| BACK | close the full screen |

## Reads

| Value | Control unit | Request | How often |
|---|---|---|---|
| Selector and mode | EGS (18) | `22 DA2E` | each cycle |
| Turbine and output rpm | EGS (18) | `22 DA2A` | each cycle |
| Converter lock-up | EGS (18) | `22 DA22` | each cycle |
| Engine rpm | DDE (12) | `22 5955`, else dynamic DID F304 | each cycle |
| Kickdown | EGS (18) | `22 DA1F` | every second cycle |
| Brake switch | EGS (18) | `22 DA28` | every second cycle |
| ATF temperature | EGS (18) | `22 DA12` | every 5 s |
| Engine oil temperature | EGS (18) | `22 DA25` | every 5 s |
| Time in D, S and M | EGS (18) | `22 DA37` | on opening, then every 60 s |

A cycle takes at least 250 ms. The app sends one DID per request and reads only while the full screen is open, and for
15 s after it closes, so that a quick look at another screen does not restart everything. It does not read in the
background.

When the EGS does not answer, the app waits 1 s, 2 s, then 5 s between cycles. When CFW has no connection to the car, it
does the same and shows `No connection to the car`.

The engine rpm is read with `22 5955`. If the DDE refuses that request, the app defines the dynamic DID F304 as the two
bytes of 5955 (`2C 03 F3 04`, `2C 01 F3 04 59 55 01 02`) and reads F304 until the screen opens again. Live Monitor and
DPF Alert use F303, so the blocks do not overlap.

## Requirements

- CFW 0.12 or later (`min_framework=7`).
- A ZF 8HP gearbox with its EGS at address 18. The gear ratios are those of the 8HP70; on another 8HP the gear may show
  `d` only.
- For the engine rpm and the slip: a UDS diesel DDE with DID 5955. Without it, these show `--` and the rest works.
- A CIC with a screen of 800x480 or 1280x480.

## Installing

1. Download `gearbox-monitor.zip` and extract it to the root of a FAT32 USB stick. It holds `plugins/gearbox-monitor/`.
2. Insert the stick, open **Settings > CFW > Install and manage apps** and select **+ Gearbox Monitor**.

The app does not start with the CIC. Open **Vehicle information > Gearbox Monitor** and select **Open Gearbox Monitor**.
To remove it, choose it in the install menu, then **Options > Remove**.

## Logs

Turn on **Settings > CFW > Logging** to log to `logs/gearbox-monitor/plugin.log`. The log shows:

- the first good answer of each read, with the request and the reply bytes;
- each change of status of a read, and the bytes of a bad reply;
- the link state of the EGS, and the switch of the engine rpm to F304;
- a `sel:` line each time the selector bytes change, with the turbine and output rpm, the ratio and the gear worked out
  from it.

To collect the logs, put an empty `CFW/logs_only` on a CFW stick and insert it; they are copied to `CFWLOGS/`.

## First drive checklist

The app is built and tested on a PC only. Nothing in this README has been seen in a car yet. Before trusting it, check:

1. With logging on, open the app and turn to the raw page with the engine running. Note the status of each read.
2. Drive in D and compare the gear with the instrument cluster. Shift through S and M too, and send the `sel:` lines of
   the log: they show how this EGS encodes the selector.
3. From a cold start, the ATF temperature should be close to the outside temperature, and climb to about 70 to 90 °C
   when warm.
4. Press the accelerator to the floor and check that KICKDOWN lights up; press the brake and check BRAKE.
5. Watch how smooth the screen is. A slow screen means the frame takes too long on the CIC.

## Known risks

- The EGS reads come from OBDb's BMW 5 Series table, which marks them as debug values for cars up to 2010. A 2010 F10
  may encode some of them differently, or not have them.
- That the CIC can reach the EGS at address 18 has not been checked. The DDE (12) answers Live Monitor.
- The selector values are an assumption: 0 P, 1 R, 2 N, 3 to 9 and 16 D; mode 3 D and 5 S. Unknown values show as
  `SEL xx` or `MODE xx`.
- The kickdown light turns on from a value of 50 out of 100. The real range of DA1F is unknown.
- The unit of the D, S and M times is unknown, so the app shows only shares.
- CFW's diagnosis service remembers one owner of the dynamic DIDs per control unit. While DPF Alert or Live Monitor
  also use a dynamic DID on the DDE, the service refuses a dynamic read from the app that did not define last, and that
  app defines its block again. This costs a few extra requests per read; the values stay correct.
- While the screen is open, the app sends up to about 20 requests per second through CFW's shared service. Other apps
  that read the car at the same time get slower answers.

## Building

Builds run in WSL (Ubuntu) or Linux. Nothing is deployed to the car: the result is `app/dist/gearbox-monitor.zip` and
its `receipt.json`.

1. Install the tools: `sudo apt install gcc gcc-sh4-linux-gnu binutils-sh4-linux-gnu python3`.
2. Download `CFW-sdk.zip` from CFW release v0.12.0, check its SHA-256 against `dependencies.lock.json` and extract it, for
   example to `C:\dev\tools\cfw-sdk-0.12.0`.
3. Run `scripts/build.sh /mnt/c/dev/tools/cfw-sdk-0.12.0`. It runs the tests, draws the previews, builds `app.so` for
   the CIC and packages it.

The previews draw `app/view.c` with the LVGL library of the SDK for a few fixed scenes (driving, sport with kickdown,
parked cold, gearbox not answering, raw page) at both sizes, into `tests/preview/`. The build copies three of them into
`docs/`.

`app/` is the CFW project: every `.c` file in it is built into `app.so`. `app/sdk.lock.json` pins the SDK; do not edit it.

## Licence

PolyForm Noncommercial 1.0.0, see [LICENSE.md](LICENSE.md) and [NOTICE.md](NOTICE.md). `app/egs.h` is adapted from
OBDb and is under CC BY-SA 4.0; the engine rpm read comes from cic-live-monitor.
