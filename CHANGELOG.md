# Changelog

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
