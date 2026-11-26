#pragma once

#include "parser/Node.hpp"
#include "wx/core/List.hpp"
#include "wx/core/String.hpp"

struct SemanticError {
	Range range;
	wx::String message;
};

struct AnalysisResult {
	wx::Ref<Node> root;
	wx::List<SemanticError> errors;
};

AnalysisResult analyzeWithDiagnostics(wx::Ref<Node> const& node, wx::String const& sourcePath = "");

wx::Ref<Node> analyze(wx::Ref<Node> const& node);
