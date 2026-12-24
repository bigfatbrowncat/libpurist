#include "GTK4DisplayBackend.h"

#include <stdexcept>

namespace purist::graphics {

// WindowGTK4 isn't implemented yet.
GTK4DisplayBackend::GTK4DisplayBackend() {
    // Planned: initialize GTK4 (gtk_init), enumerate the screens
    // (gdk_display_get_monitors) and create one GtkWindow per screen.
    throw std::logic_error("The WindowGTK4 display backend isn't implemented yet");
}

GTK4DisplayBackend::~GTK4DisplayBackend() {
}

DisplayPlatform GTK4DisplayBackend::getPlatform() const {
    return DisplayPlatform::WindowGTK4;
}

GraphicsBackend GTK4DisplayBackend::getBackend() const {
    // WindowGTK4 isn't implemented yet; the planned backends are Raster
    // and GLES2 (rendered into the GTK4 window surface).
    throw std::logic_error("The WindowGTK4 display backend isn't implemented yet");
}

std::vector<std::shared_ptr<Display>> GTK4DisplayBackend::getDisplays() const {
    throw std::logic_error("The WindowGTK4 display backend isn't implemented yet");
}

std::vector<EventHandle> GTK4DisplayBackend::getEventHandles() {
    throw std::logic_error("The WindowGTK4 display backend isn't implemented yet");
}

void GTK4DisplayBackend::processFd(std::vector<EventHandle>::iterator& iter) {
    throw std::logic_error("The WindowGTK4 display backend isn't implemented yet");
}

void GTK4DisplayBackend::updateHardware() {
    throw std::logic_error("The WindowGTK4 display backend isn't implemented yet");
}

}