#include "File.hpp"
#include "parser/Node.hpp"
#include "parser/NodeWriter.hpp"
#include "parser/Lexer.hpp"
#include "parser/Parser.hpp"
#include "analyzer/Analyzer.hpp"
#include <cstdio>

static void printSemanticErrors(wx::List<SemanticError> const& errors, wx::String const& singleFilePath = "") {
	for (int i = 0; i < errors.count(); i++) {
		SemanticError const& e = errors[i];
		Pos start = e.range.start;
		Pos end = e.range.end;
		if (!e.filePath.isEmpty() && e.filePath != singleFilePath) {
			printf("[SemanticError] %s:%d,%d-%d,%d: %s\n",
				e.filePath.cptr(), start.line + 1, start.column + 1, end.line + 1, end.column + 1, e.message.cptr());
		} else {
			printf("[SemanticError] %d,%d-%d,%d: %s\n",
				start.line + 1, start.column + 1, end.line + 1, end.column + 1, e.message.cptr());
		}
	}
}

void build(wx::String const& path) {
	if (isDirectory(path)) {
		wx::String dirPath = stripTrailingSlashes(path);
		wx::List<wx::String> niraFiles = listNiraFilesInDir(dirPath);
		if (niraFiles.isEmpty()) {
			printf("no .nira files found in %s\n", dirPath.cptr());
			return;
		}

		wx::List<ModuleSourceInput> inputs;
		for (int i = 0; i < niraFiles.count(); i++) {
			wx::List<wx::Byte> content = readFile(niraFiles[i]);
			if (content.isEmpty()) continue;
			wx::Ref<Node> node = parse(content.toSpan(), false);
			if (node != nullptr) {
				inputs.append(ModuleSourceInput{niraFiles[i], node});
			}
		}
		if (inputs.isEmpty()) {
			return;
		}

		ModuleAnalysisResult res = analyzeModuleWithDiagnostics(inputs, dirPath);
		if (!res.errors.isEmpty()) {
			printSemanticErrors(res.errors);
			return;
		}

		for (int i = 0; i < res.files.count(); i++) {
			if (res.files.count() > 1) {
				printf("=== %s ===\n", res.files[i].filePath.cptr());
			}
			writeNode(res.files[i].root);
		}
		return;
	}

	wx::List<wx::Byte> content = readFile(path);

	wx::Ref<Node> node = parse(content.toSpan());
	AnalysisResult res = analyzeWithDiagnostics(node, path);

	if (!res.errors.isEmpty()) {
		printSemanticErrors(res.errors, path);
		return;
	}

	writeNode(res.root);
}

int main(int argc, char** argv) {
	wx::String path;
	for (int i = 1; i < argc; i++) {
		path = argv[i];
	}

	build(path);

	return 0;
}
