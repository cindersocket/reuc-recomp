#pragma once
// Included in ax_audio.cpp. Decode complete groups of samples with one
// predictor each. Keep the samples private until every header has passed.
template<class Block> bool ax_adpcm_block(const Block& voice,std::span<int32_t,192> mix,const uint8_t* data,
        uint32_t first,uint32_t end,uint32_t ratio,uint32_t control) {
    const int envelope=voice.rd16(0x6A);
    if ((control&4) || envelope>32768 || voice.rd16(0x6C) || ratio>2*65536) return false;
    const uint32_t phase=voice.rd16(0xAA), total=phase+96*ratio, count=total>>16;
    if (!count || first>end || end-first<count+2*((count+13)/14)) return false;

    int16_t samples[193];
    samples[0]=int16_t(voice.rd16(0xB2));
    uint32_t history=voice.rd16(0xA2)|(uint32_t(voice.rd16(0xA4))<<16);
    uint32_t pred=voice.rd16(0xA0), at=first;
    const auto* coeff=voice.bytes()+0x7E;
    for (unsigned i=0;i<count;) {
        if ((at&15)<2) at=(at&~15u)+2;
        if ((at&15)==2) pred=data[((at&~15u)>>1)-((first&~15u)>>1)];
        if (pred>=128) return false;
        const auto* pair=coeff+4*(pred>>4);
        const uint32_t packed=be16(pair)|(uint32_t(be16(pair+2))<<16);
        // Only two -32768 coefficients can overflow the signed dot product
        // with its 1024 rounding bias. Leave that pair to the wide path.
        if (packed==0x80008000u) return false;
        const int scale=1<<(pred&15);
        const unsigned stop=std::min(count-i,16-(at&15));
        const uint8_t* src=data+((at>>1)-((first&~15u)>>1));
        for (unsigned j=at&1,last=j+stop;j<last;++j) {
            const int byte=src[j>>1];
            const int nibble=(j&1)?int8_t(uint8_t(byte<<4))>>4:int8_t(byte)>>4;
            int prediction;
#if defined(__arm__) && defined(__ARM_FEATURE_DSP)
            asm("smlad %0,%1,%2,%3" : "=r"(prediction) : "r"(history),"r"(packed),"r"(1024) : "cc");
#else
            prediction=int16_t(history)*int16_t(packed)+int16_t(history>>16)*int16_t(packed>>16)+1024;
#endif
            const int value=std::clamp((prediction>>11)+nibble*scale,-32768,32767);
            history=(history<<16)|uint16_t(value);
            samples[++i]=int16_t(value);
        }
        at+=stop;
    }
    // Keep the two truncations toward zero separate. The envelope guard
    // bounds the first result to int16_t even for full negative amplitude.
    const int left=voice.rd16(0x14),right=voice.rd16(0x18);
    if (ratio==65536 && (((control&3)==1 && left==32768) || ((control&3)==2 && right==32768))) {
        auto* channel=mix.data()+((control&3)-1);
        for (unsigned i=0;i<96;++i) channel[2*i]+=int(samples[i+1])*envelope/32768;
    } else {
        uint32_t cursor=phase;
        for (unsigned i=0;i<96;++i) {
            cursor+=ratio;
            const int scaled=int(samples[cursor>>16])*envelope/32768;
            if (control&1) mix[2*i]+=scaled*left/32768;
            if (control&2) mix[2*i+1]+=scaled*right/32768;
        }
    }
    voice.wr32(0x7A,at);
    voice.wr16(0xA0,pred);
    voice.wr16(0xA2,uint16_t(history));
    voice.wr16(0xA4,uint16_t(history>>16));
    voice.wr16(0xAA,uint16_t(total));
    voice.wr16(0xB2,uint16_t(samples[count]));
    return true;
}
