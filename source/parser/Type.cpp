#include "parser/Type.hpp"
#include "parser/Node.hpp"

TupleTypeElement::TupleTypeElement() = default;

TupleTypeElement::TupleTypeElement(wx::String const& name, wx::Ref<Type> const& type, wx::Ref<Node> const& defaultValue):
	name{name}, type{type}, defaultValue{defaultValue} {
}

TupleTypeElement::TupleTypeElement(TupleTypeElement const& other) = default;

TupleTypeElement& TupleTypeElement::operator=(TupleTypeElement const& other) = default;

TupleTypeElement::~TupleTypeElement() = default;

TupleType::TupleType(wx::List<TupleTypeElement> const& elements):
	Type(TypeKind::Tuple), elements{elements} {
}

TupleType::~TupleType() = default;

char const* enumCptr(TypeKind kind) {
	static char const* cstr[] = {
		"Unknown",
		"Unit",
		"Member",
		"Generic",
		"Optional",
		"Error",
		"Array",
		"HashTable",
		"Paren",
		"Tuple",
		"Closure",
		"ConstInt",
	};
	return cstr[(int)kind];
}
