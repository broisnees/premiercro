#pragma once

#include <QString>

// How Qt Quick draws the interface: through the GPU (the default) or in
// software. On a computer without a usable graphics card the system's
// graphics API is a CPU rasterizer (Mesa's llvmpipe, Windows' WARP), and
// drawing "on the GPU" there is the slowest choice of all: every frame
// redraws the whole window, each shader is compiled to CPU code on first
// use (tens of seconds for the effect shaders, with the window frozen), and
// the interface takes most of a core while video plays. Qt Quick's software
// renderer redraws only what changed, and the monitors then flatten their
// frames on the CPU (ProgramView), as Premiere's Mercury Playback Engine
// Software Only does.
namespace interfacebackend {

// Picks the renderer, before the first window is made. `preference` is
// Preferences > Graphics > Preview renderer: "gpu", "software" or "auto"
// (software when the GPU is a CPU rasterizer). A1EDIT_GPU=off means
// software too; QT_QUICK_BACKEND or QSG_RHI_BACKEND set by hand win over
// both.
void choose(const QString &preference);

// What choose() settled on, for Preferences: whether the interface draws
// in software, and the CPU rasterizer that made Auto pick it (if one did).
bool software();
QString rasterizer();

// The name of the CPU rasterizer behind the default graphics API, or an
// empty string when it's a real GPU (or there's none to ask).
QString cpuRasterizer();

}
