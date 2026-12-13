# Companion screens

A companion screen draws a plug-in's page on the MPC Sample's screen in
Melodee without changing the plug-in. It is installed apart from the
plug-in, by anyone, for a plug-in as it is released.

The format and its reference are in the Sample Plugin SDK (MIT), the
submodule `sdk/sample-plugin-sdk`; Melodee runs companions with the SDK's
host library.

- Reference: [Companion screens](https://github.com/keremimo/sample-plugin-sdk/blob/main/docs/companions.md)
- The header: [include/sample_companion.h](https://github.com/keremimo/sample-plugin-sdk/blob/main/include/sample_companion.h)

## In Melodee

- Packages go in `Melodee/Plugin Screens/<folder>/` on the card. Problems
  are written to `Melodee/Plugin Screens/problems.txt`, one line each.
- Melodee takes companions for VST2 plug-ins, 64-bit and 32-bit ARM (the
  32-bit ones through its bridge; the screen is always 64-bit).
- Melodee shows, in this order: the plug-in's own screen; the one companion
  that fits; a page file's pages or its own pages. Settings > SCREEN >
  **Plug-in screens** off: none is used. Stage's **EDIT** stays Melodee's
  pages.
- What a screen asks for, Melodee does as a pot turn on the plug-in's card
  (a frozen track asks first); a program it picks is picked as PRESETS
  picks one.
- Screens built against Melodee's first header (`melodee_companion_entry`,
  [sdk/melodee-screen](../sdk/melodee-screen/)) load too.

## Tools

Run on Linux aarch64 (Melodee's build image) with Melodee's binary:

| Command | Does |
|---------|------|
| `melodee --melodee-plugin-params PLUGIN.so` | lists the plug-in's parameters: index, name, value, text, default |
| `melodee --melodee-companion-check PLUGIN.so FOLDER` | checks a screen's folder against the plug-in, as Melodee does |
| `melodee --melodee-companion-screen PLUGIN.so FOLDER OUT [STEP...]` | draws the screen as Stage's PANEL shows it, to OUT/0.png and one after each step |

Steps: `wheel:N`, `push`, `minus`, `plus`, `shift`, `k1:V` to `k3:V` (a pot
to 0..127), `param:INDEX:V` and `program:N` (changes from outside the
screen), `play`, `stop`, `wait:MS`.

[tests/test_companions.py](../tests/test_companions.py) runs all of them
against a plug-in and its screen.

## Not yet

- Picking a screen by hand when several fit, and keeping that pick.
- The web page's Screens section: install, update, turn off, remove.
- CLAP, VST3 and LV2 plug-ins.
