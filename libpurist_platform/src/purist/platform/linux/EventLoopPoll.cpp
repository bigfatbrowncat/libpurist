#include "EventLoopPoll.h"

#include <purist/Platform.h>
#include <purist/exceptions.h>

#include <poll.h>

#include <cerrno>
#include <ctime>
#include <iostream>

namespace {
/* CLOCK_MONOTONIC ns — the [T-poll] timing instrumentation below. */
inline uint64_t mono_ns() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}
}

namespace purist {

void EventLoopPoll::run(const std::vector<std::shared_ptr<DeviceClassProvider>>& dcProviders) {

    /* [T-poll] trace state: per-iteration timings are aggregated and printed
     * every 1000 iterations; anomalies (a poll() that timed out with NO fd
     * ready, or a provider whose processFd/updateHardware blocked longer than
     * 5 ms) print immediately.  A timeout wake means the loop had nothing to
     * do for the whole timeout — if input lag lines up with those, the event
     * loop (not the render path) is starving the input. */
    uint64_t poll_sum_ns = 0, poll_max_ns = 0;
    uint32_t iter_n = 0, timeout_n = 0, slow_n = 0;

    while (!stopPending) {
        // Building the list of fds
        std::vector<EventHandle> fds;
        for (auto& dcp : dcProviders) {
            auto fds_p = dcp->getEventHandles();
            fds.insert(fds.end(), fds_p.begin(), fds_p.end());
        }

        // The poll timeout: the default (100ms), capped by every provider's
        // getPollTimeout() — a provider whose timers have to fire promptly
        // (e.g. the GTK4 display backend's frame pump) reports its own
        // maximum wait; a negative value means "no constraint".
        int timeout = 100;
        for (auto& dcp : dcProviders) {
            int t = dcp->getPollTimeout();
            if (t >= 0 && t < timeout)
                timeout = t;
        }

        // Polling
        const uint64_t t_poll_start = mono_ns();
        int ret = poll(fds.data(), fds.size(), timeout);
        const uint64_t poll_ns = mono_ns() - t_poll_start;
        if (ret < 0) {
            if (errno == EINTR)
                continue;
            throw errcode_exception(-errno, "Couldn't poll for events");
        }
        poll_sum_ns += poll_ns;
        if (poll_ns > poll_max_ns) poll_max_ns = poll_ns;
        iter_n++;
        if (ret == 0) {
            // The full timeout elapsed with NO fd ready.  Short ones are the
            // normal timer-driven wake (e.g. the GTK4 frame pump's 16 ms
            // source) and only count toward the aggregate; a LONG timeout
            // (>= 50 ms) means the loop had nothing to do for a long while —
            // on KMS that is a pipeline stall (no flip events AND no input),
            // and a key arriving right after such a wake waits for the NEXT
            // one.  Print those immediately.
            timeout_n++;
            if (timeout >= 50) {
                printf("[T-poll] TIMEOUT: poll(%d ms) returned with no fd ready (nfds=%zu)\n",
                       timeout, fds.size());
                fflush(stdout);
            }
        }

        // Processing every fd
        std::vector<EventHandle>::iterator fds_iter = fds.begin();
        unsigned provider_idx = 0;
        for (auto& dcp : dcProviders) {
            const uint64_t t0 = mono_ns();
            dcp->processFd(fds_iter);
            const uint64_t dur_ns = mono_ns() - t0;
            if (dur_ns > 5000000) {
                slow_n++;
                printf("[T-poll] SLOW processFd: %.2f ms (iteration %u, provider %u)\n",
                       (double)dur_ns / 1e6, iter_n, provider_idx);
                fflush(stdout);
            }
            provider_idx++;
        }
        
        // Updating the providers
        provider_idx = 0;
        for (auto& dcp : dcProviders) {
            const uint64_t t0 = mono_ns();
            dcp->updateHardware();
            const uint64_t dur_ns = mono_ns() - t0;
            if (dur_ns > 5000000) {
                slow_n++;
                printf("[T-poll] SLOW updateHardware: %.2f ms (iteration %u, provider %u)\n",
                       (double)dur_ns / 1e6, iter_n, provider_idx);
                fflush(stdout);
            }
            provider_idx++;
        }

        // A provider asking to quit (e.g. the window's close button) stops
        // the loop like stop() does.
        for (auto& dcp : dcProviders) {
            if (dcp->shouldQuit()) {
                stopPending = true;
                break;
            }
        }

        // Aggregate report every 1000 iterations.
        if (iter_n >= 1000) {
            printf("[T-poll] %u iters: poll avg %.2f max %.2f ms | timeouts %u | slow dispatches %u\n",
                   iter_n, (double)poll_sum_ns / 1e6 / iter_n,
                   (double)poll_max_ns / 1e6, timeout_n, slow_n);
            fflush(stdout);
            poll_sum_ns = poll_max_ns = 0;
            iter_n = timeout_n = slow_n = 0;
        }
    }

    std::cout << "platform runloop ends." << std::endl;
}

void EventLoopPoll::stop() {
    stopPending = true;
}

std::shared_ptr<EventLoop> createEventLoop() {
    return std::make_shared<EventLoopPoll>();
}

}