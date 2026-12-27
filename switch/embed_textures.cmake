# The button glyphs and controller pictures of switch/textures/ (the PNGs of tools/make_glyphs.py) as C++ data, so the
# program carries them: texture_pack.cpp reads them from memory. Included by switch/ and pc/; sets EMBEDDED_TEXTURES.
file(GLOB _pngs CONFIGURE_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/textures/*.png)
set(_data "")
set(_list "")
set(_n 0)
foreach(_png IN LISTS _pngs)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${_png})
    get_filename_component(_name ${_png} NAME)
    file(READ ${_png} _hex HEX)
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," _hex "${_hex}")
    string(APPEND _data "const uint8_t k${_n}[] = {${_hex}};\n")
    string(APPEND _list "    {\"${_name}\", k${_n}, sizeof(k${_n})},\n")
    math(EXPR _n "${_n} + 1")
endforeach()
set(EMBEDDED_TEXTURES ${CMAKE_CURRENT_BINARY_DIR}/embedded_textures.cpp)
file(CONFIGURE OUTPUT ${EMBEDDED_TEXTURES} @ONLY CONTENT
"// made by switch/embed_textures.cmake from switch/textures/
#include \"embedded_textures.h\"
namespace {
${_data}}  // namespace
namespace host {
const EmbeddedTexture kEmbeddedTextures[] = {
${_list}    {nullptr, nullptr, 0}};
}  // namespace host
")
