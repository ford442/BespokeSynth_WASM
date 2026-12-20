#include "test_common.h"

int gTestsPassed = 0;
int gTestsFailed = 0;

int main()
{
   printf("BespokeSynth WASM Test Suite\n");
   printf("============================\n");

   test_math();
   test_memory();
   test_strings();
   test_vectors();
   test_pixel_font();
   test_sdf_font();
   test_audio_buffer();
   test_audio_graph_engine();
   test_audio_process_plan();
   test_audio_graph_rt_allocations();
   test_audio_graph_benchmark();
   test_filter_module_adapter();
   test_first_wave_module_adapters();
   test_step_sequencer_note_graph();
   test_patch_state_json();
   test_patch_schema_v1_migration();
   test_json_reader_robustness();
   test_patch_writer_validity();
   test_patch_load_clamps_controls();
   test_undo_string_properties();
   test_patch_load_mutation_sweep();
   test_typed_adapter_round_trip();
   test_reverb_adapter();
   test_audio_correctness();
   test_sample_io_and_offline();
   test_graph_contract_pulse_voices_midi_scale();
   test_audio_health_metrics();
   test_dsp_simd_kernels();
   test_catalog_wave2_registration();
   test_catalog_wave2_mixer_ports();
   test_catalog_wave2_dynamics_and_colour();
   test_catalog_wave2_pulse_and_drums();
   test_catalog_wave2_freeverb();
   test_catalog_wave2_saved_state_fixture();
   test_scala_tuning();
   test_undo_redo();
   test_transport_listener();
   test_midi_learn_and_channel();
   test_script_note_queue();
   test_stereo_dsp_kernels();
   test_stereo_graph();
   test_stereo_patch_migration();
   test_note_processor_registration();
   test_note_processors_dsp();
   test_note_processor_graph();
   test_input_module();
   test_eq_module();
   test_bundled_drum_kit();
   test_wave3_saved_state_fixture();
   test_unknown_type_placeholders();
   test_audio_graph_snapshot_codec();
   test_runtime_safety();
   test_golden_renders();
   test_golden_demos();
   test_engine_foundation();
   test_widget_painter();
   test_fft();
   test_fft_benchmark();
   test_catalog_wave4_registration();
   test_catalog_wave4_note_fx();
   test_catalog_wave4_fx();
   test_catalog_wave4_send_and_modulators();
   test_catalog_wave4_voices();
   test_catalog_wave4_eq_curve();
   test_catalog_wave4_vocoder();
   test_catalog_wave4_note_sequencer();
   test_catalog_wave4_arp_fm_chain();
   test_catalog_wave4_saved_state_fixture();
   test_module_help_table();
   test_module_help_wrap_text();
   test_module_help_canvas();
   test_canvas_editor();
   test_desktop_import_header();
   test_desktop_import_layout();
   test_desktop_import_cables_and_collisions();
   test_desktop_import_bundled_example();
   test_desktop_import_32bit_end_to_end();
   test_desktop_import_hostile_layouts();
   test_timed_notes();
   test_modulation();
   test_feedback();
   test_stems();
   test_param_ramps();
   test_latency();
   test_sound_quality();
   test_runtime_states();
   test_engine_acceptance();
   test_engine_acceptance_cpu_budget();
   // Last: it re-initializes the shared health counters and SampleStore device rate.
   test_audio_worklet_engine_abi();

   printf("\n============================\n");
   printf("Results: %d passed, %d failed\n", gTestsPassed, gTestsFailed);
   printf("============================\n");

   return gTestsFailed > 0 ? 1 : 0;
}
