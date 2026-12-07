#pragma once

#include "plugin.hpp"
#include "../../dsp/Chain.hpp"

// Pulse duration is stage-relative and therefore differs across Heads. Show
// the normalized range control instead of pretending there is one absolute ms
// value for the whole module.
struct PulseTimeQuantity : rack::engine::ParamQuantity {
	float getDisplayValue() override {
		return getValue() * 100.f;
	}

	void setDisplayValue(float value) override {
		setValue(value * 0.01f);
	}
};
