# Status of 0.1.0

Built and tested on a PC only. Nothing has been seen in a car yet.

## Package

- `app/dist/gearbox-monitor.zip`, made by `scripts/build.sh` from commit `3136ca9`.
- SHA-256: `8811f8a62e4d117c7caff0774b285713b75d010a4669fd26b81a6117176b4493`
- The build is reproducible: the same commit and SDK give the same ZIP and the same previews.
- The ZIP holds `plugin.ini`, `app.so`, `LICENSE.md`, `NOTICE.md` and `receipt.json`. The receipt says
  "host/build only; no vehicle validation".

## Installing and using

1. Extract the ZIP to the root of a FAT32 USB stick.
2. Open **Settings > CFW > Install and manage apps** and select **+ Gearbox Monitor**.
3. Open **Vehicle information > Gearbox Monitor > Open Gearbox Monitor**.

| Key | Action |
|---|---|
| Turn the controller right | raw page |
| Turn the controller left | page 1 |
| Press the controller on page 1 | reset the session maxima (ATF temperature and slip) |
| BACK | close the screen |

## Checked on the PC

`scripts/build.sh` runs all of these:

- Host tests: 138 checks of the decoding, gear, session and screen texts, and 71 checks of the reading job against a
  simulated car (timings, fallbacks, backoff, keep time).
- Screen previews at 800x480 and 1280x480 for driving, sport with kickdown, parked cold, gearbox not answering and the
  raw page.
- An SH4 build with all warnings as errors.
- `cfw.py check`, `build` and `package`.

Fixed during review:

- The read names overflowed on the 800-wide raw page.
- Without a temperature, the ATF needle rested at 0, which read as 0 °C. It is now hidden.
- A race between the screen clock and new replies. For one frame, values could show `--` and the gear could drop to
  `d`, and closing the screen could skip the 15 s keep time. New tests fail on the old code.

## First drive checklist

1. Turn on **Settings > CFW > Logging**, open the app and turn to the raw page with the engine running. Note the status
   of each read.
2. Drive in D and compare the gear with the instrument cluster. Shift through S and M too. Keep the `sel:` lines of
   `logs/gearbox-monitor/plugin.log`: they show how this EGS encodes the selector.
3. From a cold start, the ATF temperature should be close to the outside temperature, and about 70 to 90 °C when warm.
4. Press the accelerator to the floor for KICKDOWN, and press the brake for BRAKE.
5. Watch how smooth the screen is.

## Open questions for the car

- Does the EGS at address 18 answer through the CIC?
- How does DA2E encode the selector?
- What is the range of the kickdown value in DA1F? The light turns on from 50 out of 100, which is a guess.
- What is the unit of the D, S and M times in DA37? The app shows only shares.
- Does the DDE answer `22 5955` directly, or does the app need the dynamic DID F304?

When DPF Alert runs at the same time, the two apps define their DDE blocks in turn. This costs a few extra requests per
read; the values stay correct.
