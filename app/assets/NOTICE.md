Required Notice: Copyright (c) 2026 josemalm32 (https://github.com/josemalm32)

Gearbox Monitor is distributed under the PolyForm Noncommercial License 1.0.0 (LICENSE.md,
https://polyformproject.org/licenses/noncommercial/1.0.0), except app/egs.h (see below). When sharing copies or
modified versions, include the required notice above and the license text or its URL.

The required notice comes from the works Gearbox Monitor is based on:

- The engine speed read of the DDE (22 5955, value / 2 rpm) and its dynamic DID F303 (2C 03 F3 03,
  2C 01 F3 03 59 55 01 02) come from profiles/ef.inc of cic-live-monitor
  (https://github.com/josemalm32/cic-live-monitor, commit 5bb6843b8b000ec8e73a667f9acf302bed4cb8c6).
- app.so is built against the CFW SDK (https://github.com/josemalm32/cic-plugin-framework, release v0.12.0).

app/egs.h is adapted from OBDb BMW-5-Series, signalsets/v3/default.json
(https://github.com/OBDb/BMW-5-Series, commit 7a470ee5996fccaf7a8c2fddc8d5f30525d7b9bf), by the OBDb
contributors, licensed CC BY-SA 4.0 (https://creativecommons.org/licenses/by-sa/4.0/). Changes: only the gearbox
reads used here (EGS DA..., DDE 5881 and 564F, address 63 D031), written as C constants. app/egs.h is licensed
CC BY-SA 4.0.

Facts, not code: the lever position read EGS DA27, its coding, the DA2E values and the SGBD index read F150 in
app/egs.h are taken from measurements on an F30 LCI published by iDriveDeck (https://github.com/inotbarnacle/iDriveDeck).
No code or text of iDriveDeck is used. The DA2E and DA34 values in app/egs.h were measured on a 2010 F10 with
Gearbox Monitor 0.2.0.

CFW, cic-live-monitor, OBDb, iDriveDeck and their dependencies retain their respective licenses.
