#pragma once

#include <memory>
#include <list>

#include <stdexcept>

namespace purist::graphics {

class Mode;
class TargetSurface;
class Display;

/*
    Implemented on the user side.
    The user implementation 
*/
class DisplayContentsHandler {
public:
    virtual ~DisplayContentsHandler() = default;

    /*
        The user implementation should return the graphics mode to use.

        supportsCustom == false (the BareKMSDRM platform): the modes list
        contains all the modes supported by the display and the returned
        mode must be one of them. The standard implementation returns the
        first mode in the list (the highest resolution / refreshing rate).

        supportsCustom == true (the Window* platforms): unlike a framebuffer
        that occupies the entire display all the time, a window can be
        resized by the user or by the application itself, so the modes list
        contains exactly one mode — the current window size. The user
        implementation either returns that very mode (accepting the current
        size and being prepared to use it) or creates a new Mode with the
        desired width and height; in the latter case the window is resized
        by the application.

        Throws std::logic_error when the modes list is empty.
    */
    virtual std::shared_ptr<Mode> chooseMode(const std::list<std::shared_ptr<Mode>>& modes, bool supportsCustom) {
        if (modes.empty()) {
            throw std::logic_error("chooseMode: the modes list is empty");
        }
        return modes.front();
    }

    /*
        The user implementation should draw the contents of the screen into the specified target
    */
    virtual void drawIntoBuffer(std::shared_ptr<Display> display, std::shared_ptr<TargetSurface> target) = 0;
};

}