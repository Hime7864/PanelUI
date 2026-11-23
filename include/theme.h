#pragma once

#include "graphics.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

struct UiTheme
{
	const wchar_t* Name;
	color Window;
	color Workspace;
	color Panel;
	color Header;
	color TabHover;
	color TabActive;
	color Border;
	color Text;
	color Muted;
	color Accent;
	color AccentSoft;
	color Shadow;
	color Overlay;
	color Danger;
	color CloseHover;
	color Menu;
	color MenuHover;
	color MenuBorder;
};

inline constexpr float UiScaleBase = 96.f;
inline constexpr float UiAppBarHeight = 46.f;
inline constexpr float UiHeaderHeight = 36.f;
inline constexpr float UiTabTextSize = 12.5f;
inline constexpr float UiBodyTextSize = 13.f;
inline constexpr float UiTitleTextSize = 15.f;
inline constexpr float UiRadius = 5.f;
// Overlay chrome: a search field in the group header and a status strip under the content.
inline constexpr float UiSearchWidth = 200.f;
inline constexpr float UiSearchHeight = 22.f;
inline constexpr float UiFooterHeight = 22.f;
// Tab strip metrics shared by the layout (workspace.cpp) and the painter (ui.cpp).
inline constexpr float UiTabTextInset = 12.f;
inline constexpr float UiTabCloseSize = 18.f;
inline constexpr float UiTabCloseInset = 6.f;
// Floating headers narrower than this show only the window buttons (no settings, layout, search).
inline constexpr float UiHeaderToolsMinWidth = 360.f;

// Blend between two theme colours; used for derived tones such as control outlines.
inline color UiMix(color A, color B, float T)
{
	return color(A.r + (B.r - A.r) * T, A.g + (B.g - A.g) * T, A.b + (B.b - A.b) * T, A.a + (B.a - A.a) * T);
}

// Readable ink on a solid fill (checked toggles, check marks, the active overlay tab, a close button
// over Danger): near-black on light fills, white on dark ones, so light and dark themes both read.
inline color UiInkOn(color Fill)
{
	const float Luma = Fill.r * 0.2126f + Fill.g * 0.7152f + Fill.b * 0.0722f;
	return Luma > 0.5f ? color(0.035f, 0.040f, 0.050f, 1.f) : color(1.f, 1.f, 1.f, 1.f);
}

// Rounds every edge to a whole pixel. Layout snaps its rects so 1 px borders and separators cover one
// pixel row fully instead of straddling two at half intensity (which reads as a blurred, doubled line).
// Edges round independently, so rects that share an edge still share it after snapping.
inline rect UiSnap(rect Value)
{
	return rect(std::round(Value.left), std::round(Value.top), std::round(Value.right), std::round(Value.bottom));
}

// A rounded shape with an outline, drawn as two fills: the edge colour, then the fill inset by Edge.
// Fill-then-stroke puts two separately anti-aliased silhouettes on every curved edge, which on small
// shapes (pills, swatches, indicator boxes) shows as a faint halo or a doubled rim.
inline void UiFramedRoundedRect(rect Bounds, float Radius, float Edge, color EdgeColor, color FillColor)
{
	renderer::draw_filled_rounded_rect(Bounds, Radius, EdgeColor);
	renderer::draw_filled_rounded_rect(rect(Bounds.left + Edge, Bounds.top + Edge, Bounds.right - Edge, Bounds.bottom - Edge),
		std::max(0.f, Radius - Edge), FillColor);
}

inline color UiHex(uint32_t Value, float Alpha = 1.f)
{
	const float R = static_cast<float>((Value >> 16) & 0xff) / 255.f;
	const float G = static_cast<float>((Value >> 8) & 0xff) / 255.f;
	const float B = static_cast<float>(Value & 0xff) / 255.f;
	return color(R, G, B, Alpha);
}

// Tabs and section labels read as small caps; the model keeps title case so search and menu.cfg
// lookups stay readable.
inline std::wstring UiUpper(std::wstring Value)
{
	if (!Value.empty())
		CharUpperBuffW(Value.data(), static_cast<DWORD>(Value.size()));

	return Value;
}

// Fits a single line into MaxWidth: the text itself when it fits, otherwise the longest prefix that
// fits with a trailing ellipsis, or nothing when even the ellipsis does not fit.
inline std::wstring UiFitText(const std::wstring& Value, float Size, float MaxWidth)
{
	if (MaxWidth <= 0.f)
		return std::wstring();

	if (renderer::measure_text(Value.c_str(), Size).width() <= MaxWidth)
		return Value;

	const wchar_t* const Ellipsis = L"\u2026";
	const float EllipsisWidth = renderer::measure_text(Ellipsis, Size).width();
	size_t Low = 0;
	size_t High = Value.size();

	// Longest prefix whose width plus the ellipsis fits; trailing spaces are trimmed so the ellipsis
	// sits against the last visible glyph.
	while (Low < High)
	{
		const size_t Mid = (Low + High + 1) / 2;
		if (renderer::measure_text(Value.substr(0, Mid).c_str(), Size).width() + EllipsisWidth <= MaxWidth)
			Low = Mid;
		else
			High = Mid - 1;
	}

	if (Low == 0)
		return EllipsisWidth <= MaxWidth ? std::wstring(Ellipsis) : std::wstring();

	std::wstring Prefix = Value.substr(0, Low);
	while (!Prefix.empty() && Prefix.back() == L' ')
		Prefix.pop_back();

	return Prefix + Ellipsis;
}

inline const std::vector<UiTheme>& UiThemes()
{
	static const std::vector<UiTheme> List =
	{
		{
			L"Dark",
			UiHex(0x0d0f13),
			UiHex(0x0a0c10),
			UiHex(0x14181e),
			UiHex(0x191e26),
			UiHex(0x222833),
			UiHex(0x1b212b),
			UiHex(0x262d38),
			UiHex(0xe8ecf3),
			UiHex(0x8b95a7),
			UiHex(0x5b9dff),
			UiHex(0x5b9dff, 0.16f),
			UiHex(0x000000, 0.45f),
			UiHex(0x000000, 0.50f),
			UiHex(0xff6b6b),
			UiHex(0xd94a4a, 0.92f),
			UiHex(0x1a1f27),
			UiHex(0x262d38),
			UiHex(0x2c3442)
		},
		{
			L"Graphite",
			UiHex(0x151515),
			UiHex(0x101010),
			UiHex(0x1c1c1c),
			UiHex(0x232323),
			UiHex(0x2c2c2c),
			UiHex(0x262626),
			UiHex(0x333333),
			UiHex(0xf2f2f2),
			UiHex(0x9c9c9c),
			UiHex(0xc7ccd4),
			UiHex(0xc7ccd4, 0.16f),
			UiHex(0x000000, 0.50f),
			UiHex(0x000000, 0.55f),
			UiHex(0xff6b6b),
			UiHex(0xd94a4a, 0.92f),
			UiHex(0x202020),
			UiHex(0x2c2c2c),
			UiHex(0x3a3a3a)
		},
		{
			L"Midnight",
			UiHex(0x080d18),
			UiHex(0x060a12),
			UiHex(0x0e1728),
			UiHex(0x132039),
			UiHex(0x1b2b49),
			UiHex(0x16223a),
			UiHex(0x20314e),
			UiHex(0xdce8ff),
			UiHex(0x7f93b6),
			UiHex(0x63a3ff),
			UiHex(0x63a3ff, 0.18f),
			UiHex(0x000000, 0.50f),
			UiHex(0x000000, 0.55f),
			UiHex(0xff7070),
			UiHex(0xe05555, 0.92f),
			UiHex(0x101a2d),
			UiHex(0x1b2b49),
			UiHex(0x243a5e)
		},
		{
			L"Cyber",
			UiHex(0x05060a),
			UiHex(0x03040a),
			UiHex(0x0a0f18),
			UiHex(0x0d1522),
			UiHex(0x122033),
			UiHex(0x102236),
			UiHex(0x133a4a),
			UiHex(0xe6feff),
			UiHex(0x6d8fa3),
			UiHex(0x00e5ff),
			UiHex(0x00e5ff, 0.16f),
			UiHex(0x000000, 0.55f),
			UiHex(0x000000, 0.55f),
			UiHex(0xff4d6d),
			UiHex(0xff4d6d, 0.92f),
			UiHex(0x081018),
			UiHex(0x102838),
			UiHex(0x155064)
		},
		{
			L"Light",
			UiHex(0xe9edf4),
			UiHex(0xf2f4f8),
			UiHex(0xffffff),
			UiHex(0xf6f8fb),
			UiHex(0xedf1f7),
			UiHex(0xf4f7fb),
			UiHex(0xdbe1ea),
			UiHex(0x121722),
			UiHex(0x6a7484),
			UiHex(0x2f6fed),
			UiHex(0x2f6fed, 0.14f),
			UiHex(0x1a2436, 0.18f),
			UiHex(0x000000, 0.30f),
			UiHex(0xd93a3a),
			UiHex(0xd93a3a, 0.92f),
			UiHex(0xffffff),
			UiHex(0xedf1f7),
			UiHex(0xdbe1ea)
		},
		{
			L"Arctic",
			UiHex(0xeef4fa),
			UiHex(0xf4f8fc),
			UiHex(0xffffff),
			UiHex(0xf0f6fc),
			UiHex(0xe4eef8),
			UiHex(0xeaf3fb),
			UiHex(0xcfdde9),
			UiHex(0x0d1b26),
			UiHex(0x627b8d),
			UiHex(0x1f7fa8),
			UiHex(0x1f7fa8, 0.14f),
			UiHex(0x1a2436, 0.18f),
			UiHex(0x000000, 0.30f),
			UiHex(0xd93a3a),
			UiHex(0xd93a3a, 0.92f),
			UiHex(0xffffff),
			UiHex(0xe4eef8),
			UiHex(0xcfdde9)
		},
		{
			L"Sand",
			UiHex(0xf3ead9),
			UiHex(0xf8f1e4),
			UiHex(0xfffcf6),
			UiHex(0xf7efe1),
			UiHex(0xefe4d2),
			UiHex(0xfff7ea),
			UiHex(0xded0b8),
			UiHex(0x2a2118),
			UiHex(0x8a7962),
			UiHex(0xb8742f),
			UiHex(0xb8742f, 0.14f),
			UiHex(0x2a2118, 0.18f),
			UiHex(0x000000, 0.30f),
			UiHex(0xc94b3a),
			UiHex(0xc94b3a, 0.92f),
			UiHex(0xfffcf6),
			UiHex(0xefe4d2),
			UiHex(0xded0b8)
		},
		{
			L"Lavender",
			UiHex(0xefecf8),
			UiHex(0xf5f3fb),
			UiHex(0xffffff),
			UiHex(0xf3f0fa),
			UiHex(0xe9e4f6),
			UiHex(0xf7f4ff),
			UiHex(0xd8d1e8),
			UiHex(0x1e1830),
			UiHex(0x7b7093),
			UiHex(0x7c5cff),
			UiHex(0x7c5cff, 0.14f),
			UiHex(0x1e1830, 0.18f),
			UiHex(0x000000, 0.30f),
			UiHex(0xd93a3a),
			UiHex(0xd93a3a, 0.92f),
			UiHex(0xffffff),
			UiHex(0xe9e4f6),
			UiHex(0xd8d1e8)
		},
		{
			L"Amber Ops",
			UiHex(0x070a0b),
			UiHex(0x05080a),
			UiHex(0x0e1414),
			UiHex(0x121a19),
			UiHex(0x1b2624),
			UiHex(0x15201e),
			UiHex(0x2a3a35),
			UiHex(0xf1f0e8),
			UiHex(0x9a9a86),
			UiHex(0xf0a43a),
			UiHex(0xf0a43a, 0.16f),
			UiHex(0x000000, 0.55f),
			UiHex(0x000000, 0.55f),
			UiHex(0xff5b55),
			UiHex(0xcf3f3f, 0.92f),
			UiHex(0x0e1414),
			UiHex(0x1b2624),
			UiHex(0x34463f)
		},
		{
			L"Neon Grid",
			UiHex(0x05060d),
			UiHex(0x03040a),
			UiHex(0x0b0f1a),
			UiHex(0x101728),
			UiHex(0x17233d),
			UiHex(0x122a3a),
			UiHex(0x1d3b54),
			UiHex(0xe8fbff),
			UiHex(0x6f8ca4),
			UiHex(0x00e5ff),
			UiHex(0x00e5ff, 0.15f),
			UiHex(0x000000, 0.58f),
			UiHex(0x000000, 0.58f),
			UiHex(0xff3b6b),
			UiHex(0xd42a5a, 0.92f),
			UiHex(0x0b0f1a),
			UiHex(0x17233d),
			UiHex(0x24506e)
		},
		{
			L"Terminal",
			UiHex(0x030a05),
			UiHex(0x020704),
			UiHex(0x07150c),
			UiHex(0x0a1d11),
			UiHex(0x0f2a18),
			UiHex(0x0c2414),
			UiHex(0x174026),
			UiHex(0xd6ffe0),
			UiHex(0x6d9f7a),
			UiHex(0x49ff83),
			UiHex(0x49ff83, 0.14f),
			UiHex(0x000000, 0.55f),
			UiHex(0x000000, 0.55f),
			UiHex(0xff6464),
			UiHex(0xcf3d3d, 0.92f),
			UiHex(0x07150c),
			UiHex(0x0f2a18),
			UiHex(0x1f5a32)
		},
		{
			L"Porcelain",
			UiHex(0xf4f1ea),
			UiHex(0xfbf8f2),
			UiHex(0xfffdf8),
			UiHex(0xf2ede2),
			UiHex(0xebe4d6),
			UiHex(0xf6f1e7),
			UiHex(0xd9d1c2),
			UiHex(0x24211b),
			UiHex(0x7b7467),
			UiHex(0xb5412f),
			UiHex(0xb5412f, 0.12f),
			UiHex(0x1a1610, 0.16f),
			UiHex(0x000000, 0.28f),
			UiHex(0xc5302a),
			UiHex(0xb51f1a, 0.92f),
			UiHex(0xfffdf8),
			UiHex(0xefe6d8),
			UiHex(0xd9d1c2)
		},
		{
			L"Vapor",
			UiHex(0x0b0714),
			UiHex(0x08050f),
			UiHex(0x150d24),
			UiHex(0x1c1230),
			UiHex(0x2b1b4a),
			UiHex(0x24173a),
			UiHex(0x3c2a5c),
			UiHex(0xf3ecff),
			UiHex(0xa08bb8),
			UiHex(0xff5fc8),
			UiHex(0xff5fc8, 0.15f),
			UiHex(0x000000, 0.55f),
			UiHex(0x000000, 0.55f),
			UiHex(0xff6b9a),
			UiHex(0xd94277, 0.92f),
			UiHex(0x150d24),
			UiHex(0x2b1b4a),
			UiHex(0x5a3c80)
		},
		{
			L"Fixpack",
			UiHex(0x07080a),
			UiHex(0x040507),
			UiHex(0x0b0d11),
			UiHex(0x0d1015),
			UiHex(0x181c23),
			UiHex(0x14181f),
			UiHex(0x2b303a),
			UiHex(0xeef0f5),
			UiHex(0xaab1be),
			UiHex(0xff5151),
			UiHex(0xff5151, 0.14f),
			UiHex(0x000000, 0.55f),
			UiHex(0x000000, 0.55f),
			UiHex(0xff6b6b),
			UiHex(0xd94a4a, 0.92f),
			UiHex(0x0b0d11),
			UiHex(0x1a1f27),
			UiHex(0x303744)
		}
	};

	return List;
}

// Powerlay palette: near-black glass, coral accent, muted steel text. Selected by the shell in
// windowed overlay mode so the in-game menu does not inherit a desktop theme.
inline const UiTheme& UiFixpackTheme()
{
	static const UiTheme Theme =
	{
		L"Fixpack",
		UiHex(0x07080a),          // Window
		UiHex(0x040507),          // Workspace
		UiHex(0x0b0d11),          // Panel
		UiHex(0x0d1015),          // Header
		UiHex(0x181c23),          // TabHover
		UiHex(0x14181f),          // TabActive
		UiHex(0x2b303a),          // Border
		UiHex(0xeef0f5),          // Text
		UiHex(0xaab1be),          // Muted
		UiHex(0xff5151),          // Accent
		UiHex(0xff5151, 0.14f),   // AccentSoft
		UiHex(0x000000, 0.55f),   // Shadow
		UiHex(0x000000, 0.55f),   // Overlay
		UiHex(0xff6b6b),          // Danger
		UiHex(0xd94a4a, 0.92f),   // CloseHover
		UiHex(0x0b0d11),          // Menu
		UiHex(0x1a1f27),          // MenuHover
		UiHex(0x303744)           // MenuBorder
	};

	return Theme;
}
