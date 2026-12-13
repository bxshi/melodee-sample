# Input effects from Record: design

2026-12-13. Approved by Kerem the same day.

## Why

The input's effect chain was only on the mixer: **PAD FX** + **KNOB FX**,
**PAD BANK**, pad 15, **B1** until **FX**. Recording with the effects needed the
mixer's **INPUT** page too. Record is the input page and had no way to them.

## What it does

- Record's **B2** is **FX**: the input's chain on the full effect page. Its LED
  is lit while the chain has effects. **SHIFT** + **B2** is **KNOB FX**, which
  was on **B2**.
- The input's effect page: **B1** goes back to where it was opened from,
  **RECORD** or **MIXER**. **B2** is **MONITOR**, **B3** is **REC WET**,
  **SHIFT** + **B3** stays **OPTIONS**.
- Over a plug-in's full page **B1** is **BACK** to the chain. **B2** and **B3**
  do the same job there.
- Monitor's **AUTO** is heard on the input's effect page as on Record, and the
  meters beside the screen show the input.
- **REC WET** is one undo step.

The mixer's Input channel does not change. The stock profile keeps its pages.
No change to the engine or the project file.

## Approaches

1. **FX on Record's B2 (chosen).** Moves **KNOB FX** to **SHIFT** + **B2**.
2. **SHIFT** + **KNOB FX** on Record opens the input's chain. No key moves, but
   nothing on the screen shows it, and the track's chain loses its key there.
3. Effects drawn on Record. **K1**-**K3** already hold source, length and
   threshold.

## Open

- The MPC: a guitar with Monitor on Auto while the effect page is open.
