#define STB_IMAGE_IMPLEMENTATION
#include "texture_loader.h"
#include "stb_image.h"

TextureData load_texture(const char* path) {
    TextureData tex;
    int w, h, comp;
    u8* data = stbi_load(path, &w, &h, &comp, 4); // force RGBA8
    if (!data) return tex;

    tex.width = (u32)w;
    tex.height = (u32)h;
    tex.pixels.assign(data, data + (size_t)w * h * 4);
    stbi_image_free(data);
    return tex;
}
