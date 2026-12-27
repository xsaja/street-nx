#pragma once
// switch/textures/*.png inside the program (embed_textures.cmake writes the data)
#include <cstddef>
#include <cstdint>

namespace host {

struct EmbeddedTexture {
    const char* name;  // the file's: <hash>.png or <hash>.over.png
    const uint8_t* data;
    size_t size;
};
extern const EmbeddedTexture kEmbeddedTextures[];  // ends with a null name

}  // namespace host
