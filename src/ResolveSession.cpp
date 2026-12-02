#include "ResolveSession.h"
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char **environ;
namespace sp
{
namespace
{
double nowMs() { return juce::Time::getMillisecondCounterHiRes(); }
} // namespace
juce::File ResolveSession::defaultInterpreter()
{
    return juce::File("/Applications/DaVinci Resolve/DaVinci Resolve.app/Contents/Applications/ResolvePython");
}
juce::File ResolveSession::defaultScript()
{
    return juce::File::getSpecialLocation(juce::File::currentExecutableFile)
        .getParentDirectory()
        .getParentDirectory()
        .getChildFile("Resources/resolve-transfer.py");
}
ResolveSession::ResolveSession(juce::File i, juce::File s, int idle)
    : interpreter(std::move(i)), script(std::move(s)), idleMs(idle)
{
    this->idle = std::thread([this] { idleLoop(); });
}
ResolveSession::~ResolveSession()
{
    {
        std::lock_guard lock(mutex);
        closing = true;
        stopLocked();
    }
    changed.notify_all();
    if (idle.joinable())
        idle.join();
    for (auto &thread : readers) // Each child is gone, so every reader has reached EOF or will shortly.
        if (thread.joinable())
            thread.join();
}
bool ResolveSession::running() const
{
    std::lock_guard lock(mutex);
    return pid > 0;
}
void ResolveSession::stop()
{
    std::lock_guard lock(mutex);
    stopLocked();
    changed.notify_all();
}
void ResolveSession::stopLocked()
{
    if (toChild >= 0)
        ::close(toChild); // EOF ends the serve loop cleanly.
    toChild = -1;
    if (pid > 0)
    {
        const auto end = nowMs() + 1500;
        int status = 0;
        while (::waitpid(pid, &status, WNOHANG) == 0 && nowMs() < end)
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        if (::waitpid(pid, &status, WNOHANG) == 0)
        {
            ::kill(pid, SIGKILL);
            while (::waitpid(pid, &status, 0) < 0 && errno == EINTR)
            {
            }
        }
    }
    pid = -1;
    ++generation; // Orphans any in-flight responses; their waiters see the exit.
    responses.clear();
    abandoned.clear();
    exitReason = "Resolve bridge stopped";
}
bool ResolveSession::startLocked()
{
    if (pid > 0)
        return true;
    if (!interpreter.existsAsFile() || !script.existsAsFile())
    {
        exitReason = "Resolve Studio 21.1 or later with local scripting is required";
        return false;
    }
    int in[2], out[2];
    if (::pipe(in) != 0)
        return false;
    if (::pipe(out) != 0)
    {
        ::close(in[0]);
        ::close(in[1]);
        return false;
    }
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, in[0], STDIN_FILENO);
    posix_spawn_file_actions_adddup2(&actions, out[1], STDOUT_FILENO);
    for (int fd : {in[0], in[1], out[0], out[1]})
        posix_spawn_file_actions_addclose(&actions, fd);
    auto interpreterPath = interpreter.getFullPathName().toStdString();
    auto scriptPath = script.getFullPathName().toStdString();
    std::string unbuffered = "-u", serve = "--serve";
    char *argv[] = {interpreterPath.data(), unbuffered.data(), scriptPath.data(), serve.data(), nullptr};
    pid_t child = -1;
    const int rc = posix_spawn(&child, interpreterPath.c_str(), &actions, nullptr, argv, environ);
    posix_spawn_file_actions_destroy(&actions);
    ::close(in[0]);
    ::close(out[1]);
    if (rc != 0)
    {
        ::close(in[1]);
        ::close(out[0]);
        exitReason = "Cannot start Resolve Studio's local scripting process";
        return false;
    }
    ::fcntl(in[1], F_SETFD, FD_CLOEXEC);
    ::fcntl(out[0], F_SETFD, FD_CLOEXEC);
    ::fcntl(in[1], F_SETNOSIGPIPE, 1); // A vanished bridge surfaces as EPIPE, never a process-wide SIGPIPE.
    pid = child;
    toChild = in[1];
    ++generation;
    exitReason.clear();
    readers.emplace_back([this, fd = out[0], g = generation] { readerLoop(fd, g); });
    return true;
}
void ResolveSession::readerLoop(int fd, uint64_t g)
{
    std::string buffer;
    char chunk[8192];
    for (;;)
    {
        const auto n = ::read(fd, chunk, sizeof chunk);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            break;
        buffer.append(chunk, (size_t)n);
        size_t newline;
        while ((newline = buffer.find('\n')) != std::string::npos)
        {
            auto line = juce::String::fromUTF8(buffer.data(), (int)newline);
            buffer.erase(0, newline + 1);
            auto value = juce::JSON::parse(line);
            if (!value.isObject() || !value.hasProperty("id"))
                continue;
            std::lock_guard lock(mutex);
            const auto id = (uint64_t)(juce::int64)value["id"];
            if (g == generation && !abandoned.erase(id))
                responses[id] = value;
        }
        changed.notify_all();
    }
    ::close(fd);
    std::lock_guard lock(mutex);
    if (g == generation && pid > 0)
    {
        int status = 0;
        ::waitpid(pid, &status, WNOHANG);
        pid = -1;
        if (toChild >= 0)
            ::close(toChild);
        toChild = -1;
        ++generation;
        exitReason = "Resolve bridge exited";
    }
    changed.notify_all();
}
void ResolveSession::idleLoop()
{
    std::unique_lock lock(mutex);
    while (!closing)
    {
        changed.wait_for(lock, std::chrono::milliseconds(500));
        if (pid > 0 && responses.empty() && nowMs() - lastUse > idleMs)
            stopLocked();
    }
}
juce::var ResolveSession::request(juce::var value, int timeoutMs, const std::function<bool()> &cancelled)
{
    std::unique_lock lock(mutex);
    if (closing)
        throw std::runtime_error("Resolve bridge is closing");
    if (!startLocked())
        throw std::runtime_error(exitReason.toStdString());
    const auto id = nextId++;
    const auto g = generation;
    auto copy = value.isObject() ? value.clone() : juce::var(new juce::DynamicObject());
    copy.getDynamicObject()->setProperty("id", (juce::int64)id);
    auto line = juce::JSON::toString(copy, true).toStdString() + "\n";
    lastUse = nowMs();
    for (size_t written = 0; written < line.size();)
    {
        const auto n = ::write(toChild, line.data() + written, line.size() - written);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
        {
            stopLocked();
            throw std::runtime_error("Resolve bridge is not accepting requests");
        }
        written += (size_t)n;
    }
    const auto deadline = nowMs() + timeoutMs;
    for (;;)
    {
        if (auto found = responses.find(id); found != responses.end())
        {
            auto response = found->second;
            responses.erase(found);
            lastUse = nowMs();
            return response;
        }
        if (g != generation)
            throw std::runtime_error(exitReason.isEmpty() ? "Resolve bridge exited" : exitReason.toStdString());
        if (cancelled && cancelled())
        {
            abandoned.insert(id);
            throw std::runtime_error("Resolve request cancelled");
        }
        if (nowMs() >= deadline)
        {
            // The bridge may still be working; restart it so a late reply cannot be misattributed.
            stopLocked();
            throw std::runtime_error("Resolve did not respond in time");
        }
        changed.wait_for(lock, std::chrono::milliseconds(20));
    }
}
} // namespace sp
