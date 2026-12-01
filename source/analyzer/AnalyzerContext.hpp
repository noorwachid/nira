#pragma once

#include "analyzer/Analyzer.hpp"
#include "parser/Node.hpp"
#include "parser/Type.hpp"
#include "wx/core/HashTable.hpp"
#include "wx/core/List.hpp"
#include "wx/core/Ref.hpp"
#include "wx/core/String.hpp"

enum struct SymbolKind {
	Unknown,
	Var,
	Param,
	Func,
	Class,
	Struct,
	Union,
	Enum,
	EnumMember,
	TypeAlias,
	Property,
	Module,
	GenericParam,
	BuiltinType,
	BuiltinFunc,
};

struct Scope;

struct SymbolInfo: public wx::RefObject {
	wx::String name;
	SymbolKind kind;
	Range range;
	wx::Ref<Node> declNode;
	wx::Ref<Type> type;
	wx::Ref<Scope> memberScope; // For Class, Struct, Union, Enum, Module
	Scope* declScope = nullptr; // Enclosing scope where symbol was declared
	wx::List<wx::String> modulePath; // Non-empty when symbol belongs to an imported module
	wx::String ownerTypeName; // Non-empty when symbol is a field/property/method of a Class/Struct
	bool isOpen = false;
	bool isOverride = false;
	bool isForeign = false;
	bool isInitializing = false;

	SymbolInfo(wx::String const& name, SymbolKind kind, Range range):
		name{name}, kind{kind}, range{range} {
	}
};

enum struct ScopeKind {
	Global,
	Module,
	TypeBody,
	Function,
	Loop,
	Block,
	Foreign,
};

struct Scope: public wx::RefObject {
	ScopeKind kind;
	Scope* parent;
	wx::Ref<SymbolInfo> ownerType; // Enclosing class/struct/union
	wx::Ref<SymbolInfo> ownerFunc; // Enclosing func/create/destroy/property accessor
	wx::HashTable<wx::String, wx::Ref<SymbolInfo>> symbols;

	Scope(ScopeKind kind, Scope* parent = nullptr):
		kind{kind}, parent{parent} {
	}

	wx::Ref<SymbolInfo> lookupLocal(wx::String const& name) const {
		wx::Ref<SymbolInfo>* found = symbols.getOrNull(name);
		if (found != nullptr) return *found;
		return nullptr;
	}

	bool define(wx::Ref<SymbolInfo> const& sym) {
		if (symbols.has(sym->name)) {
			return false;
		}
		symbols.set(sym->name, sym);
		return true;
	}
};

struct ModuleEntry {
	wx::String fullName;
	wx::List<wx::String> path;
	wx::Ref<Scope> scope;
	wx::List<wx::Ref<Node>> astRoots;
	wx::List<wx::String> filePaths;
};

struct AnalyzerContext {
	wx::List<SemanticError> errors;
	wx::String currentFilePath;

	wx::Ref<Scope> builtinScope;
	wx::Ref<Scope> foreignScope;
	wx::Ref<Scope> rootScope;
	wx::HashTable<wx::String, wx::Ref<Scope>> moduleScopes;
	wx::List<ModuleEntry> loadedModules;

	// Cached builtin types
	wx::Ref<Type> typeUnknown;
	wx::Ref<Type> typeVoid;
	wx::Ref<Type> typeNull;
	wx::Ref<Type> typeBool;
	wx::Ref<Type> typeByte;
	wx::Ref<Type> typeInt;
	wx::Ref<Type> typeFloat;
	wx::Ref<Type> typeString;
	wx::Ref<Type> typeError;

	wx::HashTable<wx::String, wx::Ref<SymbolInfo>> globalTypes;
	wx::HashTable<wx::String, wx::Ref<SymbolInfo>> typeAliases;

	AnalyzerContext();

	void initBuiltins();

	void error(Range range, wx::String const& message);

	// Scope lookup helpers
	wx::Ref<SymbolInfo> lookupSymbol(Scope* scope, wx::String const& name) const;
	wx::Ref<SymbolInfo> lookupTypeSymbol(Scope* scope, wx::String const& name) const;
	wx::Ref<SymbolInfo> lookupMemberInType(wx::Ref<SymbolInfo> const& typeSym, wx::String const& memberName) const;

	// Module helpers
	wx::Ref<Scope> getOrCreateModuleScope(wx::List<wx::String> const& path);
	wx::String joinModulePath(wx::List<wx::String> const& path) const;
	wx::Ref<Type> makeModuleMemberType(wx::List<wx::String> const& modPath, wx::String const& memberName) const;

	// Generic & Type utilities
	wx::Ref<Type> substituteType(wx::Ref<Type> const& type, wx::HashTable<wx::String, wx::Ref<Type>> const& bindings);
	bool containsGenericParam(Scope* scope, wx::Ref<Type> const& type) const;
	wx::Ref<Type> canonicalizeType(wx::Ref<Type> const& type, Scope* scope = nullptr);
	wx::Ref<SymbolInfo> resolveTypeSymbol(wx::Ref<Type> const& type, Scope* scope = nullptr) const;
	bool typeEquals(wx::Ref<Type> const& a, wx::Ref<Type> const& b);
	bool isNumericType(wx::Ref<Type> const& type);
	bool isIntegerType(wx::Ref<Type> const& type);
	bool isFloatType(wx::Ref<Type> const& type);
	bool isVoidType(wx::Ref<Type> const& type);
	bool isSubclassOf(wx::Ref<SymbolInfo> const& child, wx::Ref<SymbolInfo> const& base) const;
	bool isAssignableTypeChain(wx::Ref<Type> const& targetType, wx::Ref<Type> const& valueType);
	bool isAssignable(wx::Ref<Type> const& target, wx::Ref<Type> const& value, wx::Ref<Node> const& valueNode = nullptr);
	wx::Ref<Type> unwrapOptional(wx::Ref<Type> const& type);
	wx::Ref<Type> unwrapError(wx::Ref<Type> const& type);
	bool isErrorType(wx::Ref<Type> const& type);
	bool isOptionalType(wx::Ref<Type> const& type);
	bool isReferenceType(wx::Ref<Type> const& type, Scope* scope = nullptr);
	bool isStrongRefType(wx::Ref<Type> const& type, Scope* scope = nullptr);
	bool isManagedType(wx::Ref<Type> const& type, Scope* scope = nullptr);
	bool isArrayType(wx::Ref<Type> const& type, wx::Ref<Type>* outElement = nullptr);
	bool isHashTableType(wx::Ref<Type> const& type, wx::Ref<Type>* outKey = nullptr, wx::Ref<Type>* outValue = nullptr);
	wx::String typeToKey(wx::Ref<Type> const& type) const;
};
