#pragma once

#include "parser/Node.hpp"
#include "wx/core/List.hpp"
#include "wx/core/String.hpp"

struct SemanticError {
	Range range;
	wx::String message;
	wx::String filePath;
};

struct ModuleSourceInput {
	wx::String filePath;
	wx::Ref<Node> root;
	wx::List<wx::String> modulePath;
};

struct AnalysisResult {
	wx::Ref<Node> root;
	wx::List<ModuleSourceInput> importedFiles;
	wx::List<SemanticError> errors;
};

struct ModuleAnalysisResult {
	wx::List<ModuleSourceInput> files;
	wx::List<ModuleSourceInput> importedFiles;
	wx::List<SemanticError> errors;
};

enum class AstStage {
	Parse,
	Resolve,
	TypeCheck,
	Closure,
	RefCount,
	All
};

typedef void (*AstStageCallback)(
	char const* stageName,
	wx::List<ModuleSourceInput> const& files,
	wx::List<ModuleSourceInput> const& importedFiles,
	void* userData
);

AnalysisResult analyzeWithDiagnostics(
	wx::Ref<Node> const& node,
	wx::String const& sourcePath = "",
	AstStage stopStage = AstStage::RefCount,
	AstStageCallback stageCb = nullptr,
	void* stageUserData = nullptr
);

ModuleAnalysisResult analyzeModuleWithDiagnostics(
	wx::List<ModuleSourceInput> const& files,
	wx::String const& baseDir = "",
	AstStage stopStage = AstStage::RefCount,
	AstStageCallback stageCb = nullptr,
	void* stageUserData = nullptr
);

wx::Ref<Node> analyze(wx::Ref<Node> const& node);
