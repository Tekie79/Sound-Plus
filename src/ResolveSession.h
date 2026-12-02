#pragma once
#include <juce_core/juce_core.h>
#include <atomic>
#include <condition_variable>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <vector>
namespace sp
{
// M10.1: persistent Resolve bridge session. One ResolvePython process runs
// `resolve-transfer.py --serve`; each request is one JSON line with an id and each response one line
// carrying the same id. The process starts on first use, stops after `idleMs` without requests, and is
// restarted transparently after an exit. Never call request() from the audio thread; it blocks until
// the response, the timeout or cancellation.
class ResolveSession
{
  public:
    // `interpreter` is ResolvePython in production; tests pass a fake interpreter/script pair.
    ResolveSession(juce::File interpreter, juce::File script, int idleMs = 60000);
    ~ResolveSession();
    ResolveSession(const ResolveSession &) = delete;
    ResolveSession &operator=(const ResolveSession &) = delete;

    // Sends `request` (an object; "id" is assigned here) and returns the response object. Throws on
    // timeout, cancellation, bridge exit or a malformed response. A timed-out *mutation* must be
    // treated as "inspect before retry" by the caller; the session never resends a request.
    juce::var request(juce::var request, int timeoutMs, const std::function<bool()> &cancelled = {});
    bool running() const;
    void stop();
    static juce::File defaultInterpreter();
    static juce::File defaultScript();

  private:
    bool startLocked();
    void stopLocked();
    void readerLoop(int fd, uint64_t generation);
    void idleLoop();
    juce::File interpreter, script;
    const int idleMs;
    mutable std::mutex mutex;
    std::condition_variable changed;
    pid_t pid = -1;
    int toChild = -1;
    uint64_t generation = 0, nextId = 1;
    std::map<uint64_t, juce::var> responses;
    std::set<uint64_t> abandoned; // Cancelled ids: their late replies are dropped on arrival.
    juce::String exitReason;
    double lastUse = 0;
    bool closing = false;
    std::thread idle;
    std::vector<std::thread> readers; // Joined in the destructor; each ends at its pipe's EOF.
};
} // namespace sp
