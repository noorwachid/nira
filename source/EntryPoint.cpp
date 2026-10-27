#include "File.hpp"
#include "parser/Node.hpp"
#include "parser/NodeWriter.hpp"
#include "parser/Lexer.hpp"
#include "parser/Parser.hpp"

void build(wx::String const& path) {
	wx::List<wx::Byte> content = readFile(path);

	wx::Ref<Node> node = parse(content.toSpan());
	writeNode(node);
}

int main(int argc, char** argv) {
	wx::String path;
	for (int i = 1; i < argc; i++) {
		path = argv[i];
	}

	build(path);

	return 0;
}
