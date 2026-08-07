#include "Parser/Pos.h"
#include "Wx/Numeric.h"
#include "Wx/Span.h"
#include "Wx/List.h"

enum struct TokenKind {
	Invalid,

	Byte,
	ByteEscape,
	Int,
	Float,
	Symbol,

	StringQuote,
	StringText,
	StringEscape,
	StringInterpOpen,
	StringInterpClose,
	StringQuoteEmpty,

	Plus,
	Minus,
	Asterisk,
	Slash,
	Percent,

	PlusPlus,
	MinusMinus,

	AddSelf,
	SubstractSelf,
	MultiplySelf,
	DivideSelf,
	ModuloSelf,

	Newline,
	Dot,
	DotDotDot,
	DotDotLess,
	Comma,
	Colon,
	Semicolon,
	ExclMark,
	QuestMark,

	Assign,

	Equal,
	NotEqual,
	Less,
	LessEqual,
	Greater,
	GreaterEqual,

	Tilde,
	Pipe,
	Caret,
	Ampersand,
	ShiftLeft,
	ShiftRight,

	LogicOr,
	LogicAnd,

	Arrow,

	ParenOpen,
	ParenClose,
	SquareOpen,
	SquareClose,
	CurlyOpen,
	CurlyClose,
	AngleOpen,
	AngleClose,

	COUNT__,
};

struct Token {
	TokenKind kind;
	Range range;
	Span<Byte> content;
};

List<Token> Lex(Span<Byte> content);

char const* EnumCPtr(TokenKind kind);
