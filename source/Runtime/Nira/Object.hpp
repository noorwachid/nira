#pragma once

namespace Nira {
	struct Object {
		int r_counter;

		void r_init() {
			r_counter = 1;
		}
		void r_addRef() {
			r_counter++;
		}
		int r_removeRef() {
			return r_counter--;
		}
	};
};
