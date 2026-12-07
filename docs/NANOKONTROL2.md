# nanoKONTROL2 and Midilize

This document preserves the SpaceTime nanoKONTROL2 layout and Midilize
workflow. It is a controller integration note, not a claim that the current
companion scripts are compatible with the current SpaceTime MIDI protocol.

## Compatibility status

The saved controller layout and button assignments remain useful. The
Midilize scripts in `~/Development/Nanokontrol2/midilize/` were written for an
earlier feedback protocol and need an update before they can be used reliably
with the current SpaceTime build.

In particular, the old scripts send HEAD ALL commands on fixed MIDI channel 9
and expect feedback snapshots on a fixed channel with the earlier message
layout. Current SpaceTime sends HEAD ALL commands on the configurable PROGRAM
channel using CC 32-44. Its development feedback protocol uses configurable
HEAD, Stage, and PROGRAM routes, requests on PROGRAM CC 50-53, and snapshot
framing on PROGRAM CC 118-119. See the [MIDI implementation chart](../MIDI_IMPLEMENTATION_CHART.md)
for the authoritative mappings. Until the Midilize scripts are ported to that
protocol, treat the instructions below as the preserved controller design and
hardware configuration, not a ready-to-run recipe.

## Controller configuration

Configure the nanoKONTROL2 in CC mode, then write the scene data to the
controller in Korg Kontrol Editor.

| Setting | Value |
|---|---|
| Global and transport channel | 14 |
| Strip channel | 15 |
| LED mode | External |
| S, M, R, and transport buttons | Momentary |
| Button off/on values | 0 / 127 |

| Controls | Channel | CCs |
|---|---:|---:|
| Faders 1-8 | 15 | 0-7 |
| Knobs 1-8 | 15 | 64-71 |
| S1-S8 | 15 | 32-39 |
| M1-M8 | 15 | 48-55 |
| R1-R8 | 15 | 56-63 |
| Play, Stop, Rewind, Fast Forward, Record | 14 | 41-45 |
| Cycle, Track Left/Right, Marker Left/Right | 14 | 46-50 |
| Set Marker | 14 | 60 |

Track Left/Right and Marker Left/Right need distinct CC numbers; the factory
scene duplicates them.

## Intended Midilize routing

The main controller path is ordered so each processor can consume its own
messages before the Stage processor converts remaining fader and knob messages
to SpaceTime slider CCs:

```text
nanoKONTROL2 MIDI In
  -> SpaceTime Program
  -> SpaceTime Heads
  -> SpaceTime Stages
  -> VirtualBus MIDI Out
```

LED output uses a separate path terminating at the controller. Never route
controller LED messages through VirtualBus or an `All` destination; that can
create a feedback loop.

```text
nanoKONTROL2 MIDI In -> SpaceTime LEDs -> nanoKONTROL2 CTRL
```

SpaceTime's authoritative feedback uses the MIDI module's separately selected
**Controller feedback output** and should also terminate at `nanoKONTROL2 CTRL`:

```text
VirtualBus feedback MIDI In
  -> SpaceTime feedback consumer
  -> nanoKONTROL2 CTRL
```

The feedback consumer must not send messages back to VirtualBus or `All`.
Keep performance MIDI output and controller feedback output on their separate
routes.

## Intended control layers

`S1-S8`, `M1`, and `R1` form a ten-way controller selection:

| Button | Intended layer |
|---|---|
| S1-S8 | Select HEAD 1-8 and control that Head |
| M1 | PROGRAM controls |
| R1 | HEAD ALL common controls |

The selected Head is retained while PROGRAM or HEAD ALL is selected. Pressing
an S button returns to Head control. The nanoKONTROL2 is only choosing which
commands Midilize sends; it does not change SpaceTime's exclusive Display
selection.

Cycle moves to the next Stage slider bank and Set Marker moves to the previous
bank, wrapping across eight banks. Faders and knobs control the selected bank
in every layer. The intended mapping is:

| Bank | Faders | Knobs |
|---:|---|---|
| 1-8 | Stage voltage CCs `0-63` | Stage time CCs `64-127` |

The full eight-bank map is defined by the Stage ranges in the MIDI chart.

In the Head layer, Play/Stop/Forward/Rewind map to Start/Stop/Advance/Reset;
Record selects that Head for Display; Track Left cycles clock source; Track
Right cycles clock division; Marker Left cycles loop mode; Marker Right sends
a Virtual clock edge. In HEAD ALL, the intended commands broadcast to all
Heads, while Display remains disabled because it belongs to one Head.

In PROGRAM mode, Rewind/Fast Forward select the previous/next stage; Play/Stop
remove/set the selected stage's Stop flag; Record arms the next edit for all
stages; Track Left/Right change slope; Marker Left/Right change the time range.
M2-M8 and R2-R8 provide paired positive/negative gestures for Quantize, voltage
range, voltage source, Sustain, Enable, First, and Last. Clear is intentionally
not assigned to an unguarded controller button.

## Feedback design

With External LED mode, Midilize drives the button LEDs. The intended radio
indication lights only the selected S, M, or R button. Per-Head Run/Stop/Hold,
Display, current stage, and selector states should come from SpaceTime feedback,
not only from commands sent by the controller. In HEAD ALL, derive the Run and
Stop LEDs from the present Heads; do not model HEAD ALL as a ninth Head.

## Companion files

The controller scene and Midilize scripts are maintained separately from this
plugin in `~/Development/Nanokontrol2/`. The preserved reference manual is
`midilize/MANUAL.md`; the scripts are `spacetime-program.js`,
`spacetime-heads.js`, `spacetime-stages.js`, `spacetime-leds.js`, and
`spacetime-feedback.js`. Keep that project as the script source of truth and
update it against the current MIDI chart before relying on its routing or
feedback behavior.
