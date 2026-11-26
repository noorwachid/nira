#include "File.hpp"
#include <cstdio>
#include <dirent.h>
#include <sys/stat.h>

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

bool isDirectory(wx::String const& path) {
	if (path.isEmpty()) return false;
	struct stat st;
	if (stat(path.cptr(), &st) != 0) return false;
	return S_ISDIR(st.st_mode);
}

wx::String stripTrailingSlashes(wx::String const& path) {
	int end = path.count();
	while (end > 1 && (path[end - 1] == '/' || path[end - 1] == '\\')) {
		end--;
	}
	if (end == path.count()) return path;
	return wx::String(end, path.ptr());
}

wx::String getParentDirectory(wx::String const& path) {
	wx::String clean = stripTrailingSlashes(path);
	int lastSlash = -1;
	for (int i = clean.count() - 1; i >= 0; i--) {
		if (clean[i] == '/' || clean[i] == '\\') {
			lastSlash = i;
			break;
		}
	}
	if (lastSlash < 0) {
		return ".";
	}
	if (lastSlash == 0) {
		return "/";
	}
	return wx::String(lastSlash, clean.ptr());
}

wx::List<wx::String> listNiraFilesInDir(wx::String const& dirPath) {
	wx::List<wx::String> files;
	wx::String cleanDir = stripTrailingSlashes(dirPath);
	DIR* dir = opendir(cleanDir.cptr());
	if (dir == nullptr) return files;

	struct dirent* ent;
	while ((ent = readdir(dir)) != nullptr) {
		wx::String fileName(ent->d_name);
		if (!fileName.endsWith(".nira")) continue;

		wx::String fullFile = cleanDir;
		if (!cleanDir.endsWith("/") && !cleanDir.endsWith("\\")) {
			fullFile.append("/");
		}
		fullFile.append(fileName);
		if (!isDirectory(fullFile)) {
			files.append(fullFile);
		}
	}
	closedir(dir);

	// Deterministic lexicographical sort
	for (int i = 0; i < files.count(); i++) {
		for (int j = i + 1; j < files.count(); j++) {
			if (files[j].compare(files[i]) < 0) {
				wx::String tmp = files[i];
				files[i] = files[j];
				files[j] = tmp;
			}
		}
	}
	return files;
}
