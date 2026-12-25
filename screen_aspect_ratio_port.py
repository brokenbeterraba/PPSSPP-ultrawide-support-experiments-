from pathlib import Path

def replace(path, old, new, expected=1):
    p = Path(path)
    data = p.read_text(encoding="utf-8")
    found = data.count(old)
    if found != expected:
        raise SystemExit(f"{path}: expected {expected} occurrence(s), found {found}: {old[:100]!r}")
    p.write_text(data.replace(old, new, expected), encoding="utf-8")

# Persist the new mode while reusing PPSSPP's existing projection-aspect control.
replace("Core/Config.h",
    "\tfloat fProjectionAspectRatio;  // Relative to 480:272.",
    "\tfloat fProjectionAspectRatio;  // Relative to 480:272.\n"
    "\tbool bScreenAspectEnabled = false;\n"
    "\tint iScreenAspectMode = 0;  // 0 = automatic, 1 = custom.")

replace("Core/Config.cpp",
    'static constexpr const char *screenshotModeNames[] = { "Final processed image", "Raw game image" };',
    'static constexpr const char *screenshotModeNames[] = { "Final processed image", "Raw game image" };\n'
    'static constexpr const char *screenAspectModeNames[] = { "Automatic", "Custom" };')

replace("Core/Config.cpp",
    '\tConfigSetting("ProjectionAspectRatio", SETTING(g_Config, fProjectionAspectRatio), 1.0f, CfgFlag::PER_GAME | CfgFlag::REPORT)\n'
    '\t\t.Label(I18NCat::GRAPHICS, "Aspect Ratio").Range(0.5f, 2.0f, 0.05f),',
    '\tConfigSetting("ProjectionAspectRatio", SETTING(g_Config, fProjectionAspectRatio), 1.0f, CfgFlag::PER_GAME | CfgFlag::REPORT)\n'
    '\t\t.Label(I18NCat::GRAPHICS, "Aspect Ratio").Range(0.5f, 2.0f, 0.05f),\n'
    '\tConfigSetting("ScreenAspectEnabled", SETTING(g_Config, bScreenAspectEnabled), false, CfgFlag::PER_GAME)\n'
    '\t\t.Label(I18NCat::GRAPHICS, "Automatic screen aspect ratio"),\n'
    '\tConfigSetting("ScreenAspectMode", SETTING(g_Config, iScreenAspectMode), 0, CfgFlag::PER_GAME)\n'
    '\t\t.Label(I18NCat::GRAPHICS, "Screen aspect mode").Choices(screenAspectModeNames),')

# Keep the official camera controls intact, but expose the screen-aspect switch independently.
replace("UI/Settings/GraphicsPage.cpp",
    '\t\tpage->Setting(&g_Config.fProjectionAspectRatio).LiveUpdate().Enabled(&g_Config.b3DCameraHacks);',
    '\t\tpage->Setting(&g_Config.fProjectionAspectRatio).LiveUpdate().Enabled(&g_Config.b3DCameraHacks);\n'
    '\t\tpage->Setting(&g_Config.bScreenAspectEnabled).LiveUpdate();\n'
    '\t\tpage->Setting(&g_Config.iScreenAspectMode).LiveUpdate().Enabled(&g_Config.bScreenAspectEnabled);')

# Apply aspect expansion in PPSSPP's shared projection-matrix path. This preserves the official
# FOV scale and aspect control, works for Vulkan and OpenGL/GLES, and leaves orthographic HUD
# projections untouched.
replace("GPU/GPUState.cpp",
    '#include "Common/Serialize/SerializeFuncs.h"',
    '#include "Common/Serialize/SerializeFuncs.h"\n#include "Common/System/Display.h"')

replace("GPU/GPUState.cpp",
    'const float *GetRenderProjMatrix(float temp[16]) {\n'
    '\tconst float *m = gstate.projMatrix;\n'
    '\tconst float percent = g_Config.fFieldOfViewPercentage;\n'
    '\tconst float aspect = g_Config.fProjectionAspectRatio;\n'
    '\t// Only perspective projections (Z feeds W). Orthographic ones are usually 2D, like a HUD.\n'
    '\tif ((percent == 100.0f && aspect == 1.0f) || percent <= 0.0f || aspect <= 0.0f || m[11] == 0.0f || !gstate_c.cameraHacksActive) {\n'
    '\t\treturn m;\n'
    '\t}\n'
    '\t// Scaling clip X and Y by 1/k looks the same as scaling W by k (what VR\'s field of view setting\n'
    '\t// does), but leaves depth alone. The aspect ratio, relative to 480:272, widens X only.\n'
    '\tconst float yScale = 100.0f / percent;\n'
    '\tconst float xScale = yScale / aspect;\n'
    '\tfor (int i = 0; i < 16; i += 4) {\n'
    '\t\ttemp[i] = m[i] * xScale;\n'
    '\t\ttemp[i + 1] = m[i + 1] * yScale;\n'
    '\t\ttemp[i + 2] = m[i + 2];\n'
    '\t\ttemp[i + 3] = m[i + 3];\n'
    '\t}\n'
    '\treturn temp;\n'
    '}',
    'const float *GetRenderProjMatrix(float temp[16]) {\n'
    '\tconst float *m = gstate.projMatrix;\n'
    '\tconst float percent = g_Config.fFieldOfViewPercentage;\n'
    '\tconst float aspect = g_Config.fProjectionAspectRatio;\n'
    '\tconst bool automaticAspect = g_Config.bScreenAspectEnabled && g_Config.iScreenAspectMode == 0;\n'
    '\t// Only perspective projections (Z feeds W). Orthographic ones are usually 2D, like a HUD.\n'
    '\tif ((!automaticAspect && percent == 100.0f && aspect == 1.0f) || percent <= 0.0f || (!automaticAspect && aspect <= 0.0f) || m[11] == 0.0f || (!automaticAspect && !gstate_c.cameraHacksActive)) {\n'
    '\t\treturn m;\n'
    '\t}\n'
    '\tconst float fovScale = 100.0f / percent;\n'
    '\tfloat xScale = automaticAspect ? fovScale : fovScale / aspect;\n'
    '\tfloat yScale = fovScale;\n'
    '\tif (automaticAspect && g_display.pixel_xres > 0 && g_display.pixel_yres > 0) {\n'
    '\t\tconst float displayAspect = (float)g_display.pixel_xres / (float)g_display.pixel_yres;\n'
    '\t\tconst DisplayLayoutConfig &layout = g_Config.GetDisplayLayoutConfig(g_display.GetDeviceOrientation());\n'
    '\t\tconst float nativeAspect = layout.InternalRotationIsPortrait() ? (272.0f / 480.0f) : (480.0f / 272.0f);\n'
    '\t\tconst float aspectScale = displayAspect / nativeAspect;\n'
    '\t\tif (aspectScale > 1.0001f) {\n'
    '\t\t\txScale = fovScale / aspectScale;\n'
    '\t\t} else if (aspectScale < 0.9999f) {\n'
    '\t\t\tyScale = fovScale * aspectScale;\n'
    '\t\t}\n'
    '\t}\n'
    '\tfor (int i = 0; i < 16; i += 4) {\n'
    '\t\ttemp[i] = m[i] * xScale;\n'
    '\t\ttemp[i + 1] = m[i + 1] * yScale;\n'
    '\t\ttemp[i + 2] = m[i + 2];\n'
    '\t\ttemp[i + 3] = m[i + 3];\n'
    '\t}\n'
    '\treturn temp;\n'
    '}')

# Match the final presentation rectangle to the selected output ratio without stretching pixels.
replace("GPU/Common/PresentationCommon.cpp",
    '\tbool stretch = config.bDisplayStretch && !config.bDisplayIntegerScale;',
    '\tconst bool screenAspectEnabled = g_Config.bScreenAspectEnabled;\n'
    '\tbool stretch = (config.bDisplayStretch || screenAspectEnabled) && (!config.bDisplayIntegerScale || screenAspectEnabled);')

replace("GPU/Common/PresentationCommon.cpp",
    '\tif (stretch) {\n'
    '\t\t// Automatically set aspect ratio to match the display, IF the rotation matches the output display ratio! Otherwise, just\n'
    '\t\t// ignore it because actually stretching will just look silly.\n'
    '\t\tif (rotated == (outputOrientation == DeviceOrientation::Portrait)) {\n'
    '\t\t\torigRatio = frameRatio;\n'
    '\t\t} else {\n'
    '\t\t\torigRatio *= aspectRatioAdjust;\n'
    '\t\t}\n'
    '\t} else {\n'
    '\t\torigRatio *= aspectRatioAdjust;\n'
    '\t}',
    '\tif (stretch) {\n'
    '\t\tif (screenAspectEnabled) {\n'
    '\t\t\tif (g_Config.iScreenAspectMode == 0) {\n'
    '\t\t\t\torigRatio = frameRatio;\n'
    '\t\t\t} else {\n'
    '\t\t\t\torigRatio *= g_Config.fProjectionAspectRatio;\n'
    '\t\t\t}\n'
    '\t\t} else if (rotated == (outputOrientation == DeviceOrientation::Portrait)) {\n'
    '\t\t\torigRatio = frameRatio;\n'
    '\t\t} else {\n'
    '\t\t\torigRatio *= aspectRatioAdjust;\n'
    '\t\t}\n'
    '\t} else {\n'
    '\t\torigRatio *= aspectRatioAdjust;\n'
    '\t}')

# Shared and GLES shader paths cache projection uniforms. Invalidate when output size, orientation,
# or aspect settings change, even if the emulated game's projection matrix did not change.
replace("GPU/Common/ShaderUniforms.cpp",
    'void BaseUpdateUniforms(UB_VS_FS_Base *ub, uint64_t dirtyUniforms, bool useBufferedRendering, bool pixelMapped) {\n'
    '\tif (dirtyUniforms & DIRTY_TEXENV) {',
    'void BaseUpdateUniforms(UB_VS_FS_Base *ub, uint64_t dirtyUniforms, bool useBufferedRendering, bool pixelMapped) {\n'
    '\tstatic bool lastScreenAspectEnabled = false;\n'
    '\tstatic int lastScreenAspectMode = -1;\n'
    '\tstatic float lastProjectionAspect = -1.0f;\n'
    '\tstatic float lastDisplayAspect = -1.0f;\n'
    '\tstatic int lastDeviceOrientation = -1;\n'
    '\tconst float displayAspect = g_display.pixel_xres > 0 && g_display.pixel_yres > 0 ? (float)g_display.pixel_xres / (float)g_display.pixel_yres : 0.0f;\n'
    '\tconst int deviceOrientation = (int)g_display.GetDeviceOrientation();\n'
    '\tif (lastScreenAspectEnabled != g_Config.bScreenAspectEnabled ||\n'
    '\t\tlastScreenAspectMode != g_Config.iScreenAspectMode ||\n'
    '\t\tfabsf(lastProjectionAspect - g_Config.fProjectionAspectRatio) > 0.0001f ||\n'
    '\t\tfabsf(lastDisplayAspect - displayAspect) > 0.0001f ||\n'
    '\t\tlastDeviceOrientation != deviceOrientation) {\n'
    '\t\tdirtyUniforms |= DIRTY_PROJMATRIX;\n'
    '\t\tlastScreenAspectEnabled = g_Config.bScreenAspectEnabled;\n'
    '\t\tlastScreenAspectMode = g_Config.iScreenAspectMode;\n'
    '\t\tlastProjectionAspect = g_Config.fProjectionAspectRatio;\n'
    '\t\tlastDisplayAspect = displayAspect;\n'
    '\t\tlastDeviceOrientation = deviceOrientation;\n'
    '\t}\n'
    '\tif (dirtyUniforms & DIRTY_TEXENV) {');

replace("GPU/GLES/ShaderManagerGLES.h",
    '\tuint64_t dirtyUniforms = 0;',
    '\tuint64_t dirtyUniforms = 0;\n'
    '\tbool lastScreenAspectEnabled_ = false;\n'
    '\tint lastScreenAspectMode_ = -1;\n'
    '\tfloat lastProjectionAspect_ = -1.0f;\n'
    '\tfloat lastDisplayAspect_ = -1.0f;\n'
    '\tint lastDeviceOrientation_ = -1;')

replace("GPU/GLES/ShaderManagerGLES.cpp",
    '#include "Common/Math/lin/matrix4x4.h"',
    '#include "Common/Math/lin/matrix4x4.h"\n#include "Common/System/Display.h"')

replace("GPU/GLES/ShaderManagerGLES.cpp",
    '\tu64 dirty = dirtyUniforms & availableUniforms;\n'
    '\tdirtyUniforms = 0;',
    '\tu64 dirty = dirtyUniforms & availableUniforms;\n'
    '\tconst float displayAspect = g_display.pixel_xres > 0 && g_display.pixel_yres > 0 ? (float)g_display.pixel_xres / (float)g_display.pixel_yres : 0.0f;\n'
    '\tconst int deviceOrientation = (int)g_display.GetDeviceOrientation();\n'
    '\tif (lastScreenAspectEnabled_ != g_Config.bScreenAspectEnabled ||\n'
    '\t\tlastScreenAspectMode_ != g_Config.iScreenAspectMode ||\n'
    '\t\tfabsf(lastProjectionAspect_ - g_Config.fProjectionAspectRatio) > 0.0001f ||\n'
    '\t\tfabsf(lastDisplayAspect_ - displayAspect) > 0.0001f ||\n'
    '\t\tlastDeviceOrientation_ != deviceOrientation) {\n'
    '\t\tdirty |= DIRTY_PROJMATRIX & availableUniforms;\n'
    '\t\tlastScreenAspectEnabled_ = g_Config.bScreenAspectEnabled;\n'
    '\t\tlastScreenAspectMode_ = g_Config.iScreenAspectMode;\n'
    '\t\tlastProjectionAspect_ = g_Config.fProjectionAspectRatio;\n'
    '\t\tlastDisplayAspect_ = displayAspect;\n'
    '\t\tlastDeviceOrientation_ = deviceOrientation;\n'
    '\t}\n'
    '\tdirtyUniforms = 0;')

for path in [
    "Core/Config.h", "Core/Config.cpp", "UI/Settings/GraphicsPage.cpp",
    "GPU/GPUState.cpp", "GPU/Common/PresentationCommon.cpp", "GPU/Common/ShaderUniforms.cpp",
    "GPU/GLES/ShaderManagerGLES.cpp", "GPU/GLES/ShaderManagerGLES.h",
]:
    if not Path(path).is_file():
        raise SystemExit(f"Missing expected PPSSPP source file: {path}")

print("Applied the automatic screen-aspect-ratio port to the pinned PPSSPP source.")
