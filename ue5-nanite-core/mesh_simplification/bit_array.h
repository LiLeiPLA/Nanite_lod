#pragma once
#include "../util/types.h"

class BitArray{
    u32* bits;
public:
    BitArray(){bits=nullptr;}
    BitArray(u32 size);
    ~BitArray(){free();}
    void resize(u32 size);
    void free(){
        if(bits) delete[] bits;
    }
    void set_false(u32 idx){
        u32 x=idx>>5;
        u32 y=idx&31;
        bits[x]&=~(1<<y);
    }
    void set_true(u32 idx){
        u32 x=idx>>5;
        u32 y=idx&31;
        bits[x]|=(1<<y);
    }
    bool operator[](u32 idx){
        u32 x=idx>>5;
        u32 y=idx&31;
        return (bool)(bits[x]>>y&1);
    }
    bool get(u32 index) const {
        u32 word_idx = index / 32;
        u32 bit_idx = index % 32;
        return (bits[word_idx] & (1u << bit_idx)) != 0;
    }
};