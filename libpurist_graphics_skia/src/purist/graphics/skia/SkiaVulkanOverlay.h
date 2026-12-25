#pragma once

#include <purist/graphics/skia/SkiaOverlay.h>
#include <purist/graphics/DisplayContentsHandler.h>

#include <vulkan/vulkan.h>

#include <include/gpu/ganesh/GrDirectContext.h>
#include <include/gpu/vk/VulkanMemoryAllocator.h>

#include <cstdint>

namespace purist::graphics::skia {

/*
 * The Vulkan Skia overlay (Linux): headless Ganesh rendering into an
 * offscreen scene image, presented as a dma-buf.
 *
 * The scene image (R8G8B8A8_UNORM; LINEAR tiling on most GPUs, OPTIMAL on
 * NVIDIA — see kNvidiaDmaBufModifier in SkiaVulkanOverlay.cpp) is created
 * at the current target size and re-created on resize. All device memory
 * (Skia's internal images/buffers and the scene image) goes through a
 * dedicated one-allocation-per-resource VkDeviceMemory allocator, and every
 * image allocation is exportable as a dma-buf. present() waits for the GPU
 * to be idle and exports the scene image's memory as a dma-buf fd
 * (vkGetMemoryFdKHR) for the display backend to import and blit — GPU to
 * GPU, no CPU copy anywhere.
 *
 * The VkInstance is created at the loader's full API version (Skia resolves
 * the physical device's core functions through it and requires the instance
 * version >= the device version); the device itself only uses 1.1 core +
 * VK_KHR_external_memory_fd (vkGetMemoryFdKHR + dma-buf export).
 *
 * Only built when Skia itself is Vulkan-enabled (PURIST_SKIA_BACKEND=vulkan):
 * the gles Skia libraries have no Vulkan backend to drive.
 *
 * Threading: created and driven from one thread only (the display backend's
 * draw call). Direct-context drawing is inline, so the frame submit
 * (GrDirectContext::flushAndSubmit, done by DisplayContentsHandlerForSkia
 * right after drawIntoSurface) happens on the caller, before present().
 */
class SkiaVulkanOverlay : public SkiaOverlay {
public:
	SkiaVulkanOverlay();
	~SkiaVulkanOverlay();

	const sk_sp<SkSurface> getSkiaSurface() const override;
	const sk_sp<GrDirectContext> getSkiaContext() const override;

	SkiaEGLOverlay* asEGLOverlay() override { return nullptr; }
	SkiaRasterOverlay* asRasterOverlay() override { return nullptr; }
	SkiaVulkanOverlay* asVulkanOverlay() override { return this; }

	/*
	 * (Re-)create the scene image and wrap it as the render surface when
	 * the target size changed; returns whether the render target is new
	 * this frame (the "refreshed" hint for the contents handler).
	 * Throws std::runtime_error when the image or the surface can't be
	 * created.
	 */
	bool updateBuffer(uint32_t w, uint32_t h);

	/*
	 * Present the rendered frame: wait for the GPU to be idle (the dma-buf
	 * must contain a finished frame) and export the scene image's memory as
	 * a dma-buf. The caller owns the returned fd (it must close it after
	 * the import, or defensively when the frame is replaced before it is
	 * consumed); an empty frame (dmaBufFd < 0) means the export failed.
	 */
	PresentedFrame present();

private:
	// Create the (w, h) scene VkImage + its exportable dma-buf memory and
	// bind it. Throws std::runtime_error on failure.
	void createSceneImage(uint32_t w, uint32_t h);
	// Destroy the scene image + memory (and drop the borrowed surface).
	void destroySceneImage();
	// The full headless Vulkan stack: instance, device, allocator, Skia
	// context. Throws std::runtime_error on failure.
	void initialize();
	// Tear everything down (idempotent; called by the destructor and when
	// initialize() throws).
	void shutdown();

	// The headless Vulkan stack (created in initialize, destroyed in
	// shutdown). The scene image and its memory are owned here: Skia only
	// borrows them (the wrapped render target is kBorrowed).
	VkInstance       sInstance = VK_NULL_HANDLE;
	VkPhysicalDevice sPhysDev  = VK_NULL_HANDLE;
	// True when the Vulkan device is an NVIDIA GPU: its GL importer rejects
	// pitch-linear dma-bufs, so the scene image uses OPTIMAL tiling and the
	// frame export carries NVIDIA's block-linear modifier (see
	// kNvidiaDmaBufModifier in SkiaVulkanOverlay.cpp).
	bool           sNvidia     = false;
	VkDevice         sDevice   = VK_NULL_HANDLE;
	VkQueue          sQueue    = VK_NULL_HANDLE;
	uint32_t         sQueueIndex = 0;
	sk_sp<skgpu::VulkanMemoryAllocator> sAlloc;
	// Resolved from the device (the loader does not export the extension's
	// entry point as a linkable symbol).
	PFN_vkGetMemoryFdKHR sGetMemoryFd = nullptr;
	VkImage        sSceneImage  = VK_NULL_HANDLE;
	skgpu::VulkanBackendMemory sSceneMem = 0;
	VkDeviceMemory sSceneVkMem  = VK_NULL_HANDLE;  // the scene memory's handle (fd export)
	uint32_t       sScenePitch = 0;   // row pitch of the scene image (dma-buf plane 0)

	sk_sp<SkSurface> sSurface = nullptr;
	sk_sp<GrDirectContext> sContext = nullptr;
};

}