#include "parser/TypeWriter.hpp"
#include "parser/Type.hpp"

struct TypeWriter {
	wx::String buffer;

	void build(wx::Ref<Type> const& type) {
		if (type == nullptr) {
			buffer.append("unknown");
			return;
		}
		if (type->kind == TypeKind::Unit) {
			buffer.append(as<UnitType>(type).symbol);
			return;
		}
	}

	template <typename T>
	T& as(wx::Ref<Type> const& base) {
		return *static_cast<T*>(base.ptr());
	}
};

wx::String typeToString(wx::Ref<Type> const& type) {
	TypeWriter writer;
	writer.build(type);
	return writer.buffer;
}

