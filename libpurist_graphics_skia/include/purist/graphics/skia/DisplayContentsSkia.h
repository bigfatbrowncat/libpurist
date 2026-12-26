#pragma once

#include <purist/graphics/skia/SkiaOverlay.h>
#include <purist/graphics/DisplayContentsHandler.h>

#include <memory>
#include <string>

namespace purist::graphics::skia {

typedef enum class DisplayOrientation {
    HORIZONTAL,
    LEFT_VERTICAL,
    RIGHT_VERTICAL
} DisplayOrientation;


class SkiaDisplayContentsHandler {
public:
    virtual ~SkiaDisplayContentsHandler() = default;

    /*
        The window title the app wants (the Window* platforms show it in the
        window's titlebar). The default is the empty string — the window stays
        untitled.
    */
    virtual std::string title() { return ""; }

    /*
        The user implementation should return the graphics mode to use.

        supportsCustom == false (the BareKMSDRM platform): the modes list
        contains all the modes supported by the display and the returned
        mode must be one of them. The standard implementation returns the
        first mode in the list (the highest resolution / refreshing rate).

        supportsCustom == true (the Window* platforms): the modes list
        contains exactly one mode — the current window size. The user
        implementation either returns that very mode or creates a new Mode
        with the desired width and height; in the latter case the window is
        resized by the application.
    */
    virtual std::shared_ptr<purist::graphics::Mode> chooseMode(
        std::shared_ptr<SkiaOverlay> skiaOverlay,
        const std::list<std::shared_ptr<purist::graphics::Mode>>& modes, bool supportsCustom) {
        if (modes.empty()) {
            throw std::logic_error("chooseMode: the modes list is empty");
        }
        return modes.front();
    }

    virtual DisplayOrientation chooseOrientation(
        std::shared_ptr<purist::graphics::Display> display,
        std::shared_ptr<SkiaOverlay> skiaOverlay) { return DisplayOrientation::HORIZONTAL; }

    virtual void drawIntoSurface(
        std::shared_ptr<purist::graphics::Display> display, 
        std::shared_ptr<SkiaOverlay> skiaOverlay,
        int width, int height, SkCanvas& canvas, bool refreshed) = 0;
};

class DisplayContentsHandlerForSkia final : public DisplayContentsHandler {
private:
	std::shared_ptr<SkiaOverlay> skiaOverlay;
    std::shared_ptr<SkiaDisplayContentsHandler> userContentsHandler;
public:
    DisplayContentsHandlerForSkia(std::shared_ptr<SkiaDisplayContentsHandler> userContentsHandler, GraphicsBackend backend);
    virtual ~DisplayContentsHandlerForSkia() = default;

    void setSkiaOverlay(std::shared_ptr<SkiaOverlay> skiaOverlay);
    std::shared_ptr<SkiaOverlay> getSkiaOverlay() const;

    std::string title() override;
    void drawIntoBuffer(std::shared_ptr<Display> display, std::shared_ptr<TargetSurface> target) override;
    std::shared_ptr<Mode> chooseMode(const std::list<std::shared_ptr<Mode>>& modes, bool supportsCustom) override;
    PresentedFrame takePresentedFrame() override;

    // The WindowWin32 backend's native-graphics-context hook (see
    // DisplayContentsHandler::setNativeGraphicsContext): forwarded to the
    // ANGLE-over-D3D11 overlay (the only overlay that adopts one); a no-op
    // for every other overlay.
    void setNativeGraphicsContext(void* device, void* sceneTexture,
                                  uint32_t width, uint32_t height) override;

};

}
