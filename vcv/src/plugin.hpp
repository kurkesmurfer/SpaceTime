#pragma once
#include <rack.hpp>

using namespace rack;

namespace spacetime {

enum PanelThemePreference {
	PANEL_THEME_FOLLOW_RACK = -1,
	PANEL_THEME_LIGHT = 0,
	PANEL_THEME_DARK = 1
};

extern int panelThemePreference;
bool useDarkPanels();
void setPanelThemePreference(int preference);

} // namespace spacetime

// Panel text label — drawn via NanoVG since NanoSVG ignores <text> elements
// in panel SVGs. Same solution as the Collide plugin (paneltheme there).
// Not compiled for MetaModule: labels should be baked into the panel PNG
// there instead (same convention as Collide/Siren).
#ifndef METAMODULE
struct PanelText : Widget {
	std::string text;
	float fontSize = 11.0f;
	float letterSpacing = 0.f;
	NVGcolor color = nvgRGB(0xb0, 0xb0, 0xcc);
	NVGcolor lightColor = nvgRGB(0xb0, 0xb0, 0xcc);
	bool themeAware = false;
	int align = NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE;
	std::shared_ptr<rack::window::Font> font;

	void draw(const DrawArgs& args) override {
		auto f = font ? font : APP->window->uiFont;
		if (!f || !f->handle) return;
		nvgFontFaceId(args.vg, f->handle);
		nvgFontSize(args.vg, fontSize);
		nvgTextLetterSpacing(args.vg, letterSpacing);
		nvgTextAlign(args.vg, align);
		nvgFillColor(args.vg,
			themeAware && !spacetime::useDarkPanels() ? lightColor : color);
		nvgText(args.vg, 0, 0, text.c_str(), nullptr);
	}
};
#endif

extern Plugin* pluginInstance;

// UI-safe identity query used by Program when a Head module is selected.
// Kept as a tiny interface so module implementations remain separate files.
struct HeadTargetProvider {
	virtual ~HeadTargetProvider() {}
	virtual int spacetimeHeadId() const = 0;
};

extern Model* modelProgram;
extern Model* modelStage4;
extern Model* modelHead;
extern Model* modelHeadAll;
extern Model* modelMidi;
extern Model* modelGlueLeft;
extern Model* modelGlueRight;
extern Model* modelWidgetTest;  // WP3 dev-only; hide at release (WP8)
extern Model* modelMMProgram;
extern Model* modelMMStage4;
extern Model* modelMMHead;

// Returns the chain module beyond a valid paired Glue endpoint, or NULL.
engine::Module* gluePartnerOutward(engine::Module* endpoint);
