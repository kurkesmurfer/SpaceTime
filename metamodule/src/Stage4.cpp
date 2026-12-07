#include <rack.hpp>
#include <metamodule/VCVTextDisplay.hpp>

#include "TimingBus.hpp"
#include "RemoteBus.hpp"
#include "MMModuleContracts.hpp"
#include "NativeModuleContracts.hpp"
#include "Chain.hpp"
#include "StageAnnotation.hpp"
#include "InstrumentId.hpp"

#include <algorithm>
#include <cstdio>

using namespace rack;

extern Plugin* pluginInstance;

namespace {

// Portable MMStage4 viewer/editor. Program owns the table; this surface binds
// by Instrument ID and bank, publishes slider edits, and reads the authoritative
// table/context for annotations. The VCV twin uses the same contract and bus.
//
// No local mirror/shadow state is needed here the way MMHead needs one:
// there is exactly one legitimate writer to these two sliders on this
// module's own side (the physical/virtual knob itself), so there's nothing
// to arbitrate locally. The arbitration against Program's other writer
// (MIDI slider CC) happens on Program's side -- see Program.cpp's
// syncStageBanks().
struct SpaceTimeStage4 : Module {
	enum ParamId {
		ENUMS(VOLTAGE_PARAMS, 4),
		ENUMS(TIME_PARAMS, 4),
		INSTRUMENT_PARAM,
		BANK_PARAM,
		FOCUS_PARAM,
		PARAMS_LEN
	};
	static_assert((int)VOLTAGE_PARAMS == (int)spacetime::NativeStage4Contract::VOLTAGE_PARAMS, "Stage4 slider ParamId drift");
	static_assert((int)INSTRUMENT_PARAM == (int)spacetime::NativeStage4Contract::INSTRUMENT_PARAM, "Stage4 identity ParamId drift");
	static_assert((int)PARAMS_LEN == (int)spacetime::NativeStage4Contract::PARAMS_LEN, "Stage4 ParamId count drift");
	enum InputId { INPUTS_LEN };
	enum OutputId { OUTPUTS_LEN };
	enum LightId {
		LINK_LIGHT,
		ENUMS(PITCH_DISPLAYS, 4),
		ENUMS(TIME_DISPLAYS, 4),
		ENUMS(EDIT_LIGHTS, 4),
		ENUMS(HEAD_LIGHTS, 4 * 8 * 3),
		LIGHTS_LEN
	};

	enum class CoreLink { Waiting, Linked, Duplicate };

	dsp::ClockDivider controlDivider;
	spacetime::StageTable table;
	spacetime::ExtInputs ext;
	spacetime::Globals globals;
	spacetime::ScaleKey scaleKey;
	spacetime::TimingSnapshot timing;
	bool timingValid = false;

	uint32_t busToken = stageBankRegistry.makeToken();
	int instrumentId = 0;
	int bankIndex = 0;
	bool ownsBank = false;
	int selectedStage = -1;
	bool reflectionReady = false;
	float lastParamVoltage[4] = {};
	float lastParamTime[4] = {};
	float lastTableVoltage[4] = {};
	float lastTableTime[4] = {};
	int lastFocusParam = 0;
	uint32_t focusSequence = 0;

	uint32_t lastTableHeartbeat = 0;
	float staleTime = 1.f;
	CoreLink coreLink = CoreLink::Waiting;
	bool bankConflict = false;

	SpaceTimeStage4() {
		config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN, LIGHTS_LEN);
		configParam(INSTRUMENT_PARAM, 0.f, 15.f, 0.f, "Instrument ID", "", 0.f, 1.f, 1.f)->snapEnabled = true;
		configParam(BANK_PARAM, 0.f, 15.f, 0.f, "Bank index", "", 0.f, 1.f, 1.f)->snapEnabled = true;
		configParam(FOCUS_PARAM, 0.f, 3.f, 0.f, "Focused stage", "", 0.f, 1.f, 1.f)->snapEnabled = true;
		for (int s = 0; s < 4; s++) {
			configParam(VOLTAGE_PARAMS + s, 0.f, 10.f, 0.f, string::f("Stage %d voltage", s + 1), " V");
			configParam(TIME_PARAMS + s, 0.f, 1.f, 0.5f, string::f("Stage %d time (within range)", s + 1));
		}
		configLight(LINK_LIGHT, "Linked to Program, no conflicts");
		for (int s = 0; s < 4; s++) {
			configLight(EDIT_LIGHTS + s, string::f("Stage %d edit select", s + 1));
			for (int h = 0; h < 8; h++)
				configLight(HEAD_LIGHTS + (s * 8 + h) * 3,
					string::f("Stage %d head %d position", s + 1, h + 1));
		}
		controlDivider.setDivision(16);
		ownsBank = stageBankRegistry.registerBank(instrumentId, bankIndex, busToken);
	}

	~SpaceTimeStage4() override {
		stageBankRegistry.unregisterBank(instrumentId, bankIndex, busToken);
	}

	void process(const ProcessArgs& args) override {
		if (controlDivider.process())
			processControl(args.sampleTime * controlDivider.getDivision());
		lights[LINK_LIGHT].setBrightnessSmooth(
			coreLink == CoreLink::Linked && !bankConflict ? 1.f : 0.f, args.sampleTime);
		static const float headColors[8][3] = {
			{1.f, .2f, .2f}, {.2f, .8f, .2f}, {.2f, .4f, 1.f}, {1.f, .8f, 0.f},
			{.8f, .2f, .8f}, {.2f, .8f, .8f}, {1.f, .53f, .07f}, {.93f, .93f, .93f}};
		for (int s = 0; s < 4; s++) {
			int stage = bankIndex * spacetime::kStagesPerBlock + s;
			lights[EDIT_LIGHTS + s].setBrightnessSmooth(
				selectedStage == stage ? 1.f : 0.f, args.sampleTime);
			for (int h = 0; h < spacetime::kMaxHeads; h++) {
				float brightness = timingValid && timing.stage[h] == stage
					? (timing.runState[h] == spacetime::RUN_STOPPED ? 0.35f : 1.f) : 0.f;
				for (int c = 0; c < 3; c++)
					lights[HEAD_LIGHTS + (s * 8 + h) * 3 + c].setBrightnessSmooth(
						brightness * headColors[h][c], args.sampleTime);
			}
		}
	}

	void processControl(float dt) {
		int nextInstrument = spacetime::clampInstrumentId((int)std::round(params[INSTRUMENT_PARAM].getValue()));
		int nextBank = clamp((int)std::round(params[BANK_PARAM].getValue()), 0, 15);
		if (nextInstrument != instrumentId || nextBank != bankIndex)
			setBinding(nextInstrument, nextBank);

		bool coreValid = timingBusRegistry.bus(instrumentId).coreCount.load(std::memory_order_acquire) == 1;
		timingValid = coreValid && timingBusRegistry.bus(instrumentId).telemetry.read(timing);
		uint32_t heartbeat = stageTableRegistry.tableHeartbeat(instrumentId);
		if (heartbeat != lastTableHeartbeat) {
			lastTableHeartbeat = heartbeat;
			staleTime = 0.f;
		} else {
			staleTime += dt;
		}
		uint32_t coreCount = timingBusRegistry.bus(instrumentId).coreCount.load(std::memory_order_acquire);
		coreLink = coreCount > 1 ? CoreLink::Duplicate :
			(coreCount == 1 && staleTime < 0.25f ? CoreLink::Linked : CoreLink::Waiting);
		bankConflict = stageBankRegistry.bankLinkCount(instrumentId, bankIndex) > 1;

		bool tableValid = stageTableRegistry.readTable(instrumentId, coreValid, table);
		uint8_t selected = 0;
		bool contextValid = stageTableRegistry.readContext(
			instrumentId, coreValid, ext, globals, scaleKey, &selected);
		int focus = clamp((int)std::round(params[FOCUS_PARAM].getValue()), 0, 3);
		bool focusEdited = reflectionReady && focus != lastFocusParam;

		if (tableValid) {
			for (int s = 0; s < 4; s++) {
				int stage = bankIndex * spacetime::kStagesPerBlock + s;
				float authoritativeV = table.voltage[stage];
				float authoritativeT = table.time[stage];
				float currentV = params[VOLTAGE_PARAMS + s].getValue();
				float currentT = params[TIME_PARAMS + s].getValue();
				bool tableChanged = !reflectionReady ||
					authoritativeV != lastTableVoltage[s] ||
					authoritativeT != lastTableTime[s];
				if (tableChanged) {
					params[VOLTAGE_PARAMS + s].setValue(authoritativeV);
					params[TIME_PARAMS + s].setValue(authoritativeT);
				} else if (currentV != lastParamVoltage[s] || currentT != lastParamTime[s]) {
					focus = s;
					params[FOCUS_PARAM].setValue((float)s);
					focusEdited = true;
				}
				lastTableVoltage[s] = authoritativeV;
				lastTableTime[s] = authoritativeT;
				lastParamVoltage[s] = params[VOLTAGE_PARAMS + s].getValue();
				lastParamTime[s] = params[TIME_PARAMS + s].getValue();
			}
			reflectionReady = true;
		}

		if (focusEdited) {
			selectedStage = bankIndex * spacetime::kStagesPerBlock + focus;
			focusSequence++;
		} else if (contextValid) {
			selectedStage = clamp((int)selected, 0, spacetime::kMaxStages - 1);
			int localStage = selectedStage - bankIndex * spacetime::kStagesPerBlock;
			if (localStage >= 0 && localStage < spacetime::kStagesPerBlock) {
				params[FOCUS_PARAM].setValue((float)localStage);
				focus = localStage;
			}
		} else {
			selectedStage = -1;
		}
		lastFocusParam = focus;

		spacetime::BlockSegment segment;
		for (int s = 0; s < 4; s++) {
			segment.voltage[s] = params[VOLTAGE_PARAMS + s].getValue();
			segment.time[s] = params[TIME_PARAMS + s].getValue();
			int stage = bankIndex * spacetime::kStagesPerBlock + s;
			segment.program[s] = stage < table.count ? table.program[stage] : spacetime::ProgramWord();
			for (int h = 0; h < spacetime::kMaxHeads; ++h)
				segment.headFlags[s][h] = stage < table.count ? table.headFlags[stage][h] : 0;
		}
		if (!ownsBank)
			ownsBank = stageBankRegistry.tryClaimBank(instrumentId, bankIndex, busToken);
		bool activeBank = bankIndex * spacetime::kStagesPerBlock < table.count;
		if (activeBank && ownsBank && stageBankRegistry.bankLinkCount(instrumentId, bankIndex) == 1)
			stageBankRegistry.publishBank(instrumentId, bankIndex, segment,
				(uint8_t)(bankIndex * spacetime::kStagesPerBlock + focus), focusSequence);
	}

	void setBinding(int nextInstrument, int nextBank) {
		stageBankRegistry.unregisterBank(instrumentId, bankIndex, busToken);
		instrumentId = nextInstrument;
		bankIndex = nextBank;
		ownsBank = stageBankRegistry.registerBank(instrumentId, bankIndex, busToken);
		table = spacetime::StageTable();
		lastTableHeartbeat = 0;
		staleTime = 1.f;
		coreLink = CoreLink::Waiting;
		selectedStage = -1;
		reflectionReady = false;
	}

	void dataFromJson(json_t* root) override {
		json_t* value = json_object_get(root, "mmInstrumentId");
		int nextInstrument = value ? spacetime::clampInstrumentId((int)json_integer_value(value)) : 0;
		value = json_object_get(root, "mmBankIndex");
		int nextBank = value ? clamp((int)json_integer_value(value), 0, 15) : 0;
		params[INSTRUMENT_PARAM].setValue((float)nextInstrument);
		params[BANK_PARAM].setValue((float)nextBank);
		setBinding(nextInstrument, nextBank);
	}

	size_t get_display_text(int lightId, std::span<char> text) override {
		if (text.empty())
			return 0;
		if (lightId >= PITCH_DISPLAYS && lightId < PITCH_DISPLAYS + 4)
			return copyAnnotationText(lightId - PITCH_DISPLAYS, true, text);
		if (lightId >= TIME_DISPLAYS && lightId < TIME_DISPLAYS + 4)
			return copyAnnotationText(lightId - TIME_DISPLAYS, false, text);
		return 0;
	}

	size_t copyAnnotationText(int localStage, bool pitch, std::span<char> text) {
		int stage = bankIndex * spacetime::kStagesPerBlock + localStage;
		std::string value = "--";
		if (coreLink == CoreLink::Linked && stage < table.count) {
			spacetime::StageAnnotation annotation = spacetime::makeStageAnnotation(
				table.voltage[stage], table.time[stage], table.program[stage], scaleKey, true);
			if (pitch) {
				value = annotation.pitch == "EXT CV" ? "EXT" : annotation.pitch;
			}
			else {
				value = annotation.duration == "EXT TIME" ? "EXT" : annotation.duration;
				value.erase(std::remove(value.begin(), value.end(), ' '), value.end());
			}
		}
		size_t copyLength = std::min(text.size(), value.size());
		std::copy(value.begin(), value.begin() + copyLength, text.begin());
		return copyLength;
	}
};

struct SpaceTimeStage4Widget : ModuleWidget {
	SpaceTimeStage4Widget(SpaceTimeStage4* module) {
		setModule(module);
		setPanel(createPanel(asset::plugin(pluginInstance, "res/Stage4.svg")));

		static const float colX[4] = {9.4f, 20.4f, 31.4f, 42.4f};
		for (int s = 0; s < 4; s++) {
			addParam(createParamCentered<VCVSlider>(mm2px(Vec(colX[s], 33.f)), module, SpaceTimeStage4::VOLTAGE_PARAMS + s));
			auto pitch = createWidget<MetaModule::VCVTextDisplay>(mm2px(Vec(colX[s] - 5.2f, 47.0f)));
			pitch->box.size = mm2px(Vec(10.4f, 6.f));
			pitch->firstLightId = SpaceTimeStage4::PITCH_DISPLAYS + s;
			pitch->font = "Default_10";
			pitch->color = Colors565::Black;
			addChild(pitch);

			auto time = createWidget<MetaModule::VCVTextDisplay>(mm2px(Vec(colX[s] - 5.2f, 78.2f)));
			time->box.size = mm2px(Vec(10.4f, 6.f));
			time->firstLightId = SpaceTimeStage4::TIME_DISPLAYS + s;
			time->font = "Default_10";
			time->color = Colors565::Black;
			addChild(time);

			addParam(createParamCentered<VCVSlider>(mm2px(Vec(colX[s], 97.25f)), module, SpaceTimeStage4::TIME_PARAMS + s));
			addChild(createLightCentered<SmallLight<RedLight>>(
				mm2px(Vec(colX[s] - 4.2f, 62.5f)), module, SpaceTimeStage4::EDIT_LIGHTS + s));
			for (int h = 0; h < 8; h++) {
				float dx = (h % 4 - 1.5f) * 1.75f;
				float dy = h < 4 ? 0.f : 2.7f;
				addChild(createLightCentered<SmallLight<RedGreenBlueLight>>(
					mm2px(Vec(colX[s] + dx, 62.5f + dy)), module,
					SpaceTimeStage4::HEAD_LIGHTS + s * 8 * 3 + h * 3));
			}
		}

		addChild(createLightCentered<SmallLight<GreenLight>>(mm2px(Vec(47.f, 8.5f)), module, SpaceTimeStage4::LINK_LIGHT));
	}

	void appendContextMenu(Menu* menu) override {
		SpaceTimeStage4* module = getModule<SpaceTimeStage4>();
		if (!module)
			return;
		menu->addChild(new MenuSeparator);
		menu->addChild(createSubmenuItem("Instrument ID", [=]() {
			return std::string(1, spacetime::instrumentIdHex(module->instrumentId)) +
				(module->bankConflict ? " (duplicate bank!)" : "");
		}, [=](Menu* ids) {
			for (int id = 0; id < spacetime::kInstrumentIdCount; id++)
				ids->addChild(createCheckMenuItem(std::string(1, spacetime::instrumentIdHex(id)), "",
					[=]() { return module->instrumentId == id; },
					[=]() {
						module->params[SpaceTimeStage4::INSTRUMENT_PARAM].setValue((float)id);
						module->setBinding(id, module->bankIndex);
					}));
		}));
		menu->addChild(createSubmenuItem("Bank index", [=]() {
			return string::f("%d (stages %d-%d)", module->bankIndex + 1,
				module->bankIndex * 4 + 1, module->bankIndex * 4 + 4);
		}, [=](Menu* banks) {
			for (int b = 0; b < 16; b++)
				banks->addChild(createCheckMenuItem(string::f("%d (stages %d-%d)", b + 1, b * 4 + 1, b * 4 + 4), "",
					[=]() { return module->bankIndex == b; },
					[=]() {
						module->params[SpaceTimeStage4::BANK_PARAM].setValue((float)b);
						module->setBinding(module->instrumentId, b);
					}));
		}));
	}
};

} // namespace

Model* modelSpaceTimeStage4 = createModel<SpaceTimeStage4, SpaceTimeStage4Widget>(spacetime::NativeStage4Contract::slug);
