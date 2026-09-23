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

	// wx::Ref<BinOp> binOp = new BinOp(new IntLiteral(4), new IntLiteral(2));
	//
	// wx::List<wx::Ref<Node>> list;
	// list.append(new IntLiteral(1));
	// list.append(new IntLiteral(2));
	// list.append(new IntLiteral(3));
	// list.append(binOp);
	// wx::Ref<ListLiteral> listLiteral = new ListLiteral(list);
	//
	//
	// writeNode(analyze(binOp));

	return 0;
}
