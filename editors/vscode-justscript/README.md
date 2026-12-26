# JustScript for VS Code

Syntax highlighting and Language Server (`just-ls`) support for **JustScript** (`.jus`).

## Features
- Rich TextMate syntax highlighting for `.jus` (`:=`, `public`/`const`/`readonly`, `function`, `enum`, `match`, template strings, built-ins)
- Real-time diagnostics (`const`, `readonly`, undefined variables, duplicate `:=`, unused locals, `require()` resolution)
- Mid-typing nested table & metatable autocomplete (`.` and `:`)
- Recursive shape hover & cross-file Go to Definition

## Setup
1. Install `just` and `just-ls`:
   ```bash
   make install
   ```
2. Package and install the extension:
   ```bash
   make vsix
   code --install-extension build/justscript-0.1.0.vsix
   ```
