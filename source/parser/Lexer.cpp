#include "parser/Lexer.hpp"

struct Lexer {
	wx::List<Token> tokens;
	int index;
	int indexMarked;

	int line;
	int lineMarked;
	int column;
	int columnMarked;

	wx::Span<wx::Byte> source;

	void setSource(wx::Span<wx::Byte> s) {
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
				if (inBound()) {
					if (getByte() == '+') {
						advanceAndAdd(TokenKind::PlusPlus);
						break;
					}
					if (getByte() == '=') {
						advanceAndAdd(TokenKind::AddSelf);
						break;
					}
				}
				add(TokenKind::Plus);
				break;
			case '-':
				mark();
				advance();
				if (inBound()) {
					if (getByte() == '-') {
						advanceAndAdd(TokenKind::MinusMinus);
						break;
					}
					if (getByte() == '>') {
						advanceAndAdd(TokenKind::Arrow);
						break;
					}
					if (getByte() == '=') {
						advanceAndAdd(TokenKind::SubstractSelf);
						break;
					}
				}
				add(TokenKind::Minus);
				break;
			case '*':
				mark();
				advance();
				if (inBound() && getByte() == '=') {
					advanceAndAdd(TokenKind::MultiplySelf);
					break;
				}
				add(TokenKind::Asterisk);
				break;
			case '/':
				mark();
				advance();
				if (inBound() && getByte() == '=') {
					advanceAndAdd(TokenKind::DivideSelf);
					break;
				}
				add(TokenKind::Slash);
				break;
			case '%':
				mark();
				advance();
				if (inBound() && getByte() == '=') {
					advanceAndAdd(TokenKind::ModuloSelf);
					break;
				}
				add(TokenKind::Percent);
				break;

			case '|':
				mark();
				advance();
				if (inBound() && getByte() == '|') {
					advanceAndAdd(TokenKind::LogicOr);
					break;
				}
				add(TokenKind::Pipe);
				break;
			case '&':
				mark();
				advance();
				if (inBound() && getByte() == '&') {
					advanceAndAdd(TokenKind::LogicAnd);
					break;
				}
				add(TokenKind::Ampersand);
				break;
			case '^':
				mark();
				advanceAndAdd(TokenKind::Caret);
				break;
			case '~':
				mark();
				advanceAndAdd(TokenKind::Tilde);
				break;

			case '<':
				mark();
				advance();
				if (inBound()) {
					if (getByte() == '<') {
						advanceAndAdd(TokenKind::ShiftLeft);
						break;
					}
					if (getByte() == '=') {
						advanceAndAdd(TokenKind::LessEqual);
						break;
					}
				}
				add(TokenKind::Less);
				break;

			case '>':
				mark();
				advance();
				if (inBound()) {
					if (getByte() == '>') {
						advanceAndAdd(TokenKind::ShiftRight);
						break;
					}
					if (getByte() == '=') {
						advanceAndAdd(TokenKind::GreaterEqual);
						break;
					}
				}
				add(TokenKind::Greater);
				break;

			case '=':
				mark();
				advance();
				if (inBound() && getByte() == '=') {
					advanceAndAdd(TokenKind::Equal);
					break;
				}
				add(TokenKind::Assign);
				break;
			case '!':
				mark();
				advance();
				if (inBound() && getByte() == '=') {
					advanceAndAdd(TokenKind::NotEqual);
					break;
				}
				add(TokenKind::ExclMark);
				break;
			case '?':
				mark();
				advanceAndAdd(TokenKind::QuestMark);
				break;
			case '.':
				mark();
				advance();
				if (inBound() && getByte() == '.') {
					advance();
					if (inBound()) {
						if (getByte() == '.') {
							advanceAndAdd(TokenKind::DotDotDot);
							break;
						}
						if (getByte() == '<') {
							advanceAndAdd(TokenKind::DotDotLess);
							break;
						}
					}
					// TODO: invalid syntax `..`
				}
				add(TokenKind::Dot);
				break;
			case ',':
				mark();
				advanceAndAdd(TokenKind::Comma);
				break;

			case ':':
				mark();
				advanceAndAdd(TokenKind::Colon);
				break;
			case ';':
				mark();
				advanceAndAdd(TokenKind::Semicolon);
				break;

			case '(':
				mark();
				advanceAndAdd(TokenKind::ParenOpen);
				break;
			case ')':
				mark();
				advanceAndAdd(TokenKind::ParenClose);
				break;
			case '[':
				mark();
				advanceAndAdd(TokenKind::SquareOpen);
				break;
			case ']':
				mark();
				advanceAndAdd(TokenKind::SquareClose);
				break;
			case '{':
				mark();
				advanceAndAdd(TokenKind::CurlyOpen);
				break;
			case '}':
				mark();
				advanceAndAdd(TokenKind::CurlyClose);
				break;
			
			case '#':
				advance();
				while (inBound() && getByte() != '\n') {
					advance();
				}
				break;

			case '\r':
			case '\n':
				mark();
				while (inBound() && (getByte() == '\n' || getByte() == '\r')) {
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
		while (inBound() && isSymbol(getByte())) {
			advance();
		}
		add(TokenKind::Symbol);
		if (inBound() && getByte() == '<') {
			parseGeneric();
		}
	}

	void parseGeneric() {
		mark();
		int openIdx = tokens.count();
		advanceAndAdd(TokenKind::AngleOpen);
		while (inBound()) {
			mark();
			wx::Byte b = getByte();
			if (b == '>') {
				advanceAndAdd(TokenKind::AngleClose);
				return;
			}
			if (b == '{' || b == '}' || b == ';') {
				tokens[openIdx].kind = TokenKind::Less;
				return;
			}
			parse();
		}
		tokens[openIdx].kind = TokenKind::Less;
	}

	void parseInt() {
		if (getByte() == '0' && isNextInBound(1)) {
			wx::Byte prefix = getNextByte(1);
			if (prefix == 'b' || prefix == 'B') {
				advance();
				advance();
				while (inBound() && (getByte() == '0' || getByte() == '1' || getByte() == '\'')) {
					advance();
				}
				add(TokenKind::Int);
				return;
			}
			if (prefix == 'o' || prefix == 'O') {
				advance();
				advance();
				while (inBound() && ((getByte() >= '0' && getByte() <= '7') || getByte() == '\'')) {
					advance();
				}
				add(TokenKind::Int);
				return;
			}
			if (prefix == 'x' || prefix == 'X') {
				advance();
				advance();
				while (inBound() && (isHexDigit(getByte()) || getByte() == '\'')) {
					advance();
				}
				add(TokenKind::Int);
				return;
			}
		}
		while (inBound() && (isDigit(getByte()) || getByte() == '\'')) {
			advance();
		}
		if (inBound() && getByte() == '.' && isNextInBound(1) && isDigit(getNextByte(1))) {
			advance();
			while (inBound() && (isDigit(getByte()) || getByte() == '\'')) {
				advance();
			}
			add(TokenKind::Float);
			return;
		}
		add(TokenKind::Int);
	}

	void parseByte() {
		mark();
		advance();
		if (!inBound()) {
			add(TokenKind::Invalid);
			return;
		}
		wx::Byte b = getByte();
		if (b > 31 && b < 127 && b != '\\' && b != '\'') {
			advance();
			if (inBound() && getByte() == '\'') {
				advanceAndAdd(TokenKind::Byte);
				return;
			}
			add(TokenKind::Invalid);
		} else if (b == '\\') {
			advance();
			if (inBound()) {
				wx::Byte esc = getByte();
				if (esc == '\'' || esc == '\\' || esc == 'n' || esc == 'r' || esc == 't' || esc == '0') {
					advance();
					if (inBound() && getByte() == '\'') {
						advanceAndAdd(TokenKind::ByteEscape);
						return;
					}
					add(TokenKind::Invalid);
					return;
				}
				if (esc == 'x') {
					advance();
					if (inBound() && isHexDigit(getByte())) advance();
					if (inBound() && isHexDigit(getByte())) advance();
					if (inBound() && getByte() == '\'') {
						advanceAndAdd(TokenKind::ByteEscape);
						return;
					}
					add(TokenKind::Invalid);
					return;
				}
			}
			add(TokenKind::Invalid);
		} else {
			add(TokenKind::Invalid);
		}
	}

	void parseString() {
		mark();
		int numberOfQuote = 0;
		while (inBound() && getByte() == '"') {
			advanceRaw();
			numberOfQuote++;
		}
		if (numberOfQuote == 2) {
			add(TokenKind::StringQuoteEmpty);
			return;
		}
		add(TokenKind::StringQuote);

		while (inBound()) {
			mark();
			int numberOfClosingQuote = 0;
			if (getByte() == '"') {
				while (inBound() && getByte() == '"') {
					numberOfClosingQuote++;
					advanceRaw();
					if (numberOfQuote == numberOfClosingQuote) {
						break;
					}
				}
				if (numberOfQuote == numberOfClosingQuote) {
					add(TokenKind::StringQuote);
					break;
				} else {
					add(TokenKind::StringText);
					continue;
				}
			}
			if (getByte() == '\\') {
				advanceRaw();
				if (inBound()) {
					if (getByte() == '{') {
						advanceAndAddRaw(TokenKind::StringInterpOpen);
						int braceDepth = 1;
						while (inBound()) {
							mark();
							if (getByte() == '}') {
								braceDepth--;
								if (braceDepth == 0) {
									advanceAndAdd(TokenKind::StringInterpClose);
									break;
								}
								advanceAndAdd(TokenKind::CurlyClose);
								continue;
							}
							if (getByte() == '{') {
								braceDepth++;
								advanceAndAdd(TokenKind::CurlyOpen);
								continue;
							}
							parse();
						}
						continue;
					}
					if (getByte() == 'x') {
						advanceRaw();
						if (inBound() && isHexDigit(getByte())) advanceRaw();
						if (inBound() && isHexDigit(getByte())) advanceRaw();
						add(TokenKind::StringEscape);
						continue;
					}
					advanceAndAddRaw(TokenKind::StringEscape);
					continue;
				}
				add(TokenKind::Invalid);
				break;
			}
			if (getByte() == '\n') {
				if (numberOfQuote >= 3) {
					advanceRaw();
					add(TokenKind::StringText);
					continue;
				}
				add(TokenKind::Invalid);
				break;
			}
			if (getByte() == '\r') {
				advanceRaw();
				continue;
			}
			while (inBound() && !(getByte() == '"' || getByte() == '\\' || getByte() == '\n' || getByte() == '\r')) {
				advanceRaw();
			}
			add(TokenKind::StringText);
		}
	}

	wx::Byte getByte() {
		return source[index];
	}

	wx::Byte getNextByte(int count) {
		return source[index + count];
	}

	bool inBound() {
		return index < source.count();
	}

	bool isNextInBound(int count) {
		return index + count < source.count();
	}

	void advance() {
		if (getByte() == '\n') {
			column++;
			if (tokens.count() == 0 || tokens.getLast().kind != TokenKind::Newline) {
				add(TokenKind::Newline);
			}
			line++;
			column = 0;
		} else {
			column++;
		}
		index++;
	}

	void advanceRaw() {
		if (getByte() == '\n') {
			line++;
			column = 0;
		} else {
			column++;
		}
		index++;
	}

	void advanceAndAddRaw(TokenKind kind) {
		advanceRaw();
		add(kind);
	}

	void mark() {
		indexMarked = index;
		lineMarked = line;
		columnMarked = column;
	}

	bool isWhitespace(wx::Byte c) {
		return (c == ' ' || c == '\t' || c == '\r');
	}

	bool isSymbol(wx::Byte c) {
		return (
			(c >= 'a' && c <= 'z') ||
			(c >= 'A' && c <= 'Z') ||
			(c >= '0' && c <= '9') ||
			(c == '_')
		);
	}

	bool isDigit(wx::Byte c) {
		return (c >= '0' && c <= '9');
	}

	bool isHexDigit(wx::Byte c) {
		return (
			(c >= '0' && c <= '9') ||
			(c >= 'a' && c <= 'f') ||
			(c >= 'A' && c <= 'F')
		);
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

wx::List<Token> lex(wx::Span<wx::Byte> source) {
	Lexer lex;
	lex.setSource(source);
	while (lex.inBound()) {
		lex.parse();
	}
	return lex.tokens;
}

char const* enumCptr(TokenKind kind) {
	static char const* cstr[] = {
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

		"COUNT__",
	};
	return cstr[(int)kind];
}
