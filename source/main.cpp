#include "parser/lexer.h"
#include "wx/string.h"
#include <cstdio>

int main(int argc, char** argv) {
	String content = "123 msg";

	Array<Token> tokens = parse(StringSpan(content.count(), content.ptr()));
	for (int i = 0; i < tokens.count(); i++) {
		Token const& token = tokens[i];
		printf("- %d: '%.*s'\n", token.kind, token.content.count(), token.content.ptr());
	}

	return 0;
}
