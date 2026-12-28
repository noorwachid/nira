# Package WK

`package.wk` is placed at the root of your project to configure Nira's local build system without passing compiler flags manually. It uses the [WK](WK.md) format and is strictly local-first (no network fetching; dependencies are resolved from local/vendored repositories).

## Folder Structure

```text
source/
  EntryPoint.nira
test/
  BasicTest.nira
vendor/
  json/
    source/
      Composer.nira
      Parser.nira
    package.wk
package.wk
```

## Schema (`package.wk`)

- `id` (`String`, required): Unique package identifier.
  - For `"library"` packages, `id` becomes the root module prefix (e.g. `id: "Json"` exposes `vendor/json/source/*.nira` as `import Json`, and `vendor/json/source/Sub/*.nira` as `import Json.Sub`).
- `type` (`String`, required): `"exec"` or `"library"`.
- `symbol` (`String`, optional): Overrides the default output binary or library name. Defaults to the kebab-case form of `id` for executables (e.g. `"JsonMinifier"` → `"json-minifier"`), or `nr-` prefixed kebab-case for libraries (e.g. `"Json"` → `"nr-json"`, producing `libnr-json.so` / `libnr-json.a`). Setting `symbol: "abc"` on a library produces `libabc.so` / `libabc.a`.
- `sources` (`[String]`, optional):
  - For `"exec"`: entry `.nira` file(s). Defaults to `["source/EntryPoint.nira"]`.
  - For `"library"`: source folder(s) containing `.nira` modules. Defaults to `["source"]`.
- `tests` (`[String]`, optional): Folders or `.nira` test files executed by `nira test`. Defaults to `["test"]` when present.
- `dependencies` (`[String]`, optional): List of package `id`s this package depends on.
- `repositories` (`[String]`, optional): Local directories traversed to locate packages listed in `dependencies`. Defaults to `["vendor"]`.
  - Resolution order: CLI `--repository` flags first, then `repositories` in `package.wk`.
- `c` (`Tuple`, optional): Native C interop settings (propagated transitively from library dependencies to executables):
  - `libraries` (`[String]`): System C libraries to link (equivalent to `-l <lib>`).
  - `includeDirectories` (`[String]`): C header include directories (`-I <dir>`).
  - `sources` (`[String]`): Additional `.c` files to compile and link.
  - `flags` (`[String]`): Extra C compiler flags.
- `config` (`Tuple`, optional): Typed compile-time configuration values (`Bool`, `Int`, `Float`, `String`) exposed in Nira via `BuildConfig.<key>` and `BuildConfig.get("<key>", default)`.
- `platforms` (`Tuple`, optional): OS-specific overrides (`linux`, `macos`, `windows`) whose `sources`, `dependencies`, `c`, and `config` fields are merged on the matching host OS.

## Build Layout & Caching

The compiler writes build artifacts into `build/<profile>/` (`debug`, `release`, or `release-with-debug-symbol`) so different optimization levels never mix object files:

```text
build/
  debug/
    cache/          # source & dependency interface hashes / mtimes
    obj/<id>/       # per-module .c / .o files (or single .c with --unity)
    lib/            # compiled library archives
    bin/            # final executables
```

- **Incremental builds**: Each module (folder inside a package) is compiled to its own `.c` / `.o` object and cached. A module is rebuilt when any `.nira` file in it changes or when a direct/transitive dependency's hash changes.
- **Unity builds**: Passing `nira build --unity` emits a single combined C file inside `build/<profile>/obj/<id>/` instead of per-module objects.

## CLI Commands

- `nira build [--debug | --release | --release-with-debug-symbol] [--unity] [--config <key>[=<value>]]`: Build the package in the current directory.
- `nira run [--config <key>[=<value>]] [-- <args...>]`: Build and run an `"exec"` package.
- `nira test`: Compile and run all tests configured in `tests`.
- `nira clean`: Remove the `build/` directory.

## Examples

### Root Executable (`package.wk`)

```wk
(
	id: "JsonMinifier", # executable will be named `json-minifier` (override with `symbol: "..."`)
	type: "exec",

	# defaults to ["source/EntryPoint.nira"] for "exec"
	sources: [
		"source/Main.nira",
	],

	tests: [
		"test",
	],

	dependencies: [
		"Json",
	],

	# defaults to ["vendor"]
	repositories: [
		"vendor",
	],

	c: (
		libraries: ["m"],
		includeDirectories: [],
		sources: [],
		flags: [],
	),
)
```

### Vendored Library (`vendor/json/package.wk`)

```wk
(
	id: "Json", # exposes modules with `Json` prefix; builds `libnr-json.so` (override with `symbol: "..."`)
	type: "library",

	# defaults to ["source"] for "library"
	sources: [
		"source",
	],
)
```
