#pragma once

#include "analyzer/AnalyzerContext.hpp"

struct PassResolveDesugar {
	AnalyzerContext& ctx;

	PassResolveDesugar(AnalyzerContext& ctx): ctx{ctx} {
	}

	void registerModuleRoot(wx::Ref<Scope> const& modScope, wx::List<wx::String> const& modPath, wx::Ref<Node> const& root);

	wx::Ref<Node> run(wx::Ref<Node> const& root);
};
