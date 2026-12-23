#pragma once
// CodeWarrior array helpers used by the game's list sorts. No callback can be
// skipped across a poll, and a nonempty list must still unlink its nodes.
#if defined(UC_GX_STREAM) && !defined(UC_TRACE_MEM)
bool vita_list_array(Ctx& c,bool destroy) {
    static const bool off=std::getenv("UC_LIST_ARRAY_OFF")!=nullptr;
    if (off || uc::rollback_memory_base) return false;
    const uint32_t sp=c.r[1], base=c.r[3], fn=c.r[4];
    const uint32_t n=c.r[destroy?6:7], stride=c.r[destroy?5:6];
    if ((c.poll_count&2047u)+uint64_t(n)>=2048 || (sp&3) || !ram(sp-64,72)) return false;
    const bool trivial=fn==(destroy?0x80131688u:0x80131684u);
    uint32_t inner=0;
    if (trivial) {
        if (stride!=108 || n!=32) return false;
    } else {
        if (n!=128 || stride!=12) return false;
        if (destroy) {
            switch(fn) {
            case 0x803AA758: inner=0x803AA784; break;
            case 0x803A85FC: inner=0x803A8628; break;
            case 0x803A8674: inner=0x803A86A0; break;
            case 0x803A86EC: inner=0x803A8718; break;
            default: return false;
            }
        } else if (fn!=0x803AA738 && fn!=0x803A85DC && fn!=0x803A8654 && fn!=0x803A86CC) return false;
    }
    if ((base&3) || !ram(base,n*stride) || (base<sp+8 && sp-64<base+n*stride)) return false;
    if (!trivial && destroy) {
        for (uint32_t p=base+4;p<base+n*stride;p+=12)
            if (ppc::rd32_ram(c,p)!=p) return false;
    }
    const auto store=[&](uint32_t p,uint32_t v){ppc::wr32_ram_nb(c,p,v);};
    // Preserve the translated frames and the last nested callback's spills.
    store(sp+4,c.lr);
    if (destroy) {
        store(sp-32,sp); store(sp-48,sp-32); store(sp-28,0x80289C78);
        if (!trivial) { store(sp-64,sp-48); store(sp-44,inner); }
        c.r[4]=trivial?~0u:0u;
    } else {
        store(sp-48,sp); store(sp-40,base); store(sp-36,stride);
        store(sp-32,n); store(sp-28,c.r[5]); store(sp-24,n);
        if (!trivial) {
            for (uint32_t p=base;p<base+n*stride;p+=12) {
                store(p,0); store(p+4,p+4); store(p+8,p+4);
            }
        }
        c.r[3]=n-1; c.r[4]=n;
    }
    c.poll_count+=n;
    return true;
}
#endif
