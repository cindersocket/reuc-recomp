#pragma once
#include "ppc_rt.h"
#include "hooks.h"
#include "audio_gap_audit.h"
#include "audio_startup.h"
#include "prompt_hooks.h"
#include "state_dump.h"
#ifdef UC_FN_COUNT
#define UC_FN_COUNT_HOOK(a) uc::fn_count(a,c.lr,c.r[3]); if(c.lr==0x80077D58u) uc::vm_trace(a,c);
#else
#define UC_FN_COUNT_HOOK(a)
#endif
#ifdef UC_TRACE_MEM   // runtime/mem_trace.h: the calls of the functions in UC_TRACE_MEM_FUNCS record their guest memory accesses
#define UC_MT_SCOPE(a) auto uc_mem_scope=uc::mem_trace::enter((a),c);
#else
#define UC_MT_SCOPE(a)
#endif
namespace uc {
// Initialize before guest execution; callbacks under baton; inspect stats after join.
struct EntryProbeStats {uint64_t events=0,records=0,invalid=0;};
struct PictureProbeStats {uint64_t calls=0,records=0,invalid=0;};
void entry_probe_init(bool);
EntryProbeStats entry_probe_stats();
void game_event_probe(const ppc::Ctx&);
void picture_entry_probe(const ppc::Ctx&,uint32_t entry);
void layout_entry_probe(const ppc::Ctx&);
PictureProbeStats picture_probe_stats();
}
// Only selected diagnostic entries emit probes; other entries fold away.
#undef UC_ENTER
#ifdef UC_TRACE
#define UC_ENTER(a) UC_FN_COUNT_HOOK(a) UC_MT_SCOPE(a) auto uc_prompt_scope=uc::prompt_scope<a>(c); auto uc_audio_scope=uc::audio_start_scope<a>(c); auto uc_post_scope=uc::mods::post_scope<a>(c); do { if constexpr((a)==0x80049D64u)uc::audio_wait_ready(c); ppc::trace_enter(a); uc::gx_audit_enter(a,c); if constexpr((a)==0x80068DD8u)uc::audio_gap_audit_request(c); if constexpr((a)==0x802E3C10u || (a)==0x802E3C94u)uc::audio_gap_audit_wpad(c,a); if constexpr((a)==0x800676A0u)uc::game_event_probe(c); if constexpr((a)==0x8038BC60u || (a)==0x803CFA84u)uc::picture_entry_probe(c,a); if constexpr((a)==0x8038AEB0u)uc::layout_entry_probe(c); if (uc::mods::hook_enter<a>(c)) return; } while(0)
#else
#if defined(UC_VITA_CODE) && !defined(UC_TRACE_MEM)
#ifdef UC_GX_STREAM
bool vita_list_array(ppc::Ctx&,bool);
// The views on a second core (runtime/hle/views_split.h). The game's thread waits for them before it enters one of these functions:
// These move, make or drop particles, which the effects of the last frame draw and the views of the next one do not: the game's thread waits for the finished picture only (views_wait_picture).
constexpr bool views_picture_entry(uint32_t a) { return a==0x801CC1E0u||a==0x8013D300u||a==0x80350B64u||a==0x8014CE14u; }
constexpr bool views_wait_entry(uint32_t a) {
    return a==0x80381324u||a==0x803814DCu||a==0x8038161Cu||a==0x800A6CD0u   // changes a group of models or takes a scene down
        || a==0x8015A784u||a==0x8015A574u                                   // makes the arcs of a hit; views_arcs moves them
        || a==0x80062764u                                                   // moves the camera in a script
        || a==0x80066B34u||a==0x80066B8Cu||a==0x80105EE8u||a==0x80106518u||a==0x801092A0u||a==0x8010A304u   // fades and switches of a script
        || a==0x80158270u                                                   // changes a factor of the time step
        || a==0x80043C90u                                                   // changes the graphics library's state
        || a==0x801E013Cu                                                   // sets the state for flat pictures
        || a==0x80160B24u                                                   // copies a movie's picture
        || a==0x8003A46Cu||a==0x80029BB4u||a==0x80039864u||a==0x80039C50u||a==0x8003A77Cu||a==0x80066384u;   // draws by itself
}
bool vita_frame(ppc::Ctx&); void views_wait(ppc::Ctx&,uint32_t); bool views_arcs(ppc::Ctx&); void views_read(ppc::Ctx&,uint32_t); bool views_copy_clear(ppc::Ctx&); void views_wait_picture(ppc::Ctx&,uint32_t); void views_wait_effects(ppc::Ctx&); bool views_own_effects(ppc::Ctx&); bool views_thread(const ppc::Ctx&); bool views_effects(ppc::Ctx&,uint32_t); bool views_top_layer(ppc::Ctx&); void views_new_step(ppc::Ctx&); void views_before_input(ppc::Ctx&);
#define UC_DRAW_ENTRY(a) if constexpr (views_wait_entry(a)) views_wait(c,a); if constexpr (views_picture_entry(a)) views_wait_picture(c,a); if constexpr ((a)==0x803455E0u) views_wait_effects(c); if constexpr ((a)==0x800AA140u) { if (views_own_effects(c)) return; } if constexpr ((a)==0x802855C8u) { if (views_copy_clear(c)) return; } if constexpr ((a)==0x8015F27Cu || (a)==0x8011FB6Cu || (a)==0x801218B0u) views_read(c,a); if constexpr ((a)==0x8003A900u || (a)==0x800F323Cu || (a)==0x801AEF8Cu || (a)==0x800503D0u || (a)==0x80215CD8u || (a)==0x801CC230u) { if (views_effects(c,a)) return; } if constexpr ((a)==0x80158208u) views_new_step(c); if constexpr ((a)==0x8003C6C4u) views_before_input(c); if constexpr ((a)==0x802160F8u) { if (views_top_layer(c)) return; } if constexpr ((a)==0x8003F674u) { if (vita_frame(c)) return; } if constexpr ((a)==0x8015FE34u) { if (views_arcs(c)) return; } if constexpr ((a)==0x8004A3CCu || (a)==0x801582C8u) { if (views_thread(c)) return; }
#define UC_ARRAY_ENTRY(a) if constexpr ((a)==0x80289B34u || (a)==0x80289C2Cu) { if (vita_list_array(c,(a)==0x80289C2Cu)) return; }
#else
#define UC_ARRAY_ENTRY(a)
#define UC_DRAW_ENTRY(a)
#endif
// The rigid bodies' step may be running beside the game (runtime/hle/physics_split.h): these wait for it.
constexpr bool physics_wait_entry(uint32_t a) { return a==0x801BC280u||a==0x8003A864u||a==0x8003D1ACu||(a>=0x800E0000u&&a<0x800F2B00u)||(a>=0x80115000u&&a<0x8011A000u); }
void physics_wait(ppc::Ctx&);
// The hit meshes may be moving beside the game (runtime/hle/hit_mesh_split.h): 800A41C4 moves one, the others wait for all. 8003A900 waits last, on the thread that runs it.
constexpr bool hit_mesh_wait_entry(uint32_t a) { return a==0x8003E534u||a==0x800A3280u||a==0x800A39C0u||a==0x800A4144u||a==0x8003D1ACu; }
bool hit_mesh_beside(ppc::Ctx&); void hit_mesh_wait(ppc::Ctx&);
bool vita_euler_matrix(ppc::Ctx&);
bool vita_model_group(ppc::Ctx&);
bool model_gate(ppc::Ctx&,uint32_t);
bool model_no_locked_cache(ppc::Ctx&);
bool model_scratch(ppc::Ctx&,uint32_t);
void model_rotation(ppc::Ctx&,int pointer);
// sound events, random numbers, the start of a sound stream, thread wake-ups, a system mutex: runtime/hle/model_split.h
constexpr bool model_gate_entry(uint32_t a) { return a==0x8016E24Cu||a==0x80291D94u||a==0x803976ACu||a==0x802626A8u||a==0x8026A514u||a==0x802A679Cu; }
constexpr bool model_scratch_entry(uint32_t a) { return a==0x8037A580u||a==0x8037A58Cu||a==0x8037A59Cu||a==0x8037A5A8u||a==0x8037A5B4u||a==0x8037A5C0u||a==0x80056360u||a==0x80056368u||a==0x80137A60u||a==0x80137A70u||a==0x80137A80u||a==0x80137A94u||a==0x80137AA0u; }
#define UC_MODEL_ENTRY(a) if constexpr ((a)==0x80380EC8u) { if (vita_model_group(c)) return; } if constexpr (model_gate_entry(a)) { if (model_gate(c,a)) return; } if constexpr ((a)==0x803B6368u) { if (model_no_locked_cache(c)) return; } if constexpr ((a)==0x8013939Cu || (a)==0x8013932Cu) model_rotation(c,(a)==0x8013939Cu?3:4); if constexpr (model_scratch_entry(a)) { if (model_scratch(c,a)) return; }
#define UC_EULER_ENTRY(a) if constexpr ((a)==0x800A41C4u) { if (hit_mesh_beside(c)) return; } if constexpr (hit_mesh_wait_entry(a)) hit_mesh_wait(c); if constexpr (physics_wait_entry(a)) physics_wait(c); UC_MODEL_ENTRY(a) if constexpr ((a)==0x803949B8u) { if (vita_euler_matrix(c)) return; }
#define UC_LAST_ENTRY(a) if constexpr ((a)==0x8003A900u) hit_mesh_wait(c);
#else
#define UC_EULER_ENTRY(a)
#define UC_LAST_ENTRY(a)
#define UC_ARRAY_ENTRY(a)
#define UC_DRAW_ENTRY(a)
#endif
#define UC_ENTER(a) UC_FN_COUNT_HOOK(a) UC_MT_SCOPE(a) auto uc_prompt_scope=uc::prompt_scope<a>(c); auto uc_audio_scope=uc::audio_start_scope<a>(c); auto uc_post_scope=uc::mods::post_scope<a>(c); do { if constexpr((a)==0x80049D64u)uc::audio_wait_ready(c); if constexpr((a)==0x80068DD8u)uc::audio_gap_audit_request(c); if constexpr((a)==0x802E3C10u || (a)==0x802E3C94u)uc::audio_gap_audit_wpad(c,a); if constexpr((a)==0x800676A0u)uc::game_event_probe(c); if constexpr((a)==0x8038BC60u || (a)==0x803CFA84u)uc::picture_entry_probe(c,a); if constexpr((a)==0x8038AEB0u)uc::layout_entry_probe(c); if (uc::mods::hook_enter<a>(c)) return; UC_EULER_ENTRY(a) UC_DRAW_ENTRY(a) UC_ARRAY_ENTRY(a) UC_LAST_ENTRY(a) } while(0)
#endif
