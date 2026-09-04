#include "File.hpp"
#include "parser/Ast.hpp"
#include "parser/DebugAst.hpp"
#include "parser/Lexer.hpp"
#include "wx/core/String.hpp"
#include <cstdio>

void build(wx::String const& path) {
	wx::List<wx::Byte> content = readFile(path);
	wx::List<Token> tokens = lex(content.toSpan());
	for (int i = 0; i < tokens.count(); i++) {
		Token const& token = tokens[i];
		printf("- %s: '%.*s'\n", enumCptr(token.kind), token.content.count(), token.content.ptr());
	}
}

int main(int argc, char** argv) {
	wx::String path;
	for (int i = 1; i < argc; i++) {
		path = argv[i];
	}

	// build(path);

	wx::Ref<BinOp> binOp = new BinOp(new IntLiteral(1), new IntLiteral(2));

	wx::List<wx::Ref<Node>> list;
	list.append(new IntLiteral(1));
	list.append(new IntLiteral(2));
	list.append(new IntLiteral(3));
	list.append(binOp);
	wx::Ref<ListLiteral> listLiteral = new ListLiteral(list);
	debugAst(listLiteral);

	return 0;
}
