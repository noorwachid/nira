#pragma once

#include "Wx/Numeric.h"
#include "Wx/Ref.h"
#include "Wx/List.h"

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

struct Node: public RefObject {
	NodeKind kind;

	Node(NodeKind kind): kind{kind} {
	}
};

struct IntLiteral: Node {
	Int64 value;

	IntLiteral(Int64 value): Node(NodeKind::IntLiteral),
		value{value} {
	}
};

struct ListLiteral: Node {
	List<Ref<Node>> items;

	ListLiteral(List<Ref<Node>> const& items): Node(NodeKind::ListLiteral),
		items{items} {
	}
};

struct BinOp: Node {
	Ref<Node> left;
	Ref<Node> right;

	BinOp(Ref<Node> const& left, Ref<Node> const& right): Node(NodeKind::BinOp),
		left{left}, 
		right{right} {
	}
};

char const* enumCptr(NodeKind kind);
