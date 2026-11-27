#include "plugin.hpp"
#include "paneltheme.hpp"
#include "spacetime_widgets.hpp"
#include "ChainAdapter.hpp"
#include "ProgramLogic.hpp"  // SliderTakeover
#include "StageAnnotation.hpp"
#include "NativeModuleContracts.hpp"

// ============================================================================
// STAGE4 — WP7 integrated.
// Owns its 4 stages' program words and slider values (spec rev 4: blocks own
// their data). Edited remotely via edit-ops from PROGRAM; relays the chain
// messages in both directions; shows the edit-select LED and the head
// position dots.
//
// All positions in mm; MUST match res/Stage4.svg.
// ============================================================================

namespace Layout4 {
constexpr float COL_X0 = 9.4f, COL_PITCH = 11.f;
constexpr float VSLIDER_Y = 33.f;
constexpr float ANNOTATION_Y = 47.8f;
constexpr float DOTS_Y0 = 62.5f;
constexpr float INTERVAL_HEADING_Y = 74.5f;
constexpr float DURATION_Y = 80.5f;
constexpr float TSLIDER_Y = 97.25f;
constexpr float STAGE_LABEL_Y = 114.5f;
// Keep the scale legends halfway between the grouping borders and the
// outer slider columns, so the border strokes cannot run through the text.
constexpr float LEFT_X = 6.2f;
constexpr float RIGHT_X = 45.1f;
} // namespace Layout4

struct Stage4 : Module {
	enum ParamId {
		ENUMS(VOLTAGE_PARAMS, 4),
		ENUMS(TIME_PARAMS, 4),
		PARAMS_LEN
	};
	enum InputId {
		INPUTS_LEN
	};
	enum OutputId {
		OUTPUTS_LEN
	};
	enum LightId {
		ENUMS(EDIT_LIGHTS, 4),
		ENUMS(HEAD_LIGHTS, 4 * 8 * 3),
		LIGHTS_LEN
	};

	// Owned per-stage state (persisted)
	spacetime::ProgramWord program[4];
	uint8_t headFlags[4][spacetime::kMaxHeads] = {};
	spacetime::SliderTakeover takeV[4], takeT[4];

	// Expander plumbing (buffers owned here, allocated with the module)
	spacetime::MessagePort<spacetime::BlockToAnchorMsg> rightPort;   // table from the next block
	spacetime::MessagePort<spacetime::AnchorToBlocksMsg> leftPort;   // ops/status from the anchor side

	uint32_t lastSeq = 0;
	uint32_t lastSeenSeq = 0;
	uint8_t lastSeenOps = 0;
	uint8_t lastAppliedOps = 0;
	uint8_t lastOpStage = 0;
	uint8_t lastOpField = 0;
	float lastOpValue = 0.f;
	spacetime::ScaleKey scaleKey;
	uint8_t portableInstrumentId = 0;
	uint8_t portableBankIndex = 0;
	bool musicalContextValid = false;
	dsp::ClockDivider divider;

	Stage4() {
		config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN, LIGHTS_LEN);
		for (int s = 0; s < 4; s++) {
			configParam(VOLTAGE_PARAMS + s, 0.f, 10.f, 0.f,
				string::f("Stage %d voltage", s + 1), " V");
			configParam(TIME_PARAMS + s, 0.f, 1.f, 0.5f,
				string::f("Stage %d time (within range)", s + 1));
			configLight(EDIT_LIGHTS + s, string::f("Stage %d edit select", s + 1));
			for (int h = 0; h < 8; h++)
				configLight(HEAD_LIGHTS + (s * 8 + h) * 3,
					string::f("Stage %d head %d position", s + 1, h + 1));
		}
		rightPort.attach(rightExpander);
		leftPort.attach(leftExpander);
		divider.setDivision(16);
	}

	void onReset() override {
		for (int s = 0; s < 4; s++) {
			program[s] = spacetime::ProgramWord();
			for (int h = 0; h < spacetime::kMaxHeads; ++h) headFlags[s][h] = 0;
			takeV[s].release();
			takeT[s].release();
		}
	}

	float effVoltage(int s) { return takeV[s].value(params[VOLTAGE_PARAMS + s].getValue()); }
	float effTime(int s) { return takeT[s].value(params[TIME_PARAMS + s].getValue()); }

	void process(const ProcessArgs& args) override {
		if (!divider.process())
			return;
		float dt = args.sampleTime * divider.getDivision();
		using namespace spacetime;

		bool leftIsChain = leftModelIs(this, modelStage4, modelProgram, modelGlueLeft);
		bool rightIsBlock = rightModelIs(this, modelStage4, modelGlueRight);

		// ---- Consume the anchor-side message (ops, selection, statuses)
		const AnchorToBlocksMsg* am = leftPort.consume(leftExpander);
		bool amValid = leftIsChain && am->valid;
		int blockIndex = amValid ? am->hopIndex : 0;
		musicalContextValid = amValid;
		if (amValid)
			scaleKey = am->scaleKey;
		if (amValid) {
			portableInstrumentId = am->instrumentId;
			portableBankIndex = (uint8_t)blockIndex;
		}

		if (amValid && am->seq != lastSeq) {
			lastSeq = am->seq;
			uint8_t appliedNow = 0;
			if (am->opCount > 0) {
				lastSeenSeq = am->seq;
				lastSeenOps = am->opCount;
				lastAppliedOps = 0;
			}
			for (int i = 0; i < am->opCount && i < kMaxOpsPerTick; i++) {
				const EditOp& op = am->ops[i];
				if (i == 0) {
					lastOpStage = op.stageIndex;
					lastOpField = (uint8_t)op.field;
					lastOpValue = op.value;
				}
				if (!opTargetsBlock(op, blockIndex))
					continue;
				int local = op.stageIndex - blockIndex * kStagesPerBlock;
				if (local < 0 || local >= 4 || !std::isfinite(op.value))
					continue;
				if (op.field == Field::Voltage) {
					if (op.value >= kVoltageMin && op.value <= kVoltageMax) {
						if (op.flags & EDIT_OP_MOVE_SLIDER) {
							params[VOLTAGE_PARAMS + local].setValue(op.value);
							takeV[local].release();
						}
						else {
							takeV[local].engage(op.value, params[VOLTAGE_PARAMS + local].getValue());
						}
						appliedNow++;
					}
				}
				else if (op.field == Field::Time) {
					if (op.value >= kTimeSliderMin && op.value <= kTimeSliderMax) {
						if (op.flags & EDIT_OP_MOVE_SLIDER) {
							params[TIME_PARAMS + local].setValue(op.value);
							takeT[local].release();
						}
						else {
							takeT[local].engage(op.value, params[TIME_PARAMS + local].getValue());
						}
						appliedNow++;
					}
				}
				else if (op.value >= 0.f && op.value == std::floor(op.value)) {
					if (op.targetHeadMask) {
						uint8_t bit = headFlagBit(op.field);
						if (bit && op.value <= 1.f) {
							for (int h = 0; h < kMaxHeads; ++h) if (op.targetHeadMask & (1u << h)) {
								if (op.value > 0.5f) headFlags[local][h] |= bit;
								else headFlags[local][h] &= (uint8_t)~bit;
							}
							appliedNow++;
						}
					}
					else if (op.field == Field::ClearWord) {
						if (setProgramField(program[local], op.field, (uint32_t)op.value)) {
							for (int h = 0; h < kMaxHeads; ++h) headFlags[local][h] = 0;
							appliedNow++;
						}
					}
					else if (setProgramField(program[local], op.field, (uint32_t)op.value))
						appliedNow++;
				}
			}
			if (am->opCount > 0)
				lastAppliedOps = appliedNow;
		}

		// ---- Relay the anchor message rightward (next block dedups by seq)
		if (rightIsBlock) {
			AnchorToBlocksMsg* out = rightNeighborProducer<AnchorToBlocksMsg>(
				this, modelStage4, modelGlueRight);
			if (out) {
				if (amValid)
					blockRelayRight(*am, *out);
				else
					out->valid = false;
				flipRightNeighbor(this);
			}
		}

		// ---- Build and send the leftward table (own segment + sub-chain)
		if (leftIsChain) {
			BlockToAnchorMsg* out = leftNeighborProducer<BlockToAnchorMsg>(
				this, modelStage4, modelProgram, modelGlueLeft);
			if (out) {
				BlockSegment seg;
				for (int s = 0; s < 4; s++) {
					seg.voltage[s] = effVoltage(s);
					seg.time[s] = effTime(s);
					seg.program[s] = program[s];
					for (int h = 0; h < kMaxHeads; ++h) seg.headFlags[s][h] = headFlags[s][h];
				}
				const BlockToAnchorMsg* rm = rightPort.consume(rightExpander);
				const StageTable* fromRight =
					(rightIsBlock && rm->valid) ? &rm->table : NULL;
				blockRelayLeft(seg, fromRight, *out);
				flipLeftNeighbor(this);
			}
		}

		// ---- LEDs
		for (int s = 0; s < 4; s++) {
			bool sel = amValid &&
				(int)am->selectedStage == blockIndex * kStagesPerBlock + s;
			lights[EDIT_LIGHTS + s].setBrightnessSmooth(sel ? 1.f : 0.f, dt);
			// Head position dots: repaint from the merged statuses.
			for (int h = 0; h < 8; h++) {
				float b = 0.f;
				if (amValid) {
					for (int i = 0; i < am->headCount && i < kMaxHeads; i++) {
						const HeadStatus& st = am->status[i];
						if (st.headId == h &&
						    (int)st.currentStage == blockIndex * kStagesPerBlock + s)
							b = (st.runState == RUN_STOPPED) ? 0.35f : 1.f;
					}
				}
				setHeadDot(this, HEAD_LIGHTS + (s * 8 + h) * 3, h, b, dt);
			}
		}
	}

	json_t* dataToJson() override {
		json_t* root = json_object();
		json_t* words = json_array();
		for (int s = 0; s < 4; s++)
			json_array_append_new(words, json_integer((json_int_t)program[s].bits));
		json_object_set_new(root, "program", words);
		json_t* privateFlags = json_array();
		for (int s = 0; s < 4; ++s) {
			json_t* row = json_array();
			for (int h = 0; h < spacetime::kMaxHeads; ++h) json_array_append_new(row, json_integer(headFlags[s][h]));
			json_array_append_new(privateFlags, row);
		}
		json_object_set_new(root, "headFlags", privateFlags);

		json_t* take = json_array();
		for (int s = 0; s < 4; s++) {
			json_t* pair = json_object();
			json_object_set_new(pair, "vStored", json_real(takeV[s].stored));
			json_object_set_new(pair, "vActive", json_boolean(takeV[s].active));
			json_object_set_new(pair, "vSide", json_integer(takeV[s].side));
			json_object_set_new(pair, "tStored", json_real(takeT[s].stored));
			json_object_set_new(pair, "tActive", json_boolean(takeT[s].active));
			json_object_set_new(pair, "tSide", json_integer(takeT[s].side));
			json_array_append_new(take, pair);
		}
		json_object_set_new(root, "takeover", take);
		json_object_set_new(root, "mmInstrumentId", json_integer(portableInstrumentId));
		json_object_set_new(root, "mmBankIndex", json_integer(portableBankIndex));
		return root;
	}

	void dataFromJson(json_t* root) override {
		json_t* privateFlags = json_object_get(root, "headFlags");
		if (privateFlags && json_is_array(privateFlags)) for (int s = 0; s < 4; ++s) {
			json_t* row = json_array_get(privateFlags, s);
			if (!row || !json_is_array(row)) continue;
			for (int h = 0; h < spacetime::kMaxHeads; ++h) {
				json_t* value = json_array_get(row, h);
				if (value && json_is_integer(value)) headFlags[s][h] = (uint8_t)(json_integer_value(value) & 0x1f);
			}
		}
		json_t* words = json_object_get(root, "program");
		if (words) {
			for (int s = 0; s < 4; s++) {
				json_t* w = json_array_get(words, s);
				if (w) {
					uint32_t bits = (uint32_t)json_integer_value(w);
					if (bits < (1u << 20))
						program[s].bits = bits;
				}
			}
		}
		json_t* take = json_object_get(root, "takeover");
		if (take) {
			for (int s = 0; s < 4; s++) {
				json_t* pair = json_array_get(take, s);
				if (!pair)
					continue;
				json_t* j;
				if ((j = json_object_get(pair, "vStored"))) takeV[s].stored = (float)json_real_value(j);
				if ((j = json_object_get(pair, "vActive"))) takeV[s].active = json_boolean_value(j);
				if ((j = json_object_get(pair, "vSide"))) takeV[s].side = (int)json_integer_value(j);
				if ((j = json_object_get(pair, "tStored"))) takeT[s].stored = (float)json_real_value(j);
				if ((j = json_object_get(pair, "tActive"))) takeT[s].active = json_boolean_value(j);
				if ((j = json_object_get(pair, "tSide"))) takeT[s].side = (int)json_integer_value(j);
			}
		}
	}
};

#ifndef METAMODULE
struct StageAnnotation : Widget {
	Stage4* module = NULL;
	int stage = 0;

	void drawLayer(const DrawArgs& args, int layer) override {
		if (layer != 1)
			return;
		auto pitchFont = spacetime::fontLabelBold();
		auto detailFont = spacetime::fontLabelSemiBold();
		if (!pitchFont || !pitchFont->handle || !detailFont || !detailFont->handle)
			return;

		spacetime::StageAnnotation annotation;
		annotation.pitch = "--";
		annotation.duration = "--";
		if (module) {
			const spacetime::ProgramWord& word = module->program[stage];
			annotation = spacetime::makeStageAnnotation(
				module->effVoltage(stage), module->effTime(stage), word,
				module->scaleKey, module->musicalContextValid);
		}

		bool dark = spacetime::useDarkPanels();
		NVGcolor primary = dark ? spacetime::colorLabelPrimary()
		                           : spacetime::colorLabelPrimaryLight();
		NVGcolor secondary = dark ? spacetime::colorLabelCV()
		                             : spacetime::colorLabelCVLight();
		nvgTextAlign(args.vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
		nvgTextLetterSpacing(args.vg, 0.f);
		nvgFillColor(args.vg, primary);
		nvgFontFaceId(args.vg, pitchFont->handle);
		nvgFontSize(args.vg, 9.f);
		nvgText(args.vg, box.size.x / 2.f, mm2px(2.2f), annotation.pitch.c_str(), NULL);
		if (!annotation.cents.empty()) {
			nvgFillColor(args.vg, secondary);
			nvgFontFaceId(args.vg, detailFont->handle);
			nvgFontSize(args.vg, 6.f);
			nvgText(args.vg, box.size.x / 2.f, mm2px(4.8f), annotation.cents.c_str(), NULL);
		}
		float durationY = mm2px(Layout4::DURATION_Y - Layout4::ANNOTATION_Y);
		if (module && module->program[stage].timeSync()) {
			int division = (int)spacetime::timeDivisionIndex(module->effTime(stage));
			float cx = box.size.x * 0.27f;
			float cy = durationY;
			float headX = cx - mm2px(0.8f);
			float headY = cy + mm2px(0.3f);
			bool hollow = division <= 3;
			nvgBeginPath(args.vg);
			nvgEllipse(args.vg, headX, headY, mm2px(1.15f), mm2px(0.68f));
			if (hollow) {
				nvgStrokeColor(args.vg, secondary);
				nvgStrokeWidth(args.vg, mm2px(0.35f));
				nvgStroke(args.vg);
			}
			else {
				nvgFillColor(args.vg, secondary);
				nvgFill(args.vg);
			}
			if (division >= 3) {
				float stemX = headX + mm2px(1.05f);
				float topY = cy - mm2px(2.7f);
				nvgBeginPath(args.vg);
				nvgMoveTo(args.vg, stemX, headY);
				nvgLineTo(args.vg, stemX, topY);
				nvgStrokeColor(args.vg, secondary);
				nvgStrokeWidth(args.vg, mm2px(0.35f));
				nvgStroke(args.vg);
				int flags = division > 4 ? division - 4 : 0;
				for (int i = 0; i < flags; ++i) {
					float fy = topY + mm2px(0.35f * i);
					nvgBeginPath(args.vg);
					nvgMoveTo(args.vg, stemX, fy);
					nvgBezierTo(args.vg, stemX + mm2px(1.3f), fy + mm2px(0.4f),
						stemX + mm2px(1.1f), fy + mm2px(1.3f), stemX + mm2px(0.55f), fy + mm2px(1.7f));
					nvgStrokeColor(args.vg, secondary);
					nvgStrokeWidth(args.vg, mm2px(0.35f));
					nvgStroke(args.vg);
				}
			}
			nvgFillColor(args.vg, secondary);
			nvgFontFaceId(args.vg, pitchFont->handle);
			nvgFontSize(args.vg, 7.f);
			nvgTextAlign(args.vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
			nvgText(args.vg, box.size.x * 0.52f, durationY, annotation.duration.c_str(), NULL);
		}
		else {
			nvgFillColor(args.vg, secondary);
			nvgFontFaceId(args.vg, pitchFont->handle);
			nvgFontSize(args.vg, 9.f);
			nvgText(args.vg, box.size.x / 2.f, durationY, annotation.duration.c_str(), NULL);
		}
	}
};
#endif

struct Stage4Widget : ModuleWidget {
	Stage4Widget(Stage4* module) {
		using namespace Layout4;
		setModule(module);
		setPanel(spacetime::createThemedPanel(
			asset::plugin(pluginInstance, "res/Stage4-light.svg"),
			asset::plugin(pluginInstance, "res/Stage4.svg")));

#ifndef METAMODULE
		spacetime::addHeaderLockup(this, 50.8f, "Stage4", 18.40f);
		spacetime::addSubtitle(this, 25.4f, 10.2f, "STAGE BLOCK");
		spacetime::addSectionHeading(this, 25.4f, 15.8f, "OUTPUT VOLTAGE");
		spacetime::addMicroLabel(this, 25.4f, 69.5f, "EDIT / HEADS");
		spacetime::addSectionHeading(this, 25.4f, INTERVAL_HEADING_Y, "INTERVAL TIME");
		{
			static const char* quart[4] = {"D", "C", "B", "A"};
			for (int i = 0; i < 4; i++) {
				spacetime::addMicroLabel(this, LEFT_X, 22.5f + 6.f * i, quart[i]);
				spacetime::addMicroLabel(this, LEFT_X, 86.75f + 6.f * i, quart[i]);
			}
		}
		spacetime::addMicroLabel(this, RIGHT_X, 21.f, "10");
		spacetime::addMicroLabel(this, RIGHT_X, 45.f, "0");
		spacetime::addMicroLabel(this, RIGHT_X, 85.25f, "30");
		spacetime::addMicroLabel(this, RIGHT_X, 109.25f, "2");
		for (int s = 0; s < 4; s++)
			spacetime::addKnobLabel(this, COL_X0 + COL_PITCH * s, STAGE_LABEL_Y,
				string::f("%d", s + 1));
		spacetime::addManufacturerWordmark(this, 50.8f);
#endif

		for (int s = 0; s < 4; s++) {
			float x = COL_X0 + COL_PITCH * s;
			addParam(createParamCentered<VCVSlider>(mm2px(Vec(x, VSLIDER_Y)), module, Stage4::VOLTAGE_PARAMS + s));
			addParam(createParamCentered<VCVSlider>(mm2px(Vec(x, TSLIDER_Y)), module, Stage4::TIME_PARAMS + s));
			spacetime::addStageLedCluster(this, module, x, DOTS_Y0,
				Stage4::EDIT_LIGHTS + s, Stage4::HEAD_LIGHTS + s * 8 * 3);
#ifndef METAMODULE
			StageAnnotation* annotation = createWidget<StageAnnotation>(
				mm2px(Vec(x - 5.f, ANNOTATION_Y)));
			annotation->box.size = mm2px(Vec(10.f, 35.f));
			annotation->module = module;
			annotation->stage = s;
			addChild(annotation);
#endif
		}
	}

	void appendContextMenu(Menu* menu) override {
		Stage4* module = getModule<Stage4>();
		menu->addChild(new MenuSeparator);
		spacetime::appendPanelThemeMenu(menu);
		menu->addChild(new MenuSeparator);
		if (!module) {
			menu->addChild(createMenuLabel("STAGE4 diagnostics unavailable"));
			return;
		}
		menu->addChild(createMenuLabel(string::f("Last non-empty op seq: %u",
			module->lastSeenSeq)));
		menu->addChild(createMenuLabel(string::f("Last non-empty ops seen/applied: %d/%d",
			module->lastSeenOps,
			module->lastAppliedOps)));
		menu->addChild(createMenuLabel(string::f("First op: stage %d field %d value %.3f",
			module->lastOpStage + 1,
			module->lastOpField,
			module->lastOpValue)));
	}
};

Model* modelStage4 = createModel<Stage4, Stage4Widget>("Stage4");
