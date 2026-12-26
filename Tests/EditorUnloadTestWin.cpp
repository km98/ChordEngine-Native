// EditorUnloadTestWin — what a DAW does with a plug-in's window until it quits: load the DLL, make instances, show and close
// their editors (one after the other, together, again and again), unload the DLL or end the process. Until ChordEngine 0.6.2 the
// Direct2D factory was given back by a static destructor, and FL Studio crashed at exit once a window had been shown.
// Usage: ChordEngineEditorUnloadTest <plug-in DLL> [<another plug-in DLL>]
// Any VST3 works. Each case runs in a process of its own: it has to end with the expected code and no exception on the way,
// also none that somebody handles. Direct3D only takes part in a logged-on session; over SSH the same cases run without it.
// As VST3EditorSmokeWin it loads the real plug-in, which uses the account files in %APPDATA%: skipped (77) without
// CHORDENGINE_SMOKE_REAL_PROFILE=1.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <ole2.h>
#include <psapi.h>

#include "pluginterfaces/base/funknown.h"
#include "pluginterfaces/base/ipluginbase.h"
#include "pluginterfaces/gui/iplugview.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "ole32.lib")

namespace Steinberg { DEF_CLASS_IID (IPlugView) DEF_CLASS_IID (IPlugFrame) }
using namespace Steinberg;

namespace {

constexpr int kDone = 42;   // a child that came to its end; a crash or a hidden abort() ends with something else

void say (const char* text)
{
    DWORD n = 0;
    WriteFile (GetStdHandle (STD_OUTPUT_HANDLE), text, (DWORD) lstrlenA (text), &n, nullptr);
}

/** Every exception, with where it came from. Uses nothing that is gone while the process ends. */
LONG CALLBACK onException (EXCEPTION_POINTERS* e)
{
    const DWORD code = e->ExceptionRecord->ExceptionCode;
    // A thread's name, OutputDebugString, and C++ exceptions (caught where they are thrown for).
    if (code == 0x406D1388 || code == 0x40010006 || code == 0x4001000A || code == 0xE06D7363) return EXCEPTION_CONTINUE_SEARCH;
    static LONG seen = 0;
    if (InterlockedIncrement (&seen) > 3) return EXCEPTION_CONTINUE_SEARCH;
    char line[512];
    wsprintfA (line, "EXCEPTION 0x%08lx on thread %lu\r\n", code, GetCurrentThreadId());
    say (line);
    void* frames[62] = {};
    const USHORT n = CaptureStackBackTrace (0, 62, frames, nullptr);
    for (USHORT i = 0; i < n; ++i)
    {
        HMODULE m = nullptr;
        char path[MAX_PATH] = "?";
        if (GetModuleHandleExA (GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR) frames[i], &m)) GetModuleFileNameA (m, path, MAX_PATH);
        const char* name = path;
        for (const char* c = path; *c != 0; ++c) if (*c == '\\') name = c + 1;
        wsprintfA (line, "    %s+0x%lx\r\n", name, (unsigned long) ((char*) frames[i] - (char*) m));
        say (line);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

void pump (int ms)
{
    const ULONGLONG end = GetTickCount64() + (ULONGLONG) ms;
    do
    {
        MSG m;
        while (GetTickCount64() < end && PeekMessageW (&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage (&m); DispatchMessageW (&m); }   // (drawing waits while the screen sleeps)
        Sleep (2);
    } while (GetTickCount64() < end);
}

struct Instance
{
    Vst::IComponent* component = nullptr;
    Vst::IEditController* controller = nullptr;
    IPlugView* view = nullptr;
    HWND parent = nullptr;

    bool show()
    {
        view = controller->createView ("editor");
        if (view == nullptr) return false;
        ViewRect r {};
        view->getSize (&r);
        parent = CreateWindowExW (WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, L"STATIC", L"Plug-in window test", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, 0, 0,
                                  r.getWidth() + 20, r.getHeight() + 50, nullptr, nullptr, nullptr, nullptr);
        SetWindowPos (parent, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);   // behind the user's windows
        if (view->attached (parent, kPlatformTypeHWND) != kResultOk) return false;
        const HWND child = GetWindow (parent, GW_CHILD);
        if (child == nullptr) return false;
        InvalidateRect (child, nullptr, FALSE);
        UpdateWindow (child);   // draws now
        return true;
    }
    void close()
    {
        if (view != nullptr) { view->removed(); view->release(); view = nullptr; }
        if (parent != nullptr) { DestroyWindow (parent); parent = nullptr; }
    }
    void end()
    {
        close();
        if (controller != nullptr) controller->release();
        if (component != nullptr) { component->terminate(); component->release(); }
        controller = nullptr;
        component = nullptr;
    }
};

struct Plugin
{
    HMODULE module = nullptr;
    IPluginFactory* factory = nullptr;
    std::vector<Instance> instances;

    bool load (const char* dll)
    {
        module = LoadLibraryA (dll);
        if (module == nullptr) return false;
        using Entry = bool (*)();
        if (auto init = (Entry) GetProcAddress (module, "InitDll")) init();
        auto get = (IPluginFactory * (PLUGIN_API*) ()) GetProcAddress (module, "GetPluginFactory");
        factory = get != nullptr ? get() : nullptr;
        return factory != nullptr;
    }
    bool add()
    {
        Instance i;
        PClassInfo info {};
        factory->getClassInfo (0, &info);
        if (factory->createInstance (info.cid, Vst::IComponent::iid, (void**) &i.component) != kResultOk || i.component->initialize (nullptr) != kResultOk
            || i.component->queryInterface (Vst::IEditController::iid, (void**) &i.controller) != kResultOk) return false;
        instances.push_back (i);
        return true;
    }
    void unload()
    {
        for (auto& i : instances) i.end();
        instances.clear();
        using Entry = bool (*)();
        if (auto exit = (Entry) GetProcAddress (module, "ExitDll")) exit();
        FreeLibrary (module);
        module = nullptr;
    }
};

struct Use { DWORD gdi, user, handles; SIZE_T bytes; };
Use used()
{
    Use u {};
    u.gdi = GetGuiResources (GetCurrentProcess(), GR_GDIOBJECTS);
    u.user = GetGuiResources (GetCurrentProcess(), GR_USEROBJECTS);
    GetProcessHandleCount (GetCurrentProcess(), &u.handles);
    PROCESS_MEMORY_COUNTERS_EX m {};
    K32GetProcessMemoryInfo (GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*) &m, sizeof (m));
    u.bytes = m.PrivateUsage;
    return u;
}

int fail (const char* why) { say ("FAILED: "); say (why); say ("\r\n"); return 1; }

/** One case, in a process of its own. */
int child (const std::string& how, const std::vector<const char*>& dlls)
{
    AddVectoredExceptionHandler (1, onException);
    OleInitialize (nullptr);
    SetThreadExecutionState (ES_CONTINUOUS | ES_DISPLAY_REQUIRED);
    std::vector<Plugin> plugins (dlls.size());
    for (size_t p = 0; p < dlls.size(); ++p)
        if (! plugins[p].load (dlls[p]) || ! plugins[p].add() || ! plugins[p].add()) return fail ("the plug-in does not load");
    const auto all = [&] (auto f) { for (auto& p : plugins) for (auto& i : p.instances) if (! f (i)) return false; return true; };
    const auto show = [&] { return all ([] (Instance& i) { return i.show(); }); };
    const auto close = [&] { all ([] (Instance& i) { i.close(); return true; }); };

    // One window; then all together, closed in the order they came (another stays open meanwhile).
    if (! plugins[0].instances[0].show()) return fail ("no window");
    pump (300);
    plugins[0].instances[0].close();
    pump (100);
    if (! show()) return fail ("no window among several");
    pump (400);
    say (GetModuleHandleA ("d3d11.dll") != nullptr ? "Direct3D takes part\r\n" : "without Direct3D\r\n");
    if (how == "open") ExitProcess (kDone);   // a host that quits with its windows open
    close();
    pump (100);

    if (how == "cycles")
    {
        Use first {};
        for (int n = 0; n < 45; ++n)
        {
            if (! show()) return fail ("no window after many");
            pump (30);
            close();
            pump (10);
            if (n == 14) first = used();
        }
        const Use last = used();
        char line[256];
        wsprintfA (line, "30 more times: GDI %lu -> %lu, USER %lu -> %lu, handles %lu -> %lu, memory %lu -> %lu KB\r\n", first.gdi, last.gdi, first.user, last.user,
                   first.handles, last.handles, (unsigned long) (first.bytes / 1024), (unsigned long) (last.bytes / 1024));
        say (line);
        if (last.gdi > first.gdi + 5 || last.user > first.user + 5 || last.handles > first.handles + 45 || last.bytes > first.bytes + 24u * 1024 * 1024) return fail ("something stays behind each time");
    }
    if (how == "exit") ExitProcess (kDone);   // quits without unloading the plug-in, its instances alive
    if (how == "again")
    {
        plugins[0].unload();
        if (! plugins[0].load (dlls[0]) || ! plugins[0].add() || ! plugins[0].instances[0].show()) return fail ("no window after loading it again");
        pump (300);
    }
    for (auto& p : plugins) p.unload();   // "unload", "cycles", "again"
    pump (50);
    OleUninitialize();
    // A plug-in may keep itself loaded until its last request is over; then it goes with the process.
    for (const char* dll : dlls) say (GetModuleHandleA (dll) == nullptr ? "unloaded\r\n" : "kept loaded by the plug-in\r\n");
    ExitProcess (kDone);
}

/** Runs this program again for one case; true when it ended as it should. */
bool run (const std::string& how, int argc, char** argv)
{
    char self[MAX_PATH] = {};
    GetModuleFileNameA (nullptr, self, MAX_PATH);
    std::string line = "\"" + std::string (self) + "\" --case " + how;
    for (int i = 1; i < argc; ++i) line += " \"" + std::string (argv[i]) + "\"";
    SECURITY_ATTRIBUTES inherit { sizeof (inherit), nullptr, TRUE };
    HANDLE read = nullptr, write = nullptr;
    CreatePipe (&read, &write, &inherit, 0);
    SetHandleInformation (read, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOA si { sizeof (si) };
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = si.hStdError = write;
    PROCESS_INFORMATION pi {};
    if (! CreateProcessA (nullptr, line.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi)) return false;
    CloseHandle (write);
    std::string out;
    char buffer[4096];
    for (DWORD n = 0; ReadFile (read, buffer, sizeof (buffer), &n, nullptr) && n > 0;) out.append (buffer, n);
    WaitForSingleObject (pi.hProcess, INFINITE);
    DWORD code = 0;
    GetExitCodeProcess (pi.hProcess, &code);
    CloseHandle (pi.hProcess);
    CloseHandle (pi.hThread);
    CloseHandle (read);
    const bool ok = code == (DWORD) kDone && out.find ("EXCEPTION") == std::string::npos;
    std::printf ("  %s  %s (ended with 0x%lx)\n", ok ? "PASS" : "FAIL", how.c_str(), code);
    for (size_t at = 0; at < out.size();)
    {
        const size_t end = out.find ("\r\n", at);
        std::printf ("        %s\n", out.substr (at, end - at).c_str());
        at = end == std::string::npos ? out.size() : end + 2;
    }
    return ok;
}

} // namespace

int main (int argc, char** argv)
{
    std::setvbuf (stdout, nullptr, _IONBF, 0);
    SetErrorMode (SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    if (argc > 3 && std::string (argv[1]) == "--case") return child (argv[2], std::vector<const char*> (argv + 3, argv + argc));
    if (argc < 2) { std::puts ("usage: ChordEngineEditorUnloadTest <plug-in DLL> [<another plug-in DLL>]"); return 2; }
    const char* allowed = std::getenv ("CHORDENGINE_SMOKE_REAL_PROFILE");
    if (allowed == nullptr || std::string (allowed) != "1") { std::puts ("skipped: set CHORDENGINE_SMOKE_REAL_PROFILE=1 to run it here"); return 77; }
    int failures = 0;
    for (const char* how : { "unload", "exit", "open", "again", "cycles" }) failures += run (how, argc, argv) ? 0 : 1;
    std::printf ("=== editor windows until the end: %d failure(s) ===\n", failures);
    return failures == 0 ? 0 : 1;
}
