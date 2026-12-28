/*
 * modeset - DRM Double-Buffered VSync'ed Modesetting Example
 *
 * Written 2012 by David Rheinsberg <david.rheinsberg@gmail.com>
 * Dedicated to the Public Domain.
 */

/*
 * DRM Double-Buffered VSync'ed Modesetting Howto
 * This example extends modeset-double-buffered.c and introduces page-flips
 * synced with vertical-blanks (vsync'ed). A vertical-blank is the time-period
 * when a display-controller pauses from scanning out the framebuffer. After the
 * vertical-blank is over, the framebuffer is again scanned out line by line and
 * followed again by a vertical-blank.
 *
 * Vertical-blanks are important when changing a framebuffer. We already
 * introduced double-buffering, so this example shows how we can flip the
 * buffers during a vertical blank and _not_ during the scanout period.
 *
 * This example assumes that you are familiar with modeset-double-buffered. Only
 * the differences between both files are highlighted here.
 */

#include "Card.h"
#include "Displays.h"
#include "DisplayImpl.h"
#include "EGLRenderContext.h"
#include "ModeResources.h"
#include <purist/exceptions.h>
#include <purist/graphics/VisualProvider.h>
#ifdef PURIST_GRAPHICS_GTK4
#include "GTK4DisplayBackend.h"
#endif
#include <algorithm>
#include <cassert>
#include <cstring>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <unistd.h>
#include <fcntl.h>

#include <drm.h>
#include <xf86drm.h>

#include <vector>
#include <iostream>
#include <ctime>

namespace {
/* CLOCK_MONOTONIC ns — the [T-drm] timing instrumentation below. */
inline uint64_t mono_ns() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

/* Reads a small sysfs file and trims surrounding whitespace. Returns false
 * when the file does not exist or cannot be read. */
bool readSysfsValue(const fs::path& path, std::string& value) {
    std::ifstream file(path);
    if (!file)
        return false;
    std::string line;
    if (!std::getline(file, line))
        return false;
    const auto first = line.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
        value.clear();
        return true;
    }
    const auto last = line.find_last_not_of(" \t\r\n");
    value = line.substr(first, last - first + 1);
    return true;
}

/*
 * Chooses the DRM card(s) the BareKMSDRM backend tries, in order (the GPU
 * choosing algorithm):
 *   1. If there is only one /dev/dri/cardN — try it.
 *   2. If there are several and one of them has "1" in
 *      /sys/class/drm/cardN/device/boot_vga (the card the firmware used as
 *      the boot VGA device, typically the one with the connected displays)
 *      — try ONLY that card; never fall back to another GPU.
 *   3. If no boot_vga=1 card exists — try the cards in order (card0,
 *      card1, ...), the first working one wins, as before.
 * The reasoning and the final choice are logged.
 */
std::vector<fs::path> chooseGPU(const std::vector<fs::path>& cards) {
    if (cards.empty())
        throw std::runtime_error("No DRI cards found under /dev/dri");

    if (cards.size() == 1) {
        std::cout << "[gpu] Only one DRI card (" << cards[0].filename().string()
                  << ") — using it." << std::endl;
        return cards;
    }

    std::cout << "[gpu] " << cards.size() << " DRI cards found: ";
    for (size_t i = 0; i < cards.size(); i++)
        std::cout << (i > 0 ? ", " : "") << cards[i].filename().string();
    std::cout << std::endl;

    // The boot VGA device: /sys/class/drm/cardN/device/boot_vga == "1".
    for (const auto& card : cards) {
        const std::string name = card.filename().string();
        std::string value;
        if (!readSysfsValue(fs::path("/sys/class/drm") / name / "device" / "boot_vga", value)) {
            std::cout << "[gpu] " << name << ": no boot_vga sysfs entry — skipped." << std::endl;
            continue;
        }
        if (value == "1") {
            std::cout << "[gpu] " << name << " is the boot VGA device (boot_vga=1)"
                      << " — using it, without falling back to other GPUs." << std::endl;
            return { card };
        }
        std::cout << "[gpu] " << name << ": boot_vga=" << value << " — not the boot VGA device." << std::endl;
    }

    // No boot VGA device: try the cards in order, card0 first.
    std::cout << "[gpu] No boot VGA device — trying the cards in order:";
    for (const auto& card : cards)
        std::cout << " " << card.filename().string();
    std::cout << std::endl;
    return cards;
}
}

namespace purist::graphics {

std::unique_ptr<graphics::Card> Card::probeCard(std::shared_ptr<graphics::DisplayContentsHandler> contents, GraphicsBackend backend) {
    // Probing dri cards: enumerate every /dev/dri/cardN, sorted so the
    // candidate order is deterministic (directory_iterator's order is not).
    const fs::path dri_path = "/dev/dri";
    std::vector<fs::path> cards;
    for (const auto & entry : fs::directory_iterator(dri_path)) {
        const fs::path path = entry.path();
        if (path.filename().string().rfind("card", 0) == 0)
            cards.push_back(path);
    }
    std::sort(cards.begin(), cards.end());
    if (cards.empty()) {
        throw std::runtime_error("Can't find a card supporting DRM.");
    }

    // The GPU choosing algorithm (chooseGPU) decides which cards to try and
    // in which order; its reasoning and final choice are logged there. When
    // a boot VGA device was found, the list holds exactly that one card — no
    // fallback to another GPU. Otherwise it holds every card in order and
    // the first working one wins, as before.
    const std::vector<fs::path> try_order = chooseGPU(cards);

    std::unique_ptr<graphics::Card> card;
    fs::path card_path;
    for (const auto& candidate : try_order) {
        card_path = candidate;
        try {
            card = std::make_unique<graphics::Card>(card_path, backend);
            card->initialize(contents);
        } catch (const errcode_exception& ex) {
            if (ex.errcode == EOPNOTSUPP) {
                std::cout << "DRM not supported at " << card_path << std::endl;
            } else {
                std::cout << "DRM can not be initialized at " << card_path << ": " << ex.what() << std::endl;
            }
            card = nullptr;
            continue;
        }
        break; // Success
    }
    if (card == nullptr) {
        throw std::runtime_error("Can't find a card supporting DRM.");
    }
    std::cout << "Using videocard device: " << card_path << std::endl;
    return card;
}

Card::Card(const fs::path& node, GraphicsBackend backend) 
	: displays(std::make_shared<Displays>(*this, backend)), 
	  fd(-1), backend(backend), node(node) { }


void Card::initialize(std::shared_ptr<DisplayContentsHandler> contents)
{
	int ret;
	uint64_t has_dumb;

	// Opening the GPU file
    
	// O_NONBLOCK here is kinda experimental. 
	// Maybe it fixes ioctl lags, maybe not.
  	int fd = open(node.c_str(), O_RDWR | O_CLOEXEC | O_NONBLOCK);
	if (fd < 0) {
		ret = -errno;
		throw errcode_exception(ret, "cannot open '" + std::string(node) + "'");
	}

	*const_cast<int*>(&this->fd) = fd;
	
	// Probing for DRM
	ModeResources resProbe(*this);

	// Initializing GBM
	if (backend == GraphicsBackend::GLES2) {
		gbmDevice = gbm_create_device(fd);
		if (gbmDevice == nullptr) {
			throw errcode_exception(-errno, "drm device '" + std::string(node) + "' does not support libgbm");
		}
	} else {
		// Configuring dumb buffers ability
		if (drmGetCap(fd, DRM_CAP_DUMB_BUFFER, &has_dumb) < 0 || !has_dumb) {
			close(fd);
			throw errcode_exception(-EOPNOTSUPP, "drm device '" + std::string(node) + "' does not support dumb buffers");
		}
	}

	if (backend == GraphicsBackend::GLES2) {
		renderContext = std::make_shared<EGLRenderContext>();
		renderContext->init(gbmDevice);
	}

	displays->setDisplayContents(contents);

	/* prepare all connectors and CRTCs */
	ret = displays->updateHardwareConfiguration();
	if (ret) {
		throw errcode_exception(ret, "modeset::prepare failed");
	}
	
	displays->addNewlyConnectedToDrawingLoop();

}




/*
 * modeset_cleanup() stays mostly the same. However, before resetting a CRTC to
 * its previous state, we wait for any outstanding page-flip to complete. This
 * isn't strictly neccessary, however, some DRM drivers are known to be buggy if
 * we call drmModeSetCrtc() if there is a pending page-flip.
 * Furthermore, we don't want any pending page-flips when our application exist.
 * Because another application might pick up the DRM device and try to schedule
 * their own page-flips which might then fail as long as our page-flip is
 * pending.
 * So lets be safe here and simply wait for any page-flips to complete. This is
 * a blocking operation, but it's mostly just <16ms so we can ignore that.
 */
Card::~Card() {
	displays = nullptr;

	// Destroying the EGL display/config/context (the EGLRenderContext
	// destructor does the EGL teardown, like the old inline code did).
	// This must happen before the GBM device and the card fd are destroyed.
	renderContext = nullptr;

	if (gbmDevice != nullptr) {
		gbm_device_destroy(gbmDevice);
		std::cout << "gbm_device_destroy() done" << std::endl;
	}

    // Closing the video card file
	close(fd);
}





/*
 * modeset_draw() changes heavily from all previous examples. The rendering has
 * moved into another helper modeset_draw_dev() below, but modeset_draw() is now
 * responsible of controlling when we have to redraw the outputs.
 *
 * So what we do: first redraw all outputs. We initialize the r/g/b/_up
 * variables of each output first, although, you can safely ignore these.
 * They're solely used to compute the next color. Then we call
 * modeset_draw_dev() for each output. This function _always_ redraws the output
 * and schedules a buffer-swap/flip for the next vertical-blank.
 * We now have to wait for each vertical-blank to happen so we can draw the next
 * frame. If a vblank happens, we simply call modeset_draw_dev() again and wait
 * for the next vblank.
 *
 * Note: Different monitors can have different refresh-rates. That means, a
 * vblank event is always assigned to a CRTC. Hence, we get different vblank
 * events for each CRTC/modeset_dev that we use. This also means, that our
 * framerate-controlled color-morphing is different on each monitor. If you want
 * exactly the same frame on all monitors, we would have to share the
 * color-values between all devices. However, for simplicity reasons, we don't
 * do this here.
 *
 * So the last piece missing is how we get vblank events. libdrm provides
 * drmWaitVBlank(), however, we aren't interested in _all_ vblanks, but only in
 * the vblanks for our page-flips. We could use drmWaitVBlank() but there is a
 * more convenient way: drmModePageFlip()
 * drmModePageFlip() schedules a buffer-flip for the next vblank and then
 * notifies us about it. It takes a CRTC-id, fb-id and an arbitrary
 * data-pointer and then schedules the page-flip. This is fully asynchronous and
 * returns immediately.
 * When the page-flip happens, the DRM-fd will become readable and we can call
 * drmHandleEvent(). This will read all vblank/page-flip events and call our
 * modeset_page_flip_event() callback with the data-pointer that we passed to
 * drmModePageFlip(). We simply call modeset_draw_dev() then so the next frame
 * is rendered..
 *
 *
 * So modeset_draw() is reponsible of waiting for the page-flip/vblank events
 * for _all_ currently used output devices and schedule a redraw for them. We
 * could easily do this in a while (1) { drmHandleEvent() } loop, however, this
 * example shows how you can use the DRM-fd to integrate this into your own
 * main-loop. If you aren't familiar with select(), poll() or epoll, please read
 * it up somewhere else. There is plenty of documentation elsewhere on the
 * internet.
 *
 * So what we do is adding the DRM-fd and the keyboard-input-fd (more precisely:
 * the stdin FD) to a select-set and then we wait on this set. If the DRM-fd is
 * readable, we call drmHandleEvents() to handle the page-flip events. If the
 * input-fd is readable, we exit. So on any keyboard input we exit this loop
 * (you need to press RETURN after each keyboard input to make this work).
 */

void Card::processFd(std::vector<EventHandle>::iterator& fds_iter)
{
	drmEventContext ev;

	/* init variables */
	time_t start;
	srand(time(&start));
	//FD_ZERO(&fds);
	//memset(&v, 0, sizeof(v));
	memset(&ev, 0, sizeof(ev));
	/* Set this to only the latest version you support. Version 2
	 * introduced the page_flip_handler, so we use that. */
	ev.version = 2;
	ev.page_flip_handler = DisplayImpl::modeset_page_flip_event; //  unsigned int frame, unsigned int sec, unsigned int usec, void *data


	// We update the displays list each 100 event readings. That has to be frequent enough
	int redraws_between_updates = 100;

    if (fds_iter->fd != fd) throw errcode_exception(-1, "The fd is not the videocard's fd");

    if (fds_iter->revents != 0) {
        /* [T-drm] trace: drmHandleEvent dispatches every pending DRM event
         * (page-flip completions -> DisplayImpl::draw -> render -> next
         * flip).  A call handling MANY events at once means flip events are
         * batching up (the "events accumulate" workaround in draw()), and a
         * SLOW call means the render itself blocked the loop. */
        const uint64_t t0 = mono_ns();
        const int nev = drmHandleEvent(fd, &ev);
        const double dur_ms = (double)(mono_ns() - t0) / 1e6;
        if (nev > 1 || dur_ms > 5.0) {
            printf("[T-drm] drmHandleEvent: %d event(s) in %.2f ms\n", nev, dur_ms);
            fflush(stdout);
        }
    }

	fds_iter++;
}

// void Card::runDrawingLoop()
// {
// 	int ret;
// 	fd_set fds;
// 	time_t start, cur;
// 	struct timeval v;
// 	drmEventContext ev;

// 	if (enableOpenGL) {
// 		initGL();
// 	}

// 	/* init variables */
// 	srand(time(&start));
// 	FD_ZERO(&fds);
// 	memset(&v, 0, sizeof(v));
// 	memset(&ev, 0, sizeof(ev));
// 	/* Set this to only the latest version you support. Version 2
// 	 * introduced the page_flip_handler, so we use that. */
// 	ev.version = 2;
// 	ev.page_flip_handler = DisplayImpl::modeset_page_flip_event; //  unsigned int frame, unsigned int sec, unsigned int usec, void *data

// 	//displays->createContentsForAll();

// 	/* prepare all connectors and CRTCs */
// 	ret = displays->updateHardwareConfiguration();
// 	if (ret) {
// 		throw errcode_exception(ret, "modeset::prepare failed");
// 	}
	
// 	displays->addNewlyConnectedToDrawingLoop();

// 	// We update the displays list each 100 event readings. That has to be frequent enough
// 	int counter = 0, redraws_between_updates = 100;

// 	int seconds = 600;
// 	/* wait 5s for VBLANK or input events */
// 	while (time(&cur) < start + seconds) {
// 		FD_SET(0, &fds);
// 		FD_SET(fd, &fds);
// 		v.tv_sec = start + seconds - cur;

// 		ret = select(fd + 1, &fds, NULL, NULL, &v);
// 		if (ret < 0) {
// 			fprintf(stderr, "select() failed with %d: %m\n", errno);
// 			break;
// 		} else if (FD_ISSET(0, &fds)) {
// 			fprintf(stderr, "exit due to user-input\n");
// 			break;
// 		} else if (FD_ISSET(fd, &fds)) {
// 			// process
// 		}
// 	}
// }

// void Card::setDisplayContentsFactory(std::shared_ptr<DisplayContentsFactory> factory) {
// 	displays->setDisplayContentsFactory(factory);
// }


/*
 * This example shows how to make the kernel handle page-flips and how to wait
 * for them in user-space. The select() example here should show you how you can
 * integrate these loops into your own applications without the need for a
 * separate modesetting thread.
 *
 * However, please note that vsync'ed double-buffering doesn't solve all
 * problems. Imagine that you cannot render a frame fast enough to satisfy all
 * vertical-blanks. In this situation, you don't want to wait after scheduling a
 * page-flip until the vblank happens to draw the next frame. A solution for
 * this is triple-buffering. It should be farily easy to extend this example to
 * use triple-buffering, but feel free to contact me if you have any questions
 * about it.
 * Also note that the DRM kernel API is quite limited if you want to reschedule
 * page-flips that haven't happened, yet. You cannot call drmModePageFlip()
 * twice in a single scanout-period. The behavior of drmModeSetCrtc() while a
 * page-flip is pending might also be unexpected.
 * Unfortunately, there is no ultimate solution to all modesetting problems.
 * This example shows the tools to do vsync'ed page-flips, however, it depends
 * on your use-case how you have to implement it.
 *
 * If you want more code, I can recommend reading the source-code of:
 *  - plymouth (which uses dumb-buffers like this example; very easy to understand)
 *  - kmscon (which uses libuterm to do this)
 *  - wayland (very sophisticated DRM renderer; hard to understand fully as it
 *             uses more complicated techniques like DRM planes)
 *  - xserver (very hard to understand as it is split across many files/projects)
 *
 * Any feedback is welcome. Feel free to use this code freely for your own
 * documentation or projects.
 *
 *  - Hosted on http://github.com/dvdhrm/docs
 *  - Written by David Rheinsberg <david.rheinsberg@gmail.com>
 */

void Card::updateHardware() {
	if (card_poll_counter % redraws_between_updates == 0) {
		int ret = displays->updateHardwareConfiguration();
		if (ret) {
			throw errcode_exception(ret, "Displays::updateHardwareConfiguration() failed");
		}
		displays->addNewlyConnectedToDrawingLoop();
		card_poll_counter = 0;
	}

	card_poll_counter ++;
}

std::vector<std::shared_ptr<Display>> Card::getDisplays() const {
	return displays->getDisplays();
}

std::shared_ptr<DeviceClassProvider> createVisualProvider(std::shared_ptr<DisplayContentsHandler> displayContentsHandler, GraphicsBackend backend, DisplayPlatform platform, std::shared_ptr<purist::input::KeyboardHandler> keyboardHandler) {
	if (platform == DisplayPlatform::WindowWin32 || platform == DisplayPlatform::WindowCocoa) {
		// The WindowWin32 display platform isn't implemented on Linux yet; the WindowCocoa display platform isn't implemented on Linux yet.
		throw std::logic_error("The WindowWin32 and WindowCocoa display platforms aren't implemented on Linux yet");
	}
	if (platform == DisplayPlatform::WindowGTK4) {
#ifdef PURIST_GRAPHICS_GTK4
		if (backend == GraphicsBackend::Vulkan)
			return std::make_shared<GTK4DisplayBackend>(displayContentsHandler, keyboardHandler);
		// The WindowGTK4 display platform presents the Vulkan Skia overlay's
		// dma-buf through the window's GL area; Raster on GTK4 is deferred.
		throw std::logic_error("The WindowGTK4 display platform only supports the Vulkan graphics backend");
#else
		throw std::logic_error("The WindowGTK4 display backend isn't available in this build");
#endif
	}
	// BareKMSDRM:
	if (backend != GraphicsBackend::Raster && backend != GraphicsBackend::GLES2) {
		// D3D11 isn't implemented on Linux yet; Metal isn't implemented on Linux yet.
		throw std::logic_error("D3D11 and Metal graphics backends aren't implemented on Linux yet");
	}
	return Card::probeCard(displayContentsHandler, backend);
}

}

