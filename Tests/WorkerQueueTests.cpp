// The background worker and a server that accepts a request but never answers
// (a network that is connected but dead): destroying the queue - closing the
// editor, removing an instance - must not wait for it (0.6.2).
#ifdef _WIN32
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <winsock2.h>
 #include <ws2tcpip.h>
 #pragma comment(lib, "ws2_32.lib")
#else
 #include <arpa/inet.h>
 #include <dlfcn.h>
 #include <netinet/in.h>
 #include <sys/file.h>
 #include <sys/socket.h>
 #include <unistd.h>
#endif

#include "Platform/Platform.h"
#include "TestSupport.h"

#include <atomic>
#include <cerrno>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
// Takes the place of the system's flock() in this program, to act as a disk
// without file locks.
static int flockError = 0;
extern "C" int flock(int descriptor, int operation)
{
    if (flockError != 0)
    {
        errno = flockError;
        return -1;
    }
    using Flock = int (*)(int, int);
    static const auto system = reinterpret_cast<Flock>(::dlsym(RTLD_NEXT, "flock"));
    return system(descriptor, operation);
}
#endif

namespace
{
using chordengine::test::require;
using namespace chordengine::platform;

#ifdef _WIN32
using Socket = SOCKET;
void closeSocket(Socket socket) { closesocket(socket); }
#else
using Socket = int;
void closeSocket(Socket socket) { ::close(socket); }
#endif

// Listens on 127.0.0.1. Connections are taken by the system's backlog; none
// is answered unless answerOne() is called.
struct SilentServer
{
    Socket listener;
    int port = 0;

    SilentServer()
    {
        listener = ::socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in address {};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        socklen_t length = sizeof(address);
        require(::bind(listener, reinterpret_cast<sockaddr*>(&address), length) == 0 && ::listen(listener, 32) == 0
                    && ::getsockname(listener, reinterpret_cast<sockaddr*>(&address), &length) == 0,
                "the test server listens");
        port = ntohs(address.sin_port);
    }
    ~SilentServer() { closeSocket(listener); }

    void answerOne() const
    {
        const Socket client = ::accept(listener, nullptr, nullptr);
        char buffer[4096];
        ::recv(client, buffer, sizeof(buffer), 0);
        const std::string reply = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok";
        ::send(client, reply.data(), static_cast<int>(reply.size()), 0);
        closeSocket(client);
    }

    HttpRequest request() const
    {
        HttpRequest request;
        request.url = "http://127.0.0.1:" + std::to_string(port) + "/";
        return request;
    }
};

template <typename Condition>
void waitFor(Condition condition, const char* what)
{
    const auto until = millisecondCounterHiRes() + 5000.0;
    while (!condition() && millisecondCounterHiRes() < until)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    require(condition(), what);
}

struct Job
{
    std::atomic<bool> started { false };
    std::atomic<bool> ended { false };
    HttpResponse response;
};

std::shared_ptr<Job> postRequest(WorkerQueue& queue, const HttpRequest& request)
{
    auto job = std::make_shared<Job>();
    queue.post([job, request]
    {
        job->started = true;
        job->response = httpRequest(request);
        job->ended = true;
    });
    return job;
}
} // namespace

int main()
{
#ifdef _WIN32
    WSADATA data {};
    WSAStartup(MAKEWORD(2, 2), &data);
#endif
    const SilentServer server;

    // 1. A server that answers: the request is not disturbed.
    {
        WorkerQueue queue;
        std::thread answer([&server] { server.answerOne(); });
        const auto job = postRequest(queue, server.request());
        waitFor([&job] { return job->ended.load(); }, "an answered request ends");
        answer.join();
        require(job->response.transportOk && job->response.status == 200 && job->response.body == "ok",
                "an answered request has its reply");
    }

    // 2. Five instances with a request that is never answered: closing them is
    // quick, and no job runs on afterwards.
    {
        std::vector<std::unique_ptr<WorkerQueue>> queues;
        std::vector<std::shared_ptr<Job>> jobs;
        for (int index = 0; index < 5; ++index)
        {
            queues.push_back(std::make_unique<WorkerQueue>());
            jobs.push_back(postRequest(*queues.back(), server.request()));
        }
        const auto dropped = postRequest(*queues.front(), server.request());
        for (const auto& job : jobs)
            waitFor([&job] { return job->started.load(); }, "the request runs");
        std::this_thread::sleep_for(std::chrono::milliseconds(200)); // inside the blocking call
        const auto before = millisecondCounterHiRes();
        queues.clear();
        const auto elapsed = millisecondCounterHiRes() - before;
        std::cout << "closing 5 queues with stalled requests: " << elapsed << " ms\n";
        require(elapsed < 1000.0, "closing does not wait for a dead network (5 x 3 s before)");
        for (const auto& job : jobs)
            require(job->ended.load() && !job->response.transportOk, "the stopped job has ended, without a reply");
        require(!dropped->started.load(), "a waiting job is dropped");
    }

    // 3. Closing right when the request starts, over and over.
    for (int round = 0; round < 40; ++round)
    {
        auto queue = std::make_unique<WorkerQueue>();
        const auto job = postRequest(*queue, server.request());
        std::this_thread::sleep_for(std::chrono::microseconds(round * 50));
        const auto before = millisecondCounterHiRes();
        queue.reset();
        require(millisecondCounterHiRes() - before < 1000.0, "closing at any moment is quick");
        require(job->started.load() == job->ended.load(), "no job is left running");
    }

    // 4. A sign-out still reaches the server: closing waits for it.
    {
        const SilentServer slow;
        auto queue = std::make_unique<WorkerQueue>();
        auto request = slow.request();
        request.finishWhenClosing = true;
        const auto job = postRequest(*queue, request);
        waitFor([&job] { return job->started.load(); }, "the sign-out runs");
        std::thread answer([&slow]
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            slow.answerOne();
        });
        queue.reset();
        answer.join();
        require(job->ended.load() && job->response.status == 200, "a request marked finishWhenClosing completes");
    }

    // 5. The pause before a retry ends with the queue.
    {
        auto queue = std::make_unique<WorkerQueue>();
        std::atomic<bool> started { false }, completed { true };
        queue->post([&]
        {
            started = true;
            completed = pauseJob(2500);
        });
        waitFor([&started] { return started.load(); }, "the pause runs");
        const auto before = millisecondCounterHiRes();
        queue.reset();
        require(millisecondCounterHiRes() - before < 1000.0 && !completed.load(), "a pause ends when closing");
        require(pauseJob(1), "outside a job a pause is a plain wait");
    }

    // 6. The lock beside a shared file: a held one is waited for a moment, and
    // a disk without file locks costs no time at all.
    {
        const auto file = temporaryDirectory() / ("ChordEngineLockTest-" + randomHex(8));
        const auto timeToLock = [&file]
        {
            const auto before = millisecondCounterHiRes();
            const FileLock lock(file);
            return millisecondCounterHiRes() - before;
        };
        {
            const FileLock held(file);
            require(timeToLock() >= FileLock::maximumWaitMs * 0.9, "a held lock is waited for");
        }
        require(timeToLock() < FileLock::maximumWaitMs * 0.5, "a free lock is taken at once");
#ifndef _WIN32
        flockError = ENOTSUP;
        require(timeToLock() < FileLock::maximumWaitMs * 0.5, "a disk without file locks is not waited for");
        flockError = 0;
#endif
        auto lockFile = file;
        lockFile += ".lock";
        std::error_code error;
        std::filesystem::remove(lockFile, error);
    }

    std::cout << "ChordEngineWorkerQueueTests: all passed\n";
    return EXIT_SUCCESS;
}
