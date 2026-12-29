// Domain: syntax
// C++ の構文木から、名前の役割を取り出す問い合わせ。後ろに書いたものが優先。
// キーワード、文字列、コメント、数は簡易レキサーが受け持つので、ここには書かない。
#pragma once
#include <string_view>

namespace velox::syntax {

inline constexpr std::string_view kCppNames = R"(
(identifier) @name
(field_identifier) @property
(type_identifier) @type
(namespace_identifier) @namespace
(concept_definition name: (identifier) @type)
(enumerator name: (identifier) @constant)

(template_function name: (identifier) @function)
(template_method name: (field_identifier) @function)
(operator_name) @function
(destructor_name (identifier) @function)

(call_expression function: (identifier) @function)
(call_expression function: (field_expression field: (field_identifier) @function))
(call_expression function: (qualified_identifier name: (identifier) @function))
(call_expression function: (qualified_identifier
  name: (qualified_identifier name: (identifier) @function)))
(call_expression function: (qualified_identifier
  name: (qualified_identifier name: (qualified_identifier name: (identifier) @function))))

(function_declarator declarator: (identifier) @function)
(function_declarator declarator: (field_identifier) @function)
(function_declarator declarator: (qualified_identifier name: (identifier) @function))
(function_declarator declarator: (qualified_identifier
  name: (qualified_identifier name: (identifier) @function)))
)";

} // namespace velox::syntax
