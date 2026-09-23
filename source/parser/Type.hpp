#pragma once

#include "wx/core/Ref.hpp"
#include "wx/core/String.hpp"

enum struct TypeKind {
	Unknown,
	Unit,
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

