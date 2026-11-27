#pragma once
#include "types.h"
#include <vector>

// Texture loader using stb_image — supports PNG, JPG, BMP, TGA, and more
struct TextureData {
    std::vector<u8> pixels;  // RGBA8
    u32 width = 0, height = 0;

    bool valid() const { return !pixels.empty() && width > 0 && height > 0; }
};

// Load texture from file path. Returns empty TextureData on failure.
TextureData load_texture(const char* path);
