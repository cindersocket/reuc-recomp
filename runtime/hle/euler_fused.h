#pragma once
// Included by game_math.cpp on the Vita translation only.
namespace {
#ifndef UC_TRACE_MEM
bool euler_fused(Ctx& c) {
    const uint32_t out=c.r[3], sp=c.r[1]-80, low=sp-16, constants=c.r[2]-4936;
    constexpr uint32_t table=0x80435E38u;
    if (sincos_off || euler_off || c.gqr[3]!=0x00050005 || c.gqr[0] || !ram(low,104)
        || !ram(out,48) || !ram(constants,52) || (low<out+48 && out<low+104)
        || (low<constants+52 && constants<low+104) || (low<table+4096 && table<low+104)
        || uc::rollback_memory_base) return false;
    const double period=number(c,constants);
    if (!std::isfinite(period) || number(c,constants+4)!=0) return false;
    double values[6];
    uint16_t index=0;
    // Finish all checks before modifying guest state. Larger angles may poll in the original loop.
    for (unsigned i=0;i<3;++i) {
        const double angle=c.f[i+1], magnitude=std::fabs(angle);
        if (!(magnitude<period && magnitude<65536)) return false;
        index=uint16_t(magnitude);
        const uint32_t row=table+16*(index&255u);
        const double fraction=rounded(magnitude-index);
        const double sine=rounded(number(c,row)+rounded(fraction*number(c,row+8)));
        const double cosine=rounded(number(c,row+4)+rounded(fraction*number(c,row+12)));
        if (!(std::fabs(sine)<=1 && std::fabs(cosine)<=1)) return false;
        values[4-2*i]=cosine;
        values[5-2*i]=angle<0 ? -sine : sine;
    }
    // All three lookups reuse the same temporary frame. Only the final index survives.
    gx::note_write_range(low,104);
    auto* scratch=ppc::hp(c,low);
    const uint16_t encoded=_byteswap_ushort(index);
    std::memcpy(scratch+8,&encoded,2);
    std::memcpy(scratch+12,&encoded,2);
    ppc::wr32_ram(c,low,sp);
    ppc::wr32_ram(c,sp,c.r[1]);
    ppc::wr32_ram(c,sp+84,c.lr);
    for(unsigned i=0;i<6;++i) put(scratch+24+4*i,values[i]);
    ppc::fcmp(c,0,c.f[3],0);
    c.r[0]=c.lr;
    c.r[4]=sp+8;
    c.r[5]=table+16*(index&255u);
    c.r[6]=table;
    write_euler(c,out,values,number(c,constants+48));
    return true;
}
#endif
}

bool vita_euler_matrix(ppc::Ctx& c) {
#ifndef UC_TRACE_MEM
    static const bool off=std::getenv("UC_EULER_FUSED_OFF")!=nullptr;
    return !off && euler_fused(c);
#else
    return false;
#endif
}
