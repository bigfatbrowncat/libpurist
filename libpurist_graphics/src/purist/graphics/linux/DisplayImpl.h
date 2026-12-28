#pragma once

#include "Card.h"
#include "FrameBufferImpl.h"
#include "ModeResources.h"
#include "ModeConnector.h"
#include "ModeModeInfo.h"
#include "ModeCrtc.h"

#include <purist/graphics/Display.h>

#include <xf86drmMode.h>
#include <array>
#include <memory>

namespace purist::graphics {

class DisplayImpl : public Display, public std::enable_shared_from_this<DisplayImpl> {
    // Forbidding object copying
    DisplayImpl(const DisplayImpl& other) = delete;
    DisplayImpl& operator = (const DisplayImpl& other) = delete;

private:
    enum class State { 
        INITIALIZED = 0,
        CRTC_SET_SUCCESSFULLY = 1, 
        IN_DRAWING_LOOP = 2
    } state = State::INITIALIZED;

    const Card& card;
    const Displays& displays;
    const GraphicsBackend backend;

	unsigned int current_framebuffer_index = 0;
	std::array<std::unique_ptr<FrameBufferImpl>, 2> framebuffers;

	std::shared_ptr<ModeModeInfo> mode = nullptr;
	
    uint32_t crtc_id = 0;
	std::unique_ptr<ModeCrtc> saved_crtc = nullptr;

    std::shared_ptr<DisplayContentsHandler> contents = nullptr;

	int page_flips_pending = 0;

	// Temporary per-frame timing instrumentation: how long each draw() phase
	// takes (makeCurrent / render / swap / page-flip) plus the idle gap since
	// the previous draw of THIS display.  Used to find where the dual-display
	// ~36 ms cycle goes; removed once the fps bottleneck is pinned down.
	uint64_t dbg_prev_end_ns = 0;
	uint64_t dbg_mc_ns = 0, dbg_render_ns = 0, dbg_swap_ns = 0, dbg_flip_ns = 0;
	uint64_t dbg_gap_ns = 0;
	uint32_t dbg_n = 0;
	uint64_t dbg_log_ns = 0;

	// [T-flip] trace: page-flip completion latency (drmModePageFlip issue ->
	// flip-event receipt), the kernel's own vblank timestamp vs our receipt
	// time (DRM-fd wake latency inside drmHandleEvent), and the flip-to-flip
	// period.  A large vblank lag means the event loop noticed the completed
	// flip late; a large issue->complete beyond one period means frames are
	// being missed (the page_flips_pending gate).
	uint64_t dbg_flip_issued_ns = 0;
	uint64_t dbg_flip_prev_event_ns = 0;
	uint64_t dbg_flipwait_sum_ns = 0, dbg_flipwait_max_ns = 0;
	uint64_t dbg_vblag_sum_ns = 0, dbg_vblag_max_ns = 0;
	uint64_t dbg_period_sum_ns = 0;
	uint32_t dbg_flip_n = 0;

    // bool crtc_set_successfully = false;
    // bool is_in_drawing_loop = false;
	bool destroying_in_progress = false;

	uint32_t connector_id = 0;

    void setCrtc(FrameBufferImpl *buf);
    void draw();

public:
    DisplayImpl(const Card& card, const Displays& displays, uint32_t connector_id, GraphicsBackend backend)
            : card(card), displays(displays), backend(backend), 
              framebuffers { 
                std::make_unique<FrameBufferImpl>(card, backend), 
                std::make_unique<FrameBufferImpl>(card, backend) 
              }, 
              connector_id(connector_id) {}
    virtual ~DisplayImpl();

    int connectDisplayToNotOccupiedCrtc(const ModeResources& res, const ModeConnector& conn);
    int setup(const ModeResources& res, const ModeConnector& conn);
    void setContentsHandler(std::shared_ptr<DisplayContentsHandler> contents);
    void updateInDrawingLoop();
    uint32_t getNativeId() const override { return connector_id; }
    GraphicsBackend getBackend() const override { return backend; }
    DisplayPlatform getPlatform() const override { return DisplayPlatform::BareKMSDRM; }
    /* True once this display is fully set up and flipping (state
     * IN_DRAWING_LOOP).  Used by the hardware poll to skip the expensive
     * connector re-probe for displays that are already running. */
    bool isActive() const { return state == State::IN_DRAWING_LOOP; }
    uint32_t getFramebuffersCount() const override { return framebuffers.size(); }
    uint32_t getCrtcId() const { return crtc_id; }
    const Mode& getMode() const override { return *mode; }


    static void modeset_page_flip_event(int fd, unsigned int frame, unsigned int sec, unsigned int usec, void *data);
};

}