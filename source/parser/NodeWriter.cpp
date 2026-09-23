#include "parser/Node.hpp"
#include "parser/NodeWriter.hpp"
#include "parser/TypeWriter.hpp"
#include <cstdio>

struct NodeWriter {
	void print(wx::Ref<Node> const& node) {
		if (node == nullptr) {
			printf("null\n");
			return;
		}
		switch (node->kind) {
			case NodeKind::IntLiteral: {
				header(node);
				printf(" = %ld\n", cast<IntLiteral>(node)->value);
				break;
			}

			case NodeKind::ListLiteral: {
				auto literal = cast<ListLiteral>(node);
				begin(literal);
					list("items", literal->items);
				end();
				break;
			}

			case NodeKind::BinOp: {
				auto binOp = cast<BinOp>(node);
				begin(node);
					field("left", binOp->left);
					field("right", binOp->right);
				end();
				break;
			}

			case NodeKind::Unknown:
				header(node);
				printf("\n");
				break;
		}
	}

	void begin(wx::Ref<Node> const& node) {
		header(node);
		printf("\n");
		depth++;
	}

	void end() {
		depth--;
	}

	void list(char const* key, wx::List<wx::Ref<Node>> const& listNode) {
		for (int i = 0; i < listNode.count(); i++) {
			indent();
			printf("- ");
			print(listNode[i]);
		}
	}

	void header(wx::Ref<Node> const& node) {
		if (compact(node)) {
			printf(" ");
		} else {
			printf("\n");
			indent();
		}
		beginColor(0x8888FF'FF);
		printf("%s", enumCptr(node->kind));

		beginColor(0x888888'FF);
		Pos start = node->range.start;
		Pos end = node->range.end;
		printf(" %d,%d - %d,%d", start.line + 1, start.column + 1, end.line + 1, end.column + 1);
		endColor();

		printf(": ");
		beginColor(0x88FFFF'FF);
		printf("%s", typeToString(node->type).cptr());
		endColor();
	}

	void field(char const* key, wx::Ref<Node> const& node) {
		indent();
		printf("%s:", key);
		depth++;
		print(node);
		depth--;
	}

	void indent() {
		for (int i = 0; i < depth; i++) printf("  ");
	}

	void beginColor(wx::Uint32 color) {
		wx::Uint8 r = (color >> 24) & 0xFF;
		wx::Uint8 g = (color >> 16) & 0xFF;
		wx::Uint8 b = (color >> 8) & 0xFF;
		printf("\x1B[38;2;%d;%d;%dm", r, g, b);
	}

	void endColor() {
		printf("\x1B[0m");
	}

	template <typename T>
	T* cast(wx::Ref<Node> const& node) {
		return static_cast<T*>(node.ptr());
	}

	int depth = 0;

	bool compact(wx::Ref<Node> const& node) {
		switch (node->kind) {
			case NodeKind::Unknown:
			case NodeKind::IntLiteral:
				return true;
			default: return false;
		}
	}
};

void writeNode(wx::Ref<Node> const& node) {
	NodeWriter printer;
	printer.print(node);
}
