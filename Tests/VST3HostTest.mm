// =============================================================================
// VST3HostTest.mm - loads the built ChordEngine.vst3 the way a host does
// (VST 3 SDK hosting helpers, in-process; nothing is installed) and checks:
//
//   identity    one Audio Module class, 0.5.1's class ID, name, vendor,
//               "Instrument" category, version = this build
//   buses       stereo audio out "Output", event in "MIDI Input", event out
//               "MIDI Output"; mono accepted, 4 channels refused
//   parameters  0.5.1's IDs: bypass 'byps' + 16 x 130 MIDI controller
//               parameters at 0x6d636d00; IMidiMapping maps CC64 to one
//   0.5.1 state the exact bytes 0.5.1's VST3 wrote (with its private-data
//               trailer) restore every field; this build's state reloads
//   MIDI        a note produces the four-note chord on the event output;
//               sustain through the CC parameter holds the chord; real-time
//               safe (RtProbe) when the probe is injected
//   bypass      switching it on or off with a chord held leaves no note on
//   off and on  a key released while the plug-in is off leaves no note on
//   dirty       a setting changed in the editor reaches IComponentHandler2
// =============================================================================
#import <AppKit/AppKit.h>
#import <objc/runtime.h>
#import <Foundation/Foundation.h>

#include "pluginterfaces/gui/iplugview.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstmidicontrollers.h"
#include "public.sdk/source/common/memorystream.h"
#include "public.sdk/source/vst/hosting/eventlist.h"
#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "public.sdk/source/vst/hosting/module.h"
#include "public.sdk/source/vst/hosting/parameterchanges.h"
#include "public.sdk/source/vst/hosting/processdata.h"

#include <dlfcn.h>

#include "UI/EditorGeometry.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <numeric>
#include <sstream>
#include <string>
#include <vector>

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace Steinberg
{
DEF_CLASS_IID(IPlugView)
}

namespace
{
int failures = 0;

// A host that listens to "the project changed".
struct DirtyHandler final : IComponentHandler, IComponentHandler2
{
    int dirty = 0;
    tresult PLUGIN_API queryInterface(const TUID iid, void** object) override
    {
        QUERY_INTERFACE(iid, object, IComponentHandler::iid, IComponentHandler)
        QUERY_INTERFACE(iid, object, IComponentHandler2::iid, IComponentHandler2)
        *object = nullptr;
        return kNoInterface;
    }
    uint32 PLUGIN_API addRef() override { return 1; }
    uint32 PLUGIN_API release() override { return 1; }
    tresult PLUGIN_API beginEdit(ParamID) override { return kResultOk; }
    tresult PLUGIN_API performEdit(ParamID, ParamValue) override { return kResultOk; }
    tresult PLUGIN_API endEdit(ParamID) override { return kResultOk; }
    tresult PLUGIN_API restartComponent(int32) override { return kResultOk; }
    tresult PLUGIN_API setDirty(TBool state) override
    {
        dirty += state ? 1 : 0;
        return kResultOk;
    }
    tresult PLUGIN_API requestOpenEditor(FIDString) override { return kResultOk; }
    tresult PLUGIN_API startGroupEdit() override { return kResultOk; }
    tresult PLUGIN_API finishGroupEdit() override { return kResultOk; }
};

// The real bundles check for updates when their editor opens. A test asks no
// server: without a web address the request fails at once, as when offline.
void takeOffline()
{
    Method method = class_getClassMethod(NSURL.class, @selector(URLWithString:));
    using Original = NSURL* (*)(id, SEL, NSString*);
    static auto original = reinterpret_cast<Original>(method_getImplementation(method));
    method_setImplementation(method, imp_implementationWithBlock(^NSURL*(id self, NSString* text) {
        return [text hasPrefix:@"http"] ? nil : original(self, @selector(URLWithString:), text);
    }));
}

NSView* findControl(NSView* view, NSString* identifier)
{
    if ([view.identifier isEqualToString:identifier])
        return view;
    for (NSView* child in view.subviews)
        if (NSView* found = findControl(child, identifier))
            return found;
    return nil;
}

bool clickControl(NSWindow* window, NSString* identifier)
{
    NSView* control = findControl(window.contentView, identifier);
    if (control == nil || control.isHiddenOrHasHiddenAncestor)
        return false;
    const NSPoint point = [control convertPoint:NSMakePoint(NSMidX(control.bounds), NSMidY(control.bounds)) toView:nil];
    for (const auto type : { NSEventTypeLeftMouseDown, NSEventTypeLeftMouseUp })
    {
        NSEvent* event = [NSEvent mouseEventWithType:type location:point modifierFlags:0 timestamp:0 windowNumber:0
                                             context:nil eventNumber:0 clickCount:1 pressure:1];
        type == NSEventTypeLeftMouseDown ? [control mouseDown:event] : [control mouseUp:event];
    }
    return true;
}
void check(bool ok, const std::string& what)
{
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok)
        ++failures;
}

std::string readFile(const std::string& path)
{
    std::ifstream in(path, std::ios::binary);
    std::stringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

std::string stateOf(IComponent* component)
{
    MemoryStream stream;
    component->getState(&stream);
    return std::string(stream.getData(), static_cast<std::size_t>(stream.getSize()));
}

bool setStateBytes(IComponent* component, const std::string& bytes)
{
    MemoryStream stream(const_cast<char*>(bytes.data()), static_cast<TSize>(bytes.size()));
    return component->setState(&stream) == kResultOk;
}

bool contains(const std::string& text, const std::string& part)
{
    return text.find(part) != std::string::npos;
}

using ArmFn = void (*)(int);
using CountFn = long (*)();
} // namespace

int main(int argc, const char* argv[])
{
    @autoreleasepool
    {
        if (argc != 3)
        {
            std::fprintf(stderr, "usage: VST3HostTest <ChordEngine.vst3> <fixture dir>\n");
            return 2;
        }
        const std::string fixtures = argv[2];
        std::string error;
        auto module = VST3::Hosting::Module::create(argv[1], error);
        check(module != nullptr, "the module loads (" + error + ")");
        if (!module)
            return 1;
        auto factory = module->getFactory();

        // ---- identity -------------------------------------------------------------
        int audioClasses = 0;
        VST3::Hosting::ClassInfo processorClass;
        for (const auto& info : factory.classInfos())
            if (info.category() == kVstAudioEffectClass)
            {
                ++audioClasses;
                processorClass = info;
            }
        check(audioClasses == 1, "exactly one Audio Module class");
        check(processorClass.ID().toString() == "ABCDEF019182FAEB4D7573634365666C",
              "class ID is 0.5.1's: " + processorClass.ID().toString());
        check(processorClass.name() == "ChordEngine" && processorClass.vendor() == "Music-Prod",
              "name ChordEngine, vendor Music-Prod");
        check(processorClass.subCategoriesString() == "Instrument", "category Instrument");
        check(processorClass.version() == CHORDENGINE_PLUGIN_VERSION_STRING,
              "version " + processorClass.version());

        HostApplication host;
        auto component = factory.createInstance<IComponent>(processorClass.ID());
        check(component && component->initialize(&host) == kResultOk, "the component initialises");
        if (!component)
            return 1;
        FUnknownPtr<IAudioProcessor> processor(component);
        FUnknownPtr<IEditController> controller(component);
        FUnknownPtr<IMidiMapping> mapping(component);
        check(processor && controller, "single component: IAudioProcessor and IEditController on one object");

        // ---- buses ------------------------------------------------------------------
        BusInfo info {};
        check(component->getBusCount(kAudio, kOutput) == 1 && component->getBusCount(kAudio, kInput) == 0,
              "one audio output, no audio input");
        component->getBusInfo(kAudio, kOutput, 0, info);
        check(info.channelCount == 2 && std::u16string(reinterpret_cast<const char16_t*>(info.name)) == u"Output",
              "audio output: stereo, named Output");
        check(component->getBusCount(kEvent, kInput) == 1 && component->getBusCount(kEvent, kOutput) == 1,
              "one MIDI input and one MIDI output bus");
        component->getBusInfo(kEvent, kInput, 0, info);
        check(std::u16string(reinterpret_cast<const char16_t*>(info.name)) == u"MIDI Input", "event input named MIDI Input");
        component->getBusInfo(kEvent, kOutput, 0, info);
        check(std::u16string(reinterpret_cast<const char16_t*>(info.name)) == u"MIDI Output", "event output named MIDI Output");
        SpeakerArrangement mono = SpeakerArr::kMono, quad = SpeakerArr::k40Cine;
        check(processor->setBusArrangements(nullptr, 0, &mono, 1) == kResultTrue, "mono output accepted");
        check(processor->setBusArrangements(nullptr, 0, &quad, 1) != kResultTrue, "4-channel output refused");
        SpeakerArrangement stereo = SpeakerArr::kStereo;
        check(processor->setBusArrangements(nullptr, 0, &stereo, 1) == kResultTrue, "stereo output accepted");

        // ---- parameters ---------------------------------------------------------------
        check(controller->getParameterCount() == 1 + 16 * 130, "bypass + 2080 MIDI controller parameters (0.5.1)");
        ParameterInfo parameter {};
        controller->getParameterInfo(0, parameter);
        check(parameter.id == 0x62797073 && (parameter.flags & ParameterInfo::kIsBypass), "bypass is 'byps'");
        ParamID sustainId = 0;
        check(mapping && mapping->getMidiControllerAssignment(0, 0, 64, sustainId) == kResultTrue
                  && sustainId == 0x6d636d00 + 64,
              "IMidiMapping: CC64 on channel 1 maps to 0x6d636d40");

        // ---- 0.5.1 state ----------------------------------------------------------------
        const auto legacy = readFile(fixtures + "/State051/vst3-custom.state");
        check(!legacy.empty() && setStateBytes(component, legacy), "0.5.1's VST3 state is accepted");
        const auto restored = stateOf(component);
        for (const char* expected : { "keyIndex=\"3\"", "scale=\"dorian\"", "chordPreset=\"neoSoul\"",
                                      "transposeTarget=\"lowest\"", "transposeOctave=\"-1\"",
                                      "velocityMode=\"fixed\"", "fixedVelocity=\"77\"",
                                      "packSlug=\"chordengine-test-pack\"", "packName=\"Test &amp; Pack\"",
                                      "internalAudio=\"on\"", "internalSound=\"bass\"",
                                      "recordQuantize=\"thirdBeat\"", "followHostRecord=\"on\"" })
            check(contains(restored, expected), std::string("restored from 0.5.1: ") + expected);
        check(!contains(restored, "JUCEPrivateData"), "this build writes no private-data trailer");
        {
            auto second = factory.createInstance<IComponent>(processorClass.ID());
            second->initialize(&host);
            check(setStateBytes(second, restored) && stateOf(second) == restored,
                  "this build's state reloads into a new instance unchanged");
            second->terminate();
        }
        check(setStateBytes(component, readFile(fixtures + "/State051/vst3-default.state"))
                  && contains(stateOf(component), "chordPreset=\"dreamy\""),
              "0.5.1's default state restores the defaults");

        // ---- MIDI through process() -----------------------------------------------------------
        ProcessSetup setup { kRealtime, kSample32, 512, 48000.0 };
        processor->setupProcessing(setup);
        component->setActive(true);
        processor->setProcessing(true);

        HostProcessData data;
        data.prepare(*component, 512, kSample32);
        EventList inputEvents, outputEvents;
        ParameterChanges inputChanges;
        ProcessContext context {};
        context.state = ProcessContext::kTempoValid;
        context.tempo = 120.0;
        context.sampleRate = 48000.0;
        data.inputEvents = &inputEvents;
        data.outputEvents = &outputEvents;
        data.inputParameterChanges = &inputChanges;
        data.processContext = &context;
        data.numSamples = 512;

        auto countNoteOns = [&outputEvents]
        {
            int ons = 0;
            for (int32 i = 0; i < outputEvents.getEventCount(); ++i)
            {
                Event event {};
                outputEvents.getEvent(i, event);
                ons += event.type == Event::kNoteOnEvent ? 1 : 0;
            }
            return ons;
        };

        auto armProbe = reinterpret_cast<ArmFn>(dlsym(RTLD_DEFAULT, "ceRtProbeArm"));
        auto allocations = reinterpret_cast<CountFn>(dlsym(RTLD_DEFAULT, "ceRtProbeAllocations"));
        auto locks = reinterpret_cast<CountFn>(dlsym(RTLD_DEFAULT, "ceRtProbeLocks"));

        Event noteOn {};
        noteOn.type = Event::kNoteOnEvent;
        noteOn.sampleOffset = 10;
        noteOn.noteOn.channel = 0;
        noteOn.noteOn.pitch = 60;
        noteOn.noteOn.velocity = 100.0f / 127.0f;
        noteOn.noteOn.noteId = -1;
        inputEvents.addEvent(noteOn);
        // Warm-up block (outside any probe): the first call may touch lazily
        // initialised host-side helpers.
        processor->process(data);
        check(countNoteOns() == 4, "a middle C trigger produces a four-note chord on the event output ("
                                       + std::to_string(countNoteOns()) + ")");

        long allocationsBefore = allocations ? allocations() : 0, locksBefore = locks ? locks() : 0;
        for (int block = 0; block < 64; ++block)
        {
            inputEvents.clear();
            outputEvents.clear();
            inputChanges.clearQueue();
            Event event {};
            event.type = block % 2 == 0 ? Event::kNoteOnEvent : Event::kNoteOffEvent;
            event.sampleOffset = block;
            event.noteOn.channel = 0;
            event.noteOn.pitch = static_cast<int16>(48 + block % 24);
            event.noteOn.velocity = 0.8f;
            event.noteOn.noteId = -1;
            inputEvents.addEvent(event);
            int32 index = 0;
            if (auto* queue = inputChanges.addParameterData(sustainId, index))
            {
                int32 point = 0;
                queue->addPoint(5, block % 4 < 2 ? 1.0 : 0.0, point);
            }
            if (armProbe != nullptr)
                armProbe(1);
            processor->process(data);
            if (armProbe != nullptr)
                armProbe(0);
        }
        if (armProbe != nullptr)
            check(allocations() == allocationsBefore && locks() == locksBefore,
                  "process(): no allocation and no lock in 64 blocks with notes and sustain ("
                      + std::to_string(allocations() - allocationsBefore) + " allocations, "
                      + std::to_string(locks() - locksBefore) + " locks)");
        else
            std::printf("NOTE real-time probe not injected; the RT check runs in the CTest variant\n");

        // ---- bypass with a chord held (0.6.2) --------------------------------------------------
        {
            std::array<int, 128> on {};
            const auto run = [&](double bypass, int key, bool down) // bypass < 0: no change; key < 0: none
            {
                inputEvents.clear();
                outputEvents.clear();
                inputChanges.clearQueue();
                int32 index = 0, point = 0;
                if (bypass >= 0.0)
                    if (auto* queue = inputChanges.addParameterData(0x62797073, index))
                        queue->addPoint(0, bypass, point);
                if (key >= 0)
                {
                    Event event {};
                    event.type = down ? Event::kNoteOnEvent : Event::kNoteOffEvent;
                    event.noteOn.pitch = static_cast<int16>(key);
                    if (down)
                        event.noteOn.velocity = 0.8f;
                    event.noteOn.noteId = -1;
                    inputEvents.addEvent(event);
                }
                processor->process(data);
                for (int32 i = 0; i < outputEvents.getEventCount(); ++i)
                {
                    Event event {};
                    outputEvents.getEvent(i, event);
                    if (event.type == Event::kNoteOnEvent)
                        on[static_cast<std::size_t>(event.noteOn.pitch)] = 1;
                    else if (event.type == Event::kNoteOffEvent)
                        on[static_cast<std::size_t>(event.noteOff.pitch)] = 0;
                }
                return std::accumulate(on.begin(), on.end(), 0);
            };
            for (int key = 48; key < 72; ++key)
                run(-1.0, key, false);
            check(run(-1.0, 60, true) == 4, "bypass: a chord is held");
            check(run(1.0, -1, false) == 0, "bypass on: every chord note gets its note-off");
            run(-1.0, 60, false);
            check(run(-1.0, 65, true) == 1, "bypassed: notes pass through");
            check(run(0.0, -1, false) == 0, "bypass off: nothing hangs");
            run(-1.0, 65, false);
            check(run(-1.0, 60, true) == 4 && run(-1.0, 60, false) == 0, "bypass off: chords play and end");
            // The host may also switch it from its UI thread.
            run(-1.0, 60, true);
            controller->setParamNormalized(0x62797073, 1.0);
            check(run(-1.0, -1, false) == 0, "bypass through the controller ends the chord too");
            controller->setParamNormalized(0x62797073, 0.0);
            run(-1.0, 60, false);

            // ---- switched off and on with a chord held (0.6.2) ------------------------------
            for (const bool setupBetween : { false, true })
            {
                const std::string what = setupBetween ? "off, setupProcessing and on: " : "off and on: ";
                check(run(-1.0, 60, true) == 4, what + "a chord is held");
                processor->setProcessing(false);
                component->setActive(false);
                if (setupBetween)
                    processor->setupProcessing(setup);
                component->setActive(true);
                processor->setProcessing(true);
                check(run(-1.0, -1, false) == 0, what + "every chord note gets its note-off");
                run(-1.0, 60, false);
                check(run(-1.0, 60, true) == 4 && run(-1.0, 60, false) == 0, what + "then chords play and end");
            }
            check(run(-1.0, 60, true) == 4, "a chord is held");
            processor->setProcessing(false);
            processor->setProcessing(true);
            check(run(-1.0, -1, false) == 4, "a pause in processing keeps the chord of a held key");
            check(run(-1.0, 60, false) == 0, "and its release ends it");
        }

        // ---- a change in the editor marks the project as changed (0.6.2) ------------------------
        {
            takeOffline();
            [NSApplication sharedApplication];
            DirtyHandler handler;
            controller->setComponentHandler(&handler);
            IPlugView* view = controller->createView(ViewType::kEditor);
            NSWindow* window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 800, 800) styleMask:0
                                                             backing:NSBackingStoreBuffered defer:YES]; // never shown
            window.releasedWhenClosed = NO;
            // It opens at the design size or what fits this screen, tells the
            // same size after attaching, and keeps a size the host sets.
            const NSSize room = NSScreen.mainScreen.visibleFrame.size;
            const int opening = chordengine::ui::editorOpeningWidth(room.width, room.height);
            ViewRect size;
            check(view != nullptr && view->getSize(&size) == kResultTrue && size.getWidth() == opening && size.getHeight() == opening,
                  "getSize is the opening size for this screen (" + std::to_string(opening) + ")");
            check(view != nullptr && view->attached((__bridge void*) window.contentView, kPlatformTypeNSView) == kResultTrue,
                  "the editor opens");
            NSView* editor = window.contentView.subviews.firstObject;
            check(view->getSize(&size) == kResultTrue && std::lround(editor.frame.size.width) == size.getWidth()
                      && size.getWidth() <= opening, "the view has that size");
            ViewRect saved(0, 0, 1000, 1000);
            check(view->onSize(&saved) == kResultTrue && view->getSize(&size) == kResultTrue && size.getWidth() == 1000
                      && std::lround(editor.frame.size.width) == 1000, "a size the host saved is used as it is");
            ViewRect small(0, 0, 100, 100);
            check(view->checkSizeConstraint(&small) == kResultTrue && small.getWidth() == std::min(opening, 640),
                  "the smallest size");
            const auto before = stateOf(component);
            check(handler.dirty == 0, "opening the editor changes nothing");
            check(clickControl(window, @"octave-up") && stateOf(component) != before && handler.dirty == 1,
                  "octave up tells the host the project changed (setDirty)");
            check(clickControl(window, @"preset-next") && handler.dirty == 2, "next preset does too");
            const auto changed = stateOf(component);
            setStateBytes(component, changed);
            check(handler.dirty == 2, "loading a state does not");
            view->removed();
            view->release();
            controller->setComponentHandler(nullptr);
        }

        processor->setProcessing(false);
        component->setActive(false);
        component->terminate();
        std::printf("%s: %d failure(s)\n", failures == 0 ? "VST3 HOST TEST PASSED" : "VST3 HOST TEST FAILED", failures);
        return failures == 0 ? 0 : 1;
    }
}
