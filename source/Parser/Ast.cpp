#include "Parser/Ast.h"

char const* enumCptr(NodeKind kind) {
	static char const* cstr[] = {
		"Unknown",
		"IntLiteral",
		"ListLiteral",
		"BinOp",
	};
	return cstr[(int)kind];
}

