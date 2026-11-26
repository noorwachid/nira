#include "parser/Parser.hpp"
#include "parser/Lexer.hpp"
#include "parser/Node.hpp"
#include "parser/Type.hpp"
#include "wx/core/Conv.hpp"
#include "wx/core/String.hpp"
#include <cstdio>

#define tryDecl(id_, value_) wx::Ref<Node> id_ = (value_); if (id_ == nullptr) return nullptr;

#define tryDeclAs(type_, id_, value_) wx::Ref<type_> id_ = (value_); if (id_ == nullptr) return nullptr;

#define tryAssign(id_, value_) id_ = (value_); if (id_ == nullptr) return nullptr;

#define tryAdvance() {                                    \
		Range tail = get().range;                         \
		advance();                                        \
		if (!bound()) {                                   \
			return error(tail, "unexpected end of line"); \
		}                                                 \
	}

#define tryAdvanceSkipNL() {                              \
		Range tail = get().range;                         \
		advance();                                        \
		skipNL();                                         \
		if (!bound()) {                                   \
			return error(tail, "unexpected end of line"); \
		}                                                 \
	}

#define expect(kind_, message_) {                            \
		if (!bound()) return error(tokens.isEmpty() ? Range{{0, 0}, {0, 0}} : tokens.getLast().range, message_); \
		if (!is(kind_)) return error(get().range, message_); \
	}

struct SyntaxError {
	Range range;
	wx::String message;
};

struct StringSegment {
	bool isText;
	wx::String text;
	wx::Ref<Node> expr;
	Range range;
};

struct Parser {
	wx::Ref<Node> root;
	wx::List<Token> tokens;
	wx::List<SyntaxError> errors;
	int index;

	void parse(wx::Span<wx::Byte> content, bool debugTokens = true) {
		tokens = lex(content);
		index = 0;

		if (debugTokens) {
			for (int i = 0; i < tokens.count(); i++) {
				Token const& token = tokens[i];
				printf("- %s: '%.*s'\n", enumCptr(token.kind), token.content.count(), token.content.ptr());
			}
		}

		if (!bound()) return;

		skipNL();

		wx::List<wx::Ref<Node>> body;

		while (bound()) {
			wx::Ref<Node> stmt = parseStmt();
			if (stmt == nullptr) return;
			body.append(stmt);
		}

		root = new Source(merge(tokens.getFirst().range, tokens.getLast().range), body);
	}

public: // STATEMENTS

	wx::Ref<Node> parseStmt() {
		wx::Ref<Node> node = parseStmtOnly();
		if (node == nullptr) return nullptr;
		while (bound() && (is(TokenKind::Newline) || is(TokenKind::Semicolon))) {
			advance();
		}
		return node;
	}

	wx::Ref<Node> parseStmtOnly() {
		if (is(TokenKind::Symbol)) {
			if (is("import")) {
				return parseImport();
			}
			if (is("var")) {
				return parseDeclOrProperty(false);
			}
			if (is("func")) {
				return parseFuncDecl(false, false, false);
			}
			if (is("open")) {
				if (peekIsSymbol(1, "class")) {
					Range openR = get().range;
					tryAdvanceSkipNL();
					return parseClassDecl(true, openR);
				}
				if (peekIsSymbol(1, "func")) {
					Range openR = get().range;
					tryAdvanceSkipNL();
					return parseFuncDecl(true, false, false, &openR);
				}
			}
			if (is("override")) {
				if (peekIsSymbol(1, "open") && peekIsSymbol(2, "func")) {
					Range ovR = get().range;
					tryAdvanceSkipNL();
					tryAdvanceSkipNL();
					return parseFuncDecl(true, true, false, &ovR);
				}
				if (peekIsSymbol(1, "func")) {
					Range ovR = get().range;
					tryAdvanceSkipNL();
					return parseFuncDecl(false, true, false, &ovR);
				}
			}
			if (is("class")) {
				return parseClassDecl(false, get().range);
			}
			if (is("struct")) {
				return parseStructDecl();
			}
			if (is("union")) {
				return parseUnionDecl();
			}
			if (is("enum")) {
				return parseEnumDecl();
			}
			if (is("typealias")) {
				return parseTypeAliasDecl();
			}
			if (is("foreign")) {
				return parseForeignDecl();
			}
			if (is("while")) {
				return parseWhile();
			}
			if (is("for")) {
				return parseFor();
			}
			if (is("return")) {
				return parseReturn();
			}
			if (is("break")) {
				return parseBreak();
			}
			if (is("continue")) {
				return parseContinue();
			}
		}

		tryDecl(expr, parseExpr());

		if (bound()) {
			if (is(TokenKind::Assign)) {
				tryAdvanceSkipNL();
				tryDecl(value, parseExpr());
				return new Assign(merge(expr->range, value->range), expr, value);
			}
			if (is(TokenKind::AddSelf)) {
				return parseAssignSelf(expr, Op::Add);
			}
			if (is(TokenKind::SubstractSelf)) {
				return parseAssignSelf(expr, Op::Substract);
			}
			if (is(TokenKind::MultiplySelf)) {
				return parseAssignSelf(expr, Op::Multiply);
			}
			if (is(TokenKind::DivideSelf)) {
				return parseAssignSelf(expr, Op::Divide);
			}
			if (is(TokenKind::ModuloSelf)) {
				return parseAssignSelf(expr, Op::Modulo);
			}
			if (is(TokenKind::PlusPlus)) {
				return parseAssignSelfOne(expr, Op::Add);
			}
			if (is(TokenKind::MinusMinus)) {
				return parseAssignSelfOne(expr, Op::Substract);
			}
		}

		return expr;
	}

	wx::Ref<Node> parseAssignSelf(wx::Ref<Node> const& expr, Op op) {
		tryAdvanceSkipNL();
		tryDecl(value, parseExpr());
		return new AssignSelf(merge(expr->range, value->range), op, expr, value);
	}

	wx::Ref<Node> parseAssignSelfOne(wx::Ref<Node> const& expr, Op op) {
		Range range = get().range;
		advance();
		wx::Ref<IntLiteral> literal = new IntLiteral(range, 1);
		return new AssignSelf(merge(expr->range, range), op, expr, literal);
	}

	wx::Ref<Node> parseImport() {
		Range startR = get().range;
		tryAdvance();
		expect(TokenKind::Symbol, "expect module name");
		wx::List<wx::String> path;
		Range endR = get().range;
		path.append(getContent());
		advance();

		while (bound() && is(TokenKind::Dot)) {
			tryAdvance();
			expect(TokenKind::Symbol, "expect module segment");
			endR = get().range;
			path.append(getContent());
			advance();
		}
		return new Import(merge(startR, endR), path);
	}

	wx::Ref<Node> parseDeclOrProperty(bool allowProperty) {
		Range range = get().range;
		tryAdvance();

		expect(TokenKind::Symbol, "expect symbol");
		wx::String symbol = getContent();
		Range endR = get().range;
		advance();

		wx::Ref<TypeLiteral> typeLiteral;
		wx::Ref<Node> value;

		if (bound() && isTypeLiteral()) {
			tryAssign(typeLiteral, parseTypeLiteral());
			endR = typeLiteral->range;

			if (allowProperty && bound() && is(TokenKind::CurlyOpen)) {
				return parsePropertyBody(range, symbol, typeLiteral);
			}

			if (bound() && is(TokenKind::Assign)) {
				tryAdvanceSkipNL();
				tryAssign(value, parseExpr());
				endR = value->range;
			}
		} else if (bound() && is(TokenKind::Assign)) {
			tryAdvanceSkipNL();
			tryAssign(value, parseExpr());
			endR = value->range;
		} else {
			return error(bound() ? get().range : endR, "expect type or '=' in var declaration");
		}

		return new Decl(merge(range, endR), symbol, typeLiteral, value);
	}

	wx::Ref<Node> parsePropertyBody(Range startR, wx::String const& symbol, wx::Ref<TypeLiteral> const& typeLiteral) {
		expect(TokenKind::CurlyOpen, "expect '{'");
		advanceSkipNL();

		bool hasGetter = false;
		bool getterCanThrow = false;
		wx::Ref<Node> getterBody;
		bool hasSetter = false;
		bool setterCanThrow = false;
		wx::Ref<Node> setterBody;

		while (bound() && !is(TokenKind::CurlyClose)) {
			if (is(TokenKind::Symbol) && is("get")) {
				advance();
				hasGetter = true;
				if (bound() && is(TokenKind::ExclMark)) {
					getterCanThrow = true;
					advance();
				}
				skipNL();
				tryAssign(getterBody, parseBlock());
				skipNL();
			} else if (is(TokenKind::Symbol) && is("set")) {
				advance();
				hasSetter = true;
				if (bound() && is(TokenKind::ExclMark)) {
					setterCanThrow = true;
					advance();
				}
				skipNL();
				tryAssign(setterBody, parseBlock());
				skipNL();
			} else {
				return error(get().range, "expect 'get' or 'set' in property");
			}
		}

		expect(TokenKind::CurlyClose, "expect '}'");
		Range endR = get().range;
		advance();

		return new PropertyDecl(
			merge(startR, endR),
			symbol,
			typeLiteral,
			hasGetter,
			getterCanThrow,
			getterBody,
			hasSetter,
			setterCanThrow,
			setterBody
		);
	}

	wx::Ref<Node> parseReturn() {
		Range startR = get().range;
		advance();
		if (!bound() || is(TokenKind::Newline) || is(TokenKind::CurlyClose) || is(TokenKind::Semicolon)) {
			return new Return(startR, nullptr);
		}
		tryDecl(val, parseExpr());
		return new Return(merge(startR, val->range), val);
	}

	wx::Ref<Node> parseBreak() {
		Range startR = get().range;
		advance();
		wx::Ref<Node> depth;
		if (bound() && is(TokenKind::Plus)) {
			tryAdvance();
			expect(TokenKind::Int, "expect integer depth after 'break +'");
			wx::Int64 val = parseIntValue(get().content);
			depth = new IntLiteral(get().range, val);
			Range endR = get().range;
			advance();
			return new Break(merge(startR, endR), depth);
		}
		return new Break(startR, depth);
	}

	wx::Ref<Node> parseContinue() {
		Range startR = get().range;
		advance();
		wx::Ref<Node> depth;
		if (bound() && is(TokenKind::Plus)) {
			tryAdvance();
			expect(TokenKind::Int, "expect integer depth after 'continue +'");
			wx::Int64 val = parseIntValue(get().content);
			depth = new IntLiteral(get().range, val);
			Range endR = get().range;
			advance();
			return new Continue(merge(startR, endR), depth);
		}
		return new Continue(startR, depth);
	}

	wx::Ref<Node> parseWhile() {
		Range startR = get().range;
		tryAdvanceSkipNL();
		tryDecl(cond, parseExpr());
		skipNL();
		tryDecl(body, parseBlock());
		return new While(merge(startR, body->range), cond, body);
	}

	wx::Ref<Node> parseFor() {
		Range startR = get().range;
		tryAdvanceSkipNL();
		expect(TokenKind::Symbol, "expect loop variable name");
		wx::String varName = getContent();
		tryAdvanceSkipNL();
		if (!(is(TokenKind::Symbol) && is("in"))) {
			return error(get().range, "expect 'in' in for loop");
		}
		tryAdvanceSkipNL();
		tryDecl(iterable, parseExpr());
		skipNL();
		tryDecl(body, parseBlock());
		return new For(merge(startR, body->range), varName, iterable, body);
	}

	wx::Ref<Node> parseIf() {
		Range startR = get().range;
		tryAdvanceSkipNL();
		tryDecl(cond, parseExpr());
		skipNL();

		wx::Ref<Node> thenBranch;
		if (bound() && is(TokenKind::Colon)) {
			tryAdvanceSkipNL();
			tryAssign(thenBranch, parseExpr());
		} else {
			tryAssign(thenBranch, parseBlock());
		}

		Range endR = thenBranch->range;
		wx::Ref<Node> elseBranch;

		if (peekSkipNLIsSymbol("else")) {
			skipNL();
			tryAdvanceSkipNL(); // consume 'else'
			if (is(TokenKind::Symbol) && is("if")) {
				tryAssign(elseBranch, parseIf());
			} else if (is(TokenKind::Colon)) {
				tryAdvanceSkipNL();
				tryAssign(elseBranch, parseExpr());
			} else {
				tryAssign(elseBranch, parseBlock());
			}
			endR = elseBranch->range;
		}

		return new If(merge(startR, endR), cond, thenBranch, elseBranch);
	}

	wx::Ref<Node> parseSwitch() {
		Range startR = get().range;
		tryAdvanceSkipNL();
		tryDecl(target, parseExpr());
		skipNL();
		expect(TokenKind::CurlyOpen, "expect '{'");
		advanceSkipNL();

		wx::List<SwitchCase> cases;
		while (bound() && !is(TokenKind::CurlyClose)) {
			if (!(is(TokenKind::Symbol) && is("case"))) {
				return error(get().range, "expect 'case' in switch");
			}
			Range caseStart = get().range;
			tryAdvanceSkipNL();

			wx::List<wx::Ref<Node>> patterns;
			if (!is(TokenKind::Colon) && !is(TokenKind::CurlyOpen)) {
				while (bound()) {
					tryDecl(pat, parseExpr());
					patterns.append(pat);
					skipNL();
					if (bound() && is(TokenKind::Comma)) {
						tryAdvanceSkipNL();
						continue;
					}
					break;
				}
			}

			wx::Ref<Node> body;
			if (bound() && is(TokenKind::Colon)) {
				tryAdvanceSkipNL();
				tryAssign(body, parseExpr());
			} else {
				tryAssign(body, parseBlock());
			}

			cases.append(SwitchCase{merge(caseStart, body->range), patterns, body});
			skipNL();
		}

		expect(TokenKind::CurlyClose, "expect '}'");
		Range endR = get().range;
		advance();
		return new Switch(merge(startR, endR), target, cases);
	}

	wx::Ref<Node> parseBlock() {
		expect(TokenKind::CurlyOpen, "expect '{'");
		Range startR = get().range;
		advanceSkipNL();

		wx::List<wx::Ref<Node>> body;
		while (bound() && !is(TokenKind::CurlyClose)) {
			tryDecl(stmt, parseStmt());
			body.append(stmt);
		}

		expect(TokenKind::CurlyClose, "expect '}'");
		Range endR = get().range;
		advance();
		return new Block(merge(startR, endR), body);
	}

public: // DECLARATIONS

	bool parseTypeParams(wx::List<wx::String>& typeParams) {
		if (!bound() || !is(TokenKind::AngleOpen)) return true;
		advanceSkipNL();
		while (bound() && !is(TokenKind::AngleClose)) {
			if (!is(TokenKind::Symbol)) {
				error(get().range, "expect type parameter name");
				return false;
			}
			typeParams.append(getContent());
			advanceSkipNL();
			if (bound() && is(TokenKind::Comma)) {
				advanceSkipNL();
			} else {
				break;
			}
		}
		if (!bound() || !is(TokenKind::AngleClose)) {
			error(bound() ? get().range : tokens.getLast().range, "expect '>'");
			return false;
		}
		advance();
		return true;
	}

	bool parseFuncParams(wx::List<FuncParam>& params, Range& endR) {
		if (!bound() || !is(TokenKind::ParenOpen)) {
			error(bound() ? get().range : tokens.getLast().range, "expect '('");
			return false;
		}
		advanceSkipNL();
		while (bound() && !is(TokenKind::ParenClose)) {
			if (!is(TokenKind::Symbol)) {
				error(get().range, "expect parameter name");
				return false;
			}
			Range pStart = get().range;
			wx::String pName = getContent();
			advanceSkipNL();
			wx::Ref<TypeLiteral> pType = parseTypeLiteral();
			if (pType == nullptr) return false;
			Range pEnd = pType->range;

			wx::Ref<Node> defVal;
			skipNL();
			if (bound() && is(TokenKind::Assign)) {
				advanceSkipNL();
				defVal = parseExpr();
				if (defVal == nullptr) return false;
				pEnd = defVal->range;
				skipNL();
			}

			params.append(FuncParam{merge(pStart, pEnd), pName, pType, defVal});
			if (bound() && is(TokenKind::Comma)) {
				advanceSkipNL();
			} else {
				break;
			}
		}
		if (!bound() || !is(TokenKind::ParenClose)) {
			error(bound() ? get().range : tokens.getLast().range, "expect ')'");
			return false;
		}
		endR = get().range;
		advance();
		return true;
	}

	wx::Ref<Node> parseFuncDecl(bool isOpen, bool isOverride, bool allowBodyless, Range const* modRange = nullptr) {
		Range startR = modRange ? *modRange : get().range;
		tryAdvanceSkipNL();

		expect(TokenKind::Symbol, "expect function name");
		wx::String name = getContent();
		advance();

		wx::List<wx::String> typeParams;
		if (!parseTypeParams(typeParams)) return nullptr;
		skipNL();

		wx::List<FuncParam> params;
		Range endR = startR;
		if (!parseFuncParams(params, endR)) return nullptr;

		wx::Ref<TypeLiteral> returnType;
		bool canThrow = false;

		if (bound() && isTypeLiteral()) {
			tryAssign(returnType, parseTypeLiteral());
			endR = returnType->range;
			if (returnType->type != nullptr && returnType->type->kind == TypeKind::Error) {
				canThrow = true;
			}
		} else if (bound() && is(TokenKind::ExclMark)) {
			canThrow = true;
			endR = get().range;
			advance();
		}

		wx::Ref<Node> body;
		if (bound() && is(TokenKind::CurlyOpen)) {
			tryAssign(body, parseBlock());
			endR = body->range;
		} else if (!allowBodyless) {
			// Check across newline only if '{' starts on next line? In Nira '{' is on same line,
			// but if bodyless is disallowed, report missing '{'.
			return error(bound() ? get().range : endR, "expect function body '{'");
		}

		return new FuncDecl(merge(startR, endR), name, typeParams, params, returnType, canThrow, isOpen, isOverride, body);
	}

	wx::Ref<Node> parseCreateDecl() {
		Range startR = get().range;
		advanceSkipNL();

		wx::List<FuncParam> params;
		Range endR = startR;
		if (!parseFuncParams(params, endR)) return nullptr;

		bool canThrow = false;
		if (bound() && is(TokenKind::ExclMark)) {
			canThrow = true;
			endR = get().range;
			advance();
		}

		skipNL();
		tryDecl(body, parseBlock());
		return new CreateDecl(merge(startR, body->range), params, canThrow, body);
	}

	wx::Ref<Node> parseDestroyDecl() {
		Range startR = get().range;
		advanceSkipNL();
		tryDecl(body, parseBlock());
		return new DestroyDecl(merge(startR, body->range), body);
	}

	bool parseTypeMembers(wx::List<wx::Ref<Node>>& members, Range& endR) {
		if (!bound() || !is(TokenKind::CurlyOpen)) {
			error(bound() ? get().range : tokens.getLast().range, "expect '{'");
			return false;
		}
		advanceSkipNL();

		while (bound() && !is(TokenKind::CurlyClose)) {
			wx::Ref<Node> member;
			if (is(TokenKind::Symbol)) {
				if (is("var")) {
					member = parseDeclOrProperty(true);
				} else if (is("create")) {
					member = parseCreateDecl();
				} else if (is("destroy")) {
					member = parseDestroyDecl();
				} else if (is("func")) {
					member = parseFuncDecl(false, false, false);
				} else if (is("open") && peekIsSymbol(1, "func")) {
					Range openR = get().range;
					advanceSkipNL();
					member = parseFuncDecl(true, false, false, &openR);
				} else if (is("override")) {
					Range ovR = get().range;
					if (peekIsSymbol(1, "open") && peekIsSymbol(2, "func")) {
						advanceSkipNL();
						advanceSkipNL();
						member = parseFuncDecl(true, true, false, &ovR);
					} else if (peekIsSymbol(1, "func")) {
						advanceSkipNL();
						member = parseFuncDecl(false, true, false, &ovR);
					} else {
						error(get().range, "expect 'func' after 'override'");
						return false;
					}
				} else {
					error(get().range, "unexpected member declaration");
					return false;
				}
			} else {
				error(get().range, "unexpected token in type body");
				return false;
			}
			if (member == nullptr) return false;
			members.append(member);
			while (bound() && (is(TokenKind::Newline) || is(TokenKind::Semicolon))) {
				advance();
			}
		}

		if (!bound() || !is(TokenKind::CurlyClose)) {
			error(bound() ? get().range : tokens.getLast().range, "expect '}'");
			return false;
		}
		endR = get().range;
		advance();
		return true;
	}

	wx::Ref<Node> parseStructDecl() {
		Range startR = get().range;
		tryAdvanceSkipNL();
		expect(TokenKind::Symbol, "expect struct name");
		wx::String name = getContent();
		advance();

		wx::List<wx::String> typeParams;
		if (!parseTypeParams(typeParams)) return nullptr;
		skipNL();

		wx::List<wx::Ref<Node>> members;
		Range endR = startR;
		if (!parseTypeMembers(members, endR)) return nullptr;

		return new StructDecl(merge(startR, endR), name, typeParams, members);
	}

	wx::Ref<Node> parseUnionDecl() {
		Range startR = get().range;
		tryAdvanceSkipNL();
		expect(TokenKind::Symbol, "expect union name");
		wx::String name = getContent();
		advanceSkipNL();

		wx::List<wx::Ref<Node>> members;
		Range endR = startR;
		if (!parseTypeMembers(members, endR)) return nullptr;

		return new UnionDecl(merge(startR, endR), name, members);
	}

	wx::Ref<Node> parseClassDecl(bool isOpen, Range startR) {
		tryAdvanceSkipNL();
		expect(TokenKind::Symbol, "expect class name");
		wx::String name = getContent();
		advance();

		wx::List<wx::String> typeParams;
		if (!parseTypeParams(typeParams)) return nullptr;

		wx::Ref<TypeLiteral> baseType;
		if (bound() && is(TokenKind::Colon)) {
			tryAdvanceSkipNL();
			tryAssign(baseType, parseTypeLiteral());
		}

		skipNL();
		wx::List<wx::Ref<Node>> members;
		Range endR = startR;
		if (!parseTypeMembers(members, endR)) return nullptr;

		return new ClassDecl(merge(startR, endR), name, typeParams, isOpen, baseType, members);
	}

	wx::Ref<Node> parseEnumDecl() {
		Range startR = get().range;
		tryAdvanceSkipNL();
		expect(TokenKind::Symbol, "expect enum name");
		wx::String name = getContent();
		tryAdvanceSkipNL();

		expect(TokenKind::CurlyOpen, "expect '{'");
		advanceSkipNL();

		wx::List<EnumMember> members;
		while (bound() && !is(TokenKind::CurlyClose)) {
			expect(TokenKind::Symbol, "expect enum member name");
			Range mStart = get().range;
			wx::String mName = getContent();
			Range mEnd = mStart;
			advance();

			wx::Ref<Node> val;
			if (bound() && is(TokenKind::Assign)) {
				tryAdvanceSkipNL();
				tryAssign(val, parseExpr());
				mEnd = val->range;
			}
			members.append(EnumMember{merge(mStart, mEnd), mName, val});

			if (bound() && is(TokenKind::Comma)) {
				advanceSkipNL();
			} else {
				skipNL();
			}
		}

		expect(TokenKind::CurlyClose, "expect '}'");
		Range endR = get().range;
		advance();
		return new EnumDecl(merge(startR, endR), name, members);
	}

	wx::Ref<Node> parseTypeAliasDecl() {
		Range startR = get().range;
		tryAdvanceSkipNL();
		expect(TokenKind::Symbol, "expect typealias name");
		wx::String name = getContent();
		advance();

		wx::List<wx::String> typeParams;
		if (!parseTypeParams(typeParams)) return nullptr;
		skipNL();

		expect(TokenKind::Assign, "expect '=' in typealias");
		tryAdvanceSkipNL();
		tryDeclAs(TypeLiteral, typeLiteral, parseTypeLiteral());

		return new TypeAliasDecl(merge(startR, typeLiteral->range), name, typeParams, typeLiteral);
	}

	wx::Ref<Node> parseForeignDecl() {
		Range startR = get().range;
		tryAdvanceSkipNL();
		expect(TokenKind::Symbol, "expect foreign ABI name");
		wx::String abi = getContent();
		tryAdvanceSkipNL();

		expect(TokenKind::CurlyOpen, "expect '{'");
		advanceSkipNL();

		wx::List<wx::Ref<Node>> body;
		while (bound() && !is(TokenKind::CurlyClose)) {
			wx::Ref<Node> item;
			if (is(TokenKind::Symbol)) {
				if (is("enum")) {
					item = parseEnumDecl();
				} else if (is("struct")) {
					item = parseStructDecl();
				} else if (is("union")) {
					item = parseUnionDecl();
				} else if (is("var")) {
					item = parseDeclOrProperty(false);
				} else if (is("func")) {
					item = parseFuncDecl(false, false, true);
				} else {
					return error(get().range, "unexpected declaration in foreign block");
				}
			} else {
				return error(get().range, "unexpected token in foreign block");
			}
			if (item == nullptr) return nullptr;
			body.append(item);
			while (bound() && (is(TokenKind::Newline) || is(TokenKind::Semicolon))) {
				advance();
			}
		}

		expect(TokenKind::CurlyClose, "expect '}'");
		Range endR = get().range;
		advance();
		return new ForeignDecl(merge(startR, endR), abi, body);
	}

public: // EXPRESSIONS

	wx::Ref<Node> parseExpr() {
		return parseLogicOr();
	}

	wx::Ref<Node> parseLogicOr() {
		tryDecl(left, parseLogicAnd());
		while (bound() && is(TokenKind::LogicOr)) {
			tryAdvanceSkipNL();
			tryDecl(right, parseLogicAnd());
			left = new BinOp(merge(left->range, right->range), Op::LogicOr, left, right);
		}
		return left;
	}

	wx::Ref<Node> parseLogicAnd() {
		tryDecl(left, parseEquality());
		while (bound() && is(TokenKind::LogicAnd)) {
			tryAdvanceSkipNL();
			tryDecl(right, parseEquality());
			left = new BinOp(merge(left->range, right->range), Op::LogicAnd, left, right);
		}
		return left;
	}

	wx::Ref<Node> parseEquality() {
		tryDecl(left, parseRelation());
		while (bound() && (is(TokenKind::Equal) || is(TokenKind::NotEqual))) {
			Op op = get().kind == TokenKind::Equal ? Op::Equal : Op::NotEqual;
			tryAdvanceSkipNL();
			tryDecl(right, parseRelation());
			left = new BinOp(merge(left->range, right->range), op, left, right);
		}
		return left;
	}

	wx::Ref<Node> parseRelation() {
		tryDecl(left, parseRange());
		while (bound()) {
			if (is(TokenKind::Symbol) && is("is")) {
				tryAdvanceSkipNL();
				tryDeclAs(TypeLiteral, typeLit, parseTypeLiteral());
				left = new TypeCheck(merge(left->range, typeLit->range), left, typeLit);
				continue;
			}
			if (is(TokenKind::Less) || is(TokenKind::LessEqual) || is(TokenKind::Greater) || is(TokenKind::GreaterEqual)) {
				Op op;
				switch (get().kind) {
					case TokenKind::Less: op = Op::Less; break;
					case TokenKind::LessEqual: op = Op::LessEqual; break;
					case TokenKind::Greater: op = Op::Greater; break;
					case TokenKind::GreaterEqual: op = Op::GreaterEqual; break;
					default: break;
				}
				tryAdvanceSkipNL();
				tryDecl(right, parseRange());
				left = new BinOp(merge(left->range, right->range), op, left, right);
				continue;
			}
			break;
		}
		return left;
	}

	wx::Ref<Node> parseRange() {
		tryDecl(left, parseOr());
		while (bound() && (is(TokenKind::DotDotLess) || is(TokenKind::DotDotDot))) {
			Op op = is(TokenKind::DotDotLess) ? Op::RangeExclusive : Op::RangeInclusive;
			tryAdvanceSkipNL();
			tryDecl(right, parseOr());
			left = new BinOp(merge(left->range, right->range), op, left, right);
		}
		return left;
	}

	wx::Ref<Node> parseOr() {
		tryDecl(left, parseXor());
		while (bound() && is(TokenKind::Pipe)) {
			tryAdvanceSkipNL();
			tryDecl(right, parseXor());
			left = new BinOp(merge(left->range, right->range), Op::Or, left, right);
		}
		return left;
	}

	wx::Ref<Node> parseXor() {
		tryDecl(left, parseAnd());
		while (bound() && is(TokenKind::Caret)) {
			tryAdvanceSkipNL();
			tryDecl(right, parseAnd());
			left = new BinOp(merge(left->range, right->range), Op::Xor, left, right);
		}
		return left;
	}

	wx::Ref<Node> parseAnd() {
		tryDecl(left, parseShift());
		while (bound() && is(TokenKind::Ampersand)) {
			tryAdvanceSkipNL();
			tryDecl(right, parseShift());
			left = new BinOp(merge(left->range, right->range), Op::And, left, right);
		}
		return left;
	}

	wx::Ref<Node> parseShift() {
		tryDecl(left, parseAdditive());
		while (bound() && (is(TokenKind::ShiftLeft) || is(TokenKind::ShiftRight))) {
			Op op = get().kind == TokenKind::ShiftLeft ? Op::ShiftLeft : Op::ShiftRight;
			tryAdvanceSkipNL();
			tryDecl(right, parseAdditive());
			left = new BinOp(merge(left->range, right->range), op, left, right);
		}
		return left;
	}

	wx::Ref<Node> parseAdditive() {
		tryDecl(left, parseMultiplicative());
		while (bound() && (is(TokenKind::Plus) || is(TokenKind::Minus))) {
			Op op = get().kind == TokenKind::Plus ? Op::Add : Op::Substract;
			tryAdvanceSkipNL();
			tryDecl(right, parseMultiplicative());
			left = new BinOp(merge(left->range, right->range), op, left, right);
		}
		return left;
	}

	wx::Ref<Node> parseMultiplicative() {
		tryDecl(left, parseCast());
		while (bound() && (is(TokenKind::Asterisk) || is(TokenKind::Slash) || is(TokenKind::Percent))) {
			Op op;
			switch (get().kind) {
				case TokenKind::Asterisk: op = Op::Multiply; break;
				case TokenKind::Slash: op = Op::Divide; break;
				case TokenKind::Percent: op = Op::Modulo; break;
				default: break;
			}
			tryAdvanceSkipNL();
			tryDecl(right, parseCast());
			left = new BinOp(merge(left->range, right->range), op, left, right);
		}
		return left;
	}

	wx::Ref<Node> parseCast() {
		tryDecl(left, parseUnOp());
		while (bound() && is(TokenKind::Symbol) && is("as")) {
			tryAdvanceSkipNL();
			tryDeclAs(TypeLiteral, typeLit, parseTypeLiteral());
			left = new TypeCast(merge(left->range, typeLit->range), left, typeLit);
		}
		return left;
	}

	wx::Ref<Node> parseUnOp() {
		if (bound() && (is(TokenKind::Minus) || is(TokenKind::ExclMark) || is(TokenKind::Tilde))) {
			Op op;
			switch (get().kind) {
				case TokenKind::Minus: op = Op::Negate; break;
				case TokenKind::Tilde: op = Op::Not; break;
				case TokenKind::ExclMark: op = Op::LogicNot; break;
				default: break;
			}
			Range range = get().range;
			tryAdvanceSkipNL();
			tryDecl(value, parseUnOp());
			return new UnOp(merge(range, value->range), op, value);
		}
		return parsePostfix();
	}

	wx::Ref<Node> parsePostfix() {
		tryDecl(expr, parseAtom());

		while (bound()) {
			if (is(TokenKind::Dot)) {
				tryAdvanceSkipNL();
				expect(TokenKind::Symbol, "expect member name after '.'");
				wx::String member = getContent();
				Range endR = get().range;
				advance();
				expr = new MemberAccess(merge(expr->range, endR), expr, member);
				continue;
			}
			if (is(TokenKind::AngleOpen)) {
				advanceSkipNL();
				wx::List<wx::Ref<TypeLiteral>> typeArgs;
				while (bound() && !is(TokenKind::AngleClose)) {
					tryDeclAs(TypeLiteral, argType, parseTypeLiteral());
					typeArgs.append(argType);
					skipNL();
					if (bound() && is(TokenKind::Comma)) {
						advanceSkipNL();
					} else {
						break;
					}
				}
				expect(TokenKind::AngleClose, "expect '>'");
				Range endR = get().range;
				advance();
				expr = new GenericArgs(merge(expr->range, endR), expr, typeArgs);
				continue;
			}
			if (is(TokenKind::ParenOpen)) {
				advanceSkipNL();
				wx::List<wx::Ref<Node>> args;
				while (bound() && !is(TokenKind::ParenClose)) {
					tryDecl(arg, parseExpr());
					args.append(arg);
					skipNL();
					if (bound() && is(TokenKind::Comma)) {
						advanceSkipNL();
					} else {
						break;
					}
				}
				expect(TokenKind::ParenClose, "expect ')'");
				Range endR = get().range;
				advance();
				expr = new Call(merge(expr->range, endR), expr, args);
				continue;
			}
			if (is(TokenKind::SquareOpen)) {
				advanceSkipNL();
				tryDecl(idx, parseExpr());
				skipNL();
				expect(TokenKind::SquareClose, "expect ']'");
				Range endR = get().range;
				advance();
				expr = new Subscript(merge(expr->range, endR), expr, idx);
				continue;
			}
			if (is(TokenKind::ExclMark)) {
				Range endR = get().range;
				advance();
				expr = new ErrorPropagate(merge(expr->range, endR), expr);
				continue;
			}
			if (is(TokenKind::Symbol) && is("or") && peekIs(1, TokenKind::CurlyOpen)) {
				advance(); // consume 'or'
				tryDecl(handler, parseBlock());
				expr = new ErrorOr(merge(expr->range, handler->range), expr, handler);
				continue;
			}
			break;
		}

		return expr;
	}

	wx::Ref<Node> parseAtom() {
		if (!bound()) {
			return error(tokens.isEmpty() ? Range{{0, 0}, {0, 0}} : tokens.getLast().range, "unexpected end of input");
		}
		if (is(TokenKind::Symbol)) {
			if (is("true")) {
				wx::Ref<Node> node = new BoolLiteral(get().range, true);
				advance();
				return node;
			}
			if (is("false")) {
				wx::Ref<Node> node = new BoolLiteral(get().range, false);
				advance();
				return node;
			}
			if (is("null")) {
				wx::Ref<Node> node = new NullLiteral(get().range);
				advance();
				return node;
			}
			if (is("if")) {
				return parseIf();
			}
			if (is("switch")) {
				return parseSwitch();
			}

			Range idR = get().range;
			wx::String sym = getContent();
			advance();

			if (bound() && is(TokenKind::Arrow)) {
				wx::List<ClosureParam> params;
				params.append(ClosureParam{idR, sym, nullptr});
				return parseClosureBody(idR, params);
			}

			return new ID(idR, sym);
		}
		if (is(TokenKind::Dot)) {
			Range dotR = get().range;
			tryAdvance();
			expect(TokenKind::Symbol, "expect identifier after '.'");
			wx::String sym = getContent();
			Range endR = get().range;
			advance();
			return new ImplicitMember(merge(dotR, endR), sym);
		}
		if (is(TokenKind::Int)) {
			wx::Int64 value = parseIntValue(get().content);
			wx::Ref<Node> node = new IntLiteral(get().range, value);
			advance();
			return node;
		}
		if (is(TokenKind::Float)) {
			wx::Float64 value = parseFloatValue(get().content);
			wx::Ref<Node> node = new FloatLiteral(get().range, value);
			advance();
			return node;
		}
		if (is(TokenKind::Byte) || is(TokenKind::ByteEscape)) {
			wx::Byte value = parseByteValue(get());
			wx::Ref<Node> node = new ByteLiteral(get().range, value);
			advance();
			return node;
		}
		if (is(TokenKind::StringQuoteEmpty)) {
			wx::Ref<Node> node = new StringLiteral(get().range, "");
			advance();
			return node;
		}
		if (is(TokenKind::StringQuote)) {
			return parseString();
		}
		if (is(TokenKind::ParenOpen)) {
			return parseParenOrTupleOrClosure();
		}
		if (is(TokenKind::SquareOpen)) {
			return parseListOrHashTable();
		}
		return error(get().range, "unexpected token in expression");
	}

	wx::Ref<Node> parseParenOrTupleOrClosure() {
		int closeIdx = findMatchingParen(index);
		if (closeIdx != -1 && closeIdx + 1 < tokens.count() && tokens[closeIdx + 1].kind == TokenKind::Arrow) {
			return parseClosureLiteral();
		}

		Range startR = get().range;
		advanceSkipNL();

		if (bound() && is(TokenKind::Colon)) {
			advanceSkipNL();
			expect(TokenKind::ParenClose, "expect ')' after ':' in empty named tuple");
			Range endR = get().range;
			advance();
			wx::List<TupleEntry> entries;
			return new TupleLiteral(merge(startR, endR), entries);
		}

		wx::List<TupleEntry> entries;
		bool hasTrailingComma = false;

		while (bound() && !is(TokenKind::ParenClose)) {
			wx::String entryName;
			if (is(TokenKind::Symbol) && peekIs(1, TokenKind::Colon)) {
				entryName = getContent();
				advanceSkipNL(); // symbol
				advanceSkipNL(); // colon
			}
			tryDecl(val, parseExpr());
			entries.append(TupleEntry{entryName, val});
			skipNL();
			if (bound() && is(TokenKind::Comma)) {
				hasTrailingComma = true;
				advanceSkipNL();
			} else {
				hasTrailingComma = false;
				break;
			}
		}

		expect(TokenKind::ParenClose, "expect ')'");
		Range endR = get().range;
		advance();

		if (entries.count() == 1 && entries[0].name.isEmpty() && !hasTrailingComma) {
			return new ParenExpr(merge(startR, endR), entries[0].value);
		}
		return new TupleLiteral(merge(startR, endR), entries);
	}

	wx::Ref<Node> parseClosureLiteral() {
		Range startR = get().range;
		advanceSkipNL();

		wx::List<ClosureParam> params;
		while (bound() && !is(TokenKind::ParenClose)) {
			expect(TokenKind::Symbol, "expect closure parameter name");
			Range pStart = get().range;
			wx::String pName = getContent();
			Range pEnd = pStart;
			advanceSkipNL();

			wx::Ref<TypeLiteral> pType;
			if (bound() && isTypeLiteral()) {
				tryAssign(pType, parseTypeLiteral());
				pEnd = pType->range;
				skipNL();
			}

			params.append(ClosureParam{merge(pStart, pEnd), pName, pType});
			if (bound() && is(TokenKind::Comma)) {
				advanceSkipNL();
			} else {
				break;
			}
		}

		expect(TokenKind::ParenClose, "expect ')'");
		advance();
		return parseClosureBody(startR, params);
	}

	wx::Ref<Node> parseClosureBody(Range startR, wx::List<ClosureParam> const& params) {
		expect(TokenKind::Arrow, "expect '->' in closure");
		tryAdvanceSkipNL();

		wx::Ref<Node> body;
		if (is(TokenKind::CurlyOpen)) {
			tryAssign(body, parseBlock());
		} else {
			tryAssign(body, parseExpr());
		}

		return new ClosureLiteral(merge(startR, body->range), params, nullptr, body);
	}

	wx::Ref<Node> parseListOrHashTable() {
		Range startR = get().range;
		advanceSkipNL();

		if (bound() && is(TokenKind::SquareClose)) {
			Range endR = get().range;
			advance();
			wx::List<wx::Ref<Node>> items;
			return new ListLiteral(merge(startR, endR), items);
		}

		if (bound() && is(TokenKind::Colon)) {
			advanceSkipNL();
			expect(TokenKind::SquareClose, "expect ']' after ':' in empty hashtable");
			Range endR = get().range;
			advance();
			wx::List<HashTableEntry> entries;
			return new HashTableLiteral(merge(startR, endR), entries);
		}

		tryDecl(first, parseExpr());
		skipNL();

		if (bound() && is(TokenKind::Colon)) {
			wx::List<HashTableEntry> entries;
			advanceSkipNL();
			tryDecl(firstVal, parseExpr());
			entries.append(HashTableEntry{first, firstVal});
			skipNL();

			while (bound() && is(TokenKind::Comma)) {
				advanceSkipNL();
				if (bound() && is(TokenKind::SquareClose)) break;
				tryDecl(k, parseExpr());
				skipNL();
				expect(TokenKind::Colon, "expect ':' in hashtable entry");
				advanceSkipNL();
				tryDecl(v, parseExpr());
				entries.append(HashTableEntry{k, v});
				skipNL();
			}

			expect(TokenKind::SquareClose, "expect ']'");
			Range endR = get().range;
			advance();
			return new HashTableLiteral(merge(startR, endR), entries);
		}

		wx::List<wx::Ref<Node>> items;
		items.append(first);
		while (bound() && is(TokenKind::Comma)) {
			advanceSkipNL();
			if (bound() && is(TokenKind::SquareClose)) break;
			tryDecl(item, parseExpr());
			items.append(item);
			skipNL();
		}

		expect(TokenKind::SquareClose, "expect ']'");
		Range endR = get().range;
		advance();
		return new ListLiteral(merge(startR, endR), items);
	}

	wx::Ref<Node> parseString() {
		Token startToken = get();
		bool isMultiline = startToken.content.count() >= 3;
		tryAdvance();

		wx::List<StringSegment> segments;
		wx::String curText;
		Range curRange = startToken.range;
		bool curStarted = false;
		bool hasInterp = false;
		Range endRange = startToken.range;

		auto flushText = [&]() {
			if (curStarted) {
				segments.append(StringSegment{true, curText, nullptr, curRange});
				curText.clear();
				curStarted = false;
			}
		};

		while (bound()) {
			if (is(TokenKind::StringQuote)) {
				endRange = get().range;
				advance();
				break;
			}
			if (is(TokenKind::StringText)) {
				if (!curStarted) {
					curRange = get().range;
					curStarted = true;
				} else {
					curRange.end = get().range.end;
				}
				curText.append(get().content.count(), get().content.ptr());
				advance();
				continue;
			}
			if (is(TokenKind::StringEscape)) {
				if (!curStarted) {
					curRange = get().range;
					curStarted = true;
				} else {
					curRange.end = get().range.end;
				}
				wx::Byte decoded = decodeEscape(get().content);
				curText.append(1, &decoded);
				advance();
				continue;
			}
			if (is(TokenKind::StringInterpOpen)) {
				flushText();
				hasInterp = true;
				advanceSkipNL();
				tryDecl(expr, parseExpr());
				skipNL();
				expect(TokenKind::StringInterpClose, "expect '}' in string interpolation");
				endRange = get().range;
				advance();
				segments.append(StringSegment{false, wx::String(), expr, expr->range});
				continue;
			}
			if (is(TokenKind::Invalid)) {
				return error(get().range, "invalid string literal");
			}
			return error(get().range, "unexpected token in string literal");
		}

		flushText();

		if (isMultiline) {
			dedentMultilineSegments(segments);
		}

		Range fullRange = merge(startToken.range, endRange);
		if (!hasInterp) {
			wx::String combined;
			for (int i = 0; i < segments.count(); i++) {
				if (segments[i].isText) {
					combined.append(segments[i].text);
				}
			}
			return new StringLiteral(fullRange, combined);
		}

		wx::List<wx::Ref<Node>> parts;
		for (int i = 0; i < segments.count(); i++) {
			if (segments[i].isText) {
				if (!segments[i].text.isEmpty()) {
					parts.append(new StringLiteral(segments[i].range, segments[i].text));
				}
			} else {
				parts.append(segments[i].expr);
			}
		}
		return new StringInterp(fullRange, parts);
	}

	void dedentMultilineSegments(wx::List<StringSegment>& segments) {
		if (segments.isEmpty()) return;

		// Strip leading newline after opening """
		if (segments[0].isText && !segments[0].text.isEmpty() && segments[0].text[0] == '\n') {
			segments[0].text.remove(0, 1);
		}

		// Determine closing indent from last text segment
		wx::String indentPrefix;
		int lastIdx = segments.count() - 1;
		if (segments[lastIdx].isText) {
			wx::String& last = segments[lastIdx].text;
			int lastNL = -1;
			for (int i = last.count() - 1; i >= 0; i--) {
				if (last[i] == '\n') {
					lastNL = i;
					break;
				}
			}
			if (lastNL != -1) {
				bool onlyWS = true;
				for (int i = lastNL + 1; i < last.count(); i++) {
					if (last[i] != ' ' && last[i] != '\t') {
						onlyWS = false;
						break;
					}
				}
				if (onlyWS) {
					indentPrefix = wx::String(last.count() - (lastNL + 1), last.ptr() + lastNL + 1);
					last.remove(lastNL, last.count() - lastNL);
				}
			}
		}

		if (indentPrefix.isEmpty()) return;

		bool atLineStart = true;
		for (int i = 0; i < segments.count(); i++) {
			if (!segments[i].isText) {
				atLineStart = false;
				continue;
			}
			wx::String& s = segments[i].text;
			wx::String out;
			int pos = 0;
			while (pos < s.count()) {
				if (atLineStart) {
					int matched = 0;
					while (matched < indentPrefix.count() && pos + matched < s.count() && s[pos + matched] == indentPrefix[matched]) {
						matched++;
					}
					pos += matched;
					atLineStart = false;
					continue;
				}
				if (s[pos] == '\n') {
					atLineStart = true;
				}
				wx::Byte ch = s[pos];
				out.append(1, &ch);
				pos++;
			}
			s = out;
		}
	}

public: // TYPE LITERALS

	wx::Ref<TypeLiteral> parseTypeLiteral() {
		if (!bound()) {
			return error(tokens.isEmpty() ? Range{{0, 0}, {0, 0}} : tokens.getLast().range, "unexpected end of input in type");
		}

		wx::Ref<TypeLiteral> base = parseBaseType();
		if (base == nullptr) return nullptr;

		wx::Ref<Type> t = base->type;
		Range r = base->range;

		while (bound() && (is(TokenKind::QuestMark) || is(TokenKind::ExclMark))) {
			if (is(TokenKind::QuestMark)) {
				t = new OptionalType(t);
			} else {
				t = new ErrorType(t);
			}
			r = merge(r, get().range);
			advance();
		}

		if (bound() && is(TokenKind::Arrow)) {
			tryAdvanceSkipNL();
			tryDeclAs(TypeLiteral, ret, parseTypeLiteral());
			wx::List<wx::Ref<Type>> params;
			params.append(t);
			t = new ClosureType(params, ret->type);
			r = merge(r, ret->range);
		}

		return new TypeLiteral(r, t);
	}

	wx::Ref<TypeLiteral> parseBaseType() {
		if (is(TokenKind::Symbol)) {
			wx::Ref<Type> t = new UnitType(getContent());
			Range r = get().range;
			advance();

			while (bound()) {
				if (is(TokenKind::Dot) && peekIs(1, TokenKind::Symbol)) {
					advance();
					r = merge(r, get().range);
					t = new MemberType(t, getContent());
					advance();
					continue;
				}
				if (is(TokenKind::AngleOpen)) {
					advanceSkipNL();
					wx::List<wx::Ref<Type>> args;
					while (bound() && !is(TokenKind::AngleClose)) {
						if (is(TokenKind::Int)) {
							wx::Int64 val = parseIntValue(get().content);
							args.append(new ConstIntType(val));
							advanceSkipNL();
						} else {
							tryDeclAs(TypeLiteral, argType, parseTypeLiteral());
							args.append(argType->type);
							skipNL();
						}
						if (bound() && is(TokenKind::Comma)) {
							advanceSkipNL();
						} else {
							break;
						}
					}
					expect(TokenKind::AngleClose, "expect '>' in generic type");
					r = merge(r, get().range);
					advance();
					t = new GenericType(t, args);
					continue;
				}
				break;
			}

			return new TypeLiteral(r, t);
		}

		if (is(TokenKind::SquareOpen)) {
			Range startR = get().range;
			advanceSkipNL();
			tryDeclAs(TypeLiteral, first, parseTypeLiteral());
			skipNL();

			if (bound() && is(TokenKind::Colon)) {
				advanceSkipNL();
				tryDeclAs(TypeLiteral, val, parseTypeLiteral());
				skipNL();
				expect(TokenKind::SquareClose, "expect ']' in hashtable type");
				Range endR = get().range;
				advance();
				return new TypeLiteral(merge(startR, endR), new HashTableType(first->type, val->type));
			}

			expect(TokenKind::SquareClose, "expect ']' in array type");
			Range endR = get().range;
			advance();
			return new TypeLiteral(merge(startR, endR), new ArrayType(first->type));
		}

		if (is(TokenKind::ParenOpen)) {
			int closeIdx = findMatchingParen(index);
			if (closeIdx != -1 && closeIdx + 1 < tokens.count() && tokens[closeIdx + 1].kind == TokenKind::Arrow) {
				Range startR = get().range;
				advanceSkipNL();
				wx::List<wx::Ref<Type>> params;
				while (bound() && !is(TokenKind::ParenClose)) {
					tryDeclAs(TypeLiteral, p, parseTypeLiteral());
					params.append(p->type);
					skipNL();
					if (bound() && is(TokenKind::Comma)) {
						advanceSkipNL();
					} else {
						break;
					}
				}
				expect(TokenKind::ParenClose, "expect ')' in closure type");
				advanceSkipNL();
				expect(TokenKind::Arrow, "expect '->' in closure type");
				advanceSkipNL();
				tryDeclAs(TypeLiteral, ret, parseTypeLiteral());
				return new TypeLiteral(merge(startR, ret->range), new ClosureType(params, ret->type));
			}

			Range startR = get().range;
			advanceSkipNL();
			wx::List<TupleTypeElement> elements;
			bool hasTrailingComma = false;

			while (bound() && !is(TokenKind::ParenClose)) {
				wx::String elName;
				if (is(TokenKind::Symbol) && index + 1 < tokens.count() && isTypeLiteralAt(index + 1)) {
					elName = getContent();
					advanceSkipNL();
				}
				tryDeclAs(TypeLiteral, elType, parseTypeLiteral());
				skipNL();
				wx::Ref<Node> defVal;
				if (bound() && is(TokenKind::Assign)) {
					advanceSkipNL();
					tryAssign(defVal, parseExpr());
					skipNL();
				}
				elements.append(TupleTypeElement(elName, elType->type, defVal));
				if (bound() && is(TokenKind::Comma)) {
					hasTrailingComma = true;
					advanceSkipNL();
				} else {
					hasTrailingComma = false;
					break;
				}
			}

			expect(TokenKind::ParenClose, "expect ')'");
			Range endR = get().range;
			advance();

			if (elements.count() == 1 && elements[0].name.isEmpty() && elements[0].defaultValue == nullptr && !hasTrailingComma) {
				return new TypeLiteral(merge(startR, endR), new ParenType(elements[0].type));
			}
			return new TypeLiteral(merge(startR, endR), new TupleType(elements));
		}

		return error(get().range, "expect type literal");
	}

public: // VALUE DECODING

	wx::Int64 parseIntValue(wx::Span<wx::Byte> span) {
		if (span.count() >= 2 && span[0] == '0') {
			wx::Byte p = span[1];
			int base = 0;
			if (p == 'b' || p == 'B') base = 2;
			else if (p == 'o' || p == 'O') base = 8;
			else if (p == 'x' || p == 'X') base = 16;

			if (base != 0) {
				wx::Uint64 acc = 0;
				for (int i = 2; i < span.count(); i++) {
					wx::Byte c = span[i];
					if (c == '\'') continue;
					int digit = 0;
					if (c >= '0' && c <= '9') digit = c - '0';
					else if (c >= 'a' && c <= 'f') digit = 10 + (c - 'a');
					else if (c >= 'A' && c <= 'F') digit = 10 + (c - 'A');
					acc = acc * (wx::Uint64)base + (wx::Uint64)digit;
				}
				return (wx::Int64)acc;
			}
		}

		wx::String cleaned;
		for (int i = 0; i < span.count(); i++) {
			if (span[i] != '\'') {
				wx::Byte c = span[i];
				cleaned.append(1, &c);
			}
		}
		return wx::stringToInt64(cleaned);
	}

	wx::Float64 parseFloatValue(wx::Span<wx::Byte> span) {
		wx::String cleaned;
		for (int i = 0; i < span.count(); i++) {
			if (span[i] != '\'') {
				wx::Byte c = span[i];
				cleaned.append(1, &c);
			}
		}
		return wx::stringToFloat64(cleaned);
	}

	wx::Byte decodeEscape(wx::Span<wx::Byte> span) {
		// span starts with '\'
		if (span.count() < 2) return 0;
		wx::Byte esc = span[1];
		switch (esc) {
			case 'n': return '\n';
			case 'r': return '\r';
			case 't': return '\t';
			case '\\': return '\\';
			case '"': return '"';
			case '\'': return '\'';
			case '0': return '\0';
			case 'x': {
				int val = 0;
				for (int i = 2; i < span.count(); i++) {
					wx::Byte c = span[i];
					int d = 0;
					if (c >= '0' && c <= '9') d = c - '0';
					else if (c >= 'a' && c <= 'f') d = 10 + (c - 'a');
					else if (c >= 'A' && c <= 'F') d = 10 + (c - 'A');
					else break;
					val = (val << 4) | d;
				}
				return (wx::Byte)val;
			}
			default: return esc;
		}
	}

	wx::Byte parseByteValue(Token const& tok) {
		if (tok.kind == TokenKind::Byte) {
			return tok.content.count() >= 2 ? tok.content[1] : 0;
		}
		// ByteEscape: '\n', '\'', '\xFF', etc. (content includes surrounding single quotes)
		if (tok.content.count() >= 3) {
			return decodeEscape(tok.content.slice(1, tok.content.count() - 2));
		}
		return 0;
	}

public: // HELPERS

	Token& get() {
		return tokens[index];
	}

	wx::String getContent() {
		return wx::String(get().content.count(), get().content.ptr());
	}

	bool is(TokenKind kind) {
		return get().kind == kind;
	}

	bool is(char const* literal) {
		return tokenEquals(get(), literal);
	}

	bool tokenEquals(Token const& tok, char const* literal) {
		int count = wx::String::ccount(literal);
		if (count != tok.content.count()) return false;
		for (int i = 0; i < count; i++) {
			if (tok.content[i] != literal[i]) return false;
		}
		return true;
	}

	bool peekIs(int offset, TokenKind kind) {
		int idx = index + offset;
		if (idx < 0 || idx >= tokens.count()) return false;
		return tokens[idx].kind == kind;
	}

	bool peekIsSymbol(int offset, char const* literal) {
		int idx = index + offset;
		if (idx < 0 || idx >= tokens.count()) return false;
		if (tokens[idx].kind != TokenKind::Symbol) return false;
		return tokenEquals(tokens[idx], literal);
	}

	bool peekSkipNLIsSymbol(char const* literal) {
		int idx = index;
		while (idx < tokens.count() && tokens[idx].kind == TokenKind::Newline) {
			idx++;
		}
		if (idx >= tokens.count()) return false;
		if (tokens[idx].kind != TokenKind::Symbol) return false;
		return tokenEquals(tokens[idx], literal);
	}

	int findMatchingParen(int openIdx) {
		int depth = 0;
		for (int i = openIdx; i < tokens.count(); i++) {
			TokenKind k = tokens[i].kind;
			if (k == TokenKind::ParenOpen) depth++;
			else if (k == TokenKind::ParenClose) {
				depth--;
				if (depth == 0) return i;
			}
		}
		return -1;
	}

	bool isTypeLiteral() {
		return isTypeLiteralAt(index);
	}

	bool isTypeLiteralAt(int idx) {
		if (idx < 0 || idx >= tokens.count()) return false;
		switch (tokens[idx].kind) {
			case TokenKind::Symbol:
			case TokenKind::ParenOpen:
			case TokenKind::SquareOpen:
				return true;
			default: return false;
		}
	}

	bool bound() {
		return index < tokens.count();
	}

	void advance() {
		index++;
	}

	void skipNL() {
		while (bound() && is(TokenKind::Newline)) advance();
	}

	void advanceSkipNL() {
		advance();
		skipNL();
	}

	Range merge(Range a, Range b) {
		Range range;
		range.start = a.start;
		range.end = b.end;
		return range;
	}

	decltype(nullptr) error(Range range, wx::String const& message) {
		SyntaxError e;
		e.range = range;
		e.message = message;
		errors.append(e);
		return nullptr;
	}
};

wx::Ref<Node> parse(wx::Span<wx::Byte> content, bool debugTokens) {
	Parser parser;
	parser.parse(content, debugTokens);

	if (!parser.errors.isEmpty()) {
		for (int i = 0; i < parser.errors.count(); i++) {
			SyntaxError const& e = parser.errors[i];
			Pos start = e.range.start;
			Pos end = e.range.end;
			printf("[SyntaxError] %d,%d-%d,%d: %s\n", start.line + 1, start.column + 1, end.line + 1, end.column + 1, e.message.cptr());
		}
	}

	return parser.root;
}
