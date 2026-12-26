; Comments
(comment) @comment

; Keywords & Modifiers
[
  "function"
  "enum"
  "if"
  "else"
  "while"
  "do"
  "for"
  "in"
  "match"
  "return"
  "break"
  "continue"
] @keyword

(modifier) @keyword.modifier

; Literals
(nil) @constant.builtin
(boolean) @boolean
(number) @number
(string) @string
(template_string) @string

; Declarations
(function_declaration
  (function_name (identifier) @function))

(enum_declaration
  (identifier) @type)

(enum_member
  (identifier) @constant)

(parameter
  (identifier) @variable.parameter)

; Calls & Members
(call_expression
  (identifier) @function.call)

(method_call_expression
  (identifier) @function.method.call)

(member_expression
  (identifier) @property)

(table_field
  (identifier) @property)

; Built-ins
((identifier) @function.builtin
  (#any-of? @function.builtin
    "print" "type" "typeof" "tostring" "tonumber"
    "assert" "error" "pcall" "xpcall" "require"
    "setmetatable" "getmetatable" "rawget" "rawset"
    "rawequal" "pairs" "ipairs" "collectgarbage"))

; Operators
[
  ":=" "=" "+=" "-=" "*=" "/=" "%=" "..=" "&=" "|=" "^=" "<<=" ">>="
  "+" "-" "*" "/" "%" ".." "==" "!=" "<" "<=" ">" ">="
  "&&" "||" "??" "?." "=>" "!" "~" "#" "&" "|" "^" "<<" ">>" "..."
] @operator
