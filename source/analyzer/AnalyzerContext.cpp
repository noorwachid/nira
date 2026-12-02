#include "analyzer/AnalyzerContext.hpp"
#include "parser/TypeWriter.hpp"

AnalyzerContext::AnalyzerContext() {
	builtinScope = new Scope(ScopeKind::Global, nullptr);
	foreignScope = new Scope(ScopeKind::Foreign, builtinScope.ptr());
	rootScope = new Scope(ScopeKind::Global, foreignScope.ptr());
	typeUnknown = new Type(TypeKind::Unknown);
	typeVoid = new UnitType("Void");
	typeNull = new UnitType("Null");
	typeBool = new UnitType("Bool");
	typeByte = new UnitType("Byte");
	typeInt = new UnitType("Int");
	typeFloat = new UnitType("Float");
	typeString = new UnitType("String");
	typeError = new UnitType("Error");
	initBuiltins();
}

void AnalyzerContext::error(Range range, wx::String const& message) {
	errors.append(SemanticError{range, message, currentFilePath});
}

void AnalyzerContext::initBuiltins() {
	Range builtinRange{{0, 0}, {0, 0}};

	auto addBuiltinType = [&](char const* name, wx::Ref<Type> const& t) -> wx::Ref<SymbolInfo> {
		wx::Ref<SymbolInfo> sym = new SymbolInfo(name, SymbolKind::BuiltinType, builtinRange);
		sym->type = t;
		sym->memberScope = new Scope(ScopeKind::TypeBody, builtinScope.ptr());
		builtinScope->define(sym);
		globalTypes.set(name, sym);
		return sym;
	};

	auto addTypeField = [&](wx::Ref<SymbolInfo> const& owner, char const* fieldName, wx::Ref<Type> const& fieldType) {
		wx::Ref<SymbolInfo> f = new SymbolInfo(fieldName, SymbolKind::Property, builtinRange);
		f->type = fieldType;
		f->ownerTypeName = owner->name;
		owner->memberScope->define(f);
	};

	auto addTypeMethod = [&](wx::Ref<SymbolInfo> const& owner, char const* methodName, wx::List<wx::Ref<Type>> const& params, wx::Ref<Type> const& retType) {
		wx::Ref<SymbolInfo> m = new SymbolInfo(methodName, SymbolKind::Func, builtinRange);
		m->type = new ClosureType(params, retType);
		m->ownerTypeName = owner->name;
		owner->memberScope->define(m);
	};

	// Scalar types
	addBuiltinType("Void", typeVoid);
	addBuiltinType("Null", typeNull);
	addBuiltinType("Bool", typeBool);
	addBuiltinType("Byte", typeByte);

	wx::Ref<SymbolInfo> intSym = addBuiltinType("Int", typeInt);
	addTypeField(intSym, "minValue", typeInt);
	addTypeField(intSym, "maxValue", typeInt);

	// Additional integer/float scalar aliases
	char const* extraIntTypes[] = {"Int8", "Int16", "Int32", "Int64", "UInt8", "UInt16", "UInt32", "UInt64"};
	for (int i = 0; i < 8; i++) {
		addBuiltinType(extraIntTypes[i], new UnitType(extraIntTypes[i]));
	}

	wx::Ref<SymbolInfo> floatSym = addBuiltinType("Float", typeFloat);
	addTypeField(floatSym, "infinity", typeFloat);
	addTypeField(floatSym, "nan", typeFloat);
	addTypeField(floatSym, "epsilon", typeFloat);
	addTypeField(floatSym, "minValue", typeFloat);
	addTypeField(floatSym, "maxValue", typeFloat);
	addTypeField(floatSym, "minSafeIntValue", typeFloat);
	addTypeField(floatSym, "maxSafeIntValue", typeFloat);
	addBuiltinType("Float32", new UnitType("Float32"));
	addBuiltinType("Float64", new UnitType("Float64"));

	// String type
	wx::Ref<SymbolInfo> strSym = addBuiltinType("String", typeString);
	addTypeField(strSym, "count", typeInt);
	addTypeMethod(strSym, "append", {typeString}, typeVoid);
	addTypeMethod(strSym, "appendByte", {typeByte}, typeVoid);
	addTypeMethod(strSym, "slice", {typeInt, typeInt}, typeString);
	addTypeMethod(strSym, "startsWith", {typeString}, typeBool);
	addTypeMethod(strSym, "endsWith", {typeString}, typeBool);
	addTypeMethod(strSym, "compare", {typeString}, typeInt);

	// Error class
	wx::Ref<SymbolInfo> errSym = addBuiltinType("Error", typeError);
	errSym->kind = SymbolKind::Class;
	errSym->isOpen = true;
	addTypeField(errSym, "message", typeString);

	// Box<T> builtin generic class: converts value type into reference type with mutable `value`
	{
		wx::Ref<Type> tParamType = new UnitType("T");
		wx::Ref<TypeLiteral> tLit = new TypeLiteral(builtinRange, tParamType);
		wx::Ref<Node> valueDecl = new Decl(builtinRange, "value", tLit, nullptr);
		wx::Ref<Node> assignSelf = new Assign(
			builtinRange,
			new MemberAccess(builtinRange, new ID(builtinRange, "self"), "value"),
			new ID(builtinRange, "value")
		);
		wx::List<FuncParam> ctorParams;
		ctorParams.append(FuncParam{builtinRange, "value", tLit, nullptr});
		wx::List<wx::Ref<Node>> ctorBody;
		ctorBody.append(assignSelf);
		wx::Ref<Node> createDecl = new CreateDecl(builtinRange, ctorParams, false, new Block(builtinRange, ctorBody));

		wx::List<wx::String> boxParams;
		boxParams.append("T");
		wx::List<wx::Ref<Node>> boxMembers;
		boxMembers.append(valueDecl);
		boxMembers.append(createDecl);
		wx::Ref<Node> boxClass = new ClassDecl(builtinRange, "Box", boxParams, false, nullptr, boxMembers);

		wx::Ref<SymbolInfo> boxSym = new SymbolInfo("Box", SymbolKind::Class, builtinRange);
		boxSym->type = new UnitType("Box");
		boxSym->declNode = boxClass;
		boxSym->declScope = builtinScope.ptr();
		boxSym->memberScope = new Scope(ScopeKind::TypeBody, builtinScope.ptr());
		boxSym->memberScope->ownerType = boxSym;
		addTypeField(boxSym, "value", tParamType);
		builtinScope->define(boxSym);
		globalTypes.set("Box", boxSym);
	}

	// WeakRef<T> builtin generic struct: converts strong reference into weak reference
	{
		wx::Ref<Type> tParamType = new UnitType("T");
		wx::Ref<Type> optTType = new OptionalType(tParamType);
		wx::Ref<TypeLiteral> optTLit = new TypeLiteral(builtinRange, optTType);

		wx::List<wx::Ref<Node>> getterStmts;
		getterStmts.append(new Return(builtinRange, new NullLiteral(builtinRange)));
		wx::Ref<Node> valueProp = new PropertyDecl(
			builtinRange,
			"value",
			optTLit,
			true,
			false,
			new Block(builtinRange, getterStmts),
			false,
			false,
			nullptr
		);

		wx::List<FuncParam> ctorParams;
		ctorParams.append(FuncParam{builtinRange, "target", optTLit, new NullLiteral(builtinRange)});
		wx::List<wx::Ref<Node>> ctorBody;
		wx::Ref<Node> createDecl = new CreateDecl(builtinRange, ctorParams, false, new Block(builtinRange, ctorBody));

		wx::List<wx::String> weakParams;
		weakParams.append("T");
		wx::List<wx::Ref<Node>> weakMembers;
		weakMembers.append(valueProp);
		weakMembers.append(createDecl);
		wx::Ref<Node> weakStruct = new StructDecl(builtinRange, "WeakRef", weakParams, weakMembers);

		wx::Ref<SymbolInfo> weakSym = new SymbolInfo("WeakRef", SymbolKind::Struct, builtinRange);
		weakSym->type = new UnitType("WeakRef");
		weakSym->declNode = weakStruct;
		weakSym->declScope = builtinScope.ptr();
		weakSym->memberScope = new Scope(ScopeKind::TypeBody, builtinScope.ptr());
		weakSym->memberScope->ownerType = weakSym;
		addTypeField(weakSym, "value", optTType);
		builtinScope->define(weakSym);
		globalTypes.set("WeakRef", weakSym);
	}

	// Array<T> builtin generic struct: CoW dynamic array value type
	{
		wx::Ref<Type> tParamType = new UnitType("T");
		wx::Ref<TypeLiteral> tLit = new TypeLiteral(builtinRange, tParamType);
		wx::Ref<TypeLiteral> intLit = new TypeLiteral(builtinRange, typeInt);
		wx::Ref<TypeLiteral> boolLit = new TypeLiteral(builtinRange, typeBool);
		wx::Ref<TypeLiteral> voidLit = new TypeLiteral(builtinRange, typeVoid);
		wx::Ref<Type> selfArrType = new GenericType(new UnitType("Array"), {tParamType});
		wx::Ref<TypeLiteral> selfArrLit = new TypeLiteral(builtinRange, selfArrType);

		auto makeProp = [&](char const* name, wx::Ref<TypeLiteral> const& propTypeLit) -> wx::Ref<Node> {
			return new PropertyDecl(builtinRange, name, propTypeLit, true, false, new Block(builtinRange, {}), false, false, nullptr);
		};
		auto makeMethod = [&](char const* name, wx::List<FuncParam> const& params, wx::Ref<TypeLiteral> const& retLit) -> wx::Ref<Node> {
			return new FuncDecl(builtinRange, name, {}, params, retLit, false, false, false, new Block(builtinRange, {}));
		};

		wx::List<wx::String> arrParams;
		arrParams.append("T");
		wx::List<wx::Ref<Node>> arrMembers;
		arrMembers.append(makeProp("count", intLit));
		arrMembers.append(makeProp("first", tLit));
		arrMembers.append(makeProp("last", tLit));
		arrMembers.append(makeMethod("append", {FuncParam{builtinRange, "item", tLit, nullptr}}, voidLit));
		arrMembers.append(makeMethod("insert", {FuncParam{builtinRange, "index", intLit, nullptr}, FuncParam{builtinRange, "item", tLit, nullptr}}, voidLit));
		arrMembers.append(makeMethod("remove", {FuncParam{builtinRange, "index", intLit, nullptr}}, voidLit));
		arrMembers.append(makeMethod("slice", {FuncParam{builtinRange, "start", intLit, nullptr}, FuncParam{builtinRange, "end", intLit, nullptr}}, selfArrLit));
		arrMembers.append(new CreateDecl(builtinRange, {}, false, new Block(builtinRange, {})));
		wx::Ref<Node> arrStruct = new StructDecl(builtinRange, "Array", arrParams, arrMembers);

		wx::Ref<SymbolInfo> arrSym = new SymbolInfo("Array", SymbolKind::Struct, builtinRange);
		arrSym->type = new UnitType("Array");
		arrSym->declNode = arrStruct;
		arrSym->declScope = builtinScope.ptr();
		arrSym->memberScope = new Scope(ScopeKind::TypeBody, builtinScope.ptr());
		arrSym->memberScope->ownerType = arrSym;
		addTypeField(arrSym, "count", typeInt);
		addTypeField(arrSym, "first", tParamType);
		addTypeField(arrSym, "last", tParamType);
		auto addArrMethodSym = [&](wx::Ref<Node> const& fnNode, wx::List<wx::Ref<Type>> const& ps, wx::Ref<Type> const& retT) {
			auto* fn = static_cast<FuncDecl*>(fnNode.ptr());
			wx::Ref<SymbolInfo> m = new SymbolInfo(fn->name, SymbolKind::Func, builtinRange);
			m->type = new ClosureType(ps, retT);
			m->declNode = fnNode;
			m->declScope = arrSym->memberScope.ptr();
			m->ownerTypeName = arrSym->name;
			arrSym->memberScope->define(m);
		};
		addArrMethodSym(arrMembers[3], {tParamType}, typeVoid);
		addArrMethodSym(arrMembers[4], {typeInt, tParamType}, typeVoid);
		addArrMethodSym(arrMembers[5], {typeInt}, typeVoid);
		addArrMethodSym(arrMembers[6], {typeInt, typeInt}, selfArrType);
		builtinScope->define(arrSym);
		globalTypes.set("Array", arrSym);
		(void)boolLit;
	}

	// HashTable<K, V> builtin generic struct: CoW hash table value type
	{
		wx::Ref<Type> kParamType = new UnitType("K");
		wx::Ref<Type> vParamType = new UnitType("V");
		wx::Ref<TypeLiteral> kLit = new TypeLiteral(builtinRange, kParamType);
		wx::Ref<TypeLiteral> intLit = new TypeLiteral(builtinRange, typeInt);
		wx::Ref<TypeLiteral> boolLit = new TypeLiteral(builtinRange, typeBool);
		wx::Ref<TypeLiteral> voidLit = new TypeLiteral(builtinRange, typeVoid);
		wx::Ref<Type> keysArrType = new GenericType(new UnitType("Array"), {kParamType});
		wx::Ref<TypeLiteral> keysArrLit = new TypeLiteral(builtinRange, keysArrType);

		wx::List<wx::String> htParams;
		htParams.append("K");
		htParams.append("V");
		wx::List<wx::Ref<Node>> htMembers;
		htMembers.append(new PropertyDecl(builtinRange, "count", intLit, true, false, new Block(builtinRange, {}), false, false, nullptr));
		htMembers.append(new FuncDecl(builtinRange, "has", {}, {FuncParam{builtinRange, "key", kLit, nullptr}}, boolLit, false, false, false, new Block(builtinRange, {})));
		htMembers.append(new FuncDecl(builtinRange, "remove", {}, {FuncParam{builtinRange, "key", kLit, nullptr}}, voidLit, false, false, false, new Block(builtinRange, {})));
		htMembers.append(new FuncDecl(builtinRange, "keys", {}, {}, keysArrLit, false, false, false, new Block(builtinRange, {})));
		htMembers.append(new CreateDecl(builtinRange, {}, false, new Block(builtinRange, {})));
		wx::Ref<Node> htStruct = new StructDecl(builtinRange, "HashTable", htParams, htMembers);

		wx::Ref<SymbolInfo> htSym = new SymbolInfo("HashTable", SymbolKind::Struct, builtinRange);
		htSym->type = new UnitType("HashTable");
		htSym->declNode = htStruct;
		htSym->declScope = builtinScope.ptr();
		htSym->memberScope = new Scope(ScopeKind::TypeBody, builtinScope.ptr());
		htSym->memberScope->ownerType = htSym;
		addTypeField(htSym, "count", typeInt);
		auto addHtMethodSym = [&](wx::Ref<Node> const& fnNode, wx::List<wx::Ref<Type>> const& ps, wx::Ref<Type> const& retT) {
			auto* fn = static_cast<FuncDecl*>(fnNode.ptr());
			wx::Ref<SymbolInfo> m = new SymbolInfo(fn->name, SymbolKind::Func, builtinRange);
			m->type = new ClosureType(ps, retT);
			m->declNode = fnNode;
			m->declScope = htSym->memberScope.ptr();
			m->ownerTypeName = htSym->name;
			htSym->memberScope->define(m);
		};
		addHtMethodSym(htMembers[1], {kParamType}, typeBool);
		addHtMethodSym(htMembers[2], {kParamType}, typeVoid);
		addHtMethodSym(htMembers[3], {}, keysArrType);
		builtinScope->define(htSym);
		globalTypes.set("HashTable", htSym);
		(void)vParamType;
	}

	// Builtin print(...)
	wx::Ref<SymbolInfo> printSym = new SymbolInfo("print", SymbolKind::BuiltinFunc, builtinRange);
	printSym->type = new ClosureType({typeString}, typeVoid);
	builtinScope->define(printSym);

	// Builtin C module
	wx::List<wx::String> cPath;
	cPath.append("C");
	wx::Ref<Scope> cScope = getOrCreateModuleScope(cPath);

	auto addCType = [&](char const* name) -> wx::Ref<SymbolInfo> {
		wx::Ref<SymbolInfo> sym = new SymbolInfo(name, SymbolKind::BuiltinType, builtinRange);
		sym->type = new MemberType(new UnitType("C"), name);
		sym->memberScope = new Scope(ScopeKind::TypeBody, cScope.ptr());
		sym->modulePath = cPath;
		cScope->define(sym);
		return sym;
	};

	char const* cTypes[] = {
		"Bool",
		"Char", "Short", "Int", "Long", "LongLong",
		"UChar", "UShort", "UInt", "ULong", "ULongLong",
		"Float", "Double", "LongDouble",
		"AnyPointer", "String", "Size", "PointerDiff",
		"Pointer", "Array", "FuncPointer"
	};
	for (int i = 0; i < 21; i++) {
		addCType(cTypes[i]);
	}

	wx::Ref<SymbolInfo> cAddrOf = new SymbolInfo("addressOf", SymbolKind::BuiltinFunc, builtinRange);
	cAddrOf->type = new ClosureType({typeUnknown}, typeUnknown);
	cAddrOf->modulePath = cPath;
	cScope->define(cAddrOf);

	// Also register C.StandardLibrary and Nira.Packaging as known builtin modules
	wx::List<wx::String> cStdPath;
	cStdPath.append("C");
	cStdPath.append("StandardLibrary");
	getOrCreateModuleScope(cStdPath);

	wx::List<wx::String> niraPkgPath;
	niraPkgPath.append("Nira");
	niraPkgPath.append("Packaging");
	getOrCreateModuleScope(niraPkgPath);

	// Builtin OS module for self-hosting (args, file I/O, process exec, conversions)
	wx::List<wx::String> osPath;
	osPath.append("OS");
	wx::Ref<Scope> osScope = getOrCreateModuleScope(osPath);
	wx::Ref<Type> strArrType = new GenericType(new UnitType("Array"), {typeString});
	wx::Ref<Type> byteArrType = new GenericType(new UnitType("Array"), {typeByte});
	auto addOSFunc = [&](char const* name, wx::List<wx::Ref<Type>> const& params, wx::Ref<Type> const& ret) {
		wx::Ref<SymbolInfo> sym = new SymbolInfo(name, SymbolKind::BuiltinFunc, builtinRange);
		sym->type = new ClosureType(params, ret);
		sym->modulePath = osPath;
		osScope->define(sym);
	};
	addOSFunc("args", {}, strArrType);
	addOSFunc("readFile", {typeString}, byteArrType);
	addOSFunc("writeFile", {typeString, typeString}, typeBool);
	addOSFunc("isDirectory", {typeString}, typeBool);
	addOSFunc("listDir", {typeString}, strArrType);
	addOSFunc("getEnv", {typeString}, typeString);
	addOSFunc("isExecutable", {typeString}, typeBool);
	addOSFunc("compileC", {typeString, typeString, typeString, strArrType}, typeBool);
	addOSFunc("eprintln", {typeString}, typeVoid);
	addOSFunc("writeStdout", {typeString}, typeVoid);
	addOSFunc("exit", {typeInt}, typeVoid);
	addOSFunc("bytesToString", {byteArrType}, typeString);
	addOSFunc("byteToString", {typeByte}, typeString);
	addOSFunc("parseInt", {typeString}, typeInt);
	addOSFunc("parseFloat", {typeString}, typeFloat);
}

wx::String AnalyzerContext::joinModulePath(wx::List<wx::String> const& path) const {
	wx::String result;
	for (int i = 0; i < path.count(); i++) {
		if (i > 0) result.append(".");
		result.append(path[i]);
	}
	return result;
}

wx::Ref<Type> AnalyzerContext::makeModuleMemberType(wx::List<wx::String> const& modPath, wx::String const& memberName) const {
	if (modPath.isEmpty()) {
		return new UnitType(memberName);
	}
	wx::Ref<Type> base = new UnitType(modPath[0]);
	for (int i = 1; i < modPath.count(); i++) {
		base = new MemberType(base, modPath[i]);
	}
	return new MemberType(base, memberName);
}

wx::Ref<Scope> AnalyzerContext::getOrCreateModuleScope(wx::List<wx::String> const& path) {
	wx::String key = joinModulePath(path);
	wx::Ref<Scope>* existing = moduleScopes.getOrNull(key);
	if (existing != nullptr) {
		return *existing;
	}

	wx::Ref<Scope> parentScope = builtinScope;
	wx::List<wx::String> prefix;
	for (int i = 0; i < path.count(); i++) {
		prefix.append(path[i]);
		wx::String prefixKey = joinModulePath(prefix);
		wx::Ref<Scope>* modPtr = moduleScopes.getOrNull(prefixKey);
		if (modPtr == nullptr) {
			wx::Ref<Scope> newModScope = new Scope(ScopeKind::Module, builtinScope.ptr());
			moduleScopes.set(prefixKey, newModScope);

			wx::Ref<SymbolInfo> modSym = new SymbolInfo(path[i], SymbolKind::Module, Range{{0, 0}, {0, 0}});
			modSym->memberScope = newModScope;
			modSym->modulePath = prefix;
			if (i == 0) {
				if (!builtinScope->symbols.has(path[i])) {
					builtinScope->define(modSym);
				}
			} else {
				if (!parentScope->symbols.has(path[i])) {
					parentScope->define(modSym);
				}
			}
			parentScope = newModScope;
		} else {
			parentScope = *modPtr;
		}
	}
	return parentScope;
}

wx::Ref<SymbolInfo> AnalyzerContext::lookupSymbol(Scope* scope, wx::String const& name) const {
	Scope* cur = scope;
	while (cur != nullptr) {
		wx::Ref<SymbolInfo> found = cur->lookupLocal(name);
		if (found != nullptr) return found;

		// When inside a TypeBody scope, also check inherited members from base class!
		if (cur->kind == ScopeKind::TypeBody && cur->ownerType != nullptr) {
			wx::Ref<SymbolInfo> inherited = lookupMemberInType(cur->ownerType, name);
			if (inherited != nullptr) return inherited;
		}
		cur = cur->parent;
	}
	return nullptr;
}

wx::Ref<SymbolInfo> AnalyzerContext::lookupTypeSymbol(Scope* scope, wx::String const& name) const {
	wx::Ref<SymbolInfo> sym = lookupSymbol(scope, name);
	if (sym != nullptr) return sym;
	wx::Ref<SymbolInfo>* g = globalTypes.getOrNull(name);
	if (g != nullptr) return *g;
	return nullptr;
}

wx::Ref<SymbolInfo> AnalyzerContext::lookupMemberInType(wx::Ref<SymbolInfo> const& typeSym, wx::String const& memberName) const {
	wx::Ref<SymbolInfo> cur = typeSym;
	int guard = 0;
	while (cur != nullptr && guard < 64) {
		guard++;
		if (cur->memberScope != nullptr) {
			wx::Ref<SymbolInfo> direct = cur->memberScope->lookupLocal(memberName);
			if (direct != nullptr) return direct;
		}
		if (cur->declNode != nullptr && cur->declNode->kind == NodeKind::ClassDecl) {
			auto* cl = static_cast<ClassDecl*>(cur->declNode.ptr());
			if (cl->baseType != nullptr && cl->baseType->type != nullptr) {
				Scope* baseLookupScope = cur->declScope ? cur->declScope : rootScope.ptr();
				cur = resolveTypeSymbol(cl->baseType->type, baseLookupScope);
				continue;
			}
		}
		break;
	}
	return nullptr;
}

wx::Ref<Type> AnalyzerContext::substituteType(wx::Ref<Type> const& type, wx::HashTable<wx::String, wx::Ref<Type>> const& bindings) {
	if (type == nullptr || bindings.isEmpty()) return type;

	switch (type->kind) {
		case TypeKind::Unit: {
			wx::String const& sym = static_cast<UnitType*>(type.ptr())->symbol;
			wx::Ref<Type>* found = bindings.getOrNull(sym);
			if (found != nullptr && *found != nullptr) {
				return *found;
			}
			return type;
		}
		case TypeKind::Member: {
			auto* mt = static_cast<MemberType*>(type.ptr());
			return new MemberType(substituteType(mt->base, bindings), mt->member);
		}
		case TypeKind::Generic: {
			auto* gt = static_cast<GenericType*>(type.ptr());
			wx::List<wx::Ref<Type>> args;
			for (int i = 0; i < gt->args.count(); i++) {
				args.append(substituteType(gt->args[i], bindings));
			}
			return new GenericType(substituteType(gt->base, bindings), args);
		}
		case TypeKind::Optional:
			return new OptionalType(substituteType(static_cast<OptionalType*>(type.ptr())->inner, bindings));
		case TypeKind::Error: {
			auto* et = static_cast<ErrorType*>(type.ptr());
			return new ErrorType(et->inner ? substituteType(et->inner, bindings) : nullptr);
		}
		case TypeKind::Array:
			return new ArrayType(substituteType(static_cast<ArrayType*>(type.ptr())->element, bindings));
		case TypeKind::HashTable: {
			auto* ht = static_cast<HashTableType*>(type.ptr());
			return new HashTableType(substituteType(ht->key, bindings), substituteType(ht->value, bindings));
		}
		case TypeKind::Paren:
			return new ParenType(substituteType(static_cast<ParenType*>(type.ptr())->inner, bindings));
		case TypeKind::Tuple: {
			auto* tt = static_cast<TupleType*>(type.ptr());
			wx::List<TupleTypeElement> els;
			for (int i = 0; i < tt->elements.count(); i++) {
				TupleTypeElement el = tt->elements[i];
				el.type = substituteType(el.type, bindings);
				els.append(el);
			}
			return new TupleType(els);
		}
		case TypeKind::Closure: {
			auto* ct = static_cast<ClosureType*>(type.ptr());
			wx::List<wx::Ref<Type>> ps;
			for (int i = 0; i < ct->params.count(); i++) {
				ps.append(substituteType(ct->params[i], bindings));
			}
			return new ClosureType(ps, substituteType(ct->returnType, bindings));
		}
		default:
			return type;
	}
}

bool AnalyzerContext::containsGenericParam(Scope* scope, wx::Ref<Type> const& type) const {
	if (type == nullptr) return false;
	switch (type->kind) {
		case TypeKind::Unit: {
			wx::String const& sym = static_cast<UnitType*>(type.ptr())->symbol;
			Scope* lookupScope = scope ? scope : rootScope.ptr();
			wx::Ref<SymbolInfo> info = lookupSymbol(lookupScope, sym);
			if (info != nullptr && info->kind == SymbolKind::GenericParam) {
				if (info->type == nullptr || (info->type->kind == TypeKind::Unit && static_cast<UnitType*>(info->type.ptr())->symbol == sym)) {
					return true;
				}
			}
			return false;
		}
		case TypeKind::Member:
			return containsGenericParam(scope, static_cast<MemberType*>(type.ptr())->base);
		case TypeKind::Generic: {
			auto* gt = static_cast<GenericType*>(type.ptr());
			if (containsGenericParam(scope, gt->base)) return true;
			for (int i = 0; i < gt->args.count(); i++) {
				if (containsGenericParam(scope, gt->args[i])) return true;
			}
			return false;
		}
		case TypeKind::Optional:
			return containsGenericParam(scope, static_cast<OptionalType*>(type.ptr())->inner);
		case TypeKind::Error:
			return containsGenericParam(scope, static_cast<ErrorType*>(type.ptr())->inner);
		case TypeKind::Array:
			return containsGenericParam(scope, static_cast<ArrayType*>(type.ptr())->element);
		case TypeKind::HashTable: {
			auto* ht = static_cast<HashTableType*>(type.ptr());
			return containsGenericParam(scope, ht->key) || containsGenericParam(scope, ht->value);
		}
		case TypeKind::Paren:
			return containsGenericParam(scope, static_cast<ParenType*>(type.ptr())->inner);
		case TypeKind::Tuple: {
			auto* tt = static_cast<TupleType*>(type.ptr());
			for (int i = 0; i < tt->elements.count(); i++) {
				if (containsGenericParam(scope, tt->elements[i].type)) return true;
			}
			return false;
		}
		case TypeKind::Closure: {
			auto* ct = static_cast<ClosureType*>(type.ptr());
			for (int i = 0; i < ct->params.count(); i++) {
				if (containsGenericParam(scope, ct->params[i])) return true;
			}
			return containsGenericParam(scope, ct->returnType);
		}
		default:
			return false;
	}
}

static bool isGenericTypeAliasSym(wx::Ref<SymbolInfo> const& sym) {
	return sym != nullptr && sym->kind == SymbolKind::TypeAlias &&
		sym->declNode != nullptr && sym->declNode->kind == NodeKind::TypeAliasDecl &&
		!static_cast<TypeAliasDecl*>(sym->declNode.ptr())->typeParams.isEmpty();
}

wx::Ref<SymbolInfo> AnalyzerContext::resolveTypeSymbol(wx::Ref<Type> const& type, Scope* scope) const {
	if (type == nullptr) return nullptr;
	Scope* effectiveScope = scope ? scope : rootScope.ptr();
	switch (type->kind) {
		case TypeKind::Paren:
			return resolveTypeSymbol(static_cast<ParenType*>(type.ptr())->inner, scope);
		case TypeKind::Unit: {
			wx::String const& name = static_cast<UnitType*>(type.ptr())->symbol;
			wx::Ref<SymbolInfo> sym = effectiveScope ? lookupTypeSymbol(effectiveScope, name) : nullptr;
			if (sym == nullptr) {
				wx::Ref<SymbolInfo>* g = globalTypes.getOrNull(name);
				if (g != nullptr) sym = *g;
			}
			if (sym != nullptr && sym->kind == SymbolKind::TypeAlias && !isGenericTypeAliasSym(sym) &&
				sym->type != nullptr && sym->type != type) {
				return resolveTypeSymbol(sym->type, sym->declScope ? sym->declScope : scope);
			}
			if (sym != nullptr && sym->kind == SymbolKind::GenericParam && sym->type != nullptr &&
				!(sym->type->kind == TypeKind::Unit && static_cast<UnitType*>(sym->type.ptr())->symbol == name)) {
				return resolveTypeSymbol(sym->type, scope);
			}
			return sym;
		}
		case TypeKind::Member: {
			auto* mt = static_cast<MemberType*>(type.ptr());
			// Check if mt->base is a module path (e.g. Parser in Parser.TokenKind, even if Parser also defines class Parser)
			wx::List<wx::String> baseModSegs;
			wx::Ref<Type> curB = mt->base;
			bool isChain = true;
			while (curB != nullptr) {
				if (curB->kind == TypeKind::Member) {
					auto* m = static_cast<MemberType*>(curB.ptr());
					baseModSegs.insert(0, m->member);
					curB = m->base;
				} else if (curB->kind == TypeKind::Unit) {
					baseModSegs.insert(0, static_cast<UnitType*>(curB.ptr())->symbol);
					break;
				} else {
					isChain = false;
					break;
				}
			}
			if (isChain && !baseModSegs.isEmpty()) {
				wx::Ref<Scope>* modPtr = moduleScopes.getOrNull(joinModulePath(baseModSegs));
				if (modPtr != nullptr) {
					wx::Ref<SymbolInfo> memSym = (*modPtr)->lookupLocal(mt->member);
					if (memSym != nullptr && memSym->kind == SymbolKind::TypeAlias && !isGenericTypeAliasSym(memSym) &&
						memSym->type != nullptr && memSym->type != type) {
						return resolveTypeSymbol(memSym->type, memSym->declScope ? memSym->declScope : (*modPtr).ptr());
					}
					return memSym;
				}
			}
			wx::Ref<SymbolInfo> baseSym = resolveTypeSymbol(mt->base, scope);
			if (baseSym != nullptr && baseSym->memberScope != nullptr) {
				wx::Ref<SymbolInfo> memSym = baseSym->memberScope->lookupLocal(mt->member);
				if (memSym != nullptr && memSym->kind == SymbolKind::TypeAlias && !isGenericTypeAliasSym(memSym) &&
					memSym->type != nullptr && memSym->type != type) {
					return resolveTypeSymbol(memSym->type, memSym->declScope ? memSym->declScope : baseSym->memberScope.ptr());
				}
				return memSym;
			}
			return nullptr;
		}
		case TypeKind::Generic: {
			auto* gt = static_cast<GenericType*>(type.ptr());
			wx::Ref<SymbolInfo> baseSym = resolveTypeSymbol(gt->base, scope);
			if (isGenericTypeAliasSym(baseSym)) {
				auto* ta = static_cast<TypeAliasDecl*>(baseSym->declNode.ptr());
				if (ta->typeLiteral != nullptr && ta->typeLiteral->type != nullptr) {
					return resolveTypeSymbol(ta->typeLiteral->type, baseSym->declScope ? baseSym->declScope : scope);
				}
			}
			return baseSym;
		}
		default:
			return nullptr;
	}
}

wx::Ref<Type> AnalyzerContext::canonicalizeType(wx::Ref<Type> const& type, Scope* scope) {
	if (type == nullptr) return nullptr;

	switch (type->kind) {
		case TypeKind::Paren:
			return canonicalizeType(static_cast<ParenType*>(type.ptr())->inner, scope);

		case TypeKind::Unit: {
			wx::String const& name = static_cast<UnitType*>(type.ptr())->symbol;
			if (scope != nullptr) {
				wx::Ref<SymbolInfo> sym = lookupTypeSymbol(scope, name);
				if (sym != nullptr) {
					if (sym->kind == SymbolKind::GenericParam) {
						if (sym->type != nullptr && !(sym->type->kind == TypeKind::Unit && static_cast<UnitType*>(sym->type.ptr())->symbol == name)) {
							return canonicalizeType(sym->type, scope);
						}
						return type;
					}
					if (sym->kind == SymbolKind::TypeAlias && !isGenericTypeAliasSym(sym) &&
						sym->type != nullptr && sym->type.ptr() != type.ptr()) {
						return canonicalizeType(sym->type, sym->declScope ? sym->declScope : scope);
					}
					if ((sym->kind == SymbolKind::Class || sym->kind == SymbolKind::Struct ||
						sym->kind == SymbolKind::Union || sym->kind == SymbolKind::Enum) &&
						!sym->modulePath.isEmpty() && sym->type != nullptr) {
						return sym->type;
					}
					return type;
				}
			}
			wx::Ref<SymbolInfo>* aliasPtr = typeAliases.getOrNull(name);
			if (aliasPtr != nullptr && (*aliasPtr)->type != nullptr && (*aliasPtr)->type.ptr() != type.ptr()) {
				return canonicalizeType((*aliasPtr)->type, (*aliasPtr)->declScope ? (*aliasPtr)->declScope : scope);
			}
			return type;
		}

		case TypeKind::Member: {
			auto* mt = static_cast<MemberType*>(type.ptr());
			wx::List<wx::String> baseModSegs;
			wx::Ref<Type> curB = mt->base;
			bool isChain = true;
			while (curB != nullptr) {
				if (curB->kind == TypeKind::Member) {
					auto* m = static_cast<MemberType*>(curB.ptr());
					baseModSegs.insert(0, m->member);
					curB = m->base;
				} else if (curB->kind == TypeKind::Unit) {
					baseModSegs.insert(0, static_cast<UnitType*>(curB.ptr())->symbol);
					break;
				} else {
					isChain = false;
					break;
				}
			}
			if (isChain && !baseModSegs.isEmpty()) {
				wx::Ref<Scope>* modPtr = moduleScopes.getOrNull(joinModulePath(baseModSegs));
				if (modPtr != nullptr) {
					wx::Ref<SymbolInfo> memSym = (*modPtr)->lookupLocal(mt->member);
					if (memSym != nullptr && memSym->kind == SymbolKind::TypeAlias && !isGenericTypeAliasSym(memSym) &&
						memSym->type != nullptr && memSym->type.ptr() != type.ptr()) {
						return canonicalizeType(memSym->type, memSym->declScope ? memSym->declScope : (*modPtr).ptr());
					}
					return type;
				}
			}
			wx::Ref<Type> base = canonicalizeType(mt->base, scope);
			wx::Ref<Type> memberType = new MemberType(base, mt->member);
			wx::Ref<SymbolInfo> baseSym = resolveTypeSymbol(base, scope);
			if (baseSym != nullptr && baseSym->memberScope != nullptr) {
				wx::Ref<SymbolInfo> memSym = baseSym->memberScope->lookupLocal(mt->member);
				if (memSym != nullptr && memSym->kind == SymbolKind::TypeAlias && !isGenericTypeAliasSym(memSym) &&
					memSym->type != nullptr && memSym->type.ptr() != type.ptr()) {
					return canonicalizeType(memSym->type, memSym->declScope ? memSym->declScope : baseSym->memberScope.ptr());
				}
			}
			return memberType;
		}

		case TypeKind::Generic: {
			auto* gt = static_cast<GenericType*>(type.ptr());
			wx::List<wx::Ref<Type>> args;
			for (int i = 0; i < gt->args.count(); i++) {
				args.append(canonicalizeType(gt->args[i], scope));
			}
			wx::Ref<SymbolInfo> rawBaseSym = resolveTypeSymbol(gt->base, scope);
			if (isGenericTypeAliasSym(rawBaseSym)) {
				auto* ta = static_cast<TypeAliasDecl*>(rawBaseSym->declNode.ptr());
				if (ta->typeParams.count() == args.count() && ta->typeLiteral != nullptr) {
					wx::HashTable<wx::String, wx::Ref<Type>> bindings;
					for (int i = 0; i < ta->typeParams.count(); i++) {
						bindings.set(ta->typeParams[i], args[i]);
					}
					wx::Ref<Type> expanded = substituteType(ta->typeLiteral->type, bindings);
					return canonicalizeType(expanded, rawBaseSym->declScope ? rawBaseSym->declScope : scope);
				}
			}
			wx::Ref<Type> base = canonicalizeType(gt->base, scope);
			return new GenericType(base, args);
		}

		case TypeKind::Optional: {
			auto* ot = static_cast<OptionalType*>(type.ptr());
			return new OptionalType(canonicalizeType(ot->inner, scope));
		}

		case TypeKind::Error: {
			auto* et = static_cast<ErrorType*>(type.ptr());
			return new ErrorType(et->inner ? canonicalizeType(et->inner, scope) : nullptr);
		}

		case TypeKind::Array: {
			auto* at = static_cast<ArrayType*>(type.ptr());
			return new GenericType(new UnitType("Array"), {canonicalizeType(at->element, scope)});
		}

		case TypeKind::HashTable: {
			auto* ht = static_cast<HashTableType*>(type.ptr());
			return new GenericType(new UnitType("HashTable"), {canonicalizeType(ht->key, scope), canonicalizeType(ht->value, scope)});
		}

		case TypeKind::Tuple: {
			auto* tt = static_cast<TupleType*>(type.ptr());
			wx::List<TupleTypeElement> els;
			for (int i = 0; i < tt->elements.count(); i++) {
				TupleTypeElement el = tt->elements[i];
				el.type = canonicalizeType(el.type, scope);
				els.append(el);
			}
			return new TupleType(els);
		}

		case TypeKind::Closure: {
			auto* ct = static_cast<ClosureType*>(type.ptr());
			wx::List<wx::Ref<Type>> ps;
			for (int i = 0; i < ct->params.count(); i++) {
				ps.append(canonicalizeType(ct->params[i], scope));
			}
			return new ClosureType(ps, canonicalizeType(ct->returnType, scope));
		}

		default:
			return type;
	}
}

bool AnalyzerContext::typeEquals(wx::Ref<Type> const& a, wx::Ref<Type> const& b) {
	if (a == b) return true;
	if (a == nullptr || b == nullptr) return false;

	wx::Ref<Type> ca = canonicalizeType(a);
	wx::Ref<Type> cb = canonicalizeType(b);
	if (ca == cb) return true;
	if (ca == nullptr || cb == nullptr) return false;
	if (ca->kind != cb->kind) return false;

	switch (ca->kind) {
		case TypeKind::Unknown:
			return true;
		case TypeKind::Unit:
			return static_cast<UnitType*>(ca.ptr())->symbol == static_cast<UnitType*>(cb.ptr())->symbol;
		case TypeKind::Member: {
			auto* ma = static_cast<MemberType*>(ca.ptr());
			auto* mb = static_cast<MemberType*>(cb.ptr());
			return ma->member == mb->member && typeEquals(ma->base, mb->base);
		}
		case TypeKind::Generic: {
			auto* ga = static_cast<GenericType*>(ca.ptr());
			auto* gb = static_cast<GenericType*>(cb.ptr());
			if (!typeEquals(ga->base, gb->base) || ga->args.count() != gb->args.count()) return false;
			for (int i = 0; i < ga->args.count(); i++) {
				if (!typeEquals(ga->args[i], gb->args[i])) return false;
			}
			return true;
		}
		case TypeKind::Optional:
			return typeEquals(static_cast<OptionalType*>(ca.ptr())->inner, static_cast<OptionalType*>(cb.ptr())->inner);
		case TypeKind::Error:
			return typeEquals(static_cast<ErrorType*>(ca.ptr())->inner, static_cast<ErrorType*>(cb.ptr())->inner);
		case TypeKind::Array:
			return typeEquals(static_cast<ArrayType*>(ca.ptr())->element, static_cast<ArrayType*>(cb.ptr())->element);
		case TypeKind::HashTable: {
			auto* ha = static_cast<HashTableType*>(ca.ptr());
			auto* hb = static_cast<HashTableType*>(cb.ptr());
			return typeEquals(ha->key, hb->key) && typeEquals(ha->value, hb->value);
		}
		case TypeKind::Tuple: {
			auto* ta = static_cast<TupleType*>(ca.ptr());
			auto* tb = static_cast<TupleType*>(cb.ptr());
			if (ta->elements.count() != tb->elements.count()) return false;
			for (int i = 0; i < ta->elements.count(); i++) {
				if (ta->elements[i].name != tb->elements[i].name) return false;
				if (!typeEquals(ta->elements[i].type, tb->elements[i].type)) return false;
			}
			return true;
		}
		case TypeKind::Closure: {
			auto* fa = static_cast<ClosureType*>(ca.ptr());
			auto* fb = static_cast<ClosureType*>(cb.ptr());
			if (fa->params.count() != fb->params.count()) return false;
			for (int i = 0; i < fa->params.count(); i++) {
				if (!typeEquals(fa->params[i], fb->params[i])) return false;
			}
			return typeEquals(fa->returnType, fb->returnType);
		}
		case TypeKind::ConstInt:
			return static_cast<ConstIntType*>(ca.ptr())->value == static_cast<ConstIntType*>(cb.ptr())->value;
		default:
			return false;
	}
}

bool AnalyzerContext::isIntegerType(wx::Ref<Type> const& type) {
	wx::Ref<Type> c = canonicalizeType(type);
	if (c == nullptr) return false;
	if (c->kind == TypeKind::Unit) {
		wx::String const& s = static_cast<UnitType*>(c.ptr())->symbol;
		return s == "Int" || s == "Int8" || s == "Int16" || s == "Int32" || s == "Int64" ||
			s == "UInt8" || s == "UInt16" || s == "UInt32" || s == "UInt64" || s == "Byte";
	}
	if (c->kind == TypeKind::Member) {
		auto* mt = static_cast<MemberType*>(c.ptr());
		if (mt->base != nullptr && mt->base->kind == TypeKind::Unit && static_cast<UnitType*>(mt->base.ptr())->symbol == "C") {
			wx::String const& m = mt->member;
			return m == "Char" || m == "Short" || m == "Int" || m == "Long" || m == "LongLong" ||
				m == "UChar" || m == "UShort" || m == "UInt" || m == "ULong" || m == "ULongLong" ||
				m == "Size" || m == "PointerDiff";
		}
	}
	return false;
}

bool AnalyzerContext::isFloatType(wx::Ref<Type> const& type) {
	wx::Ref<Type> c = canonicalizeType(type);
	if (c == nullptr) return false;
	if (c->kind == TypeKind::Unit) {
		wx::String const& s = static_cast<UnitType*>(c.ptr())->symbol;
		return s == "Float" || s == "Float32" || s == "Float64";
	}
	if (c->kind == TypeKind::Member) {
		auto* mt = static_cast<MemberType*>(c.ptr());
		if (mt->base != nullptr && mt->base->kind == TypeKind::Unit && static_cast<UnitType*>(mt->base.ptr())->symbol == "C") {
			wx::String const& m = mt->member;
			return m == "Float" || m == "Double" || m == "LongDouble";
		}
	}
	return false;
}

bool AnalyzerContext::isNumericType(wx::Ref<Type> const& type) {
	return isIntegerType(type) || isFloatType(type);
}

bool AnalyzerContext::isVoidType(wx::Ref<Type> const& type) {
	if (type == nullptr) return true;
	wx::Ref<Type> c = canonicalizeType(type);
	if (c->kind == TypeKind::Unit) {
		return static_cast<UnitType*>(c.ptr())->symbol == "Void";
	}
	return false;
}

bool AnalyzerContext::isOptionalType(wx::Ref<Type> const& type) {
	wx::Ref<Type> c = canonicalizeType(type);
	return c != nullptr && c->kind == TypeKind::Optional;
}

bool AnalyzerContext::isReferenceType(wx::Ref<Type> const& type, Scope* scope) {
	if (type == nullptr) return false;
	wx::Ref<Type> c = canonicalizeType(type, scope);
	if (c == nullptr) return false;
	switch (c->kind) {
		case TypeKind::Closure:
			return true;
		case TypeKind::Optional:
			return isReferenceType(static_cast<OptionalType*>(c.ptr())->inner, scope);
		case TypeKind::Unit: {
			wx::String const& name = static_cast<UnitType*>(c.ptr())->symbol;
			if (name == "Error") return true;
			if (name == "String") return false;
			wx::Ref<SymbolInfo> sym = resolveTypeSymbol(c, scope);
			return sym != nullptr && sym->kind == SymbolKind::Class;
		}
		case TypeKind::Member:
		case TypeKind::Generic: {
			wx::Ref<SymbolInfo> sym = resolveTypeSymbol(c, scope);
			return sym != nullptr && sym->kind == SymbolKind::Class;
		}
		default:
			return false;
	}
}

bool AnalyzerContext::isStrongRefType(wx::Ref<Type> const& type, Scope* scope) {
	return isReferenceType(type, scope);
}

bool AnalyzerContext::isArrayType(wx::Ref<Type> const& type, wx::Ref<Type>* outElement) {
	wx::Ref<Type> c = canonicalizeType(type);
	if (c == nullptr) return false;
	if (c->kind == TypeKind::Array) {
		if (outElement != nullptr) *outElement = static_cast<ArrayType*>(c.ptr())->element;
		return true;
	}
	if (c->kind == TypeKind::Generic) {
		auto* gt = static_cast<GenericType*>(c.ptr());
		if (gt->base != nullptr && gt->base->kind == TypeKind::Unit &&
			static_cast<UnitType*>(gt->base.ptr())->symbol == "Array" &&
			gt->args.count() == 1) {
			if (outElement != nullptr) *outElement = gt->args[0];
			return true;
		}
	}
	return false;
}

bool AnalyzerContext::isHashTableType(wx::Ref<Type> const& type, wx::Ref<Type>* outKey, wx::Ref<Type>* outValue) {
	wx::Ref<Type> c = canonicalizeType(type);
	if (c == nullptr) return false;
	if (c->kind == TypeKind::HashTable) {
		auto* ht = static_cast<HashTableType*>(c.ptr());
		if (outKey != nullptr) *outKey = ht->key;
		if (outValue != nullptr) *outValue = ht->value;
		return true;
	}
	if (c->kind == TypeKind::Generic) {
		auto* gt = static_cast<GenericType*>(c.ptr());
		if (gt->base != nullptr && gt->base->kind == TypeKind::Unit &&
			static_cast<UnitType*>(gt->base.ptr())->symbol == "HashTable" &&
			gt->args.count() == 2) {
			if (outKey != nullptr) *outKey = gt->args[0];
			if (outValue != nullptr) *outValue = gt->args[1];
			return true;
		}
	}
	return false;
}

static bool isManagedTypeImpl(
	AnalyzerContext& ctx,
	wx::Ref<Type> const& type,
	Scope* scope,
	wx::HashTable<wx::String, bool>& visited
) {
	if (type == nullptr) return false;
	wx::Ref<Type> c = ctx.canonicalizeType(type, scope);
	if (c == nullptr) return false;
	switch (c->kind) {
		case TypeKind::Closure:
		case TypeKind::Array:
		case TypeKind::HashTable:
		case TypeKind::Error:
			return true;
		case TypeKind::Optional:
			return isManagedTypeImpl(ctx, static_cast<OptionalType*>(c.ptr())->inner, scope, visited);
		case TypeKind::Tuple: {
			auto* tt = static_cast<TupleType*>(c.ptr());
			for (int i = 0; i < tt->elements.count(); i++) {
				if (isManagedTypeImpl(ctx, tt->elements[i].type, scope, visited)) return true;
			}
			return false;
		}
		case TypeKind::Unit:
		case TypeKind::Member:
		case TypeKind::Generic: {
			if (c->kind == TypeKind::Unit) {
				wx::String const& name = static_cast<UnitType*>(c.ptr())->symbol;
				if (name == "String" || name == "Error") return true;
			}
			if (c->kind == TypeKind::Generic) {
				auto* gt = static_cast<GenericType*>(c.ptr());
				if (gt->base != nullptr && gt->base->kind == TypeKind::Unit) {
					wx::String const& bname = static_cast<UnitType*>(gt->base.ptr())->symbol;
					if (bname == "Array" || bname == "HashTable" || bname == "WeakRef" || bname == "Box") {
						return true;
					}
					if (bname == "Range") return false;
				}
			}
			wx::Ref<SymbolInfo> sym = ctx.resolveTypeSymbol(c, scope);
			if (sym == nullptr) return false;
			if (sym->kind == SymbolKind::Class) return true;
			if (sym->kind == SymbolKind::Struct && sym->declNode != nullptr && sym->declNode->kind == NodeKind::StructDecl) {
				auto* st = static_cast<StructDecl*>(sym->declNode.ptr());
				if (st->name == "Array" || st->name == "HashTable" || st->name == "WeakRef") return true;
				wx::String key = ctx.typeToKey(c);
				if (visited.has(key)) return false;
				visited.set(key, true);

				wx::HashTable<wx::String, wx::Ref<Type>> bindings;
				if (c->kind == TypeKind::Generic) {
					auto* gt = static_cast<GenericType*>(c.ptr());
					if (st->typeParams.count() == gt->args.count()) {
						for (int i = 0; i < st->typeParams.count(); i++) {
							bindings.set(st->typeParams[i], gt->args[i]);
						}
					}
				}
				Scope* memScope = sym->memberScope ? sym->memberScope.ptr() : scope;
				for (int i = 0; i < st->members.count(); i++) {
					wx::Ref<Node> m = st->members[i];
					if (m == nullptr) continue;
					if (m->kind == NodeKind::DestroyDecl) return true;
					if (m->kind == NodeKind::Decl) {
						auto* fd = static_cast<Decl*>(m.ptr());
						wx::Ref<Type> ft = fd->type ? fd->type : (fd->typeLiteral ? fd->typeLiteral->type : nullptr);
						if (!bindings.isEmpty()) ft = ctx.substituteType(ft, bindings);
						if (isManagedTypeImpl(ctx, ft, memScope, visited)) return true;
					}
				}
			}
			return false;
		}
		default:
			return false;
	}
}

bool AnalyzerContext::isManagedType(wx::Ref<Type> const& type, Scope* scope) {
	wx::HashTable<wx::String, bool> visited;
	return isManagedTypeImpl(*this, type, scope, visited);
}

bool AnalyzerContext::isErrorType(wx::Ref<Type> const& type) {
	wx::Ref<Type> c = canonicalizeType(type);
	return c != nullptr && c->kind == TypeKind::Error;
}

wx::Ref<Type> AnalyzerContext::unwrapOptional(wx::Ref<Type> const& type) {
	wx::Ref<Type> c = canonicalizeType(type);
	if (c != nullptr && c->kind == TypeKind::Optional) {
		return static_cast<OptionalType*>(c.ptr())->inner;
	}
	return c;
}

wx::Ref<Type> AnalyzerContext::unwrapError(wx::Ref<Type> const& type) {
	wx::Ref<Type> c = canonicalizeType(type);
	if (c != nullptr && c->kind == TypeKind::Error) {
		return static_cast<ErrorType*>(c.ptr())->inner;
	}
	return c;
}

bool AnalyzerContext::isSubclassOf(wx::Ref<SymbolInfo> const& child, wx::Ref<SymbolInfo> const& base) const {
	if (child == nullptr || base == nullptr) return false;
	wx::Ref<SymbolInfo> cur = child;
	int guard = 0;
	while (cur != nullptr && guard < 64) {
		guard++;
		if (cur == base || (cur->name == base->name && cur->kind == base->kind &&
			joinModulePath(cur->modulePath) == joinModulePath(base->modulePath))) {
			return true;
		}
		if (cur->declNode != nullptr && cur->declNode->kind == NodeKind::ClassDecl) {
			auto* cl = static_cast<ClassDecl*>(cur->declNode.ptr());
			if (cl->baseType != nullptr && cl->baseType->type != nullptr) {
				Scope* lookupScope = cur->declScope ? cur->declScope : rootScope.ptr();
				cur = resolveTypeSymbol(cl->baseType->type, lookupScope);
				continue;
			}
		}
		break;
	}
	return false;
}

bool AnalyzerContext::isAssignableTypeChain(wx::Ref<Type> const& targetType, wx::Ref<Type> const& valueType) {
	wx::Ref<Type> curType = valueType;
	int guard = 0;
	while (curType != nullptr && guard < 64) {
		guard++;
		if (typeEquals(targetType, curType)) {
			return true;
		}
		wx::Ref<SymbolInfo> curSym = resolveTypeSymbol(curType);
		if (curSym == nullptr || curSym->kind != SymbolKind::Class ||
			curSym->declNode == nullptr || curSym->declNode->kind != NodeKind::ClassDecl) {
			break;
		}
		auto* cl = static_cast<ClassDecl*>(curSym->declNode.ptr());
		if (cl->baseType == nullptr || cl->baseType->type == nullptr) {
			break;
		}
		wx::Ref<Type> nextType = cl->baseType->type;
		if (curType->kind == TypeKind::Generic && !cl->typeParams.isEmpty()) {
			auto* gt = static_cast<GenericType*>(curType.ptr());
			if (gt->args.count() == cl->typeParams.count()) {
				wx::HashTable<wx::String, wx::Ref<Type>> bindings;
				for (int i = 0; i < cl->typeParams.count(); i++) {
					bindings.set(cl->typeParams[i], gt->args[i]);
				}
				nextType = substituteType(nextType, bindings);
			}
		}
		curType = canonicalizeType(nextType, curSym->declScope ? curSym->declScope : rootScope.ptr());
	}
	return false;
}

bool AnalyzerContext::isAssignable(wx::Ref<Type> const& target, wx::Ref<Type> const& value, wx::Ref<Node> const& valueNode) {
	if (target == nullptr || value == nullptr) return false;

	wx::Ref<Type> ct = canonicalizeType(target);
	wx::Ref<Type> cv = canonicalizeType(value);

	if (ct->kind == TypeKind::Unknown || cv->kind == TypeKind::Unknown) {
		return true; // Suppress cascading type errors from already-errored subexpressions
	}

	if (typeEquals(ct, cv)) {
		return true;
	}

	// Optional target T?: accepts Null or T or anything assignable to T (plus Subclass? -> BaseClass?)
	if (ct->kind == TypeKind::Optional) {
		if (typeEquals(cv, typeNull)) return true;
		wx::Ref<Type> ctInner = static_cast<OptionalType*>(ct.ptr())->inner;
		if (cv->kind == TypeKind::Optional) {
			wx::Ref<Type> cvInner = static_cast<OptionalType*>(cv.ptr())->inner;
			if (isReferenceType(ctInner) && isReferenceType(cvInner) && isAssignable(ctInner, cvInner, nullptr)) {
				return true;
			}
		}
		return isAssignable(ctInner, cv, valueNode);
	}

	// Error target T!: accepts Error or T
	if (ct->kind == TypeKind::Error) {
		wx::Ref<SymbolInfo> valSym = resolveTypeSymbol(cv);
		wx::Ref<SymbolInfo> errSym = resolveTypeSymbol(typeError);
		if (typeEquals(cv, typeError) || isSubclassOf(valSym, errSym)) {
			return true;
		}
		wx::Ref<Type> inner = static_cast<ErrorType*>(ct.ptr())->inner;
		if (inner != nullptr) {
			return isAssignable(inner, cv, valueNode);
		}
		return isVoidType(cv);
	}

	// Class inheritance upcasting (with generic type argument preservation)
	wx::Ref<SymbolInfo> targetSym = resolveTypeSymbol(ct);
	wx::Ref<SymbolInfo> valueSym = resolveTypeSymbol(cv);
	if (targetSym != nullptr && valueSym != nullptr && targetSym->kind == SymbolKind::Class && valueSym->kind == SymbolKind::Class) {
		if (isAssignableTypeChain(ct, cv)) {
			return true;
		}
	}

	// C.String accepts String (and string literals); Bool <-> C.Bool
	auto isCBool = [](wx::Ref<Type> const& t) -> bool {
		if (t == nullptr || t->kind != TypeKind::Member) return false;
		auto* mt = static_cast<MemberType*>(t.ptr());
		return mt->base != nullptr && mt->base->kind == TypeKind::Unit &&
			static_cast<UnitType*>(mt->base.ptr())->symbol == "C" && mt->member == "Bool";
	};
	if ((typeEquals(ct, typeBool) && isCBool(cv)) || (isCBool(ct) && typeEquals(cv, typeBool))) {
		return true;
	}
	if (ct->kind == TypeKind::Member) {
		auto* mt = static_cast<MemberType*>(ct.ptr());
		if (mt->base != nullptr && mt->base->kind == TypeKind::Unit && static_cast<UnitType*>(mt->base.ptr())->symbol == "C") {
			if (mt->member == "String" && typeEquals(cv, typeString)) {
				return true;
			}
		}
	}

	if (ct->kind == TypeKind::Generic) {
		auto* gt = static_cast<GenericType*>(ct.ptr());
		if (gt->base != nullptr && gt->base->kind == TypeKind::Member) {
			auto* mt = static_cast<MemberType*>(gt->base.ptr());
			if (mt->base != nullptr && mt->base->kind == TypeKind::Unit &&
				static_cast<UnitType*>(mt->base.ptr())->symbol == "C" &&
				mt->member == "FuncPointer" && cv->kind == TypeKind::Closure) {
				auto* cl = static_cast<ClosureType*>(cv.ptr());
				if (gt->args.count() >= 1 && cl->params.count() == gt->args.count() - 1) {
					bool ok = true;
					for (int i = 0; i < cl->params.count(); i++) {
						if (!isAssignable(gt->args[i], cl->params[i])) {
							ok = false;
							break;
						}
					}
					if (ok && isAssignable(gt->args[gt->args.count() - 1], cl->returnType)) {
						return true;
					}
				}
			}
		}
	}

	// Numeric literal conversions (IntLiteral -> Float / C.Int / C.Float / Byte; ByteLiteral -> Int / Byte)
	if (valueNode != nullptr && valueNode->kind == NodeKind::IntLiteral) {
		if (isNumericType(ct)) return true;
	}
	if (valueNode != nullptr && valueNode->kind == NodeKind::FloatLiteral) {
		if (isFloatType(ct)) return true;
	}
	if (valueNode != nullptr && valueNode->kind == NodeKind::ByteLiteral) {
		if (isIntegerType(ct)) return true;
	}

	// Named/defaulted tuple compatibility
	if (ct->kind == TypeKind::Tuple && cv->kind == TypeKind::Tuple) {
		auto* tt = static_cast<TupleType*>(ct.ptr());
		auto* tv = static_cast<TupleType*>(cv.ptr());
		if (tv->elements.count() <= tt->elements.count()) {
			bool allNamed = true;
			for (int i = 0; i < tv->elements.count(); i++) {
				if (tv->elements[i].name.isEmpty()) {
					allNamed = false;
					break;
				}
			}
			if (allNamed) {
				bool ok = true;
				for (int i = 0; i < tv->elements.count(); i++) {
					bool matched = false;
					for (int j = 0; j < tt->elements.count(); j++) {
						if (tt->elements[j].name == tv->elements[i].name) {
							if (!isAssignable(tt->elements[j].type, tv->elements[i].type)) {
								ok = false;
							}
							matched = true;
							break;
						}
					}
					if (!matched || !ok) {
						ok = false;
						break;
					}
				}
				if (ok) {
					// Check all unprovided fields in tt have defaultValue
					for (int j = 0; j < tt->elements.count(); j++) {
						bool provided = false;
						for (int i = 0; i < tv->elements.count(); i++) {
							if (tv->elements[i].name == tt->elements[j].name) {
								provided = true;
								break;
							}
						}
						if (!provided && tt->elements[j].defaultValue == nullptr) {
							ok = false;
							break;
						}
					}
					if (ok) return true;
				}
			}
		}
	}

	return false;
}

wx::String AnalyzerContext::typeToKey(wx::Ref<Type> const& type) const {
	return typeToString(type);
}
