// =====================================================================
// EditorSnapshot - renders the AppKit editor offscreen to PNG, for the same
// states and sizes the 0.5.1 snapshot tool rendered, and composes
// before | after comparisons with the 0.5.1 images.
//
// Development tool only: never installed, signed or shipped. The editor gets
// a throwaway state folder (wiped on every run) and offline transports, so a
// render never reads the user's account and never touches the network.
//
// Usage: ChordEngineEditorSnapshot <out dir> [<0.5.1 dir> <compare dir>]
// =====================================================================
#import <AppKit/AppKit.h>
#import <ImageIO/ImageIO.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include "Packs/PackLibrary.h"
#include "Packs/PackStoreClient.h"
#include "Platform/Platform.h"
#include "PluginProcessor.h"
#include "UI/EditorHost.h"
#include "Updates/UpdateTransport.h"

#include <cmath>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <sstream>

namespace
{
namespace fs = std::filesystem;
using chordengine::midi::MidiEvent;
using chordengine::midi::MidiEventList;

class SnapshotHost final : public chordengine::ui::EditorHost
{
public:
    explicit SnapshotHost(ChordEngineAudioProcessor& processor) : processor_(processor) {}
    ChordEngineAudioProcessor& processor() override { return processor_; }
    bool requestEditorSize(int, int) override { return false; }

private:
    ChordEngineAudioProcessor& processor_;
};

void runBlock(ChordEngineAudioProcessor& processor, std::initializer_list<MidiEvent> events)
{
    MidiEventList midi(ChordEngineAudioProcessor::midiEventCapacity);
    for (const auto& event : events)
        midi.add(event);
    processor.processBlock({ nullptr, 0, 512 }, midi);
}

std::string readText(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    std::stringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

bool writePng(CGImageRef image, const fs::path& path)
{
    NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path.c_str()]];
    CGImageDestinationRef destination = CGImageDestinationCreateWithURL((__bridge CFURLRef) url,
                                                                        (__bridge CFStringRef) UTTypePNG.identifier, 1, nullptr);
    if (destination == nullptr)
        return false;
    CGImageDestinationAddImage(destination, image, nullptr);
    const bool ok = CGImageDestinationFinalize(destination);
    CFRelease(destination);
    return ok;
}

CGImageRef readPng(const fs::path& path)
{
    NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path.c_str()]];
    CGImageSourceRef source = CGImageSourceCreateWithURL((__bridge CFURLRef) url, nullptr);
    if (source == nullptr)
        return nullptr;
    CGImageRef image = CGImageSourceCreateImageAtIndex(source, 0, nullptr);
    CFRelease(source);
    return image;
}

std::vector<std::uint8_t> pixels(CGImageRef image, std::size_t width, std::size_t height)
{
    std::vector<std::uint8_t> data(width * height * 4);
    CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef context = CGBitmapContextCreate(data.data(), width, height, 8, width * 4, space,
                                                 kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big);
    CGContextDrawImage(context, CGRectMake(0, 0, width, height), image);
    CGContextRelease(context);
    CGColorSpaceRelease(space);
    return data;
}

struct Comparison
{
    std::string name;
    double meanAbsoluteDifference = 0.0; // 0..255, per channel
    double differingPixels = 0.0;        // fraction with a channel off by > 24
    bool compared = false;
};

std::vector<Comparison> comparisons;
fs::path outDir, beforeDir, compareDir;

void compare(const std::string& name, CGImageRef after)
{
    if (beforeDir.empty())
        return;
    CGImageRef before = readPng(beforeDir / name);
    if (before == nullptr)
        return;
    const auto width = CGImageGetWidth(after);
    const auto height = CGImageGetHeight(after);
    Comparison result;
    result.name = name;
    if (CGImageGetWidth(before) == width && CGImageGetHeight(before) == height)
    {
        const auto a = pixels(before, width, height);
        const auto b = pixels(after, width, height);
        double sum = 0.0;
        std::size_t differing = 0;
        for (std::size_t index = 0; index < width * height; ++index)
        {
            int worst = 0;
            for (int c = 0; c < 3; ++c)
            {
                const int d = std::abs(static_cast<int>(a[index * 4 + c]) - static_cast<int>(b[index * 4 + c]));
                sum += d;
                worst = std::max(worst, d);
            }
            if (worst > 24)
                ++differing;
        }
        result.meanAbsoluteDifference = sum / (3.0 * width * height);
        result.differingPixels = static_cast<double>(differing) / (width * height);
        result.compared = true;
    }
    comparisons.push_back(result);

    // before | after, with a thin gap.
    const std::size_t gap = 8;
    const std::size_t composedWidth = CGImageGetWidth(before) + gap + width;
    const std::size_t composedHeight = std::max(CGImageGetHeight(before), height);
    CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef context = CGBitmapContextCreate(nullptr, composedWidth, composedHeight, 8, 0, space,
                                                 kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big);
    CGContextSetRGBFillColor(context, 1, 0, 1, 1);
    CGContextFillRect(context, CGRectMake(0, 0, composedWidth, composedHeight));
    CGContextDrawImage(context, CGRectMake(0, composedHeight - CGImageGetHeight(before), CGImageGetWidth(before), CGImageGetHeight(before)), before);
    CGContextDrawImage(context, CGRectMake(CGImageGetWidth(before) + gap, composedHeight - height, width, height), after);
    CGImageRef composed = CGBitmapContextCreateImage(context);
    writePng(composed, compareDir / name);
    CGImageRelease(composed);
    CGContextRelease(context);
    CGColorSpaceRelease(space);
    CGImageRelease(before);
}

bool snapshot(NSView* editor, int width, int height, const std::string& suffix)
{
    [editor setFrameSize:NSMakeSize(width, height)];
    chordengine::ui::refreshEditor(editor);
    chordengine::platform::runMainLoopFor(150);
    chordengine::ui::refreshEditor(editor);
    CGImageRef image = chordengine::ui::renderEditorImage(editor);
    if (image == nullptr)
        return false;
    const auto name = "ChordEngine-GUI-" + std::to_string(width) + "x" + std::to_string(height) + suffix + ".png";
    const bool ok = writePng(image, outDir / name);
    compare(name, image);
    CGImageRelease(image);
    std::cout << "wrote " << (outDir / name).string() << std::endl;
    return ok;
}

// A canned store for the PACKS render: the stock pack, the test pack and one
// more pack that is not installed. Downloads are never requested.
class SnapshotStoreTransport final : public chordengine::packs::PackStoreTransport
{
public:
    void get(const std::string&, std::size_t, Callback callback) override
    {
        const auto testPack = readText(fs::path(CHORDENGINE_SOURCE_DIR) / "Resources/Packs/chordengine-test-pack.json");
        const auto sha = chordengine::packs::sha256Hex(chordengine::platform::bytesOf(testPack));
        const std::string json = std::string(R"({"version":1,"generated_at":"2026-10-18T00:00:00Z","packs":[)")
            + R"({"slug":"chordengine-stock","name":"ChordEngine Stock Pack","description":"The twelve built-in presets","version":"1.0.0","preset_count":12,"is_stock":true,"size_bytes":4522,"sha256":")"
            + std::string(64, '0') + R"(","sort_order":0},)"
            + R"({"slug":"chordengine-test-pack","name":"ChordEngine Test Pack","description":"Four presets that prove the pack system","version":"1.0.0","preset_count":4,"is_stock":false,"size_bytes":)"
            + std::to_string(testPack.size()) + R"(,"sha256":")" + sha + R"(","sort_order":1},)"
            + R"({"slug":"neo-soul-keys","name":"Neo Soul Keys","description":"Extended voicings for keys","version":"1.0.0","preset_count":16,"is_stock":false,"size_bytes":5000,"sha256":")"
            + std::string(64, '1') + R"(","sort_order":2}]})";
        chordengine::packs::StoreReply reply;
        reply.status = 200;
        reply.transportOk = true;
        reply.body = chordengine::platform::bytesOf(json);
        chordengine::platform::callOnMainThread([deliver = std::move(callback), reply] { deliver(reply); });
    }
    void postJson(const std::string&, const std::string&, std::size_t, Callback callback) override
    {
        chordengine::platform::callOnMainThread([deliver = std::move(callback)] { deliver({}); });
    }
};
// A canned update service answer (0.6.1 badge renders): a newer release, or
// "up to date" for this build. No network.
class SnapshotUpdateTransport final : public chordengine::updates::UpdateTransport
{
public:
    explicit SnapshotUpdateTransport(bool newer) : newer_(newer) {}
    chordengine::updates::TransportReply get(const std::string&) override
    {
        const std::string build = chordengine::updates::currentBuildVersionString;
        const std::string latest = newer_ ? "0.6.2" : build;
        chordengine::updates::TransportReply reply;
        reply.transportOk = true;
        reply.status = 200;
        reply.body = R"({"success":true,"data":{"product":"chordengine","currentVersion":")" + build
            + R"(","latestVersion":")" + latest + R"(","updateAvailable":)" + (newer_ ? "true" : "false")
            + R"(,"decision":")" + (newer_ ? "optionalUpdate" : "upToDate") + R"(","mustUpdate":false,"status":")"
            + (newer_ ? "updateAvailable" : "upToDate") + R"("}})";
        return reply;
    }

private:
    bool newer_;
};
} // namespace

int main(int argc, const char* argv[])
{
    @autoreleasepool
    {
        [NSApplication sharedApplication];
        outDir = argc > 1 ? fs::path(argv[1]) : fs::path("EditorSnapshots");
        if (argc > 3)
        {
            beforeDir = argv[2];
            compareDir = argv[3];
            fs::create_directories(compareDir);
        }
        fs::create_directories(outDir);
        const auto stateDirectory = outDir / "SnapshotState";
        fs::remove_all(stateDirectory);
        fs::create_directories(stateDirectory);

        bool ok = true;
        {
            ChordEngineAudioProcessor processor(false);
            processor.prepareToPlay(44100.0, 512);
            SnapshotHost host(processor);
            chordengine::ui::EditorOptions options;
            options.storageDirectory = stateDirectory;
            NSView* editor = chordengine::ui::createEditorViewWithOptions(host, 800, 800, std::move(options));

            ok = snapshot(editor, 800, 800, "") && ok;
            ok = snapshot(editor, 640, 640, "") && ok;
            ok = snapshot(editor, 584, 584, "") && ok;
            ok = snapshot(editor, 480, 480, "") && ok;
            ok = snapshot(editor, 1280, 1280, "") && ok;

            runBlock(processor, { MidiEvent::noteOn(0, 1, 60, 100) });
            ok = snapshot(editor, 800, 800, "-live") && ok;
            runBlock(processor, { MidiEvent::noteOff(0, 1, 60) });

            // 0.6.0 NOTES: 3, 4 and 5 notes, and a played chord lighting its box.
            using chordengine::core::ChordSize;
            processor.setChordSize(ChordSize::three);
            ok = snapshot(editor, 800, 800, "-notes3") && ok;
            processor.setChordSize(ChordSize::four);
            ok = snapshot(editor, 800, 800, "-notes4") && ok;
            processor.setChordSize(ChordSize::five);
            ok = snapshot(editor, 800, 800, "-notes5") && ok;
            ok = snapshot(editor, 640, 640, "-notes5") && ok;
            ok = snapshot(editor, 584, 584, "-notes5") && ok;
            ok = snapshot(editor, 480, 480, "-notes5") && ok;
            ok = snapshot(editor, 1280, 1280, "-notes5") && ok;
            runBlock(processor, { MidiEvent::noteOn(0, 1, 62, 100) });
            ok = snapshot(editor, 800, 800, "-notes5-live") && ok;
            runBlock(processor, { MidiEvent::noteOff(0, 1, 62) });
            processor.setChordSize(ChordSize::preset);

            processor.armRecorder();
            ok = snapshot(editor, 800, 800, "-armed") && ok;
            runBlock(processor, { MidiEvent::noteOn(0, 1, 55, 100), MidiEvent::noteOff(256, 1, 55) });
            processor.stopRecorder();
            runBlock(processor, {});
            processor.setVelocityMode(chordengine::core::VelocityMode::fixed);
            processor.setRecordQuantize(chordengine::midi::TakeQuantize::quarterStep);
            processor.setFollowHostRecord(true);
            ok = snapshot(editor, 800, 800, "-recorder") && ok;
            ok = snapshot(editor, 640, 640, "-recorder") && ok;
            ok = snapshot(editor, 1280, 1280, "-recorder") && ok;
            processor.setRecordQuantize(chordengine::midi::TakeQuantize::none);
            processor.setFollowHostRecord(false);

            if (chordengine::ui::clickEditorControl(editor, "info-button"))
            {
                ok = snapshot(editor, 800, 800, "-info") && ok;
                ok = snapshot(editor, 640, 640, "-info") && ok;
                ok = snapshot(editor, 584, 584, "-info") && ok;
                ok = snapshot(editor, 480, 480, "-info") && ok;
                ok = snapshot(editor, 1280, 1280, "-info") && ok;
                // The activation result line with real text: signed out, the
                // licensing boundary refuses locally and says what is missing.
                chordengine::ui::setEditorFieldText(editor, "license-key-editor", "PC-7QF2-3MHD-NX4T-9BKR");
                ok = chordengine::ui::clickEditorControl(editor, "license-activate") && ok;
                ok = snapshot(editor, 800, 800, "-info-activation") && ok;
            }
            else
                ok = false;
            chordengine::ui::detachEditorView(editor);
        }

        // 0.6.2: a take at the length limit, and the page after the trial
        // (signed out, linking, signed in without access, and INFO).
        {
            ChordEngineAudioProcessor processor(false);
            processor.prepareToPlay(44100.0, 512);
            SnapshotHost host(processor);
            chordengine::ui::EditorOptions options;
            options.storageDirectory = stateDirectory;
            NSView* editor = chordengine::ui::createEditorViewWithOptions(host, 800, 800, std::move(options));
            processor.armRecorder();
            for (int chord = 0; chord < 10000 && !processor.isRecorderOverflowed(); ++chord)
                runBlock(processor, { MidiEvent::noteOn(0, 1, 60, 100), MidiEvent::noteOff(256, 1, 60) });
            processor.stopRecorder();
            ok = snapshot(editor, 800, 800, "-take-limit") && ok;

            using chordengine::licensing::HttpReply;
            using chordengine::platform::Json;
            auto& runtime = processor.licensing();
            for (double elapsed = 0.0; elapsed <= chordengine::licensing::trialTotalMs + 1000.0; elapsed += 1000.0)
                runtime.tick(1000.0, chordengine::platform::currentTimeMillis());
            ok = snapshot(editor, 800, 800, "-expired") && ok;
            runtime.boundary().signInButtonClicked();
            runtime.boundary().deliverAuthStartReply(
                HttpReply { 200, Json::object().set("device_code", "device").set("user_code", "ABCD-1234"), true });
            ok = snapshot(editor, 800, 800, "-expired-linking") && ok;
            runtime.boundary().deliverAuthPollReply(
                HttpReply { 200, Json::object().set("status", "approved").set("token", "snapshot"), true });
            ok = snapshot(editor, 800, 800, "-expired-signed-in") && ok;
            ok = snapshot(editor, 640, 640, "-expired-signed-in") && ok;
            ok = chordengine::ui::clickEditorControl(editor, "trial-gate-sign-in") && ok;
            ok = snapshot(editor, 800, 800, "-expired-info") && ok;
            chordengine::ui::detachEditorView(editor);
        }

        {
            const auto packState = outDir / "SnapshotPackState";
            fs::remove_all(packState);
            fs::create_directories(packState);
            const auto testPack = chordengine::platform::bytesOf(
                readText(fs::path(CHORDENGINE_SOURCE_DIR) / "Resources/Packs/chordengine-test-pack.json"));
            chordengine::packs::PackLibrary library(packState / "Packs");
            ok = library.install("chordengine-test-pack", testPack, chordengine::packs::sha256Hex(testPack)).empty() && ok;

            ChordEngineAudioProcessor processor(true);
            processor.prepareToPlay(44100.0, 512);
            processor.setInternalAudioEnabled(true);
            processor.setInternalSound(ChordEngineAudioProcessor::InternalSound::piano);
            SnapshotHost host(processor);
            chordengine::ui::EditorOptions options;
            options.storageDirectory = packState;
            options.packTransport = std::make_unique<SnapshotStoreTransport>();
            NSView* editor = chordengine::ui::createEditorViewWithOptions(host, 800, 800, std::move(options));
            ok = snapshot(editor, 800, 800, "-internal-audio") && ok;

            std::vector<float> left(512), right(512);
            float* channels[] = { left.data(), right.data() };
            MidiEventList chord(ChordEngineAudioProcessor::midiEventCapacity);
            chord.add(MidiEvent::noteOn(0, 1, 62, 100));
            processor.processBlock({ channels, 2, 512 }, chord);
            ok = snapshot(editor, 1280, 1280, "-internal-audio-live") && ok;
            MidiEventList chordOff(ChordEngineAudioProcessor::midiEventCapacity);
            chordOff.add(MidiEvent::noteOff(0, 1, 62));
            processor.processBlock({ channels, 2, 512 }, chordOff);

            ok = chordengine::ui::clickEditorControl(editor, "packs-button") && ok;
            chordengine::platform::runMainLoopFor(200);
            ok = snapshot(editor, 800, 800, "-packs") && ok;
            ok = snapshot(editor, 640, 640, "-packs") && ok;
            ok = snapshot(editor, 1280, 1280, "-packs") && ok;
            chordengine::ui::detachEditorView(editor);
            fs::remove_all(packState);
        }
        // 0.6.1: the top-bar update badge (shown for a newer release, hidden
        // when up to date), the INFO page it opens, and the built-in packs.
        for (const bool newer : { true, false })
        {
            const auto updateState = outDir / (newer ? "SnapshotUpdateNewer" : "SnapshotUpdateCurrent");
            fs::remove_all(updateState);
            fs::create_directories(updateState);
            ChordEngineAudioProcessor processor(false);
            processor.prepareToPlay(44100.0, 512);
            SnapshotHost host(processor);
            chordengine::ui::EditorOptions options;
            options.storageDirectory = updateState;
            options.updateTransport = std::make_unique<SnapshotUpdateTransport>(newer);
            options.packTransport = std::make_unique<SnapshotStoreTransport>();
            options.openUrl = [](const std::string& url)
            {
                std::cout << "GET UPDATE would open " << url << std::endl;
                return true;
            };
            NSView* editor = chordengine::ui::createEditorViewWithOptions(host, 800, 800, std::move(options));
            for (int wait = 0; wait < 40; ++wait)
            {
                chordengine::platform::runMainLoopFor(50);
                chordengine::ui::refreshEditor(editor);
                if (chordengine::ui::editorControlText(editor, "info-update-status").find("Checking") == std::string::npos)
                    break;
            }
            const std::string tag = newer ? "-update-badge" : "-up-to-date";
            ok = snapshot(editor, 800, 800, tag) && ok;
            ok = snapshot(editor, 640, 640, tag) && ok;
            if (newer)
            {
                ok = chordengine::ui::clickEditorControl(editor, "update-badge") && ok;
                ok = snapshot(editor, 800, 800, "-update-badge-info") && ok;
                ok = chordengine::ui::clickEditorControl(editor, "get-update") && ok;
                ok = chordengine::ui::clickEditorControl(editor, "packs-button") && ok;
                chordengine::platform::runMainLoopFor(200);
                ok = snapshot(editor, 800, 800, "-packs-built-in") && ok;
            }
            else
            {
                ok = chordengine::ui::clickEditorControl(editor, "info-button") && ok;
                ok = snapshot(editor, 800, 800, "-up-to-date-info") && ok;
            }
            chordengine::ui::detachEditorView(editor);
            fs::remove_all(updateState);
        }
        fs::remove_all(stateDirectory);

        if (!comparisons.empty())
        {
            std::printf("\n%-48s %8s %10s\n", "image", "mean|d|", "differing");
            for (const auto& c : comparisons)
                if (c.compared)
                    std::printf("%-48s %8.2f %9.2f%%\n", c.name.c_str(), c.meanAbsoluteDifference, c.differingPixels * 100.0);
                else
                    std::printf("%-48s %s\n", c.name.c_str(), "size differs");
        }
        return ok ? 0 : 1;
    }
}
