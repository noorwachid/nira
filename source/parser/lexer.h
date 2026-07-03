#include "wx/stringspan.h"
#include "wx/array.h"

enum TokenKind {
	TokenKind_int,
	TokenKind_symbol,
};

struct Token {
	TokenKind kind;
	StringSpan content;
};

Array<Token> parse(StringSpan content);
