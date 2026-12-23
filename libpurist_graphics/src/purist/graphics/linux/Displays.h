#pragma once

#include "Card.h"
#include "ModeConnector.h"

#include <purist/graphics/DisplayContentsHandler.h>

#include <memory>
#include <list>
#include <vector>
#include <xf86drmMode.h>

namespace purist::graphics {

class DisplayImpl;

class Displays : protected std::list<std::shared_ptr<DisplayImpl>> {
    // Forbidding object copying
    Displays(const Displays& other) = delete;
    Displays& operator = (const Displays& other) = delete;

private:
    const Card& card;
    std::shared_ptr<DisplayContentsHandler> displayContents;
    GraphicsBackend backend;
    Displays::iterator findDisplayOnConnector(const ModeConnector& conn);
    Displays::iterator findDisplayOnConnector(uint32_t connector_id);

public:
    Displays(const Card& card, GraphicsBackend backend) : card(card), backend(backend) { }
    bool empty() const;
    void clear();
    void setDisplayContents(std::shared_ptr<DisplayContentsHandler> contents);
    void addNewlyConnectedToDrawingLoop();

    int updateHardwareConfiguration();

    std::shared_ptr<DisplayImpl> findDisplayConnectedToCrtc(uint32_t crtc_id) const;

    // All the currently connected displays as the neutral Display interface
    std::vector<std::shared_ptr<Display>> getDisplays() const;

    virtual ~Displays();
};

}