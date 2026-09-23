

- `source/parser`: convert source text to AST
- `source/analyzer`:
  - Core pass, convert AST to core AST (desuggaring)
    - `SymbolResolver`, check for name conflict
    - `TypeResolver`, check for type mismatch
  - Optimization pass (optional)
    - `RefCountReducer`, remove unnececary atomic increment/decrement
    - `ConstantFolder`, remove runtime computation
    - `DeadCodeEliminator`, remove unusead branch
- `source/generator`:
  - `CppGenerator`, AST to managed C++ runtime
  - `CGenerator`, AST to C runtime


