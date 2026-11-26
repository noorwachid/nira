#pragma once

#include "parser/Node.hpp"
#include "wx/core/List.hpp"
#include "wx/core/String.hpp"

struct SemanticError {
	Range range;
	wx::String message;
	wx::String filePath;
};

struct AnalysisResult {
	wx::Ref<Node> root;
	wx::List<SemanticError> errors;
};

struct ModuleSourceInput {
	wx::String filePath;
	wx::Ref<Node> root;
};

struct ModuleAnalysisResult {
	wx::List<ModuleSourceInput> files;
	wx::List<SemanticError> errors;
};

AnalysisResult analyzeWithDiagnostics(wx::Ref<Node> const& node, wx::String const& sourcePath = "");

ModuleAnalysisResult analyzeModuleWithDiagnostics(wx::List<ModuleSourceInput> const& files, wx::String const& baseDir = "");

wx::Ref<Node> analyze(wx::Ref<Node> const& node);
