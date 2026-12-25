// Windows: the HTTP requests of Platform.h (WinHTTP).
//
// WinHTTP runs in asynchronous mode. The calling thread waits here, not inside
// WinHTTP, so it can stop waiting and close its own handle when the plug-in
// closes. In synchronous mode another thread would have to close the handle
// under a running call, which WinHTTP does not allow.
#ifndef NOMINMAX
 #define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
 #define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winhttp.h>

#include "Platform.h"

#include <chrono>

#pragma comment(lib, "winhttp.lib")

namespace chordengine::platform
{
namespace
{
using Clock = std::chrono::steady_clock;

std::wstring widen(const std::string& text)
{
    if (text.empty())
        return {};
    const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring out(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), length);
    return out;
}

// One request. Held by the waiting thread and, until its handle is closed, by
// WinHTTP: it calls back on threads of its own and uses the buffers.
struct AsyncRequest
{
    std::wstring headers;
    std::string body, chunk;

    // Starts one WinHTTP call and waits until it is complete. False when it
    // failed, was stopped or did not end in time: then only close the handle.
    template <typename Call>
    bool run(Clock::time_point deadline, Call call)
    {
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (stopped)
                return false;
            complete = false;
            error = ERROR_SUCCESS;
        }
        if (!call()) // may call back before it returns
        {
            const DWORD failure = GetLastError();
            std::lock_guard<std::mutex> lock(mutex);
            error = failure;
            return false;
        }
        std::unique_lock<std::mutex> lock(mutex);
        changed.wait_until(lock, deadline, [this] { return complete || stopped; });
        if (!complete && !stopped)
            error = ERROR_WINHTTP_TIMEOUT;
        return complete && !stopped && error == ERROR_SUCCESS;
    }

    // Any thread: ends the wait. It does not touch the handle.
    void stop()
    {
        std::lock_guard<std::mutex> lock(mutex);
        stopped = true;
        changed.notify_all();
    }

    bool waitUntilClosed(int ms)
    {
        std::unique_lock<std::mutex> lock(mutex);
        return changed.wait_for(lock, std::chrono::milliseconds(ms), [this] { return closed; });
    }

    DWORD lastError()
    {
        std::lock_guard<std::mutex> lock(mutex);
        return error;
    }

    // The number of bytes of the last completed call.
    DWORD byteCount()
    {
        std::lock_guard<std::mutex> lock(mutex);
        return bytes;
    }

    // WinHTTP's threads. HANDLE_CLOSING is the last call for a handle.
    static void CALLBACK statusChanged(HINTERNET, DWORD_PTR context, DWORD status, LPVOID information, DWORD length)
    {
        auto* held = reinterpret_cast<std::shared_ptr<AsyncRequest>*>(context);
        if (held == nullptr)
            return;
        const auto self = *held;
        if (status == WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING)
            delete held;
        std::lock_guard<std::mutex> lock(self->mutex);
        switch (status)
        {
            case WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE:
            case WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE:
                self->complete = true;
                break;
            case WINHTTP_CALLBACK_STATUS_DATA_AVAILABLE:
                self->bytes = *static_cast<const DWORD*>(information);
                self->complete = true;
                break;
            case WINHTTP_CALLBACK_STATUS_READ_COMPLETE:
                self->bytes = length;
                self->complete = true;
                break;
            case WINHTTP_CALLBACK_STATUS_REQUEST_ERROR:
                self->error = static_cast<const WINHTTP_ASYNC_RESULT*>(information)->dwError;
                self->complete = true;
                break;
            case WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING:
                self->closed = true;
                break;
            default:
                return;
        }
        self->changed.notify_all();
    }

    // Makes WinHTTP report to `state` until the handle is closed.
    static bool attach(HINTERNET handle, const std::shared_ptr<AsyncRequest>& state)
    {
        auto* held = new std::shared_ptr<AsyncRequest>(state);
        auto context = reinterpret_cast<DWORD_PTR>(held);
        if (WinHttpSetOption(handle, WINHTTP_OPTION_CONTEXT_VALUE, &context, sizeof(context))
            && WinHttpSetStatusCallback(handle, statusChanged,
                                        WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS | WINHTTP_CALLBACK_FLAG_HANDLES, 0)
                   != WINHTTP_INVALID_STATUS_CALLBACK)
        {
            state->context = context;
            return true;
        }
        delete held;
        return false;
    }

    DWORD_PTR context = 0;

private:
    std::mutex mutex;
    std::condition_variable changed;
    bool complete = false, stopped = false, closed = false;
    DWORD error = ERROR_SUCCESS;
    DWORD bytes = 0;
};

// Sends the request on `handle` and reads the reply.
void exchange(HINTERNET handle, AsyncRequest& state, const HttpRequest& request, HttpResponse& response)
{
    const auto deadline = Clock::now() + std::chrono::milliseconds(request.totalTimeoutMs);
    if (!state.run(deadline, [&]
        {
            return WinHttpSendRequest(handle, state.headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : state.headers.c_str(),
                                      static_cast<DWORD>(-1L), state.body.data(), static_cast<DWORD>(state.body.size()),
                                      static_cast<DWORD>(state.body.size()), state.context);
        })
        || !state.run(deadline, [&] { return WinHttpReceiveResponse(handle, nullptr); }))
    {
        response.timedOut = state.lastError() == ERROR_WINHTTP_TIMEOUT;
        return;
    }
    DWORD status = 0, size = sizeof(status);
    WinHttpQueryHeaders(handle, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                        &status, &size, WINHTTP_NO_HEADER_INDEX);
    response.transportOk = true;
    response.status = static_cast<int>(status);
    for (;;)
    {
        if (!state.run(deadline, [&] { return WinHttpQueryDataAvailable(handle, nullptr); }))
            break;
        const DWORD available = state.byteCount();
        if (available == 0)
            return;
        state.chunk.assign(available, '\0');
        if (!state.run(deadline, [&] { return WinHttpReadData(handle, state.chunk.data(), available, nullptr); }))
            break;
        const DWORD read = state.byteCount();
        if (read == 0)
            return;
        response.body.append(state.chunk.data(), read);
        if (response.body.size() > request.maxResponseBytes)
        {
            response.body.resize(request.maxResponseBytes);
            response.truncated = true;
            return;
        }
    }
    response.timedOut = state.lastError() == ERROR_WINHTTP_TIMEOUT;
}
} // namespace

HttpResponse httpRequest(const HttpRequest& request)
{
    HttpResponse response;
    CancelSignal* const signal = request.finishWhenClosing ? nullptr : currentCancelSignal();
    const auto cancelled = [signal] { return signal != nullptr && signal->cancelled(); };
    if (cancelled())
        return response;
    const auto url = widen(request.url);
    URL_COMPONENTS parts {};
    parts.dwStructSize = sizeof(parts);
    wchar_t host[256] {}, path[2048] {};
    parts.lpszHostName = host;
    parts.dwHostNameLength = 256;
    parts.lpszUrlPath = path;
    parts.dwUrlPathLength = 2048;
    wchar_t extra[2048] {};
    parts.lpszExtraInfo = extra;
    parts.dwExtraInfoLength = 2048;
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts))
        return response;

    HINTERNET session = WinHttpOpen(L"ChordEngine", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                    WINHTTP_NO_PROXY_BYPASS, WINHTTP_FLAG_ASYNC);
    if (session == nullptr)
        return response;
    WinHttpSetTimeouts(session, request.connectTimeoutMs, request.connectTimeoutMs, request.connectTimeoutMs,
                       request.totalTimeoutMs);
    HINTERNET connection = WinHttpConnect(session, host, parts.nPort, 0);
    const std::wstring target = std::wstring(path) + extra;
    HINTERNET handle = connection != nullptr
        ? WinHttpOpenRequest(connection, widen(request.method).c_str(), target.c_str(), nullptr, WINHTTP_NO_REFERER,
                             WINHTTP_DEFAULT_ACCEPT_TYPES, parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0)
        : nullptr;
    if (handle != nullptr)
    {
        DWORD policy = request.maxRedirects == 0 ? WINHTTP_OPTION_REDIRECT_POLICY_NEVER
                                                 : WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
        WinHttpSetOption(handle, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy));
        if (request.maxRedirects > 0)
        {
            DWORD maximum = static_cast<DWORD>(request.maxRedirects);
            WinHttpSetOption(handle, WINHTTP_OPTION_MAX_HTTP_AUTOMATIC_REDIRECTS, &maximum, sizeof(maximum));
        }
        const auto state = std::make_shared<AsyncRequest>();
        for (const auto& [name, value] : request.headers)
            state->headers += widen(name) + L": " + widen(value) + L"\r\n";
        state->body = request.body;
        const bool attached = AsyncRequest::attach(handle, state);
        if (attached)
        {
            const CancelSignal::Scope stopWaiting(signal, [state] { state->stop(); });
            exchange(handle, *state, request, response);
        }
        // Only this thread closes the handle, never during a call on it.
        WinHttpCloseHandle(handle);
        if (attached && !state->waitUntilClosed(1000))
            keepModuleLoaded(); // WinHTTP still has to call us
    }
    if (connection != nullptr)
        WinHttpCloseHandle(connection);
    WinHttpCloseHandle(session);
    // The DLL may be unloaded right after this job, while WinHTTP's thread is
    // on its way out of the last callback.
    if (const auto* job = currentCancelSignal(); job != nullptr && job->cancelled())
        keepModuleLoaded();
    return cancelled() ? HttpResponse {} : response;
}
} // namespace chordengine::platform
