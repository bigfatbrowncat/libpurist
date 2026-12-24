#pragma once

/*
 * A platform-neutral event handle for DeviceClassProvider.
 *
 * On Unix this is a pollfd, so the event loop can poll() the handles of all
 * providers. On Win32 the event loop will pump window messages, so the handle
 * will become a native waitable/message handle. On macOS the event loop will
 * run the application run loop, where windows and keyboards are not file
 * descriptors, so the handle type will change there too.
 */
#if defined(_WIN32)

namespace purist {

// Win32 event handle isn't implemented yet; a placeholder until the Win32
// event loop (message pump) is implemented.
using EventHandle = void*;

}

#else

#include <poll.h>

namespace purist {

using EventHandle = ::pollfd;

}

#endif