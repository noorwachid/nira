#pragma once

#include "wx/core/Numeric.hpp"
#include "wx/core/Ref.hpp"
#include "wx/core/String.hpp"
#include "wx/core/List.hpp"

struct Node;

enum struct TypeKind {
	Unknown,
	Unit,
	Member,
	Generic,
	Optional,
	Error,
	Array,
	HashTable,
	Paren,
	Tuple,
	Closure,
	ConstInt,
};

struct Type: public wx::RefObject {
	TypeKind kind;

	Type(TypeKind kind): kind{kind} {
	}
};

struct UnitType: Type {
	wx::String symbol;

	UnitType(wx::String const& value): Type(TypeKind::Unit), symbol{value} {
	}
};

struct MemberType: Type {
	wx::Ref<Type> base;
	wx::String member;

	MemberType(wx::Ref<Type> const& base, wx::String const& member):
		Type(TypeKind::Member), base{base}, member{member} {
	}
};

struct GenericType: Type {
	wx::Ref<Type> base;
	wx::List<wx::Ref<Type>> args;

	GenericType(wx::Ref<Type> const& base, wx::List<wx::Ref<Type>> const& args):
		Type(TypeKind::Generic), base{base}, args{args} {
	}
};

struct OptionalType: Type {
	wx::Ref<Type> inner;

	OptionalType(wx::Ref<Type> const& inner):
		Type(TypeKind::Optional), inner{inner} {
	}
};

struct ErrorType: Type {
	wx::Ref<Type> inner;

	ErrorType(wx::Ref<Type> const& inner):
		Type(TypeKind::Error), inner{inner} {
	}
};

struct ArrayType: Type {
	wx::Ref<Type> element;

	ArrayType(wx::Ref<Type> const& element):
		Type(TypeKind::Array), element{element} {
	}
};

struct HashTableType: Type {
	wx::Ref<Type> key;
	wx::Ref<Type> value;

	HashTableType(wx::Ref<Type> const& key, wx::Ref<Type> const& value):
		Type(TypeKind::HashTable), key{key}, value{value} {
	}
};

struct ParenType: Type {
	wx::Ref<Type> inner;

	ParenType(wx::Ref<Type> const& inner):
		Type(TypeKind::Paren), inner{inner} {
	}
};

struct TupleTypeElement {
	wx::String name;
	wx::Ref<Type> type;
	wx::Ref<Node> defaultValue;

	TupleTypeElement();
	TupleTypeElement(wx::String const& name, wx::Ref<Type> const& type, wx::Ref<Node> const& defaultValue);
	TupleTypeElement(TupleTypeElement const& other);
	TupleTypeElement& operator=(TupleTypeElement const& other);
	~TupleTypeElement();
};

struct TupleType: Type {
	wx::List<TupleTypeElement> elements;

	TupleType(wx::List<TupleTypeElement> const& elements);
	~TupleType();
};

struct ClosureType: Type {
	wx::List<wx::Ref<Type>> params;
	wx::Ref<Type> returnType;

	ClosureType(wx::List<wx::Ref<Type>> const& params, wx::Ref<Type> const& returnType):
		Type(TypeKind::Closure), params{params}, returnType{returnType} {
	}
};

struct ConstIntType: Type {
	wx::Int64 value;

	ConstIntType(wx::Int64 value):
		Type(TypeKind::ConstInt), value{value} {
	}
};

char const* enumCptr(TypeKind kind);
