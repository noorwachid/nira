#include "parser/Node.hpp"

char const* enumCptr(NodeKind kind) {
	static char const* cstr[] = {
		"Unknown",
		"Source",
		"Block",
		"Import",

		"NullLiteral",
		"BoolLiteral",
		"ByteLiteral",
		"IntLiteral",
		"FloatLiteral",
		"StringLiteral",
		"StringInterp",
		"ListLiteral",
		"HashTableLiteral",
		"TupleLiteral",
		"ParenExpr",
		"ClosureLiteral",
		"TypeLiteral",

		"ID",
		"ImplicitMember",

		"BinOp",
		"UnOp",
		"TypeCheck",
		"TypeCast",
		"MemberAccess",
		"GenericArgs",
		"Call",
		"Subscript",
		"ErrorPropagate",
		"ErrorOr",

		"Decl",
		"Assign",
		"AssignSelf",
		"Return",
		"Break",
		"Continue",
		"If",
		"Switch",
		"While",
		"For",

		"FuncDecl",
		"CreateDecl",
		"DestroyDecl",
		"PropertyDecl",
		"StructDecl",
		"UnionDecl",
		"ClassDecl",
		"EnumDecl",
		"TypeAliasDecl",
		"ForeignDecl",

		"RefAdd",
		"RefRemove",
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

		"RangeExclusive",
		"RangeInclusive",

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
