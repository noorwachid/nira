#include "analyzer/PassTypeCheck.hpp"
#include "parser/TypeWriter.hpp"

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

	TypeCheckImpl(AnalyzerContext& ctx): ctx{ctx} {
	}

	void populateSignatures(Scope* scope, wx::Ref<Node> const& root) {
		if (root == nullptr || root->kind != NodeKind::Source) return;
		auto* src = static_cast<Source*>(root.ptr());
		for (int i = 0; i < src->body.count(); i++) {
			populateDeclSignature(scope, src->body[i]);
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
				sym->type = buildFuncType(scope, fn);
			}
			return;
		}
		if (stmt->kind == NodeKind::TypeAliasDecl) {
			auto* ta = static_cast<TypeAliasDecl*>(stmt.ptr());
			wx::Ref<SymbolInfo> sym = scope->lookupLocal(ta->name);
			if (sym != nullptr && ta->typeLiteral != nullptr) {
				sym->type = ctx.canonicalizeType(ta->typeLiteral->type, scope);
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
						if (ms != nullptr) ms->type = buildFuncType(typeSym->memberScope.ptr(), fn);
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

	wx::Ref<Node> run(wx::Ref<Node> const& root) {
		if (root == nullptr || root->kind != NodeKind::Source) return root;
		auto* src = static_cast<Source*>(root.ptr());

		populateSignatures(ctx.rootScope.ptr(), root);

		for (int i = 0; i < src->body.count(); i++) {
			src->body[i] = checkStmt(ctx.rootScope.ptr(), src->body[i]);
		}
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
				if (ta->typeLiteral != nullptr) {
					checkTypeDefaults(scope, ta->typeLiteral->type);
				}
				return stmt;
			}

			case NodeKind::Block:
				return checkBlock(scope, stmt, ScopeKind::Block);

			case NodeKind::Decl: {
				auto* dl = static_cast<Decl*>(stmt.ptr());
				wx::Ref<Type> declaredType;
				if (dl->typeLiteral != nullptr && dl->typeLiteral->type != nullptr) {
					declaredType = ctx.canonicalizeType(dl->typeLiteral->type, scope);
					dl->typeLiteral->type = declaredType;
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
						vs->type = declaredType;
						scope->define(vs);
					}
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
				wh->body = checkBlock(scope, wh->body, ScopeKind::Loop);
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
			wx::Ref<Type> propType = targetProp->type ? targetProp->type : ctx.typeUnknown;

			if (prop->setterCanThrow) {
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
			asgn->target = checkExpr(scope, asgn->target);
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
		for (int i = 0; i < blk->body.count(); i++) {
			blk->body[i] = checkStmt(blockScope, blk->body[i]);
		}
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

		for (int i = 0; i < fn->params.count(); i++) {
			FuncParam& p = fn->params[i];
			wx::Ref<Type> pt = p.typeLiteral ? ctx.canonicalizeType(p.typeLiteral->type, fnScope.ptr()) : ctx.typeUnknown;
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
		wx::Ref<SymbolInfo> sym = scope->lookupLocal(cl->name);
		wx::Ref<Scope> typeScope = sym && sym->memberScope ? sym->memberScope : new Scope(ScopeKind::TypeBody, scope);

		wx::Ref<SymbolInfo> savedOwner = currentOwnerType;
		currentOwnerType = sym;

		for (int i = 0; i < cl->typeParams.count(); i++) {
			wx::Ref<SymbolInfo> gp = new SymbolInfo(cl->typeParams[i], SymbolKind::GenericParam, cl->range);
			gp->type = new UnitType(cl->typeParams[i]);
			typeScope->define(gp);
		}
		for (int i = 0; i < cl->members.count(); i++) {
			cl->members[i] = checkStmt(typeScope.ptr(), cl->members[i]);
		}

		currentOwnerType = savedOwner;
		return node;
	}

	wx::Ref<Node> checkStructDecl(Scope* scope, wx::Ref<Node> const& node) {
		auto* st = static_cast<StructDecl*>(node.ptr());
		wx::Ref<SymbolInfo> sym = scope->lookupLocal(st->name);
		wx::Ref<Scope> typeScope = sym && sym->memberScope ? sym->memberScope : new Scope(ScopeKind::TypeBody, scope);

		wx::Ref<SymbolInfo> savedOwner = currentOwnerType;
		currentOwnerType = sym;

		for (int i = 0; i < st->typeParams.count(); i++) {
			wx::Ref<SymbolInfo> gp = new SymbolInfo(st->typeParams[i], SymbolKind::GenericParam, st->range);
			gp->type = new UnitType(st->typeParams[i]);
			typeScope->define(gp);
		}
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
					expr->type = sym->type ? ctx.canonicalizeType(sym->type, scope) : ctx.typeUnknown;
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
				// Desugar `.member` -> `EnumName.member` preserving exact Range!
				wx::Ref<Node> enumId = new ID(im->range, enumSym->name);
				enumId->type = enumSym->type;
				wx::Ref<Node> desugared = new MemberAccess(im->range, enumId, im->symbol);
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
				}
				expr->type = ctx.typeBool;
				return expr;
			}

			case NodeKind::TypeCast: {
				auto* tc = static_cast<TypeCast*>(expr.ptr());
				tc->expr = checkExpr(scope, tc->expr);
				if (tc->typeLiteral != nullptr) {
					tc->typeLiteral->type = ctx.canonicalizeType(tc->typeLiteral->type, scope);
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
				return checkCall(scope, static_cast<Call*>(expr.ptr()), expr);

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
		wx::Ref<Type> expElem = (exp && exp->kind == TypeKind::Array) ? static_cast<ArrayType*>(exp.ptr())->element : nullptr;

		if (list->items.isEmpty()) {
			if (expElem != nullptr) {
				orig->type = new ArrayType(expElem);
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
		orig->type = new ArrayType(elemType ? elemType : ctx.typeUnknown);
		return orig;
	}

	wx::Ref<Node> checkHashTableLiteral(Scope* scope, HashTableLiteral* ht, wx::Ref<Node> const& orig, wx::Ref<Type> const& expectedType) {
		wx::Ref<Type> exp = expectedType ? ctx.canonicalizeType(expectedType, scope) : nullptr;
		wx::Ref<Type> expKey;
		wx::Ref<Type> expVal;
		if (exp && exp->kind == TypeKind::HashTable) {
			expKey = static_cast<HashTableType*>(exp.ptr())->key;
			expVal = static_cast<HashTableType*>(exp.ptr())->value;
		}

		if (ht->entries.isEmpty()) {
			if (expKey != nullptr && expVal != nullptr) {
				orig->type = new HashTableType(expKey, expVal);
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
		orig->type = new HashTableType(kType ? kType : ctx.typeUnknown, vType ? vType : ctx.typeUnknown);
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
		bo->right = checkExpr(scope, bo->right, bo->left->type);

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

		// Native Array members
		if (tt->kind == TypeKind::Array) {
			wx::Ref<Type> elem = static_cast<ArrayType*>(tt.ptr())->element;
			if (ma->member == "count") { orig->type = ctx.typeInt; return orig; }
			if (ma->member == "first") { orig->type = elem; return orig; }
			if (ma->member == "last") { orig->type = elem; return orig; }
			if (ma->member == "slice") { orig->type = new ClosureType({ctx.typeInt, ctx.typeInt}, tt); return orig; }
			if (ma->member == "append") { orig->type = new ClosureType({elem}, ctx.typeVoid); return orig; }
			if (ma->member == "insert") { orig->type = new ClosureType({ctx.typeInt, elem}, ctx.typeVoid); return orig; }
			if (ma->member == "remove") { orig->type = new ClosureType({ctx.typeInt}, ctx.typeVoid); return orig; }
		}

		// Native HashTable members
		if (tt->kind == TypeKind::HashTable) {
			wx::Ref<Type> key = static_cast<HashTableType*>(tt.ptr())->key;
			if (ma->member == "count") { orig->type = ctx.typeInt; return orig; }
			if (ma->member == "has") { orig->type = new ClosureType({key}, ctx.typeBool); return orig; }
			if (ma->member == "remove") { orig->type = new ClosureType({key}, ctx.typeVoid); return orig; }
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

		// User-defined Class / Struct / Union / BuiltinType
		wx::Ref<SymbolInfo> typeSym = ctx.resolveTypeSymbol(tt, scope);
		if (typeSym != nullptr) {
			wx::Ref<SymbolInfo> mem = ctx.lookupMemberInType(typeSym, ma->member);
			if (mem != nullptr) {
				wx::Ref<Type> memType = mem->type ? ctx.canonicalizeType(mem->type, scope) : ctx.typeUnknown;
				if (wrapThrowingGetter && mem->declNode != nullptr && mem->declNode->kind == NodeKind::PropertyDecl) {
					auto* prop = static_cast<PropertyDecl*>(mem->declNode.ptr());
					if (prop->getterCanThrow && !ctx.isErrorType(memType)) {
						memType = new ErrorType(memType);
					}
				}
				orig->type = memType;
				return orig;
			}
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

	wx::Ref<Node> checkGenericArgs(Scope* scope, GenericArgs* ga, wx::Ref<Node> const& orig) {
		ga->target = checkExpr(scope, ga->target);
		wx::List<wx::Ref<Type>> argTypes;
		for (int i = 0; i < ga->args.count(); i++) {
			ga->args[i]->type = ctx.canonicalizeType(ga->args[i]->type, scope);
			argTypes.append(ga->args[i]->type);
		}
		if (ga->target->type != nullptr && ga->target->type->kind != TypeKind::Unknown) {
			orig->type = new GenericType(ga->target->type, argTypes);
		} else {
			orig->type = ctx.typeUnknown;
		}
		return orig;
	}

	wx::Ref<Node> checkCall(Scope* scope, Call* call, wx::Ref<Node> const& orig) {
		// 1. Check `base(...)` constructor call inside subclass create
		if (call->callee != nullptr && call->callee->kind == NodeKind::ID &&
			static_cast<ID*>(call->callee.ptr())->symbol == "base") {
			if (currentOwnerType != nullptr && currentOwnerType->declNode != nullptr &&
				currentOwnerType->declNode->kind == NodeKind::ClassDecl) {
				auto* cl = static_cast<ClassDecl*>(currentOwnerType->declNode.ptr());
				wx::Ref<SymbolInfo> baseSym = cl->baseType ? ctx.resolveTypeSymbol(cl->baseType->type, scope) : nullptr;
				if (baseSym != nullptr && baseSym->declNode != nullptr && baseSym->declNode->kind == NodeKind::ClassDecl) {
					checkConstructorArgs(scope, static_cast<ClassDecl*>(baseSym->declNode.ptr()), call);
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

		// 4. Check Class / Struct constructor call (`Person("jack")`, `Error("msg")`, `CouldError()`)
		if (call->callee != nullptr && call->callee->kind == NodeKind::ID) {
			wx::String const& cname = static_cast<ID*>(call->callee.ptr())->symbol;
			wx::Ref<SymbolInfo> sym = ctx.lookupTypeSymbol(scope, cname);
			if (sym != nullptr && (sym->kind == SymbolKind::Class || sym->kind == SymbolKind::Struct)) {
				call->callee->type = sym->type;
				if (cname == "Error") {
					for (int i = 0; i < call->args.count(); i++) {
						call->args[i] = checkExpr(scope, call->args[i], ctx.typeString);
					}
					if (call->args.count() != 1 || !ctx.isAssignable(ctx.typeString, call->args[0]->type, call->args[0])) {
						ctx.error(call->range, "Error() expects 1 String argument");
					}
					orig->type = ctx.typeError;
					return orig;
				}
				bool ctorThrows = false;
				if (sym->declNode != nullptr) {
					if (sym->declNode->kind == NodeKind::ClassDecl) {
						ctorThrows = checkConstructorArgs(scope, static_cast<ClassDecl*>(sym->declNode.ptr()), call);
					} else if (sym->declNode->kind == NodeKind::StructDecl) {
						ctorThrows = checkStructConstructorArgs(scope, static_cast<StructDecl*>(sym->declNode.ptr()), call);
					}
				} else {
					for (int i = 0; i < call->args.count(); i++) {
						call->args[i] = checkExpr(scope, call->args[i]);
					}
				}
				orig->type = ctorThrows ? wx::Ref<Type>(new ErrorType(sym->type)) : sym->type;
				return orig;
			}
		}

		// 5. General callable (`FuncDecl`, method, closure)
		call->callee = checkExpr(scope, call->callee);
		wx::Ref<FuncDecl> fnDecl = findFuncDeclForCallee(scope, call->callee);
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
			if (baseSym != nullptr && baseSym->declNode != nullptr && baseSym->declNode->kind == NodeKind::ClassDecl) {
				return findCreateInClass(static_cast<ClassDecl*>(baseSym->declNode.ptr()), scope);
			}
		}
		return nullptr;
	}

	bool checkCreateArgs(Scope* scope, CreateDecl* cr, Call* call) {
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
			wx::Ref<Type> exp = (i < maxArgs && cr->params[i].typeLiteral) ? ctx.canonicalizeType(cr->params[i].typeLiteral->type, scope) : nullptr;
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

	bool checkConstructorArgs(Scope* scope, ClassDecl* cl, Call* call) {
		return checkCreateArgs(scope, findCreateInClass(cl, scope), call);
	}

	bool checkStructConstructorArgs(Scope* scope, StructDecl* st, Call* call) {
		CreateDecl* cr = nullptr;
		for (int i = 0; i < st->members.count(); i++) {
			if (st->members[i] != nullptr && st->members[i]->kind == NodeKind::CreateDecl) {
				cr = static_cast<CreateDecl*>(st->members[i].ptr());
				break;
			}
		}
		return checkCreateArgs(scope, cr, call);
	}

	wx::Ref<FuncDecl> findFuncDeclForCallee(Scope* scope, wx::Ref<Node> const& callee) {
		if (callee == nullptr) return nullptr;
		if (callee->kind == NodeKind::ID) {
			wx::Ref<SymbolInfo> sym = ctx.lookupSymbol(scope, static_cast<ID*>(callee.ptr())->symbol);
			if (sym != nullptr && sym->declNode != nullptr && sym->declNode->kind == NodeKind::FuncDecl) {
				return static_cast<FuncDecl*>(sym->declNode.ptr());
			}
		} else if (callee->kind == NodeKind::MemberAccess) {
			auto* ma = static_cast<MemberAccess*>(callee.ptr());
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
		if (tt->kind == TypeKind::Array) {
			sub->index = checkExpr(scope, sub->index, ctx.typeInt);
			if (!ctx.isAssignable(ctx.typeInt, sub->index->type, sub->index)) {
				reportTypeMismatch(sub->index->range, ctx.typeInt, sub->index->type);
			}
			orig->type = static_cast<ArrayType*>(tt.ptr())->element;
			return orig;
		}
		if (tt->kind == TypeKind::HashTable) {
			auto* ht = static_cast<HashTableType*>(tt.ptr());
			sub->index = checkExpr(scope, sub->index, ht->key);
			if (!ctx.isAssignable(ht->key, sub->index->type, sub->index)) {
				reportTypeMismatch(sub->index->range, ht->key, sub->index->type);
			}
			orig->type = ht->value;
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
			orig->type = ifn->thenBranch->type ? ifn->thenBranch->type : ctx.typeVoid;
			if (!ctx.isAssignable(orig->type, ifn->elseBranch->type, ifn->elseBranch)) {
				reportTypeMismatch(ifn->elseBranch->range, orig->type, ifn->elseBranch->type);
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

	void extractNarrowFacts(wx::Ref<Node> const& cond, wx::List<NarrowFact>& thenFacts, wx::List<NarrowFact>& elseFacts) {
		if (cond == nullptr) return;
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
};

void PassTypeCheck::registerModuleTypes(wx::Ref<Scope> const& modScope, wx::Ref<Node> const& root) {
	TypeCheckImpl impl(ctx);
	impl.populateSignatures(modScope.ptr(), root);
}

wx::Ref<Node> PassTypeCheck::run(wx::Ref<Node> const& root) {
	TypeCheckImpl impl(ctx);
	return impl.run(root);
}
