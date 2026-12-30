# Changelog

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
