#include "File.hpp"
#include <cstdio>

wx::List<wx::Byte> readFile(wx::String const& path) {
	if (path.isEmpty()) {
		printf("missing path\n");
		return {};
	}

	FILE* file = fopen(path.cptr(), "r");
	if (file == nullptr) {
		printf("cannot open %s\n", path.cptr());
		return {};
	}

	fseek(file, 0, SEEK_END);
	int fileSize = ftell(file);
	fseek(file, 0, SEEK_SET);

	wx::List<wx::Byte> content;
	content.reserve(fileSize);
	for (int i = 0; i < fileSize; i++) content.append(0);

	fread(content.ptr(), sizeof(wx::Byte), fileSize, file);
	fclose(file);
	return content;
}

