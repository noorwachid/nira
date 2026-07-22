#include "Parser/Pos.h"
#include "Wx/Numeric.h"
#include "Wx/Span.h"
#include "Wx/List.h"

enum TokenKind {
	TokenKind_Invalid,

	TokenKind_Byte,
	TokenKind_ByteEscape,
	TokenKind_Int,
	TokenKind_Float,
	TokenKind_Symbol,

	TokenKind_StringQuote,
	TokenKind_StringText,
	TokenKind_StringEscape,
	TokenKind_StringInterpOpen,
	TokenKind_StringInterpClose,
	TokenKind_StringQuoteEmpty,

	TokenKind_Plus,
	TokenKind_Minus,
	TokenKind_Asterisk,
	TokenKind_Slash,
	TokenKind_Percent,

	TokenKind_PlusPlus,
	TokenKind_MinusMinus,

	TokenKind_AddSelf,
	TokenKind_SubstractSelf,
	TokenKind_MultiplySelf,
	TokenKind_DivideSelf,
	TokenKind_ModuloSelf,

	TokenKind_Newline,
	TokenKind_Dot,
	TokenKind_DotDotDot,
	TokenKind_DotDotLess,
	TokenKind_Comma,
	TokenKind_Colon,
	TokenKind_Semicolon,
	TokenKind_ExclMark,
	TokenKind_QuestMark,

	TokenKind_Assign,

	TokenKind_Equal,
	TokenKind_NotEqual,
	TokenKind_Less,
	TokenKind_LessEqual,
	TokenKind_Greater,
	TokenKind_GreaterEqual,

	TokenKind_Tilde,
	TokenKind_Pipe,
	TokenKind_Caret,
	TokenKind_Ampersand,
	TokenKind_ShiftLeft,
	TokenKind_ShiftRight,

	TokenKind_LogicOr,
	TokenKind_LogicAnd,

	TokenKind_Arrow,

	TokenKind_ParenOpen,
	TokenKind_ParenClose,
	TokenKind_SquareOpen,
	TokenKind_SquareClose,
	TokenKind_CurlyOpen,
	TokenKind_CurlyClose,
	TokenKind_AngleOpen,
	TokenKind_AngleClose,

	TokenKind_COUNT,
};

struct Token {
	TokenKind kind;
	Range range;
	Span<Byte> content;
};

List<Token> lex(Span<Byte> content);

char const* enum_c(TokenKind kind);
