#include "Displays.h"
#include "DisplayImpl.h"
#include "ModeResources.h"
#include "ModeConnector.h"

#include <purist/exceptions.h>

#include <xf86drm.h>

#include <stdexcept>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <ctime>

namespace {
/* CLOCK_MONOTONIC ns — the [T-disp] timing instrumentation below. */
inline uint64_t mono_ns() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}
}

namespace purist::graphics {

void Displays::addNewlyConnectedToDrawingLoop() {
	/* redraw all outputs */
	for (auto& iter : *this) {
		iter->updateInDrawingLoop();
	}
}

Displays::iterator Displays::findDisplayOnConnector(uint32_t connector_id) {
	// Looking for the display on this connector
	for (auto iter = this->begin(); iter != this->end(); iter++) {
		if (iter->get()->getNativeId() == connector_id) {
			return iter;
		}
	}
	return end();	// Hasn't find any
}

Displays::iterator Displays::findDisplayOnConnector(const ModeConnector& conn) {
	return findDisplayOnConnector(conn.connector->connector_id);
}

/*
 * Cheap connector-status check for a connector that already hosts an active
 * display.  The regular drmModeGetConnector() protocol calls the ioctl twice;
 * the first call has count_modes == 0, which makes the kernel run
 * connector->funcs->fill_modes().  For an HDMI connector that re-reads the
 * EDID over the DDC I2C bus (tens of milliseconds; dw-hdmi even retries the
 * read with a 100 ms sleep on failure).  updateHardwareConfiguration() polls
 * every ~100 frames, so that re-read would become a periodic multi-ms stall
 * of the whole rendering loop (both displays freeze during it).
 *
 * Passing a non-zero count_modes together with a buffer makes
 * drm_mode_getconnector() skip fill_modes() entirely while still returning
 * the connection status -- exactly what the second call of the normal
 * two-call protocol does.  If the connector exposes more modes than
 * MAX_MODES, the kernel simply skips the mode copy (not an error); all we
 * need is the status.
 */
static bool connectorStillConnected(const Card& card, uint32_t connector_id) {
	enum { MAX_MODES = 32 };
	drmModeModeInfo modes[MAX_MODES];
	struct drm_mode_get_connector req;

	memset(&req, 0, sizeof(req));
	req.connector_id = connector_id;
	req.count_modes = MAX_MODES;
	req.modes_ptr = (uint64_t)(uintptr_t)modes;

	if (drmIoctl(card.fd, DRM_IOCTL_MODE_GETCONNECTOR, &req))
		return true;	// On error assume still connected; the next full probe handles it properly.

	return req.connection == DRM_MODE_CONNECTED;
}

std::shared_ptr<DisplayImpl> Displays::findDisplayConnectedToCrtc(uint32_t crtc_id) const {
	for (auto& disp : *this) {
		if (disp->getCrtcId() == crtc_id) {
			return disp;
		}
	}
	return nullptr;
}

int Displays::updateHardwareConfiguration()
{
	// [T-disp] trace: ModeResources (drmModeGetResources) plus every full
	// connector probe.  A full probe calls drmModeGetConnector(), whose first
	// ioctl runs the kernel's fill_modes() — an EDID/DDC read for HDMI/DP,
	// several ms per DISCONNECTED connector on some drivers.  In steady state
	// this function must be all fast-path skips (~0 ms); any full probe
	// showing up every cycle is a stall of the rendering loop.
	const uint64_t t_res0 = mono_ns();
	ModeResources modeRes(card);
	const double res_ms = (double)(mono_ns() - t_res0) / 1e6;
	//auto resources = modeRes.resources;

	/* iterate all connectors */
	assert(modeRes.getCountConnectors() >= 0);
	unsigned active_skips = 0, disconnected_skips = 0, full_probes = 0;
	for (unsigned int i = 0; i < (unsigned int)modeRes.getCountConnectors(); ++i) {
		uint32_t cid = modeRes.getConnectorId(i);
		auto display_iter = findDisplayOnConnector(cid);

		/*
		 * Fast path: this connector already hosts an active display.
		 * The full probe below calls drmModeGetConnector(), which re-runs
		 * fill_modes() -- for HDMI that re-reads the EDID over the DDC
		 * I2C bus (see connectorStillConnected()).  An active display
		 * only needs a "is the cable still in?" check from the poll, so
		 * use the status-only ioctl and skip the connector entirely.  If
		 * the cable is gone, fall through to the full probe, which tears
		 * the display down (-ENXIO).
		 */
		if (display_iter != end() && (*display_iter)->isActive()
				&& connectorStillConnected(card, cid)) {
			active_skips++;
			continue;
		}

		/*
		 * Fast path for connectors WITHOUT a display: if the cable is out
		 * there is nothing to set up, so skip the full probe below.  It
		 * would run fill_modes() — an EDID/DDC read on some drivers for a
		 * disconnected port — and this loop runs every ~100 polls, so five
		 * disconnected connectors cost a steady ~8 ms stall per cycle
		 * (measured).  A hotplugged cable flips the status to connected and
		 * the next cycle's full probe creates the display.
		 */
		if (display_iter == end() && !connectorStillConnected(card, cid)) {
			disconnected_skips++;
			continue;
		}

		/* get information for each connector */
		full_probes++;
		const uint64_t t_probe0 = mono_ns();
		try {
			ModeConnector modeConnector(card, modeRes, i);
			//auto connector = modeConnector.connector;

			std::shared_ptr<DisplayImpl> display = nullptr;
			bool new_display_connected = false;
			
			if (display_iter != end()) {
				// Display found
				display = *display_iter;
			} else {
				// create a new display
				display = std::make_shared<DisplayImpl>(card, *this, cid, backend);
				display->setContentsHandler(displayContents);
				new_display_connected = true;
			}

			/* call helper function to prepare this connector */
			int ret = display->setup(modeRes, modeConnector);
			if (ret) {
				if (ret == -ENXIO || display_iter != end()) {
					this->remove(display);
				} else if (ret != -ENOENT) {
					errno = -ret;
					fprintf(stderr, "cannot setup device for connector %u:%u (%d): %m\n",
						i, modeRes.getConnectorId(i), errno);	//  resources->connectors[i]
				}
				
				// If it is ENOENT
				display = nullptr;
				continue;
			}

			/* free connector data and link device into global list */
			//drmModeFreeConnector(connector);
			
			if (new_display_connected) {
				assert(display);
				this->push_front(display);
			}

		} catch (const cant_get_connector_exception& e) {
			printf("%s\n", e.what());
			continue;
		}
		printf("[T-disp] full probe of connector %u: %.2f ms\n",
		       cid, (double)(mono_ns() - t_probe0) / 1e6);
		fflush(stdout);
	}

	printf("[T-disp] updateHardwareConfiguration: %u connector(s): %u active skip, %u disconnected skip, %u full probe(s); resources %.2f ms\n",
	       modeRes.getCountConnectors(), active_skips, disconnected_skips, full_probes, res_ms);
	fflush(stdout);

	return 0;
}

bool Displays::empty() const {
	return std::list<std::shared_ptr<DisplayImpl>>::empty();
}

void Displays::clear() { 
	std::list<std::shared_ptr<DisplayImpl>>::clear(); 
}


void Displays::setDisplayContents(std::shared_ptr<DisplayContentsHandler> contents) {
	this->displayContents = contents;
}

std::vector<std::shared_ptr<Display>> Displays::getDisplays() const {
	std::vector<std::shared_ptr<Display>> displays;
	for (auto& display_impl : *this) {
		displays.push_back(display_impl);
	}
	return displays;
}


Displays::~Displays() {
	clear();
}

}
