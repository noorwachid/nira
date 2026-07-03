#include "parser/lexer.h"

Array<Token> parse(StringSpan content) {
	struct Ctx {
		StringSpan content;
		int cursorAnchored;
		int cursor;
		Array<Token> tokens;

		bool bounds() {
			return cursor < content.count();
		}

		void parse() {
			switch (get()) {
				case '0':
				case '1':
				case '2':
				case '3':
				case '4':
				case '5':
				case '6':
				case '7':
				case '8':
				case '9':
					return parseInt();
				case 'a': case 'b': case 'c': case 'd': case 'e': case 'f': case 'g': case 'h': case 'i': case 'j': case 'k': case 'l': case 'm':
				case 'n': case 'o': case 'p': case 'q': case 'r': case 's': case 't': case 'u': case 'v': case 'w': case 'x': case 'y': case 'z':
				case 'A': case 'B': case 'C': case 'D': case 'E': case 'F': case 'G': case 'H': case 'I': case 'J': case 'K': case 'L': case 'M':
				case 'N': case 'O': case 'P': case 'Q': case 'R': case 'S': case 'T': case 'U': case 'V': case 'W': case 'X': case 'Y': case 'Z':
				case '_':
					return parseSymbol();
				default:
					advance();
			}
		}

		void parseInt() {
			mark();
			while (bounds() && get() >= '0' && get() <= '9') {
				advance();
			}
			append(TokenKind_int);
		}

		void parseSymbol() {
			mark();
			while (bounds() && (
				(get() >= 'a' && get() <= 'z') ||
				(get() >= 'A' && get() <= 'Z') ||
				(get() >= '0' && get() <= '9') ||
				(get() == '_'))) {
				advance();
			}
			append(TokenKind_symbol);
		}

		uint8_t get() {
			return content[cursor];
		}

		void mark() {
			cursorAnchored = cursor;
		}

		void advance() {
			cursor++;
		}

		void append(TokenKind kind) {
			Token token;
			token.kind = kind;
			token.content = content.slice(cursorAnchored, cursor - cursorAnchored);
			tokens.append(token);
		}
	};

	Ctx ctx {};
	ctx.content = content;
	while (ctx.bounds()) {
		ctx.parse();
	}
	return ctx.tokens;
}


