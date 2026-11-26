#include "parser/TypeWriter.hpp"
#include "parser/Type.hpp"
#include "wx/core/Conv.hpp"

struct TypeWriter {
	wx::String buffer;

	void build(wx::Ref<Type> const& type) {
		if (type == nullptr) {
			return;
		}
		switch (type->kind) {
			case TypeKind::Unknown:
				buffer.append("<Unknown>");
				break;

			case TypeKind::Unit:
				buffer.append(as<UnitType>(type).symbol);
				break;

			case TypeKind::Member: {
				auto const& t = as<MemberType>(type);
				build(t.base);
				buffer.append(".");
				buffer.append(t.member);
				break;
			}

			case TypeKind::Generic: {
				auto const& t = as<GenericType>(type);
				build(t.base);
				buffer.append("<");
				for (int i = 0; i < t.args.count(); i++) {
					if (i > 0) buffer.append(", ");
					build(t.args[i]);
				}
				buffer.append(">");
				break;
			}

			case TypeKind::Optional: {
				auto const& t = as<OptionalType>(type);
				build(t.inner);
				buffer.append("?");
				break;
			}

			case TypeKind::Error: {
				auto const& t = as<ErrorType>(type);
				if (t.inner != nullptr) {
					build(t.inner);
				}
				buffer.append("!");
				break;
			}

			case TypeKind::Array: {
				auto const& t = as<ArrayType>(type);
				buffer.append("[");
				build(t.element);
				buffer.append("]");
				break;
			}

			case TypeKind::HashTable: {
				auto const& t = as<HashTableType>(type);
				buffer.append("[");
				build(t.key);
				buffer.append(": ");
				build(t.value);
				buffer.append("]");
				break;
			}

			case TypeKind::Paren: {
				auto const& t = as<ParenType>(type);
				buffer.append("(");
				build(t.inner);
				buffer.append(")");
				break;
			}

			case TypeKind::Tuple: {
				auto const& t = as<TupleType>(type);
				buffer.append("(");
				for (int i = 0; i < t.elements.count(); i++) {
					if (i > 0) buffer.append(", ");
					auto const& el = t.elements[i];
					if (!el.name.isEmpty()) {
						buffer.append(el.name);
						buffer.append(" ");
					}
					build(el.type);
					if (el.defaultValue != nullptr) {
						buffer.append(" = ...");
					}
				}
				buffer.append(")");
				break;
			}

			case TypeKind::Closure: {
				auto const& t = as<ClosureType>(type);
				buffer.append("(");
				for (int i = 0; i < t.params.count(); i++) {
					if (i > 0) buffer.append(", ");
					build(t.params[i]);
				}
				buffer.append(") -> ");
				build(t.returnType);
				break;
			}

			case TypeKind::ConstInt: {
				auto const& t = as<ConstIntType>(type);
				buffer.append(wx::int64ToString(t.value));
				break;
			}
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
