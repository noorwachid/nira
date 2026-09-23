#include "parser/Parser.hpp"
#include "parser/Lexer.hpp"
#include "parser/Node.hpp"
#include "parser/Type.hpp"
#include "wx/core/Conv.hpp"
#include "wx/core/String.hpp"
#include <cstdio>

#define TRY_DECL(id_, value_) wx::Ref<Node> id_ = (value_); if (id_ == nullptr) return nullptr;

#define TRY_ASSIGN(id_, value_) id_ = (value_); if (id_ == nullptr) return nullptr;

#define TRY_ADVANCE() {                                   \
		Range tail = get().range;                         \
		advance();                                        \
		if (!bound()) {                                   \
			return error(tail, "unexpected end of line"); \
		}                                                 \
	}

#define TRY_ADVANCE_SKIP_NL() {                           \
		Range tail = get().range;                         \
		advance();                                        \
		skipNL();                                         \
		if (!bound()) {                                   \
			return error(tail, "unexpected end of line"); \
		}                                                 \
	}

#define EXPECT(kind_, message_) {                            \
		if (!is(kind_)) return error(get().range, message_); \
	}

struct SyntaxError {
	Range range;
	wx::String message;
};

struct Parser {
	wx::Ref<Node> root;
	wx::List<Token> tokens;
	wx::List<SyntaxError> errors;
	int index;

	void parse(wx::Span<wx::Byte> content) {
		tokens = lex(content);
		index = 0;


		for (int i = 0; i < tokens.count(); i++) {
			Token const& token = tokens[i];
			printf("- %s: '%.*s'\n", enumCptr(token.kind), token.content.count(), token.content.ptr());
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
		// TODO: also skip terminator
		skipNL();
		return node;
	}

	wx::Ref<Node> parseStmtOnly() {
		if (is(TokenKind::Symbol)) {
			if (is("var")) {
				return parseDecl();
			}
		}

		TRY_DECL(expr, parseExpr());

		if (bound() && is(TokenKind::Assign)) {
			TRY_ADVANCE_SKIP_NL();
			TRY_DECL(value, parseExpr());
			return new Assign(merge(expr->range, value->range), expr, value);
		}

		return expr;
	}

	wx::Ref<Node> parseDecl() {
		Range range = get().range;
		TRY_ADVANCE();

		EXPECT(TokenKind::Symbol, "expect symbol");
		wx::String symbol = getContent();
		TRY_ADVANCE();

		wx::Ref<TypeLiteral> typeLiteral;
		wx::Ref<Node> value;

		if (isTypeLiteral()) {
			TRY_ASSIGN(typeLiteral, parseTypeLiteral());
			range.end = typeLiteral->range.end;
			if (bound() && is(TokenKind::Assign)) {
				TRY_ADVANCE();
				TRY_ASSIGN(value, parseExpr());
				range.end = value->range.end;
			}
		} else {
			EXPECT(TokenKind::Assign, "expect assign");
			TRY_ADVANCE();
			TRY_ASSIGN(value, parseExpr());
			range.end = value->range.end;
		}

		return new Decl(range, symbol, typeLiteral, value);
	}

public: // EXPRESSION

	wx::Ref<Node> parseExpr() {
		TRY_DECL(node, parseLogicOr());

		return node;
	}

	wx::Ref<Node> parseLogicOr() {
		TRY_DECL(left, parseLogicAnd());
		while (bound() && is(TokenKind::LogicOr)) {
			TRY_ADVANCE_SKIP_NL();
			TRY_DECL(right, parseLogicAnd());
			left = new BinOp(merge(left->range, right->range), Op::LogicOr, left, right);
		}
		return left;
	}

	wx::Ref<Node> parseLogicAnd() {
		TRY_DECL(left, parseEquality());
		while (bound() && is(TokenKind::LogicAnd)) {
			TRY_ADVANCE_SKIP_NL();
			TRY_DECL(right, parseEquality());
			left = new BinOp(merge(left->range, right->range), Op::LogicAnd, left, right);
		}
		return left;
	}

	wx::Ref<Node> parseEquality() {
		TRY_DECL(left, parseRelation());
		while (bound() && (is(TokenKind::Equal) || is(TokenKind::NotEqual))) {
			Op op = get().kind == TokenKind::Equal ? Op::Equal : Op::NotEqual;
			TRY_ADVANCE_SKIP_NL();
			TRY_DECL(right, parseRelation());
			left = new BinOp(merge(left->range, right->range), op, left, right);
		}
		return left;
	}

	wx::Ref<Node> parseRelation() {
		TRY_DECL(left, parseOr());
		while (bound() && (is(TokenKind::Less) || is(TokenKind::LessEqual) || is(TokenKind::Greater) || is(TokenKind::GreaterEqual))) {
			Op op;
			switch (get().kind) {
				case TokenKind::Less: op = Op::Less; break;
				case TokenKind::LessEqual: op = Op::LessEqual; break;
				case TokenKind::Greater: op = Op::Greater; break;
				case TokenKind::GreaterEqual: op = Op::GreaterEqual; break;
				default: break;
			}
			TRY_ADVANCE_SKIP_NL();
			TRY_DECL(right, parseOr());
			left = new BinOp(merge(left->range, right->range), op, left, right);
		}
		return left;
	}

	wx::Ref<Node> parseOr() {
		TRY_DECL(left, parseXor());
		while (bound() && is(TokenKind::Pipe)) {
			TRY_ADVANCE_SKIP_NL();
			TRY_DECL(right, parseXor());
			left = new BinOp(merge(left->range, right->range), Op::Or, left, right);
		}
		return left;
	}

	wx::Ref<Node> parseXor() {
		TRY_DECL(left, parseAnd());
		while (bound() && is(TokenKind::Caret)) {
			TRY_ADVANCE_SKIP_NL();
			TRY_DECL(right, parseAnd());
			left = new BinOp(merge(left->range, right->range), Op::Xor, left, right);
		}
		return left;
	}

	wx::Ref<Node> parseAnd() {
		TRY_DECL(left, parseShift());
		while (bound() && is(TokenKind::Ampersand)) {
			TRY_ADVANCE_SKIP_NL();
			TRY_DECL(right, parseShift());
			left = new BinOp(merge(left->range, right->range), Op::And, left, right);
		}
		return left;
	}

	wx::Ref<Node> parseShift() {
		TRY_DECL(left, parseAdditive());
		while (bound() && (is(TokenKind::ShiftLeft) || is(TokenKind::ShiftRight))) {
			Op op = get().kind == TokenKind::ShiftLeft ? Op::ShiftLeft : Op::ShiftRight;
			TRY_ADVANCE_SKIP_NL();
			TRY_DECL(right, parseAdditive());
			left = new BinOp(merge(left->range, right->range), op, left, right);
		}
		return left;
	}

	wx::Ref<Node> parseAdditive() {
		TRY_DECL(left, parseMultiplicative());
		while (bound() && (is(TokenKind::Plus) || is(TokenKind::Minus))) {
			Op op = get().kind == TokenKind::Plus ? Op::Add : Op::Substract;
			TRY_ADVANCE_SKIP_NL();
			TRY_DECL(right, parseMultiplicative());
			left = new BinOp(merge(left->range, right->range), op, left, right);
		}
		return left;
	}

	wx::Ref<Node> parseMultiplicative() {
		TRY_DECL(left, parseUnOp());
		while (bound() && (is(TokenKind::Asterisk) || is(TokenKind::Slash) || is(TokenKind::Percent))) {
			Op op;
			switch (get().kind) {
				case TokenKind::Asterisk: op = Op::Multiply; break;
				case TokenKind::Slash: op = Op::Divide; break;
				case TokenKind::Percent: op = Op::Modulo; break;
				default: break;
			}
			TRY_ADVANCE_SKIP_NL();
			TRY_DECL(right, parseUnOp());
			left = new BinOp(merge(left->range, right->range), op, left, right);
		}
		return left;
	}

	wx::Ref<Node> parseUnOp() {
		if (is(TokenKind::Minus) || is(TokenKind::ExclMark) || is(TokenKind::Tilde)) {
			Op op;
			switch (get().kind) {
				case TokenKind::Minus: op = Op::Negate; break;
				case TokenKind::Tilde: op = Op::Not; break;
				case TokenKind::ExclMark: op = Op::LogicNot; break;
				default: break;
			}
			Range range = get().range;
			TRY_ADVANCE_SKIP_NL();
			TRY_DECL(value, parseAtom());
			return new UnOp(merge(range, value->range), op, value);
		}
		return parseAtom();
	}

	wx::Ref<Node> parseAtom() {
		if (is(TokenKind::Symbol)) {
			wx::Ref<Node> node = new ID(get().range, getContent());
			advance();
			return node;
		}
		if (is(TokenKind::Int)) {
			wx::Int64 value = wx::stringToInt64Ex(get().content.count(), get().content.ptr());
			wx::Ref<Node> node = new IntLiteral(get().range, value);
			advance();
			return node;
		}
		if (is(TokenKind::Float)) {
			wx::Float64 value = wx::stringToFloat64Ex(get().content.count(), get().content.ptr());
			wx::Ref<Node> node = new FloatLiteral(get().range, value);
			advance();
			return node;
		}
		return nullptr;
	}

public: // TYPE LITERALS

	wx::Ref<TypeLiteral> parseTypeLiteral() {
		Range range = get().range;

		wx::Ref<Type> type = parseType();
		wx::Ref<TypeLiteral> literal = new TypeLiteral(range, type);

		return literal;
	}

	wx::Ref<Type> parseType() {
		if (is(TokenKind::Symbol)) {
			wx::Ref<Type> type = new UnitType(getContent());
			advanceSkipNL();
			return type;
		}
		return nullptr;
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
		int count = wx::String::ccount(literal);
		if (count != get().content.count()) return false;
		for (int i = 0; i < count; i++) {
			if (get().content[i] != literal[i]) return false;
		}
		return true;
	}

	bool isTypeLiteral() {
		switch (get().kind) {
			case TokenKind::Symbol:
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

wx::Ref<Node> parse(wx::Span<wx::Byte> content) {
	Parser parser;
	parser.parse(content);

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

