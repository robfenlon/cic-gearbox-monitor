# Status of 0.2.0

Built and tested on a PC only. Nothing has been seen in a car yet. 0.2.0 adds experiments whose results only a car can
give; the car test below collects them in the log.

## Package

- `app/dist/gearbox-monitor.zip`, made by `scripts/build.sh` from commit `f429be4`.
- SHA-256: `5da15e39caba90bd5c34c3072c372a4dfa9e3bf5a8efc31e69c9e0441f31d167`
- The build is reproducible: the same commit and SDK give the same ZIP and the same previews.
- The ZIP holds `plugin.ini`, `app.so`, `LICENSE.md`, `NOTICE.md` and `receipt.json`. The receipt says
  "host/build only; no vehicle validation".

## Installing and using

1. Extract the ZIP to the root of a FAT32 USB stick. It replaces 0.1.0.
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
  - 194 checks of the decoding, the lever and its doubt rule, the gear, the session and the screen texts;
  - 133 checks of the reading job against a simulated car: timings, fallbacks, backoff, keep time, the experimental
    reads, the scan from start to stop, and the log lines.
- Screen previews at 800x480 and 1280x480 for driving, sport with kickdown, parked cold, gearbox not answering, the raw
  page and the gear sources page with a scan.
- An SH4 build with all warnings as errors.
- `cfw.py check`, `build` and `package`.

Fixed during review:

- The page title was clipped, and the "DDE gear int" row overflowed on the 800-wide pages.
- Logged bytes dropped the last byte when a value filled its field, so a probe that changed only in its 8th byte
  logged two lines that looked the same.
- The README described the R rule of the lever doubt without its 300 rpm condition.

## Car test

This test takes about 15 minutes. Keep the full screen of the app open for the whole test: the app reads only while it
is open, and pauses 15 s after it closes.

1. Turn on **Settings > CFW > Logging**. Start the engine and open the app.
2. At a standstill with your foot on the brake, select P, R, N and D in turn, about 10 s each.
3. Turn to page 3 and press the controller to start the EGS scan. Stay at a standstill until page 3 shows
   `EGS scan: watching`. This can take from about 15 s to a minute or two.
4. Drive in M or S and hold each gear for about 10 s at a steady speed: 1, 2, 3 and 4 up, then 4, 3, 2 and 1 down.
   Hold higher gears too if the road allows. Compare the gear on page 1 with the instrument cluster.
5. Turn to page 3 and press the controller to stop the scan. Note or photograph the candidates.
6. Press the accelerator to the floor for KICKDOWN, and the brake for BRAKE. Note the ATF temperature when cold and
   when warm.
7. Soon after the drive, put an empty `CFW/logs_only` on a CFW stick and insert it. Bring back the `plugin.log` and
   `plugin.log.1` of `gearbox-monitor` from `CFWLOGS/`. CFW starts a new log at 1 MB and keeps one older file, so
   earlier lines are lost after the second rotation.

## Open questions for the car

- Does the EGS at address 18 answer through the CIC, and what is its SGBD index (`EGS ident:` line)?
- Does DA27 give the lever on a 2010 F10, and how does DA2E encode the selector here (`sel:` and `lever:` lines)?
- Do the DDE reads 5881 and 564F answer, and does either follow the gear (`probe:` lines)?
- Does CFW allow a request to address 63, and does D031 answer?
- Does the EGS have a DID with a byte that follows the gear, like the gear shown by the cluster in S and M (`scan:` and
  `cand:` lines)?
- What is the range of the kickdown value in DA1F? The light turns on from 50 out of 100, which is a guess.
- What is the unit of the D, S and M times in DA37? The app shows only shares.
- Does the DDE answer `22 5955` directly, or does the app need the dynamic DID F304?

When DPF Alert or Live Monitor run at the same time, the apps define their DDE blocks in turn. This costs a few extra
requests per read; the values stay correct.