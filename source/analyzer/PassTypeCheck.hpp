#pragma once

#include "analyzer/AnalyzerContext.hpp"

struct PassTypeCheck {
	AnalyzerContext& ctx;

	PassTypeCheck(AnalyzerContext& ctx): ctx{ctx} {
	}

	void registerModuleTypes(wx::Ref<Scope> const& modScope, wx::Ref<Node> const& root);

	wx::Ref<Node> run(wx::Ref<Node> const& root);
};
