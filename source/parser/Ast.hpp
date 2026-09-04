#pragma once

#include "wx/core/Numeric.hpp"
#include "wx/core/Ref.hpp"
#include "wx/core/List.hpp"

enum struct NodeKind {
	Unknown,
	IntLiteral,
	ListLiteral,
	BinOp,
};

enum struct BinOpKind {
	Add,
	Substract,
};

enum struct UnOpKind {
	Negate,
};

struct Node: public wx::RefObject {
	NodeKind kind;

	Node(NodeKind kind): kind{kind} {
	}
};

struct IntLiteral: Node {
	wx::Int64 value;

	IntLiteral(wx::Int64 value): Node(NodeKind::IntLiteral),
		value{value} {
	}
};

struct ListLiteral: Node {
	wx::List<wx::Ref<Node>> items;

	ListLiteral(wx::List<wx::Ref<Node>> const& items): Node(NodeKind::ListLiteral),
		items{items} {
	}
};

struct BinOp: Node {
	wx::Ref<Node> left;
	wx::Ref<Node> right;

	BinOp(wx::Ref<Node> const& left, wx::Ref<Node> const& right): Node(NodeKind::BinOp),
		left{left}, 
		right{right} {
	}
};

char const* enumCptr(NodeKind kind);
