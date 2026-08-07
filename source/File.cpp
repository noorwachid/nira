#include "File.h"
#include <cstdio>

List<Byte> ReadFile(String const& path) {
	if (path.IsEmpty()) {
		printf("missing path\n");
		return {};
	}

	FILE* file = fopen(path.CPtr(), "r");
	if (file == nullptr) {
		printf("cannot open %s\n", path.CPtr());
		return {};
	}

	fseek(file, 0, SEEK_END);
	int fileSize = ftell(file);
	fseek(file, 0, SEEK_SET);

	List<Byte> content;
	content.Reserve(fileSize);
	for (int i = 0; i < fileSize; i++) content.Append(0);

	fread(content.Ptr(), sizeof(Byte), fileSize, file);
	fclose(file);
	return content;
}

