#pragma once

#include "purist/exceptions.h"
#include <purist/Platform.h>
#include <purist/graphics/DisplayBackend.h>
#include <purist/graphics/DisplayContentsHandler.h>

#include <memory>
#include <list>
#include <vector>
#include <set>
#include <filesystem>

#include <gbm.h>

namespace fs = std::filesystem;

namespace purist::graphics {

class Displays;
class EGLRenderContext;

/*
 * The BareKMSDRM display backend (Linux): a DRM/KMS card (with GBM and,
 * optionally, EGL/GLES2 rendering through the EGLRenderContext). Every
 * display is a fullscreen framebuffer that the card modesets and
 * page-flips itself.
 */
class Card : public DisplayBackend {
private:
    // Forbidding object copying
    Card(const Card& other) = delete;
    Card& operator = (const Card& other) = delete;

    gbm_device *gbmDevice = nullptr;
    std::shared_ptr<Displays> displays;
    std::shared_ptr<EGLRenderContext> renderContext;
    uint32_t card_poll_counter = 0;
    uint32_t redraws_between_updates = 100;

    int initGBM(int fd, uint32_t width, uint32_t height);


public:
    static std::unique_ptr<Card> probeCard(std::shared_ptr<DisplayContentsHandler> contents, GraphicsBackend backend);

    const int fd;
    const GraphicsBackend backend;
    const fs::path node;

    Card(const fs::path& node, GraphicsBackend backend);
    void initialize(std::shared_ptr<DisplayContentsHandler> factory);

    virtual ~Card();

    //void runDrawingLoop();
    void processFd(std::vector<EventHandle>::iterator& fds_iter) override;

    DisplayPlatform getPlatform() const override { return DisplayPlatform::BareKMSDRM; }
    GraphicsBackend getBackend() const override { return backend; }
    std::vector<std::shared_ptr<Display>> getDisplays() const override;

    gbm_device* getGBMDevice() const { return gbmDevice; }
    std::shared_ptr<EGLRenderContext> getRenderContext() const { return renderContext; }

    std::vector<EventHandle> getEventHandles() override { 
        return {
            EventHandle {
                .fd = this->fd,
                .events = POLLIN,
                .revents = 0
            }
        };
    }
    void updateHardware() override;

};

}