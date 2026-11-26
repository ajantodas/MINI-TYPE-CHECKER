# MiniType - Mini Type Checker (C++)

Compiler Construction project. Backend is written in C++17, frontend is a single HTML page.
Supports a practical subset of **C, C++, Java and Python**.

## Run
```
make
./minitype --serve 8080      # open http://localhost:8080
./minitype --file prog.cpp   # JSON report on stdout (--lang c|cpp|java|py)
```

## Features
| Feature | Where |
|---|---|
| Lexical Analysis | `Lexer` - tokens, comments, Python INDENT/DEDENT, lexical errors |
| Syntax Analysis | `Parser` - recursive descent -> AST, error recovery (reports many errors) |
| Variable Declaration | redeclaration, undeclared use, use-before-init, unused variable |
| Type Checking | assignments, returns, call arguments, conditions, array index |
| Type Inference | `auto` (C++), `var` (Java), Python assignments, Python return types |
| Symbol Table | nested scopes (global / function / block), shown in UI |
| Type Conversion | implicit widening/narrowing, casts, Python int()/float()/str(), listed in UI |
| Operator Validation | binary/unary/compound operators per language rules (e.g. `%` on float, `string + int`) |

Language-specific rules are respected: Java rejects lossy narrowing and int->boolean, C/C++ only warn;
Java allows `string + int`, C++/Python do not; Python `/` always gives float.

## Pipeline
source -> Lexer -> Parser (AST) -> Checker (Symbol Table + types) -> JSON -> Web UI

## Limits (subset)
No `switch`, structs, templates/generics, lambdas, Python classes or tuple assignment.
Unknown library/class types are treated as "unknown" and never produce false errors.
