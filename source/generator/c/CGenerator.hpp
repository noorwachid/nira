#pragma once

#include "analyzer/Analyzer.hpp"
#include "wx/core/String.hpp"

wx::String generateCCode(
	wx::List<ModuleSourceInput> const& files,
	wx::List<ModuleSourceInput> const& importedFiles = {}
);

wx::String generateCCode(
	wx::Ref<Node> const& root,
	wx::List<ModuleSourceInput> const& importedFiles = {}
);
