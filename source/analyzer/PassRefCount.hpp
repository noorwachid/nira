#pragma once

#include "analyzer/AnalyzerContext.hpp"

struct PassRefCount {
	AnalyzerContext& ctx;

	PassRefCount(AnalyzerContext& ctx): ctx{ctx} {
	}

	void runFiles(wx::List<wx::Ref<Node>> const& roots);

	wx::Ref<Node> run(wx::Ref<Node> const& root);
};
