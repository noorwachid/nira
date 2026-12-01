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

			case NodeKind::Block: {
				begin(node);
					list(cast<Block>(node)->body);
				end();
				break;
			}

			case NodeKind::Import: {
				auto imp = cast<Import>(node);
				wx::String joined;
				for (int i = 0; i < imp->path.count(); i++) {
					if (i > 0) joined.append(".");
					joined.append(imp->path[i]);
				}
				begin(node);
					field("path", joined);
				end();
				break;
			}

			case NodeKind::NullLiteral: {
				header(node);
				printf(" = null\n");
				break;
			}

			case NodeKind::BoolLiteral: {
				header(node);
				printf(" = %s\n", cast<BoolLiteral>(node)->value ? "true" : "false");
				break;
			}

			case NodeKind::ByteLiteral: {
				header(node);
				printf(" = '");
				printEscapedByte(cast<ByteLiteral>(node)->value);
				printf("'\n");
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

			case NodeKind::StringLiteral: {
				header(node);
				printf(" = ");
				beginColor(0x00FF88'FF);
				printf("\"");
				printEscapedString(cast<StringLiteral>(node)->value);
				printf("\"");
				endColor();
				printf("\n");
				break;
			}

			case NodeKind::StringInterp: {
				auto interp = cast<StringInterp>(node);
				begin(node);
					field("parts", interp->parts);
				end();
				break;
			}

			case NodeKind::ListLiteral: {
				auto literal = cast<ListLiteral>(node);
				begin(node);
					field("items", literal->items);
				end();
				break;
			}

			case NodeKind::HashTableLiteral: {
				auto ht = cast<HashTableLiteral>(node);
				begin(node);
					indent();
					printf("entries:");
					if (ht->entries.isEmpty()) {
						printf(" []\n");
					} else {
						printf("\n");
						for (int i = 0; i < ht->entries.count(); i++) {
							indent();
							printf("- \n");
							stack.append(NodeWriterShape::Table);
								field("key", ht->entries[i].key);
								field("value", ht->entries[i].value);
							stack.removeLast();
						}
					}
				end();
				break;
			}

			case NodeKind::TupleLiteral: {
				auto tuple = cast<TupleLiteral>(node);
				begin(node);
					indent();
					printf("entries:");
					if (tuple->entries.isEmpty()) {
						printf(" []\n");
					} else {
						printf("\n");
						for (int i = 0; i < tuple->entries.count(); i++) {
							indent();
							printf("- \n");
							stack.append(NodeWriterShape::Table);
								if (!tuple->entries[i].name.isEmpty()) {
									field("name", tuple->entries[i].name);
								}
								field("value", tuple->entries[i].value);
							stack.removeLast();
						}
					}
				end();
				break;
			}

			case NodeKind::ParenExpr: {
				auto paren = cast<ParenExpr>(node);
				begin(node);
					field("expr", paren->expr);
				end();
				break;
			}

			case NodeKind::ClosureLiteral: {
				auto closure = cast<ClosureLiteral>(node);
				begin(node);
					indent();
					printf("params:");
					if (closure->params.isEmpty()) {
						printf(" []\n");
					} else {
						printf("\n");
						for (int i = 0; i < closure->params.count(); i++) {
							indent();
							printf("- \n");
							stack.append(NodeWriterShape::Table);
								field("name", closure->params[i].name);
								if (closure->params[i].typeLiteral != nullptr) {
									field("typeLiteral", closure->params[i].typeLiteral);
								}
							stack.removeLast();
						}
					}
					if (closure->returnType != nullptr) {
						field("returnType", closure->returnType);
					}
					field("body", closure->body);
				end();
				break;
			}

			case NodeKind::TypeLiteral: {
				header(node);
				printf("\n");
				break;
			}

			case NodeKind::ID: {
				header(node);
				printf(" = %s\n", cast<ID>(node)->symbol.cptr());
				break;
			}

			case NodeKind::ImplicitMember: {
				header(node);
				printf(" = .%s\n", cast<ImplicitMember>(node)->symbol.cptr());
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
				auto unOp = cast<UnOp>(node);
				begin(node);
					field("op", enumCptr(unOp->op));
					field("expr", unOp->expr);
				end();
				break;
			}

			case NodeKind::TypeCheck: {
				auto tc = cast<TypeCheck>(node);
				begin(node);
					field("expr", tc->expr);
					field("typeLiteral", tc->typeLiteral);
				end();
				break;
			}

			case NodeKind::TypeCast: {
				auto tc = cast<TypeCast>(node);
				begin(node);
					field("expr", tc->expr);
					field("typeLiteral", tc->typeLiteral);
				end();
				break;
			}

			case NodeKind::MemberAccess: {
				auto ma = cast<MemberAccess>(node);
				begin(node);
					field("target", ma->target);
					field("member", ma->member);
				end();
				break;
			}

			case NodeKind::GenericArgs: {
				auto ga = cast<GenericArgs>(node);
				begin(node);
					field("target", ga->target);
					field("args", ga->args);
				end();
				break;
			}

			case NodeKind::Call: {
				auto call = cast<Call>(node);
				begin(node);
					field("callee", call->callee);
					field("args", call->args);
				end();
				break;
			}

			case NodeKind::Subscript: {
				auto sub = cast<Subscript>(node);
				begin(node);
					field("target", sub->target);
					field("index", sub->index);
				end();
				break;
			}

			case NodeKind::ErrorPropagate: {
				auto ep = cast<ErrorPropagate>(node);
				begin(node);
					field("expr", ep->expr);
				end();
				break;
			}

			case NodeKind::ErrorOr: {
				auto eo = cast<ErrorOr>(node);
				begin(node);
					field("expr", eo->expr);
					field("handler", eo->handler);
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

			case NodeKind::AssignSelf: {
				auto assign = cast<AssignSelf>(node);
				begin(node);
					field("op", enumCptr(assign->op));
					field("target", assign->target);
					field("value", assign->value);
				end();
				break;
			}

			case NodeKind::Return: {
				auto ret = cast<Return>(node);
				begin(node);
					field("value", ret->value);
				end();
				break;
			}

			case NodeKind::Break: {
				auto brk = cast<Break>(node);
				begin(node);
					field("depth", brk->depth);
				end();
				break;
			}

			case NodeKind::Continue: {
				auto cont = cast<Continue>(node);
				begin(node);
					field("depth", cont->depth);
				end();
				break;
			}

			case NodeKind::If: {
				auto ifNode = cast<If>(node);
				begin(node);
					field("condition", ifNode->condition);
					field("thenBranch", ifNode->thenBranch);
					field("elseBranch", ifNode->elseBranch);
				end();
				break;
			}

			case NodeKind::Switch: {
				auto sw = cast<Switch>(node);
				begin(node);
					field("target", sw->target);
					indent();
					printf("cases:");
					if (sw->cases.isEmpty()) {
						printf(" []\n");
					} else {
						printf("\n");
						for (int i = 0; i < sw->cases.count(); i++) {
							indent();
							printf("- \n");
							stack.append(NodeWriterShape::Table);
								field("patterns", sw->cases[i].patterns);
								field("body", sw->cases[i].body);
							stack.removeLast();
						}
					}
				end();
				break;
			}

			case NodeKind::While: {
				auto wh = cast<While>(node);
				begin(node);
					field("condition", wh->condition);
					field("body", wh->body);
				end();
				break;
			}

			case NodeKind::For: {
				auto fr = cast<For>(node);
				begin(node);
					field("varName", fr->varName);
					field("iterable", fr->iterable);
					field("body", fr->body);
				end();
				break;
			}

			case NodeKind::FuncDecl: {
				auto fn = cast<FuncDecl>(node);
				begin(node);
					field("name", fn->name);
					if (!fn->typeParams.isEmpty()) {
						field("typeParams", fn->typeParams);
					}
					if (fn->isOpen) field("isOpen", fn->isOpen);
					if (fn->isOverride) field("isOverride", fn->isOverride);
					fieldParams("params", fn->params);
					field("returnType", fn->returnType);
					if (fn->canThrow) field("canThrow", fn->canThrow);
					field("body", fn->body);
				end();
				break;
			}

			case NodeKind::CreateDecl: {
				auto cr = cast<CreateDecl>(node);
				begin(node);
					fieldParams("params", cr->params);
					if (cr->canThrow) field("canThrow", cr->canThrow);
					field("body", cr->body);
				end();
				break;
			}

			case NodeKind::DestroyDecl: {
				auto ds = cast<DestroyDecl>(node);
				begin(node);
					field("body", ds->body);
				end();
				break;
			}

			case NodeKind::PropertyDecl: {
				auto prop = cast<PropertyDecl>(node);
				begin(node);
					field("symbol", prop->symbol);
					field("typeLiteral", prop->typeLiteral);
					if (prop->hasGetter) {
						if (prop->getterCanThrow) field("getterCanThrow", prop->getterCanThrow);
						field("getterBody", prop->getterBody);
					}
					if (prop->hasSetter) {
						if (prop->setterCanThrow) field("setterCanThrow", prop->setterCanThrow);
						field("setterBody", prop->setterBody);
					}
				end();
				break;
			}

			case NodeKind::StructDecl: {
				auto st = cast<StructDecl>(node);
				begin(node);
					field("name", st->name);
					if (!st->typeParams.isEmpty()) {
						field("typeParams", st->typeParams);
					}
					field("members", st->members);
				end();
				break;
			}

			case NodeKind::UnionDecl: {
				auto un = cast<UnionDecl>(node);
				begin(node);
					field("name", un->name);
					field("members", un->members);
				end();
				break;
			}

			case NodeKind::ClassDecl: {
				auto cl = cast<ClassDecl>(node);
				begin(node);
					field("name", cl->name);
					if (!cl->typeParams.isEmpty()) {
						field("typeParams", cl->typeParams);
					}
					if (cl->isOpen) field("isOpen", cl->isOpen);
					if (cl->baseType != nullptr) {
						field("baseType", cl->baseType);
					}
					field("members", cl->members);
				end();
				break;
			}

			case NodeKind::EnumDecl: {
				auto en = cast<EnumDecl>(node);
				begin(node);
					field("name", en->name);
					indent();
					printf("members:");
					if (en->members.isEmpty()) {
						printf(" []\n");
					} else {
						printf("\n");
						for (int i = 0; i < en->members.count(); i++) {
							indent();
							printf("- \n");
							stack.append(NodeWriterShape::Table);
								field("name", en->members[i].name);
								if (en->members[i].value != nullptr) {
									field("value", en->members[i].value);
								}
							stack.removeLast();
						}
					}
				end();
				break;
			}

			case NodeKind::TypeAliasDecl: {
				auto ta = cast<TypeAliasDecl>(node);
				begin(node);
					field("name", ta->name);
					if (!ta->typeParams.isEmpty()) {
						field("typeParams", ta->typeParams);
					}
					field("typeLiteral", ta->typeLiteral);
				end();
				break;
			}

			case NodeKind::ForeignDecl: {
				auto fg = cast<ForeignDecl>(node);
				begin(node);
					field("abi", fg->abi);
					field("body", fg->body);
				end();
				break;
			}

			case NodeKind::RefAdd: {
				auto ra = cast<RefAdd>(node);
				begin(node);
					field("expr", ra->expr);
				end();
				break;
			}

			case NodeKind::RefRemove: {
				auto rr = cast<RefRemove>(node);
				begin(node);
					field("expr", rr->expr);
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

	void field(char const* key, char const* cstr) {
		field(key, wx::String(cstr));
	}

	void field(char const* key, bool value) {
		indent();
		printf("%s: ", key);
		beginColor(0xFFAA55'FF);
		printf("%s\n", value ? "true" : "false");
		endColor();
	}

	void field(char const* key, wx::List<wx::Ref<Node>> const& nodes) {
		indent();
		printf("%s:", key);
		if (nodes.isEmpty()) {
			printf(" []\n");
			return;
		}
		printf("\n");
		list(nodes);
	}

	void field(char const* key, wx::List<wx::Ref<TypeLiteral>> const& types) {
		indent();
		printf("%s:", key);
		if (types.isEmpty()) {
			printf(" []\n");
			return;
		}
		printf("\n");
		for (int i = 0; i < types.count(); i++) {
			indent();
			printf("- ");
			stack.append(NodeWriterShape::List);
			print(types[i]);
			stack.removeLast();
		}
	}

	void field(char const* key, wx::List<wx::String> const& items) {
		indent();
		printf("%s: [", key);
		for (int i = 0; i < items.count(); i++) {
			if (i > 0) printf(", ");
			beginColor(0x00FF88'FF);
			printf("%s", items[i].cptr());
			endColor();
		}
		printf("]\n");
	}

	void fieldParams(char const* key, wx::List<FuncParam> const& params) {
		indent();
		printf("%s:", key);
		if (params.isEmpty()) {
			printf(" []\n");
			return;
		}
		printf("\n");
		for (int i = 0; i < params.count(); i++) {
			indent();
			printf("- \n");
			stack.append(NodeWriterShape::Table);
				field("name", params[i].name);
				field("typeLiteral", params[i].typeLiteral);
				if (params[i].defaultValue != nullptr) {
					field("defaultValue", params[i].defaultValue);
				}
			stack.removeLast();
		}
	}

	void printEscapedByte(wx::Byte b) {
		switch (b) {
			case '\n': printf("\\n"); break;
			case '\r': printf("\\r"); break;
			case '\t': printf("\\t"); break;
			case '\\': printf("\\\\"); break;
			case '\'': printf("\\'"); break;
			case '\0': printf("\\0"); break;
			default:
				if (b >= 32 && b < 127) {
					printf("%c", (char)b);
				} else {
					printf("\\x%02X", (unsigned)b);
				}
				break;
		}
	}

	void printEscapedString(wx::String const& s) {
		for (int i = 0; i < s.count(); i++) {
			wx::Byte b = s[i];
			switch (b) {
				case '\n': printf("\\n"); break;
				case '\r': printf("\\r"); break;
				case '\t': printf("\\t"); break;
				case '\\': printf("\\\\"); break;
				case '"': printf("\\\""); break;
				case '\0': printf("\\0"); break;
				default:
					if (b >= 32 && b < 127) {
						printf("%c", (char)b);
					} else {
						printf("\\x%02X", (unsigned)b);
					}
					break;
			}
		}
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
			case NodeKind::NullLiteral:
			case NodeKind::BoolLiteral:
			case NodeKind::ByteLiteral:
			case NodeKind::IntLiteral:
			case NodeKind::FloatLiteral:
			case NodeKind::StringLiteral:
			case NodeKind::TypeLiteral:
			case NodeKind::ID:
			case NodeKind::ImplicitMember:
				return true;
			default: return false;
		}
	}
};

void writeNode(wx::Ref<Node> const& node) {
	NodeWriter printer;
	printer.print(node);
}
