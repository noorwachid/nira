#pragma once

struct Pos {
	int line;
	int column;
};

struct Range {
	Pos start;
	Pos end;
};
