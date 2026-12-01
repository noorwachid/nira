#include "analyzer/PassResolve.hpp"

struct ResolveImpl {
	AnalyzerContext& ctx;
	wx::List<wx::Ref<Scope>> importedScopes;
	wx::List<wx::List<wx::String>> importedPaths;
	int loopDepth = 0;

	ResolveImpl(AnalyzerContext& ctx): ctx{ctx} {
	}

	void predeclareFiles(
		wx::Ref<Scope> const& targetScope,
		wx::List<wx::String> const& modPath,
		wx::List<wx::Ref<Node>> const& roots,
		wx::List<wx::String> const& filePaths
	) {
		wx::String savedPath = ctx.currentFilePath;

		// 1. Predeclare all top-level symbols across all files in the module
		for (int f = 0; f < roots.count(); f++) {
			wx::Ref<Node> root = roots[f];
			if (root == nullptr || root->kind != NodeKind::Source) continue;
			ctx.currentFilePath = (f < filePaths.count()) ? filePaths[f] : wx::String("");

			auto* src = static_cast<Source*>(root.ptr());
			for (int i = 0; i < src->body.count(); i++) {
				wx::Ref<Node> stmt = src->body[i];
				if (stmt == nullptr || stmt->kind == NodeKind::Import) continue;
				predeclareTopLevel(targetScope.ptr(), stmt, modPath, true);
			}
		}

		// 2. Populate members of classes/structs/unions/enums across all files in the module
		for (int f = 0; f < roots.count(); f++) {
			wx::Ref<Node> root = roots[f];
			if (root == nullptr || root->kind != NodeKind::Source) continue;
			ctx.currentFilePath = (f < filePaths.count()) ? filePaths[f] : wx::String("");

			auto* src = static_cast<Source*>(root.ptr());
			for (int i = 0; i < src->body.count(); i++) {
				wx::Ref<Node> stmt = src->body[i];
				if (stmt == nullptr) continue;
				prepopulateTypeFromStmt(targetScope.ptr(), stmt);
			}
		}

		ctx.currentFilePath = savedPath;
	}

	void resolveFiles(
		wx::Ref<Scope> const& targetScope,
		wx::List<wx::Ref<Node>> const& roots,
		wx::List<wx::String> const& filePaths
	) {
		wx::String savedPath = ctx.currentFilePath;

		for (int f = 0; f < roots.count(); f++) {
			wx::Ref<Node> root = roots[f];
			if (root == nullptr || root->kind != NodeKind::Source) continue;
			ctx.currentFilePath = (f < filePaths.count()) ? filePaths[f] : wx::String("");

			importedScopes.clear();
			importedPaths.clear();

			auto* src = static_cast<Source*>(root.ptr());
			for (int i = 0; i < src->body.count(); i++) {
				wx::Ref<Node> stmt = src->body[i];
				if (stmt != nullptr && stmt->kind == NodeKind::Import) {
					handleImport(static_cast<Import*>(stmt.ptr()));
				}
			}

			for (int i = 0; i < src->body.count(); i++) {
				src->body[i] = visitStmt(targetScope.ptr(), src->body[i]);
			}
		}

		ctx.currentFilePath = savedPath;
	}

	wx::Ref<Node> run(wx::Ref<Node> const& root) {
		if (root == nullptr || root->kind != NodeKind::Source) return root;
		wx::List<wx::Ref<Node>> roots;
		roots.append(root);
		wx::List<wx::String> paths;
		paths.append(ctx.currentFilePath);
		wx::List<wx::String> emptyMod;

		predeclareFiles(ctx.rootScope, emptyMod, roots, paths);
		resolveFiles(ctx.rootScope, roots, paths);
		return root;
	}

	void handleImport(Import* imp) {
		wx::String key = ctx.joinModulePath(imp->path);
		wx::Ref<Scope>* modScope = ctx.moduleScopes.getOrNull(key);
		if (modScope == nullptr) {
			ctx.error(imp->range, wx::String("cannot find module '"));
			ctx.errors.getLast().message.append(key);
			ctx.errors.getLast().message.append("'");
			return;
		}
		importedScopes.append(*modScope);
		importedPaths.append(imp->path);
	}

	void predeclareTopLevel(Scope* scope, wx::Ref<Node> const& stmt, wx::List<wx::String> const& modPath, bool includeVarDecl) {
		if (stmt->kind == NodeKind::ForeignDecl) {
			auto* fg = static_cast<ForeignDecl*>(stmt.ptr());
			Scope* fScope = (scope == ctx.rootScope.ptr()) ? ctx.foreignScope.ptr() : scope;
			for (int i = 0; i < fg->body.count(); i++) {
				predeclareDecl(fScope, fg->body[i], modPath, true);
			}
			return;
		}
		if (includeVarDecl || stmt->kind != NodeKind::Decl) {
			predeclareDecl(scope, stmt, modPath, false);
		}
	}

	void predeclareDecl(Scope* scope, wx::Ref<Node> const& stmt, wx::List<wx::String> const& modPath, bool isForeign) {
		wx::Ref<SymbolInfo> sym;
		switch (stmt->kind) {
			case NodeKind::FuncDecl: {
				auto* fn = static_cast<FuncDecl*>(stmt.ptr());
				fn->modulePath = modPath;
				sym = new SymbolInfo(fn->name, SymbolKind::Func, fn->range);
				sym->declNode = stmt;
				sym->declScope = scope;
				sym->isOpen = fn->isOpen;
				sym->isOverride = fn->isOverride;
				sym->isForeign = isForeign;
				sym->modulePath = modPath;
				break;
			}
			case NodeKind::ClassDecl: {
				auto* cl = static_cast<ClassDecl*>(stmt.ptr());
				cl->modulePath = modPath;
				sym = new SymbolInfo(cl->name, SymbolKind::Class, cl->range);
				sym->declNode = stmt;
				sym->declScope = scope;
				sym->type = modPath.isEmpty() ? wx::Ref<Type>(new UnitType(cl->name)) : ctx.makeModuleMemberType(modPath, cl->name);
				sym->isOpen = cl->isOpen;
				sym->memberScope = new Scope(ScopeKind::TypeBody, scope);
				sym->memberScope->ownerType = sym;
				sym->modulePath = modPath;
				break;
			}
			case NodeKind::StructDecl: {
				auto* st = static_cast<StructDecl*>(stmt.ptr());
				st->modulePath = modPath;
				sym = new SymbolInfo(st->name, SymbolKind::Struct, st->range);
				sym->declNode = stmt;
				sym->declScope = scope;
				sym->type = modPath.isEmpty() ? wx::Ref<Type>(new UnitType(st->name)) : ctx.makeModuleMemberType(modPath, st->name);
				sym->memberScope = new Scope(ScopeKind::TypeBody, scope);
				sym->memberScope->ownerType = sym;
				sym->isForeign = isForeign;
				sym->modulePath = modPath;
				break;
			}
			case NodeKind::UnionDecl: {
				auto* un = static_cast<UnionDecl*>(stmt.ptr());
				un->modulePath = modPath;
				sym = new SymbolInfo(un->name, SymbolKind::Union, un->range);
				sym->declNode = stmt;
				sym->declScope = scope;
				sym->type = modPath.isEmpty() ? wx::Ref<Type>(new UnitType(un->name)) : ctx.makeModuleMemberType(modPath, un->name);
				sym->memberScope = new Scope(ScopeKind::TypeBody, scope);
				sym->memberScope->ownerType = sym;
				sym->isForeign = isForeign;
				sym->modulePath = modPath;
				break;
			}
			case NodeKind::EnumDecl: {
				auto* en = static_cast<EnumDecl*>(stmt.ptr());
				sym = new SymbolInfo(en->name, SymbolKind::Enum, en->range);
				sym->declNode = stmt;
				sym->declScope = scope;
				sym->type = modPath.isEmpty() ? wx::Ref<Type>(new UnitType(en->name)) : ctx.makeModuleMemberType(modPath, en->name);
				sym->memberScope = new Scope(ScopeKind::TypeBody, scope);
				sym->memberScope->ownerType = sym;
				sym->isForeign = isForeign;
				sym->modulePath = modPath;
				break;
			}
			case NodeKind::TypeAliasDecl: {
				auto* ta = static_cast<TypeAliasDecl*>(stmt.ptr());
				sym = new SymbolInfo(ta->name, SymbolKind::TypeAlias, ta->range);
				sym->declNode = stmt;
				sym->declScope = scope;
				if (ta->typeLiteral != nullptr) {
					sym->type = ta->typeLiteral->type;
				}
				sym->modulePath = modPath;
				if (modPath.isEmpty()) {
					ctx.typeAliases.set(ta->name, sym);
				}
				break;
			}
			case NodeKind::Decl: {
				auto* dl = static_cast<Decl*>(stmt.ptr());
				sym = new SymbolInfo(dl->symbol, SymbolKind::Var, dl->range);
				sym->declNode = stmt;
				sym->declScope = scope;
				if (dl->typeLiteral != nullptr) {
					sym->type = dl->typeLiteral->type;
				}
				sym->isForeign = isForeign;
				sym->modulePath = modPath;
				break;
			}
			default:
				return;
		}

		if (!scope->define(sym)) {
			wx::String msg("duplicate declaration of '");
			msg.append(sym->name);
			msg.append("'");
			ctx.error(sym->range, msg);
		} else if (modPath.isEmpty() && (sym->kind == SymbolKind::Class || sym->kind == SymbolKind::Struct ||
			sym->kind == SymbolKind::Union || sym->kind == SymbolKind::Enum || sym->kind == SymbolKind::TypeAlias)) {
			ctx.globalTypes.set(sym->name, sym);
		}
	}

	void prepopulateTypeFromStmt(Scope* scope, wx::Ref<Node> const& stmt) {
		if (stmt->kind == NodeKind::ForeignDecl) {
			auto* fg = static_cast<ForeignDecl*>(stmt.ptr());
			Scope* fScope = (scope == ctx.rootScope.ptr()) ? ctx.foreignScope.ptr() : scope;
			for (int i = 0; i < fg->body.count(); i++) {
				prepopulateTypeFromStmt(fScope, fg->body[i]);
			}
			return;
		}
		wx::String name;
		if (stmt->kind == NodeKind::ClassDecl) name = static_cast<ClassDecl*>(stmt.ptr())->name;
		else if (stmt->kind == NodeKind::StructDecl) name = static_cast<StructDecl*>(stmt.ptr())->name;
		else if (stmt->kind == NodeKind::UnionDecl) name = static_cast<UnionDecl*>(stmt.ptr())->name;
		else if (stmt->kind == NodeKind::EnumDecl) name = static_cast<EnumDecl*>(stmt.ptr())->name;
		else return;

		wx::Ref<SymbolInfo> sym = scope->lookupLocal(name);
		if (sym != nullptr) {
			populateTypeMembers(scope, sym, stmt);
		}
	}

	void populateTypeMembers(Scope* parentScope, wx::Ref<SymbolInfo> const& ownerSym, wx::Ref<Node> const& stmt) {
		if (ownerSym->memberScope == nullptr) return;
		if (stmt->kind == NodeKind::EnumDecl) {
			auto* en = static_cast<EnumDecl*>(stmt.ptr());
			for (int i = 0; i < en->members.count(); i++) {
				wx::Ref<SymbolInfo> ms = new SymbolInfo(en->members[i].name, SymbolKind::EnumMember, en->members[i].range);
				ms->type = ownerSym->type;
				ms->ownerTypeName = ownerSym->name;
				ms->modulePath = ownerSym->modulePath;
				ms->declScope = ownerSym->memberScope.ptr();
				if (!ownerSym->memberScope->define(ms)) {
					wx::String msg("duplicate enum member '");
					msg.append(ms->name);
					msg.append("'");
					ctx.error(ms->range, msg);
				}
			}
			return;
		}

		wx::List<wx::Ref<Node>>* members = nullptr;
		if (stmt->kind == NodeKind::ClassDecl) members = &static_cast<ClassDecl*>(stmt.ptr())->members;
		else if (stmt->kind == NodeKind::StructDecl) members = &static_cast<StructDecl*>(stmt.ptr())->members;
		else if (stmt->kind == NodeKind::UnionDecl) members = &static_cast<UnionDecl*>(stmt.ptr())->members;
		if (members == nullptr) return;

		for (int i = 0; i < members->count(); i++) {
			wx::Ref<Node> m = (*members)[i];
			if (m == nullptr) continue;
			wx::Ref<SymbolInfo> ms;
			if (m->kind == NodeKind::Decl) {
				auto* dl = static_cast<Decl*>(m.ptr());
				ms = new SymbolInfo(dl->symbol, SymbolKind::Var, dl->range);
				ms->declNode = m;
				ms->declScope = ownerSym->memberScope.ptr();
				ms->ownerTypeName = ownerSym->name;
				ms->modulePath = ownerSym->modulePath;
				if (dl->typeLiteral != nullptr) ms->type = dl->typeLiteral->type;
			} else if (m->kind == NodeKind::PropertyDecl) {
				auto* prop = static_cast<PropertyDecl*>(m.ptr());
				ms = new SymbolInfo(prop->symbol, SymbolKind::Property, prop->range);
				ms->declNode = m;
				ms->declScope = ownerSym->memberScope.ptr();
				ms->ownerTypeName = ownerSym->name;
				ms->modulePath = ownerSym->modulePath;
				if (prop->typeLiteral != nullptr) ms->type = prop->typeLiteral->type;
			} else if (m->kind == NodeKind::FuncDecl) {
				auto* fn = static_cast<FuncDecl*>(m.ptr());
				ms = new SymbolInfo(fn->name, SymbolKind::Func, fn->range);
				ms->declNode = m;
				ms->declScope = ownerSym->memberScope.ptr();
				ms->ownerTypeName = ownerSym->name;
				ms->modulePath = ownerSym->modulePath;
				ms->isOpen = fn->isOpen;
				ms->isOverride = fn->isOverride;
			} else {
				continue;
			}
			if (!ownerSym->memberScope->define(ms)) {
				wx::String msg("duplicate member '");
				msg.append(ms->name);
				msg.append("' in '");
				msg.append(ownerSym->name);
				msg.append("'");
				ctx.error(ms->range, msg);
			}
		}
		(void)parentScope;
	}

	wx::Ref<Node> visitStmt(Scope* scope, wx::Ref<Node> const& stmt) {
		if (stmt == nullptr) return nullptr;

		switch (stmt->kind) {
			case NodeKind::Import:
				return stmt;

			case NodeKind::Block:
				return visitBlock(scope, stmt, ScopeKind::Block);

			case NodeKind::Decl: {
				auto* dl = static_cast<Decl*>(stmt.ptr());
				if (dl->typeLiteral != nullptr) {
					validateTypeLiteral(scope, dl->typeLiteral);
				}

				if (scope->kind == ScopeKind::Global || scope->kind == ScopeKind::Module) {
					wx::Ref<SymbolInfo> existing = scope->lookupLocal(dl->symbol);
					bool isSelfPredeclared = (existing != nullptr && existing->declNode.ptr() == stmt.ptr());
					if (isSelfPredeclared) existing->isInitializing = true;
					if (dl->value != nullptr) {
						dl->value = visitExpr(scope, dl->value);
					}
					if (isSelfPredeclared) {
						existing->isInitializing = false;
						if (dl->typeLiteral != nullptr) {
							existing->type = dl->typeLiteral->type;
						}
					}
					return stmt;
				}

				if (dl->value != nullptr) {
					dl->value = visitExpr(scope, dl->value);
				}
				// Local/type-body vars are declared after evaluating their initializer (so `var x = x` errors cleanly)
				if (scope->kind != ScopeKind::TypeBody) {
					wx::Ref<SymbolInfo> sym = new SymbolInfo(dl->symbol, SymbolKind::Var, dl->range);
					sym->declNode = stmt;
					sym->declScope = scope;
					if (dl->typeLiteral != nullptr) {
						sym->type = dl->typeLiteral->type;
					}
					if (!scope->define(sym)) {
						wx::String msg("duplicate declaration of '");
						msg.append(dl->symbol);
						msg.append("'");
						ctx.error(dl->range, msg);
					}
				}
				return stmt;
			}

			case NodeKind::Assign: {
				auto* asgn = static_cast<Assign*>(stmt.ptr());
				asgn->target = visitExpr(scope, asgn->target);
				asgn->value = visitExpr(scope, asgn->value);
				return stmt;
			}

			case NodeKind::AssignSelf: {
				auto* as = static_cast<AssignSelf*>(stmt.ptr());
				as->target = visitExpr(scope, as->target);
				as->value = visitExpr(scope, as->value);
				// Desugar `target op= value` -> `target = target op value` preserving Range!
				wx::Ref<Node> lhsRead = cloneExpr(as->target);
				wx::Ref<Node> bin = new BinOp(as->range, as->op, lhsRead, as->value);
				return new Assign(as->range, as->target, bin);
			}

			case NodeKind::Return: {
				auto* ret = static_cast<Return*>(stmt.ptr());
				if (ret->value != nullptr) {
					ret->value = visitExpr(scope, ret->value);
				}
				return stmt;
			}

			case NodeKind::Break: {
				auto* brk = static_cast<Break*>(stmt.ptr());
				if (loopDepth == 0) {
					ctx.error(brk->range, "'break' used outside of loop");
				} else if (brk->depth != nullptr && brk->depth->kind == NodeKind::IntLiteral) {
					wx::Int64 d = static_cast<IntLiteral*>(brk->depth.ptr())->value;
					if (d <= 0 || d > loopDepth) {
						ctx.error(brk->range, "'break' depth exceeds enclosing loop nesting");
					}
				}
				return stmt;
			}

			case NodeKind::Continue: {
				auto* cont = static_cast<Continue*>(stmt.ptr());
				if (loopDepth == 0) {
					ctx.error(cont->range, "'continue' used outside of loop");
				} else if (cont->depth != nullptr && cont->depth->kind == NodeKind::IntLiteral) {
					wx::Int64 d = static_cast<IntLiteral*>(cont->depth.ptr())->value;
					if (d <= 0 || d > loopDepth) {
						ctx.error(cont->range, "'continue' depth exceeds enclosing loop nesting");
					}
				}
				return stmt;
			}

			case NodeKind::While: {
				auto* wh = static_cast<While*>(stmt.ptr());
				wh->condition = visitExpr(scope, wh->condition);
				loopDepth++;
				wh->body = visitBlock(scope, wh->body, ScopeKind::Loop);
				loopDepth--;
				return stmt;
			}

			case NodeKind::For: {
				auto* fr = static_cast<For*>(stmt.ptr());
				fr->iterable = visitExpr(scope, fr->iterable);
				wx::Ref<Scope> loopScope = new Scope(ScopeKind::Loop, scope);
				wx::Ref<SymbolInfo> loopVar = new SymbolInfo(fr->varName, SymbolKind::Var, fr->range);
				loopScope->define(loopVar);
				loopDepth++;
				fr->body = visitBlockBodyWithExistingScope(loopScope.ptr(), fr->body);
				loopDepth--;
				return stmt;
			}

			case NodeKind::FuncDecl:
				return visitFuncDecl(scope, stmt);

			case NodeKind::CreateDecl:
				return visitCreateDecl(scope, stmt);

			case NodeKind::DestroyDecl:
				return visitDestroyDecl(scope, stmt);

			case NodeKind::PropertyDecl:
				return visitPropertyDecl(scope, stmt);

			case NodeKind::ClassDecl:
				return visitClassDecl(scope, stmt);

			case NodeKind::StructDecl:
				return visitStructDecl(scope, stmt);

			case NodeKind::UnionDecl:
				return visitUnionDecl(scope, stmt);

			case NodeKind::EnumDecl:
				return visitEnumDecl(scope, stmt);

			case NodeKind::TypeAliasDecl: {
				auto* ta = static_cast<TypeAliasDecl*>(stmt.ptr());
				wx::Ref<Scope> aliasScope = new Scope(ScopeKind::Block, scope);
				for (int i = 0; i < ta->typeParams.count(); i++) {
					aliasScope->define(new SymbolInfo(ta->typeParams[i], SymbolKind::GenericParam, ta->range));
				}
				if (ta->typeLiteral != nullptr) {
					validateTypeLiteral(aliasScope.ptr(), ta->typeLiteral);
					wx::Ref<SymbolInfo> sym = scope->lookupLocal(ta->name);
					if (sym != nullptr) {
						sym->type = ta->typeLiteral->type;
					}
				}
				return stmt;
			}

			case NodeKind::ForeignDecl: {
				auto* fg = static_cast<ForeignDecl*>(stmt.ptr());
				Scope* fScope = (scope == ctx.rootScope.ptr()) ? ctx.foreignScope.ptr() : scope;
				for (int i = 0; i < fg->body.count(); i++) {
					if (fg->body[i] != nullptr && fg->body[i]->kind == NodeKind::Decl) {
						auto* dl = static_cast<Decl*>(fg->body[i].ptr());
						if (dl->typeLiteral != nullptr) validateTypeLiteral(fScope, dl->typeLiteral);
						if (dl->value != nullptr) dl->value = visitExpr(fScope, dl->value);
					} else {
						fg->body[i] = visitStmt(fScope, fg->body[i]);
					}
				}
				return stmt;
			}

			default:
				return visitExpr(scope, stmt);
		}
	}

	wx::Ref<Node> visitBlock(Scope* parentScope, wx::Ref<Node> const& blockNode, ScopeKind kind) {
		if (blockNode == nullptr || blockNode->kind != NodeKind::Block) {
			return visitStmt(parentScope, blockNode);
		}
		wx::Ref<Scope> blockScope = new Scope(kind, parentScope);
		return visitBlockBodyWithExistingScope(blockScope.ptr(), blockNode);
	}

	wx::Ref<Node> visitBlockBodyWithExistingScope(Scope* blockScope, wx::Ref<Node> const& blockNode) {
		if (blockNode == nullptr || blockNode->kind != NodeKind::Block) return blockNode;
		auto* blk = static_cast<Block*>(blockNode.ptr());
		wx::List<wx::String> emptyMod;
		for (int i = 0; i < blk->body.count(); i++) {
			if (blk->body[i] != nullptr) {
				predeclareTopLevel(blockScope, blk->body[i], emptyMod, false);
			}
		}
		for (int i = 0; i < blk->body.count(); i++) {
			if (blk->body[i] != nullptr) {
				prepopulateTypeFromStmt(blockScope, blk->body[i]);
			}
		}
		for (int i = 0; i < blk->body.count(); i++) {
			blk->body[i] = visitStmt(blockScope, blk->body[i]);
		}
		return blockNode;
	}

	wx::Ref<Node> visitFuncDecl(Scope* scope, wx::Ref<Node> const& node) {
		auto* fn = static_cast<FuncDecl*>(node.ptr());
		wx::Ref<Scope> fnScope = new Scope(ScopeKind::Function, scope);

		for (int i = 0; i < fn->typeParams.count(); i++) {
			fnScope->define(new SymbolInfo(fn->typeParams[i], SymbolKind::GenericParam, fn->range));
		}

		for (int i = 0; i < fn->params.count(); i++) {
			FuncParam& p = fn->params[i];
			if (p.typeLiteral != nullptr) {
				validateTypeLiteral(fnScope.ptr(), p.typeLiteral);
			}
			if (p.defaultValue != nullptr) {
				p.defaultValue = visitExpr(fnScope.ptr(), p.defaultValue);
			}
			wx::Ref<SymbolInfo> ps = new SymbolInfo(p.name, SymbolKind::Param, p.range);
			if (p.typeLiteral != nullptr) ps->type = p.typeLiteral->type;
			if (!fnScope->define(ps)) {
				wx::String msg("duplicate parameter '");
				msg.append(p.name);
				msg.append("'");
				ctx.error(p.range, msg);
			}
		}

		if (fn->returnType != nullptr) {
			validateTypeLiteral(fnScope.ptr(), fn->returnType);
		}

		// Validate override against base class
		if (fn->isOverride) {
			wx::Ref<SymbolInfo> owner = findOwnerType(scope);
			if (owner == nullptr || owner->declNode == nullptr || owner->declNode->kind != NodeKind::ClassDecl) {
				ctx.error(fn->range, "'override' can only be used inside a class");
			} else {
				auto* cl = static_cast<ClassDecl*>(owner->declNode.ptr());
				wx::Ref<SymbolInfo> baseSym = cl->baseType ? ctx.resolveTypeSymbol(cl->baseType->type, scope) : nullptr;
				wx::Ref<SymbolInfo> baseMethod = baseSym ? ctx.lookupMemberInType(baseSym, fn->name) : nullptr;
				if (baseMethod == nullptr || baseMethod->kind != SymbolKind::Func) {
					wx::String msg("method '");
					msg.append(fn->name);
					msg.append("' does not override any method from base class");
					ctx.error(fn->range, msg);
				} else if (!baseMethod->isOpen) {
					wx::String msg("cannot override non-open method '");
					msg.append(fn->name);
					msg.append("'");
					ctx.error(fn->range, msg);
				}
			}
		}

		if (fn->body != nullptr) {
			int savedLoop = loopDepth;
			loopDepth = 0;
			fn->body = visitBlockBodyWithExistingScope(fnScope.ptr(), fn->body);
			loopDepth = savedLoop;
		}
		return node;
	}

	wx::Ref<Node> visitCreateDecl(Scope* scope, wx::Ref<Node> const& node) {
		auto* cr = static_cast<CreateDecl*>(node.ptr());
		wx::Ref<Scope> crScope = new Scope(ScopeKind::Function, scope);

		for (int i = 0; i < cr->params.count(); i++) {
			FuncParam& p = cr->params[i];
			if (p.typeLiteral != nullptr) {
				validateTypeLiteral(crScope.ptr(), p.typeLiteral);
			}
			if (p.defaultValue != nullptr) {
				p.defaultValue = visitExpr(crScope.ptr(), p.defaultValue);
			}
			wx::Ref<SymbolInfo> ps = new SymbolInfo(p.name, SymbolKind::Param, p.range);
			if (p.typeLiteral != nullptr) ps->type = p.typeLiteral->type;
			if (!crScope->define(ps)) {
				wx::String msg("duplicate parameter '");
				msg.append(p.name);
				msg.append("'");
				ctx.error(p.range, msg);
			}
		}

		if (cr->body != nullptr) {
			int savedLoop = loopDepth;
			loopDepth = 0;
			cr->body = visitBlockBodyWithExistingScope(crScope.ptr(), cr->body);
			loopDepth = savedLoop;
		}
		return node;
	}

	wx::Ref<Node> visitDestroyDecl(Scope* scope, wx::Ref<Node> const& node) {
		auto* ds = static_cast<DestroyDecl*>(node.ptr());
		if (ds->body != nullptr) {
			int savedLoop = loopDepth;
			loopDepth = 0;
			ds->body = visitBlock(scope, ds->body, ScopeKind::Function);
			loopDepth = savedLoop;
		}
		return node;
	}

	wx::Ref<Node> visitPropertyDecl(Scope* scope, wx::Ref<Node> const& node) {
		auto* prop = static_cast<PropertyDecl*>(node.ptr());
		if (prop->typeLiteral != nullptr) {
			validateTypeLiteral(scope, prop->typeLiteral);
		}
		int savedLoop = loopDepth;
		loopDepth = 0;
		if (prop->hasGetter && prop->getterBody != nullptr) {
			prop->getterBody = visitBlock(scope, prop->getterBody, ScopeKind::Function);
		}
		if (prop->hasSetter && prop->setterBody != nullptr) {
			wx::Ref<Scope> setScope = new Scope(ScopeKind::Function, scope);
			wx::Ref<SymbolInfo> valSym = new SymbolInfo("value", SymbolKind::Param, prop->range);
			if (prop->typeLiteral != nullptr) valSym->type = prop->typeLiteral->type;
			setScope->define(valSym);
			prop->setterBody = visitBlockBodyWithExistingScope(setScope.ptr(), prop->setterBody);
		}
		loopDepth = savedLoop;
		return node;
	}

	wx::Ref<Node> visitClassDecl(Scope* scope, wx::Ref<Node> const& node) {
		auto* cl = static_cast<ClassDecl*>(node.ptr());
		wx::Ref<SymbolInfo> sym = scope->lookupLocal(cl->name);
		wx::Ref<Scope> typeScope = sym && sym->memberScope ? sym->memberScope : new Scope(ScopeKind::TypeBody, scope);

		for (int i = 0; i < cl->typeParams.count(); i++) {
			typeScope->define(new SymbolInfo(cl->typeParams[i], SymbolKind::GenericParam, cl->range));
		}

		if (cl->baseType != nullptr) {
			validateTypeLiteral(typeScope.ptr(), cl->baseType);
			wx::Ref<SymbolInfo> baseSym = ctx.resolveTypeSymbol(cl->baseType->type, typeScope.ptr());
			if (baseSym != nullptr) {
				if (baseSym->kind != SymbolKind::Class) {
					wx::String msg("cannot inherit from non-class '");
					msg.append(baseSym->name);
					msg.append("'");
					ctx.error(cl->baseType->range, msg);
				} else if (!baseSym->isOpen) {
					wx::String msg("cannot inherit from non-open class '");
					msg.append(baseSym->name);
					msg.append("'");
					ctx.error(cl->baseType->range, msg);
				} else if (sym != nullptr && ctx.isSubclassOf(baseSym, sym)) {
					ctx.error(cl->baseType->range, "cyclic class inheritance");
				}
			}
		}

		for (int i = 0; i < cl->members.count(); i++) {
			cl->members[i] = visitStmt(typeScope.ptr(), cl->members[i]);
		}
		return node;
	}

	wx::Ref<Node> visitStructDecl(Scope* scope, wx::Ref<Node> const& node) {
		auto* st = static_cast<StructDecl*>(node.ptr());
		wx::Ref<SymbolInfo> sym = scope->lookupLocal(st->name);
		wx::Ref<Scope> typeScope = sym && sym->memberScope ? sym->memberScope : new Scope(ScopeKind::TypeBody, scope);

		for (int i = 0; i < st->typeParams.count(); i++) {
			typeScope->define(new SymbolInfo(st->typeParams[i], SymbolKind::GenericParam, st->range));
		}
		for (int i = 0; i < st->members.count(); i++) {
			st->members[i] = visitStmt(typeScope.ptr(), st->members[i]);
		}
		return node;
	}

	wx::Ref<Node> visitUnionDecl(Scope* scope, wx::Ref<Node> const& node) {
		auto* un = static_cast<UnionDecl*>(node.ptr());
		wx::Ref<SymbolInfo> sym = scope->lookupLocal(un->name);
		wx::Ref<Scope> typeScope = sym && sym->memberScope ? sym->memberScope : new Scope(ScopeKind::TypeBody, scope);
		for (int i = 0; i < un->members.count(); i++) {
			un->members[i] = visitStmt(typeScope.ptr(), un->members[i]);
		}
		return node;
	}

	wx::Ref<Node> visitEnumDecl(Scope* scope, wx::Ref<Node> const& node) {
		auto* en = static_cast<EnumDecl*>(node.ptr());
		for (int i = 0; i < en->members.count(); i++) {
			if (en->members[i].value != nullptr) {
				en->members[i].value = visitExpr(scope, en->members[i].value);
			}
		}
		return node;
	}

	wx::Ref<Node> visitExpr(Scope* scope, wx::Ref<Node> const& expr) {
		if (expr == nullptr) return nullptr;

		switch (expr->kind) {
			case NodeKind::NullLiteral:
			case NodeKind::BoolLiteral:
			case NodeKind::ByteLiteral:
			case NodeKind::IntLiteral:
			case NodeKind::FloatLiteral:
			case NodeKind::StringLiteral:
			case NodeKind::ImplicitMember:
				return expr;

			case NodeKind::TypeLiteral:
				validateTypeLiteral(scope, static_cast<TypeLiteral*>(expr.ptr()));
				return expr;

			case NodeKind::ID:
				return resolveAndDesugarID(scope, static_cast<ID*>(expr.ptr()), expr);

			case NodeKind::StringInterp: {
				auto* interp = static_cast<StringInterp*>(expr.ptr());
				for (int i = 0; i < interp->parts.count(); i++) {
					interp->parts[i] = visitExpr(scope, interp->parts[i]);
				}
				return expr;
			}

			case NodeKind::ListLiteral: {
				auto* list = static_cast<ListLiteral*>(expr.ptr());
				for (int i = 0; i < list->items.count(); i++) {
					list->items[i] = visitExpr(scope, list->items[i]);
				}
				return expr;
			}

			case NodeKind::HashTableLiteral: {
				auto* ht = static_cast<HashTableLiteral*>(expr.ptr());
				for (int i = 0; i < ht->entries.count(); i++) {
					ht->entries[i].key = visitExpr(scope, ht->entries[i].key);
					ht->entries[i].value = visitExpr(scope, ht->entries[i].value);
				}
				return expr;
			}

			case NodeKind::TupleLiteral: {
				auto* tp = static_cast<TupleLiteral*>(expr.ptr());
				for (int i = 0; i < tp->entries.count(); i++) {
					tp->entries[i].value = visitExpr(scope, tp->entries[i].value);
				}
				return expr;
			}

			case NodeKind::ParenExpr: {
				auto* pr = static_cast<ParenExpr*>(expr.ptr());
				pr->expr = visitExpr(scope, pr->expr);
				return expr;
			}

			case NodeKind::ClosureLiteral: {
				auto* cl = static_cast<ClosureLiteral*>(expr.ptr());
				wx::Ref<Scope> clScope = new Scope(ScopeKind::Function, scope);
				for (int i = 0; i < cl->params.count(); i++) {
					if (cl->params[i].typeLiteral != nullptr) {
						validateTypeLiteral(clScope.ptr(), cl->params[i].typeLiteral);
					}
					wx::Ref<SymbolInfo> ps = new SymbolInfo(cl->params[i].name, SymbolKind::Param, cl->params[i].range);
					if (cl->params[i].typeLiteral != nullptr) ps->type = cl->params[i].typeLiteral->type;
					if (!clScope->define(ps)) {
						wx::String msg("duplicate closure parameter '");
						msg.append(cl->params[i].name);
						msg.append("'");
						ctx.error(cl->params[i].range, msg);
					}
				}
				if (cl->returnType != nullptr) {
					validateTypeLiteral(clScope.ptr(), cl->returnType);
				}
				int savedLoop = loopDepth;
				loopDepth = 0;
				if (cl->body != nullptr && cl->body->kind == NodeKind::Block) {
					cl->body = visitBlockBodyWithExistingScope(clScope.ptr(), cl->body);
				} else {
					cl->body = visitExpr(clScope.ptr(), cl->body);
				}
				loopDepth = savedLoop;
				return expr;
			}

			case NodeKind::BinOp: {
				auto* bo = static_cast<BinOp*>(expr.ptr());
				bo->left = visitExpr(scope, bo->left);
				bo->right = visitExpr(scope, bo->right);
				return expr;
			}

			case NodeKind::UnOp: {
				auto* uo = static_cast<UnOp*>(expr.ptr());
				uo->expr = visitExpr(scope, uo->expr);
				return expr;
			}

			case NodeKind::TypeCheck: {
				auto* tc = static_cast<TypeCheck*>(expr.ptr());
				tc->expr = visitExpr(scope, tc->expr);
				if (tc->typeLiteral != nullptr) {
					validateTypeLiteral(scope, tc->typeLiteral);
				}
				return expr;
			}

			case NodeKind::TypeCast: {
				auto* tc = static_cast<TypeCast*>(expr.ptr());
				tc->expr = visitExpr(scope, tc->expr);
				if (tc->typeLiteral != nullptr) {
					validateTypeLiteral(scope, tc->typeLiteral);
				}
				return expr;
			}

			case NodeKind::MemberAccess: {
				auto* ma = static_cast<MemberAccess*>(expr.ptr());
				ma->target = visitExpr(scope, ma->target);
				return expr;
			}

			case NodeKind::GenericArgs: {
				auto* ga = static_cast<GenericArgs*>(expr.ptr());
				ga->target = visitExpr(scope, ga->target);
				for (int i = 0; i < ga->args.count(); i++) {
					validateTypeLiteral(scope, ga->args[i]);
				}
				return expr;
			}

			case NodeKind::Call: {
				auto* call = static_cast<Call*>(expr.ptr());
				call->callee = visitExpr(scope, call->callee);
				for (int i = 0; i < call->args.count(); i++) {
					call->args[i] = visitExpr(scope, call->args[i]);
				}
				return expr;
			}

			case NodeKind::Subscript: {
				auto* sub = static_cast<Subscript*>(expr.ptr());
				sub->target = visitExpr(scope, sub->target);
				sub->index = visitExpr(scope, sub->index);
				return expr;
			}

			case NodeKind::ErrorPropagate: {
				auto* ep = static_cast<ErrorPropagate*>(expr.ptr());
				ep->expr = visitExpr(scope, ep->expr);
				return expr;
			}

			case NodeKind::ErrorOr: {
				auto* eo = static_cast<ErrorOr*>(expr.ptr());
				eo->expr = visitExpr(scope, eo->expr);
				wx::Ref<Scope> handlerScope = new Scope(ScopeKind::Block, scope);
				wx::Ref<SymbolInfo> errVar = new SymbolInfo("error", SymbolKind::Var, eo->range);
				errVar->type = ctx.typeError;
				handlerScope->define(errVar);
				eo->handler = visitBlockBodyWithExistingScope(handlerScope.ptr(), eo->handler);
				return expr;
			}

			case NodeKind::If: {
				auto* ifn = static_cast<If*>(expr.ptr());
				ifn->condition = visitExpr(scope, ifn->condition);
				ifn->thenBranch = visitBranch(scope, ifn->thenBranch);
				if (ifn->elseBranch != nullptr) {
					ifn->elseBranch = visitBranch(scope, ifn->elseBranch);
				}
				return expr;
			}

			case NodeKind::Switch: {
				auto* sw = static_cast<Switch*>(expr.ptr());
				sw->target = visitExpr(scope, sw->target);
				for (int i = 0; i < sw->cases.count(); i++) {
					for (int j = 0; j < sw->cases[i].patterns.count(); j++) {
						sw->cases[i].patterns[j] = visitExpr(scope, sw->cases[i].patterns[j]);
					}
					sw->cases[i].body = visitBranch(scope, sw->cases[i].body);
				}
				return expr;
			}

			default:
				return expr;
		}
	}

	wx::Ref<Node> visitBranch(Scope* scope, wx::Ref<Node> const& branch) {
		if (branch == nullptr) return nullptr;
		if (branch->kind == NodeKind::Block) {
			return visitBlock(scope, branch, ScopeKind::Block);
		}
		return visitExpr(scope, branch);
	}

	wx::Ref<SymbolInfo> findOwnerType(Scope* scope) const {
		Scope* cur = scope;
		while (cur != nullptr) {
			if (cur->ownerType != nullptr) return cur->ownerType;
			cur = cur->parent;
		}
		return nullptr;
	}

	wx::Ref<Node> resolveAndDesugarID(Scope* scope, ID* idNode, wx::Ref<Node> const& origNode) {
		wx::String const& name = idNode->symbol;
		Range r = idNode->range;

		if (name == "self") {
			if (findOwnerType(scope) == nullptr) {
				ctx.error(r, "'self' used outside of a class, struct, or union");
			}
			return origNode;
		}
		if (name == "base") {
			wx::Ref<SymbolInfo> owner = findOwnerType(scope);
			if (owner == nullptr || owner->declNode == nullptr || owner->declNode->kind != NodeKind::ClassDecl ||
				static_cast<ClassDecl*>(owner->declNode.ptr())->baseType == nullptr) {
				ctx.error(r, "'base' used outside of a subclass");
			}
			return origNode;
		}

		// Walk lexical scope chain
		Scope* cur = scope;
		while (cur != nullptr) {
			wx::Ref<SymbolInfo> direct = cur->lookupLocal(name);
			if (direct != nullptr) {
				if (direct->isInitializing) {
					wx::String msg("undeclared identifier '");
					msg.append(name);
					msg.append("'");
					ctx.error(r, msg);
					return origNode;
				}
				if (cur->kind == ScopeKind::TypeBody && cur->ownerType != nullptr) {
					// Desugar implicit member -> `self.<name>` preserving exact Range
					return new MemberAccess(r, new ID(r, "self"), name);
				}
				return origNode;
			}
			if (cur->kind == ScopeKind::TypeBody && cur->ownerType != nullptr) {
				wx::Ref<SymbolInfo> inherited = ctx.lookupMemberInType(cur->ownerType, name);
				if (inherited != nullptr) {
					// Desugar implicit inherited member -> `self.<name>` preserving exact Range
					return new MemberAccess(r, new ID(r, "self"), name);
				}
			}
			cur = cur->parent;
		}

		// Check imported modules for implicit module prefix desugaring
		wx::List<wx::List<wx::String>> matchedPaths;
		for (int i = 0; i < importedScopes.count(); i++) {
			wx::Ref<SymbolInfo> mSym = importedScopes[i]->lookupLocal(name);
			if (mSym != nullptr) {
				matchedPaths.append(importedPaths[i]);
			}
		}

		if (matchedPaths.count() == 1) {
			wx::List<wx::String> const& mp = matchedPaths[0];
			wx::Ref<Node> base = new ID(r, mp[0]);
			for (int i = 1; i < mp.count(); i++) {
				base = new MemberAccess(r, base, mp[i]);
			}
			return new MemberAccess(r, base, name);
		}

		if (matchedPaths.count() > 1) {
			wx::String msg("ambiguous symbol '");
			msg.append(name);
			msg.append("' found in multiple imported modules");
			ctx.error(r, msg);
			return origNode;
		}

		wx::String msg("undeclared identifier '");
		msg.append(name);
		msg.append("'");
		ctx.error(r, msg);
		return origNode;
	}

	void validateTypeLiteral(Scope* scope, wx::Ref<TypeLiteral> const& typeLit) {
		if (typeLit == nullptr || typeLit->type == nullptr) return;
		typeLit->type = validateType(scope, typeLit->type, typeLit->range);
	}

	wx::Ref<Type> validateType(Scope* scope, wx::Ref<Type> const& type, Range range) {
		if (type == nullptr) return nullptr;
		switch (type->kind) {
			case TypeKind::Unit: {
				wx::String const& name = static_cast<UnitType*>(type.ptr())->symbol;
				if (ctx.lookupTypeSymbol(scope, name) != nullptr) {
					return type;
				}
				// Check imported modules for implicit type prefix and rewrite to full module prefix
				wx::List<wx::List<wx::String>> matchedPaths;
				for (int i = 0; i < importedScopes.count(); i++) {
					if (importedScopes[i]->lookupLocal(name) != nullptr) {
						matchedPaths.append(importedPaths[i]);
					}
				}
				if (matchedPaths.count() == 1) {
					return ctx.makeModuleMemberType(matchedPaths[0], name);
				}
				if (matchedPaths.count() > 1) {
					wx::String msg("ambiguous type '");
					msg.append(name);
					msg.append("'");
					ctx.error(range, msg);
					return type;
				}
				wx::String msg("undeclared type '");
				msg.append(name);
				msg.append("'");
				ctx.error(range, msg);
				return type;
			}
			case TypeKind::Member: {
				auto* mt = static_cast<MemberType*>(type.ptr());
				wx::Ref<Type> base = validateType(scope, mt->base, range);
				wx::Ref<Type> updated = (base.ptr() == mt->base.ptr()) ? type : wx::Ref<Type>(new MemberType(base, mt->member));
				wx::Ref<SymbolInfo> baseSym = ctx.resolveTypeSymbol(base, scope);
				if (baseSym == nullptr || baseSym->memberScope == nullptr || baseSym->memberScope->lookupLocal(mt->member) == nullptr) {
					wx::String msg("undeclared member type '");
					msg.append(mt->member);
					msg.append("'");
					ctx.error(range, msg);
				}
				return updated;
			}
			case TypeKind::Generic: {
				auto* gt = static_cast<GenericType*>(type.ptr());
				wx::Ref<Type> base = validateType(scope, gt->base, range);
				wx::List<wx::Ref<Type>> args;
				for (int i = 0; i < gt->args.count(); i++) {
					args.append(validateType(scope, gt->args[i], range));
				}
				return new GenericType(base, args);
			}
			case TypeKind::Optional:
				return new OptionalType(validateType(scope, static_cast<OptionalType*>(type.ptr())->inner, range));
			case TypeKind::Error: {
				auto* et = static_cast<ErrorType*>(type.ptr());
				return new ErrorType(et->inner ? validateType(scope, et->inner, range) : nullptr);
			}
			case TypeKind::Array:
				return new ArrayType(validateType(scope, static_cast<ArrayType*>(type.ptr())->element, range));
			case TypeKind::HashTable: {
				auto* ht = static_cast<HashTableType*>(type.ptr());
				return new HashTableType(validateType(scope, ht->key, range), validateType(scope, ht->value, range));
			}
			case TypeKind::Paren:
				return new ParenType(validateType(scope, static_cast<ParenType*>(type.ptr())->inner, range));
			case TypeKind::Tuple: {
				auto* tt = static_cast<TupleType*>(type.ptr());
				wx::List<TupleTypeElement> els;
				for (int i = 0; i < tt->elements.count(); i++) {
					TupleTypeElement el = tt->elements[i];
					el.type = validateType(scope, el.type, range);
					if (el.defaultValue != nullptr) {
						el.defaultValue = visitExpr(scope, el.defaultValue);
					}
					els.append(el);
				}
				return new TupleType(els);
			}
			case TypeKind::Closure: {
				auto* ct = static_cast<ClosureType*>(type.ptr());
				wx::List<wx::Ref<Type>> ps;
				for (int i = 0; i < ct->params.count(); i++) {
					ps.append(validateType(scope, ct->params[i], range));
				}
				return new ClosureType(ps, validateType(scope, ct->returnType, range));
			}
			default:
				return type;
		}
	}

	wx::Ref<Node> cloneExpr(wx::Ref<Node> const& node) {
		if (node == nullptr) return nullptr;
		switch (node->kind) {
			case NodeKind::ID:
				return new ID(node->range, static_cast<ID*>(node.ptr())->symbol);
			case NodeKind::MemberAccess: {
				auto* ma = static_cast<MemberAccess*>(node.ptr());
				return new MemberAccess(ma->range, cloneExpr(ma->target), ma->member);
			}
			case NodeKind::Subscript: {
				auto* sub = static_cast<Subscript*>(node.ptr());
				return new Subscript(sub->range, cloneExpr(sub->target), cloneExpr(sub->index));
			}
			case NodeKind::ParenExpr: {
				auto* pr = static_cast<ParenExpr*>(node.ptr());
				return new ParenExpr(pr->range, cloneExpr(pr->expr));
			}
			case NodeKind::IntLiteral:
				return new IntLiteral(node->range, static_cast<IntLiteral*>(node.ptr())->value);
			default:
				return node;
		}
	}
};

void PassResolve::predeclareModuleFiles(
	wx::Ref<Scope> const& targetScope,
	wx::List<wx::String> const& modPath,
	wx::List<wx::Ref<Node>> const& roots,
	wx::List<wx::String> const& filePaths
) {
	ResolveImpl impl(ctx);
	impl.predeclareFiles(targetScope, modPath, roots, filePaths);
}

void PassResolve::resolveModuleFiles(
	wx::Ref<Scope> const& targetScope,
	wx::List<wx::Ref<Node>> const& roots,
	wx::List<wx::String> const& filePaths
) {
	ResolveImpl impl(ctx);
	impl.resolveFiles(targetScope, roots, filePaths);
}

void PassResolve::registerModuleRoot(wx::Ref<Scope> const& modScope, wx::List<wx::String> const& modPath, wx::Ref<Node> const& root) {
	ResolveImpl impl(ctx);
	wx::List<wx::Ref<Node>> roots;
	roots.append(root);
	wx::List<wx::String> paths;
	impl.predeclareFiles(modScope, modPath, roots, paths);
}

wx::Ref<Node> PassResolve::run(wx::Ref<Node> const& root) {
	ResolveImpl impl(ctx);
	return impl.run(root);
}
