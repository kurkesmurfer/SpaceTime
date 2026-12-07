#include <rack.hpp>
#include <metamodule/VCVTextDisplay.hpp>
#include "SpaceTimeEngine.hpp"
#include "MMModuleContracts.hpp"
#include "NativeModuleContracts.hpp"
#include "PresetRow.hpp"
#include "TimingBus.hpp"
#include "RemoteBus.hpp"
#include "MMProgramModifierCatalog.hpp"
#include "../../vcv/src/PulseTimeQuantity.hpp"

#include <algorithm>
#include <atomic>
#include <cstdio>

using namespace rack;

extern Plugin* pluginInstance;

namespace {

// Portable MMProgram owner. The frozen MM contract is shared with its VCV
// authoring twin; the native expander-chain Program remains a separate module.
// This module owns the table, Program state, presets, MIDI and fallback heads.
//
// 2026-08-09 (Peet, correcting the first pass of this section): "did not
// carry over completely... my intention was to copy the program UI
// including everything, incl polyphonic cv." The field-select-knob +
// Apply+/- shortcut below (kept in a prior revision, described in the now-
// stale paragraph this replaces) undershot that: it reached every
// dsp::ProgramLogic entry point functionally, but collapsed VCV's twelve
// individually-named gesture controls, five Limited-octave buttons and four
// Time-range buttons down to three widgets, which isn't a port, it's a
// different, smaller interface. This revision gives every one of those
// twenty-one VCV controls its own button. Every spring lever has two shared
// native momentary parameters; VCV draws them as one lever while MetaModule
// presents the same IDs as an explicit Down/Up pair. PRESET_PARAM/SAVE_PARAM/
// LOAD_PARAM remain a direct knob +
// two buttons rather than VCV's twelve-button press-mode-then-digit pad
// (dsp::PresetRowLogic, a second, separate modal class VCV's Program.cpp
// uses beyond dsp::ProgramLogic) -- reaches the same 12 slots and key/scale
// range with no loss of range, just a different control, kept deliberately
// rather than adding another 16 widgets to an already-large panel. Flagged
// to Peet as the one remaining intentional compaction, distinct from the
// gap this revision actually closes.
	struct SpaceTimeProgram : Module {
	enum ParamId {
		STAGE_SCROLL_DOWN_PARAM,
		STAGE_SCROLL_UP_PARAM,
		CLEAR_PARAM,
		QUANTIZE_DOWN_PARAM,
		QUANTIZE_UP_PARAM,
		SLOPE_DOWN_PARAM,
		SLOPE_UP_PARAM,
		RANGE_DOWN_PARAM,
		RANGE_UP_PARAM,
		VSOURCE_DOWN_PARAM,
		VSOURCE_UP_PARAM,
		ENUMS(LTD_PARAMS, 5),
		STOP_DOWN_PARAM,
		STOP_UP_PARAM,
		SUSTAIN_DOWN_PARAM,
		SUSTAIN_UP_PARAM,
		ENABLE_DOWN_PARAM,
		ENABLE_UP_PARAM,
		FIRST_DOWN_PARAM,
		FIRST_UP_PARAM,
		LAST_DOWN_PARAM,
		LAST_UP_PARAM,
		ENUMS(TRANGE_PARAMS, 4),
		TSOURCE_DOWN_PARAM,
		TSOURCE_UP_PARAM,
		PULSE1_DOWN_PARAM,
		PULSE1_UP_PARAM,
		PULSE2_DOWN_PARAM,
		PULSE2_UP_PARAM,
		ENUMS(PRESET_PARAMS, 12),
		LOAD_PARAM,
		SAVE_PARAM,
		KEY_PARAM,
		SCALE_PARAM,
		PULSE_RETRIG_PARAM,
		INSTRUMENT_PARAM,
		LTD_SELECTOR_PARAM,
		TRANGE_SELECTOR_PARAM,
		INSTRUMENT_DOWN_PARAM,
		INSTRUMENT_UP_PARAM,
		PULSE_TIME_PARAM,
		// MetaModule UI conveniences are appended after the complete native
		// Program contract and are never required by an exported VCV patch.
		INTERNAL_STAGE_PARAM,
		INTERNAL_PRESET_PARAM,
		CONTROL_CHANNEL_PARAM,
		SLIDER_CHANNEL_PARAM,
		INTERNAL_SAVE_PARAM,
		INTERNAL_LOAD_PARAM,
		INTERNAL_KEY_PARAM,
		INTERNAL_SCALE_PARAM,
		BULK_PARAM,
		STAGE_BANKS_PARAM,
		TIME_SYNC_DOWN_PARAM,
		TIME_FREE_UP_PARAM,
		PARAMS_LEN
	};
	enum InputId {
		ENUMS(EXT_INPUTS, 4),
		INPUTS_LEN
	};
	enum OutputId {
		POLY_OUTPUT,
		SELECTED_V_OUTPUT,
		SELECTED_TIME_OUTPUT,
		// Real polyphonic output, heads 1-4 (Peet, 2026-08-09): MetaModule's
		// Port caps at PORT_MAX_CHANNELS = 4 (confirmed in the SDK), vs VCV's
		// single POLY_OUTPUT carrying all 8 heads. Per Peet's decision, heads
		// 5-8 simply have no CV output here -- no second jack, no dynamic
		// active-head selection, just a fixed 4-channel window onto heads 1-4.
		OUTPUTS_LEN
	};
	static_assert((int)PULSE_TIME_PARAM + 1 == (int)spacetime::NativeProgramContract::NATIVE_PARAMS_LEN, "Program ParamId drift");
	static_assert((int)EXT_INPUTS == (int)spacetime::NativeProgramContract::EXT_INPUTS, "Program InputId drift");
	static_assert((int)POLY_OUTPUT == (int)spacetime::NativeProgramContract::POLY_OUTPUT, "Program OutputId drift");
	enum LightId {
		MIDI_IN_LIGHT,
		MIDI_CLOCK_LIGHT,
		MIDI_OUT_LIGHT,
		ENUMS(LTD_LIGHTS, 5),
		ENUMS(TRANGE_LIGHTS, 4),
		QUANTIZE_LIGHT,
		SLEW1_LIGHT,
		SLEW2_LIGHT,
		RANGE_FULL_LIGHT,
		RANGE_HALF_LIGHT,
		RANGE_LTD_LIGHT,
		VSOURCE_LIGHT,
		STOP_LIGHT,
		SUSTAIN_LIGHT,
		ENABLE_LIGHT,
		FIRST_LIGHT,
		LAST_LIGHT,
		TSOURCE_LIGHT,
		PULSE1_LIGHT,
		PULSE2_LIGHT,
		BULK_LIGHT,
		ENUMS(PRESET_LIGHTS, 12),
		LOAD_LIGHT,
		SAVE_LIGHT,
		KEY_LIGHT,
		SCALE_LIGHT,
		INSTRUMENT_DISPLAY,
		TIME_MODE_FREE_LIGHT,
		TIME_MODE_SYNC_LIGHT,
		ENUMS(HEAD_FLAG_LIGHTS, 5 * 8 * 3),
		LIGHTS_LEN
	};

	// Parameter IDs are backend-specific; field order, names and labels come
	// from the shared catalog in dsp/MMProgramModifierCatalog.hpp.
	enum { kModFieldCount = spacetime::kMMProgramModifierCount };
	static constexpr int kModDownParams[kModFieldCount] = {
		QUANTIZE_DOWN_PARAM, SLOPE_DOWN_PARAM, RANGE_DOWN_PARAM, VSOURCE_DOWN_PARAM,
		STOP_DOWN_PARAM, SUSTAIN_DOWN_PARAM, ENABLE_DOWN_PARAM, FIRST_DOWN_PARAM, LAST_DOWN_PARAM,
		TSOURCE_DOWN_PARAM, PULSE1_DOWN_PARAM, PULSE2_DOWN_PARAM,
	};
	static constexpr int kModUpParams[kModFieldCount] = {
		QUANTIZE_UP_PARAM, SLOPE_UP_PARAM, RANGE_UP_PARAM, VSOURCE_UP_PARAM,
		STOP_UP_PARAM, SUSTAIN_UP_PARAM, ENABLE_UP_PARAM, FIRST_UP_PARAM, LAST_UP_PARAM,
		TSOURCE_UP_PARAM, PULSE1_UP_PARAM, PULSE2_UP_PARAM,
	};
	spacetime::SpaceTimeEngine engine;
	midi::InputQueue midiInput;
	midi::Output midiOutput;
	dsp::SchmittTrigger saveTrigger;
	dsp::SchmittTrigger loadTrigger;
	dsp::SchmittTrigger clearTrigger;
	dsp::SchmittTrigger bulkTrigger;
	dsp::SchmittTrigger stageStepDownTrigger;  // momentary button, press = previous stage
	dsp::SchmittTrigger stageStepUpTrigger;    // momentary button, press = next stage
	dsp::SchmittTrigger instrumentDownTrigger, instrumentUpTrigger;
	dsp::SchmittTrigger modDownTrigger[kModFieldCount];
	dsp::SchmittTrigger modUpTrigger[kModFieldCount];
	dsp::SchmittTrigger presetModeTrigger[4], presetSlotTrigger[12];
	spacetime::PresetRowLogic presetRow;
	dsp::SchmittTrigger ltdTrigger[5];
	dsp::SchmittTrigger trangeTrigger[4];
	dsp::SchmittTrigger timeSyncTrigger, timeFreeTrigger;
	dsp::ClockDivider controlDivider;
	float midiLight = 0.f;
	float clockLight = 0.f;
	float outLight = 0.f;
	// EB8 addendum: raw event counters alongside the decayed lights above --
	// see MetaModuleMidiStatusRegistry's header comment (dsp/MetaModuleRemoteBus.hpp)
	// for why a Midi monitor reads counters, not this module's own already-
	// decayed brightness values.
	uint32_t midiInSeq = 0;
	uint32_t midiClkSeq = 0;
	uint32_t midiOutSeq = 0;
	int displayOwner = -1;
	bool prevDisplay[spacetime::kMaxHeads] = {};
	uint8_t patchedHeadsMask = 0;
	uint32_t displayCancelSeq = 0;
	std::atomic<uint8_t> patchedHeadsMaskForUi{0};
	std::atomic<uint8_t> subsetFlagRowsForUi{0};
	uint32_t busToken = timingBusRegistry.makeToken();
	int instrumentId = 0;
	bool ownsTimingBus = false;

	// Per-bank feed-forward shadow, the same
	// mechanism MMHead uses for MIDI-vs-knob contention, just
	// running here since this module (not Stage4) owns the table. Program's
	// own table write (MIDI/preset/gesture) always wins over a stale Stage4
	// publish; a genuine Stage4 slider move is folded in via EditOp/
	// applyEdit, the same call MIDI's own slider CC already uses. See
	// syncStageBanks() below.
	float bankShadowVoltage[16][4] = {};
	float bankShadowTime[16][4] = {};
	bool bankWasValid[16] = {};
	uint32_t bankFocusSequence[16] = {};
	bool rangeSelectorsReady = false;
	int selectorStage = -1;
	int lastLtdParam = 2;
	int lastTrangeParam = spacetime::kDefaultTimeRange;
	int lastLtdValue = 2;
	int lastTrangeValue = spacetime::kDefaultTimeRange;

	struct RackMidiSink : spacetime::MidiOutputSink {
		SpaceTimeProgram* owner;
		explicit RackMidiSink(SpaceTimeProgram* module) : owner(module) {}
		void send(uint8_t status, uint8_t channel, uint8_t data1, uint8_t data2) override {
			midi::Message message;
			message.setStatus(status);
			message.setChannel(channel & 0xf);
			message.setNote(data1);
			message.setValue(data2);
			owner->midiOutput.sendMessage(message);
			owner->outLight = 1.f;
			owner->midiOutSeq++;
		}
	};

	SpaceTimeProgram() {
		config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN, LIGHTS_LEN);
		configButton(STAGE_SCROLL_DOWN_PARAM, "Stage select down: previous stage");
		configButton(STAGE_SCROLL_UP_PARAM, "Stage select up: next stage");
		configParam(INTERNAL_STAGE_PARAM, 0.f, 63.f, 0.f, "Selected stage", "", 0.f, 1.f, 1.f)->snapEnabled = true;
		configParam(INTERNAL_PRESET_PARAM, 0.f, 11.f, 0.f, "Preset slot", "", 0.f, 1.f, 1.f)->snapEnabled = true;
		configParam(CONTROL_CHANNEL_PARAM, 0.f, 15.f, 15.f, "Program MIDI channel", "", 0.f, 1.f, 1.f)->snapEnabled = true;
		configParam(SLIDER_CHANNEL_PARAM, 0.f, 15.f, 14.f, "Stage slider MIDI channel", "", 0.f, 1.f, 1.f)->snapEnabled = true;
		configButton(INTERNAL_SAVE_PARAM, "Save selected preset");
		configButton(INTERNAL_LOAD_PARAM, "Load selected preset");
		configButton(CLEAR_PARAM, "Clear all stage program words");
		configSwitch(PULSE_RETRIG_PARAM, 0.f, 1.f, 1.f, "Pulse retrigger",
			{"Continuous", "Hardware-compatible notch"});
		configParam<PulseTimeQuantity>(PULSE_TIME_PARAM, 0.f, 1.f, 0.5f,
			"Pulse/retrigger range", "%")->displayPrecision = 0;
		configParam(INTERNAL_KEY_PARAM, 0.f, 11.f, 0.f, "Key", "", 0.f, 1.f, 1.f)->snapEnabled = true;
		configSwitch(INTERNAL_SCALE_PARAM, 0.f, 2.f, 0.f, "Scale", {"Major", "Minor", "Chromatic"});
		for (int i = 0; i < 12; i++)
			configButton(PRESET_PARAMS + i, string::f("Preset / key button %d", i + 1));
		configButton(LOAD_PARAM, "Arm preset load");
		configButton(SAVE_PARAM, "Arm preset save");
		configButton(KEY_PARAM, "Arm key selection");
		configButton(SCALE_PARAM, "Arm scale selection");
		configButton(BULK_PARAM, "Arm bulk edit (next modifier applies to all stages)");
		configLight(BULK_LIGHT, "Bulk edit armed");
		// MetaModule presents parameters in registration order in its binding
		// browser. Keep the browser aligned with the faceplate: Pulse 1 and
		// Pulse 2 are top-row controls, even though the DSP field table keeps
		// them at the end for compatibility with the shared modifier mapping.
		auto configModifier = [&](int field) {
			configButton(kModUpParams[field],
				string::f("%s up: %s", spacetime::kMMProgramModifierNames[field],
					spacetime::kMMProgramModifierUpLabels[field]));
			configButton(kModDownParams[field],
				string::f("%s down: %s", spacetime::kMMProgramModifierNames[field],
					spacetime::kMMProgramModifierDownLabels[field]));
		};
		configModifier(10); // Pulse 1, top row
		configModifier(11); // Pulse 2, top row
		for (int i = 0; i < 10; i++)
			configModifier(i);
		{
			static const char* ltdNames[5] = {"-2", "-1", "0", "+1", "+2"};
			for (int i = 0; i < 5; i++)
				configButton(LTD_PARAMS + i, string::f("Limited range, octave %s", ltdNames[i]));
		}
		{
			static const char* trangeNames[4] = {
				"Time range 0.002-0.03 s", "Time range 0.02-0.3 s",
				"Time range 0.2-3 s", "Time range 2-30 s"};
			for (int i = 0; i < 4; i++)
				configButton(TRANGE_PARAMS + i, trangeNames[i]);
		}
		for (int i = 0; i < 4; i++)
			configInput(EXT_INPUTS + i, string::f("External %c", 'A' + i));
		configParam(STAGE_BANKS_PARAM, 1.f, 16.f, 16.f, "Number of stages",
			" stages", 0.f, 4.f)->snapEnabled = true;
		configButton(TIME_SYNC_DOWN_PARAM, "Selected stage timing: Sync");
		configButton(TIME_FREE_UP_PARAM, "Selected stage timing: Free");
		configParam(INSTRUMENT_PARAM, 0.f, 15.f, 0.f, "Instrument ID", "", 0.f, 1.f, 1.f)->snapEnabled = true;
		configSwitch(LTD_SELECTOR_PARAM, 0.f, 4.f, 2.f, "Limited octave",
			{"-2", "-1", "0", "+1", "+2"});
		configSwitch(TRANGE_SELECTOR_PARAM, 0.f, 3.f, (float)spacetime::kDefaultTimeRange,
			"Time range", {"0.002-0.03 s", "0.02-0.3 s", "0.2-3 s", "2-30 s"});
		configButton(INSTRUMENT_DOWN_PARAM, "Previous Instrument ID");
		configButton(INSTRUMENT_UP_PARAM, "Next Instrument ID");
		configOutput(SELECTED_V_OUTPUT, "Selected stage voltage");
		configOutput(SELECTED_TIME_OUTPUT, "Selected stage time slider");
		configOutput(POLY_OUTPUT, "Heads CV (polyphonic, heads 1-4)");
		configLight(MIDI_IN_LIGHT, "MIDI input activity");
		configLight(MIDI_CLOCK_LIGHT, "MIDI clock activity");
		configLight(MIDI_OUT_LIGHT, "MIDI output activity");
		for (int i = 0; i < 5; i++)
			configLight(LTD_LIGHTS + i, string::f("Limited octave %d selected", i - 2));
		for (int i = 0; i < 4; i++)
			configLight(TRANGE_LIGHTS + i, string::f("Time range %d selected", i + 1));
		configLight(QUANTIZE_LIGHT, "Selected stage quantized");
		configLight(SLEW1_LIGHT, "Selected stage slew level 1");
		configLight(SLEW2_LIGHT, "Selected stage slew level 2");
		configLight(RANGE_FULL_LIGHT, "Selected stage full voltage range");
		configLight(RANGE_HALF_LIGHT, "Selected stage half voltage range");
		configLight(RANGE_LTD_LIGHT, "Selected stage limited voltage range");
		configLight(VSOURCE_LIGHT, "Selected stage external voltage source");
		configLight(STOP_LIGHT, "Selected stage stop");
		configLight(SUSTAIN_LIGHT, "Selected stage sustain");
		configLight(ENABLE_LIGHT, "Selected stage enable");
		configLight(FIRST_LIGHT, "Selected stage cycle first");
		configLight(LAST_LIGHT, "Selected stage cycle last");
		configLight(TSOURCE_LIGHT, "Selected stage external time source");
		configLight(PULSE1_LIGHT, "Selected stage pulse 1");
		configLight(PULSE2_LIGHT, "Selected stage pulse 2");
		for (int i = 0; i < 12; i++)
			configLight(PRESET_LIGHTS + i, string::f("Preset slot %d stored", i + 1));
		configLight(LOAD_LIGHT, "Preset load armed");
		configLight(SAVE_LIGHT, "Preset save armed");
		configLight(KEY_LIGHT, "Key selection armed");
		configLight(SCALE_LIGHT, "Scale selection armed");
		configLight(TIME_MODE_FREE_LIGHT, "Selected stage uses Free timing");
		configLight(TIME_MODE_SYNC_LIGHT, "Selected stage uses Sync timing");
		static const char* flagNames[5] = {"Stop", "Sustain", "Enable", "First", "Last"};
		for (int f = 0; f < 5; ++f)
			configLight(HEAD_FLAG_LIGHTS + f * 8 * 3,
				string::f("All heads %s flag", flagNames[f]));
		midiInput.channel = -1;
		midiOutput.channel = -1;
		controlDivider.setDivision(16);
		ownsTimingBus = timingBusRegistry.registerCore(instrumentId, busToken);
	}

	~SpaceTimeProgram() override {
		timingBusRegistry.unregisterCore(instrumentId, busToken);
	}

	void process(const ProcessArgs& args) override {
		midi::Message message;
		while (midiInput.tryPop(&message, args.frame)) {
			if (message.bytes.empty())
				continue;
			uint8_t status = message.bytes[0];
			uint8_t data1 = message.bytes.size() > 1 ? message.bytes[1] : 0;
			uint8_t data2 = message.bytes.size() > 2 ? message.bytes[2] : 0;
			engine.handleMidi(status, data1, data2);
			midiLight = 1.f;
			midiInSeq++;
			if (status == 0xF8) {
				clockLight = 1.f;
				midiClkSeq++;
			}
			if (engine.lastAppliedMidiType() == spacetime::MIDI_PROG_SELECT_PREV ||
				engine.lastAppliedMidiType() == spacetime::MIDI_PROG_SELECT_NEXT)
				params[INTERNAL_STAGE_PARAM].setValue((float)engine.program().selectedStage());
			if (engine.lastAppliedMidiType() == spacetime::MIDI_PROG_SET_PULSE_RETRIG)
				params[PULSE_RETRIG_PARAM].setValue(engine.globals().pulseRetrig ? 1.f : 0.f);
			if (engine.lastAppliedMidiType() == spacetime::MIDI_PROG_SET_PULSE_TIME)
				params[PULSE_TIME_PARAM].setValue(engine.globals().pulseTimeControl);
			if (engine.lastAppliedMidiType() == spacetime::MIDI_PROG_SET_KEY)
				params[INTERNAL_KEY_PARAM].setValue((float)engine.program().scaleKey().key);
			if (engine.lastAppliedMidiType() == spacetime::MIDI_PROG_SET_SCALE)
				params[INTERNAL_SCALE_PARAM].setValue((float)engine.program().scaleKey().scale);
		}

		bool controlTick = controlDivider.process();
		if (controlTick) {
			engine.setStageBanks((int)std::round(params[STAGE_BANKS_PARAM].getValue()));
			if (instrumentDownTrigger.process(params[INSTRUMENT_DOWN_PARAM].getValue())) {
				int id = spacetime::clampInstrumentId((int)std::round(params[INSTRUMENT_PARAM].getValue()));
				params[INSTRUMENT_PARAM].setValue((float)((id + spacetime::kInstrumentIdCount - 1) % spacetime::kInstrumentIdCount));
			}
			if (instrumentUpTrigger.process(params[INSTRUMENT_UP_PARAM].getValue())) {
				int id = spacetime::clampInstrumentId((int)std::round(params[INSTRUMENT_PARAM].getValue()));
				params[INSTRUMENT_PARAM].setValue((float)((id + 1) % spacetime::kInstrumentIdCount));
			}
			setInstrumentId((int)std::round(params[INSTRUMENT_PARAM].getValue()));
			int displayedStage = -1;
			bool displayOwnerActive = false;
			patchedHeadsMask = 0;
			for (int h = 0; h < spacetime::kMaxHeads; ++h) {
				spacetime::HeadOut remoteOut;
				bool present = headRegistry.headLinkCount(instrumentId, h) == 1 &&
					headRegistry.readHeadOutput(instrumentId, h, remoteOut);
				if (!present) {
					prevDisplay[h] = false;
					continue;
				}
				patchedHeadsMask |= (uint8_t)(1u << h);
				if (remoteOut.display && !prevDisplay[h])
					displayOwner = h;
				prevDisplay[h] = remoteOut.display;
				if (displayOwner == h && remoteOut.display) {
					displayOwnerActive = true;
					displayedStage = remoteOut.currentStage;
				}
			}
		if (!displayOwnerActive)
			displayOwner = -1;
		patchedHeadsMaskForUi.store(patchedHeadsMask, std::memory_order_relaxed);
		int selected = displayedStage >= 0 ? displayedStage :
			clamp((int)std::round(params[INTERNAL_STAGE_PARAM].getValue()), 0, engine.stageCount() - 1);
		engine.program().setSelected(selected);
		params[INTERNAL_STAGE_PARAM].setValue((float)selected);
			int controlChannel = clamp((int)std::round(params[CONTROL_CHANNEL_PARAM].getValue()), 0, 15);
			int sliderChannel = clamp((int)std::round(params[SLIDER_CHANNEL_PARAM].getValue()), 0, 15);
			if (sliderChannel == controlChannel) {
				sliderChannel = controlChannel == 15 ? 14 : 15;
				params[SLIDER_CHANNEL_PARAM].setValue((float)sliderChannel);
			}
			engine.midi().setActiveHeadCount(spacetime::kMaxHeads);
			engine.midi().controlChannel = controlChannel;
			engine.midi().sliderChannel = sliderChannel;
			int selectedStage = selected;
			engine.globals().pulseRetrig = params[PULSE_RETRIG_PARAM].getValue() > 0.5f;
			engine.globals().pulseTimeControl = params[PULSE_TIME_PARAM].getValue();
			spacetime::ScaleKey scaleKey = engine.program().scaleKey();
			scaleKey.key = (uint8_t)clamp((int)std::round(params[INTERNAL_KEY_PARAM].getValue()), 0, 11);
			scaleKey.scale = (uint8_t)clamp((int)std::round(params[INTERNAL_SCALE_PARAM].getValue()), 0, 2);
			engine.program().setScaleKey(scaleKey);
			for (int i = 0; i < 4; i++)
				engine.setExternal(i, inputs[EXT_INPUTS + i].getVoltage(), inputs[EXT_INPUTS + i].isConnected());

			// These are the same dual-action IDs exported by the VCV Program.
			bool scrollDown = stageStepDownTrigger.process(params[STAGE_SCROLL_DOWN_PARAM].getValue());
			bool scrollUp = stageStepUpTrigger.process(params[STAGE_SCROLL_UP_PARAM].getValue());
			if ((scrollDown || scrollUp) && displayOwner >= 0) {
				displayOwner = -1;
				++displayCancelSeq;
				selectedStage = 0;
				engine.program().setSelected(0);
				params[INTERNAL_STAGE_PARAM].setValue(0.f);
			} else {
				if (scrollDown) engine.selectRelative(-1);
				if (scrollUp) engine.selectRelative(+1);
				params[INTERNAL_STAGE_PARAM].setValue((float)engine.program().selectedStage());
			}
			auto setTimeMode = [&](bool syncMode) {
				int count = engine.program().emitSetField(spacetime::Field::TimeSync,
					syncMode ? 1u : 0u, engine.table(), (uint8_t)selectedStage,
					opsBuffer, kOpsBufferLen);
				applyOps(count);
			};
			if (timeFreeTrigger.process(params[TIME_FREE_UP_PARAM].getValue()))
				setTimeMode(false);
			if (timeSyncTrigger.process(params[TIME_SYNC_DOWN_PARAM].getValue()))
				setTimeMode(true);
			for (int i = 0; i < kModFieldCount; i++) {
				spacetime::Field field = spacetime::kMMProgramModifierFields[i];
				uint8_t targetMask = (displayOwner >= 0 && spacetime::headFlagBit(field))
					? (uint8_t)(1u << displayOwner) : 0;
				if (modDownTrigger[i].process(params[kModDownParams[i]].getValue())) {
					int count = targetMask ? engine.program().emitHeadModifier(field, -1,
						engine.table(), targetMask, opsBuffer, kOpsBufferLen) :
						engine.program().emitModifier(field, -1, engine.table(), opsBuffer, kOpsBufferLen);
					applyOps(count);
				}
				if (modUpTrigger[i].process(params[kModUpParams[i]].getValue())) {
					int count = targetMask ? engine.program().emitHeadModifier(field, +1,
						engine.table(), targetMask, opsBuffer, kOpsBufferLen) :
						engine.program().emitModifier(field, +1, engine.table(), opsBuffer, kOpsBufferLen);
					applyOps(count);
				}
			}
			static const spacetime::PresetMode presetModes[4] = {
				spacetime::PresetMode::Load, spacetime::PresetMode::Save,
				spacetime::PresetMode::Key, spacetime::PresetMode::Scale};
			for (int i = 0; i < 4; i++)
				if (presetModeTrigger[i].process(params[LOAD_PARAM + i].getValue()))
					presetRow.onModePress(presetModes[i]);
			for (int i = 0; i < 12; i++) {
				if (!presetSlotTrigger[i].process(params[PRESET_PARAMS + i].getValue()))
					continue;
				spacetime::PresetAction action = presetRow.onSlotPress((uint8_t)i);
				engine.program().handlePresetAction(action, engine.table());
				params[INTERNAL_KEY_PARAM].setValue((float)engine.program().scaleKey().key);
				params[INTERNAL_SCALE_PARAM].setValue((float)engine.program().scaleKey().scale);
			}

			int preset = clamp((int)std::round(params[INTERNAL_PRESET_PARAM].getValue()), 0, 11);
			if (saveTrigger.process(params[INTERNAL_SAVE_PARAM].getValue()))
				engine.savePreset(preset);
			if (loadTrigger.process(params[INTERNAL_LOAD_PARAM].getValue()))
				engine.loadPreset(preset);
			if (clearTrigger.process(params[CLEAR_PARAM].getValue()))
				applyOps(engine.program().emitClear(engine.table(),
					opsBuffer, kOpsBufferLen));
			if (bulkTrigger.process(params[BULK_PARAM].getValue()))
				engine.program().armBulkOnce();
			for (int i = 0; i < 5; i++)
				if (ltdTrigger[i].process(params[LTD_PARAMS + i].getValue()))
					applyOps(engine.program().emitLimited(i, engine.table(), opsBuffer, kOpsBufferLen));
			for (int i = 0; i < 4; i++)
				if (trangeTrigger[i].process(params[TRANGE_PARAMS + i].getValue()))
					applyOps(engine.program().emitTimeRange(i, engine.table(), opsBuffer, kOpsBufferLen));
			syncRangeSelectors();
			syncStageBanks();
			engine.processControl(args.sampleTime * controlDivider.getDivision());
		}

		uint8_t externalHeadMask = 0;
		for (int h = 0; h < spacetime::kMaxHeads; h++) {
			spacetime::HeadOut remoteOut;
			if (headRegistry.headLinkCount(instrumentId, h) == 1 &&
				headRegistry.readHeadOutput(instrumentId, h, remoteOut)) {
				externalHeadMask |= (uint8_t)(1u << h);
				engine.setExternalHeadOut(h, remoteOut);
			}
		}
		engine.processHeads(args.sampleTime, externalHeadMask);
		if (controlTick)
			publishTiming();

		int selected = clamp(engine.program().selectedStage(), 0, engine.stageCount() - 1);
		const spacetime::ProgramWord& selectedWord = engine.table().program[selected];
		for (int i = 0; i < 5; i++)
			lights[LTD_LIGHTS + i].setBrightness(i == selectedWord.limitedOctave() ? 1.f : 0.f);
		for (int i = 0; i < 4; i++)
			lights[TRANGE_LIGHTS + i].setBrightness(i == selectedWord.timeRange() ? 1.f : 0.f);
		lights[QUANTIZE_LIGHT].setBrightness(selectedWord.quantize());
		lights[SLEW1_LIGHT].setBrightness(selectedWord.slew() == spacetime::SLEW_1);
		lights[SLEW2_LIGHT].setBrightness(selectedWord.slew() == spacetime::SLEW_2);
		lights[RANGE_FULL_LIGHT].setBrightness(selectedWord.range() == spacetime::RANGE_FULL);
		lights[RANGE_HALF_LIGHT].setBrightness(selectedWord.range() == spacetime::RANGE_HALF);
		lights[RANGE_LTD_LIGHT].setBrightness(selectedWord.range() == spacetime::RANGE_LIMITED);
		lights[VSOURCE_LIGHT].setBrightness(selectedWord.voltageSource());
		static const spacetime::Field flagFields[5] = {spacetime::Field::Stop,
			spacetime::Field::Sustain, spacetime::Field::Enable,
			spacetime::Field::First, spacetime::Field::Last};
		static const int flagLights[5] = {STOP_LIGHT, SUSTAIN_LIGHT, ENABLE_LIGHT,
			FIRST_LIGHT, LAST_LIGHT};
		const uint32_t globalFlags[5] = {selectedWord.stop(), selectedWord.sustain(),
			selectedWord.enable(), selectedWord.first(), selectedWord.last()};
		uint8_t subsetRows = 0;
		static const float headColors[8][3] = {
			{1.f, .2f, .2f}, {.2f, .8f, .2f}, {.2f, .4f, 1.f},
			{1.f, .8f, 0.f}, {.8f, .2f, .8f}, {.2f, .8f, .8f},
			{1.f, .53f, .07f}, {.93f, .93f, .93f}};
		for (int f = 0; f < 5; ++f) {
			uint8_t bit = spacetime::headFlagBit(flagFields[f]);
			int count = 0, flagged = 0;
			for (int h = 0; h < spacetime::kMaxHeads; ++h) {
				if (!(patchedHeadsMask & (1u << h))) continue;
				++count;
				if (engine.table().headFlags[selected][h] & bit) ++flagged;
			}
			bool all = globalFlags[f] || (count > 0 && flagged == count);
			bool subset = !globalFlags[f] && flagged > 0 && flagged < count;
			if (subset) subsetRows |= (uint8_t)(1u << f);
			lights[flagLights[f]].setBrightness(all ? 1.f : 0.f);
			for (int h = 0; h < spacetime::kMaxHeads; ++h) {
				float active = subset && (patchedHeadsMask & (1u << h)) &&
					(engine.table().headFlags[selected][h] & bit) ? 1.f : 0.f;
				int base = HEAD_FLAG_LIGHTS + (f * spacetime::kMaxHeads + h) * 3;
				for (int c = 0; c < 3; ++c)
					lights[base + c].setBrightness(active * headColors[h][c]);
			}
		}
	subsetFlagRowsForUi.store(subsetRows, std::memory_order_relaxed);
		lights[TIME_MODE_FREE_LIGHT].setBrightness(selectedWord.timeSync() ? 0.f : 1.f);
		lights[TIME_MODE_SYNC_LIGHT].setBrightness(selectedWord.timeSync() ? 1.f : 0.f);
		lights[TSOURCE_LIGHT].setBrightness(selectedWord.timeSource());
		lights[PULSE1_LIGHT].setBrightness(selectedWord.pulse1());
		lights[PULSE2_LIGHT].setBrightness(selectedWord.pulse2());
		lights[BULK_LIGHT].setBrightness(engine.program().bulkArmed() ? 1.f : 0.f);
		for (int i = 0; i < 12; i++)
			lights[PRESET_LIGHTS + i].setBrightness(engine.program().slotUsed(i) ? 0.35f : 0.f);
		for (int i = 0; i < 4; i++)
			lights[LOAD_LIGHT + i].setBrightness(
				presetRow.mode() == static_cast<spacetime::PresetMode>(i + 1) ? 1.f : 0.f);
		RackMidiSink sink(this);
		engine.processMidiOutput(args.sampleTime, sink);

		int outputStage = clamp(engine.program().selectedStage(), 0, spacetime::kMaxStages - 1);
		outputs[SELECTED_V_OUTPUT].setVoltage(engine.table().voltage[outputStage]);
		outputs[SELECTED_TIME_OUTPUT].setVoltage(engine.table().time[outputStage] * 10.f);

		// Heads CV, polyphonic, heads 1-4 only (Peet, 2026-08-09) -- see the
		// OutputId comment for why this doesn't cover heads 5-8.
		outputs[POLY_OUTPUT].setChannels(4);
		for (int h = 0; h < 4; h++)
			outputs[POLY_OUTPUT].setVoltage(engine.headOut(h).cv, h);
		midiLight = std::fmax(0.f, midiLight - args.sampleTime * 8.f);
		clockLight = std::fmax(0.f, clockLight - args.sampleTime * 10.f);
		outLight = std::fmax(0.f, outLight - args.sampleTime * 4.f);
		lights[MIDI_IN_LIGHT].setBrightnessSmooth(midiLight, args.sampleTime);
		lights[MIDI_CLOCK_LIGHT].setBrightnessSmooth(clockLight, args.sampleTime);
		lights[MIDI_OUT_LIGHT].setBrightnessSmooth(outLight, args.sampleTime);
	}

	void syncRangeSelectors() {
		int selected = clamp(engine.program().selectedStage(), 0, engine.stageCount() - 1);
		const spacetime::ProgramWord& word = engine.table().program[selected];
		int ltdValue = word.limitedOctave();
		int trangeValue = word.timeRange();
		int ltdParam = clamp((int)std::round(params[LTD_SELECTOR_PARAM].getValue()), 0, 4);
		int trangeParam = clamp((int)std::round(params[TRANGE_SELECTOR_PARAM].getValue()), 0, 3);
		bool selectedChanged = !rangeSelectorsReady || selected != selectorStage;
		if (selectedChanged) {
			params[LTD_SELECTOR_PARAM].setValue((float)ltdValue);
			params[TRANGE_SELECTOR_PARAM].setValue((float)trangeValue);
			ltdParam = ltdValue;
			trangeParam = trangeValue;
		} else {
			if (ltdParam != lastLtdParam)
				applyOps(engine.program().emitLimited(ltdParam, engine.table(), opsBuffer, kOpsBufferLen));
			else if (ltdValue != lastLtdValue)
				params[LTD_SELECTOR_PARAM].setValue((float)ltdValue);
			if (trangeParam != lastTrangeParam)
				applyOps(engine.program().emitTimeRange(trangeParam, engine.table(), opsBuffer, kOpsBufferLen));
			else if (trangeValue != lastTrangeValue)
				params[TRANGE_SELECTOR_PARAM].setValue((float)trangeValue);
		}
		const spacetime::ProgramWord& updated = engine.table().program[selected];
		selectorStage = selected;
		lastLtdParam = clamp((int)std::round(params[LTD_SELECTOR_PARAM].getValue()), 0, 4);
		lastTrangeParam = clamp((int)std::round(params[TRANGE_SELECTOR_PARAM].getValue()), 0, 3);
		lastLtdValue = updated.limitedOctave();
		lastTrangeValue = updated.timeRange();
		rangeSelectorsReady = true;
	}

	// Shared scratch buffer for the panel-driven emit*() calls above -- sized
	// for the worst case (emitLimited, up to 2 ops/stage, bulk-armed across
	// all 64 stages), applied immediately within the same control tick via
	// applyEdit (same pattern CLEAR_PARAM already used before this file grew
	// to cover the rest of Program's gestures).
	static const int kOpsBufferLen = spacetime::kMaxStages * 2;
	spacetime::EditOp opsBuffer[kOpsBufferLen];

	void applyOps(int count) {
		for (int i = 0; i < count && i < kOpsBufferLen; i++)
			engine.applyEdit(opsBuffer[i]);
	}

	// Reads all 16 stage-bank slots (MetaModuleStageBankRegistry, EB3) and
	// arbitrates each of their 4 stages' voltage/time against this module's
	// own table -- see the bankShadow* member comment for why. A bank with
	// no bound Stage4 (or a duplicate) reads as invalid and is skipped
	// entirely; this module's table is authoritative regardless either way,
	// so nothing here is required for correctness, only for a bound Stage4's
	// slider motion to actually reach the table.
	void syncStageBanks() {
		int opCount = 0;
		for (int b = 0; b < 16; b++) {
			if (b * spacetime::kStagesPerBlock >= engine.table().count) {
				bankWasValid[b] = false;
				continue;
			}
			spacetime::BlockSegment seg;
			uint8_t requestedFocus = 0;
			uint32_t focusSequence = 0;
			bool valid = stageBankRegistry.readBank(instrumentId, b, seg,
				&requestedFocus, &focusSequence);
			if (!valid) {
				bankWasValid[b] = false;
				continue;
			}
			if (!bankWasValid[b]) {
				// Freshly bound: trust Stage4's current sliders as the new
				// baseline, matching plugging in a physical slider module
				// (its position IS the value, not something to reconcile
				// against table history) -- rather than guessing whether
				// the table's pre-existing value or the fresh module's
				// default slider position should win.
				for (int i = 0; i < 4; i++) {
					bankShadowVoltage[b][i] = seg.voltage[i];
					bankShadowTime[b][i] = seg.time[i];
				}
				bankWasValid[b] = true;
				bankFocusSequence[b] = focusSequence;
				continue;
			}
			if (focusSequence != bankFocusSequence[b]) {
				int selected = clamp((int)requestedFocus, 0, engine.stageCount() - 1);
				engine.program().setSelected(selected);
				params[INTERNAL_STAGE_PARAM].setValue((float)selected);
				bankFocusSequence[b] = focusSequence;
			}
			for (int i = 0; i < 4; i++) {
				int stage = b * spacetime::kStagesPerBlock + i;
				float localV = engine.table().voltage[stage];
				if (localV != bankShadowVoltage[b][i]) {
					// This module's own table moved since last sync (MIDI,
					// preset load, gesture) -- that wins. Stage4's slider
					// display just goes stale until physically touched,
					// same as HeadRemote's knobs under MIDI control.
					bankShadowVoltage[b][i] = localV;
				} else if (seg.voltage[i] != bankShadowVoltage[b][i] && opCount < kOpsBufferLen) {
					opsBuffer[opCount++] = spacetime::EditOp((uint8_t)stage, spacetime::Field::Voltage, seg.voltage[i]);
					bankShadowVoltage[b][i] = seg.voltage[i];
				}
				float localT = engine.table().time[stage];
				if (localT != bankShadowTime[b][i]) {
					bankShadowTime[b][i] = localT;
				} else if (seg.time[i] != bankShadowTime[b][i] && opCount < kOpsBufferLen) {
					opsBuffer[opCount++] = spacetime::EditOp((uint8_t)stage, spacetime::Field::Time, seg.time[i]);
					bankShadowTime[b][i] = seg.time[i];
				}
			}
		}
		applyOps(opCount);
	}

	// EB6 (METAMODULE_EXPANDER_BUS_PLAN.md): mirrors Program's VCV-side
	// convention exactly -- a bare '!' appended next to the field it
	// qualifies, no second warning language. On VCV, Program infers a broken
	// chain from a gap in the physically walked expander run (ChainAdapter.hpp
	// / dsp/Chain.hpp). This module has no positional chain to walk; the one
	// directly analogous, currently-real hazard is a second instance bound to
	// this same Instrument ID (the timing bus's own coreCount, already relied
	// on by publishTiming() and by TimingMonitor.cpp's identical idiom).
	//
	// This deliberately does NOT check MetaModuleStageBankRegistry /
	// MetaModuleHeadRegistry (EB3-EB5) for "missing" banks or heads: this
	// module currently holds its full 64-stage table and all 8 heads
	// internally and never defers to a Remote for them, so every one of
	// those 16+8 slots reads as unclaimed by design today, not as a fault.
	bool coreConflict() const {
		return timingBusRegistry.bus(instrumentId).coreCount.load(std::memory_order_acquire) != 1;
	}

	json_t* dataToJson() override {
		json_t* root = json_object();
		json_object_set_new(root, "key", json_integer(engine.program().scaleKey().key));
		json_object_set_new(root, "scale", json_integer(engine.program().scaleKey().scale));
		json_object_set_new(root, "slewFrac1", json_real(engine.globals().slewFrac1));
		json_object_set_new(root, "slewFrac2", json_real(engine.globals().slewFrac2));
		json_object_set_new(root, "slopeLaw", json_integer(engine.globals().slopeLaw));
		json_object_set_new(root, "addressScale", json_integer(engine.globals().addressScale));
		json_object_set_new(root, "instrumentId", json_integer(instrumentId));
		json_object_set_new(root, "moveStageSliders", json_boolean(engine.midi().moveStageSliders));
		json_object_set_new(root, "midiInput", midiInput.toJson());
		json_object_set_new(root, "midiOutput", midiOutput.toJson());

		json_t* voltage = json_array();
		json_t* time = json_array();
		json_t* words = json_array();
		json_t* flags = json_array();
		for (int stage = 0; stage < spacetime::kMaxStages; stage++) {
			json_array_append_new(voltage, json_real(engine.table().voltage[stage]));
			json_array_append_new(time, json_real(engine.table().time[stage]));
			json_array_append_new(words, json_integer(engine.table().program[stage].bits));
			json_t* row = json_array();
			for (int h = 0; h < spacetime::kMaxHeads; ++h)
				json_array_append_new(row, json_integer(engine.table().headFlags[stage][h]));
			json_array_append_new(flags, row);
		}
		json_object_set_new(root, "voltage", voltage);
		json_object_set_new(root, "time", time);
		json_object_set_new(root, "program", words);
		json_object_set_new(root, "headFlags", flags);

		json_t* presets = json_array();
		for (int slot = 0; slot < spacetime::kPresetSlots; slot++) {
			const spacetime::PresetSlot& source = engine.program().slot(slot);
			if (!source.used)
				continue;
			json_t* preset = json_object();
			json_object_set_new(preset, "slot", json_integer(slot));
			json_object_set_new(preset, "key", json_integer(source.scaleKey.key));
			json_object_set_new(preset, "scale", json_integer(source.scaleKey.scale));
			json_t* pv = json_array();
			json_t* pt = json_array();
			json_t* pw = json_array();
			json_t* pf = json_array();
			for (int stage = 0; stage < spacetime::kMaxStages; stage++) {
				json_array_append_new(pv, json_real(source.table.voltage[stage]));
				json_array_append_new(pt, json_real(source.table.time[stage]));
				json_array_append_new(pw, json_integer(source.table.program[stage].bits));
				json_t* row = json_array();
				for (int h = 0; h < spacetime::kMaxHeads; ++h)
					json_array_append_new(row, json_integer(source.table.headFlags[stage][h]));
				json_array_append_new(pf, row);
			}
			json_object_set_new(preset, "voltage", pv);
			json_object_set_new(preset, "time", pt);
			json_object_set_new(preset, "program", pw);
			json_object_set_new(preset, "headFlags", pf);
			json_array_append_new(presets, preset);
		}
		json_object_set_new(root, "presets", presets);

		json_t* heads = json_array();
		for (int h = 0; h < spacetime::kMaxHeads; h++) {
			const spacetime::HeadConfig& config = engine.headConfig(h);
			json_t* head = json_object();
			json_object_set_new(head, "continuous", json_boolean(config.continuous));
			json_object_set_new(head, "addrExt", json_boolean(config.addrExt));
			json_object_set_new(head, "address", json_real(config.addressKnob));
			json_object_set_new(head, "direction", json_integer(config.direction));
			json_object_set_new(head, "clockSource", json_integer(engine.headClockSource(h)));
			json_object_set_new(head, "clockDivision", json_integer(config.clkDivIndex));
			json_object_set_new(head, "timeAmount", json_real(config.timeCvAmount));
			json_object_set_new(head, "timeMultiplier", json_real(config.timeMultiplier));
			json_object_set_new(head, "loopMode", json_integer(config.loopMode));
			json_object_set_new(head, "followTransport", json_boolean(engine.headFollowsMidiTransport(h)));
			json_array_append_new(heads, head);
		}
		json_object_set_new(root, "heads", heads);

		json_t* lanes = json_array();
		for (int h = 0; h < spacetime::kMaxHeads; h++) {
			const spacetime::MidiOutLaneConfig& config = engine.midi().outLane[h];
			json_t* lane = json_object();
			json_object_set_new(lane, "mode", json_integer(config.mode));
			json_object_set_new(lane, "channel", json_integer(config.channel));
			json_object_set_new(lane, "gate", json_integer(config.gateSource));
			json_object_set_new(lane, "cc", json_integer(config.cc));
			json_array_append_new(lanes, lane);
		}
		json_object_set_new(root, "outLanes", lanes);
		return root;
	}

	void dataFromJson(json_t* root) override {
		json_t* value = nullptr;
		spacetime::ScaleKey scaleKey = engine.program().scaleKey();
		if ((value = json_object_get(root, "key"))) scaleKey.key = (uint8_t)clamp((int)json_integer_value(value), 0, 11);
		if ((value = json_object_get(root, "scale"))) scaleKey.scale = (uint8_t)clamp((int)json_integer_value(value), 0, 2);
		engine.program().setScaleKey(scaleKey);
		if ((value = json_object_get(root, "slewFrac1"))) engine.globals().slewFrac1 = (float)json_number_value(value);
		if ((value = json_object_get(root, "slewFrac2"))) engine.globals().slewFrac2 = (float)json_number_value(value);
		if ((value = json_object_get(root, "slopeLaw"))) engine.globals().slopeLaw = (uint8_t)json_integer_value(value);
		if ((value = json_object_get(root, "addressScale"))) engine.globals().addressScale = (uint8_t)json_integer_value(value);
		if ((value = json_object_get(root, "instrumentId"))) setInstrumentId((int)json_integer_value(value));
		if ((value = json_object_get(root, "moveStageSliders"))) engine.midi().moveStageSliders = json_boolean_value(value);
		if ((value = json_object_get(root, "midiInput"))) midiInput.fromJson(value);
		if ((value = json_object_get(root, "midiOutput"))) midiOutput.fromJson(value);
		loadTableArrays(root, engine.table());
		json_t* portableCount = json_object_get(root, "portableStageCount");
		if (portableCount) {
			int count = clamp((int)json_integer_value(portableCount), 4, spacetime::kMaxStages);
			int banks = spacetime::stageBanksFromCount(count);
			engine.setStageBanks(banks);
			params[STAGE_BANKS_PARAM].setValue((float)banks);
			loadPortableTableArrays(root, engine.table(), count);
		}

		json_t* presets = json_object_get(root, "presets");
		if (presets) {
			size_t index;
			json_t* preset;
			json_array_foreach(presets, index, preset) {
				json_t* slotValue = json_object_get(preset, "slot");
				if (!slotValue)
					continue;
				int slot = (int)json_integer_value(slotValue);
				if (slot < 0 || slot >= spacetime::kPresetSlots)
					continue;
				spacetime::PresetSlot target;
				target.used = true;
				target.table.count = spacetime::kMaxStages;
				if ((value = json_object_get(preset, "key"))) target.scaleKey.key = (uint8_t)clamp((int)json_integer_value(value), 0, 11);
				if ((value = json_object_get(preset, "scale"))) target.scaleKey.scale = (uint8_t)clamp((int)json_integer_value(value), 0, 2);
				loadTableArrays(preset, target.table);
				engine.program().setSlot(slot, target);
			}
		}

		json_t* heads = json_object_get(root, "heads");
		for (int h = 0; heads && h < spacetime::kMaxHeads; h++) {
			json_t* head = json_array_get(heads, h);
			if (!head)
				continue;
			spacetime::HeadConfig& config = engine.headConfig(h);
			if ((value = json_object_get(head, "continuous"))) config.continuous = json_boolean_value(value);
			if ((value = json_object_get(head, "addrExt"))) config.addrExt = json_boolean_value(value);
			if ((value = json_object_get(head, "address"))) config.addressKnob = clamp((float)json_number_value(value), 0.f, 10.f);
			if ((value = json_object_get(head, "direction"))) config.direction = (uint8_t)clamp((int)json_integer_value(value), 0, 4);
			if ((value = json_object_get(head, "clockSource"))) engine.setHeadClockSource(h, (int)json_integer_value(value));
			if ((value = json_object_get(head, "clockDivision"))) config.clkDivIndex = (uint8_t)clamp((int)json_integer_value(value), 0, 8);
			if ((value = json_object_get(head, "timeAmount"))) config.timeCvAmount = clamp((float)json_number_value(value), -1.f, 1.f);
			if ((value = json_object_get(head, "timeMultiplier"))) config.timeMultiplier = clamp((float)json_number_value(value), 0.5f, 4.f);
			if ((value = json_object_get(head, "loopMode"))) config.loopMode = (uint8_t)clamp((int)json_integer_value(value), 0, 2);
			if ((value = json_object_get(head, "followTransport"))) engine.setHeadFollowsMidiTransport(h, json_boolean_value(value));
		}

		json_t* lanes = json_object_get(root, "outLanes");
		for (int h = 0; lanes && h < spacetime::kMaxHeads; h++) {
			json_t* lane = json_array_get(lanes, h);
			if (!lane)
				continue;
			spacetime::MidiOutLaneConfig& config = engine.midi().outLane[h];
			if ((value = json_object_get(lane, "mode"))) config.mode = (uint8_t)clamp((int)json_integer_value(value), 0, 2);
			if ((value = json_object_get(lane, "channel"))) config.channel = (uint8_t)clamp((int)json_integer_value(value), 0, 15);
			if ((value = json_object_get(lane, "gate"))) config.gateSource = (uint8_t)clamp((int)json_integer_value(value), 0, 2);
			if ((value = json_object_get(lane, "cc"))) config.cc = (uint8_t)clamp((int)json_integer_value(value), 0, 127);
		}
	}

	static void loadTableArrays(json_t* root, spacetime::StageTable& table) {
		json_t* voltage = json_object_get(root, "voltage");
		json_t* time = json_object_get(root, "time");
		json_t* words = json_object_get(root, "program");
		json_t* flags = json_object_get(root, "headFlags");
		for (int stage = 0; stage < spacetime::kMaxStages; stage++) {
			json_t* value;
			if (voltage && (value = json_array_get(voltage, stage)))
				table.voltage[stage] = clamp((float)json_number_value(value), 0.f, 10.f);
			if (time && (value = json_array_get(time, stage)))
				table.time[stage] = clamp((float)json_number_value(value), 0.f, 1.f);
			if (words && (value = json_array_get(words, stage))) {
				uint32_t bits = (uint32_t)json_integer_value(value);
				if (bits < (1u << 20))
					table.program[stage].bits = bits;
			}
			json_t* row = flags ? json_array_get(flags, stage) : nullptr;
			if (row && json_is_array(row))
				for (int h = 0; h < spacetime::kMaxHeads; ++h) {
					json_t* flag = json_array_get(row, h);
					if (flag && json_is_integer(flag))
						table.headFlags[stage][h] = (uint8_t)(json_integer_value(flag) & 0x1f);
				}
		}
	}

	static void loadPortableTableArrays(json_t* root, spacetime::StageTable& table, int count) {
		json_t* voltage = json_object_get(root, "portableVoltage");
		json_t* time = json_object_get(root, "portableTime");
		json_t* words = json_object_get(root, "portableProgram");
		for (int stage = 0; stage < count; stage++) {
			json_t* value;
			if (voltage && (value = json_array_get(voltage, stage)))
				table.voltage[stage] = clamp((float)json_number_value(value), 0.f, 10.f);
			if (time && (value = json_array_get(time, stage)))
				table.time[stage] = clamp((float)json_number_value(value), 0.f, 1.f);
			if (words && (value = json_array_get(words, stage))) {
				uint32_t bits = (uint32_t)json_integer_value(value);
				if (bits < (1u << 20))
					table.program[stage].bits = bits;
			}
		}
	}

	void setInstrumentId(int next) {
		next = spacetime::clampInstrumentId(next);
		params[INSTRUMENT_PARAM].setValue((float)next);
		if (next == instrumentId)
			return;
		timingBusRegistry.unregisterCore(instrumentId, busToken);
		instrumentId = next;
		displayOwner = -1;
		++displayCancelSeq;
		patchedHeadsMask = 0;
		for (bool& active : prevDisplay) active = false;
		patchedHeadsMaskForUi.store(0, std::memory_order_relaxed);
		subsetFlagRowsForUi.store(0, std::memory_order_relaxed);
		ownsTimingBus = timingBusRegistry.registerCore(instrumentId, busToken);
	}

	void publishTiming() {
		spacetime::MetaModuleTimingBus& bus = timingBusRegistry.bus(instrumentId);
		if (!ownsTimingBus)
			ownsTimingBus = timingBusRegistry.tryClaimCore(instrumentId, busToken);
		if (!ownsTimingBus || bus.coreCount.load(std::memory_order_acquire) != 1)
			return;
		spacetime::TimingSnapshot snapshot;
		for (int h = 0; h < spacetime::kMaxHeads; h++) {
			snapshot.sourceEvents[h] = engine.sourceClockEvents(h);
			snapshot.stageEntries[h] = engine.stageEntries(h);
			snapshot.runState[h] = engine.headOut(h).runState;
			snapshot.stage[h] = engine.headOut(h).currentStage;
			snapshot.clockSource[h] = (uint8_t)engine.headClockSource(h);
			snapshot.clockDivision[h] = engine.headConfig(h).clkDivIndex;
		}
		bus.telemetry.publish(snapshot);

		// EB8 (METAMODULE_EXPANDER_BUS_PLAN.md): purely additive head-
		// relocation broadcast, gated by the exact same "sole owner" check
		// above rather than re-deriving it -- MetaModuleStageTableRegistry
		// and MetaModuleHeadMidiRegistry both deliberately have no ownership
		// CAS of their own (see their header comments) and rely on the
		// caller only publishing while it verifiably holds ownership, which
		// is precisely what the early-return above already guarantees.
		stageTableRegistry.publishTable(instrumentId, engine.table());
		stageTableRegistry.publishContext(instrumentId, engine.ext(), engine.globals(),
			engine.program().scaleKey(), (uint8_t)engine.program().selectedStage(),
			displayOwner >= 0 ? (uint8_t)displayOwner : 0xff, displayCancelSeq);

		spacetime::MetaModuleHeadMidiSnapshot midiSnapshot;
		midiSnapshot.midiClockSeq = engine.midi().midiClockSeq;
		midiSnapshot.midiStartSeq = engine.midi().midiStartSeq;
		midiSnapshot.midiStopSeq = engine.midi().midiStopSeq;
		midiSnapshot.midiContinueSeq = engine.midi().midiContinueSeq;
		for (int h = 0; h < spacetime::kMaxHeads; h++) {
			for (int c = 0; c < spacetime::kMidiHeadControls; c++) {
				midiSnapshot.headCcSeq[h][c] = engine.midi().headCcSeq[h][c];
				midiSnapshot.headCcValue[h][c] = engine.midi().headCcValue[h][c];
			}
		}
		headMidiRegistry.publishMidi(instrumentId, midiSnapshot);

		spacetime::MetaModuleMidiStatusSnapshot statusSnapshot;
		statusSnapshot.inSeq = midiInSeq;
		statusSnapshot.clkSeq = midiClkSeq;
		statusSnapshot.outSeq = midiOutSeq;
		statusSnapshot.controlChannel = (uint8_t)engine.midi().controlChannel;
		statusSnapshot.sliderChannel = (uint8_t)engine.midi().sliderChannel;
		statusSnapshot.lastStatus = engine.midi().lastStatus;
		statusSnapshot.lastChannel = engine.midi().lastChannel;
		statusSnapshot.lastNumber = engine.midi().lastNumber;
		statusSnapshot.lastValue = engine.midi().lastValue;
		statusSnapshot.lastRoute = engine.midi().lastRoute;
		midiStatusRegistry.publish(instrumentId, statusSnapshot);
	}

	size_t get_display_text(int lightId, std::span<char> text) override {
		if (lightId != INSTRUMENT_DISPLAY || text.empty())
			return 0;
		text[0] = spacetime::instrumentIdHex(instrumentId);
		return 1;
	}
};

struct SpaceTimeProgramWidget : ModuleWidget {
	Widget* headFlagWidgets[5][spacetime::kMaxHeads] = {};
	static constexpr float kRightShift = 10.16f;

	SpaceTimeProgramWidget(SpaceTimeProgram* module) {
		setModule(module);
		setPanel(createPanel(asset::plugin(pluginInstance, "res/Program.svg")));

		// Keep the original Program control grammar. Stage count and instrument
		// ID are the only MetaModule-specific values. Every spring switch is a
		// pair of momentary buttons so both directions can be hardware-bound.
		auto addModifierPair = [&](float x, float y, int field) {
			addParam(createParamCentered<LEDButton>(mm2px(Vec(x - 3.f, y)), module,
				SpaceTimeProgram::kModDownParams[field]));
			addParam(createParamCentered<LEDButton>(mm2px(Vec(x + 3.f, y)), module,
				SpaceTimeProgram::kModUpParams[field]));
		};
		constexpr float row1Y = 20.f;
		addParam(createParamCentered<RoundSmallBlackKnob>(mm2px(Vec(14.f, row1Y)), module, SpaceTimeProgram::STAGE_BANKS_PARAM));
		addParam(createParamCentered<LEDButton>(mm2px(Vec(27.f, row1Y)), module, SpaceTimeProgram::STAGE_SCROLL_DOWN_PARAM));
		addParam(createParamCentered<LEDButton>(mm2px(Vec(33.f, row1Y)), module, SpaceTimeProgram::STAGE_SCROLL_UP_PARAM));
		addParam(createParamCentered<LEDButton>(mm2px(Vec(43.f, row1Y)), module, SpaceTimeProgram::CLEAR_PARAM));
		addModifierPair(55.f, row1Y, 10);
		addModifierPair(67.f, row1Y, 11);
		addChild(createLightCentered<SmallLight<RedLight>>(mm2px(Vec(59.5f, 15.5f)), module, SpaceTimeProgram::PULSE1_LIGHT));
		addChild(createLightCentered<SmallLight<RedLight>>(mm2px(Vec(71.5f, 15.5f)), module, SpaceTimeProgram::PULSE2_LIGHT));

		static const float voltageX[5] = {7.f, 24.f, 41.f, 58.f, 75.f};
		for (int i = 0; i < 4; i++)
			addModifierPair(voltageX[i + 1], 42.f, i);
		addParam(createParamCentered<LEDButton>(mm2px(Vec(voltageX[0] - 3.f, 42.f)), module, SpaceTimeProgram::TIME_SYNC_DOWN_PARAM));
		addParam(createParamCentered<LEDButton>(mm2px(Vec(voltageX[0] + 3.f, 42.f)), module, SpaceTimeProgram::TIME_FREE_UP_PARAM));
		addChild(createLightCentered<SmallLight<RedLight>>(mm2px(Vec(voltageX[0] + 4.5f, 39.f)), module, SpaceTimeProgram::TIME_MODE_FREE_LIGHT));
		addChild(createLightCentered<SmallLight<RedLight>>(mm2px(Vec(voltageX[0] + 4.5f, 45.f)), module, SpaceTimeProgram::TIME_MODE_SYNC_LIGHT));
		addChild(createLightCentered<SmallLight<RedLight>>(mm2px(Vec(voltageX[1] + 4.5f, 42.f)), module, SpaceTimeProgram::QUANTIZE_LIGHT));
		addChild(createLightCentered<SmallLight<RedLight>>(mm2px(Vec(voltageX[2] + 4.5f, 40.f)), module, SpaceTimeProgram::SLEW1_LIGHT));
		addChild(createLightCentered<SmallLight<RedLight>>(mm2px(Vec(voltageX[2] + 4.5f, 44.f)), module, SpaceTimeProgram::SLEW2_LIGHT));
		addChild(createLightCentered<SmallLight<RedLight>>(mm2px(Vec(voltageX[3] + 4.5f, 39.f)), module, SpaceTimeProgram::RANGE_FULL_LIGHT));
		addChild(createLightCentered<SmallLight<RedLight>>(mm2px(Vec(voltageX[3] + 4.5f, 42.f)), module, SpaceTimeProgram::RANGE_HALF_LIGHT));
		addChild(createLightCentered<SmallLight<RedLight>>(mm2px(Vec(voltageX[3] + 4.5f, 45.f)), module, SpaceTimeProgram::RANGE_LTD_LIGHT));
		addChild(createLightCentered<SmallLight<RedLight>>(mm2px(Vec(voltageX[4] + 4.5f, 42.f)), module, SpaceTimeProgram::VSOURCE_LIGHT));

		for (int i = 0; i < 5; i++) {
			float x = 10.f + 11.f * i;
			addParam(createParamCentered<LEDButton>(mm2px(Vec(x, 58.f)), module, SpaceTimeProgram::LTD_PARAMS + i));
			addChild(createLightCentered<MediumLight<RedLight>>(mm2px(Vec(x, 58.f)), module, SpaceTimeProgram::LTD_LIGHTS + i));
		}
		addParam(createParamCentered<Trimpot>(mm2px(Vec(65.f, 58.f)), module,
			SpaceTimeProgram::LTD_SELECTOR_PARAM));

		static const int modeLights[5] = {SpaceTimeProgram::STOP_LIGHT, SpaceTimeProgram::SUSTAIN_LIGHT,
			SpaceTimeProgram::ENABLE_LIGHT, SpaceTimeProgram::FIRST_LIGHT, SpaceTimeProgram::LAST_LIGHT};
		for (int i = 0; i < 5; i++) {
			float x = 7.f + 16.f * i;
			addModifierPair(x, 76.f, 4 + i);
			addChild(createLightCentered<SmallLight<RedLight>>(mm2px(Vec(x + 4.2f, 72.f)), module, modeLights[i]));
			for (int h = 0; h < spacetime::kMaxHeads; ++h) {
				headFlagWidgets[i][h] = createLightCentered<SmallLight<RedGreenBlueLight>>(
					mm2px(Vec(x + 5.5f, 73.3f + 1.5f * h)), module,
					SpaceTimeProgram::HEAD_FLAG_LIGHTS + (i * spacetime::kMaxHeads + h) * 3);
				addChild(headFlagWidgets[i][h]);
			}
		}

		for (int i = 0; i < 4; i++) {
			float x = 13.f + 10.f * i;
			addParam(createParamCentered<LEDButton>(mm2px(Vec(x, 95.f)), module, SpaceTimeProgram::TRANGE_PARAMS + i));
			addChild(createLightCentered<MediumLight<RedLight>>(mm2px(Vec(x, 95.f)), module, SpaceTimeProgram::TRANGE_LIGHTS + i));
		}
		addParam(createParamCentered<Trimpot>(mm2px(Vec(52.f, 95.f)), module,
			SpaceTimeProgram::TRANGE_SELECTOR_PARAM));
		addModifierPair(64.f, 95.f, 9);
		addChild(createLightCentered<SmallLight<RedLight>>(mm2px(Vec(68.2f, 91.5f)), module, SpaceTimeProgram::TSOURCE_LIGHT));

		for (int i = 0; i < 12; i++) {
			float x = 5.5f + 6.3f * i;
			addParam(createParamCentered<LEDButton>(mm2px(Vec(x, 109.5f)), module, SpaceTimeProgram::PRESET_PARAMS + i));
			addChild(createLightCentered<MediumLight<RedLight>>(mm2px(Vec(x, 109.5f)), module, SpaceTimeProgram::PRESET_LIGHTS + i));
		}
		for (int i = 0; i < 4; i++) {
			float x = 14.f + 14.f * i;
			addParam(createParamCentered<LEDButton>(mm2px(Vec(x, 116.8f)), module, SpaceTimeProgram::LOAD_PARAM + i));
			addChild(createLightCentered<MediumLight<RedLight>>(mm2px(Vec(x, 116.8f)), module, SpaceTimeProgram::LOAD_LIGHT + i));
		}

		for (int i = 0; i < 4; i++)
			addInput(createInputCentered<PJ301MPort>(mm2px(Vec(84.f + kRightShift, 20.f + 9.5f * i)), module, SpaceTimeProgram::EXT_INPUTS + i));
		addParam(createParamCentered<CKSS>(mm2px(Vec(84.f + kRightShift, 67.f)), module, SpaceTimeProgram::PULSE_RETRIG_PARAM));
		addParam(createParamCentered<Trimpot>(mm2px(Vec(84.f + kRightShift, 79.5f)), module, SpaceTimeProgram::PULSE_TIME_PARAM));
		auto idDisplay = createWidget<MetaModule::VCVTextDisplay>(mm2px(Vec(74.5f + kRightShift, 91.f)));
		idDisplay->box.size = mm2px(Vec(8.f, 8.f));
		idDisplay->firstLightId = SpaceTimeProgram::INSTRUMENT_DISPLAY;
		idDisplay->font = "Default_14";
		idDisplay->color = Colors565::Black;
		addChild(idDisplay);
		addParam(createParamCentered<LEDButton>(mm2px(Vec(88.f + kRightShift, 92.f)), module,
			SpaceTimeProgram::INSTRUMENT_UP_PARAM));
		addParam(createParamCentered<LEDButton>(mm2px(Vec(88.f + kRightShift, 98.f)), module,
			SpaceTimeProgram::INSTRUMENT_DOWN_PARAM));
		addOutput(createOutputCentered<PJ301MPort>(mm2px(Vec(84.f + kRightShift, 112.5f)), module, SpaceTimeProgram::POLY_OUTPUT));

		addChild(createLightCentered<SmallLight<GreenLight>>(mm2px(Vec(87.5f, 101.f)), module, SpaceTimeProgram::MIDI_IN_LIGHT));
		addChild(createLightCentered<SmallLight<YellowLight>>(mm2px(Vec(93.5f, 101.f)), module, SpaceTimeProgram::MIDI_CLOCK_LIGHT));
		addChild(createLightCentered<SmallLight<RedLight>>(mm2px(Vec(98.5f, 101.f)), module, SpaceTimeProgram::MIDI_OUT_LIGHT));
	}

	void step() override {
		ModuleWidget::step();
		SpaceTimeProgram* module = getModule<SpaceTimeProgram>();
		uint8_t patched = module ? module->patchedHeadsMaskForUi.load(std::memory_order_relaxed) : 0;
		uint8_t subset = module ? module->subsetFlagRowsForUi.load(std::memory_order_relaxed) : 0;
		for (int f = 0; f < 5; ++f)
			for (int h = 0; h < spacetime::kMaxHeads; ++h)
				if (headFlagWidgets[f][h])
					headFlagWidgets[f][h]->setVisible((subset & (1u << f)) && (patched & (1u << h)));
	}

	void appendContextMenu(Menu* menu) override {
		SpaceTimeProgram* module = getModule<SpaceTimeProgram>();
		if (!module)
			return;
		menu->addChild(new MenuSeparator);
		menu->addChild(createSubmenuItem("Instrument ID", [=]() {
			// EB6: same '!' convention as the panel display, spelled out here
			// since the menu has room for the word rather than just the glyph.
			return std::string(1, spacetime::instrumentIdHex(module->instrumentId)) +
				(module->coreConflict() ? " (duplicate Program!)" : "");
		}, [=](Menu* ids) {
			for (int id = 0; id < spacetime::kInstrumentIdCount; id++)
				ids->addChild(createCheckMenuItem(std::string(1, spacetime::instrumentIdHex(id)), "",
					[=]() { return module->instrumentId == id; },
					[=]() { module->setInstrumentId(id); }));
		}));
		menu->addChild(createBoolPtrMenuItem("Move stage controls with CC", "", &module->engine.midi().moveStageSliders));
		menu->addChild(createMenuLabel("MIDI output per head"));
		static const char* modes[] = {"Off", "Notes", "CC 7-bit"};
		static const char* gates[] = {"Pulse 1", "Pulse 2", "ALL"};
		for (int h = 0; h < spacetime::kMaxHeads; h++) {
			menu->addChild(createSubmenuItem(string::f("Head %d", h + 1),
				[=]() { return modes[module->engine.midi().outLane[h].mode]; },
				[=](Menu* sub) {
					for (int mode = 0; mode < 3; mode++)
						sub->addChild(createCheckMenuItem(modes[mode], "",
							[=]() { return module->engine.midi().outLane[h].mode == mode; },
							[=]() { module->engine.midi().outLane[h].mode = (uint8_t)mode; }));
					sub->addChild(createSubmenuItem("Channel", [=]() {
						return string::f("%d", module->engine.midi().outLane[h].channel + 1);
					}, [=](Menu* channels) {
						for (int channel = 0; channel < 16; channel++)
							channels->addChild(createCheckMenuItem(string::f("%d", channel + 1), "",
								[=]() { return module->engine.midi().outLane[h].channel == channel; },
								[=]() { module->engine.midi().outLane[h].channel = (uint8_t)channel; }));
					}));
					sub->addChild(createSubmenuItem("Note gate source", [=]() {
						return gates[module->engine.midi().outLane[h].gateSource];
					}, [=](Menu* sources) {
						for (int source = 0; source < 3; source++)
							sources->addChild(createCheckMenuItem(gates[source], "",
								[=]() { return module->engine.midi().outLane[h].gateSource == source; },
								[=]() { module->engine.midi().outLane[h].gateSource = (uint8_t)source; }));
					}));
					sub->addChild(createSubmenuItem("CC number", [=]() {
						return string::f("%d", module->engine.midi().outLane[h].cc);
					}, [=](Menu* numbers) {
						for (int cc = 0; cc < 128; cc++)
							numbers->addChild(createCheckMenuItem(string::f("%d", cc), "",
								[=]() { return module->engine.midi().outLane[h].cc == cc; },
								[=]() { module->engine.midi().outLane[h].cc = (uint8_t)cc; }));
					}));
					sub->addChild(createCheckMenuItem("Follow MIDI transport", "",
						[=]() { return module->engine.headFollowsMidiTransport(h); },
						[=]() { module->engine.setHeadFollowsMidiTransport(h,
							!module->engine.headFollowsMidiTransport(h)); }));
				}));
		}
	}
};

} // namespace

Model* modelSpaceTimeProgram = createModel<SpaceTimeProgram, SpaceTimeProgramWidget>(spacetime::NativeProgramContract::slug);
