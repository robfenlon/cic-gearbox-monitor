# Changelog

## 0.3.0

From the car test of 0.2.1 in the same 2010 F10: DA2E followed the gear from 1st to 8th, more reliably than the gear
from the speed ratio. Kickdown, the D, S and M times and the gear reads of the DDE and the CIC did not work.

- In D, the gear digit on page 1 now comes from DA2E, the gear that the EGS has engaged. The gear from the speed ratio,
  its 1 s hold and the doubt rule for DA27 (`SEL ?`) are gone. Without a fresh DA2E gear the digit shows `d`.
- New strip at the bottom of page 1: the time of the journey in each gear from 1 to 8, as `m:ss` (`XhMM` from an
  hour), and the count of gear changes (`SHIFTS`). The time counts in D while the app reads. Pressing the controller
  on page 1 logs the journey in a `journey:` line and starts a new one, with the session maxima.
- Removed: the KICKDOWN light (DA1F), the time in D, S and M (DA37), and the DDE gear (DDE `22 5881`), DDE gear int
  (DDE `22 564F`) and CIC gear (`22 D031` at address 63) reads, with their `probe:` and `lever:` log lines. The BRAKE
  light now fills the width of the gear panel.
- Page 3 shows the ratio without a gear. `Steady cycles by gear` and the matcher now use the DA2E gear in D, held for
  1 s. The EGS scan skips the 8 DIDs that the app reads anyway.
- Log: `gear:` lines no longer end with the gear from the ratio. `trace:` lines no longer show kickdown or the three
  guesses.

## 0.2.1

From the first car test of 0.2.0, in a 2010 F10 with an N57 diesel (EGS SGBD index 0F14B0).

- Fixed: the engine rpm stayed off. The DDE refused the direct read `22 5955` and the dynamic DID F304. The app now uses
  the dynamic DID F303, as Live Monitor does for the N57 DDE.
- DA2E is the gear that the EGS has engaged, not the selector and mode: 01 in P, N, D and 1st, 02 in 2nd, 0A in R. Page
  3 shows it as `EGS gear` in its table and in the ratio line, next to the gear from the ratio. DA2E no longer gives the
  lever position, and page 1 no longer shows `SPORT` or `MODE xx`.
- The lever comes from DA27 only (1 P, 2 R, 3 N, 4 D, confirmed on the F10). A doubted DA27 shows `SEL ?`. The
  Position row moves to page 2.
- New read EGS `22 DA34`, shown on page 3 as `EGS rpm` and in the `trace:` lines as `egs`: probably the engine rpm,
  about 680 at idle. Logged to compare it with the engine rpm of the DDE.
- Log: a refusal now logs its reply bytes, for example `Engine rpm: off, NRC 31, reply 7F2C31`. The `sel:` lines are now
  `gear:` lines with the DA27 and DA2E bytes; the `trace:` and `probe:` lines show `pos` and `da2e`.
- The EGS scan skips 10 DIDs that the app reads anyway, DA34 included. The matcher leaves out DA34.

## 0.2.0

- Lever position from the EGS read DA27 (1 P, 2 R, 3 N, 4 D, as measured on an F30), with DA2E as the fallback. The app
  stops trusting a read for the lever when, with the output shaft at 300 rpm or more, it says P, or says R while the
  speeds match a forward gear, on 3 speed replies in a row.
- The gear digit is shown in the accent colour when it comes from the ratio. Without any lever position it shows `-`
  until a ratio matches.
- New page 3, gear sources: the lever read in use, the experimental gear reads with their raw bytes and the gear from
  the speeds, the EGS scan state and up to 3 candidate bytes that follow the gear.
- Experimental gear reads, shown and logged only: DDE `22 5881` and `22 564F`, and `22 D031` at address 63. The EGS
  identification `22 F150` is read once and logged.
- EGS scan, started and stopped on page 3: finds the answering DIDs from DA00 to DAFF, then watches them. A matcher
  compares the bytes of all reads with the gear from the speeds on steady cycles and ranks candidates.
- Logging for the car test: the list of reads at the start, `lever:`, `probe:` (muted after 20 reads when the value is
  noise), `trace:` about once a second, `scan:` and `cand:` lines, and the final candidates when the scan stops. Each
  kind of line has a limit per run.
- The README and the code comments say first-generation 8HP: the 8HP45, 8HP55, 8HP70 and 8HP90 share the ratios.
  Nothing changes for an 8HP70.
- Fixed: the page title was clipped, and the "DDE gear int" row overflowed on the 800-wide pages. Logged bytes no
  longer drop the last byte when a value fills its field (8 bytes for a probe, 24 for a reply).

## 0.1.0

- First version. A full-screen app (`type=app`, own LVGL screen) under Vehicle information for the ZF 8HP gearbox.
- Page 1: gear worked out from the turbine and output speeds (8HP70 ratios), P R N D and S mode, kickdown and brake,
  ATF temperature gauge with session maximum, engine oil temperature, engine, turbine and output rpm, converter slip with
  session maximum, converter lock-up state, shares of time in D, S and M.
- Page 2: each read with its request, status, counts, age and last data bytes.
- Reads the EGS (18) with one DID per request, and the engine rpm from the DDE (12) with `22 5955`, else the dynamic DID
  F304. Reads only while the screen is open and for 15 s after; backoff while the EGS is silent.
- Logs the first reply of each read, each status change and the selector bytes with the ratio, to check the EGS
  encoding in the car.
- Layouts for 800x480 and 1280x480 screens; host previews in `docs/`.
- Needs CFW 0.12 (`min_framework=7`).
