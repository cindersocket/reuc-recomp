#pragma once
#include "gx_materials.h"
#include <string>

namespace uc {
// The fragment program of one material as Cg source, for the PS Vita, whose shader compiler runs on the console. The rules are those of shaders/tev.slang and
// smoke.slang, folded for the material. Arithmetic is in floats: a stage is not rounded to 1/255 as the hardware does, except where a rounded value decides (compares,
// the alpha test, a value that wraps). Differences against the exact rules: tools/tev_check.
//
// Parameters of the program:
//   v_uv0..7 : TEXCOORD0..7 (only those used), v_color0/1 : COLOR0/1, v_fog : the first TEXCOORD after the last v_uv (numerator and denominator of GX's fog depth: both
//   are linear in clip space, so the vertex program computes them and one division a pixel remains)
//   map0..7, reg[4] the start values of the registers, reg_low[4] the same values as inputs A, B, C read them (low 8 bits), konst[4],
//   alpha_reference (two values, 0..255), fog_offset (C), fog_color
struct TevCgKey {
    gx::TevMaterial material;
    uint32_t alpha=0x3F0000;   // DrawUniform::pixel[0]; the reference values are not part of the program
    uint32_t fog=0;            // DrawUniform::fog[3]; only the kind of curve is
};
struct TevCg {
    std::string source;        // empty: the material needs something that is not supported (indirect texturing)
    uint32_t maps=0,coords=0;  // the textures and texture coordinates it reads
    bool color0=false,color1=false,fog=false;
};
TevCg tev_cg(const TevCgKey& key);
}
