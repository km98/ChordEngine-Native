// The Windows request code (Source/Platform/HttpWin.cpp) against a stand-in for
// WinHTTP, so it runs on macOS too. The stand-in calls back on its own thread,
// late, uses the buffers until the handle is closed, and notes every breach of
// WinHTTP's rules - above all a handle closed while a call on it runs, or by
// another thread than the one that uses it. WorkerQueueTests runs the same code
// on Windows with the real WinHTTP.
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// The names of the Windows build beside those of PlatformApple.mm.
#define httpRequest httpRequestWin
#define keepModuleLoaded keepModuleLoadedWin
#include "Platform/HttpWin.cpp"
#include "TestSupport.h"

namespace
{
using chordengine::test::require;
using namespace chordengine::platform;

std::atomic<int> pins { 0 };

struct Handle
{
    char kind = 0; // session, connection, request
    bool async = false;
    std::string path;
    std::thread::id owner;
    bool closed = false, busy = false;
    int callsRunning = 0;
    DWORD_PTR context = 0;
    WINHTTP_STATUS_CALLBACK callback = nullptr;
    void* body = nullptr;
    void* buffer = nullptr;
    DWORD bodySize = 0, bufferSize = 0;
    std::deque<std::string> chunks;
};

struct FakeWinHttp
{
    std::mutex mutex;
    std::condition_variable changed;
    std::map<HINTERNET, std::unique_ptr<Handle>> handles; // kept, to notice a later use
    std::vector<std::string> breaches;
    std::deque<std::function<void()>> work;
    int closingDelayMs = 2;
    int openHandles = 0;
    int bodyBytes = 0;
    std::atomic<int> closingNotices { 0 };
    std::string lastBody;

    FakeWinHttp()
    {
        std::thread([this]
        {
            for (;;)
            {
                std::function<void()> next;
                {
                    std::unique_lock<std::mutex> lock(mutex);
                    changed.wait(lock, [this] { return !work.empty(); });
                    next = std::move(work.front());
                    work.pop_front();
                }
                next();
            }
        }).detach();
    }

    void breach(const char* what) { breaches.emplace_back(what); }

    HINTERNET open(char kind, bool async, std::string path)
    {
        std::lock_guard<std::mutex> lock(mutex);
        auto handle = std::make_unique<Handle>();
        handle->kind = kind;
        handle->async = async;
        handle->path = std::move(path);
        handle->owner = std::this_thread::get_id();
        if (handle->path == "/ok")
            handle->chunks = { "hello ", "world" };
        if (handle->path == "/body-stalls")
            handle->chunks = { "half" };
        HINTERNET id = handle.get();
        handles[id] = std::move(handle);
        ++openHandles;
        return id;
    }

    void post(std::function<void()> job)
    {
        work.push_back(std::move(job));
        changed.notify_all();
    }

    static void report(Handle* h, DWORD status, void* information, DWORD length)
    {
        if (h->callback != nullptr && h->context != 0)
            h->callback(h, h->context, status, information, length);
    }

    // One call on a request. `answer` runs on the WinHTTP thread; without it
    // the call never completes.
    BOOL call(HINTERNET id, std::function<void(Handle*)> answer)
    {
        std::unique_lock<std::mutex> lock(mutex);
        auto* h = handles.at(id).get();
        if (h->closed)
            breach("a call on a closed handle");
        if (h->busy)
            breach("a second call before the first is complete");
        if (h->owner != std::this_thread::get_id())
            breach("a call from another thread");
        if (!h->async)
        {
            ++h->callsRunning; // as in synchronous mode: blocks until closed
            changed.wait(lock, [h] { return h->closed; });
            --h->callsRunning;
            return FALSE;
        }
        h->busy = true;
        if (answer)
            post([this, h, answer]
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                {
                    std::lock_guard<std::mutex> guard(mutex);
                    if (h->closed)
                        return; // the closing job reports it
                    h->busy = false;
                }
                answer(h);
            });
        return TRUE;
    }

    BOOL close(HINTERNET id)
    {
        std::lock_guard<std::mutex> lock(mutex);
        auto* h = handles.at(id).get();
        if (h->closed)
            breach("a handle closed twice");
        if (h->callsRunning > 0)
            breach("a handle closed during a call on it");
        if (h->owner != std::this_thread::get_id())
            breach("a handle closed by another thread");
        h->closed = true;
        --openHandles;
        changed.notify_all();
        if (h->kind == 'r')
            post([this, h, wait = closingDelayMs]
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(wait));
                if (h->busy)
                {
                    // The buffers belong to WinHTTP until the handle is closed.
                    if (h->buffer != nullptr)
                        std::memset(h->buffer, 'x', h->bufferSize);
                    for (DWORD index = 0; index < h->bodySize; ++index)
                        bodyBytes += static_cast<const char*>(h->body)[index];
                    WINHTTP_ASYNC_RESULT result { 0, ERROR_WINHTTP_OPERATION_CANCELLED };
                    report(h, WINHTTP_CALLBACK_STATUS_REQUEST_ERROR, &result, sizeof(result));
                }
                report(h, WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING, nullptr, 0);
                ++closingNotices;
            });
        return TRUE;
    }
};

FakeWinHttp& fake()
{
    static auto* instance = new FakeWinHttp; // its thread never ends
    return *instance;
}
thread_local DWORD lastError = 0;

std::string ascii(const wchar_t* text)
{
    std::string out;
    for (; *text != 0; ++text)
        out += static_cast<char>(*text);
    return out;
}
} // namespace

namespace chordengine::platform
{
void keepModuleLoadedWin() noexcept { ++pins; }
}

DWORD GetLastError() { return lastError; }
int MultiByteToWideChar(unsigned, DWORD, const char* text, int size, wchar_t* out, int)
{
    for (int index = 0; out != nullptr && index < size; ++index)
        out[index] = static_cast<unsigned char>(text[index]);
    return size;
}
BOOL WinHttpCrackUrl(const wchar_t* url, DWORD, DWORD, URL_COMPONENTS* parts)
{
    const std::wstring path = std::wstring(url).substr(std::wstring(L"https://test").size());
    path.copy(parts->lpszUrlPath, path.size());
    parts->nScheme = INTERNET_SCHEME_HTTPS;
    parts->nPort = 443;
    return TRUE;
}
HINTERNET WinHttpOpen(const wchar_t*, DWORD, const wchar_t*, const wchar_t*, DWORD flags)
{
    return fake().open('s', (flags & WINHTTP_FLAG_ASYNC) != 0, {});
}
BOOL WinHttpSetTimeouts(HINTERNET, int, int, int, int) { return TRUE; }
HINTERNET WinHttpConnect(HINTERNET session, const wchar_t*, INTERNET_PORT, DWORD)
{
    return fake().open('c', static_cast<Handle*>(session)->async, {});
}
HINTERNET WinHttpOpenRequest(HINTERNET connection, const wchar_t*, const wchar_t* path, const wchar_t*, const wchar_t*,
                             const wchar_t**, DWORD)
{
    return fake().open('r', static_cast<Handle*>(connection)->async, ascii(path));
}
BOOL WinHttpSetOption(HINTERNET handle, DWORD option, LPVOID value, DWORD)
{
    if (option == WINHTTP_OPTION_CONTEXT_VALUE)
        static_cast<Handle*>(handle)->context = *static_cast<DWORD_PTR*>(value);
    return TRUE;
}
WINHTTP_STATUS_CALLBACK WinHttpSetStatusCallback(HINTERNET handle, WINHTTP_STATUS_CALLBACK callback, DWORD, DWORD_PTR)
{
    static_cast<Handle*>(handle)->callback = callback;
    return nullptr;
}
BOOL WinHttpSendRequest(HINTERNET handle, const wchar_t*, DWORD, LPVOID body, DWORD size, DWORD, DWORD_PTR context)
{
    auto* h = static_cast<Handle*>(handle);
    if (h->path == "/refused")
    {
        lastError = ERROR_WINHTTP_CANNOT_CONNECT;
        return FALSE;
    }
    h->body = body;
    h->bodySize = size;
    if (h->async)
        h->context = context;
    fake().lastBody.assign(static_cast<const char*>(body), size);
    if (h->path == "/send-stalls")
        return fake().call(handle, nullptr);
    return fake().call(handle, [](Handle* r)
        { FakeWinHttp::report(r, WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE, nullptr, 0); });
}
BOOL WinHttpReceiveResponse(HINTERNET handle, LPVOID)
{
    const auto& path = static_cast<Handle*>(handle)->path;
    if (path == "/silent")
        return fake().call(handle, nullptr);
    if (path == "/times-out")
        return fake().call(handle, [](Handle* r)
        {
            WINHTTP_ASYNC_RESULT result { 0, ERROR_WINHTTP_TIMEOUT };
            FakeWinHttp::report(r, WINHTTP_CALLBACK_STATUS_REQUEST_ERROR, &result, sizeof(result));
        });
    return fake().call(handle, [](Handle* r)
        { FakeWinHttp::report(r, WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE, nullptr, 0); });
}
BOOL WinHttpQueryHeaders(HINTERNET, DWORD, const wchar_t*, LPVOID value, DWORD*, DWORD*)
{
    *static_cast<DWORD*>(value) = 200;
    return TRUE;
}
BOOL WinHttpQueryDataAvailable(HINTERNET handle, DWORD*)
{
    return fake().call(handle, [](Handle* r)
    {
        DWORD size = r->chunks.empty() ? 0 : static_cast<DWORD>(r->chunks.front().size());
        if (r->path == "/body-stalls" && size == 0)
            size = 8;
        FakeWinHttp::report(r, WINHTTP_CALLBACK_STATUS_DATA_AVAILABLE, &size, sizeof(size));
    });
}
BOOL WinHttpReadData(HINTERNET handle, LPVOID buffer, DWORD size, DWORD*)
{
    auto* h = static_cast<Handle*>(handle);
    h->buffer = buffer;
    h->bufferSize = size;
    if (h->chunks.empty())
        return fake().call(handle, nullptr); // the rest never comes
    return fake().call(handle, [buffer](Handle* r)
    {
        const auto chunk = r->chunks.front();
        r->chunks.pop_front();
        chunk.copy(static_cast<char*>(buffer), chunk.size());
        FakeWinHttp::report(r, WINHTTP_CALLBACK_STATUS_READ_COMPLETE, buffer, static_cast<DWORD>(chunk.size()));
    });
}
BOOL WinHttpCloseHandle(HINTERNET handle) { return fake().close(handle); }

namespace
{
HttpRequest requestFor(const std::string& path)
{
    HttpRequest request;
    request.url = "https://test" + path;
    request.headers = { { "Accept", "text/plain" } };
    request.body = "question";
    return request;
}

// Closes a queue (a window, an instance) `afterMs` into a request.
void closeDuring(const std::string& path, double afterMs)
{
    struct Job
    {
        std::atomic<bool> started { false }, ended { false };
        HttpResponse response;
    };
    const auto job = std::make_shared<Job>();
    auto queue = std::make_unique<WorkerQueue>();
    queue->post([job, request = requestFor(path)]
    {
        job->started = true;
        job->response = httpRequest(request);
        job->ended = true;
    });
    std::this_thread::sleep_for(std::chrono::duration<double, std::milli>(afterMs));
    const auto before = millisecondCounterHiRes();
    queue.reset();
    require(millisecondCounterHiRes() - before < 1000.0, "closing does not wait for the network");
    require(job->started.load() == job->ended.load(), "no job is left running");
    if (path != "/ok")
        require(!job->response.transportOk && job->response.body.empty(), "a stopped request has no reply");
}

void checkRules()
{
    std::lock_guard<std::mutex> lock(fake().mutex);
    for (const auto& breach : fake().breaches)
        std::cerr << "WinHTTP rule broken: " << breach << "\n";
    require(fake().breaches.empty(), "the rules of WinHTTP are kept");
    require(fake().openHandles == 0, "every handle is closed");
}
} // namespace

int main()
{
    // Closing while the server does not answer, in every phase of a request.
    for (const char* path : { "/silent", "/send-stalls", "/body-stalls" })
    {
        pins = 0;
        closeDuring(path, 50.0);
        checkRules();
        require(pins > 0, "after a stopped request the DLL stays loaded for WinHTTP's last callback");
    }
    for (int round = 0; round < 60; ++round)
        closeDuring(round % 2 == 0 ? "/ok" : "/body-stalls", round * 0.25);
    checkRules();

    // Requests that end by themselves.
    pins = 0;
    auto response = httpRequest(requestFor("/ok"));
    require(response.transportOk && response.status == 200 && response.body == "hello world" && !response.timedOut
                && !response.truncated && fake().lastBody == "question",
            "an answered request has its whole reply");
    auto limited = requestFor("/ok");
    limited.maxResponseBytes = 8;
    response = httpRequest(limited);
    require(response.truncated && response.body == "hello wo", "a long reply is cut at the limit");
    response = httpRequest(requestFor("/times-out"));
    require(!response.transportOk && response.timedOut, "a timeout is reported");
    response = httpRequest(requestFor("/refused"));
    require(!response.transportOk && !response.timedOut, "a refused connection is not a timeout");
    auto brief = requestFor("/body-stalls");
    brief.totalTimeoutMs = 100;
    response = httpRequest(brief);
    require(response.transportOk && response.timedOut && response.body == "half", "a reply that stops half way times out");
    require(pins == 0, "a request that ends by itself does not keep the DLL loaded");
    checkRules();

    // WinHTTP tells us late that the handle is closed: go on without it.
    fake().closingDelayMs = 1500;
    const int notices = fake().closingNotices;
    const auto before = millisecondCounterHiRes();
    response = httpRequest(requestFor("/ok"));
    require(response.body == "hello world" && millisecondCounterHiRes() - before < 1400.0 && pins == 1,
            "a late closing notice is not waited for, and the DLL stays loaded for it");
    while (fake().closingNotices == notices && millisecondCounterHiRes() - before < 10000.0)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    require(fake().closingNotices == notices + 1, "the late notice still finds its request");
    checkRules();

    std::cout << "ChordEngineHttpWinTests: all passed\n";
    return EXIT_SUCCESS;
}
