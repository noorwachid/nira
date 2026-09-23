#include "parser/Node.hpp"
#include "parser/NodeWriter.hpp"
#include "parser/TypeWriter.hpp"
#include <cstdio>

enum struct NodeWriterShape {
	Scalar,
	List,
	Table,
};

struct NodeWriter {
	wx::List<NodeWriterShape> stack;

	void print(wx::Ref<Node> const& node) {
		if (node == nullptr) {
			beginColor(0xFF5588'FF);
			printf(" null\n");
			endColor();
			return;
		}
		switch (node->kind) {
			case NodeKind::Source: {
				begin(node);
					list(cast<Source>(node)->body);
				end();
				break;
			}

			case NodeKind::ID: {
				header(node);
				printf(" = %s\n", cast<ID>(node)->symbol.cptr());
				break;
			}

			case NodeKind::IntLiteral: {
				header(node);
				printf(" = %ld\n", cast<IntLiteral>(node)->value);
				break;
			}

			case NodeKind::FloatLiteral: {
				header(node);
				printf(" = %g\n", cast<FloatLiteral>(node)->value);
				break;
			}

			case NodeKind::ListLiteral: {
				auto literal = cast<ListLiteral>(node);
				begin(literal);
				end();
				break;
			}

			case NodeKind::BinOp: {
				auto binOp = cast<BinOp>(node);
				begin(node);
					field("op", enumCptr(binOp->op));
					field("left", binOp->left);
					field("right", binOp->right);
				end();
				break;
			}

			case NodeKind::UnOp: {
				auto binOp = cast<UnOp>(node);
				begin(node);
					field("op", enumCptr(binOp->op));
					field("expr", binOp->expr);
				end();
				break;
			}

			case NodeKind::Decl: {
				auto decl = cast<Decl>(node);
				begin(node);
					field("symbol", decl->symbol);
					field("typeLiteral", decl->typeLiteral);
					field("value", decl->value);
				end();
				break;
			}

			case NodeKind::Assign: {
				auto assign = cast<Assign>(node);
				begin(node);
					field("target", assign->target);
					field("value", assign->value);
				end();
				break;
			}

			default: {
				header(node);
				printf("\n");
				break;
			}
		}
	}

	void begin(wx::Ref<Node> const& node) {
		header(node);
		printf("\n");
		stack.append(NodeWriterShape::Table);
	}

	void end() {
		stack.removeLast();
	}

	void list(wx::List<wx::Ref<Node>> const& listNode) {
		for (int i = 0; i < listNode.count(); i++) {
			indent();
			printf("- ");
			stack.append(NodeWriterShape::List);
			print(listNode[i]);
			stack.removeLast();
		}
	}

	void header(wx::Ref<Node> const& node) {
		if (!stack.isEmpty() && stack.getLast() == NodeWriterShape::List) {
		} else {
			if (compact(node)) {
				printf(" ");
			} else {
				printf("\n");
				indent();
			}
		}

		beginColor(0x8888FF'FF);
		printf("%s", enumCptr(node->kind));
		endColor();

		beginColor(0x888888'FF);
		Pos start = node->range.start;
		Pos end = node->range.end;
		printf(" %d,%d - %d,%d", start.line + 1, start.column + 1, end.line + 1, end.column + 1);
		endColor();

		wx::String type = typeToString(node->type);
		if (!type.isEmpty()) {
			printf(": ");
			beginColor(0x88FFFF'FF);
			printf("%s", type.cptr());
			endColor();
		}
	}

	void field(char const* key, wx::Ref<Node> const& node) {
		indent();
		printf("%s:", key);
		stack.append(NodeWriterShape::Scalar);
		print(node);
		stack.removeLast();
	}

	void field(char const* key, wx::String const& string) {
		indent();
		printf("%s: ", key);
		beginColor(0x00FF88'FF);
		printf("%s\n", string.cptr());
		endColor();
	}

	void indent() {
		for (int i = 0; i < stack.count(); i++) printf("  ");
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

	bool compact(wx::Ref<Node> const& node) {
		switch (node->kind) {
			case NodeKind::Unknown:
			case NodeKind::IntLiteral:
			case NodeKind::ID:
				return true;
			default: return false;
		}
	}
};

void writeNode(wx::Ref<Node> const& node) {
	NodeWriter printer;
	printer.print(node);
}
