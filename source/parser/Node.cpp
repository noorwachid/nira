#include "parser/Node.hpp"

char const* enumCptr(NodeKind kind) {
	static char const* cstr[] = {
		"Unknown",
		"Source",
		"IntLiteral",
		"FloatLiteral",
		"ListLiteral",
		"BinOp",
		"UnOp",
		"ID",
		"Decl",
		"Assign",
		"TypeLiteral",
	};
	return cstr[(int)kind];
}

char const* enumCptr(Op op) {
	static char const* cstr[] = {
		"Negate",
		"Not",
		"LogicNot",

		"Multiply",
		"Divide",
		"Modulo",

		"Add",
		"Substract",

		"ShiftLeft",
		"ShiftRight",

		"And",

		"Xor",

		"Or",

		"Less",
		"LessEqual",
		"Greater",
		"GreaterEqual",

		"Equal",
		"NotEqual",

		"LogicAnd",

		"LogicOr",
	};
	return cstr[(int)op];
}
