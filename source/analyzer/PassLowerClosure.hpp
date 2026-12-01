#pragma once

#include "analyzer/AnalyzerContext.hpp"

struct PassLowerClosure {
	AnalyzerContext& ctx;
	int nextClosureId = 0;

	PassLowerClosure(AnalyzerContext& ctx): ctx{ctx} {
	}

	void runFiles(wx::List<wx::Ref<Node>> const& roots);

	wx::Ref<Node> run(wx::Ref<Node> const& root);
};
