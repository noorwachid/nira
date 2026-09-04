#include "parser/Pos.hpp"
#include "wx/core/Numeric.hpp"
#include "wx/core/Span.hpp"
#include "wx/core/List.hpp"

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
	wx::Span<wx::Byte> content;
};

wx::List<Token> lex(wx::Span<wx::Byte> content);

char const* enumCptr(TokenKind kind);
