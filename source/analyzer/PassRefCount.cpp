#include "analyzer/PassRefCount.hpp"
#include "wx/core/Conv.hpp"

namespace {

struct RcVar {
	wx::String name;
	wx::Ref<Type> type;
};

struct RcScope {
	bool isLoop = false;
	bool isFuncBoundary = false;
	wx::List<RcVar> vars;
};

struct RefCountImpl {
	AnalyzerContext& ctx;
	int tempCounter = 0;
	wx::List<RcScope> scopeStack;

	RefCountImpl(AnalyzerContext& ctx): ctx{ctx} {
	}

	wx::String nextTempName() {
		wx::String s("__rc_t");
		s.append(wx::int64ToString(tempCounter++));
		return s;
	}

	bool isManaged(wx::Ref<Type> const& type) {
		return ctx.isManagedType(type);
	}

	bool isPropertyMemberAccess(wx::Ref<Node> const& node) {
		if (node == nullptr || node->kind != NodeKind::MemberAccess) return false;
		auto* ma = static_cast<MemberAccess*>(node.ptr());
		if (ma->target == nullptr || ma->target->type == nullptr) return false;
		wx::Ref<SymbolInfo> typeSym = ctx.resolveTypeSymbol(ma->target->type);
		if (typeSym == nullptr) return false;
		if (typeSym->name == "Array" || typeSym->name == "HashTable") return false;
		wx::Ref<SymbolInfo> mem = ctx.lookupMemberInType(typeSym, ma->member);
		if (mem == nullptr || mem->kind != SymbolKind::Property) return false;
		if (typeSym->name == "WeakRef" && ma->member == "value") return true;
		return mem->declNode != nullptr && mem->declNode->kind == NodeKind::PropertyDecl;
	}

	bool isOwnedExpr(wx::Ref<Node> const& expr) {
		if (expr == nullptr) return false;
		switch (expr->kind) {
			case NodeKind::StringLiteral:
			case NodeKind::StringInterp:
			case NodeKind::ListLiteral:
			case NodeKind::HashTableLiteral:
			case NodeKind::TupleLiteral:
			case NodeKind::Call:
			case NodeKind::RefAdd:
			case NodeKind::ErrorPropagate:
			case NodeKind::ErrorOr:
			case NodeKind::If:
			case NodeKind::Switch:
				return true;
			case NodeKind::ParenExpr:
				return isOwnedExpr(static_cast<ParenExpr*>(expr.ptr())->expr);
			case NodeKind::TypeCast:
				return isOwnedExpr(static_cast<TypeCast*>(expr.ptr())->expr);
			case NodeKind::MemberAccess:
				return isPropertyMemberAccess(expr);
			default:
				return false;
		}
	}

	wx::Ref<Node> makeRetain(wx::Ref<Node> const& expr) {
		if (expr == nullptr || expr->kind == NodeKind::NullLiteral || expr->kind == NodeKind::RefAdd) {
			return expr;
		}
		wx::Ref<RefAdd> ra = new RefAdd(expr->range, expr);
		ra->type = expr->type;
		return ra;
	}

	wx::Ref<Node> makeRelease(wx::Ref<Node> const& expr) {
		wx::Ref<RefRemove> rr = new RefRemove(expr->range, expr);
		rr->type = ctx.typeVoid;
		return rr;
	}

	wx::Ref<Node> cloneLValue(wx::Ref<Node> const& node) {
		if (node == nullptr) return nullptr;
		switch (node->kind) {
			case NodeKind::ID: {
				auto* id = new ID(node->range, static_cast<ID*>(node.ptr())->symbol);
				id->type = node->type;
				return id;
			}
			case NodeKind::MemberAccess: {
				auto* ma = static_cast<MemberAccess*>(node.ptr());
				auto* copy = new MemberAccess(ma->range, cloneLValue(ma->target), ma->member);
				copy->type = ma->type;
				return copy;
			}
			case NodeKind::Subscript: {
				auto* sub = static_cast<Subscript*>(node.ptr());
				auto* copy = new Subscript(sub->range, cloneLValue(sub->target), cloneLValue(sub->index));
				copy->type = sub->type;
				return copy;
			}
			case NodeKind::ParenExpr: {
				auto* pr = static_cast<ParenExpr*>(node.ptr());
				auto* copy = new ParenExpr(pr->range, cloneLValue(pr->expr));
				copy->type = pr->type;
				return copy;
			}
			case NodeKind::IntLiteral: {
				auto* il = new IntLiteral(node->range, static_cast<IntLiteral*>(node.ptr())->value);
				il->type = node->type;
				return il;
			}
			case NodeKind::StringLiteral: {
				auto* sl = new StringLiteral(node->range, static_cast<StringLiteral*>(node.ptr())->value);
				sl->type = node->type;
				return sl;
			}
			default:
				return node;
		}
	}

	bool hasAnyActiveVarsInFunc() const {
		for (int i = scopeStack.count() - 1; i >= 0; i--) {
			if (!scopeStack[i].vars.isEmpty()) return true;
			if (scopeStack[i].isFuncBoundary) break;
		}
		return false;
	}

	void emitScopeReleases(int scopeIdx, wx::List<wx::Ref<Node>>& outStmts, Range r) {
		RcScope const& sc = scopeStack[scopeIdx];
		for (int i = sc.vars.count() - 1; i >= 0; i--) {
			wx::Ref<ID> id = new ID(r, sc.vars[i].name);
			id->type = sc.vars[i].type;
			outStmts.append(makeRelease(id));
		}
	}

	void emitFuncExitReleases(wx::List<wx::Ref<Node>>& outStmts, Range r) {
		for (int i = scopeStack.count() - 1; i >= 0; i--) {
			emitScopeReleases(i, outStmts, r);
			if (scopeStack[i].isFuncBoundary) break;
		}
	}

	void emitLoopExitReleases(int loopDepth, wx::List<wx::Ref<Node>>& outStmts, Range r) {
		int seenLoops = 0;
		for (int i = scopeStack.count() - 1; i >= 0; i--) {
			emitScopeReleases(i, outStmts, r);
			if (scopeStack[i].isLoop) {
				seenLoops++;
				if (seenLoops >= loopDepth) break;
			}
			if (scopeStack[i].isFuncBoundary) break;
		}
	}

	// Hoist owned managed subexpressions into preStmts and record them in tempVars so
	// they are released after the enclosing statement (and on early return/break/continue inside If/Switch).
	wx::Ref<Node> hoistOwnedSubexpr(
		wx::Ref<Node> const& expr,
		wx::List<wx::Ref<Node>>& preStmts,
		wx::List<RcVar>& tempVars
	) {
		if (expr == nullptr) return nullptr;
		if (expr->kind == NodeKind::NullLiteral || expr->kind == NodeKind::RefAdd) return expr;

		if (isManaged(expr->type) && isOwnedExpr(expr)) {
			wx::Ref<Node> inner = hoistChildren(expr, preStmts, tempVars);
			wx::String tmpName = nextTempName();
			wx::Ref<Decl> tmpDecl = new Decl(inner->range, tmpName, new TypeLiteral(inner->range, inner->type), inner);
			tmpDecl->type = inner->type;
			preStmts.append(tmpDecl);
			tempVars.append(RcVar{tmpName, inner->type});
			if (!scopeStack.isEmpty()) {
				scopeStack.getLast().vars.append(RcVar{tmpName, inner->type});
			}
			wx::Ref<ID> tmpId = new ID(inner->range, tmpName);
			tmpId->type = inner->type;
			return tmpId;
		}
		return hoistChildren(expr, preStmts, tempVars);
	}

	wx::Ref<Node> hoistChildren(
		wx::Ref<Node> const& expr,
		wx::List<wx::Ref<Node>>& preStmts,
		wx::List<RcVar>& tempVars
	) {
		if (expr == nullptr) return nullptr;
		switch (expr->kind) {
			case NodeKind::StringInterp: {
				auto* si = static_cast<StringInterp*>(expr.ptr());
				for (int i = 0; i < si->parts.count(); i++) {
					si->parts[i] = hoistOwnedSubexpr(si->parts[i], preStmts, tempVars);
				}
				return expr;
			}
			case NodeKind::ListLiteral: {
				auto* ll = static_cast<ListLiteral*>(expr.ptr());
				for (int i = 0; i < ll->items.count(); i++) {
					ll->items[i] = makeOwnedValue(ll->items[i], preStmts, tempVars);
				}
				return expr;
			}
			case NodeKind::HashTableLiteral: {
				auto* ht = static_cast<HashTableLiteral*>(expr.ptr());
				for (int i = 0; i < ht->entries.count(); i++) {
					ht->entries[i].key = makeOwnedValue(ht->entries[i].key, preStmts, tempVars);
					ht->entries[i].value = makeOwnedValue(ht->entries[i].value, preStmts, tempVars);
				}
				return expr;
			}
			case NodeKind::TupleLiteral: {
				auto* tp = static_cast<TupleLiteral*>(expr.ptr());
				for (int i = 0; i < tp->entries.count(); i++) {
					tp->entries[i].value = makeOwnedValue(tp->entries[i].value, preStmts, tempVars);
				}
				return expr;
			}
			case NodeKind::If: {
				auto* ifn = static_cast<If*>(expr.ptr());
				ifn->condition = hoistOwnedSubexpr(ifn->condition, preStmts, tempVars);
				ifn->thenBranch = makeOwnedBranch(ifn->thenBranch);
				if (ifn->elseBranch != nullptr) {
					ifn->elseBranch = makeOwnedBranch(ifn->elseBranch);
				}
				return expr;
			}
			case NodeKind::Switch: {
				auto* sw = static_cast<Switch*>(expr.ptr());
				sw->target = hoistOwnedSubexpr(sw->target, preStmts, tempVars);
				for (int i = 0; i < sw->cases.count(); i++) {
					for (int j = 0; j < sw->cases[i].patterns.count(); j++) {
						sw->cases[i].patterns[j] = hoistOwnedSubexpr(sw->cases[i].patterns[j], preStmts, tempVars);
					}
					sw->cases[i].body = makeOwnedBranch(sw->cases[i].body);
				}
				return expr;
			}
			case NodeKind::ParenExpr: {
				auto* pr = static_cast<ParenExpr*>(expr.ptr());
				pr->expr = hoistChildren(pr->expr, preStmts, tempVars);
				return expr;
			}
			case NodeKind::BinOp: {
				auto* bo = static_cast<BinOp*>(expr.ptr());
				bo->left = hoistOwnedSubexpr(bo->left, preStmts, tempVars);
				if (bo->op != Op::LogicAnd && bo->op != Op::LogicOr) {
					bo->right = hoistOwnedSubexpr(bo->right, preStmts, tempVars);
				}
				return expr;
			}
			case NodeKind::UnOp: {
				auto* uo = static_cast<UnOp*>(expr.ptr());
				uo->expr = hoistOwnedSubexpr(uo->expr, preStmts, tempVars);
				return expr;
			}
			case NodeKind::TypeCheck: {
				auto* tc = static_cast<TypeCheck*>(expr.ptr());
				tc->expr = hoistOwnedSubexpr(tc->expr, preStmts, tempVars);
				return expr;
			}
			case NodeKind::TypeCast: {
				auto* tc = static_cast<TypeCast*>(expr.ptr());
				tc->expr = hoistOwnedSubexpr(tc->expr, preStmts, tempVars);
				return expr;
			}
			case NodeKind::MemberAccess: {
				auto* ma = static_cast<MemberAccess*>(expr.ptr());
				ma->target = hoistOwnedSubexpr(ma->target, preStmts, tempVars);
				return expr;
			}
			case NodeKind::Call: {
				auto* c = static_cast<Call*>(expr.ptr());
				c->callee = hoistOwnedSubexpr(c->callee, preStmts, tempVars);
				for (int i = 0; i < c->args.count(); i++) {
					c->args[i] = hoistOwnedSubexpr(c->args[i], preStmts, tempVars);
				}
				return expr;
			}
			case NodeKind::Subscript: {
				auto* sub = static_cast<Subscript*>(expr.ptr());
				sub->target = hoistOwnedSubexpr(sub->target, preStmts, tempVars);
				sub->index = hoistOwnedSubexpr(sub->index, preStmts, tempVars);
				return expr;
			}
			case NodeKind::ErrorPropagate: {
				auto* ep = static_cast<ErrorPropagate*>(expr.ptr());
				ep->expr = hoistOwnedSubexpr(ep->expr, preStmts, tempVars);
				return expr;
			}
			case NodeKind::ErrorOr: {
				auto* eo = static_cast<ErrorOr*>(expr.ptr());
				eo->expr = hoistOwnedSubexpr(eo->expr, preStmts, tempVars);
				if (eo->handler != nullptr && eo->handler->kind == NodeKind::Block) {
					auto* hblk = static_cast<Block*>(eo->handler.ptr());
					scopeStack.append(RcScope{false, false, {RcVar{"error", ctx.typeError}}});
					processStmtList(hblk->body, true, hblk->range);
					scopeStack.removeLast();
				} else {
					eo->handler = processBlock(eo->handler, false, false);
				}
				return expr;
			}
			default:
				return expr;
		}
	}

	void popTempVars(wx::List<RcVar> const& tempVars, wx::List<wx::Ref<Node>>& outStmts, Range r) {
		if (tempVars.isEmpty()) return;
		if (!scopeStack.isEmpty()) {
			RcScope& sc = scopeStack.getLast();
			for (int i = 0; i < tempVars.count(); i++) {
				if (!sc.vars.isEmpty()) sc.vars.removeLast();
			}
		}
		for (int i = tempVars.count() - 1; i >= 0; i--) {
			wx::Ref<ID> id = new ID(r, tempVars[i].name);
			id->type = tempVars[i].type;
			outStmts.append(makeRelease(id));
		}
	}

	// Ensure expression evaluates to an owned (+1) managed value (for Decl/Assign/Return/Branch)
	wx::Ref<Node> makeOwnedValue(
		wx::Ref<Node> expr,
		wx::List<wx::Ref<Node>>& preStmts,
		wx::List<RcVar>& tempVars
	) {
		if (expr == nullptr) return nullptr;
		if (!isManaged(expr->type)) {
			return hoistChildren(expr, preStmts, tempVars);
		}
		if (expr->kind == NodeKind::ParenExpr) {
			auto* pe = static_cast<ParenExpr*>(expr.ptr());
			pe->expr = makeOwnedValue(pe->expr, preStmts, tempVars);
			return expr;
		}
		if (expr->kind == NodeKind::TypeCast) {
			auto* tc = static_cast<TypeCast*>(expr.ptr());
			tc->expr = makeOwnedValue(tc->expr, preStmts, tempVars);
			return expr;
		}
		if (expr->kind == NodeKind::If) {
			auto* ifn = static_cast<If*>(expr.ptr());
			ifn->condition = hoistOwnedSubexpr(ifn->condition, preStmts, tempVars);
			ifn->thenBranch = makeOwnedBranch(ifn->thenBranch);
			if (ifn->elseBranch != nullptr) {
				ifn->elseBranch = makeOwnedBranch(ifn->elseBranch);
			}
			return expr;
		}
		if (expr->kind == NodeKind::Switch) {
			auto* sw = static_cast<Switch*>(expr.ptr());
			sw->target = hoistOwnedSubexpr(sw->target, preStmts, tempVars);
			for (int i = 0; i < sw->cases.count(); i++) {
				for (int j = 0; j < sw->cases[i].patterns.count(); j++) {
					sw->cases[i].patterns[j] = hoistOwnedSubexpr(sw->cases[i].patterns[j], preStmts, tempVars);
				}
				sw->cases[i].body = makeOwnedBranch(sw->cases[i].body);
			}
			return expr;
		}
		expr = hoistChildren(expr, preStmts, tempVars);
		if (isManaged(expr->type) && !isOwnedExpr(expr) && expr->kind != NodeKind::NullLiteral) {
			return makeRetain(expr);
		}
		return expr;
	}

	wx::Ref<Node> makeOwnedBranch(wx::Ref<Node> const& branch) {
		if (branch == nullptr) return nullptr;
		if (branch->kind == NodeKind::Block) {
			return processBlock(branch, false, false);
		}
		if (branch->kind == NodeKind::ParenExpr) {
			auto* pe = static_cast<ParenExpr*>(branch.ptr());
			pe->expr = makeOwnedBranch(pe->expr);
			return branch;
		}
		if (branch->kind == NodeKind::TypeCast) {
			auto* tc = static_cast<TypeCast*>(branch.ptr());
			tc->expr = makeOwnedBranch(tc->expr);
			return branch;
		}
		if (branch->kind == NodeKind::If) {
			auto* ifn = static_cast<If*>(branch.ptr());
			ifn->thenBranch = makeOwnedBranch(ifn->thenBranch);
			if (ifn->elseBranch != nullptr) ifn->elseBranch = makeOwnedBranch(ifn->elseBranch);
			return branch;
		}
		if (branch->kind == NodeKind::Switch) {
			auto* sw = static_cast<Switch*>(branch.ptr());
			for (int i = 0; i < sw->cases.count(); i++) {
				sw->cases[i].body = makeOwnedBranch(sw->cases[i].body);
			}
			return branch;
		}
		if (isManaged(branch->type) && !isOwnedExpr(branch) && branch->kind != NodeKind::NullLiteral) {
			return makeRetain(branch);
		}
		return branch;
	}

	bool stmtAlwaysTerminates(wx::Ref<Node> const& stmt) const {
		if (stmt == nullptr) return false;
		return stmt->kind == NodeKind::Return || stmt->kind == NodeKind::Break || stmt->kind == NodeKind::Continue;
	}

	void processStmtList(wx::List<wx::Ref<Node>>& stmts, bool emitEndRelease, Range scopeRange) {
		wx::List<wx::Ref<Node>> out;
		bool terminated = false;

		for (int i = 0; i < stmts.count(); i++) {
			wx::Ref<Node> s = stmts[i];
			if (s == nullptr) continue;

			wx::List<RcVar> tempVars;

			switch (s->kind) {
				case NodeKind::Import:
				case NodeKind::FuncDecl:
				case NodeKind::ClassDecl:
				case NodeKind::StructDecl:
				case NodeKind::UnionDecl:
				case NodeKind::EnumDecl:
				case NodeKind::TypeAliasDecl:
				case NodeKind::ForeignDecl: {
					processTopDecl(s);
					out.append(s);
					break;
				}
				case NodeKind::Block: {
					out.append(processBlock(s, false, false));
					break;
				}
				case NodeKind::Decl: {
					auto* dl = static_cast<Decl*>(s.ptr());
					if (dl->value != nullptr) {
						if (isManaged(dl->type)) {
							dl->value = makeOwnedValue(dl->value, out, tempVars);
						} else {
							dl->value = hoistOwnedSubexpr(dl->value, out, tempVars);
						}
					}
					out.append(s);
					popTempVars(tempVars, out, s->range);
					if (isManaged(dl->type) && !scopeStack.isEmpty()) {
						scopeStack.getLast().vars.append(RcVar{dl->symbol, dl->type});
					}
					break;
				}
				case NodeKind::Assign: {
					auto* as = static_cast<Assign*>(s.ptr());
					as->target = hoistChildren(as->target, out, tempVars);
					bool targetIsProp = isPropertyMemberAccess(as->target);
					bool targetIsSubscript = (as->target != nullptr && as->target->kind == NodeKind::Subscript);
					if (targetIsSubscript) {
						if (isManaged(as->target->type)) {
							as->value = makeOwnedValue(as->value, out, tempVars);
						} else {
							as->value = hoistOwnedSubexpr(as->value, out, tempVars);
						}
						out.append(s);
						popTempVars(tempVars, out, s->range);
					} else if (!targetIsProp && isManaged(as->target->type)) {
						if (as->value != nullptr && as->value->kind == NodeKind::NullLiteral) {
							out.append(makeRelease(cloneLValue(as->target)));
							out.append(s);
							popTempVars(tempVars, out, s->range);
						} else {
							wx::Ref<Node> ownedVal = makeOwnedValue(as->value, out, tempVars);
							wx::String tmpValName = nextTempName();
							wx::Ref<Decl> tmpValDecl = new Decl(s->range, tmpValName, new TypeLiteral(s->range, as->target->type), ownedVal);
							tmpValDecl->type = as->target->type;
							out.append(tmpValDecl);
							out.append(makeRelease(cloneLValue(as->target)));
							wx::Ref<ID> tmpValId = new ID(s->range, tmpValName);
							tmpValId->type = as->target->type;
							as->value = tmpValId;
							out.append(s);
							popTempVars(tempVars, out, s->range);
						}
					} else {
						as->value = hoistOwnedSubexpr(as->value, out, tempVars);
						out.append(s);
						popTempVars(tempVars, out, s->range);
					}
					break;
				}
				case NodeKind::Return: {
					auto* ret = static_cast<Return*>(s.ptr());
					bool needExitReleases = hasAnyActiveVarsInFunc();
					if (ret->value != nullptr) {
						if (isManaged(ret->value->type)) {
							ret->value = makeOwnedValue(ret->value, out, tempVars);
						} else {
							ret->value = hoistOwnedSubexpr(ret->value, out, tempVars);
						}
						bool trivialLit = (ret->value->kind == NodeKind::NullLiteral ||
							ret->value->kind == NodeKind::BoolLiteral ||
							ret->value->kind == NodeKind::ByteLiteral ||
							ret->value->kind == NodeKind::IntLiteral ||
							ret->value->kind == NodeKind::FloatLiteral);
						if ((needExitReleases || !tempVars.isEmpty()) && !trivialLit) {
							wx::Ref<Type> rt = ret->value->type ? ret->value->type : ctx.typeUnknown;
							wx::String retName = nextTempName();
							wx::Ref<Decl> retDecl = new Decl(s->range, retName, new TypeLiteral(s->range, rt), ret->value);
							retDecl->type = rt;
							out.append(retDecl);
							// Release tempVars & active locals (tempVars are already on top of scopeStack!)
							emitFuncExitReleases(out, s->range);
							if (!scopeStack.isEmpty()) {
								RcScope& sc = scopeStack.getLast();
								for (int t = 0; t < tempVars.count(); t++) {
									if (!sc.vars.isEmpty()) sc.vars.removeLast();
								}
							}
							wx::Ref<ID> retId = new ID(s->range, retName);
							retId->type = rt;
							ret->value = retId;
							out.append(s);
							terminated = true;
							break;
						}
					}
					emitFuncExitReleases(out, s->range);
					if (!scopeStack.isEmpty()) {
						RcScope& sc = scopeStack.getLast();
						for (int t = 0; t < tempVars.count(); t++) {
							if (!sc.vars.isEmpty()) sc.vars.removeLast();
						}
					}
					out.append(s);
					terminated = true;
					break;
				}
				case NodeKind::Break: {
					auto* brk = static_cast<Break*>(s.ptr());
					int depth = 1;
					if (brk->depth != nullptr && brk->depth->kind == NodeKind::IntLiteral) {
						depth = (int)static_cast<IntLiteral*>(brk->depth.ptr())->value;
					}
					emitLoopExitReleases(depth, out, s->range);
					out.append(s);
					terminated = true;
					break;
				}
				case NodeKind::Continue: {
					auto* cont = static_cast<Continue*>(s.ptr());
					int depth = 1;
					if (cont->depth != nullptr && cont->depth->kind == NodeKind::IntLiteral) {
						depth = (int)static_cast<IntLiteral*>(cont->depth.ptr())->value;
					}
					emitLoopExitReleases(depth, out, s->range);
					out.append(s);
					terminated = true;
					break;
				}
				case NodeKind::If: {
					auto* ifn = static_cast<If*>(s.ptr());
					ifn->condition = hoistOwnedSubexpr(ifn->condition, out, tempVars);
					ifn->thenBranch = processBranchStmt(ifn->thenBranch);
					if (ifn->elseBranch != nullptr) {
						ifn->elseBranch = processBranchStmt(ifn->elseBranch);
					}
					out.append(s);
					popTempVars(tempVars, out, s->range);
					break;
				}
				case NodeKind::Switch: {
					auto* sw = static_cast<Switch*>(s.ptr());
					sw->target = hoistOwnedSubexpr(sw->target, out, tempVars);
					for (int c = 0; c < sw->cases.count(); c++) {
						for (int p = 0; p < sw->cases[c].patterns.count(); p++) {
							sw->cases[c].patterns[p] = hoistOwnedSubexpr(sw->cases[c].patterns[p], out, tempVars);
						}
						sw->cases[c].body = processBranchStmt(sw->cases[c].body);
					}
					out.append(s);
					popTempVars(tempVars, out, s->range);
					break;
				}
				case NodeKind::While: {
					auto* wh = static_cast<While*>(s.ptr());
					// Hoist condition temps if any? Note: while condition runs each iteration,
					// so CGen evaluates condition; still process body with loop scope!
					wh->body = processBlock(wh->body, true, false);
					out.append(s);
					break;
				}
				case NodeKind::For: {
					auto* fr = static_cast<For*>(s.ptr());
					wx::Ref<Type> elemType;
					if (fr->iterable != nullptr && ctx.isArrayType(fr->iterable->type, &elemType)) {
						// Keep array iterable alive (+1 owned temp) for the duration of the loop
						wx::Ref<Node> ownedIter = makeOwnedValue(fr->iterable, out, tempVars);
						wx::String arrTmpName = nextTempName();
						wx::Ref<Decl> arrTmpDecl = new Decl(fr->iterable->range, arrTmpName, new TypeLiteral(fr->iterable->range, fr->iterable->type), ownedIter);
						arrTmpDecl->type = fr->iterable->type;
						out.append(arrTmpDecl);
						tempVars.append(RcVar{arrTmpName, fr->iterable->type});
						if (!scopeStack.isEmpty()) {
							scopeStack.getLast().vars.append(RcVar{arrTmpName, fr->iterable->type});
						}
						wx::Ref<ID> arrTmpId = new ID(fr->iterable->range, arrTmpName);
						arrTmpId->type = fr->iterable->type;
						fr->iterable = arrTmpId;
					} else {
						fr->iterable = hoistOwnedSubexpr(fr->iterable, out, tempVars);
					}
					wx::List<RcVar> loopVars;
					if (elemType != nullptr && isManaged(elemType)) {
						loopVars.append(RcVar{fr->varName, elemType});
					}
					fr->body = processBlock(fr->body, true, false, loopVars);
					out.append(s);
					popTempVars(tempVars, out, s->range);
					break;
				}
				default: {
					// Expression statement
					if (isManaged(s->type) && isOwnedExpr(s)) {
						wx::Ref<Node> inner = hoistChildren(s, out, tempVars);
						wx::String tmpName = nextTempName();
						wx::Ref<Decl> tmpDecl = new Decl(s->range, tmpName, new TypeLiteral(s->range, inner->type), inner);
						tmpDecl->type = inner->type;
						out.append(tmpDecl);
						wx::Ref<ID> tmpId = new ID(s->range, tmpName);
						tmpId->type = inner->type;
						out.append(makeRelease(tmpId));
						popTempVars(tempVars, out, s->range);
					} else {
						s = hoistChildren(s, out, tempVars);
						out.append(s);
						popTempVars(tempVars, out, s->range);
					}
					break;
				}
			}

			if (terminated) {
				// Copy any remaining unreachable statements if any (no extra release needed)
				for (int j = i + 1; j < stmts.count(); j++) {
					out.append(stmts[j]);
				}
				break;
			}
		}

		if (emitEndRelease && !terminated && !scopeStack.isEmpty()) {
			emitScopeReleases(scopeStack.count() - 1, out, scopeRange);
		}
		stmts = out;
	}

	wx::Ref<Node> processBranchStmt(wx::Ref<Node> const& branch) {
		if (branch == nullptr) return nullptr;
		if (branch->kind == NodeKind::Block) {
			return processBlock(branch, false, false);
		}
		wx::List<wx::Ref<Node>> single;
		single.append(branch);
		scopeStack.append(RcScope{false, false, {}});
		processStmtList(single, true, branch->range);
		scopeStack.removeLast();
		if (single.count() == 1) return single[0];
		return new Block(branch->range, single);
	}

	wx::Ref<Node> processBlock(wx::Ref<Node> const& blockNode, bool isLoop, bool isFuncBoundary, wx::List<RcVar> const& initialVars = {}) {
		if (blockNode == nullptr) return nullptr;
		if (blockNode->kind != NodeKind::Block) {
			return processBranchStmt(blockNode);
		}
		auto* blk = static_cast<Block*>(blockNode.ptr());
		scopeStack.append(RcScope{isLoop, isFuncBoundary, initialVars});
		processStmtList(blk->body, true, blk->range);
		scopeStack.removeLast();
		return blockNode;
	}

	wx::List<RcVar> collectManagedParams(wx::List<FuncParam> const& params) {
		wx::List<RcVar> vars;
		for (int i = 0; i < params.count(); i++) {
			wx::Ref<Type> pt = params[i].typeLiteral ? params[i].typeLiteral->type : nullptr;
			if (isManaged(pt)) {
				vars.append(RcVar{params[i].name, pt});
			}
		}
		return vars;
	}

	void processTypeMembers(
		Range ownerRange,
		wx::List<wx::Ref<Node>>& members,
		wx::Ref<Type> const& ownerType
	) {
		wx::List<Decl*> refFields;
		DestroyDecl* destroyDecl = nullptr;
		for (int i = 0; i < members.count(); i++) {
			wx::Ref<Node> m = members[i];
			if (m == nullptr) continue;
			if (m->kind == NodeKind::Decl) {
				auto* fd = static_cast<Decl*>(m.ptr());
				if (fd->value != nullptr && isManaged(fd->type) && !isOwnedExpr(fd->value) && fd->value->kind != NodeKind::NullLiteral) {
					fd->value = makeRetain(fd->value);
				}
				if (isManaged(fd->type)) {
					refFields.append(fd);
				}
			} else if (m->kind == NodeKind::DestroyDecl) {
				destroyDecl = static_cast<DestroyDecl*>(m.ptr());
				processTopDecl(m);
			} else {
				processTopDecl(m);
			}
		}
		if (!refFields.isEmpty()) {
			if (destroyDecl == nullptr) {
				wx::Ref<DestroyDecl> dd = new DestroyDecl(ownerRange, new Block(ownerRange, {}));
				members.append(dd);
				destroyDecl = dd.ptr();
			}
			if (destroyDecl->body == nullptr || destroyDecl->body->kind != NodeKind::Block) {
				wx::List<wx::Ref<Node>> bodyList;
				if (destroyDecl->body != nullptr) bodyList.append(destroyDecl->body);
				destroyDecl->body = new Block(ownerRange, bodyList);
			}
			auto* dblk = static_cast<Block*>(destroyDecl->body.ptr());
			for (int i = refFields.count() - 1; i >= 0; i--) {
				Decl* fd = refFields[i];
				wx::Ref<ID> selfId = new ID(fd->range, "self");
				selfId->type = ownerType;
				wx::Ref<MemberAccess> ma = new MemberAccess(fd->range, selfId, fd->symbol);
				ma->type = fd->type;
				dblk->body.append(makeRelease(ma));
			}
		}
	}

	void processTopDecl(wx::Ref<Node> const& node) {
		if (node == nullptr) return;
		switch (node->kind) {
			case NodeKind::FuncDecl: {
				auto* fn = static_cast<FuncDecl*>(node.ptr());
				if (!fn->typeParams.isEmpty()) return;
				if (fn->body != nullptr) {
					fn->body = processBlock(fn->body, false, true, collectManagedParams(fn->params));
				}
				break;
			}
			case NodeKind::CreateDecl: {
				auto* cr = static_cast<CreateDecl*>(node.ptr());
				if (cr->body != nullptr) {
					cr->body = processBlock(cr->body, false, true, collectManagedParams(cr->params));
				}
				break;
			}
			case NodeKind::DestroyDecl: {
				auto* ds = static_cast<DestroyDecl*>(node.ptr());
				if (ds->body != nullptr) {
					ds->body = processBlock(ds->body, false, true);
				}
				break;
			}
			case NodeKind::PropertyDecl: {
				auto* prop = static_cast<PropertyDecl*>(node.ptr());
				if (prop->hasGetter && prop->getterBody != nullptr) {
					prop->getterBody = processBlock(prop->getterBody, false, true);
				}
				if (prop->hasSetter && prop->setterBody != nullptr) {
					wx::List<RcVar> setterVars;
					wx::Ref<Type> pt = prop->type ? prop->type : (prop->typeLiteral ? prop->typeLiteral->type : nullptr);
					if (isManaged(pt)) {
						setterVars.append(RcVar{"value", pt});
					}
					prop->setterBody = processBlock(prop->setterBody, false, true, setterVars);
				}
				break;
			}
			case NodeKind::ClassDecl: {
				auto* cl = static_cast<ClassDecl*>(node.ptr());
				if (!cl->typeParams.isEmpty()) return;
				wx::Ref<Type> ownerType = cl->type ? cl->type : wx::Ref<Type>(new UnitType(cl->name));
				processTypeMembers(cl->range, cl->members, ownerType);
				break;
			}
			case NodeKind::StructDecl: {
				auto* st = static_cast<StructDecl*>(node.ptr());
				if (!st->typeParams.isEmpty()) return;
				if (st->name == "Array" || st->name == "HashTable" || st->name == "WeakRef") return;
				wx::Ref<Type> ownerType = st->type ? st->type : wx::Ref<Type>(new UnitType(st->name));
				processTypeMembers(st->range, st->members, ownerType);
				break;
			}
			case NodeKind::UnionDecl: {
				auto* un = static_cast<UnionDecl*>(node.ptr());
				for (int i = 0; i < un->members.count(); i++) {
					processTopDecl(un->members[i]);
				}
				break;
			}
			default:
				break;
		}
	}

	void runOnSource(wx::Ref<Node> const& root) {
		if (root == nullptr || root->kind != NodeKind::Source) return;
		auto* src = static_cast<Source*>(root.ptr());
		scopeStack.append(RcScope{false, true, {}});
		processStmtList(src->body, true, src->range);
		scopeStack.removeLast();
	}
};

} // namespace

void PassRefCount::runFiles(wx::List<wx::Ref<Node>> const& roots) {
	RefCountImpl impl(ctx);
	for (int i = 0; i < roots.count(); i++) {
		impl.runOnSource(roots[i]);
	}
}

wx::Ref<Node> PassRefCount::run(wx::Ref<Node> const& root) {
	RefCountImpl impl(ctx);
	impl.runOnSource(root);
	return root;
}
