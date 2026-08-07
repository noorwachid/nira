#include "File.h"
#include "Parser/Ast.h"
#include "Parser/DebugAst.h"
#include "Parser/Lexer.h"
#include "Wx/String.h"
#include <cstdio>

void Build(String const& path) {
	List<Byte> content = readFile(path);
	List<Token> tokens = lex(content.toSpan());
	for (int i = 0; i < tokens.count(); i++) {
		Token const& token = tokens[i];
		printf("- %s: '%.*s'\n", enumCptr(token.kind), token.content.count(), token.content.ptr());
	}
}

int main(int argc, char** argv) {
	String path;
	for (int i = 1; i < argc; i++) {
		path = argv[i];
	}

	// Build(path);

	Ref<BinOp> binOp = new BinOp(new IntLiteral(1), new IntLiteral(2));

	List<Ref<Node>> list;
	list.append(new IntLiteral(1));
	list.append(new IntLiteral(2));
	list.append(new IntLiteral(3));
	list.append(binOp);
	Ref<ListLiteral> listLiteral = new ListLiteral(list);
	debugAst(listLiteral);

	return 0;
}
