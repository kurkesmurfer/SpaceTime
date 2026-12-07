# SpaceTime MIDI implementation chart

**Implementation snapshot:** 2026-11-12
**Protocol:** Development revision 2 (release version byte remains undecided)
**Purpose:** authoritative controller mapping, feedback protocol, and manual MIDI test reference.
**Numbering:** MIDI channels are shown as users see them (1-16). CC and Program
Change data bytes are shown as raw MIDI values (0-127).

## 1. Module placement and device setup

| Item | Current implementation |
|---|---|
| Chain layout | `HEAD ALL - HEAD ... HEAD - MIDI - PROGRAM - STAGE4 ... STAGE4` |
| MIDI module | Singleton, transparent to head numbering |
| Input device | Selected in MIDI module context menu; input channel is forced to All |
| Output device | Selected independently in MIDI module context menu |
| PROGRAM controls channel | Configurable 1-16; default channel 16 |
| Stage sliders channel | Configurable 1-16; default channel 15 |
| HEAD input channels | Configurable contiguous range; default HEAD 1-8 use channels 1-8 |
| HEAD ALL input route | PROGRAM channel CC 32-44; default channel 16 |
| Head numbering | HEAD 1 is immediately left of MIDI; numbers increase leftward |
| Input map | Fixed CC map; no base-CC offset and no MIDI learn |
| Persistence | Input, performance-output, and feedback-output devices, PROGRAM/Stage/HEAD-start channels, live-stage option, and output lanes are saved in the Rack patch |

The PROGRAM-controls channel may share a channel with one of its HEADs; their
CC ranges are distinct. The Stage channel must differ from the PROGRAM channel
and every active HEAD channel. The MIDI module menu enforces these conflicts and
provides a contiguous HEAD channel start (default 1). The default routes are
HEAD 1-8, Stage 15, and PROGRAM 16, leaving channels 9-14 free. Its readout
shows the PROGRAM, HEAD-start, and Stage channels.

The HEAD-start menu is limited so the active contiguous range never wraps past
channel 16. For example, an instance with two Heads can start at channel 13,
share PROGRAM on channel 13, and use Stage channel 12. Channel assignments
across separate MIDI modules are not coordinated automatically: give each
instance a distinct HEAD range, PROGRAM route, and Stage route.

## 2. Message value conventions

| Convention | Raw value behavior | DROID implication |
|---|---|---|
| Momentary command | `64-127` fires; `0-63` ignored | A normal `127` press / `0` release pair is safe |
| PROGRAM gesture | `64-127` means up/add/set; `0-63` means down/remove/unset | Do not emit an automatic low release after a high press unless the opposite action is intended |
| Radio selection | `64-127` selects; `0-63` ignored | A normal press/release pair is safe |
| Binary state | `0-63` selects state 0; `64-127` selects state 1 | Send the intended persistent state |
| Continuous 7-bit | Full `0-127` range is scaled | Use an absolute value, not a relative encoder pulse |
| Discrete selector | Raw `0-127` is divided into equal bins | Configure the E4 encoder with the values listed below |

## 3. Incoming PROGRAM and stage MIDI

Stage-slider messages use the configurable Stage channel, default MIDI channel
15. PROGRAM commands, gestures, global controls, requests, HEAD ALL, and Program
Change use the configurable PROGRAM channel, default MIDI channel 16.

### 3.1 Stage sliders

| CC | Target | Raw-to-parameter mapping | Notes |
|---:|---|---|---|
| 0-63 | Stage voltage sliders 1-64 | `value / 127 * 10 V` | CC number equals zero-based stage index |
| 64-127 | Stage time sliders 1-64 | `value / 127` | CC 64 is stage 1, CC 127 is stage 64 |

By default, MIDI changes the effective stage value and moves the visible Rack
slider handle. `MIDI context menu -> Move stage sliders with CC` can be disabled
to use takeover instead: the handle stays at its physical position and manual
control resumes when it crosses the MIDI value. Preset recall always uses
takeover and never moves the handles.

### 3.2 PROGRAM commands

PROGRAM CC 93 sets the normalized Pulse/retrigger range continuously. The
Head converts that setting to a pulse duration relative to the stage it is
playing (up to 25% of that stage's interval); feedback CC 113 reports the
normalized setting, not a single absolute duration shared by all Heads.

These messages use the PROGRAM-controls channel.

| CC | Control | Accepted values | Effect |
|---:|---|---|---|
| 64 | Select previous stage | `64-127` | One stage backward, circular |
| 65 | Select next stage | `64-127` | One stage forward, circular |
| 66 | Clear | `64-127` | Clears all stages to defaults |
| 67 | Bulk arm | `64-127` | The next PROGRAM edit applies to all stages |
| 92 | Hold Select | `64-127` held, `0-63` released | Modifier CCs 68-88 apply to all stages while held; release returns them to the selected stage |

For CCs 64-67, values below 64 are ignored, so `127` press / `0` release is
safe. Hold Select (CC 92) is momentary and uses both value ranges as its state.

### 3.3 Selected-stage gestures and modifiers

Modifier CCs 68-88 normally target the selected stage. While Hold Select (CC
92) is held at 64-127, those modifier presses target every active stage;
releasing CC 92 to 0-63 restores selected-stage behavior. This hold affects
modifier presses only: stage-slider CCs, stage selection, Clear, preset/key/
scale controls and other PROGRAM actions keep their normal behavior.

These are relative hardware-lever gestures. High and low are both active.

| CC | Target | `64-127` | `0-63` |
|---:|---|---|---|
| 68 | Quantize | Quantized | Continuous/unquantized |
| 69 | Slope | Increase slew: Stepped -> Slew 1 -> Slew 2 | Decrease slew: Slew 2 -> Slew 1 -> Stepped |
| 70 | Voltage range | Full range | Half range |
| 71 | Voltage source | External A-D | Internal slider |
| 77 | Stop stage flag | Add | Remove |
| 78 | Sustain stage flag | Add | Remove |
| 79 | Enable stage flag | Add | Remove |
| 80 | Cycle First flag | Set | Remove |
| 81 | Cycle Last flag | Set | Remove |
| 86 | Time source | External A-D | Internal slider/range |
| 87 | Pulse 1 stage flag | Add | Remove |
| 88 | Pulse 2 stage flag | Add | Remove |

Do not drive these as a momentary `127` followed by `0`: that performs the
positive action and then immediately performs the negative action.

### 3.4 Selected-stage radio controls

| CC | Selection | Accepted values |
|---:|---|---|
| 72 | Limited range octave -2 | `64-127` |
| 73 | Limited range octave -1 | `64-127` |
| 74 | Limited range octave 0 | `64-127` |
| 75 | Limited range octave +1 | `64-127` |
| 76 | Limited range octave +2 | `64-127` |
| 82 | Time range 0.002-0.03 s | `64-127` |
| 83 | Time range 0.02-0.3 s | `64-127` |
| 84 | Time range 0.2-3 s | `64-127` |
| 85 | Time range 2-30 s | `64-127` |

Values below 64 are ignored. Selecting a Limited octave also selects Limited
range through the normal PROGRAM edit logic.

### 3.5 Presets

| Message | Data value | Effect |
|---|---:|---|
| Program Change | 1-12 | Load preset slots 1-12 |
| Program Change | 0 | Current implementation aliases preset slot 1; do not rely on this compatibility quirk |
| Program Change | 13-127 | Ignored |

### 3.6 PROGRAM global state controls

| CC | Control | Encoding | Recommended DROID values |
|---:|---|---|---|
| 89 | Key | 12 equal bins over 0-127: C through B | `0,12,23,35,46,58,69,81,92,104,115,127` |
| 90 | Scale | 3 equal bins: Major, Minor, Chromatic | `0,64,127` |
| 91 | Pulse Retrig | `<64` Off, `>=64` On | `0,127` |
| 93 | Pulse/retrigger range | Continuous 0-127, normalized panel setting | Absolute `0-127` |

Key and Scale directly update the current PROGRAM musical state; they do not
simulate the modal panel button sequence. Pulse Retrig directly moves the
visible PROGRAM switch. These are state-setting controls and suit stateful
DROID buttons or discrete encoders.

For one second after CC 89, PROGRAM brightens KEY and the selected C-B LED.
For one second after CC 90, it brightens SCALE and LED 10/11/12 for
Major/Minor/Chromatic. This feedback does not enter a modal panel mode and
temporarily overrides the dim saved-preset indication only for the selected LED.

CC 89 key bins are `0-10`, `11-21`, `22-31`, `32-42`, `43-52`, `53-63`,
`64-74`, `75-84`, `85-95`, `96-105`, `106-116`, and `117-127`. CC 90 uses
the same 3-state bins documented for HEAD selectors: `0-42`, `43-84`, and
`85-127`.

### 3.7 PROGRAM controls without MIDI assignments

| Control | Status |
|---|---|
| Preset Save mode | Panel only |
| Context-menu globals | No incoming MIDI assignments |

## 4. Incoming HEAD CC map

The CC 0-13 map and per-Head CC 18 TIME MULT are available on the configured
contiguous HEAD channels. CC 18 is intentionally excluded from HEAD ALL because
tempo trim is a per-Head setting. The channel selects the HEAD; default start
channel is 1. PROGRAM-channel CC 32-44
broadcast HEAD CC 0-12 to all Heads. CC 45 (HEAD Display) is ignored.

| MIDI channel | Target |
|---:|---|
| `headStart + 1` | HEAD 1, immediately left of MIDI |
| `headStart + 2` | HEAD 2 |
| … | … |
| `headStart + N` | HEAD N, furthest left |
| PROGRAM channel, CC 32-44 | HEAD ALL: broadcast CC 0-12 to every HEAD |

### 4.1 HEAD controls

| CC | Control | Input interpretation | Recommended DROID values |
|---:|---|---|---|
| 0 | Virtual clock edge | Fire once at `64-127`; low ignored | Press/tick `127`, release `0` |
| 1 | Start | Fire once at `64-127`; low ignored | Press `127`, release `0` |
| 2 | Stop | Fire once at `64-127`; low ignored | Press `127`, release `0` |
| 3 | Advance | Fire once at `64-127`; low ignored | Press `127`, release `0` |
| 4 | Reset | Fire once at `64-127`; low ignored | Press `127`, release `0` |
| 5 | Address | `0-127` maps to `0-10 V` | Absolute `0-127` |
| 6 | Address source | `<64` Internal, `>=64` External | `0`, `127` |
| 7 | Address mode | 3 equal bins | `0` Strobe, `64` Sequential, `127` Continuous |
| 8 | Direction | 5 equal bins | `0` Fwd, `32` Rev, `64` Pend, `95` Random, `127` Brownian |
| 9 | Clock source | 4 equal bins | `0` Internal, `42` External CV, `85` MIDI clock, `127` Virtual clock |
| 10 | Clock div/mult | 9 equal bins | `0,16,32,48,64,79,95,111,127` |
| 11 | Time CV amount | `value / 127 * 2 - 1` | `0` = -100%, `64` about +0.8%, `127` = +100% |
| 12 | Loop mode | 3 equal bins | `0` One-shot, `64` First/Last, `127` Full chain |
| 13 | Display | Each value `64-127` toggles latch; low ignored | Press `127`, release `0` |
| 18 | Time multiplier | `0-127` maps logarithmically from `×0.5` through `×1` at midpoint to `×4` | Absolute `0-127`; midpoint `64` is approximately `×1` |

CC 11 has no exact zero in the present 7-bit formula: raw 63 is about -0.8%
and raw 64 is about +0.8%. Use 64 for the nearest positive center value.

### 4.2 Exact discrete-selector bins

| Control | Raw MIDI bins |
|---|---|
| 3-state (CC 7, 12) | state 0: `0-42`; state 1: `43-84`; state 2: `85-127` |
| 4-state (CC 9) | state 0: `0-31`; state 1: `32-63`; state 2: `64-95`; state 3: `96-127` |
| 5-state (CC 8) | state 0: `0-25`; state 1: `26-50`; state 2: `51-76`; state 3: `77-101`; state 4: `102-127` |
| 9-state (CC 10) | `0-14`, `15-28`, `29-42`, `43-56`, `57-70`, `71-84`, `85-98`, `99-112`, `113-127` |

CC 10 state order is `/16, /8, /4, /2, x1, x2, x4, x8, x16`.

### 4.3 HEAD CC behavior notes

- Per-head CC Start and Stop are independent of Follow MIDI transport.
- CC 0 only advances a head whose clock-source switch is set to Virtual.
- CC 7 value 0 is a strobe event, not a persistent Strobe mode.
- CC 9 updates the visible four-way clock-source switch.
- Stop takes precedence if Start and Stop reach a head in the same DSP tick.
- The four continuous/discrete controls reported as flipping between 0 and 127
  on the partial DROID patch are CC 8, 9, 10, and 12; configure them with the
  discrete value sets above.
- PROGRAM-channel CC 32-44 reuses HEAD CC 0-12 and does not require a HEAD ALL
  panel module. When installed, HEAD ALL mirrors persistent broadcast controls
  on its panel while the direct broadcast still reaches every connected HEAD.
  CC 45 is deliberately ignored because only one HEAD may own Display.
- The mapping adds CC assignments on the PROGRAM route without consuming a
  dedicated MIDI channel.

## 5. Incoming MIDI System Realtime

Realtime messages have no MIDI channel.

| Status | Message | SpaceTime behavior |
|---:|---|---|
| `F8` | MIDI Clock | Global clock edge; used by every HEAD whose clock source is MIDI |
| `FA` | Start | Start pulse for each HEAD with Follow MIDI transport enabled |
| `FB` | Continue | Same current behavior as Start for opted-in HEADs |
| `FC` | Stop | Stop pulse for each HEAD with Follow MIDI transport enabled |

MIDI clock does not require Follow MIDI transport. DIV/MULT applies to MIDI
clock, external CV clock, and virtual clock. Missing MIDI clock changes the
HEAD indication to HOLD after the starvation timeout. Transport counters stay
synchronized while Follow is disabled, so enabling Follow does not replay old
Start/Stop events.

### 5.1 Clock-rate interpretation

Each received `F8` byte is one base edge before the HEAD DIV/MULT algorithm.
Standard MIDI Clock sends 24 of these edges per quarter note.

| HEAD DIV/MULT | Stage transitions relative to incoming `F8` |
|---|---|
| `/16` | One transition per 16 MIDI Clock bytes |
| `/8` | One transition per 8 MIDI Clock bytes |
| `/4` | One transition per 4 MIDI Clock bytes |
| `/2` | One transition per 2 MIDI Clock bytes |
| `x1` | One transition per MIDI Clock byte |
| `x2`, `x4`, `x8`, `x16` | Two, four, eight, or sixteen transitions per measured MIDI Clock interval |

There is currently no `/24` setting, so no setting directly means one stage
per quarter note. Treat this as an explicit implementation constraint during
sync testing; a dedicated MIDI musical-division layer may be a later design
decision.

Clock pulses are stored as a 1 ms timer and consumed only by the matching
selected source. Select MIDI or Virtual clock before starting its stream: a
clock event received while another source is selected can currently produce
one pending edge when that source is selected later.

## 6. Incoming messages currently ignored

| Message/features | Status |
|---|---|
| Note On/Off input | Ignored; notes are currently output only |
| Poly/channel pressure | Ignored |
| Pitch bend | Ignored |
| SysEx | Ignored |
| MIDI learn / arbitrary maps | Not implemented |
| NRPN input | Deferred |
| 14-bit CC input | Deferred |
| Song Position Pointer | Ignored |

## 7. Outgoing MIDI: per-head lanes

There are eight output lanes, configured under `MIDI context menu -> HEAD N
output`. Each lane stores its own mode, output channel, note gate source, and
CC number.

### 7.1 Defaults

| Lane setting | Default |
|---|---|
| Mode | Off |
| Output channel | Same as head number: HEAD 1-8 -> channel 1-8 |
| Note gate source | ALL |
| CC number | HEAD 1-8 -> CC 20-27 |

### 7.2 Notes mode

| Property | Current behavior |
|---|---|
| Pitch source | Current HEAD CV after stage source, PROGRAM modifiers, quantization, and HEAD playback |
| Eligibility | Note On is emitted only when the current stage is Quantized |
| Conversion | `note = clamp(round(CV * 12) + 60, 0, 127)` |
| Reference | 0 V -> note 60; 1 V -> note 72 |
| Note On | Status `9n`, configured channel, velocity 100 |
| Note Off | Status `8n`, same note, velocity 0 |
| Gate source P1/P2 | Note On at gate rise; Note Off at gate fall; 30 s safety timeout |
| Gate source ALL | Note On at each ALL rise; fixed 30 ms note duration |
| Head Stop | Immediately releases an active note |
| Lane Off/mode change | Releases an active note on the next status update |
| Missing/removed head | Releases its active note |

PROGRAM Pulse Retrig directly affects P1/P2 note articulation. With Pulse
Retrig On, adjacent pulse-enabled stages create Note Off / Note On boundaries.
With it Off, the gate stays high, so adjacent stages form one sustained note
and a changed stage pitch does not retrigger the MIDI note.

An unquantized stage is silent at a qualifying gate rise. Quantization is an
eligibility flag as well as the pitch rounding already present in the HEAD CV.

### 7.3 CC 7-bit mode

| Property | Current behavior |
|---|---|
| Source | Current HEAD CV |
| Conversion | Clamp CV to 0-10 V, then `round(CV / 10 * 127)` |
| Destination | Per-lane configured channel and CC number |
| Emission | Send only when the 7-bit value changes |
| Throttle | At least 3 ms between messages per lane |
| Gate dependence | None; output follows CV whether the selected note gate is high or low |

### 7.4 Outgoing features deferred

| Feature | Status / reservation |
|---|---|
| 14-bit CV/CC emission | Deferred by design; intended for high-resolution targets such as Expert Sleepers disting NT |
| 14-bit CC number pair | Not assigned yet |
| NRPN output | Deferred |
| MIDI clock output | Deferred |
| Trigger-note global clock lane | Deferred |

Do not reserve DROID controls or fixed CC pairs for 14-bit output yet. The
MSB/LSB numbering, lane mode, update ordering, and throttle should be specified
when that work starts.

## 8. Controller feedback protocol (development revision 2)

The controller feedback protocol gives stateful surfaces an authoritative view of SpaceTime after
panel edits, MIDI edits, patch reloads, and controller page changes. It is a
controller-independent CC protocol: Midilize, DROID, or another adapter maps
these semantic messages onto the controls and LEDs of a particular surface.

This development revision maps requests, framing, and HEAD ALL onto the
configurable PROGRAM channel; feedback follows the configured PROGRAM, Stage,
and contiguous HEAD routes. The first-release protocol version byte remains
undecided.

### 8.1 Transport and device rules

| Rule | Current development decision |
|---|---|
| Feedback device | A separate MIDI output selected in the MIDI module context menu; Off by default |
| Input device | Snapshot requests arrive through the existing SpaceTime MIDI input |
| Feedback channels | PROGRAM, Stage, and contiguous HEAD feedback follow their configured routes |
| Message type | Ordinary MIDI CC only; no SysEx, NRPN, notes, or Program Change |
| Live updates | Sparse state deltas, emitted only when a semantic value changes |
| Resynchronization | Controller sends an explicit, stateless snapshot request for the area/page it is showing |
| Multiple controllers | Supported: every listener sees deltas and snapshot replies; SpaceTime stores no controller identity or page |
| Clock traffic | MIDI Clock, virtual-clock ticks, and phase are not echoed |
| Momentary acknowledgement | Advance and Reset emit a short `127` then `0` acknowledgement; these are not persistent state |
| Value convention | Enumerations use their exact zero-based index; binary state uses `0`/`127`; continuous values use `0-127` |

Selecting a feedback output is the explicit declaration that a stateful
controller is attached. Performance output lanes continue to use the existing
MIDI output. Keeping feedback on its own device prevents LED/status traffic
from entering a synthesizer or colliding with per-head note and CV lanes.

### 8.2 Channel allocation

| MIDI channel | Feedback role |
|---:|---|
| Configured HEAD range | HEAD state; contiguous from the MIDI module HEAD channel start (default 1) |
| Configured Stage channel | Stage voltage/time values (default 15) |
| Configured PROGRAM channel | PROGRAM state, requests, version response, and snapshot framing (default 16) |
| 9-14 | Free in the default single-instance layout |

HEAD ALL is a command target, not a ninth head with one authoritative state.
After a broadcast, heads may diverge through local panel, CV, or MIDI control.
Its snapshot request therefore returns individual HEAD messages on the
configured HEAD channels. Controller adapters may show an ALL layer while
deriving its LEDs from those truthful states. The HEAD-start range must keep
all connected Heads within MIDI channels 1-16; the PROGRAM channel may coincide
with a HEAD channel, while the Stage channel may not.

### 8.3 Snapshot requests and framing (PROGRAM channel)

Requests use the existing MIDI input. Values below 64 are ignored for the
PROGRAM request; HEAD and Stage page values are exact indices and must not be
followed by an automatic release message.

| CC | Direction | Value | Meaning |
|---:|---|---:|---|
| 50 | Controller -> SpaceTime | `0-7` | Request one HEAD snapshot; value 0 means HEAD 1 |
| 50 | Controller -> SpaceTime | `8` | Request all eight HEAD snapshots (HEAD ALL view) |
| 51 | Controller -> SpaceTime | `64-127` | Request PROGRAM snapshot |
| 52 | Controller -> SpaceTime | `0-7` | Request one eight-stage page; page 0 is stages 1-8 |
| 53 | Controller -> SpaceTime | `64-127` | Protocol probe/version request |
| 117 | SpaceTime -> Controller | `2` (development) | Protocol version byte; release value TBD |
| 118 | SpaceTime -> Controller | area code | Snapshot begins |
| 119 | SpaceTime -> Controller | same area code | Snapshot ends |

Snapshot area codes are `0-7` for HEAD 1-8, `8` for all HEADs, `16` for
PROGRAM, and `32-39` for stage pages 1-8. Framing is emitted only for explicit
snapshots, never around sparse deltas. A controller must treat a repeated value
as valid inside a snapshot even if it equals its cached state.

The VCV adapter spaces controller-feedback messages by 1 ms. This pacing is
required for hardware receivers with a bounded per-cycle MIDI event window;
without it, DROID blue-7 accepts the Stage frame-begin marker and values 1-15
but drops value 16 from the 18-message snapshot burst. Sparse live updates are
subject to the same queue and therefore preserve message ordering.

The request is stateless: the desired head or stage page is carried in every
message. SpaceTime does not remember which page any controller is displaying.

### 8.4 HEAD state and acknowledgements (configured HEAD range)

Where practical, feedback reuses the incoming HEAD CC number. Start and Stop
are represented as mutually exclusive status LEDs rather than command echoes.

| CC | Feedback value |
|---:|---|
| 1 | Running: `127` only in RUNNING, otherwise `0` |
| 2 | Stopped: `127` only in STOPPED, otherwise `0` |
| 3 | Advance acknowledgement pulse: `127`, then `0` |
| 4 | Reset acknowledgement pulse: `127`, then `0` |
| 5 | Address, absolute `0-127` |
| 6 | Address source: `0` Internal, `127` External |
| 7 | Address mode: `0` Strobe, `1` Sequential, `2` Continuous |
| 8 | Direction: `0` Forward, `1` Reverse, `2` Pendulum, `3` Random, `4` Brownian |
| 9 | Clock source: `0` Internal, `1` External CV, `2` MIDI, `3` Virtual |
| 10 | Clock div/mult: `0-8` for `/16, /8, /4, /2, x1, x2, x4, x8, x16` |
| 11 | Time CV amount, absolute `0-127` using the incoming CC 11 scale |
| 12 | Loop mode: `0` One-shot, `1` First/Last, `2` Full chain |
| 13 | Display ownership: `0` Off, `127` On |
| 14 | Holding: `127` only in HOLDING, otherwise `0` |
| 15 | Current stage: exact zero-based index `0-63` |
| 16 | HEAD present: `127`; an absent requested head reports `0` |
| 17 | Follow MIDI transport: `0` Off, `127` On |
| 18 | Time multiplier, same logarithmic scale as incoming CC 18 |

CC 0 is deliberately unused: echoing clock ticks would turn feedback into a
high-rate clock stream. Snapshot order is ascending CC number. A change of run
state emits CC 1, 2, and 14 together so a controller cannot retain a stale
RUN/STOP/HOLD LED combination.

### 8.5 PROGRAM state (configured PROGRAM channel)

| CC | Feedback value |
|---:|---|
| 94 | Selected stage: exact zero-based index `0-63` |
| 95 | Key: exact index `0-11` for C-B |
| 96 | Scale: `0` Major, `1` Minor, `2` Chromatic |
| 97 | Pulse Retrig: `0` Off, `127` On |
| 98 | Bulk arm active: `0` Off, `127` On |
| 99 | Selected-stage Quantize: `0` Continuous, `127` Quantized |
| 100 | Selected-stage slope: `0` Stepped, `1` Slew 1, `2` Slew 2 |
| 101 | Selected-stage voltage range: `0` Full, `1` Half, `2` Limited |
| 102 | Selected-stage Limited octave: exact index `0-4` for -2 through +2 |
| 103 | Selected-stage voltage source: `0` Internal, `127` External |
| 104 | Selected-stage Stop flag: `0` Off, `127` On |
| 105 | Selected-stage Sustain flag: `0` Off, `127` On |
| 106 | Selected-stage Enable flag: `0` Off, `127` On |
| 107 | Selected-stage First flag: `0` Off, `127` On |
| 108 | Selected-stage Last flag: `0` Off, `127` On |
| 109 | Selected-stage time range: exact index `0-3` |
| 110 | Selected-stage time source: `0` Internal, `127` External |
| 111 | Selected-stage Pulse 1 flag: `0` Off, `127` On |
| 112 | Selected-stage Pulse 2 flag: `0` Off, `127` On |
| 113 | Pulse/retrigger range: normalized panel setting `0-127` |

PROGRAM feedback remaps old logical CC 0-4 to output CC 94-98, and old CC
16-29 to output CC 99-112. Pulse/retrigger range is output CC 113. Changing selected
stage emits CC 94 followed by CC 99-112 for the newly selected stage. PROGRAM
snapshots include CC 94-98 and CC 99-113. CC 113 returns the range-control
position; actual pulse duration depends on each Head's current stage timing.

### 8.6 Stage values (configured Stage channel; default 15)

Stage feedback mirrors the slider map exactly:

| CC | Feedback value |
|---:|---|
| 0-63 | Stage voltage 1-64, scaled from 0-10 V to `0-127` |
| 64-127 | Stage time 1-64, scaled from 0-1 to `0-127` |

An eight-stage page snapshot emits sixteen values: voltage CC `8p` through
`8p+7`, then time CC `64+8p` through `71+8p`, where `p` is page `0-7`.
Requests for stages beyond the connected chain return `0` so controllers can
clear stale rings or faders after modules are removed.

Live stage deltas are opt-in through a MIDI-module context setting, disabled by
default. When enabled, they are coalesced and rate-limited before transmission;
only the latest 7-bit value for a changed stage is required. Explicit page
snapshots work whenever a feedback output is selected, regardless of the live
stage-delta setting.

### 8.7 Ordering and restart behavior

- SpaceTime state is authoritative; controllers must overwrite cached LEDs and
  rings with each snapshot reply.
- On controller, Midilize document, Rack patch, or MIDI-device reconnect, the
  adapter requests the visible HEAD/HEAD ALL area, PROGRAM, and visible stage
  page. No assumed controller state survives a reconnect.
- Persistent deltas carry final state, not gestures. Panel and incoming-MIDI
  changes therefore produce the same feedback.
- Snapshot replies and deltas may interleave with performance MIDI only at the
  operating-system level because they use separate output devices.
- Feedback loops are the controller adapter's responsibility: messages sent to
  controller LEDs must not be routed back into SpaceTime's input as commands.

### 8.8 Reserved and deferred feedback

This protocol does not report audio-rate phase/CV, raw clock ticks, per-stage
program bitfields, preset contents, note-lane state, or 14-bit values. In the
default single-instance layout, channels 9-14 are unused by SpaceTime and are
available for other equipment; a custom SpaceTime route may use them. They are
not globally reserved, and multi-instance routing must avoid channel conflicts.

On the PROGRAM input channel, CC 46-49 and 54-63 are reserved for future
commands. CC 32-44 carry HEAD ALL, CC 50-53 carry requests, and CC 64-93 carry
PROGRAM controls. On PROGRAM feedback output, CC 94-113 carry PROGRAM state,
CC 117 carries the version reply, and CC 118-119 frame snapshots; CC 114-116
are reserved. These assignments describe the development protocol; release
versioning and any future extensions remain to be decided.

## 9. Activity and diagnostics

| Indicator/diagnostic | Meaning |
|---|---|
| MIDI IN LED | Any received MIDI message, including ignored messages |
| CLK LED | Received `F8` MIDI Clock |
| MIDI OUT LED | A performance or controller-feedback MIDI message was emitted |
| MIDI context `Last` | Last decoded status/channel/number/value and route |
| Route `program` | Message matched PROGRAM-controls channel |
| Route `stage` | Message matched stage-slider channel |
| Route `head` | CC matched the configured contiguous HEAD range |
| Route `head all` | PROGRAM CC 32-44 matched HEAD ALL |
| Route `program+head` | PROGRAM channel overlaps a HEAD channel |
| Route `stage+head` | Invalid; Stage may not overlap active HEAD channels |
| HEAD context diagnostic | Last applied HEAD CC, scaled value, and sequence |
| PROGRAM context diagnostic | Last consumed PROGRAM MIDI event and op count |

Continuous MIDI Clock quickly becomes the MIDI module's last diagnostic
message, so use Stoermelder MIDI-MON for ordered raw traffic when debugging
transport or CC interleaving.

## 10. DROID implementation checklist

### Input/controller side

- [ ] Use PROGRAM-controls channel 16 and stage-slider channel 15 unless
      deliberately testing HEAD overlap.
- [ ] Use channels 1-8 for HEAD 1-8.
- [ ] Use PROGRAM-channel CC 32-44 for HEAD ALL; confirm CC 45 has no effect.
- [ ] Configure PROGRAM gesture controls as two-direction actions, not ordinary
      press/release buttons.
- [ ] Configure CC 8, 9, 10, and 12 as discrete E4 encoder ranges.
- [ ] Configure HEAD CC 0-4 and 13 as `127` press / `0` release.
- [ ] Keep realtime Start/Continue/Stop separate from per-head CC Start/Stop.
- [ ] Emit MIDI Clock globally; select MIDI clock per HEAD with CC 9 or panel.
- [ ] Account for MIDI Clock's current 24-PPQN edge interpretation; do not
      assume `x1` means one stage per quarter note.
- [ ] Configure CC 89 as a 12-position key encoder and CC 90 as a 3-position
      scale encoder.
- [x] Confirm CC 89/90 produces the one-second KEY/SCALE and selection LED
      feedback without arming a panel mode.
- [x] Confirm CC 91 mirrors the PROGRAM Pulse Retrig switch visually.
- [ ] Configure the corresponding stateful CC 91 control in the DROID patch.
- [ ] Leave preset Save and context-menu globals as panel-only controls.

### Output/test side

- [x] MIDI output device selection works with IAC 1.
- [x] Note On and Note Off reach MIDI-MON.
- [ ] Verify exact notes: 0 V -> 60 and 1 V -> 72.
- [ ] Verify P1 and P2 gate-fall Note Off timing.
- [ ] Verify ALL produces one 30 ms note per stage transition.
- [ ] Verify Pulse Retrig On and Off articulation across adjacent pulse stages.
- [ ] Verify Off releases an active note.
- [ ] Verify two or more HEAD lanes on independent output channels.
- [ ] Verify CC 7-bit values 0, midpoint, and 127 plus the 3 ms throttle.
- [ ] Verify unquantized stages emit no Note On.
- [ ] Verify virtual clock tick-for-tick operation separately.
- [ ] Stress-test MIDI Clock plus multiple CC lanes and eight HEADs.
- [ ] Add 14-bit CV emission tests when that mode is designed and implemented.

## 11. Current implementation status

| Area | Status |
|---|---|
| PROGRAM/stage CC input | Implemented through CC 91; slider/modifier tests and CC 89/90/91 VCV visual feedback passed; DROID integration pending |
| Per-head CC input | Implemented; Start/Stop and basic routing passed |
| HEAD ALL CC input | Implemented on PROGRAM channel CC 32-44; Display excluded |
| MIDI Clock input | Implemented; DROID USB clock reaches CLK indicator |
| MIDI realtime transport | Implemented; Start/Stop working, stale-event synchronization fixed; comprehensive retest pending |
| Virtual clock input | Implemented; tick-for-tick secondary verification pending |
| Outgoing Notes | Implemented first pass; Note On/Off arrival confirmed |
| Outgoing CC 7-bit | Implemented first pass; comprehensive value/timing test pending |
| 14-bit CV/CC output | Explicitly deferred |
| NRPN | Deferred |
| MIDI Clock output | Deferred |
| Controller feedback protocol v2 development map | VCV HEAD/HEAD ALL, PROGRAM, and Stage snapshots, sparse deltas, probe reply, configurable channels, separate output selection, persistence, and diagnostics implemented |

## 12. Shared implementation ownership

All platform-neutral MIDI behavior lives in `dsp/MidiCore.hpp`: raw message
decoding, PROGRAM/HEAD routing, realtime counters, output-lane state, pitch/CC
conversion, note lifetime, and diagnostics. `vcv/src/Midi.cpp` is now a thin
Rack adapter for MIDI device queues, menus, LEDs, JSON persistence, and the
expander connection.

The MetaModule implementation should provide its own similarly thin adapter
around the same `MidiCore`, including a `MidiOutputSink` for hardware output.
Future 14-bit CV emission belongs in `MidiCore` so both platforms receive the
same mapping, ordering, and throttling behavior.

Controller feedback likewise belongs in a platform-neutral shared core. VCV
and MetaModule adapters own only feedback MIDI device I/O, menus, persistence,
and host-specific reconnect detection.

`dsp/MidiFeedback.hpp` implements development protocol-v2 request decoding, snapshot
framing, semantic Head/PROGRAM deltas, acknowledgement pulses, and coalesced
stage-value deltas. It consumes a fixed-size `MidiFeedbackState`; adapters are
responsible for populating that state from their local module topology.

The VCV HEAD vertical slice publishes its complete semantic control state and
Advance/Reset event counters through `HeadStatus`. PROGRAM adds its selection,
bulk-arm state and globals to the existing leftward broadcast; MIDI combines
that with PROGRAM's returned stage table to resolve every selected-stage flag.
The MIDI anchor collects all three areas into `MidiFeedbackState` and drives a
separate, persistent Rack MIDI output selected under `Controller feedback
output`. The output defaults Off. Stage-page snapshots are always available;
live Stage deltas remain an explicit opt-in setting.
