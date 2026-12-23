#include "ax_audio.h"
#include "audio_gap_audit.h"
#include "gx_vertices.h"
#include "guest_call.h"
#include "clock.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdlib>
#include <exception>
#include <memory>
#include <mutex>
#include <thread>
#include <stdexcept>
#include <cstdio>
#include <cstring>
#include <type_traits>
#include <vector>
#include "compat.h"   // _mm_prefetch (xmmintrin.h on x86, the ARM prefetch on Apple Silicon)
namespace {
uc::Sched* scheduler;
uc::AudioSink output;
bool started=false;
bool replaying=false;
bool profile_audio=false;
struct VoiceProbe { bool running=false,tracked=false; int32_t peak=0; };
std::array<VoiceProbe,128> voice_probes{};
uint32_t voice_probe_starts=0;
std::atomic<uint64_t> frames{0},nonzero{0};
gx::Memory ram(const ppc::Ctx& c) { return {{reinterpret_cast<const std::byte*>(c.mem + 0),24u<<20},{reinterpret_cast<const std::byte*>(c.mem+0x10000000),64u<<20},{}}; }
int16_t next_sample(ppc::Ctx& c,uint32_t pb) {
    if(ppc::rd16(c,pb+0x10)!=1) return 0;
    uint32_t pos=ppc::rd32(c,pb+0x7A);
    const uint32_t end=ppc::rd32(c,pb+0x76);
    const uint16_t format=ppc::rd16(c,pb+0x70);
    int32_t value;
    if (format==10) {
        if (pos>UINT32_MAX/2) throw std::invalid_argument("AX PCM16 address overflows");
        ram(c).read(pos*2,2); value=int16_t(ppc::rd16(c,pos*2));
    } else if (format==25) {
        ram(c).read(pos,1); value=int8_t(ppc::rd8(c,pos))*256;
    } else {
        if ((pos&15)<2) pos=(pos&~15u)+2;
        const auto data=ram(c).read(pos/2,1);
        if ((pos&15)==2) { ram(c).read((pos&~15u)/2,1); ppc::wr16(c,pb+0xA0,ppc::rd8(c,(pos&~15u)/2)); }
        const auto pred=ppc::rd16(c,pb+0xA0);
        if (pred>255 || (pred>>4)>7) throw std::invalid_argument("invalid AX ADPCM predictor");
        const uint8_t byte=std::to_integer<uint8_t>(data[0]);
        int32_t nibble=(pos&1) ? byte&15 : byte>>4;
        if (nibble>=8) nibble-=16;
        const int32_t first=int16_t(ppc::rd16(c,pb+0x7E + (pred>>4)*4));
        const int32_t second=int16_t(ppc::rd16(c,pb+0x80+(pred>>4)*4));
        const int64_t prediction=int64_t(first)*int16_t(ppc::rd16(c,pb+0xA2))+int64_t(second)*int16_t(ppc::rd16(c,pb+0xA4));
        value=int32_t(std::clamp<int64_t>((int64_t(nibble)*(1<<(pred&15))*2048+prediction+1024)>>11,-32768,32767));
        ppc::wr16(c,pb+0xA4,ppc::rd16(c,pb+0xA2)); ppc::wr16(c,pb+0xA2,uint16_t(value));
    }
    // End is a playback boundary, not an upper RAM bound; streaming may jump beyond it.
    if(pos==end) {
        pos=ppc::rd32(c,pb+0x72);
        if(!ppc::rd16(c,pb+0x6E)) ppc::wr16(c,pb+0x10,0);
        else {
            ppc::wr16(c,pb+0xA0,ppc::rd16(c,pb+0xB4));
            if(ppc::rd16(c,pb+0x12)!=1) {
                ppc::wr16(c,pb+0xA2,ppc::rd16(c,pb+0xB6));
                ppc::wr16(c,pb+0xA4,ppc::rd16(c,pb+0xB8));
            }
        }
    } else ++pos;
    ppc::wr32(c,pb+0x7A,pos);
    return int16_t(value);
}
void arm(uint64_t at) {
    scheduler->post_at(at,[at] {
        if (!started) return;
        hle_AXFrame(scheduler->irq_ctx());
        // Every interval produces96 samples; skipping overdue intervals starves the device.
        arm(at+uc::ms_to_ticks(3));
    },uc::Sched::EventKind::Audio);
}
}
namespace uc {
void mix_ax_voice_reference(ppc::Ctx& c,uint32_t pb,std::span<int32_t,192> mix) {
    ram(c).read(pb,320);
    if (ppc::rd16(c,pb+0x10)!=1) return;
    const auto format=ppc::rd16(c,pb+0x70);
    if (format!=0 && format!=10 && format!=25) throw std::invalid_argument("unsupported native AX sample format");
    const auto ratio=ppc::rd32(c,pb+0xA6);
    if (ratio>4*65536) throw std::invalid_argument("native AX sample rate exceeds4x");
    // shortcut: nearest native resampling;4-tap filtering, AUX/reverb and surround fidelity remain TD-042.
    uint32_t phase=ppc::rd16(c,pb+0xAA);
    int32_t sample=int16_t(ppc::rd16(c,pb+0xB2));
    int32_t envelope=ppc::rd16(c,pb+0x6A);
    int32_t left=ppc::rd16(c,pb+0x14),right=ppc::rd16(c,pb+0x18);
    const auto control=ppc::rd32(c,pb+0x0C);
    for (size_t i=0;i<96;++i) {
        if (ppc::rd16(c,pb+0x10)!=1) break;
        phase+=ratio;
        while (phase>=65536) { sample=next_sample(c,pb); phase-=65536; }
        const auto scaled=int64_t(sample)*envelope/32768;
        if (control&5) mix[i*2]+=int32_t(scaled*left/32768);
        if (control&6) mix[i*2+1]+=int32_t(scaled*right/32768);
        envelope=std::clamp(envelope+int16_t(ppc::rd16(c,pb+0x6C)),0,65535);
        if (control&4) left=std::clamp(left+int16_t(ppc::rd16(c,pb+0x16)),0,65535);
        if (control&4) right=std::clamp(right+int16_t(ppc::rd16(c,pb+0x1A)),0,65535);
    }
    ppc::wr16(c,pb+0xAA,uint16_t(phase)); ppc::wr16(c,pb+0xB2,uint16_t(sample));
    ppc::wr16(c,pb+0x6A,uint16_t(envelope)); ppc::wr16(c,pb+0x14,uint16_t(left)); ppc::wr16(c,pb+0x18,uint16_t(right));
}
namespace {
// Where a voice's 320 bytes are: in the guest's memory, or in the mixing thread's own copy.
struct GuestVoice {
    ppc::Ctx& c; uint32_t pb;
    uint32_t rd16(uint32_t at) const { return ppc::rd16(c,pb+at); }
    uint32_t rd32(uint32_t at) const { return ppc::rd32(c,pb+at); }
    void wr16(uint32_t at,uint32_t v) const { ppc::wr16(c,pb+at,v); }
    void wr32(uint32_t at,uint32_t v) const { ppc::wr32(c,pb+at,v); }
    const uint8_t* bytes() const { return c.mem+pb; }
};
struct CopiedVoice {
    uint8_t* data;
    uint32_t rd16(uint32_t at) const { uint16_t v; std::memcpy(&v,data+at,2); return _byteswap_ushort(v); }
    uint32_t rd32(uint32_t at) const { uint32_t v; std::memcpy(&v,data+at,4); return _byteswap_ulong(v); }
    void wr16(uint32_t at,uint32_t v) const { const uint16_t w=_byteswap_ushort(uint16_t(v)); std::memcpy(data+at,&w,2); }
    void wr32(uint32_t at,uint32_t v) const { v=_byteswap_ulong(v); std::memcpy(data+at,&v,4); }
    const uint8_t* bytes() const { return data; }
};
uint16_t be16(const uint8_t* p) { uint16_t v; std::memcpy(&v,p,2); return _byteswap_ushort(v); }
#ifdef UC_VITA_CODE
#include "ax_adpcm.h"
#endif
// The same arithmetic as mix_ax_voice_reference with the voice's state (position, predictor, history, running) in locals and one store of each at the end, instead of a
// load/store and a bounds check of the guest memory per sample. It takes a voice only when nothing it touches can differ from the reference: every sample byte it can
// read in this call (positions from the current one and from the loop start, at most 4 per output sample) lies in valid RAM of one address alias, outside the voice block
// and outside MMIO, and no position overflows. Anything else (and the order of the exceptions) is left to the reference. Returns false without touching anything then.
template <class Block> bool mix_ax_voice_fast(ppc::Ctx& c,uint32_t pb,const Block& voice,std::span<int32_t,192> mix) {
    const uint16_t format=uint16_t(voice.rd16(0x70));
    if (format!=0 && format!=10 && format!=25) return false;
    const uint32_t ratio=voice.rd32(0xA6);
    if (ratio>4*65536) return false;
    const bool loops=voice.rd16(0x6E)!=0;
    const uint32_t first=voice.rd32(0x7A),loop_start=voice.rd32(0x72),end=voice.rd32(0x76);
    // At 4x, 384 ADPCM samples can cross 28 headers, each two nibbles wide.
    constexpr uint32_t samples=96*4;
    const uint32_t kSteps=samples+(format==0 ? 2*((samples+13)/14) : 16);
    const uint32_t low=loops ? std::min(first,loop_start) : first,high=std::max(first,loops ? loop_start : first);
    if (high>0x7FFFFFFFu-kSteps) return false;
    uint32_t low_byte,high_byte;
    if (format==10) { low_byte=low*2; high_byte=(high+kSteps)*2+1; }
    else if (format==25) { low_byte=low; high_byte=high+kSteps; }
    else { low_byte=(low&~15u)/2; high_byte=(high+kSteps)/2; }
    if ((low_byte>>28)!=(high_byte>>28)) return false;
    try { ram(c).read(low_byte,size_t(high_byte-low_byte)+1); } catch (...) { return false; }
    const uint32_t sample_low=low_byte&0x3FFFFFFFu,sample_high=high_byte&0x3FFFFFFFu,block=pb&0x3FFFFFFFu;
    if (sample_high>=block && sample_low<block+320) return false;
    const uint32_t control=voice.rd32(0x0C);
#ifdef UC_VITA_CODE
    static const bool block_off=std::getenv("UC_AX_BLOCK_OFF")!=nullptr;
    if (!block_off && !format && ax_adpcm_block(voice,mix,ppc::hp(c,(first&~15u)/2),first,end,ratio,control)) return true;
#endif
    uint32_t phase=voice.rd16(0xAA);
    int32_t sample=int16_t(voice.rd16(0xB2));
    int32_t envelope=voice.rd16(0x6A);
    int32_t left=voice.rd16(0x14),right=voice.rd16(0x18);
    const int32_t envelope_step=int16_t(voice.rd16(0x6C)),left_step=int16_t(voice.rd16(0x16)),right_step=int16_t(voice.rd16(0x1A));
    const uc::GuestBase memory=c.mem;
    const uint8_t* const coefficients=voice.bytes()+0x7E;
    const bool stream=voice.rd16(0x12)==1;
    const uint16_t loop_predictor=uint16_t(voice.rd16(0xB4)),loop_first=uint16_t(voice.rd16(0xB6)),loop_second=uint16_t(voice.rd16(0xB8));
    uint32_t position=first;
    uint32_t predictor=voice.rd16(0xA0);
    uint16_t history1=uint16_t(voice.rd16(0xA2)),history2=uint16_t(voice.rd16(0xA4));
    bool running=true,wrote_position=false,wrote_predictor=false,wrote_history=false,wrote_running=false;
    const auto store=[&] {   // what the reference has written to the block by now
        if (wrote_position) voice.wr32(0x7A,position);
        if (wrote_predictor) voice.wr16(0xA0,predictor);
        if (wrote_history) { voice.wr16(0xA4,history2); voice.wr16(0xA2,history1); }
        if (wrote_running) voice.wr16(0x10,0);
    };
    const auto next=[&](auto kind) -> int32_t {   // next_sample; kind is the format as a constant, so each format gets a loop of its own
        constexpr int format=decltype(kind)::value;
        if (!running) return 0;
        uint32_t at=position;
        int32_t value;
        if constexpr (format==10) value=int16_t(be16(memory+at*2));
        else if constexpr (format==25) value=int8_t(memory[at])*256;
        else {
            if ((at&15)<2) at=(at&~15u)+2;
            const uint8_t byte=memory[at/2];
            uint32_t pred=predictor;
            if ((at&15)==2) { pred=memory[(at&~15u)/2]; predictor=pred; wrote_predictor=true; }
            if (pred>255 || (pred>>4)>7) { store(); throw std::invalid_argument("invalid AX ADPCM predictor"); }
            int32_t nibble=(at&1) ? byte&15 : byte>>4;
            if (nibble>=8) nibble-=16;
            const uint8_t* const pair=coefficients+(pred>>4)*4;
            const int32_t one=int16_t(be16(pair)),two=int16_t(be16(pair+2));
            const int64_t prediction=int64_t(one)*int16_t(history1)+int64_t(two)*int16_t(history2);
            value=int32_t(std::clamp<int64_t>((int64_t(nibble)*(1<<(pred&15))*2048+prediction+1024)>>11,-32768,32767));
            history2=history1; history1=uint16_t(value); wrote_history=true;
        }
        if (at==end) {
            at=loop_start;
            if (!loops) { running=false; wrote_running=true; }
            else {
                predictor=loop_predictor; wrote_predictor=true;
                if (!stream) { history1=loop_first; history2=loop_second; wrote_history=true; }
            }
        } else ++at;
        position=at; wrote_position=true;
        return int16_t(value);
    };
    // control bit 0 or 2: left output, bit 1 or 2: right output, bit 2: the volumes ramp (and then both outputs are on)
    const auto loop=[&](auto kind,auto left_on,auto right_on,auto ramp_on) {
        for (size_t i=0;i<96;++i) {
            if (!running) break;
            phase+=ratio;
            while (phase>=65536) { sample=next(kind); phase-=65536; }
            const auto scaled=int64_t(sample)*envelope/32768;
            if constexpr (decltype(left_on)::value) mix[i*2]+=int32_t(scaled*left/32768);
            if constexpr (decltype(right_on)::value) mix[i*2+1]+=int32_t(scaled*right/32768);
            envelope=std::clamp(envelope+envelope_step,0,65535);
            if constexpr (decltype(ramp_on)::value) { left=std::clamp(left+left_step,0,65535); right=std::clamp(right+right_step,0,65535); }
        }
    };
    const auto by_control=[&](auto kind) {
        using on=std::true_type; using off=std::false_type;
        switch (control&7) {
        case 0: loop(kind,off{},off{},off{}); break;
        case 1: loop(kind,on{},off{},off{}); break;
        case 2: loop(kind,off{},on{},off{}); break;
        case 3: loop(kind,on{},on{},off{}); break;
        default: loop(kind,on{},on{},on{}); break;
        }
    };
    if (format==10) by_control(std::integral_constant<int,10>{});
    else if (format==25) by_control(std::integral_constant<int,25>{});
    else by_control(std::integral_constant<int,0>{});
    store();
    voice.wr16(0xAA,uint16_t(phase)); voice.wr16(0xB2,uint16_t(sample));
    voice.wr16(0x6A,uint16_t(envelope)); voice.wr16(0x14,uint16_t(left)); voice.wr16(0x18,uint16_t(right));
    return true;
}
}
void mix_ax_voice(ppc::Ctx& c,uint32_t pb,std::span<int32_t,192> mix) {
    ram(c).read(pb,320);
    if (ppc::rd16(c,pb+0x10)!=1) return;
    if (!mix_ax_voice_fast(c,pb,GuestVoice{c,pb},mix)) mix_ax_voice_reference(c,pb,mix);
}
bool mix_ax_voice_copy(ppc::Ctx& c,uint32_t pb,uint8_t* block,std::span<int32_t,192> mix) { return mix_ax_voice_fast(c,pb,CopiedVoice{block},mix); }
void ax_stop_mixer();   // joins the mixing thread (defined with it, below)
void audio_hle_init(Sched& s,AudioSink sink,bool profile) {
    ax_stop_mixer();
    scheduler=&s; output=std::move(sink); started=false; replaying=false; frames=nonzero=0;
    profile_audio=profile; voice_probes={}; voice_probe_starts=0;
}
void audio_hle_shutdown() { ax_stop_mixer(); started=false; output={}; scheduler=nullptr; }
AudioStats audio_stats() { return {frames.load(),nonzero.load()}; }
struct AudioSnapshot {
    bool started;
    std::array<VoiceProbe,128> probes;
    uint32_t starts;
    AudioStats stats;
};
std::shared_ptr<const AudioSnapshot> audio_checkpoint() {
    return std::make_shared<AudioSnapshot>(AudioSnapshot{started,voice_probes,voice_probe_starts,audio_stats()});
}
void audio_restore(const AudioSnapshot& saved) {
    started=saved.started; voice_probes=saved.probes; voice_probe_starts=saved.starts;
    frames=saved.stats.frames; nonzero=saved.stats.nonzero_samples;
}
void audio_set_replaying(bool on) { replaying=on; }
}
void hle_AIStartDMA(ppc::Ctx&) {
    if (scheduler && !started) { started=true; arm(uc::now_ticks()+uc::ms_to_ticks(3)); }
}
namespace {
void deliver(const std::array<int32_t,192>& mix) {
    std::array<int16_t,192> pcm{};
    uint64_t active=0;
    for (size_t i=0;i<pcm.size();++i) { pcm[i]=int16_t(std::clamp(mix[i],-32768,32767)); active+=pcm[i]!=0; }
    ++frames; nonzero+=active;
    if (output && !replaying) output(pcm);
}
// The mixing half of a frame: every running voice into one 96-sample block, then the block to the device.
void mix_frame(ppc::Ctx& c,uint32_t base,uint32_t count) {
    std::array<int32_t,192> mix{};
    // Each running voice reads the next bytes of its sample data in mix_ax_voice, and those bytes are usually not in the cache: ask for all of them first so the misses overlap
    // instead of stalling one voice after the other. A prefetch changes no state and never faults; the voice array was bounds-checked above.
    for (uint32_t i=0;i<count;++i) {
        const uint8_t* const block=c.mem+base+i*320;
        uint16_t running,format; uint32_t position;
        std::memcpy(&running,block+0x10,2); std::memcpy(&format,block+0x70,2); std::memcpy(&position,block+0x7A,4);
        if (_byteswap_ushort(running)!=1) continue;
        position=_byteswap_ulong(position);
        const uint32_t address=_byteswap_ushort(format)==10 ? position*2 : _byteswap_ushort(format)==25 ? position : position/2;
        _mm_prefetch(reinterpret_cast<const char*>(c.mem+address),_MM_HINT_T0);
    }
    const bool audit=uc::audio_gap_audit_enabled();
    for (uint32_t i=0;i<count;++i) {
        const uint32_t pb=base+i*320;
        std::array<int32_t,192> before;
        auto& probe=voice_probes[i];
        if(profile_audio) {
            const bool running=ppc::rd16(c,pb+0x10)==1;
            if(!running && probe.running && probe.tracked) std::fprintf(stderr,"[ax-sfx-end] frame %llu index %u pb %08X whole-voice peak %d\n",(unsigned long long)frames.load(),i,pb,probe.peak);
            if(!running) probe={};
            if(running && !probe.running) {
                probe.tracked=voice_probe_starts<64 && ppc::rd16(c,pb+0x12)==0;
                probe.peak=0;
                if(probe.tracked) {
                    ++voice_probe_starts;
                    std::fprintf(stderr,"[ax-voice] frame %llu index %u pb %08X format %u stream %u control %08X envelope %u LR %u:%u pos %08X end %08X\n",(unsigned long long)frames.load(),i,pb,ppc::rd16(c,pb+0x70),ppc::rd16(c,pb+0x12),ppc::rd32(c,pb+0x0C),ppc::rd16(c,pb+0x6A),ppc::rd16(c,pb+0x14),ppc::rd16(c,pb+0x18),ppc::rd32(c,pb+0x7A),ppc::rd32(c,pb+0x76));
                }
            }
            probe.running=running;
            if(probe.tracked) before=mix;
        }
        uc::AudioVoiceKey audit_key;
        if(audit) { audit_key=uc::audio_gap_voice_key(c,pb); before=mix; }
        uc::mix_ax_voice(c,pb,mix);
        if(audit) uc::audio_gap_audit_voice(audit_key,before,mix);
        if(profile_audio && probe.tracked) {
            for(size_t sample=0;sample<mix.size();++sample) probe.peak=std::max(probe.peak,int32_t(std::abs(mix[sample]-before[sample])));
            if(ppc::rd16(c,pb+0x10)!=1) {
                std::fprintf(stderr,"[ax-sfx-end] frame %llu index %u pb %08X whole-voice peak %d\n",(unsigned long long)frames.load(),i,pb,probe.peak);
                probe={};
            }
        }
    }
    deliver(mix);
}
// The mixing of a frame on a thread of its own, started at the end of the frame and joined at the start of the next one (3 ms later), so the guest thread goes on while the
// voices are mixed. The hardware does the same: the DSP mixes the parameter blocks after the callback has synced them. The thread works on a copy of the running voices and
// never writes to the guest's memory; join() puts back what the mixing changed, on the guest's thread, so the guest sees every change at a fixed point of the program. What
// the guest has written to a block meanwhile stays, as if the mixing had been done at once. A voice the fast mixer does not take is mixed in join() by the reference.
// Not used with rollback or a replay, or when a profile/audit wants the mixing inline; in a deterministic run only when asked for (UC_AX_DEFER=1), because the guest can
// see the end of a voice up to 3 ms later than with the mixing inline. A voice error is thrown by the next join.
class AxMixer {
public:
    AxMixer() : thread_([this] { run(); }) {}
    ~AxMixer() { { std::lock_guard lock(mutex_); stop_=true; } wake_.notify_all(); thread_.join(); }
    void submit(ppc::Ctx& c,uint32_t base,uint32_t count) {   // joined before
        voices_.clear();
        for (uint32_t i=0;i<count;++i) {
            const uint32_t pb=base+i*320;
            if (ppc::rd16(c,pb+0x10)!=1) continue;
            auto& voice=voices_.emplace_back(); voice.pb=pb;
            std::memcpy(voice.before.data(),c.mem+pb,320); voice.after=voice.before;
        }
        { std::lock_guard lock(mutex_); memory_=c.mem; busy_=true; }
        pending_=true; wake_.notify_one();
    }
    void join(ppc::Ctx& c) {
        if (!pending_) return;
        { std::unique_lock lock(mutex_); idle_.wait(lock,[&] { return !busy_; }); }
        pending_=false;
        if (error_) std::rethrow_exception(std::exchange(error_,nullptr));
        bool late=false;
        for (auto& voice : voices_) {
            if (!voice.mixed) { uc::mix_ax_voice(c,voice.pb,mix_); late=true; continue; }
            uint8_t* const guest=c.mem+voice.pb;
            const auto put=[&](size_t at,size_t size) {
                if (std::memcmp(voice.after.data()+at,voice.before.data()+at,size) && !std::memcmp(guest+at,voice.before.data()+at,size)) std::memcpy(guest+at,voice.after.data()+at,size);
            };
            for (const size_t at : {0x10,0x14,0x18,0x6A,0xA0,0xA2,0xA4,0xAA,0xB2}) put(at,2);
            put(0x7A,4);   // the position
        }
        if (late) deliver(mix_);
    }
private:
    struct Voice { uint32_t pb=0; bool mixed=false; std::array<uint8_t,320> before,after; };
    void run() {
        ppc::Ctx context{};
        for (;;) {
            std::unique_lock lock(mutex_);
            wake_.wait(lock,[&] { return busy_ || stop_; });
            if (!busy_) return;
            context.mem=memory_;
            lock.unlock();
            try {
                mix_.fill(0);
                bool all=true;
                for (auto& voice : voices_) all&=voice.mixed=uc::mix_ax_voice_copy(context,voice.pb,voice.after.data(),mix_);
                if (all) deliver(mix_);
            } catch (...) { error_=std::current_exception(); }
            lock.lock();
            busy_=false;
            idle_.notify_all();
        }
    }
    std::mutex mutex_;
    std::condition_variable wake_,idle_;
    uc::GuestBase memory_{};
    std::vector<Voice> voices_;            // the thread's while busy_, else the guest's; so are mix_ and error_
    std::array<int32_t,192> mix_{};
    bool busy_=false,stop_=false;
    bool pending_=false;                   // guest's thread only
    std::exception_ptr error_;
    std::thread thread_;   // last: starts running when the rest exists
};
std::unique_ptr<AxMixer> mixer;
const bool async_mix_allowed=[] { const char* off=std::getenv("UC_AX_ASYNC"); return !off || off[0]!='0'; }();
bool defer_in_deterministic_run() { static const bool on=[] { const char* text=std::getenv("UC_AX_DEFER"); return text && text[0]!='0'; }(); return on; }
}
namespace uc {
void ax_stop_mixer() { mixer.reset(); }
void ax_join_mixer(ppc::Ctx& c) { if (mixer) mixer->join(c); }
}
void hle_AXFrame(ppc::Ctx& c) {
    // Verified RBUE08 AX service/frame callback and320-byte PBs, without DSP command/mail execution.
    uc::ax_join_mixer(c);
    ram(c).read(c.r[13]-25636,4);
    const auto count=ppc::rd32(c,c.r[13]-25524),base=ppc::rd32(c,c.r[13]-25536);
    if (count>128) throw std::invalid_argument("invalid AX voice count");
    if (count) {
        ram(c).read(base,size_t(count)*320);
        uc::call_guest(c,0x80275F34,{0x5F50});
        uc::call_guest(c,0x80273688,{});
    }
    const auto callback=ppc::rd32(c,c.r[13]-25636);
    if (callback) uc::call_guest(c,callback,{});
    const bool inline_mix=!async_mix_allowed || !count || replaying || profile_audio || uc::audio_gap_audit_enabled() || (scheduler->deterministic() && !defer_in_deterministic_run()) || scheduler->rollback();
    if (inline_mix) { mix_frame(c,base,count); return; }
    if (!mixer) mixer=std::make_unique<AxMixer>();
    mixer->submit(c,base,count);
}
