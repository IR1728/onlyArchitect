# Generates a C++ header embedding JSON translation catalogs as uint8_t byte arrays.
# Avoids MSVC C2026 string literal length limits and codepage issues on Windows CI.

function(emit_byte_array var_name file_path out_var)
    file(READ "${file_path}" hex_data HEX)
    string(LENGTH "${hex_data}" hex_len)
    math(EXPR byte_len "${hex_len} / 2")
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," formatted "${hex_data}")
    set(block "inline constexpr unsigned char ${var_name}[] = {\n${formatted}\n};\ninline constexpr std::size_t ${var_name}Size = ${byte_len};\n\n")
    set(${out_var} "${block}" PARENT_SCOPE)
endfunction()

emit_byte_array(kEmbeddedEsJson "${ES_JSON}" es_block)
emit_byte_array(kEmbeddedEnJson "${EN_JSON}" en_block)

get_filename_component(out_dir "${OUT_FILE}" DIRECTORY)
file(MAKE_DIRECTORY "${out_dir}")

file(WRITE "${OUT_FILE}"
"#pragma once\n"
"#include <cstddef>\n\n"
"namespace ea::i18n::detail {\n\n"
"${es_block}"
"${en_block}"
"} // namespace ea::i18n::detail\n"
)
