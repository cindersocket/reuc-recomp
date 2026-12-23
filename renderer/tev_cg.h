#pragma once
#include "gx_materials.h"
#include "gx_transforms.h"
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
//   only with indirect texturing (a texture that moves the coordinate of another): map_size[8] in guest texels, ind_matrix[6] and ind_scale[4] (indirect_rows below)
struct TevCgKey {
    gx::TevMaterial material;   // stage[i].indirect and indirect_order count: a raw display list may have changed them in DrawUniform only (use_indirect)
    uint32_t alpha=0x3F0000;   // DrawUniform::pixel[0]; the reference values are not part of the program
    uint32_t fog=0;            // DrawUniform::fog[3]; only the kind of curve is
    uint32_t projected=0;      // coordinates that come with a third value to divide by (VertexCg::projected)
    bool fixed_alpha=false;    // writes the uniform fixed_alpha instead of its own alpha, after the alpha test (GX destination alpha)
    uint32_t copies=0;         // maps that are picture copies: an indirect coordinate past their edge folds back, as in tev.slang
    void use_indirect(const gx::DrawUniform& u) { for(size_t i=0;i<material.stage.size();++i) material.stage[i].indirect=u.ind_cmd[i]; material.indirect_order=u.indirect[9]; }
};
struct TevCg {
    std::string source;        // empty: the material needs something that is not supported
    uint32_t maps=0,coords=0;  // the textures and texture coordinates it reads
    bool color0=false,color1=false,fog=false,indirect=false;
};
TevCg tev_cg(const TevCgKey& key);
// The three indirect matrices, two rows each, in texels of the moved map for one step of the moving texture; w of a first row: the factor of the coordinate itself (the
// "dynamic" matrices). scale: what a coordinate is multiplied with to read moving texture 0..3.
struct IndirectRows { std::array<std::array<float,4>,6> matrix{}; std::array<std::array<float,4>,4> scale{}; };
IndirectRows indirect_rows(const gx::DrawUniform& uniforms);

// The vertex program: matrices by the vertex's index, the light channels, texture coordinate generation, fog. Rules: vertexMain in shaders/smoke.slang.
//
// Attributes: a_position, a_normal, a_uv0..7, a_color0/1, a_row (the first row of the vertex's matrix, 0..61), each only if used. Uniforms: projection[4]; position_rows and
// normal_rows, 64 and 32 rows when `indexed`, else the 3 of the draw; material[2], ambient[2]; for light i light_color[i] (divided by 255), light_cosine[i], light_distance[i],
// light_position[i], light_direction[i]; texture_rows[24], post_rows[24]; fog_rows[2] (fog_rows below).
struct VertexCgKey {
    uint32_t coords=0; bool color0=false,color1=false,fog=false;   // what the fragment program reads (TevCg)
    bool indexed=false,normals=true;                               // the vertices choose their matrix; the draw's normal matrices are loaded
    uint32_t channel_count=0; std::array<uint32_t,4> channels{};   // DrawUniform::pixel[3], channels
    std::array<uint32_t,8> tex_gens{};                             // DrawUniform::tex_gens
    uint32_t normalize=0,post=0,post_q=0;                          // bits by coordinate: normalized before the post matrix; the post matrix does something; its third row does
};
struct VertexCg { std::string source; uint32_t projected=0,uv=0; bool normal=false,color0=false,color1=false; };   // the rest: the attributes it reads
VertexCgKey vertex_cg_key(const gx::DrawUniform& uniforms,const TevCg& fragment,bool indexed,bool normals);
VertexCg vertex_cg(const VertexCgKey& key);
// The same program with its uniforms in GXM uniform buffers, by what changes them, so that a renderer sends only what is new. A buffer is one array of float4:
//   vertex program:   0 own: projection 0..3, fog_rows 4..5 (xy); 1 position_rows; 2 normal_rows; 3 colors: material 0..1, ambient 2..3, light_color 4.., light_cosine 12..,
//                     light_distance 20.., light_position 28.., light_direction 36..43; 4 coords: texture_rows 0..23, post_rows 24..47
//   fragment program: 0 registers: reg 0..3, reg_low 4..7, konst 8..11; 1 few: 0 alpha_reference (xy), fog_offset (z), fixed_alpha (w), 1 fog_color, 2..9 map_size (xy), 10..15 ind_matrix, 16..19 ind_scale
struct BufferedCg { std::string source; uint32_t used=0; };   // used: a bit for each buffer that the program reads
BufferedCg buffered_cg(const std::string& source,bool vertex);
// v_fog from the depth in eye space: v_fog[i] = rows[i][0]*z + rows[i][1]. In doubles once a draw: GX's own way subtracts two large numbers.
std::array<std::array<float,2>,2> fog_rows(const gx::DrawUniform& uniforms,const gx::Projection& projection);
}
