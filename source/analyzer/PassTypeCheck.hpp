#pragma once

#include "analyzer/AnalyzerContext.hpp"

struct TypeCheckImpl;

struct PassTypeCheck {
	AnalyzerContext& ctx;
	TypeCheckImpl* impl;

	PassTypeCheck(AnalyzerContext& ctx);
	~PassTypeCheck();

	void populateModuleSignatures(Scope* scope, wx::List<wx::Ref<Node>> const& roots);

	void checkModuleFiles(
		Scope* scope,
		wx::List<wx::Ref<Node>> const& roots,
		wx::List<wx::String> const& filePaths
	);

	void registerModuleTypes(wx::Ref<Scope> const& modScope, wx::Ref<Node> const& root);

	wx::List<wx::Ref<Node>> const& getMaterializedTopDecls() const;

	wx::Ref<Node> run(wx::Ref<Node> const& root);
};
