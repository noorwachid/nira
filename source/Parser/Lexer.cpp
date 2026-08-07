#include "Parser/Lexer.h"

struct Lexer {
	List<Token> tokens;
	int index;
	int indexMarked;

	int line;
	int lineMarked;
	int column;
	int columnMarked;

	Span<Byte> source;

	void SetSource(Span<Byte> s) {
		source = s;
		index = 0;
		line = 0;
		column = 0;
		Mark();
	}

	void Parse() {
		switch (GetByte()) {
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
				ParseSymbol();
				break;

			case '0': case '1': case '2': case '3': case '4':
			case '5': case '6': case '7': case '8': case '9':
				Mark();
				ParseInt();
				break;

			case '\'':
				ParseByte();
				break;

			case '"':
				ParseString();
				break;

			case '+':
				Mark();
				Advance();
				if (InBound()) {
					if (GetByte() == '+') {
						AdvanceAndAdd(TokenKind::PlusPlus);
						break;
					}
					if (GetByte() == '=') {
						AdvanceAndAdd(TokenKind::AddSelf);
						break;
					}
				}
				Add(TokenKind::Plus);
				break;
			case '-':
				Mark();
				Advance();
				if (InBound()) {
					if (IsDigit(GetByte())) {
						ParseInt();
						break;
					}
					if (GetByte() == '-') {
						AdvanceAndAdd(TokenKind::MinusMinus);
						break;
					}
					if (GetByte() == '>') {
						AdvanceAndAdd(TokenKind::Arrow);
						break;
					}
					if (GetByte() == '=') {
						AdvanceAndAdd(TokenKind::SubstractSelf);
						break;
					}
				}
				Add(TokenKind::Minus);
				break;
			case '*':
				Mark();
				Advance();
				if (InBound() && GetByte() == '=') {
					AdvanceAndAdd(TokenKind::MultiplySelf);
					break;
				}
				Add(TokenKind::Asterisk);
				break;
			case '/':
				Mark();
				Advance();
				if (InBound() && GetByte() == '=') {
					AdvanceAndAdd(TokenKind::MultiplySelf);
					break;
				}
				Add(TokenKind::Slash);
				break;
			case '%':
				Mark();
				Advance();
				if (InBound() && GetByte() == '=') {
					AdvanceAndAdd(TokenKind::ModuloSelf);
					break;
				}
				Add(TokenKind::Percent);
				break;

			case '|':
				Mark();
				Advance();
				if (InBound() && GetByte() == '|') {
					AdvanceAndAdd(TokenKind::LogicOr);
					break;
				}
				Add(TokenKind::Pipe);
				break;
			case '&':
				Mark();
				Advance();
				if (InBound() && GetByte() == '&') {
					AdvanceAndAdd(TokenKind::LogicAnd);
					break;
				}
				Add(TokenKind::Ampersand);
				break;
			case '^':
				Mark();
				AdvanceAndAdd(TokenKind::Caret);
				break;
			case '~':
				Mark();
				AdvanceAndAdd(TokenKind::Tilde);
				break;

			case '<':
				Mark();
				Advance();
				if (InBound()) {
					if (GetByte() == '<') {
						AdvanceAndAdd(TokenKind::ShiftLeft);
						break;
					}
					if (GetByte() == '=') {
						AdvanceAndAdd(TokenKind::LessEqual);
						break;
					}
				}
				Add(TokenKind::Less);
				break;

			case '>':
				Mark();
				Advance();
				if (InBound()) {
					if (GetByte() == '>') {
						AdvanceAndAdd(TokenKind::ShiftRight);
						break;
					}
					if (GetByte() == '=') {
						AdvanceAndAdd(TokenKind::GreaterEqual);
						break;
					}
				}
				Add(TokenKind::Greater);
				break;

			case '=':
				Mark();
				Advance();
				if (InBound() && GetByte() == '=') {
					AdvanceAndAdd(TokenKind::Equal);
					break;
				}
				Add(TokenKind::Assign);
				break;
			case '!':
				Mark();
				Advance();
				if (InBound() && GetByte() == '=') {
					AdvanceAndAdd(TokenKind::NotEqual);
					break;
				}
				Add(TokenKind::ExclMark);
				break;
			case '?':
				Mark();
				AdvanceAndAdd(TokenKind::QuestMark);
				break;
			case '.':
				Mark();
				Advance();
				if (InBound() && GetByte() == '.') {
					Advance();
					if (InBound()) {
						if (GetByte() == '.') {
							AdvanceAndAdd(TokenKind::DotDotDot);
							break;
						}
						if (GetByte() == '<') {
							AdvanceAndAdd(TokenKind::DotDotLess);
							break;
						}
					}
					// TODO: invalid syntax `..`
				}
				Add(TokenKind::Dot);
				break;
			case ',':
				Mark();
				AdvanceAndAdd(TokenKind::Comma);
				break;

			case ':':
				Mark();
				AdvanceAndAdd(TokenKind::Colon);
				break;
			case ';':
				Mark();
				AdvanceAndAdd(TokenKind::Semicolon);
				break;

			case '(':
				Mark();
				AdvanceAndAdd(TokenKind::ParenOpen);
				break;
			case ')':
				Mark();
				AdvanceAndAdd(TokenKind::ParenClose);
				break;
			case '[':
				Mark();
				AdvanceAndAdd(TokenKind::SquareOpen);
				break;
			case ']':
				Mark();
				AdvanceAndAdd(TokenKind::SquareClose);
				break;
			case '{':
				Mark();
				AdvanceAndAdd(TokenKind::CurlyOpen);
				break;
			case '}':
				Mark();
				AdvanceAndAdd(TokenKind::CurlyClose);
				break;
			
			case '#':
				Advance();
				while (InBound() && GetByte() != '\n') {
					Advance();
				}
				break;

			case '\r':
			case '\n':
				Mark();
				while (InBound() && (GetByte() == '\n' || GetByte() == '\r')) {
					Advance();
				}
				break;

			default:
				Advance();
				break;
		}
	}

	void ParseSymbol() {
		Mark();
		while (InBound() && IsSymbol(GetByte())) {
			Advance();
		}
		Add(TokenKind::Symbol);
		if (InBound() && GetByte() == '<') {
			ParseGeneric();
		}
	}

	void ParseGeneric() {
		Mark();
		AdvanceAndAdd(TokenKind::AngleOpen);
		while (InBound()) {
			Mark();
			if (GetByte() == '>') {
				AdvanceAndAdd(TokenKind::AngleClose);
				break;
			}
			Parse();
		}
	}

	void ParseInt() {
		while (InBound() && (IsDigit(GetByte()) || GetByte() == '\'')) {
			Advance();
		}
		if (InBound() && GetByte() == '.') {
			Advance();
			while (InBound() && (IsDigit(GetByte()) || GetByte() == '\'')) {
				Advance();
			}
			Add(TokenKind::Float);
			return;
		}
		Add(TokenKind::Int);
	}

	void ParseByte() {
		Mark();
		Advance();
		if (!InBound()) {
			return;
		}
		Byte b = GetByte();
		if (b > 31 && b < 127 && b != '\\') {
			Advance();
			if (InBound()) {
				if (GetByte() == '\'') {
					AdvanceAndAdd(TokenKind::Byte);
					return;
				}
			}
			Add(TokenKind::Invalid);
		} else if (b == '\\') {
			Advance();
			if (InBound()) {
				if (GetByte() == '\'' || 
					GetByte() == '\\' ||
					GetByte() == 'n' ||
					GetByte() == 'r' ||
					GetByte() == 't') {
					Advance();
					if (InBound()) {
						if (GetByte() == '\'') {
							AdvanceAndAdd(TokenKind::ByteEscape);
							return;
						}
					}
					return;
				}
			}
			Add(TokenKind::Invalid);
		} else {
			Add(TokenKind::Invalid);
		}
	}

	void ParseString() {
		Mark();
		int numberOfQuote = 0;
		while (InBound() && GetByte() == '"') {
			Advance();
			numberOfQuote++;
		}
		if (numberOfQuote == 2) {
			Add(TokenKind::StringQuoteEmpty);
			return;
		}
		Add(TokenKind::StringQuote);

		while (InBound()) {
			Mark();
			int numberOfClosingQuote = 0;
			if (GetByte() == '"') {
				while (InBound() && GetByte() == '"') {
					numberOfClosingQuote++;
					Advance();
					if (numberOfQuote == numberOfClosingQuote) {
						break;
					}
				}
				if (numberOfQuote == numberOfClosingQuote) {
					Add(TokenKind::StringQuote);
				} else {
					Add(TokenKind::StringText);
				}
				break;
			}
			if (GetByte() == '\\') {
				Advance();
				if (InBound()) {
					if (GetByte() == '{') {
						AdvanceAndAdd(TokenKind::StringInterpOpen);
						while (InBound()) {
							Mark();
							if (GetByte() == '}') {
								AdvanceAndAdd(TokenKind::StringInterpClose);
								break;
							}
							Parse();
						}
						continue;
					}

					AdvanceAndAdd(TokenKind::StringEscape);
					continue;
				}
				AdvanceAndAdd(TokenKind::Invalid);
				continue;
			}
			if (GetByte() == '\n') {
				Advance();
				continue;
			}
			while (InBound() && !(GetByte() == '"' || GetByte() == '\\' || GetByte() == '\n')) {
				Advance();
			}
			Add(TokenKind::StringText);
		}
	}

	Byte GetByte() {
		return source[index];
	}

	Byte GetNextByte(int count) {
		return source[index + count];
	}

	bool InBound() {
		return index < source.Count();
	}

	bool IsNextInBound(int count) {
		return index + count < source.Count();
	}

	void Advance() {
		if (GetByte() == '\n') {
			column++;
			if (tokens.Count() == 0 || tokens.GetLast().kind != TokenKind::Newline) {
				Add(TokenKind::Newline);
			}
			line++;
			column = 0;
		} else {
			column++;
		}
		index++;
	}

	void Mark() {
		indexMarked = index;
		lineMarked = line;
		columnMarked = column;
	}

	bool IsWhitespace(Byte c) {
		return (c == ' ' || c == '\t' || c == '\r');
	}

	bool IsSymbol(Byte c) {
		return (
			(c >= 'a' && c <= 'z') ||
			(c >= 'A' && c <= 'Z') ||
			(c >= '0' && c <= '9') ||
			(c == '_')
		);
	}

	bool IsDigit(Byte c) {
		return (c >= '0' && c <= '9');
	}

	void AdvanceAndAdd(TokenKind kind) {
		Advance();
		Add(kind);
	}

	void Add(TokenKind kind) {
		Token token;
		token.kind = kind;
		token.range.start.line = lineMarked;
		token.range.start.column = columnMarked;
		token.range.end.line = line;
		token.range.end.column = column - 1;
		token.content = source.Slice(indexMarked, index - indexMarked);
		tokens.Append(token);
	}
};

List<Token> Lex(Span<Byte> source) {
	Lexer lex;
	lex.SetSource(source);
	while (lex.InBound()) {
		lex.Parse();
	}
	return lex.tokens;
}

char const* EnumCPtr(TokenKind kind) {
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
