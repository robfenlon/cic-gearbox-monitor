# Status of 0.2.1

0.2.0 ran in a 2010 F10 with an N57 diesel. 0.2.1 fixes what that test found and adds reads whose results only the car
can give; the car test below collects them in the log. 0.2.1 itself has been built and tested on a PC only.

## Package

- `app/dist/gearbox-monitor.zip`, made by `scripts/build.sh` from the 0.2.1 sources.
- SHA-256: `733719ac1a0a0e4d396c0c6a22be6f04b2762fdbf36a382cabdc475fc3944dd7`
- The build is reproducible: the same sources and SDK give the same ZIP and the same previews.
- The ZIP holds `plugin.ini`, `app.so`, `LICENSE.md`, `NOTICE.md` and `receipt.json`. The receipt says
  "host/build only; no vehicle validation".

## Installing and using

1. Extract the ZIP to the root of a FAT32 USB stick. It replaces 0.2.0.
2. Open **Settings > CFW > Install and manage apps** and select **+ Gearbox Monitor**.
3. Open **Vehicle information > Gearbox Monitor > Open Gearbox Monitor**.

| Key | Action |
|---|---|
| Turn the controller right | next page |
| Turn the controller left | previous page |
| Press the controller on page 1 | reset the session maxima (ATF temperature and slip) |
| Press the controller on page 3 | start or stop the EGS scan |
| BACK | close the screen |

## Checked on the PC

`scripts/build.sh` runs all of these:

- Host tests:
  - 589 checks of the EGS scan and the gear matcher;
  - 200 checks of the decoding, the lever and its doubt rule, the gear, the EGS gear, the session and the screen texts;
  - 139 checks of the reading job against a simulated car: timings, fallbacks, the dynamic DID F303, backoff, keep
    time, the experimental reads, the scan from start to stop, and the log lines.
- Screen previews at 800x480 and 1280x480 for driving, sport with kickdown, parked cold, gearbox not answering, the raw
  page and the gear sources page with a scan.
- An SH4 build with all warnings as errors.
- `cfw.py check`, `build` and `package`.

## Results of the 0.2.0 car test

From `CFWLOGS/gearbox-monitor/PLUGIN.LOG`, a 2010 F10 with an N57 diesel:

- The EGS at address 18 answers through the CIC. Its SGBD index is 0F14B0. All EGS reads answered.
- DA27 gave 1 P, 2 R, 3 N and 4 D, as on the F30.
- DA2E byte 0 stayed 00. Byte 1 was 01 in P, N and D at a standstill and in 1st, 02 in 2nd and 0A in R: the gear the
  EGS has engaged. Higher gears were not reached.
- The engine rpm stayed off: the DDE refused `22 5955`, and refused the dynamic DID F304 with NRC 31. In the same car,
  another CFW app reads 5955 through F303.
- DDE 5881 and 564F were refused with NRC 31. D031 at address 63 got no answer.
- The EGS scan found 14 DIDs. No byte followed the gear, because a candidate needs 3 gears and only 1st and 2nd were
  held. DA34 reads about 681 at idle and stays above the turbine rpm while driving: probably the engine rpm.
- Kickdown and lock-up stayed 0.

## Car test

This test takes about 15 minutes. Keep the full screen of the app open for the whole test: the app reads only while it
is open, and pauses 15 s after it closes.

1. Turn on **Settings > CFW > Logging**. Start the engine and open the app.
2. At idle, in P and then in N, wait about 20 s each. Compare the engine rpm on page 1 with `EGS rpm` on page 3.
3. Optional: on page 3, press the controller to start the EGS scan.
4. Drive in M or S and hold each gear for about 10 s at a steady speed: 1, 2, 3 and so on up to the highest gear that
   the road allows, then back down. On page 3, compare `= gear` and `EGS gear` in the ratio line with the gear in the
   instrument cluster. While driving, compare the engine rpm on page 1 with `EGS rpm` again.
5. If the scan runs, press the controller on page 3 to stop it. Note or photograph the candidates.
6. Once, where it is safe, press the accelerator to the floor for KICKDOWN. Note whether the lock-up state changes.
7. Soon after the drive, put an empty `CFW/logs_only` on a CFW stick and insert it. Bring back the `plugin.log` and
   `plugin.log.1` of `gearbox-monitor` from `CFWLOGS/`. CFW starts a new log at 1 MB and keeps one older file, so
   earlier lines are lost after the second rotation.

## Open questions for the car

- Does the DDE answer the dynamic DID F303 for this app? If not, does the `Engine rpm:` line show a refused definition
  (`reply 7F2C31`) or a refused read (`reply 7F2231`)?
- Is DA34 the engine rpm, 1 rpm per bit? Compare `eng` and `egs` in the `trace:` lines, at idle and while driving.
- Does DA2E byte 1 give 03 to 08 in 3rd to 8th (`gear:` lines and `EGS gear` on page 3)? If so, a later version can
  show the gear of the EGS on page 1.
- Does the EGS have another DID with a byte that follows the gear (`scan:` and `cand:` lines, with 3 or more gears
  held)?
- What is the range of the kickdown value in DA1F? The light turns on from 50 out of 100, which is a guess.
- What is the unit of the D, S and M times in DA37? The app shows only shares.

When DPF Alert or Live Monitor run at the same time, the apps define their DDE blocks in turn. This costs a few extra
requests per read; the values stay correct.