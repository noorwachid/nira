#include "parser/Node.hpp"

char const* enumCptr(NodeKind kind) {
	static char const* cstr[] = {
		"Unknown",
		"IntLiteral",
		"ListLiteral",
		"BinOp",
	};
	return cstr[(int)kind];
}

