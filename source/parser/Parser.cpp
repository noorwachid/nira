#include "parser/Parser.hpp"
#include "parser/Lexer.hpp"
#include "parser/Node.hpp"
#include "wx/core/Conv.hpp"
#include "wx/core/String.hpp"
#include <cstdio>

#define TRY_DECL(id_, value_) wx::Ref<Node> id_ = (value_); if (id_ == nullptr) return nullptr;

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

		root = parseExpr();
	}


	wx::Ref<Node> parseExpr() {
		TRY_DECL(node, parseAdd());

		return node;
	}

	wx::Ref<Node> parseAdd() {
		TRY_DECL(left, parseAtom());
		while (bound() && (is(TokenKind::Plus) || is(TokenKind::Minus))) {
			Op op = get().kind == TokenKind::Plus ? Op::Add : Op::Substract;
			TRY_ADVANCE_SKIP_NL();
			TRY_DECL(right, parseAtom());
			left = new BinOp(merge(left->range, right->range), op, left, right);
		}
		return left;
	}

	wx::Ref<Node> parseAtom() {
		if (is(TokenKind::Int)) {
			wx::Int64 value = wx::stringToInt64Ex(get().content.count(), get().content.ptr());
			wx::Ref<Node> node = new IntLiteral(get().range, value);
			advance();
			return node;
		}
		return nullptr;
	}

	Token& get() {
		return tokens[index];
	}

	bool is(TokenKind kind) {
		return get().kind == kind;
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

