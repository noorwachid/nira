#include "generator/c/CGenerator.hpp"
#include "parser/TypeWriter.hpp"
#include "wx/core/Conv.hpp"
#include "wx/core/HashTable.hpp"
#include <cstdio>

static inline wx::String operator+(wx::String const& a, wx::String const& b) {
	wx::String r(a);
	r.append(b);
	return r;
}

static inline wx::String operator+(wx::String const& a, char const* b) {
	wx::String r(a);
	r.append(b);
	return r;
}

static inline wx::String operator+(char const* a, wx::String const& b) {
	wx::String r(a);
	r.append(b);
	return r;
}

namespace {

static wx::String ptrKey(void const* p) {
	char buf[64];
	snprintf(buf, sizeof(buf), "%p", p);
	return wx::String(buf);
}

static bool isCBuiltinScalar(wx::String const& s) {
	return s == "Int" || s == "Int8" || s == "Int16" || s == "Int32" || s == "Int64" ||
		s == "UInt8" || s == "UInt16" || s == "UInt32" || s == "UInt64" ||
		s == "Byte" || s == "Bool" || s == "Float" || s == "Float32" || s == "Float64" ||
		s == "Void" || s == "Null";
}

struct LoopLabels {
	wx::String brkLabel;
	wx::String contLabel;
	bool usedBrk = false;
	bool usedCont = false;
};

struct TypeRegistryEntry {
	Node* decl = nullptr;
	wx::List<wx::String> modulePath;
	wx::String mangledName;
	uint32_t typeId = 0;
	wx::String baseMangledName; // For ClassDecl inheritance
};

struct CGen {
	wx::List<ModuleSourceInput> allSources; // importedFiles first, then main files

	wx::String outTypes;
	wx::String outDecls;
	wx::String outFuncs;
	wx::String outGlobals;
	wx::String outMain;

	wx::HashTable<wx::String, TypeRegistryEntry> classTable;  // key: mangled class name
	wx::HashTable<wx::String, TypeRegistryEntry> structTable; // key: mangled struct name
	wx::HashTable<wx::String, TypeRegistryEntry> enumTable;   // key: mangled enum name
	wx::HashTable<wx::String, TypeRegistryEntry> unionTable;  // key: mangled union name
	wx::HashTable<wx::String, bool> foreignSyms;
	wx::HashTable<wx::String, bool> foreignTypeSyms;
	wx::HashTable<wx::String, bool> emittedClosureSigs;
	wx::HashTable<wx::String, bool> emittedOptionalSigs;
	wx::HashTable<wx::String, bool> emittedErrorSigs;
	wx::HashTable<wx::String, bool> emittedTupleSigs;
	wx::HashTable<wx::String, bool> emittedArraySigs;
	wx::HashTable<wx::String, bool> emittedHashTableSigs;
	wx::HashTable<wx::String, wx::Ref<Type>> closureSigTypes;
	wx::HashTable<wx::String, wx::Ref<Type>> optionalSigTypes;
	wx::HashTable<wx::String, wx::Ref<Type>> errorSigTypes;
	wx::HashTable<wx::String, wx::Ref<Type>> tupleSigTypes;
	wx::HashTable<wx::String, wx::Ref<Type>> arrayElemTypes;
	wx::HashTable<wx::String, wx::Ref<Type>> hashTableKeyTypes;
	wx::HashTable<wx::String, wx::Ref<Type>> hashTableValTypes;
	wx::HashTable<wx::String, wx::Ref<Type>> varDeclaredTypes;
	wx::List<wx::String> classOrder; // topological order

	wx::String typeProtos;
	wx::String typeHelpers;
	wx::String extraProtos;
	wx::String extraHelpers;

	uint32_t nextTypeId = 10;
	int tempCounter = 0;
	int labelCounter = 0;

	// Current function/context state
	wx::List<wx::String> curModulePath;
	ClassDecl* curClass = nullptr;
	StructDecl* curStruct = nullptr;
	wx::String curOwnerMangled;
	wx::Ref<Type> curOwnerType;
	wx::Ref<Type> curFuncRetType;
	bool curCanThrow = false;
	bool inTopLevelMain = false;
	bool usedOSModule = false;
	wx::List<LoopLabels> loopStack;
	wx::HashTable<wx::String, wx::String> enumMemberToFull;
	wx::HashTable<wx::String, bool> topLevelFuncNames;
	wx::HashTable<wx::String, FuncDecl*> funcDeclMap;
	wx::HashTable<wx::String, CreateDecl*> createDeclMap;
	wx::HashTable<wx::String, bool> knownModules;

	wx::String nextTmp() {
		wx::String s("_nr_tmp");
		s.append(wx::int64ToString(tempCounter++));
		return s;
	}

	int nextLabelId() {
		return labelCounter++;
	}

	// ---- Mangling following spec/Mangling.txt (with conflicts resolved) ----

	wx::String encodeLenName(wx::String const& s) const {
		wx::String res = wx::int64ToString(s.count());
		res.append(s);
		return res;
	}

	wx::String encodeModulePrefix(wx::List<wx::String> const& modPath) const {
		if (modPath.isEmpty()) return "";
		wx::String res("M");
		res.append(wx::int64ToString(modPath.count()));
		res.append("x");
		for (int i = 0; i < modPath.count(); i++) {
			res.append(encodeLenName(modPath[i]));
		}
		return res;
	}

	// Composed inner encoding (no leading "Nr")
	wx::String encodeTypeInner(wx::Ref<Type> const& type) const {
		if (type == nullptr) return "4Void";
		switch (type->kind) {
			case TypeKind::Unknown:
				return "7Unknown";
			case TypeKind::Unit: {
				wx::String const& sym = static_cast<UnitType*>(type.ptr())->symbol;
				return encodeLenName(sym);
			}
			case TypeKind::Member: {
				auto* mt = static_cast<MemberType*>(type.ptr());
				wx::List<wx::String> parts;
				wx::Ref<Type> cur = type;
				while (cur != nullptr && cur->kind == TypeKind::Member) {
					auto* m = static_cast<MemberType*>(cur.ptr());
					parts.insert(0, m->member);
					cur = m->base;
				}
				if (cur != nullptr && cur->kind == TypeKind::Unit) {
					parts.insert(0, static_cast<UnitType*>(cur.ptr())->symbol);
				}
				if (parts.count() >= 2) {
					wx::List<wx::String> mod;
					for (int i = 0; i < parts.count() - 1; i++) mod.append(parts[i]);
					wx::String r = encodeModulePrefix(mod);
					r.append(encodeLenName(parts[parts.count() - 1]));
					return r;
				}
				return encodeLenName(mt->member);
			}
			case TypeKind::Generic: {
				auto* gt = static_cast<GenericType*>(type.ptr());
				if (gt->base != nullptr && gt->base->kind == TypeKind::Unit) {
					wx::String const& bname = static_cast<UnitType*>(gt->base.ptr())->symbol;
					if (bname == "Box" && gt->args.count() == 1) {
						wx::String r("B");
						r.append(encodeTypeInner(gt->args[0]));
						return r;
					}
					if (bname == "WeakRef" && gt->args.count() == 1) {
						wx::String r("W");
						r.append(encodeTypeInner(gt->args[0]));
						return r;
					}
					if (bname == "Array" && gt->args.count() == 1) {
						wx::String r("A");
						r.append(encodeTypeInner(gt->args[0]));
						return r;
					}
					if (bname == "HashTable" && gt->args.count() == 2) {
						wx::String r("H");
						r.append(encodeTypeInner(gt->args[0]));
						r.append(encodeTypeInner(gt->args[1]));
						return r;
					}
				}
				wx::String r = encodeTypeInner(gt->base);
				r.append("Q");
				r.append(wx::int64ToString(gt->args.count()));
				r.append("x");
				for (int i = 0; i < gt->args.count(); i++) {
					r.append(encodeTypeInner(gt->args[i]));
				}
				return r;
			}
			case TypeKind::Array: {
				wx::String r("A");
				r.append(encodeTypeInner(static_cast<ArrayType*>(type.ptr())->element));
				return r;
			}
			case TypeKind::HashTable: {
				auto* ht = static_cast<HashTableType*>(type.ptr());
				wx::String r("H");
				r.append(encodeTypeInner(ht->key));
				r.append(encodeTypeInner(ht->value));
				return r;
			}
			case TypeKind::Optional: {
				wx::String r("O");
				r.append(encodeTypeInner(static_cast<OptionalType*>(type.ptr())->inner));
				return r;
			}
			case TypeKind::Error: {
				auto* et = static_cast<ErrorType*>(type.ptr());
				wx::String r("E");
				r.append(et->inner ? encodeTypeInner(et->inner) : wx::String("4Void"));
				return r;
			}
			case TypeKind::Tuple: {
				auto* tt = static_cast<TupleType*>(type.ptr());
				wx::String r("T");
				r.append(wx::int64ToString(tt->elements.count()));
				r.append("x");
				for (int i = 0; i < tt->elements.count(); i++) {
					r.append(encodeTypeInner(tt->elements[i].type));
				}
				return r;
			}
			case TypeKind::Closure: {
				auto* ct = static_cast<ClosureType*>(type.ptr());
				wx::String r("K");
				r.append(wx::int64ToString(ct->params.count()));
				r.append("x");
				for (int i = 0; i < ct->params.count(); i++) {
					r.append(encodeTypeInner(ct->params[i]));
				}
				r.append(encodeTypeInner(ct->returnType));
				return r;
			}
			case TypeKind::Paren:
				return encodeTypeInner(static_cast<ParenType*>(type.ptr())->inner);
			default:
				return "4Void";
		}
	}

	wx::String mangleSymbol(wx::List<wx::String> const& modPath, wx::String const& name) const {
		if (modPath.isEmpty()) {
			if (foreignSyms.has(name) || foreignTypeSyms.has(name)) return name;
			wx::String r("Nr_");
			r.append(name);
			return r;
		}
		wx::String r("Nr");
		r.append(encodeModulePrefix(modPath));
		r.append(encodeLenName(name));
		return r;
	}

	wx::String mangleDeclType(
		wx::List<wx::String> const& modPath,
		wx::String const& name,
		wx::List<wx::Ref<Type>> const& typeArgs
	) const {
		if (typeArgs.isEmpty()) {
			return mangleSymbol(modPath, name);
		}
		if (modPath.isEmpty() && name == "Box" && typeArgs.count() == 1) {
			wx::String r("NrB");
			r.append(encodeTypeInner(typeArgs[0]));
			return r;
		}
		if (modPath.isEmpty() && name == "WeakRef" && typeArgs.count() == 1) {
			wx::String r("NrW");
			r.append(encodeTypeInner(typeArgs[0]));
			return r;
		}
		if (modPath.isEmpty() && name == "Array" && typeArgs.count() == 1) {
			wx::String r("NrA");
			r.append(encodeTypeInner(typeArgs[0]));
			return r;
		}
		if (modPath.isEmpty() && name == "HashTable" && typeArgs.count() == 2) {
			wx::String r("NrH");
			r.append(encodeTypeInner(typeArgs[0]));
			r.append(encodeTypeInner(typeArgs[1]));
			return r;
		}
		wx::String r("Nr");
		if (!modPath.isEmpty()) {
			r.append(encodeModulePrefix(modPath));
		}
		r.append(encodeLenName(name));
		r.append("Q");
		r.append(wx::int64ToString(typeArgs.count()));
		r.append("x");
		for (int i = 0; i < typeArgs.count(); i++) {
			r.append(encodeTypeInner(typeArgs[i]));
		}
		return r;
	}

	// Inner name without leading "Nr" for m/c/d/n/pg/ps prefixes
	wx::String innerDeclName(wx::String const& mangled) const {
		if (mangled.startsWith("Nr_")) {
			wx::String name(mangled.count() - 3, mangled.ptr() + 3);
			return encodeLenName(name);
		}
		if (mangled.startsWith("Nr")) {
			return wx::String(mangled.count() - 2, mangled.ptr() + 2);
		}
		return mangled;
	}

	wx::String mangleTypeInnerFromType(wx::Ref<Type> const& type) const {
		if (type == nullptr) return "4Void";
		if (type->kind == TypeKind::Unit) {
			return encodeLenName(static_cast<UnitType*>(type.ptr())->symbol);
		}
		return encodeTypeInner(type);
	}

	bool isStringType(wx::Ref<Type> const& type) const {
		if (type == nullptr) return false;
		if (type->kind == TypeKind::Paren) return isStringType(static_cast<ParenType*>(type.ptr())->inner);
		return type->kind == TypeKind::Unit && static_cast<UnitType*>(type.ptr())->symbol == "String";
	}

	bool isWeakRefType(wx::Ref<Type> const& type) const {
		if (type == nullptr) return false;
		if (type->kind == TypeKind::Paren) return isWeakRefType(static_cast<ParenType*>(type.ptr())->inner);
		if (type->kind != TypeKind::Generic) return false;
		auto* gt = static_cast<GenericType*>(type.ptr());
		if (gt->base != nullptr && gt->base->kind == TypeKind::Unit) {
			return static_cast<UnitType*>(gt->base.ptr())->symbol == "WeakRef";
		}
		return false;
	}

	bool isArrayType(wx::Ref<Type> const& type, wx::Ref<Type>* outElem = nullptr) const {
		if (type == nullptr) return false;
		if (type->kind == TypeKind::Paren) return isArrayType(static_cast<ParenType*>(type.ptr())->inner, outElem);
		if (type->kind == TypeKind::Array) {
			if (outElem != nullptr) *outElem = static_cast<ArrayType*>(type.ptr())->element;
			return true;
		}
		if (type->kind == TypeKind::Generic) {
			auto* gt = static_cast<GenericType*>(type.ptr());
			if (gt->base != nullptr && gt->base->kind == TypeKind::Unit &&
				static_cast<UnitType*>(gt->base.ptr())->symbol == "Array" &&
				gt->args.count() == 1) {
				if (outElem != nullptr) *outElem = gt->args[0];
				return true;
			}
		}
		return false;
	}

	bool isHashTableType(wx::Ref<Type> const& type, wx::Ref<Type>* outKey = nullptr, wx::Ref<Type>* outVal = nullptr) const {
		if (type == nullptr) return false;
		if (type->kind == TypeKind::Paren) return isHashTableType(static_cast<ParenType*>(type.ptr())->inner, outKey, outVal);
		if (type->kind == TypeKind::HashTable) {
			auto* ht = static_cast<HashTableType*>(type.ptr());
			if (outKey != nullptr) *outKey = ht->key;
			if (outVal != nullptr) *outVal = ht->value;
			return true;
		}
		if (type->kind == TypeKind::Generic) {
			auto* gt = static_cast<GenericType*>(type.ptr());
			if (gt->base != nullptr && gt->base->kind == TypeKind::Unit &&
				static_cast<UnitType*>(gt->base.ptr())->symbol == "HashTable" &&
				gt->args.count() == 2) {
				if (outKey != nullptr) *outKey = gt->args[0];
				if (outVal != nullptr) *outVal = gt->args[1];
				return true;
			}
		}
		return false;
	}

	// Returns true ONLY for heap-allocated Nr_Object* reference types (Class, Closure, Error, and Optional of them)
	bool isStrongRefType(wx::Ref<Type> const& type) const {
		if (type == nullptr) return false;
		switch (type->kind) {
			case TypeKind::Closure:
				return true;
			case TypeKind::Optional:
				return isStrongRefType(static_cast<OptionalType*>(type.ptr())->inner);
			case TypeKind::Paren:
				return isStrongRefType(static_cast<ParenType*>(type.ptr())->inner);
			case TypeKind::Unit: {
				wx::String const& s = static_cast<UnitType*>(type.ptr())->symbol;
				if (s == "Error") return true;
				if (s == "String") return false;
				wx::String m = mangleSymbol({}, s);
				return classTable.has(m);
			}
			case TypeKind::Member: {
				wx::String m = wx::String("Nr") + encodeTypeInner(type);
				return classTable.has(m);
			}
			case TypeKind::Generic: {
				wx::String m = wx::String("Nr") + encodeTypeInner(type);
				if (classTable.has(m)) return true;
				auto* gt = static_cast<GenericType*>(type.ptr());
				if (gt->base != nullptr && gt->base->kind == TypeKind::Unit &&
					static_cast<UnitType*>(gt->base.ptr())->symbol == "Box") {
					return true;
				}
				return false;
			}
			default:
				return false;
		}
	}

	bool isManagedStruct(wx::String const& m, wx::HashTable<wx::String, bool>& visited) const {
		if (visited.has(m)) return false;
		visited.set(m, true);
		TypeRegistryEntry const* e = structTable.getOrNull(m);
		if (e == nullptr || e->decl == nullptr || e->decl->kind != NodeKind::StructDecl) return false;
		auto* st = static_cast<StructDecl*>(e->decl);
		if (foreignTypeSyms.has(st->name)) return false;
		for (int i = 0; i < st->members.count(); i++) {
			wx::Ref<Node> mem = st->members[i];
			if (mem == nullptr) continue;
			if (mem->kind == NodeKind::DestroyDecl) return true;
			if (mem->kind == NodeKind::Decl) {
				auto* fd = static_cast<Decl*>(mem.ptr());
				wx::Ref<Type> ft = fd->type ? fd->type : (fd->typeLiteral ? fd->typeLiteral->type : nullptr);
				if (isManagedTypeImpl(ft, visited)) return true;
			}
		}
		return false;
	}

	bool isManagedStruct(wx::String const& m) const {
		wx::HashTable<wx::String, bool> visited;
		return isManagedStruct(m, visited);
	}

	bool isManagedTypeImpl(wx::Ref<Type> const& type, wx::HashTable<wx::String, bool>& visited) const {
		if (type == nullptr) return false;
		switch (type->kind) {
			case TypeKind::Paren:
				return isManagedTypeImpl(static_cast<ParenType*>(type.ptr())->inner, visited);
			case TypeKind::Closure:
			case TypeKind::Array:
			case TypeKind::HashTable:
			case TypeKind::Error:
				return true;
			case TypeKind::Optional:
				return isManagedTypeImpl(static_cast<OptionalType*>(type.ptr())->inner, visited);
			case TypeKind::Tuple: {
				auto* tt = static_cast<TupleType*>(type.ptr());
				for (int i = 0; i < tt->elements.count(); i++) {
					if (isManagedTypeImpl(tt->elements[i].type, visited)) return true;
				}
				return false;
			}
			case TypeKind::Unit: {
				wx::String const& s = static_cast<UnitType*>(type.ptr())->symbol;
				if (s == "String" || s == "Error") return true;
				wx::String m = mangleSymbol({}, s);
				if (classTable.has(m)) return true;
				if (structTable.has(m)) return isManagedStruct(m, visited);
				return false;
			}
			case TypeKind::Member: {
				wx::String m = wx::String("Nr") + encodeTypeInner(type);
				if (classTable.has(m)) return true;
				if (structTable.has(m)) return isManagedStruct(m, visited);
				return false;
			}
			case TypeKind::Generic: {
				if (isWeakRefType(type) || isArrayType(type) || isHashTableType(type)) return true;
				wx::String m = wx::String("Nr") + encodeTypeInner(type);
				if (classTable.has(m)) return true;
				auto* gt = static_cast<GenericType*>(type.ptr());
				if (gt->base != nullptr && gt->base->kind == TypeKind::Unit &&
					static_cast<UnitType*>(gt->base.ptr())->symbol == "Box") {
					return true;
				}
				if (structTable.has(m)) return isManagedStruct(m, visited);
				return false;
			}
			default:
				return false;
		}
	}

	bool isManagedType(wx::Ref<Type> const& type) const {
		wx::HashTable<wx::String, bool> visited;
		return isManagedTypeImpl(type, visited);
	}

	bool isCTypeModule(wx::Ref<Type> const& type, wx::String& outMember) const {
		if (type == nullptr || type->kind != TypeKind::Member) return false;
		auto* mt = static_cast<MemberType*>(type.ptr());
		if (mt->base != nullptr && mt->base->kind == TypeKind::Unit &&
			static_cast<UnitType*>(mt->base.ptr())->symbol == "C") {
			outMember = mt->member;
			return true;
		}
		return false;
	}

	wx::String cType(wx::Ref<Type> const& type) {
		if (type == nullptr) return "void";
		switch (type->kind) {
			case TypeKind::Unknown:
				return "intptr_t";
			case TypeKind::Paren:
				return cType(static_cast<ParenType*>(type.ptr())->inner);
			case TypeKind::Unit: {
				wx::String const& s = static_cast<UnitType*>(type.ptr())->symbol;
				if (s == "Void") return "void";
				if (s == "String") return "Nr_String";
				if (s == "Error") return "Nr_Error*";
				if (isCBuiltinScalar(s)) {
					wx::String r("Nr_");
					r.append(s);
					return r;
				}
				if (foreignTypeSyms.has(s)) return s;
				wx::String m = mangleSymbol({}, s);
				if (classTable.has(m)) {
					m.append("*");
					return m;
				}
				return m;
			}
			case TypeKind::Member: {
				wx::String cMem;
				if (isCTypeModule(type, cMem)) {
					if (cMem == "Bool") return "bool";
					if (cMem == "Char") return "char";
					if (cMem == "Short") return "short";
					if (cMem == "Int") return "int";
					if (cMem == "Long") return "long";
					if (cMem == "LongLong") return "long long";
					if (cMem == "UChar") return "unsigned char";
					if (cMem == "UShort") return "unsigned short";
					if (cMem == "UInt") return "unsigned int";
					if (cMem == "ULong") return "unsigned long";
					if (cMem == "ULongLong") return "unsigned long long";
					if (cMem == "Float") return "float";
					if (cMem == "Double") return "double";
					if (cMem == "LongDouble") return "long double";
					if (cMem == "AnyPointer") return "void*";
					if (cMem == "String") return "const char*";
					if (cMem == "Size") return "size_t";
					if (cMem == "PointerDiff") return "ptrdiff_t";
					return "void*";
				}
				wx::String m = wx::String("Nr") + encodeTypeInner(type);
				if (classTable.has(m)) {
					m.append("*");
					return m;
				}
				return m;
			}
			case TypeKind::Generic: {
				auto* gt = static_cast<GenericType*>(type.ptr());
				if (isWeakRefType(type)) return "Nr_WeakRef";
				wx::Ref<Type> arrElem;
				if (isArrayType(type, &arrElem)) {
					wx::String m = wx::String("Nr") + encodeTypeInner(type);
					ensureArrayType(m, arrElem);
					return m;
				}
				wx::Ref<Type> htKey, htVal;
				if (isHashTableType(type, &htKey, &htVal)) {
					wx::String m = wx::String("Nr") + encodeTypeInner(type);
					ensureHashTableType(m, htKey, htVal);
					return m;
				}
				if (gt->base != nullptr && gt->base->kind == TypeKind::Member) {
					auto* mt = static_cast<MemberType*>(gt->base.ptr());
					if (mt->base != nullptr && mt->base->kind == TypeKind::Unit &&
						static_cast<UnitType*>(mt->base.ptr())->symbol == "C") {
						if (mt->member == "Pointer" && gt->args.count() >= 1) {
							wx::String r = cType(gt->args[0]);
							r.append("*");
							return r;
						}
						if (mt->member == "FuncPointer") {
							return "void*"; // Use typedef or cast
						}
						if (mt->member == "Array" && gt->args.count() >= 1) {
							wx::String r = cType(gt->args[0]);
							r.append("*");
							return r;
						}
					}
				}
				if (gt->base != nullptr && gt->base->kind == TypeKind::Unit &&
					static_cast<UnitType*>(gt->base.ptr())->symbol == "Range") {
					return "Nr_Range";
				}
				wx::String m = wx::String("Nr") + encodeTypeInner(type);
				if (classTable.has(m) || (gt->base != nullptr && gt->base->kind == TypeKind::Unit &&
					static_cast<UnitType*>(gt->base.ptr())->symbol == "Box")) {
					m.append("*");
					return m;
				}
				return m;
			}
			case TypeKind::Array: {
				wx::String m = wx::String("Nr") + encodeTypeInner(type);
				ensureArrayType(m, static_cast<ArrayType*>(type.ptr())->element);
				return m;
			}
			case TypeKind::HashTable: {
				auto* ht = static_cast<HashTableType*>(type.ptr());
				wx::String m = wx::String("Nr") + encodeTypeInner(type);
				ensureHashTableType(m, ht->key, ht->value);
				return m;
			}
			case TypeKind::Optional: {
				auto* ot = static_cast<OptionalType*>(type.ptr());
				if (isStrongRefType(ot->inner)) {
					return cType(ot->inner);
				}
				wx::String m = wx::String("Nr") + encodeTypeInner(type);
				ensureOptionalStruct(m, type);
				return m;
			}
			case TypeKind::Error: {
				wx::String m = wx::String("Nr") + encodeTypeInner(type);
				ensureErrorStruct(m, type);
				return m;
			}
			case TypeKind::Tuple: {
				wx::String m = wx::String("Nr") + encodeTypeInner(type);
				ensureTupleStruct(m, type);
				return m;
			}
			case TypeKind::Closure: {
				wx::String m = wx::String("Nr") + encodeTypeInner(type);
				ensureClosureSigStruct(m, type);
				m.append("*");
				return m;
			}
			default:
				return "void*";
		}
	}

	wx::String cDeclVar(wx::Ref<Type> const& type, wx::String const& varName) {
		if (type != nullptr && type->kind == TypeKind::Generic) {
			auto* gt = static_cast<GenericType*>(type.ptr());
			if (gt->base != nullptr && gt->base->kind == TypeKind::Member) {
				auto* mt = static_cast<MemberType*>(gt->base.ptr());
				if (mt->base != nullptr && mt->base->kind == TypeKind::Unit &&
					static_cast<UnitType*>(mt->base.ptr())->symbol == "C") {
					if (mt->member == "Array" && gt->args.count() >= 2 &&
						gt->args[1]->kind == TypeKind::ConstInt) {
						wx::String r = cType(gt->args[0]);
						r.append(" ");
						r.append(varName);
						r.append("[");
						r.append(wx::int64ToString(static_cast<ConstIntType*>(gt->args[1].ptr())->value));
						r.append("]");
						return r;
					}
					if (mt->member == "FuncPointer" && gt->args.count() >= 1) {
						wx::String r = cType(gt->args[gt->args.count() - 1]);
						r.append(" (*");
						r.append(varName);
						r.append(")(");
						if (gt->args.count() == 1) {
							r.append("void");
						} else {
							for (int i = 0; i < gt->args.count() - 1; i++) {
								if (i > 0) r.append(", ");
								r.append(cType(gt->args[i]));
							}
						}
						r.append(")");
						return r;
					}
				}
			}
		}
		wx::String r = cType(type);
		r.append(" ");
		r.append(varName);
		return r;
	}

	void ensureClosureSigStruct(wx::String const& m, wx::Ref<Type> const& type) {
		if (emittedClosureSigs.has(m)) return;
		emittedClosureSigs.set(m, true);
		closureSigTypes.set(m, type);
	}

	void ensureOptionalStruct(wx::String const& m, wx::Ref<Type> const& type) {
		if (emittedOptionalSigs.has(m)) return;
		emittedOptionalSigs.set(m, true);
		optionalSigTypes.set(m, type);
	}

	void ensureErrorStruct(wx::String const& m, wx::Ref<Type> const& type) {
		if (emittedErrorSigs.has(m)) return;
		emittedErrorSigs.set(m, true);
		errorSigTypes.set(m, type);
	}

	void ensureTupleStruct(wx::String const& m, wx::Ref<Type> const& type) {
		if (emittedTupleSigs.has(m)) return;
		emittedTupleSigs.set(m, true);
		tupleSigTypes.set(m, type);
	}

	void ensureArrayType(wx::String const& m, wx::Ref<Type> const& elemType) {
		if (emittedArraySigs.has(m)) return;
		emittedArraySigs.set(m, true);
		arrayElemTypes.set(m, elemType);
		cType(elemType);
	}

	void ensureHashTableType(wx::String const& m, wx::Ref<Type> const& keyType, wx::Ref<Type> const& valType) {
		if (emittedHashTableSigs.has(m)) return;
		emittedHashTableSigs.set(m, true);
		hashTableKeyTypes.set(m, keyType);
		hashTableValTypes.set(m, valType);
		cType(keyType);
		cType(valType);
	}

	// ---- Pass 1: Discover all types & declarations ----

	void discoverAll() {
		for (int s = 0; s < allSources.count(); s++) {
			wx::List<wx::String> const& mp = allSources[s].modulePath;
			if (!mp.isEmpty()) {
				knownModules.set(mp[0], true);
			}
		}
		knownModules.set("C", true);
		knownModules.set("OS", true);
		for (int s = 0; s < allSources.count(); s++) {
			wx::Ref<Node> root = allSources[s].root;
			if (root == nullptr || root->kind != NodeKind::Source) continue;
			auto* src = static_cast<Source*>(root.ptr());
			wx::List<wx::String> const& mp = allSources[s].modulePath;
			for (int i = 0; i < src->body.count(); i++) {
				discoverStmt(mp, src->body[i], false);
			}
		}
		buildClassOrder();
	}

	void discoverStmt(wx::List<wx::String> const& modPath, wx::Ref<Node> const& stmt, bool isForeign) {
		if (stmt == nullptr) return;
		switch (stmt->kind) {
			case NodeKind::ForeignDecl: {
				auto* fg = static_cast<ForeignDecl*>(stmt.ptr());
				for (int i = 0; i < fg->body.count(); i++) {
					discoverStmt(modPath, fg->body[i], true);
				}
				break;
			}
			case NodeKind::ClassDecl: {
				auto* cl = static_cast<ClassDecl*>(stmt.ptr());
				if (!cl->typeParams.isEmpty()) return;
				wx::List<wx::String> const& mp = cl->modulePath.isEmpty() ? modPath : cl->modulePath;
				wx::String mName = mangleDeclType(mp, cl->name, cl->materializedTypeArgs);
				if (!classTable.has(mName)) {
					TypeRegistryEntry e;
					e.decl = cl;
					e.modulePath = mp;
					e.mangledName = mName;
					e.typeId = nextTypeId++;
					for (int m = 0; m < cl->members.count(); m++) {
						if (cl->members[m] == nullptr) continue;
						if (cl->members[m]->kind == NodeKind::CreateDecl) {
							createDeclMap.set(mName, static_cast<CreateDecl*>(cl->members[m].ptr()));
						} else if (cl->members[m]->kind == NodeKind::FuncDecl) {
							auto* fn = static_cast<FuncDecl*>(cl->members[m].ptr());
							if (fn->typeParams.isEmpty()) {
								wx::String fnM = wx::String("Nrm") + innerDeclName(mName) + "_" + fn->name;
								if (!fn->materializedTypeArgs.isEmpty()) {
									fnM.append("Q");
									fnM.append(wx::int64ToString(fn->materializedTypeArgs.count()));
									fnM.append("x");
									for (int a = 0; a < fn->materializedTypeArgs.count(); a++) {
										fnM.append(encodeTypeInner(fn->materializedTypeArgs[a]));
									}
								}
								funcDeclMap.set(fnM, fn);
							}
						}
					}
					if (cl->baseType != nullptr && cl->baseType->type != nullptr) {
						e.baseMangledName = wx::String("Nr") + encodeTypeInner(cl->baseType->type);
						if (cl->baseType->type->kind == TypeKind::Unit) {
							e.baseMangledName = mangleSymbol(mp, static_cast<UnitType*>(cl->baseType->type.ptr())->symbol);
							// Fallback check root if not in mp
							if (!classTable.has(e.baseMangledName)) {
								wx::String rootM = mangleSymbol({}, static_cast<UnitType*>(cl->baseType->type.ptr())->symbol);
								if (classTable.has(rootM)) e.baseMangledName = rootM;
							}
						}
					}
					classTable.set(mName, e);
				}
				break;
			}
			case NodeKind::StructDecl: {
				auto* st = static_cast<StructDecl*>(stmt.ptr());
				if (!st->typeParams.isEmpty()) return;
				if (st->name == "WeakRef") return; // Maps to Nr_WeakRef
				if (st->name == "Array" && st->materializedTypeArgs.count() == 1) {
					wx::String arrM = mangleDeclType({}, "Array", st->materializedTypeArgs);
					ensureArrayType(arrM, st->materializedTypeArgs[0]);
					return;
				}
				if (st->name == "HashTable" && st->materializedTypeArgs.count() == 2) {
					wx::String htM = mangleDeclType({}, "HashTable", st->materializedTypeArgs);
					ensureHashTableType(htM, st->materializedTypeArgs[0], st->materializedTypeArgs[1]);
					return;
				}
				wx::List<wx::String> const& mp = st->modulePath.isEmpty() ? modPath : st->modulePath;
				wx::String mName = isForeign ? st->name : mangleDeclType(mp, st->name, st->materializedTypeArgs);
				if (isForeign) foreignTypeSyms.set(st->name, true);
				if (!structTable.has(mName)) {
					TypeRegistryEntry e;
					e.decl = st;
					e.modulePath = mp;
					e.mangledName = mName;
					structTable.set(mName, e);
					for (int m = 0; m < st->members.count(); m++) {
						if (st->members[m] == nullptr) continue;
						if (st->members[m]->kind == NodeKind::CreateDecl) {
							createDeclMap.set(mName, static_cast<CreateDecl*>(st->members[m].ptr()));
						} else if (st->members[m]->kind == NodeKind::FuncDecl) {
							auto* fn = static_cast<FuncDecl*>(st->members[m].ptr());
							if (fn->typeParams.isEmpty()) {
								wx::String fnM = wx::String("Nrm") + innerDeclName(mName) + "_" + fn->name;
								if (!fn->materializedTypeArgs.isEmpty()) {
									fnM.append("Q");
									fnM.append(wx::int64ToString(fn->materializedTypeArgs.count()));
									fnM.append("x");
									for (int a = 0; a < fn->materializedTypeArgs.count(); a++) {
										fnM.append(encodeTypeInner(fn->materializedTypeArgs[a]));
									}
								}
								funcDeclMap.set(fnM, fn);
							}
						}
					}
				}
				break;
			}
			case NodeKind::UnionDecl: {
				auto* un = static_cast<UnionDecl*>(stmt.ptr());
				wx::List<wx::String> const& mp = un->modulePath.isEmpty() ? modPath : un->modulePath;
				wx::String mName = isForeign ? un->name : mangleSymbol(mp, un->name);
				if (isForeign) foreignTypeSyms.set(un->name, true);
				if (!unionTable.has(mName)) {
					TypeRegistryEntry e;
					e.decl = un;
					e.modulePath = mp;
					e.mangledName = mName;
					unionTable.set(mName, e);
				}
				break;
			}
			case NodeKind::EnumDecl: {
				auto* en = static_cast<EnumDecl*>(stmt.ptr());
				wx::String mName = isForeign ? en->name : mangleSymbol(modPath, en->name);
				if (isForeign) foreignTypeSyms.set(en->name, true);
				if (!enumTable.has(mName)) {
					TypeRegistryEntry e;
					e.decl = en;
					e.modulePath = modPath;
					e.mangledName = mName;
					enumTable.set(mName, e);
					for (int i = 0; i < en->members.count(); i++) {
						wx::String key = mName;
						key.append("::");
						key.append(en->members[i].name);
						wx::String cMem = isForeign ? en->members[i].name : (mName + "_" + en->members[i].name);
						enumMemberToFull.set(key, cMem);
					}
				}
				break;
			}
			case NodeKind::FuncDecl: {
				auto* fn = static_cast<FuncDecl*>(stmt.ptr());
				if (isForeign) {
					foreignSyms.set(fn->name, true);
				} else if (fn->typeParams.isEmpty()) {
					wx::List<wx::String> const& mp = fn->modulePath.isEmpty() ? modPath : fn->modulePath;
					wx::String fnM = mangleDeclType(mp, fn->name, fn->materializedTypeArgs);
					topLevelFuncNames.set(fnM, true);
					funcDeclMap.set(fnM, fn);
				}
				break;
			}
			case NodeKind::Decl: {
				auto* dl = static_cast<Decl*>(stmt.ptr());
				if (isForeign) {
					foreignSyms.set(dl->symbol, true);
				}
				break;
			}
			default:
				break;
		}
	}

	void buildClassOrder() {
		wx::HashTable<wx::String, bool> visited;
		wx::List<wx::String> keys;
		for (auto it = classTable.iterate(); it.hasNext(); it.next()) {
			keys.append(it.get().key);
		}
		for (int i = 0; i < keys.count(); i++) {
			visitClassTopo(keys[i], visited);
		}
	}

	void visitClassTopo(wx::String const& mName, wx::HashTable<wx::String, bool>& visited) {
		if (visited.has(mName)) return;
		visited.set(mName, true);
		TypeRegistryEntry* e = classTable.getOrNull(mName);
		if (e == nullptr) return;
		auto* cl = static_cast<ClassDecl*>(e->decl);
		if (cl->baseType != nullptr && cl->baseType->type != nullptr) {
			wx::String bName = resolveClassMangledFromType(cl->baseType->type, e->modulePath);
			e->baseMangledName = bName;
			if (!bName.isEmpty() && classTable.has(bName)) {
				visitClassTopo(bName, visited);
			}
		}
		classOrder.append(mName);
	}

	wx::String resolveClassMangledFromType(wx::Ref<Type> const& t, wx::List<wx::String> const& contextMod) const {
		if (t == nullptr) return "";
		if (t->kind == TypeKind::Unit) {
			wx::String const& sym = static_cast<UnitType*>(t.ptr())->symbol;
			if (sym == "Error") return "Nr_Error";
			wx::String mMod = mangleSymbol(contextMod, sym);
			if (classTable.has(mMod)) return mMod;
			wx::String mRoot = mangleSymbol({}, sym);
			if (classTable.has(mRoot)) return mRoot;
			return mRoot;
		}
		return wx::String("Nr") + encodeTypeInner(t);
	}

	wx::String resolveStructMangledFromType(wx::Ref<Type> const& t, wx::List<wx::String> const& contextMod) const {
		if (t == nullptr) return "";
		if (t->kind == TypeKind::Unit) {
			wx::String const& sym = static_cast<UnitType*>(t.ptr())->symbol;
			if (foreignTypeSyms.has(sym)) return sym;
			wx::String mMod = mangleSymbol(contextMod, sym);
			if (structTable.has(mMod)) return mMod;
			return mangleSymbol({}, sym);
		}
		return wx::String("Nr") + encodeTypeInner(t);
	}

	// ---- Runtime Preamble ----

	void emitPreamble(wx::String& buf) {
		buf.append(
			"#include <stdio.h>\n"
			"#include <stdlib.h>\n"
			"#include <stdint.h>\n"
			"#include <stdbool.h>\n"
			"#include <stddef.h>\n"
			"#include <string.h>\n"
			"#include <math.h>\n"
			"#include <float.h>\n"
			"#include <inttypes.h>\n\n"
			"static int Nr_cli_argc = 0;\n"
			"static char** Nr_cli_argv = NULL;\n\n"
			"typedef int64_t Nr_Int;\n"
			"typedef int8_t Nr_Int8;\n"
			"typedef int16_t Nr_Int16;\n"
			"typedef int32_t Nr_Int32;\n"
			"typedef int64_t Nr_Int64;\n"
			"typedef uint8_t Nr_UInt8;\n"
			"typedef uint16_t Nr_UInt16;\n"
			"typedef uint32_t Nr_UInt32;\n"
			"typedef uint64_t Nr_UInt64;\n"
			"typedef uint8_t Nr_Byte;\n"
			"typedef uint8_t Nr_Bool;\n"
			"typedef double Nr_Float;\n"
			"typedef float Nr_Float32;\n"
			"typedef double Nr_Float64;\n"
			"typedef void Nr_Void;\n"
			"typedef void* Nr_Null;\n\n"
			"typedef struct Nr_Object Nr_Object;\n"
			"typedef void (*Nr_DestroyFn)(Nr_Object*);\n"
			"struct Nr_Object {\n"
			"    int64_t strong_count;\n"
			"    int64_t weak_count;\n"
			"    uint32_t type_id;\n"
			"    Nr_DestroyFn destroy_fn;\n"
			"};\n\n"
			"static inline void* Nr_retain(void* ptr) {\n"
			"    if (ptr) {\n"
			"        Nr_Object* obj = (Nr_Object*)ptr;\n"
			"        obj->strong_count++;\n"
			"    }\n"
			"    return ptr;\n"
			"}\n\n"
			"static inline void Nr_release(void* ptr) {\n"
			"    if (ptr) {\n"
			"        Nr_Object* obj = (Nr_Object*)ptr;\n"
			"        if (--obj->strong_count == 0) {\n"
			"            if (obj->destroy_fn) obj->destroy_fn(obj);\n"
			"            if (--obj->weak_count == 0) free(obj);\n"
			"        }\n"
			"    }\n"
			"}\n\n"
			"typedef struct Nr_WeakRef {\n"
			"    Nr_Object* ptr;\n"
			"} Nr_WeakRef;\n\n"
			"static inline Nr_WeakRef Nr_weak_create(void* ptr) {\n"
			"    Nr_WeakRef w;\n"
			"    w.ptr = (Nr_Object*)ptr;\n"
			"    if (w.ptr) w.ptr->weak_count++;\n"
			"    return w;\n"
			"}\n\n"
			"static inline Nr_WeakRef Nr_weak_retain(Nr_WeakRef w) {\n"
			"    if (w.ptr) w.ptr->weak_count++;\n"
			"    return w;\n"
			"}\n\n"
			"static inline void Nr_weak_release(Nr_WeakRef w) {\n"
			"    if (w.ptr && --w.ptr->weak_count == 0) free(w.ptr);\n"
			"}\n\n"
			"static inline void* Nr_weak_lock(Nr_WeakRef w) {\n"
			"    if (w.ptr && w.ptr->strong_count > 0) {\n"
			"        w.ptr->strong_count++;\n"
			"        return (void*)w.ptr;\n"
			"    }\n"
			"    return NULL;\n"
			"}\n\n"
			"typedef struct Nr_Range {\n"
			"    Nr_Int start;\n"
			"    Nr_Int end;\n"
			"    Nr_Bool inclusive;\n"
			"} Nr_Range;\n\n"
			"typedef struct Nr_HeapString {\n"
			"    uint64_t ref_count;\n"
			"    uint64_t count;\n"
			"    uint64_t capacity;\n"
			"    char* items;\n"
			"} Nr_HeapString;\n\n"
			"typedef struct Nr_String {\n"
			"    union {\n"
			"        struct {\n"
			"            uint8_t meta;\n"
			"            char inline_data[15];\n"
			"        };\n"
			"        struct {\n"
			"            uint64_t header;\n"
			"            union {\n"
			"                const char* const_ptr;\n"
			"                Nr_HeapString* heap;\n"
			"            };\n"
			"        };\n"
			"    };\n"
			"} Nr_String;\n\n"
			"static inline Nr_String Nr_String_const(const char* ptr, uint64_t len) {\n"
			"    Nr_String s;\n"
			"    s.header = 0x40ULL | (len << 8);\n"
			"    s.const_ptr = ptr;\n"
			"    return s;\n"
			"}\n\n"
			"static inline Nr_String Nr_String_new_len(const char* src, Nr_Int len) {\n"
			"    if (len < 0) len = 0;\n"
			"    Nr_String s = {0};\n"
			"    if (len <= 15) {\n"
			"        s.meta = (uint8_t)len;\n"
			"        if (src && len > 0) memcpy(s.inline_data, src, (size_t)len);\n"
			"        return s;\n"
			"    }\n"
			"    uint64_t cap = (uint64_t)len + 1;\n"
			"    Nr_HeapString* h = (Nr_HeapString*)malloc(sizeof(Nr_HeapString) + (size_t)cap);\n"
			"    h->ref_count = 1;\n"
			"    h->count = (uint64_t)len;\n"
			"    h->capacity = cap;\n"
			"    h->items = (char*)(h + 1);\n"
			"    if (src && len > 0) memcpy(h->items, src, (size_t)len);\n"
			"    h->items[len] = '\\0';\n"
			"    s.header = 0x80ULL;\n"
			"    s.heap = h;\n"
			"    return s;\n"
			"}\n\n"
			"static inline Nr_String Nr_String_new(const char* src) {\n"
			"    Nr_Int len = src ? (Nr_Int)strlen(src) : 0;\n"
			"    return Nr_String_new_len(src, len);\n"
			"}\n\n"
			"static inline Nr_String Nr_String_retain(Nr_String s) {\n"
			"    if ((s.meta >> 6) == 2 && s.heap) s.heap->ref_count++;\n"
			"    return s;\n"
			"}\n\n"
			"static inline void Nr_String_release(Nr_String s) {\n"
			"    if ((s.meta >> 6) == 2 && s.heap && --s.heap->ref_count == 0) free(s.heap);\n"
			"}\n\n"
			"static inline Nr_Int Nr_String_count(Nr_String s) {\n"
			"    uint8_t mode = s.meta >> 6;\n"
			"    if (mode == 0) return (Nr_Int)(s.meta & 0x3F);\n"
			"    if (mode == 1) return (Nr_Int)(s.header >> 8);\n"
			"    return s.heap ? (Nr_Int)s.heap->count : 0;\n"
			"}\n\n"
			"static inline const char* Nr_String_data_ptr(const Nr_String* s) {\n"
			"    uint8_t mode = s->meta >> 6;\n"
			"    if (mode == 0) return s->inline_data;\n"
			"    if (mode == 1) return s->const_ptr ? s->const_ptr : \"\";\n"
			"    return s->heap ? s->heap->items : \"\";\n"
			"}\n\n"
			"static inline const char* Nr_String_cstr(Nr_String s, char buf[16]) {\n"
			"    uint8_t mode = s.meta >> 6;\n"
			"    if (mode == 1) return s.const_ptr ? s.const_ptr : \"\";\n"
			"    if (mode == 2) return s.heap ? s.heap->items : \"\";\n"
			"    uint8_t len = s.meta & 0x3F;\n"
			"    if (len > 15) len = 15;\n"
			"    if (len > 0) memcpy(buf, s.inline_data, len);\n"
			"    buf[len] = '\\0';\n"
			"    return buf;\n"
			"}\n\n"
			"static inline Nr_Byte Nr_String_get(Nr_String s, Nr_Int idx) {\n"
			"    return (Nr_Byte)Nr_String_data_ptr(&s)[idx];\n"
			"}\n\n"
			"static inline char* Nr_String_cow(Nr_String* s) {\n"
			"    uint8_t mode = s->meta >> 6;\n"
			"    if (mode == 0) return s->inline_data;\n"
			"    if (mode == 2 && s->heap && s->heap->ref_count == 1) return s->heap->items;\n"
			"    Nr_Int len = Nr_String_count(*s);\n"
			"    const char* src = Nr_String_data_ptr(s);\n"
			"    Nr_String copy = Nr_String_new_len(src, len);\n"
			"    Nr_String_release(*s);\n"
			"    *s = copy;\n"
			"    return ((s->meta >> 6) == 0) ? s->inline_data : s->heap->items;\n"
			"}\n\n"
			"static inline void Nr_String_set(Nr_String* s, Nr_Int idx, Nr_Byte b) {\n"
			"    Nr_Int len = Nr_String_count(*s);\n"
			"    if (idx < 0 || idx >= len) return;\n"
			"    char* p = Nr_String_cow(s);\n"
			"    p[idx] = (char)b;\n"
			"}\n\n"
			"static inline void Nr_String_append(Nr_String* s, Nr_String other) {\n"
			"    Nr_Int add_len = Nr_String_count(other);\n"
			"    if (add_len == 0) return;\n"
			"    Nr_Int old_len = Nr_String_count(*s);\n"
			"    Nr_Int new_len = old_len + add_len;\n"
			"    const char* other_ptr = Nr_String_data_ptr(&other);\n"
			"    if (new_len <= 15) {\n"
			"        if ((s->meta >> 6) == 0) {\n"
			"            memmove(s->inline_data + old_len, other_ptr, (size_t)add_len);\n"
			"            s->meta = (uint8_t)new_len;\n"
			"            if (new_len < 15) s->inline_data[new_len] = '\\0';\n"
			"        } else {\n"
			"            Nr_String res = {0};\n"
			"            res.meta = (uint8_t)new_len;\n"
			"            if (old_len > 0) memcpy(res.inline_data, Nr_String_data_ptr(s), (size_t)old_len);\n"
			"            memcpy(res.inline_data + old_len, other_ptr, (size_t)add_len);\n"
			"            Nr_String_release(*s);\n"
			"            *s = res;\n"
			"        }\n"
			"        return;\n"
			"    }\n"
			"    if ((s->meta >> 6) == 2 && s->heap && s->heap->ref_count == 1) {\n"
			"        if ((uint64_t)(new_len + 1) <= s->heap->capacity) {\n"
			"            memmove(s->heap->items + old_len, other_ptr, (size_t)add_len);\n"
			"            s->heap->count = (uint64_t)new_len;\n"
			"            s->heap->items[new_len] = '\\0';\n"
			"            return;\n"
			"        }\n"
			"        bool same_heap = ((other.meta >> 6) == 2 && other.heap == s->heap);\n"
			"        uint64_t cap = s->heap->capacity * 2;\n"
			"        if (cap < (uint64_t)new_len + 1) cap = (uint64_t)new_len + 1;\n"
			"        if (same_heap) {\n"
			"            Nr_HeapString* nh = (Nr_HeapString*)malloc(sizeof(Nr_HeapString) + (size_t)cap);\n"
			"            nh->ref_count = 1; nh->count = (uint64_t)new_len; nh->capacity = cap; nh->items = (char*)(nh + 1);\n"
			"            memcpy(nh->items, s->heap->items, (size_t)old_len);\n"
			"            memcpy(nh->items + old_len, other_ptr, (size_t)add_len);\n"
			"            nh->items[new_len] = '\\0';\n"
			"            free(s->heap);\n"
			"            s->heap = nh;\n"
			"        } else {\n"
			"            Nr_HeapString* nh = (Nr_HeapString*)realloc(s->heap, sizeof(Nr_HeapString) + (size_t)cap);\n"
			"            nh->capacity = cap;\n"
			"            nh->items = (char*)(nh + 1);\n"
			"            memcpy(nh->items + old_len, other_ptr, (size_t)add_len);\n"
			"            nh->count = (uint64_t)new_len;\n"
			"            nh->items[new_len] = '\\0';\n"
			"            s->heap = nh;\n"
			"        }\n"
			"        return;\n"
			"    }\n"
			"    uint64_t cap = (uint64_t)new_len + 1;\n"
			"    if (cap < 32) cap = 32;\n"
			"    Nr_HeapString* nh = (Nr_HeapString*)malloc(sizeof(Nr_HeapString) + (size_t)cap);\n"
			"    nh->ref_count = 1; nh->count = (uint64_t)new_len; nh->capacity = cap; nh->items = (char*)(nh + 1);\n"
			"    if (old_len > 0) memcpy(nh->items, Nr_String_data_ptr(s), (size_t)old_len);\n"
			"    memcpy(nh->items + old_len, other_ptr, (size_t)add_len);\n"
			"    nh->items[new_len] = '\\0';\n"
			"    Nr_String_release(*s);\n"
			"    s->header = 0x80ULL;\n"
			"    s->heap = nh;\n"
			"}\n\n"
			"static inline Nr_String Nr_String_slice(Nr_String s, Nr_Int start, Nr_Int end) {\n"
			"    Nr_Int len = Nr_String_count(s);\n"
			"    if (start < 0) start = 0;\n"
			"    if (end > len) end = len;\n"
			"    if (end < start) end = start;\n"
			"    return Nr_String_new_len(Nr_String_data_ptr(&s) + start, end - start);\n"
			"}\n\n"
			"static inline void Nr_String_append_byte(Nr_String* s, Nr_Byte b) {\n"
			"    char ch = (char)b;\n"
			"    Nr_Int old_len = Nr_String_count(*s);\n"
			"    Nr_Int new_len = old_len + 1;\n"
			"    if (new_len <= 15) {\n"
			"        if ((s->meta >> 6) == 0) {\n"
			"            s->inline_data[old_len] = ch;\n"
			"            s->meta = (uint8_t)new_len;\n"
			"            if (new_len < 15) s->inline_data[new_len] = '\\0';\n"
			"        } else {\n"
			"            Nr_String res = {0};\n"
			"            res.meta = (uint8_t)new_len;\n"
			"            if (old_len > 0) memcpy(res.inline_data, Nr_String_data_ptr(s), (size_t)old_len);\n"
			"            res.inline_data[old_len] = ch;\n"
			"            Nr_String_release(*s);\n"
			"            *s = res;\n"
			"        }\n"
			"        return;\n"
			"    }\n"
			"    if ((s->meta >> 6) == 2 && s->heap && s->heap->ref_count == 1) {\n"
			"        if ((uint64_t)(new_len + 1) <= s->heap->capacity) {\n"
			"            s->heap->items[old_len] = ch;\n"
			"            s->heap->count = (uint64_t)new_len;\n"
			"            s->heap->items[new_len] = '\\0';\n"
			"            return;\n"
			"        }\n"
			"        uint64_t cap = s->heap->capacity * 2;\n"
			"        if (cap < (uint64_t)new_len + 1) cap = (uint64_t)new_len + 1;\n"
			"        Nr_HeapString* nh = (Nr_HeapString*)realloc(s->heap, sizeof(Nr_HeapString) + (size_t)cap);\n"
			"        nh->capacity = cap;\n"
			"        nh->items = (char*)(nh + 1);\n"
			"        nh->items[old_len] = ch;\n"
			"        nh->count = (uint64_t)new_len;\n"
			"        nh->items[new_len] = '\\0';\n"
			"        s->heap = nh;\n"
			"        return;\n"
			"    }\n"
			"    uint64_t cap = (uint64_t)new_len + 1;\n"
			"    if (cap < 32) cap = 32;\n"
			"    Nr_HeapString* nh = (Nr_HeapString*)malloc(sizeof(Nr_HeapString) + (size_t)cap);\n"
			"    nh->ref_count = 1; nh->count = (uint64_t)new_len; nh->capacity = cap; nh->items = (char*)(nh + 1);\n"
			"    if (old_len > 0) memcpy(nh->items, Nr_String_data_ptr(s), (size_t)old_len);\n"
			"    nh->items[old_len] = ch;\n"
			"    nh->items[new_len] = '\\0';\n"
			"    Nr_String_release(*s);\n"
			"    s->header = 0x80ULL;\n"
			"    s->heap = nh;\n"
			"}\n\n"
			"static inline Nr_Bool Nr_String_startsWith(Nr_String s, Nr_String prefix) {\n"
			"    Nr_Int ls = Nr_String_count(s);\n"
			"    Nr_Int lp = Nr_String_count(prefix);\n"
			"    if (lp == 0) return 1;\n"
			"    if (ls < lp) return 0;\n"
			"    return memcmp(Nr_String_data_ptr(&s), Nr_String_data_ptr(&prefix), (size_t)lp) == 0 ? 1 : 0;\n"
			"}\n\n"
			"static inline Nr_Bool Nr_String_endsWith(Nr_String s, Nr_String suffix) {\n"
			"    Nr_Int ls = Nr_String_count(s);\n"
			"    Nr_Int lsf = Nr_String_count(suffix);\n"
			"    if (lsf == 0) return 1;\n"
			"    if (ls < lsf) return 0;\n"
			"    return memcmp(Nr_String_data_ptr(&s) + (ls - lsf), Nr_String_data_ptr(&suffix), (size_t)lsf) == 0 ? 1 : 0;\n"
			"}\n\n"
			"static inline Nr_Int Nr_String_compare(Nr_String a, Nr_String b) {\n"
			"    Nr_Int la = Nr_String_count(a);\n"
			"    Nr_Int lb = Nr_String_count(b);\n"
			"    Nr_Int minLen = la < lb ? la : lb;\n"
			"    if (minLen > 0) {\n"
			"        int c = memcmp(Nr_String_data_ptr(&a), Nr_String_data_ptr(&b), (size_t)minLen);\n"
			"        if (c != 0) return c < 0 ? -1 : 1;\n"
			"    }\n"
			"    if (la < lb) return -1;\n"
			"    if (la > lb) return 1;\n"
			"    return 0;\n"
			"}\n\n"
			"static inline Nr_Bool Nr_String_eq(Nr_String a, Nr_String b) {\n"
			"    Nr_Int la = Nr_String_count(a);\n"
			"    Nr_Int lb = Nr_String_count(b);\n"
			"    if (la != lb) return 0;\n"
			"    if (la == 0) return 1;\n"
			"    return memcmp(Nr_String_data_ptr(&a), Nr_String_data_ptr(&b), (size_t)la) == 0;\n"
			"}\n\n"
			"static inline Nr_String Nr_String_fromInt(Nr_Int v) {\n"
			"    char buf[64];\n"
			"    int len = snprintf(buf, sizeof(buf), \"%\" PRId64, v);\n"
			"    return Nr_String_new_len(buf, len > 0 ? (Nr_Int)len : 0);\n"
			"}\n\n"
			"static inline Nr_String Nr_String_fromFloat(Nr_Float v) {\n"
			"    char buf[64];\n"
			"    int len = snprintf(buf, sizeof(buf), \"%g\", v);\n"
			"    return Nr_String_new_len(buf, len > 0 ? (Nr_Int)len : 0);\n"
			"}\n\n"
			"static inline Nr_String Nr_String_fromBool(Nr_Bool v) {\n"
			"    return v ? Nr_String_const(\"true\", 4) : Nr_String_const(\"false\", 5);\n"
			"}\n\n"
			"static inline Nr_String Nr_String_fromNull(Nr_Null v) {\n"
			"    (void)v;\n"
			"    return Nr_String_const(\"null\", 4);\n"
			"}\n\n"
			"static inline Nr_String Nr_String_concat2(Nr_String a, Nr_String b, bool relA, bool relB) {\n"
			"    Nr_Int la = Nr_String_count(a);\n"
			"    Nr_Int lb = Nr_String_count(b);\n"
			"    Nr_Int total = la + lb;\n"
			"    Nr_String res = {0};\n"
			"    if (total <= 15) {\n"
			"        res.meta = (uint8_t)total;\n"
			"        if (la > 0) memcpy(res.inline_data, Nr_String_data_ptr(&a), (size_t)la);\n"
			"        if (lb > 0) memcpy(res.inline_data + la, Nr_String_data_ptr(&b), (size_t)lb);\n"
			"    } else {\n"
			"        uint64_t cap = (uint64_t)total + 1;\n"
			"        Nr_HeapString* nh = (Nr_HeapString*)malloc(sizeof(Nr_HeapString) + (size_t)cap);\n"
			"        nh->ref_count = 1; nh->count = (uint64_t)total; nh->capacity = cap; nh->items = (char*)(nh + 1);\n"
			"        if (la > 0) memcpy(nh->items, Nr_String_data_ptr(&a), (size_t)la);\n"
			"        if (lb > 0) memcpy(nh->items + la, Nr_String_data_ptr(&b), (size_t)lb);\n"
			"        nh->items[total] = '\\0';\n"
			"        res.header = 0x80ULL;\n"
			"        res.heap = nh;\n"
			"    }\n"
			"    if (relA) Nr_String_release(a);\n"
			"    if (relB) Nr_String_release(b);\n"
			"    return res;\n"
			"}\n\n"
			"static inline void Nr_print(Nr_String s) {\n"
			"    Nr_Int len = Nr_String_count(s);\n"
			"    const char* p = Nr_String_data_ptr(&s);\n"
			"    printf(\"%.*s\\n\", (int)len, p ? p : \"\");\n"
			"}\n\n"
			"typedef struct Nr_Error {\n"
			"    Nr_Object _base;\n"
			"    Nr_String Nr_message;\n"
			"} Nr_Error;\n\n"
			"static void Nrd_Error(Nr_Object* o) {\n"
			"    Nr_Error* e = (Nr_Error*)o;\n"
			"    Nr_String_release(e->Nr_message);\n"
			"}\n\n"
			"static Nr_Error* Nrn_Error(Nr_String msg) {\n"
			"    Nr_Error* e = (Nr_Error*)calloc(1, sizeof(Nr_Error));\n"
			"    e->_base.strong_count = 1;\n"
			"    e->_base.weak_count = 1;\n"
			"    e->_base.type_id = 4;\n"
			"    e->_base.destroy_fn = Nrd_Error;\n"
			"    e->Nr_message = Nr_String_retain(msg);\n"
			"    return e;\n"
			"}\n\n"
		);
	}

	// ---- Type / Struct / Class / Vtable / RTTI Emission ----

	bool isClosureClass(ClassDecl* cl) const {
		return cl->name.startsWith("__Closure_");
	}

	FuncDecl* findClosureCallMethod(ClassDecl* cl) const {
		for (int i = 0; i < cl->members.count(); i++) {
			if (cl->members[i] != nullptr && cl->members[i]->kind == NodeKind::FuncDecl) {
				auto* fn = static_cast<FuncDecl*>(cl->members[i].ptr());
				if (fn->name == "call") return fn;
			}
		}
		return nullptr;
	}

	wx::String findRootBaseClass(wx::String const& mName) {
		wx::String cur = mName;
		int guard = 0;
		while (guard++ < 64) {
			TypeRegistryEntry* e = classTable.getOrNull(cur);
			if (e == nullptr || e->baseMangledName.isEmpty() || !classTable.has(e->baseMangledName)) {
				return cur;
			}
			cur = e->baseMangledName;
		}
		return cur;
	}

	bool classNeedsVTable(wx::String const& mName) {
		wx::String root = findRootBaseClass(mName);
		TypeRegistryEntry* re = classTable.getOrNull(root);
		if (re == nullptr) return false;
		auto* cl = static_cast<ClassDecl*>(re->decl);
		if (cl->isOpen) return true;
		for (int i = 0; i < cl->members.count(); i++) {
			if (cl->members[i] != nullptr && cl->members[i]->kind == NodeKind::FuncDecl) {
				if (static_cast<FuncDecl*>(cl->members[i].ptr())->isOpen) return true;
			}
		}
		return false;
	}

	void collectVTableMethods(wx::String const& mName, wx::List<FuncDecl*>& outMethods, wx::List<wx::String>& outOwnerClass) {
		TypeRegistryEntry* e = classTable.getOrNull(mName);
		if (e == nullptr) return;
		if (!e->baseMangledName.isEmpty() && classTable.has(e->baseMangledName)) {
			collectVTableMethods(e->baseMangledName, outMethods, outOwnerClass);
		}
		auto* cl = static_cast<ClassDecl*>(e->decl);
		for (int i = 0; i < cl->members.count(); i++) {
			if (cl->members[i] == nullptr || cl->members[i]->kind != NodeKind::FuncDecl) continue;
			auto* fn = static_cast<FuncDecl*>(cl->members[i].ptr());
			if (!fn->typeParams.isEmpty()) continue;
			if (!fn->isOpen && !fn->isOverride) continue;
			int found = -1;
			for (int k = 0; k < outMethods.count(); k++) {
				if (outMethods[k]->name == fn->name) {
					found = k;
					break;
				}
			}
			if (found >= 0) {
				outMethods[found] = fn;
				outOwnerClass[found] = mName;
			} else {
				outMethods.append(fn);
				outOwnerClass.append(mName);
			}
		}
	}

	wx::String emitRetainExpr(wx::Ref<Type> const& type, wx::String const& expr) {
		if (type == nullptr) return expr;
		if (type->kind == TypeKind::Paren) return emitRetainExpr(static_cast<ParenType*>(type.ptr())->inner, expr);
		if (isStrongRefType(type)) {
			return wx::String("((") + cType(type) + ")Nr_retain(" + expr + "))";
		}
		if (isStringType(type)) {
			return wx::String("Nr_String_retain(") + expr + ")";
		}
		if (isWeakRefType(type)) {
			return wx::String("Nr_weak_retain(") + expr + ")";
		}
		if (isManagedType(type)) {
			wx::String m = cType(type);
			return wx::String("Nrra") + innerDeclName(m) + "(" + expr + ")";
		}
		return expr;
	}

	wx::String emitReleaseStmt(wx::Ref<Type> const& type, wx::String const& expr) {
		if (type == nullptr) return "";
		if (type->kind == TypeKind::Paren) return emitReleaseStmt(static_cast<ParenType*>(type.ptr())->inner, expr);
		if (isStrongRefType(type)) {
			return wx::String("Nr_release(") + expr + ");";
		}
		if (isStringType(type)) {
			return wx::String("Nr_String_release(") + expr + ");";
		}
		if (isWeakRefType(type)) {
			return wx::String("Nr_weak_release(") + expr + ");";
		}
		if (isManagedType(type)) {
			wx::String m = cType(type);
			return wx::String("Nrrr") + innerDeclName(m) + "(" + expr + ");";
		}
		return "";
	}

	void emitHashKeyCode(wx::String& buf, wx::Ref<Type> const& keyT, wx::String const& varExpr, int depth = 0) {
		if (keyT != nullptr && keyT->kind == TypeKind::Paren) {
			emitHashKeyCode(buf, static_cast<ParenType*>(keyT.ptr())->inner, varExpr, depth);
			return;
		}
		if (isStringType(keyT)) {
			wx::String sl = wx::String("_sl") + wx::int64ToString(depth);
			wx::String sp = wx::String("_sp") + wx::int64ToString(depth);
			wx::String hi = wx::String("_hi") + wx::int64ToString(depth);
			buf.append("    { Nr_Int "); buf.append(sl); buf.append(" = Nr_String_count("); buf.append(varExpr); buf.append("); ");
			buf.append("const char* "); buf.append(sp); buf.append(" = Nr_String_data_ptr(&("); buf.append(varExpr); buf.append(")); ");
			buf.append("for (Nr_Int "); buf.append(hi); buf.append(" = 0; "); buf.append(hi); buf.append(" < "); buf.append(sl); buf.append("; "); buf.append(hi); buf.append("++) { ");
			buf.append("_h ^= (uint8_t)"); buf.append(sp); buf.append("["); buf.append(hi); buf.append("]; _h *= 1099511628211ULL; } }\n");
			return;
		}
		if (keyT != nullptr && keyT->kind == TypeKind::Tuple) {
			auto* tt = static_cast<TupleType*>(keyT.ptr());
			for (int i = 0; i < tt->elements.count(); i++) {
				wx::String fn("Nr_");
				if (!tt->elements[i].name.isEmpty()) fn.append(tt->elements[i].name);
				else {
					char ch[2] = {(char)('a' + i), 0};
					fn.append(ch);
				}
				emitHashKeyCode(buf, tt->elements[i].type, wx::String("(") + varExpr + "." + fn + ")", depth + i + 1);
			}
			return;
		}
		if (keyT != nullptr && (keyT->kind == TypeKind::Unit || keyT->kind == TypeKind::Member || keyT->kind == TypeKind::Generic)) {
			wx::String sm = resolveStructMangledFromType(keyT, curModulePath);
			TypeRegistryEntry* se = structTable.getOrNull(sm);
			if (se != nullptr && !foreignTypeSyms.has(static_cast<StructDecl*>(se->decl)->name)) {
				auto* st = static_cast<StructDecl*>(se->decl);
				for (int i = 0; i < st->members.count(); i++) {
					if (st->members[i] != nullptr && st->members[i]->kind == NodeKind::Decl) {
						auto* fd = static_cast<Decl*>(st->members[i].ptr());
						wx::Ref<Type> ft = fd->type ? fd->type : (fd->typeLiteral ? fd->typeLiteral->type : nullptr);
						emitHashKeyCode(buf, ft, wx::String("(") + varExpr + ".Nr_" + fd->symbol + ")", depth + i + 1);
					}
				}
				return;
			}
		}
		if (keyT != nullptr && keyT->kind == TypeKind::Unit) {
			wx::String const& s = static_cast<UnitType*>(keyT.ptr())->symbol;
			if (s == "Float" || s == "Float32" || s == "Float64") {
				wx::String fv = wx::String("_fv") + wx::int64ToString(depth);
				wx::String hp = wx::String("_hp") + wx::int64ToString(depth);
				wx::String hi = wx::String("_hi") + wx::int64ToString(depth);
				buf.append("    { double "); buf.append(fv); buf.append(" = (double)("); buf.append(varExpr); buf.append("); if ("); buf.append(fv); buf.append(" == 0.0) "); buf.append(fv); buf.append(" = 0.0; ");
				buf.append("const uint8_t* "); buf.append(hp); buf.append(" = (const uint8_t*)&"); buf.append(fv); buf.append("; ");
				buf.append("for (size_t "); buf.append(hi); buf.append(" = 0; "); buf.append(hi); buf.append(" < sizeof("); buf.append(fv); buf.append("); "); buf.append(hi); buf.append("++) { ");
				buf.append("_h ^= "); buf.append(hp); buf.append("["); buf.append(hi); buf.append("]; _h *= 1099511628211ULL; } }\n");
				return;
			}
		}
		wx::String kv = wx::String("_kv") + wx::int64ToString(depth);
		wx::String hp = wx::String("_hp") + wx::int64ToString(depth);
		wx::String hi = wx::String("_hi") + wx::int64ToString(depth);
		buf.append("    { "); buf.append(cType(keyT)); buf.append(" "); buf.append(kv); buf.append(" = "); buf.append(varExpr); buf.append("; ");
		buf.append("const uint8_t* "); buf.append(hp); buf.append(" = (const uint8_t*)&"); buf.append(kv); buf.append("; ");
		buf.append("for (size_t "); buf.append(hi); buf.append(" = 0; "); buf.append(hi); buf.append(" < sizeof("); buf.append(kv); buf.append("); "); buf.append(hi); buf.append("++) { ");
		buf.append("_h ^= "); buf.append(hp); buf.append("["); buf.append(hi); buf.append("]; _h *= 1099511628211ULL; } }\n");
	}

	wx::String emitKeyEqExpr(wx::Ref<Type> const& keyT, wx::String const& aExpr, wx::String const& bExpr) {
		if (keyT != nullptr && keyT->kind == TypeKind::Paren) {
			return emitKeyEqExpr(static_cast<ParenType*>(keyT.ptr())->inner, aExpr, bExpr);
		}
		if (isStringType(keyT)) {
			return wx::String("Nr_String_eq(") + aExpr + ", " + bExpr + ")";
		}
		if (keyT != nullptr && keyT->kind == TypeKind::Tuple) {
			auto* tt = static_cast<TupleType*>(keyT.ptr());
			if (tt->elements.isEmpty()) return "1";
			wx::String res("(");
			for (int i = 0; i < tt->elements.count(); i++) {
				if (i > 0) res.append(" && ");
				wx::String fn("Nr_");
				if (!tt->elements[i].name.isEmpty()) fn.append(tt->elements[i].name);
				else {
					char ch[2] = {(char)('a' + i), 0};
					fn.append(ch);
				}
				res.append(emitKeyEqExpr(tt->elements[i].type, aExpr + "." + fn, bExpr + "." + fn));
			}
			res.append(")");
			return res;
		}
		if (keyT != nullptr && (keyT->kind == TypeKind::Unit || keyT->kind == TypeKind::Member || keyT->kind == TypeKind::Generic)) {
			wx::String sm = resolveStructMangledFromType(keyT, curModulePath);
			TypeRegistryEntry* se = structTable.getOrNull(sm);
			if (se != nullptr && !foreignTypeSyms.has(static_cast<StructDecl*>(se->decl)->name)) {
				auto* st = static_cast<StructDecl*>(se->decl);
				wx::String res("(");
				int cnt = 0;
				for (int i = 0; i < st->members.count(); i++) {
					if (st->members[i] != nullptr && st->members[i]->kind == NodeKind::Decl) {
						auto* fd = static_cast<Decl*>(st->members[i].ptr());
						wx::Ref<Type> ft = fd->type ? fd->type : (fd->typeLiteral ? fd->typeLiteral->type : nullptr);
						if (cnt > 0) res.append(" && ");
						res.append(emitKeyEqExpr(ft, aExpr + ".Nr_" + fd->symbol, bExpr + ".Nr_" + fd->symbol));
						cnt++;
					}
				}
				if (cnt == 0) res.append("1");
				res.append(")");
				return res;
			}
		}
		wx::String kc = cType(keyT);
		if (isStrongRefType(keyT) || (keyT != nullptr && keyT->kind == TypeKind::Unit)) {
			return wx::String("(") + aExpr + " == " + bExpr + ")";
		}
		return wx::String("(memcmp(&(") + aExpr + "), &(" + bExpr + "), sizeof(" + kc + ")) == 0)";
	}

	void emitValueTypeTopo(wx::String const& m, wx::HashTable<wx::String, bool>& visited) {
		if (m.isEmpty() || visited.has(m)) return;
		if (!structTable.has(m) && !unionTable.has(m) && !tupleSigTypes.has(m) && !optionalSigTypes.has(m) && !errorSigTypes.has(m)) {
			return;
		}
		visited.set(m, true);

		if (structTable.has(m)) {
			TypeRegistryEntry const& e = structTable[m];
			auto* st = static_cast<StructDecl*>(e.decl);
			bool isForeign = foreignTypeSyms.has(st->name);
			for (int i = 0; i < st->members.count(); i++) {
				if (st->members[i] != nullptr && st->members[i]->kind == NodeKind::Decl) {
					auto* fd = static_cast<Decl*>(st->members[i].ptr());
					wx::Ref<Type> ft = fd->type ? fd->type : (fd->typeLiteral ? fd->typeLiteral->type : nullptr);
					emitValueTypeTopo(cType(ft), visited);
				}
			}
			outTypes.append("struct ");
			outTypes.append(e.mangledName);
			outTypes.append(" {\n");
			int fieldCount = 0;
			for (int i = 0; i < st->members.count(); i++) {
				if (st->members[i] != nullptr && st->members[i]->kind == NodeKind::Decl) {
					auto* fd = static_cast<Decl*>(st->members[i].ptr());
					wx::String fn = isForeign ? fd->symbol : (wx::String("Nr_") + fd->symbol);
					wx::Ref<Type> ft = fd->type ? fd->type : (fd->typeLiteral ? fd->typeLiteral->type : nullptr);
					outTypes.append("    ");
					outTypes.append(cDeclVar(ft, fn));
					outTypes.append(";\n");
					fieldCount++;
				}
			}
			if (fieldCount == 0) outTypes.append("    char _dummy;\n");
			outTypes.append("};\n\n");
			return;
		}

		if (unionTable.has(m)) {
			TypeRegistryEntry const& e = unionTable[m];
			auto* un = static_cast<UnionDecl*>(e.decl);
			bool isForeign = foreignTypeSyms.has(un->name);
			for (int i = 0; i < un->members.count(); i++) {
				if (un->members[i] != nullptr && un->members[i]->kind == NodeKind::Decl) {
					auto* fd = static_cast<Decl*>(un->members[i].ptr());
					wx::Ref<Type> ft = fd->type ? fd->type : (fd->typeLiteral ? fd->typeLiteral->type : nullptr);
					emitValueTypeTopo(cType(ft), visited);
				}
			}
			outTypes.append("union ");
			outTypes.append(e.mangledName);
			outTypes.append(" {\n");
			int fieldCount = 0;
			for (int i = 0; i < un->members.count(); i++) {
				if (un->members[i] != nullptr && un->members[i]->kind == NodeKind::Decl) {
					auto* fd = static_cast<Decl*>(un->members[i].ptr());
					wx::String fn = isForeign ? fd->symbol : (wx::String("Nr_") + fd->symbol);
					wx::Ref<Type> ft = fd->type ? fd->type : (fd->typeLiteral ? fd->typeLiteral->type : nullptr);
					outTypes.append("    ");
					outTypes.append(cDeclVar(ft, fn));
					outTypes.append(";\n");
					fieldCount++;
				}
			}
			if (fieldCount == 0) outTypes.append("    char _dummy;\n");
			outTypes.append("};\n\n");
			return;
		}

		if (tupleSigTypes.has(m)) {
			auto* tt = static_cast<TupleType*>(tupleSigTypes[m].ptr());
			for (int i = 0; i < tt->elements.count(); i++) {
				emitValueTypeTopo(cType(tt->elements[i].type), visited);
			}
			outTypes.append("struct ");
			outTypes.append(m);
			outTypes.append(" {\n");
			for (int i = 0; i < tt->elements.count(); i++) {
				wx::String fn("Nr_");
				if (!tt->elements[i].name.isEmpty()) fn.append(tt->elements[i].name);
				else {
					char ch[2] = {(char)('a' + i), 0};
					fn.append(ch);
				}
				outTypes.append("    ");
				outTypes.append(cDeclVar(tt->elements[i].type, fn));
				outTypes.append(";\n");
			}
			if (tt->elements.isEmpty()) outTypes.append("    char _dummy;\n");
			outTypes.append("};\n\n");
			return;
		}

		if (optionalSigTypes.has(m)) {
			auto* ot = static_cast<OptionalType*>(optionalSigTypes[m].ptr());
			emitValueTypeTopo(cType(ot->inner), visited);
			outTypes.append("struct ");
			outTypes.append(m);
			outTypes.append(" {\n    Nr_Bool has_value;\n    ");
			outTypes.append(cDeclVar(ot->inner, "value"));
			outTypes.append(";\n};\n\n");
			return;
		}

		if (errorSigTypes.has(m)) {
			auto* et = static_cast<ErrorType*>(errorSigTypes[m].ptr());
			bool hasVal = (et->inner != nullptr && !(et->inner->kind == TypeKind::Unit && static_cast<UnitType*>(et->inner.ptr())->symbol == "Void"));
			if (hasVal) {
				emitValueTypeTopo(cType(et->inner), visited);
			}
			outTypes.append("struct ");
			outTypes.append(m);
			outTypes.append(" {\n    Nr_Bool is_error;\n");
			if (hasVal) {
				outTypes.append("    union {\n        ");
				outTypes.append(cDeclVar(et->inner, "value"));
				outTypes.append(";\n        Nr_Error* error;\n    };\n");
			} else {
				outTypes.append("    Nr_Error* error;\n");
			}
			outTypes.append("};\n\n");
			return;
		}
	}

	void emitEnums() {
		for (auto it = enumTable.iterate(); it.hasNext(); it.next()) {
			TypeRegistryEntry const& e = it.get().value;
			auto* en = static_cast<EnumDecl*>(e.decl);
			outTypes.append("typedef enum ");
			outTypes.append(e.mangledName);
			outTypes.append(" {\n");
			for (int i = 0; i < en->members.count(); i++) {
				outTypes.append("    ");
				wx::String cMem = foreignTypeSyms.has(en->name) ? en->members[i].name : (e.mangledName + "_" + en->members[i].name);
				outTypes.append(cMem);
				if (en->members[i].value != nullptr) {
					outTypes.append(" = ");
					outTypes.append(emitExpr(en->members[i].value));
				}
				outTypes.append(",\n");
			}
			outTypes.append("} ");
			outTypes.append(e.mangledName);
			outTypes.append(";\n\n");
		}
	}

	void emitAllTypeDefs() {
		// 1. Discover any nested Tuple/Optional/Error/Array/HashTable types inside structs/unions/classes/closures
		bool changed = true;
		while (changed) {
			changed = false;
			int prevA = arrayElemTypes.count();
			int prevH = hashTableKeyTypes.count();
			int prevT = tupleSigTypes.count();
			int prevO = optionalSigTypes.count();
			int prevE = errorSigTypes.count();
			int prevC = closureSigTypes.count();
			for (auto it = structTable.iterate(); it.hasNext(); it.next()) {
				auto* st = static_cast<StructDecl*>(it.get().value.decl);
				for (int i = 0; i < st->members.count(); i++) {
					if (st->members[i] != nullptr && st->members[i]->kind == NodeKind::Decl) {
						auto* fd = static_cast<Decl*>(st->members[i].ptr());
						cType(fd->type ? fd->type : (fd->typeLiteral ? fd->typeLiteral->type : nullptr));
					}
				}
			}
			for (int i = 0; i < classOrder.count(); i++) {
				auto* cl = static_cast<ClassDecl*>(classTable[classOrder[i]].decl);
				for (int j = 0; j < cl->members.count(); j++) {
					if (cl->members[j] != nullptr && cl->members[j]->kind == NodeKind::Decl) {
						auto* fd = static_cast<Decl*>(cl->members[j].ptr());
						cType(fd->type ? fd->type : (fd->typeLiteral ? fd->typeLiteral->type : nullptr));
					}
				}
			}
			wx::List<wx::String> tKeys;
			for (auto it = tupleSigTypes.iterate(); it.hasNext(); it.next()) tKeys.append(it.get().key);
			for (int i = 0; i < tKeys.count(); i++) {
				auto* tt = static_cast<TupleType*>(tupleSigTypes[tKeys[i]].ptr());
				for (int j = 0; j < tt->elements.count(); j++) cType(tt->elements[j].type);
			}
			wx::List<wx::String> oKeys;
			for (auto it = optionalSigTypes.iterate(); it.hasNext(); it.next()) oKeys.append(it.get().key);
			for (int i = 0; i < oKeys.count(); i++) {
				cType(static_cast<OptionalType*>(optionalSigTypes[oKeys[i]].ptr())->inner);
			}
			wx::List<wx::String> eKeys;
			for (auto it = errorSigTypes.iterate(); it.hasNext(); it.next()) eKeys.append(it.get().key);
			for (int i = 0; i < eKeys.count(); i++) {
				auto* et = static_cast<ErrorType*>(errorSigTypes[eKeys[i]].ptr());
				if (et->inner != nullptr) cType(et->inner);
			}
			wx::List<wx::String> aKeys;
			for (auto it = arrayElemTypes.iterate(); it.hasNext(); it.next()) aKeys.append(it.get().key);
			for (int i = 0; i < aKeys.count(); i++) cType(arrayElemTypes[aKeys[i]]);
			wx::List<wx::String> hKeys;
			for (auto it = hashTableKeyTypes.iterate(); it.hasNext(); it.next()) hKeys.append(it.get().key);
			for (int i = 0; i < hKeys.count(); i++) {
				cType(hashTableKeyTypes[hKeys[i]]);
				cType(hashTableValTypes[hKeys[i]]);
			}
			if (arrayElemTypes.count() != prevA || hashTableKeyTypes.count() != prevH ||
				tupleSigTypes.count() != prevT || optionalSigTypes.count() != prevO ||
				errorSigTypes.count() != prevE || closureSigTypes.count() != prevC) {
				changed = true;
			}
		}

		// 2. Forward typedefs
		for (int i = 0; i < classOrder.count(); i++) {
			wx::String const& m = classOrder[i];
			outTypes.append("typedef struct "); outTypes.append(m); outTypes.append(" "); outTypes.append(m); outTypes.append(";\n");
		}
		for (auto it = structTable.iterate(); it.hasNext(); it.next()) {
			wx::String const& m = it.get().key;
			outTypes.append("typedef struct "); outTypes.append(m); outTypes.append(" "); outTypes.append(m); outTypes.append(";\n");
		}
		for (auto it = unionTable.iterate(); it.hasNext(); it.next()) {
			wx::String const& m = it.get().key;
			outTypes.append("typedef union "); outTypes.append(m); outTypes.append(" "); outTypes.append(m); outTypes.append(";\n");
		}
		for (auto it = arrayElemTypes.iterate(); it.hasNext(); it.next()) {
			wx::String const& m = it.get().key;
			wx::String heapM = wx::String("Nr_Heap") + innerDeclName(m);
			outTypes.append("typedef struct "); outTypes.append(heapM); outTypes.append(" "); outTypes.append(heapM); outTypes.append(";\n");
			outTypes.append("typedef struct "); outTypes.append(m); outTypes.append(" "); outTypes.append(m); outTypes.append(";\n");
		}
		for (auto it = hashTableKeyTypes.iterate(); it.hasNext(); it.next()) {
			wx::String const& m = it.get().key;
			wx::String heapM = wx::String("Nr_Heap") + innerDeclName(m);
			outTypes.append("typedef struct "); outTypes.append(heapM); outTypes.append(" "); outTypes.append(heapM); outTypes.append(";\n");
			outTypes.append("typedef struct "); outTypes.append(m); outTypes.append(" "); outTypes.append(m); outTypes.append(";\n");
		}
		for (auto it = tupleSigTypes.iterate(); it.hasNext(); it.next()) {
			wx::String const& m = it.get().key;
			outTypes.append("typedef struct "); outTypes.append(m); outTypes.append(" "); outTypes.append(m); outTypes.append(";\n");
		}
		for (auto it = optionalSigTypes.iterate(); it.hasNext(); it.next()) {
			wx::String const& m = it.get().key;
			outTypes.append("typedef struct "); outTypes.append(m); outTypes.append(" "); outTypes.append(m); outTypes.append(";\n");
		}
		for (auto it = errorSigTypes.iterate(); it.hasNext(); it.next()) {
			wx::String const& m = it.get().key;
			outTypes.append("typedef struct "); outTypes.append(m); outTypes.append(" "); outTypes.append(m); outTypes.append(";\n");
		}
		outTypes.append("\n");

		// 3. Emit RTTI subclass table
		outTypes.append("static bool Nr_isSubclass(uint32_t child, uint32_t parent) {\n");
		outTypes.append("    if (child == parent) return true;\n");
		for (int i = 0; i < classOrder.count(); i++) {
			TypeRegistryEntry const& e = classTable[classOrder[i]];
			if (!e.baseMangledName.isEmpty()) {
				wx::String curBase = e.baseMangledName;
				int guard = 0;
				while (!curBase.isEmpty() && guard++ < 64) {
					uint32_t bid = (curBase == "Nr_Error") ? 4 : (classTable.has(curBase) ? classTable[curBase].typeId : 0);
					if (bid != 0) {
						outTypes.append("    if (child == ");
						outTypes.append(wx::int64ToString(e.typeId));
						outTypes.append(" && parent == ");
						outTypes.append(wx::int64ToString(bid));
						outTypes.append(") return true;\n");
					}
					if (classTable.has(curBase)) curBase = classTable[curBase].baseMangledName;
					else break;
				}
			}
		}
		outTypes.append("    return false;\n}\n\n");

		// 4. Generic Array<T> and HashTable<K, V> structs (pointer-only, zero-dependency)
		for (auto it = arrayElemTypes.iterate(); it.hasNext(); it.next()) {
			wx::String const& m = it.get().key;
			wx::String inner = innerDeclName(m);
			wx::String heapM = wx::String("Nr_Heap") + inner;
			wx::String elemC = cType(it.get().value);
			outTypes.append("struct "); outTypes.append(heapM); outTypes.append(" {\n");
			outTypes.append("    uint64_t ref_count;\n");
			outTypes.append("    uint64_t count;\n");
			outTypes.append("    uint64_t capacity;\n");
			outTypes.append("    "); outTypes.append(elemC); outTypes.append("* items;\n};\n\n");
			outTypes.append("struct "); outTypes.append(m); outTypes.append(" {\n");
			outTypes.append("    "); outTypes.append(heapM); outTypes.append("* heap;\n};\n\n");
		}
		for (auto it = hashTableKeyTypes.iterate(); it.hasNext(); it.next()) {
			wx::String const& m = it.get().key;
			wx::String inner = innerDeclName(m);
			wx::String heapM = wx::String("Nr_Heap") + inner;
			wx::String keyC = cType(it.get().value);
			wx::String valC = cType(hashTableValTypes[m]);
			outTypes.append("struct "); outTypes.append(heapM); outTypes.append(" {\n");
			outTypes.append("    uint64_t ref_count;\n");
			outTypes.append("    uint64_t count;\n");
			outTypes.append("    uint64_t capacity;\n");
			outTypes.append("    "); outTypes.append(keyC); outTypes.append("* keys;\n");
			outTypes.append("    "); outTypes.append(valC); outTypes.append("* vals;\n");
			outTypes.append("    uint8_t* used;\n};\n\n");
			outTypes.append("struct "); outTypes.append(m); outTypes.append(" {\n");
			outTypes.append("    "); outTypes.append(heapM); outTypes.append("* heap;\n};\n\n");
		}

		// 5. Closure base structs
		for (auto it = closureSigTypes.iterate(); it.hasNext(); it.next()) {
			wx::String const& m = it.get().key;
			auto* ct = static_cast<ClosureType*>(it.get().value.ptr());
			outTypes.append("typedef struct ");
			outTypes.append(m);
			outTypes.append(" {\n    Nr_Object _base;\n    ");
			outTypes.append(cType(ct->returnType));
			outTypes.append(" (*_call)(void*");
			for (int p = 0; p < ct->params.count(); p++) {
				outTypes.append(", ");
				outTypes.append(cType(ct->params[p]));
			}
			outTypes.append(");\n} ");
			outTypes.append(m);
			outTypes.append(";\n\n");
		}

		// 6. Topological value structs (Struct, Union, Tuple, Optional, Error)
		wx::HashTable<wx::String, bool> topoVisited;
		for (auto it = structTable.iterate(); it.hasNext(); it.next()) emitValueTypeTopo(it.get().key, topoVisited);
		for (auto it = unionTable.iterate(); it.hasNext(); it.next()) emitValueTypeTopo(it.get().key, topoVisited);
		for (auto it = tupleSigTypes.iterate(); it.hasNext(); it.next()) emitValueTypeTopo(it.get().key, topoVisited);
		for (auto it = optionalSigTypes.iterate(); it.hasNext(); it.next()) emitValueTypeTopo(it.get().key, topoVisited);
		for (auto it = errorSigTypes.iterate(); it.hasNext(); it.next()) emitValueTypeTopo(it.get().key, topoVisited);

		// 7. Class definitions
		for (int i = 0; i < classOrder.count(); i++) {
			wx::String const& m = classOrder[i];
			TypeRegistryEntry const& e = classTable[m];
			auto* cl = static_cast<ClassDecl*>(e.decl);
			outTypes.append("struct ");
			outTypes.append(m);
			outTypes.append(" {\n");
			if (!e.baseMangledName.isEmpty() && (classTable.has(e.baseMangledName) || e.baseMangledName == "Nr_Error")) {
				outTypes.append("    ");
				outTypes.append(e.baseMangledName);
				outTypes.append(" _super;\n");
			} else {
				outTypes.append("    Nr_Object _base;\n");
				if (isClosureClass(cl)) {
					FuncDecl* callFn = findClosureCallMethod(cl);
					if (callFn != nullptr && callFn->type != nullptr && callFn->type->kind == TypeKind::Closure) {
						auto* ct = static_cast<ClosureType*>(callFn->type.ptr());
						outTypes.append("    ");
						outTypes.append(cType(ct->returnType));
						outTypes.append(" (*_call)(void*");
						for (int p = 0; p < ct->params.count(); p++) {
							outTypes.append(", ");
							outTypes.append(cType(ct->params[p]));
						}
						outTypes.append(");\n");
					}
				} else if (classNeedsVTable(m)) {
					outTypes.append("    const void* _vtable;\n");
				}
			}
			for (int j = 0; j < cl->members.count(); j++) {
				if (cl->members[j] != nullptr && cl->members[j]->kind == NodeKind::Decl) {
					auto* fd = static_cast<Decl*>(cl->members[j].ptr());
					wx::Ref<Type> ft = fd->type ? fd->type : (fd->typeLiteral ? fd->typeLiteral->type : nullptr);
					outTypes.append("    ");
					outTypes.append(cDeclVar(ft, wx::String("Nr_") + fd->symbol));
					outTypes.append(";\n");
				}
			}
			outTypes.append("};\n\n");
		}
	}

	void emitSpecializedTypesAndHelpers() {
		// 1. Managed Struct retain/release (Nrd<inner> body is emitted in emitStructImpl)
		for (auto it = structTable.iterate(); it.hasNext(); it.next()) {
			wx::String const& m = it.get().key;
			if (!isManagedStruct(m)) continue;
			wx::String inner = innerDeclName(m);
			auto* st = static_cast<StructDecl*>(it.get().value.decl);
			wx::String raSig = m + " Nrra" + inner + "(" + m + " _v)";
			wx::String rrSig = wx::String("void Nrrr") + inner + "(" + m + " _v)";
			typeProtos.append("static "); typeProtos.append(raSig); typeProtos.append(";\n");
			typeProtos.append("static "); typeProtos.append(rrSig); typeProtos.append(";\n");

			typeHelpers.append("static "); typeHelpers.append(raSig); typeHelpers.append(" {\n");
			for (int i = 0; i < st->members.count(); i++) {
				if (st->members[i] != nullptr && st->members[i]->kind == NodeKind::Decl) {
					auto* fd = static_cast<Decl*>(st->members[i].ptr());
					wx::Ref<Type> ft = fd->type ? fd->type : (fd->typeLiteral ? fd->typeLiteral->type : nullptr);
					if (isManagedType(ft)) {
						wx::String fld = wx::String("_v.Nr_") + fd->symbol;
						typeHelpers.append("    "); typeHelpers.append(fld); typeHelpers.append(" = ");
						typeHelpers.append(emitRetainExpr(ft, fld)); typeHelpers.append(";\n");
					}
				}
			}
			typeHelpers.append("    return _v;\n}\n\n");

			typeHelpers.append("static "); typeHelpers.append(rrSig); typeHelpers.append(" {\n");
			typeHelpers.append("    Nrd"); typeHelpers.append(inner); typeHelpers.append("(&_v);\n}\n\n");
		}

		// 2. Managed Tuple retain/destroy/release
		for (auto it = tupleSigTypes.iterate(); it.hasNext(); it.next()) {
			wx::String const& m = it.get().key;
			auto* tt = static_cast<TupleType*>(it.get().value.ptr());
			wx::Ref<Type> tRef = it.get().value;
			if (!isManagedType(tRef)) continue;
			wx::String inner = innerDeclName(m);
			wx::String dSig = wx::String("void Nrd") + inner + "(" + m + "* _self)";
			wx::String raSig = m + " Nrra" + inner + "(" + m + " _v)";
			wx::String rrSig = wx::String("void Nrrr") + inner + "(" + m + " _v)";
			typeProtos.append("static "); typeProtos.append(dSig); typeProtos.append(";\n");
			typeProtos.append("static "); typeProtos.append(raSig); typeProtos.append(";\n");
			typeProtos.append("static "); typeProtos.append(rrSig); typeProtos.append(";\n");

			typeHelpers.append("static "); typeHelpers.append(dSig); typeHelpers.append(" {\n");
			for (int i = tt->elements.count() - 1; i >= 0; i--) {
				if (isManagedType(tt->elements[i].type)) {
					wx::String fn("Nr_");
					if (!tt->elements[i].name.isEmpty()) fn.append(tt->elements[i].name);
					else {
						char ch[2] = {(char)('a' + i), 0};
						fn.append(ch);
					}
					typeHelpers.append("    ");
					typeHelpers.append(emitReleaseStmt(tt->elements[i].type, wx::String("_self->") + fn));
					typeHelpers.append("\n");
				}
			}
			typeHelpers.append("}\n\n");

			typeHelpers.append("static "); typeHelpers.append(raSig); typeHelpers.append(" {\n");
			for (int i = 0; i < tt->elements.count(); i++) {
				if (isManagedType(tt->elements[i].type)) {
					wx::String fn("Nr_");
					if (!tt->elements[i].name.isEmpty()) fn.append(tt->elements[i].name);
					else {
						char ch[2] = {(char)('a' + i), 0};
						fn.append(ch);
					}
					wx::String fld = wx::String("_v.") + fn;
					typeHelpers.append("    "); typeHelpers.append(fld); typeHelpers.append(" = ");
					typeHelpers.append(emitRetainExpr(tt->elements[i].type, fld)); typeHelpers.append(";\n");
				}
			}
			typeHelpers.append("    return _v;\n}\n\n");

			typeHelpers.append("static "); typeHelpers.append(rrSig); typeHelpers.append(" {\n    Nrd");
			typeHelpers.append(inner); typeHelpers.append("(&_v);\n}\n\n");
		}

		// 3. Managed Optional<ValueType> retain/release
		for (auto it = optionalSigTypes.iterate(); it.hasNext(); it.next()) {
			wx::String const& m = it.get().key;
			auto* ot = static_cast<OptionalType*>(it.get().value.ptr());
			if (!isManagedType(ot->inner)) continue;
			wx::String inner = innerDeclName(m);
			wx::String raSig = m + " Nrra" + inner + "(" + m + " _v)";
			wx::String rrSig = wx::String("void Nrrr") + inner + "(" + m + " _v)";
			typeProtos.append("static "); typeProtos.append(raSig); typeProtos.append(";\n");
			typeProtos.append("static "); typeProtos.append(rrSig); typeProtos.append(";\n");

			typeHelpers.append("static "); typeHelpers.append(raSig); typeHelpers.append(" {\n");
			typeHelpers.append("    if (_v.has_value) _v.value = ");
			typeHelpers.append(emitRetainExpr(ot->inner, "_v.value"));
			typeHelpers.append(";\n    return _v;\n}\n\n");

			typeHelpers.append("static "); typeHelpers.append(rrSig); typeHelpers.append(" {\n");
			typeHelpers.append("    if (_v.has_value) { ");
			typeHelpers.append(emitReleaseStmt(ot->inner, "_v.value"));
			typeHelpers.append(" }\n}\n\n");
		}

		// 4. Error<T> retain/release
		for (auto it = errorSigTypes.iterate(); it.hasNext(); it.next()) {
			wx::String const& m = it.get().key;
			auto* et = static_cast<ErrorType*>(it.get().value.ptr());
			bool hasVal = (et->inner != nullptr && !(et->inner->kind == TypeKind::Unit && static_cast<UnitType*>(et->inner.ptr())->symbol == "Void"));
			wx::String inner = innerDeclName(m);
			wx::String raSig = m + " Nrra" + inner + "(" + m + " _v)";
			wx::String rrSig = wx::String("void Nrrr") + inner + "(" + m + " _v)";
			typeProtos.append("static "); typeProtos.append(raSig); typeProtos.append(";\n");
			typeProtos.append("static "); typeProtos.append(rrSig); typeProtos.append(";\n");

			typeHelpers.append("static "); typeHelpers.append(raSig); typeHelpers.append(" {\n");
			typeHelpers.append("    if (_v.is_error) _v.error = (Nr_Error*)Nr_retain(_v.error);\n");
			if (hasVal && isManagedType(et->inner)) {
				typeHelpers.append("    else _v.value = "); typeHelpers.append(emitRetainExpr(et->inner, "_v.value")); typeHelpers.append(";\n");
			}
			typeHelpers.append("    return _v;\n}\n\n");

			typeHelpers.append("static "); typeHelpers.append(rrSig); typeHelpers.append(" {\n");
			typeHelpers.append("    if (_v.is_error) Nr_release(_v.error);\n");
			if (hasVal && isManagedType(et->inner)) {
				typeHelpers.append("    else { "); typeHelpers.append(emitReleaseStmt(et->inner, "_v.value")); typeHelpers.append(" }\n");
			}
			typeHelpers.append("}\n\n");
		}

		// 5. Specialized Generic Array<T> helpers & destructors
		for (auto it = arrayElemTypes.iterate(); it.hasNext(); it.next()) {
			wx::String const& m = it.get().key;
			wx::Ref<Type> elemT = it.get().value;
			wx::String inner = innerDeclName(m);
			wx::String heapM = wx::String("Nr_Heap") + inner;
			wx::String elemC = cType(elemT);
			bool elemManaged = isManagedType(elemT);

			typeProtos.append("static "); typeProtos.append(heapM); typeProtos.append("* "); typeProtos.append(heapM); typeProtos.append("_alloc(uint64_t cap);\n");
			typeProtos.append("static void Nrd"); typeProtos.append(inner); typeProtos.append("("); typeProtos.append(heapM); typeProtos.append("* h);\n");
			typeProtos.append("static "); typeProtos.append(m); typeProtos.append(" Nrra"); typeProtos.append(inner); typeProtos.append("("); typeProtos.append(m); typeProtos.append(" a);\n");
			typeProtos.append("static void Nrrr"); typeProtos.append(inner); typeProtos.append("("); typeProtos.append(m); typeProtos.append(" a);\n");
			typeProtos.append("static void "); typeProtos.append(m); typeProtos.append("_cow("); typeProtos.append(m); typeProtos.append("* a, uint64_t min_cap);\n");
			typeProtos.append("static Nr_Int "); typeProtos.append(m); typeProtos.append("_count("); typeProtos.append(m); typeProtos.append(" a);\n");
			typeProtos.append("static "); typeProtos.append(elemC); typeProtos.append(" "); typeProtos.append(m); typeProtos.append("_first("); typeProtos.append(m); typeProtos.append(" a);\n");
			typeProtos.append("static "); typeProtos.append(elemC); typeProtos.append(" "); typeProtos.append(m); typeProtos.append("_last("); typeProtos.append(m); typeProtos.append(" a);\n");
			typeProtos.append("static "); typeProtos.append(elemC); typeProtos.append(" "); typeProtos.append(m); typeProtos.append("_get("); typeProtos.append(m); typeProtos.append(" a, Nr_Int idx);\n");
			typeProtos.append("static "); typeProtos.append(elemC); typeProtos.append("* "); typeProtos.append(m); typeProtos.append("_mut("); typeProtos.append(m); typeProtos.append("* a, Nr_Int idx);\n");
			typeProtos.append("static void "); typeProtos.append(m); typeProtos.append("_set("); typeProtos.append(m); typeProtos.append("* a, Nr_Int idx, "); typeProtos.append(elemC); typeProtos.append(" val);\n");
			typeProtos.append("static void "); typeProtos.append(m); typeProtos.append("_append("); typeProtos.append(m); typeProtos.append("* a, "); typeProtos.append(elemC); typeProtos.append(" val);\n");
			typeProtos.append("static void "); typeProtos.append(m); typeProtos.append("_insert("); typeProtos.append(m); typeProtos.append("* a, Nr_Int idx, "); typeProtos.append(elemC); typeProtos.append(" val);\n");
			typeProtos.append("static void "); typeProtos.append(m); typeProtos.append("_remove("); typeProtos.append(m); typeProtos.append("* a, Nr_Int idx);\n");
			typeProtos.append("static "); typeProtos.append(m); typeProtos.append(" "); typeProtos.append(m); typeProtos.append("_slice("); typeProtos.append(m); typeProtos.append(" a, Nr_Int start, Nr_Int end);\n");

			// _alloc
			typeHelpers.append("static "); typeHelpers.append(heapM); typeHelpers.append("* "); typeHelpers.append(heapM); typeHelpers.append("_alloc(uint64_t cap) {\n");
			typeHelpers.append("    if (cap < 4) cap = 4;\n");
			typeHelpers.append("    "); typeHelpers.append(heapM); typeHelpers.append("* h = ("); typeHelpers.append(heapM); typeHelpers.append("*)calloc(1, sizeof("); typeHelpers.append(heapM); typeHelpers.append(") + (size_t)cap * sizeof("); typeHelpers.append(elemC); typeHelpers.append("));\n");
			typeHelpers.append("    h->ref_count = 1;\n    h->count = 0;\n    h->capacity = cap;\n");
			typeHelpers.append("    h->items = ("); typeHelpers.append(elemC); typeHelpers.append("*)(h + 1);\n");
			typeHelpers.append("    return h;\n}\n\n");

			// Nrd destructor
			typeHelpers.append("static void Nrd"); typeHelpers.append(inner); typeHelpers.append("("); typeHelpers.append(heapM); typeHelpers.append("* h) {\n");
			if (elemManaged) {
				typeHelpers.append("    for (uint64_t i = 0; i < h->count; i++) {\n        ");
				typeHelpers.append(emitReleaseStmt(elemT, "h->items[i]"));
				typeHelpers.append("\n    }\n");
			}
			typeHelpers.append("    free(h);\n}\n\n");

			// Nrra / Nrrr
			typeHelpers.append("static "); typeHelpers.append(m); typeHelpers.append(" Nrra"); typeHelpers.append(inner); typeHelpers.append("("); typeHelpers.append(m); typeHelpers.append(" a) {\n");
			typeHelpers.append("    if (a.heap) a.heap->ref_count++;\n    return a;\n}\n\n");
			typeHelpers.append("static void Nrrr"); typeHelpers.append(inner); typeHelpers.append("("); typeHelpers.append(m); typeHelpers.append(" a) {\n");
			typeHelpers.append("    if (a.heap && --a.heap->ref_count == 0) Nrd"); typeHelpers.append(inner); typeHelpers.append("(a.heap);\n}\n\n");

			// _cow
			typeHelpers.append("static void "); typeHelpers.append(m); typeHelpers.append("_cow("); typeHelpers.append(m); typeHelpers.append("* a, uint64_t min_cap) {\n");
			typeHelpers.append("    if (!a->heap) {\n        if (min_cap == 0) return;\n        a->heap = "); typeHelpers.append(heapM); typeHelpers.append("_alloc(min_cap);\n        return;\n    }\n");
			typeHelpers.append("    if (a->heap->ref_count == 1) {\n        if (min_cap <= a->heap->capacity) return;\n");
			typeHelpers.append("        uint64_t cap = a->heap->capacity > 0 ? a->heap->capacity * 2 : 4;\n        while (cap < min_cap) cap *= 2;\n");
			typeHelpers.append("        "); typeHelpers.append(heapM); typeHelpers.append("* nh = ("); typeHelpers.append(heapM); typeHelpers.append("*)realloc(a->heap, sizeof("); typeHelpers.append(heapM); typeHelpers.append(") + (size_t)cap * sizeof("); typeHelpers.append(elemC); typeHelpers.append("));\n");
			typeHelpers.append("        nh->capacity = cap;\n        nh->items = ("); typeHelpers.append(elemC); typeHelpers.append("*)(nh + 1);\n        a->heap = nh;\n        return;\n    }\n");
			typeHelpers.append("    "); typeHelpers.append(heapM); typeHelpers.append("* old = a->heap;\n");
			typeHelpers.append("    uint64_t cap = old->capacity > 0 ? old->capacity : 4;\n    while (cap < min_cap) cap *= 2;\n");
			typeHelpers.append("    "); typeHelpers.append(heapM); typeHelpers.append("* nh = "); typeHelpers.append(heapM); typeHelpers.append("_alloc(cap);\n");
			typeHelpers.append("    nh->count = old->count;\n");
			if (elemManaged) {
				typeHelpers.append("    for (uint64_t i = 0; i < old->count; i++) nh->items[i] = ");
				typeHelpers.append(emitRetainExpr(elemT, "old->items[i]"));
				typeHelpers.append(";\n");
			} else {
				typeHelpers.append("    if (old->count > 0) memcpy(nh->items, old->items, (size_t)old->count * sizeof("); typeHelpers.append(elemC); typeHelpers.append("));\n");
			}
			typeHelpers.append("    old->ref_count--;\n    a->heap = nh;\n}\n\n");

			// _count, _first, _last, _get, _mut, _set, _append, _insert, _remove, _slice
			typeHelpers.append("static Nr_Int "); typeHelpers.append(m); typeHelpers.append("_count("); typeHelpers.append(m); typeHelpers.append(" a) { return a.heap ? (Nr_Int)a.heap->count : 0; }\n");
			typeHelpers.append("static "); typeHelpers.append(elemC); typeHelpers.append(" "); typeHelpers.append(m); typeHelpers.append("_first("); typeHelpers.append(m); typeHelpers.append(" a) { return a.heap->items[0]; }\n");
			typeHelpers.append("static "); typeHelpers.append(elemC); typeHelpers.append(" "); typeHelpers.append(m); typeHelpers.append("_last("); typeHelpers.append(m); typeHelpers.append(" a) { return a.heap->items[a.heap->count - 1]; }\n");
			typeHelpers.append("static "); typeHelpers.append(elemC); typeHelpers.append(" "); typeHelpers.append(m); typeHelpers.append("_get("); typeHelpers.append(m); typeHelpers.append(" a, Nr_Int idx) { return a.heap->items[idx]; }\n");
			typeHelpers.append("static "); typeHelpers.append(elemC); typeHelpers.append("* "); typeHelpers.append(m); typeHelpers.append("_mut("); typeHelpers.append(m); typeHelpers.append("* a, Nr_Int idx) {\n    ");
			typeHelpers.append(m); typeHelpers.append("_cow(a, a->heap ? a->heap->count : 0);\n    return &a->heap->items[idx];\n}\n");
			typeHelpers.append("static void "); typeHelpers.append(m); typeHelpers.append("_set("); typeHelpers.append(m); typeHelpers.append("* a, Nr_Int idx, "); typeHelpers.append(elemC); typeHelpers.append(" val) {\n    ");
			typeHelpers.append(m); typeHelpers.append("_cow(a, a->heap ? a->heap->count : 0);\n");
			if (elemManaged) {
				typeHelpers.append("    "); typeHelpers.append(emitReleaseStmt(elemT, "a->heap->items[idx]")); typeHelpers.append("\n");
			}
			typeHelpers.append("    a->heap->items[idx] = val;\n}\n");
			typeHelpers.append("static void "); typeHelpers.append(m); typeHelpers.append("_append("); typeHelpers.append(m); typeHelpers.append("* a, "); typeHelpers.append(elemC); typeHelpers.append(" val) {\n");
			typeHelpers.append("    uint64_t cnt = a->heap ? a->heap->count : 0;\n    ");
			typeHelpers.append(m); typeHelpers.append("_cow(a, cnt + 1);\n    a->heap->items[cnt] = ");
			typeHelpers.append(emitRetainExpr(elemT, "val"));
			typeHelpers.append(";\n    a->heap->count = cnt + 1;\n}\n");
			typeHelpers.append("static void "); typeHelpers.append(m); typeHelpers.append("_insert("); typeHelpers.append(m); typeHelpers.append("* a, Nr_Int idx, "); typeHelpers.append(elemC); typeHelpers.append(" val) {\n");
			typeHelpers.append("    uint64_t cnt = a->heap ? a->heap->count : 0;\n    if (idx < 0) idx = 0;\n    if ((uint64_t)idx > cnt) idx = (Nr_Int)cnt;\n    ");
			typeHelpers.append(m); typeHelpers.append("_cow(a, cnt + 1);\n");
			typeHelpers.append("    if ((uint64_t)idx < cnt) memmove(&a->heap->items[idx + 1], &a->heap->items[idx], (size_t)(cnt - (uint64_t)idx) * sizeof("); typeHelpers.append(elemC); typeHelpers.append("));\n");
			typeHelpers.append("    a->heap->items[idx] = "); typeHelpers.append(emitRetainExpr(elemT, "val")); typeHelpers.append(";\n    a->heap->count = cnt + 1;\n}\n");
			typeHelpers.append("static void "); typeHelpers.append(m); typeHelpers.append("_remove("); typeHelpers.append(m); typeHelpers.append("* a, Nr_Int idx) {\n");
			typeHelpers.append("    if (!a->heap || idx < 0 || (uint64_t)idx >= a->heap->count) return;\n    ");
			typeHelpers.append(m); typeHelpers.append("_cow(a, a->heap->count);\n");
			if (elemManaged) {
				typeHelpers.append("    "); typeHelpers.append(emitReleaseStmt(elemT, "a->heap->items[idx]")); typeHelpers.append("\n");
			}
			typeHelpers.append("    if ((uint64_t)idx + 1 < a->heap->count) memmove(&a->heap->items[idx], &a->heap->items[idx + 1], (size_t)(a->heap->count - (uint64_t)idx - 1) * sizeof("); typeHelpers.append(elemC); typeHelpers.append("));\n");
			typeHelpers.append("    a->heap->count--;\n}\n");
			typeHelpers.append("static "); typeHelpers.append(m); typeHelpers.append(" "); typeHelpers.append(m); typeHelpers.append("_slice("); typeHelpers.append(m); typeHelpers.append(" a, Nr_Int start, Nr_Int end) {\n");
			typeHelpers.append("    "); typeHelpers.append(m); typeHelpers.append(" res = { NULL };\n    if (!a.heap) return res;\n");
			typeHelpers.append("    Nr_Int cnt = (Nr_Int)a.heap->count;\n    if (start < 0) start = 0;\n    if (end > cnt) end = cnt;\n    if (end <= start) return res;\n");
			typeHelpers.append("    Nr_Int n = end - start;\n    res.heap = "); typeHelpers.append(heapM); typeHelpers.append("_alloc((uint64_t)n);\n    res.heap->count = (uint64_t)n;\n");
			if (elemManaged) {
				typeHelpers.append("    for (Nr_Int i = 0; i < n; i++) res.heap->items[i] = ");
				typeHelpers.append(emitRetainExpr(elemT, "a.heap->items[start + i]"));
				typeHelpers.append(";\n");
			} else {
				typeHelpers.append("    memcpy(res.heap->items, a.heap->items + start, (size_t)n * sizeof("); typeHelpers.append(elemC); typeHelpers.append("));\n");
			}
			typeHelpers.append("    return res;\n}\n\n");
		}

		// 6. Specialized Generic HashTable<K, V> helpers & destructors
		for (auto it = hashTableKeyTypes.iterate(); it.hasNext(); it.next()) {
			wx::String const& m = it.get().key;
			wx::Ref<Type> keyT = it.get().value;
			wx::Ref<Type> valT = hashTableValTypes[m];
			wx::String inner = innerDeclName(m);
			wx::String heapM = wx::String("Nr_Heap") + inner;
			wx::String keyC = cType(keyT);
			wx::String valC = cType(valT);
			bool keyManaged = isManagedType(keyT);
			bool valManaged = isManagedType(valT);

			typeProtos.append("static "); typeProtos.append(heapM); typeProtos.append("* "); typeProtos.append(heapM); typeProtos.append("_alloc(uint64_t cap);\n");
			typeProtos.append("static void Nrd"); typeProtos.append(inner); typeProtos.append("("); typeProtos.append(heapM); typeProtos.append("* h);\n");
			typeProtos.append("static "); typeProtos.append(m); typeProtos.append(" Nrra"); typeProtos.append(inner); typeProtos.append("("); typeProtos.append(m); typeProtos.append(" h);\n");
			typeProtos.append("static void Nrrr"); typeProtos.append(inner); typeProtos.append("("); typeProtos.append(m); typeProtos.append(" h);\n");
			typeProtos.append("static uint64_t "); typeProtos.append(m); typeProtos.append("_hash("); typeProtos.append(keyC); typeProtos.append(" k);\n");
			typeProtos.append("static bool "); typeProtos.append(m); typeProtos.append("_keq("); typeProtos.append(keyC); typeProtos.append(" a, "); typeProtos.append(keyC); typeProtos.append(" b);\n");
			typeProtos.append("static Nr_Int "); typeProtos.append(m); typeProtos.append("_find("); typeProtos.append(heapM); typeProtos.append("* h, "); typeProtos.append(keyC); typeProtos.append(" k);\n");
			typeProtos.append("static void "); typeProtos.append(m); typeProtos.append("_rehash("); typeProtos.append(m); typeProtos.append("* h, uint64_t newCap);\n");
			typeProtos.append("static void "); typeProtos.append(m); typeProtos.append("_cow("); typeProtos.append(m); typeProtos.append("* h, uint64_t need_entries);\n");
			typeProtos.append("static Nr_Int "); typeProtos.append(m); typeProtos.append("_count("); typeProtos.append(m); typeProtos.append(" h);\n");
			typeProtos.append("static Nr_Bool "); typeProtos.append(m); typeProtos.append("_has("); typeProtos.append(m); typeProtos.append(" h, "); typeProtos.append(keyC); typeProtos.append(" k);\n");
			typeProtos.append("static "); typeProtos.append(valC); typeProtos.append(" "); typeProtos.append(m); typeProtos.append("_get("); typeProtos.append(m); typeProtos.append(" h, "); typeProtos.append(keyC); typeProtos.append(" k);\n");
			typeProtos.append("static "); typeProtos.append(valC); typeProtos.append("* "); typeProtos.append(m); typeProtos.append("_mut("); typeProtos.append(m); typeProtos.append("* h, "); typeProtos.append(keyC); typeProtos.append(" k);\n");
			typeProtos.append("static void "); typeProtos.append(m); typeProtos.append("_set_impl("); typeProtos.append(m); typeProtos.append("* h, "); typeProtos.append(keyC); typeProtos.append(" k, "); typeProtos.append(valC); typeProtos.append(" v, bool retainK);\n");
			typeProtos.append("static void "); typeProtos.append(m); typeProtos.append("_remove("); typeProtos.append(m); typeProtos.append("* h, "); typeProtos.append(keyC); typeProtos.append(" k);\n");
			wx::String keysArrM = wx::String("NrA") + encodeTypeInner(keyT);
			if (arrayElemTypes.has(keysArrM)) {
				typeProtos.append("static "); typeProtos.append(keysArrM); typeProtos.append(" "); typeProtos.append(m); typeProtos.append("_keys("); typeProtos.append(m); typeProtos.append(" h);\n");
			}

			// _alloc (single allocation for HeapHashTable + keys + vals + used)
			typeHelpers.append("static "); typeHelpers.append(heapM); typeHelpers.append("* "); typeHelpers.append(heapM); typeHelpers.append("_alloc(uint64_t cap) {\n");
			typeHelpers.append("    if (cap < 16) cap = 16;\n");
			typeHelpers.append("    size_t kBytes = ((size_t)cap * sizeof("); typeHelpers.append(keyC); typeHelpers.append(") + 15ULL) & ~15ULL;\n");
			typeHelpers.append("    size_t vBytes = ((size_t)cap * sizeof("); typeHelpers.append(valC); typeHelpers.append(") + 15ULL) & ~15ULL;\n");
			typeHelpers.append("    "); typeHelpers.append(heapM); typeHelpers.append("* h = ("); typeHelpers.append(heapM); typeHelpers.append("*)calloc(1, sizeof("); typeHelpers.append(heapM); typeHelpers.append(") + kBytes + vBytes + (size_t)cap);\n");
			typeHelpers.append("    h->ref_count = 1;\n    h->count = 0;\n    h->capacity = cap;\n");
			typeHelpers.append("    h->keys = ("); typeHelpers.append(keyC); typeHelpers.append("*)((uint8_t*)h + sizeof("); typeHelpers.append(heapM); typeHelpers.append("));\n");
			typeHelpers.append("    h->vals = ("); typeHelpers.append(valC); typeHelpers.append("*)((uint8_t*)h + sizeof("); typeHelpers.append(heapM); typeHelpers.append(") + kBytes);\n");
			typeHelpers.append("    h->used = (uint8_t*)h + sizeof("); typeHelpers.append(heapM); typeHelpers.append(") + kBytes + vBytes;\n");
			typeHelpers.append("    return h;\n}\n\n");

			// Nrd destructor
			typeHelpers.append("static void Nrd"); typeHelpers.append(inner); typeHelpers.append("("); typeHelpers.append(heapM); typeHelpers.append("* h) {\n");
			if (keyManaged || valManaged) {
				typeHelpers.append("    for (uint64_t i = 0; i < h->capacity; i++) {\n        if (h->used[i] == 1) {\n");
				if (keyManaged) { typeHelpers.append("            "); typeHelpers.append(emitReleaseStmt(keyT, "h->keys[i]")); typeHelpers.append("\n"); }
				if (valManaged) { typeHelpers.append("            "); typeHelpers.append(emitReleaseStmt(valT, "h->vals[i]")); typeHelpers.append("\n"); }
				typeHelpers.append("        }\n    }\n");
			}
			typeHelpers.append("    free(h);\n}\n\n");

			// Nrra / Nrrr
			typeHelpers.append("static "); typeHelpers.append(m); typeHelpers.append(" Nrra"); typeHelpers.append(inner); typeHelpers.append("("); typeHelpers.append(m); typeHelpers.append(" h) {\n    if (h.heap) h.heap->ref_count++;\n    return h;\n}\n\n");
			typeHelpers.append("static void Nrrr"); typeHelpers.append(inner); typeHelpers.append("("); typeHelpers.append(m); typeHelpers.append(" h) {\n    if (h.heap && --h.heap->ref_count == 0) Nrd"); typeHelpers.append(inner); typeHelpers.append("(h.heap);\n}\n\n");

			// _hash, _keq, _find
			typeHelpers.append("static uint64_t "); typeHelpers.append(m); typeHelpers.append("_hash("); typeHelpers.append(keyC); typeHelpers.append(" k) {\n    uint64_t _h = 14695981039346656037ULL;\n");
			emitHashKeyCode(typeHelpers, keyT, "k", 0);
			typeHelpers.append("    return _h;\n}\n\n");

			typeHelpers.append("static bool "); typeHelpers.append(m); typeHelpers.append("_keq("); typeHelpers.append(keyC); typeHelpers.append(" a, "); typeHelpers.append(keyC); typeHelpers.append(" b) {\n    return ");
			typeHelpers.append(emitKeyEqExpr(keyT, "a", "b"));
			typeHelpers.append(";\n}\n\n");

			typeHelpers.append("static Nr_Int "); typeHelpers.append(m); typeHelpers.append("_find("); typeHelpers.append(heapM); typeHelpers.append("* h, "); typeHelpers.append(keyC); typeHelpers.append(" k) {\n");
			typeHelpers.append("    if (!h) return -1;\n");
			typeHelpers.append("    uint64_t idx = "); typeHelpers.append(m); typeHelpers.append("_hash(k) % h->capacity;\n");
			typeHelpers.append("    for (uint64_t step = 0; step < h->capacity; step++) {\n");
			typeHelpers.append("        uint64_t pos = (idx + step) % h->capacity;\n");
			typeHelpers.append("        if (h->used[pos] == 0) return -1;\n");
			typeHelpers.append("        if (h->used[pos] == 1 && "); typeHelpers.append(m); typeHelpers.append("_keq(h->keys[pos], k)) return (Nr_Int)pos;\n");
			typeHelpers.append("    }\n    return -1;\n}\n\n");

			// _rehash (moves existing entries without refcount changes)
			typeHelpers.append("static void "); typeHelpers.append(m); typeHelpers.append("_rehash("); typeHelpers.append(m); typeHelpers.append("* h, uint64_t newCap) {\n");
			typeHelpers.append("    "); typeHelpers.append(heapM); typeHelpers.append("* old = h->heap;\n");
			typeHelpers.append("    "); typeHelpers.append(heapM); typeHelpers.append("* nh = "); typeHelpers.append(heapM); typeHelpers.append("_alloc(newCap);\n");
			typeHelpers.append("    for (uint64_t i = 0; i < old->capacity; i++) {\n");
			typeHelpers.append("        if (old->used[i] == 1) {\n");
			typeHelpers.append("            uint64_t idx = "); typeHelpers.append(m); typeHelpers.append("_hash(old->keys[i]) % nh->capacity;\n");
			typeHelpers.append("            for (uint64_t step = 0; step < nh->capacity; step++) {\n");
			typeHelpers.append("                uint64_t pos = (idx + step) % nh->capacity;\n");
			typeHelpers.append("                if (nh->used[pos] == 0) {\n");
			typeHelpers.append("                    nh->used[pos] = 1; nh->keys[pos] = old->keys[i]; nh->vals[pos] = old->vals[i]; nh->count++; break;\n");
			typeHelpers.append("                }\n            }\n        }\n    }\n");
			typeHelpers.append("    free(old);\n    h->heap = nh;\n}\n\n");

			// _cow
			typeHelpers.append("static void "); typeHelpers.append(m); typeHelpers.append("_cow("); typeHelpers.append(m); typeHelpers.append("* h, uint64_t need_entries) {\n");
			typeHelpers.append("    if (!h->heap) { if (need_entries == 0) return; h->heap = "); typeHelpers.append(heapM); typeHelpers.append("_alloc(16); return; }\n");
			typeHelpers.append("    if (h->heap->ref_count == 1) { if (need_entries * 2 >= h->heap->capacity) "); typeHelpers.append(m); typeHelpers.append("_rehash(h, h->heap->capacity * 2); return; }\n");
			typeHelpers.append("    "); typeHelpers.append(heapM); typeHelpers.append("* old = h->heap;\n");
			typeHelpers.append("    uint64_t cap = old->capacity > 0 ? old->capacity : 16;\n");
			typeHelpers.append("    if (need_entries * 2 >= cap) cap *= 2;\n");
			typeHelpers.append("    "); typeHelpers.append(heapM); typeHelpers.append("* nh = "); typeHelpers.append(heapM); typeHelpers.append("_alloc(cap);\n");
			typeHelpers.append("    for (uint64_t i = 0; i < old->capacity; i++) {\n");
			typeHelpers.append("        if (old->used[i] == 1) {\n");
			typeHelpers.append("            uint64_t idx = "); typeHelpers.append(m); typeHelpers.append("_hash(old->keys[i]) % nh->capacity;\n");
			typeHelpers.append("            for (uint64_t step = 0; step < nh->capacity; step++) {\n");
			typeHelpers.append("                uint64_t pos = (idx + step) % nh->capacity;\n");
			typeHelpers.append("                if (nh->used[pos] == 0) {\n");
			typeHelpers.append("                    nh->used[pos] = 1; nh->keys[pos] = "); typeHelpers.append(emitRetainExpr(keyT, "old->keys[i]"));
			typeHelpers.append("; nh->vals[pos] = "); typeHelpers.append(emitRetainExpr(valT, "old->vals[i]"));
			typeHelpers.append("; nh->count++; break;\n                }\n            }\n        }\n    }\n");
			typeHelpers.append("    old->ref_count--;\n    h->heap = nh;\n}\n\n");

			// _count, _has, _get, _mut, _set_impl, _remove
			typeHelpers.append("static Nr_Int "); typeHelpers.append(m); typeHelpers.append("_count("); typeHelpers.append(m); typeHelpers.append(" h) { return h.heap ? (Nr_Int)h.heap->count : 0; }\n");
			typeHelpers.append("static Nr_Bool "); typeHelpers.append(m); typeHelpers.append("_has("); typeHelpers.append(m); typeHelpers.append(" h, "); typeHelpers.append(keyC); typeHelpers.append(" k) { return "); typeHelpers.append(m); typeHelpers.append("_find(h.heap, k) >= 0 ? 1 : 0; }\n");
			typeHelpers.append("static "); typeHelpers.append(valC); typeHelpers.append(" "); typeHelpers.append(m); typeHelpers.append("_get("); typeHelpers.append(m); typeHelpers.append(" h, "); typeHelpers.append(keyC); typeHelpers.append(" k) {\n");
			typeHelpers.append("    Nr_Int pos = "); typeHelpers.append(m); typeHelpers.append("_find(h.heap, k);\n    if (pos >= 0) return h.heap->vals[pos];\n    ");
			typeHelpers.append(valC); typeHelpers.append(" zero = {0};\n    return zero;\n}\n");
			typeHelpers.append("static void "); typeHelpers.append(m); typeHelpers.append("_set_impl("); typeHelpers.append(m); typeHelpers.append("* h, "); typeHelpers.append(keyC); typeHelpers.append(" k, "); typeHelpers.append(valC); typeHelpers.append(" v, bool retainK) {\n");
			typeHelpers.append("    "); typeHelpers.append(m); typeHelpers.append("_cow(h, (h->heap ? h->heap->count : 0) + 1);\n");
			typeHelpers.append("    uint64_t idx = "); typeHelpers.append(m); typeHelpers.append("_hash(k) % h->heap->capacity;\n    Nr_Int firstTomb = -1;\n");
			typeHelpers.append("    for (uint64_t step = 0; step < h->heap->capacity; step++) {\n");
			typeHelpers.append("        uint64_t pos = (idx + step) % h->heap->capacity;\n");
			typeHelpers.append("        if (h->heap->used[pos] == 0) {\n");
			typeHelpers.append("            uint64_t dst = firstTomb >= 0 ? (uint64_t)firstTomb : pos;\n");
			typeHelpers.append("            h->heap->used[dst] = 1;\n");
			typeHelpers.append("            h->heap->keys[dst] = retainK ? "); typeHelpers.append(emitRetainExpr(keyT, "k")); typeHelpers.append(" : k;\n");
			typeHelpers.append("            h->heap->vals[dst] = v;\n            h->heap->count++;\n            return;\n        }\n");
			typeHelpers.append("        if (h->heap->used[pos] == 2 && firstTomb < 0) firstTomb = (Nr_Int)pos;\n");
			typeHelpers.append("        if (h->heap->used[pos] == 1 && "); typeHelpers.append(m); typeHelpers.append("_keq(h->heap->keys[pos], k)) {\n");
			if (keyManaged) {
				typeHelpers.append("            if (!retainK) { "); typeHelpers.append(emitReleaseStmt(keyT, "k")); typeHelpers.append(" }\n");
			}
			if (valManaged) {
				typeHelpers.append("            "); typeHelpers.append(emitReleaseStmt(valT, "h->heap->vals[pos]")); typeHelpers.append("\n");
			}
			typeHelpers.append("            h->heap->vals[pos] = v;\n            return;\n        }\n    }\n}\n");
			typeHelpers.append("static "); typeHelpers.append(valC); typeHelpers.append("* "); typeHelpers.append(m); typeHelpers.append("_mut("); typeHelpers.append(m); typeHelpers.append("* h, "); typeHelpers.append(keyC); typeHelpers.append(" k) {\n");
			typeHelpers.append("    "); typeHelpers.append(m); typeHelpers.append("_cow(h, (h->heap ? h->heap->count : 0) + 1);\n");
			typeHelpers.append("    Nr_Int pos = "); typeHelpers.append(m); typeHelpers.append("_find(h->heap, k);\n");
			typeHelpers.append("    if (pos < 0) { "); typeHelpers.append(valC); typeHelpers.append(" zero = {0}; "); typeHelpers.append(m); typeHelpers.append("_set_impl(h, k, zero, true); pos = "); typeHelpers.append(m); typeHelpers.append("_find(h->heap, k); }\n");
			typeHelpers.append("    return &h->heap->vals[pos];\n}\n");
			typeHelpers.append("static void "); typeHelpers.append(m); typeHelpers.append("_remove("); typeHelpers.append(m); typeHelpers.append("* h, "); typeHelpers.append(keyC); typeHelpers.append(" k) {\n");
			typeHelpers.append("    if (!h->heap || "); typeHelpers.append(m); typeHelpers.append("_find(h->heap, k) < 0) return;\n");
			typeHelpers.append("    "); typeHelpers.append(m); typeHelpers.append("_cow(h, h->heap->count);\n");
			typeHelpers.append("    Nr_Int pos = "); typeHelpers.append(m); typeHelpers.append("_find(h->heap, k);\n    if (pos < 0) return;\n");
			if (keyManaged) { typeHelpers.append("    "); typeHelpers.append(emitReleaseStmt(keyT, "h->heap->keys[pos]")); typeHelpers.append("\n"); }
			if (valManaged) { typeHelpers.append("    "); typeHelpers.append(emitReleaseStmt(valT, "h->heap->vals[pos]")); typeHelpers.append("\n"); }
			typeHelpers.append("    h->heap->used[pos] = 2;\n    h->heap->count--;\n}\n\n");
			if (arrayElemTypes.has(keysArrM)) {
				wx::String keysHeapM = wx::String("Nr_Heap") + innerDeclName(keysArrM);
				typeHelpers.append("static "); typeHelpers.append(keysArrM); typeHelpers.append(" "); typeHelpers.append(m); typeHelpers.append("_keys("); typeHelpers.append(m); typeHelpers.append(" h) {\n");
				typeHelpers.append("    "); typeHelpers.append(keysArrM); typeHelpers.append(" res = { NULL };\n");
				typeHelpers.append("    if (!h.heap || h.heap->count == 0) return res;\n");
				typeHelpers.append("    res.heap = "); typeHelpers.append(keysHeapM); typeHelpers.append("_alloc(h.heap->count);\n");
				typeHelpers.append("    for (uint64_t i = 0; i < h.heap->capacity; i++) {\n");
				typeHelpers.append("        if (h.heap->used[i] == 1) {\n");
				typeHelpers.append("            res.heap->items[res.heap->count++] = "); typeHelpers.append(emitRetainExpr(keyT, "h.heap->keys[i]")); typeHelpers.append(";\n");
				typeHelpers.append("        }\n");
				typeHelpers.append("    }\n");
				typeHelpers.append("    return res;\n}\n\n");
			}
		}

		if (usedOSModule) {
			typeProtos.append(
				"#include <unistd.h>\n"
				"#include <fcntl.h>\n"
				"#include <dirent.h>\n"
				"#include <sys/stat.h>\n"
				"#include <sys/wait.h>\n\n"
				"static NrA6String NrM1x2OS4args(void);\n"
				"static NrA4Byte NrM1x2OS8readFile(Nr_String path);\n"
				"static Nr_Bool NrM1x2OS9writeFile(Nr_String path, Nr_String content);\n"
				"static Nr_Bool NrM1x2OS11isDirectory(Nr_String path);\n"
				"static NrA6String NrM1x2OS7listDir(Nr_String dirPath);\n"
				"static Nr_String NrM1x2OS6getEnv(Nr_String name);\n"
				"static Nr_Bool NrM1x2OS12isExecutable(Nr_String path);\n"
				"static Nr_Bool NrM1x2OS8compileC(Nr_String compiler, Nr_String cCode, Nr_String outPath, NrA6String linkLibs);\n"
				"static void NrM1x2OS8eprintln(Nr_String msg);\n"
				"static void NrM1x2OS11writeStdout(Nr_String msg);\n"
				"static void NrM1x2OS4exit(Nr_Int code);\n"
				"static Nr_String NrM1x2OS13bytesToString(NrA4Byte bytes);\n"
				"static Nr_String NrM1x2OS12byteToString(Nr_Byte b);\n"
				"static Nr_Int NrM1x2OS8parseInt(Nr_String s);\n"
				"static Nr_Float NrM1x2OS10parseFloat(Nr_String s);\n"
			);
			typeHelpers.append(
				"static char* Nr_OS_dup_cstr(Nr_String s) {\n"
				"    Nr_Int n = Nr_String_count(s);\n"
				"    char* buf = (char*)malloc((size_t)n + 1);\n"
				"    if (n > 0) memcpy(buf, Nr_String_data_ptr(&s), (size_t)n);\n"
				"    buf[n] = '\\0';\n"
				"    return buf;\n"
				"}\n"
				"static NrA6String NrM1x2OS4args(void) {\n"
				"    NrA6String res = { NULL };\n"
				"    if (Nr_cli_argc <= 0 || !Nr_cli_argv) return res;\n"
				"    res.heap = Nr_HeapA6String_alloc((uint64_t)Nr_cli_argc);\n"
				"    for (int i = 0; i < Nr_cli_argc; i++) {\n"
				"        res.heap->items[res.heap->count++] = Nr_String_new(Nr_cli_argv[i]);\n"
				"    }\n"
				"    return res;\n"
				"}\n"
				"static NrA4Byte NrM1x2OS8readFile(Nr_String path) {\n"
				"    NrA4Byte res = { NULL };\n"
				"    char* p = Nr_OS_dup_cstr(path);\n"
				"    FILE* f = fopen(p, \"rb\");\n"
				"    free(p);\n"
				"    if (!f) return res;\n"
				"    fseek(f, 0, SEEK_END);\n"
				"    long sz = ftell(f);\n"
				"    fseek(f, 0, SEEK_SET);\n"
				"    if (sz > 0) {\n"
				"        res.heap = Nr_HeapA4Byte_alloc((uint64_t)sz);\n"
				"        size_t rd = fread(res.heap->items, 1, (size_t)sz, f);\n"
				"        res.heap->count = (uint64_t)rd;\n"
				"    }\n"
				"    fclose(f);\n"
				"    return res;\n"
				"}\n"
				"static Nr_Bool NrM1x2OS9writeFile(Nr_String path, Nr_String content) {\n"
				"    char* p = Nr_OS_dup_cstr(path);\n"
				"    FILE* f = fopen(p, \"wb\");\n"
				"    free(p);\n"
				"    if (!f) return 0;\n"
				"    Nr_Int n = Nr_String_count(content);\n"
				"    if (n > 0) fwrite(Nr_String_data_ptr(&content), 1, (size_t)n, f);\n"
				"    fclose(f);\n"
				"    return 1;\n"
				"}\n"
				"static Nr_Bool NrM1x2OS11isDirectory(Nr_String path) {\n"
				"    if (Nr_String_count(path) == 0) return 0;\n"
				"    char* p = Nr_OS_dup_cstr(path);\n"
				"    struct stat st;\n"
				"    bool ok = (stat(p, &st) == 0 && S_ISDIR(st.st_mode));\n"
				"    free(p);\n"
				"    return ok ? 1 : 0;\n"
				"}\n"
				"static NrA6String NrM1x2OS7listDir(Nr_String dirPath) {\n"
				"    NrA6String res = { NULL };\n"
				"    char* p = Nr_OS_dup_cstr(dirPath);\n"
				"    DIR* d = opendir(p);\n"
				"    free(p);\n"
				"    if (!d) return res;\n"
				"    struct dirent* ent;\n"
				"    while ((ent = readdir(d)) != NULL) {\n"
				"        if (strcmp(ent->d_name, \".\") == 0 || strcmp(ent->d_name, \"..\") == 0) continue;\n"
				"        NrA6String_append(&res, Nr_String_new(ent->d_name));\n"
				"    }\n"
				"    closedir(d);\n"
				"    return res;\n"
				"}\n"
				"static Nr_String NrM1x2OS6getEnv(Nr_String name) {\n"
				"    char* p = Nr_OS_dup_cstr(name);\n"
				"    const char* v = getenv(p);\n"
				"    free(p);\n"
				"    return v ? Nr_String_new(v) : Nr_String_const(\"\", 0);\n"
				"}\n"
				"static Nr_Bool NrM1x2OS12isExecutable(Nr_String path) {\n"
				"    if (Nr_String_count(path) == 0) return 0;\n"
				"    char* p = Nr_OS_dup_cstr(path);\n"
				"    struct stat st;\n"
				"    bool ok = (stat(p, &st) == 0 && S_ISREG(st.st_mode) && access(p, X_OK) == 0);\n"
				"    free(p);\n"
				"    return ok ? 1 : 0;\n"
				"}\n"
				"static Nr_Bool NrM1x2OS8compileC(Nr_String compiler, Nr_String cCode, Nr_String outPath, NrA6String linkLibs) {\n"
				"    static int seq = 0;\n"
				"    char tmpPath[128];\n"
				"    int fd = -1;\n"
				"    for (int attempt = 0; attempt < 64; attempt++) {\n"
				"        snprintf(tmpPath, sizeof(tmpPath), \"/tmp/nira_boot_%ld_%d.c\", (long)getpid(), seq++);\n"
				"        fd = open(tmpPath, O_CREAT | O_EXCL | O_RDWR, 0600);\n"
				"        if (fd >= 0) break;\n"
				"    }\n"
				"    if (fd < 0) return 0;\n"
				"    Nr_Int n = Nr_String_count(cCode);\n"
				"    const char* ptr = Nr_String_data_ptr(&cCode);\n"
				"    Nr_Int written = 0;\n"
				"    while (written < n) {\n"
				"        ssize_t w = write(fd, ptr + written, (size_t)(n - written));\n"
				"        if (w <= 0) { close(fd); unlink(tmpPath); return 0; }\n"
				"        written += (Nr_Int)w;\n"
				"    }\n"
				"    close(fd);\n"
				"    char* ccStr = Nr_OS_dup_cstr(compiler);\n"
				"    char* outStr = Nr_OS_dup_cstr(outPath);\n"
				"    Nr_Int libCount = linkLibs.heap ? (Nr_Int)linkLibs.heap->count : 0;\n"
				"    char** argv = (char**)calloc((size_t)(6 + libCount), sizeof(char*));\n"
				"    argv[0] = ccStr; argv[1] = tmpPath; argv[2] = (char*)\"-o\"; argv[3] = outStr; argv[4] = (char*)\"-lm\";\n"
				"    for (Nr_Int i = 0; i < libCount; i++) {\n"
				"        char* lName = Nr_OS_dup_cstr(linkLibs.heap->items[i]);\n"
				"        char* flag = (char*)malloc(strlen(lName) + 3);\n"
				"        sprintf(flag, \"-l%s\", lName);\n"
				"        free(lName);\n"
				"        argv[5 + i] = flag;\n"
				"    }\n"
				"    pid_t pid = fork();\n"
				"    if (pid == 0) {\n"
				"        execv(ccStr, argv);\n"
				"        _exit(127);\n"
				"    }\n"
				"    int status = 0;\n"
				"    bool ok = (pid > 0 && waitpid(pid, &status, 0) >= 0 && WIFEXITED(status) && WEXITSTATUS(status) == 0);\n"
				"    unlink(tmpPath);\n"
				"    free(ccStr); free(outStr);\n"
				"    for (Nr_Int i = 0; i < libCount; i++) free(argv[5 + i]);\n"
				"    free(argv);\n"
				"    return ok ? 1 : 0;\n"
				"}\n"
				"static void NrM1x2OS8eprintln(Nr_String msg) {\n"
				"    Nr_Int len = Nr_String_count(msg);\n"
				"    const char* p = Nr_String_data_ptr(&msg);\n"
				"    fprintf(stderr, \"%.*s\\n\", (int)len, p ? p : \"\");\n"
				"}\n"
				"static void NrM1x2OS11writeStdout(Nr_String msg) {\n"
				"    Nr_Int len = Nr_String_count(msg);\n"
				"    const char* p = Nr_String_data_ptr(&msg);\n"
				"    if (len > 0 && p) fwrite(p, 1, (size_t)len, stdout);\n"
				"}\n"
				"static void NrM1x2OS4exit(Nr_Int code) {\n"
				"    exit((int)code);\n"
				"}\n"
				"static Nr_String NrM1x2OS13bytesToString(NrA4Byte bytes) {\n"
				"    if (!bytes.heap || bytes.heap->count == 0) return Nr_String_const(\"\", 0);\n"
				"    return Nr_String_new_len((const char*)bytes.heap->items, (Nr_Int)bytes.heap->count);\n"
				"}\n"
				"static Nr_String NrM1x2OS12byteToString(Nr_Byte b) {\n"
				"    char ch = (char)b;\n"
				"    return Nr_String_new_len(&ch, 1);\n"
				"}\n"
				"static Nr_Int NrM1x2OS8parseInt(Nr_String s) {\n"
				"    char* p = Nr_OS_dup_cstr(s);\n"
				"    long long v = strtoll(p, NULL, 10);\n"
				"    free(p);\n"
				"    return (Nr_Int)v;\n"
				"}\n"
				"static Nr_Float NrM1x2OS10parseFloat(Nr_String s) {\n"
				"    char* p = Nr_OS_dup_cstr(s);\n"
				"    double v = strtod(p, NULL);\n"
				"    free(p);\n"
				"    return (Nr_Float)v;\n"
				"}\n\n"
			);
		}
	}

	// ---- Function / Class / Struct Method Emission ----

	wx::String buildFuncReturnCType(FuncDecl* fn) {
		if (fn->canThrow) {
			wx::Ref<Type> inner = fn->returnType ? fn->returnType->type : nullptr;
			if (inner != nullptr && inner->kind == TypeKind::Error) {
				return cType(inner);
			}
			return cType(new ErrorType(inner));
		}
		if (fn->returnType != nullptr && fn->returnType->type != nullptr) {
			return cType(fn->returnType->type);
		}
		if (fn->type != nullptr && fn->type->kind == TypeKind::Closure) {
			return cType(static_cast<ClosureType*>(fn->type.ptr())->returnType);
		}
		return "void";
	}

	wx::Ref<Type> getFuncReturnType(FuncDecl* fn) {
		if (fn->canThrow) {
			wx::Ref<Type> inner = fn->returnType ? fn->returnType->type : nullptr;
			if (inner != nullptr && inner->kind == TypeKind::Error) return inner;
			return new ErrorType(inner);
		}
		if (fn->returnType != nullptr && fn->returnType->type != nullptr) return fn->returnType->type;
		if (fn->type != nullptr && fn->type->kind == TypeKind::Closure) {
			return static_cast<ClosureType*>(fn->type.ptr())->returnType;
		}
		return new UnitType("Void");
	}

	void emitFuncSignature(
		wx::String& proto,
		wx::String const& cName,
		wx::String const& ownerPtrType,
		bool isClosureCall,
		FuncDecl* fn
	) {
		proto.append(buildFuncReturnCType(fn));
		proto.append(" ");
		proto.append(cName);
		proto.append("(");
		bool first = true;
		if (!ownerPtrType.isEmpty()) {
			if (isClosureCall) proto.append("void* Nr_self");
			else {
				proto.append(ownerPtrType);
				proto.append("* Nr_self");
			}
			first = false;
		}
		for (int i = 0; i < fn->params.count(); i++) {
			if (!first) proto.append(", ");
			first = false;
			wx::Ref<Type> pt = fn->params[i].typeLiteral ? fn->params[i].typeLiteral->type : nullptr;
			proto.append(cDeclVar(pt, wx::String("Nr_") + fn->params[i].name));
		}
		if (first) proto.append("void");
		proto.append(")");
	}

	void emitAllDeclsAndFuncs() {
		// 1. Emit Classes (destroyers, methods, properties, creators, allocators, vtables)
		for (int i = 0; i < classOrder.count(); i++) {
			wx::String const& m = classOrder[i];
			TypeRegistryEntry const& e = classTable[m];
			auto* cl = static_cast<ClassDecl*>(e.decl);
			emitClassImpl(m, e, cl);
		}

		// 2. Emit Structs (methods, properties, creators)
		for (auto it = structTable.iterate(); it.hasNext(); it.next()) {
			TypeRegistryEntry const& e = it.get().value;
			auto* st = static_cast<StructDecl*>(e.decl);
			if (!foreignTypeSyms.has(st->name)) {
				emitStructImpl(e.mangledName, e, st);
			}
		}

		// 3. Emit Foreign Decls & Top-level Decls & Statements
		for (int s = 0; s < allSources.count(); s++) {
			wx::Ref<Node> root = allSources[s].root;
			if (root == nullptr || root->kind != NodeKind::Source) continue;
			auto* src = static_cast<Source*>(root.ptr());
			curModulePath = allSources[s].modulePath;
			for (int i = 0; i < src->body.count(); i++) {
				emitTopLevelNode(src->body[i]);
			}
		}
	}

	void emitClassImpl(wx::String const& m, TypeRegistryEntry const& e, ClassDecl* cl) {
		wx::String inner = innerDeclName(m);
		curModulePath = e.modulePath;
		curClass = cl;
		curStruct = nullptr;
		curOwnerMangled = m;
		curOwnerType = cl->type ? cl->type : wx::Ref<Type>(new UnitType(cl->name));

		// Destroyer
		wx::String dName = wx::String("Nrd") + inner;
		outDecls.append("static void ");
		outDecls.append(dName);
		outDecls.append("(Nr_Object* _obj);\n");

		outFuncs.append("static void ");
		outFuncs.append(dName);
		outFuncs.append("(Nr_Object* _obj) {\n    ");
		outFuncs.append(m);
		outFuncs.append("* Nr_self = (");
		outFuncs.append(m);
		outFuncs.append("*)_obj;\n    (void)Nr_self;\n");
		curFuncRetType = new UnitType("Void");
		curCanThrow = false;
		for (int i = 0; i < cl->members.count(); i++) {
			if (cl->members[i] != nullptr && cl->members[i]->kind == NodeKind::DestroyDecl) {
				auto* ds = static_cast<DestroyDecl*>(cl->members[i].ptr());
				emitBlockContents(ds->body, outFuncs, 1);
			}
		}
		if (!e.baseMangledName.isEmpty()) {
			wx::String baseD = (e.baseMangledName == "Nr_Error") ? wx::String("Nrd_Error") : (wx::String("Nrd") + innerDeclName(e.baseMangledName));
			outFuncs.append("    ");
			outFuncs.append(baseD);
			outFuncs.append("(_obj);\n");
		}
		outFuncs.append("}\n\n");

		// Methods and Properties
		bool isClos = isClosureClass(cl);
		for (int i = 0; i < cl->members.count(); i++) {
			wx::Ref<Node> mem = cl->members[i];
			if (mem == nullptr) continue;
			if (mem->kind == NodeKind::FuncDecl) {
				auto* fn = static_cast<FuncDecl*>(mem.ptr());
				if (!fn->typeParams.isEmpty()) continue;
				wx::String fnName = wx::String("Nrm") + inner + "_" + fn->name;
				if (!fn->materializedTypeArgs.isEmpty()) {
					fnName.append("Q");
					fnName.append(wx::int64ToString(fn->materializedTypeArgs.count()));
					fnName.append("x");
					for (int a = 0; a < fn->materializedTypeArgs.count(); a++) {
						fnName.append(encodeTypeInner(fn->materializedTypeArgs[a]));
					}
				}
				wx::String sig;
				emitFuncSignature(sig, fnName, m, isClos && fn->name == "call", fn);
				outDecls.append(sig);
				outDecls.append(";\n");

				outFuncs.append(sig);
				outFuncs.append(" {\n");
				if (isClos && fn->name == "call") {
					outFuncs.append("    ");
					outFuncs.append(m);
					outFuncs.append("* _nr_cself = (");
					outFuncs.append(m);
					outFuncs.append("*)Nr_self;\n    (void)_nr_cself;\n");
				}
				curFuncRetType = getFuncReturnType(fn);
				curCanThrow = fn->canThrow;
				emitParamRetains(fn->params, outFuncs);
				// Note: inside closure call body, `Nr_self` needs to have type `m*`!
				if (isClos && fn->name == "call") {
					outFuncs.append("    #define Nr_self _nr_cself\n");
					emitBlockContents(fn->body, outFuncs, 1);
					outFuncs.append("    #undef Nr_self\n");
				} else {
					emitBlockContents(fn->body, outFuncs, 1);
				}
				outFuncs.append("}\n\n");

				// If non-capturing closure, also emit a plain C-funcpointer trampoline
				if (isClos && fn->name == "call" && countClassFields(cl) == 0) {
					wx::String trampName = wx::String("Nr_cfn_") + m;
					wx::String tSig;
					emitFuncSignature(tSig, trampName, "", false, fn);
					outDecls.append(tSig);
					outDecls.append(";\n");
					outFuncs.append(tSig);
					outFuncs.append(" {\n    ");
					wx::Ref<Type> rt = getFuncReturnType(fn);
					bool isV = (rt != nullptr && rt->kind == TypeKind::Unit && static_cast<UnitType*>(rt.ptr())->symbol == "Void");
					if (!isV) outFuncs.append("return ");
					outFuncs.append(fnName);
					outFuncs.append("(NULL");
					for (int p = 0; p < fn->params.count(); p++) {
						outFuncs.append(", Nr_");
						outFuncs.append(fn->params[p].name);
					}
					outFuncs.append(");\n}\n\n");
				}
			} else if (mem->kind == NodeKind::PropertyDecl) {
				emitPropertyImpl(inner, m, true, static_cast<PropertyDecl*>(mem.ptr()));
			}
		}

		// VTable if needed
		if (classNeedsVTable(m)) {
			wx::String root = findRootBaseClass(m);
			wx::List<FuncDecl*> vtMethods;
			wx::List<wx::String> vtOwners;
			collectVTableMethods(m, vtMethods, vtOwners);
			if (m == root) {
				outDecls.append("typedef struct Nr_vt_");
				outDecls.append(root);
				outDecls.append(" {\n");
				for (int k = 0; k < vtMethods.count(); k++) {
					FuncDecl* vfn = vtMethods[k];
					outDecls.append("    ");
					outDecls.append(buildFuncReturnCType(vfn));
					outDecls.append(" (*");
					outDecls.append(vfn->name);
					outDecls.append(")(void*");
					for (int p = 0; p < vfn->params.count(); p++) {
						outDecls.append(", ");
						outDecls.append(cType(vfn->params[p].typeLiteral ? vfn->params[p].typeLiteral->type : nullptr));
					}
					outDecls.append(");\n");
				}
				if (vtMethods.isEmpty()) outDecls.append("    char _dummy;\n");
				outDecls.append("} Nr_vt_");
				outDecls.append(root);
				outDecls.append(";\n\n");
			}
			outDecls.append("static const Nr_vt_");
			outDecls.append(root);
			outDecls.append(" Nr_vtable_");
			outDecls.append(m);
			outDecls.append(" = {\n");
			for (int k = 0; k < vtMethods.count(); k++) {
				FuncDecl* vfn = vtMethods[k];
				wx::String fnTarget = wx::String("Nrm") + innerDeclName(vtOwners[k]) + "_" + vfn->name;
				outDecls.append("    (");
				outDecls.append(buildFuncReturnCType(vfn));
				outDecls.append("(*)(void*");
				for (int p = 0; p < vfn->params.count(); p++) {
					outDecls.append(", ");
					outDecls.append(cType(vfn->params[p].typeLiteral ? vfn->params[p].typeLiteral->type : nullptr));
				}
				outDecls.append("))");
				outDecls.append(fnTarget);
				outDecls.append(",\n");
			}
			outDecls.append("};\n\n");
		}

		// Creator + Allocator (Nrc + Nrn)
		CreateDecl* cr = nullptr;
		wx::String inheritedCtorBaseM;
		for (int i = 0; i < cl->members.count(); i++) {
			if (cl->members[i] != nullptr && cl->members[i]->kind == NodeKind::CreateDecl) {
				cr = static_cast<CreateDecl*>(cl->members[i].ptr());
				break;
			}
		}
		if (cr == nullptr && !e.baseMangledName.isEmpty()) {
			wx::String curB = e.baseMangledName;
			int guard = 0;
			while (!curB.isEmpty() && guard++ < 64) {
				if (createDeclMap.has(curB)) {
					cr = createDeclMap[curB];
					inheritedCtorBaseM = curB;
					createDeclMap.set(m, cr);
					break;
				}
				if (classTable.has(curB)) curB = classTable[curB].baseMangledName;
				else break;
			}
		}
		bool crThrows = cr ? cr->canThrow : false;
		wx::Ref<Type> errRetType = crThrows ? wx::Ref<Type>(new ErrorType(curOwnerType)) : curOwnerType;
		wx::String retCType = crThrows ? cType(errRetType) : (m + "*");

		wx::String cName = wx::String("Nrc") + inner;
		wx::String nName = wx::String("Nrn") + inner;

		wx::String cSig = (crThrows ? cType(new ErrorType(nullptr)) : wx::String("void")) + " " + cName + "(" + m + "* Nr_self";
		wx::String nSig = retCType + " " + nName + "(";
		if (cr != nullptr) {
			for (int p = 0; p < cr->params.count(); p++) {
				wx::Ref<Type> pt = cr->params[p].typeLiteral ? cr->params[p].typeLiteral->type : nullptr;
				cSig.append(", ");
				cSig.append(cDeclVar(pt, wx::String("Nr_") + cr->params[p].name));
				if (p > 0) nSig.append(", ");
				nSig.append(cDeclVar(pt, wx::String("Nr_") + cr->params[p].name));
			}
			if (cr->params.isEmpty()) nSig.append("void");
		} else {
			nSig.append("void");
		}
		cSig.append(")");
		nSig.append(")");

		outDecls.append(cSig);
		outDecls.append(";\n");
		outDecls.append(nSig);
		outDecls.append(";\n\n");

		// Nrc body
		outFuncs.append(cSig);
		outFuncs.append(" {\n    (void)Nr_self;\n");
		// Initialize any default field values on class
		for (int i = 0; i < cl->members.count(); i++) {
			if (cl->members[i] != nullptr && cl->members[i]->kind == NodeKind::Decl) {
				auto* fd = static_cast<Decl*>(cl->members[i].ptr());
				if (fd->value != nullptr) {
					wx::Ref<Type> ft = fd->type ? fd->type : (fd->typeLiteral ? fd->typeLiteral->type : nullptr);
					wx::String val = emitExprWithPreStmts(fd->value, outFuncs, 1);
					val = wrapAssignValue(ft, fd->value, val);
					outFuncs.append("    Nr_self->Nr_");
					outFuncs.append(fd->symbol);
					outFuncs.append(" = ");
					outFuncs.append(val);
					outFuncs.append(";\n");
				}
			}
		}
		if (cr != nullptr && !inheritedCtorBaseM.isEmpty()) {
			outFuncs.append("    Nrc");
			outFuncs.append(innerDeclName(inheritedCtorBaseM));
			outFuncs.append("((");
			outFuncs.append(inheritedCtorBaseM);
			outFuncs.append("*)Nr_self");
			for (int p = 0; p < cr->params.count(); p++) {
				outFuncs.append(", Nr_");
				outFuncs.append(cr->params[p].name);
			}
			outFuncs.append(");\n");
		} else if (cr != nullptr && cr->body != nullptr) {
			emitParamRetains(cr->params, outFuncs);
			curFuncRetType = crThrows ? wx::Ref<Type>(new ErrorType(nullptr)) : wx::Ref<Type>(new UnitType("Void"));
			curCanThrow = crThrows;
			emitBlockContents(cr->body, outFuncs, 1);
		}
		if (crThrows) {
			outFuncs.append("    return (");
			outFuncs.append(cType(new ErrorType(nullptr)));
			outFuncs.append("){ .is_error = 0, .error = NULL };\n");
		}
		outFuncs.append("}\n\n");

		// Nrn body
		outFuncs.append(nSig);
		outFuncs.append(" {\n    ");
		outFuncs.append(m);
		outFuncs.append("* _obj = (");
		outFuncs.append(m);
		outFuncs.append("*)calloc(1, sizeof(");
		outFuncs.append(m);
		outFuncs.append("));\n");
		outFuncs.append("    ((Nr_Object*)_obj)->strong_count = 1;\n");
		outFuncs.append("    ((Nr_Object*)_obj)->weak_count = 1;\n");
		outFuncs.append("    ((Nr_Object*)_obj)->type_id = ");
		outFuncs.append(wx::int64ToString(e.typeId));
		outFuncs.append(";\n");
		outFuncs.append("    ((Nr_Object*)_obj)->destroy_fn = ");
		outFuncs.append(dName);
		outFuncs.append(";\n");
		if (isClos) {
			outFuncs.append("    _obj->_call = (void*)Nrm");
			outFuncs.append(inner);
			outFuncs.append("_call;\n");
		} else if (classNeedsVTable(m)) {
			wx::String root = findRootBaseClass(m);
			wx::String rootAccess = "_obj";
			wx::String cur = m;
			while (cur != root && classTable.has(cur) && !classTable[cur].baseMangledName.isEmpty()) {
				rootAccess.append("->_super");
				cur = classTable[cur].baseMangledName;
			}
			// Wait: _super is a value struct, so after the first -> we use ._super!
			// Let's fix access path: ((Root*)_obj)->_vtable! Since Root is at offset 0!
			outFuncs.append("    ((");
			outFuncs.append(root);
			outFuncs.append("*)_obj)->_vtable = &Nr_vtable_");
			outFuncs.append(m);
			outFuncs.append(";\n");
		}
		if (crThrows) {
			outFuncs.append("    ");
			outFuncs.append(cType(new ErrorType(nullptr)));
			outFuncs.append(" _cres = ");
			outFuncs.append(cName);
			outFuncs.append("(_obj");
			if (cr != nullptr) {
				for (int p = 0; p < cr->params.count(); p++) {
					outFuncs.append(", Nr_");
					outFuncs.append(cr->params[p].name);
				}
			}
			outFuncs.append(");\n");
			outFuncs.append("    if (_cres.is_error) {\n        Nr_release(_obj);\n        return (");
			outFuncs.append(retCType);
			outFuncs.append("){ .is_error = 1, .error = _cres.error };\n    }\n");
			outFuncs.append("    return (");
			outFuncs.append(retCType);
			outFuncs.append("){ .is_error = 0, .value = _obj };\n}\n\n");
		} else {
			outFuncs.append("    ");
			outFuncs.append(cName);
			outFuncs.append("(_obj");
			if (cr != nullptr) {
				for (int p = 0; p < cr->params.count(); p++) {
					outFuncs.append(", Nr_");
					outFuncs.append(cr->params[p].name);
				}
			}
			outFuncs.append(");\n    return _obj;\n}\n\n");
		}

		curClass = nullptr;
	}

	int countClassFields(ClassDecl* cl) const {
		int n = 0;
		for (int i = 0; i < cl->members.count(); i++) {
			if (cl->members[i] != nullptr && cl->members[i]->kind == NodeKind::Decl) n++;
		}
		return n;
	}

	void emitParamRetains(wx::List<FuncParam> const& params, wx::String& buf) {
		for (int i = 0; i < params.count(); i++) {
			wx::Ref<Type> pt = params[i].typeLiteral ? params[i].typeLiteral->type : nullptr;
			if (isManagedType(pt)) {
				wx::String pVar = wx::String("Nr_") + params[i].name;
				buf.append("    ");
				buf.append(pVar);
				buf.append(" = ");
				buf.append(emitRetainExpr(pt, pVar));
				buf.append(";\n");
			}
		}
	}

	void emitStructImpl(wx::String const& m, TypeRegistryEntry const& e, StructDecl* st) {
		wx::String inner = innerDeclName(m);
		curModulePath = e.modulePath;
		curClass = nullptr;
		curStruct = st;
		curOwnerMangled = m;
		curOwnerType = st->type ? st->type : wx::Ref<Type>(new UnitType(st->name));

		// Specialized destructor for managed structs
		if (isManagedStruct(m)) {
			wx::String dName = wx::String("Nrd") + inner;
			wx::String dSig = wx::String("void ") + dName + "(" + m + "* Nr_self)";
			outDecls.append("static ");
			outDecls.append(dSig);
			outDecls.append(";\n");

			outFuncs.append("static ");
			outFuncs.append(dSig);
			outFuncs.append(" {\n    (void)Nr_self;\n");
			curFuncRetType = new UnitType("Void");
			curCanThrow = false;
			for (int i = 0; i < st->members.count(); i++) {
				if (st->members[i] != nullptr && st->members[i]->kind == NodeKind::DestroyDecl) {
					auto* ds = static_cast<DestroyDecl*>(st->members[i].ptr());
					emitBlockContents(ds->body, outFuncs, 1);
				}
			}
			outFuncs.append("}\n\n");
		}

		for (int i = 0; i < st->members.count(); i++) {
			wx::Ref<Node> mem = st->members[i];
			if (mem == nullptr) continue;
			if (mem->kind == NodeKind::FuncDecl) {
				auto* fn = static_cast<FuncDecl*>(mem.ptr());
				if (!fn->typeParams.isEmpty()) continue;
				wx::String fnName = wx::String("Nrm") + inner + "_" + fn->name;
				if (!fn->materializedTypeArgs.isEmpty()) {
					fnName.append("Q");
					fnName.append(wx::int64ToString(fn->materializedTypeArgs.count()));
					fnName.append("x");
					for (int a = 0; a < fn->materializedTypeArgs.count(); a++) {
						fnName.append(encodeTypeInner(fn->materializedTypeArgs[a]));
					}
				}
				wx::String sig;
				emitFuncSignature(sig, fnName, m, false, fn);
				outDecls.append(sig);
				outDecls.append(";\n");

				outFuncs.append(sig);
				outFuncs.append(" {\n    (void)Nr_self;\n");
				emitParamRetains(fn->params, outFuncs);
				curFuncRetType = getFuncReturnType(fn);
				curCanThrow = fn->canThrow;
				emitBlockContents(fn->body, outFuncs, 1);
				outFuncs.append("}\n\n");
			} else if (mem->kind == NodeKind::PropertyDecl) {
				emitPropertyImpl(inner, m, false, static_cast<PropertyDecl*>(mem.ptr()));
			}
		}

		// Creator Nrc<Struct> returning struct by value
		CreateDecl* cr = nullptr;
		for (int i = 0; i < st->members.count(); i++) {
			if (st->members[i] != nullptr && st->members[i]->kind == NodeKind::CreateDecl) {
				cr = static_cast<CreateDecl*>(st->members[i].ptr());
				break;
			}
		}
		wx::String cName = wx::String("Nrc") + inner;
		wx::String cSig = m + " " + cName + "(";
		if (cr != nullptr && !cr->params.isEmpty()) {
			for (int p = 0; p < cr->params.count(); p++) {
				if (p > 0) cSig.append(", ");
				wx::Ref<Type> pt = cr->params[p].typeLiteral ? cr->params[p].typeLiteral->type : nullptr;
				cSig.append(cDeclVar(pt, wx::String("Nr_") + cr->params[p].name));
			}
		} else {
			cSig.append("void");
		}
		cSig.append(")");
		outDecls.append(cSig);
		outDecls.append(";\n\n");

		outFuncs.append(cSig);
		outFuncs.append(" {\n    ");
		outFuncs.append(m);
		outFuncs.append(" _val = {0};\n    ");
		outFuncs.append(m);
		outFuncs.append("* Nr_self = &_val;\n    (void)Nr_self;\n");
		for (int i = 0; i < st->members.count(); i++) {
			if (st->members[i] != nullptr && st->members[i]->kind == NodeKind::Decl) {
				auto* fd = static_cast<Decl*>(st->members[i].ptr());
				if (fd->value != nullptr) {
					wx::Ref<Type> ft = fd->type ? fd->type : (fd->typeLiteral ? fd->typeLiteral->type : nullptr);
					wx::String val = emitExprWithPreStmts(fd->value, outFuncs, 1);
					val = wrapAssignValue(ft, fd->value, val);
					outFuncs.append("    Nr_self->Nr_");
					outFuncs.append(fd->symbol);
					outFuncs.append(" = ");
					outFuncs.append(val);
					outFuncs.append(";\n");
				}
			}
		}
		if (cr != nullptr && cr->body != nullptr) {
			emitParamRetains(cr->params, outFuncs);
			curFuncRetType = new UnitType("Void");
			curCanThrow = cr->canThrow;
			emitBlockContents(cr->body, outFuncs, 1);
		}
		outFuncs.append("    return _val;\n}\n\n");
		curStruct = nullptr;
	}

	void emitPropertyImpl(wx::String const& inner, wx::String const& ownerMangled, bool isClass, PropertyDecl* prop) {
		wx::Ref<Type> pt = prop->type ? prop->type : (prop->typeLiteral ? prop->typeLiteral->type : nullptr);
		if (prop->hasGetter && prop->getterBody != nullptr) {
			wx::String gName = wx::String("Nrpg") + inner + "_" + prop->symbol;
			wx::Ref<Type> retT = prop->getterCanThrow ? wx::Ref<Type>(new ErrorType(pt)) : pt;
			wx::String sig = cType(retT) + " " + gName + "(" + ownerMangled + "* Nr_self)";
			outDecls.append(sig);
			outDecls.append(";\n");
			outFuncs.append(sig);
			outFuncs.append(" {\n    (void)Nr_self;\n");
			curFuncRetType = retT;
			curCanThrow = prop->getterCanThrow;
			emitBlockContents(prop->getterBody, outFuncs, 1);
			outFuncs.append("}\n\n");
		}
		if (prop->hasSetter && prop->setterBody != nullptr) {
			wx::String sName = wx::String("Nrps") + inner + "_" + prop->symbol;
			wx::Ref<Type> retT = prop->setterCanThrow ? wx::Ref<Type>(new ErrorType(nullptr)) : wx::Ref<Type>(new UnitType("Void"));
			wx::String sig = cType(retT) + " " + sName + "(" + ownerMangled + "* Nr_self, " + cDeclVar(pt, "Nr_value") + ")";
			outDecls.append(sig);
			outDecls.append(";\n");
			outFuncs.append(sig);
			outFuncs.append(" {\n    (void)Nr_self;\n    (void)Nr_value;\n");
			if (isManagedType(pt)) {
				outFuncs.append("    Nr_value = ");
				outFuncs.append(emitRetainExpr(pt, "Nr_value"));
				outFuncs.append(";\n");
			}
			curFuncRetType = retT;
			curCanThrow = prop->setterCanThrow;
			emitBlockContents(prop->setterBody, outFuncs, 1);
			if (prop->setterCanThrow) {
				outFuncs.append("    return (");
				outFuncs.append(cType(retT));
				outFuncs.append("){ .is_error = 0, .error = NULL };\n");
			}
			outFuncs.append("}\n\n");
		}
		(void)isClass;
	}

	void emitTopLevelNode(wx::Ref<Node> const& node) {
		if (node == nullptr) return;
		switch (node->kind) {
			case NodeKind::Import:
			case NodeKind::ClassDecl:
			case NodeKind::StructDecl:
			case NodeKind::UnionDecl:
			case NodeKind::EnumDecl:
			case NodeKind::TypeAliasDecl:
				return;
			case NodeKind::ForeignDecl: {
				auto* fg = static_cast<ForeignDecl*>(node.ptr());
				for (int i = 0; i < fg->body.count(); i++) {
					wx::Ref<Node> m = fg->body[i];
					if (m == nullptr) continue;
					if (m->kind == NodeKind::FuncDecl) {
						auto* fn = static_cast<FuncDecl*>(m.ptr());
						wx::String sig;
						sig.append(buildFuncReturnCType(fn));
						sig.append(" ");
						sig.append(fn->name);
						sig.append("(");
						for (int p = 0; p < fn->params.count(); p++) {
							if (p > 0) sig.append(", ");
							wx::Ref<Type> pt = fn->params[p].typeLiteral ? fn->params[p].typeLiteral->type : nullptr;
							sig.append(cDeclVar(pt, fn->params[p].name));
						}
						if (fn->params.isEmpty()) sig.append("void");
						sig.append(")");
						outDecls.append("extern ");
						outDecls.append(sig);
						outDecls.append(";\n");
					} else if (m->kind == NodeKind::Decl) {
						auto* dl = static_cast<Decl*>(m.ptr());
						wx::Ref<Type> dt = dl->type ? dl->type : (dl->typeLiteral ? dl->typeLiteral->type : nullptr);
						outDecls.append("extern ");
						outDecls.append(cDeclVar(dt, dl->symbol));
						outDecls.append(";\n");
					}
				}
				return;
			}
			case NodeKind::FuncDecl: {
				auto* fn = static_cast<FuncDecl*>(node.ptr());
				if (!fn->typeParams.isEmpty()) return;
				wx::List<wx::String> const& mp = fn->modulePath.isEmpty() ? curModulePath : fn->modulePath;
				wx::String fnName = mangleDeclType(mp, fn->name, fn->materializedTypeArgs);
				wx::String sig;
				emitFuncSignature(sig, fnName, "", false, fn);
				outDecls.append(sig);
				outDecls.append(";\n");

				outFuncs.append(sig);
				outFuncs.append(" {\n");
				emitParamRetains(fn->params, outFuncs);
				curFuncRetType = getFuncReturnType(fn);
				curCanThrow = fn->canThrow;
				emitBlockContents(fn->body, outFuncs, 1);
				if (fn->canThrow) {
					wx::Ref<Type> rt = getFuncReturnType(fn);
					if (rt != nullptr && rt->kind == TypeKind::Error && static_cast<ErrorType*>(rt.ptr())->inner == nullptr) {
						outFuncs.append("    return (");
						outFuncs.append(cType(rt));
						outFuncs.append("){ .is_error = 0, .error = NULL };\n");
					}
				}
				outFuncs.append("}\n\n");
				return;
			}
			case NodeKind::Decl: {
				auto* dl = static_cast<Decl*>(node.ptr());
				wx::String gName = mangleSymbol(curModulePath, dl->symbol);
				wx::Ref<Type> dt = dl->type ? dl->type : (dl->typeLiteral ? dl->typeLiteral->type : nullptr);
				outGlobals.append("static ");
				outGlobals.append(cDeclVar(dt, gName));
				outGlobals.append(" = {0};\n");
				if (dl->value != nullptr) {
					inTopLevelMain = true;
					curFuncRetType = new UnitType("Void");
					curCanThrow = true;
					wx::String rhs = emitExprWithPreStmts(dl->value, outMain, 1);
					rhs = wrapAssignValue(dt, dl->value, rhs);
					outMain.append("    ");
					outMain.append(gName);
					outMain.append(" = ");
					outMain.append(rhs);
					outMain.append(";\n");
					inTopLevelMain = false;
				}
				return;
			}
			default: {
				inTopLevelMain = true;
				curFuncRetType = new UnitType("Void");
				curCanThrow = true;
				emitStmt(node, outMain, 1);
				inTopLevelMain = false;
				return;
			}
		}
	}

	// ---- Statements & Expressions ----

	void appendIndent(wx::String& buf, int indent) {
		for (int i = 0; i < indent; i++) buf.append("    ");
	}

	void emitBlockContents(wx::Ref<Node> const& blockNode, wx::String& buf, int indent) {
		if (blockNode == nullptr) return;
		if (blockNode->kind == NodeKind::Block) {
			auto* blk = static_cast<Block*>(blockNode.ptr());
			for (int i = 0; i < blk->body.count(); i++) {
				emitStmt(blk->body[i], buf, indent);
			}
		} else {
			emitStmt(blockNode, buf, indent);
		}
	}

	// Pre-hoist ErrorPropagate and ErrorOr subexpressions inside a statement
	wx::Ref<Node> hoistErrorExprs(wx::Ref<Node> const& expr, wx::String& buf, int indent) {
		if (expr == nullptr) return nullptr;
		// For ErrorPropagate / ErrorOr, we emit statements into `buf` and return a temp ID node
		switch (expr->kind) {
			case NodeKind::ErrorPropagate: {
				auto* ep = static_cast<ErrorPropagate*>(expr.ptr());
				ep->expr = hoistErrorExprs(ep->expr, buf, indent);
				wx::String eTmp = nextTmp();
				wx::Ref<Type> errType = ep->expr->type;
				appendIndent(buf, indent);
				buf.append(cType(errType));
				buf.append(" ");
				buf.append(eTmp);
				buf.append(" = ");
				buf.append(emitExpr(ep->expr));
				buf.append(";\n");

				appendIndent(buf, indent);
				buf.append("if (");
				buf.append(eTmp);
				buf.append(".is_error) {\n");
				appendIndent(buf, indent + 1);
				if (inTopLevelMain) {
					buf.append("fprintf(stderr, \"Uncaught error: %s\\n\", ");
					buf.append(eTmp);
					buf.append(".error ? Nr_String_cstr(");
					buf.append(eTmp);
					buf.append(".error->Nr_message, (char[16]){0}) : \"\");\n");
					appendIndent(buf, indent + 1);
					buf.append("Nr_release(");
					buf.append(eTmp);
					buf.append(".error);\n");
					appendIndent(buf, indent + 1);
					buf.append("return 1;\n");
				} else {
					buf.append("return (");
					buf.append(cType(curFuncRetType));
					buf.append("){ .is_error = 1, .error = ");
					buf.append(eTmp);
					buf.append(".error };\n");
				}
				appendIndent(buf, indent);
				buf.append("}\n");

				if (ep->type != nullptr && !(ep->type->kind == TypeKind::Unit && static_cast<UnitType*>(ep->type.ptr())->symbol == "Void")) {
					wx::String vTmp = nextTmp();
					appendIndent(buf, indent);
					buf.append(cDeclVar(ep->type, vTmp));
					buf.append(" = ");
					buf.append(eTmp);
					buf.append(".value;\n");
					wx::Ref<ID> resId = new ID(ep->range, vTmp);
					resId->type = ep->type;
					// Mark raw C temp so emitExpr doesn't prepend Nr_
					rawCTemps.set(vTmp, true);
					return resId;
				}
				return new NullLiteral(ep->range);
			}
			case NodeKind::ErrorOr: {
				auto* eo = static_cast<ErrorOr*>(expr.ptr());
				eo->expr = hoistErrorExprs(eo->expr, buf, indent);
				wx::String eTmp = nextTmp();
				wx::Ref<Type> errType = eo->expr->type;
				appendIndent(buf, indent);
				buf.append(cType(errType));
				buf.append(" ");
				buf.append(eTmp);
				buf.append(" = ");
				buf.append(emitExpr(eo->expr));
				buf.append(";\n");

				appendIndent(buf, indent);
				buf.append("if (");
				buf.append(eTmp);
				buf.append(".is_error) {\n");
				appendIndent(buf, indent + 1);
				buf.append("Nr_Error* Nr_error = ");
				buf.append(eTmp);
				buf.append(".error;\n");
				emitBlockContents(eo->handler, buf, indent + 1);
				appendIndent(buf, indent);
				buf.append("}\n");

				if (eo->type != nullptr && !(eo->type->kind == TypeKind::Unit && static_cast<UnitType*>(eo->type.ptr())->symbol == "Void")) {
					wx::String vTmp = nextTmp();
					appendIndent(buf, indent);
					buf.append(cDeclVar(eo->type, vTmp));
					buf.append(" = ");
					buf.append(eTmp);
					buf.append(".value;\n");
					wx::Ref<ID> resId = new ID(eo->range, vTmp);
					resId->type = eo->type;
					rawCTemps.set(vTmp, true);
					return resId;
				}
				return new NullLiteral(eo->range);
			}
			case NodeKind::Call: {
				auto* c = static_cast<Call*>(expr.ptr());
				c->callee = hoistErrorExprs(c->callee, buf, indent);
				for (int i = 0; i < c->args.count(); i++) {
					c->args[i] = hoistErrorExprs(c->args[i], buf, indent);
				}
				return expr;
			}
			case NodeKind::BinOp: {
				auto* bo = static_cast<BinOp*>(expr.ptr());
				bo->left = hoistErrorExprs(bo->left, buf, indent);
				if (bo->op != Op::LogicAnd && bo->op != Op::LogicOr) {
					bo->right = hoistErrorExprs(bo->right, buf, indent);
				}
				return expr;
			}
			case NodeKind::UnOp: {
				auto* uo = static_cast<UnOp*>(expr.ptr());
				uo->expr = hoistErrorExprs(uo->expr, buf, indent);
				return expr;
			}
			case NodeKind::MemberAccess: {
				auto* ma = static_cast<MemberAccess*>(expr.ptr());
				ma->target = hoistErrorExprs(ma->target, buf, indent);
				return expr;
			}
			case NodeKind::ParenExpr: {
				auto* pr = static_cast<ParenExpr*>(expr.ptr());
				pr->expr = hoistErrorExprs(pr->expr, buf, indent);
				return expr;
			}
			case NodeKind::RefAdd: {
				auto* ra = static_cast<RefAdd*>(expr.ptr());
				ra->expr = hoistErrorExprs(ra->expr, buf, indent);
				return expr;
			}
			default:
				return expr;
		}
	}

	wx::HashTable<wx::String, bool> rawCTemps;

	wx::String emitExprWithPreStmts(wx::Ref<Node> const& expr, wx::String& buf, int indent) {
		wx::Ref<Node> e = hoistErrorExprs(expr, buf, indent);
		return emitExpr(e);
	}

	void emitStmt(wx::Ref<Node> const& stmt, wx::String& buf, int indent) {
		if (stmt == nullptr) return;
		switch (stmt->kind) {
			case NodeKind::Block: {
				appendIndent(buf, indent);
				buf.append("{\n");
				emitBlockContents(stmt, buf, indent + 1);
				appendIndent(buf, indent);
				buf.append("}\n");
				break;
			}
			case NodeKind::Decl: {
				auto* dl = static_cast<Decl*>(stmt.ptr());
				wx::Ref<Type> dt = dl->type ? dl->type : (dl->typeLiteral ? dl->typeLiteral->type : nullptr);
				wx::String cVar = wx::String("Nr_") + dl->symbol;
				wx::String rhs = "{0}";
				if (dl->value != nullptr) {
					rhs = emitExprWithPreStmts(dl->value, buf, indent);
					rhs = wrapAssignValue(dt, dl->value, rhs);
				}
				appendIndent(buf, indent);
				buf.append(cDeclVar(dt, cVar));
				buf.append(" = ");
				buf.append(rhs);
				buf.append(";\n");
				break;
			}
			case NodeKind::Assign: {
				auto* as = static_cast<Assign*>(stmt.ptr());
				// Check if target is a PropertyDecl setter!
				if (as->target != nullptr && as->target->kind == NodeKind::MemberAccess) {
					auto* ma = static_cast<MemberAccess*>(as->target.ptr());
					if (ma->target != nullptr && ma->target->type != nullptr) {
						wx::String ownerM = resolveOwnerMangled(ma->target->type);
						TypeRegistryEntry* ce = classTable.getOrNull(ownerM);
						TypeRegistryEntry* se = structTable.getOrNull(ownerM);
						Node* declNode = ce ? ce->decl : (se ? se->decl : nullptr);
						PropertyDecl* propNode = findPropertyMember(declNode, ma->member);
						if (propNode != nullptr) {
							wx::Ref<Node> valNode = as->value;
							bool isPropagate = false;
							wx::Ref<Node> orHandler;
							if (propNode->setterCanThrow && valNode != nullptr) {
								if (valNode->kind == NodeKind::ErrorPropagate) {
									isPropagate = true;
									valNode = static_cast<ErrorPropagate*>(valNode.ptr())->expr;
								} else if (valNode->kind == NodeKind::ErrorOr) {
									auto* eo = static_cast<ErrorOr*>(valNode.ptr());
									orHandler = eo->handler;
									valNode = eo->expr;
								}
							}
							wx::String rhs = emitExprWithPreStmts(valNode, buf, indent);
							wx::String recv = emitExpr(ma->target);
							bool targetIsSelfPtr = (curStruct != nullptr && ma->target->kind == NodeKind::ID &&
								static_cast<ID*>(ma->target.ptr())->symbol == "self");
							if (se != nullptr && !targetIsSelfPtr) {
								if (!isAddressableLValue(ma->target)) {
									wx::String tmp = nextTmp();
									appendIndent(buf, indent);
									buf.append(ownerM);
									buf.append(" ");
									buf.append(tmp);
									buf.append(" = ");
									buf.append(recv);
									buf.append(";\n");
									recv = wx::String("&") + tmp;
								} else {
									recv = wx::String("&(") + recv + ")";
								}
							}
							wx::String setCall = wx::String("Nrps") + innerDeclName(ownerM) + "_" + ma->member + "(" + recv + ", " + rhs + ")";
							if (propNode->setterCanThrow) {
								wx::String eTmp = nextTmp();
								wx::String eCType = cType(new ErrorType(nullptr));
								appendIndent(buf, indent);
								buf.append(eCType);
								buf.append(" ");
								buf.append(eTmp);
								buf.append(" = ");
								buf.append(setCall);
								buf.append(";\n");
								appendIndent(buf, indent);
								buf.append("if (");
								buf.append(eTmp);
								buf.append(".is_error) {\n");
								if (isPropagate) {
									appendIndent(buf, indent + 1);
									if (inTopLevelMain) {
										buf.append("fprintf(stderr, \"Uncaught error: %s\\n\", ");
										buf.append(eTmp);
										buf.append(".error ? Nr_String_cstr(");
										buf.append(eTmp);
										buf.append(".error->Nr_message, (char[16]){0}) : \"\");\n");
										appendIndent(buf, indent + 1);
										buf.append("Nr_release(");
										buf.append(eTmp);
										buf.append(".error);\n");
										appendIndent(buf, indent + 1);
										buf.append("return 1;\n");
									} else {
										buf.append("return (");
										buf.append(cType(curFuncRetType));
										buf.append("){ .is_error = 1, .error = ");
										buf.append(eTmp);
										buf.append(".error };\n");
									}
								} else if (orHandler != nullptr) {
									appendIndent(buf, indent + 1);
									buf.append("Nr_Error* Nr_error = ");
									buf.append(eTmp);
									buf.append(".error;\n");
									emitBlockContents(orHandler, buf, indent + 1);
								}
								appendIndent(buf, indent);
								buf.append("}\n");
							} else {
								appendIndent(buf, indent);
								buf.append(setCall);
								buf.append(";\n");
							}
							break;
						}
					}
				}
				if (as->target != nullptr && as->target->kind == NodeKind::Subscript) {
					auto* sub = static_cast<Subscript*>(as->target.ptr());
					wx::Ref<Type> tt = sub->target ? sub->target->type : nullptr;
					if (isStringType(tt)) {
						wx::String idx = emitExprWithPreStmts(sub->index, buf, indent);
						wx::String rhs = emitExprWithPreStmts(as->value, buf, indent);
						wx::String tgt = emitMutLValueExpr(sub->target);
						appendIndent(buf, indent);
						buf.append("Nr_String_set(&("); buf.append(tgt); buf.append("), ");
						buf.append(idx); buf.append(", "); buf.append(rhs); buf.append(");\n");
						break;
					}
					wx::Ref<Type> arrElem;
					if (isArrayType(tt, &arrElem)) {
						wx::String arrM = cType(tt);
						wx::String idx = emitExprWithPreStmts(sub->index, buf, indent);
						wx::String rhs = emitExprWithPreStmts(as->value, buf, indent);
						rhs = wrapAssignValue(arrElem, as->value, rhs);
						wx::String tgt = emitMutLValueExpr(sub->target);
						appendIndent(buf, indent);
						buf.append(arrM); buf.append("_set(&("); buf.append(tgt); buf.append("), ");
						buf.append(idx); buf.append(", "); buf.append(rhs); buf.append(");\n");
						break;
					}
					wx::Ref<Type> htKey, htVal;
					if (isHashTableType(tt, &htKey, &htVal)) {
						wx::String htM = cType(tt);
						wx::String key = emitExprWithPreStmts(sub->index, buf, indent);
						key = wrapAssignValue(htKey, sub->index, key);
						wx::String rhs = emitExprWithPreStmts(as->value, buf, indent);
						rhs = wrapAssignValue(htVal, as->value, rhs);
						wx::String tgt = emitMutLValueExpr(sub->target);
						appendIndent(buf, indent);
						buf.append(htM); buf.append("_set_impl(&("); buf.append(tgt); buf.append("), ");
						buf.append(key); buf.append(", "); buf.append(rhs); buf.append(", true);\n");
						break;
					}
				}
				wx::String rhs = emitExprWithPreStmts(as->value, buf, indent);
				rhs = wrapAssignValue(as->target->type, as->value, rhs);
				wx::String lhs = isSubscriptBasedLValue(as->target) ? emitMutLValueExpr(as->target) : emitExpr(as->target);
				if (isWeakRefType(as->target->type)) {
					wx::String tmp = nextTmp();
					appendIndent(buf, indent);
					buf.append("Nr_WeakRef ");
					buf.append(tmp);
					buf.append(" = ");
					buf.append(rhs);
					buf.append(";\n");
					appendIndent(buf, indent);
					buf.append("Nr_weak_release(");
					buf.append(lhs);
					buf.append(");\n");
					appendIndent(buf, indent);
					buf.append(lhs);
					buf.append(" = ");
					buf.append(tmp);
					buf.append(";\n");
					break;
				}
				appendIndent(buf, indent);
				buf.append(lhs);
				buf.append(" = ");
				buf.append(rhs);
				buf.append(";\n");
				break;
			}
			case NodeKind::Return: {
				auto* ret = static_cast<Return*>(stmt.ptr());
				if (inTopLevelMain) {
					appendIndent(buf, indent);
					buf.append("return 0;\n");
					break;
				}
				if (ret->value == nullptr) {
					appendIndent(buf, indent);
					if (curCanThrow && curFuncRetType != nullptr && curFuncRetType->kind == TypeKind::Error) {
						buf.append("return (");
						buf.append(cType(curFuncRetType));
						buf.append("){ .is_error = 0 };\n");
					} else {
						buf.append("return;\n");
					}
					break;
				}
				wx::String val = emitExprWithPreStmts(ret->value, buf, indent);
				val = wrapAssignValue(curFuncRetType, ret->value, val);
				if (curCanThrow && curFuncRetType != nullptr && curFuncRetType->kind == TypeKind::Error) {
					wx::String rCType = cType(curFuncRetType);
					bool valIsErr = (ret->value->type != nullptr &&
						((ret->value->type->kind == TypeKind::Unit && static_cast<UnitType*>(ret->value->type.ptr())->symbol == "Error") ||
						 isSubclassOfError(ret->value->type)));
					appendIndent(buf, indent);
					if (valIsErr) {
						buf.append("return (");
						buf.append(rCType);
						buf.append("){ .is_error = 1, .error = (Nr_Error*)");
						buf.append(val);
						buf.append(" };\n");
					} else {
						buf.append("return (");
						buf.append(rCType);
						buf.append("){ .is_error = 0, .value = ");
						buf.append(val);
						buf.append(" };\n");
					}
				} else {
					appendIndent(buf, indent);
					buf.append("return ");
					buf.append(val);
					buf.append(";\n");
				}
				break;
			}
			case NodeKind::Break: {
				auto* brk = static_cast<Break*>(stmt.ptr());
				int depth = 1;
				if (brk->depth != nullptr && brk->depth->kind == NodeKind::IntLiteral) {
					depth = (int)static_cast<IntLiteral*>(brk->depth.ptr())->value;
				}
				if (depth <= 1 || loopStack.isEmpty()) {
					appendIndent(buf, indent);
					buf.append("break;\n");
				} else {
					int targetIdx = loopStack.count() - depth;
					if (targetIdx < 0) targetIdx = 0;
					loopStack[targetIdx].usedBrk = true;
					appendIndent(buf, indent);
					buf.append("goto ");
					buf.append(loopStack[targetIdx].brkLabel);
					buf.append(";\n");
				}
				break;
			}
			case NodeKind::Continue: {
				auto* cont = static_cast<Continue*>(stmt.ptr());
				int depth = 1;
				if (cont->depth != nullptr && cont->depth->kind == NodeKind::IntLiteral) {
					depth = (int)static_cast<IntLiteral*>(cont->depth.ptr())->value;
				}
				if (depth <= 1 || loopStack.isEmpty()) {
					appendIndent(buf, indent);
					buf.append("continue;\n");
				} else {
					int targetIdx = loopStack.count() - depth;
					if (targetIdx < 0) targetIdx = 0;
					loopStack[targetIdx].usedCont = true;
					appendIndent(buf, indent);
					buf.append("goto ");
					buf.append(loopStack[targetIdx].contLabel);
					buf.append(";\n");
				}
				break;
			}
			case NodeKind::If: {
				auto* ifn = static_cast<If*>(stmt.ptr());
				wx::String cond = emitExprWithPreStmts(ifn->condition, buf, indent);
				appendIndent(buf, indent);
				buf.append("if (");
				buf.append(cond);
				buf.append(") {\n");
				emitBlockContents(ifn->thenBranch, buf, indent + 1);
				appendIndent(buf, indent);
				if (ifn->elseBranch != nullptr) {
					buf.append("} else {\n");
					emitBlockContents(ifn->elseBranch, buf, indent + 1);
					appendIndent(buf, indent);
				}
				buf.append("}\n");
				break;
			}
			case NodeKind::Switch: {
				auto* sw = static_cast<Switch*>(stmt.ptr());
				wx::String tgtVal = emitExprWithPreStmts(sw->target, buf, indent);
				wx::String tgtVar = nextTmp();
				appendIndent(buf, indent);
				buf.append(cDeclVar(sw->target->type, tgtVar));
				buf.append(" = ");
				buf.append(tgtVal);
				buf.append(";\n");
				bool tgtIsStr = isStringType(sw->target->type);
				for (int i = 0; i < sw->cases.count(); i++) {
					appendIndent(buf, indent);
					if (i > 0) buf.append("else ");
					if (!sw->cases[i].patterns.isEmpty()) {
						buf.append("if (");
						for (int p = 0; p < sw->cases[i].patterns.count(); p++) {
							if (p > 0) buf.append(" || ");
							wx::String pat = emitExpr(sw->cases[i].patterns[p]);
							if (tgtIsStr) {
								buf.append("Nr_String_eq(");
								buf.append(tgtVar);
								buf.append(", ");
								buf.append(pat);
								buf.append(")");
							} else {
								buf.append("(");
								buf.append(tgtVar);
								buf.append(" == ");
								buf.append(pat);
								buf.append(")");
							}
						}
						buf.append(") ");
					}
					buf.append("{\n");
					emitBlockContents(sw->cases[i].body, buf, indent + 1);
					appendIndent(buf, indent);
					buf.append("}\n");
				}
				break;
			}
			case NodeKind::While: {
				auto* wh = static_cast<While*>(stmt.ptr());
				int lid = nextLabelId();
				LoopLabels lbl;
				lbl.brkLabel = wx::String("_nr_brk_") + wx::int64ToString(lid);
				lbl.contLabel = wx::String("_nr_cont_") + wx::int64ToString(lid);
				loopStack.append(lbl);

				appendIndent(buf, indent);
				buf.append("while (");
				buf.append(emitExpr(wh->condition));
				buf.append(") {\n");
				emitBlockContents(wh->body, buf, indent + 1);
				LoopLabels finalLbl = loopStack.getLast();
				loopStack.removeLast();
				if (finalLbl.usedCont) {
					appendIndent(buf, indent + 1);
					buf.append(finalLbl.contLabel);
					buf.append(": ;\n");
				}
				appendIndent(buf, indent);
				buf.append("}\n");
				if (finalLbl.usedBrk) {
					appendIndent(buf, indent);
					buf.append(finalLbl.brkLabel);
					buf.append(": ;\n");
				}
				break;
			}
			case NodeKind::For: {
				auto* fr = static_cast<For*>(stmt.ptr());
				wx::String itVal = emitExprWithPreStmts(fr->iterable, buf, indent);
				int lid = nextLabelId();
				LoopLabels lbl;
				lbl.brkLabel = wx::String("_nr_brk_") + wx::int64ToString(lid);
				lbl.contLabel = wx::String("_nr_cont_") + wx::int64ToString(lid);
				loopStack.append(lbl);

				wx::Ref<Type> elemT;
				if (fr->iterable != nullptr && isArrayType(fr->iterable->type, &elemT)) {
					wx::String arrVar = nextTmp();
					wx::String lenVar = nextTmp();
					wx::String idxVar = nextTmp();
					wx::String arrM = cType(fr->iterable->type);
					appendIndent(buf, indent);
					buf.append(arrM); buf.append(" "); buf.append(arrVar); buf.append(" = "); buf.append(itVal); buf.append(";\n");
					appendIndent(buf, indent);
					buf.append("Nr_Int "); buf.append(lenVar); buf.append(" = "); buf.append(arrM); buf.append("_count("); buf.append(arrVar); buf.append(");\n");
					appendIndent(buf, indent);
					buf.append("for (Nr_Int ");
					buf.append(idxVar);
					buf.append(" = 0; ");
					buf.append(idxVar);
					buf.append(" < ");
					buf.append(lenVar);
					buf.append("; ");
					buf.append(idxVar);
					buf.append("++) {\n");
					appendIndent(buf, indent + 1);
					buf.append(cDeclVar(elemT, wx::String("Nr_") + fr->varName));
					buf.append(" = ");
					wx::String elemExpr = arrVar + ".heap->items[" + idxVar + "]";
					buf.append(isManagedType(elemT) ? emitRetainExpr(elemT, elemExpr) : elemExpr);
					buf.append(";\n");
				} else {
					wx::String rngVar = nextTmp();
					appendIndent(buf, indent);
					buf.append("Nr_Range ");
					buf.append(rngVar);
					buf.append(" = ");
					buf.append(itVal);
					buf.append(";\n");
					appendIndent(buf, indent);
					buf.append("for (Nr_Int Nr_");
					buf.append(fr->varName);
					buf.append(" = ");
					buf.append(rngVar);
					buf.append(".start; ");
					buf.append(rngVar);
					buf.append(".inclusive ? (Nr_");
					buf.append(fr->varName);
					buf.append(" <= ");
					buf.append(rngVar);
					buf.append(".end) : (Nr_");
					buf.append(fr->varName);
					buf.append(" < ");
					buf.append(rngVar);
					buf.append(".end); Nr_");
					buf.append(fr->varName);
					buf.append("++) {\n");
				}
				emitBlockContents(fr->body, buf, indent + 1);
				LoopLabels finalLbl = loopStack.getLast();
				loopStack.removeLast();
				if (finalLbl.usedCont) {
					appendIndent(buf, indent + 1);
					buf.append(finalLbl.contLabel);
					buf.append(": ;\n");
				}
				appendIndent(buf, indent);
				buf.append("}\n");
				if (finalLbl.usedBrk) {
					appendIndent(buf, indent);
					buf.append(finalLbl.brkLabel);
					buf.append(": ;\n");
				}
				break;
			}
			case NodeKind::RefRemove: {
				auto* rr = static_cast<RefRemove*>(stmt.ptr());
				wx::Ref<Type> t = rr->expr ? rr->expr->type : nullptr;
				wx::String e = isSubscriptBasedLValue(rr->expr) ? emitMutLValueExpr(rr->expr) : emitExpr(rr->expr);
				wx::String rel = emitReleaseStmt(t, e);
				if (!rel.isEmpty()) {
					appendIndent(buf, indent);
					buf.append(rel);
					buf.append("\n");
				}
				break;
			}
			default: {
				wx::String e = emitExprWithPreStmts(stmt, buf, indent);
				if (stmt->kind != NodeKind::ErrorPropagate && stmt->kind != NodeKind::ErrorOr) {
					appendIndent(buf, indent);
					buf.append(e);
					buf.append(";\n");
				}
				break;
			}
		}
	}

	bool isSubclassOfError(wx::Ref<Type> const& t) const {
		if (t == nullptr) return false;
		wx::String m = resolveClassMangledFromType(t, curModulePath);
		int guard = 0;
		while (!m.isEmpty() && guard++ < 64) {
			if (m == "Nr_Error") return true;
			TypeRegistryEntry const* e = classTable.getOrNull(m);
			if (e == nullptr) break;
			m = e->baseMangledName;
		}
		return false;
	}

	wx::String resolveOwnerMangled(wx::Ref<Type> const& t) const {
		if (t == nullptr) return "";
		wx::String cm = resolveClassMangledFromType(t, curModulePath);
		if (classTable.has(cm)) return cm;
		wx::String sm = resolveStructMangledFromType(t, curModulePath);
		if (structTable.has(sm)) return sm;
		return cm;
	}

	bool hasPropertyMember(Node* declNode, wx::String const& memberName) const {
		if (declNode == nullptr) return false;
		wx::List<wx::Ref<Node>>* members = nullptr;
		if (declNode->kind == NodeKind::ClassDecl) members = &static_cast<ClassDecl*>(declNode)->members;
		else if (declNode->kind == NodeKind::StructDecl) members = &static_cast<StructDecl*>(declNode)->members;
		if (members == nullptr) return false;
		for (int i = 0; i < members->count(); i++) {
			if ((*members)[i] != nullptr && (*members)[i]->kind == NodeKind::PropertyDecl) {
				if (static_cast<PropertyDecl*>((*members)[i].ptr())->symbol == memberName) return true;
			}
		}
		return false;
	}

	bool isAddressableLValue(wx::Ref<Node> const& n) const {
		if (n == nullptr) return false;
		if (n->kind == NodeKind::ID) return true;
		if (n->kind == NodeKind::MemberAccess) {
			auto* ma = static_cast<MemberAccess*>(n.ptr());
			wx::Ref<Type> tt = ma->target ? ma->target->type : nullptr;
			if (isStringType(tt) || isArrayType(tt) || isHashTableType(tt) || isWeakRefType(tt)) return false;
			wx::String ownerM = resolveOwnerMangled(tt);
			TypeRegistryEntry const* ce = classTable.getOrNull(ownerM);
			TypeRegistryEntry const* se = structTable.getOrNull(ownerM);
			if (ce != nullptr) {
				wx::String curM = ownerM;
				int guard = 0;
				while (!curM.isEmpty() && guard++ < 64) {
					TypeRegistryEntry const* curE = classTable.getOrNull(curM);
					if (curE == nullptr) break;
					if (hasPropertyMember(curE->decl, ma->member)) return false;
					if (hasFieldMember(curE->decl, ma->member)) return true;
					curM = curE->baseMangledName;
				}
				return false;
			}
			if (se != nullptr) {
				if (hasPropertyMember(se->decl, ma->member)) return false;
				return isAddressableLValue(ma->target);
			}
			if (tt != nullptr && tt->kind == TypeKind::Tuple) {
				return isAddressableLValue(ma->target);
			}
			return true;
		}
		if (n->kind == NodeKind::Subscript) {
			auto* sub = static_cast<Subscript*>(n.ptr());
			wx::Ref<Type> tt = sub->target ? sub->target->type : nullptr;
			if (isArrayType(tt) || isHashTableType(tt)) {
				return isAddressableLValue(sub->target);
			}
			return true;
		}
		return false;
	}

	bool isSubscriptBasedLValue(wx::Ref<Node> const& n) const {
		if (n == nullptr) return false;
		if (n->kind == NodeKind::Subscript) {
			auto* sub = static_cast<Subscript*>(n.ptr());
			wx::Ref<Type> tt = sub->target ? sub->target->type : nullptr;
			return isArrayType(tt) || isHashTableType(tt);
		}
		if (n->kind == NodeKind::MemberAccess) {
			return isSubscriptBasedLValue(static_cast<MemberAccess*>(n.ptr())->target);
		}
		return false;
	}

	wx::String emitMutLValueExpr(wx::Ref<Node> const& n) {
		if (n == nullptr) return "0";
		if (n->kind == NodeKind::Subscript) {
			auto* sub = static_cast<Subscript*>(n.ptr());
			wx::Ref<Type> tt = sub->target ? sub->target->type : nullptr;
			if (isArrayType(tt) || isHashTableType(tt)) {
				wx::String containerM = cType(tt);
				wx::String tgt = emitMutLValueExpr(sub->target);
				wx::String idx = emitExpr(sub->index);
				return wx::String("(*") + containerM + "_mut(&(" + tgt + "), " + idx + "))";
			}
			return emitExpr(n);
		}
		if (n->kind == NodeKind::MemberAccess) {
			auto* ma = static_cast<MemberAccess*>(n.ptr());
			if (!isSubscriptBasedLValue(ma->target)) {
				return emitExpr(n);
			}
			wx::Ref<Type> tt = ma->target ? ma->target->type : nullptr;
			wx::String tgt = emitMutLValueExpr(ma->target);
			if (tt != nullptr && tt->kind == TypeKind::Tuple) {
				auto* tp = static_cast<TupleType*>(tt.ptr());
				wx::String fName = ma->member;
				if (ma->member.count() == 1 && ma->member[0] >= 'a' && ma->member[0] <= 'z') {
					int idx = ma->member[0] - 'a';
					if (idx < tp->elements.count() && !tp->elements[idx].name.isEmpty()) {
						fName = tp->elements[idx].name;
					}
				}
				return wx::String("(") + tgt + ".Nr_" + fName + ")";
			}
			wx::String ownerM = resolveOwnerMangled(tt);
			TypeRegistryEntry* ce = classTable.getOrNull(ownerM);
			if (ce != nullptr) {
				wx::String curM = ownerM;
				int guard = 0;
				while (!curM.isEmpty() && guard++ < 64) {
					TypeRegistryEntry* curE = classTable.getOrNull(curM);
					if (curE == nullptr) break;
					if (hasFieldMember(curE->decl, ma->member)) {
						return wx::String("((") + curM + "*)" + tgt + ")->Nr_" + ma->member;
					}
					curM = curE->baseMangledName;
				}
			}
			TypeRegistryEntry* se = structTable.getOrNull(ownerM);
			if (se != nullptr) {
				bool isForeign = foreignTypeSyms.has(static_cast<StructDecl*>(se->decl)->name);
				return wx::String("(") + tgt + (isForeign ? "." : ".Nr_") + ma->member + ")";
			}
			return wx::String("(") + tgt + ".Nr_" + ma->member + ")";
		}
		return emitExpr(n);
	}

	wx::String wrapAssignValue(wx::Ref<Type> const& targetType, wx::Ref<Node> const& valNode, wx::String const& valExpr) {
		if (targetType == nullptr || valNode == nullptr) return valExpr;
		if (targetType->kind == TypeKind::Optional && !isStrongRefType(static_cast<OptionalType*>(targetType.ptr())->inner)) {
			if (valNode->type == nullptr || valNode->type->kind != TypeKind::Optional) {
				wx::String oc = cType(targetType);
				if (valNode->kind == NodeKind::NullLiteral) {
					return wx::String("((") + oc + "){ .has_value = 0 })";
				}
				return wx::String("((") + oc + "){ .has_value = 1, .value = " + valExpr + " })";
			}
		}
		if (valNode->kind == NodeKind::NullLiteral && !isStrongRefType(targetType)) {
			wx::String tc = cType(targetType);
			if (tc != "void") {
				return wx::String("((") + tc + "){0})";
			}
		}
		if (isStrongRefType(targetType) && valNode->type != nullptr && isStrongRefType(valNode->type)) {
			wx::String tc = cType(targetType);
			wx::String vc = cType(valNode->type);
			if (tc != vc && valNode->kind != NodeKind::NullLiteral) {
				return wx::String("((") + tc + ")" + valExpr + ")";
			}
		}
		return valExpr;
	}

	wx::String escapeCString(wx::String const& s) const {
		wx::String res("\"");
		for (int i = 0; i < s.count(); i++) {
			unsigned char b = (unsigned char)s[i];
			switch (b) {
				case '\n': res.append("\\n"); break;
				case '\r': res.append("\\r"); break;
				case '\t': res.append("\\t"); break;
				case '\\': res.append("\\\\"); break;
				case '"': res.append("\\\""); break;
				case '\0': res.append("\\0"); break;
				default:
					if (b >= 32 && b < 127) {
						char ch[2] = {(char)b, 0};
						res.append(ch);
					} else {
						char hex[8];
						snprintf(hex, sizeof(hex), "\\x%02X", (unsigned)b);
						res.append(hex);
					}
					break;
			}
		}
		res.append("\"");
		return res;
	}

	wx::String emitExprToString(wx::Ref<Node> const& part, bool& outOwned) {
		wx::Ref<Type> pt = part->type;
		if (pt != nullptr && pt->kind == TypeKind::Unit) {
			wx::String const& s = static_cast<UnitType*>(pt.ptr())->symbol;
			if (s == "String") {
				outOwned = (part->kind == NodeKind::StringLiteral || part->kind == NodeKind::StringInterp);
				return emitExpr(part);
			}
			if (s == "Bool") {
				outOwned = true;
				return wx::String("Nr_String_fromBool(") + emitExpr(part) + ")";
			}
			if (s == "Null") {
				outOwned = true;
				return wx::String("Nr_String_fromNull(") + emitExpr(part) + ")";
			}
			if (s == "Float" || s == "Float32" || s == "Float64") {
				outOwned = true;
				return wx::String("Nr_String_fromFloat((Nr_Float)") + emitExpr(part) + ")";
			}
		}
		outOwned = true;
		return wx::String("Nr_String_fromInt((Nr_Int)") + emitExpr(part) + ")";
	}

	wx::String emitExpr(wx::Ref<Node> const& expr) {
		if (expr == nullptr) return "0";
		switch (expr->kind) {
			case NodeKind::NullLiteral:
				return "NULL";
			case NodeKind::BoolLiteral:
				return static_cast<BoolLiteral*>(expr.ptr())->value ? "1" : "0";
			case NodeKind::ByteLiteral: {
				char buf[16];
				snprintf(buf, sizeof(buf), "%u", (unsigned)static_cast<ByteLiteral*>(expr.ptr())->value);
				return wx::String(buf);
			}
			case NodeKind::IntLiteral: {
				wx::String s = wx::int64ToString(static_cast<IntLiteral*>(expr.ptr())->value);
				s.append("LL");
				return s;
			}
			case NodeKind::FloatLiteral: {
				char buf[64];
				snprintf(buf, sizeof(buf), "%.17g", static_cast<FloatLiteral*>(expr.ptr())->value);
				wx::String s(buf);
				if (!s.contains(".") && !s.contains("e") && !s.contains("E")) s.append(".0");
				return s;
			}
			case NodeKind::StringLiteral: {
				auto* sl = static_cast<StringLiteral*>(expr.ptr());
				return wx::String("Nr_String_const(") + escapeCString(sl->value) + ", " + wx::int64ToString(sl->value.count()) + "ULL)";
			}
			case NodeKind::StringInterp: {
				auto* si = static_cast<StringInterp*>(expr.ptr());
				if (si->parts.isEmpty()) return "Nr_String_const(\"\", 0ULL)";
				bool o0 = false;
				wx::String cur = emitExprToString(si->parts[0], o0);
				if (!o0) {
					cur = wx::String("Nr_String_concat2(") + cur + ", Nr_String_const(\"\", 0ULL), false, false)";
				}
				for (int i = 1; i < si->parts.count(); i++) {
					bool oi = false;
					wx::String p = emitExprToString(si->parts[i], oi);
					cur = wx::String("Nr_String_concat2(") + cur + ", " + p + ", true, " + (oi ? "true" : "false") + ")";
				}
				return cur;
			}
			case NodeKind::ListLiteral: {
				auto* ll = static_cast<ListLiteral*>(expr.ptr());
				wx::Ref<Type> elemT;
				isArrayType(ll->type, &elemT);
				wx::String arrM = cType(ll->type);
				if (ll->items.isEmpty()) {
					return wx::String("((") + arrM + "){ .heap = NULL })";
				}
				wx::String heapM = wx::String("Nr_Heap") + innerDeclName(arrM);
				wx::String hName = wx::String("Nr_mkarr_") + nextTmp();
				wx::String proto = wx::String("static ") + arrM + " " + hName + "(";
				for (int i = 0; i < ll->items.count(); i++) {
					if (i > 0) proto.append(", ");
					proto.append(cDeclVar(elemT, wx::String("a") + wx::int64ToString(i)));
				}
				proto.append(")");
				extraProtos.append(proto);
				extraProtos.append(";\n");

				wx::String helper = proto + " {\n    " + heapM + "* h = " + heapM + "_alloc(" + wx::int64ToString(ll->items.count()) + ");\n";
				helper.append("    h->count = ");
				helper.append(wx::int64ToString(ll->items.count()));
				helper.append(";\n");
				for (int i = 0; i < ll->items.count(); i++) {
					helper.append("    h->items[");
					helper.append(wx::int64ToString(i));
					helper.append("] = a");
					helper.append(wx::int64ToString(i));
					helper.append(";\n");
				}
				helper.append("    return ("); helper.append(arrM); helper.append("){ .heap = h };\n}\n\n");
				extraHelpers.append(helper);

				wx::String call = hName + "(";
				for (int i = 0; i < ll->items.count(); i++) {
					if (i > 0) call.append(", ");
					wx::String itemExpr = emitExpr(ll->items[i]);
					call.append(wrapAssignValue(elemT, ll->items[i], itemExpr));
				}
				call.append(")");
				return call;
			}
			case NodeKind::HashTableLiteral: {
				auto* ht = static_cast<HashTableLiteral*>(expr.ptr());
				wx::Ref<Type> keyT;
				wx::Ref<Type> valT;
				isHashTableType(ht->type, &keyT, &valT);
				wx::String htM = cType(ht->type);
				if (ht->entries.isEmpty()) {
					return wx::String("((") + htM + "){ .heap = NULL })";
				}
				wx::String hName = wx::String("Nr_mkht_") + nextTmp();
				wx::String proto = wx::String("static ") + htM + " " + hName + "(";
				for (int i = 0; i < ht->entries.count(); i++) {
					if (i > 0) proto.append(", ");
					proto.append(cDeclVar(keyT, wx::String("k") + wx::int64ToString(i)));
					proto.append(", ");
					proto.append(cDeclVar(valT, wx::String("v") + wx::int64ToString(i)));
				}
				proto.append(")");
				extraProtos.append(proto);
				extraProtos.append(";\n");

				extraHelpers.append(proto);
				extraHelpers.append(" {\n    ");
				extraHelpers.append(htM);
				extraHelpers.append(" h = { NULL };\n");
				for (int i = 0; i < ht->entries.count(); i++) {
					extraHelpers.append("    ");
					extraHelpers.append(htM);
					extraHelpers.append("_set_impl(&h, k");
					extraHelpers.append(wx::int64ToString(i));
					extraHelpers.append(", v");
					extraHelpers.append(wx::int64ToString(i));
					extraHelpers.append(", false);\n");
				}
				extraHelpers.append("    return h;\n}\n\n");

				wx::String call = hName + "(";
				for (int i = 0; i < ht->entries.count(); i++) {
					if (i > 0) call.append(", ");
					wx::String ke = emitExpr(ht->entries[i].key);
					wx::String ve = emitExpr(ht->entries[i].value);
					call.append(wrapAssignValue(keyT, ht->entries[i].key, ke));
					call.append(", ");
					call.append(wrapAssignValue(valT, ht->entries[i].value, ve));
				}
				call.append(")");
				return call;
			}
			case NodeKind::TupleLiteral: {
				auto* tp = static_cast<TupleLiteral*>(expr.ptr());
				wx::String tc = cType(tp->type);
				wx::String res = wx::String("(") + tc + "){ ";
				for (int i = 0; i < tp->entries.count(); i++) {
					if (i > 0) res.append(", ");
					if (!tp->entries[i].name.isEmpty()) {
						res.append(".Nr_");
						res.append(tp->entries[i].name);
						res.append(" = ");
					}
					res.append(emitExpr(tp->entries[i].value));
				}
				res.append(" }");
				return res;
			}
			case NodeKind::ParenExpr:
				return wx::String("(") + emitExpr(static_cast<ParenExpr*>(expr.ptr())->expr) + ")";
			case NodeKind::ID: {
				wx::String const& sym = static_cast<ID*>(expr.ptr())->symbol;
				if (rawCTemps.has(sym) || foreignSyms.has(sym)) return sym;
				return wx::String("Nr_") + sym;
			}
			case NodeKind::RefAdd: {
				auto* ra = static_cast<RefAdd*>(expr.ptr());
				wx::Ref<Type> t = ra->type ? ra->type : (ra->expr ? ra->expr->type : nullptr);
				return emitRetainExpr(t, emitExpr(ra->expr));
			}
			case NodeKind::TypeCheck: {
				auto* tc = static_cast<TypeCheck*>(expr.ptr());
				wx::Ref<Type> targetT = tc->typeLiteral ? tc->typeLiteral->type : nullptr;
				wx::String targetM = resolveClassMangledFromType(targetT, curModulePath);
				uint32_t tid = classTable.has(targetM) ? classTable[targetM].typeId : (targetM == "Nr_Error" ? 4 : 0);
				if (tid == 0 || tc->expr == nullptr || !isStrongRefType(tc->expr->type)) {
					wx::String lhsK = tc->expr && tc->expr->type ? encodeTypeInner(tc->expr->type) : wx::String("");
					wx::String rhsK = targetT ? encodeTypeInner(targetT) : wx::String("");
					return (lhsK == rhsK && !lhsK.isEmpty()) ? "1" : "0";
				}
				wx::String objE = emitExpr(tc->expr);
				return wx::String("(") + objE + " != NULL && Nr_isSubclass(((Nr_Object*)" + objE + ")->type_id, " + wx::int64ToString(tid) + "))";
			}
			case NodeKind::TypeCast: {
				auto* tc = static_cast<TypeCast*>(expr.ptr());
				return wx::String("((") + cType(tc->type) + ")" + emitExpr(tc->expr) + ")";
			}
			case NodeKind::UnOp: {
				auto* uo = static_cast<UnOp*>(expr.ptr());
				wx::String opStr = "-";
				if (uo->op == Op::Not) opStr = "~";
				else if (uo->op == Op::LogicNot) opStr = "!";
				return wx::String("(") + opStr + emitExpr(uo->expr) + ")";
			}
			case NodeKind::BinOp: {
				auto* bo = static_cast<BinOp*>(expr.ptr());
				if (bo->op == Op::RangeExclusive || bo->op == Op::RangeInclusive) {
					return wx::String("((Nr_Range){ .start = (Nr_Int)(") + emitExpr(bo->left) +
						"), .end = (Nr_Int)(" + emitExpr(bo->right) + "), .inclusive = " +
						(bo->op == Op::RangeInclusive ? "1" : "0") + " })";
				}
				if ((bo->op == Op::Equal || bo->op == Op::NotEqual) &&
					isStringType(bo->left->type) && isStringType(bo->right->type)) {
					wx::String eq = wx::String("Nr_String_eq(") + emitExpr(bo->left) + ", " + emitExpr(bo->right) + ")";
					return (bo->op == Op::NotEqual) ? (wx::String("(!") + eq + ")") : eq;
				}
				if (bo->op == Op::Equal || bo->op == Op::NotEqual) {
					wx::Ref<Node> optNode;
					if (bo->right && bo->right->kind == NodeKind::NullLiteral && bo->left && bo->left->type &&
						bo->left->type->kind == TypeKind::Optional && !isStrongRefType(static_cast<OptionalType*>(bo->left->type.ptr())->inner)) {
						optNode = bo->left;
					} else if (bo->left && bo->left->kind == NodeKind::NullLiteral && bo->right && bo->right->type &&
						bo->right->type->kind == TypeKind::Optional && !isStrongRefType(static_cast<OptionalType*>(bo->right->type.ptr())->inner)) {
						optNode = bo->right;
					}
					if (optNode != nullptr) {
						wx::String hv = wx::String("(") + emitExpr(optNode) + ".has_value)";
						return (bo->op == Op::Equal) ? (wx::String("(!") + hv + ")") : hv;
					}
				}
				char const* opStr = "+";
				switch (bo->op) {
					case Op::Add: opStr = "+"; break;
					case Op::Substract: opStr = "-"; break;
					case Op::Multiply: opStr = "*"; break;
					case Op::Divide: opStr = "/"; break;
					case Op::Modulo: opStr = "%"; break;
					case Op::ShiftLeft: opStr = "<<"; break;
					case Op::ShiftRight: opStr = ">>"; break;
					case Op::And: opStr = "&"; break;
					case Op::Xor: opStr = "^"; break;
					case Op::Or: opStr = "|"; break;
					case Op::Less: opStr = "<"; break;
					case Op::LessEqual: opStr = "<="; break;
					case Op::Greater: opStr = ">"; break;
					case Op::GreaterEqual: opStr = ">="; break;
					case Op::Equal: opStr = "=="; break;
					case Op::NotEqual: opStr = "!="; break;
					case Op::LogicAnd: opStr = "&&"; break;
					case Op::LogicOr: opStr = "||"; break;
					default: break;
				}
				return wx::String("(") + emitExpr(bo->left) + " " + opStr + " " + emitExpr(bo->right) + ")";
			}
			case NodeKind::MemberAccess: {
				auto* ma = static_cast<MemberAccess*>(expr.ptr());
				// 1. Module member access (e.g., A.x, A.B.extra)
				wx::List<wx::String> modChain;
				if (tryExtractModuleChain(ma->target, modChain)) {
					return mangleSymbol(modChain, ma->member);
				}
				// 2. Builtin type constants & Enum members (Int.minValue, Status.inProgress, Parser.TokenKind.Newline)
				if (ma->target != nullptr && ma->target->type != nullptr) {
					if (ma->target->type->kind == TypeKind::Member) {
						wx::String emModKey = wx::String("Nr") + encodeTypeInner(ma->target->type) + "::" + ma->member;
						if (enumMemberToFull.has(emModKey)) return enumMemberToFull[emModKey];
						auto* mt = static_cast<MemberType*>(ma->target->type.ptr());
						if (enumMemberToFull.has(mt->member + "::" + ma->member)) return enumMemberToFull[mt->member + "::" + ma->member];
					}
					if (ma->target->kind == NodeKind::ID && ma->target->type->kind == TypeKind::Unit) {
						wx::String const& tName = static_cast<UnitType*>(ma->target->type.ptr())->symbol;
						if (tName == "Int") {
							if (ma->member == "minValue") return "INT64_MIN";
							if (ma->member == "maxValue") return "INT64_MAX";
						}
						if (tName == "Float") {
							if (ma->member == "infinity") return "INFINITY";
							if (ma->member == "nan") return "NAN";
							if (ma->member == "epsilon") return "DBL_EPSILON";
							if (ma->member == "minValue") return "DBL_MIN";
							if (ma->member == "maxValue") return "DBL_MAX";
							if (ma->member == "minSafeIntValue") return "(-9007199254740991.0)";
							if (ma->member == "maxSafeIntValue") return "9007199254740991.0";
						}
						// Enum member (Status.inProgress)
						wx::String emKey = mangleSymbol({}, tName) + "::" + ma->member;
						if (enumMemberToFull.has(emKey)) return enumMemberToFull[emKey];
						if (enumMemberToFull.has(tName + "::" + ma->member)) return enumMemberToFull[tName + "::" + ma->member];
					}
				}
				wx::Ref<Type> tt = ma->target ? ma->target->type : nullptr;
				// 3. String / Array / HashTable properties
				if (isStringType(tt)) {
					if (ma->member == "count") return wx::String("Nr_String_count(") + emitExpr(ma->target) + ")";
				}
				wx::Ref<Type> arrElT;
				if (isArrayType(tt, &arrElT)) {
					wx::String arrM = cType(tt);
					if (ma->member == "count") return arrM + "_count(" + emitExpr(ma->target) + ")";
					if (ma->member == "first") return arrM + "_first(" + emitExpr(ma->target) + ")";
					if (ma->member == "last") return arrM + "_last(" + emitExpr(ma->target) + ")";
				}
				if (isHashTableType(tt)) {
					wx::String htM = cType(tt);
					if (ma->member == "count") return htM + "_count(" + emitExpr(ma->target) + ")";
				}
				// 4. WeakRef<T>.value
				if (isWeakRefType(tt) && ma->member == "value") {
					return wx::String("((") + cType(ma->type) + ")Nr_weak_lock(" + emitExpr(ma->target) + "))";
				}
				// 5. C.Pointer<T>.value
				if (tt != nullptr && tt->kind == TypeKind::Generic) {
					auto* gt = static_cast<GenericType*>(tt.ptr());
					if (gt->base != nullptr && gt->base->kind == TypeKind::Member) {
						auto* mt = static_cast<MemberType*>(gt->base.ptr());
						if (mt->base && mt->base->kind == TypeKind::Unit &&
							static_cast<UnitType*>(mt->base.ptr())->symbol == "C" &&
							mt->member == "Pointer" && ma->member == "value") {
							return wx::String("(*(") + emitExpr(ma->target) + "))";
						}
					}
				}
				// 6. Tuple member
				if (tt != nullptr && tt->kind == TypeKind::Tuple) {
					auto* tp = static_cast<TupleType*>(tt.ptr());
					wx::String fName = ma->member;
					if (ma->member.count() == 1 && ma->member[0] >= 'a' && ma->member[0] <= 'z') {
						int idx = ma->member[0] - 'a';
						if (idx < tp->elements.count() && !tp->elements[idx].name.isEmpty()) {
							fName = tp->elements[idx].name;
						}
					}
					return wx::String("(") + emitExpr(ma->target) + ".Nr_" + fName + ")";
				}
				// 7. Class / Struct Property getter or Field access (handling class inheritance!)
				wx::String ownerM = resolveOwnerMangled(tt);
				TypeRegistryEntry* ce = classTable.getOrNull(ownerM);
				TypeRegistryEntry* se = structTable.getOrNull(ownerM);
				if (ce != nullptr) {
					// Walk inheritance chain to find which class owns the field/property!
					wx::String curM = ownerM;
					wx::String superPrefix;
					int guard = 0;
					while (!curM.isEmpty() && guard++ < 64) {
						TypeRegistryEntry* curE = classTable.getOrNull(curM);
						if (curE == nullptr) break;
						if (hasPropertyMember(curE->decl, ma->member)) {
							return wx::String("Nrpg") + innerDeclName(curM) + "_" + ma->member + "((" + curM + "*)" + emitExpr(ma->target) + ")";
						}
						if (hasFieldMember(curE->decl, ma->member)) {
							return wx::String("((") + curM + "*)" + emitExpr(ma->target) + ")->Nr_" + ma->member;
						}
						curM = curE->baseMangledName;
					}
				}
				if (se != nullptr) {
					bool isForeign = foreignTypeSyms.has(static_cast<StructDecl*>(se->decl)->name);
					bool targetIsSelfPtr = (curStruct != nullptr && ma->target->kind == NodeKind::ID &&
						static_cast<ID*>(ma->target.ptr())->symbol == "self");
					if (hasPropertyMember(se->decl, ma->member)) {
						wx::String recvArg = targetIsSelfPtr ? emitExpr(ma->target) : (wx::String("&(") + emitExpr(ma->target) + ")");
						return wx::String("Nrpg") + innerDeclName(ownerM) + "_" + ma->member + "(" + recvArg + ")";
					}
					if (targetIsSelfPtr) {
						return wx::String("(Nr_self->Nr_") + ma->member + ")";
					}
					return wx::String("(") + emitExpr(ma->target) + (isForeign ? "." : ".Nr_") + ma->member + ")";
				}
				return wx::String("(") + emitExpr(ma->target) + "->Nr_" + ma->member + ")";
			}
			case NodeKind::Call:
				return emitCall(static_cast<Call*>(expr.ptr()));
			case NodeKind::Subscript: {
				auto* sub = static_cast<Subscript*>(expr.ptr());
				wx::Ref<Type> tt = sub->target ? sub->target->type : nullptr;
				if (isArrayType(tt)) {
					return cType(tt) + "_get(" + emitExpr(sub->target) + ", " + emitExpr(sub->index) + ")";
				}
				if (isStringType(tt)) {
					return wx::String("Nr_String_get(") + emitExpr(sub->target) + ", " + emitExpr(sub->index) + ")";
				}
				if (isHashTableType(tt)) {
					return cType(tt) + "_get(" + emitExpr(sub->target) + ", " + emitExpr(sub->index) + ")";
				}
				return wx::String("(") + emitExpr(sub->target) + "[" + emitExpr(sub->index) + "])";
			}
			case NodeKind::If: {
				auto* ifn = static_cast<If*>(expr.ptr());
				return wx::String("(") + emitExpr(ifn->condition) + " ? (" + emitExpr(ifn->thenBranch) + ") : (" + emitExpr(ifn->elseBranch) + "))";
			}
			case NodeKind::Switch: {
				auto* sw = static_cast<Switch*>(expr.ptr());
				wx::String hName = wx::String("Nr_sw_") + nextTmp();
				wx::String retC = cType(sw->type);
				wx::String tgtC = cType(sw->target->type);
				bool tgtIsStr = isStringType(sw->target->type);
				extraProtos.append("static ");
				extraProtos.append(retC);
				extraProtos.append(" ");
				extraProtos.append(hName);
				extraProtos.append("(");
				extraProtos.append(tgtC);
				extraProtos.append(" _tgt);\n");

				extraHelpers.append("static ");
				extraHelpers.append(retC);
				extraHelpers.append(" ");
				extraHelpers.append(hName);
				extraHelpers.append("(");
				extraHelpers.append(tgtC);
				extraHelpers.append(" _tgt) {\n");
				for (int i = 0; i < sw->cases.count(); i++) {
					extraHelpers.append("    ");
					if (i > 0) extraHelpers.append("else ");
					if (!sw->cases[i].patterns.isEmpty()) {
						extraHelpers.append("if (");
						for (int p = 0; p < sw->cases[i].patterns.count(); p++) {
							if (p > 0) extraHelpers.append(" || ");
							wx::String pat = emitExpr(sw->cases[i].patterns[p]);
							if (tgtIsStr) extraHelpers.append(wx::String("Nr_String_eq(_tgt, ") + pat + ")");
							else extraHelpers.append(wx::String("(_tgt == ") + pat + ")");
						}
						extraHelpers.append(") ");
					}
					extraHelpers.append("{ return ");
					extraHelpers.append(emitExpr(sw->cases[i].body));
					extraHelpers.append("; }\n");
				}
				extraHelpers.append("    ");
				extraHelpers.append(retC);
				extraHelpers.append(" _def = {0}; return _def;\n}\n\n");
				return wx::String(hName) + "(" + emitExpr(sw->target) + ")";
			}
			default:
				return "0";
		}
	}

	PropertyDecl* findPropertyMember(Node* declNode, wx::String const& memberName) const {
		if (declNode == nullptr) return nullptr;
		wx::List<wx::Ref<Node>>* members = nullptr;
		if (declNode->kind == NodeKind::ClassDecl) members = &static_cast<ClassDecl*>(declNode)->members;
		else if (declNode->kind == NodeKind::StructDecl) members = &static_cast<StructDecl*>(declNode)->members;
		if (members == nullptr) return nullptr;
		for (int i = 0; i < members->count(); i++) {
			if ((*members)[i] != nullptr && (*members)[i]->kind == NodeKind::PropertyDecl) {
				auto* pd = static_cast<PropertyDecl*>((*members)[i].ptr());
				if (pd->symbol == memberName) return pd;
			}
		}
		return nullptr;
	}

	bool hasFieldMember(Node* declNode, wx::String const& memberName) const {
		if (declNode == nullptr) return false;
		wx::List<wx::Ref<Node>>* members = nullptr;
		if (declNode->kind == NodeKind::ClassDecl) members = &static_cast<ClassDecl*>(declNode)->members;
		else if (declNode->kind == NodeKind::StructDecl) members = &static_cast<StructDecl*>(declNode)->members;
		if (members == nullptr) return false;
		for (int i = 0; i < members->count(); i++) {
			if ((*members)[i] != nullptr && (*members)[i]->kind == NodeKind::Decl) {
				if (static_cast<Decl*>((*members)[i].ptr())->symbol == memberName) return true;
			}
		}
		return false;
	}

	bool tryExtractModuleChain(wx::Ref<Node> const& n, wx::List<wx::String>& outPath) const {
		if (n == nullptr) return false;
		if (n->kind == NodeKind::ID && (n->type == nullptr || n->type->kind == TypeKind::Unknown)) {
			wx::String const& sym = static_cast<ID*>(n.ptr())->symbol;
			if (knownModules.has(sym) || n->type == nullptr) {
				outPath.append(sym);
				return true;
			}
		}
		if (n->kind == NodeKind::MemberAccess && (n->type == nullptr || n->type->kind == TypeKind::Unknown)) {
			auto* ma = static_cast<MemberAccess*>(n.ptr());
			if (tryExtractModuleChain(ma->target, outPath)) {
				outPath.append(ma->member);
				return true;
			}
		}
		return false;
	}

	wx::String emitCallArgsList(wx::List<wx::Ref<Node>> const& args, bool leadingComma, wx::List<FuncParam> const* params = nullptr) {
		wx::String res;
		int total = (params != nullptr && params->count() > args.count()) ? params->count() : args.count();
		for (int i = 0; i < total; i++) {
			if (leadingComma || i > 0) res.append(", ");
			wx::Ref<Node> argNode = (i < args.count()) ? args[i] : (*params)[i].defaultValue;
			wx::String exprStr = emitExpr(argNode);
			if (params != nullptr && i < params->count() && (*params)[i].typeLiteral != nullptr) {
				exprStr = wrapAssignValue((*params)[i].typeLiteral->type, argNode, exprStr);
			}
			res.append(exprStr);
		}
		return res;
	}

	wx::String emitCall(Call* c) {
		// 1. Builtin print(...)
		if (c->callee != nullptr && c->callee->kind == NodeKind::ID &&
			static_cast<ID*>(c->callee.ptr())->symbol == "print") {
			if (c->args.count() == 1) {
				return wx::String("Nr_print(") + emitExpr(c->args[0]) + ")";
			}
			return "Nr_print(Nr_String_const(\"\", 0ULL))";
		}
		// 2. base(...) constructor call in subclass create
		if (c->callee != nullptr && c->callee->kind == NodeKind::ID &&
			static_cast<ID*>(c->callee.ptr())->symbol == "base" && curClass != nullptr) {
			wx::String baseM = classTable.has(curOwnerMangled) ? classTable[curOwnerMangled].baseMangledName : "";
			if (!baseM.isEmpty()) {
				wx::String res = wx::String("Nrc") + innerDeclName(baseM) + "((" + baseM + "*)Nr_self";
				res.append(emitCallArgsList(c->args, true));
				res.append(")");
				return res;
			}
		}
		// 3. C.addressOf(x)
		if (c->callee != nullptr && c->callee->kind == NodeKind::MemberAccess) {
			auto* ma = static_cast<MemberAccess*>(c->callee.ptr());
			if (ma->target != nullptr && ma->target->kind == NodeKind::ID &&
				static_cast<ID*>(ma->target.ptr())->symbol == "C" && ma->member == "addressOf" && c->args.count() == 1) {
				return wx::String("(&(") + emitExpr(c->args[0]) + "))";
			}
		}

		// 4. Generic / Class / Struct constructors (`Box<Int>(...)`, `WeakRef<B>(...)`, `Error(...)`, `Person(...)`, `__Closure_0(...)`, `A.Person(...)`)
		wx::Ref<Node> baseCallee = c->callee;
		wx::List<wx::Ref<Type>> gArgs;
		if (baseCallee != nullptr && baseCallee->kind == NodeKind::GenericArgs) {
			auto* ga = static_cast<GenericArgs*>(baseCallee.ptr());
			baseCallee = ga->target;
			for (int i = 0; i < ga->args.count(); i++) {
				gArgs.append(ga->args[i]->type);
			}
		}
		if (baseCallee != nullptr && baseCallee->kind == NodeKind::ID) {
			wx::String const& sym = static_cast<ID*>(baseCallee.ptr())->symbol;
			if (sym == "Error") {
				return wx::String("Nrn_Error(") + emitCallArgsList(c->args, false) + ")";
			}
			if (sym == "WeakRef") {
				if (c->args.isEmpty()) return "((Nr_WeakRef){NULL})";
				return wx::String("Nr_weak_create((void*)(") + emitExpr(c->args[0]) + "))";
			}
			if ((sym == "Array" && gArgs.count() == 1) || (sym == "HashTable" && gArgs.count() == 2)) {
				wx::String instM = mangleDeclType({}, sym, gArgs);
				return wx::String("((") + instM + "){ .heap = NULL })";
			}
			wx::String candM = mangleDeclType({}, sym, gArgs);
			wx::String resolvedClassM = candM;
			if (!classTable.has(resolvedClassM) && !curModulePath.isEmpty()) {
				wx::String modM = mangleDeclType(curModulePath, sym, gArgs);
				if (classTable.has(modM)) resolvedClassM = modM;
			}
			if (!classTable.has(resolvedClassM)) {
				wx::Ref<Type> hintT = (baseCallee->type != nullptr && baseCallee->type->kind != TypeKind::Unknown && baseCallee->type->kind != TypeKind::Closure)
					? baseCallee->type : ((!gArgs.isEmpty() && c->callee->type != nullptr && c->callee->type->kind != TypeKind::Closure) ? c->callee->type : nullptr);
				if (hintT != nullptr) {
					wx::String typeM = resolveClassMangledFromType(hintT, curModulePath);
					if (classTable.has(typeM)) resolvedClassM = typeM;
				}
			}
			if (classTable.has(resolvedClassM)) {
				CreateDecl* cd = createDeclMap.has(resolvedClassM) ? createDeclMap[resolvedClassM] : nullptr;
				wx::String res = wx::String("Nrn") + innerDeclName(resolvedClassM) + "(" + emitCallArgsList(c->args, false, cd ? &cd->params : nullptr) + ")";
				if (c->type != nullptr && c->type->kind == TypeKind::Closure) {
					return wx::String("((") + cType(c->type) + ")" + res + ")";
				}
				return res;
			}

			wx::String resolvedStructM = candM;
			if (!structTable.has(resolvedStructM) && !curModulePath.isEmpty()) {
				wx::String modM = mangleDeclType(curModulePath, sym, gArgs);
				if (structTable.has(modM)) resolvedStructM = modM;
			}
			if (!structTable.has(resolvedStructM)) {
				wx::Ref<Type> hintT = (baseCallee->type != nullptr && baseCallee->type->kind != TypeKind::Unknown && baseCallee->type->kind != TypeKind::Closure)
					? baseCallee->type : ((!gArgs.isEmpty() && c->callee->type != nullptr && c->callee->type->kind != TypeKind::Closure) ? c->callee->type : nullptr);
				if (hintT != nullptr) {
					wx::String typeM = resolveStructMangledFromType(hintT, curModulePath);
					if (structTable.has(typeM)) resolvedStructM = typeM;
				}
			}
			if (structTable.has(resolvedStructM)) {
				if (foreignTypeSyms.has(resolvedStructM)) {
					if (c->args.isEmpty()) return wx::String("((") + resolvedStructM + "){0})";
					wx::String fArgs;
					for (int i = 0; i < c->args.count(); i++) {
						if (i > 0) fArgs.append(", ");
						fArgs.append(emitArgForC(c->args[i], true));
					}
					return wx::String("((") + resolvedStructM + "){ " + fArgs + " })";
				}
				CreateDecl* cd = createDeclMap.has(resolvedStructM) ? createDeclMap[resolvedStructM] : nullptr;
				return wx::String("Nrc") + innerDeclName(resolvedStructM) + "(" + emitCallArgsList(c->args, false, cd ? &cd->params : nullptr) + ")";
			}
			// Generic top-level function call (`instanceOf<Int, Float>(1, 2)`)
			if (!gArgs.isEmpty()) {
				wx::String fnM = mangleDeclType({}, sym, gArgs);
				if (!topLevelFuncNames.has(fnM) && !curModulePath.isEmpty()) {
					fnM = mangleDeclType(curModulePath, sym, gArgs);
				}
				FuncDecl* fd = funcDeclMap.has(fnM) ? funcDeclMap[fnM] : nullptr;
				return fnM + "(" + emitCallArgsList(c->args, false, fd ? &fd->params : nullptr) + ")";
			}
			// Regular top-level or foreign function call
			wx::String fnM = foreignSyms.has(sym) ? sym : mangleSymbol({}, sym);
			if (!foreignSyms.has(sym) && !topLevelFuncNames.has(fnM) && !curModulePath.isEmpty()) {
				wx::String modFnM = mangleSymbol(curModulePath, sym);
				if (topLevelFuncNames.has(modFnM)) fnM = modFnM;
			}
			FuncDecl* fd = (!foreignSyms.has(sym) && funcDeclMap.has(fnM)) ? funcDeclMap[fnM] : nullptr;
			wx::String argsStr;
			int totalArgs = (fd != nullptr && fd->params.count() > c->args.count()) ? fd->params.count() : c->args.count();
			for (int i = 0; i < totalArgs; i++) {
				if (i > 0) argsStr.append(", ");
				wx::Ref<Node> argNode = (i < c->args.count()) ? c->args[i] : fd->params[i].defaultValue;
				wx::String argStr = emitArgForC(argNode, foreignSyms.has(sym));
				if (fd != nullptr && i < fd->params.count() && fd->params[i].typeLiteral != nullptr) {
					argStr = wrapAssignValue(fd->params[i].typeLiteral->type, argNode, argStr);
				}
				argsStr.append(argStr);
			}
			return fnM + "(" + argsStr + ")";
		}

		// 5. MemberAccess calls: module.func(), closure.call(), String/Array/HashTable methods, Class/Struct methods
		if (baseCallee != nullptr && baseCallee->kind == NodeKind::MemberAccess) {
			auto* ma = static_cast<MemberAccess*>(baseCallee.ptr());
			wx::List<wx::String> modChain;
			if (tryExtractModuleChain(ma->target, modChain)) {
				if (modChain.count() == 1 && modChain[0] == "OS") {
					usedOSModule = true;
					ensureArrayType("NrA6String", new UnitType("String"));
					ensureArrayType("NrA4Byte", new UnitType("Byte"));
				}
				wx::String fnM = mangleDeclType(modChain, ma->member, gArgs);
				if (classTable.has(fnM)) {
					CreateDecl* cd = createDeclMap.has(fnM) ? createDeclMap[fnM] : nullptr;
					return wx::String("Nrn") + innerDeclName(fnM) + "(" + emitCallArgsList(c->args, false, cd ? &cd->params : nullptr) + ")";
				}
				if (structTable.has(fnM)) {
					CreateDecl* cd = createDeclMap.has(fnM) ? createDeclMap[fnM] : nullptr;
					return wx::String("Nrc") + innerDeclName(fnM) + "(" + emitCallArgsList(c->args, false, cd ? &cd->params : nullptr) + ")";
				}
				FuncDecl* fd = funcDeclMap.has(fnM) ? funcDeclMap[fnM] : nullptr;
				return fnM + "(" + emitCallArgsList(c->args, false, fd ? &fd->params : nullptr) + ")";
			}

			wx::Ref<Type> tt = ma->target ? ma->target->type : nullptr;
			// Closure dispatch: `closure.call(...)`
			if (tt != nullptr && tt->kind == TypeKind::Closure && ma->member == "call") {
				wx::String sigM = cType(tt); // guarantees closure struct emitted
				(void)sigM;
				wx::String recv = emitExpr(ma->target);
				wx::String tmp = nextTmp();
				// Note: evaluate recv once if needed: we can emit `((NrK...*)recv)->_call(recv, ...)`
				// Better: use helper inline or evaluate if simple ID
				if (ma->target->kind == NodeKind::ID) {
					return recv + "->_call((void*)" + recv + emitCallArgsList(c->args, true) + ")";
				}
				// Use tiny static helper or direct expression if safe? For arbitrary expr, emit helper!
				auto* ct = static_cast<ClosureType*>(tt.ptr());
				wx::String hName = wx::String("Nr_clcall_") + nextTmp();
				wx::String sig = cType(ct->returnType) + " " + hName + "(" + cType(tt) + " _cl";
				for (int i = 0; i < ct->params.count(); i++) {
					sig.append(", ");
					sig.append(cDeclVar(ct->params[i], wx::String("a") + wx::int64ToString(i)));
				}
				sig.append(")");
				extraProtos.append("static ");
				extraProtos.append(sig);
				extraProtos.append(";\n");
				extraHelpers.append("static ");
				extraHelpers.append(sig);
				extraHelpers.append(" {\n    ");
				if (!(ct->returnType && ct->returnType->kind == TypeKind::Unit && static_cast<UnitType*>(ct->returnType.ptr())->symbol == "Void")) {
					extraHelpers.append("return ");
				}
				extraHelpers.append("_cl->_call((void*)_cl");
				for (int i = 0; i < ct->params.count(); i++) {
					extraHelpers.append(", a");
					extraHelpers.append(wx::int64ToString(i));
				}
				extraHelpers.append(");\n}\n\n");
				return hName + "(" + recv + emitCallArgsList(c->args, true) + ")";
			}

			// String methods
			if (isStringType(tt)) {
				if (ma->member == "append" && c->args.count() == 1) {
					if (isSubscriptBasedLValue(ma->target)) {
						return wx::String("Nr_String_append(&(") + emitMutLValueExpr(ma->target) + "), " + emitExpr(c->args[0]) + ")";
					}
					if (isAddressableLValue(ma->target)) {
						return wx::String("Nr_String_append(&(") + emitExpr(ma->target) + "), " + emitExpr(c->args[0]) + ")";
					}
					wx::String hName = wx::String("Nr_strapp_") + nextTmp();
					extraProtos.append("static void "); extraProtos.append(hName); extraProtos.append("(Nr_String s, Nr_String other);\n");
					extraHelpers.append("static void "); extraHelpers.append(hName); extraHelpers.append("(Nr_String s, Nr_String other) { Nr_String_append(&s, other); Nr_String_release(s); }\n\n");
					return hName + "(" + emitExpr(ma->target) + ", " + emitExpr(c->args[0]) + ")";
				}
				if (ma->member == "appendByte" && c->args.count() == 1) {
					if (isSubscriptBasedLValue(ma->target)) {
						return wx::String("Nr_String_append_byte(&(") + emitMutLValueExpr(ma->target) + "), " + emitExpr(c->args[0]) + ")";
					}
					if (isAddressableLValue(ma->target)) {
						return wx::String("Nr_String_append_byte(&(") + emitExpr(ma->target) + "), " + emitExpr(c->args[0]) + ")";
					}
					wx::String hName = wx::String("Nr_strappb_") + nextTmp();
					extraProtos.append("static void "); extraProtos.append(hName); extraProtos.append("(Nr_String s, Nr_Byte b);\n");
					extraHelpers.append("static void "); extraHelpers.append(hName); extraHelpers.append("(Nr_String s, Nr_Byte b) { Nr_String_append_byte(&s, b); Nr_String_release(s); }\n\n");
					return hName + "(" + emitExpr(ma->target) + ", " + emitExpr(c->args[0]) + ")";
				}
				if (ma->member == "slice" && c->args.count() == 2) {
					return wx::String("Nr_String_slice(") + emitExpr(ma->target) + ", " + emitExpr(c->args[0]) + ", " + emitExpr(c->args[1]) + ")";
				}
				if (ma->member == "startsWith" && c->args.count() == 1) {
					return wx::String("Nr_String_startsWith(") + emitExpr(ma->target) + ", " + emitExpr(c->args[0]) + ")";
				}
				if (ma->member == "endsWith" && c->args.count() == 1) {
					return wx::String("Nr_String_endsWith(") + emitExpr(ma->target) + ", " + emitExpr(c->args[0]) + ")";
				}
				if (ma->member == "compare" && c->args.count() == 1) {
					return wx::String("Nr_String_compare(") + emitExpr(ma->target) + ", " + emitExpr(c->args[0]) + ")";
				}
			}

			// Array methods (specialized generic)
			wx::Ref<Type> elT;
			if (isArrayType(tt, &elT)) {
				wx::String arrM = cType(tt);
				auto emitMutTargetHelper = [&](wx::String const& fnSuffix, wx::String const& extraParamsDecl, wx::String const& extraArgsPass, wx::String const& callArgs) -> wx::String {
					if (isSubscriptBasedLValue(ma->target)) {
						return arrM + fnSuffix + "(&(" + emitMutLValueExpr(ma->target) + "), " + callArgs + ")";
					}
					if (isAddressableLValue(ma->target)) {
						return arrM + fnSuffix + "(&(" + emitExpr(ma->target) + "), " + callArgs + ")";
					}
					wx::String hName = wx::String("Nr_arr") + nextTmp();
					wx::String sig = wx::String("static void ") + hName + "(" + arrM + " a" + extraParamsDecl + ")";
					extraProtos.append(sig + ";\n");
					extraHelpers.append(sig + " { " + arrM + fnSuffix + "(&a, " + extraArgsPass + "); ");
					wx::String rel = emitReleaseStmt(tt, "a");
					if (!rel.isEmpty()) extraHelpers.append(rel);
					extraHelpers.append(" }\n\n");
					return hName + "(" + emitExpr(ma->target) + ", " + callArgs + ")";
				};
				if (ma->member == "append" && c->args.count() == 1) {
					wx::String valExpr = wrapAssignValue(elT, c->args[0], emitExpr(c->args[0]));
					return emitMutTargetHelper("_append", wx::String(", ") + cDeclVar(elT, "v"), "v", valExpr);
				}
				if (ma->member == "insert" && c->args.count() == 2) {
					wx::String valExpr = wrapAssignValue(elT, c->args[1], emitExpr(c->args[1]));
					return emitMutTargetHelper("_insert", wx::String(", Nr_Int idx, ") + cDeclVar(elT, "v"), "idx, v", emitExpr(c->args[0]) + ", " + valExpr);
				}
				if (ma->member == "remove" && c->args.count() == 1) {
					return emitMutTargetHelper("_remove", ", Nr_Int idx", "idx", emitExpr(c->args[0]));
				}
				if (ma->member == "slice" && c->args.count() == 2) {
					return arrM + "_slice(" + emitExpr(ma->target) + ", " + emitExpr(c->args[0]) + ", " + emitExpr(c->args[1]) + ")";
				}
			}

			// HashTable methods (specialized generic)
			wx::Ref<Type> keyT;
			if (isHashTableType(tt, &keyT)) {
				wx::String htM = cType(tt);
				if (ma->member == "has" && c->args.count() == 1) {
					return htM + "_has(" + emitExpr(ma->target) + ", " + wrapAssignValue(keyT, c->args[0], emitExpr(c->args[0])) + ")";
				}
				if (ma->member == "keys" && c->args.isEmpty()) {
					return htM + "_keys(" + emitExpr(ma->target) + ")";
				}
				if (ma->member == "remove" && c->args.count() == 1) {
					wx::String kExpr = wrapAssignValue(keyT, c->args[0], emitExpr(c->args[0]));
					if (isSubscriptBasedLValue(ma->target)) {
						return htM + "_remove(&(" + emitMutLValueExpr(ma->target) + "), " + kExpr + ")";
					}
					if (isAddressableLValue(ma->target)) {
						return htM + "_remove(&(" + emitExpr(ma->target) + "), " + kExpr + ")";
					}
					wx::String hName = wx::String("Nr_htrem_") + nextTmp();
					extraProtos.append("static void "); extraProtos.append(hName); extraProtos.append("("); extraProtos.append(htM); extraProtos.append(" h, "); extraProtos.append(cDeclVar(keyT, "k")); extraProtos.append(");\n");
					extraHelpers.append("static void "); extraHelpers.append(hName); extraHelpers.append("("); extraHelpers.append(htM); extraHelpers.append(" h, "); extraHelpers.append(cDeclVar(keyT, "k")); extraHelpers.append(") { ");
					extraHelpers.append(htM); extraHelpers.append("_remove(&h, k); ");
					wx::String rel = emitReleaseStmt(tt, "h");
					if (!rel.isEmpty()) extraHelpers.append(rel);
					extraHelpers.append(" }\n\n");
					return hName + "(" + emitExpr(ma->target) + ", " + kExpr + ")";
				}
			}

			// Class / Struct method call
			wx::String ownerM = resolveOwnerMangled(tt);
			if (classTable.has(ownerM)) {
				// Check if method is open/override (virtual dispatch)
				if (gArgs.isEmpty() && classNeedsVTable(ownerM) && isMethodVirtual(ownerM, ma->member)) {
					wx::String root = findRootBaseClass(ownerM);
					wx::String defM = findMethodOwnerInChain(ownerM, ma->member);
					if (defM.isEmpty()) defM = ownerM;
					wx::String defFn = wx::String("Nrm") + innerDeclName(defM) + "_" + ma->member;
					FuncDecl* fd = funcDeclMap.has(defFn) ? funcDeclMap[defFn] : nullptr;
					wx::String recv = emitExpr(ma->target);
					return wx::String("((const Nr_vt_") + root + "*)(((" + root + "*)" + recv + ")->_vtable))->" +
						ma->member + "((void*)" + recv + emitCallArgsList(c->args, true, fd ? &fd->params : nullptr) + ")";
				}
				// Find which class in inheritance chain defines this method
				wx::String defM = findMethodOwnerInChain(ownerM, ma->member);
				if (defM.isEmpty()) defM = ownerM;
				wx::String fnName = wx::String("Nrm") + innerDeclName(defM) + "_" + ma->member;
				if (!gArgs.isEmpty()) {
					fnName.append("Q");
					fnName.append(wx::int64ToString(gArgs.count()));
					fnName.append("x");
					for (int a = 0; a < gArgs.count(); a++) {
						fnName.append(encodeTypeInner(gArgs[a]));
					}
				}
				FuncDecl* fd = funcDeclMap.has(fnName) ? funcDeclMap[fnName] : nullptr;
				return fnName + "((" + defM + "*)" + emitExpr(ma->target) + emitCallArgsList(c->args, true, fd ? &fd->params : nullptr) + ")";
			}
			if (structTable.has(ownerM)) {
				wx::String fnName = wx::String("Nrm") + innerDeclName(ownerM) + "_" + ma->member;
				if (!gArgs.isEmpty()) {
					fnName.append("Q");
					fnName.append(wx::int64ToString(gArgs.count()));
					fnName.append("x");
					for (int a = 0; a < gArgs.count(); a++) {
						fnName.append(encodeTypeInner(gArgs[a]));
					}
				}
				bool targetIsSelfPtr = (curStruct != nullptr && ma->target->kind == NodeKind::ID &&
					static_cast<ID*>(ma->target.ptr())->symbol == "self");
				FuncDecl* fd = funcDeclMap.has(fnName) ? funcDeclMap[fnName] : nullptr;
				if (targetIsSelfPtr) {
					return fnName + "(" + emitExpr(ma->target) + emitCallArgsList(c->args, true, fd ? &fd->params : nullptr) + ")";
				}
				if (isSubscriptBasedLValue(ma->target)) {
					return fnName + "(&(" + emitMutLValueExpr(ma->target) + ")" + emitCallArgsList(c->args, true, fd ? &fd->params : nullptr) + ")";
				}
				if (isAddressableLValue(ma->target)) {
					return fnName + "(&(" + emitExpr(ma->target) + ")" + emitCallArgsList(c->args, true, fd ? &fd->params : nullptr) + ")";
				}
				wx::String recv = emitExpr(ma->target);
				// Non-lvalue struct temporary: emit helper wrapper
				wx::String hName = wx::String("Nr_stcall_") + nextTmp();
				wx::String sig = cType(c->type) + " " + hName + "(" + ownerM + " _s";
				for (int i = 0; i < c->args.count(); i++) {
					sig.append(", ");
					sig.append(cDeclVar(c->args[i]->type, wx::String("a") + wx::int64ToString(i)));
				}
				sig.append(")");
				extraProtos.append("static ");
				extraProtos.append(sig);
				extraProtos.append(";\n");
				extraHelpers.append("static ");
				extraHelpers.append(sig);
				extraHelpers.append(" {\n    ");
				if (!(c->type && c->type->kind == TypeKind::Unit && static_cast<UnitType*>(c->type.ptr())->symbol == "Void")) {
					extraHelpers.append("return ");
				}
				extraHelpers.append(fnName);
				extraHelpers.append("(&_s");
				for (int i = 0; i < c->args.count(); i++) {
					extraHelpers.append(", a");
					extraHelpers.append(wx::int64ToString(i));
				}
				extraHelpers.append(");\n}\n\n");
				return hName + "(" + recv + emitCallArgsList(c->args, true) + ")";
			}
		}

		return wx::String(emitExpr(c->callee)) + "(" + emitCallArgsList(c->args, false) + ")";
	}

	wx::String emitArgForC(wx::Ref<Node> const& arg, bool isForeignCall) {
		if (isForeignCall && arg->type != nullptr) {
			if (isStringType(arg->type)) {
				wx::String s = emitExpr(arg);
				return wx::String("Nr_String_cstr(") + s + ", (char[16]){0})";
			}
			if (arg->type->kind == TypeKind::Closure && arg->kind == NodeKind::Call) {
				auto* ac = static_cast<Call*>(arg.ptr());
				if (ac->callee != nullptr && ac->callee->kind == NodeKind::ID) {
					wx::String const& cname = static_cast<ID*>(ac->callee.ptr())->symbol;
					wx::String cm = mangleSymbol({}, cname);
					if (classTable.has(cm)) {
						return wx::String("Nr_cfn_") + cm;
					}
				}
			}
		}
		return emitExpr(arg);
	}

	bool isMethodVirtual(wx::String const& mName, wx::String const& method) const {
		wx::String cur = mName;
		int guard = 0;
		while (!cur.isEmpty() && guard++ < 64) {
			TypeRegistryEntry const* e = classTable.getOrNull(cur);
			if (e == nullptr) break;
			auto* cl = static_cast<ClassDecl*>(e->decl);
			for (int i = 0; i < cl->members.count(); i++) {
				if (cl->members[i] != nullptr && cl->members[i]->kind == NodeKind::FuncDecl) {
					auto* fn = static_cast<FuncDecl*>(cl->members[i].ptr());
					if (fn->name == method && (fn->isOpen || fn->isOverride)) return true;
				}
			}
			cur = e->baseMangledName;
		}
		return false;
	}

	wx::String findMethodOwnerInChain(wx::String const& mName, wx::String const& method) const {
		wx::String cur = mName;
		int guard = 0;
		while (!cur.isEmpty() && guard++ < 64) {
			TypeRegistryEntry const* e = classTable.getOrNull(cur);
			if (e == nullptr) break;
			auto* cl = static_cast<ClassDecl*>(e->decl);
			for (int i = 0; i < cl->members.count(); i++) {
				if (cl->members[i] != nullptr && cl->members[i]->kind == NodeKind::FuncDecl) {
					if (static_cast<FuncDecl*>(cl->members[i].ptr())->name == method) return cur;
				}
			}
			cur = e->baseMangledName;
		}
		return "";
	}

	wx::String generate() {
		discoverAll();
		wx::String preamble;
		emitPreamble(preamble);
		emitEnums();
		emitAllDeclsAndFuncs();
		emitAllTypeDefs();
		emitSpecializedTypesAndHelpers();

		wx::String full;
		full.append("// Generated by Nira C Code Generator\n");
		full.append(preamble);
		full.append(outTypes);
		full.append(typeProtos);
		full.append(outDecls);
		full.append(extraProtos);
		full.append("\n");
		full.append(outGlobals);
		full.append("\n");
		full.append(typeHelpers);
		full.append(extraHelpers);
		full.append(outFuncs);
		full.append("int main(int argc, char** argv) {\n    Nr_cli_argc = argc; Nr_cli_argv = argv;\n");
		full.append(outMain);
		full.append("    return 0;\n}\n");
		return full;
	}
};

} // namespace

wx::String generateCCode(
	wx::List<ModuleSourceInput> const& files,
	wx::List<ModuleSourceInput> const& importedFiles
) {
	CGen gen;
	for (int i = 0; i < importedFiles.count(); i++) {
		gen.allSources.append(importedFiles[i]);
	}
	for (int i = 0; i < files.count(); i++) {
		gen.allSources.append(files[i]);
	}
	return gen.generate();
}

wx::String generateCCode(
	wx::Ref<Node> const& root,
	wx::List<ModuleSourceInput> const& importedFiles
) {
	wx::List<ModuleSourceInput> files;
	files.append(ModuleSourceInput{"", root, {}});
	return generateCCode(files, importedFiles);
}
