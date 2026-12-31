# Gearbox Monitor

A full-screen app for [CFW](https://github.com/josemalm32/cic-plugin-framework) on the BMW CIC. It shows live values of
the ZF 8HP automatic gearbox: the gear, the lever position, the ATF temperature, the converter lock-up, the shaft speeds
and the slip of the torque converter. It reads them from the gearbox control unit (the EGS) and the engine rpm from the
diesel engine control unit (the DDE).

The app also tries other sources of the gear, and can scan the EGS for a byte that holds the gear. These are
experiments: their results go to the log, so that a later version can use the source that works.

![Main page, 800x480](docs/preview-800x480.png)

![Main page, 1280x480](docs/preview-1280x480.png)

The pictures are host previews with sample values, not photos from a car.

## What it shows

**Page 1** has four panels:

| Panel | Shows |
|---|---|
| Gear | The gear in a 7-segment digit: `P`, `r`, `n`, `d` or `1` to `8`. Under it the P R N D strip, and the KICKDOWN and BRAKE lights. |
| ATF temperature | A 0 to 150 °C gauge with cold, normal, warm and hot zones. Under it the highest ATF temperature of the session and the engine oil temperature from the EGS. |
| Speeds | Engine, turbine (converter output) and output shaft rpm, and the slip: engine minus turbine rpm. The caption shows the highest slip of the session while driving. Under it the state of the converter lock-up clutch. |
| Time in | The shares of time in D, S and M that the EGS has counted. |

The lever position (P, R, N or D) comes from the EGS read DA27: 1 P, 2 R, 3 N and 4 D in the second byte, as measured
on a 2010 F10 and an F30. Another value shows as `SEL xx` under the digit, with no lever position.

The app does not trust DA27 blindly. While the output shaft turns at 300 rpm or more, P cannot be true, and R cannot be
true if the speeds match a forward gear. If DA27 says so on 3 speed replies in a row, the app stops using it for the
lever for as long as the app runs, and shows `SEL ?`. Page 3 shows whether DA27 is in use.

The gear number on page 1 is not read from the EGS. The app works it out from the turbine and output speeds. The output
shaft must turn at 100 rpm or more, and the ratio of the two speeds must be within 3 % of a gear ratio of the
first-generation 8HP: 4.714, 3.143, 2.106, 1.667, 1.285, 1.000, 0.839 or 0.667. The 8HP45, 8HP55, 8HP70 and 8HP90 (BMW
GA8HP45Z, GA8HP70Z and so on) share these ratios. The app shows the gear in D, and also when DA27 gives no usable lever
position. During a shift no ratio matches; the last gear stays on screen for 1 s, then the digit shows `d`. When the app
has no lever position at all, the strip shows no letter and the digit shows `-` until a ratio matches. Page 3 shows the
gear that the EGS reports in DA2E next to the gear from the ratio, so that one can be checked against the other.

A value that the app has not read, or that is too old, shows `--`. Values read on each cycle expire after 3 s,
temperatures after 15 s and the time shares after 3 min. The gauge has no needle without a temperature.

**Page 2** lists the raw reads of page 1:

![Raw page, 800x480](docs/preview-raw-800x480.png)

Each row shows the request, its status, the counts of good and failed answers, the age of the last good answer and its
data bytes after the DID. The line under the table shows how the engine rpm is read.

| Status | Meaning |
|---|---|
| `OK` | the last answer was good |
| `NRC xx` | the control unit refused the request with this code; the app tries again on the next cycle |
| `off, NRC xx` | the control unit does not have this read (NRC 11, 12 or 31); the app stops asking until you open the screen again |
| `off` | on page 3 only. Either the read got no answer while the control unit answered other reads, or nothing else is asked of that unit: the app does not ask again for as long as it runs. Or CFW refused the request, for example for an address it does not allow: the app asks again when you open the screen again. The log tells which. |
| `no answer` | no answer within 1.5 s |
| `bad reply` | an answer of the wrong length or for another DID |
| `no car` | CFW has no connection to the car |

The header shows `Gearbox answering`, `Gearbox not answering`, `No connection to the car` or `Diagnosis service
missing`.

**Page 3** shows the gear sources:

![Gear sources page, 800x480](docs/preview-sources-800x480.png)

The table has the same columns as page 2, for these reads:

| Row | Request | What it is |
|---|---|---|
| EGS gear | `18: 22 DA2E` | The gear that the EGS has engaged: 1 to 8 in the second byte, 0A in R. On a 2010 F10 it reads 01 in P, N and D at a standstill. Seen in R, 1st and 2nd only so far. |
| EGS rpm | `18: 22 DA34` | Probably the engine rpm as the EGS sees it, 1 rpm per bit: about 680 at idle on a 2010 F10. Shown and logged to compare it with the engine rpm of the DDE. |
| DDE gear | `12: 22 5881` | A gear that the DDE may report. The coding is unknown. |
| DDE gear int | `12: 22 564F` | Another gear that the DDE may report. The coding is unknown. |
| CIC gear | `63: 22 D031` | A gear that address 63, the head unit itself, may report. The coding is unknown. |
| EGS ident | `18: 22 F150` | The SGBD index of the EGS: it tells which EGS software the car has. |

Under the table:

- `Lever from DA27` or `Lever from none`, and `doubted: DA27` when the app no longer trusts DA27.
- The ratio of the speeds and the gear it matches, the gear from DA2E (`EGS gear 4`, or `DA2E` and its bytes for a value
  without a known meaning), and the output shaft rpm.
- The state of the EGS scan (see below).
- `Steady cycles by gear`: how many cycles the app has seen in each gear, with the same ratio for at least 1 s.
- Up to 3 candidates: bytes of the reads that follow the gear.

A candidate line reads like this:

```
1. 18 DA0C byte 1: 1=05 2=06 3=07 4=08 5=09 6=0A 7=-- 8=--  ok 1475/1475, 31 returns
```

The value of byte 1 of the EGS read DA0C was 05 in each steady cycle in 1st gear, 06 in 2nd and so on. `--` means
that gear has not been seen yet. `ok` counts the samples that matched the value of their gear. `returns` counts the
samples in a gear that the car had left and then come back to. A byte that only counts up does not return to an old
value, so returns tell a gear byte from a counter.

A byte becomes a candidate when it has been seen in at least 3 gears, with a different value in each gear and the same
value at least 9 times in 10 within a gear. The first candidate is shown in blue. The app does not use the candidates
for the screen: they are only shown and logged.

## Keys

| Key | Action |
|---|---|
| Turn the controller right | next page |
| Turn the controller left | previous page |
| Press the controller on page 1 | reset the session maxima (ATF temperature and slip) |
| Press the controller on page 3 | start or stop the EGS scan |
| BACK | close the full screen |

## Reads

| Value | Control unit | Request | How often |
|---|---|---|---|
| Lever position | EGS (18) | `22 DA27` | each cycle |
| EGS gear | EGS (18) | `22 DA2E` | each cycle |
| Turbine and output rpm | EGS (18) | `22 DA2A` | each cycle |
| Converter lock-up | EGS (18) | `22 DA22` | each cycle |
| Engine rpm | DDE (12) | `22 5955`, else dynamic DID F303 | each cycle |
| EGS rpm | EGS (18) | `22 DA34` | each cycle |
| Kickdown | EGS (18) | `22 DA1F` | every second cycle |
| Brake switch | EGS (18) | `22 DA28` | every second cycle |
| DDE gear | DDE (12) | `22 5881` | every second cycle |
| DDE gear int | DDE (12) | `22 564F` | every second cycle |
| CIC gear | head unit (63) | `22 D031` | every second cycle |
| ATF temperature | EGS (18) | `22 DA12` | every 5 s |
| Engine oil temperature | EGS (18) | `22 DA25` | every 5 s |
| Time in D, S and M | EGS (18) | `22 DA37` | on opening, then every 60 s |
| EGS ident | EGS (18) | `22 F150` | once; again after 60 s while it has no answer |

A cycle takes at least 250 ms. The app sends one DID per request and reads only while the full screen is open, and for
15 s after it closes, so that a quick look at another screen does not restart everything. It does not read in the
background.

When the EGS does not answer, the app waits 1 s, 2 s, then 5 s between cycles. When CFW has no connection to the car, it
does the same and shows `No connection to the car`.

The engine rpm is read with `22 5955`. If the DDE refuses that request, the app defines the dynamic DID F303 as the two
bytes of 5955 (`2C 03 F3 03`, `2C 01 F3 03 59 55 01 02`) and reads F303 until the screen opens again. These are the
requests that Live Monitor uses for the N57 DDE. The DDE of a 2010 F10 refused both the direct read and the dynamic DID
F304 that 0.2.0 used.

The DDE gear, DDE gear int and CIC gear reads are guesses. A refusal or a missing answer only turns them off (see the
statuses of page 3); it never changes the link state in the header.

## EGS scan

The scan looks for EGS reads that the app does not know yet, and watches them for a byte that follows the gear. It
starts only when you press the controller on page 3, and stops only when you press it again. Like all reads, it pauses
15 s after you close the full screen, and goes on where it was when you open the screen again. It runs in two steps:

1. **Find.** The app asks each EGS DID from DA00 to DAFF once, 8 per cycle, except the 10 that it reads anyway. A DID
   without an answer is asked once more later, then skipped. This takes from about 15 s to a minute or two, depending
   on how fast the EGS answers and how many DIDs stay silent. Page 3 shows `EGS scan: finding, at DAxx, n found`.
2. **Watch.** The app asks the DIDs that answered again, 4 per cycle, in turns. A DID that changes on more than half of
   20 reads is a counter or a sensor value, not a gear, and is no longer asked. Page 3 shows
   `EGS scan: watching n of m DIDs, round r`.

When you stop the scan, the log gets a summary with the final candidates.

The matcher compares the first 8 data bytes of the reads with the gear worked out from the speeds. It takes all reads of
pages 2 and 3 except the speeds, the two engine rpm reads and the EGS ident, and the DIDs that the scan found. It runs
with or without the scan, and uses only cycles in which the same gear has held for 1 s. The best matches show as
candidates on page 3.

The scan adds up to 8 requests per cycle. Other apps that read the car at the same time get slower answers while it
runs.

## Requirements

- CFW 0.12 or later (`min_framework=7`).
- A ZF 8HP gearbox of the first generation (8HP45, 8HP55, 8HP70, 8HP90) with its EGS at address 18. A later 8HP has
  other ratios: the app then shows `d` instead of the gear number, and the rest works.
- For the engine rpm and the slip: a UDS diesel DDE with DID 5955. Without it, these show `--` and the rest works.
- A CIC with a screen of 800x480 or 1280x480.

## Installing

1. Download `gearbox-monitor.zip` and extract it to the root of a FAT32 USB stick. It holds `plugins/gearbox-monitor/`.
2. Insert the stick, open **Settings > CFW > Install and manage apps** and select **+ Gearbox Monitor**.

The app does not start with the CIC. Open **Vehicle information > Gearbox Monitor** and select **Open Gearbox Monitor**.
To remove it, choose it in the install menu, then **Options > Remove**.

## Logs

Turn on **Settings > CFW > Logging** to log to `logs/gearbox-monitor/plugin.log`. The log shows:

- `read:` lines at the start: each read with its address, request, size and how often it is asked;
- the first good answer of each read, with the request and the reply bytes, for example
  `EGS ident: 18 22F150 -> 62F1500F14B0`;
- each change of status of a read, with the bytes of a bad reply or of a refusal. For the engine rpm the refusal tells
  which step failed: `Engine rpm: off, NRC 31, reply 7F2C31` is a refused definition (2C), `7F2231` a refused read
  (22);
- the link state of the EGS, and the switch of the engine rpm to F303;
- a `gear:` line each time the DA27 or DA2E bytes change, with the turbine and output rpm, the ratio and the gear worked
  out from it: `gear: DA27 0004 DA2E 0004 turbine 2000 output 1200 ratio 1.667 gear 4`;
- `lever:` lines when the lever comes from DA27 or from nothing, or when the app stops trusting DA27;
- a `probe:` line each time the DDE gear, DDE gear int or CIC gear value changes, with the time, the gear from the
  speeds and the DA27 and DA2E bytes. A guess that changes on more than half of its first 20 reads is not logged
  further;
- a `trace:` line at most once a second when something changed, and at least every 10 s: the link, the DA27 and DA2E
  bytes (`pos`, `da2e`), the speeds, the ratio and its gear, the steady gear, the engine rpm of the DDE (`eng`) and of
  the EGS (`egs`), lock-up, kickdown, brake, ATF and the three guesses, and the scan state;
- `scan:` lines: the start, each DID found or skipped, the end of the find step with the counts of refusal codes, each
  change of a watched DID with the gear at that time, each DID no longer asked, and a summary when the scan stops;
- `cand:` lines each time the list of candidates changes, and `scan: final:` lines with the candidates when the scan
  stops.

Each kind of line has a limit per run of the app, so the log stays below about 1 MB. CFW renames a log of 1 MB to
`plugin.log.1` and starts a new one.

To collect the logs, put an empty `CFW/logs_only` on a CFW stick and insert it; they are copied to `CFWLOGS/`.

## Car test of 0.2.1

0.2.0 ran in a 2010 F10 with an N57 diesel (EGS SGBD index 0F14B0). The EGS answered all its reads through the CIC,
and DA27 gave P, R, N and D. The engine rpm stayed off, and only R, 1st and 2nd were seen in DA2E. This test answers
the open questions of 0.2.1. It takes about 15 minutes.

1. Turn on **Settings > CFW > Logging**. Start the engine and open the app. Keep the full screen open for the whole
   test: the app reads only while it is open.
2. At idle, in P and then in N, wait about 20 s each. Compare the engine rpm on page 1 with `EGS rpm` on page 3.
3. Optional: on page 3, press the controller to start the EGS scan.
4. Drive in M or S and hold each gear for about 10 s at a steady speed: 1, 2, 3 and so on up to the highest gear that
   the road allows, then back down. On page 3, compare `= gear` and `EGS gear` in the ratio line with the gear in the
   instrument cluster. While driving, compare the engine rpm on page 1 with `EGS rpm` again.
5. If the scan runs, press the controller on page 3 to stop it. Note the candidates.
6. Once, where it is safe, press the accelerator to the floor for KICKDOWN. Note whether the lock-up state changes.
7. Collect `plugin.log` and `plugin.log.1` with `CFW/logs_only`.

## Known risks

- The EGS reads come from OBDb's BMW 5 Series table, which marks them as debug values for cars up to 2010. On a 2010 F10
  they all answered; the ranges of kickdown and lock-up have not been seen to change yet.
- The coding of DA2E is known for R, 1st and 2nd only. Other values show as `DA2E` and their bytes on page 3. OBDb codes
  DA2E as selector and mode, which the values seen in two cars do not fit; the app no longer uses it for the lever.
- That DA34 is the engine rpm, and its scale of 1 rpm per bit, are guesses from idle and a short drive.
- The DDE of a 2010 F10 refused `22 5955` and the dynamic DID F304. In the same car F303 answered another CFW app; it has
  not been seen to work for this app yet. The log shows the reply bytes of a refusal.
- The DDE gear reads are listed by OBDb for later model years: 5881 from 2011 and 564F from 2017. A 2010 F10 refused
  both. D031 at address 63, the head unit itself, got no answer there.
- The kickdown light turns on from a value of 50 out of 100. The real range of DA1F is unknown.
- The unit of the D, S and M times is unknown, so the app shows only shares.
- CFW's diagnosis service remembers one owner of the dynamic DIDs per control unit. While DPF Alert or Live Monitor
  also use a dynamic DID on the DDE, the service refuses a dynamic read from the app that did not define last, and that
  app defines its block again. This costs a few extra requests per read; the values stay correct.
- While the screen is open, the app sends up to about 25 requests per second through CFW's shared service, and up to 8
  more per cycle while the scan runs. Other apps that read the car at the same time get slower answers.
- The scan asks the EGS for DIDs that the app does not know. They are read requests (service 22) only; the app never
  writes to the EGS.

## Building

Builds run in WSL (Ubuntu) or Linux. Nothing is deployed to the car: the result is `app/dist/gearbox-monitor.zip` and
its `receipt.json`.

1. Install the tools: `sudo apt install gcc gcc-sh4-linux-gnu binutils-sh4-linux-gnu python3`.
2. Download `CFW-sdk.zip` from CFW release v0.12.0, check its SHA-256 against `dependencies.lock.json` and extract it, for
   example to `C:\dev\tools\cfw-sdk-0.12.0`.
3. Run `scripts/build.sh /mnt/c/dev/tools/cfw-sdk-0.12.0`. It runs the tests, draws the previews, builds `app.so` for
   the CIC and packages it.

The previews draw `app/view.c` with the LVGL library of the SDK for a few fixed scenes (driving, sport with kickdown,
parked cold, gearbox not answering, raw page, gear sources page with a scan) at both sizes, into `tests/preview/`. The
build copies four of them into `docs/`.

`app/` is the CFW project: every `.c` file in it is built into `app.so`. `app/sdk.lock.json` pins the SDK; do not edit it.

## Licence

PolyForm Noncommercial 1.0.0, see [LICENSE.md](LICENSE.md) and [NOTICE.md](NOTICE.md). `app/egs.h` is adapted from
OBDb (the EGS reads, the DDE gear reads 5881 and 564F, and D031) and is under CC BY-SA 4.0. The DA27 lever read and
its coding are facts from measurements published by [iDriveDeck](https://github.com/inotbarnacle/iDriveDeck); no code
of it is used. The DA2E and DA34 values are facts measured on a 2010 F10. The engine rpm read and its dynamic DID F303
come from cic-live-monitor.
