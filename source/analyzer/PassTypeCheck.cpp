#include "analyzer/PassTypeCheck.hpp"
#include "parser/TypeWriter.hpp"
#include <cstdio>

struct NarrowFact {
	wx::String path;
	wx::Ref<Type> type;
};

struct TypeCheckImpl {
	AnalyzerContext& ctx;

	wx::Ref<SymbolInfo> currentOwnerType;
	wx::Ref<Type> currentReturnType;
	bool currentCanThrow = true; // Top-level script permits error propagation
	bool inFunction = false;
	wx::List<NarrowFact> narrowStack;
	wx::List<wx::Ref<Type>> collectedReturnTypes;

	wx::HashTable<wx::String, wx::Ref<SymbolInfo>> materializedTypes;
	wx::HashTable<wx::String, wx::Ref<Type>> materializedFuncs;
	wx::List<wx::Ref<Node>> materializedTopDecls;
	wx::HashTable<wx::String, bool> checkedTopDecls;
	wx::HashTable<wx::String, bool> checkingTopDecls;

	static wx::String ptrKey(void const* p) {
		char buf[64];
		snprintf(buf, sizeof(buf), "%p", p);
		return wx::String(buf);
	}

	TypeCheckImpl(AnalyzerContext& ctx): ctx{ctx} {
	}

	void populateSignatures(Scope* scope, wx::Ref<Node> const& root) {
		if (root == nullptr || root->kind != NodeKind::Source) return;
		auto* src = static_cast<Source*>(root.ptr());
		for (int i = 0; i < src->body.count(); i++) {
			populateDeclSignature(scope, src->body[i]);
		}
	}

	void populateSignaturesForFiles(Scope* scope, wx::List<wx::Ref<Node>> const& roots) {
		for (int i = 0; i < roots.count(); i++) {
			populateSignatures(scope, roots[i]);
		}
	}

	void populateDeclSignature(Scope* scope, wx::Ref<Node> const& stmt) {
		if (stmt == nullptr) return;
		if (stmt->kind == NodeKind::ForeignDecl) {
			auto* fg = static_cast<ForeignDecl*>(stmt.ptr());
			Scope* fScope = (scope == ctx.rootScope.ptr()) ? ctx.foreignScope.ptr() : scope;
			for (int i = 0; i < fg->body.count(); i++) {
				populateDeclSignature(fScope, fg->body[i]);
			}
			return;
		}
		if (stmt->kind == NodeKind::FuncDecl) {
			auto* fn = static_cast<FuncDecl*>(stmt.ptr());
			wx::Ref<SymbolInfo> sym = scope->lookupLocal(fn->name);
			if (sym != nullptr) {
				wx::Ref<Scope> sigScope = new Scope(ScopeKind::Function, scope);
				for (int i = 0; i < fn->typeParams.count(); i++) {
					wx::Ref<SymbolInfo> gp = new SymbolInfo(fn->typeParams[i], SymbolKind::GenericParam, fn->range);
					gp->type = new UnitType(fn->typeParams[i]);
					sigScope->define(gp);
				}
				sym->type = buildFuncType(sigScope.ptr(), fn);
			}
			return;
		}
		if (stmt->kind == NodeKind::TypeAliasDecl) {
			auto* ta = static_cast<TypeAliasDecl*>(stmt.ptr());
			wx::Ref<SymbolInfo> sym = scope->lookupLocal(ta->name);
			if (sym != nullptr && ta->typeLiteral != nullptr) {
				if (ta->typeParams.isEmpty()) {
					sym->type = ctx.canonicalizeType(ta->typeLiteral->type, scope);
				} else {
					sym->type = ta->typeLiteral->type;
				}
			}
			return;
		}
		if (stmt->kind == NodeKind::Decl) {
			auto* dl = static_cast<Decl*>(stmt.ptr());
			wx::Ref<SymbolInfo> sym = scope->lookupLocal(dl->symbol);
			if (sym != nullptr && dl->typeLiteral != nullptr) {
				sym->type = ctx.canonicalizeType(dl->typeLiteral->type, scope);
			}
			return;
		}
		if (stmt->kind == NodeKind::ClassDecl || stmt->kind == NodeKind::StructDecl || stmt->kind == NodeKind::UnionDecl) {
			wx::String name;
			wx::List<wx::Ref<Node>>* members = nullptr;
			if (stmt->kind == NodeKind::ClassDecl) {
				name = static_cast<ClassDecl*>(stmt.ptr())->name;
				members = &static_cast<ClassDecl*>(stmt.ptr())->members;
			} else if (stmt->kind == NodeKind::StructDecl) {
				name = static_cast<StructDecl*>(stmt.ptr())->name;
				members = &static_cast<StructDecl*>(stmt.ptr())->members;
			} else {
				name = static_cast<UnionDecl*>(stmt.ptr())->name;
				members = &static_cast<UnionDecl*>(stmt.ptr())->members;
			}
			wx::Ref<SymbolInfo> typeSym = scope->lookupLocal(name);
			if (typeSym != nullptr && typeSym->memberScope != nullptr && members != nullptr) {
				for (int i = 0; i < members->count(); i++) {
					wx::Ref<Node> m = (*members)[i];
					if (m == nullptr) continue;
					if (m->kind == NodeKind::FuncDecl) {
						auto* fn = static_cast<FuncDecl*>(m.ptr());
						wx::Ref<SymbolInfo> ms = typeSym->memberScope->lookupLocal(fn->name);
						if (ms != nullptr) {
							wx::Ref<Scope> sigScope = new Scope(ScopeKind::Function, typeSym->memberScope.ptr());
							for (int p = 0; p < fn->typeParams.count(); p++) {
								wx::Ref<SymbolInfo> gp = new SymbolInfo(fn->typeParams[p], SymbolKind::GenericParam, fn->range);
								gp->type = new UnitType(fn->typeParams[p]);
								sigScope->define(gp);
							}
							ms->type = buildFuncType(sigScope.ptr(), fn);
						}
					} else if (m->kind == NodeKind::Decl) {
						auto* dl = static_cast<Decl*>(m.ptr());
						wx::Ref<SymbolInfo> ms = typeSym->memberScope->lookupLocal(dl->symbol);
						if (ms != nullptr && dl->typeLiteral != nullptr) {
							ms->type = ctx.canonicalizeType(dl->typeLiteral->type, typeSym->memberScope.ptr());
						}
					} else if (m->kind == NodeKind::PropertyDecl) {
						auto* prop = static_cast<PropertyDecl*>(m.ptr());
						wx::Ref<SymbolInfo> ms = typeSym->memberScope->lookupLocal(prop->symbol);
						if (ms != nullptr && prop->typeLiteral != nullptr) {
							ms->type = ctx.canonicalizeType(prop->typeLiteral->type, typeSym->memberScope.ptr());
						}
					}
				}
			}
		}
	}

	wx::Ref<Type> buildFuncType(Scope* scope, FuncDecl* fn) {
		wx::List<wx::Ref<Type>> paramTypes;
		for (int i = 0; i < fn->params.count(); i++) {
			wx::Ref<Type> pt = fn->params[i].typeLiteral ? ctx.canonicalizeType(fn->params[i].typeLiteral->type, scope) : ctx.typeUnknown;
			paramTypes.append(pt);
		}
		wx::Ref<Type> retType = ctx.typeVoid;
		if (fn->returnType != nullptr && fn->returnType->type != nullptr) {
			retType = ctx.canonicalizeType(fn->returnType->type, scope);
			if (fn->canThrow && retType->kind != TypeKind::Error) {
				retType = new ErrorType(retType);
			}
		} else if (fn->canThrow) {
			retType = new ErrorType(nullptr);
		}
		return new ClosureType(paramTypes, retType);
	}

	void checkFiles(Scope* scope, wx::List<wx::Ref<Node>> const& roots, wx::List<wx::String> const& filePaths) {
		wx::String savedPath = ctx.currentFilePath;

		// Phase 1: TypeAliasDecl, EnumDecl, ForeignDecl, and top-level Decl across all files
		for (int f = 0; f < roots.count(); f++) {
			wx::Ref<Node> root = roots[f];
			if (root == nullptr || root->kind != NodeKind::Source) continue;
			ctx.currentFilePath = (f < filePaths.count()) ? filePaths[f] : wx::String("");
			auto* src = static_cast<Source*>(root.ptr());
			for (int i = 0; i < src->body.count(); i++) {
				wx::Ref<Node> s = src->body[i];
				if (s == nullptr) continue;
				if (s->kind == NodeKind::TypeAliasDecl || s->kind == NodeKind::EnumDecl ||
					s->kind == NodeKind::ForeignDecl || s->kind == NodeKind::Decl) {
					src->body[i] = checkStmt(scope, s);
				}
			}
		}

		// Phase 2: ClassDecl, StructDecl, UnionDecl, FuncDecl across all files (generic defs skipped)
		for (int f = 0; f < roots.count(); f++) {
			wx::Ref<Node> root = roots[f];
			if (root == nullptr || root->kind != NodeKind::Source) continue;
			ctx.currentFilePath = (f < filePaths.count()) ? filePaths[f] : wx::String("");
			auto* src = static_cast<Source*>(root.ptr());
			for (int i = 0; i < src->body.count(); i++) {
				wx::Ref<Node> s = src->body[i];
				if (s == nullptr) continue;
				if (s->kind == NodeKind::ClassDecl || s->kind == NodeKind::StructDecl ||
					s->kind == NodeKind::UnionDecl || s->kind == NodeKind::FuncDecl) {
					src->body[i] = checkStmt(scope, s);
				}
			}
		}

		// Phase 3: Remaining top-level statements in source order
		for (int f = 0; f < roots.count(); f++) {
			wx::Ref<Node> root = roots[f];
			if (root == nullptr || root->kind != NodeKind::Source) continue;
			ctx.currentFilePath = (f < filePaths.count()) ? filePaths[f] : wx::String("");
			auto* src = static_cast<Source*>(root.ptr());
			for (int i = 0; i < src->body.count(); i++) {
				wx::Ref<Node> s = src->body[i];
				if (s == nullptr) continue;
				if (s->kind != NodeKind::TypeAliasDecl && s->kind != NodeKind::EnumDecl &&
					s->kind != NodeKind::ForeignDecl && s->kind != NodeKind::Decl &&
					s->kind != NodeKind::ClassDecl && s->kind != NodeKind::StructDecl &&
					s->kind != NodeKind::UnionDecl && s->kind != NodeKind::FuncDecl) {
					src->body[i] = checkStmt(scope, s);
				}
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

		populateSignaturesForFiles(ctx.rootScope.ptr(), roots);
		checkFiles(ctx.rootScope.ptr(), roots, paths);
		return root;
	}

	wx::Ref<Node> checkStmt(Scope* scope, wx::Ref<Node> const& stmt) {
		if (stmt == nullptr) return nullptr;

		switch (stmt->kind) {
			case NodeKind::Import:
			case NodeKind::Break:
			case NodeKind::Continue:
				return stmt;

			case NodeKind::TypeAliasDecl: {
				auto* ta = static_cast<TypeAliasDecl*>(stmt.ptr());
				if (!ta->typeParams.isEmpty()) {
					return stmt; // Skip generic typealias definition
				}
				if (ta->typeLiteral != nullptr) {
					ensureMaterializedType(scope, ta->typeLiteral->type, ta->typeLiteral->range);
					checkTypeDefaults(scope, ta->typeLiteral->type);
				}
				return stmt;
			}

			case NodeKind::Block:
				return checkBlock(scope, stmt, ScopeKind::Block);

			case NodeKind::Decl: {
				wx::String declKey = ptrKey(stmt.ptr());
				if ((scope->kind == ScopeKind::Global || scope->kind == ScopeKind::Module) &&
					checkedTopDecls.has(declKey)) {
					return stmt;
				}
				if (checkingTopDecls.has(declKey)) {
					return stmt;
				}
				checkingTopDecls.set(declKey, true);

				auto* dl = static_cast<Decl*>(stmt.ptr());
				wx::Ref<Type> declaredType;
				if (dl->typeLiteral != nullptr && dl->typeLiteral->type != nullptr) {
					declaredType = ctx.canonicalizeType(dl->typeLiteral->type, scope);
					dl->typeLiteral->type = declaredType;
					ensureMaterializedType(scope, declaredType, dl->typeLiteral->range);
				}
				if (dl->value != nullptr) {
					dl->value = checkExpr(scope, dl->value, declaredType);
					wx::Ref<Type> valType = dl->value->type;
					if (declaredType != nullptr) {
						if (!ctx.isAssignable(declaredType, valType, dl->value)) {
							reportTypeMismatch(dl->value->range, declaredType, valType);
						}
					} else {
						if (ctx.isVoidType(valType)) {
							ctx.error(dl->range, "cannot infer variable type from Void expression");
							declaredType = ctx.typeUnknown;
						} else {
							declaredType = valType;
						}
					}
				}
				if (declaredType == nullptr) declaredType = ctx.typeUnknown;
				dl->type = declaredType;

				if (scope->kind == ScopeKind::TypeBody) {
					wx::Ref<SymbolInfo> ms = scope->lookupLocal(dl->symbol);
					if (ms != nullptr) ms->type = declaredType;
				} else {
					wx::Ref<SymbolInfo> existing = scope->lookupLocal(dl->symbol);
					if (existing != nullptr) {
						existing->type = declaredType;
					} else {
						wx::Ref<SymbolInfo> vs = new SymbolInfo(dl->symbol, SymbolKind::Var, dl->range);
						vs->declNode = stmt;
						vs->declScope = scope;
						vs->type = declaredType;
						scope->define(vs);
					}
				}

				checkingTopDecls.remove(declKey);
				if (scope->kind == ScopeKind::Global || scope->kind == ScopeKind::Module) {
					checkedTopDecls.set(declKey, true);
				}
				return stmt;
			}

			case NodeKind::Assign:
				return checkAssign(scope, static_cast<Assign*>(stmt.ptr()), stmt);

			case NodeKind::Return: {
				auto* ret = static_cast<Return*>(stmt.ptr());
				if (!inFunction) {
					if (ret->value != nullptr) {
						ret->value = checkExpr(scope, ret->value);
					}
					return stmt;
				}
				if (ret->value == nullptr) {
					if (currentReturnType != nullptr && !ctx.isVoidType(currentReturnType) && !ctx.isErrorType(currentReturnType)) {
						reportTypeMismatch(ret->range, currentReturnType, ctx.typeVoid);
					}
					return stmt;
				}
				ret->value = checkExpr(scope, ret->value, currentReturnType);
				if (currentReturnType != nullptr) {
					if (!ctx.isAssignable(currentReturnType, ret->value->type, ret->value)) {
						reportTypeMismatch(ret->value->range, currentReturnType, ret->value->type);
					}
				} else {
					collectedReturnTypes.append(ret->value->type);
				}
				return stmt;
			}

			case NodeKind::While: {
				auto* wh = static_cast<While*>(stmt.ptr());
				wh->condition = checkExpr(scope, wh->condition, ctx.typeBool);
				if (!ctx.isAssignable(ctx.typeBool, wh->condition->type, wh->condition)) {
					reportTypeMismatch(wh->condition->range, ctx.typeBool, wh->condition->type);
				}
				wx::List<NarrowFact> thenFacts;
				wx::List<NarrowFact> elseFacts;
				extractNarrowFacts(wh->condition, thenFacts, elseFacts);
				int savedNarrowCount = narrowStack.count();
				for (int i = 0; i < thenFacts.count(); i++) narrowStack.append(thenFacts[i]);
				wh->body = checkBlock(scope, wh->body, ScopeKind::Loop);
				while (narrowStack.count() > savedNarrowCount) narrowStack.removeLast();
				return stmt;
			}

			case NodeKind::For: {
				auto* fr = static_cast<For*>(stmt.ptr());
				fr->iterable = checkExpr(scope, fr->iterable);
				wx::Ref<Type> elemType = ctx.typeUnknown;
				wx::Ref<Type> it = ctx.canonicalizeType(fr->iterable->type, scope);
				if (it != nullptr) {
					if (it->kind == TypeKind::Array) {
						elemType = static_cast<ArrayType*>(it.ptr())->element;
					} else if (it->kind == TypeKind::Generic) {
						auto* gt = static_cast<GenericType*>(it.ptr());
						if (gt->args.count() >= 1) elemType = gt->args[0];
					}
				}
				wx::Ref<Scope> loopScope = new Scope(ScopeKind::Loop, scope);
				wx::Ref<SymbolInfo> lv = new SymbolInfo(fr->varName, SymbolKind::Var, fr->range);
				lv->type = elemType;
				loopScope->define(lv);
				fr->body = checkBlockWithScope(loopScope.ptr(), fr->body);
				return stmt;
			}

			case NodeKind::FuncDecl:
				return checkFuncDecl(scope, stmt);

			case NodeKind::CreateDecl:
				return checkCreateDecl(scope, stmt);

			case NodeKind::DestroyDecl:
				return checkDestroyDecl(scope, stmt);

			case NodeKind::PropertyDecl:
				return checkPropertyDecl(scope, stmt);

			case NodeKind::ClassDecl:
				return checkClassDecl(scope, stmt);

			case NodeKind::StructDecl:
				return checkStructDecl(scope, stmt);

			case NodeKind::UnionDecl:
				return checkUnionDecl(scope, stmt);

			case NodeKind::EnumDecl: {
				auto* en = static_cast<EnumDecl*>(stmt.ptr());
				for (int i = 0; i < en->members.count(); i++) {
					if (en->members[i].value != nullptr) {
						en->members[i].value = checkExpr(scope, en->members[i].value, ctx.typeInt);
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
						wx::Ref<Type> dt = dl->typeLiteral ? ctx.canonicalizeType(dl->typeLiteral->type, fScope) : ctx.typeUnknown;
						dl->type = dt;
					} else {
						fg->body[i] = checkStmt(fScope, fg->body[i]);
					}
				}
				return stmt;
			}

			default:
				return checkExpr(scope, stmt);
		}
	}

	wx::Ref<Node> checkAssign(Scope* scope, Assign* asgn, wx::Ref<Node> const& origNode) {
		wx::Ref<SymbolInfo> targetProp = resolveMemberPropertySymbol(scope, asgn->target);
		if (targetProp != nullptr && targetProp->declNode != nullptr && targetProp->declNode->kind == NodeKind::PropertyDecl) {
			auto* prop = static_cast<PropertyDecl*>(targetProp->declNode.ptr());
			asgn->target = checkExpr(scope, asgn->target);
			wx::Ref<Type> propType = asgn->target->type ? asgn->target->type : (targetProp->type ? targetProp->type : ctx.typeUnknown);

			if (!prop->hasSetter) {
				ctx.error(asgn->range, "cannot assign to read-only property");
			} else if (prop->setterCanThrow) {
				if (asgn->value != nullptr && asgn->value->kind == NodeKind::ErrorPropagate) {
					auto* ep = static_cast<ErrorPropagate*>(asgn->value.ptr());
					ep->expr = checkExpr(scope, ep->expr, propType);
					if (ctx.isErrorType(ep->expr->type)) {
						ctx.error(ep->range, "setter value cannot also throw on the same line as setter error propagation");
					} else if (!ctx.isAssignable(propType, ep->expr->type, ep->expr)) {
						reportTypeMismatch(ep->expr->range, propType, ep->expr->type);
					}
					if (!currentCanThrow) {
						ctx.error(ep->range, "error propagation '!' used in non-throwing function");
					}
					asgn->value->type = ep->expr->type;
					return origNode;
				}
				if (asgn->value != nullptr && asgn->value->kind == NodeKind::ErrorOr) {
					auto* eo = static_cast<ErrorOr*>(asgn->value.ptr());
					eo->expr = checkExpr(scope, eo->expr, propType);
					if (ctx.isErrorType(eo->expr->type)) {
						ctx.error(eo->range, "setter value cannot also throw on the same line as setter error handling");
					} else if (!ctx.isAssignable(propType, eo->expr->type, eo->expr)) {
						reportTypeMismatch(eo->expr->range, propType, eo->expr->type);
					}
					checkErrorOrHandler(scope, eo->handler);
					asgn->value->type = eo->expr->type;
					return origNode;
				}
				ctx.error(asgn->range, "assignment to throwing property must handle error with '!' or 'or'");
			}
		} else {
			wx::Ref<SymbolInfo> idSym;
			if (asgn->target != nullptr && asgn->target->kind == NodeKind::ID) {
				idSym = ctx.lookupSymbol(scope, static_cast<ID*>(asgn->target.ptr())->symbol);
			}
			asgn->target = checkExpr(scope, asgn->target);
			if (idSym != nullptr && idSym->type != nullptr) {
				asgn->target->type = ctx.canonicalizeType(idSym->type, idSym->declScope ? idSym->declScope : scope);
			}
		}

		if (!isLValue(asgn->target)) {
			ctx.error(asgn->target->range, "expression is not assignable");
		}
		asgn->value = checkExpr(scope, asgn->value, asgn->target->type);
		if (!ctx.isAssignable(asgn->target->type, asgn->value->type, asgn->value)) {
			reportTypeMismatch(asgn->value->range, asgn->target->type, asgn->value->type);
		}
		asgn->type = asgn->target->type;
		return origNode;
	}

	bool isLValue(wx::Ref<Node> const& node) const {
		if (node == nullptr) return false;
		return node->kind == NodeKind::ID || node->kind == NodeKind::MemberAccess || node->kind == NodeKind::Subscript;
	}

	wx::Ref<SymbolInfo> resolveMemberPropertySymbol(Scope* scope, wx::Ref<Node> const& node) {
		if (node == nullptr || node->kind != NodeKind::MemberAccess) return nullptr;
		auto* ma = static_cast<MemberAccess*>(node.ptr());
		wx::Ref<Node> checkedTarget = checkExpr(scope, ma->target);
		wx::Ref<SymbolInfo> typeSym = ctx.resolveTypeSymbol(checkedTarget->type, scope);
		if (typeSym != nullptr) {
			return ctx.lookupMemberInType(typeSym, ma->member);
		}
		return nullptr;
	}

	wx::Ref<Node> checkBlock(Scope* parentScope, wx::Ref<Node> const& blockNode, ScopeKind kind) {
		if (blockNode == nullptr || blockNode->kind != NodeKind::Block) {
			return checkStmt(parentScope, blockNode);
		}
		wx::Ref<Scope> blockScope = new Scope(kind, parentScope);
		return checkBlockWithScope(blockScope.ptr(), blockNode);
	}

	wx::Ref<Node> checkBlockWithScope(Scope* blockScope, wx::Ref<Node> const& blockNode) {
		if (blockNode == nullptr || blockNode->kind != NodeKind::Block) return blockNode;
		auto* blk = static_cast<Block*>(blockNode.ptr());
		for (int i = 0; i < blk->body.count(); i++) {
			populateDeclSignature(blockScope, blk->body[i]);
		}
		int savedNarrowCount = narrowStack.count();
		for (int i = 0; i < blk->body.count(); i++) {
			blk->body[i] = checkStmt(blockScope, blk->body[i]);
			wx::Ref<Node> st = blk->body[i];
			if (st != nullptr && st->kind == NodeKind::If) {
				auto* ifn = static_cast<If*>(st.ptr());
				wx::List<NarrowFact> thenFacts;
				wx::List<NarrowFact> elseFacts;
				extractNarrowFacts(ifn->condition, thenFacts, elseFacts);
				if (ifn->elseBranch == nullptr && branchAlwaysExits(ifn->thenBranch)) {
					for (int n = 0; n < elseFacts.count(); n++) narrowStack.append(elseFacts[n]);
				} else if (ifn->elseBranch != nullptr) {
					bool tExits = branchAlwaysExits(ifn->thenBranch);
					bool eExits = branchAlwaysExits(ifn->elseBranch);
					if (tExits && !eExits) {
						for (int n = 0; n < elseFacts.count(); n++) narrowStack.append(elseFacts[n]);
					} else if (eExits && !tExits) {
						for (int n = 0; n < thenFacts.count(); n++) narrowStack.append(thenFacts[n]);
					}
				}
			} else if (st != nullptr && st->kind == NodeKind::Assign) {
				auto* as = static_cast<Assign*>(st.ptr());
				wx::String path = buildAccessPath(as->target);
				if (!path.isEmpty() && as->value != nullptr &&
					(as->value->kind == NodeKind::NullLiteral || ctx.isOptionalType(as->value->type))) {
					wx::String prefix = path;
					prefix.append(".");
					for (int n = narrowStack.count() - 1; n >= savedNarrowCount; n--) {
						if (narrowStack[n].path == path || narrowStack[n].path.startsWith(prefix)) {
							narrowStack.remove(n);
						}
					}
				}
			}
		}
		while (narrowStack.count() > savedNarrowCount) narrowStack.removeLast();
		return blockNode;
	}

	wx::Ref<Node> checkFuncDecl(Scope* scope, wx::Ref<Node> const& node) {
		auto* fn = static_cast<FuncDecl*>(node.ptr());
		wx::Ref<Scope> fnScope = new Scope(ScopeKind::Function, scope);

		for (int i = 0; i < fn->typeParams.count(); i++) {
			wx::Ref<SymbolInfo> gp = new SymbolInfo(fn->typeParams[i], SymbolKind::GenericParam, fn->range);
			gp->type = new UnitType(fn->typeParams[i]);
			fnScope->define(gp);
		}

		// Skip typechecking generic function definitions; they are checked on materialized instantiations
		if (!fn->typeParams.isEmpty()) {
			fn->type = buildFuncType(fnScope.ptr(), fn);
			return node;
		}

		for (int i = 0; i < fn->params.count(); i++) {
			FuncParam& p = fn->params[i];
			wx::Ref<Type> pt = p.typeLiteral ? ctx.canonicalizeType(p.typeLiteral->type, fnScope.ptr()) : ctx.typeUnknown;
			if (p.typeLiteral != nullptr) {
				p.typeLiteral->type = pt;
				ensureMaterializedType(fnScope.ptr(), pt, p.typeLiteral->range);
			}
			if (p.defaultValue != nullptr) {
				p.defaultValue = checkExpr(fnScope.ptr(), p.defaultValue, pt);
				if (!ctx.isAssignable(pt, p.defaultValue->type, p.defaultValue)) {
					reportTypeMismatch(p.defaultValue->range, pt, p.defaultValue->type);
				}
			}
			wx::Ref<SymbolInfo> ps = new SymbolInfo(p.name, SymbolKind::Param, p.range);
			ps->type = pt;
			fnScope->define(ps);
		}

		if (fn->returnType != nullptr) {
			fn->returnType->type = ctx.canonicalizeType(fn->returnType->type, fnScope.ptr());
			ensureMaterializedType(fnScope.ptr(), fn->returnType->type, fn->returnType->range);
		}

		wx::Ref<Type> fnType = buildFuncType(fnScope.ptr(), fn);
		fn->type = fnType;

		if (fn->body != nullptr) {
			wx::Ref<Type> savedRet = currentReturnType;
			bool savedThrow = currentCanThrow;
			bool savedInFn = inFunction;

			currentReturnType = static_cast<ClosureType*>(fnType.ptr())->returnType;
			currentCanThrow = fn->canThrow;
			inFunction = true;
			fn->body = checkBlockWithScope(fnScope.ptr(), fn->body);

			currentReturnType = savedRet;
			currentCanThrow = savedThrow;
			inFunction = savedInFn;
		}
		return node;
	}

	wx::Ref<Node> checkCreateDecl(Scope* scope, wx::Ref<Node> const& node) {
		auto* cr = static_cast<CreateDecl*>(node.ptr());
		wx::Ref<Scope> crScope = new Scope(ScopeKind::Function, scope);
		for (int i = 0; i < cr->params.count(); i++) {
			FuncParam& p = cr->params[i];
			wx::Ref<Type> pt = p.typeLiteral ? ctx.canonicalizeType(p.typeLiteral->type, crScope.ptr()) : ctx.typeUnknown;
			if (p.typeLiteral != nullptr) {
				p.typeLiteral->type = pt;
				ensureMaterializedType(crScope.ptr(), pt, p.typeLiteral->range);
			}
			if (p.defaultValue != nullptr) {
				p.defaultValue = checkExpr(crScope.ptr(), p.defaultValue, pt);
			}
			wx::Ref<SymbolInfo> ps = new SymbolInfo(p.name, SymbolKind::Param, p.range);
			ps->type = pt;
			crScope->define(ps);
		}

		if (cr->body != nullptr) {
			wx::Ref<Type> savedRet = currentReturnType;
			bool savedThrow = currentCanThrow;
			bool savedInFn = inFunction;

			currentReturnType = cr->canThrow ? wx::Ref<Type>(new ErrorType(nullptr)) : ctx.typeVoid;
			currentCanThrow = cr->canThrow;
			inFunction = true;
			cr->body = checkBlockWithScope(crScope.ptr(), cr->body);

			currentReturnType = savedRet;
			currentCanThrow = savedThrow;
			inFunction = savedInFn;
		}
		return node;
	}

	wx::Ref<Node> checkDestroyDecl(Scope* scope, wx::Ref<Node> const& node) {
		auto* ds = static_cast<DestroyDecl*>(node.ptr());
		if (ds->body != nullptr) {
			wx::Ref<Type> savedRet = currentReturnType;
			bool savedThrow = currentCanThrow;
			bool savedInFn = inFunction;

			currentReturnType = ctx.typeVoid;
			currentCanThrow = false;
			inFunction = true;
			ds->body = checkBlock(scope, ds->body, ScopeKind::Function);

			currentReturnType = savedRet;
			currentCanThrow = savedThrow;
			inFunction = savedInFn;
		}
		return node;
	}

	wx::Ref<Node> checkPropertyDecl(Scope* scope, wx::Ref<Node> const& node) {
		auto* prop = static_cast<PropertyDecl*>(node.ptr());
		wx::Ref<Type> propType = prop->typeLiteral ? ctx.canonicalizeType(prop->typeLiteral->type, scope) : ctx.typeUnknown;
		if (prop->typeLiteral != nullptr) {
			prop->typeLiteral->type = propType;
			ensureMaterializedType(scope, propType, prop->typeLiteral->range);
		}
		prop->type = propType;

		wx::Ref<Type> savedRet = currentReturnType;
		bool savedThrow = currentCanThrow;
		bool savedInFn = inFunction;
		inFunction = true;

		if (prop->hasGetter && prop->getterBody != nullptr) {
			currentReturnType = prop->getterCanThrow ? wx::Ref<Type>(new ErrorType(propType)) : propType;
			currentCanThrow = prop->getterCanThrow;
			prop->getterBody = checkBlock(scope, prop->getterBody, ScopeKind::Function);
		}
		if (prop->hasSetter && prop->setterBody != nullptr) {
			wx::Ref<Scope> setScope = new Scope(ScopeKind::Function, scope);
			wx::Ref<SymbolInfo> valSym = new SymbolInfo("value", SymbolKind::Param, prop->range);
			valSym->type = propType;
			setScope->define(valSym);

			currentReturnType = prop->setterCanThrow ? wx::Ref<Type>(new ErrorType(nullptr)) : ctx.typeVoid;
			currentCanThrow = prop->setterCanThrow;
			prop->setterBody = checkBlockWithScope(setScope.ptr(), prop->setterBody);
		}

		currentReturnType = savedRet;
		currentCanThrow = savedThrow;
		inFunction = savedInFn;
		return node;
	}

	wx::Ref<Node> checkClassDecl(Scope* scope, wx::Ref<Node> const& node) {
		auto* cl = static_cast<ClassDecl*>(node.ptr());
		if (!cl->typeParams.isEmpty()) {
			return node; // Skip generic class definition; checked when materialized
		}
		wx::Ref<SymbolInfo> sym = scope->lookupLocal(cl->name);
		return checkClassDeclWithSym(scope, node, sym);
	}

	wx::Ref<Node> checkClassDeclWithSym(Scope* scope, wx::Ref<Node> const& node, wx::Ref<SymbolInfo> const& sym) {
		auto* cl = static_cast<ClassDecl*>(node.ptr());
		if (sym != nullptr && sym->type != nullptr) {
			cl->type = sym->type;
		}
		wx::Ref<Scope> typeScope = sym && sym->memberScope ? sym->memberScope : new Scope(ScopeKind::TypeBody, scope);

		if (cl->baseType != nullptr && cl->baseType->type != nullptr) {
			cl->baseType->type = ctx.canonicalizeType(cl->baseType->type, scope);
			ensureMaterializedType(scope, cl->baseType->type, cl->baseType->range);
		}

		wx::Ref<SymbolInfo> savedOwner = currentOwnerType;
		currentOwnerType = sym;

		for (int i = 0; i < cl->members.count(); i++) {
			cl->members[i] = checkStmt(typeScope.ptr(), cl->members[i]);
		}

		currentOwnerType = savedOwner;
		return node;
	}

	wx::Ref<Node> checkStructDecl(Scope* scope, wx::Ref<Node> const& node) {
		auto* st = static_cast<StructDecl*>(node.ptr());
		if (!st->typeParams.isEmpty()) {
			return node; // Skip generic struct definition; checked when materialized
		}
		wx::Ref<SymbolInfo> sym = scope->lookupLocal(st->name);
		return checkStructDeclWithSym(scope, node, sym);
	}

	wx::Ref<Node> checkStructDeclWithSym(Scope* scope, wx::Ref<Node> const& node, wx::Ref<SymbolInfo> const& sym) {
		auto* st = static_cast<StructDecl*>(node.ptr());
		if (sym != nullptr && sym->type != nullptr) {
			st->type = sym->type;
		}
		wx::Ref<Scope> typeScope = sym && sym->memberScope ? sym->memberScope : new Scope(ScopeKind::TypeBody, scope);

		wx::Ref<SymbolInfo> savedOwner = currentOwnerType;
		currentOwnerType = sym;

		for (int i = 0; i < st->members.count(); i++) {
			st->members[i] = checkStmt(typeScope.ptr(), st->members[i]);
		}

		currentOwnerType = savedOwner;
		return node;
	}

	wx::Ref<Node> checkUnionDecl(Scope* scope, wx::Ref<Node> const& node) {
		auto* un = static_cast<UnionDecl*>(node.ptr());
		wx::Ref<SymbolInfo> sym = scope->lookupLocal(un->name);
		wx::Ref<Scope> typeScope = sym && sym->memberScope ? sym->memberScope : new Scope(ScopeKind::TypeBody, scope);

		wx::Ref<SymbolInfo> savedOwner = currentOwnerType;
		currentOwnerType = sym;
		for (int i = 0; i < un->members.count(); i++) {
			un->members[i] = checkStmt(typeScope.ptr(), un->members[i]);
		}
		currentOwnerType = savedOwner;
		return node;
	}

	wx::Ref<Node> checkExpr(Scope* scope, wx::Ref<Node> const& expr, wx::Ref<Type> const& expectedType = nullptr) {
		if (expr == nullptr) return nullptr;

		switch (expr->kind) {
			case NodeKind::NullLiteral:
				expr->type = ctx.typeNull;
				return expr;
			case NodeKind::BoolLiteral:
				expr->type = ctx.typeBool;
				return expr;
			case NodeKind::ByteLiteral:
				expr->type = ctx.typeByte;
				return expr;
			case NodeKind::IntLiteral:
				expr->type = ctx.typeInt;
				return expr;
			case NodeKind::FloatLiteral:
				expr->type = ctx.typeFloat;
				return expr;
			case NodeKind::StringLiteral:
				expr->type = ctx.typeString;
				return expr;

			case NodeKind::StringInterp: {
				auto* interp = static_cast<StringInterp*>(expr.ptr());
				for (int i = 0; i < interp->parts.count(); i++) {
					interp->parts[i] = checkExpr(scope, interp->parts[i]);
				}
				expr->type = ctx.typeString;
				return expr;
			}

			case NodeKind::TypeLiteral: {
				auto* tl = static_cast<TypeLiteral*>(expr.ptr());
				tl->type = ctx.canonicalizeType(tl->type, scope);
				ensureMaterializedType(scope, tl->type, tl->range);
				return expr;
			}

			case NodeKind::ID: {
				auto* id = static_cast<ID*>(expr.ptr());
				if (id->symbol == "self" && currentOwnerType != nullptr) {
					expr->type = currentOwnerType->type;
					return expr;
				}
				if (id->symbol == "base" && currentOwnerType != nullptr && currentOwnerType->declNode != nullptr &&
					currentOwnerType->declNode->kind == NodeKind::ClassDecl) {
					auto* cl = static_cast<ClassDecl*>(currentOwnerType->declNode.ptr());
					if (cl->baseType != nullptr) {
						expr->type = ctx.canonicalizeType(cl->baseType->type, scope);
						return expr;
					}
				}
				wx::Ref<Type> narrowed = lookupNarrowedType(id->symbol);
				if (narrowed != nullptr) {
					expr->type = narrowed;
					return expr;
				}
				wx::Ref<SymbolInfo> sym = ctx.lookupSymbol(scope, id->symbol);
				if (sym != nullptr) {
					if (sym->kind == SymbolKind::Var && sym->type == nullptr &&
						sym->declNode != nullptr && sym->declNode->kind == NodeKind::Decl) {
						checkStmt(sym->declScope ? sym->declScope : scope, sym->declNode);
					}
					expr->type = sym->type ? ctx.canonicalizeType(sym->type, sym->declScope ? sym->declScope : scope) : ctx.typeUnknown;
				} else {
					expr->type = ctx.typeUnknown;
				}
				return expr;
			}

			case NodeKind::ImplicitMember: {
				auto* im = static_cast<ImplicitMember*>(expr.ptr());
				wx::Ref<Type> targetType = expectedType ? ctx.unwrapOptional(expectedType) : nullptr;
				wx::Ref<SymbolInfo> enumSym = targetType ? ctx.resolveTypeSymbol(targetType, scope) : nullptr;
				if (enumSym == nullptr || enumSym->kind != SymbolKind::Enum) {
					ctx.error(im->range, "cannot infer enum type for implicit member expression");
					expr->type = ctx.typeUnknown;
					return expr;
				}
				if (enumSym->memberScope == nullptr || enumSym->memberScope->lookupLocal(im->symbol) == nullptr) {
					wx::String msg("enum '");
					msg.append(enumSym->name);
					msg.append("' has no member '");
					msg.append(im->symbol);
					msg.append("'");
					ctx.error(im->range, msg);
					expr->type = ctx.typeUnknown;
					return expr;
				}
				// Desugar `.member` -> `EnumName.member` (or `Module.EnumName.member`) preserving exact Range!
				wx::Ref<Node> enumBase;
				if (!enumSym->modulePath.isEmpty()) {
					enumBase = new ID(im->range, enumSym->modulePath[0]);
					for (int i = 1; i < enumSym->modulePath.count(); i++) {
						enumBase = new MemberAccess(im->range, enumBase, enumSym->modulePath[i]);
					}
					enumBase = new MemberAccess(im->range, enumBase, enumSym->name);
				} else {
					enumBase = new ID(im->range, enumSym->name);
				}
				enumBase->type = enumSym->type;
				wx::Ref<Node> desugared = new MemberAccess(im->range, enumBase, im->symbol);
				desugared->type = enumSym->type;
				return desugared;
			}

			case NodeKind::ParenExpr: {
				auto* pr = static_cast<ParenExpr*>(expr.ptr());
				pr->expr = checkExpr(scope, pr->expr, expectedType);
				expr->type = pr->expr->type;
				return expr;
			}

			case NodeKind::ListLiteral:
				return checkListLiteral(scope, static_cast<ListLiteral*>(expr.ptr()), expr, expectedType);

			case NodeKind::HashTableLiteral:
				return checkHashTableLiteral(scope, static_cast<HashTableLiteral*>(expr.ptr()), expr, expectedType);

			case NodeKind::TupleLiteral:
				return checkTupleLiteral(scope, static_cast<TupleLiteral*>(expr.ptr()), expr, expectedType);

			case NodeKind::ClosureLiteral:
				return checkClosureLiteral(scope, static_cast<ClosureLiteral*>(expr.ptr()), expr, expectedType);

			case NodeKind::BinOp:
				return checkBinOp(scope, static_cast<BinOp*>(expr.ptr()), expr);

			case NodeKind::UnOp:
				return checkUnOp(scope, static_cast<UnOp*>(expr.ptr()), expr);

			case NodeKind::TypeCheck: {
				auto* tc = static_cast<TypeCheck*>(expr.ptr());
				tc->expr = checkExpr(scope, tc->expr);
				if (tc->typeLiteral != nullptr) {
					tc->typeLiteral->type = ctx.canonicalizeType(tc->typeLiteral->type, scope);
					ensureMaterializedType(scope, tc->typeLiteral->type, tc->typeLiteral->range);
				}
				expr->type = ctx.typeBool;
				return expr;
			}

			case NodeKind::TypeCast: {
				auto* tc = static_cast<TypeCast*>(expr.ptr());
				tc->expr = checkExpr(scope, tc->expr);
				if (tc->typeLiteral != nullptr) {
					tc->typeLiteral->type = ctx.canonicalizeType(tc->typeLiteral->type, scope);
					ensureMaterializedType(scope, tc->typeLiteral->type, tc->typeLiteral->range);
					expr->type = tc->typeLiteral->type;
				} else {
					expr->type = ctx.typeUnknown;
				}
				return expr;
			}

			case NodeKind::MemberAccess:
				return checkMemberAccess(scope, static_cast<MemberAccess*>(expr.ptr()), expr, true);

			case NodeKind::GenericArgs:
				return checkGenericArgs(scope, static_cast<GenericArgs*>(expr.ptr()), expr);

			case NodeKind::Call:
				return checkCall(scope, static_cast<Call*>(expr.ptr()), expr, expectedType);

			case NodeKind::Subscript:
				return checkSubscript(scope, static_cast<Subscript*>(expr.ptr()), expr);

			case NodeKind::ErrorPropagate: {
				auto* ep = static_cast<ErrorPropagate*>(expr.ptr());
				ep->expr = checkExpr(scope, ep->expr);
				if (!ctx.isErrorType(ep->expr->type)) {
					ctx.error(ep->range, "cannot use '!' on expression that does not return an error");
					expr->type = ep->expr->type ? ep->expr->type : ctx.typeUnknown;
					return expr;
				}
				if (!currentCanThrow) {
					ctx.error(ep->range, "error propagation '!' used in non-throwing function");
				}
				wx::Ref<Type> inner = ctx.unwrapError(ep->expr->type);
				expr->type = inner ? inner : ctx.typeVoid;
				return expr;
			}

			case NodeKind::ErrorOr: {
				auto* eo = static_cast<ErrorOr*>(expr.ptr());
				eo->expr = checkExpr(scope, eo->expr);
				if (!ctx.isErrorType(eo->expr->type)) {
					ctx.error(eo->range, "cannot use 'or' on expression that does not return an error");
					expr->type = eo->expr->type ? eo->expr->type : ctx.typeUnknown;
				} else {
					wx::Ref<Type> inner = ctx.unwrapError(eo->expr->type);
					expr->type = inner ? inner : ctx.typeVoid;
				}
				checkErrorOrHandler(scope, eo->handler);
				return expr;
			}

			case NodeKind::If:
				return checkIf(scope, static_cast<If*>(expr.ptr()), expr, expectedType);

			case NodeKind::Switch:
				return checkSwitch(scope, static_cast<Switch*>(expr.ptr()), expr, expectedType);

			default:
				expr->type = ctx.typeUnknown;
				return expr;
		}
	}

	void checkErrorOrHandler(Scope* scope, wx::Ref<Node> const& handler) {
		if (handler == nullptr || handler->kind != NodeKind::Block) return;
		wx::Ref<Scope> hScope = new Scope(ScopeKind::Block, scope);
		wx::Ref<SymbolInfo> errVar = new SymbolInfo("error", SymbolKind::Var, handler->range);
		errVar->type = ctx.typeError;
		hScope->define(errVar);
		checkBlockWithScope(hScope.ptr(), handler);
	}

	wx::Ref<Node> checkListLiteral(Scope* scope, ListLiteral* list, wx::Ref<Node> const& orig, wx::Ref<Type> const& expectedType) {
		wx::Ref<Type> exp = expectedType ? ctx.canonicalizeType(expectedType, scope) : nullptr;
		wx::Ref<Type> expElem;
		ctx.isArrayType(exp, &expElem);

		if (list->items.isEmpty()) {
			if (expElem != nullptr) {
				orig->type = new GenericType(new UnitType("Array"), {expElem});
				ensureMaterializedType(scope, orig->type, list->range);
			} else {
				ctx.error(list->range, "cannot infer element type of empty array literal");
				orig->type = ctx.typeUnknown;
			}
			return orig;
		}

		wx::Ref<Type> elemType = expElem;
		for (int i = 0; i < list->items.count(); i++) {
			list->items[i] = checkExpr(scope, list->items[i], elemType);
			if (elemType == nullptr) {
				elemType = list->items[i]->type;
			} else if (!ctx.isAssignable(elemType, list->items[i]->type, list->items[i])) {
				reportTypeMismatch(list->items[i]->range, elemType, list->items[i]->type);
			}
		}
		orig->type = new GenericType(new UnitType("Array"), {elemType ? elemType : ctx.typeUnknown});
		ensureMaterializedType(scope, orig->type, list->range);
		return orig;
	}

	wx::Ref<Node> checkHashTableLiteral(Scope* scope, HashTableLiteral* ht, wx::Ref<Node> const& orig, wx::Ref<Type> const& expectedType) {
		wx::Ref<Type> exp = expectedType ? ctx.canonicalizeType(expectedType, scope) : nullptr;
		wx::Ref<Type> expKey;
		wx::Ref<Type> expVal;
		ctx.isHashTableType(exp, &expKey, &expVal);

		if (ht->entries.isEmpty()) {
			if (expKey != nullptr && expVal != nullptr) {
				orig->type = new GenericType(new UnitType("HashTable"), {expKey, expVal});
				ensureMaterializedType(scope, orig->type, ht->range);
			} else {
				ctx.error(ht->range, "cannot infer key/value types of empty hashtable literal");
				orig->type = ctx.typeUnknown;
			}
			return orig;
		}

		wx::Ref<Type> kType = expKey;
		wx::Ref<Type> vType = expVal;
		for (int i = 0; i < ht->entries.count(); i++) {
			ht->entries[i].key = checkExpr(scope, ht->entries[i].key, kType);
			ht->entries[i].value = checkExpr(scope, ht->entries[i].value, vType);
			if (kType == nullptr) kType = ht->entries[i].key->type;
			else if (!ctx.isAssignable(kType, ht->entries[i].key->type, ht->entries[i].key)) {
				reportTypeMismatch(ht->entries[i].key->range, kType, ht->entries[i].key->type);
			}
			if (vType == nullptr) vType = ht->entries[i].value->type;
			else if (!ctx.isAssignable(vType, ht->entries[i].value->type, ht->entries[i].value)) {
				reportTypeMismatch(ht->entries[i].value->range, vType, ht->entries[i].value->type);
			}
		}
		orig->type = new GenericType(new UnitType("HashTable"), {kType ? kType : ctx.typeUnknown, vType ? vType : ctx.typeUnknown});
		ensureMaterializedType(scope, orig->type, ht->range);
		return orig;
	}

	wx::Ref<Node> checkTupleLiteral(Scope* scope, TupleLiteral* tp, wx::Ref<Node> const& orig, wx::Ref<Type> const& expectedType) {
		wx::Ref<Type> exp = expectedType ? ctx.canonicalizeType(expectedType, scope) : nullptr;
		if (exp != nullptr && exp->kind == TypeKind::Tuple) {
			auto* expTuple = static_cast<TupleType*>(exp.ptr());
			bool allNamed = true;
			for (int i = 0; i < tp->entries.count(); i++) {
				if (tp->entries[i].name.isEmpty()) {
					allNamed = false;
					break;
				}
			}
			if (allNamed) {
				for (int i = 0; i < tp->entries.count(); i++) {
					wx::Ref<Type> fieldExp;
					bool found = false;
					for (int j = 0; j < expTuple->elements.count(); j++) {
						if (expTuple->elements[j].name == tp->entries[i].name) {
							fieldExp = expTuple->elements[j].type;
							found = true;
							break;
						}
					}
					tp->entries[i].value = checkExpr(scope, tp->entries[i].value, fieldExp);
					if (!found) {
						wx::String msg("unknown tuple field '");
						msg.append(tp->entries[i].name);
						msg.append("'");
						ctx.error(tp->entries[i].value->range, msg);
					} else if (!ctx.isAssignable(fieldExp, tp->entries[i].value->type, tp->entries[i].value)) {
						reportTypeMismatch(tp->entries[i].value->range, fieldExp, tp->entries[i].value->type);
					}
				}
				orig->type = exp;
				return orig;
			}
		}

		wx::List<TupleTypeElement> els;
		for (int i = 0; i < tp->entries.count(); i++) {
			wx::Ref<Type> fieldExp;
			if (exp != nullptr && exp->kind == TypeKind::Tuple) {
				auto* expTuple = static_cast<TupleType*>(exp.ptr());
				if (i < expTuple->elements.count()) {
					fieldExp = expTuple->elements[i].type;
				}
			}
			tp->entries[i].value = checkExpr(scope, tp->entries[i].value, fieldExp);
			els.append(TupleTypeElement(tp->entries[i].name, tp->entries[i].value->type, nullptr));
		}
		orig->type = new TupleType(els);
		return orig;
	}

	wx::Ref<Node> checkClosureLiteral(Scope* scope, ClosureLiteral* cl, wx::Ref<Node> const& orig, wx::Ref<Type> const& expectedType) {
		wx::List<wx::Ref<Type>> expParams;
		wx::Ref<Type> expRet;

		if (expectedType != nullptr) {
			wx::Ref<Type> exp = ctx.canonicalizeType(expectedType, scope);
			if (exp->kind == TypeKind::Closure) {
				auto* fc = static_cast<ClosureType*>(exp.ptr());
				expParams = fc->params;
				expRet = fc->returnType;
			} else if (exp->kind == TypeKind::Generic) {
				// C.FuncPointer<P1, ..., Ret>
				auto* gt = static_cast<GenericType*>(exp.ptr());
				if (gt->base != nullptr && gt->base->kind == TypeKind::Member) {
					auto* mt = static_cast<MemberType*>(gt->base.ptr());
					if (mt->base != nullptr && mt->base->kind == TypeKind::Unit &&
						static_cast<UnitType*>(mt->base.ptr())->symbol == "C" &&
						mt->member == "FuncPointer" && gt->args.count() >= 1) {
						for (int i = 0; i < gt->args.count() - 1; i++) {
							expParams.append(gt->args[i]);
						}
						expRet = gt->args[gt->args.count() - 1];
					}
				}
			}
		}

		wx::Ref<Scope> clScope = new Scope(ScopeKind::Function, scope);
		wx::List<wx::Ref<Type>> paramTypes;
		for (int i = 0; i < cl->params.count(); i++) {
			wx::Ref<Type> pt;
			if (cl->params[i].typeLiteral != nullptr) {
				pt = ctx.canonicalizeType(cl->params[i].typeLiteral->type, clScope.ptr());
			} else if (i < expParams.count()) {
				pt = expParams[i];
			} else {
				pt = ctx.typeUnknown;
			}
			paramTypes.append(pt);
			wx::Ref<SymbolInfo> ps = new SymbolInfo(cl->params[i].name, SymbolKind::Param, cl->params[i].range);
			ps->type = pt;
			clScope->define(ps);
		}

		wx::Ref<Type> retType = cl->returnType ? ctx.canonicalizeType(cl->returnType->type, clScope.ptr()) : expRet;

		if (cl->body != nullptr && cl->body->kind == NodeKind::Block) {
			wx::Ref<Type> savedRet = currentReturnType;
			bool savedThrow = currentCanThrow;
			bool savedInFn = inFunction;
			wx::List<wx::Ref<Type>> savedCollected = collectedReturnTypes;

			currentReturnType = retType;
			currentCanThrow = retType ? ctx.isErrorType(retType) : false;
			inFunction = true;
			collectedReturnTypes.clear();

			cl->body = checkBlockWithScope(clScope.ptr(), cl->body);

			if (retType == nullptr) {
				if (collectedReturnTypes.isEmpty()) {
					retType = ctx.typeVoid;
				} else {
					retType = collectedReturnTypes[0];
				}
			}

			currentReturnType = savedRet;
			currentCanThrow = savedThrow;
			inFunction = savedInFn;
			collectedReturnTypes = savedCollected;
		} else {
			cl->body = checkExpr(clScope.ptr(), cl->body, retType);
			if (retType == nullptr) {
				retType = cl->body->type ? cl->body->type : ctx.typeVoid;
			}
		}

		orig->type = new ClosureType(paramTypes, retType ? retType : ctx.typeVoid);
		return orig;
	}

	wx::Ref<Node> checkBinOp(Scope* scope, BinOp* bo, wx::Ref<Node> const& orig) {
		bo->left = checkExpr(scope, bo->left);
		int savedNarrow = narrowStack.count();
		if (bo->op == Op::LogicAnd || bo->op == Op::LogicOr) {
			wx::List<NarrowFact> lThen, lElse;
			extractNarrowFacts(bo->left, lThen, lElse);
			wx::List<NarrowFact> const& facts = (bo->op == Op::LogicAnd) ? lThen : lElse;
			for (int i = 0; i < facts.count(); i++) narrowStack.append(facts[i]);
		}
		bo->right = checkExpr(scope, bo->right, bo->left->type);
		while (narrowStack.count() > savedNarrow) narrowStack.removeLast();

		wx::Ref<Type> lt = bo->left->type;
		wx::Ref<Type> rt = bo->right->type;

		switch (bo->op) {
			case Op::Add:
			case Op::Substract:
			case Op::Multiply:
			case Op::Divide:
				if (lt->kind != TypeKind::Unknown && rt->kind != TypeKind::Unknown) {
					if (!ctx.isNumericType(lt) || !ctx.isNumericType(rt)) {
						ctx.error(bo->range, "arithmetic operator requires numeric operands");
					} else if (!ctx.typeEquals(lt, rt) && !ctx.isAssignable(lt, rt, bo->right) && !ctx.isAssignable(rt, lt, bo->left)) {
						reportTypeMismatch(bo->range, lt, rt);
					}
				}
				orig->type = (lt->kind != TypeKind::Unknown) ? lt : rt;
				return orig;

			case Op::Modulo:
			case Op::ShiftLeft:
			case Op::ShiftRight:
			case Op::And:
			case Op::Xor:
			case Op::Or:
				if (lt->kind != TypeKind::Unknown && rt->kind != TypeKind::Unknown) {
					if (!ctx.isIntegerType(lt) || !ctx.isIntegerType(rt)) {
						ctx.error(bo->range, "bitwise/modulo operator requires integer operands");
					}
				}
				orig->type = (lt->kind != TypeKind::Unknown) ? lt : rt;
				return orig;

			case Op::RangeExclusive:
			case Op::RangeInclusive:
				if (lt->kind != TypeKind::Unknown && rt->kind != TypeKind::Unknown) {
					if (!ctx.isIntegerType(lt) || !ctx.isIntegerType(rt)) {
						ctx.error(bo->range, "range operator requires integer operands");
					}
				}
				orig->type = new GenericType(new UnitType("Range"), {ctx.typeInt});
				return orig;

			case Op::Less:
			case Op::LessEqual:
			case Op::Greater:
			case Op::GreaterEqual:
				if (lt->kind != TypeKind::Unknown && rt->kind != TypeKind::Unknown) {
					if (!ctx.isNumericType(lt) || !ctx.isNumericType(rt)) {
						ctx.error(bo->range, "comparison operator requires numeric operands");
					}
				}
				orig->type = ctx.typeBool;
				return orig;

			case Op::Equal:
			case Op::NotEqual:
				if (lt->kind != TypeKind::Unknown && rt->kind != TypeKind::Unknown) {
					if (!ctx.isAssignable(lt, rt, bo->right) && !ctx.isAssignable(rt, lt, bo->left)) {
						reportTypeMismatch(bo->range, lt, rt);
					}
				}
				orig->type = ctx.typeBool;
				return orig;

			case Op::LogicAnd:
			case Op::LogicOr:
				if (!ctx.isAssignable(ctx.typeBool, lt, bo->left)) {
					reportTypeMismatch(bo->left->range, ctx.typeBool, lt);
				}
				if (!ctx.isAssignable(ctx.typeBool, rt, bo->right)) {
					reportTypeMismatch(bo->right->range, ctx.typeBool, rt);
				}
				orig->type = ctx.typeBool;
				return orig;

			default:
				orig->type = ctx.typeUnknown;
				return orig;
		}
	}

	wx::Ref<Node> checkUnOp(Scope* scope, UnOp* uo, wx::Ref<Node> const& orig) {
		uo->expr = checkExpr(scope, uo->expr);
		wx::Ref<Type> t = uo->expr->type;

		switch (uo->op) {
			case Op::Negate:
				if (t->kind != TypeKind::Unknown && !ctx.isNumericType(t)) {
					ctx.error(uo->range, "unary '-' requires numeric operand");
				}
				orig->type = t;
				return orig;
			case Op::Not:
				if (t->kind != TypeKind::Unknown && !ctx.isIntegerType(t)) {
					ctx.error(uo->range, "bitwise '~' requires integer operand");
				}
				orig->type = t;
				return orig;
			case Op::LogicNot:
				if (!ctx.isAssignable(ctx.typeBool, t, uo->expr)) {
					reportTypeMismatch(uo->expr->range, ctx.typeBool, t);
				}
				orig->type = ctx.typeBool;
				return orig;
			default:
				orig->type = ctx.typeUnknown;
				return orig;
		}
	}

	wx::Ref<Node> checkMemberAccess(Scope* scope, MemberAccess* ma, wx::Ref<Node> const& orig, bool wrapThrowingGetter) {
		// 1. Check if target is a module chain (e.g., A.call, A.B.extra, C.addressOf, C.Int)
		wx::Ref<Scope> modScope = tryResolveModuleScope(scope, ma->target);
		if (modScope != nullptr) {
			ma->target = checkExpr(scope, ma->target);
			wx::Ref<SymbolInfo> mSym = modScope->lookupLocal(ma->member);
			if (mSym == nullptr) {
				wx::String msg("module has no member '");
				msg.append(ma->member);
				msg.append("'");
				ctx.error(ma->range, msg);
				orig->type = ctx.typeUnknown;
				return orig;
			}
			if (mSym->kind == SymbolKind::Var && mSym->type == nullptr &&
				mSym->declNode != nullptr && mSym->declNode->kind == NodeKind::Decl) {
				checkStmt(mSym->declScope ? mSym->declScope : modScope.ptr(), mSym->declNode);
			}
			orig->type = mSym->type ? ctx.canonicalizeType(mSym->type, modScope.ptr()) : ctx.typeUnknown;
			return orig;
		}

		// 2. Check if target is a Type name (e.g., Int.minValue, Float.infinity, Status.inProgress)
		if (ma->target != nullptr && ma->target->kind == NodeKind::ID) {
			wx::String const& targetName = static_cast<ID*>(ma->target.ptr())->symbol;
			wx::Ref<SymbolInfo> typeSym = ctx.lookupTypeSymbol(scope, targetName);
			if (typeSym != nullptr && (typeSym->kind == SymbolKind::Enum || typeSym->kind == SymbolKind::BuiltinType)) {
				ma->target->type = typeSym->type;
				wx::Ref<SymbolInfo> mem = ctx.lookupMemberInType(typeSym, ma->member);
				if (mem == nullptr) {
					wx::String msg("'");
					msg.append(targetName);
					msg.append("' has no member '");
					msg.append(ma->member);
					msg.append("'");
					ctx.error(ma->range, msg);
					orig->type = ctx.typeUnknown;
					return orig;
				}
				orig->type = mem->type ? mem->type : typeSym->type;
				return orig;
			}
		}

		// 3. Value target
		ma->target = checkExpr(scope, ma->target);

		// Check path-based narrowing on the whole MemberAccess expression (e.g., container.wrapper.animal)
		wx::String pathKey = buildAccessPath(orig);
		if (!pathKey.isEmpty()) {
			wx::Ref<Type> narrowed = lookupNarrowedType(pathKey);
			if (narrowed != nullptr) {
				orig->type = narrowed;
				return orig;
			}
		}

		wx::Ref<Type> tt = ma->target->type ? ctx.canonicalizeType(ma->target->type, scope) : ctx.typeUnknown;
		if (tt->kind == TypeKind::Unknown) {
			orig->type = ctx.typeUnknown;
			return orig;
		}
		if (tt->kind == TypeKind::Optional) {
			ctx.error(ma->range, "cannot access member on nullable type without null check");
			orig->type = ctx.typeUnknown;
			return orig;
		}

		// Tuple members (named or positional .a, .b, ...)
		if (tt->kind == TypeKind::Tuple) {
			auto* tp = static_cast<TupleType*>(tt.ptr());
			for (int i = 0; i < tp->elements.count(); i++) {
				if (tp->elements[i].name == ma->member) {
					orig->type = tp->elements[i].type;
					return orig;
				}
			}
			if (ma->member.count() == 1 && ma->member[0] >= 'a' && ma->member[0] <= 'z') {
				int idx = ma->member[0] - 'a';
				if (idx >= 0 && idx < tp->elements.count()) {
					orig->type = tp->elements[idx].type;
					return orig;
				}
			}
			wx::String msg("tuple has no field '");
			msg.append(ma->member);
			msg.append("'");
			ctx.error(ma->range, msg);
			orig->type = ctx.typeUnknown;
			return orig;
		}

		// C.Pointer<T>.value
		if (tt->kind == TypeKind::Generic) {
			auto* gt = static_cast<GenericType*>(tt.ptr());
			if (gt->base != nullptr && gt->base->kind == TypeKind::Member) {
				auto* mt = static_cast<MemberType*>(gt->base.ptr());
				if (mt->base != nullptr && mt->base->kind == TypeKind::Unit &&
					static_cast<UnitType*>(mt->base.ptr())->symbol == "C" &&
					mt->member == "Pointer" && ma->member == "value" && gt->args.count() >= 1) {
					orig->type = gt->args[0];
					return orig;
				}
			}
		}

		// User-defined Class / Struct / Union / BuiltinType (including generic classes/structs and inheritance)
		wx::Ref<SymbolInfo> mem;
		wx::Ref<Type> memType;
		if (lookupMemberInTypeWithSubstitution(scope, tt, ma->member, ma->range, mem, memType)) {
			if (wrapThrowingGetter && mem->declNode != nullptr && mem->declNode->kind == NodeKind::PropertyDecl) {
				auto* prop = static_cast<PropertyDecl*>(mem->declNode.ptr());
				if (prop->getterCanThrow && !ctx.isErrorType(memType)) {
					memType = new ErrorType(memType);
				}
			}
			wx::Ref<Type> narrowed = lookupNarrowedType(buildAccessPath(orig));
			orig->type = narrowed ? narrowed : (memType ? memType : ctx.typeUnknown);
			return orig;
		}

		wx::String msg("type '");
		msg.append(typeToString(tt));
		msg.append("' has no member '");
		msg.append(ma->member);
		msg.append("'");
		ctx.error(ma->range, msg);
		orig->type = ctx.typeUnknown;
		return orig;
	}

	wx::Ref<Scope> tryResolveModuleScope(Scope* scope, wx::Ref<Node> const& node) {
		if (node == nullptr) return nullptr;
		if (node->kind == NodeKind::ID) {
			wx::String const& name = static_cast<ID*>(node.ptr())->symbol;
			wx::Ref<SymbolInfo> sym = ctx.lookupSymbol(scope, name);
			if (sym != nullptr && sym->kind == SymbolKind::Module) {
				return sym->memberScope;
			}
			wx::Ref<Scope>* mod = ctx.moduleScopes.getOrNull(name);
			if (mod != nullptr) return *mod;
			return nullptr;
		}
		if (node->kind == NodeKind::MemberAccess) {
			auto* ma = static_cast<MemberAccess*>(node.ptr());
			wx::Ref<Scope> parentMod = tryResolveModuleScope(scope, ma->target);
			if (parentMod != nullptr) {
				wx::Ref<SymbolInfo> sub = parentMod->lookupLocal(ma->member);
				if (sub != nullptr && sub->kind == SymbolKind::Module) {
					return sub->memberScope;
				}
			}
		}
		return nullptr;
	}

	wx::Ref<SymbolInfo> resolveCalleeSymbol(Scope* scope, wx::Ref<Node> const& node) {
		if (node == nullptr) return nullptr;
		if (node->kind == NodeKind::ID) {
			wx::String const& name = static_cast<ID*>(node.ptr())->symbol;
			wx::Ref<SymbolInfo> sym = ctx.lookupSymbol(scope, name);
			if (sym != nullptr) return sym;
			return ctx.lookupTypeSymbol(scope, name);
		}
		if (node->kind == NodeKind::MemberAccess) {
			auto* ma = static_cast<MemberAccess*>(node.ptr());
			wx::Ref<Scope> modScope = tryResolveModuleScope(scope, ma->target);
			if (modScope != nullptr) {
				return modScope->lookupLocal(ma->member);
			}
		}
		return nullptr;
	}

	wx::Ref<Node> checkGenericArgs(Scope* scope, GenericArgs* ga, wx::Ref<Node> const& orig) {
		ga->target = checkExpr(scope, ga->target);
		wx::List<wx::Ref<Type>> argTypes;
		for (int i = 0; i < ga->args.count(); i++) {
			ga->args[i]->type = ctx.canonicalizeType(ga->args[i]->type, scope);
			ensureMaterializedType(scope, ga->args[i]->type, ga->args[i]->range);
			argTypes.append(ga->args[i]->type);
		}

		// 1. Method call generic args: `receiver.method<Args...>`
		if (ga->target != nullptr && ga->target->kind == NodeKind::MemberAccess) {
			auto* ma = static_cast<MemberAccess*>(ga->target.ptr());
			wx::Ref<Scope> modScope = tryResolveModuleScope(scope, ma->target);
			if (modScope == nullptr && ma->target != nullptr && ma->target->type != nullptr) {
				wx::Ref<Type> recvType = ctx.canonicalizeType(ma->target->type, scope);
				wx::Ref<SymbolInfo> origOwnerSym;
				wx::Ref<SymbolInfo> matOwnerSym;
				wx::Ref<SymbolInfo> memSym;
				wx::Ref<Type> dummyType;
				if (findMemberAndOwner(scope, recvType, ma->member, ga->range, origOwnerSym, matOwnerSym, memSym, dummyType)) {
					if (memSym != nullptr && memSym->kind == SymbolKind::Func &&
						memSym->declNode != nullptr && memSym->declNode->kind == NodeKind::FuncDecl) {
						orig->type = materializeFunc(scope, memSym, matOwnerSym, origOwnerSym, argTypes, ga->range);
						return orig;
					}
				}
			}
		}

		// 2. Top-level / module / local generic function or generic class/struct
		wx::Ref<SymbolInfo> sym = resolveCalleeSymbol(scope, ga->target);
		if (sym != nullptr) {
			if (sym->kind == SymbolKind::Func && sym->declNode != nullptr && sym->declNode->kind == NodeKind::FuncDecl) {
				orig->type = materializeFunc(scope, sym, nullptr, nullptr, argTypes, ga->range);
				return orig;
			}
			if (sym->kind == SymbolKind::Class || sym->kind == SymbolKind::Struct) {
				materializeType(scope, sym, argTypes, ga->range);
				wx::Ref<Type> baseType = sym->type ? sym->type : wx::Ref<Type>(new UnitType(sym->name));
				orig->type = new GenericType(baseType, argTypes);
				return orig;
			}
		}

		// 3. Builtin C generic types (e.g. C.Pointer<...>) or fallback
		if (ga->target->type != nullptr && ga->target->type->kind != TypeKind::Unknown) {
			orig->type = new GenericType(ga->target->type, argTypes);
		} else {
			orig->type = ctx.typeUnknown;
		}
		return orig;
	}

	wx::Ref<Node> checkCall(Scope* scope, Call* call, wx::Ref<Node> const& orig, wx::Ref<Type> const& expectedType = nullptr) {
		// 1. Check `base(...)` constructor call inside subclass create
		if (call->callee != nullptr && call->callee->kind == NodeKind::ID &&
			static_cast<ID*>(call->callee.ptr())->symbol == "base") {
			if (currentOwnerType != nullptr && currentOwnerType->declNode != nullptr &&
				currentOwnerType->declNode->kind == NodeKind::ClassDecl) {
				auto* cl = static_cast<ClassDecl*>(currentOwnerType->declNode.ptr());
				wx::Ref<SymbolInfo> baseSym = cl->baseType ? ctx.resolveTypeSymbol(cl->baseType->type, scope) : nullptr;
				if (baseSym != nullptr && baseSym->declNode != nullptr && baseSym->declNode->kind == NodeKind::ClassDecl) {
					wx::HashTable<wx::String, wx::Ref<Type>> baseBindings;
					if (cl->baseType->type != nullptr && cl->baseType->type->kind == TypeKind::Generic) {
						auto* bcl = static_cast<ClassDecl*>(baseSym->declNode.ptr());
						auto* gt = static_cast<GenericType*>(cl->baseType->type.ptr());
						if (bcl->typeParams.count() == gt->args.count()) {
							for (int i = 0; i < bcl->typeParams.count(); i++) {
								baseBindings.set(bcl->typeParams[i], gt->args[i]);
							}
						}
					}
					checkConstructorArgs(scope, static_cast<ClassDecl*>(baseSym->declNode.ptr()), call, baseBindings);
				}
			}
			orig->type = ctx.typeVoid;
			return orig;
		}

		// 2. Check builtin `print(...)`
		if (call->callee != nullptr && call->callee->kind == NodeKind::ID &&
			static_cast<ID*>(call->callee.ptr())->symbol == "print") {
			for (int i = 0; i < call->args.count(); i++) {
				call->args[i] = checkExpr(scope, call->args[i]);
			}
			orig->type = ctx.typeVoid;
			return orig;
		}

		// 3. Check `C.addressOf(x)`
		if (call->callee != nullptr && call->callee->kind == NodeKind::MemberAccess) {
			auto* ma = static_cast<MemberAccess*>(call->callee.ptr());
			if (ma->target != nullptr && ma->target->kind == NodeKind::ID &&
				static_cast<ID*>(ma->target.ptr())->symbol == "C" && ma->member == "addressOf") {
				for (int i = 0; i < call->args.count(); i++) {
					call->args[i] = checkExpr(scope, call->args[i]);
				}
				if (call->args.count() == 1) {
					orig->type = new GenericType(new MemberType(new UnitType("C"), "Pointer"), {call->args[0]->type});
				} else {
					ctx.error(call->range, "C.addressOf expects 1 argument");
					orig->type = ctx.typeUnknown;
				}
				return orig;
			}
		}

		// 4. Check Class / Struct constructor call:
		//    - `Person("jack")`
		//    - `A.Person("jack")`
		//    - `Queue<Int>()`
		//    - `A.Queue<Int>()`
		{
			wx::Ref<Node> calleeNode = call->callee;
			GenericArgs* ga = nullptr;
			if (calleeNode != nullptr && calleeNode->kind == NodeKind::GenericArgs) {
				ga = static_cast<GenericArgs*>(calleeNode.ptr());
				calleeNode = ga->target;
			}
			wx::Ref<SymbolInfo> typeSym = resolveCalleeSymbol(scope, calleeNode);
			if (typeSym != nullptr && (typeSym->kind == SymbolKind::Class || typeSym->kind == SymbolKind::Struct)) {
				if (calleeNode->kind == NodeKind::MemberAccess) {
					calleeNode = checkExpr(scope, calleeNode);
				} else {
					calleeNode->type = typeSym->type;
				}

				if (typeSym->name == "Error" && typeSym->modulePath.isEmpty()) {
					for (int i = 0; i < call->args.count(); i++) {
						call->args[i] = checkExpr(scope, call->args[i], ctx.typeString);
					}
					if (call->args.count() != 1 || !ctx.isAssignable(ctx.typeString, call->args[0]->type, call->args[0])) {
						ctx.error(call->range, "Error() expects 1 String argument");
					}
					orig->type = ctx.typeError;
					return orig;
				}

				wx::List<wx::String>* typeParams = nullptr;
				if (typeSym->declNode != nullptr) {
					if (typeSym->declNode->kind == NodeKind::ClassDecl) {
						typeParams = &static_cast<ClassDecl*>(typeSym->declNode.ptr())->typeParams;
					} else if (typeSym->declNode->kind == NodeKind::StructDecl) {
						typeParams = &static_cast<StructDecl*>(typeSym->declNode.ptr())->typeParams;
					}
				}

				wx::HashTable<wx::String, wx::Ref<Type>> ctorBindings;
				wx::Ref<Type> constructedType = typeSym->type;

				if (ga != nullptr) {
					wx::List<wx::Ref<Type>> argTypes;
					for (int i = 0; i < ga->args.count(); i++) {
						ga->args[i]->type = ctx.canonicalizeType(ga->args[i]->type, scope);
						ensureMaterializedType(scope, ga->args[i]->type, ga->args[i]->range);
						argTypes.append(ga->args[i]->type);
					}
					wx::Ref<SymbolInfo> matSym = materializeType(scope, typeSym, argTypes, ga->range);
					if (typeParams != nullptr && typeParams->count() == argTypes.count()) {
						for (int i = 0; i < typeParams->count(); i++) {
							ctorBindings.set((*typeParams)[i], argTypes[i]);
						}
					}
					wx::Ref<Type> baseType = typeSym->type ? typeSym->type : wx::Ref<Type>(new UnitType(typeSym->name));
					constructedType = new GenericType(baseType, argTypes);
					ga->type = constructedType;
					(void)matSym;
				} else if ((typeSym->name == "Box" || typeSym->name == "WeakRef") && typeSym->modulePath.isEmpty()) {
					// Infer T from expectedType or argument when Box(x) / WeakRef(x) is called without <T>
					wx::Ref<Type> inferredT;
					if (expectedType != nullptr) {
						wx::Ref<Type> expCan = ctx.canonicalizeType(expectedType, scope);
						if (expCan != nullptr && expCan->kind == TypeKind::Generic) {
							auto* expGt = static_cast<GenericType*>(expCan.ptr());
							if (expGt->args.count() == 1) {
								inferredT = expGt->args[0];
							}
						}
					}
					if (call->args.count() >= 1) {
						call->args[0] = checkExpr(scope, call->args[0], inferredT);
						if (inferredT == nullptr && call->args[0]->type != nullptr && call->args[0]->type->kind != TypeKind::Unknown) {
							inferredT = ctx.canonicalizeType(call->args[0]->type, scope);
							if (typeSym->name == "WeakRef" && inferredT->kind == TypeKind::Optional) {
								inferredT = static_cast<OptionalType*>(inferredT.ptr())->inner;
							}
						}
					}
					if (inferredT != nullptr && inferredT->kind != TypeKind::Unknown) {
						wx::List<wx::Ref<Type>> argTypes;
						argTypes.append(inferredT);
						materializeType(scope, typeSym, argTypes, call->range);
						ctorBindings.set("T", inferredT);
						wx::Ref<Type> baseType = typeSym->type ? typeSym->type : wx::Ref<Type>(new UnitType(typeSym->name));
						constructedType = new GenericType(baseType, argTypes);
						wx::List<wx::Ref<TypeLiteral>> gaArgs;
						gaArgs.append(new TypeLiteral(call->callee->range, inferredT));
						call->callee = new GenericArgs(call->callee->range, calleeNode, gaArgs);
						call->callee->type = constructedType;
					} else {
						ctx.error(call->callee->range, "cannot infer generic type argument");
					}
				} else if (typeParams != nullptr && !typeParams->isEmpty()) {
					ctx.error(call->callee->range, "generic type requires type arguments");
				}

				bool ctorThrows = false;
				if (typeSym->declNode != nullptr) {
					if (typeSym->declNode->kind == NodeKind::ClassDecl) {
						ctorThrows = checkConstructorArgs(scope, static_cast<ClassDecl*>(typeSym->declNode.ptr()), call, ctorBindings);
					} else if (typeSym->declNode->kind == NodeKind::StructDecl) {
						ctorThrows = checkStructConstructorArgs(scope, static_cast<StructDecl*>(typeSym->declNode.ptr()), call, ctorBindings, typeSym->isForeign);
					}
				} else {
					for (int i = 0; i < call->args.count(); i++) {
						call->args[i] = checkExpr(scope, call->args[i]);
					}
				}
				orig->type = ctorThrows ? wx::Ref<Type>(new ErrorType(constructedType)) : constructedType;
				return orig;
			}
		}

		// 5. General callable (`FuncDecl`, generic function/method, closure)
		call->callee = checkExpr(scope, call->callee);
		wx::Ref<FuncDecl> fnDecl = findFuncDeclForCallee(scope, call->callee);
		if (fnDecl != nullptr && !fnDecl->typeParams.isEmpty() && call->callee->kind != NodeKind::GenericArgs) {
			ctx.error(call->callee->range, "generic function requires type arguments");
		}
		wx::Ref<Type> calleeType = call->callee->type ? ctx.canonicalizeType(call->callee->type, scope) : ctx.typeUnknown;

		if (calleeType->kind == TypeKind::Unknown) {
			for (int i = 0; i < call->args.count(); i++) {
				call->args[i] = checkExpr(scope, call->args[i]);
			}
			orig->type = ctx.typeUnknown;
			return orig;
		}

		if (calleeType->kind != TypeKind::Closure) {
			for (int i = 0; i < call->args.count(); i++) {
				call->args[i] = checkExpr(scope, call->args[i]);
			}
			ctx.error(call->callee->range, "expression is not callable");
			orig->type = ctx.typeUnknown;
			return orig;
		}

		auto* clType = static_cast<ClosureType*>(calleeType.ptr());
		int maxArgs = clType->params.count();
		int minArgs = maxArgs;
		if (fnDecl != nullptr) {
			minArgs = 0;
			for (int i = 0; i < fnDecl->params.count(); i++) {
				if (fnDecl->params[i].defaultValue == nullptr) minArgs = i + 1;
			}
		}

		for (int i = 0; i < call->args.count(); i++) {
			wx::Ref<Type> expArg = (i < maxArgs) ? clType->params[i] : nullptr;
			call->args[i] = checkExpr(scope, call->args[i], expArg);
			if (expArg != nullptr && !ctx.isAssignable(expArg, call->args[i]->type, call->args[i])) {
				reportTypeMismatch(call->args[i]->range, expArg, call->args[i]->type);
			}
		}

		if (call->args.count() < minArgs || call->args.count() > maxArgs) {
			ctx.error(call->range, "incorrect number of arguments in call");
		}

		orig->type = clType->returnType ? clType->returnType : ctx.typeVoid;
		return orig;
	}

	CreateDecl* findCreateInClass(ClassDecl* cl, Scope* scope) {
		for (int i = 0; i < cl->members.count(); i++) {
			if (cl->members[i] != nullptr && cl->members[i]->kind == NodeKind::CreateDecl) {
				return static_cast<CreateDecl*>(cl->members[i].ptr());
			}
		}
		if (cl->baseType != nullptr) {
			wx::Ref<SymbolInfo> baseSym = ctx.resolveTypeSymbol(cl->baseType->type, scope);
			if (baseSym != nullptr && cl->baseType->type != nullptr && cl->baseType->type->kind == TypeKind::Generic) {
				auto* gt = static_cast<GenericType*>(cl->baseType->type.ptr());
				wx::Ref<SymbolInfo> matBase = materializeType(scope, baseSym, gt->args, cl->baseType->range);
				if (matBase != nullptr) baseSym = matBase;
			}
			if (baseSym != nullptr && baseSym->declNode != nullptr && baseSym->declNode->kind == NodeKind::ClassDecl) {
				return findCreateInClass(static_cast<ClassDecl*>(baseSym->declNode.ptr()), scope);
			}
		}
		return nullptr;
	}

	bool checkCreateArgs(Scope* scope, CreateDecl* cr, Call* call, wx::HashTable<wx::String, wx::Ref<Type>> const& bindings) {
		if (cr == nullptr) {
			for (int i = 0; i < call->args.count(); i++) {
				call->args[i] = checkExpr(scope, call->args[i]);
			}
			if (!call->args.isEmpty()) {
				ctx.error(call->range, "constructor takes 0 arguments");
			}
			return false;
		}
		int maxArgs = cr->params.count();
		int minArgs = 0;
		for (int i = 0; i < cr->params.count(); i++) {
			if (cr->params[i].defaultValue == nullptr) minArgs = i + 1;
		}
		for (int i = 0; i < call->args.count(); i++) {
			wx::Ref<Type> exp;
			if (i < maxArgs && cr->params[i].typeLiteral != nullptr) {
				exp = ctx.substituteType(cr->params[i].typeLiteral->type, bindings);
				exp = ctx.canonicalizeType(exp, scope);
			}
			call->args[i] = checkExpr(scope, call->args[i], exp);
			if (exp != nullptr && !ctx.isAssignable(exp, call->args[i]->type, call->args[i])) {
				reportTypeMismatch(call->args[i]->range, exp, call->args[i]->type);
			}
		}
		if (call->args.count() < minArgs || call->args.count() > maxArgs) {
			ctx.error(call->range, "incorrect number of arguments in constructor call");
		}
		return cr->canThrow;
	}

	bool checkConstructorArgs(Scope* scope, ClassDecl* cl, Call* call, wx::HashTable<wx::String, wx::Ref<Type>> const& bindings) {
		return checkCreateArgs(scope, findCreateInClass(cl, scope), call, bindings);
	}

	bool checkStructConstructorArgs(Scope* scope, StructDecl* st, Call* call, wx::HashTable<wx::String, wx::Ref<Type>> const& bindings, bool isForeign = false) {
		CreateDecl* cr = nullptr;
		wx::List<Decl*> fields;
		for (int i = 0; i < st->members.count(); i++) {
			if (st->members[i] == nullptr) continue;
			if (st->members[i]->kind == NodeKind::CreateDecl) {
				cr = static_cast<CreateDecl*>(st->members[i].ptr());
				break;
			}
			if (st->members[i]->kind == NodeKind::Decl) {
				fields.append(static_cast<Decl*>(st->members[i].ptr()));
			}
		}
		if (cr == nullptr && isForeign && !call->args.isEmpty()) {
			if (call->args.count() > fields.count()) {
				ctx.error(call->range, "too many arguments in foreign struct initializer");
			}
			for (int i = 0; i < call->args.count(); i++) {
				wx::Ref<Type> exp;
				if (i < fields.count()) {
					exp = fields[i]->type ? fields[i]->type
						: (fields[i]->typeLiteral ? ctx.canonicalizeType(fields[i]->typeLiteral->type, scope) : nullptr);
				}
				call->args[i] = checkExpr(scope, call->args[i], exp);
				if (exp != nullptr && !ctx.isAssignable(exp, call->args[i]->type, call->args[i])) {
					reportTypeMismatch(call->args[i]->range, exp, call->args[i]->type);
				}
			}
			return false;
		}
		return checkCreateArgs(scope, cr, call, bindings);
	}

	wx::Ref<FuncDecl> findFuncDeclForCallee(Scope* scope, wx::Ref<Node> const& callee) {
		if (callee == nullptr) return nullptr;
		wx::Ref<Node> target = callee;
		if (target->kind == NodeKind::GenericArgs) {
			target = static_cast<GenericArgs*>(target.ptr())->target;
		}
		if (target == nullptr) return nullptr;

		if (target->kind == NodeKind::ID) {
			wx::Ref<SymbolInfo> sym = ctx.lookupSymbol(scope, static_cast<ID*>(target.ptr())->symbol);
			if (sym != nullptr && sym->declNode != nullptr && sym->declNode->kind == NodeKind::FuncDecl) {
				return static_cast<FuncDecl*>(sym->declNode.ptr());
			}
		} else if (target->kind == NodeKind::MemberAccess) {
			auto* ma = static_cast<MemberAccess*>(target.ptr());
			wx::Ref<Scope> modScope = tryResolveModuleScope(scope, ma->target);
			if (modScope != nullptr) {
				wx::Ref<SymbolInfo> sym = modScope->lookupLocal(ma->member);
				if (sym != nullptr && sym->declNode != nullptr && sym->declNode->kind == NodeKind::FuncDecl) {
					return static_cast<FuncDecl*>(sym->declNode.ptr());
				}
			}
			wx::Ref<SymbolInfo> typeSym = ma->target ? ctx.resolveTypeSymbol(ma->target->type, scope) : nullptr;
			if (typeSym != nullptr) {
				wx::Ref<SymbolInfo> mem = ctx.lookupMemberInType(typeSym, ma->member);
				if (mem != nullptr && mem->declNode != nullptr && mem->declNode->kind == NodeKind::FuncDecl) {
					return static_cast<FuncDecl*>(mem->declNode.ptr());
				}
			}
		}
		return nullptr;
	}

	wx::Ref<Node> checkSubscript(Scope* scope, Subscript* sub, wx::Ref<Node> const& orig) {
		sub->target = checkExpr(scope, sub->target);
		wx::Ref<Type> tt = sub->target->type ? ctx.canonicalizeType(sub->target->type, scope) : ctx.typeUnknown;

		if (tt->kind == TypeKind::Unknown) {
			sub->index = checkExpr(scope, sub->index);
			orig->type = ctx.typeUnknown;
			return orig;
		}
		wx::Ref<Type> arrElem;
		if (ctx.isArrayType(tt, &arrElem)) {
			sub->index = checkExpr(scope, sub->index, ctx.typeInt);
			if (!ctx.isAssignable(ctx.typeInt, sub->index->type, sub->index)) {
				reportTypeMismatch(sub->index->range, ctx.typeInt, sub->index->type);
			}
			orig->type = arrElem;
			return orig;
		}
		wx::Ref<Type> htKey;
		wx::Ref<Type> htVal;
		if (ctx.isHashTableType(tt, &htKey, &htVal)) {
			sub->index = checkExpr(scope, sub->index, htKey);
			if (!ctx.isAssignable(htKey, sub->index->type, sub->index)) {
				reportTypeMismatch(sub->index->range, htKey, sub->index->type);
			}
			orig->type = htVal;
			return orig;
		}
		if (ctx.typeEquals(tt, ctx.typeString)) {
			sub->index = checkExpr(scope, sub->index, ctx.typeInt);
			if (!ctx.isAssignable(ctx.typeInt, sub->index->type, sub->index)) {
				reportTypeMismatch(sub->index->range, ctx.typeInt, sub->index->type);
			}
			orig->type = ctx.typeByte;
			return orig;
		}
		if (tt->kind == TypeKind::Generic) {
			auto* gt = static_cast<GenericType*>(tt.ptr());
			if (gt->base != nullptr && gt->base->kind == TypeKind::Member) {
				auto* mt = static_cast<MemberType*>(gt->base.ptr());
				if (mt->base != nullptr && mt->base->kind == TypeKind::Unit &&
					static_cast<UnitType*>(mt->base.ptr())->symbol == "C" &&
					mt->member == "Array" && gt->args.count() >= 1) {
					sub->index = checkExpr(scope, sub->index, ctx.typeInt);
					orig->type = gt->args[0];
					return orig;
				}
			}
		}

		sub->index = checkExpr(scope, sub->index);
		ctx.error(sub->range, "type is not subscriptable");
		orig->type = ctx.typeUnknown;
		return orig;
	}

	wx::Ref<Node> checkIf(Scope* scope, If* ifn, wx::Ref<Node> const& orig, wx::Ref<Type> const& expectedType) {
		ifn->condition = checkExpr(scope, ifn->condition, ctx.typeBool);
		if (!ctx.isAssignable(ctx.typeBool, ifn->condition->type, ifn->condition)) {
			reportTypeMismatch(ifn->condition->range, ctx.typeBool, ifn->condition->type);
		}

		wx::List<NarrowFact> thenFacts;
		wx::List<NarrowFact> elseFacts;
		extractNarrowFacts(ifn->condition, thenFacts, elseFacts);

		int savedNarrowCount = narrowStack.count();
		for (int i = 0; i < thenFacts.count(); i++) narrowStack.append(thenFacts[i]);
		ifn->thenBranch = checkBranch(scope, ifn->thenBranch, expectedType);
		while (narrowStack.count() > savedNarrowCount) narrowStack.removeLast();

		if (ifn->elseBranch != nullptr) {
			for (int i = 0; i < elseFacts.count(); i++) narrowStack.append(elseFacts[i]);
			ifn->elseBranch = checkBranch(scope, ifn->elseBranch, expectedType);
			while (narrowStack.count() > savedNarrowCount) narrowStack.removeLast();
		}

		if (ifn->elseBranch != nullptr && ifn->thenBranch->kind != NodeKind::Block && ifn->elseBranch->kind != NodeKind::Block) {
			wx::Ref<Type> thenT = ifn->thenBranch->type ? ifn->thenBranch->type : ctx.typeVoid;
			wx::Ref<Type> elseT = ifn->elseBranch->type ? ifn->elseBranch->type : ctx.typeVoid;
			wx::Ref<Type> chosen = thenT;
			if (!ctx.isAssignable(thenT, elseT, ifn->elseBranch)) {
				if (ctx.isAssignable(elseT, thenT, ifn->thenBranch)) {
					chosen = elseT;
				} else if (ctx.typeEquals(thenT, ctx.typeNull) && !ctx.typeEquals(elseT, ctx.typeNull)) {
					chosen = ctx.isOptionalType(elseT) ? elseT : wx::Ref<Type>(new OptionalType(elseT));
				} else if (ctx.typeEquals(elseT, ctx.typeNull) && !ctx.typeEquals(thenT, ctx.typeNull)) {
					chosen = ctx.isOptionalType(thenT) ? thenT : wx::Ref<Type>(new OptionalType(thenT));
				} else {
					bool foundCommon = false;
					wx::Ref<Type> curType = ctx.canonicalizeType(thenT, scope);
					if (ctx.isOptionalType(curType)) {
						curType = ctx.unwrapOptional(curType);
					}
					int guard = 0;
					while (curType != nullptr && guard < 64) {
						guard++;
						wx::Ref<SymbolInfo> curSym = ctx.resolveTypeSymbol(curType, scope);
						if (curSym == nullptr || curSym->kind != SymbolKind::Class ||
							curSym->declNode == nullptr || curSym->declNode->kind != NodeKind::ClassDecl) {
							break;
						}
						auto* cl = static_cast<ClassDecl*>(curSym->declNode.ptr());
						if (cl->baseType == nullptr || cl->baseType->type == nullptr) {
							break;
						}
						wx::Ref<Type> nextType = ctx.canonicalizeType(cl->baseType->type, curSym->declScope ? curSym->declScope : scope);
						wx::Ref<Type> cand = (ctx.isOptionalType(thenT) || ctx.isOptionalType(elseT)) ? wx::Ref<Type>(new OptionalType(nextType)) : nextType;
						if (ctx.isAssignable(cand, elseT, ifn->elseBranch)) {
							chosen = cand;
							foundCommon = true;
							break;
						}
						curType = nextType;
					}
					if (!foundCommon && expectedType != nullptr && !ctx.isVoidType(expectedType) &&
						ctx.isAssignable(expectedType, thenT, ifn->thenBranch) &&
						ctx.isAssignable(expectedType, elseT, ifn->elseBranch)) {
						chosen = expectedType;
					}
				}
			}
			orig->type = chosen;
			if (!ctx.isAssignable(orig->type, elseT, ifn->elseBranch)) {
				reportTypeMismatch(ifn->elseBranch->range, orig->type, elseT);
			}
		} else {
			orig->type = ctx.typeVoid;
		}
		return orig;
	}

	wx::Ref<Node> checkSwitch(Scope* scope, Switch* sw, wx::Ref<Node> const& orig, wx::Ref<Type> const& expectedType) {
		sw->target = checkExpr(scope, sw->target);
		wx::Ref<Type> resultType;
		bool hasExprBodies = false;

		for (int i = 0; i < sw->cases.count(); i++) {
			for (int j = 0; j < sw->cases[i].patterns.count(); j++) {
				sw->cases[i].patterns[j] = checkExpr(scope, sw->cases[i].patterns[j], sw->target->type);
				if (!ctx.isAssignable(sw->target->type, sw->cases[i].patterns[j]->type, sw->cases[i].patterns[j])) {
					reportTypeMismatch(sw->cases[i].patterns[j]->range, sw->target->type, sw->cases[i].patterns[j]->type);
				}
			}
			sw->cases[i].body = checkBranch(scope, sw->cases[i].body, expectedType);
			if (sw->cases[i].body != nullptr && sw->cases[i].body->kind != NodeKind::Block) {
				hasExprBodies = true;
				if (resultType == nullptr) {
					resultType = sw->cases[i].body->type;
				} else if (!ctx.isAssignable(resultType, sw->cases[i].body->type, sw->cases[i].body)) {
					reportTypeMismatch(sw->cases[i].body->range, resultType, sw->cases[i].body->type);
				}
			}
		}

		orig->type = hasExprBodies && resultType ? resultType : ctx.typeVoid;
		return orig;
	}

	wx::Ref<Node> checkBranch(Scope* scope, wx::Ref<Node> const& branch, wx::Ref<Type> const& expectedType) {
		if (branch == nullptr) return nullptr;
		if (branch->kind == NodeKind::Block) {
			return checkBlock(scope, branch, ScopeKind::Block);
		}
		return checkExpr(scope, branch, expectedType);
	}

	// Narrowing helpers
	wx::String buildAccessPath(wx::Ref<Node> const& node) const {
		if (node == nullptr) return "";
		if (node->kind == NodeKind::ID) {
			return static_cast<ID*>(node.ptr())->symbol;
		}
		if (node->kind == NodeKind::MemberAccess) {
			auto* ma = static_cast<MemberAccess*>(node.ptr());
			wx::String base = buildAccessPath(ma->target);
			if (base.isEmpty()) return "";
			base.append(".");
			base.append(ma->member);
			return base;
		}
		return "";
	}

	wx::Ref<Type> lookupNarrowedType(wx::String const& path) const {
		for (int i = narrowStack.count() - 1; i >= 0; i--) {
			if (narrowStack[i].path == path) {
				return narrowStack[i].type;
			}
		}
		return nullptr;
	}

	bool branchAlwaysExits(wx::Ref<Node> const& branch) const {
		if (branch == nullptr) return false;
		if (branch->kind == NodeKind::Return || branch->kind == NodeKind::Break || branch->kind == NodeKind::Continue) {
			return true;
		}
		if (branch->kind == NodeKind::Block) {
			auto* blk = static_cast<Block*>(branch.ptr());
			return !blk->body.isEmpty() && branchAlwaysExits(blk->body.getLast());
		}
		if (branch->kind == NodeKind::If) {
			auto* ifn = static_cast<If*>(branch.ptr());
			return ifn->elseBranch != nullptr && branchAlwaysExits(ifn->thenBranch) && branchAlwaysExits(ifn->elseBranch);
		}
		return false;
	}

	void extractNarrowFacts(wx::Ref<Node> const& cond, wx::List<NarrowFact>& thenFacts, wx::List<NarrowFact>& elseFacts) {
		if (cond == nullptr) return;
		if (cond->kind == NodeKind::ParenExpr) {
			extractNarrowFacts(static_cast<ParenExpr*>(cond.ptr())->expr, thenFacts, elseFacts);
			return;
		}
		if (cond->kind == NodeKind::UnOp) {
			auto* uo = static_cast<UnOp*>(cond.ptr());
			if (uo->op == Op::LogicNot) {
				extractNarrowFacts(uo->expr, elseFacts, thenFacts);
			}
			return;
		}
		if (cond->kind == NodeKind::TypeCheck) {
			auto* tc = static_cast<TypeCheck*>(cond.ptr());
			wx::String path = buildAccessPath(tc->expr);
			if (!path.isEmpty() && tc->typeLiteral != nullptr && tc->typeLiteral->type != nullptr) {
				thenFacts.append(NarrowFact{path, tc->typeLiteral->type});
			}
			return;
		}
		if (cond->kind == NodeKind::BinOp) {
			auto* bo = static_cast<BinOp*>(cond.ptr());
			if (bo->op == Op::LogicAnd) {
				wx::List<NarrowFact> unused1, unused2;
				extractNarrowFacts(bo->left, thenFacts, unused1);
				extractNarrowFacts(bo->right, thenFacts, unused2);
				return;
			}
			if (bo->op == Op::LogicOr) {
				wx::List<NarrowFact> unused1, unused2;
				extractNarrowFacts(bo->left, unused1, elseFacts);
				extractNarrowFacts(bo->right, unused2, elseFacts);
				return;
			}
			if (bo->op == Op::NotEqual || bo->op == Op::Equal) {
				wx::Ref<Node> exprSide;
				bool isNullCheck = false;
				if (bo->right != nullptr && bo->right->kind == NodeKind::NullLiteral) {
					exprSide = bo->left;
					isNullCheck = true;
				} else if (bo->left != nullptr && bo->left->kind == NodeKind::NullLiteral) {
					exprSide = bo->right;
					isNullCheck = true;
				}
				if (isNullCheck && exprSide != nullptr && ctx.isOptionalType(exprSide->type)) {
					wx::String path = buildAccessPath(exprSide);
					if (!path.isEmpty()) {
						wx::Ref<Type> unwrapped = ctx.unwrapOptional(exprSide->type);
						if (bo->op == Op::NotEqual) {
							thenFacts.append(NarrowFact{path, unwrapped});
						} else {
							elseFacts.append(NarrowFact{path, unwrapped});
						}
					}
				}
			}
		}
	}

	void checkTypeDefaults(Scope* scope, wx::Ref<Type> const& type) {
		if (type == nullptr) return;
		if (type->kind == TypeKind::Tuple) {
			auto* tt = static_cast<TupleType*>(type.ptr());
			for (int i = 0; i < tt->elements.count(); i++) {
				if (tt->elements[i].defaultValue != nullptr) {
					wx::Ref<Type> fieldType = ctx.canonicalizeType(tt->elements[i].type, scope);
					tt->elements[i].defaultValue = checkExpr(scope, tt->elements[i].defaultValue, fieldType);
					if (!ctx.isAssignable(fieldType, tt->elements[i].defaultValue->type, tt->elements[i].defaultValue)) {
						reportTypeMismatch(tt->elements[i].defaultValue->range, fieldType, tt->elements[i].defaultValue->type);
					}
				}
			}
		} else if (type->kind == TypeKind::Paren) {
			checkTypeDefaults(scope, static_cast<ParenType*>(type.ptr())->inner);
		}
	}

	void reportTypeMismatch(Range range, wx::Ref<Type> const& expected, wx::Ref<Type> const& actual) {
		wx::String msg("type mismatch: expected '");
		msg.append(typeToString(expected));
		msg.append("', got '");
		msg.append(typeToString(actual));
		msg.append("'");
		ctx.error(range, msg);
	}

	// ---- Generic Materialization & AST Cloning ----

	wx::String buildInstantiationKey(
		void const* declPtr,
		wx::List<wx::Ref<Type>> const& ownerArgs,
		wx::List<wx::Ref<Type>> const& args
	) const {
		char buf[64];
		snprintf(buf, sizeof(buf), "%p", declPtr);
		wx::String key(buf);
		if (!ownerArgs.isEmpty()) {
			key.append("[");
			for (int i = 0; i < ownerArgs.count(); i++) {
				if (i > 0) key.append(",");
				key.append(typeToString(ownerArgs[i]));
			}
			key.append("]");
		}
		key.append("<");
		for (int i = 0; i < args.count(); i++) {
			if (i > 0) key.append(",");
			key.append(typeToString(args[i]));
		}
		key.append(">");
		return key;
	}

	void ensureMaterializedType(Scope* scope, wx::Ref<Type> const& type, Range range) {
		if (type == nullptr) return;
		switch (type->kind) {
			case TypeKind::Generic: {
				auto* gt = static_cast<GenericType*>(type.ptr());
				ensureMaterializedType(scope, gt->base, range);
				for (int i = 0; i < gt->args.count(); i++) {
					ensureMaterializedType(scope, gt->args[i], range);
				}
				wx::Ref<SymbolInfo> baseSym = ctx.resolveTypeSymbol(gt->base, scope);
				if (baseSym != nullptr && (baseSym->kind == SymbolKind::Class || baseSym->kind == SymbolKind::Struct) &&
					baseSym->declNode != nullptr) {
					materializeType(scope, baseSym, gt->args, range);
				}
				break;
			}
			case TypeKind::Optional:
				ensureMaterializedType(scope, static_cast<OptionalType*>(type.ptr())->inner, range);
				break;
			case TypeKind::Error:
				ensureMaterializedType(scope, static_cast<ErrorType*>(type.ptr())->inner, range);
				break;
			case TypeKind::Array:
				ensureMaterializedType(scope, static_cast<ArrayType*>(type.ptr())->element, range);
				break;
			case TypeKind::HashTable: {
				auto* ht = static_cast<HashTableType*>(type.ptr());
				ensureMaterializedType(scope, ht->key, range);
				ensureMaterializedType(scope, ht->value, range);
				break;
			}
			case TypeKind::Paren:
				ensureMaterializedType(scope, static_cast<ParenType*>(type.ptr())->inner, range);
				break;
			case TypeKind::Tuple: {
				auto* tt = static_cast<TupleType*>(type.ptr());
				for (int i = 0; i < tt->elements.count(); i++) {
					ensureMaterializedType(scope, tt->elements[i].type, range);
				}
				break;
			}
			case TypeKind::Closure: {
				auto* ct = static_cast<ClosureType*>(type.ptr());
				for (int i = 0; i < ct->params.count(); i++) {
					ensureMaterializedType(scope, ct->params[i], range);
				}
				ensureMaterializedType(scope, ct->returnType, range);
				break;
			}
			default:
				break;
		}
	}

	bool findMemberAndOwner(
		Scope* scope,
		wx::Ref<Type> const& receiverType,
		wx::String const& memberName,
		Range range,
		wx::Ref<SymbolInfo>& outOrigOwnerSym,
		wx::Ref<SymbolInfo>& outMatOwnerSym,
		wx::Ref<SymbolInfo>& outMemSym,
		wx::Ref<Type>& outMemberType
	) {
		wx::Ref<Type> curType = receiverType;
		int guard = 0;
		while (curType != nullptr && guard < 64) {
			guard++;
			wx::Ref<SymbolInfo> curSym = ctx.resolveTypeSymbol(curType, scope);
			if (curSym == nullptr) break;

			wx::HashTable<wx::String, wx::Ref<Type>> bindings;
			wx::Ref<SymbolInfo> matSym;

			if (curType->kind == TypeKind::Generic &&
				(curSym->kind == SymbolKind::Class || curSym->kind == SymbolKind::Struct) &&
				curSym->declNode != nullptr) {
				auto* gt = static_cast<GenericType*>(curType.ptr());
				matSym = materializeType(scope, curSym, gt->args, range);

				wx::List<wx::String>* tparams = nullptr;
				if (curSym->declNode->kind == NodeKind::ClassDecl) {
					tparams = &static_cast<ClassDecl*>(curSym->declNode.ptr())->typeParams;
				} else if (curSym->declNode->kind == NodeKind::StructDecl) {
					tparams = &static_cast<StructDecl*>(curSym->declNode.ptr())->typeParams;
				}
				if (tparams != nullptr && tparams->count() == gt->args.count()) {
					for (int i = 0; i < tparams->count(); i++) {
						bindings.set((*tparams)[i], gt->args[i]);
					}
				}
			}

			wx::Ref<SymbolInfo> searchSym = matSym ? matSym : curSym;
			if (searchSym->memberScope != nullptr) {
				wx::Ref<SymbolInfo> direct = searchSym->memberScope->lookupLocal(memberName);
				if (direct != nullptr) {
					outOrigOwnerSym = curSym;
					outMatOwnerSym = matSym ? matSym : curSym;
					outMemSym = direct;
					wx::Ref<Type> mt = direct->type ? direct->type : ctx.typeUnknown;
					if (matSym == nullptr && !bindings.isEmpty()) {
						mt = ctx.substituteType(mt, bindings);
					}
					outMemberType = ctx.canonicalizeType(mt, searchSym->memberScope.ptr());
					return true;
				}
			}

			if (curSym->declNode != nullptr && curSym->declNode->kind == NodeKind::ClassDecl) {
				auto* cl = static_cast<ClassDecl*>(curSym->declNode.ptr());
				if (cl->baseType != nullptr && cl->baseType->type != nullptr) {
					wx::Ref<Type> nextType = ctx.substituteType(cl->baseType->type, bindings);
					curType = ctx.canonicalizeType(nextType, curSym->declScope ? curSym->declScope : scope);
					continue;
				}
			}
			break;
		}
		return false;
	}

	bool lookupMemberInTypeWithSubstitution(
		Scope* scope,
		wx::Ref<Type> const& receiverType,
		wx::String const& memberName,
		Range range,
		wx::Ref<SymbolInfo>& outMemSym,
		wx::Ref<Type>& outMemberType
	) {
		wx::Ref<SymbolInfo> origOwner;
		wx::Ref<SymbolInfo> matOwner;
		return findMemberAndOwner(scope, receiverType, memberName, range, origOwner, matOwner, outMemSym, outMemberType);
	}

	wx::Ref<SymbolInfo> materializeType(
		Scope* useScope,
		wx::Ref<SymbolInfo> const& baseSym,
		wx::List<wx::Ref<Type>> const& args,
		Range range
	) {
		if (baseSym == nullptr || baseSym->declNode == nullptr) return nullptr;

		wx::List<wx::String>* typeParams = nullptr;
		if (baseSym->declNode->kind == NodeKind::ClassDecl) {
			typeParams = &static_cast<ClassDecl*>(baseSym->declNode.ptr())->typeParams;
		} else if (baseSym->declNode->kind == NodeKind::StructDecl) {
			typeParams = &static_cast<StructDecl*>(baseSym->declNode.ptr())->typeParams;
		} else {
			return nullptr;
		}

		if (typeParams->isEmpty()) {
			if (!args.isEmpty()) {
				ctx.error(range, "type is not generic");
			}
			return nullptr;
		}
		if (args.count() != typeParams->count()) {
			ctx.error(range, "incorrect number of generic type arguments");
			return nullptr;
		}
		if (baseSym->name == "WeakRef" && baseSym->modulePath.isEmpty() && args.count() == 1) {
			if (args[0] != nullptr && args[0]->kind != TypeKind::Unknown && !ctx.isReferenceType(args[0], useScope)) {
				ctx.error(range, "WeakRef type argument must be a reference type");
			}
		}
		for (int i = 0; i < args.count(); i++) {
			if (args[i] == nullptr || args[i]->kind == TypeKind::Unknown || ctx.containsGenericParam(useScope, args[i])) {
				return nullptr;
			}
		}

		wx::List<wx::Ref<Type>> emptyOwnerArgs;
		wx::String key = buildInstantiationKey(baseSym->declNode.ptr(), emptyOwnerArgs, args);
		wx::Ref<SymbolInfo>* cached = materializedTypes.getOrNull(key);
		if (cached != nullptr) {
			return *cached;
		}

		wx::HashTable<wx::String, wx::Ref<Type>> bindings;
		for (int i = 0; i < typeParams->count(); i++) {
			bindings.set((*typeParams)[i], args[i]);
		}

		wx::Ref<Node> clonedDecl = cloneAndSubRootDecl(baseSym->declNode, bindings);

		wx::Ref<Type> baseType = baseSym->type ? baseSym->type : wx::Ref<Type>(new UnitType(baseSym->name));
		wx::Ref<SymbolInfo> matSym = new SymbolInfo(baseSym->name, baseSym->kind, baseSym->range);
		matSym->type = new GenericType(baseType, args);
		matSym->declNode = clonedDecl;
		matSym->declScope = baseSym->declScope ? baseSym->declScope : ctx.rootScope.ptr();
		matSym->modulePath = baseSym->modulePath;
		matSym->isOpen = baseSym->isOpen;
		matSym->memberScope = new Scope(ScopeKind::TypeBody, matSym->declScope);
		matSym->memberScope->ownerType = matSym;

		wx::List<wx::Ref<Node>>* members = nullptr;
		if (clonedDecl->kind == NodeKind::ClassDecl) {
			auto* c = static_cast<ClassDecl*>(clonedDecl.ptr());
			c->typeParams.clear();
			c->materializedTypeArgs = args;
			c->modulePath = baseSym->modulePath;
			c->type = matSym->type;
			members = &c->members;
		} else if (clonedDecl->kind == NodeKind::StructDecl) {
			auto* s = static_cast<StructDecl*>(clonedDecl.ptr());
			s->typeParams.clear();
			s->materializedTypeArgs = args;
			s->modulePath = baseSym->modulePath;
			s->type = matSym->type;
			members = &s->members;
		}

		if (members != nullptr) {
			for (int i = 0; i < members->count(); i++) {
				wx::Ref<Node> m = (*members)[i];
				if (m == nullptr) continue;
				wx::Ref<SymbolInfo> ms;
				if (m->kind == NodeKind::Decl) {
					auto* dl = static_cast<Decl*>(m.ptr());
					ms = new SymbolInfo(dl->symbol, SymbolKind::Var, dl->range);
					ms->declNode = m;
					ms->declScope = matSym->memberScope.ptr();
					ms->ownerTypeName = matSym->name;
					ms->modulePath = matSym->modulePath;
					if (dl->typeLiteral != nullptr) {
						ms->type = ctx.canonicalizeType(dl->typeLiteral->type, matSym->memberScope.ptr());
					}
				} else if (m->kind == NodeKind::PropertyDecl) {
					auto* prop = static_cast<PropertyDecl*>(m.ptr());
					ms = new SymbolInfo(prop->symbol, SymbolKind::Property, prop->range);
					ms->declNode = m;
					ms->declScope = matSym->memberScope.ptr();
					ms->ownerTypeName = matSym->name;
					ms->modulePath = matSym->modulePath;
					if (prop->typeLiteral != nullptr) {
						ms->type = ctx.canonicalizeType(prop->typeLiteral->type, matSym->memberScope.ptr());
					}
				} else if (m->kind == NodeKind::FuncDecl) {
					auto* fn = static_cast<FuncDecl*>(m.ptr());
					ms = new SymbolInfo(fn->name, SymbolKind::Func, fn->range);
					ms->declNode = m;
					ms->declScope = matSym->memberScope.ptr();
					ms->ownerTypeName = matSym->name;
					ms->modulePath = matSym->modulePath;
					ms->isOpen = fn->isOpen;
					ms->isOverride = fn->isOverride;

					wx::Ref<Scope> sigScope = new Scope(ScopeKind::Function, matSym->memberScope.ptr());
					for (int p = 0; p < fn->typeParams.count(); p++) {
						wx::Ref<SymbolInfo> gp = new SymbolInfo(fn->typeParams[p], SymbolKind::GenericParam, fn->range);
						gp->type = new UnitType(fn->typeParams[p]);
						sigScope->define(gp);
					}
					ms->type = buildFuncType(sigScope.ptr(), fn);
				} else {
					continue;
				}
				matSym->memberScope->define(ms);
			}
		}

		// Register before checking members to break cycles on recursive generics (e.g. Node<T>)
		materializedTypes.set(key, matSym);

		wx::Ref<SymbolInfo> savedOwner = currentOwnerType;
		wx::Ref<Type> savedRet = currentReturnType;
		bool savedThrow = currentCanThrow;
		bool savedInFn = inFunction;
		wx::List<NarrowFact> savedNarrow = narrowStack;
		wx::List<wx::Ref<Type>> savedCollected = collectedReturnTypes;

		narrowStack.clear();
		collectedReturnTypes.clear();
		inFunction = false;
		currentReturnType = nullptr;
		currentCanThrow = true;

		if (clonedDecl->kind == NodeKind::ClassDecl) {
			checkClassDeclWithSym(matSym->declScope, clonedDecl, matSym);
		} else {
			checkStructDeclWithSym(matSym->declScope, clonedDecl, matSym);
		}

		currentOwnerType = savedOwner;
		currentReturnType = savedRet;
		currentCanThrow = savedThrow;
		inFunction = savedInFn;
		narrowStack = savedNarrow;
		collectedReturnTypes = savedCollected;

		materializedTopDecls.append(clonedDecl);
		return matSym;
	}

	wx::Ref<Type> materializeFunc(
		Scope* useScope,
		wx::Ref<SymbolInfo> const& fnSym,
		wx::Ref<SymbolInfo> const& ownerMatSym,
		wx::Ref<SymbolInfo> const& origOwnerSym,
		wx::List<wx::Ref<Type>> const& methodArgs,
		Range range
	) {
		if (fnSym == nullptr || fnSym->declNode == nullptr || fnSym->declNode->kind != NodeKind::FuncDecl) {
			return ctx.typeUnknown;
		}
		auto* fn = static_cast<FuncDecl*>(fnSym->declNode.ptr());
		if (fn->typeParams.isEmpty()) {
			if (!methodArgs.isEmpty()) {
				ctx.error(range, "function is not generic");
			}
			return fnSym->type ? fnSym->type : ctx.typeUnknown;
		}
		if (methodArgs.count() != fn->typeParams.count()) {
			ctx.error(range, "incorrect number of generic type arguments");
			return ctx.typeUnknown;
		}
		for (int i = 0; i < methodArgs.count(); i++) {
			if (methodArgs[i] == nullptr || methodArgs[i]->kind == TypeKind::Unknown || ctx.containsGenericParam(useScope, methodArgs[i])) {
				return fnSym->type ? fnSym->type : ctx.typeUnknown;
			}
		}

		wx::List<wx::Ref<Type>> ownerArgs;
		wx::HashTable<wx::String, wx::Ref<Type>> bindings;
		if (ownerMatSym != nullptr && ownerMatSym->type != nullptr && ownerMatSym->type->kind == TypeKind::Generic) {
			ownerArgs = static_cast<GenericType*>(ownerMatSym->type.ptr())->args;
			if (origOwnerSym != nullptr && origOwnerSym->declNode != nullptr) {
				wx::List<wx::String>* ownerParams = nullptr;
				if (origOwnerSym->declNode->kind == NodeKind::ClassDecl) {
					ownerParams = &static_cast<ClassDecl*>(origOwnerSym->declNode.ptr())->typeParams;
				} else if (origOwnerSym->declNode->kind == NodeKind::StructDecl) {
					ownerParams = &static_cast<StructDecl*>(origOwnerSym->declNode.ptr())->typeParams;
				}
				if (ownerParams != nullptr && ownerParams->count() == ownerArgs.count()) {
					for (int i = 0; i < ownerParams->count(); i++) {
						bindings.set((*ownerParams)[i], ownerArgs[i]);
					}
				}
			}
		}
		for (int i = 0; i < fn->typeParams.count(); i++) {
			bindings.set(fn->typeParams[i], methodArgs[i]);
		}

		wx::String key = buildInstantiationKey(fn, ownerArgs, methodArgs);
		wx::Ref<Type>* cached = materializedFuncs.getOrNull(key);
		if (cached != nullptr) {
			return *cached;
		}

		Scope* defScope = ownerMatSym ? ownerMatSym->memberScope.ptr() : (fnSym->declScope ? fnSym->declScope : ctx.rootScope.ptr());
		wx::Ref<Node> clonedNode = cloneAndSubRootDecl(fnSym->declNode, bindings);
		auto* clonedFn = static_cast<FuncDecl*>(clonedNode.ptr());
		clonedFn->typeParams.clear();
		clonedFn->materializedTypeArgs = methodArgs;
		clonedFn->modulePath = fnSym->modulePath;

		wx::Ref<Type> concreteType = buildFuncType(defScope, clonedFn);
		materializedFuncs.set(key, concreteType);

		wx::Ref<SymbolInfo> savedOwner = currentOwnerType;
		wx::Ref<Type> savedRet = currentReturnType;
		bool savedThrow = currentCanThrow;
		bool savedInFn = inFunction;
		wx::List<NarrowFact> savedNarrow = narrowStack;
		wx::List<wx::Ref<Type>> savedCollected = collectedReturnTypes;

		if (ownerMatSym != nullptr) {
			currentOwnerType = ownerMatSym;
		}
		narrowStack.clear();
		collectedReturnTypes.clear();

		checkFuncDecl(defScope, clonedNode);

		currentOwnerType = savedOwner;
		currentReturnType = savedRet;
		currentCanThrow = savedThrow;
		inFunction = savedInFn;
		narrowStack = savedNarrow;
		collectedReturnTypes = savedCollected;

		if (ownerMatSym != nullptr && ownerMatSym->declNode != nullptr) {
			if (ownerMatSym->declNode->kind == NodeKind::ClassDecl) {
				static_cast<ClassDecl*>(ownerMatSym->declNode.ptr())->members.append(clonedNode);
			} else if (ownerMatSym->declNode->kind == NodeKind::StructDecl) {
				static_cast<StructDecl*>(ownerMatSym->declNode.ptr())->members.append(clonedNode);
			}
		} else if (origOwnerSym != nullptr && origOwnerSym->declNode != nullptr) {
			if (origOwnerSym->declNode->kind == NodeKind::ClassDecl) {
				static_cast<ClassDecl*>(origOwnerSym->declNode.ptr())->members.append(clonedNode);
			} else if (origOwnerSym->declNode->kind == NodeKind::StructDecl) {
				static_cast<StructDecl*>(origOwnerSym->declNode.ptr())->members.append(clonedNode);
			}
		} else {
			materializedTopDecls.append(clonedNode);
		}

		return clonedFn->type ? clonedFn->type : concreteType;
	}

	wx::HashTable<wx::String, wx::Ref<Type>> filterBindings(
		wx::HashTable<wx::String, wx::Ref<Type>> const& bindings,
		wx::List<wx::String> const& shadowed
	) {
		if (shadowed.isEmpty() || bindings.isEmpty()) return bindings;
		wx::HashTable<wx::String, wx::Ref<Type>> filtered = bindings;
		for (int i = 0; i < shadowed.count(); i++) {
			filtered.remove(shadowed[i]);
		}
		return filtered;
	}

	wx::Ref<TypeLiteral> cloneAndSubTypeLit(
		wx::Ref<TypeLiteral> const& tl,
		wx::HashTable<wx::String, wx::Ref<Type>> const& bindings
	) {
		if (tl == nullptr) return nullptr;
		return new TypeLiteral(tl->range, ctx.substituteType(tl->type, bindings));
	}

	wx::List<FuncParam> cloneAndSubParams(
		wx::List<FuncParam> const& params,
		wx::HashTable<wx::String, wx::Ref<Type>> const& bindings
	) {
		wx::List<FuncParam> out;
		for (int i = 0; i < params.count(); i++) {
			FuncParam p;
			p.range = params[i].range;
			p.name = params[i].name;
			p.typeLiteral = cloneAndSubTypeLit(params[i].typeLiteral, bindings);
			p.defaultValue = cloneAndSubNode(params[i].defaultValue, bindings);
			out.append(p);
		}
		return out;
	}

	wx::Ref<Node> cloneAndSubRootDecl(
		wx::Ref<Node> const& node,
		wx::HashTable<wx::String, wx::Ref<Type>> const& bindings
	) {
		if (node == nullptr) return nullptr;
		if (node->kind == NodeKind::FuncDecl) {
			auto* fn = static_cast<FuncDecl*>(node.ptr());
			return new FuncDecl(
				fn->range,
				fn->name,
				fn->typeParams,
				cloneAndSubParams(fn->params, bindings),
				cloneAndSubTypeLit(fn->returnType, bindings),
				fn->canThrow,
				fn->isOpen,
				fn->isOverride,
				cloneAndSubNode(fn->body, bindings)
			);
		}
		if (node->kind == NodeKind::ClassDecl) {
			auto* cl = static_cast<ClassDecl*>(node.ptr());
			wx::List<wx::Ref<Node>> members;
			for (int i = 0; i < cl->members.count(); i++) {
				members.append(cloneAndSubNode(cl->members[i], bindings));
			}
			return new ClassDecl(
				cl->range,
				cl->name,
				cl->typeParams,
				cl->isOpen,
				cloneAndSubTypeLit(cl->baseType, bindings),
				members
			);
		}
		if (node->kind == NodeKind::StructDecl) {
			auto* st = static_cast<StructDecl*>(node.ptr());
			wx::List<wx::Ref<Node>> members;
			for (int i = 0; i < st->members.count(); i++) {
				members.append(cloneAndSubNode(st->members[i], bindings));
			}
			return new StructDecl(st->range, st->name, st->typeParams, members);
		}
		return cloneAndSubNode(node, bindings);
	}

	wx::Ref<Node> cloneAndSubNode(
		wx::Ref<Node> const& node,
		wx::HashTable<wx::String, wx::Ref<Type>> const& bindings
	) {
		if (node == nullptr) return nullptr;
		Range r = node->range;

		switch (node->kind) {
			case NodeKind::Block: {
				auto* b = static_cast<Block*>(node.ptr());
				wx::List<wx::Ref<Node>> body;
				for (int i = 0; i < b->body.count(); i++) {
					body.append(cloneAndSubNode(b->body[i], bindings));
				}
				return new Block(r, body);
			}
			case NodeKind::NullLiteral:
				return new NullLiteral(r);
			case NodeKind::BoolLiteral:
				return new BoolLiteral(r, static_cast<BoolLiteral*>(node.ptr())->value);
			case NodeKind::ByteLiteral:
				return new ByteLiteral(r, static_cast<ByteLiteral*>(node.ptr())->value);
			case NodeKind::IntLiteral:
				return new IntLiteral(r, static_cast<IntLiteral*>(node.ptr())->value);
			case NodeKind::FloatLiteral:
				return new FloatLiteral(r, static_cast<FloatLiteral*>(node.ptr())->value);
			case NodeKind::StringLiteral:
				return new StringLiteral(r, static_cast<StringLiteral*>(node.ptr())->value);
			case NodeKind::StringInterp: {
				auto* s = static_cast<StringInterp*>(node.ptr());
				wx::List<wx::Ref<Node>> parts;
				for (int i = 0; i < s->parts.count(); i++) {
					parts.append(cloneAndSubNode(s->parts[i], bindings));
				}
				return new StringInterp(r, parts);
			}
			case NodeKind::ListLiteral: {
				auto* l = static_cast<ListLiteral*>(node.ptr());
				wx::List<wx::Ref<Node>> items;
				for (int i = 0; i < l->items.count(); i++) {
					items.append(cloneAndSubNode(l->items[i], bindings));
				}
				return new ListLiteral(r, items);
			}
			case NodeKind::HashTableLiteral: {
				auto* h = static_cast<HashTableLiteral*>(node.ptr());
				wx::List<HashTableEntry> entries;
				for (int i = 0; i < h->entries.count(); i++) {
					entries.append(HashTableEntry{
						cloneAndSubNode(h->entries[i].key, bindings),
						cloneAndSubNode(h->entries[i].value, bindings)
					});
				}
				return new HashTableLiteral(r, entries);
			}
			case NodeKind::TupleLiteral: {
				auto* t = static_cast<TupleLiteral*>(node.ptr());
				wx::List<TupleEntry> entries;
				for (int i = 0; i < t->entries.count(); i++) {
					entries.append(TupleEntry{t->entries[i].name, cloneAndSubNode(t->entries[i].value, bindings)});
				}
				return new TupleLiteral(r, entries);
			}
			case NodeKind::ParenExpr:
				return new ParenExpr(r, cloneAndSubNode(static_cast<ParenExpr*>(node.ptr())->expr, bindings));
			case NodeKind::TypeLiteral:
				return cloneAndSubTypeLit(wx::Ref<TypeLiteral>(static_cast<TypeLiteral*>(node.ptr())), bindings);
			case NodeKind::ClosureLiteral: {
				auto* c = static_cast<ClosureLiteral*>(node.ptr());
				wx::List<ClosureParam> ps;
				for (int i = 0; i < c->params.count(); i++) {
					ps.append(ClosureParam{
						c->params[i].range,
						c->params[i].name,
						cloneAndSubTypeLit(c->params[i].typeLiteral, bindings)
					});
				}
				return new ClosureLiteral(r, ps, cloneAndSubTypeLit(c->returnType, bindings), cloneAndSubNode(c->body, bindings));
			}
			case NodeKind::ID:
				return new ID(r, static_cast<ID*>(node.ptr())->symbol);
			case NodeKind::ImplicitMember:
				return new ImplicitMember(r, static_cast<ImplicitMember*>(node.ptr())->symbol);
			case NodeKind::BinOp: {
				auto* bo = static_cast<BinOp*>(node.ptr());
				return new BinOp(r, bo->op, cloneAndSubNode(bo->left, bindings), cloneAndSubNode(bo->right, bindings));
			}
			case NodeKind::UnOp: {
				auto* uo = static_cast<UnOp*>(node.ptr());
				return new UnOp(r, uo->op, cloneAndSubNode(uo->expr, bindings));
			}
			case NodeKind::TypeCheck: {
				auto* tc = static_cast<TypeCheck*>(node.ptr());
				return new TypeCheck(r, cloneAndSubNode(tc->expr, bindings), cloneAndSubTypeLit(tc->typeLiteral, bindings));
			}
			case NodeKind::TypeCast: {
				auto* tc = static_cast<TypeCast*>(node.ptr());
				return new TypeCast(r, cloneAndSubNode(tc->expr, bindings), cloneAndSubTypeLit(tc->typeLiteral, bindings));
			}
			case NodeKind::MemberAccess: {
				auto* ma = static_cast<MemberAccess*>(node.ptr());
				return new MemberAccess(r, cloneAndSubNode(ma->target, bindings), ma->member);
			}
			case NodeKind::GenericArgs: {
				auto* ga = static_cast<GenericArgs*>(node.ptr());
				wx::List<wx::Ref<TypeLiteral>> args;
				for (int i = 0; i < ga->args.count(); i++) {
					args.append(cloneAndSubTypeLit(ga->args[i], bindings));
				}
				return new GenericArgs(r, cloneAndSubNode(ga->target, bindings), args);
			}
			case NodeKind::Call: {
				auto* c = static_cast<Call*>(node.ptr());
				wx::List<wx::Ref<Node>> args;
				for (int i = 0; i < c->args.count(); i++) {
					args.append(cloneAndSubNode(c->args[i], bindings));
				}
				return new Call(r, cloneAndSubNode(c->callee, bindings), args);
			}
			case NodeKind::Subscript: {
				auto* s = static_cast<Subscript*>(node.ptr());
				return new Subscript(r, cloneAndSubNode(s->target, bindings), cloneAndSubNode(s->index, bindings));
			}
			case NodeKind::ErrorPropagate:
				return new ErrorPropagate(r, cloneAndSubNode(static_cast<ErrorPropagate*>(node.ptr())->expr, bindings));
			case NodeKind::ErrorOr: {
				auto* eo = static_cast<ErrorOr*>(node.ptr());
				return new ErrorOr(r, cloneAndSubNode(eo->expr, bindings), cloneAndSubNode(eo->handler, bindings));
			}
			case NodeKind::Decl: {
				auto* dl = static_cast<Decl*>(node.ptr());
				return new Decl(r, dl->symbol, cloneAndSubTypeLit(dl->typeLiteral, bindings), cloneAndSubNode(dl->value, bindings));
			}
			case NodeKind::Assign: {
				auto* as = static_cast<Assign*>(node.ptr());
				return new Assign(r, cloneAndSubNode(as->target, bindings), cloneAndSubNode(as->value, bindings));
			}
			case NodeKind::AssignSelf: {
				auto* as = static_cast<AssignSelf*>(node.ptr());
				return new AssignSelf(r, as->op, cloneAndSubNode(as->target, bindings), cloneAndSubNode(as->value, bindings));
			}
			case NodeKind::Return:
				return new Return(r, cloneAndSubNode(static_cast<Return*>(node.ptr())->value, bindings));
			case NodeKind::Break:
				return new Break(r, cloneAndSubNode(static_cast<Break*>(node.ptr())->depth, bindings));
			case NodeKind::Continue:
				return new Continue(r, cloneAndSubNode(static_cast<Continue*>(node.ptr())->depth, bindings));
			case NodeKind::If: {
				auto* ifn = static_cast<If*>(node.ptr());
				return new If(
					r,
					cloneAndSubNode(ifn->condition, bindings),
					cloneAndSubNode(ifn->thenBranch, bindings),
					cloneAndSubNode(ifn->elseBranch, bindings)
				);
			}
			case NodeKind::Switch: {
				auto* sw = static_cast<Switch*>(node.ptr());
				wx::List<SwitchCase> cases;
				for (int i = 0; i < sw->cases.count(); i++) {
					wx::List<wx::Ref<Node>> pats;
					for (int j = 0; j < sw->cases[i].patterns.count(); j++) {
						pats.append(cloneAndSubNode(sw->cases[i].patterns[j], bindings));
					}
					cases.append(SwitchCase{sw->cases[i].range, pats, cloneAndSubNode(sw->cases[i].body, bindings)});
				}
				return new Switch(r, cloneAndSubNode(sw->target, bindings), cases);
			}
			case NodeKind::While: {
				auto* wh = static_cast<While*>(node.ptr());
				return new While(r, cloneAndSubNode(wh->condition, bindings), cloneAndSubNode(wh->body, bindings));
			}
			case NodeKind::For: {
				auto* fr = static_cast<For*>(node.ptr());
				return new For(r, fr->varName, cloneAndSubNode(fr->iterable, bindings), cloneAndSubNode(fr->body, bindings));
			}
			case NodeKind::FuncDecl: {
				auto* fn = static_cast<FuncDecl*>(node.ptr());
				wx::HashTable<wx::String, wx::Ref<Type>> inner = filterBindings(bindings, fn->typeParams);
				return new FuncDecl(
					r,
					fn->name,
					fn->typeParams,
					cloneAndSubParams(fn->params, inner),
					cloneAndSubTypeLit(fn->returnType, inner),
					fn->canThrow,
					fn->isOpen,
					fn->isOverride,
					cloneAndSubNode(fn->body, inner)
				);
			}
			case NodeKind::CreateDecl: {
				auto* cr = static_cast<CreateDecl*>(node.ptr());
				return new CreateDecl(r, cloneAndSubParams(cr->params, bindings), cr->canThrow, cloneAndSubNode(cr->body, bindings));
			}
			case NodeKind::DestroyDecl:
				return new DestroyDecl(r, cloneAndSubNode(static_cast<DestroyDecl*>(node.ptr())->body, bindings));
			case NodeKind::PropertyDecl: {
				auto* p = static_cast<PropertyDecl*>(node.ptr());
				return new PropertyDecl(
					r,
					p->symbol,
					cloneAndSubTypeLit(p->typeLiteral, bindings),
					p->hasGetter,
					p->getterCanThrow,
					cloneAndSubNode(p->getterBody, bindings),
					p->hasSetter,
					p->setterCanThrow,
					cloneAndSubNode(p->setterBody, bindings)
				);
			}
			case NodeKind::StructDecl: {
				auto* st = static_cast<StructDecl*>(node.ptr());
				wx::HashTable<wx::String, wx::Ref<Type>> inner = filterBindings(bindings, st->typeParams);
				wx::List<wx::Ref<Node>> members;
				for (int i = 0; i < st->members.count(); i++) {
					members.append(cloneAndSubNode(st->members[i], inner));
				}
				return new StructDecl(r, st->name, st->typeParams, members);
			}
			case NodeKind::UnionDecl: {
				auto* un = static_cast<UnionDecl*>(node.ptr());
				wx::List<wx::Ref<Node>> members;
				for (int i = 0; i < un->members.count(); i++) {
					members.append(cloneAndSubNode(un->members[i], bindings));
				}
				return new UnionDecl(r, un->name, members);
			}
			case NodeKind::ClassDecl: {
				auto* cl = static_cast<ClassDecl*>(node.ptr());
				wx::HashTable<wx::String, wx::Ref<Type>> inner = filterBindings(bindings, cl->typeParams);
				wx::List<wx::Ref<Node>> members;
				for (int i = 0; i < cl->members.count(); i++) {
					members.append(cloneAndSubNode(cl->members[i], inner));
				}
				return new ClassDecl(r, cl->name, cl->typeParams, cl->isOpen, cloneAndSubTypeLit(cl->baseType, inner), members);
			}
			case NodeKind::EnumDecl: {
				auto* en = static_cast<EnumDecl*>(node.ptr());
				wx::List<EnumMember> members;
				for (int i = 0; i < en->members.count(); i++) {
					members.append(EnumMember{en->members[i].range, en->members[i].name, cloneAndSubNode(en->members[i].value, bindings)});
				}
				return new EnumDecl(r, en->name, members);
			}
			case NodeKind::TypeAliasDecl: {
				auto* ta = static_cast<TypeAliasDecl*>(node.ptr());
				wx::HashTable<wx::String, wx::Ref<Type>> inner = filterBindings(bindings, ta->typeParams);
				return new TypeAliasDecl(r, ta->name, ta->typeParams, cloneAndSubTypeLit(ta->typeLiteral, inner));
			}
			default:
				return node;
		}
	}
};

PassTypeCheck::PassTypeCheck(AnalyzerContext& ctx): ctx{ctx}, impl{new TypeCheckImpl(ctx)} {
}

PassTypeCheck::~PassTypeCheck() {
	delete impl;
}

void PassTypeCheck::populateModuleSignatures(Scope* scope, wx::List<wx::Ref<Node>> const& roots) {
	impl->populateSignaturesForFiles(scope, roots);
}

void PassTypeCheck::checkModuleFiles(
	Scope* scope,
	wx::List<wx::Ref<Node>> const& roots,
	wx::List<wx::String> const& filePaths
) {
	impl->checkFiles(scope, roots, filePaths);
}

void PassTypeCheck::registerModuleTypes(wx::Ref<Scope> const& modScope, wx::Ref<Node> const& root) {
	impl->populateSignatures(modScope.ptr(), root);
}

wx::List<wx::Ref<Node>> const& PassTypeCheck::getMaterializedTopDecls() const {
	return impl->materializedTopDecls;
}

wx::Ref<Node> PassTypeCheck::run(wx::Ref<Node> const& root) {
	return impl->run(root);
}
