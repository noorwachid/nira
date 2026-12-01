#pragma once

#include "parser/Pos.hpp"
#include "wx/core/Numeric.hpp"
#include "wx/core/Ref.hpp"
#include "wx/core/List.hpp"
#include "parser/Type.hpp"

enum struct NodeKind {
	Unknown,
	Source,
	Block,
	Import,

	NullLiteral,
	BoolLiteral,
	ByteLiteral,
	IntLiteral,
	FloatLiteral,
	StringLiteral,
	StringInterp,
	ListLiteral,
	HashTableLiteral,
	TupleLiteral,
	ParenExpr,
	ClosureLiteral,
	TypeLiteral,

	ID,
	ImplicitMember,

	BinOp,
	UnOp,
	TypeCheck,
	TypeCast,
	MemberAccess,
	GenericArgs,
	Call,
	Subscript,
	ErrorPropagate,
	ErrorOr,

	Decl,
	Assign,
	AssignSelf,
	Return,
	Break,
	Continue,
	If,
	Switch,
	While,
	For,

	FuncDecl,
	CreateDecl,
	DestroyDecl,
	PropertyDecl,
	StructDecl,
	UnionDecl,
	ClassDecl,
	EnumDecl,
	TypeAliasDecl,
	ForeignDecl,

	RefAdd,
	RefRemove,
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

	RangeExclusive,
	RangeInclusive,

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

	Source(Range range, wx::List<wx::Ref<Node>> const& body):
		Node(NodeKind::Source, range), body{body} {
	}
};

struct Block: Node {
	wx::List<wx::Ref<Node>> body;

	Block(Range range, wx::List<wx::Ref<Node>> const& body):
		Node(NodeKind::Block, range), body{body} {
	}
};

struct Import: Node {
	wx::List<wx::String> path;

	Import(Range range, wx::List<wx::String> const& path):
		Node(NodeKind::Import, range), path{path} {
	}
};

struct NullLiteral: Node {
	NullLiteral(Range range):
		Node(NodeKind::NullLiteral, range) {
	}
};

struct BoolLiteral: Node {
	bool value;

	BoolLiteral(Range range, bool value):
		Node(NodeKind::BoolLiteral, range), value{value} {
	}
};

struct ByteLiteral: Node {
	wx::Byte value;

	ByteLiteral(Range range, wx::Byte value):
		Node(NodeKind::ByteLiteral, range), value{value} {
	}
};

struct IntLiteral: Node {
	wx::Int64 value;

	IntLiteral(Range range, wx::Int64 value):
		Node(NodeKind::IntLiteral, range), value{value} {
	}
};

struct FloatLiteral: Node {
	wx::Float64 value;

	FloatLiteral(Range range, wx::Float64 value):
		Node(NodeKind::FloatLiteral, range), value{value} {
	}
};

struct StringLiteral: Node {
	wx::String value;

	StringLiteral(Range range, wx::String const& value):
		Node(NodeKind::StringLiteral, range), value{value} {
	}
};

struct StringInterp: Node {
	wx::List<wx::Ref<Node>> parts;

	StringInterp(Range range, wx::List<wx::Ref<Node>> const& parts):
		Node(NodeKind::StringInterp, range), parts{parts} {
	}
};

struct ListLiteral: Node {
	wx::List<wx::Ref<Node>> items;

	ListLiteral(Range range, wx::List<wx::Ref<Node>> const& items):
		Node(NodeKind::ListLiteral, range), items{items} {
	}
};

struct HashTableEntry {
	wx::Ref<Node> key;
	wx::Ref<Node> value;
};

struct HashTableLiteral: Node {
	wx::List<HashTableEntry> entries;

	HashTableLiteral(Range range, wx::List<HashTableEntry> const& entries):
		Node(NodeKind::HashTableLiteral, range), entries{entries} {
	}
};

struct TupleEntry {
	wx::String name;
	wx::Ref<Node> value;
};

struct TupleLiteral: Node {
	wx::List<TupleEntry> entries;

	TupleLiteral(Range range, wx::List<TupleEntry> const& entries):
		Node(NodeKind::TupleLiteral, range), entries{entries} {
	}
};

struct ParenExpr: Node {
	wx::Ref<Node> expr;

	ParenExpr(Range range, wx::Ref<Node> const& expr):
		Node(NodeKind::ParenExpr, range), expr{expr} {
	}
};

struct TypeLiteral: Node {
	TypeLiteral(Range range, wx::Ref<Type> const& type):
		Node(NodeKind::TypeLiteral, range) {
		this->type = type;
	}
};

struct ClosureParam {
	Range range;
	wx::String name;
	wx::Ref<TypeLiteral> typeLiteral;
};

struct ClosureLiteral: Node {
	wx::List<ClosureParam> params;
	wx::Ref<TypeLiteral> returnType;
	wx::Ref<Node> body;

	ClosureLiteral(Range range, wx::List<ClosureParam> const& params, wx::Ref<TypeLiteral> const& returnType, wx::Ref<Node> const& body):
		Node(NodeKind::ClosureLiteral, range), params{params}, returnType{returnType}, body{body} {
	}
};

struct ID: Node {
	wx::String symbol;

	ID(Range range, wx::String const& symbol):
		Node(NodeKind::ID, range), symbol{symbol} {
	}
};

struct ImplicitMember: Node {
	wx::String symbol;

	ImplicitMember(Range range, wx::String const& symbol):
		Node(NodeKind::ImplicitMember, range), symbol{symbol} {
	}
};

struct BinOp: Node {
	Op op;
	wx::Ref<Node> left;
	wx::Ref<Node> right;

	BinOp(Range range, Op op, wx::Ref<Node> const& left, wx::Ref<Node> const& right):
		Node(NodeKind::BinOp, range), op{op}, left{left}, right{right} {
	}
};

struct UnOp: Node {
	Op op;
	wx::Ref<Node> expr;

	UnOp(Range range, Op op, wx::Ref<Node> const& expr):
		Node(NodeKind::UnOp, range), op{op}, expr{expr} {
	}
};

struct TypeCheck: Node {
	wx::Ref<Node> expr;
	wx::Ref<TypeLiteral> typeLiteral;

	TypeCheck(Range range, wx::Ref<Node> const& expr, wx::Ref<TypeLiteral> const& typeLiteral):
		Node(NodeKind::TypeCheck, range), expr{expr}, typeLiteral{typeLiteral} {
	}
};

struct TypeCast: Node {
	wx::Ref<Node> expr;
	wx::Ref<TypeLiteral> typeLiteral;

	TypeCast(Range range, wx::Ref<Node> const& expr, wx::Ref<TypeLiteral> const& typeLiteral):
		Node(NodeKind::TypeCast, range), expr{expr}, typeLiteral{typeLiteral} {
	}
};

struct MemberAccess: Node {
	wx::Ref<Node> target;
	wx::String member;

	MemberAccess(Range range, wx::Ref<Node> const& target, wx::String const& member):
		Node(NodeKind::MemberAccess, range), target{target}, member{member} {
	}
};

struct GenericArgs: Node {
	wx::Ref<Node> target;
	wx::List<wx::Ref<TypeLiteral>> args;

	GenericArgs(Range range, wx::Ref<Node> const& target, wx::List<wx::Ref<TypeLiteral>> const& args):
		Node(NodeKind::GenericArgs, range), target{target}, args{args} {
	}
};

struct Call: Node {
	wx::Ref<Node> callee;
	wx::List<wx::Ref<Node>> args;

	Call(Range range, wx::Ref<Node> const& callee, wx::List<wx::Ref<Node>> const& args):
		Node(NodeKind::Call, range), callee{callee}, args{args} {
	}
};

struct Subscript: Node {
	wx::Ref<Node> target;
	wx::Ref<Node> index;

	Subscript(Range range, wx::Ref<Node> const& target, wx::Ref<Node> const& index):
		Node(NodeKind::Subscript, range), target{target}, index{index} {
	}
};

struct ErrorPropagate: Node {
	wx::Ref<Node> expr;

	ErrorPropagate(Range range, wx::Ref<Node> const& expr):
		Node(NodeKind::ErrorPropagate, range), expr{expr} {
	}
};

struct ErrorOr: Node {
	wx::Ref<Node> expr;
	wx::Ref<Node> handler;

	ErrorOr(Range range, wx::Ref<Node> const& expr, wx::Ref<Node> const& handler):
		Node(NodeKind::ErrorOr, range), expr{expr}, handler{handler} {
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

struct AssignSelf: Node {
	Op op;
	wx::Ref<Node> target;
	wx::Ref<Node> value;

	AssignSelf(Range range, Op op, wx::Ref<Node> const& target, wx::Ref<Node> const& value):
		Node(NodeKind::AssignSelf, range), op{op}, target{target}, value{value} {
	}
};

struct Return: Node {
	wx::Ref<Node> value;

	Return(Range range, wx::Ref<Node> const& value):
		Node(NodeKind::Return, range), value{value} {
	}
};

struct Break: Node {
	wx::Ref<Node> depth;

	Break(Range range, wx::Ref<Node> const& depth):
		Node(NodeKind::Break, range), depth{depth} {
	}
};

struct Continue: Node {
	wx::Ref<Node> depth;

	Continue(Range range, wx::Ref<Node> const& depth):
		Node(NodeKind::Continue, range), depth{depth} {
	}
};

struct If: Node {
	wx::Ref<Node> condition;
	wx::Ref<Node> thenBranch;
	wx::Ref<Node> elseBranch;

	If(Range range, wx::Ref<Node> const& condition, wx::Ref<Node> const& thenBranch, wx::Ref<Node> const& elseBranch):
		Node(NodeKind::If, range), condition{condition}, thenBranch{thenBranch}, elseBranch{elseBranch} {
	}
};

struct SwitchCase {
	Range range;
	wx::List<wx::Ref<Node>> patterns;
	wx::Ref<Node> body;
};

struct Switch: Node {
	wx::Ref<Node> target;
	wx::List<SwitchCase> cases;

	Switch(Range range, wx::Ref<Node> const& target, wx::List<SwitchCase> const& cases):
		Node(NodeKind::Switch, range), target{target}, cases{cases} {
	}
};

struct While: Node {
	wx::Ref<Node> condition;
	wx::Ref<Node> body;

	While(Range range, wx::Ref<Node> const& condition, wx::Ref<Node> const& body):
		Node(NodeKind::While, range), condition{condition}, body{body} {
	}
};

struct For: Node {
	wx::String varName;
	wx::Ref<Node> iterable;
	wx::Ref<Node> body;

	For(Range range, wx::String const& varName, wx::Ref<Node> const& iterable, wx::Ref<Node> const& body):
		Node(NodeKind::For, range), varName{varName}, iterable{iterable}, body{body} {
	}
};

struct FuncParam {
	Range range;
	wx::String name;
	wx::Ref<TypeLiteral> typeLiteral;
	wx::Ref<Node> defaultValue;
};

struct FuncDecl: Node {
	wx::String name;
	wx::List<wx::String> typeParams;
	wx::List<wx::Ref<Type>> materializedTypeArgs;
	wx::List<wx::String> modulePath;
	wx::List<FuncParam> params;
	wx::Ref<TypeLiteral> returnType;
	bool canThrow;
	bool isOpen;
	bool isOverride;
	wx::Ref<Node> body;

	FuncDecl(
		Range range,
		wx::String const& name,
		wx::List<wx::String> const& typeParams,
		wx::List<FuncParam> const& params,
		wx::Ref<TypeLiteral> const& returnType,
		bool canThrow,
		bool isOpen,
		bool isOverride,
		wx::Ref<Node> const& body
	):
		Node(NodeKind::FuncDecl, range),
		name{name},
		typeParams{typeParams},
		params{params},
		returnType{returnType},
		canThrow{canThrow},
		isOpen{isOpen},
		isOverride{isOverride},
		body{body} {
	}
};

struct CreateDecl: Node {
	wx::List<FuncParam> params;
	bool canThrow;
	wx::Ref<Node> body;

	CreateDecl(Range range, wx::List<FuncParam> const& params, bool canThrow, wx::Ref<Node> const& body):
		Node(NodeKind::CreateDecl, range), params{params}, canThrow{canThrow}, body{body} {
	}
};

struct DestroyDecl: Node {
	wx::Ref<Node> body;

	DestroyDecl(Range range, wx::Ref<Node> const& body):
		Node(NodeKind::DestroyDecl, range), body{body} {
	}
};

struct PropertyDecl: Node {
	wx::String symbol;
	wx::Ref<TypeLiteral> typeLiteral;
	bool hasGetter;
	bool getterCanThrow;
	wx::Ref<Node> getterBody;
	bool hasSetter;
	bool setterCanThrow;
	wx::Ref<Node> setterBody;

	PropertyDecl(
		Range range,
		wx::String const& symbol,
		wx::Ref<TypeLiteral> const& typeLiteral,
		bool hasGetter,
		bool getterCanThrow,
		wx::Ref<Node> const& getterBody,
		bool hasSetter,
		bool setterCanThrow,
		wx::Ref<Node> const& setterBody
	):
		Node(NodeKind::PropertyDecl, range),
		symbol{symbol},
		typeLiteral{typeLiteral},
		hasGetter{hasGetter},
		getterCanThrow{getterCanThrow},
		getterBody{getterBody},
		hasSetter{hasSetter},
		setterCanThrow{setterCanThrow},
		setterBody{setterBody} {
	}
};

struct StructDecl: Node {
	wx::String name;
	wx::List<wx::String> typeParams;
	wx::List<wx::Ref<Type>> materializedTypeArgs;
	wx::List<wx::String> modulePath;
	wx::List<wx::Ref<Node>> members;

	StructDecl(Range range, wx::String const& name, wx::List<wx::String> const& typeParams, wx::List<wx::Ref<Node>> const& members):
		Node(NodeKind::StructDecl, range), name{name}, typeParams{typeParams}, members{members} {
	}
};

struct UnionDecl: Node {
	wx::String name;
	wx::List<wx::String> modulePath;
	wx::List<wx::Ref<Node>> members;

	UnionDecl(Range range, wx::String const& name, wx::List<wx::Ref<Node>> const& members):
		Node(NodeKind::UnionDecl, range), name{name}, members{members} {
	}
};

struct ClassDecl: Node {
	wx::String name;
	wx::List<wx::String> typeParams;
	wx::List<wx::Ref<Type>> materializedTypeArgs;
	wx::List<wx::String> modulePath;
	bool isOpen;
	wx::Ref<TypeLiteral> baseType;
	wx::List<wx::Ref<Node>> members;

	ClassDecl(
		Range range,
		wx::String const& name,
		wx::List<wx::String> const& typeParams,
		bool isOpen,
		wx::Ref<TypeLiteral> const& baseType,
		wx::List<wx::Ref<Node>> const& members
	):
		Node(NodeKind::ClassDecl, range),
		name{name},
		typeParams{typeParams},
		isOpen{isOpen},
		baseType{baseType},
		members{members} {
	}
};

struct EnumMember {
	Range range;
	wx::String name;
	wx::Ref<Node> value;
};

struct EnumDecl: Node {
	wx::String name;
	wx::List<EnumMember> members;

	EnumDecl(Range range, wx::String const& name, wx::List<EnumMember> const& members):
		Node(NodeKind::EnumDecl, range), name{name}, members{members} {
	}
};

struct TypeAliasDecl: Node {
	wx::String name;
	wx::List<wx::String> typeParams;
	wx::Ref<TypeLiteral> typeLiteral;

	TypeAliasDecl(Range range, wx::String const& name, wx::List<wx::String> const& typeParams, wx::Ref<TypeLiteral> const& typeLiteral):
		Node(NodeKind::TypeAliasDecl, range), name{name}, typeParams{typeParams}, typeLiteral{typeLiteral} {
	}
};

struct ForeignDecl: Node {
	wx::String abi;
	wx::List<wx::Ref<Node>> body;

	ForeignDecl(Range range, wx::String const& abi, wx::List<wx::Ref<Node>> const& body):
		Node(NodeKind::ForeignDecl, range), abi{abi}, body{body} {
	}
};

struct RefAdd: Node {
	wx::Ref<Node> expr;

	RefAdd(Range range, wx::Ref<Node> const& expr):
		Node(NodeKind::RefAdd, range), expr{expr} {
		if (expr != nullptr) {
			this->type = expr->type;
		}
	}
};

struct RefRemove: Node {
	wx::Ref<Node> expr;

	RefRemove(Range range, wx::Ref<Node> const& expr):
		Node(NodeKind::RefRemove, range), expr{expr} {
	}
};

char const* enumCptr(NodeKind kind);

char const* enumCptr(Op op);
