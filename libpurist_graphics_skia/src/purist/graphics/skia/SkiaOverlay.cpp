#include <purist/graphics/skia/SkiaOverlay.h>

#include "SkiaRasterOverlay.h"
#include "SkiaEGLOverlay.h"
#ifdef PURIST_SKIA_VULKAN
#include "SkiaVulkanOverlay.h"
#endif
#ifdef PURIST_SKIA_ANGLE
#include "SkiaANGLEOverlay.h"
#endif
#ifdef PURIST_SKIA_METAL
// The public header lives in include/purist/graphics/skia/ (the frontend's
// Renderer drives the overlay directly) — the canonical path, like the
// SkiaOverlay.h include above (the private sibling overlays' headers sit
// next to this .cpp, so their quoted includes resolve).
#include <purist/graphics/skia/SkiaMetalOverlay.h>
#endif

#include <include/core/SkTypeface.h>
#include <include/core/SkSurface.h>
#include <include/core/SkData.h>
#include <include/core/SkSpan.h>
#include <include/core/SkFontStyle.h>
#include <include/core/SkTypeface.h>


#include <include/private/SkMalloc.h>

// #ifdef __APPLE__
// #  include <include/ports/SkFontMgr_mac_ct.h>
// #else
// #  include <include/ports/SkFontMgr_fontconfig.h>
// #endif

//#include <src/ports/SkFontMgr_custom.h>
//#include <include/ports/SkFontMgr_directory.h>
#include <include/ports/SkFontMgr_data.h>

// The GL entry-point prototypes: not needed here (this file only builds the
// font manager), and on Windows the ANGLE headers stand in for the system
// GLES2 ones while macOS has no GLES2 system headers at all — skip the
// include there (the angle branch of the CMakeLists puts ANGLE's include dir
// on the path, but this file has no GL use at all).
#if !defined(_WIN32) && !defined(__APPLE__)
#define GL_GLEXT_PROTOTYPES 1
#include <GLES2/gl2.h>
#endif

#include <string>
#include <iostream>
#include <list>
#include <cassert>
#include <stdexcept>

namespace purist::graphics::skia {

std::shared_ptr<SkiaOverlay> createSkiaOverlay(GraphicsBackend backend) {
  switch (backend) {
    case GraphicsBackend::Raster:
      return std::make_shared<SkiaRasterOverlay>();
    case GraphicsBackend::GLES2:
#if defined(PURIST_SKIA_VULKAN) || defined(PURIST_SKIA_ANGLE) || \
    defined(PURIST_SKIA_METAL)
      // A Vulkan-enabled Skia build has no GL code (skia_use_gl=false), an
      // angle-enabled build does not compile SkiaEGLOverlay (its GL path
      // goes through ANGLE — see the D3D11 case below), and a
      // metal-enabled build has no GL backend in the Skia libraries and
      // does not compile SkiaEGLOverlay either (the EGL overlay's Skia GL
      // calls can't link — its vtable would be undefined at link time):
      throw std::logic_error(
          "The GLES2 overlay requires a gles-enabled Skia build "
          "(PURIST_SKIA_BACKEND=gles)");
#else
      return std::make_shared<SkiaEGLOverlay>();
#endif
    case GraphicsBackend::Vulkan:
#ifdef PURIST_SKIA_VULKAN
      return std::make_shared<SkiaVulkanOverlay>();
#else
      // The Vulkan overlay needs a Vulkan-enabled Skia build: configure with
      // -DPURIST_SKIA_BACKEND=vulkan (the gles Skia libraries have no
      // Vulkan backend to drive).
      throw std::logic_error(
          "A Vulkan Skia overlay requires a Vulkan-enabled Skia build "
          "(PURIST_SKIA_BACKEND=vulkan)");
#endif
    case GraphicsBackend::D3D11:
#ifdef PURIST_SKIA_ANGLE
      // The ANGLE-over-D3D11 overlay: created uninited — the WindowWin32
      // display backend adopts it through the setNativeGraphicsContext hook
      // once it has created the D3D11 device + the scene texture (the first
      // hook call builds the ANGLE EGL stack over the device and binds the
      // pbuffer; see SkiaANGLEOverlay).
      return std::make_shared<SkiaANGLEOverlay>();
#else
      // The ANGLE overlay needs an angle-enabled Skia build: configure with
      // -DPURIST_SKIA_BACKEND=angle-dx11 (the vulkan/gles Skia libraries
      // have no ANGLE backend to drive).
      throw std::logic_error(
          "A D3D11 Skia overlay requires an angle-enabled Skia build "
          "(PURIST_SKIA_BACKEND=angle-dx11)");
#endif
    case GraphicsBackend::Metal:
#ifdef PURIST_SKIA_METAL
      // The Metal overlay (macOS): created uninited — the WindowCocoa
      // display backend adopts it through the setNativeGraphicsContext hook
      // (the id<MTLDevice> + the NSView; the game thread's init() builds the
      // command queue + the GrDirectContext over the CAMetalLayer — see
      // SkiaMetalOverlay).
      return std::make_shared<SkiaMetalOverlay>();
#else
      // The Metal overlay needs a metal-enabled Skia build: configure with
      // -DPURIST_SKIA_BACKEND=metal (the vulkan/gles/angle Skia libraries
      // have no Metal backend to drive).
      throw std::logic_error(
          "A Metal Skia overlay requires a metal-enabled Skia build "
          "(PURIST_SKIA_BACKEND=metal)");
#endif
  }
  throw std::logic_error("Unknown graphics backend");
}

// assumes fPtr was allocated via sk_malloc
// static void sk_free_releaseproc(const void* ptr, void*) {
//     sk_free(const_cast<void*>(ptr));
// }

// static sk_sp<SkData> MakeSkDataFromMalloc(const void* data, size_t length) {
//     return sk_sp<SkData>(new SkData(data, length, sk_free_releaseproc, nullptr));
// }


void SkiaOverlay::createFontMgr(const std::vector<Resource>& res) {
  std::vector<sk_sp<SkData>> dataVec;
  for (size_t i = 0; i < res.size(); i++) {
    std::cout << "Font data size: " << res[i].size() << std::endl;
    //auto data = SkData::MakeWithCopy(res[i].data(), res[i].size()); //MakeFromFileName("fonts/noto-sans/NotoSans-Regular.ttf");

    auto data = SkData::MakeUninitialized(res[i].size()); //MakeFromFileName("fonts/noto-sans/NotoSans-Regular.ttf");
    memcpy(data->writable_data(), res[i].data(), res[i].size());

    //sk_sp<SkData> data(nullptr);
    //data = SkData::MakeFromFileName("/home/il/projects/libpurist/examples/text_input_skia/fonts/noto-sans/NotoSans-Regular.ttf");
    if (data != nullptr) {
      dataVec.push_back(data);
    }
  }

  SkSpan<sk_sp<SkData>> dataSpan(dataVec);

  fontMgr = SkFontMgr_New_Custom_Data(dataSpan); //SkFontMgr_New_FontConfig(nullptr);
  //fontMgr = SkFontMgr_New_Custom_Directory(fontDirectory.c_str());
  
  if (fontMgr != nullptr) {
    int families = fontMgr->countFamilies();
    std::cout << "Font families count: " << families << std::endl;
  }
}

SkiaOverlay::SkiaOverlay() {
}

sk_sp<SkTypeface> SkiaOverlay::getTypefaceByName(const std::string& name) const {
  //auto tf = SkFontMgr::RefEmpty()->makeFromFile("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", 0);  //ToolUtils::CreatePortableTypeface("serif", SkFontStyle());
  //auto tf = fontMgr->makeFromFile("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", 0);  //ToolUtils::CreatePortableTypeface("serif", SkFontStyle());
  auto tf = fontMgr->matchFamilyStyle(name.c_str(), SkFontStyle());
  if (tf == nullptr) {
    throw std::runtime_error(std::string("No typeface found: ") + name);
  }
  return tf;
}
//skia::textlayout::TextStyle
std::list<SkString> SkiaOverlay::getAllFontFamilyNames() const {
  // Listing the families
  std::list<SkString> familyNames;
  assert(fontMgr->countFamilies() >= 0);
  for (size_t i = 0; i < (size_t)fontMgr->countFamilies(); i++) {
    SkString name;
    fontMgr->getFamilyName(i, &name);
    familyNames.push_back(name);
  }
  return familyNames;
}

sk_sp<SkTypeface> SkiaOverlay::getTypefaceForCharacter(SkUnichar unichar, const std::vector<SkString>& fontFamilies, const SkFontStyle& style) const {
  // Looking for a typeface suporting this character
  for (const SkString& fn : fontFamilies) {
    sk_sp<SkTypeface> tf = fontMgr->matchFamilyStyle(fn.c_str(), style);
    SkGlyphID gi = tf->unicharToGlyph(unichar);
    if (gi != 0) {
      return tf;
    }
  }
  return nullptr;
}


}