#include "File.h"
#include "Parser/Lexer.h"
#include "Wx/String.h"
#include <cstdio>

void Build(String const& path) {
	List<Byte> content = ReadFile(path);
	List<Token> tokens = Lex(content.ToSpan());
	for (int i = 0; i < tokens.Count(); i++) {
		Token const& token = tokens[i];
		printf("- %s: '%.*s'\n", EnumCPtr(token.kind), token.content.Count(), token.content.Ptr());
	}
}

int main(int argc, char** argv) {
	String path;
	for (int i = 1; i < argc; i++) {
		path = argv[i];
	}

	Build(path);

	return 0;
}
