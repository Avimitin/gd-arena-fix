#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <span>
#include <stdexcept>
#include <string_view>
#include <vector>
namespace gd::target {
template <size_t Capacity> struct ByteSequence {
    std::array<uint8_t, Capacity> storage{};
    size_t length = 0;
    static constexpr uint8_t nib(char c) {
        return (c >= '0' && c <= '9')   ? uint8_t(c - '0')
               : (c >= 'a' && c <= 'f') ? uint8_t(c - 'a' + 10)
               : (c >= 'A' && c <= 'F') ? uint8_t(c - 'A' + 10)
                                        : throw "bad hex";
    }
    constexpr ByteSequence(std::initializer_list<uint8_t> values) : length(values.size()) {
        (void)(length > Capacity && (throw "overflow", 0));
        size_t i = 0;
        for (auto v : values)
            storage[i++] = v;
    }
    constexpr ByteSequence(const char* hex) {
        size_t n = 0;
        while (hex[n])
            ++n;
        length = (n % 2 || n / 2 > Capacity) ? throw "overflow" : n / 2;
        for (size_t i = 0; i < length; ++i)
            storage[i] = uint8_t((nib(hex[i * 2]) << 4) | nib(hex[i * 2 + 1]));
    }
    std::vector<uint8_t> copy() const {
        return {storage.begin(), storage.begin() + length};
    }
};
using Bytes = ByteSequence<40>;
struct Site {
    uintptr_t address;
    Bytes signature;
};
struct DMClockRead {
    Site site;
    uint8_t destination;
};
struct Patch {
    uintptr_t address;
    Bytes before, after;
};
struct AutoplayPatch {
    uintptr_t address;
    ByteSequence<118> before, after;
};
inline constexpr size_t autoplay_feedback_index = 6;
struct EventSite {
    Site site;
    uint32_t tick;
};
struct BranchEvent {
    Site site;
    uint32_t tick;
    uintptr_t yes, no;
};
enum class CounterForm {
    IncMemory,
    IncEax,
    IncEcx,
    IncR8,
    LeaEaxEcx,
    LeaEaxEdx,
    IncEaxSetEbx,
    IncEaxCmpEsi2,
    IncEcxCmp60,
    DecEax,
    DecEaxEcx,
    LeaEaxR8,
    IncMemoryLoadEax,
    IncMemoryRestoreRbp,
    IncMemoryCall,
    IncMemoryCmp,
    IncR8LoadRdx,
    IncEcxStoreR8
};
enum class CounterBase { Global, Rdi, Rbx, R13, R14 };
struct CounterStep {
    Site site;
    uintptr_t value, identity;
    CounterForm form;
    CounterBase base = CounterBase::Global;
    uintptr_t auxiliary = 0;
};
enum class EntryRegister { None, Rax, Rcx, R8, Rbx, Rsi, Rdi, R14, R15, Rbp };
enum class EntryTail { None, MagicEax, BeforeDecR8, IndexRdi, CmpEdi, SaveR12CmpEdi };
struct EntryStep {
    Site site;
    EntryRegister base;
    ptrdiff_t offset;
    EntryRegister output;
    EntryTail tail = EntryTail::None;
};
struct EntryDisplay {
    Site site;
    EntryRegister player;
    uintptr_t skip;
};
enum class FrameLabelRegister { Rax, Rsi, Rdi, R14 };
enum class FrameEventTail { None, StackRbx, ZeroR8, Call };
struct FrameEventSite {
    Site site;
    uintptr_t object, no, call;
    FrameLabelRegister label;
    FrameEventTail tail;
    size_t stack_offset = 0;
};
enum class FrameQueryForm { RestoreRsi, IndirectLabel, RegisterLabel };
struct FrameQuerySite {
    Site site;
    size_t restore_rsi = 0;
    FrameQueryForm form = FrameQueryForm::RestoreRsi;
    uintptr_t no = 0;
    ptrdiff_t label_offset = 0;
};
struct RoutingProfile {
    unsigned window_query_ordinal;
    uintptr_t window_query_import, window_literal, window_topology_call, window_topology_return, window_style_call,
        window_style_return;
    Site window_topology_branch, window_style_branch;
    uintptr_t role_table, record_vector, record_count, params_array, device_object;
    Site acquire;
    uintptr_t acquire_get_swapchain_return;
    Site rebuild, release_presentation, output_init, teardown, input_wndproc, input_touch;
    uintptr_t touch_scale_x, touch_scale_y;
};
struct SectionLayout {
    uint32_t rva, virtual_size, characteristics;
};
struct ImageBuild {
    uint32_t code_size, entrypoint, image_size, avs_init, avs_main, codeview_rva;
    std::array<uint8_t, 24> codeview_id;
    std::span<const SectionLayout> sections;
};
struct Profile {
    const char* name;
    std::string_view sha256;
    ImageBuild build;
    uintptr_t preferred_base;
    Site present, frame, audio, song_filter;
    std::array<EntryStep, 30> entry_steps;
    std::array<EntryDisplay, 11> entry_displays;
    Site entry_warning;
    uintptr_t entry_owner, entry_display, entry_warning_skip, entry_confirm_update, entry_confirm_ticks,
        entry_touch_enabled, entry_input;
    Site menu_update0, menu_update1, menu_update2, menu_set, menu_clear, play_timer, animation_update, animation_sample,
        animation_draw, sprite_update, gameplay_visual, dm_sprites, gf_sprites, note_batch, note_position, note_draw;
    std::array<uintptr_t, 6> note_position_returns;
    std::array<DMClockRead, 5> dm_clock_reads;
    uintptr_t dm_clock_raw;
    Site font_projection_constants;
    uintptr_t font_projection_constants_return;
    Site cursor_call;
    Patch frame_wait, play_decrement, live2d_menu, live2d_alternate, live2d_inline, side_copy_left, side_copy_right,
        side_composite_copy, composite_left, composite_right, live2d_group_left, live2d_group_right,
        live2d_screen_table_lo, live2d_screen_table_hi, live2d_group_placement1, live2d_group_placement2,
        live2d_group_placement3, live2d_group_placement5, live2d_group_main, live2d_group_touch, live2d_group_canvas_a,
        live2d_group_canvas_b, live2d_group_generic;
    uintptr_t raw_cursor, afp_return, afp_import, audio_format, audio_main, audio_alternate, song_previous, song_raw,
        song_output, scene_pointer, menu_subtick, menu_seconds, menu_paused, play_mode, play_ticks, play_paused,
        game_mode_pointer, dm_effects, dm_judgments, note_options, machine_class, song_reset;
    Site filter_division0, filter_division1;
    uintptr_t constant_60, constant_afp, menu_previous, menu_hold, menu_ui0, menu_ui1, service_pause, debug_pause,
        countdown_beep, keysound, audio_states, audio_object, audio_timestamp, audio_epoch, audio_clock_import,
        voice_tree, voice_channels, song_state, memset_import, menu_character_builder, alternate_character_builder,
        menu_character_vector, saved_characters, sprite_records, gf_sprite_records, nested_sprite_record,
        audit_song_scene, audit_drum_worker;
    Site song_start, lights, bookkeeping, light_pattern;
    Patch song_delay_increment, bookkeeping_cadence;
    uintptr_t song_start_state, song_start_delay, session_age, report_age, color_phase, light_age, light_color,
        light_brightness, bookkeeping_return, light_mode, light_enabled, light_device, light_rgb_output,
        light_pattern_output, light_brightness_output, light_pattern_enabled, light_pattern_mode, light_pattern_index;
    Site secondary_update, secondary_at20, secondary_age_step, secondary_countdown0, secondary_countdown1;
    uintptr_t secondary_at20_yes, secondary_at20_no, secondary_player_base, secondary_service_mode,
        secondary_input_object, secondary_exit;
    std::array<uintptr_t, 6> secondary_inputs;
    Site lobby_update, match_update;
    std::array<Patch, 5> network_steps;
    uintptr_t lobby_active, lobby_state, lobby_age, match_active, match_state, match_age, chat_age, chat_send_age,
        network_connection, network_nodes, network_restart, network_break;
    Site secondary_at20_body;
    std::array<Site, 10> preview_steps;
    Site preview_countdown;
    uintptr_t preview_event, preview_next;
    std::array<Site, 3> preview_samples;
    Site hit_effect_short, hit_effect_long;
    std::array<uintptr_t, 3> audit_scene_tables;
    std::array<uintptr_t, 5> audit_scene_records;
    std::array<uintptr_t, 4> audit_scene_factories;
    Site tally_update, tally_step, tally_numbers;
    std::array<EventSite, 6> tally_events;
    uintptr_t tally_age, tally_state, tally_enabled, tally_number_next, tally_targets, tally_values,
        tally_sound_options, player_active;
    Site option_repeat;
    std::array<Site, 3> speed_steps;
    Site speed_sample;
    uintptr_t option_object, option_keys, option_modifiers, option_speed_update, option_speed_value;
    std::array<Site, 4> controller_time_reads;
    std::array<Site, 2> sprite_inline;
    uintptr_t dm_sprite_next, gf_sprite_next;
    Site result_begin, result_end, result_sound_step;
    std::array<EventSite, 13> result_events;
    std::array<uintptr_t, 4> result_event_yes, result_event_no;
    std::array<Site, 3> result_periods, result_countdowns;
    std::array<Site, 4> result_countups;
    uintptr_t result_age, result_state, result_color, result_color_mode, result_update, result_request,
        result_request_active, overlay_age, result_request_code, result_request_kind, result_countup0, result_countup1,
        result_gauges, result_gauge_targets, result_sound_queue, result_skip_input, result_sound_enqueue,
        result_gauge_update, result_countup_update0, result_countup_update1, result_countdown_update,
        result_gauge_dm_goal, result_gauge_gf_goal, result_color_yes, result_color_no, result_guitar_flag,
        result_game_stage;
    Site battle_begin, battle_step, battle_end, battle_cue_sequence, battle_roulette, battle_awards, battle_exit_step;
    std::array<BranchEvent, 10> battle_events;
    std::array<Site, 2> battle_numbers, battle_number_cues;
    std::array<Site, 3> battle_countdowns, battle_countdown_cues;
    uintptr_t battle_update, battle_age, battle_state, battle_exit_age, battle_outer_state, battle_dispatch,
        battle_dispatch_default, battle_cue_yes, battle_cue_no;
    std::array<uintptr_t, 2> battle_number_next, battle_number_cue_yes, battle_number_cue_no;
    uintptr_t battle_roulette_yes, battle_roulette_no, battle_roulette_after, battle_roulette_goal,
        battle_roulette_start, battle_roulette_value, battle_awards_stock, battle_awards_sound, battle_awards_next,
        battle_player, battle_awards_values, battle_awards_pending, battle_counter0, battle_scores,
        battle_countdown_last_yes, battle_countdown_last_no, battle_intro_idle, battle_intro_late, battle_intro_object,
        animation_label, label_in;
    std::array<uintptr_t, 3> battle_renderers;
    Site gf_effect_step, combo_effect_step, gf_number_step;
    uintptr_t gf_number_next, gf_number_native_start;
    Site shutter_fade, end_event, end_step, hud_phase_step, hud_countdown_step;
    std::array<Site, 3> effect_age_steps;
    std::array<uintptr_t, 3> effect_ages;
    uintptr_t gf_effect_age, gf_effect_next, combo_effect_age, shutter_object, shutter_update, shutter_fades,
        shutter_colors, end_update, end_age, end_enabled, end_gauge, hud_age, hud_countdowns;
    std::array<uintptr_t, 2> end_inputs;
    uintptr_t shutter_objects, end_object, animation_label_lookup;
    Site gf_overlay_hold, gf_overlay_hit;
    std::array<Site, 3> gf_overlay_counters;
    std::array<Site, 4> gf_overlay_fades;
    uintptr_t gf_overlay_update, gf_overlay_records, gf_overlay_hold_value, gf_overlay_hold_alpha,
        gf_overlay_hold_identity, gf_overlay_hold_next;
    std::array<uintptr_t, 3> gf_overlay_counter_values, gf_overlay_counter_identities;
    std::array<uintptr_t, 2> gf_overlay_alphas, gf_overlay_fade_next;
    uintptr_t gf_overlay_counter_object, gf_overlay_hit_value, gf_overlay_hit_next, gf_overlay_step, gf_overlay_scratch;
    std::array<uintptr_t, 3> gf_overlay_controls;
    Site song_load_timeout, song_disconnect_age, song_phase_age, song_ready_gate;
    std::array<Site, 4> song_local_waits;
    std::array<Site, 2> song_hold_steps, song_exit_steps;
    Site song_post_delay, song_progress_delay, song_end_timeout, song_network_age, song_visual_age, song_intro_age;
    uintptr_t song_controller_object, song_exit_age, song_post_age, song_progress_age, song_network_wait,
        song_visual_phase, song_intro_wait, song_ready_yes, song_ready_no, song_controller_update;
    Site judgment_cooldown_step, judgment_hold_step, judgment_feedback_step, service_light_step;
    Site guitar_play_update, guitar_pick_judge, guitar_read_frets;
    uintptr_t judgment_instrument, judgment_charts, judgment_options, judgment_last_note;
    std::array<AutoplayPatch, 14> autoplay_patches;
    uintptr_t autoplay_wail;
    std::array<Site, 3> service_dialog_steps, service_io_steps;
    std::array<Site, 2> service_word_steps, service_poll_steps;
    uintptr_t judgment_cooldown, judgment_hold, service_light_age, service_dialog_age, service_dialog_state,
        service_dialog_resource;
    std::array<uintptr_t, 2> service_words, service_dialog_updates, service_poll_updates, service_poll_yes,
        service_poll_no, service_dialog_limits;
    uintptr_t service_poll_age, service_poll_disabled, service_poll_enabled, service_poll_output, service_io_next;
    std::array<CounterStep, 74> system_counters;
    uintptr_t handshake_update, handshake_state, handshake_age, request_scene_update, request_scene_active,
        request_scene_state, request_scene_age, request_scene_total, request_scene_status, hold_scene_update,
        hold_scene_controller, hold_scene_input, scene_abort, service_gesture, service_gesture_state,
        service_gesture_age, service_gesture_edges;
    Site tutorial_begin, tutorial_end, tutorial_phase_step, tutorial_gauge;
    std::array<EventSite, 30> tutorial_events;
    std::array<Site, 6> tutorial_countdowns;
    uintptr_t tutorial_state, tutorial_remaining, tutorial_position, tutorial_pause, tutorial_gauge_next,
        tutorial_update, tutorial_narration, tutorial_sound, tutorial_players, tutorial_input_delay;
    std::array<size_t, 6> tutorial_countdown_offsets;
    size_t tutorial_player_stride, tutorial_gauge_target_distance, tutorial_next_effect_distance;
    std::array<uint32_t, 2> tutorial_pause_states, tutorial_pause_boundaries;
    Site tutorial_practice_cue;
    uintptr_t tutorial_practice_cue_yes, tutorial_practice_cue_no, tutorial_practice_cue_native;
    size_t tutorial_practice_saved_r13;
    Site summary_step, summary_event;
    std::array<Site, 8> summary_periods;
    uintptr_t summary_age, summary_state, summary_overall, summary_event_yes, summary_event_no, summary_update,
        summary_sound, summary_skip, summary_row_display, summary_digit_display, summary_rows, summary_row_targets,
        summary_total_target, summary_player;
    size_t summary_row_stride;
    Site qc_schedule, card_error_step, card_error_period;
    std::array<Site, 2> qc_native_steps;
    uintptr_t qc_age, qc_phase, qc_brightness, qc_due, qc_idle, qc_update, qc_sound_ready, qc_audio_state,
        card_error_age, card_error_due, card_error_idle;
    Site mini_age, mini_player_atlas, mini_enemy_atlas, mini_debris_atlas, mini_debris_motion, mini_bursts, mini_banner,
        mini_hurt, mini_fall, mini_player_velocity, mini_player_motion, mini_enemy_intro, mini_enemy_spawn,
        mini_enemy_death, mini_particle0, mini_particle1, mini_particle2, mini_particle3, mini_spin;
    uintptr_t mini_player_atlas_next, mini_enemy_atlas_next, mini_debris_atlas_next, mini_bursts_next, mini_banner_next,
        mini_hurt_next, mini_hurt_wait, mini_fall_next, mini_enemy_next, mini_enemy_death_due, mini_enemy_death_next,
        mini_particle2_next, mini_particle3_next, mini_spin_next, mini_update, mini_player_update, mini_enemy_update,
        mini_particle_update, mini_debris_speed, mini_particle_speed, mini_particle_target, mini_particle_divisor,
        mini_spin_low, mini_spin_high, mini_banner_scale, mini_banner_rotation, mini_gravity, mini_floor,
        mini_exit_floor, mini_enemy_bound, mini_enemy_drift, mini_enemy_target, mini_enemy_reset_x, mini_game_kind,
        mini_input_enabled, mini_shot_input;
    Site card_timeout_step, card_alternate_step;
    ptrdiff_t card_timeout_offset;
    uintptr_t card_update, card_pump, card_error_update, card_slots, card_count;
    size_t card_slot_stride, card_slot_age;
    std::array<Site, 8> arena_steps;
    std::array<bool, 8> arena_step_eax;
    Site arena_event, arena_gesture0, arena_gesture1, arena_voice_delay;
    uintptr_t arena_age, arena_state, arena_gesture_age0, arena_gesture_age1, arena_gesture_count0;
    std::array<FrameEventSite, 13> frame_events;
    Site spinner_fade, spinner_step;
    uintptr_t spinner_age, spinner_alpha, spinner_visible, spinner_draw, spinner_draw_next, spinner_submit,
        spinner_setup, spinner_vertices, spinner_buffer_index, spinner_textures;
    size_t spinner_buffer_stride;
    Site dm_tutorial_begin, dm_tutorial_end, dm_tutorial_step, dm_tutorial_position_step, dm_tutorial_gauge,
        dm_tutorial_effect;
    std::array<EventSite, 35> dm_tutorial_events;
    std::array<Site, 7> dm_tutorial_periods;
    std::array<Site, 2> dm_tutorial_delays;
    std::array<Site, 3> dm_tutorial_demo;
    uintptr_t dm_tutorial_state, dm_tutorial_remaining, dm_tutorial_position, dm_tutorial_pause, dm_tutorial_phase,
        dm_tutorial_input_delay, dm_tutorial_feedback_delay, dm_tutorial_gauge_value, dm_tutorial_gauge_target,
        dm_tutorial_gauge_next, dm_tutorial_effect_next, dm_tutorial_end_next, dm_tutorial_input_next,
        dm_tutorial_update, dm_tutorial_narration, dm_tutorial_miss, dm_tutorial_objects, dm_tutorial_active,
        dm_tutorial_lights, dm_tutorial_clip_frame;
    std::array<uintptr_t, 9> dm_tutorial_inputs;
    ptrdiff_t dm_tutorial_effect_object_offset;
    Site result_panel_queue;
    uintptr_t result_panel_update, result_panel_state, result_panel_age, result_panel_phase, result_panel_queue_data;
    Site lifecycle_wait_begin, lifecycle_init_step, lifecycle_init_event;
    std::array<Site, 2> lifecycle_wait_steps, card_release_steps;
    uintptr_t lifecycle_wait_age, lifecycle_wait_state, lifecycle_wait_update, lifecycle_init_age, card_release_enabled;
    ptrdiff_t card_release_state_offset;
    Site card_release_end;
    uintptr_t card_release_object, card_release_age, card_release_update;
    Site selection_frame_cue;
    uintptr_t options_preview_update, options_preview_data, options_preview_seek, selection_frame_object,
        selection_frame_no;
    size_t options_preview_stride, options_preview_scroll_offset, options_preview_scroll_count,
        options_preview_repeat_offset, options_preview_repeat_count;
    uint32_t selection_frame_sound;
    std::array<FrameQuerySite, 4> frame_queries;
    std::array<Site, 2> overlay_age_steps;
    uintptr_t overlay_open_query, overlay_close_query;
    Site selection_request, selection_update;
    uintptr_t selection_owner, selection_index, selection_pending, movie_texture, movie_canvas, chart_level,
        chart_rookie, song_picture, texture_lookup, texture_names, texture_regions, texture_handles;
    Site selection_ready;
    uintptr_t selection_motion;
    uint32_t selection_ready_frame;
    const char *selection_idle_label, *selection_move_label;
    Site category_ready;
    uintptr_t category_motion, attract_state, common_action, entry_panel, entry_gate, volume_visible, volume_blocking,
        entry_step_p1, premium_timer, card_check_step, registration_step, pin_step, board_step, login_notice_step,
        entry_payment_update, entry_message, volume_enabled, volume_open, play_panel, play_sequence, play_frame,
        play_rules, restart_blocked;
    Site keypad_poll;
    uintptr_t cabinet_instrument, p1_instrument_input;
    Site guitar_skin_init, guitar_result_asset, guitar_result_panels, guitar_result_preference, guitar_result_lookup,
        guitar_result_root;
    uintptr_t guitar_result_live, guitar_result_common, result_find_child, result_set_texture, result_set_scale,
        result_set_offset, result_set_visible;
    Site guitar_mix_store;
    uintptr_t guitar_mix, guitar_p2_tilt;
    std::array<Site, 2> guitar_common_load;
    uintptr_t guitar_register;
    Site guitar_input_tail;
    std::array<Site, 2> guitar_card_readers;
    Site guitar_card_read;
    uintptr_t card_poll_hardware, card_start_read, card_read_ctrl_import, card_device_error_import;
    std::array<Site, 4> guitar_style;
    uintptr_t guitar_option_set;
    Site guitar_song_menu, guitar_open_options;
    uintptr_t guitar_options, guitar_editor_input, guitar_profile_playstyle;
    Site guitar_chart_confirm, guitar_phase_setup;
    uintptr_t guitar_confirm_frame, guitar_write_chart;
    Site guitar_line_position, guitar_editor_init;
    Site guitar_login_dispatch;
    uintptr_t guitar_login_next, guitar_input_fold;
    Site entry_single_store, guitar_layout_init, guitar_hit_dispatch, guitar_afp_init, guitar_afp_update,
        guitar_afp_attack;
    std::array<Site, 4> guitar_afp_fret;
    std::array<Site, 2> guitar_afp_grade;
    uintptr_t arena_lane, arena_find, arena_get, arena_set, arena_priority, arena_init, arena_options, arena_update,
        arena_grade, arena_miss, arena_attack, arena_fret;
    Site guitar_afp_hud_init, guitar_afp_end;
    uintptr_t arena_hud, arena_hud_init, arena_hud_show, arena_visibility, arena_end, arena_gauge, arena_score,
        arena_combo, arena_stats;
    uintptr_t arena_set_gauge, arena_set_danger, arena_set_score, arena_set_combo, arena_set_counts, arena_set_skill,
        arena_set_progress, arena_progress, arena_phase_init, arena_phase_update, arena_phase_history, guitar_play;
    uintptr_t guitar_layout, guitar_lane_origin, guitar_projection, entry_single_flag, entry_machine, entry_session,
        entry_count_begin, entry_count_end, entry_instrument_source;
    Site startup_texture, startup_probe_path, startup_retry;
    Patch startup_reader_success, startup_coin_delay;
    uintptr_t startup_phase, startup_group_phase, startup_queue, startup_machine_stage;
    Site boot_dispatch, boot_session, boot_data, session_peer, startup_fonts, glyph_measure, glyph_draw;
    uintptr_t boot_index, boot_session_state, glyph_import;
    Site boot_session_clock, boot_network, queue_service, queue_events, group_update;
    uintptr_t boot_session_age, network_phase, group_state, group_index, queue_events_busy;
    Site boot_machine;
    Patch machine_delay;
    Site boot_eamuse;
    uintptr_t eamuse_phase;
    Site cubism_read, cubism_release, cubism_model, cubism_draw, moc_check, game_alloc, game_string_free,
        drawable_count, drawable_flags, drawable_opacity, drawable_sizes, drawable_xy;
    Site dm_note_draw, dm_note_icons_draw, dm_note_icon_draw, note_quad_2d, note_quad_3d, sprite_batch_flush,
        sprite_d3d_flush;
    uintptr_t gf_note_regions, dm_note_regions, dm_note_remap;
    Site afp_clip_texture, dm_shutter_init, afp_texture_query, afp_bind_texture, afp_draw_prim, sprite_leaf_draw;
    uintptr_t gf_shutter_clips, gf_shutter_parents, dm_shutter_clips, gf_legacy_records;
    Site guitar_diff_input, song_select_update;
    uintptr_t p1_cabinet_input, p2_cabinet_input, p1_guitar_presses, p2_guitar_held, p2_guitar_presses,
        guitar_gesture_p1, guitar_gesture_p2, chart_confirmed;
    uintptr_t sprite_cached_tex_id, note_batch_tex_id, hit_effect_2d_table, hit_effect_2d_short_age,
        hit_effect_2d_long_age;
    Site hit_effect_3d_gf_update, hit_effect_3d_dm_update;
    uintptr_t hit_effect_3d_gf_data, hit_effect_3d_dm_data;
    std::array<Site, 19> guitar_audio_pan_checks;
    Site guitar_options_p2_slot;
    uintptr_t options_p2_active, options_preview_silent, options_preview_check;
    Site entry_message_hook, entry_touch_hit, entry_board_info, entry_plan_commit;
    uintptr_t entry_plan_skip;
    Site entry_session_guard;
    uintptr_t entry_session_allow, entry_board_names, entry_board_titles, entry_board_skills, session_boards,
        session_board_count;
    Site entry_abort_check;
    uintptr_t entry_abort_skip;
    Site startup_jacket_prewarm, entry_touch_hold;
    uintptr_t entry_touch_button_counts;
    RoutingProfile routing;
};

inline constexpr SectionLayout delta_sections[]{
    {0x1000, 0x5822bc, 0x60000020},    {0x584000, 0x250b9a, 0x40000040}, {0x7d5000, 0x3534f7bc, 0xc0000040},
    {0x35b25000, 0x37500, 0x40000040}, {0x35b5d000, 4, 0xc0000040},      {0x35b5e000, 0x6e0, 0x40000040},
    {0x35b5f000, 0x1e0, 0x40000040},   {0x35b60000, 0x7848, 0x42000040},
};
template <class T, class... Ts> constexpr std::array<T, sizeof...(Ts)> arr(Ts... xs) {
    return {{static_cast<T>(xs)...}};
}
using CF = CounterForm;
using CB = CounterBase;
using ER = EntryRegister;
using ET = EntryTail;
using FL = FrameLabelRegister;
using FT = FrameEventTail;
using FQ = FrameQueryForm;
inline constexpr auto cM = CF::IncMemory, cA = CF::IncEax, cC = CF::IncEcx, c8 = CF::IncR8, cAC = CF::LeaEaxEcx,
                      cAD = CF::LeaEaxEdx, cAB = CF::IncEaxSetEbx, cAS = CF::IncEaxCmpEsi2, cC6 = CF::IncEcxCmp60,
                      cDA = CF::DecEax, cDC = CF::DecEaxEcx, cA8 = CF::LeaEaxR8, cMA = CF::IncMemoryLoadEax,
                      cMB = CF::IncMemoryRestoreRbp, cMC = CF::IncMemoryCall, cMP = CF::IncMemoryCmp,
                      c8D = CF::IncR8LoadRdx, cC8 = CF::IncEcxStoreR8;
inline constexpr auto rN = ER::None, rA = ER::Rax, rC = ER::Rcx, r8 = ER::R8, rB = ER::Rbx, rS = ER::Rsi, rD = ER::Rdi,
                      r4 = ER::R14, r5 = ER::R15, rP = ER::Rbp;
inline constexpr auto tN = ET::None, tM = ET::MagicEax, t8 = ET::BeforeDecR8, tI = ET::IndexRdi, tC = ET::CmpEdi,
                      tS = ET::SaveR12CmpEdi;
inline constexpr auto bG = CB::Global, bD = CB::Rdi, bB = CB::Rbx, b3 = CB::R13, b4 = CB::R14;
inline constexpr auto fA = FL::Rax, fS = FL::Rsi, fD = FL::Rdi, f4 = FL::R14;
inline constexpr auto ftN = FT::None, ftB = FT::StackRbx, ft8 = FT::ZeroR8, ftC = FT::Call;
inline constexpr auto fqR = FQ::RestoreRsi, fqI = FQ::IndirectLabel, fqL = FQ::RegisterLabel;
inline constexpr auto va = [](uintptr_t x) { return x && x < 0x100000000ULL ? 0x180000000ULL + x : x; };
inline constexpr auto S = [](uintptr_t a, const char* h) { return Site{a, h}; };
inline constexpr auto SA = [](uintptr_t a, const char* h) { return Site{va(a), h}; };
inline constexpr auto PT = [](uintptr_t a, const char* b, const char* c) { return Patch{a, b, c}; };
inline constexpr auto AP = [](uintptr_t a, const char* b, const char* c) { return AutoplayPatch{va(a), b, c}; };
inline constexpr auto EV = [](uintptr_t a, const char* h, uint32_t t) { return EventSite{{va(a), h}, t}; };
inline constexpr auto CS = [](uintptr_t a, const char* h, uintptr_t v, uintptr_t id, CF f, CB b = bG,
                              uintptr_t aux = 0) {
    return CounterStep{{va(a), h}, b == bG ? va(v) : v, b == bG ? va(id) : id, f, b, b == bG ? va(aux) : aux};
};
inline constexpr auto C0 = [](uintptr_t a, const char* h, uintptr_t v, CF f, CB b = bG, uintptr_t aux = 0) {
    return CS(a, h, v, 0, f, b, aux);
};
inline constexpr auto ES = [](uintptr_t a, const char* h, ER b, ptrdiff_t off, ER out, ET t = tN) {
    return EntryStep{{va(a), h}, b, off, out, t};
};
inline constexpr auto ED = [](uintptr_t a, const char* h, ER p, uintptr_t skip) {
    return EntryDisplay{{va(a), h}, p, va(skip)};
};
inline constexpr auto FE = [](uintptr_t a, const char* h, uintptr_t o, uintptr_t n, uintptr_t cl, FL l, FT t,
                              size_t s = 0) { return FrameEventSite{{va(a), h}, va(o), va(n), va(cl), l, t, s}; };
inline constexpr auto FQS = [](uintptr_t a, const char* h, size_t r = 0, FQ f = fqR, uintptr_t n = 0, ptrdiff_t s = 0) {
    return FrameQuerySite{{va(a), h}, r, f, va(n), s};
};
inline constexpr auto BE = [](uintptr_t a, const char* h, uint32_t t, uintptr_t y, uintptr_t n) {
    return BranchEvent{{va(a), h}, t, va(y), va(n)};
};
inline constexpr auto DMR = [](uintptr_t a, const char* h, uint8_t d) { return DMClockRead{{va(a), h}, d}; };
inline constexpr auto aES = [](auto... xs) { return arr<EntryStep>(xs...); };
inline constexpr auto aED = [](auto... xs) { return arr<EntryDisplay>(xs...); };
inline constexpr auto aEV = [](auto... xs) { return arr<EventSite>(xs...); };
inline constexpr auto aCS = [](auto... xs) { return arr<CounterStep>(xs...); };
inline constexpr auto aBE = [](auto... xs) { return arr<BranchEvent>(xs...); };
inline constexpr auto aFE = [](auto... xs) { return arr<FrameEventSite>(xs...); };
inline constexpr auto aFQ = [](auto... xs) { return arr<FrameQuerySite>(xs...); };
inline constexpr auto aDM = [](auto... xs) { return arr<DMClockRead>(xs...); };
inline constexpr auto aS = [](auto... xs) { return arr<Site>(xs...); };
inline constexpr auto aU = [](auto... xs) { return arr<uintptr_t>(xs...); };
inline constexpr auto aP = [](auto... xs) { return arr<Patch>(xs...); };
inline constexpr auto aAP = [](auto... xs) { return arr<AutoplayPatch>(xs...); };

inline constexpr Profile delta(
    "GITADORA Delta M32-007-2025122301", "0ed4aabc75f5bd997c237759d5fcf17143aa69073110b5c9235d1515cf0fd32c",
    ImageBuild(0x582400, 0xec980, 0x35b68000, 0x147e60, 0x147c00, 0x6948f0,
               arr<uint8_t>(0x52, 0x53, 0x44, 0x53, 0xd5, 0x2a, 0x63, 0x30, 0x71, 0x92, 0x60, 0x49, 0xb5, 0xe8, 0xad,
                            0x2a, 0xc9, 0x18, 0x84, 0x73, 0x01, 0x00, 0x00, 0x00),
               delta_sections),
    0x180000000, S(0x180420360, "48895c2408574883ec30"), S(0x1801A3910, "488bc44c89401848894808"),
    S(0x1801B60F0, "48895c240848896c2410"), S(0x180286EC0, "48895c2418574883ec20"),
    aES(ES(0x2bacd7, "ffc9890bb889888888", rB, 0x0, rC, tM), ES(0x2bbaca, "468b843fc0c90830", r4, -0x4, r8, t8),
        ES(0x2bbe15, "468b843fc0c90830", r4, -0x4, r8, t8), ES(0x2bc59a, "ffc9894f04", rD, 0x4, rC),
        ES(0x2bc858, "ffc9894f04", rD, 0x4, rC), ES(0x2bd7d2, "41ffc8448903", rB, 0x0, r8),
        ES(0x2bdc36, "ff0bb889888888", rB, 0x0, rN, tM), ES(0x2bf909, "41ffc8448906", rS, 0x0, r8),
        ES(0x2bfe10, "ff0caf488d3caf", rD, 0x0, rN, tI), ES(0x2c1be8, "ff4e04397e04", rS, 0x4, rN, tC),
        ES(0x2c1f16, "448be0ff0e393e", rS, 0x0, rN, tS), ES(0x2bb6ba, "42ff8c3fc0c90830", r4, -0x4, rN),
        ES(0x2bb6cd, "42ff8c3fc0c90830", r4, -0x4, rN), ES(0x2bb84c, "42ff8c3fc0c90830", r4, -0x4, rN),
        ES(0x2bb87c, "42ff8c3fc0c90830", r4, -0x4, rN), ES(0x2bb8a5, "42ff8c3fc0c90830", r4, -0x4, rN),
        ES(0x2bb8ff, "42ff8c3fc0c90830", r4, -0x4, rN), ES(0x2bba93, "ffc84289843fc0c90830", r4, -0x4, rA),
        ES(0x2bcc3e, "ffc8894708", rD, 0x8, rA), ES(0x2bd099, "ffc8894708", rD, 0x8, rA),
        ES(0x2bda4c, "ffc8894304", rB, 0x4, rA), ES(0x2bdb69, "ffc8894304", rB, 0x4, rA),
        ES(0x2bdba4, "ffc8894304", rB, 0x4, rA), ES(0x2bf764, "ffc889861c030000", rS, 0x31c, rA),
        ES(0x2bf837, "ffc889861c030000", rS, 0x31c, rA), ES(0x2c0ca0, "ffc88986ac010000", rS, 0x1ac, rA),
        ES(0x2c123f, "ffc88986ac010000", rS, 0x1ac, rA), ES(0x2c209e, "ffc88986ac010000", rS, 0x1ac, rA),
        ES(0x2c20d2, "ffc88986ac010000", rS, 0x1ac, rA), ES(0x2c1746, "ff8eac010000", rS, 0x1ac, rN)),
    aED(ED(0x2bacf3, "83f93b7507", rS, 0x2bacff), ED(0x2bbafa, "83f93b750f", rS, 0x2bbb0e),
        ED(0x2bbe45, "83f93b750f", rS, 0x2bbe59), ED(0x2bc5b7, "83f93b7507", rS, 0x2bc5c3),
        ED(0x2bc875, "83f93b7507", rS, 0x2bc881), ED(0x2bd7f5, "83f93b750a", rS, 0x2bd804),
        ED(0x2bdc58, "83f93b751f", rS, 0x2bdc7c), ED(0x2bf92c, "83f93b750b", r4, 0x2bf93c),
        ED(0x2bfe37, "83f93b751c", rP, 0x2bfe58), ED(0x2c1cb1, "83f93b7508", r5, 0x2c1cbe),
        ED(0x2c2064, "83f93b7508", r5, 0x2c2071)),
    S(0x1802C1C75, "817e04b0040000750b"), 0x1AFFC9108, 0x1802C6650, 0x1802C1C89, 0x1802BFDE0, 0x1B008CB50, 0x182F4A204,
    0x18023F730, S(0x180280FE0, "4883ec28b901000000"), S(0x180281170, "4883ec28b901000000"),
    S(0x1802D46E0, "4883ec28b901000000"), S(0x180281320, "40534883ec408d4101"), S(0x180281440, "33d2488d0d779ee02f"),
    S(0x1801F3170, "4883ec2848897c2420"), S(0x180185E70, "4885c90f841f020000"), S(0x1801869D0, "48895c2408574883ec30"),
    S(0x180185230, "488b81a8000000488bd1"), S(0x1803B8120, "4883ec284c8b094c8bc1"),
    S(0x180289EF0, "4883ec38833d7ddc690203"), S(0x1803B81C0, "4883ec284c8d054fce5300"),
    S(0x1803B8290, "4883ec28488b0dd5d05300"), S(0x1803C06E0, "4c8bdc555741574881eca0000000"),
    S(0x1803C0350, "488bc4488968185657415441564157"), S(0x1803BFCB0, "488bc45741544155415641574881ecf0000000"),
    aU(0x1803C08A7, 0x1803C0917, 0x1803C0946, 0x1803C0975, 0x1803C09A4, 0x1803C09D3),
    aDM(DMR(0x3bad27, "c5fa103d29efc02f", 7), DMR(0x3bb241, "c5fa103d0feac02f", 7),
        DMR(0x3bb639, "c5fa103517e6c02f", 6), DMR(0x3bc769, "c5fa1035e7d4c02f", 6),
        DMR(0x3bcf20, "c57a100d30cdc02f", 9)),
    0x1AFFC9C58, S(0x1800E501F, "33d2488bcbc5f877ff90f0020000"), 0x1800E502D, S(0x1801B6152, "e889eefaff"),
    PT(0x1801A39F1, "ff1589153e00482b05ba33bf144883f80e7310b90e000000482bc87406ff15c4143e00",
       "9090909090909090909090909090909090909090909090909090909090909090909090"),
    PT(0x1801F31B5, "ffc88905f7497302", "90908905f7497302"), PT(0x180306192, "8bfa8bd9", "31ff31db"),
    PT(0x180288DB4, "8bfa8bd985c9", "31ff31db85db"),
    PT(0x18028B29B, "8b3d13706a028b1d09706a02", "31ff9090909031db90909090"),
    PT(0x180176E42, "833d4776760001", "e9270100009090"),
    PT(0x180176FF5, "b902000000e8f1030000", "e9910000009090909090"), PT(0x180176D88, "4885ed742d", "e95f000000"),
    PT(0x180176D88, "4885ed742d", "4885edeb2d"), PT(0x180176DBA, "4885ff742d", "4885ffeb2d"),
    PT(0x1801B5A70, "40534883ec20", "c39090909090"), PT(0x1801B5A40, "40534883ec20", "c39090909090"),
    PT(0x18066A5E0, "000f000070080000380400008007000038040000800700002003000000050000",
       "000f000070080000380400008007000038040000800700002003000000050000"),
    PT(0x180669460, "e60c000038040000f00f000080070000", "e60c000038040000f00f000080070000"),
    PT(0x180669340, "0100000001000000", "0100000001000000"), PT(0x180669370, "0200000002000000", "0200000002000000"),
    PT(0x180669350, "0300000001000000", "0300000001000000"), PT(0x180669380, "0500000002000000", "0500000002000000"),
    PT(0x1801B5AA0, "40534883ec20", "40534883ec20"), PT(0x1801B5A10, "40534883ec20", "40534883ec20"),
    PT(0x1801B59E0, "40534883ec20", "40534883ec20"), PT(0x1801B59B0, "40534883ec20", "40534883ec20"),
    PT(0x1801B5AD0, "48895c2408574883ec20", "48895c2408574883ec20"), 0x180164FE0, 0x1801A3F3B, 0x180584AF8, 0x195E369A8,
    0x195E36C20, 0x195E36C24, 0x1B008B42C, 0x1B008B438, 0x1B008B430, 0x1808C23B8, 0x1B008B2C0, 0x1B008B2C4, 0x1B008B2CC,
    0x182927BB0, 0x182927BB4, 0x182927BB8, 0x1808C2538, 0x182F55B98, 0x1B04C3784, 0x1808C4A50, 0x182927B78, 0x180287190,
    S(0x180287060, "c5f25e1524193e00"), S(0x180287133, "c5f25e1551183e00"), 0x18066898C, 0x180668644, 0x1B008B2C8,
    0x1B008B2CD, 0x1B008B2D0, 0x1B008B2D8, 0x195EE8BC0, 0x18043F520, 0x1802810D0, 0x1801C3940, 0x195E36994, 0x1835F4168,
    0x195E36C08, 0x195E36C00, 0x180584F80, 0x1B09C7BC0, 0x1B0A67F1C, 0x1B008B3A0, 0x180584F30, 0x180306170, 0x180288DA0,
    0x182F3FF88, 0x1829322B0, 0x1808F5010, 0x1808F5370, 0x1808F53A0, 0x1802B5760, 0x180150F80,
    S(0x180287590, "48895c24084889742410574883ec40"), S(0x1800DAD00, "40534883ec208b0dc8f68100"),
    S(0x1801B9800, "40534883ec4048c7442430fe"), S(0x1800DA300, "4c8bdc4881ec78020000803d06008200"),
    PT(0x1802876E4, "ffc08905803de02f", "90908905803de02f"), PT(0x1801A3C5F, "7505e89a5b0100", "9090e89a5b0100"),
    0x1B008B440, 0x1B008B46C, 0x1AF5BAD48, 0x1AF5BAD78, 0x1AF6BEC40, 0x1808FA3CC, 0x1808FA3D8, 0x1808FA3C8, 0x1801A3C66,
    0x1808FA3D4, 0x1808FA3C7, 0x1835C2370, 0x1800DA280, 0x1800DA300, 0x1800DA200, 0x1808FA317, 0x1808FA3D0, 0x1808FA3B4,
    S(0x1803C7FE0, "405556574154415541564157"), S(0x1803C8433, "83f8140f8507010000"), S(0x1803C996D, "ff431c8b431c"),
    S(0x1803C8CA4, "ffc8894324"), S(0x1803C9238, "ffc8894324"), 0x1803C843C, 0x1803C8543, 0x1B070962C, 0x195EE8BB8,
    0x1800D3830, 0x1803888F0, aU(0x180663580, 0x1806635B0, 0x180663508, 0x180663550, 0x180663400, 0x180663448),
    S(0x1802685F0, "4c8bdc4881ec88000000"), S(0x18026B750, "4881ecc8000000488b05da985600"),
    aP(PT(0x180268971, "ffc0", "9090"), PT(0x180268A14, "ffc0", "9090"), PT(0x18026BADB, "ffc0", "9090"),
       PT(0x18026BE25, "ffc0", "9090"), PT(0x18026BE7E, "ff0568e7e12f", "909090909090")),
    0x1B008A60C, 0x1B008A610, 0x1B008A614, 0x1B008A120, 0x1B008A130, 0x1B008A134, 0x1B008A5EC, 0x1B008A5FC, 0x1B07097AC,
    0x1B07097B8, 0x1804474F0, 0x18026B080, S(0x1803C843C, "803db5cbba0200"),
    aS(SA(0x3d80a1, "41ff8c88c8490000"), SA(0x3d80bf, "41ff8c88cc490000"), SA(0x3d80dd, "41ff8c88d0490000"),
       SA(0x3d80fb, "41ff8c88d4490000"), SA(0x3d8119, "41ff8c88d8490000"), SA(0x3d8137, "41ff8c88dc490000"),
       SA(0x3d8155, "41ff8c88e0490000"), SA(0x3d8173, "41ff8c88e4490000"), SA(0x3d8191, "41ff8c88e8490000"),
       SA(0x3d81af, "41ff8c88ec490000")),
    S(0x1803D8298, "43ff0c0143833c01000f8fa901000043c7040158020000"), 0x1803D82AF, 0x1803D8450,
    aS(SA(0x3d7018, "c5fa2a8481c8490000"), SA(0x3d7122, "c5f22a8c81c8490000"), SA(0x3d7381, "c4c17a2a0401")),
    S(0x1803836AB, "ff03833b07"), S(0x180383831, "ffc041894048"), aU(0x1807D6830, 0x1807D7250, 0x1807D72B0),
    aU(0x1808C06F0, 0x1808C0970, 0x1808C09C0, 0x1808C0A10, 0x1808C0A60),
    aU(0x1805DC620, 0x1805DC6A0, 0x1805DBEB0, 0x1805DC700), S(0x1803ABA60, "488bc441554883ec60"),
    S(0x1803AC3C0, "ffc0443b2df7641130"), S(0x1803ABAF3, "44390d66691130"),
    aEV(EV(0x3abbc8, "833d916811305a", 90), EV(0x3abc0f, "833d4a6811306e", 110),
        EV(0x3abc58, "813dfe6711308c000000", 140), EV(0x3abcac, "813daa671130aa000000", 170),
        EV(0x3abcf8, "813d5e671130c8000000", 200), EV(0x3abd44, "393d16671130", 260)),
    0x1B04C2460, 0x1B04C28C0, 0x1808F65F9, 0x1803ABBB3, 0x1B04C28CC, 0x1B04C290C, 0x1808F6604, 0x1808F55CA,
    S(0x180389A20, "4883ec28488b059d985300"),
    aS(SA(0x389d13, "41fe8352100000"), SA(0x389e0b, "41fe8352100000"), SA(0x389ec5, "41fe8353100000")),
    S(0x1803899CA, "c5fa2ac0c5f259c8"), 0x1808C32C8, 0x1B04D50C0, 0x180663568, 0x180389CF0, 0x180389960,
    aS(SA(0x2019b2, "448b7a1841b9d0020000"), SA(0x20d00f, "8b791841b9d0020000"), SA(0x207afa, "f76318c1ea05"),
       SA(0x210b5b, "41f7671cc1ea03")),
    aS(SA(0x3b81e4, "41ff4006418b4006"), SA(0x3b82b1, "8b05c9d05300ffc0")), 0x1803B824E, 0x1803B8352,
    S(0x180396F2C, "4863052537bc02"), S(0x1803992F2, "ff058013bc02ff05c2f0bb02"), S(0x1803987DA, "83e8018903"),
    aEV(EV(0x38e187, "833d32a2bc0202", 2), EV(0x38e3f7, "833dc29fbc0202", 2), EV(0x38e817, "833da29bbc0202", 2),
        EV(0x38ecae, "833d0b97bc0202", 2), EV(0x38eeb6, "813d0095bc0299000000", 153),
        EV(0x38f1aa, "833d0f92bc020a", 10), EV(0x397056, "393d6413bc02", 1), EV(0x397792, "833d270cbc023c", 60),
        EV(0x39791c, "833d9d0abc023c", 60), EV(0x38e660, "83f9020f85c6000000", 2),
        EV(0x38ea8e, "83f8020f85c0000000", 2), EV(0x38eeee, "0f859e000000", 272), EV(0x38f3c6, "83f80a7534", 10)),
    aU(0x18038E669, 0x18038EA97, 0x18038EEF4, 0x18038F3CB), aU(0x18038E72F, 0x18038EB57, 0x18038EF92, 0x18038F3FF),
    aS(SA(0x390732, "3905887cbc02"), SA(0x3938a8, "3905124bbc02"), SA(0x398946, "83f90f0f852a010000")),
    aS(SA(0x38d9c8, "ffc8418984b4d022000083f801"), SA(0x38daaf, "ffc8418984b4e022000083f801"),
       SA(0x38db87, "ffc8418984b4d822000083f801")),
    aS(SA(0x38f7e7, "034b083bca"), SA(0x38f905, "42038c0b102300003bca"), SA(0x39070d, "418d04103bc1"),
       SA(0x39076b, "8d04118984abb8aaf502")),
    0x182F583C0, 0x182F5A658, 0x182F5A678, 0x182F5A67C, 0x180396EF0, 0x18038F3C0, 0x1AFEC38E0, 0x1AFEC38D8, 0x1AFEC38E4,
    0x182F5AA70, 0x182F5A6D8, 0x182F5A6C0, 0x182F5AAB0, 0x182F5AAC0, 0x182F5AAD0, 0x18038C670, 0x180395C30, 0x180390680,
    0x18038F4F0, 0x18038F870, 0x18038D8C0, 0x1808F6694, 0x1808F66AC, 0x18039894F, 0x180398A79, 0x1808F7271, 0x1808F5550,
    S(0x1803A41B4, "83ff0b0f87d6120000"), S(0x1803A560E, "41ffc0448905ecbd1130"), S(0x1803A5620, "8b0d36c61130"),
    S(0x1803A4290, "4183f82f7710"), S(0x1803A4D63, "4584ce0f8598000000"), S(0x1803A50E6, "4183f83c0f8efd000000"),
    S(0x1803A62DE, "ffc889052eb1113083f81e"),
    aBE(BE(0x3a4260, "453bc6752b", 1, 0x3a4265, 0x3a4290), BE(0x3a4408, "4183f83c0f8585000000", 60, 0x3a4412, 0x3a4497),
        BE(0x3a472d, "4183f83c0f8585000000", 60, 0x3a4737, 0x3a47bc),
        BE(0x3a4c2b, "4183f85a7575", 90, 0x3a4c31, 0x3a4ca6),
        BE(0x3a4cf1, "4183f9147d2a453bce751a", 1, 0x3a4cfc, 0x3a4d16),
        BE(0x3a4d21, "4183f91e7536", 30, 0x3a4d27, 0x3a4d5d), BE(0x3a4f1c, "4183f802755a", 2, 0x3a4f22, 0x3a4f7c),
        BE(0x3a4f7c, "4183f8167406", 22, 0x3a4f88, 0x3a4f82), BE(0x3a4f82, "4183f820752b", 32, 0x3a4f88, 0x3a4fb3),
        BE(0x3a4fb3, "4183f82a752b", 42, 0x3a4fb9, 0x3a4fe4)),
    aS(SA(0x3a4497, "448935b2d71130448bce"), SA(0x3a47bc, "448935b9d41130448bce")),
    aS(SA(0x3a4672, "413bc67530"), SA(0x3a497c, "413bc67530")),
    aS(SA(0x3a54ac, "44293595c91130"), SA(0x3a551c, "44293521c91130"), SA(0x3a558e, "412bc68905a9c81130")),
    aS(SA(0x3a54e0, "833d61c9113014"), SA(0x3a5550, "833dedc8113014"), SA(0x3a55ca, "83f814752a")), 0x1803A4180,
    0x1B04C1404, 0x1B04C140C, 0x1B04C1414, 0x1B04C1408, 0x1803A41BD, 0x1803A5493, 0x1803A42AC, 0x1803A42D7,
    aU(0x1803A4661, 0x1803A496B), aU(0x1803A4677, 0x1803A4981), aU(0x1803A46A7, 0x1803A49B1), 0x1803A4D6C, 0x1803A4E04,
    0x1803A4DDB, 0x1B04C1E28, 0x1B04C1E2C, 0x1B04C1E30, 0x1803A50F0, 0x1803A51C2, 0x1803A51ED, 0x1B04C1E10, 0x1B04C1CC4,
    0x1B04C1CD4, 0x1B04C1E40, 0x1B04C1C50, 0x1803A55CF, 0x1803A55F9, 0x1803A4D16, 0x1803A4D21, 0x1B04C14A8, 0x180184350,
    0x180636A00, aU(0x1803A38D0, 0x1803A2A80, 0x1803A2370), S(0x1803661AB, "8b0527d0be02"),
    S(0x18038427E, "ffc889057a555700"), S(0x18036f603, "8b5308448b33"), 0x18036f63e, 0x18036f5ac,
    S(0x1803B5981, "8b5604c5f857c0c5fa2ac2c5fa5ecf85c07e04c5ca5cc98d4201c5fa11490c89460483f80a"),
    S(0x1803B864D, "390da5ee5300"), S(0x1803B86D9, "ff0519ee5300"), S(0x1803A9357, "ffc025ff0f000089057c8b1130"),
    S(0x1803A82D6, "43ff8c3294224c30"),
    aS(SA(0x36f2af, "ff05e7a35800"), SA(0x3710ac, "ff050e865800"), SA(0x3b5911, "ff05a5de1030")),
    aU(0x1808F969C, 0x1808F96C0, 0x1B04C37BC), 0x182F531D8, 0x1803661D3, 0x1808F9800, 0x1808C49E8, 0x1803B57E0,
    0x1B04C37C0, 0x1808C91D0, 0x1803B8620, 0x1808F74F8, 0x1808F74FC, 0x1B4BC6504, 0x1B04C1EE0, 0x1B04C2294,
    aU(0x1801F8200, 0x1803B8570), 0x1B04C2F00, 0x1808F74D8, 0x1801843B0,
    S(0x1803621E4, "438b841ad8ca4b30c4817a10841a14cb4b30"), S(0x180362ED9, "438b841a18cb4b30"),
    aS(SA(0x3625e1, "ffc84389841adcca4b30"), SA(0x362625, "ffc88901498b84dbe0c74b30"), SA(0x362e2e, "ffc8b96a010000")),
    aS(SA(0x3627bb, "c5fa58c6e99f000000"), SA(0x36285f, "c5fa5cc6c4817a11841af4ca4b30"),
       SA(0x362b4a, "c5fa58c6e99f000000"), SA(0x362bee, "c5fa5cc6c4817a11841a04cb4b30")),
    0x180362080, 0x1B04BC760, 0x1B04BCAD8, 0x1B04BCB14, 0x1B04BCAB0, 0x180362224,
    aU(0x1B04BCADC, 0x1B04BCAE0, 0x1B04BCB1C), aU(0x1B04BCAB4, 0x1B04BCAB8, 0x0), aU(0x1B04BCAF4, 0x1B04BCB04),
    aU(0x180362863, 0x180362BF2), 0x1B04BC7E0, 0x1B04BCB18, 0x180362F02, 0x180668660, 0x181493A2D,
    aU(0x1808F65CC, 0x1808F6598, 0x1808F659A), S(0x1802BA10F, "41ff80d41c0000"), S(0x1802B57E0, "ff80281d0000"),
    S(0x1802B586E, "ffc141898928120000"), S(0x1802B5BDF, "4138b99d000000"),
    aS(SA(0x2b5e5b, "418b49748d410141894174"), SA(0x2b6195, "418b49748d410141894174"),
       SA(0x2b77f8, "418b49748d410141894174"), SA(0x2b79f2, "418b49748d410141894174")),
    aS(SA(0x2b6551, "ff040b833c0b3c"), SA(0x2b6609, "ff040b833c0b3c")),
    aS(SA(0x2b621e, "ff052c66dd2f"), SA(0x2ba0d5, "ffc041ff403489056f27dd2f")), S(0x1802B1B7B, "ffc1890dd1acdd2f"),
    S(0x1802B30A4, "ffc0b20189051e97dd2f"), S(0x1802B3101, "ff8334120000"), S(0x1802B35D2, "41ffc144890d7c92dd2f"),
    S(0x18028ACD0, "ff05b208e02f"), S(0x1802B5ADE, "ff05e46cdd2f"), 0x1B008BA98, 0x1B008C850, 0x1B008C854, 0x1B008C7CC,
    0x1B008C858, 0x1B008B588, 0x1B008C7C8, 0x1802B5C0C, 0x1802B5C89, 0x1802BA060, S(0x180271805, "ff05a9489534"),
    S(0x1802756B7, "42ff84bfb065bc34"), S(0x1802756FA, "41ff86dc4a0000"), S(0x1801D0F1C, "ff059e8a5330"),
    S(0x180275190, "405556574154415541564157488dac24e0feffff"), S(0x1802744E0, "48895c24104c894424185556574154"),
    S(0x180271CD0, "803d7a439534008bd1740333c0c3"), 0x1B4BC60AC, 0x1B5ABA9C0, 0x1807D73C8, 0x1B4BCB144,
    aAP(AP(0x2737fd, "0f8492020000", "909090909090"), AP(0x2746b6, "4183c0e2", "90909090"),
        AP(0x274768, "41899fdc4a0000", "4109b7dc4a0000"),
        AP(0x274c23, "4584db74144180b9b50000000075758d470383f8067665eb6b",
           "4180b9b500000000757a48833cd1007473eb69909090909090"),
        AP(0x274efd, "741a", "9090"), AP(0x2756ca, "41c686db4a000001", "41808edc4a000001"),
        AP(0x2756e3,
           "0f84990000004180bedb4a00000074278bcbe8f6dfffff41ff86dc4a00004183bedc4a00003c7e0f41c686db4a00"
           "00004589aedc4a0000",
           "418b86dc4a000085c0742c01c089c225ff7f0000418986dc4a0000410f9586db4a00000fbae20f730e8bcbe8dddf"
           "ffff90909090909090"),
        AP(0x275792, "751c", "eb1c"), AP(0x275cc7, "0f8425010000", "e92601000090"),
        AP(0x275e9b, "4963cf8b448d509933c22bc24c8b45903bf0be040000007d1448899ccd80000000897c8d504489b48de0000000",
           "4c8b4590be0400000085ff7f204963cf31ff397c8d50741548899ccd80000000897c8d504489b48de000000090"),
        AP(0x27604a, "83ff1f7504", "e96a000000"),
        AP(0x2763a4,
           "803e007574498b1f418b06998bf833fa2bfa807c2470007417488b0d0410560080b9b500000000755083ff037f4b"
           "eb0f4885db74448b433c83e00f3c03753a",
           "488b0d1d10560080b9b5000000007569498b1f4885db7461418b3e85ff755af6433c0f751a8b4c247831d2458bc5"
           "4c8bcb4889542420e801daffff90909090"),
        AP(0x27645c,
           "4180bc24d04a0000000f842d01000044896c247c4885f60f841f010000f64634010f85150100008b4e300fb6c948"
           "8b45a8488b802802000083b8b400000000750a85c9b81f0000000f45c8458bfd81fbbc020000440f4ef944897c24"
           "7c488b4dc8488d153c9bd8ff4c8b458880bc0a2cb1bc3400753f",
           "31db4531ff4885f67446f646340175404585f67f3b488b05500f560080b8b500000000752b440fb67e30488b45a8"
           "488b802802000083b8b400000000750b4585ff740641bf1f000000ffc34531f6eb174180bc240c4b000000740c8b"
           "4c2478e890a5ffff448bf844897c247c4c8b4588e9ab00000090"),
        AP(0x276598, "410fb68c24d14a000084c9740d", "85db0f840b020000e9e8000000")),
    0x1802736F0,
    aS(SA(0x1d9de6, "8b05c0659a34c5f857c0c5fa2ac0ffc0"), SA(0x1d9e1c, "8b058a659a34c5f857c0c5fa2ac0ffc0"),
       SA(0x1d9f51, "8b0555649a34c5f857c0c5fa2ac0ffc0")),
    aS(SA(0x1d03e8, "ffc844897b088903"), SA(0x1d03fe, "ffc8894308"), SA(0x1d0444, "8d4201ebcf")),
    aS(SA(0x1cd033, "6603c1668905cb6e4203"), SA(0x1cd049, "6603c1668905b96e4203")),
    aS(SA(0x1cf81d, "8b05b5147e30ffc08905ad147e30a8017432"), SA(0x1d0ec0, "8b0512fe7d30ffc089050afe7d30a8017430")),
    0x1B4BC60B4, 0x1B4BC65B0, 0x1B07099C0, 0x1B4B803AC, 0x1B4B803A8, 0x1B04D2B10, aU(0x1835F3F08, 0x1835F3F0C),
    aU(0x1801D9D00, 0x1801D9F30), aU(0x1801CF810, 0x1801D0050), aU(0x1801CF82F, 0x1801D0ED2),
    aU(0x1801CF861, 0x1801D0F02), aU(0x1806689E8, 0x180668AF0), 0x1B09B0CD8, 0x1B09AA406, 0x1811FAEC4, 0x18019CB00,
    0x1801D0418,
    aCS(CS(0x2d170f, "ffc08905b17adc2f", 0x300991c8, 0x30099148, cA),
        C0(0x24e45d, "41ffc04863155db8d72f", 0x2ffc9cc8, c8D, bG, 0x2ffc9cc4),
        C0(0x24e467, "ffc144890558b8d72f", 0x2ffc9ccc, cC8, bG, 0x2ffc9cc8),
        CS(0x25ada7, "ff4308817b08b4000000", 8, 4, cMP, bB, 180), CS(0x25ad37, "ff430c837b0c78", 12, 4, cMP, bB, 120),
        C0(0x1fa7dc, "ffc0890508fbcf02", 0x2efa2ec, cA), C0(0x1fc817, "ffc08905cddacf02", 0x2efa2ec, cA),
        CS(0x1fa94d, "ffc889059f05d002", 0x2efaef4, 0x2efaef0, cDA),
        CS(0x27ea00, "ffc88905ecc4c702", 0x2efaef4, 0x2efaef0, cDA),
        CS(0x1faa68, "ffc8890544f6d402", 0x2f4a0b4, 0x2f4a0b0, cDA),
        CS(0x27e3a0, "ffc889050cbdcc02", 0x2f4a0b4, 0x2f4a0b0, cDA),
        CS(0x3898b4, "ffc88905f807bc02", 0x2f4a0b4, 0x2f4a0b0, cDA),
        CS(0x24a2b8, "ff83cc170200", 0x217cc, 0x10, cM, bB), C0(0x250ef4, "ff05329dd72f", 0x2ffcac2c, cM),
        C0(0x251256, "ff055499d72f", 0x2ffcabb0, cM), CS(0x251361, "ff054198d72f", 0x2ffcaba8, 0x2ffcaba0, cM),
        C0(0x28e73b, "ff05ebc4d32f", 0x2ffcac2c, cM), C0(0x28e764, "ff05c2c4d32f", 0x2ffcac2c, cM),
        C0(0x28e79b, "ff058bc4d32f", 0x2ffcac2c, cM), C0(0x28e7a6, "ff0580c4d32f", 0x2ffcac2c, cM),
        CS(0x261934, "ff051204e02f", 0x30061d4c, 0x30061d08, cM),
        CS(0x3adcba, "ff05044d1130", 0x304c29c4, 0x304c29c8, cM), C0(0x3adcc7, "ff05f34c1130", 0x304c29c0, cM),
        CS(0x1e5050, "ffc0bb0100000089054b68d02e", 0x2eeeb8a8, 0x2eeeb8ac, cAB),
        CS(0x1e5087, "ffc0bb0100000089051468d02e", 0x2eeeb8a8, 0x2eeeb8ac, cAB),
        CS(0x1e50e5, "ffc0bb010000008905b667d02e", 0x2eeeb8a8, 0x2eeeb8ac, cAB),
        CS(0x1e512a, "ffc0bb0100000089057167d02e", 0x2eeeb8a8, 0x2eeeb8ac, cAB),
        CS(0x1e5207, "ffc089059966d02e", 0x2eeeb8a8, 0x2eeeb8ac, cA),
        CS(0x2293f0, "ffc083fe0289053119392f", 0x2f5bad2c, 0x2f5bad28, cAS),
        CS(0x229b16, "ff053051492f", 0x2f6bec4c, 0x2f6bec48, cM),
        CS(0x22acaa, "ff0574a4c92f", 0x2fec5124, 0x2fec5120, cM),
        CS(0x22b352, "ffc183f93c890dbb86c92f", 0x2fec3a18, 0x2fec3a10, cC6),
        C0(0x22b37f, "ff058f86c92f", 0x2fec3a14, cM), CS(0x205b25, "8d410189055efb9734", 0x34b8568c, 0x34b85688, cAC),
        CS(0x205b94, "8d42018905effa9734", 0x34b8568c, 0x34b85688, cAD),
        CS(0x205f2b, "8d4101890558f79734", 0x34b8568c, 0x34b85688, cAC),
        CS(0x205f94, "8d42018905eff69734", 0x34b8568c, 0x34b85688, cAD),
        CS(0x2200d0, "ff058e5a9634", 0x34b85b64, 0x34b85b60, cM),
        CS(0x2200e0, "8d420189057b5a9634", 0x34b85b64, 0x34b85b60, cAD),
        CS(0x221e51, "8d41018905223d9634", 0x34b85b7c, 0x34b85b78, cAC),
        CS(0x2220bb, "8d41018905b83a9634", 0x34b85b7c, 0x34b85b78, cAC),
        CS(0x221ccf, "ffc1890dc53e9634", 0x34b85b9c, 0x34b85b98, cC), C0(0x22f883, "ffc08905ed97d92f", 0x2ffc9078, cA),
        C0(0x22f8b1, "ffc08905bf97d92f", 0x2ffc9078, cA), CS(0x2281d7, "ffc0890515cfc92f", 0x2fec50f4, 0x2fec50f0, cA),
        CS(0x22822e, "ffc08905becec92f", 0x2fec50f4, 0x2fec50f0, cA),
        CS(0x2280ed, "ff0505d0c92f", 0x2fec50f8, 0x2fec50f0, cM),
        CS(0x22833f, "ffc08905b5cdc92f", 0x2fec50fc, 0x2fec5060, cA),
        CS(0x227f3c, "ffc889054c7ddc2e", 0x2efefc90, 0x2efefc88, cDA),
        CS(0x22663b, "8d41ff89054c96dc2e", 0x2efefc90, 0x2efefc88, cDC),
        C0(0x1e18ea, "8d41018905b5e2e02e", 0x2efefba8, cAC), C0(0x473467, "41ffc04489053b622930", 0x307096ac, c8),
        C0(0x4734a8, "41ffc0448905fa612930", 0x307096ac, c8), C0(0x4734d4, "41ffc0448905ce612930", 0x307096ac, c8),
        C0(0x473506, "41ffc04489059c612930", 0x307096ac, c8), C0(0x473567, "41ffc04489053b612930", 0x307096ac, c8),
        C0(0x1e2f95, "418d4001890509cce02e", 0x2efefba8, cA8), C0(0x24041f, "ffc08987dc685500", 0x5568dc, cA, bD),
        C0(0x240590, "8d41018987f4685500", 0x5568f4, cAC, bD), C0(0x24070d, "ffc889879cd04400", 0x44d09c, cDA, bD),
        C0(0x240774, "ffc8898768d04400", 0x44d068, cDA, bD), C0(0x24180e, "ff875cd14400", 0x44d15c, cM, bD),
        C0(0x241923, "ffc08987f0685500", 0x5568f0, cA, bD), C0(0x24198b, "ff8758d14400", 0x44d158, cM, bD),
        C0(0x2419ee, "ffc0898758d14400", 0x44d158, cA, bD), C0(0x241a7c, "ff8764d14400", 0x44d164, cM, bD),
        C0(0x241b0a, "ffc0898758d14400", 0x44d158, cA, bD), C0(0x241b31, "ff8764d14400", 0x44d164, cM, bD),
        C0(0x241b88, "ff8764d14400", 0x44d164, cM, bD), C0(0x23b09c, "41ff4500418b4500", 0x0, cMA, b3),
        C0(0x23b1c2, "ff8748d14400", 0x44d148, cM, bD), C0(0x2fec29, "ff470c488b6c2478", 0xc, cMB, bD, 0x78),
        C0(0x2c2767, "ff4310e831c9f7ff", 16, cMC, bB, 0x18023f0a0), C0(0x2c28e3, "ff4310837b1078", 16, cMP, bB, 0x78)),
    0x1802D1380, 0x1B0099148, 0x1B00991C8, 0x18024E420, 0x1AFFC9CC0, 0x1AFFC9CC4, 0x1AFFC9CC8, 0x1AFFC9CCC, 0x1B09A7DB0,
    0x18025ACD0, 0x1808C2EA0, 0x180442800, 0x1AF5BAD42, 0x1804733C0, 0x1B07096A8, 0x1B07096AC, 0x1B07096B0,
    S(0x1802de530, "4863151dd0db2f"), S(0x1802e076d, "ffc88905e3addb2f"), S(0x1802e075c, "8305fdaddb2f05"),
    S(0x1802e040b, "418b0e458b46fc443bc1"),
    aEV(EV(0x2ded4a, "3de0010000", 480), EV(0x2dedaa, "3df0000000", 240), EV(0x2dedf5, "3da2000000", 162),
        EV(0x2df5cb, "3d57030000", 855), EV(0x2df5d2, "3d67020000", 615), EV(0x2df5d9, "3d77010000", 375),
        EV(0x2df5f0, "3d1b030000", 795), EV(0x2df5f7, "3d2b020000", 555), EV(0x2df5fe, "3d3b010000", 315),
        EV(0x2df615, "3ddf020000", 735), EV(0x2df61c, "3def010000", 495), EV(0x2df623, "3dff000000", 255),
        EV(0x2df63a, "3da3020000", 675), EV(0x2df641, "3db3010000", 435), EV(0x2df648, "3dc3000000", 195),
        EV(0x2df65f, "3d4d030000", 845), EV(0x2df666, "3d5d020000", 605), EV(0x2df66d, "3d6d010000", 365),
        EV(0x2df687, "3d11030000", 785), EV(0x2df68e, "3d21020000", 545), EV(0x2df695, "3d31010000", 305),
        EV(0x2df6af, "3dd5020000", 725), EV(0x2df6b6, "3de5010000", 485), EV(0x2df6bd, "3df5000000", 245),
        EV(0x2df6d7, "3d99020000", 665), EV(0x2df6de, "3da9010000", 425), EV(0x2df6e5, "3db9000000", 185),
        EV(0x2df826, "81f9f0000000", 240), EV(0x2df910, "3dac000000", 172), EV(0x2dfbbb, "3df0000000", 240)),
    aS(SA(0x2dfde8, "ffc88983fc0d0000"), SA(0x2e033e, "ffc8898776010000"), SA(0x2dff7f, "ffc88905d5b5db2f"),
       SA(0x2e05ab, "41ff4e04418b4608"), SA(0x2e05b7, "ffc8b9b4000000"), SA(0x2e0651, "ff0f4883c704")),
    0x1b009b554, 0x1b009b558, 0x1b009b560, 0x1b009b564, 0x1802e04b5, 0x1802de520, 0x1802db1d0, 0x18024c820, 0x1b0099950,
    0x1b009b55c, arr<size_t>(0xdfc, 0x176, 0, 4, 8, 0), 3584, 4, 8, arr<uint32_t>(30, 62), arr<uint32_t>(480, 240),
    S(0x1802e0437, "3bd00f8e24ffffff"), 0x1802e0455, 0x1802e0363, 0x1802e043f, 0x98,
    S(0x1803af473, "ff05afa3540041ffc1"), S(0x1803b0db4, "83f93c7579"),
    aS(SA(0x3afb06, "2503000080"), SA(0x3afdcc, "2503000080"), SA(0x3b00bc, "2503000080"), SA(0x3b038c, "2503000080"),
       SA(0x3b0705, "2503000080"), SA(0x3b0ac5, "2503000080"), SA(0x3b0d72, "2503000080"), SA(0x3b0f7f, "2503000080")),
    0x1808f9824, 0x1808f9820, 0x1808f9828, 0x1803b0db9, 0x1803b0e32, 0x1803af420, 0x1803aecf0, 0x1803aed40, 0x1803aedd0,
    0x1803aec50, 0x1808f9830, 0x1808f98ac, 0x1808f9894, 0x1808f9964, 24, S(0x1801cee8f, "b889888888"),
    S(0x180233dd5, "41ffc0448905f154d92f"), S(0x180233e07, "443bc10f85da000000"),
    aS(SA(0x1cefb1, "ff05c9b4d12e"), SA(0x1ceff2, "ff0588b4d12e")), 0x1aeeea480, 0x1aeeea484, 0x1aeeea488, 0x1801ceee1,
    0x1801ceff2, 0x1801cee60, 0x1aeeea48a, 0x195e36994, 0x1affc92d0, 0x180233e10, 0x180233eea,
    S(0x1803fbf61, "ff81f84f0000"), S(0x1803fa1ed, "ff81a4000000"), S(0x1803f8b6f, "ff414833f6"),
    S(0x1803fbfea, "41ff420441837a0405"), S(0x1803fc008, "c4c14a584aec"), S(0x1803fc16c, "488d8308020000"),
    S(0x1803fc391, "ff83ec4f0000"), S(0x1803fa277, "8b89b4000000"), S(0x1803fa341, "c5c2588bb0000000"),
    S(0x1803fa502, "c5fa588388000000"), S(0x1803fa52a, "c5b258e8c5fa118388000000"), S(0x1803f8c06, "c5fa10411c"),
    S(0x1803f8d1c, "ff414c8b414c"), S(0x1803f949a, "ff4150b867666666"), S(0x1803f82fc, "c5fa5c1da8052700"),
    S(0x1803f83cf, "c5fa5c2dd5042700"), S(0x1803f84f8, "c5fa104120"), S(0x1803f859e, "c5fa104120"),
    S(0x1803f8688, "c5fa105334"), 0x1803fa225, 0x1803f8b92, 0x1803fc008, 0x1803fc37c, 0x1803fc471, 0x1803fa33c,
    0x1803fa37a, 0x1803fa7e0, 0x1803f966d, 0x1803f94c1, 0x1803f959b, 0x1803f850c, 0x1803f85ef, 0x1803f86bc, 0x1803fbf40,
    0x1803fa1e0, 0x1803f8b60, 0x1803f82c0, 0x1806688a8, 0x1806688ac, 0x180668c4c, 0x180668930, 0x180668eb4, 0x180668eac,
    0x180668a34, 0x1806688ec, 0x1806687c8, 0x180668c4c, 0x180668e08, 0x180668848, 0x180668894, 0x180668c6c, 0x180668dc0,
    0x195ee8bb8, 0x1808c03af, 0x1802d93b0, S(0x180234744, "ff4be8396be8"), S(0x1802344a6, "ffc08905224ed92f"), -24,
    0x1802346b0, 0x180167830, 0x180233d00, 0x1affc91c8, 0x1affc91c4, 128, 8,
    aS(SA(0x3458a8, "ffc08905acc4bf02"), SA(0x345a17, "ff053fc3bf02"), SA(0x345dd9, "ff057dbfbf02"),
       SA(0x346069, "ff05edbcbf02"), SA(0x346369, "ff05edb9bf02"), SA(0x3466e2, "ffc0890572b6bf02"),
       SA(0x346fa0, "ffc08905b4adbf02"), SA(0x3479f6, "ffc089055ea3bf02")),
    arr<bool>(true, false, false, false, false, true, true, true), S(0x1803466ea, "3d2c010000"),
    S(0x180347627, "832d8aa7bf0201"), S(0x180347638, "8d49ff89057ba7bf02"), S(0x18034759f, "83e8018906"), 0x182f41d5c,
    0x182f3ffa0, 0x182f41db8, 0x182f41dc4, 0x182f41dbc,
    aFE(FE(0x261a2c, "3bf775864533c0", 0x1b00991d8, 0x1802619b6, 0, fD, ft8),
        FE(0x345841, "3bef7505e8d61ae7ff", 0x2f41a08, 0x34584a, 0x1b7320, fD, ftC, 0x38),
        FE(0x34584c, "413bee7526", 0x2f41a08, 0x345877, 0x0, f4, ftN, 0x38),
        FE(0x345877, "3bee7527895c2438", 0x2f41a08, 0x3458a2, 0x0, fS, ftB, 0x38),
        FE(0x3459c2, "3be87526895c2438", 0x2f419f8, 0x3459ec, 0x0, fA, ftB, 0x38),
        FE(0x3459ec, "3bee7527895c2438", 0x2f419f8, 0x345a17, 0x0, fS, ftB, 0x38),
        FE(0x345d84, "3bef7526895c2438", 0x2f41a00, 0x345dae, 0x0, fD, ftB, 0x38),
        FE(0x345dae, "3bee7527895c2438", 0x2f41a00, 0x345dd9, 0x0, fS, ftB, 0x38),
        FE(0x346014, "3bef7526895c2438", 0x2f419d8, 0x34603e, 0x0, fD, ftB, 0x38),
        FE(0x34603e, "3bee7527895c2438", 0x2f419d8, 0x346069, 0x0, fS, ftB, 0x38),
        FE(0x346314, "3bee7526895c2438", 0x2f419d0, 0x34633e, 0x0, fS, ftB, 0x38),
        FE(0x34633e, "3bef7527895c2438", 0x2f419d0, 0x346369, 0x0, fD, ftB, 0x38),
        FE(0x346aac, "3bc575294533c0", 0x2f415f0, 0x346ad9, 0x0, fA, ft8, 0x38)),
    S(0x1801f5a1a, "803d27dfcc2f00"), S(0x1801f5c02, "ff0538ddcc2f"), 0x1afec3940, 0x1afec3944, 0x1afec3948,
    0x1801f5a10, 0x1801f5a55, 0x1804359a0, 0x180434f50, 0x1b0a71340, 0x1b0a77790, 0x1afec3908, 25680,
    S(0x1802e4b3e, "486315737adb2f"), S(0x1802e6546, "8b05d85ddb2f"), S(0x1802e653e, "ffc889057660db2f"),
    S(0x1802e652d, "83059060db2f05"), S(0x1802e62e8, "8b0d4260db2f"), S(0x1802e64e0, "8b06488b4fb8"),
    aEV(EV(0x2e54f5, "3de0010000", 480), EV(0x2e553b, "3df0000000", 240), EV(0x2e5580, "3db9000000", 185),
        EV(0x2e5cda, "3d47040000", 1095), EV(0x2e5ce1, "3d57030000", 855), EV(0x2e5ce8, "3d67020000", 615),
        EV(0x2e5cef, "3d77010000", 375), EV(0x2e5d06, "3d0b040000", 1035), EV(0x2e5d0d, "3d1b030000", 795),
        EV(0x2e5d14, "3d2b020000", 555), EV(0x2e5d1b, "3d3b010000", 315), EV(0x2e5d32, "3dcf030000", 975),
        EV(0x2e5d39, "3ddf020000", 735), EV(0x2e5d40, "3def010000", 495), EV(0x2e5d47, "3dff000000", 255),
        EV(0x2e5d5e, "3d93030000", 915), EV(0x2e5d65, "3da3020000", 675), EV(0x2e5d6c, "3db3010000", 435),
        EV(0x2e5d73, "3dc3000000", 195), EV(0x2e5d8a, "3d3d040000", 1085), EV(0x2e5d91, "3d4d030000", 845),
        EV(0x2e5d98, "3d5d020000", 605), EV(0x2e5d9f, "3d6d010000", 365), EV(0x2e5db9, "3d01040000", 1025),
        EV(0x2e5dc0, "3d11030000", 785), EV(0x2e5dc7, "3d21020000", 545), EV(0x2e5dce, "3d31010000", 305),
        EV(0x2e5de8, "3dc5030000", 965), EV(0x2e5def, "3dd5020000", 725), EV(0x2e5df6, "3de5010000", 485),
        EV(0x2e5dfd, "3df5000000", 245), EV(0x2e5e17, "3d89030000", 905), EV(0x2e5e1e, "3d99020000", 665),
        EV(0x2e5e25, "3da9010000", 425), EV(0x2e5e2c, "3db9000000", 185)),
    aS(SA(0x2e4ddd, "83f9010f859b100000"), SA(0x2e4ea2, "83f9010f85d60f0000"), SA(0x2e4f67, "83f9010f85110f0000"),
       SA(0x2e502c, "83f9010f854c0e0000"), SA(0x2e50f1, "83f9010f85870d0000"), SA(0x2e51b6, "83f9010f85c20c0000"),
       SA(0x2e5260, "83f9010f85180c0000")),
    aS(SA(0x2e5fac, "ffc889050c66db2f"), SA(0x2e5fbe, "ffc889050a66db2f")),
    aS(SA(0x2e57f2, "83c010413bc7"), SA(0x2e5859, "83c1e08bc3"), SA(0x2e590b, "83c0208905186adb2f")), 0x1b009c5b8,
    0x1b009c5bc, 0x1b009c5c4, 0x1b009c5c8, 0x1b009c324, 0x1b009c5c0, 0x1b009c5d0, 0x1b009c330, 0x1b009c32c, 0x1802e640d,
    0x1802e6517, 0x1802e6562, 0x1802e5e81, 0x1802e4b20, 0x1802e2b00, 0x1802e2d10, 0x1b009b580, 0x1b009c328, 0x1b07099c4,
    0x1801842a0,
    aU(0x1804418a0, 0x1804418b0, 0x180441b50, 0x180441a70, 0x180441a90, 0x1804418d0, 0x1804418f0, 0x180441910,
       0x180441930),
    -72, S(0x1803ae459, "412bc68903"), 0x1803adca0, 0x1b04c29c8, 0x1b04c29c4, 0x1b04c29c0, 0x1b04c2c44,
    S(0x180228b9f, "8b05f370dc2e"), S(0x180230ceb, "ff057f83d92f"), S(0x18022f745, "3de0100000"),
    aS(SA(0x228bf8, "ff059e70dc2e"), SA(0x228efb, "ff059b6ddc2e")),
    aS(SA(0x2617c6, "ff03833d153f3c0300"), SA(0x26182f, "ff03c743f802000000")), 0x1aefefc9c, 0x1aefefc98, 0x180228b90,
    0x1affc9070, 0x1836256e4, -8, S(0x1802619a0, "813da203e02f58020000"), 0x1b00991d8, 0x1b0061d4c, 0x180261740,
    S(0x180249b3c, "3bce751aba29000000"), 0x1803d7580, 0x1b009c5d8, 0x1803d3c10, 0x182efb1a0, 0x180249b5a, 19848, 18888,
    10, 18728, 20, 41,
    aFQ(FQS(0x36ddf9, "3bc6488b742438", 0x38), FQS(0x3b85e9, "3bc6488b742438", 0x38),
        FQS(0x36f3f0, "413b4dfc750d", 0, fqI, 0x18036f403, -4), FQS(0x36f70c, "3bc10f859c000000", 0, fqL, 0x18036f7b0)),
    aS(SA(0x1fab4d, "ff05858dcc2f"), SA(0x1fab87, "ff0d4b8dcc2f")), 0x1801f8200, 0x1801f82d0,
    S(0x180303d80, "48895c2410"), S(0x1803049a0, "405356574154"), 0x1808f5008, 0x1b04c77a0, 0x1b04c7818, 0x195E17050,
    0x181493718, 0x1B04C77D8, 0x1B04C782C, 0x1B008B470, 0x180416210, 0x1B05C9280, 0x1B0515280, 0x18123B540,
    S(0x1803eccc8, "81f9a4010000"), 0x1803ecc70, 420, "loop", "move", S(0x1803edaa1, "81f9a4010000"), 0x1803eda50,
    0x1AEEEBC68, 0x182EFA648, 0x182F4A200, 0x182F4A2C8, 0x182EFA2C1, 0x182EFA2CE, 0x1B008E808, 0x182EFA680, 0x1B008C9C4,
    0x1B008DE4C, 0x1B008DFA8, 0x1B008E0C4, 0x182F4B150, 0x1802C0A70, 0x1802C7070, 0x182EFA568, 0x182EFA569, 0x1B04C2D80,
    0x1B008B580, 0x1B008B588, 0x1808C49E0, 0x18292A20C, S(0x180234AC0, "4863c1488d15f646d92f"), 0x182823C40,
    0x1B04D50E8, S(0x1803C1ADC, "c680531d000000"), S(0x180289A9A, "488d0dbfce3a00"), S(0x180399F42, "81791000400000"),
    S(0x1803994D8, "81791000400000"), S(0x180395C90, "e94be9deff"), S(0x1803994F7, "e8e4b0deff"), 0x180636960,
    0x18063FEB0, 0x1801845E0, 0x180184320, 0x180184230, 0x180184260, 0x180187A90, S(0x1801B68D3, "893d4f03c815"),
    0x195E36C28, 0x1B04D3458, aS(SA(0x1f9b65, "e8e6f4f8ff"), SA(0x22ba8f, "e8bcd5f5ff")), 0x180189050,
    S(0x1804306B2, "4883c61483fd01"), aS(SA(0x1e6487, "81791000400000"), SA(0x234586, "81791000400000")),
    S(0x1802347B6, "e8152ff3ff"), 0x1801676D0, 0x180234C20, 0x180585220, 0x180585238,
    aS(SA(0x33d636, "e82547ebff"), SA(0x33d65a, "e80147ebff"), SA(0x33d67a, "e8e146ebff"), SA(0x33d2c6, "e8954aebff")),
    0x1801F1D60, S(0x18033F260, "4053574883ec78"), S(0x1803DA28A, "ba08000000"), 0x1829321A0, 0x182F4D100, 0x18292A338,
    S(0x18033BA80, "e83b4ef4ff"), S(0x18027BA6D, "e8ce391000"), 0x1AFEC38D8, 0x1802808C0,
    S(0x180083240, "440fb6818c100000"), S(0x1802E8E40, "4889742418"), S(0x180240487, "410fb606488d0440"), 0x1802404DF,
    0x180430687, S(0x180241C5E, "880d9f839d2f"), S(0x1802B8A8A, "41c6818c00000000"), S(0x1802747F0, "8be84585ed"),
    S(0x180289DA3, "e848c40d00"), S(0x180289FC4, "e827c00d00"), S(0x18036665A, "89442454488d4da0"),
    aS(SA(0x271e91, "e85a610f00"), SA(0x271eab, "e840610f00"), SA(0x28b866, "e885c70d00"), SA(0x28b8a1, "e84ac70d00")),
    aS(SA(0x2748e8, "e853d91800"), SA(0x27493a, "e811bd1800")), 0x182F4F180, 0x180584AC8, 0x180584AD0, 0x180584AD8,
    0x1805849F0, 0x1803661F0, 0x18026CA20, 0x180365FF0, 0x180402240, 0x180400650, 0x180400500, 0x180367FF0,
    S(0x180289DD2, "e8d9120f00"), S(0x18028931B, "e8e0911300"), 0x182F56560, 0x18037B0B0, 0x18037EA10, 0x180068D40,
    0x1803C2500, 0x1B4C9BE4C, 0x1808F6710, 0x1808F66D4, 0x1B4BC6620, 0x180377380, 0x180376E10, 0x180376750, 0x180374930,
    0x180375D20, 0x180375A70, 0x180375750, 0x180270C20, 0x18037F440, 0x18037A3D0, 0x18037AB80, 0x1808F5540, 0x1808F55C9,
    0x1803C19F0, 0x1803BD870, 0x1AFC1A003, 0x182927B78, 0x1AF6C3720, 0x180241C2B, 0x180241C8E, 0x195EE8BB8,
    S(0x18017E8A0, "488954241048894c24084154"), S(0x18014D9A5, "488d8c246001000041b8a4010000ff15bf74430085c07f14"),
    S(0x18014D9BD, "b92c010000ffc3"), PT(0x180229B34, "813d0e51492fb4000000", "813d0e51492f00000000"),
    PT(0x180196AC2, "b9e8030000", "b910000000"), 0x1AFEC5108, 0x1AFEC37F8, 0x1808C0468, 0x182823B80,
    S(0x1801E12B0, "48895c24084889742410574883ec20448b1566a9d02e"),
    S(0x180229230, "48895c24084889742410574883ec20448b05e21a392f"), S(0x18022B7A0, "405341574883ec38440fb6056c99c92f"),
    S(0x18044D8F0, "440fb61d48c02b304c8d4c2408"), S(0x1800DD1D0, "488bc44154415641574881ecb0000000"),
    S(0x1800A719B, "ff155fcf4d00"), S(0x1800A72E6, "ff1514ce4d00"), 0x1AEEEBC2C, 0x1AF5BAD28, 0x180584100,
    S(0x180229263, "8b05c31a392f2bcb740f3bcb0f857b0100008bdfe9740100003db4000000"),
    S(0x18022A630, "48895c2410564883ec20803dfee9d92f"), S(0x18017E1B0, "4883ec48488b15ad2274000fb74204"),
    S(0x180188780, "4154415541564883ec30448b2517e6c014"), S(0x1801F9C50, "48895c241048896c2418574883ec20"), 0x1AF5BAD2C,
    0x1AFEC5120, 0x1AFEC37EC, 0x1AFEC37F0, 0x194D96DB0, S(0x1801C84E0, "488bc44154415641574881ec80000000"),
    PT(0x1801C898D, "83f80a0f82c8050000", "83f8010f82c8050000"), S(0x1802279F0, "4889742418574883ec40488b0537d65a"),
    0x1AFEC5060, S(0x1800B2BE0, "4c8bdc565741564881eca0000000"), S(0x1800B2E20, "40574883ec4048c7442420feffffff"),
    S(0x1800AB8E0, "488bc4574881ecb000000048c7442430"), S(0x1800B1510, "488bc4555657415641574883ec60"),
    S(0x18013A390, "48895c2408488974241048897c2418"), S(0x1800FE090, "48895c2408574883ec2033db4885d274"),
    S(0x180020D40, "e99bffffffcccccc"), S(0x180135B50, "4883ec284885c975294c8d0d60484600"),
    S(0x180135B90, "4883ec284885c975264c8d0d20484600"), S(0x180135D50, "4883ec284885c975264c8d0d60464600"),
    S(0x180135E90, "4883ec284885c975264c8d0d20454600"), S(0x180135ED0, "4883ec284885c975264c8d0de0444600"),
    S(0x1803B95D0, "488bc44889580848897010574881ec80010000"),
    S(0x1803BB200, "488bc455565741564157488d68a14881ec90000000"),
    S(0x1803BA2C0, "48895c241048896c2418565741564881ec80000000"),
    S(0x1801E5690, "4885c90f8418010000488bc4574881eca0000000"),
    S(0x1803BE750, "4885c90f8487030000488bc441564881ecd0000000"),
    S(0x180434810, "41564883ec4048c7442420feffffff48895c2450"), S(0x180179150, "4883ec38833dada53101007653"),
    0x1B04C3800, 0x182F747A8, 0x180652130, S(0x18006B740, "48895c24184889742420574881ec30010000"),
    S(0x180368A30, "48895c241848896c2420564881ec50010000"), S(0x18009EC40, "48895c2408574883ec40488bf9488bca"),
    S(0x18009D280, "4c8bdc56574154415641574881ec80000000"), S(0x18009E710, "48895c240848896c24104889742418574883ec30"),
    S(0x1801855E0, "488bc441564883ec7048c740e8feffff"), 0x182F4F498, 0x182F4F2A8, 0x182F535C0, 0x1B04BC760,
    S(0x1803DABA0, "48895c241048897424185741544155"), S(0x1803DBE20, "405341554881ec48010000"), 0x1B04D50CC,
    0x1B04D50E0, 0x1B04D50F4, 0x1B04D50FC, 0x1B04D5108, 0x1B04702F0, 0x1B0470364, 0x1B04C7830, 0x18147B51C, 0x1B52F614C,
    0x1B04BE480, 0x1B04BEEDC, 0x1B04BEF24, S(0x180400110, "488bc4554154415541564157"),
    S(0x1804055E0, "488bc4554154415541564157"), 0x182F4F570, 0x182F53760,
    aS(SA(0x286304, "8b056e186a02"), SA(0x28638d, "8b05e5176a02"), SA(0x285f44, "8b052e1c6a02"),
       SA(0x285fcd, "8b05a51b6a02"), SA(0x284de4, "8b058e2d6a02"), SA(0x284cb7, "8b05bb2e6a02"),
       SA(0x285d38, "8b053a1e6a02"), SA(0x285df9, "8b05791d6a02"), SA(0x285c54, "8b051e1f6a02"),
       SA(0x285658, "8b051a256a02"), SA(0x28567b, "8b05f7246a02"), SA(0x2749f5, "8b057d316b02"),
       SA(0x274a6c, "8b0506316b02"), SA(0x274dc3, "8b05af2d6b02"), SA(0x274e8e, "8b05e42c6b02"),
       SA(0x38cfd7, "8b059bab5902"), SA(0x38d0ff, "8b0573aa5902"), SA(0x38d314, "8b055ea85902"),
       SA(0x1d165b, "8b0517657502")),
    S(0x1802533BC, "880516c6d72f"), 0x1AFFCF9D8, 0x182823C4E, 0x182823C4F,
    S(0x1802C7070, "488bc45741544155415641574881eca0010000"), S(0x1802C3F90, "4c8bdc4154415641574883ec50"),
    S(0x1802C65A0, "48895c2408574883ec30"), S(0x1803C8FAB, "85ff0f84ba090000"), 0x1803C996D,
    S(0x1802414EE, "80b888d04400010f85a3000000"), 0x18024159E, 0x182F75001, 0x182F75081, 0x182F7516C, 0x1B008EDEC,
    0x1B008F1E8, S(0x1802405AA, "39b798d04400754e"), 0x180240600, S(0x1801BC2F0, "40535541564881ecb0000000"),
    S(0x1802C3C70, "4883ec4848c7442420feffffff"), 0x1806036BC,
    RoutingProfile(234, 0x180584f88, 0x18062a040, 0x180057599, 0x18005759f, 0x180175fc0, 0x180175fc6,
                   S(0x1800575a2, "0f944424444885c07512e82fd81100"),
                   S(0x180175fb2, "488d1587404b00488b0db8e14703ff15c2ef4000"), 0x18147b6e8, 0x1808f9808, 0x1808f553c,
                   0x1808f9d98, 0x1808f8ab8, S(0x18041abc0, "488bc44155415641574881ecb0000000"), 0x18041ac70,
                   S(0x18041cda0, "48895c241048896c2418574883ec40"),
                   S(0x18041aa80, "4883ec284c8b057ded4d004d85c00f8417010000"),
                   S(0x18041b400, "4c8bdc5741544155415641574881ec30030000"),
                   S(0x1804204b0, "4883ec48488b0dfd854d004885c90f8491000000"),
                   S(0x1801746c0, "4053555657415641574881ecb8000000"), S(0x180174a00, "488bc455535657415441554156"),
                   0x180668cf8, 0x180668e04));

inline constexpr const Profile* supported[]{&delta};
inline const Profile* selected = nullptr;
inline bool select(std::string_view sha256) {
    selected = (supported[0]->sha256 == sha256) ? supported[0] : nullptr;
    return selected != nullptr;
}
inline const Profile& get() {
    return selected ? *selected : throw std::runtime_error("game image has no verified address profile");
}
namespace layout {
inline constexpr size_t guitar_auto_pick = 0x4ad1, note_frets = 0x30, note_status = 0x3c, chart_fallback = 8,
                        guitar_chart_first = 0x4080, guitar_chart_stride = 0x4078;
inline constexpr size_t chart_player_stride = 20, region_count = 0x4800, region_stride = 40, region_index = 16,
                        texture_owner = 16, texture_object = 8, hold_scene_size = 16, hold_scene_active = 1,
                        hold_scene_state = 4, hold_scene_hold = 8, hold_scene_close = 12, hold_scene_vtable_size = 8,
                        hold_scene_update_slot = 2, hold_scene_close_slot = 6, hold_scene_done_slot = 7,
                        gf_number_step = 4, gf_number_age = 8, gf_number_stack_step = 0x48,
                        judgment_feedback_active = 19163, judgment_feedback = 19164, judgment_player_size = 19232,
                        service_io_pending = 8, service_io_hold = 16, service_io_size = 24, song_storage = 7600,
                        song_ordinal = 52, song_local_wait = 116, song_special = 157, song_disconnect = 7464,
                        song_phase_time = 4648, song_load_time = 7380, song_end_time = 4660, song_state = 12,
                        song_outer_state = 8, gf_overlay_stride = 112, gf_overlay_storage = 0x500, shutter_fade_age = 4,
                        shutter_alpha = 12, shutter_fade_stride = 12, shutter_size = 7600, shutter_setting = 4184,
                        shutter_disabled = 157, gf_legacy_sudden = 0x1B8, gf_legacy_hidden = 0x1C0,
                        gf_legacy_stride = 0x108, gf_lane_nodes = 0x20, gf_lane_stride = 0x90, gf_fret_first = 0x08,
                        gf_judgment_line = 0x68, hud_counter_stride = 272, battle_size = 0xC00,
                        battle_player_stride = 0xD0, battle_score_category_stride = 0x2C, battle_score_initial = 4,
                        battle_score_goal = 8, battle_score_value = 12, battle_score_property0 = 16,
                        battle_score_property1 = 24, battle_score_property2 = 32, battle_score_property_display = 4,
                        battle_award_columns = 4, result_started = 5, result_size = 0x3000, result_queue_count = 20,
                        result_queue_stride = 16, result_queue_delay = 12, result_countup_step = 8,
                        result_countup_target = 16, result_countup1_step = 0x2310, audio_format_stride = 292,
                        audio_bits = 0x106, audio_rate = 0x108, scene_seek_index = 1863, voice_stride = 0x178,
                        voice_node_object = 24, voice_cursor_slot = 16, animation_size = 312, pose_floats = 16,
                        pose_unknown_index = 5, asset = 160, track = 168, frame = 200, kind = 202, active = 206,
                        transform_flags = 240, playback_flags = 241, texture = 248, sibling = 192, track_rotation = 88,
                        track_timeline = 16, timeline_end = 6, timeline_scale = 8, texture_ready = 0, sprite_object = 0,
                        sprite_active = 12, sprite_frame = 16, dm_effect_stride = 184, dm_lanes = 9,
                        guitar_skin = 0x1d53, guitar_shutter_skin = 0x1d56, guitar_skin_stride = 12,
                        guitar_input_stride = 0x14, guitar_options_stride = 0x237098, guitar_option_bytes = 0x100,
                        guitar_p2_from_layout = 2, play_layout = 0x89, play_reset = 0x8C, card_slot_state = 0x00,
                        card_slot_kind = 0x1C, card_slot_uid = 32, card_slot_uid_bytes = 8, card_slot_result = 0x30,
                        card_slot_valid = 0x34, card_slot_edge = 0x7D, entry_instrument = 0x44D088,
                        entry_local_count = 0x44D08C, entry_display_cache = 0x551110, entry_fixture_size = 0x556a00,
                        entry_warning_counter = 4, note_fade1 = 4188, note_fade2 = 4190, note_artwork = 0x1D53,
                        note_artwork_stride = 12, track_size = 112, track_positions = 24, track_alpha = 56,
                        callback_size = 40, callback_function = 8, parent = 176, child = 184, callback_count = 210,
                        callbacks = 216, pose_alpha_index = 9, sprite_size = 24, sprite_limit0 = 9, sprite_limit1 = 11,
                        sprite_step = 20, sprite_bank_size = 1104, sprite_subframe = 8, sprite_cell = 10,
                        dm_sprite_count = 36, nested_sprite_count = 8, gf_extra_sprite_offset = 24, secondary_state = 8,
                        secondary_age = 28, secondary_countdown = 36, preview_positions = 0x49C8, hit_long_age = 72,
                        tally_row_stride = 16, tally_columns = 3, tally_rows = 4, option_held = 1174 * 4,
                        option_repeat_count = 8, option_key_stride = 20, option_speed_enabled = 4172,
                        option_speed = 4174, option_speed_previous = 4176, option_speed_age = 4178,
                        option_speed_from = 4688, option_size = 1184 * 4, controller_table = 0, controller_index = 12,
                        controller_phase = 16, controller_update_age = 24, controller_draw_age = 28,
                        controller_size = 32;
inline constexpr std::array<size_t, 4> song_hold_offsets{32, 36, 44, 48};
inline constexpr std::array<size_t, 3> result_countdown_offsets{0x22D0, 0x22E0, 0x22D8};
inline constexpr unsigned afp_ordinal = 15;
inline constexpr uint32_t light_period = 124, light_pattern_step = 8, service_render_height = 720;
inline constexpr int preview_wrap = 1080, preview_period = 1200, preview_event_period = 600;
inline constexpr ptrdiff_t tally_target_offset = -68, tally_value_offset = -4;
namespace characters {
inline constexpr size_t loaded = 16, visible = 645, hidden = 920, matrix = 8, core_model = 160, model_matrix = 104;
} // namespace characters
namespace startup {
inline constexpr size_t queue_tail = 4, queue_head = 6, queue_error = 56, queue_step = 22, queue_index = 24,
                        group_name = 22, texture_table = 96, probe_path = 0x160;
} // namespace startup
namespace login {
inline constexpr size_t phase = 0x44d084, players = 0x44d08c, caution_age = 0x44d164, session_intro = 0x44d15c,
                        session_board = 0x5568f0, player_stride = 0x226820, dispatcher = 72, plan = 184, plan_step = 8,
                        checked_in = 12, paid = 13, plan_age = 28, card_stride = 216, registration_stride = 176,
                        pin_stride = 144, board_stride = 928, board_time = 792, payment_stride = 508,
                        payment_time = 420, free_age = 424, session_connected = 0x44d091, pin_digit_count = 20,
                        plan_cursor = 0x20, plan_option_count = 0x78, plan_option_ids = 0x7c,
                        session_board_stride = 340, entry_board_text_stride = 64, abort_flag = 0x44d098,
                        reg_digit_count = 16, card_choice = 16, plan_coin_light = 40, plan_coin_std = 44,
                        plan_coin_pf10 = 52, plan_coin_pf15 = 56, plan_multiplayer = 200;
} // namespace login
namespace navigation {
inline constexpr size_t instrument_presses = 12, timed_mode = 28, can_restart = 138, premium_progress = 316,
                        action_active = 1, action_state = 4, style = 45488, lane = 45496, touch_ready = 48,
                        style_busy = 264, style_phase = 276, tutorial_page = 256, lane_busy = 168, lane_phase = 176,
                        touch_controller = 0x3ebc38, touch_state = 0x5708, touch_receiver = 0x5690;
} // namespace navigation
namespace selection {
inline constexpr size_t p2_active = 0x54, owner_size = 4111424, stage = 72, enabled = 60, input_mode = 120,
                        lock1 = 4111324, lock2 = 4111328, skip1 = 4111345, skip2 = 4111368, main_ui = 4111400,
                        valid = 1, ready = 2, direction = 4, continuation = 8, phase = 12, velocity = 16, idle = 20,
                        clip = 40, clip_valid_slot = 4, clip_frame_slot = 8, ui_fixture_size = 56, clip_seek_slot = 9,
                        clip_label_slot = 7, category_clip = 24, category_valid = 0;
inline constexpr unsigned afp_operation_ordinal = 114, afp_stop = 3841, afp_play = 3840;
} // namespace selection
namespace mini {
inline constexpr size_t size = 20480, age = 20472, enabled = 20464, mode = 20468, enemy = 192, player_tile = 160,
                        player_step = 164, player_state = 188, hurt_flag = 172, hurt_age = 180, player_y = 124,
                        player_x = 128, player_vx = 136, player_accel = 144, player_lane = 148, player_vy = 176,
                        player_alpha = 184, enemy_tile = 68, enemy_step = 72, enemy_spawn_age = 76,
                        enemy_death_age = 80, enemy_interval = 84, enemy_state = 92, enemy_x = 24, enemy_y = 28,
                        enemy_ax = 48, enemy_ay = 52, enemy_vx = 56, enemy_vy = 60, debris_begin = 6388,
                        debris_count = 100, debris_stride = 112, burst_begin = 400, burst_count = 50,
                        burst_stride = 120, banner_age = 20460, banner_kind = 20456, banner_alpha = 20440,
                        banner_active = 20452, banner_scale = 20436, banner_rotation = 20432, banner_vscale = 20444,
                        banner_vrotation = 20448, banner_resource = 20368, resource_height = 8, particle_begin = 17488,
                        particle_count = 30, particle_stride = 96, particle_x = 32, particle_y = 36, particle_vx = 40,
                        particle_vy = 44, particle_angle = 48, particle_spin = 52, particle_active = 64,
                        particle_age = 84, particle_state = 88;
inline constexpr ptrdiff_t debris_active = -4, debris_step = 4, debris_position = -20, burst_active = -4,
                           burst_step = 4;
} // namespace mini
namespace routing {
inline constexpr unsigned record_stride = 56, record_window = 0, record_swapchain = 8, record_target = 16,
                          record_depth = 24, record_width = 32, record_height = 36, record_depth_format = 40,
                          record_colour_format = 44, record_multisample = 48, render_target_surface = 16,
                          maximum_records = 64, side_width = 1080, side_height = 1920, touch_width = 800,
                          touch_height = 1280, main_logical_width = 3840, main_logical_height = 2160;
inline constexpr int slot_absent = 4;
} // namespace routing
} // namespace layout
} // namespace gd::target
