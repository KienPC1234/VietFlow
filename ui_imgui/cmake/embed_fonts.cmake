# Generate embedded_fonts.h from binary TTF assets using pure CMake.
function(vf_bin_to_c_array INPUT_FILE SYMBOL_NAME OUT_VAR)
    file(READ "${INPUT_FILE}" HEX_CONTENT HEX)
    string(LENGTH "${HEX_CONTENT}" HEX_LEN)
    math(EXPR BYTE_COUNT "${HEX_LEN} / 2")
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," C_BYTES "${HEX_CONTENT}")
    set(BLOCK "inline constexpr unsigned char ${SYMBOL_NAME}Data[] = {\n${C_BYTES}\n};\ninline constexpr size_t ${SYMBOL_NAME}Size = ${BYTE_COUNT};\n")
    set(${OUT_VAR} "${BLOCK}" PARENT_SCOPE)
endfunction()

vf_bin_to_c_array("${NERD_FONT_FILE}" "kEmbeddedNerdFont" NERD_BLOCK)
vf_bin_to_c_array("${TRAY_FONT_FILE}" "kEmbeddedTrayFont" TRAY_BLOCK)

file(WRITE "${OUTPUT_HEADER}" "#pragma once\n#include <cstddef>\n\nnamespace vietflow {\n\n${NERD_BLOCK}\n${TRAY_BLOCK}\n} // namespace vietflow\n")
