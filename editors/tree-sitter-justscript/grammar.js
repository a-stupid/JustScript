module.exports = grammar({
  name: 'justscript',

  extras: $ => [
    /\s/,
    $.comment,
  ],

  word: $ => $.identifier,

  conflicts: $ => [
    [$.table_literal, $.block],
  ],

  rules: {
    source_file: $ => repeat($._statement),

    comment: $ => token(choice(
      seq('//', /.*/),
      seq('/*', /[^*]*\*+([^/*][^*]*\*+)*/, '/')
    )),

    _statement: $ => choice(
      $.function_declaration,
      $.enum_declaration,
      $.variable_declaration,
      $.if_statement,
      $.while_statement,
      $.do_while_statement,
      $.for_statement,
      $.for_in_statement,
      $.return_statement,
      $.break_statement,
      $.continue_statement,
      $.block,
      $.expression_statement,
    ),

    modifier: $ => choice('public', 'const', 'readonly'),

    variable_declaration: $ => prec.right(choice(
      seq(repeat1($.modifier), $.identifier, choice('=', ':='), $._expression),
      seq($.identifier, repeat(seq(',', $.identifier)), ':=', $._expression, repeat(seq(',', $._expression)))
    )),

    function_declaration: $ => seq(
      repeat($.modifier),
      'function',
      $.function_name,
      $.parameter_list,
      $.block
    ),

    function_name: $ => seq(
      $.identifier,
      repeat(seq('.', $.identifier)),
      optional(seq(':', $.identifier))
    ),

    parameter_list: $ => seq(
      '(',
      optional(seq(
        $.parameter,
        repeat(seq(',', $.parameter)),
        optional(',')
      )),
      ')'
    ),

    parameter: $ => seq(
      optional('...'),
      $.identifier,
      optional(seq('=', $._expression))
    ),

    enum_declaration: $ => seq(
      repeat($.modifier),
      'enum',
      $.identifier,
      '{',
      optional(seq(
        $.enum_member,
        repeat(seq(',', $.enum_member)),
        optional(',')
      )),
      '}'
    ),

    enum_member: $ => seq(
      $.identifier,
      optional(seq('=', $._expression))
    ),

    block: $ => seq('{', repeat($._statement), '}'),

    if_statement: $ => prec.right(seq(
      'if',
      $._expression,
      $.block,
      optional(seq('else', choice($.if_statement, $.block)))
    )),

    while_statement: $ => seq('while', $._expression, $.block),

    do_while_statement: $ => seq('do', $.block, 'while', $._expression),

    for_statement: $ => seq(
      'for',
      $.identifier,
      '=',
      $._expression,
      ',',
      $._expression,
      optional(seq(',', $._expression)),
      $.block
    ),

    for_in_statement: $ => seq(
      'for',
      $.identifier,
      repeat(seq(',', $.identifier)),
      'in',
      $._expression,
      $.block
    ),

    return_statement: $ => prec.right(seq(
      'return',
      optional(seq($._expression, repeat(seq(',', $._expression))))
    )),

    break_statement: $ => 'break',
    continue_statement: $ => 'continue',

    expression_statement: $ => seq($._expression, optional(';')),

    _expression: $ => choice(
      $.nil,
      $.boolean,
      $.number,
      $.string,
      $.template_string,
      $.identifier,
      $.function_expression,
      $.arrow_function,
      $.match_expression,
      $.table_literal,
      $.array_literal,
      $.unary_expression,
      $.binary_expression,
      $.assignment_expression,
      $.call_expression,
      $.method_call_expression,
      $.member_expression,
      $.index_expression,
      $.parenthesized_expression,
    ),

    parenthesized_expression: $ => seq('(', $._expression, ')'),

    function_expression: $ => seq('function', $.parameter_list, $.block),

    arrow_function: $ => prec.right(1, seq(
      $.parameter_list,
      '=>',
      choice($.block, $._expression)
    )),

    match_expression: $ => seq(
      'match',
      $._expression,
      '{',
      repeat($.match_arm),
      '}'
    ),

    match_arm: $ => seq(
      choice('_', seq($._expression, repeat(seq('|', $._expression)))),
      '=>',
      choice($.block, $._expression),
      optional(',')
    ),

    table_literal: $ => seq(
      '{',
      optional(seq(
        $.table_field,
        repeat(seq(',', $.table_field)),
        optional(',')
      )),
      '}'
    ),

    table_field: $ => choice(
      seq('...', $._expression),
      seq('[', $._expression, ']', ':', $._expression),
      seq($.identifier, ':', $._expression),
    ),

    array_literal: $ => seq(
      '[',
      optional(seq(
        choice(seq('...', $._expression), $._expression),
        repeat(seq(',', choice(seq('...', $._expression), $._expression))),
        optional(',')
      )),
      ']'
    ),

    unary_expression: $ => prec(10, seq(
      choice('-', '!', '~', '#'),
      $._expression
    )),

    binary_expression: $ => choice(
      prec.left(9, seq($._expression, choice('*', '/', '%'), $._expression)),
      prec.left(8, seq($._expression, choice('+', '-'), $._expression)),
      prec.right(7, seq($._expression, '..', $._expression)),
      prec.left(6, seq($._expression, choice('<<', '>>'), $._expression)),
      prec.left(5, seq($._expression, choice('<', '<=', '>', '>='), $._expression)),
      prec.left(4, seq($._expression, choice('==', '!='), $._expression)),
      prec.left(3, seq($._expression, choice('&', '^', '|'), $._expression)),
      prec.left(2, seq($._expression, choice('&&', '||', '??'), $._expression)),
    ),

    assignment_expression: $ => prec.right(1, seq(
      choice($.identifier, $.member_expression, $.index_expression),
      choice('=', '+=', '-=', '*=', '/=', '%=', '..=', '&=', '|=', '^=', '<<=', '>>='),
      $._expression
    )),

    member_expression: $ => prec(11, seq(
      $._expression,
      choice('.', '?.'),
      $.identifier
    )),

    index_expression: $ => prec(11, seq(
      $._expression,
      optional('?.'),
      '[',
      $._expression,
      ']'
    )),

    call_expression: $ => prec(11, seq(
      $._expression,
      optional('?.'),
      $.argument_list
    )),

    method_call_expression: $ => prec(11, seq(
      $._expression,
      ':',
      $.identifier,
      $.argument_list
    )),

    argument_list: $ => seq(
      '(',
      optional(seq(
        $.argument,
        repeat(seq(',', $.argument)),
        optional(',')
      )),
      ')'
    ),

    argument: $ => choice(
      seq('...', $._expression),
      seq($.identifier, '=', $._expression),
      $._expression
    ),

    nil: $ => 'nil',
    boolean: $ => choice('true', 'false'),

    number: $ => token(choice(
      /0[xX][0-9a-fA-F_]+/,
      /0[bB][01_]+/,
      /\d+(\.\d+)?([eE][+-]?\d+)?/
    )),

    string: $ => token(choice(
      seq('"', repeat(choice(/[^"\\\n]/, /\\./)), '"'),
      seq("'", repeat(choice(/[^'\\\n]/, /\\./)), "'")
    )),

    template_string: $ => seq(
      '`',
      repeat(choice(
        $.template_interpolation,
        /[^`$\\]+/,
        /\\./
      )),
      '`'
    ),

    template_interpolation: $ => seq('${', $._expression, '}'),

    identifier: $ => /[a-zA-Z_][a-zA-Z0-9_]*/,
  }
});
