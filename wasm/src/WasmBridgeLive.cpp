/**
 * BespokeSynth WASM - Live-instrument C ABI: pointer/touch, MIDI learn,
 * undo/redo, Scala tuning, and the Script module host hooks.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/WasmBridge.h"
#include "BespokeWasm/WasmBridgeInternal.h"
#include "BespokeWasm/AudioAnalysis.h"
#include "BespokeWasm/AudioRemote.h"
#include "BespokeWasm/MidiOutWire.h"
#include "BespokeWasm/WasmInputRouter.h"
#include "BespokeWasm/WasmModuleAdapter.h"
#include "BespokeWasm/ScriptNoteQueue.h"
#include "BespokeWasm/TuningTable.h"
#include "BespokeWasm/WasmRuntimeState.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iomanip>
#include <emscripten.h>
#include <sstream>
#include <string>
#include <utility>

using namespace bespoke::wasm;

namespace
{

   std::string escapeJson(const std::string& value)
   {
      std::string out;
      out.reserve(value.size() + 8);
      for (const char c : value)
      {
         switch (c)
         {
            case '"':
               out += "\\\"";
               break;
            case '\\':
               out += "\\\\";
               break;
            case '\n':
               out += "\\n";
               break;
            case '\r':
               out += "\\r";
               break;
            case '\t':
               out += "\\t";
               break;
            default:
               if (static_cast<unsigned char>(c) < 0x20)
               {
                  char escaped[8];
                  std::snprintf(escaped, sizeof(escaped), "\\u%04x", static_cast<unsigned char>(c));
                  out += escaped;
               }
               else
               {
                  out += c;
               }
         }
      }
      return out;
   }

   ModuleCanvas* canvas()
   {
      return runtimeState().canvas.get();
   }
}

extern "C" {

// --- Pointer / touch -------------------------------------------------------

EMSCRIPTEN_KEEPALIVE void bespoke_pointer_down(int pointerId, int x, int y, int button, int modifiers)
{
   gHostMouseDownCallCount.fetch_add(1, std::memory_order_relaxed);
   routePointerDown(pointerId, x, y, button, modifiers);
}

EMSCRIPTEN_KEEPALIVE void bespoke_pointer_move(int pointerId, int x, int y)
{
   routePointerMove(pointerId, x, y);
}

EMSCRIPTEN_KEEPALIVE void bespoke_pointer_up(int pointerId, int x, int y, int button)
{
   routePointerUp(pointerId, x, y, button);
}

EMSCRIPTEN_KEEPALIVE void bespoke_pointer_cancel(int pointerId)
{
   routePointerCancel(pointerId);
}

EMSCRIPTEN_KEEPALIVE void bespoke_long_press(int x, int y)
{
   if (auto* c = canvas())
      c->onLongPress(static_cast<float>(x), static_cast<float>(y));
}

EMSCRIPTEN_KEEPALIVE void bespoke_canvas_zoom(float factor, float centerX, float centerY)
{
   if (auto* c = canvas(); c && factor > 0.0f)
      c->zoom(factor, centerX, centerY);
}

EMSCRIPTEN_KEEPALIVE void bespoke_canvas_pan(float dx, float dy)
{
   if (const ModuleCanvas* c = canvas())
   {
      const float scale = c->getScale();
      canvas()->pan(dx / scale, dy / scale);
   }
}

EMSCRIPTEN_KEEPALIVE int bespoke_is_text_entry_active(void)
{
   auto* c = canvas();
   return c && c->isTextEntryActive() ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE void bespoke_text_input(const char* utf8)
{
   if (auto* c = canvas(); c && utf8)
      c->onTextInput(utf8);
}

EMSCRIPTEN_KEEPALIVE int bespoke_get_selection_count(void)
{
   auto* c = canvas();
   return c ? static_cast<int>(c->selection().size()) : 0;
}

EMSCRIPTEN_KEEPALIVE const char* bespoke_copy_selection_json(void)
{
   auto& state = runtimeState();
   auto* c = canvas();
   if (c && c->noteEditorHasFocus())
      state.liveJsonBuffer = c->noteEditorCopy(); // the notes' own text form
   else
      state.liveJsonBuffer = c ? c->copySelectionJson() : std::string();
   return state.liveJsonBuffer.c_str();
}

EMSCRIPTEN_KEEPALIVE int bespoke_paste_json(const char* json, float x, float y)
{
   auto* c = canvas();
   if (!c || !json)
      return 0;
   if (c->noteEditorHasFocus() && c->noteEditorPaste(json))
      return 0;
   return static_cast<int>(c->pasteJson(json, x, y).size());
}

/**
 * Adds the clips of a MIDI import (patch JSON of `noteclip` modules, src/clips/midiReader.ts) centred
 * on a canvas point and sets the tempo when `bpm` is above 0, as one undo step. Returns the clips added.
 */
EMSCRIPTEN_KEEPALIVE int bespoke_import_note_clips(const char* json, float x, float y, float bpm)
{
   auto* c = canvas();
   if (!c || !json)
      return 0;
   return static_cast<int>(c->importNoteClips(json, x, y, bpm).size());
}

EMSCRIPTEN_KEEPALIVE void bespoke_delete_selection(void)
{
   auto* c = canvas();
   if (c && c->noteEditorHasFocus())
      c->noteEditorDelete();
   else if (c)
      c->deleteSelection();
}

// --- Note editor (the piano roll) ------------------------------------------

/** Opens the piano roll on a `noteclip`, or closes it (-1). Returns 1 when it is open on that module. */
EMSCRIPTEN_KEEPALIVE int bespoke_open_note_editor(int moduleId)
{
   auto* c = canvas();
   if (!c)
      return 0;
   if (moduleId >= 0)
      return c->openNoteEditor(moduleId) ? 1 : 0;
   c->closeNoteEditor();
   return 0;
}

EMSCRIPTEN_KEEPALIVE int bespoke_note_editor_has_focus(void)
{
   auto* c = canvas();
   return c && c->noteEditorHasFocus() ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE int bespoke_note_editor_contains(float x, float y)
{
   auto* c = canvas();
   return c && c->noteEditorContains(x, y) ? 1 : 0;
}

/** Wheel at a canvas point: 1 when the note editor is there and used it. */
EMSCRIPTEN_KEEPALIVE int bespoke_note_editor_wheel(float deltaX, float deltaY, float x, float y, int modifiers)
{
   auto* c = canvas();
   return c && c->noteEditorWheel(deltaX, deltaY, x, y, modifiers) ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE void bespoke_note_editor_pinch(float factorX, float factorY, float x, float y, float dx, float dy)
{
   if (auto* c = canvas())
      c->noteEditorPinch(factorX, factorY, x, y, dx, dy);
}

/** The editor's view, layout, selection and what a screen reader should hear (src/app/noteEditor.ts). */
EMSCRIPTEN_KEEPALIVE const char* bespoke_get_note_editor_json(void)
{
   auto* c = canvas();
   runtimeState().liveJsonBuffer = c ? c->noteEditorJson() : std::string("{\"open\":false}");
   return runtimeState().liveJsonBuffer.c_str();
}

/**
 * A note clicked in the editor, on the clip's own Note cables. 0 when they cannot sound now (the
 * transport is stopped, so the engine is silent, or nothing is patched): the host plays a tone instead.
 */
EMSCRIPTEN_KEEPALIVE int bespoke_preview_note(int moduleId, int pitch, float velocity, int isNoteOn)
{
   auto* c = canvas();
   const Module* module = c ? std::as_const(*c).getModule(moduleId) : nullptr;
   if (!module || !module->noteClip() || pitch < 0 || pitch > 127)
      return 0;
   if (!c->isTransportPlaying())
   {
      clearScriptNoteQueue(moduleId); // the stop ended what sounded; nothing may wait for the next Play
      return 0;
   }
   if (isNoteOn && !c->hasOutgoingConnection(moduleId))
      return 0;
   WasmNoteEvent note;
   note.pitch = pitch;
   note.velocity = isNoteOn ? std::clamp(velocity, 0.0f, 1.0f) : 0.0f;
   note.isNoteOn = isNoteOn != 0;
   return queueScriptNote(moduleId, note) ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE void bespoke_zoom_to_fit(void)
{
   if (auto* c = canvas())
      c->zoomToFit();
}

EMSCRIPTEN_KEEPALIVE void bespoke_fit_on_open(void)
{
   if (auto* c = canvas())
      c->fitOpenedPatch(runtimeState().surface.width, runtimeState().surface.height);
}

EMSCRIPTEN_KEEPALIVE const char* bespoke_get_module_info_json(int moduleId)
{
   runtimeState().liveJsonBuffer = "{}";
   auto* c = canvas();
   const Module* module = c ? std::as_const(*c).getModule(moduleId) : nullptr;
   if (!module)
      return runtimeState().liveJsonBuffer.c_str();
   // Screen coordinates are CSS pixels relative to the canvas (same space as input).
   constexpr float kCanvasTop = 40.0f;
   const float scale = static_cast<const ModuleCanvas*>(c)->getScale();
   std::ostringstream out;
   out << "{\"id\":" << moduleId << ",\"type\":\"" << escapeJson(module->getType()) << "\""
       << ",\"x\":" << module->getX() << ",\"y\":" << module->getY()
       << ",\"width\":" << module->getWidth() << ",\"height\":" << module->getHeight()
       << ",\"screenX\":" << (module->getX() + c->getOffsetX()) * scale
       << ",\"screenY\":" << (module->getY() + c->getOffsetY()) * scale + kCanvasTop
       << ",\"scale\":" << scale << "}";
   runtimeState().liveJsonBuffer = out.str();
   return runtimeState().liveJsonBuffer.c_str();
}

/** A control's box in canvas pixels: {"x":..,"y":..,"width":..,"height":..}, or {} when it shows none. */
EMSCRIPTEN_KEEPALIVE const char* bespoke_get_control_rect_json(int moduleId, const char* controlName)
{
   runtimeState().liveJsonBuffer = "{}";
   auto* c = canvas();
   float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
   if (!c || !controlName || !c->controlScreenRect(moduleId, controlName, x, y, w, h))
      return runtimeState().liveJsonBuffer.c_str();
   std::ostringstream out;
   out << "{\"x\":" << x << ",\"y\":" << y << ",\"width\":" << w << ",\"height\":" << h << "}";
   runtimeState().liveJsonBuffer = out.str();
   return runtimeState().liveJsonBuffer.c_str();
}

// --- Recording: stem arming and taps (docs/wasm/samples.md#recording) -----------------------

/** Arms (1) or disarms (0) a module for stem recording; 1 when that changed it. Session only. */
EMSCRIPTEN_KEEPALIVE int bespoke_set_module_stem_armed(int moduleId, int armed)
{
   auto* c = canvas();
   return c && c->setModuleStemArmed(moduleId, armed != 0) ? 1 : 0;
}

/** Armed modules, ascending: [{"id":3,"type":"oscillator","name":"Oscillator 3"}]. */
EMSCRIPTEN_KEEPALIVE const char* bespoke_get_stem_armed_json(void)
{
   runtimeState().liveJsonBuffer = "[]";
   auto* c = canvas();
   if (!c)
      return runtimeState().liveJsonBuffer.c_str();
   std::ostringstream out;
   out << "[";
   bool first = true;
   for (const int id : c->stemArmedModules())
   {
      const Module* module = std::as_const(*c).getModule(id);
      if (!module)
         continue;
      out << (first ? "" : ",") << "{\"id\":" << id << ",\"type\":\"" << escapeJson(module->getType())
          << "\",\"name\":\"" << escapeJson(module->displayName()) << "\"}";
      first = false;
   }
   out << "]";
   runtimeState().liveJsonBuffer = out.str();
   return runtimeState().liveJsonBuffer.c_str();
}

/** A take is recording (1) or not (0): armed modules draw a lit record dot while it does. */
EMSCRIPTEN_KEEPALIVE void bespoke_set_recording_active(int active)
{
   if (auto* c = canvas())
      c->setRecordingActive(active != 0);
}

/**
 * Stem taps on this module's own engine, for the main-thread players (the AudioWorklet engine has
 * bespoke_audio_set_stem_taps). Call between blocks; returns the taps set.
 */
EMSCRIPTEN_KEEPALIVE int bespoke_set_stem_taps(const int* moduleIds, int count)
{
   auto& state = runtimeState();
   return state.audioGraphEngine ? state.audioGraphEngine->setStemTaps(moduleIds, count) : 0;
}

/** Stem `stem`, channel 0/1, of the last bespoke_process_audio_block (planar floats); 0 when none. */
EMSCRIPTEN_KEEPALIVE const float* bespoke_get_stem_buffer(int stem, int channel)
{
   auto& state = runtimeState();
   return state.audioGraphEngine ? state.audioGraphEngine->stemChannel(stem, channel) : nullptr;
}

/**
 * What lands under a drop at a canvas point (CSS pixels, the pointer-input space):
 * {"moduleId":-1|id,"type":"sampler","worldX":..,"worldY":..}, or {} above the canvas.
 */
EMSCRIPTEN_KEEPALIVE const char* bespoke_drop_target_json(float x, float y)
{
   runtimeState().liveJsonBuffer = "{}";
   auto* c = canvas();
   int moduleId = -1;
   float worldX = 0.0f, worldY = 0.0f;
   if (!c || !c->dropTarget(x, y, moduleId, worldX, worldY))
      return runtimeState().liveJsonBuffer.c_str();
   const Module* module = moduleId >= 0 ? std::as_const(*c).getModule(moduleId) : nullptr;
   std::ostringstream out;
   out << "{\"moduleId\":" << (module ? moduleId : -1) << ",\"type\":\""
       << escapeJson(module ? module->getType() : std::string()) << "\",\"worldX\":" << worldX
       << ",\"worldY\":" << worldY << "}";
   runtimeState().liveJsonBuffer = out.str();
   return runtimeState().liveJsonBuffer.c_str();
}

EMSCRIPTEN_KEEPALIVE const char* bespoke_get_modules_json(void)
{
   runtimeState().liveJsonBuffer = "[]";
   auto* c = canvas();
   if (!c)
      return runtimeState().liveJsonBuffer.c_str();
   const auto snapshot = c->createStateSnapshot();
   std::ostringstream out;
   out << "[";
   for (size_t i = 0; i < snapshot.modules.size(); ++i)
   {
      const auto& module = snapshot.modules[i];
      out << (i ? "," : "") << "{\"id\":" << module.id << ",\"type\":\"" << escapeJson(module.type) << "\"}";
   }
   out << "]";
   runtimeState().liveJsonBuffer = out.str();
   return runtimeState().liveJsonBuffer.c_str();
}

/**
 * Every module with its controls, described by the adapters' ParamDescriptors: the export dialog
 * lists the modules that can be stems, and the parameter outline (src/ui/paramOutline.ts) builds
 * a range or select for each control. Hidden and step-mask controls are left out.
 */
EMSCRIPTEN_KEEPALIVE const char* bespoke_get_outline_json(void)
{
   runtimeState().liveJsonBuffer = "[]";
   auto* c = canvas();
   if (!c)
      return runtimeState().liveJsonBuffer.c_str();
   const auto snapshot = c->createStateSnapshot();
   auto& registry = WasmModuleAdapterRegistry::instance();
   std::ostringstream out;
   out << std::setprecision(9) << "[";
   bool firstModule = true;
   for (const auto& saved : snapshot.modules)
   {
      const Module* module = std::as_const(*c).getModule(saved.id);
      if (!module)
         continue;
      const WasmModuleAdapter* adapter = registry.find(module->getType());
      bool audioOut = false;
      if (adapter)
      {
         for (const auto& port : adapter->outputPorts())
            audioOut = audioOut || port.type == PortType::Audio;
      }
      out << (firstModule ? "" : ",") << "{\"id\":" << saved.id << ",\"type\":\"" << escapeJson(module->getType())
          << "\",\"name\":\"" << escapeJson(module->displayName()) << "\",\"audioOut\":" << (audioOut ? "true" : "false")
          << ",\"controls\":[";
      firstModule = false;
      bool firstControl = true;
      const ParamTable params = adapter ? adapter->paramTable() : ParamTable{};
      for (const auto& param : params)
      {
         float value = 0.0f;
         if (param.display == ParamDisplay::Hidden || param.kind == ParamKind::Mask16 ||
             !c->getModuleControlValue(saved.id, param.name, value) || !std::isfinite(value))
            continue;
         const bool integer = param.kind != ParamKind::Float;
         out << (firstControl ? "" : ",") << "{\"name\":\"" << escapeJson(param.name) << "\",\"label\":\""
             << escapeJson(param.displayLabel()) << "\",\"min\":" << param.minValue << ",\"max\":" << param.maxValue
             << ",\"value\":" << value << ",\"integer\":" << (integer ? "true" : "false")
             << ",\"log\":" << (param.logarithmic ? "true" : "false") << ",\"choices\":[";
         for (size_t i = 0; i < param.choices.size(); ++i)
            out << (i ? "," : "") << "\"" << escapeJson(param.choices[i]) << "\"";
         out << "]}";
         firstControl = false;
      }
      out << "],\"clip\":" << (module->noteClip() ? "true" : "false") << ",\"steps\":[";
      bool firstRow = true;
      for (const Module::StepRow& row : module->stepRows())
      {
         out << (firstRow ? "" : ",") << "{\"label\":\"" << escapeJson(row.label) << "\",\"cell\":\"" << row.cell
             << "\",\"steps\":" << row.steps << ",\"words\":[";
         firstRow = false;
         for (size_t i = 0; i < row.words.size(); ++i)
            out << (i ? "," : "") << "{\"name\":\"" << row.words[i] << "\",\"value\":"
                << static_cast<int>(module->getControlValue(row.words[i])) << "}";
         out << "]}";
      }
      out << "]}";
   }
   out << "]";
   runtimeState().liveJsonBuffer = out.str();
   return runtimeState().liveJsonBuffer.c_str();
}

// --- MIDI learn / channel -------------------------------------------------

/** -1 = omni (default); 0-15 = only that channel's notes reach the graph. */
EMSCRIPTEN_KEEPALIVE void bespoke_set_midi_note_channel(int channel)
{
   if (auto* c = canvas())
      c->setMidiNoteChannel(channel < 0 || channel > 15 ? -1 : channel);
}

EMSCRIPTEN_KEEPALIVE int bespoke_get_midi_note_channel(void)
{
   auto* c = canvas();
   return c ? c->midiNoteChannel() : -1;
}

EMSCRIPTEN_KEEPALIVE int bespoke_midi_learn_arm(int moduleId, const char* controlName)
{
   auto* c = canvas();
   return c && c->armMidiLearn(moduleId, controlName ? controlName : "") ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE int bespoke_midi_learn_arm_at(int x, int y)
{
   auto* c = canvas();
   return c && c->armMidiLearnAt(static_cast<float>(x), static_cast<float>(y)) ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE void bespoke_midi_learn_cancel(void)
{
   if (auto* c = canvas())
      c->cancelMidiLearn();
}

EMSCRIPTEN_KEEPALIVE int bespoke_midi_learn_get_module(void)
{
   auto* c = canvas();
   return c ? c->midiLearnModuleId() : -1;
}

EMSCRIPTEN_KEEPALIVE const char* bespoke_midi_learn_get_control(void)
{
   auto* c = canvas();
   runtimeState().liveJsonBuffer = c ? c->midiLearnControl() : std::string();
   return runtimeState().liveJsonBuffer.c_str();
}

EMSCRIPTEN_KEEPALIVE int bespoke_midi_cc_unbind(int moduleId, const char* controlName)
{
   auto* c = canvas();
   return c && c->removeMidiCcBinding(moduleId, controlName ? controlName : "") ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE const char* bespoke_get_midi_cc_map_json(void)
{
   runtimeState().liveJsonBuffer = "[]";
   auto* c = canvas();
   if (!c)
      return runtimeState().liveJsonBuffer.c_str();
   const auto map = c->midiCcMap();
   std::ostringstream out;
   out << "[";
   for (size_t i = 0; i < map.size(); ++i)
   {
      const auto& binding = map[i];
      out << (i ? "," : "") << "{\"channel\":" << binding.channel << ",\"cc\":" << binding.cc
          << ",\"moduleId\":" << binding.moduleId << ",\"control\":\"" << escapeJson(binding.controlName)
          << "\",\"min\":" << binding.min << ",\"max\":" << binding.max << "}";
   }
   out << "]";
   runtimeState().liveJsonBuffer = out.str();
   return runtimeState().liveJsonBuffer.c_str();
}

// --- Undo / redo -----------------------------------------------------------

EMSCRIPTEN_KEEPALIVE int bespoke_undo(void)
{
   auto* c = canvas();
   return c && c->undo() ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE int bespoke_redo(void)
{
   auto* c = canvas();
   return c && c->redo() ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE int bespoke_get_undo_depth(void)
{
   auto* c = canvas();
   return c ? c->undoDepth() : 0;
}

EMSCRIPTEN_KEEPALIVE int bespoke_get_redo_depth(void)
{
   auto* c = canvas();
   return c ? c->redoDepth() : 0;
}

EMSCRIPTEN_KEEPALIVE void bespoke_clear_undo_history(void)
{
   if (auto* c = canvas())
      c->clearUndoHistory();
}

// --- Scala tuning ----------------------------------------------------------

EMSCRIPTEN_KEEPALIVE int bespoke_scale_set_tuning(const char* kind, const char* text, const char* name)
{
   auto* c = canvas();
   ScaleModule* scale = c ? c->getScale() : nullptr;
   if (!scale || !kind)
      return 0;
   const std::string key = kind;
   if (key != "scl" && key != "kbm")
      return 0;
   scale->setStringProperty(key + "Name", name ? name : "");
   // Parses the table and republishes so audio picks up the new frequencies.
   c->setModuleStringProperty(scale->getId(), key, text ? text : "", false);
   return scale->tuningError().empty() ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE const char* bespoke_scale_get_tuning_error(void)
{
   auto* c = canvas();
   ScaleModule* scale = c ? c->getScale() : nullptr;
   runtimeState().liveJsonBuffer = scale ? scale->tuningError() : std::string();
   return runtimeState().liveJsonBuffer.c_str();
}

EMSCRIPTEN_KEEPALIVE float bespoke_get_note_frequency(int pitch)
{
   auto* c = canvas();
   ScaleModule* scale = c ? c->getScale() : nullptr;
   return noteFrequency(scale ? scale->tuningTable().data() : nullptr, pitch);
}

// --- Graph notes for the MIDI output ---------------------------------------

/**
 * While on, the engine keeps a ring of the notes its note sources and processors emit
 * (sequencers, drum machine, script, arpeggiator, chorder...) for bespoke_drain_graph_notes.
 * The host turns it on only while a MIDI output port is selected.
 */
EMSCRIPTEN_KEEPALIVE void bespoke_set_graph_note_capture(int enabled)
{
   auto& state = runtimeState();
   if (state.audioGraphEngine)
      state.audioGraphEngine->setMidiOutCapture(enabled != 0);
}

/**
 * Pops up to `maxEvents` captured graph notes (and their expression) into `out`, kMidiOutWords
 * ints each (MidiOutWire.h). Returns the number of events.
 */
EMSCRIPTEN_KEEPALIVE int bespoke_drain_graph_notes(int* out, int maxEvents)
{
   auto& state = runtimeState();
   if (!out || maxEvents <= 0 || !state.audioGraphEngine)
      return 0;
   return drainMidiOutPacked(*state.audioGraphEngine, out, maxEvents);
}

/**
 * Adds what recording clips captured to their clips: `count` records of the worklet engine
 * (ClipCapture.h) at `records`, then those of the engine in this module. Returns how many.
 */
EMSCRIPTEN_KEEPALIVE int bespoke_pump_clip_records(const int* records, int count)
{
   auto& state = runtimeState();
   if (!state.canvas)
      return 0;
   int applied = 0;
   if (records && count > 0)
   {
      state.canvas->applyClipRecords(reinterpret_cast<const ClipRecord*>(records), count);
      applied += count;
   }
   if (state.audioGraphEngine)
   {
      if (!state.canvas->isTransportPlaying())
         state.audioGraphEngine->endClipCaptures();
      static ClipRecord batch[256];
      const int got = state.audioGraphEngine->drainClipRecords(batch, 256);
      if (got > 0)
         state.canvas->applyClipRecords(batch, got);
      applied += got;
   }
   return applied;
}

/**
 * 1 when a Note processor with no Note cable is listening to the performance (QWERTY / MIDI in),
 * so the processor's output - not the raw key - is what reaches MIDI out.
 */
EMSCRIPTEN_KEEPALIVE int bespoke_performance_notes_processed(void)
{
   auto& state = runtimeState();
   if (!state.canvas)
      return 0;
   const auto snapshot = state.canvas->getAudioGraphSnapshot();
   return snapshot && snapshot->processPlan.performanceNotesProcessed ? 1 : 0;
}

/** Saved modules whose type this build doesn't have (kept as labelled placeholders). */
EMSCRIPTEN_KEEPALIVE int bespoke_get_placeholder_count(void)
{
   auto* c = canvas();
   return c ? c->placeholderCount() : 0;
}

// --- Script module host ----------------------------------------------------

EMSCRIPTEN_KEEPALIVE void bespoke_set_scripting_enabled(int enabled)
{
   if (auto* c = canvas())
      c->setScriptingEnabled(enabled != 0);
}

/**
 * Queue a note from a script. Uncabled script modules play like a MIDI keyboard.
 * Returns 0 when rejected, 1 when queued on the script module's own Note cables (the engine
 * reports those to MIDI out), 2 when played on the performance path (the host echoes them).
 */
EMSCRIPTEN_KEEPALIVE int bespoke_script_note(int moduleId, int pitch, float velocity, int isNoteOn)
{
   auto& state = runtimeState();
   auto* c = canvas();
   if (!c || !state.audioGraphEngine || pitch < 0 || pitch > 127)
      return 0;
   const Module* module = std::as_const(*c).getModule(moduleId);
   if (!module || module->getType() != "script")
      return 0;
   const float clamped = std::max(0.0f, std::min(1.0f, velocity));
   if (!c->hasOutgoingConnection(moduleId))
   {
      queuePerformanceNote({ pitch, isNoteOn ? clamped : 0.0f, isNoteOn != 0, 0.0, 0 });
      return 2; // performance path: the engine does not report these to MIDI out
   }
   WasmNoteEvent note;
   note.pitch = pitch;
   note.velocity = isNoteOn ? clamped : 0.0f;
   note.isNoteOn = isNoteOn != 0;
   return queueScriptNote(moduleId, note) ? 1 : 0;
}

/** Script automation: applies immediately and is not recorded for undo. */
EMSCRIPTEN_KEEPALIVE int bespoke_script_set_control(int moduleId, const char* controlName, float value)
{
   auto* c = canvas();
   if (!c || !controlName)
      return 0;
   return c->setModuleControlValue(moduleId, controlName, value, false) ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE void bespoke_script_stopped(int moduleId)
{
   clearScriptNoteQueue(moduleId);
}

EMSCRIPTEN_KEEPALIVE double bespoke_get_transport_beat(void)
{
   return playingTransportBeat();
}

/** Copies the most recent output samples (analyzer ring) for diagnostics/tests. */
EMSCRIPTEN_KEEPALIVE int bespoke_copy_output_waveform(float* destination, int count)
{
   if (!destination || count <= 0)
      return 0;
   count = std::min(count, AudioAnalysis::kRingSize);
   AudioAnalysis::copyLatest(destination, count);
   return count;
}

EMSCRIPTEN_KEEPALIVE int bespoke_get_analyzer_cpu_fft_count(void)
{
   return static_cast<int>(AudioAnalysis::cpuSpectrumCount());
}

EMSCRIPTEN_KEEPALIVE int bespoke_get_analyzer_gpu_fft_count(void)
{
   return static_cast<int>(AudioAnalysis::gpuSpectrumCount());
}

EMSCRIPTEN_KEEPALIVE int bespoke_is_transport_playing(void)
{
   auto* c = canvas();
   return c && c->isTransportPlaying() ? 1 : 0;
}

} // extern "C"
