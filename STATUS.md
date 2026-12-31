# Status of 0.3.0

0.2.0 and 0.2.1 ran in a 2010 F10 with an N57 diesel. 0.3.0 uses what the 0.2.1 test found: the gear on page 1 comes
from DA2E, the reads that did not work are gone, and page 1 shows the time in each gear and the shifts of the journey.
0.3.0 itself has been built and tested on a PC only.

## Package

- `app/dist/gearbox-monitor.zip`, made by `scripts/build.sh` from the 0.3.0 sources.
- SHA-256: `9de7870dde09d61bb9611323640362a08154dc858dce11e54d9f7e2e67fc388f`
- The build is reproducible: the same sources and SDK give the same ZIP and the same previews.
- The ZIP holds `plugin.ini`, `app.so`, `LICENSE.md`, `NOTICE.md` and `receipt.json`. The receipt says
  "host/build only; no vehicle validation".

## Installing and using

1. Extract the ZIP to the root of a FAT32 USB stick. It replaces 0.2.1.
2. Open **Settings > CFW > Install and manage apps** and select **+ Gearbox Monitor**.
3. Open **Vehicle information > Gearbox Monitor > Open Gearbox Monitor**.

| Key | Action |
|---|---|
| Turn the controller right | next page |
| Turn the controller left | previous page |
| Press the controller on page 1 | start a new journey: reset the time in gear, the shifts and the session maxima |
| Press the controller on page 3 | start or stop the EGS scan |
| BACK | close the screen |

## Checked on the PC

`scripts/build.sh` runs all of these:

- Host tests:
  - 589 checks of the EGS scan and the gear matcher;
  - 204 checks of the decoding, the lever, the DA2E gear, the time in gear and the shifts, the session and the screen
    texts;
  - 122 checks of the reading job against a simulated car: timings, fallbacks, the dynamic DID F303, backoff, keep
    time, the scan from start to stop, and the log lines.
- Screen previews at 800x480 and 1280x480 for driving, sport with an hour in 8th, parked cold, gearbox not answering,
  the raw page and the gear sources page with a scan.
- An SH4 build with all warnings as errors.
- `cfw.py check`, `build` and `package`.

## Results of the 0.2.1 car test

From the driver, in the same 2010 F10:

- DA2E gave the gear from 1st to 8th. It was more reliable than the gear from the speed ratio, which worked only in
  part.
- Kickdown, the D, S and M times and the DDE gear, DDE gear int and CIC gear reads did not work.
- The converter lock-up showed states other than open, and sometimes a value without a name, such as 0C.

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

This test takes about 20 minutes. Keep the full screen of the app open for the whole test: the app reads only while it
is open, and pauses 15 s after it closes.

1. Turn on **Settings > CFW > Logging**. Start the engine and open the app.
2. At idle, in P and then in N, wait about 20 s each. Note whether page 1 shows the engine rpm, and compare it with
   `EGS rpm` on page 3.
3. On page 1, press the controller to start a new journey.
4. Drive in D, then in S, then in M. Compare the digit on page 1 with the gear in the instrument cluster. In S and M,
   note whether the digit still shows the gear, or `-` with `SEL xx` under it.
5. Watch the converter lock-up at a steady speed, when you accelerate and when you coast. Note or photograph each
   state that it shows, and any `STATE xx`.
6. At the end, compare the time in gear and `SHIFTS` with the drive. Press the controller on page 1 to log the journey.
7. Soon after the drive, put an empty `CFW/logs_only` on a CFW stick and insert it. Bring back the `plugin.log` and
   `plugin.log.1` of `gearbox-monitor` from `CFWLOGS/`. CFW starts a new log at 1 MB and keeps one older file, so
   earlier lines are lost after the second rotation.

## Open questions for the car

- Does the DDE answer the dynamic DID F303 for this app? If not, does the `Engine rpm:` line show a refused definition
  (`reply 7F2C31`) or a refused read (`reply 7F2231`)?
- Does DA27 read D (4) in S and M? If not, the digit shows `-` with `SEL xx` there and the time in gear stops; the
  `gear:` lines show the value.
- Which lock-up values does the EGS give, and when? The `lu` field of the `trace:` lines shows them. The names of 1 to
  4 and 8 come from OBDb and are not checked; 0C has no name.
- Do the time in gear and the shifts match the drive, given that they count only while the app reads?
- Is DA34 the engine rpm, 1 rpm per bit? Compare `eng` and `egs` in the `trace:` lines, at idle and while driving.

When DPF Alert or Live Monitor run at the same time, the apps define their DDE blocks in turn. This costs a few extra
requests per read; the values stay correct.