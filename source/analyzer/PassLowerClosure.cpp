#include "analyzer/PassLowerClosure.hpp"
#include "wx/core/Conv.hpp"
#include <cstdio>

namespace {

struct VarBinding {
	wx::String name;
	wx::Ref<Type> type;
	bool isValueType = false;
	bool isCaptured = false;
	bool isParamOrForVar = false;
	bool isSelf = false;
	wx::String boxVarName;
	Node* declNode = nullptr;
	int closureDepth = 0;
};

struct ClosureInfo {
	ClosureLiteral* node = nullptr;
	int id = 0;
	wx::String className;
	int depth = 0;
	ClosureInfo* parent = nullptr;
	wx::List<VarBinding*> captures;
	wx::Ref<ClassDecl> generatedClass;
};

struct LexScope {
	LexScope* parent = nullptr;
	ClosureInfo* ownerClosure = nullptr;
	wx::Ref<Type> ownerSelfType;
	wx::HashTable<wx::String, VarBinding*> vars;
	wx::HashTable<wx::String, bool> nonCaptureSyms; // FuncDecl / Type / Module names
};

static wx::String ptrKey(void const* p) {
	char buf[64];
	snprintf(buf, sizeof(buf), "%p", p);
	return wx::String(buf);
}

struct LowerClosureImpl {
	AnalyzerContext& ctx;
	int& nextClosureId;

	wx::List<VarBinding*> ownedBindings;
	wx::List<ClosureInfo*> ownedClosures;
	wx::List<LexScope*> ownedScopes;

	wx::HashTable<wx::String, VarBinding*> idToBinding;
	wx::HashTable<wx::String, VarBinding*> declToBinding;
	wx::HashTable<wx::String, VarBinding*> forToBinding;
	wx::HashTable<wx::String, VarBinding*> funcParamToBinding;
	wx::HashTable<wx::String, VarBinding*> closureSelfToBinding;
	wx::HashTable<wx::String, VarBinding*> errorOrToBinding;
	wx::HashTable<wx::String, VarBinding*> propSetterValToBinding;
	wx::HashTable<wx::String, ClosureInfo*> closureMap;
	wx::HashTable<wx::String, bool> directFuncCallNodes;
	wx::HashTable<wx::String, bool> skipBoxRewriteIds;

	wx::List<wx::Ref<Node>> pendingClasses;
	wx::HashTable<wx::String, bool> emittedBoxTypes;

	LowerClosureImpl(AnalyzerContext& ctx, int& nextClosureId): ctx{ctx}, nextClosureId{nextClosureId} {
	}

	void recordExistingBoxClasses(wx::Ref<Node> const& root) {
		if (root == nullptr || root->kind != NodeKind::Source) return;
		auto* src = static_cast<Source*>(root.ptr());
		for (int i = 0; i < src->body.count(); i++) {
			wx::Ref<Node> s = src->body[i];
			if (s != nullptr && s->kind == NodeKind::ClassDecl) {
				auto* cl = static_cast<ClassDecl*>(s.ptr());
				if (cl->name == "Box" && cl->typeParams.isEmpty() && cl->materializedTypeArgs.count() == 1) {
					emittedBoxTypes.set(ctx.typeToKey(cl->materializedTypeArgs[0]), true);
				}
			}
		}
	}

	void ensureBoxClassEmitted(Range r, wx::Ref<Type> const& innerType) {
		wx::Ref<Type> canon = ctx.canonicalizeType(innerType);
		if (canon == nullptr || canon->kind == TypeKind::Unknown) return;
		wx::String key = ctx.typeToKey(canon);
		if (emittedBoxTypes.has(key)) return;
		emittedBoxTypes.set(key, true);

		wx::Ref<Type> boxType = makeBoxType(canon);
		wx::Ref<TypeLiteral> innerTL = new TypeLiteral(r, canon);

		wx::Ref<Node> valueDecl = new Decl(r, "value", innerTL, nullptr);
		valueDecl->type = canon;

		wx::Ref<Node> selfId = new ID(r, "self");
		selfId->type = boxType;
		wx::Ref<Node> lhs = new MemberAccess(r, selfId, "value");
		lhs->type = canon;
		wx::Ref<Node> rhs = new ID(r, "value");
		rhs->type = canon;
		wx::Ref<Node> asgn = new Assign(r, lhs, rhs);
		asgn->type = canon;

		wx::List<FuncParam> ctorParams;
		ctorParams.append(FuncParam{r, "value", innerTL, nullptr});
		wx::List<wx::Ref<Node>> ctorBody;
		ctorBody.append(asgn);
		wx::Ref<Node> createDecl = new CreateDecl(r, ctorParams, false, new Block(r, ctorBody));

		wx::List<wx::Ref<Node>> members;
		members.append(valueDecl);
		members.append(createDecl);

		wx::Ref<ClassDecl> cls = new ClassDecl(r, "Box", {}, false, nullptr, members);
		cls->type = boxType;
		cls->materializedTypeArgs.append(canon);
		pendingClasses.append(cls);
	}

	~LowerClosureImpl() {
		for (int i = 0; i < ownedBindings.count(); i++) delete ownedBindings[i];
		for (int i = 0; i < ownedClosures.count(); i++) delete ownedClosures[i];
		for (int i = 0; i < ownedScopes.count(); i++) delete ownedScopes[i];
	}

	LexScope* newScope(LexScope* parent, ClosureInfo* ownerClosure = nullptr) {
		LexScope* s = new LexScope();
		s->parent = parent;
		s->ownerClosure = ownerClosure;
		ownedScopes.append(s);
		return s;
	}

	VarBinding* newBinding(
		wx::String const& name,
		wx::Ref<Type> const& type,
		bool isParamOrForVar,
		bool isSelf,
		Node* declNode,
		int closureDepth
	) {
		VarBinding* b = new VarBinding();
		b->name = name;
		b->type = type;
		b->isValueType = (type != nullptr && type->kind != TypeKind::Unknown && !ctx.isReferenceType(type));
		b->isParamOrForVar = isParamOrForVar;
		b->isSelf = isSelf;
		if (isParamOrForVar) {
			b->boxVarName = "__box_";
			b->boxVarName.append(name);
		} else {
			b->boxVarName = name;
		}
		b->declNode = declNode;
		b->closureDepth = closureDepth;
		ownedBindings.append(b);
		return b;
	}

	bool lookupIsNonCapture(LexScope* scope, wx::String const& name) const {
		LexScope* cur = scope;
		while (cur != nullptr) {
			if (cur->vars.has(name)) return false;
			if (cur->nonCaptureSyms.has(name)) return true;
			cur = cur->parent;
		}
		return false;
	}

	VarBinding* lookupBinding(LexScope* scope, wx::String const& name) const {
		LexScope* cur = scope;
		while (cur != nullptr) {
			VarBinding** found = cur->vars.getOrNull(name);
			if (found != nullptr) return *found;
			if (cur->nonCaptureSyms.has(name)) return nullptr;
			cur = cur->parent;
		}
		return nullptr;
	}

	wx::Ref<Type> makeBoxType(wx::Ref<Type> const& inner) {
		return new GenericType(new UnitType("Box"), {inner ? inner : ctx.typeUnknown});
	}

	wx::Ref<Node> makeDefaultValue(Range r, wx::Ref<Type> const& type) {
		wx::Ref<Type> c = ctx.canonicalizeType(type);
		if (c == nullptr) return new NullLiteral(r);
		if (c->kind == TypeKind::Optional) return new NullLiteral(r);
		if (ctx.isIntegerType(c)) return new IntLiteral(r, 0);
		if (ctx.isFloatType(c)) return new FloatLiteral(r, 0.0);
		if (c->kind == TypeKind::Unit) {
			wx::String const& sym = static_cast<UnitType*>(c.ptr())->symbol;
			if (sym == "Bool") return new BoolLiteral(r, false);
			if (sym == "Null") return new NullLiteral(r);
			if (sym == "String") {
				wx::Ref<Node> sl = new StringLiteral(r, "");
				sl->type = ctx.typeString;
				return sl;
			}
		}
		if (ctx.isArrayType(c)) {
			wx::Ref<Node> ll = new ListLiteral(r, {});
			ll->type = c;
			return ll;
		}
		if (ctx.isHashTableType(c)) {
			wx::Ref<Node> ht = new HashTableLiteral(r, {});
			ht->type = c;
			return ht;
		}
		wx::Ref<Node> nl = new NullLiteral(r);
		nl->type = c;
		return nl;
	}

	wx::Ref<Node> makeBoxCall(Range r, wx::Ref<Type> const& innerType, wx::Ref<Node> const& arg) {
		ensureBoxClassEmitted(r, innerType);
		wx::Ref<Type> boxType = makeBoxType(innerType);
		wx::Ref<TypeLiteral> tl = new TypeLiteral(r, innerType);
		wx::List<wx::Ref<TypeLiteral>> gaArgs;
		gaArgs.append(tl);
		wx::Ref<Node> callee = new GenericArgs(r, new ID(r, "Box"), gaArgs);
		callee->type = boxType;
		wx::List<wx::Ref<Node>> args;
		args.append(arg ? arg : makeDefaultValue(r, innerType));
		wx::Ref<Node> call = new Call(r, callee, args);
		call->type = boxType;
		return call;
	}

	void addCaptureToChain(ClosureInfo* cl, VarBinding* b) {
		ClosureInfo* cur = cl;
		while (cur != nullptr && cur->depth > b->closureDepth) {
			bool exists = false;
			for (int i = 0; i < cur->captures.count(); i++) {
				if (cur->captures[i] == b) {
					exists = true;
					break;
				}
			}
			if (!exists) {
				cur->captures.append(b);
			}
			cur = cur->parent;
		}
		b->isCaptured = true;
	}

	// ---- Phase 1: Collect bindings & closure captures ----

	void predeclareTopLevel(LexScope* scope, wx::Ref<Node> const& stmt) {
		if (stmt == nullptr) return;
		switch (stmt->kind) {
			case NodeKind::FuncDecl: {
				auto* fn = static_cast<FuncDecl*>(stmt.ptr());
				scope->nonCaptureSyms.set(fn->name, true);
				break;
			}
			case NodeKind::ClassDecl: {
				auto* cl = static_cast<ClassDecl*>(stmt.ptr());
				scope->nonCaptureSyms.set(cl->name, true);
				break;
			}
			case NodeKind::StructDecl: {
				auto* st = static_cast<StructDecl*>(stmt.ptr());
				scope->nonCaptureSyms.set(st->name, true);
				break;
			}
			case NodeKind::UnionDecl: {
				auto* un = static_cast<UnionDecl*>(stmt.ptr());
				scope->nonCaptureSyms.set(un->name, true);
				break;
			}
			case NodeKind::EnumDecl: {
				auto* en = static_cast<EnumDecl*>(stmt.ptr());
				scope->nonCaptureSyms.set(en->name, true);
				break;
			}
			case NodeKind::TypeAliasDecl: {
				auto* ta = static_cast<TypeAliasDecl*>(stmt.ptr());
				scope->nonCaptureSyms.set(ta->name, true);
				break;
			}
			case NodeKind::Decl: {
				auto* dl = static_cast<Decl*>(stmt.ptr());
				VarBinding* b = newBinding(dl->symbol, dl->type, false, false, stmt.ptr(), 0);
				scope->vars.set(dl->symbol, b);
				declToBinding.set(ptrKey(stmt.ptr()), b);
				break;
			}
			case NodeKind::ForeignDecl: {
				auto* fg = static_cast<ForeignDecl*>(stmt.ptr());
				for (int i = 0; i < fg->body.count(); i++) {
					predeclareTopLevel(scope, fg->body[i]);
				}
				break;
			}
			default:
				break;
		}
	}

	void analyzeSource(wx::Ref<Node> const& root) {
		if (root == nullptr || root->kind != NodeKind::Source) return;
		auto* src = static_cast<Source*>(root.ptr());
		LexScope* globalScope = newScope(nullptr, nullptr);
		for (int i = 0; i < src->body.count(); i++) {
			predeclareTopLevel(globalScope, src->body[i]);
		}
		for (int i = 0; i < src->body.count(); i++) {
			analyzeStmt(globalScope, nullptr, src->body[i]);
		}
	}

	void analyzeStmt(LexScope* scope, ClosureInfo* curClosure, wx::Ref<Node> const& stmt) {
		if (stmt == nullptr) return;
		int depth = curClosure ? curClosure->depth : 0;

		switch (stmt->kind) {
			case NodeKind::Block: {
				auto* blk = static_cast<Block*>(stmt.ptr());
				LexScope* bScope = newScope(scope, curClosure);
				for (int i = 0; i < blk->body.count(); i++) {
					wx::Ref<Node> s = blk->body[i];
					if (s != nullptr && s->kind == NodeKind::FuncDecl) {
						bScope->nonCaptureSyms.set(static_cast<FuncDecl*>(s.ptr())->name, true);
					}
				}
				for (int i = 0; i < blk->body.count(); i++) {
					analyzeStmt(bScope, curClosure, blk->body[i]);
				}
				break;
			}
			case NodeKind::Decl: {
				auto* dl = static_cast<Decl*>(stmt.ptr());
				analyzeExpr(scope, curClosure, dl->value);
				if (scope->parent != nullptr) {
					VarBinding* b = newBinding(dl->symbol, dl->type, false, false, stmt.ptr(), depth);
					scope->vars.set(dl->symbol, b);
					declToBinding.set(ptrKey(stmt.ptr()), b);
				}
				break;
			}
			case NodeKind::Assign: {
				auto* as = static_cast<Assign*>(stmt.ptr());
				analyzeExpr(scope, curClosure, as->target);
				analyzeExpr(scope, curClosure, as->value);
				break;
			}
			case NodeKind::Return:
				analyzeExpr(scope, curClosure, static_cast<Return*>(stmt.ptr())->value);
				break;
			case NodeKind::While: {
				auto* wh = static_cast<While*>(stmt.ptr());
				analyzeExpr(scope, curClosure, wh->condition);
				analyzeStmt(scope, curClosure, wh->body);
				break;
			}
			case NodeKind::For: {
				auto* fr = static_cast<For*>(stmt.ptr());
				analyzeExpr(scope, curClosure, fr->iterable);
				LexScope* fScope = newScope(scope, curClosure);
				wx::Ref<Type> elemType = ctx.typeInt;
				if (fr->iterable != nullptr && fr->iterable->type != nullptr) {
					wx::Ref<Type> it = ctx.canonicalizeType(fr->iterable->type);
					if (it->kind == TypeKind::Array) {
						elemType = static_cast<ArrayType*>(it.ptr())->element;
					} else if (it->kind == TypeKind::Generic) {
						auto* gt = static_cast<GenericType*>(it.ptr());
						if (!gt->args.isEmpty()) elemType = gt->args[0];
					}
				}
				VarBinding* b = newBinding(fr->varName, elemType, true, false, stmt.ptr(), depth);
				fScope->vars.set(fr->varName, b);
				forToBinding.set(ptrKey(stmt.ptr()), b);
				if (fr->body != nullptr && fr->body->kind == NodeKind::Block) {
					auto* blk = static_cast<Block*>(fr->body.ptr());
					for (int i = 0; i < blk->body.count(); i++) {
						analyzeStmt(fScope, curClosure, blk->body[i]);
					}
				} else {
					analyzeStmt(fScope, curClosure, fr->body);
				}
				break;
			}
			case NodeKind::FuncDecl: {
				auto* fn = static_cast<FuncDecl*>(stmt.ptr());
				if (!fn->typeParams.isEmpty()) return; // Skip uninstantiated template
				LexScope* fnScope = newScope(scope, curClosure);
				for (int i = 0; i < fn->params.count(); i++) {
					wx::Ref<Type> pt = fn->params[i].typeLiteral ? fn->params[i].typeLiteral->type : ctx.typeUnknown;
					VarBinding* b = newBinding(fn->params[i].name, pt, true, false, stmt.ptr(), depth);
					fnScope->vars.set(fn->params[i].name, b);
					char pkey[96];
					snprintf(pkey, sizeof(pkey), "%p:%d", (void*)stmt.ptr(), i);
					funcParamToBinding.set(pkey, b);
				}
				if (fn->body != nullptr && fn->body->kind == NodeKind::Block) {
					auto* blk = static_cast<Block*>(fn->body.ptr());
					for (int i = 0; i < blk->body.count(); i++) {
						analyzeStmt(fnScope, curClosure, blk->body[i]);
					}
				} else {
					analyzeStmt(fnScope, curClosure, fn->body);
				}
				break;
			}
			case NodeKind::CreateDecl: {
				auto* cr = static_cast<CreateDecl*>(stmt.ptr());
				LexScope* crScope = newScope(scope, curClosure);
				for (int i = 0; i < cr->params.count(); i++) {
					wx::Ref<Type> pt = cr->params[i].typeLiteral ? cr->params[i].typeLiteral->type : ctx.typeUnknown;
					VarBinding* b = newBinding(cr->params[i].name, pt, true, false, stmt.ptr(), depth);
					crScope->vars.set(cr->params[i].name, b);
					char pkey[96];
					snprintf(pkey, sizeof(pkey), "%p:%d", (void*)stmt.ptr(), i);
					funcParamToBinding.set(pkey, b);
				}
				if (cr->body != nullptr && cr->body->kind == NodeKind::Block) {
					auto* blk = static_cast<Block*>(cr->body.ptr());
					for (int i = 0; i < blk->body.count(); i++) {
						analyzeStmt(crScope, curClosure, blk->body[i]);
					}
				}
				break;
			}
			case NodeKind::DestroyDecl: {
				auto* ds = static_cast<DestroyDecl*>(stmt.ptr());
				analyzeStmt(scope, curClosure, ds->body);
				break;
			}
			case NodeKind::PropertyDecl: {
				auto* prop = static_cast<PropertyDecl*>(stmt.ptr());
				if (prop->hasGetter && prop->getterBody != nullptr) {
					analyzeStmt(scope, curClosure, prop->getterBody);
				}
				if (prop->hasSetter && prop->setterBody != nullptr) {
					LexScope* sScope = newScope(scope, curClosure);
					wx::Ref<Type> pt = prop->type ? prop->type : (prop->typeLiteral ? prop->typeLiteral->type : ctx.typeUnknown);
					VarBinding* b = newBinding("value", pt, true, false, stmt.ptr(), depth);
					sScope->vars.set("value", b);
					propSetterValToBinding.set(ptrKey(stmt.ptr()), b);
					if (prop->setterBody->kind == NodeKind::Block) {
						auto* blk = static_cast<Block*>(prop->setterBody.ptr());
						for (int i = 0; i < blk->body.count(); i++) {
							analyzeStmt(sScope, curClosure, blk->body[i]);
						}
					}
				}
				break;
			}
			case NodeKind::ClassDecl: {
				auto* cl = static_cast<ClassDecl*>(stmt.ptr());
				if (!cl->typeParams.isEmpty()) return;
				analyzeTypeMembers(scope, cl->members, cl->type ? cl->type : wx::Ref<Type>(new UnitType(cl->name)));
				break;
			}
			case NodeKind::StructDecl: {
				auto* st = static_cast<StructDecl*>(stmt.ptr());
				if (!st->typeParams.isEmpty()) return;
				analyzeTypeMembers(scope, st->members, st->type ? st->type : wx::Ref<Type>(new UnitType(st->name)));
				break;
			}
			case NodeKind::UnionDecl: {
				auto* un = static_cast<UnionDecl*>(stmt.ptr());
				analyzeTypeMembers(scope, un->members, new UnitType(un->name));
				break;
			}
			default:
				analyzeExpr(scope, curClosure, stmt);
				break;
		}
	}

	void analyzeTypeMembers(LexScope* parentScope, wx::List<wx::Ref<Node>> const& members, wx::Ref<Type> const& ownerType) {
		LexScope* tScope = newScope(parentScope, nullptr);
		tScope->ownerSelfType = ownerType;
		VarBinding* selfBinding = newBinding("self", ownerType, true, true, nullptr, 0);
		tScope->vars.set("self", selfBinding);
		for (int i = 0; i < members.count(); i++) {
			wx::Ref<Node> m = members[i];
			if (m == nullptr) continue;
			if (m->kind == NodeKind::FuncDecl) {
				tScope->nonCaptureSyms.set(static_cast<FuncDecl*>(m.ptr())->name, true);
			}
		}
		for (int i = 0; i < members.count(); i++) {
			wx::Ref<Node> m = members[i];
			if (m == nullptr || m->kind == NodeKind::Decl) continue; // Fields are accessed via self.<field>
			analyzeStmt(tScope, nullptr, m);
		}
	}

	void analyzeExpr(LexScope* scope, ClosureInfo* curClosure, wx::Ref<Node> const& expr) {
		if (expr == nullptr) return;
		int depth = curClosure ? curClosure->depth : 0;

		switch (expr->kind) {
			case NodeKind::ID: {
				auto* id = static_cast<ID*>(expr.ptr());
				VarBinding* b = lookupBinding(scope, id->symbol);
				if (b != nullptr) {
					idToBinding.set(ptrKey(expr.ptr()), b);
					if (curClosure != nullptr && b->closureDepth < curClosure->depth) {
						addCaptureToChain(curClosure, b);
					}
				}
				break;
			}
			case NodeKind::StringInterp: {
				auto* si = static_cast<StringInterp*>(expr.ptr());
				for (int i = 0; i < si->parts.count(); i++) analyzeExpr(scope, curClosure, si->parts[i]);
				break;
			}
			case NodeKind::ListLiteral: {
				auto* ll = static_cast<ListLiteral*>(expr.ptr());
				for (int i = 0; i < ll->items.count(); i++) analyzeExpr(scope, curClosure, ll->items[i]);
				break;
			}
			case NodeKind::HashTableLiteral: {
				auto* ht = static_cast<HashTableLiteral*>(expr.ptr());
				for (int i = 0; i < ht->entries.count(); i++) {
					analyzeExpr(scope, curClosure, ht->entries[i].key);
					analyzeExpr(scope, curClosure, ht->entries[i].value);
				}
				break;
			}
			case NodeKind::TupleLiteral: {
				auto* tp = static_cast<TupleLiteral*>(expr.ptr());
				for (int i = 0; i < tp->entries.count(); i++) analyzeExpr(scope, curClosure, tp->entries[i].value);
				break;
			}
			case NodeKind::ParenExpr:
				analyzeExpr(scope, curClosure, static_cast<ParenExpr*>(expr.ptr())->expr);
				break;
			case NodeKind::ClosureLiteral: {
				auto* cl = static_cast<ClosureLiteral*>(expr.ptr());
				ClosureInfo* info = new ClosureInfo();
				info->node = cl;
				info->id = nextClosureId++;
				info->className = "__Closure_";
				info->className.append(wx::int64ToString(info->id));
				info->depth = depth + 1;
				info->parent = curClosure;
				ownedClosures.append(info);
				closureMap.set(ptrKey(cl), info);

				LexScope* clScope = newScope(scope, info);
				wx::Ref<ClosureType> ct;
				if (cl->type != nullptr && cl->type->kind == TypeKind::Closure) {
					ct = static_cast<ClosureType*>(cl->type.ptr());
				}
				for (int i = 0; i < cl->params.count(); i++) {
					wx::Ref<Type> pt = (ct != nullptr && i < ct->params.count())
						? ct->params[i]
						: (cl->params[i].typeLiteral ? cl->params[i].typeLiteral->type : ctx.typeUnknown);
					VarBinding* pb = newBinding(cl->params[i].name, pt, true, false, cl, info->depth);
					clScope->vars.set(cl->params[i].name, pb);
				}
				if (cl->body != nullptr && cl->body->kind == NodeKind::Block) {
					auto* blk = static_cast<Block*>(cl->body.ptr());
					for (int i = 0; i < blk->body.count(); i++) {
						analyzeStmt(clScope, info, blk->body[i]);
					}
				} else {
					analyzeExpr(clScope, info, cl->body);
				}
				break;
			}
			case NodeKind::BinOp: {
				auto* bo = static_cast<BinOp*>(expr.ptr());
				analyzeExpr(scope, curClosure, bo->left);
				analyzeExpr(scope, curClosure, bo->right);
				break;
			}
			case NodeKind::UnOp:
				analyzeExpr(scope, curClosure, static_cast<UnOp*>(expr.ptr())->expr);
				break;
			case NodeKind::TypeCheck:
				analyzeExpr(scope, curClosure, static_cast<TypeCheck*>(expr.ptr())->expr);
				break;
			case NodeKind::TypeCast:
				analyzeExpr(scope, curClosure, static_cast<TypeCast*>(expr.ptr())->expr);
				break;
			case NodeKind::MemberAccess:
				analyzeExpr(scope, curClosure, static_cast<MemberAccess*>(expr.ptr())->target);
				break;
			case NodeKind::GenericArgs:
				analyzeExpr(scope, curClosure, static_cast<GenericArgs*>(expr.ptr())->target);
				break;
			case NodeKind::Call: {
				auto* call = static_cast<Call*>(expr.ptr());
				// Determine whether callee is a direct FuncDecl / constructor / builtin vs a Closure variable/expr
				wx::Ref<Node> baseCallee = call->callee;
				if (baseCallee != nullptr && baseCallee->kind == NodeKind::GenericArgs) {
					baseCallee = static_cast<GenericArgs*>(baseCallee.ptr())->target;
				}
				bool isDirect = false;
				if (baseCallee != nullptr && baseCallee->kind == NodeKind::ID) {
					wx::String const& sym = static_cast<ID*>(baseCallee.ptr())->symbol;
					if (sym == "print" || sym == "base" || sym == "Error" || sym == "Box" || sym == "WeakRef") {
						isDirect = true;
					} else if (lookupIsNonCapture(scope, sym) || lookupBinding(scope, sym) == nullptr) {
						isDirect = true;
					}
				} else if (baseCallee != nullptr && baseCallee->kind == NodeKind::MemberAccess) {
					// MemberAccess callee is either module.func(...) or receiver.method(...) — unless receiver.field is closure-typed!
					// If MemberAccess type is ClosureType and it's a field/property, wait: in Nira methods ALSO have ClosureType!
					// Look up whether MemberAccess refers to a method/module func vs field:
					auto* ma = static_cast<MemberAccess*>(baseCallee.ptr());
					if (ma->target != nullptr && (ma->target->type == nullptr || ma->target->type->kind == TypeKind::Unknown)) {
						isDirect = true; // module access like A.call() or C.addressOf()
					} else if (ma->target != nullptr && ma->target->type != nullptr) {
						wx::Ref<SymbolInfo> typeSym = ctx.resolveTypeSymbol(ma->target->type);
						if (typeSym != nullptr) {
							wx::Ref<SymbolInfo> mem = ctx.lookupMemberInType(typeSym, ma->member);
							if (mem != nullptr && mem->kind == SymbolKind::Func) {
								isDirect = true;
							}
						} else if (ma->target->type->kind == TypeKind::Array ||
							ma->target->type->kind == TypeKind::HashTable ||
							ctx.typeEquals(ma->target->type, ctx.typeString)) {
							isDirect = true;
						}
					}
				}
				if (isDirect) {
					directFuncCallNodes.set(ptrKey(call), true);
				}
				analyzeExpr(scope, curClosure, call->callee);
				for (int i = 0; i < call->args.count(); i++) {
					analyzeExpr(scope, curClosure, call->args[i]);
				}
				break;
			}
			case NodeKind::Subscript: {
				auto* sub = static_cast<Subscript*>(expr.ptr());
				analyzeExpr(scope, curClosure, sub->target);
				analyzeExpr(scope, curClosure, sub->index);
				break;
			}
			case NodeKind::ErrorPropagate:
				analyzeExpr(scope, curClosure, static_cast<ErrorPropagate*>(expr.ptr())->expr);
				break;
			case NodeKind::ErrorOr: {
				auto* eo = static_cast<ErrorOr*>(expr.ptr());
				analyzeExpr(scope, curClosure, eo->expr);
				LexScope* eScope = newScope(scope, curClosure);
				VarBinding* errB = newBinding("error", ctx.typeError, true, false, stmtOrExprOrNull(eo), depth);
				eScope->vars.set("error", errB);
				errorOrToBinding.set(ptrKey(eo), errB);
				if (eo->handler != nullptr && eo->handler->kind == NodeKind::Block) {
					auto* blk = static_cast<Block*>(eo->handler.ptr());
					for (int i = 0; i < blk->body.count(); i++) {
						analyzeStmt(eScope, curClosure, blk->body[i]);
					}
				}
				break;
			}
			case NodeKind::If: {
				auto* ifn = static_cast<If*>(expr.ptr());
				analyzeExpr(scope, curClosure, ifn->condition);
				analyzeStmt(scope, curClosure, ifn->thenBranch);
				if (ifn->elseBranch != nullptr) analyzeStmt(scope, curClosure, ifn->elseBranch);
				break;
			}
			case NodeKind::Switch: {
				auto* sw = static_cast<Switch*>(expr.ptr());
				analyzeExpr(scope, curClosure, sw->target);
				for (int i = 0; i < sw->cases.count(); i++) {
					for (int j = 0; j < sw->cases[i].patterns.count(); j++) {
						analyzeExpr(scope, curClosure, sw->cases[i].patterns[j]);
					}
					analyzeStmt(scope, curClosure, sw->cases[i].body);
				}
				break;
			}
			default:
				break;
		}
	}

	Node* stmtOrExprOrNull(Node* n) const {
		return n;
	}

	// ---- Phase 2A & 2B: Box captured value-type variables & rewrite their IDs to <box>.value ----

	wx::Ref<Node> boxAndRewriteStmt(wx::Ref<Node> const& stmt) {
		if (stmt == nullptr) return nullptr;

		switch (stmt->kind) {
			case NodeKind::Block: {
				auto* blk = static_cast<Block*>(stmt.ptr());
				for (int i = 0; i < blk->body.count(); i++) {
					blk->body[i] = boxAndRewriteStmt(blk->body[i]);
				}
				return stmt;
			}
			case NodeKind::Decl: {
				auto* dl = static_cast<Decl*>(stmt.ptr());
				if (dl->value != nullptr) {
					dl->value = boxAndRewriteExpr(dl->value);
				}
				VarBinding** bp = declToBinding.getOrNull(ptrKey(stmt.ptr()));
				if (bp != nullptr && (*bp)->isCaptured && (*bp)->isValueType) {
					VarBinding* b = *bp;
					wx::Ref<Type> origType = b->type ? b->type : dl->type;
					wx::Ref<Type> boxType = makeBoxType(origType);
					dl->value = makeBoxCall(dl->range, origType, dl->value);
					dl->type = boxType;
					if (dl->typeLiteral != nullptr) {
						dl->typeLiteral = new TypeLiteral(dl->typeLiteral->range, boxType);
					}
				}
				return stmt;
			}
			case NodeKind::Assign: {
				auto* as = static_cast<Assign*>(stmt.ptr());
				as->target = boxAndRewriteExpr(as->target);
				as->value = boxAndRewriteExpr(as->value);
				return stmt;
			}
			case NodeKind::Return: {
				auto* ret = static_cast<Return*>(stmt.ptr());
				if (ret->value != nullptr) ret->value = boxAndRewriteExpr(ret->value);
				return stmt;
			}
			case NodeKind::While: {
				auto* wh = static_cast<While*>(stmt.ptr());
				wh->condition = boxAndRewriteExpr(wh->condition);
				wh->body = boxAndRewriteStmt(wh->body);
				return stmt;
			}
			case NodeKind::For: {
				auto* fr = static_cast<For*>(stmt.ptr());
				fr->iterable = boxAndRewriteExpr(fr->iterable);
				fr->body = boxAndRewriteStmt(fr->body);
				VarBinding** bp = forToBinding.getOrNull(ptrKey(stmt.ptr()));
				if (bp != nullptr && (*bp)->isCaptured && (*bp)->isValueType) {
					prependBoxDeclForParam(fr->body, *bp, fr->range);
				}
				return stmt;
			}
			case NodeKind::FuncDecl: {
				auto* fn = static_cast<FuncDecl*>(stmt.ptr());
				if (!fn->typeParams.isEmpty()) return stmt;
				fn->body = boxAndRewriteStmt(fn->body);
				for (int i = fn->params.count() - 1; i >= 0; i--) {
					char pkey[96];
					snprintf(pkey, sizeof(pkey), "%p:%d", (void*)stmt.ptr(), i);
					VarBinding** bp = funcParamToBinding.getOrNull(pkey);
					if (bp != nullptr && (*bp)->isCaptured && (*bp)->isValueType) {
						prependBoxDeclForParam(fn->body, *bp, fn->params[i].range);
					}
				}
				return stmt;
			}
			case NodeKind::CreateDecl: {
				auto* cr = static_cast<CreateDecl*>(stmt.ptr());
				cr->body = boxAndRewriteStmt(cr->body);
				for (int i = cr->params.count() - 1; i >= 0; i--) {
					char pkey[96];
					snprintf(pkey, sizeof(pkey), "%p:%d", (void*)stmt.ptr(), i);
					VarBinding** bp = funcParamToBinding.getOrNull(pkey);
					if (bp != nullptr && (*bp)->isCaptured && (*bp)->isValueType) {
						prependBoxDeclForParam(cr->body, *bp, cr->params[i].range);
					}
				}
				return stmt;
			}
			case NodeKind::DestroyDecl: {
				auto* ds = static_cast<DestroyDecl*>(stmt.ptr());
				ds->body = boxAndRewriteStmt(ds->body);
				return stmt;
			}
			case NodeKind::PropertyDecl: {
				auto* prop = static_cast<PropertyDecl*>(stmt.ptr());
				if (prop->hasGetter && prop->getterBody != nullptr) {
					prop->getterBody = boxAndRewriteStmt(prop->getterBody);
				}
				if (prop->hasSetter && prop->setterBody != nullptr) {
					prop->setterBody = boxAndRewriteStmt(prop->setterBody);
					VarBinding** bp = propSetterValToBinding.getOrNull(ptrKey(stmt.ptr()));
					if (bp != nullptr && (*bp)->isCaptured && (*bp)->isValueType) {
						prependBoxDeclForParam(prop->setterBody, *bp, prop->range);
					}
				}
				return stmt;
			}
			case NodeKind::ClassDecl: {
				auto* cl = static_cast<ClassDecl*>(stmt.ptr());
				if (!cl->typeParams.isEmpty()) return stmt;
				for (int i = 0; i < cl->members.count(); i++) {
					if (cl->members[i] != nullptr && cl->members[i]->kind != NodeKind::Decl) {
						cl->members[i] = boxAndRewriteStmt(cl->members[i]);
					}
				}
				return stmt;
			}
			case NodeKind::StructDecl: {
				auto* st = static_cast<StructDecl*>(stmt.ptr());
				if (!st->typeParams.isEmpty()) return stmt;
				for (int i = 0; i < st->members.count(); i++) {
					if (st->members[i] != nullptr && st->members[i]->kind != NodeKind::Decl) {
						st->members[i] = boxAndRewriteStmt(st->members[i]);
					}
				}
				return stmt;
			}
			case NodeKind::UnionDecl: {
				auto* un = static_cast<UnionDecl*>(stmt.ptr());
				for (int i = 0; i < un->members.count(); i++) {
					if (un->members[i] != nullptr && un->members[i]->kind != NodeKind::Decl) {
						un->members[i] = boxAndRewriteStmt(un->members[i]);
					}
				}
				return stmt;
			}
			default:
				return boxAndRewriteExpr(stmt);
		}
	}

	void prependBoxDeclForParam(wx::Ref<Node>& bodyNode, VarBinding* b, Range r) {
		if (bodyNode == nullptr || bodyNode->kind != NodeKind::Block) return;
		auto* blk = static_cast<Block*>(bodyNode.ptr());
		wx::Ref<Type> boxType = makeBoxType(b->type);
		wx::Ref<Node> initId = new ID(r, b->name);
		initId->type = b->type;
		skipBoxRewriteIds.set(ptrKey(initId.ptr()), true);
		wx::Ref<Node> boxCall = makeBoxCall(r, b->type, initId);
		wx::Ref<Node> boxDecl = new Decl(r, b->boxVarName, new TypeLiteral(r, boxType), boxCall);
		boxDecl->type = boxType;
		blk->body.insert(0, boxDecl);
	}

	wx::Ref<Node> boxAndRewriteExpr(wx::Ref<Node> const& expr) {
		if (expr == nullptr) return nullptr;
		switch (expr->kind) {
			case NodeKind::ID: {
				if (skipBoxRewriteIds.has(ptrKey(expr.ptr()))) return expr;
				VarBinding** bp = idToBinding.getOrNull(ptrKey(expr.ptr()));
				if (bp != nullptr && (*bp)->isCaptured && (*bp)->isValueType) {
					VarBinding* b = *bp;
					Range r = expr->range;
					wx::Ref<Type> boxType = makeBoxType(b->type);
					wx::Ref<Node> boxId = new ID(r, b->boxVarName);
					boxId->type = boxType;
					idToBinding.set(ptrKey(boxId.ptr()), b);
					wx::Ref<Node> ma = new MemberAccess(r, boxId, "value");
					ma->type = b->type;
					return ma;
				}
				return expr;
			}
			case NodeKind::StringInterp: {
				auto* si = static_cast<StringInterp*>(expr.ptr());
				for (int i = 0; i < si->parts.count(); i++) si->parts[i] = boxAndRewriteExpr(si->parts[i]);
				return expr;
			}
			case NodeKind::ListLiteral: {
				auto* ll = static_cast<ListLiteral*>(expr.ptr());
				for (int i = 0; i < ll->items.count(); i++) ll->items[i] = boxAndRewriteExpr(ll->items[i]);
				return expr;
			}
			case NodeKind::HashTableLiteral: {
				auto* ht = static_cast<HashTableLiteral*>(expr.ptr());
				for (int i = 0; i < ht->entries.count(); i++) {
					ht->entries[i].key = boxAndRewriteExpr(ht->entries[i].key);
					ht->entries[i].value = boxAndRewriteExpr(ht->entries[i].value);
				}
				return expr;
			}
			case NodeKind::TupleLiteral: {
				auto* tp = static_cast<TupleLiteral*>(expr.ptr());
				for (int i = 0; i < tp->entries.count(); i++) tp->entries[i].value = boxAndRewriteExpr(tp->entries[i].value);
				return expr;
			}
			case NodeKind::ParenExpr: {
				auto* pr = static_cast<ParenExpr*>(expr.ptr());
				pr->expr = boxAndRewriteExpr(pr->expr);
				return expr;
			}
			case NodeKind::ClosureLiteral: {
				auto* cl = static_cast<ClosureLiteral*>(expr.ptr());
				cl->body = boxAndRewriteStmt(cl->body);
				return expr;
			}
			case NodeKind::BinOp: {
				auto* bo = static_cast<BinOp*>(expr.ptr());
				bo->left = boxAndRewriteExpr(bo->left);
				bo->right = boxAndRewriteExpr(bo->right);
				return expr;
			}
			case NodeKind::UnOp: {
				auto* uo = static_cast<UnOp*>(expr.ptr());
				uo->expr = boxAndRewriteExpr(uo->expr);
				return expr;
			}
			case NodeKind::TypeCheck: {
				auto* tc = static_cast<TypeCheck*>(expr.ptr());
				tc->expr = boxAndRewriteExpr(tc->expr);
				return expr;
			}
			case NodeKind::TypeCast: {
				auto* tc = static_cast<TypeCast*>(expr.ptr());
				tc->expr = boxAndRewriteExpr(tc->expr);
				return expr;
			}
			case NodeKind::MemberAccess: {
				auto* ma = static_cast<MemberAccess*>(expr.ptr());
				ma->target = boxAndRewriteExpr(ma->target);
				return expr;
			}
			case NodeKind::GenericArgs: {
				auto* ga = static_cast<GenericArgs*>(expr.ptr());
				ga->target = boxAndRewriteExpr(ga->target);
				return expr;
			}
			case NodeKind::Call: {
				auto* c = static_cast<Call*>(expr.ptr());
				c->callee = boxAndRewriteExpr(c->callee);
				for (int i = 0; i < c->args.count(); i++) {
					c->args[i] = boxAndRewriteExpr(c->args[i]);
				}
				return expr;
			}
			case NodeKind::Subscript: {
				auto* sub = static_cast<Subscript*>(expr.ptr());
				sub->target = boxAndRewriteExpr(sub->target);
				sub->index = boxAndRewriteExpr(sub->index);
				return expr;
			}
			case NodeKind::ErrorPropagate: {
				auto* ep = static_cast<ErrorPropagate*>(expr.ptr());
				ep->expr = boxAndRewriteExpr(ep->expr);
				return expr;
			}
			case NodeKind::ErrorOr: {
				auto* eo = static_cast<ErrorOr*>(expr.ptr());
				eo->expr = boxAndRewriteExpr(eo->expr);
				eo->handler = boxAndRewriteStmt(eo->handler);
				return expr;
			}
			case NodeKind::If: {
				auto* ifn = static_cast<If*>(expr.ptr());
				ifn->condition = boxAndRewriteExpr(ifn->condition);
				ifn->thenBranch = boxAndRewriteStmt(ifn->thenBranch);
				if (ifn->elseBranch != nullptr) ifn->elseBranch = boxAndRewriteStmt(ifn->elseBranch);
				return expr;
			}
			case NodeKind::Switch: {
				auto* sw = static_cast<Switch*>(expr.ptr());
				sw->target = boxAndRewriteExpr(sw->target);
				for (int i = 0; i < sw->cases.count(); i++) {
					for (int j = 0; j < sw->cases[i].patterns.count(); j++) {
						sw->cases[i].patterns[j] = boxAndRewriteExpr(sw->cases[i].patterns[j]);
					}
					sw->cases[i].body = boxAndRewriteStmt(sw->cases[i].body);
				}
				return expr;
			}
			default:
				return expr;
		}
	}

	// ---- Phase 2C: Lower ClosureLiteral -> ClassDecl (inner-to-outer) & rewrite closure calls ----

	bool containsBinding(ClosureInfo* info, VarBinding* b) const {
		if (info == nullptr || b == nullptr) return false;
		for (int i = 0; i < info->captures.count(); i++) {
			if (info->captures[i] == b) return true;
		}
		return false;
	}

	wx::String captureFieldName(VarBinding* b) const {
		if (b->isSelf) return "__self";
		if (b->isValueType) return b->boxVarName;
		return b->name;
	}

	wx::Ref<Type> captureFieldType(VarBinding* b) {
		if (b->isValueType) return makeBoxType(b->type);
		return b->type ? b->type : ctx.typeUnknown;
	}

	wx::Ref<Node> rewriteCapturedIds(wx::Ref<Node> const& node, ClosureInfo* info, wx::Ref<Type> const& closureClassType) {
		if (node == nullptr) return nullptr;
		switch (node->kind) {
			case NodeKind::ID: {
				VarBinding** bp = idToBinding.getOrNull(ptrKey(node.ptr()));
				if (bp != nullptr && containsBinding(info, *bp)) {
					VarBinding* b = *bp;
					Range r = node->range;
					wx::Ref<Node> selfId = new ID(r, "self");
					selfId->type = closureClassType;
					wx::Ref<Node> ma = new MemberAccess(r, selfId, captureFieldName(b));
					ma->type = captureFieldType(b);
					return ma;
				}
				return node;
			}
			case NodeKind::Block: {
				auto* blk = static_cast<Block*>(node.ptr());
				for (int i = 0; i < blk->body.count(); i++) blk->body[i] = rewriteCapturedIds(blk->body[i], info, closureClassType);
				return node;
			}
			case NodeKind::Decl: {
				auto* dl = static_cast<Decl*>(node.ptr());
				dl->value = rewriteCapturedIds(dl->value, info, closureClassType);
				return node;
			}
			case NodeKind::Assign: {
				auto* as = static_cast<Assign*>(node.ptr());
				as->target = rewriteCapturedIds(as->target, info, closureClassType);
				as->value = rewriteCapturedIds(as->value, info, closureClassType);
				return node;
			}
			case NodeKind::Return: {
				auto* ret = static_cast<Return*>(node.ptr());
				ret->value = rewriteCapturedIds(ret->value, info, closureClassType);
				return node;
			}
			case NodeKind::While: {
				auto* wh = static_cast<While*>(node.ptr());
				wh->condition = rewriteCapturedIds(wh->condition, info, closureClassType);
				wh->body = rewriteCapturedIds(wh->body, info, closureClassType);
				return node;
			}
			case NodeKind::For: {
				auto* fr = static_cast<For*>(node.ptr());
				fr->iterable = rewriteCapturedIds(fr->iterable, info, closureClassType);
				fr->body = rewriteCapturedIds(fr->body, info, closureClassType);
				return node;
			}
			case NodeKind::StringInterp: {
				auto* si = static_cast<StringInterp*>(node.ptr());
				for (int i = 0; i < si->parts.count(); i++) si->parts[i] = rewriteCapturedIds(si->parts[i], info, closureClassType);
				return node;
			}
			case NodeKind::ListLiteral: {
				auto* ll = static_cast<ListLiteral*>(node.ptr());
				for (int i = 0; i < ll->items.count(); i++) ll->items[i] = rewriteCapturedIds(ll->items[i], info, closureClassType);
				return node;
			}
			case NodeKind::HashTableLiteral: {
				auto* ht = static_cast<HashTableLiteral*>(node.ptr());
				for (int i = 0; i < ht->entries.count(); i++) {
					ht->entries[i].key = rewriteCapturedIds(ht->entries[i].key, info, closureClassType);
					ht->entries[i].value = rewriteCapturedIds(ht->entries[i].value, info, closureClassType);
				}
				return node;
			}
			case NodeKind::TupleLiteral: {
				auto* tp = static_cast<TupleLiteral*>(node.ptr());
				for (int i = 0; i < tp->entries.count(); i++) tp->entries[i].value = rewriteCapturedIds(tp->entries[i].value, info, closureClassType);
				return node;
			}
			case NodeKind::ParenExpr: {
				auto* pr = static_cast<ParenExpr*>(node.ptr());
				pr->expr = rewriteCapturedIds(pr->expr, info, closureClassType);
				return node;
			}
			case NodeKind::BinOp: {
				auto* bo = static_cast<BinOp*>(node.ptr());
				bo->left = rewriteCapturedIds(bo->left, info, closureClassType);
				bo->right = rewriteCapturedIds(bo->right, info, closureClassType);
				return node;
			}
			case NodeKind::UnOp: {
				auto* uo = static_cast<UnOp*>(node.ptr());
				uo->expr = rewriteCapturedIds(uo->expr, info, closureClassType);
				return node;
			}
			case NodeKind::TypeCheck: {
				auto* tc = static_cast<TypeCheck*>(node.ptr());
				tc->expr = rewriteCapturedIds(tc->expr, info, closureClassType);
				return node;
			}
			case NodeKind::TypeCast: {
				auto* tc = static_cast<TypeCast*>(node.ptr());
				tc->expr = rewriteCapturedIds(tc->expr, info, closureClassType);
				return node;
			}
			case NodeKind::MemberAccess: {
				auto* ma = static_cast<MemberAccess*>(node.ptr());
				ma->target = rewriteCapturedIds(ma->target, info, closureClassType);
				return node;
			}
			case NodeKind::GenericArgs: {
				auto* ga = static_cast<GenericArgs*>(node.ptr());
				ga->target = rewriteCapturedIds(ga->target, info, closureClassType);
				return node;
			}
			case NodeKind::Call: {
				auto* c = static_cast<Call*>(node.ptr());
				c->callee = rewriteCapturedIds(c->callee, info, closureClassType);
				for (int i = 0; i < c->args.count(); i++) c->args[i] = rewriteCapturedIds(c->args[i], info, closureClassType);
				return node;
			}
			case NodeKind::Subscript: {
				auto* sub = static_cast<Subscript*>(node.ptr());
				sub->target = rewriteCapturedIds(sub->target, info, closureClassType);
				sub->index = rewriteCapturedIds(sub->index, info, closureClassType);
				return node;
			}
			case NodeKind::ErrorPropagate: {
				auto* ep = static_cast<ErrorPropagate*>(node.ptr());
				ep->expr = rewriteCapturedIds(ep->expr, info, closureClassType);
				return node;
			}
			case NodeKind::ErrorOr: {
				auto* eo = static_cast<ErrorOr*>(node.ptr());
				eo->expr = rewriteCapturedIds(eo->expr, info, closureClassType);
				eo->handler = rewriteCapturedIds(eo->handler, info, closureClassType);
				return node;
			}
			case NodeKind::If: {
				auto* ifn = static_cast<If*>(node.ptr());
				ifn->condition = rewriteCapturedIds(ifn->condition, info, closureClassType);
				ifn->thenBranch = rewriteCapturedIds(ifn->thenBranch, info, closureClassType);
				if (ifn->elseBranch != nullptr) ifn->elseBranch = rewriteCapturedIds(ifn->elseBranch, info, closureClassType);
				return node;
			}
			case NodeKind::Switch: {
				auto* sw = static_cast<Switch*>(node.ptr());
				sw->target = rewriteCapturedIds(sw->target, info, closureClassType);
				for (int i = 0; i < sw->cases.count(); i++) {
					for (int j = 0; j < sw->cases[i].patterns.count(); j++) {
						sw->cases[i].patterns[j] = rewriteCapturedIds(sw->cases[i].patterns[j], info, closureClassType);
					}
					sw->cases[i].body = rewriteCapturedIds(sw->cases[i].body, info, closureClassType);
				}
				return node;
			}
			default:
				return node;
		}
	}

	wx::Ref<Node> lowerStmt(wx::Ref<Node> const& stmt) {
		if (stmt == nullptr) return nullptr;
		switch (stmt->kind) {
			case NodeKind::Block: {
				auto* blk = static_cast<Block*>(stmt.ptr());
				for (int i = 0; i < blk->body.count(); i++) blk->body[i] = lowerStmt(blk->body[i]);
				return stmt;
			}
			case NodeKind::Decl: {
				auto* dl = static_cast<Decl*>(stmt.ptr());
				if (dl->value != nullptr) dl->value = lowerExpr(dl->value);
				return stmt;
			}
			case NodeKind::Assign: {
				auto* as = static_cast<Assign*>(stmt.ptr());
				as->target = lowerExpr(as->target);
				as->value = lowerExpr(as->value);
				return stmt;
			}
			case NodeKind::Return: {
				auto* ret = static_cast<Return*>(stmt.ptr());
				if (ret->value != nullptr) ret->value = lowerExpr(ret->value);
				return stmt;
			}
			case NodeKind::While: {
				auto* wh = static_cast<While*>(stmt.ptr());
				wh->condition = lowerExpr(wh->condition);
				wh->body = lowerStmt(wh->body);
				return stmt;
			}
			case NodeKind::For: {
				auto* fr = static_cast<For*>(stmt.ptr());
				fr->iterable = lowerExpr(fr->iterable);
				fr->body = lowerStmt(fr->body);
				return stmt;
			}
			case NodeKind::FuncDecl: {
				auto* fn = static_cast<FuncDecl*>(stmt.ptr());
				if (!fn->typeParams.isEmpty()) return stmt;
				fn->body = lowerStmt(fn->body);
				return stmt;
			}
			case NodeKind::CreateDecl: {
				auto* cr = static_cast<CreateDecl*>(stmt.ptr());
				cr->body = lowerStmt(cr->body);
				return stmt;
			}
			case NodeKind::DestroyDecl: {
				auto* ds = static_cast<DestroyDecl*>(stmt.ptr());
				ds->body = lowerStmt(ds->body);
				return stmt;
			}
			case NodeKind::PropertyDecl: {
				auto* prop = static_cast<PropertyDecl*>(stmt.ptr());
				if (prop->hasGetter && prop->getterBody != nullptr) prop->getterBody = lowerStmt(prop->getterBody);
				if (prop->hasSetter && prop->setterBody != nullptr) prop->setterBody = lowerStmt(prop->setterBody);
				return stmt;
			}
			case NodeKind::ClassDecl: {
				auto* cl = static_cast<ClassDecl*>(stmt.ptr());
				if (!cl->typeParams.isEmpty()) return stmt;
				for (int i = 0; i < cl->members.count(); i++) cl->members[i] = lowerStmt(cl->members[i]);
				return stmt;
			}
			case NodeKind::StructDecl: {
				auto* st = static_cast<StructDecl*>(stmt.ptr());
				if (!st->typeParams.isEmpty()) return stmt;
				for (int i = 0; i < st->members.count(); i++) st->members[i] = lowerStmt(st->members[i]);
				return stmt;
			}
			case NodeKind::UnionDecl: {
				auto* un = static_cast<UnionDecl*>(stmt.ptr());
				for (int i = 0; i < un->members.count(); i++) un->members[i] = lowerStmt(un->members[i]);
				return stmt;
			}
			default:
				return lowerExpr(stmt);
		}
	}

	wx::Ref<Node> lowerExpr(wx::Ref<Node> const& expr) {
		if (expr == nullptr) return nullptr;
		switch (expr->kind) {
			case NodeKind::StringInterp: {
				auto* si = static_cast<StringInterp*>(expr.ptr());
				for (int i = 0; i < si->parts.count(); i++) si->parts[i] = lowerExpr(si->parts[i]);
				return expr;
			}
			case NodeKind::ListLiteral: {
				auto* ll = static_cast<ListLiteral*>(expr.ptr());
				for (int i = 0; i < ll->items.count(); i++) ll->items[i] = lowerExpr(ll->items[i]);
				return expr;
			}
			case NodeKind::HashTableLiteral: {
				auto* ht = static_cast<HashTableLiteral*>(expr.ptr());
				for (int i = 0; i < ht->entries.count(); i++) {
					ht->entries[i].key = lowerExpr(ht->entries[i].key);
					ht->entries[i].value = lowerExpr(ht->entries[i].value);
				}
				return expr;
			}
			case NodeKind::TupleLiteral: {
				auto* tp = static_cast<TupleLiteral*>(expr.ptr());
				for (int i = 0; i < tp->entries.count(); i++) tp->entries[i].value = lowerExpr(tp->entries[i].value);
				return expr;
			}
			case NodeKind::ParenExpr: {
				auto* pr = static_cast<ParenExpr*>(expr.ptr());
				pr->expr = lowerExpr(pr->expr);
				return expr;
			}
			case NodeKind::ClosureLiteral: {
				auto* cl = static_cast<ClosureLiteral*>(expr.ptr());
				// Lower inner closures first!
				cl->body = lowerStmt(cl->body);

				ClosureInfo** infoPtr = closureMap.getOrNull(ptrKey(cl));
				ClosureInfo* info = infoPtr ? *infoPtr : nullptr;
				if (info == nullptr) return expr;

				Range r = cl->range;
				wx::Ref<Type> classUnitType = new UnitType(info->className);
				wx::Ref<Type> closureSigType = cl->type;
				wx::Ref<Type> retType = ctx.typeVoid;
				wx::List<wx::Ref<Type>> paramTypes;
				if (closureSigType != nullptr && closureSigType->kind == TypeKind::Closure) {
					auto* ct = static_cast<ClosureType*>(closureSigType.ptr());
					paramTypes = ct->params;
					if (ct->returnType != nullptr) retType = ct->returnType;
				}

				// Rewrite captured IDs inside closure body to self.<capField>
				cl->body = rewriteCapturedIds(cl->body, info, classUnitType);

				// Build members of the closure ClassDecl
				wx::List<wx::Ref<Node>> members;
				wx::List<FuncParam> ctorParams;
				wx::List<wx::Ref<Node>> ctorAssigns;
				wx::List<wx::Ref<Node>> ctorArgs;

				for (int i = 0; i < info->captures.count(); i++) {
					VarBinding* b = info->captures[i];
					wx::String fName = captureFieldName(b);
					wx::Ref<Type> fType = captureFieldType(b);
					wx::Ref<TypeLiteral> fTL = new TypeLiteral(r, fType);

					wx::Ref<Node> fieldDecl = new Decl(r, fName, fTL, nullptr);
					fieldDecl->type = fType;
					members.append(fieldDecl);

					ctorParams.append(FuncParam{r, fName, fTL, nullptr});

					wx::Ref<Node> selfId = new ID(r, "self");
					selfId->type = classUnitType;
					wx::Ref<Node> lhs = new MemberAccess(r, selfId, fName);
					lhs->type = fType;
					wx::Ref<Node> rhs = new ID(r, fName);
					rhs->type = fType;
					wx::Ref<Node> asgn = new Assign(r, lhs, rhs);
					asgn->type = fType;
					ctorAssigns.append(asgn);

					wx::String argSym = b->isSelf ? wx::String("self") : (b->isValueType ? b->boxVarName : b->name);
					wx::Ref<Node> argId = new ID(r, argSym);
					argId->type = fType;
					idToBinding.set(ptrKey(argId.ptr()), b);
					ctorArgs.append(argId);
				}

				members.append(new CreateDecl(r, ctorParams, false, new Block(r, ctorAssigns)));

				// Build `func call(...) Ret`
				wx::List<FuncParam> callParams;
				for (int i = 0; i < cl->params.count(); i++) {
					wx::Ref<Type> pt = (i < paramTypes.count())
						? paramTypes[i]
						: (cl->params[i].typeLiteral ? cl->params[i].typeLiteral->type : ctx.typeUnknown);
					callParams.append(FuncParam{
						cl->params[i].range,
						cl->params[i].name,
						new TypeLiteral(cl->params[i].range, pt),
						nullptr
					});
				}
				wx::Ref<Node> callBody = cl->body;
				if (callBody == nullptr) {
					callBody = new Block(r, {});
				} else if (callBody->kind != NodeKind::Block) {
					wx::List<wx::Ref<Node>> stmts;
					if (ctx.isVoidType(retType)) {
						stmts.append(callBody);
					} else {
						stmts.append(new Return(callBody->range, callBody));
					}
					callBody = new Block(callBody->range, stmts);
				}
				wx::Ref<FuncDecl> callFn = new FuncDecl(
					r,
					"call",
					{},
					callParams,
					new TypeLiteral(r, retType),
					ctx.isErrorType(retType),
					false,
					false,
					callBody
				);
				callFn->type = closureSigType;
				members.append(callFn);

				wx::Ref<ClassDecl> cls = new ClassDecl(r, info->className, {}, false, nullptr, members);
				cls->type = classUnitType;
				info->generatedClass = cls;
				pendingClasses.append(cls);

				wx::Ref<Node> calleeId = new ID(r, info->className);
				calleeId->type = classUnitType;
				wx::Ref<Node> ctorCall = new Call(r, calleeId, ctorArgs);
				ctorCall->type = closureSigType;
				return ctorCall;
			}
			case NodeKind::BinOp: {
				auto* bo = static_cast<BinOp*>(expr.ptr());
				bo->left = lowerExpr(bo->left);
				bo->right = lowerExpr(bo->right);
				return expr;
			}
			case NodeKind::UnOp: {
				auto* uo = static_cast<UnOp*>(expr.ptr());
				uo->expr = lowerExpr(uo->expr);
				return expr;
			}
			case NodeKind::TypeCheck: {
				auto* tc = static_cast<TypeCheck*>(expr.ptr());
				tc->expr = lowerExpr(tc->expr);
				return expr;
			}
			case NodeKind::TypeCast: {
				auto* tc = static_cast<TypeCast*>(expr.ptr());
				tc->expr = lowerExpr(tc->expr);
				return expr;
			}
			case NodeKind::MemberAccess: {
				auto* ma = static_cast<MemberAccess*>(expr.ptr());
				ma->target = lowerExpr(ma->target);
				return expr;
			}
			case NodeKind::GenericArgs: {
				auto* ga = static_cast<GenericArgs*>(expr.ptr());
				ga->target = lowerExpr(ga->target);
				return expr;
			}
			case NodeKind::Call: {
				auto* c = static_cast<Call*>(expr.ptr());
				bool isDirect = directFuncCallNodes.has(ptrKey(c));
				c->callee = lowerExpr(c->callee);
				for (int i = 0; i < c->args.count(); i++) {
					c->args[i] = lowerExpr(c->args[i]);
				}
				if (!isDirect && c->callee != nullptr && c->callee->type != nullptr) {
					wx::Ref<Type> ct = ctx.canonicalizeType(c->callee->type);
					if (ct != nullptr && ct->kind == TypeKind::Closure) {
						wx::Ref<MemberAccess> callAccess = new MemberAccess(c->callee->range, c->callee, "call");
						callAccess->type = ct;
						c->callee = callAccess;
					}
				}
				return expr;
			}
			case NodeKind::Subscript: {
				auto* sub = static_cast<Subscript*>(expr.ptr());
				sub->target = lowerExpr(sub->target);
				sub->index = lowerExpr(sub->index);
				return expr;
			}
			case NodeKind::ErrorPropagate: {
				auto* ep = static_cast<ErrorPropagate*>(expr.ptr());
				ep->expr = lowerExpr(ep->expr);
				return expr;
			}
			case NodeKind::ErrorOr: {
				auto* eo = static_cast<ErrorOr*>(expr.ptr());
				eo->expr = lowerExpr(eo->expr);
				eo->handler = lowerStmt(eo->handler);
				return expr;
			}
			case NodeKind::If: {
				auto* ifn = static_cast<If*>(expr.ptr());
				ifn->condition = lowerExpr(ifn->condition);
				ifn->thenBranch = lowerStmt(ifn->thenBranch);
				if (ifn->elseBranch != nullptr) ifn->elseBranch = lowerStmt(ifn->elseBranch);
				return expr;
			}
			case NodeKind::Switch: {
				auto* sw = static_cast<Switch*>(expr.ptr());
				sw->target = lowerExpr(sw->target);
				for (int i = 0; i < sw->cases.count(); i++) {
					for (int j = 0; j < sw->cases[i].patterns.count(); j++) {
						sw->cases[i].patterns[j] = lowerExpr(sw->cases[i].patterns[j]);
					}
					sw->cases[i].body = lowerStmt(sw->cases[i].body);
				}
				return expr;
			}
			default:
				return expr;
		}
	}

	void runOnSources(wx::List<wx::Ref<Node>> const& roots) {
		if (roots.isEmpty()) return;
		for (int i = 0; i < roots.count(); i++) {
			recordExistingBoxClasses(roots[i]);
		}
		LexScope* modScope = newScope(nullptr, nullptr);
		for (int i = 0; i < roots.count(); i++) {
			if (roots[i] == nullptr || roots[i]->kind != NodeKind::Source) continue;
			auto* src = static_cast<Source*>(roots[i].ptr());
			for (int j = 0; j < src->body.count(); j++) {
				predeclareTopLevel(modScope, src->body[j]);
			}
		}
		for (int i = 0; i < roots.count(); i++) {
			if (roots[i] == nullptr || roots[i]->kind != NodeKind::Source) continue;
			auto* src = static_cast<Source*>(roots[i].ptr());
			for (int j = 0; j < src->body.count(); j++) {
				analyzeStmt(modScope, nullptr, src->body[j]);
			}
		}
		for (int i = 0; i < roots.count(); i++) {
			if (roots[i] == nullptr || roots[i]->kind != NodeKind::Source) continue;
			auto* src = static_cast<Source*>(roots[i].ptr());
			for (int j = 0; j < src->body.count(); j++) {
				src->body[j] = boxAndRewriteStmt(src->body[j]);
			}
		}
		for (int i = 0; i < roots.count(); i++) {
			if (roots[i] == nullptr || roots[i]->kind != NodeKind::Source) continue;
			auto* src = static_cast<Source*>(roots[i].ptr());
			for (int j = 0; j < src->body.count(); j++) {
				src->body[j] = lowerStmt(src->body[j]);
			}
		}
		if (!pendingClasses.isEmpty() && roots[0] != nullptr && roots[0]->kind == NodeKind::Source) {
			auto* src0 = static_cast<Source*>(roots[0].ptr());
			for (int i = 0; i < pendingClasses.count(); i++) {
				src0->body.append(pendingClasses[i]);
			}
			pendingClasses.clear();
		}
	}
};

} // namespace

void PassLowerClosure::runFiles(wx::List<wx::Ref<Node>> const& roots) {
	LowerClosureImpl impl(ctx, nextClosureId);
	impl.runOnSources(roots);
}

wx::Ref<Node> PassLowerClosure::run(wx::Ref<Node> const& root) {
	LowerClosureImpl impl(ctx, nextClosureId);
	wx::List<wx::Ref<Node>> roots;
	roots.append(root);
	impl.runOnSources(roots);
	return root;
}
