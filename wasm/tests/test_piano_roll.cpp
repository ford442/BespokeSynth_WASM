// The piano roll (#187): gestures, keyboard, clipboard and drawing of the editor on its own, then its
// share of the canvas's input, undo and view.
#include "test_common.h"

#include "BespokeWasm/PianoRoll.h"
#include "BespokeWasm/ScriptNoteQueue.h"
#include "BespokeWasm/adapters/NoteClipModuleAdapter.h"
#include "RecordingRenderer.h"

#include <chrono>
#include <cmath>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <vector>

namespace
{
   constexpr int kShift = 1;
   constexpr int kCtrl = 4;
   constexpr int kLeft = 37, kUp = 38, kRight = 39, kDown = 40;
   constexpr int kEnter = 13, kEscape = 27, kDelete = 46, kHome = 36, kEnd = 35, kPageUp = 33;

   ClipNote note(double start, double length, int pitch, float velocity = 0.5f)
   {
      ClipNote made;
      made.start = start;
      made.length = length;
      made.pitch = static_cast<int16_t>(pitch);
      made.velocity = velocity;
      return made;
   }

   /** Keeps the clip and everything the editor asked for. */
   struct TestHost : PianoRoll::Host
   {
      std::shared_ptr<const NoteClip> clip;
      std::vector<std::shared_ptr<const NoteClip>> steps; // undo steps: the clips before
      std::vector<int> heard;
      int stopped = 0;
      std::vector<std::string> notices;

      std::shared_ptr<const NoteClip> editClip(NoteClip next, bool merge) override
      {
         auto made = makeNoteClip(std::move(next));
         if (made->sameNotes(*clip))
            return clip;
         if (!merge || steps.empty())
            steps.push_back(clip);
         return clip = made;
      }
      void hearNote(int pitch, float, bool) override { heard.push_back(pitch); }
      void hearNothing() override { ++stopped; }
      void notice(const std::string& text) override { notices.push_back(text); }
   };

   struct Editor
   {
      TestHost host;
      PianoRoll roll{ host };
      PianoRoll::Scene scene;

      explicit Editor(std::vector<ClipNote> notes, double length = 8.0, float width = 1280.0f, float height = 720.0f)
      {
         NoteClip clip;
         clip.length = length;
         clip.notes = std::move(notes);
         scene.clip = host.clip = makeNoteClip(std::move(clip));
         scene.region.length = length;
         scene.title = "Lead";
         roll.setView(width, height, 40.0f);
         roll.open(7, scene);
      }

      void sync()
      {
         scene.clip = host.clip;
         roll.sync(scene);
      }
      const std::vector<ClipNote>& notes() const { return host.clip->notes; }
      float x(double beat) const { return roll.axis().xOf(beat); }
      float y(int pitch) const { return roll.yOf(pitch) + 0.5f * roll.rowHeight(); }
      void drag(float x0, float y0, float x1, float y1, int modifiers = 0)
      {
         roll.pointerDown(x0, y0, 0, modifiers);
         for (int i = 1; i <= 4; ++i)
            roll.pointerMove(x0 + (x1 - x0) * static_cast<float>(i) / 4.0f, y0 + (y1 - y0) * static_cast<float>(i) / 4.0f);
         roll.pointerUp(x1, y1);
         sync();
      }
      void click(float x0, float y0, int modifiers = 0) { drag(x0, y0, x0, y0, modifiers); }
      bool key(int code, int modifiers = 0)
      {
         sync();
         return roll.key(code, modifiers);
      }
      void press(PianoRoll::Button button)
      {
         const auto& rect = roll.layout().buttons[static_cast<size_t>(button)];
         click(rect.x + 0.5f * rect.w, rect.y + 0.5f * rect.h);
      }
      void box(double from, int high, double to, int low, int modifiers = 0)
      {
         drag(x(from), roll.yOf(high) + 1.0f, x(to), roll.yOf(low) + roll.rowHeight() - 1.0f, modifiers);
      }
   };

   bool near(double a, double b)
   {
      return std::fabs(a - b) < 1e-6;
   }

   void test_pointer()
   {
      Editor e({ note(0, 1, 60), note(2, 1, 64), note(4, 1, 67) });
      TEST("Open: docked under the title bar, with the keyboard", e.roll.isOpen() && e.roll.hasFocus() && !e.roll.layout().full && e.roll.layout().panel.y > 200.0f);
      TEST("A note is found where it is drawn", e.roll.noteAt(e.x(2.5), e.y(64)) == 1 && e.roll.noteAt(e.x(2.5), e.y(63)) == -1 && e.roll.noteAt(e.x(3.1), e.y(64)) == -1);

      e.click(e.x(6.1), e.y(62));
      TEST("Draw: a click adds a note on the grid", e.notes().size() == 4 && near(e.notes()[3].start, 6.0) && e.notes()[3].pitch == 62 && near(e.notes()[3].length, 0.25));
      TEST("...selected and heard", e.roll.selection() == std::vector<int>{ 3 } && !e.host.heard.empty() && e.host.heard.back() == 62 && e.host.stopped > 0);
      e.drag(e.x(1.0) + 2.0f, e.y(70), e.x(1.9), e.y(70));
      TEST("...a drag sets its length", e.notes().size() == 5 && near(e.notes()[1].start, 1.0) && near(e.notes()[1].length, 1.0));
      TEST("One undo step for each", e.host.steps.size() == 2);

      e.drag(e.x(2.5), e.y(64), e.x(3.5), e.y(66));
      TEST("Dragging a note moves it in time and pitch", near(e.notes()[2].start, 3.0) && e.notes()[2].pitch == 66 && e.host.steps.size() == 3);
      e.drag(e.x(5.0) - 3.0f, e.y(67), e.x(6.0) - 3.0f, e.y(67));
      TEST("Dragging its right edge resizes it", near(e.notes()[3].start, 4.0) && near(e.notes()[3].length, 2.0) && e.host.steps.size() == 4);
      const auto before = e.host.clip;
      e.roll.pointerDown(e.x(3.5), e.y(66), 0, 0);
      e.roll.pointerMove(e.x(5.0), e.y(70));
      TEST("The clip is not touched during a drag", e.host.clip == before);
      e.roll.key(kEscape, 0);
      e.roll.pointerUp(e.x(5.0), e.y(70));
      TEST("...and Escape drops it", e.host.clip == before && e.host.steps.size() == 4 && e.roll.isOpen());

      // Off the grid: a pitch drag keeps the timing.
      Editor played({ note(1.07, 0.4, 60) });
      played.drag(played.x(1.2), played.y(60), played.x(1.2), played.y(65));
      TEST("A pitch drag keeps the timing of a played note", near(played.notes()[0].start, 1.07) && played.notes()[0].pitch == 65);
      played.roll.setSnap(0);
      played.drag(played.x(1.2), played.y(65), played.x(1.2) + 10.0f, played.y(65));
      TEST("With snap off it moves freely", played.notes()[0].start > 1.07 && !near(played.notes()[0].start, std::round(played.notes()[0].start * 4) / 4));
   }

   void test_selection()
   {
      Editor e({ note(0, 1, 60), note(1, 1, 62), note(2, 1, 64), note(3, 1, 72) });
      e.press(PianoRoll::Button::Select);
      TEST("The Select button changes the tool", e.roll.tool() == PianoRoll::Tool::Select);
      e.box(0.2, 65, 2.2, 59);
      TEST("A box selects the notes it touches", e.roll.selection() == std::vector<int>({ 0, 1, 2 }) && e.host.steps.empty());
      e.box(3.2, 73, 3.8, 71, kShift);
      TEST("Shift adds to the selection", e.roll.selection().size() == 4);
      e.click(e.x(1.5), e.y(62), kShift);
      TEST("Shift-click takes a note out", e.roll.selection() == std::vector<int>({ 0, 2, 3 }));
      e.drag(e.x(0.5), e.y(60), e.x(1.5), e.y(61));
      TEST("Dragging one moves all selected", near(e.notes()[0].start, 1.0) && e.notes()[0].pitch == 61 && e.host.steps.size() == 1 && e.roll.selection().size() == 3);
      std::set<int> pitches;
      for (const int index : e.roll.selection())
         pitches.insert(e.notes()[static_cast<size_t>(index)].pitch);
      TEST("...and they stay selected, wherever they sort", pitches == std::set<int>({ 61, 65, 73 }));
      e.drag(e.x(1.5), e.y(61), e.x(-20.0), e.y(61));
      TEST("The first note stops the group at the clip's start", near(e.notes()[0].start, 0.0) && near(e.notes().back().start - e.notes()[0].start, 3.0));
      e.click(e.x(6.0), e.y(68));
      TEST("A click on nothing clears the selection and adds none", e.roll.selection().empty() && e.notes().size() == 4);

      // The selection follows the notes when the clip changes under the editor.
      e.click(e.x(3.5), e.y(73));
      const ClipNote kept = e.notes()[static_cast<size_t>(e.roll.selection().at(0))];
      NoteClip other = *e.host.clip;
      other.notes.push_back(note(0.0, 0.5, 40));
      e.host.clip = makeNoteClip(std::move(other));
      e.sync();
      TEST("The selection follows a note into a changed clip", e.roll.selection().size() == 1 && e.notes()[static_cast<size_t>(e.roll.selection()[0])] == kept);
      e.host.clip = makeNoteClip(NoteClip{});
      e.sync();
      TEST("...and is empty once that is gone", e.roll.selection().empty());
   }

   void test_velocity_and_length()
   {
      Editor e({ note(0, 1, 60, 0.5f), note(1, 1, 62, 0.5f), note(2, 1, 64, 0.5f), note(3, 1, 65, 0.5f) });
      e.drag(e.x(0.0) + 1.0f, e.roll.velocityY(1.0f), e.x(3.0), e.roll.velocityY(0.25f));
      TEST("A line across the velocity lane sets every bar it passes", near(e.notes()[0].velocity, 1.0) && std::fabs(e.notes()[1].velocity - 0.75f) < 0.02f &&
                                                                       std::fabs(e.notes()[3].velocity - 0.25f) < 0.01f && e.host.steps.size() == 1);
      e.roll.setTool(PianoRoll::Tool::Select);
      e.box(0.2, 63, 1.8, 59);
      const float first = e.notes()[0].velocity;
      const float second = e.notes()[1].velocity;
      const float third = e.notes()[2].velocity;
      e.drag(e.x(0.0) + 1.0f, e.roll.velocityY(first), e.x(0.0) + 1.0f, e.roll.velocityY(first - 0.3f));
      TEST("With several selected they change together", std::fabs(e.notes()[0].velocity - first + 0.3f) < 0.02f &&
                                                         std::fabs(e.notes()[1].velocity - second + 0.3f) < 0.02f && e.notes()[2].velocity == third);

      const auto& ruler = e.roll.layout().ruler;
      e.roll.wheel(0.0f, 400.0f, e.x(1.0), ruler.y + 30.0f, kCtrl);
      e.drag(e.x(8.0), ruler.y + 5.0f, e.x(6.0), ruler.y + 5.0f);
      TEST("The end marker sets the clip's length", near(e.host.clip->length, 6.0));
   }

   void test_keyboard()
   {
      Editor e({ note(0, 1, 60), note(2, 1, 64) });
      e.key(kRight, kCtrl);
      TEST("Ctrl+Right goes to the next note", near(e.roll.cursorBeat(), 2.0) && e.roll.cursorPitch() == 64 && e.roll.announcement() == "E4, bar 1 beat 3, 1 beat, velocity 64");
      e.key(kLeft, kCtrl);
      TEST("...and Ctrl+Left back", near(e.roll.cursorBeat(), 0.0) && e.roll.cursorPitch() == 60);
      e.key(kRight, kCtrl);
      e.key(kRight, kCtrl);
      TEST("...it says when there is none", e.roll.announcement() == "No more notes");
      e.key(kEnd);
      TEST("End goes to the last step", near(e.roll.cursorBeat(), 7.75));
      e.key(kPageUp);
      TEST("Page Up goes up an octave", e.roll.cursorPitch() == 76);
      e.key(kEnter);
      TEST("Enter adds a note at the cursor", e.notes().size() == 3 && near(e.notes()[2].start, 7.75) && e.notes()[2].pitch == 76 && e.roll.announcement().rfind("Added E5", 0) == 0);
      e.key(kEnter);
      TEST("...and selects the one that is there", e.roll.selection() == std::vector<int>{ 2 } && e.notes().size() == 3);
      const size_t steps = e.host.steps.size();
      for (int i = 0; i < 4; ++i)
         e.key(kLeft);
      e.key(kUp, kShift);
      TEST("Arrows move the selection, as one undo step", near(e.notes()[2].start, 6.75) && e.notes()[2].pitch == 88 && e.host.steps.size() == steps + 1);
      e.key(kRight, kShift);
      TEST("Shift+Right makes it longer, as another", near(e.notes()[2].length, 0.5) && e.host.steps.size() == steps + 2);
      const float velocity = e.notes()[2].velocity;
      e.key(kUp, kCtrl);
      TEST("Ctrl+Up makes it louder", e.notes()[2].velocity > velocity);
      e.key(kEscape);
      TEST("Escape clears the selection first", e.roll.selection().empty() && e.roll.isOpen());
      e.key(kDelete);
      TEST("Delete takes the note under the cursor", e.notes().size() == 2);
      e.key(kHome);
      TEST("Home goes to the start", near(e.roll.cursorBeat(), 0.0));
      TEST("Space is not the editor's", !e.key(32));
      TEST("...nor is Ctrl+Z", !e.key(90, kCtrl));

      e.key(65, kCtrl);
      TEST("Ctrl+A selects all", e.roll.selection().size() == 2);
      e.key(68, kCtrl);
      TEST("Ctrl+D repeats the bar behind itself", e.notes().size() == 4 && near(e.notes()[2].start, 4.0) && near(e.notes()[3].start, 6.0) && e.roll.selection() == std::vector<int>({ 2, 3 }));

      e.key(121, kShift);
      TEST("Shift+F10 opens the menu", e.roll.openMenu() == PianoRoll::Menu::Edit && e.roll.announcement() == "Menu, Delete");
      e.key(kDown);
      TEST("...arrows walk it", e.roll.announcement() == "Cut");
      e.key(kUp);
      e.key(kEnter);
      TEST("...Enter runs the item", e.notes().size() == 2 && e.roll.openMenu() == PianoRoll::Menu::None);
      e.key(kEscape);
      TEST("Escape closes the editor at last", !e.roll.isOpen());
      TEST("...which then takes no keys", !e.key(kLeft));
   }

   void test_clipboard_and_limits()
   {
      NoteClip clip;
      clip.length = 8.0;
      clip.notes = { note(1, 1, 60), note(2.5, 0.5, 64) };
      NoteExpression bend;
      bend.pitchBend = 1.5f;
      clip.expressions = { bend };
      clip.notes[1].expression = 0;
      Editor e({});
      e.host.clip = makeNoteClip(std::move(clip));
      e.sync();
      TEST("Nothing selected, nothing copied", e.roll.copyText().empty());
      e.roll.selectAll();
      const std::string text = e.roll.copyText();
      NoteClip copied;
      TEST("A copy is a clip that starts at 0", noteClipFromText(text, copied) && copied.notes.size() == 2 && near(copied.notes[0].start, 0.0) && near(copied.notes[1].start, 1.5));
      TEST("A paste goes behind it, with its expression", e.roll.pasteText(text) && e.notes().size() == 4 && near(e.notes()[2].start, 3.0) && near(e.notes()[3].start, 4.5) &&
                                                          e.notes()[3].expression >= 0 && e.host.clip->expressions[static_cast<size_t>(e.notes()[3].expression)].pitchBend == 1.5f);
      TEST("Other text is refused", !e.roll.pasteText("{\"modules\":[]}") && !e.roll.pasteText("hello") && e.notes().size() == 4);

      std::vector<ClipNote> full;
      for (size_t i = 0; i < kMaxClipNotes; ++i)
         full.push_back(note(static_cast<double>(i) * 0.25, 0.25, 60));
      Editor most(std::move(full), 4096.0);
      const auto before = most.host.clip;
      most.click(most.x(1.0), most.y(64));
      most.roll.selectAll();
      most.roll.duplicateSelection();
      TEST("A full clip takes no more notes, and says so", most.host.clip == before && most.host.notices.size() == 2);
      most.roll.deleteSelection();
      TEST("...and can be emptied", most.notes().empty());
   }

   void test_scale_and_menus()
   {
      Editor e({ note(0, 1, 61) });
      e.scene.scalePitches = 0b101010110101; // C major
      e.scene.scaleName = "C Major";
      e.sync();
      TEST("Without Snap to scale any pitch goes", e.roll.snap() == kDefaultBeatSnap);
      e.press(PianoRoll::Button::View);
      TEST("The View button opens its menu", e.roll.openMenu() == PianoRoll::Menu::View);
      TEST("Items run by label", e.roll.runMenuItem("Snap to scale") && !e.roll.runMenuItem("Snap to scale"));
      e.click(e.x(2.0) + 2.0f, e.y(66));
      TEST("Snap to scale puts a new note in the scale", e.notes()[1].pitch == 65 || e.notes()[1].pitch == 67);
      e.key(kUp);
      TEST("...and an arrow key takes the next step of it", e.notes()[1].pitch == 67 || e.notes()[1].pitch == 69);
      e.roll.selectAll();
      e.press(PianoRoll::Button::Edit);
      TEST("Move into scale", e.roll.runMenuItem("Move into scale") && (e.notes()[0].pitch == 60 || e.notes()[0].pitch == 62));
      e.press(PianoRoll::Button::Snap);
      const auto items = e.roll.menuItems();
      TEST("The snap menu marks the current one", items.size() == static_cast<size_t>(kBeatSnapCount) && items[kDefaultBeatSnap] == "* 1/16");
      e.roll.runMenuItem("1/8T");
      TEST("...and sets another", near(e.roll.grid(), 1.0 / 3.0));
      e.click(e.x(5.0) + 2.0f, e.y(64));
      TEST("A triplet grid holds", near(e.notes().back().start, 5.0) && near(e.notes().back().length, 1.0 / 3.0));

      Editor phone({ note(0, 1, 60) }, 8.0, 640.0f, 360.0f);
      TEST("A phone in landscape gives the editor everything", phone.roll.layout().full && phone.roll.layout().panel.h == 360.0f && phone.roll.layout().grid.h > 150.0f);
      bool reachable = true;
      for (const auto button : { PianoRoll::Button::Draw, PianoRoll::Button::Select, PianoRoll::Button::Snap, PianoRoll::Button::Edit, PianoRoll::Button::View, PianoRoll::Button::Close })
      {
         const auto& rect = phone.roll.layout().buttons[static_cast<size_t>(button)];
         reachable = reachable && rect.w >= 44.0f && rect.h >= 44.0f && rect.x >= 0.0f && rect.x + rect.w <= 640.0f;
      }
      TEST("...with every button a finger wide", reachable);
      phone.press(PianoRoll::Button::View);
      TEST("...and its menus inside the screen", phone.roll.menuItems().size() >= 5 && phone.roll.contains(638.0f, 180.0f));
      phone.press(PianoRoll::Button::Close);
      phone.press(PianoRoll::Button::Close);
      TEST("Close closes it", !phone.roll.isOpen());
   }

   void test_view()
   {
      Editor e({ note(0, 1, 60), note(30, 1, 64) }, 32.0);
      const float at = e.x(3.0);
      const double beat = e.roll.axis().beatAt(at);
      const double zoom = e.roll.axis().pxPerBeat;
      e.roll.wheel(0.0f, -100.0f, at, e.y(60), kCtrl);
      TEST("Ctrl and the wheel zoom about the pointer", e.roll.axis().pxPerBeat > zoom && std::fabs(e.roll.axis().beatAt(at) - beat) < 0.01);
      const int pitch = e.roll.pitchAt(e.roll.layout().grid.y + 1.0f);
      e.roll.wheel(0.0f, 100.0f, at, e.y(60), 0);
      TEST("A plain wheel scrolls the pitches", e.roll.pitchAt(e.roll.layout().grid.y + 1.0f) < pitch);
      const double first = e.roll.axis().firstBeat;
      e.roll.wheel(0.0f, 100.0f, at, e.y(60), kShift);
      TEST("...with Shift the time", e.roll.axis().firstBeat > first);
      const float row = e.roll.rowHeight();
      e.roll.pinch(1.0f, 1.4f, at, e.y(60), 0.0f, 0.0f);
      TEST("Two fingers zoom the rows", e.roll.rowHeight() > row);
      e.roll.pinch(NAN, 1.0f, at, 0.0f, 0.0f, 0.0f);
      e.roll.pinch(1e-9f, 1e-9f, at, e.y(60), 1e9f, 1e9f);
      e.roll.pinch(1e9f, 1e9f, at, e.y(60), -1e9f, -1e9f);
      TEST("No gesture takes the view out of range", std::isfinite(e.roll.axis().firstBeat) && e.roll.axis().firstBeat >= 0.0 && e.roll.rowHeight() <= 32.0f);
      e.roll.showAll();
      TEST("Show all shows both ends", e.x(0.0) >= e.roll.layout().grid.x - 1.0f && e.x(32.0) <= 1281.0f && e.roll.noteAt(e.x(30.5), e.y(64)) == 1);
   }

   void test_drawing()
   {
      std::mt19937 random(5);
      std::vector<ClipNote> many;
      for (int i = 0; i < 5000; ++i)
         many.push_back(note(i * 0.125, 0.12, 48 + static_cast<int>(random() % 24)));
      Editor e(std::move(many), 625.0);
      RecordingRenderer renderer;
      e.roll.render(renderer);
      const int shown = e.roll.notesDrawn();
      TEST("Only the notes in view are drawn", shown > 60 && shown <= 130);
      e.roll.showAll();
      renderer.beginFrame(1280, 720, 1.0f, 0.0f);
      e.roll.render(renderer);
      TEST("Zoomed out, notes under others are left out", e.roll.notesDrawn() + e.roll.notesCovered() == 5000 && e.roll.notesCovered() > 0);

      // What a frame costs while a 5,000-note clip scrolls; the GPU's share needs a real one.
      e.roll.wheel(0.0f, -600.0f, 640.0f, 500.0f, kCtrl);
      const auto from = std::chrono::steady_clock::now();
      constexpr int kFrames = 200;
      for (int i = 0; i < kFrames; ++i)
      {
         renderer.beginFrame(1280, 720, 1.0f, 0.0f);
         e.roll.wheel(20.0f, 0.0f, 640.0f, 500.0f, 0);
         e.sync();
         e.roll.render(renderer);
      }
      const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count() / kFrames;
      printf("  5,000 notes, scrolling: %.3f ms per frame, %d drawn\n", ms, e.roll.notesDrawn());
      TEST("A scrolling 5,000-note clip builds its frame in under 4 ms", ms < 4.0);

      Editor ghosts({ note(0, 1, 60) }, 8.0);
      ghosts.roll.render(renderer);
      renderer.beginFrame(1280, 720, 1.0f, 0.0f);
      ghosts.roll.render(renderer);
      const size_t plain = renderer.calls.size();
      NoteClip other;
      other.length = 2.0;
      other.notes = { note(0, 0.5, 64), note(1, 0.5, 65) };
      ghosts.scene.ghosts.push_back({ makeNoteClip(std::move(other)), {}, 0 });
      ghosts.scene.ghosts.back().region.length = 2.0;
      ghosts.scene.ghosts.back().region.loop = true;
      ghosts.sync();
      renderer.beginFrame(1280, 720, 1.0f, 0.0f);
      ghosts.roll.render(renderer);
      TEST("Another clip is drawn behind, over again as it loops", renderer.calls.size() >= plain + 8);
      TEST("...and cannot be hit", ghosts.roll.noteAt(ghosts.x(0.2), ghosts.y(64)) == -1);
   }

   /** Random input of every kind: the clip stays in normal form and the editor on its feet. */
   void test_random_input()
   {
      std::mt19937 random(187);
      const auto pick = [&](int count)
      {
         return static_cast<int>(random() % static_cast<unsigned>(count));
      };
      bool normal = true;
      bool selected = true;
      RecordingRenderer renderer;
      for (int run = 0; run < 12; ++run)
      {
         Editor e({ note(0, 1, 60), note(2, 1, 64) }, 8.0, run % 3 ? 1280.0f : 500.0f, run % 2 ? 720.0f : 330.0f);
         e.scene.scalePitches = run % 2 ? 0b101010110101 : 0;
         for (int i = 0; i < 700; ++i)
         {
            const float x = static_cast<float>(pick(1400)) - 50.0f;
            const float y = static_cast<float>(pick(800)) - 40.0f;
            const int modifiers = pick(4) == 0 ? pick(16) : 0;
            switch (pick(9))
            {
               case 0:
               case 1: e.roll.pointerDown(x, y, pick(8) ? 0 : pick(3), modifiers); break;
               case 2:
               case 3: e.roll.pointerMove(x, y); break;
               case 4: e.roll.pointerUp(x, y); break;
               case 5: e.roll.wheel(static_cast<float>(pick(400) - 200), static_cast<float>(pick(400) - 200), x, y, modifiers); break;
               case 6:
               {
                  constexpr int kKeys[] = { 8, 13, 27, 33, 34, 35, 36, 37, 38, 39, 40, 46, 65, 68, 93, 121 };
                  e.roll.key(kKeys[pick(16)], modifiers);
                  break;
               }
               case 7:
                  e.roll.longPress(x, y);
                  if (e.roll.isOpen())
                     (void)e.roll.pasteText(e.roll.copyText());
                  break;
               default:
                  e.host.clip = pick(12) || e.host.steps.empty() ? e.host.clip : e.host.steps[static_cast<size_t>(pick(static_cast<int>(e.host.steps.size())))];
                  break;
            }
            if (!e.roll.isOpen())
               e.roll.open(7, e.scene);
            if (e.host.clip->notes.size() > 3000)
               e.host.clip = makeNoteClip(NoteClip{});
            e.sync();
            e.roll.render(renderer);
            normal = normal && noteClipIsNormal(*e.host.clip);
            for (const int index : e.roll.selection())
               selected = selected && index >= 0 && index < static_cast<int>(e.notes().size());
         }
      }
      TEST("Random input leaves a sound clip", normal);
      TEST("...and a selection that exists", selected);
   }

   /** Clicked notes come out of the clip's own output, live only. */
   void test_preview()
   {
      const auto* adapter = dynamic_cast<const NoteClipModuleAdapter*>(WasmModuleAdapterRegistry::instance().find("noteclip"));
      alignas(NoteClipState) unsigned char memory[sizeof(NoteClipState)];
      adapter->initRuntimeState(memory);
      NoteClipParams params;
      const auto empty = makeNoteClip(NoteClip{});
      params.clip = empty.get();
      WasmNoteEvent click;
      click.pitch = 67;
      click.velocity = 0.5f;
      click.isNoteOn = true;
      resetScriptNoteQueues();
      pushScriptNote(5, click);
      WasmNoteProcessBlock block;
      block.moduleId = 5;
      block.beatEnd = 0.01;
      block.numSamples = 220;
      WasmNoteEvent out[16];
      int count = 0;
      adapter->processNotes(memory, &params, block, out, 16, count);
      TEST("An offline render leaves a clicked note alone", count == 0);
      block.liveInput = true;
      adapter->processNotes(memory, &params, block, out, 16, count);
      TEST("Live, it leaves by the clip's output", count == 1 && out[0].pitch == 67 && out[0].isNoteOn);
      click.isNoteOn = false;
      pushScriptNote(5, click);
      count = 0;
      adapter->processNotes(memory, &params, block, out, 16, count);
      TEST("...and so does its end", count == 1 && !out[0].isNoteOn);
      bool room = true;
      for (int id = 0; id < 40; ++id)
      {
         WasmNoteEvent drained[2];
         room = room && pushScriptNote(100 + id, click) && drainScriptNotes(100 + id, drained, 2) == 1;
      }
      TEST("Any number of clips can take turns", room);
      resetScriptNoteQueues();
   }

   void test_step_rows()
   {
      ModuleCanvas canvas;
      const auto rowsOf = [&](const char* type)
      {
         return std::as_const(canvas).getModule(canvas.createModule(type, 0.0f, 0.0f))->stepRows();
      };
      const auto drums = rowsOf("drumseq");
      TEST("The drum sequencer tells its rows", drums.size() == 4 && drums[0].label == "Kick" && drums[0].steps == 16 && drums[3].words[0] == "tom");
      const auto lanes = rowsOf("playsequencer");
      TEST("...the play sequencer its lanes and mutes", lanes.size() == 17 && lanes[0].words[0] == "lane0a" && lanes[16].words[0] == "mutes");
      TEST("...and the other grids theirs", rowsOf("stepsequencer").size() == 1 && rowsOf("polyrhythms").size() == 8 && rowsOf("circlesequencer").size() == 4 && rowsOf("oscillator").empty());
      bool real = true;
      for (const char* type : { "drumseq", "playsequencer", "stepsequencer", "polyrhythms", "circlesequencer" })
      {
         const auto table = WasmModuleAdapterRegistry::instance().find(type)->paramTable();
         for (const auto& row : rowsOf(type))
         {
            real = real && row.words.size() == static_cast<size_t>((row.steps + 15) / 16);
            for (const auto& word : row.words)
               real = real && findParam(table, word) && findParam(table, word)->kind == ParamKind::Mask16;
         }
      }
      TEST("Every row names Mask16 controls, one per 16 steps", real);
   }

   void clickTitle(ModuleCanvas& canvas, int id)
   {
      const Module* module = std::as_const(canvas).getModule(id);
      const float x = module->getX() + 20.0f;
      const float y = module->getY() + 8.0f + 40.0f; // the canvas starts under its title bar
      canvas.onMouseDown(x, y, 0, 0);
      canvas.onMouseUp(x, y, 0);
   }

   void test_on_the_canvas()
   {
      ModuleCanvas canvas;
      RecordingRenderer renderer;
      const int id = canvas.createModule("noteclip", 400.0f, 60.0f);
      const int synth = canvas.createModule("oscillator", 900.0f, 60.0f);
      NoteClip clip;
      clip.length = 8.0;
      clip.notes = { note(0, 1, 60), note(2, 1, 64) };
      canvas.setModuleNoteClip(id, clip, false);
      canvas.render(renderer, 1280, 720);
      canvas.clearUndoHistory();
      TEST("Only a note clip opens the editor", !canvas.openNoteEditor(synth) && canvas.noteEditorModule() == -1);

      clickTitle(canvas, id);
      canvas.onKeyDown(kEnter, 0);
      TEST("Enter on a selected clip opens it", canvas.noteEditorModule() == id && canvas.noteEditorHasFocus());
      canvas.render(renderer, 1280, 720);
      canvas.onKeyDown(65, kCtrl);
      for (int i = 0; i < 5; ++i)
         canvas.onKeyDown(kUp, 0);
      TEST("Its keys edit the clip", canvas.moduleNoteClip(id)->notes[0].pitch == 65 && canvas.moduleNoteClip(id)->notes[1].pitch == 69);
      TEST("...the engine has it", canvas.getAudioGraphSnapshot()->noteClips.size() == 1);
      TEST("...a held key is one undo step", canvas.undoDepth() == 1 && canvas.undo() && canvas.moduleNoteClip(id)->notes[0].pitch == 60 && canvas.redo());
      canvas.onKeyDown(kDelete, 0);
      TEST("Delete takes the notes, not the module", canvas.moduleNoteClip(id)->notes.empty() && std::as_const(canvas).getModule(id));
      canvas.onKeyDown(90, kCtrl);
      TEST("Ctrl+Z brings them back", canvas.moduleNoteClip(id)->notes.size() == 2);

      TEST("Under the editor there is no module", canvas.noteEditorContains(700.0f, 600.0f) && canvas.moduleAtScreen(720.0f, 600.0f) == -1);
      TEST("The wheel is the editor's there, and the canvas's elsewhere", canvas.noteEditorWheel(0.0f, 30.0f, 700.0f, 600.0f, 0) && !canvas.noteEditorWheel(0.0f, 30.0f, 700.0f, 100.0f, 0));
      const int revision = static_cast<int>(canvas.selection().size());
      canvas.onMouseDown(700.0f, 200.0f, 0, 0);
      canvas.onMouseUp(700.0f, 200.0f, 0);
      TEST("A click on the canvas takes the keyboard back", !canvas.noteEditorHasFocus() && canvas.noteEditorModule() == id && revision == 1);
      clickTitle(canvas, synth);
      canvas.onKeyDown(kDelete, 0);
      TEST("...so Delete is for the module again", !std::as_const(canvas).getModule(synth) && canvas.moduleNoteClip(id)->notes.size() == 2);

      canvas.setTransportPlaying(false);
      TEST("While stopped the editor asks for no frames", !canvas.hasLiveContent());
      canvas.setTransportPlaying(true);
      TEST("...while playing it does", canvas.hasLiveContent());
      canvas.setTransportPlaying(false);

      canvas.deleteModule(id);
      canvas.render(renderer, 1280, 720);
      TEST("The editor closes with its module", canvas.noteEditorModule() == -1);
      canvas.undo();
      canvas.openNoteEditor(id);
      TEST("...and opens again after an undo", canvas.noteEditorModule() == id);
      canvas.clearUserModules();
      TEST("...and closes with the patch", canvas.noteEditorModule() == -1);
   }
}

void test_piano_roll()
{
   printf("\nPiano roll...\n");
   test_pointer();
   test_selection();
   test_velocity_and_length();
   test_keyboard();
   test_clipboard_and_limits();
   test_scale_and_menus();
   test_view();
   test_drawing();
   test_random_input();
   test_preview();
   test_step_rows();
   test_on_the_canvas();
}
