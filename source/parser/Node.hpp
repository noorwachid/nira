#pragma once

#include "parser/Pos.hpp"
#include "wx/core/Numeric.hpp"
#include "wx/core/Ref.hpp"
#include "wx/core/List.hpp"
#include "parser/Type.hpp"

enum struct NodeKind {
	Unknown,
	Source,
	IntLiteral,
	FloatLiteral,
	ListLiteral,
	BinOp,
	UnOp,
	ID,
	Decl,
	Assign,
	TypeLiteral,
};

enum struct Op {
	Negate,
	Not,
	LogicNot,

	Multiply,
	Divide,
	Modulo,

	Add,
	Substract,

	ShiftLeft,
	ShiftRight,

	And,

	Xor,

	Or,

	Less,
	LessEqual,
	Greater,
	GreaterEqual,

	Equal,
	NotEqual,

	LogicAnd,

	LogicOr,
};

struct Node: public wx::RefObject {
	NodeKind kind;
	Range range;
	wx::Ref<Type> type;

	Node(NodeKind kind, Range range): kind{kind}, range{range} {
	}
};

struct Source: Node {
	wx::List<wx::Ref<Node>> body;

	Source(Range range, wx::List<wx::Ref<Node>> const& body): Node(NodeKind::Source, range), body{body} {
	}
};

struct IntLiteral: Node {
	wx::Int64 value;

	IntLiteral(Range range, wx::Int64 value): Node(NodeKind::IntLiteral, range),
		value{value} {
	}
};

struct FloatLiteral: Node {
	wx::Float64 value;

	FloatLiteral(Range range, wx::Float64 value): Node(NodeKind::FloatLiteral, range),
		value{value} {
	}
};

struct ListLiteral: Node {
	wx::List<wx::Ref<Node>> items;

	ListLiteral(Range range, wx::List<wx::Ref<Node>> const& items): Node(NodeKind::ListLiteral, range),
		items{items} {
	}
};

struct BinOp: Node {
	Op op;
	wx::Ref<Node> left;
	wx::Ref<Node> right;

	BinOp(Range range, Op op, wx::Ref<Node> const& left, wx::Ref<Node> const& right): Node(NodeKind::BinOp, range),
		op{op},
		left{left}, 
		right{right} {
	}
};

struct UnOp: Node {
	Op op;
	wx::Ref<Node> expr;

	UnOp(Range range, Op op, wx::Ref<Node> const& expr): Node(NodeKind::UnOp, range),
		op{op},
		expr{expr} {
	}
};

struct TypeLiteral: Node {
	TypeLiteral(Range range, wx::Ref<Type> const& type): Node(NodeKind::TypeLiteral, range) {
		this->type = type;
	}
};

struct ID: Node {
	wx::String symbol;

	ID(Range range, wx::String const& symbol): Node(NodeKind::ID, range), symbol{symbol} {
	}
};

struct Decl: Node {
	wx::String symbol;
	wx::Ref<TypeLiteral> typeLiteral;
	wx::Ref<Node> value;

	Decl(Range range, wx::String const& symbol, wx::Ref<TypeLiteral> const& typeLiteral, wx::Ref<Node> const& value): 
		Node(NodeKind::Decl, range), symbol{symbol}, typeLiteral{typeLiteral}, value{value} {
	}
};

struct Assign: Node {
	wx::Ref<Node> target;
	wx::Ref<Node> value;

	Assign(Range range, wx::Ref<Node> const& target, wx::Ref<Node> const& value): 
		Node(NodeKind::Assign, range), target{target}, value{value} {
	}
};

char const* enumCptr(NodeKind kind);

char const* enumCptr(Op op);
