// The AppKit editor, driven control by control: every user-facing control
// must change the processor (or the page) the way a click would. Runs with
// CFFIXED_USER_HOME pointed at a temporary folder (see Tests/CMakeLists.txt),
// on the isolated processor build: no account file, no network.
#import <AppKit/AppKit.h>

#include "Licensing/LicensingTypes.h"
#include "Packs/BundledPacks.h"
#include "Platform/Platform.h"
#include "PluginProcessor.h"
#include "UI/EditorHost.h"
#include "UI/EditorWidgets.h"
#include "Updates/UpdateTransport.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace
{
using chordengine::midi::MidiEvent;
using chordengine::midi::MidiEventList;
namespace ui = chordengine::ui;

int failures = 0;
int passes = 0;

void check(bool ok, const std::string& what)
{
    if (ok)
        ++passes;
    else
    {
        ++failures;
        std::printf("FAIL %s\n", what.c_str());
    }
}

class TestHost final : public ui::EditorHost
{
public:
    explicit TestHost(bool instrument) : processor_(std::make_unique<ChordEngineAudioProcessor>(instrument))
    {
        processor_->prepareToPlay(48000.0, 512);
    }
    ChordEngineAudioProcessor& processor() override { return *processor_; }
    bool requestEditorSize(int, int) override { return false; }
    int smallestEditorWidth() const override { return smallest; }
    int smallest = ui::editorMinimumWidth;
    void settingsChanged() override { ++settingsChanges; }
    int settingsChanges = 0;
    std::unique_ptr<ChordEngineAudioProcessor> processor_;
};

MidiEventList runBlock(ChordEngineAudioProcessor& processor, std::initializer_list<MidiEvent> events = {})
{
    MidiEventList midi(ChordEngineAudioProcessor::midiEventCapacity);
    for (const auto& event : events)
        midi.add(event);
    processor.processBlock({ nullptr, 0, 512 }, midi);
    return midi;
}

int count(const MidiEventList& events, bool noteOn)
{
    int result = 0;
    for (const auto& event : events)
        result += noteOn ? event.isNoteOn() : event.isNoteOff();
    return result;
}

std::string readFile(const std::filesystem::path& path)
{
    std::ifstream in(path, std::ios::binary);
    std::stringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

// Answers every update check with a fixed reply (no network).
class FixedUpdateTransport final : public chordengine::updates::UpdateTransport
{
public:
    explicit FixedUpdateTransport(std::string reply, bool reachable = true)
        : reply_(std::move(reply)), reachable_(reachable)
    {
    }
    chordengine::updates::TransportReply get(const std::string&) override
    {
        chordengine::updates::TransportReply result;
        result.transportOk = reachable_;
        result.status = reachable_ ? 200 : 0;
        result.body = reachable_ ? reply_ : std::string();
        return result;
    }

private:
    std::string reply_;
    bool reachable_;
};

std::string updateReply(const std::string& latest, bool available)
{
    const std::string build = chordengine::updates::currentBuildVersionString;
    return R"({"success":true,"data":{"product":"chordengine","currentVersion":")" + build + R"(","latestVersion":")"
        + latest + R"(","updateAvailable":)" + (available ? "true" : "false") + R"(,"decision":")"
        + (available ? "optionalUpdate" : "upToDate") + R"(","mustUpdate":false,"status":")"
        + (available ? "updateAvailable" : "upToDate") + R"("}})";
}

NSView* openEditor(TestHost& host, const std::filesystem::path& storage)
{
    ui::EditorOptions options;
    options.storageDirectory = storage;
    return ui::createEditorViewWithOptions(host, 800, 800, std::move(options));
}
} // namespace

int main()
{
    @autoreleasepool
    {
        [NSApplication sharedApplication];
        const auto storage = chordengine::platform::temporaryDirectory()
            / ("ChordEngineEditorTests-" + chordengine::platform::randomHex(6));
        std::filesystem::create_directories(storage);

        // ---- the MIDI FX build ------------------------------------------------
        {
            TestHost host(false);
            auto& processor = host.processor();
            NSView* editor = openEditor(host, storage);

            // Piano: a click on C4 is a real note through the engine.
            const CGPoint c4 = ui::editorPianoKeyCentre(editor, 60);
            check(ui::pressEditorPiano(editor, c4) == 60, "piano: the click lands on C4");
            const auto on = runBlock(processor);
            check(count(on, true) == 4, "piano: C4 generates a four-note chord");
            ui::refreshEditor(editor);
            check(ui::editorControlText(editor, "chord-caption") == "PLAYING - TRIGGER C4",
                  "piano: the readout shows the live chord");
            ui::releaseEditorPiano(editor);
            const auto off = runBlock(processor);
            check(count(off, false) == 4, "piano: releasing the key releases the chord");
            const CGPoint cSharp = ui::editorPianoKeyCentre(editor, 61);
            check(ui::pressEditorPiano(editor, cSharp) == 61, "piano: black keys are hit first");
            ui::releaseEditorPiano(editor);
            runBlock(processor);
            {
                // The mouse is taken away while a key is down (0.6.2; on
                // Windows another window can do that): the chord ends.
                ui::Piano piano(processor);
                piano.pressNote(60);
                check(count(runBlock(processor), true) == 4, "piano: C4 is held");
                ui::Widget& widget = piano;
                widget.mouseCancelled();
                check(piano.heldNote() < 0 && count(runBlock(processor), false) == 4,
                      "piano: a cancelled press releases the key and its chord");
                int clicks = 0;
                ui::PillButton button("test-button", "Test", 14.0f, 28.0f, 12.0f);
                button.onClick = [&clicks] { ++clicks; };
                button.mouseCancelled();
                check(clicks == 0, "a button's cancelled press is not a click");
            }

            // Preset previous / next and the selector.
            const auto preset = processor.configurationSnapshot().preset;
            check(ui::clickEditorControl(editor, "preset-next"), "preset next clickable");
            check(static_cast<int>(processor.configurationSnapshot().preset) == (static_cast<int>(preset) + 1) % 12,
                  "preset next selects the following preset");
            check(ui::clickEditorControl(editor, "preset-previous"), "preset previous clickable");
            check(processor.configurationSnapshot().preset == preset, "preset previous goes back");
            check(ui::selectEditorItem(editor, "chord-selector", 1), "preset selector choice");
            check(static_cast<int>(processor.configurationSnapshot().preset) == 0, "preset selector sets the preset");
            // The counter runs over the whole menu: the stock presets and the
            // presets of the packs shipped inside the plug-in (0.6.1).
            const auto menuSize = ui::editorItemIds(editor, "chord-selector").size();
            check(menuSize > 12 && ui::editorControlText(editor, "preset-counter")
                                       == "01 / " + std::to_string(menuSize),
                  "preset counter follows");

            // Key and scale.
            check(ui::selectEditorItem(editor, "key-selector", 3), "key selector choice");
            check(processor.configurationSnapshot().keyIndex == 2, "key selector sets the key");
            check(ui::selectEditorItem(editor, "scale-selector", 1), "scale selector choice");
            check(static_cast<int>(processor.configurationSnapshot().scale) == 0, "scale selector sets the scale");

            // Transpose.
            check(ui::clickEditorControl(editor, "octave-up"), "octave up clickable");
            check(processor.configurationSnapshot().transpose.octaveSteps == 1, "octave up");
            check(ui::editorControlText(editor, "transpose-octave") == "+1 OCT", "octave readout");
            check(ui::clickEditorControl(editor, "octave-down") && ui::clickEditorControl(editor, "octave-down"),
                  "octave down clickable");
            check(processor.configurationSnapshot().transpose.octaveSteps == -1, "octave down");
            check(ui::clickEditorControl(editor, "transpose-lowest"), "transpose lowest clickable");
            check(processor.configurationSnapshot().transpose.target == chordengine::core::TransposeTarget::lowest,
                  "transpose target lowest");
            check(ui::clickEditorControl(editor, "transpose-highest"), "transpose highest clickable");
            check(processor.configurationSnapshot().transpose.target == chordengine::core::TransposeTarget::highest,
                  "transpose target highest");
            check(ui::clickEditorControl(editor, "transpose-whole"), "transpose whole clickable");

            // NOTES: the four choices set the processor; the boxes follow.
            check(ui::selectEditorItem(editor, "chord-selector", 5) && ui::selectEditorItem(editor, "key-selector", 1)
                      && ui::selectEditorItem(editor, "scale-selector", 1),
                  "setup: Dreamy, C major");
            ui::refreshEditor(editor);
            check(processor.configurationSnapshot().chordSize == chordengine::core::ChordSize::preset,
                  "NOTES starts at PRESET");
            check(ui::editorControlText(editor, "chord-boxes-label") == "CHORDS - C MAJOR", "the boxes' caption");
            const std::array<std::pair<const char*, chordengine::core::ChordSize>, 4> sizes { {
                { "chord-notes-3", chordengine::core::ChordSize::three },
                { "chord-notes-4", chordengine::core::ChordSize::four },
                { "chord-notes-5", chordengine::core::ChordSize::five },
                { "chord-notes-preset", chordengine::core::ChordSize::preset } } };
            const std::array<const char*, 4> firstName { "C", "Cmaj7", "Cmaj9", nullptr };
            const std::array<const char*, 4> seventhName { "Bdim", "Bm7b5", "Bm11b5", nullptr };
            const auto fields = [](const std::string& text)
            {
                std::vector<std::string> parts;
                std::size_t start = 0;
                for (std::size_t bar = text.find('|'); bar != std::string::npos; bar = text.find('|', start))
                {
                    parts.push_back(text.substr(start, bar - start));
                    start = bar + 1;
                }
                parts.push_back(text.substr(start));
                return parts;
            };
            for (std::size_t index = 0; index < sizes.size(); ++index)
            {
                const std::string name = sizes[index].first;
                check(ui::clickEditorControl(editor, sizes[index].first), name + " clickable");
                check(processor.configurationSnapshot().chordSize == sizes[index].second, name + " sets NOTES");
                ui::refreshEditor(editor);
                const auto one = fields(ui::editorControlText(editor, "chord-box-1"));
                const auto seven = fields(ui::editorControlText(editor, "chord-box-7"));
                check(one.size() == 5 && seven.size() == 5, name + ": boxes report their fields");
                if (one.size() != 5 || seven.size() != 5)
                    continue;
                check(one[0] == "I" && seven[0] == "vii\xC2\xB0", name + ": degree numerals");
                check(one[3].rfind("KEY ", 0) == 0 && seven[3].rfind("KEY ", 0) == 0, name + ": the keys are shown");
                if (firstName[index] == nullptr)
                {
                    check(!one[1].empty() && !seven[1].empty(), name + ": the preset's chords are named");
                    continue;
                }
                const auto noteCount = [](const std::string& notes)
                { return notes.empty() ? 0 : 1 + static_cast<int>(std::count(notes.begin(), notes.end(), ' ')); };
                check(one[1] == firstName[index] && seven[1] == seventhName[index],
                      name + ": names " + one[1] + " / " + seven[1]);
                check(noteCount(one[2]) == static_cast<int>(index) + 3 && noteCount(seven[2]) == static_cast<int>(index) + 3,
                      name + ": the boxes list " + std::to_string(index + 3) + " notes");
            }
            // A played chord lights its box (and only that box), with its notes.
            check(ui::clickEditorControl(editor, "chord-notes-4"), "NOTES 4");
            runBlock(processor, { MidiEvent::noteOn(0, 1, 60, 100) });
            ui::refreshEditor(editor);
            int litBoxes = 0;
            for (int box = 1; box <= 7; ++box)
            {
                const auto text = ui::editorControlText(editor, "chord-box-" + std::to_string(box));
                if (text.size() > 4 && text.compare(text.size() - 4, 4, "|lit") == 0)
                {
                    ++litBoxes;
                    check(text.find("|KEY C4|") != std::string::npos, "the lit box shows the played key: " + text);
                }
            }
            check(litBoxes == 1, "exactly one box lights while C4 plays");
            runBlock(processor, { MidiEvent::noteOff(0, 1, 60) });
            check(ui::clickEditorControl(editor, "chord-notes-preset"), "back to PRESET");

            // Velocity.
            check(!ui::setEditorSliderValue(editor, "fixed-velocity-slider", 77),
                  "fixed velocity is inactive outside Fixed mode");
            check(ui::selectEditorItem(editor, "velocity-mode-selector", 3), "velocity mode choice");
            check(processor.configurationSnapshot().velocityMode == chordengine::core::VelocityMode::fixed,
                  "velocity mode Fixed");
            check(ui::setEditorSliderValue(editor, "fixed-velocity-slider", 77), "fixed velocity slider moves");
            check(processor.configurationSnapshot().fixedVelocity == 77, "fixed velocity reaches the processor");
            check(ui::editorControlText(editor, "fixed-velocity-value") == "77", "fixed velocity readout");

            // Internal audio: the MIDI FX shows its status chip, not a switch.
            check(ui::isEditorControlVisible(editor, "internal-audio-status"), "MIDI FX shows the N/A chip");
            check(!ui::isEditorControlVisible(editor, "internal-audio-toggle"), "MIDI FX has no audio switch");

            // Recorder: arm / cancel, quantize, follow.
            check(ui::clickEditorControl(editor, "recorder-action"), "record arm clickable");
            check(processor.recorderState() == 1, "record arm arms");
            check(ui::editorControlText(editor, "recorder-action") == "CANCEL", "armed: the button cancels");
            check(ui::clickEditorControl(editor, "recorder-action") && processor.recorderState() == 0, "cancel disarms");
            check(ui::selectEditorItem(editor, "record-quantize-selector", 6), "quantize choice");
            check(processor.recordQuantize() == chordengine::midi::TakeQuantize::step, "quantize Step");
            check(ui::clickEditorControl(editor, "follow-host-record") && processor.followHostRecord(),
                  "FOLLOW DAW RECORD switches on");
            check(ui::editorControlText(editor, "follow-host-record") == "FOLLOW DAW RECORD: ON", "follow label");
            check(ui::clickEditorControl(editor, "follow-host-record") && !processor.followHostRecord(),
                  "FOLLOW DAW RECORD switches off");

            // A real take, dragged out: the file is the exported take.
            check(processor.armRecorder(), "arm for a take");
            runBlock(processor, { MidiEvent::noteOn(0, 1, 55, 100), MidiEvent::noteOff(256, 1, 55) });
            check(processor.stopRecorder(), "take stored");
            ui::refreshEditor(editor);
            check(ui::isEditorControlVisible(editor, "recorder-take-1"), "the take row appears");
            const auto takeFile = ui::writeEditorTakeFile(editor, 0);
            const auto expected = processor.exportRecorderTakeBytes(0);
            check(!takeFile.empty() && expected.has_value() && readFile(takeFile) == *expected,
                  "the dragged file is the exported take");
            check(takeFile.extension() == ".mid" && takeFile.parent_path().filename() == "Takes",
                  "takes are written to Takes/*.mid");

            // Navigation.
            check(ui::clickEditorControl(editor, "info-button"), "INFO navigation");
            check(ui::isEditorControlVisible(editor, "info-title") && !ui::isEditorControlVisible(editor, "piano-display"),
                  "INFO page shown, CHORD page hidden");
            check(ui::isEditorControlVisible(editor, "sign-in") && ui::editorControlText(editor, "sign-in") == "SIGN IN",
                  "signed out: SIGN IN offered");
            check(ui::setEditorFieldText(editor, "license-key-editor", "PC-7QF2-3MHD-NX4T-9BKR"), "licence key typed");
            check(ui::clickEditorControl(editor, "license-activate"), "ACTIVATE clickable");
            check(ui::editorControlText(editor, "info-auth-hint").find("Sign in") != std::string::npos,
                  "ACTIVATE reaches the licensing boundary (signed out: refused locally)");
            check(ui::editorControlText(editor, "license-key-editor").empty(), "the key is cleared after ACTIVATE");
            check(ui::editorControlText(editor, "info-trial-status").find("remaining") != std::string::npos,
                  "the trial line is the boundary's");
            check(ui::clickEditorControl(editor, "packs-button") && ui::isEditorControlVisible(editor, "packs-title"),
                  "PACKS navigation");
            check(ui::clickEditorControl(editor, "chord-button") && ui::isEditorControlVisible(editor, "piano-display"),
                  "CHORD navigation");

            // The opening size (points): the design size where it fits, less on
            // small screens. Arguments: the screen without menu bar / Dock / taskbar.
            check(ui::editorOpeningWidth(1920, 1040) == 800, "1920 x 1080 with taskbar opens at 800");
            check(ui::editorOpeningWidth(1366, 728) == 640, "1366 x 768 with taskbar opens at 640");
            check(ui::editorOpeningWidth(1440, 805) == 717, "a 13-inch Mac (1440 x 900, menu bar and Dock) opens at 717");
            check(ui::editorOpeningWidth(1280, 672) == 584, "1920 x 1080 at 150 % opens at 584");
            check(ui::editorOpeningWidth(600, 2000) == 576, "a narrow screen limits the width");
            check(ui::editorOpeningWidth(800, 400) == 480, "never under 480");
            check(ui::editorOpeningWidth(0, 0) == 800 && ui::editorOpeningWidth(std::nan(""), 700) == 800,
                  "an unknown screen gives the design size");
            for (int height = 568; height <= 2000; ++height)
            {
                const int opening = ui::editorOpeningWidth(3000, height);
                check(opening + ui::editorHostReserveHeight <= height || opening == 480,
                      "the window fits a screen of " + std::to_string(height));
            }
            check(ui::openingEditorWidth(nil) == ui::editorOpeningWidth(NSScreen.mainScreen.visibleFrame.size.width,
                                                                        NSScreen.mainScreen.visibleFrame.size.height),
                  "the opening size is the one for this screen");

            // Scaling 480 (small screens only) .. 1280, aspect kept.
            for (const int width : { 480, 584, 640, 800, 1280 })
            {
                host.smallest = std::min(width, ui::editorMinimumWidth);
                ui::resizeEditorTo(editor, width);
                const CGRect piano = ui::editorControlBounds(editor, "piano-display");
                check(std::lround(editor.frame.size.width) == width
                          && std::lround(editor.frame.size.height) == std::lround(width * 800.0 / 800.0),
                      "resize to " + std::to_string(width));
                check(std::abs(piano.size.width - 720.0 * width / 800.0) <= 1.0, "piano scales at " + std::to_string(width));
                // The NOTES row and the boxes: inside the editor, clear of
                // each other and of the controls around them.
                std::vector<std::string> ids { "chord-boxes-label", "chord-notes-label", "chord-notes-preset",
                                               "chord-notes-3", "chord-notes-4", "chord-notes-5" };
                for (int box = 1; box <= 7; ++box)
                    ids.push_back("chord-box-" + std::to_string(box));
                const std::vector<std::string> neighbours { "piano-display", "chord-selector", "preset-previous",
                                                            "preset-next", "key-selector", "scale-selector",
                                                            "transpose-label", "recorder-action", "follow-host-record" };
                const CGRect frame = CGRectMake(0, 0, editor.frame.size.width, editor.frame.size.height);
                for (std::size_t a = 0; a < ids.size(); ++a)
                {
                    const CGRect r = ui::editorControlBounds(editor, ids[a]);
                    check(ui::isEditorControlVisible(editor, ids[a]) && CGRectContainsRect(frame, r) && r.size.width > 0,
                          ids[a] + " is shown inside the editor at " + std::to_string(width));
                    for (std::size_t b = a + 1; b < ids.size(); ++b)
                        check(!CGRectIntersectsRect(r, ui::editorControlBounds(editor, ids[b])),
                              ids[a] + " clear of " + ids[b] + " at " + std::to_string(width));
                    for (const auto& other : neighbours)
                        check(!CGRectIntersectsRect(r, ui::editorControlBounds(editor, other)),
                              ids[a] + " clear of " + other + " at " + std::to_string(width));
                }
                const CGRect box = ui::editorControlBounds(editor, "chord-box-1");
                check(std::abs(box.size.width - 96.0 * width / 800.0) <= 1.0
                          && std::abs(box.size.height - 116.0 * width / 800.0) <= 1.0,
                      "the boxes scale at " + std::to_string(width));
            }
            ui::resizeEditorTo(editor, 3000);
            check(std::lround(editor.frame.size.width) == 1280, "resize clamps at 1280");
            ui::resizeEditorTo(editor, 100);
            check(std::lround(editor.frame.size.width) == 640, "resize clamps at 640");
            host.smallest = 584;
            ui::resizeEditorTo(editor, 100);
            check(std::lround(editor.frame.size.width) == 584, "and at the opening size where that is smaller");
            host.smallest = ui::editorMinimumWidth;

            // The expiry gate: a used-up trial closes the gate and owns the page.
            ui::resizeEditorTo(editor, 800);
            runBlock(processor, { MidiEvent::noteOn(0, 1, 60, 100) });
            auto& runtime = processor.licensing();
            const auto now = chordengine::platform::currentTimeMillis();
            for (double elapsed = 0.0; elapsed <= chordengine::licensing::trialTotalMs + 1000.0; elapsed += 1000.0)
                runtime.tick(1000.0, now);
            ui::refreshEditor(editor);
            check(ui::isEditorControlVisible(editor, "trial-gate-title") && !ui::isEditorControlVisible(editor, "piano-display"),
                  "an expired trial shows the gate instead of the page");
            check(ui::editorControlText(editor, "trial-gate-title") == "ACCESS EXPIRED", "gate title");

            // 0.6.2: INFO stays open behind the gate, for the licence key.
            check(ui::editorControlText(editor, "trial-gate-sign-in") == "SIGN IN", "signed out: the gate offers SIGN IN");
            check(ui::clickEditorControl(editor, "info-button"), "INFO opens after the trial");
            for (const char* id : { "license-key-editor", "license-activate", "info-auth-hint", "sign-in" })
                check(ui::isEditorControlVisible(editor, id), std::string("INFO after the trial shows ") + id);
            check(!ui::isEditorControlVisible(editor, "trial-gate-title"), "the gate does not cover INFO");
            ui::refreshEditor(editor);
            check(ui::isEditorControlVisible(editor, "license-key-editor"), "INFO stays open");
            for (const char* page : { "packs-button", "chord-button" })
            {
                check(ui::clickEditorControl(editor, page), std::string(page) + " after the trial");
                check(ui::isEditorControlVisible(editor, "trial-gate-title")
                          && !ui::isEditorControlVisible(editor, "piano-display")
                          && !ui::isEditorControlVisible(editor, "packs-title")
                          && !ui::isEditorControlVisible(editor, "license-key-editor"),
                      std::string("the gate covers ") + page);
            }

            // Linking from the gate shows the code and can be cancelled.
            auto& boundary = runtime.boundary();
            using chordengine::licensing::HttpReply;
            using chordengine::platform::Json;
            boundary.signInButtonClicked();
            auto start = Json::object();
            start.set("device_code", "device");
            start.set("user_code", "ABCD-1234");
            boundary.deliverAuthStartReply(HttpReply { 200, start, true });
            ui::refreshEditor(editor);
            check(ui::editorControlText(editor, "trial-gate-body").find("ABCD-1234") != std::string::npos,
                  "the gate shows the link code");
            check(ui::editorControlText(editor, "trial-gate-sign-in") == "CANCEL LINK", "the gate can cancel the link");

            // Signed in without access: the gate leads to the key field and
            // never signs the user out.
            auto approved = Json::object();
            approved.set("status", "approved");
            approved.set("token", "test-token");
            boundary.deliverAuthPollReply(HttpReply { 200, approved, true });
            ui::refreshEditor(editor);
            check(ui::editorControlText(editor, "trial-gate-sign-in") == "ENTER LICENCE KEY",
                  "signed in: the gate offers the licence key");
            check(ui::clickEditorControl(editor, "trial-gate-sign-in"), "ENTER LICENCE KEY clickable");
            check(boundary.storeToken() == "test-token", "the gate's button does not sign out");
            check(ui::isEditorControlVisible(editor, "license-key-editor")
                      && ui::isEditorControlVisible(editor, "sign-out"),
                  "ENTER LICENCE KEY opens INFO");

            ui::detachEditorView(editor);
        }

        // ---- 0.6.2: every setting the user changes is reported to the host ------
        {
            TestHost host(true);
            NSView* editor = openEditor(host, storage);
            ui::refreshEditor(editor);
            host.settingsChanges = 0;
            const auto reported = [&host](const std::string& what, bool changed, int expected = 1)
            {
                check(changed && host.settingsChanges == expected,
                      what + ": reported " + std::to_string(host.settingsChanges) + " time(s)");
                host.settingsChanges = 0;
            };
            for (const char* id : { "preset-next", "octave-up", "octave-down", "transpose-lowest", "chord-notes-3",
                                    "follow-host-record", "internal-audio-toggle" })
                reported(id, ui::clickEditorControl(editor, id));
            reported("key", ui::selectEditorItem(editor, "key-selector", 4));
            reported("scale", ui::selectEditorItem(editor, "scale-selector", 3));
            reported("pack preset", ui::selectEditorItem(editor, "chord-selector",
                                                         ui::editorItemIds(editor, "chord-selector").back()));
            reported("velocity mode", ui::selectEditorItem(editor, "velocity-mode-selector", 3));
            reported("fixed velocity", ui::setEditorSliderValue(editor, "fixed-velocity-slider", 77));
            reported("quantize", ui::selectEditorItem(editor, "record-quantize-selector", 6));
            reported("internal sound", ui::selectEditorItem(editor, "internal-sound-selector", 2));
            reported("the same choice again", ui::clickEditorControl(editor, "transpose-lowest"), 0);
            // Loading a state, arming the recorder and changing pages are not
            // changes the user has to save.
            const auto fresh = ChordEngineAudioProcessor(true).getStateInformation();
            host.processor().setStateInformation(fresh.data(), fresh.size());
            ui::refreshEditor(editor);
            reported("a loaded state", true, 0);
            reported("record arm", ui::clickEditorControl(editor, "recorder-action"), 0);
            reported("INFO", ui::clickEditorControl(editor, "info-button"), 0);
            ui::detachEditorView(editor);
        }

        // ---- 0.6.2: a take that reaches the length limit is kept -----------------
        {
            TestHost host(false);
            NSView* editor = openEditor(host, storage);
            auto& processor = host.processor();
            check(ui::clickEditorControl(editor, "recorder-action"), "arm a long take");
            for (int chord = 0; chord < 10000 && !processor.isRecorderOverflowed(); ++chord)
            {
                runBlock(processor, { MidiEvent::noteOn(0, 1, 60, 100) });
                runBlock(processor, { MidiEvent::noteOff(0, 1, 60) });
            }
            ui::refreshEditor(editor);
            check(ui::editorControlText(editor, "recorder-count") == "LENGTH LIMIT REACHED", "the limit is shown");
            check(ui::clickEditorControl(editor, "recorder-action"), "STOP TAKE");
            ui::refreshEditor(editor);
            check(ui::isEditorControlVisible(editor, "recorder-take-1"), "the long take is there to drag");
            check(ui::editorControlText(editor, "recorder-count") == "TAKE STORED - LIMIT REACHED",
                  "the panel says why it ends early");
            ui::detachEditorView(editor);
        }

        // ---- 0.6.1: the update badge and GET UPDATE ------------------------------
        {
            struct Scenario
            {
                const char* name;
                std::string reply;
                bool reachable;
                bool badge;
            };
            const std::vector<Scenario> scenarios {
                { "newer release", updateReply("99.0.0", true), true, true },
                { "up to date", updateReply(chordengine::updates::currentBuildVersionString, false), true, false },
                { "offline", "", false, false },
                { "failed check", "{\"success\":false}", true, false },
            };
            for (const auto& scenario : scenarios)
            {
                const std::string name = scenario.name;
                const auto scenarioStorage = storage / ("update-" + chordengine::platform::randomHex(4));
                std::filesystem::create_directories(scenarioStorage);
                TestHost host(false);
                std::vector<std::string> opened;
                ui::EditorOptions options;
                options.storageDirectory = scenarioStorage;
                options.updateTransport = std::make_unique<FixedUpdateTransport>(scenario.reply, scenario.reachable);
                options.openUrl = [&opened](const std::string& url)
                {
                    opened.push_back(url);
                    return true;
                };
                NSView* editor = ui::createEditorViewWithOptions(host, 800, 800, std::move(options));
                for (int wait = 0; wait < 40 && ui::editorControlText(editor, "info-update-status").find("Checking") != std::string::npos; ++wait)
                {
                    chordengine::platform::runMainLoopFor(50);
                    ui::refreshEditor(editor);
                }
                chordengine::platform::runMainLoopFor(100);
                ui::refreshEditor(editor);
                check(ui::isEditorControlVisible(editor, "update-badge") == scenario.badge,
                      name + ": the badge is " + (scenario.badge ? "shown" : "hidden") + " (status: "
                          + ui::editorControlText(editor, "info-update-status") + ")");
                check(ui::isEditorControlVisible(editor, "piano-display"), name + ": the CHORD page stays open");
                if (scenario.badge)
                {
                    check(ui::editorControlText(editor, "update-badge") == "UPDATE AVAILABLE", "the badge's text");
                    // Clear of the navigation and the wordmark at every size.
                    for (const int width : { 640, 800, 1280 })
                    {
                        ui::resizeEditorTo(editor, width);
                        const CGRect badge = ui::editorControlBounds(editor, "update-badge");
                        const CGRect frame = CGRectMake(0, 0, editor.frame.size.width, editor.frame.size.height);
                        check(CGRectContainsRect(frame, badge) && badge.size.width > 0,
                              "the badge is inside the editor at " + std::to_string(width));
                        for (const char* other : { "chord-button", "packs-button", "info-button", "header-wordmark" })
                            check(!CGRectIntersectsRect(badge, ui::editorControlBounds(editor, other)),
                                  std::string("the badge is clear of ") + other + " at " + std::to_string(width));
                        check(CGRectGetMinX(ui::editorControlBounds(editor, "chord-button")) - CGRectGetMaxX(badge)
                                  >= 4.0 * width / 800.0,
                              "the badge leaves a gap before CHORD at " + std::to_string(width));
                    }
                    ui::resizeEditorTo(editor, 800);
                    check(!ui::isEditorControlVisible(editor, "get-update"), "GET UPDATE only on the INFO page");
                    check(ui::clickEditorControl(editor, "update-badge"), "the badge is clickable");
                    check(ui::isEditorControlVisible(editor, "info-title") && !ui::isEditorControlVisible(editor, "piano-display"),
                          "the badge opens the INFO page");
                    check(ui::editorControlText(editor, "info-update-status") == "Status  Update available",
                          "INFO says an update is available");
                    check(ui::isEditorControlVisible(editor, "get-update") && ui::clickEditorControl(editor, "get-update"),
                          "GET UPDATE is offered on INFO");
                    check(opened.size() == 1 && opened[0] == "https://music-prod.com/chordengine",
                          "GET UPDATE opens the ChordEngine download page");
                }
                else
                {
                    check(ui::clickEditorControl(editor, "info-button") && !ui::isEditorControlVisible(editor, "get-update"),
                          name + ": no GET UPDATE on INFO");
                    check(opened.empty(), name + ": nothing is opened");
                }
                ui::detachEditorView(editor);
            }
        }

        // ---- 0.6.1: the packs shipped inside the plug-in -------------------------
        {
            TestHost host(false);
            auto& processor = host.processor();
            const auto packStorage = storage / ("packs-" + chordengine::platform::randomHex(4));
            std::filesystem::create_directories(packStorage);
            NSView* editor = openEditor(host, packStorage);
            const auto& bundled = chordengine::packs::bundledPacks();
            check(bundled.size() == 5, "five packs ship inside the plug-in");
            std::size_t bundledPresets = 0;
            for (const auto& pack : bundled)
                bundledPresets += pack.presets.size();
            const auto ids = ui::editorItemIds(editor, "chord-selector");
            check(ids.size() == 12 + bundledPresets,
                  "signed out, the preset menu lists the stock presets and every built-in pack preset");
            // The first entry after the stock presets is a built-in pack preset, and it plays.
            check(ids.size() > 12 && ui::selectEditorItem(editor, "chord-selector", ids[12]), "a pack preset is selectable");
            const auto selected = processor.packPreset();
            // The menu lists the built-in packs by name: Deep House Keys first.
            const chordengine::packs::PackDefinition* first = nullptr;
            for (const auto& pack : bundled)
                if (first == nullptr || pack.name < first->name)
                    first = &pack;
            check(selected.has_value() && first != nullptr && selected->packSlug == first->slug
                      && selected->presetName == first->presets.front().name,
                  "selecting it sets the pack preset on the processor");
            runBlock(processor, { MidiEvent::noteOn(0, 1, 60, 100) });
            const auto played = runBlock(processor, { MidiEvent::noteOff(0, 1, 60) });
            check(count(played, false) >= 2, "the built-in pack preset plays a chord");
            check(ui::clickEditorControl(editor, "packs-button") && ui::isEditorControlVisible(editor, "packs-title"),
                  "PACKS page opens");
            ui::detachEditorView(editor);
        }

        // ---- the instrument build ---------------------------------------------
        {
            TestHost host(true);
            auto& processor = host.processor();
            NSView* editor = openEditor(host, storage);
            check(ui::isEditorControlVisible(editor, "internal-audio-toggle")
                      && !ui::isEditorControlVisible(editor, "internal-audio-status"),
                  "instrument: the audio switch is shown");
            const bool before = processor.internalAudioEnabled();
            check(ui::clickEditorControl(editor, "internal-audio-toggle") && processor.internalAudioEnabled() != before,
                  "instrument: the switch toggles internal audio");
            check(ui::selectEditorItem(editor, "internal-sound-selector", 3)
                      && processor.internalSound() == ChordEngineAudioProcessor::InternalSound::bass,
                  "instrument: the sound selector sets Bass");
            ui::detachEditorView(editor);
        }

        // ---- detach safety: the host goes away while the view lives -------------
        {
            auto host = std::make_unique<TestHost>(false);
            NSView* editor = openEditor(*host, storage);
            ui::detachAllEditorViews(host.get());
            host.reset();
            // Every control is now inert; none may reach the deleted processor.
            ui::clickEditorControl(editor, "recorder-action");
            ui::clickEditorControl(editor, "preset-next");
            ui::selectEditorItem(editor, "key-selector", 5);
            ui::pressEditorPiano(editor, ui::editorPianoKeyCentre(editor, 60));
            ui::refreshEditor(editor);
            ui::resizeEditorTo(editor, 1000);
            CGImageRef image = ui::renderEditorImage(editor);
            check(image != nullptr, "a detached view still draws");
            if (image != nullptr)
                CGImageRelease(image);
        }

        std::error_code error;
        std::filesystem::remove_all(storage, error);
        std::printf("%s: %d passed, %d failed\n", failures == 0 ? "EDITOR TESTS PASSED" : "EDITOR TESTS FAILED", passes,
                    failures);
        return failures == 0 ? 0 : 1;
    }
}
