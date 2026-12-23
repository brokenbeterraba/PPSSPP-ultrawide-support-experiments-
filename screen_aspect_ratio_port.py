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


# Move the former developer refresh-rate control into Graphics. Zero is a sentinel for
# unlimited host pacing, while the internal PSP VBlank clock remains at its normal 60 Hz.
replace("Core/Config.h",
    "\tint iScreenAspectMode = 0;  // 0 = automatic, 1 = custom.",
    "\tint iScreenAspectMode = 0;  // 0 = automatic, 1 = custom.\n"
    "\tfloat fRenderDistance;  // Multiplier for the perspective far clipping plane.")

replace("Core/Config.cpp",
    '\t\t.Label(I18NCat::GRAPHICS, "Screen aspect mode").Choices(screenAspectModeNames),',
    '\t\t.Label(I18NCat::GRAPHICS, "Screen aspect mode").Choices(screenAspectModeNames),\n'
    '\tConfigSetting("RenderDistance", SETTING(g_Config, fRenderDistance), 1.0f, CfgFlag::PER_GAME | CfgFlag::REPORT)\n'
    '\t\t.Label(I18NCat::GRAPHICS, "Render distance").Range(0.1f, 5.0f, 0.05f).Units("x"),')

replace("Core/Config.cpp",
    '\tConfigSetting("DisplayRefreshRate", SETTING(g_Config, iDisplayRefreshRate), 60, CfgFlag::PER_GAME)\n'
    '\t\t.Label(I18NCat::DEVELOPER, "Display refresh rate").Range(60, 1000).Units("Hz"),',
    '\tConfigSetting("DisplayRefreshRate", SETTING(g_Config, iDisplayRefreshRate), 60, CfgFlag::PER_GAME)\n'
    '\t\t.Label(I18NCat::GRAPHICS, "FPS limit").Range(0, 1000, 1).Units("FPS").ZeroLabel("Unlimited"),')

replace("UI/Settings/GraphicsPage.cpp",
    '\tpage->Setting(&g_Config.iLimitFrameRateTo30).Hint({I18NCat::GRAPHICS, "LimitFrameRateTo30 Tip", "Some games run better if limited to 30 fps. Auto is recommended, Always can cause problems in some games."});',
    '\tpage->Setting(&g_Config.iLimitFrameRateTo30).Hint({I18NCat::GRAPHICS, "LimitFrameRateTo30 Tip", "Some games run better if limited to 30 fps. Auto is recommended, Always can cause problems in some games."});\n'
    '\tpage->Setting(&g_Config.iDisplayRefreshRate).Hint({I18NCat::GRAPHICS, "DisplayRefreshRate Tip", "0 removes the host frame-rate cap. The emulator keeps its normal 60 Hz timing base, and actual performance still depends on the device."});')

replace("UI/Settings/GraphicsPage.cpp",
    '\tpage->Header("Latency");',
    '\tpage->Header("Render distance");\n'
    '\tpage->Setting(&g_Config.fRenderDistance).LiveUpdate().Hint({I18NCat::GRAPHICS, "RenderDistance Tip", "Scales the generic perspective far clipping plane. 1.0x preserves the game\'s original range; games may still hide objects themselves."});\n'
    '\n'
    '\tpage->Header("Latency");')

replace("Core/HLE/sceDisplay.cpp",
    '\tif (PSP_CoreParameter().fpsLimit == FPSLimit::DEBUGGER)\n'
    '\t\treturn fixRate(PSP_CoreParameter().debuggerFpsLimit);\n'
    '\treturn framerate;',
    '\tif (PSP_CoreParameter().fpsLimit == FPSLimit::DEBUGGER)\n'
    '\t\treturn fixRate(PSP_CoreParameter().debuggerFpsLimit);\n'
    '\t// Zero means unlimited host pacing, not a zero-Hz emulated display.\n'
    '\tif (g_Config.iDisplayRefreshRate <= 0)\n'
    '\t\treturn 0;\n'
    '\treturn framerate;')

replace("Core/HLE/sceDisplay.cpp",
    '\telse\n'
    '\t\tframerate = g_Config.iDisplayRefreshRate;',
    '\telse\n'
    '\t\t// Keep the emulated PSP VBlank clock valid when host pacing is unlimited.\n'
    '\t\tframerate = g_Config.iDisplayRefreshRate > 0 ? std::min(g_Config.iDisplayRefreshRate, 1000) : 60;')

replace("GPU/GPUState.cpp",
    "#include <cmath>",
    "#include <algorithm>\n#include <cmath>")

# Apply the generic far-plane scale to perspective projection matrices. The near plane is
# preserved and the resulting matrix is shared by shader transforms and the CPU culling path.
replace("GPU/GPUState.cpp",
"""const float *GetRenderProjMatrix(float temp[16]) {
	const float *m = gstate.projMatrix;
	const float percent = g_Config.fFieldOfViewPercentage;
	const float aspect = g_Config.fProjectionAspectRatio;
	const bool automaticAspect = g_Config.bScreenAspectEnabled && g_Config.iScreenAspectMode == 0;
	// Only perspective projections (Z feeds W). Orthographic ones are usually 2D, like a HUD.
	if ((!automaticAspect && percent == 100.0f && aspect == 1.0f) || percent <= 0.0f || (!automaticAspect && aspect <= 0.0f) || m[11] == 0.0f || (!automaticAspect && !gstate_c.cameraHacksActive)) {
		return m;
	}
	const float fovScale = 100.0f / percent;
	float xScale = automaticAspect ? fovScale : fovScale / aspect;
	float yScale = fovScale;
	if (automaticAspect && g_display.pixel_xres > 0 && g_display.pixel_yres > 0) {
		const float displayAspect = (float)g_display.pixel_xres / (float)g_display.pixel_yres;
		const DisplayLayoutConfig &layout = g_Config.GetDisplayLayoutConfig(g_display.GetDeviceOrientation());
		const float nativeAspect = layout.InternalRotationIsPortrait() ? (272.0f / 480.0f) : (480.0f / 272.0f);
		const float aspectScale = displayAspect / nativeAspect;
		if (aspectScale > 1.0001f) {
			xScale = fovScale / aspectScale;
		} else if (aspectScale < 0.9999f) {
			yScale = fovScale * aspectScale;
		}
	}
	for (int i = 0; i < 16; i += 4) {
		temp[i] = m[i] * xScale;
		temp[i + 1] = m[i + 1] * yScale;
		temp[i + 2] = m[i + 2];
		temp[i + 3] = m[i + 3];
	}
	return temp;
}""",
"""const float *GetRenderProjMatrix(float temp[16]) {
	const float *m = gstate.projMatrix;
	const float percent = g_Config.fFieldOfViewPercentage;
	const float aspect = g_Config.fProjectionAspectRatio;
	const bool automaticAspect = g_Config.bScreenAspectEnabled && g_Config.iScreenAspectMode == 0;
	const bool cameraHacksActive = gstate_c.cameraHacksActive;
	float distanceScale = g_Config.fRenderDistance;
	if (!std::isfinite(distanceScale) || distanceScale <= 0.0f) {
		distanceScale = 1.0f;
	}
	distanceScale = std::max(0.1f, std::min(distanceScale, 5.0f));
	const bool adjustDistance = fabsf(distanceScale - 1.0f) > 0.0001f;
	const bool adjustXY = automaticAspect || (cameraHacksActive && percent > 0.0f && (percent != 100.0f || (aspect > 0.0f && aspect != 1.0f)));
	// Only perspective projections (Z feeds W). Orthographic ones are usually 2D, like a HUD.
	if (m[11] == 0.0f || (!adjustXY && !adjustDistance)) {
		return m;
	}

	float xScale = 1.0f;
	float yScale = 1.0f;
	if (adjustXY) {
		const float fovScale = percent > 0.0f ? 100.0f / percent : 1.0f;
		xScale = fovScale;
		yScale = fovScale;
		if (!automaticAspect && cameraHacksActive && aspect > 0.0f) {
			xScale /= aspect;
		}
	}
	if (automaticAspect && g_display.pixel_xres > 0 && g_display.pixel_yres > 0) {
		const float displayAspect = (float)g_display.pixel_xres / (float)g_display.pixel_yres;
		const DisplayLayoutConfig &layout = g_Config.GetDisplayLayoutConfig(g_display.GetDeviceOrientation());
		const float nativeAspect = layout.InternalRotationIsPortrait() ? (272.0f / 480.0f) : (480.0f / 272.0f);
		const float aspectScale = displayAspect / nativeAspect;
		if (aspectScale > 1.0001f) {
			xScale /= aspectScale;
		} else if (aspectScale < 0.9999f) {
			yScale *= aspectScale;
		}
	}

	for (int i = 0; i < 16; i += 4) {
		temp[i] = m[i] * xScale;
		temp[i + 1] = m[i + 1] * yScale;
		temp[i + 2] = m[i + 2];
		temp[i + 3] = m[i + 3];
	}

	// Perspective matrices normally have m[15] == 0. Recover their near/far planes from
	// the projection coefficients so this also works with non-default game camera ranges.
	if (adjustDistance && fabsf(m[15]) < 0.000001f) {
		const float nearNdc = gstate_c.Use(GPU_USE_ZERO_TO_ONE_DEPTH) ? 0.0f : -1.0f;
		const float a = m[10] / m[11];
		const float b = m[14] / m[11];
		const float nearPlane = b / (a - nearNdc);
		const float farPlane = b / (a - 1.0f);
		if (std::isfinite(nearPlane) && std::isfinite(farPlane) && nearPlane > 0.0f && farPlane > nearPlane + 0.0001f) {
			const float newFar = nearPlane + (farPlane - nearPlane) * distanceScale;
			const float denominator = newFar - nearPlane;
			const float newZScale = m[11] * (newFar - nearPlane * nearNdc) / denominator;
			const float newZOffset = newFar * (newZScale - m[11]);
			if (std::isfinite(newZScale) && std::isfinite(newZOffset)) {
				temp[10] = newZScale;
				temp[14] = newZOffset;
			}
		}
	}
	return temp;
}""")

replace("GPU/GPUState.cpp",
    '\tgstate_c.cameraChanged = gstate_c.cameraOffsetActive ||\n'
    '\t\t(gstate_c.cameraHacksActive && (g_Config.fFieldOfViewPercentage != 100.0f || g_Config.fProjectionAspectRatio != 1.0f));',
    '\tgstate_c.cameraChanged = gstate_c.cameraOffsetActive ||\n'
    '\t\t(gstate_c.cameraHacksActive && (g_Config.fFieldOfViewPercentage != 100.0f || g_Config.fProjectionAspectRatio != 1.0f)) ||\n'
    '\t\tfabsf(g_Config.fRenderDistance - 1.0f) > 0.0001f;')

# Ensure cached projection uniforms are refreshed when the distance slider changes.
replace("GPU/Common/ShaderUniforms.cpp",
    '\tstatic int lastDeviceOrientation = -1;',
    '\tstatic int lastDeviceOrientation = -1;\n'
    '\tstatic float lastRenderDistance = -1.0f;')
replace("GPU/Common/ShaderUniforms.cpp",
    '\t\tlastDeviceOrientation != deviceOrientation) {',
    '\t\tlastDeviceOrientation != deviceOrientation ||\n'
    '\t\tfabsf(lastRenderDistance - g_Config.fRenderDistance) > 0.0001f) {')
replace("GPU/Common/ShaderUniforms.cpp",
    '\t\tlastDeviceOrientation = deviceOrientation;',
    '\t\tlastDeviceOrientation = deviceOrientation;\n'
    '\t\tlastRenderDistance = g_Config.fRenderDistance;')

replace("GPU/GLES/ShaderManagerGLES.h",
    '\tint lastDeviceOrientation_ = -1;',
    '\tint lastDeviceOrientation_ = -1;\n'
    '\tfloat lastRenderDistance_ = -1.0f;')
replace("GPU/GLES/ShaderManagerGLES.cpp",
    '\t\tlastDeviceOrientation_ != deviceOrientation) {',
    '\t\tlastDeviceOrientation_ != deviceOrientation ||\n'
    '\t\tfabsf(lastRenderDistance_ - g_Config.fRenderDistance) > 0.0001f) {')
replace("GPU/GLES/ShaderManagerGLES.cpp",
    '\t\tlastDeviceOrientation_ = deviceOrientation;',
    '\t\tlastDeviceOrientation_ = deviceOrientation;\n'
    '\t\tlastRenderDistance_ = g_Config.fRenderDistance;')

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
    "GPU/GLES/ShaderManagerGLES.cpp", "GPU/GLES/ShaderManagerGLES.h", "Core/HLE/sceDisplay.cpp",
]:
    if not Path(path).is_file():
        raise SystemExit(f"Missing expected PPSSPP source file: {path}")

print("Applied the automatic screen-aspect-ratio, FPS-limit, and render-distance changes to the pinned PPSSPP source.")
