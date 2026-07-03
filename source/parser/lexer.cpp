#include "parser/lexer.h"

struct Lexer {
	Array<Token> tokens;
	int index;
	int indexMarked;

	int line;
	int lineMarked;
	int column;
	int columnMarked;

	StringSpan source;

	void SetSource(StringSpan s) {
		source = s;
		index = 0;
		line = 0;
		column = 0;
		mark();
	}

	void parse() {
		switch (getByte()) {
			case 'a': case 'b': case 'c': case 'd': case 'e':
			case 'f': case 'g': case 'h': case 'i': case 'j':
			case 'k': case 'l': case 'm': case 'n': case 'o':
			case 'p': case 'q': case 'r': case 's': case 't':
			case 'u': case 'v': case 'w': case 'x': case 'y':
			case 'z':
			case 'A': case 'B': case 'C': case 'D': case 'E':
			case 'F': case 'G': case 'H': case 'I': case 'J':
			case 'K': case 'L': case 'M': case 'N': case 'O':
			case 'P': case 'Q': case 'R': case 'S': case 'T':
			case 'U': case 'V': case 'W': case 'X': case 'Y':
			case 'Z': case '_':
				parseSymbol();
				break;

			case '0': case '1': case '2': case '3': case '4':
			case '5': case '6': case '7': case '8': case '9':
				mark();
				parseInt();
				break;

			case '\'':
				parseByte();
				break;

			case '"':
				parseString();
				break;

			case '+':
				mark();
				advance();
				if (isInsideBound()) {
					if (getByte() == '+') {
						advanceAndAdd(TokenKind_PlusPlus);
						break;
					}
					if (getByte() == '=') {
						advanceAndAdd(TokenKind_AddSelf);
						break;
					}
				}
				add(TokenKind_Plus);
				break;
			case '-':
				mark();
				advance();
				if (isInsideBound()) {
					if (isDigit(getByte())) {
						parseInt();
						break;
					}
					if (getByte() == '-') {
						advanceAndAdd(TokenKind_MinusMinus);
						break;
					}
					if (getByte() == '>') {
						advanceAndAdd(TokenKind_Arrow);
						break;
					}
					if (getByte() == '=') {
						advanceAndAdd(TokenKind_SubstractSelf);
						break;
					}
				}
				add(TokenKind_Minus);
				break;
			case '*':
				mark();
				advance();
				if (isInsideBound() && getByte() == '=') {
					advanceAndAdd(TokenKind_MultiplySelf);
					break;
				}
				add(TokenKind_Asterisk);
				break;
			case '/':
				mark();
				advance();
				if (isInsideBound() && getByte() == '=') {
					advanceAndAdd(TokenKind_MultiplySelf);
					break;
				}
				add(TokenKind_Slash);
				break;
			case '%':
				mark();
				advance();
				if (isInsideBound() && getByte() == '=') {
					advanceAndAdd(TokenKind_ModuloSelf);
					break;
				}
				add(TokenKind_Percent);
				break;

			case '|':
				mark();
				advance();
				if (isInsideBound() && getByte() == '|') {
					advanceAndAdd(TokenKind_LogicOr);
					break;
				}
				add(TokenKind_Pipe);
				break;
			case '&':
				mark();
				advance();
				if (isInsideBound() && getByte() == '&') {
					advanceAndAdd(TokenKind_LogicAnd);
					break;
				}
				add(TokenKind_Ampersand);
				break;
			case '^':
				mark();
				advanceAndAdd(TokenKind_Caret);
				break;
			case '~':
				mark();
				advanceAndAdd(TokenKind_Tilde);
				break;

			case '<':
				mark();
				advance();
				if (isInsideBound()) {
					if (getByte() == '<') {
						advanceAndAdd(TokenKind_ShiftLeft);
						break;
					}
					if (getByte() == '=') {
						advanceAndAdd(TokenKind_LessEqual);
						break;
					}
				}
				add(TokenKind_Less);
				break;

			case '>':
				mark();
				advance();
				if (isInsideBound()) {
					if (getByte() == '>') {
						advanceAndAdd(TokenKind_ShiftRight);
						break;
					}
					if (getByte() == '=') {
						advanceAndAdd(TokenKind_GreaterEqual);
						break;
					}
				}
				add(TokenKind_Greater);
				break;

			case '=':
				mark();
				advance();
				if (isInsideBound() && getByte() == '=') {
					advanceAndAdd(TokenKind_Equal);
					break;
				}
				add(TokenKind_Assign);
				break;
			case '!':
				mark();
				advance();
				if (isInsideBound() && getByte() == '=') {
					advanceAndAdd(TokenKind_NotEqual);
					break;
				}
				add(TokenKind_ExclMark);
				break;
			case '?':
				mark();
				advanceAndAdd(TokenKind_QuestMark);
				break;
			case '.':
				mark();
				advance();
				if (isInsideBound() && getByte() == '.') {
					advance();
					if (isInsideBound()) {
						if (getByte() == '.') {
							advanceAndAdd(TokenKind_DotDotDot);
							break;
						}
						if (getByte() == '<') {
							advanceAndAdd(TokenKind_DotDotLess);
							break;
						}
					}
					// TODO: invalid syntax `..`
				}
				add(TokenKind_Dot);
				break;
			case ',':
				mark();
				advanceAndAdd(TokenKind_Comma);
				break;

			case ':':
				mark();
				advanceAndAdd(TokenKind_Colon);
				break;
			case ';':
				mark();
				advanceAndAdd(TokenKind_Semicolon);
				break;

			case '(':
				mark();
				advanceAndAdd(TokenKind_ParenOpen);
				break;
			case ')':
				mark();
				advanceAndAdd(TokenKind_ParenClose);
				break;
			case '[':
				mark();
				advanceAndAdd(TokenKind_SquareOpen);
				break;
			case ']':
				mark();
				advanceAndAdd(TokenKind_SquareClose);
				break;
			case '{':
				mark();
				advanceAndAdd(TokenKind_CurlyOpen);
				break;
			case '}':
				mark();
				advanceAndAdd(TokenKind_CurlyClose);
				break;
			
			case '#':
				advance();
				while (isInsideBound() && getByte() != '\n') {
					advance();
				}
				break;

			case '\r':
			case '\n':
				mark();
				while (isInsideBound() && (getByte() == '\n' || getByte() == '\r')) {
					advance();
				}
				break;

			default:
				advance();
				break;
		}
	}

	void parseSymbol() {
		mark();
		while (isInsideBound() && isSymbol(getByte())) {
			advance();
		}
		add(TokenKind_Symbol);
		if (isInsideBound() && getByte() == '<') {
			parseGeneric();
		}
	}

	void parseGeneric() {
		mark();
		advanceAndAdd(TokenKind_AngleOpen);
		while (isInsideBound()) {
			mark();
			if (getByte() == '>') {
				advanceAndAdd(TokenKind_AngleClose);
				break;
			}
			parse();
		}
	}

	void parseInt() {
		while (isInsideBound() && (isDigit(getByte()) || getByte() == '\'')) {
			advance();
		}
		if (isInsideBound() && getByte() == '.') {
			advance();
			while (isInsideBound() && (isDigit(getByte()) || getByte() == '\'')) {
				advance();
			}
			add(TokenKind_Float);
			return;
		}
		add(TokenKind_Int);
	}

	void parseByte() {
		mark();
		advance();
		if (!isInsideBound()) {
			return;
		}
		char b = getByte();
		if (b > 31 && b < 127 && b != '\\') {
			advance();
			if (isInsideBound()) {
				if (getByte() == '\'') {
					advanceAndAdd(TokenKind_Byte);
					return;
				}
			}
			add(TokenKind_Invalid);
		} else if (b == '\\') {
			advance();
			if (isInsideBound()) {
				if (getByte() == '\'' || 
					getByte() == '\\' ||
					getByte() == 'n' ||
					getByte() == 'r' ||
					getByte() == 't') {
					advance();
					if (isInsideBound()) {
						if (getByte() == '\'') {
							advanceAndAdd(TokenKind_ByteEscape);
							return;
						}
					}
					return;
				}
			}
			add(TokenKind_Invalid);
		} else {
			add(TokenKind_Invalid);
		}
	}

	void parseString() {
		mark();
		int numberOfQuote = 0;
		while (isInsideBound() && getByte() == '"') {
			advance();
			numberOfQuote++;
		}
		if (numberOfQuote == 2) {
			add(TokenKind_StringQuoteEmpty);
			return;
		}
		add(TokenKind_StringQuote);

		while (isInsideBound()) {
			mark();
			int numberOfClosingQuote = 0;
			if (getByte() == '"') {
				while (isInsideBound() && getByte() == '"') {
					numberOfClosingQuote++;
					advance();
					if (numberOfQuote == numberOfClosingQuote) {
						break;
					}
				}
				if (numberOfQuote == numberOfClosingQuote) {
					add(TokenKind_StringQuote);
				} else {
					add(TokenKind_StringText);
				}
				break;
			}
			if (getByte() == '\\') {
				advance();
				if (isInsideBound()) {
					if (getByte() == '{') {
						advanceAndAdd(TokenKind_StringInterpOpen);
						while (isInsideBound()) {
							mark();
							if (getByte() == '}') {
								advanceAndAdd(TokenKind_StringInterpClose);
								break;
							}
							parse();
						}
						continue;
					}

					advanceAndAdd(TokenKind_StringEscape);
					continue;
				}
				advanceAndAdd(TokenKind_Invalid);
				continue;
			}
			if (getByte() == '\n') {
				advance();
				continue;
			}
			while (isInsideBound() && !(getByte() == '"' || getByte() == '\\' || getByte() == '\n')) {
				advance();
			}
			add(TokenKind_StringText);
		}
	}

	char getByte() {
		return source[index];
	}

	char getNextByte(int count) {
		return source[index + count];
	}

	bool isInsideBound() {
		return index < source.count();
	}

	bool isNextInsideBound(int count) {
		return index + count < source.count();
	}

	void advance() {
		if (getByte() == '\n') {
			column++;
			if (tokens.count() == 0 || tokens.last().kind != TokenKind_Newline) {
				add(TokenKind_Newline);
			}
			line++;
			column = 0;
		} else {
			column++;
		}
		index++;
	}

	void mark() {
		indexMarked = index;
		lineMarked = line;
		columnMarked = column;
	}

	bool isWhitespace(char c) {
		return (c == ' ' || c == '\t' || c == '\r');
	}

	bool isSymbol(char c) {
		return (
			(c >= 'a' && c <= 'z') ||
			(c >= 'A' && c <= 'Z') ||
			(c >= '0' && c <= '9') ||
			(c == '_')
		);
	}

	bool isDigit(char c) {
		return (c >= '0' && c <= '9');
	}

	void advanceAndAdd(TokenKind kind) {
		advance();
		add(kind);
	}

	void add(TokenKind kind) {
		Token token;
		token.kind = kind;
		token.range.start.line = lineMarked;
		token.range.start.column = columnMarked;
		token.range.end.line = line;
		token.range.end.column = column - 1;
		token.content = source.slice(indexMarked, index - indexMarked);
		tokens.append(token);
	}
};

Array<Token> lex(StringSpan source) {
	Lexer lex;
	lex.SetSource(source);
	while (lex.isInsideBound()) {
		lex.parse();
	}
	return lex.tokens;
}

char const* enum_c(TokenKind kind) {
	char const* cstr[] = {
		"Invalid",

		"Byte",
		"ByteEscape",
		"Int",
		"Float",
		"Symbol",

		"StringQuote",
		"StringText",
		"StringEscape",
		"StringInterpOpen",
		"StringInterpClose",
		"StringQuoteEmpty",

		"Plus",
		"Minus",
		"Asterisk",
		"Slash",
		"Percent",

		"PlusPlus",
		"MinusMinus",

		"AddSelf",
		"SubstractSelf",
		"MultiplySelf",
		"DivideSelf",
		"ModuloSelf",

		"Newline",
		"Dot",
		"DotDotDot",
		"DotDotLess",
		"Comma",
		"Colon",
		"Semicolon",
		"ExclMark",
		"QuestMark",

		"Assign",

		"Equal",
		"NotEqual",
		"Less",
		"LessEqual",
		"Greater",
		"GreaterEqual",

		"Tilde",
		"Pipe",
		"Caret",
		"Ampersand",
		"ShiftLeft",
		"ShiftRight",

		"LogicOr",
		"LogicAnd",

		"Arrow",

		"ParenOpen",
		"ParenClose",
		"SquareOpen",
		"SquareClose",
		"CurlyOpen",
		"CurlyClose",
		"AngleOpen",
		"AngleClose",

		"COUNT",
	};
	return cstr[kind];
}
