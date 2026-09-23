#pragma once

#include "parser/Pos.hpp"
#include "wx/core/Numeric.hpp"
#include "wx/core/Ref.hpp"
#include "wx/core/List.hpp"
#include "parser/Type.hpp"

enum struct NodeKind {
	Unknown,
	IntLiteral,
	ListLiteral,
	BinOp,
};

enum struct Op {
	Add,
	Substract,

	Negate,
};

struct Node: public wx::RefObject {
	NodeKind kind;
	Range range;
	wx::Ref<Type> type;

	Node(NodeKind kind, Range range): kind{kind}, range{range} {
	}
};

struct IntLiteral: Node {
	wx::Int64 value;

	IntLiteral(Range range, wx::Int64 value): Node(NodeKind::IntLiteral, range),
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

char const* enumCptr(NodeKind kind);
