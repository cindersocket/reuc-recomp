#pragma once
#include "ppc_rt.h"
#include "sched.h"
#include <span>
#include <functional>
namespace uc {
struct AudioStats { uint64_t frames,nonzero_samples; };
using AudioSink=std::function<void(std::span<const int16_t>)>;
void mix_ax_voice(ppc::Ctx& c,uint32_t pb,std::span<int32_t,192> mix);
// The same for a voice in a copy of its 320 bytes at `block`; the guest's memory is only read. False: not a voice for the fast mixer, nothing done.
bool mix_ax_voice_copy(ppc::Ctx& c,uint32_t pb,uint8_t* block,std::span<int32_t,192> mix);
void ax_join_mixer(ppc::Ctx& c);   // guest's thread: waits for the frame being mixed and puts its results into the voices
// The sample-by-sample original of mix_ax_voice (which uses it for the voices its fast path cannot take); test_ax_audio_fast compares the two.
void mix_ax_voice_reference(ppc::Ctx& c,uint32_t pb,std::span<int32_t,192> mix);
void audio_hle_init(Sched& sched,AudioSink sink,bool profile=false);
void audio_hle_shutdown();
AudioStats audio_stats();
struct AudioSnapshot;
std::shared_ptr<const AudioSnapshot> audio_checkpoint();
void audio_restore(const AudioSnapshot&);
void audio_set_replaying(bool replaying);
}
void hle_AIStartDMA(ppc::Ctx& c);
void hle_AXFrame(ppc::Ctx& c);
