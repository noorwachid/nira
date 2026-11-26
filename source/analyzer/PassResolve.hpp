#pragma once

#include "analyzer/AnalyzerContext.hpp"

struct PassResolve {
	AnalyzerContext& ctx;

	PassResolve(AnalyzerContext& ctx): ctx{ctx} {
	}

	void predeclareModuleFiles(
		wx::Ref<Scope> const& targetScope,
		wx::List<wx::String> const& modPath,
		wx::List<wx::Ref<Node>> const& roots,
		wx::List<wx::String> const& filePaths
	);

	void resolveModuleFiles(
		wx::Ref<Scope> const& targetScope,
		wx::List<wx::Ref<Node>> const& roots,
		wx::List<wx::String> const& filePaths
	);

	void registerModuleRoot(wx::Ref<Scope> const& modScope, wx::List<wx::String> const& modPath, wx::Ref<Node> const& root);

	wx::Ref<Node> run(wx::Ref<Node> const& root);
};
