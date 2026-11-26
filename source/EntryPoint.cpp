#include "File.hpp"
#include "parser/Node.hpp"
#include "parser/NodeWriter.hpp"
#include "parser/Lexer.hpp"
#include "parser/Parser.hpp"
#include "analyzer/Analyzer.hpp"
#include <cstdio>

void build(wx::String const& path) {
	wx::List<wx::Byte> content = readFile(path);

	wx::Ref<Node> node = parse(content.toSpan());
	AnalysisResult res = analyzeWithDiagnostics(node, path);
	for (int i = 0; i < res.errors.count(); i++) {
		SemanticError const& e = res.errors[i];
		Pos start = e.range.start;
		Pos end = e.range.end;
		printf("[SemanticError] %d,%d-%d,%d: %s\n", start.line + 1, start.column + 1, end.line + 1, end.column + 1, e.message.cptr());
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
