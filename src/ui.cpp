#include "ui.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <cwchar>

#include <dwmapi.h>


#pragma comment(lib, "dwmapi.lib")

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif

#ifndef DWMWA_SYSTEMBACKDROP_TYPE
#define DWMWA_SYSTEMBACKDROP_TYPE 38
#endif

namespace
{
	struct ColorRole
	{
		const wchar_t* Name;
		color UiTheme::* Field;
	};

	const ColorRole ColorRoles[] =
	{
		{ L"Accent", &UiTheme::Accent },
		{ L"Panel", &UiTheme::Panel },
		{ L"Header", &UiTheme::Header },
		{ L"Tab active", &UiTheme::TabActive },
		{ L"Border", &UiTheme::Border },
		{ L"Text", &UiTheme::Text },
		{ L"Muted", &UiTheme::Muted },
		{ L"Workspace", &UiTheme::Workspace },
		{ L"Menu", &UiTheme::Menu }
	};

	color HsvToRgb(float Hue, float Sat, float Val)
	{
		Hue = Hue - std::floor(Hue);
		const float C = Val * Sat;
		const float X = C * (1.f - std::fabs(std::fmod(Hue * 6.f, 2.f) - 1.f));
		const float M = Val - C;
		float R = 0.f;
		float G = 0.f;
		float B = 0.f;

		switch (static_cast<int>(Hue * 6.f) % 6)
		{
		case 0:
			R = C;
			G = X;
			break;
		case 1:
			R = X;
			G = C;
			break;
		case 2:
			G = C;
			B = X;
			break;
		case 3:
			G = X;
			B = C;
			break;
		case 4:
			R = X;
			B = C;
			break;
		default:
			R = C;
			B = X;
			break;
		}

		return color(R + M, G + M, B + M, 1.f);
	}

	void RgbToHsv(color Value, float& Hue, float& Sat, float& Val)
	{
		const float Max = std::max({ Value.r, Value.g, Value.b });
		const float Min = std::min({ Value.r, Value.g, Value.b });
		const float Delta = Max - Min;

		Val = Max;
		Sat = Max <= 0.f ? 0.f : Delta / Max;

		if (Delta <= 0.0001f)
		{
			Hue = 0.f;
			return;
		}

		if (Max == Value.r)
			Hue = std::fmod((Value.g - Value.b) / Delta + 6.f, 6.f);
		else if (Max == Value.g)
			Hue = (Value.b - Value.r) / Delta + 2.f;
		else
			Hue = (Value.r - Value.g) / Delta + 4.f;

		Hue /= 6.f;
	}

	rect IntersectRect(rect Left, rect Right)
	{
		const float L = std::max(Left.left, Right.left);
		const float T = std::max(Left.top, Right.top);
		const float R = std::min(Left.right, Right.right);
		const float B = std::min(Left.bottom, Right.bottom);

		if (R <= L || B <= T)
			return rect();

		return rect(L, T, R, B);
	}

	rect LerpRect(rect From, rect To, float T)
	{
		return rect(
			From.left + (To.left - From.left) * T,
			From.top + (To.top - From.top) * T,
			From.right + (To.right - From.right) * T,
			From.bottom + (To.bottom - From.bottom) * T);
	}

	std::vector<rect> SubtractRect(const std::vector<rect>& Rects, rect Cut)
	{
		std::vector<rect> Result;
		Result.reserve(Rects.size() + 4);

		for (rect R : Rects)
		{
			const rect Overlap = IntersectRect(R, Cut);

			if (Overlap.width() <= 0.f || Overlap.height() <= 0.f)
			{
				Result.push_back(R);
				continue;
			}

			if (R.top < Overlap.top)
				Result.push_back(rect(R.left, R.top, R.right, Overlap.top));

			if (R.bottom > Overlap.bottom)
				Result.push_back(rect(R.left, Overlap.bottom, R.right, R.bottom));

			if (R.left < Overlap.left)
				Result.push_back(rect(R.left, Overlap.top, Overlap.left, Overlap.bottom));

			if (R.right > Overlap.right)
				Result.push_back(rect(Overlap.right, Overlap.top, R.right, Overlap.bottom));
		}

		return Result;
	}

	const DockZone GuideZones[5] =
	{
		DockZone::Center,
		DockZone::Left,
		DockZone::Right,
		DockZone::Top,
		DockZone::Bottom
	};

	color WithAlpha(color Value, float Alpha)
	{
		Value.a = std::clamp(Value.a * Alpha, 0.f, 1.f);
		return Value;
	}

	// Surfaces that overlap other panels (menus, popovers, modals) ignore the glass alpha so the
	// text underneath cannot bleed through them.
	color Opaque(color Value)
	{
		Value.a = 1.f;
		return Value;
	}

	// Overlay floating-window header, right to left: close, maximize, minimize (always), then on
	// headers at least UiHeaderToolsMinWidth wide the settings and layout buttons and the search field.
	// Button rects, the search rect and the tab row's reserved inset all derive from these numbers.
	constexpr float HeaderButton = 24.f;
	constexpr float HeaderButtonGap = 2.f;
	constexpr float HeaderEdge = 6.f;
	constexpr float HeaderToolGap = 10.f;
	constexpr float HeaderSearchGap = 8.f;
	constexpr float HeaderTabGap = 8.f;
	constexpr int HeaderWindowSlots = 3;
	constexpr int HeaderSlots = 5;

	// Distance from the header's right edge to the right edge of a button slot, in DIPs.
	float HeaderSlotRight(int Slot)
	{
		return HeaderEdge + static_cast<float>(Slot) * (HeaderButton + HeaderButtonGap) +
			(Slot >= HeaderWindowSlots ? HeaderToolGap - HeaderButtonGap : 0.f);
	}

	// Width the controls occupy from the header's right edge, in DIPs.
	float HeaderControlsWidth(bool Tools, bool Search)
	{
		float Width = HeaderSlotRight((Tools ? HeaderSlots : HeaderWindowSlots) - 1) + HeaderButton;

		if (Tools && Search)
			Width += HeaderSearchGap + UiSearchWidth;

		return Width;
	}

	// Position of X along a slider track as 0..1.
	float SliderFraction(rect Slider, float X)
	{
		return std::clamp((X - Slider.left) / std::max(1.f, Slider.width()), 0.f, 1.f);
	}

	const wchar_t* ZoneName(DockZone Zone)
	{
		switch (Zone)
		{
		case DockZone::Center:
			return L"center";
		case DockZone::Left:
			return L"left";
		case DockZone::Right:
			return L"right";
		case DockZone::Top:
			return L"top";
		case DockZone::Bottom:
			return L"bottom";
		case DockZone::TopLeft:
			return L"topleft";
		case DockZone::TopRight:
			return L"topright";
		case DockZone::BottomLeft:
			return L"bottomleft";
		case DockZone::BottomRight:
			return L"bottomright";
		default:
			return L"none";
		}
	}

	std::wstring ReadShellClipboard()
	{
		std::wstring Text;

		if (!OpenClipboard(GetActiveWindow()))
			return Text;

		if (HANDLE Data = GetClipboardData(CF_UNICODETEXT))
		{
			if (const wchar_t* Source = static_cast<const wchar_t*>(GlobalLock(Data)))
			{
				for (const wchar_t* Cursor = Source; *Cursor; Cursor++)
					Text.push_back(*Cursor == L'\t' ? L' ' : *Cursor);

				GlobalUnlock(Data);
			}
		}

		CloseClipboard();
		Text.erase(std::remove_if(Text.begin(), Text.end(), [](wchar_t Character) { return Character < 32; }), Text.end());
		return Text;
	}

	void WriteShellClipboard(const std::wstring& Text)
	{
		if (!OpenClipboard(GetActiveWindow()))
			return;

		EmptyClipboard();
		const size_t Bytes = (Text.size() + 1) * sizeof(wchar_t);

		if (HGLOBAL Memory = GlobalAlloc(GMEM_MOVEABLE, Bytes))
		{
			if (void* Target = GlobalLock(Memory))
			{
				std::memcpy(Target, Text.c_str(), Bytes);
				GlobalUnlock(Memory);

				if (!SetClipboardData(CF_UNICODETEXT, Memory))
					GlobalFree(Memory);
			}
			else
			{
				GlobalFree(Memory);
			}
		}

		CloseClipboard();
	}
}


void UiShell::Initialize(HWND InWindow)
{
	Window = InWindow;

	// The shell is full of small curved shapes (radio rings, 4 px track caps, knobs, scrollbar ends,
	// grip dots). At 4x each edge pixel has only five coverage levels, which turns a 2 px radius into a
	// notch or a nub; 8x gives nine and reads round. Falls back to the highest supported count.
	renderer::set_multisampling(8);

	const std::vector<UiTheme>& Themes = UiThemes();
	if (!Themes.empty())
	{
		ThemeIndex = 0;
		ThemeBase = Themes[0];
		Theme = ThemeBase;
	}

	ApplyGlass();
}

const UiTheme& UiShell::CurrentTheme() const
{
	return Theme;
}

void UiShell::SetTheme(int Index)
{
	const std::vector<UiTheme>& Themes = UiThemes();
	if (Index < 0 || Index >= static_cast<int>(Themes.size()))
		return;

	ThemeIndex = Index;
	ThemeOrigin = Index;
	ThemeBase = Themes[static_cast<size_t>(Index)];
	Theme = ThemeBase;
	ApplyGlass();
}

void UiShell::SetGroupBackdrop(std::function<void(const rect&, const UiTheme&, float)> Painter)
{
	GroupBackdrop = std::move(Painter);
}

void UiShell::SetGroupForeground(std::function<void(const rect&, const UiTheme&, float)> Painter)
{
	GroupForeground = std::move(Painter);
}

void UiShell::SetWindowOverlay(std::function<void()> Painter)
{
	WindowOverlay = std::move(Painter);
}

void UiShell::AddSettingsToggle(std::wstring Label, std::function<bool()> Get, std::function<void(bool)> Set)
{
	SettingsToggles.push_back({ std::move(Label), std::move(Get), std::move(Set) });
}

void UiShell::InitializeExternal(HWND InWindow, float InScale, bool InWindowed)
{
	Window = InWindow;
	Overlay = true;
	OverlayWindowed = InWindowed;
	OverlayScale = InScale > 0.f ? InScale : 0.f;

	// The host's renderer is already created in external mode; multisampling would rebuild the
	// game's swap-chain targets, which the overlay does not own.

	const std::vector<UiTheme>& Themes = UiThemes();
	if (InWindowed)
	{
		// The overlay ships with its own palette instead of the windowed shell's themes; find its
		// entry in the gallery so the settings card highlights the active style.
		ThemeIndex = 0;
		for (size_t Index = 0; Index < Themes.size(); Index++)
		{
			if (std::wstring(Themes[Index].Name) == L"Fixpack")
			{
				ThemeIndex = static_cast<int>(Index);
				ThemeOrigin = ThemeIndex;
				break;
			}
		}
		ThemeBase = UiFixpackTheme();
		Theme = ThemeBase;
		// One floating group: no "+" affordances, no app bar, no new-panel actions.
		PanelCreation = false;
	}
	else if (!Themes.empty())
	{
		ThemeIndex = 0;
		ThemeBase = Themes[0];
		Theme = ThemeBase;
	}

	// Drawn over live game output: near-opaque panels, dim veil so the game stays readable behind.
	GlassMode = true;
	GlassTint = 0.80f;
	SurfaceOpacity = 0.80f;
	ApplyGlass();
}

void UiShell::SetExternalSize(float Width, float Height)
{
	ExternalSize = vec2(std::max(Width, 1.f), std::max(Height, 1.f));
	// Hosts query ClientArea() right after a resize (and before the next Frame); the overlay's
	// client surface is exactly the external size, so publish it now instead of one frame late.
	if (Overlay)
		ClientSize = ExternalSize;
}

void UiShell::SetOverlayCloseHandler(std::function<void()> Handler)
{
	OverlayClose = std::move(Handler);
}

void UiShell::SetDefaultTabRules(const UiTabRules& Rules)
{
	DefaultTabRules = Rules;
}

void UiShell::SetPanelTabRules(const std::wstring& PanelTitle, const UiTabRules& Rules)
{
	const int Panel = FindPanelByTitle(PanelTitle);
	if (Panel < 0 || Panel >= static_cast<int>(Workspace.Panels.size()))
		return;

	const int Group = Workspace.Panels[Panel].Group;
	if (Group >= 0)
		GroupTabRules[Group] = Rules;
}

bool UiShell::IsReady() const
{
	return Ready;
}

int UiShell::FindPanelByTitle(const std::wstring& PanelTitle) const
{
	for (size_t Index = 0; Index < Workspace.Panels.size(); Index++)
	{
		if (Workspace.Panels[Index].Open && Workspace.Panels[Index].Title == PanelTitle)
			return static_cast<int>(Index);
	}

	return -1;
}

UiTabRules UiShell::RulesForGroup(int Group) const
{
	const auto Found = GroupTabRules.find(Group);
	return Found != GroupTabRules.end() ? Found->second : DefaultTabRules;
}

vec2 UiShell::ClientArea() const
{
	return ClientSize;
}

rect UiShell::PrimaryGroupBounds() const
{
	if (ActiveGroup >= 0 && ActiveGroup < static_cast<int>(Workspace.Groups.size()) &&
		Workspace.Groups[ActiveGroup].InUse)
		return Workspace.Groups[ActiveGroup].Bounds;

	for (int Ref : Workspace.WindowOrder)
	{
		if (Ref >= 0 && Ref < static_cast<int>(Workspace.Groups.size()) && Workspace.Groups[Ref].InUse)
			return Workspace.Groups[Ref].Bounds;
	}

	return WorkspaceRect;
}

color UiShell::AccentColor() const
{
	return Theme.Accent;
}

void UiShell::SetStartupLayout(std::vector<UiPanelInit> Panels)
{
	StartupPanels = std::move(Panels);
	StartupLayoutSet = true;
}

int UiShell::OpenPanel(UiPanelInit Panel)
{
	if (!Ready)
	{
		StartupPanels.push_back(std::move(Panel));
		return -1;
	}

	int Group = -1;
	if (Panel.Floating)
	{
		rect Bounds = Panel.FloatBounds;
		if (Bounds.width() < 10.f || Bounds.height() < 10.f)
			Bounds = rect(120.f, 120.f, 480.f, 400.f);
		Group = Workspace.CreateFloatingGroup(Bounds);
	}
	else
	{
		if (Workspace.Root < 0)
			Workspace.EnsureGroup(WorkspaceRect);
		Group = Workspace.DefaultGroup();
	}

	const int Created = CreatePanelWithContent(Panel.Title, Group, Panel.Activate, Panel.Build);
	if (Created < 0)
		return -1;

	if (!Panel.Floating && Panel.Zone != DockZone::Center && Created < static_cast<int>(Workspace.Panels.size()) &&
		Workspace.Panels[Created].Group >= 0)
	{
		Workspace.DockPanel(Created, Group, Panel.Zone, 0);
		if (Panel.Share != 0.5f)
			Workspace.SetGroupShare(Workspace.Panels[Created].Group, Panel.Share);
	}

	ActiveGroup = Created < static_cast<int>(Workspace.Panels.size()) && Workspace.Panels[Created].Group >= 0
		? Workspace.Panels[Created].Group : Group;
	return Created;
}

void UiShell::SetTitle(std::wstring Value)
{
	if (!Value.empty())
		Title = std::move(Value);
}

void UiShell::SetDefaultPanelBuild(std::function<void(PanelContent&)> Build)
{
	DefaultBuild = std::move(Build);
}

void UiShell::SetPanelCreationEnabled(bool Enabled)
{
	PanelCreation = Enabled;
}

void UiShell::SetSearchEnabled(bool Enabled)
{
	SearchEnabled = Enabled;

	if (!Enabled)
	{
		SearchFocused = false;
		SearchCaret = 0;
		SearchAnchor = -1;
		SearchDragging = false;
		SearchQuery.clear();
		SearchResults.clear();
		SearchIndexBuilt = false;
	}
}

void UiShell::SetStatusText(std::wstring Text)
{
	StatusText = std::move(Text);
}

void UiShell::SetFooterHint(std::wstring Text)
{
	FooterHint = std::move(Text);
}

void UiShell::SetAppBarAction(UiIcon Icon, std::wstring Label, std::function<void()> OnClick)
{
	AppBarIcon = Icon;
	AppBarLabel = std::move(Label);
	AppBarClick = std::move(OnClick);
}

void UiShell::SetAppBarLabel(std::wstring Label)
{
	AppBarLabel = std::move(Label);
}

void UiShell::RefreshPanels(const std::wstring& Title)
{
	PendingRefresh.push_back(Title);
}

bool UiShell::ActivatePanel(const std::wstring& Title)
{
	for (int Panel = 0; Panel < static_cast<int>(Workspace.Panels.size()); Panel++)
	{
		if (!Workspace.Panels[Panel].Open || Workspace.Panels[Panel].Title != Title)
			continue;

		const int Group = Workspace.Panels[Panel].Group;
		if (Group < 0)
			return false;

		Workspace.ActivatePanel(Group, Panel);
		ActiveGroup = Group;
		return true;
	}

	return false;
}

void UiShell::EnsureStartup()
{
	const font_id Fallbacks[] =
	{
		font_id::segoe_ui,
		font_id::segoe_ui_semibold,
		font_id::tahoma,
		font_id::consolas,
		font_id::arial,
		font_id::roboto
	};

	for (font_id Id : Fallbacks)
	{
		if (renderer::set_font(Id))
			break;
	}

	// The startup layout needs the real workspace rect; with an empty rect every group
	// animated in from the window's top-left corner.
	UpdateMetrics();

	std::vector<UiPanelInit> Layout = StartupPanels;

	if (Layout.empty() && !StartupLayoutSet)
	{
		// Nothing registered by the host: one empty panel keeps the shell usable.
		UiPanelInit Default;
		Default.Title = L"Panel";
		Default.Zone = DockZone::Center;
		Layout.push_back(Default);
	}

	std::vector<int> Created;

	for (size_t Index = 0; Index < Layout.size(); Index++)
	{
		UiPanelInit& Definition = Layout[Index];
		int TargetGroup = -1;

		if (Definition.Floating)
		{
			rect Bounds = Definition.FloatBounds;

			if (Bounds.width() < 10.f || Bounds.height() < 10.f)
				Bounds = rect(120.f, 120.f, 480.f, 400.f);

			TargetGroup = Workspace.CreateFloatingGroup(Bounds);
		}
		else
		{
			// A panel that joins an existing group must not create the root dock group first;
			// otherwise a layout made only of floating groups leaves an empty full-screen group
			// behind (visible as a bare full-screen panel with a header strip).
			if (Definition.RelativeTo >= 0 && Definition.RelativeTo < static_cast<int>(Created.size()))
			{
				const int RelativePanel = Created[Definition.RelativeTo];

				if (RelativePanel >= 0 && RelativePanel < static_cast<int>(Workspace.Panels.size()))
					TargetGroup = Workspace.Panels[RelativePanel].Group;
			}

			if (TargetGroup < 0)
			{
				if (OverlayWindowed)
				{
					const float Width = std::min(720.f * Scale, WorkspaceRect.width() * 0.8f);
					const float Height = std::min(460.f * Scale, WorkspaceRect.height() * 0.8f);
					const float Left = std::round((WorkspaceRect.left + WorkspaceRect.right - Width) * 0.5f);
					const float Top = std::round((WorkspaceRect.top + WorkspaceRect.bottom - Height) * 0.5f);
					TargetGroup = Workspace.CreateFloatingGroup(rect(Left, Top, Left + Width, Top + Height));
				}
				else
				{
					if (Workspace.Root < 0)
						Workspace.EnsureGroup(WorkspaceRect);

					TargetGroup = Workspace.DefaultGroup();
				}
			}
		}

		const int Panel = CreatePanelWithContent(Definition.Title, TargetGroup, Definition.Activate, Definition.Build);
		Created.push_back(Panel);

		if (!Definition.Floating && Index > 0 && Definition.Zone != DockZone::Center && Panel >= 0 && TargetGroup >= 0)
		{
			Workspace.DockPanel(Panel, TargetGroup, Definition.Zone, 0);

			// The panel's own share of the split it just created (0.5 keeps the default half split).
			if (Definition.Share != 0.5f && Panel < static_cast<int>(Workspace.Panels.size()) && Workspace.Panels[Panel].Group >= 0)
				Workspace.SetGroupShare(Workspace.Panels[Panel].Group, Definition.Share);
		}
	}

	if (!Created.empty() && Created[0] >= 0 && Created[0] < static_cast<int>(Workspace.Panels.size()))
		ActiveGroup = Workspace.Panels[Created[0]].Group;

	if (ActiveGroup < 0)
		ActiveGroup = Workspace.DefaultGroup();

	PanelCounter = static_cast<int>(Created.size());
	Ready = true;
}

int UiShell::CreatePanelWithContent(const std::wstring& Title, int Group, bool Activate, const std::function<void(PanelContent&)>& Build)
{
	const int Panel = Workspace.CreatePanel(Title, Group, Activate);

	if (Panel >= 0)
		EnsurePanelContent(Panel, Build);

	return Panel;
}

void UiShell::EnsurePanelContent(int Panel, const std::function<void(PanelContent&)>& Build)
{
	if (Panel < 0)
		return;

	if (FocusedPanel == Panel)
		ClearContentFocus();

	if (OpenDropPanel == Panel)
	{
		OpenDropPanel = -1;
		OpenDropNode = -1;
	}

	if (Panel >= static_cast<int>(PanelContents.size()))
	{
		PanelContents.resize(Workspace.Panels.size());
		PanelBuilds.resize(Workspace.Panels.size());
	}

	PanelBuilds[Panel] = Build;

	std::unique_ptr<PanelContent> Content = std::make_unique<PanelContent>();

	// No Build callback means an empty panel: the library never invents content.
	if (Build)
		Build(*Content);

	// A refresh rebuilds the nodes; keep what the user arranged (scroll, open sections, selection).
	if (PanelContents[Panel])
		Content->AdoptViewState(*PanelContents[Panel]);

	PanelContents[Panel] = std::move(Content);
}

PanelContent* UiShell::ContentForPanel(int Panel)
{
	if (Panel < 0 || Panel >= static_cast<int>(PanelContents.size()))
		return nullptr;

	return PanelContents[Panel].get();
}

bool UiShell::IsLiveContent(const PanelContent* Content) const
{
	if (Content == nullptr)
		return false;

	for (const std::unique_ptr<PanelContent>& Item : PanelContents)
		if (Item.get() == Content)
			return true;
	return false;
}

bool UiShell::IsContentVisible(const PanelContent* Content) const
{
	if (Content == nullptr)
		return false;

	for (int Panel = 0; Panel < static_cast<int>(PanelContents.size()); Panel++)
	{
		if (PanelContents[static_cast<size_t>(Panel)].get() != Content)
			continue;

		if (Panel >= static_cast<int>(Workspace.Panels.size()))
			return false;

		const PanelItem& Item = Workspace.Panels[static_cast<size_t>(Panel)];
		if (!Item.Open || Item.Group < 0 || Item.Group >= static_cast<int>(Workspace.Groups.size()))
			return false;

		const GroupItem& Group = Workspace.Groups[static_cast<size_t>(Item.Group)];
		if (!Group.InUse || Group.Collapsed)
			return false;

		// A tab stack draws only its active panel; a single pane (standalone or container child)
		// draws its content whenever the group is open.
		return Group.Panels.size() <= 1 || Group.Active == Panel;
	}

	return false;
}

int UiShell::ActivePanel(int Group) const
{
	if (Group < 0 || Group >= static_cast<int>(Workspace.Groups.size()) || !Workspace.Groups[Group].InUse)
		return -1;

	return Workspace.Groups[Group].Active;
}

PanelContent* UiShell::ActiveContent(int Group)
{
	return ContentForPanel(ActivePanel(Group));
}

rect UiShell::GroupContentBounds(int Group) const
{
	if (Group < 0 || Group >= static_cast<int>(Workspace.Groups.size()) || !Workspace.Groups[Group].InUse)
		return rect();

	const GroupItem& Item = Workspace.Groups[Group];
	const float Top = Item.Header.height() > 1.f ? Item.Header.bottom : Item.Bounds.top;
	float Bottom = Item.Bounds.bottom;

	// A standalone floating window carries the status strip; container panes leave the rows to
	// their own content so a split does not stack duplicate footers.
	if (OverlayWindowed && Item.Container < 0)
		Bottom -= UiFooterHeight * Scale;

	return rect(Item.Bounds.left, Top, Item.Bounds.right, std::max(Top, Bottom));
}

rect UiShell::SearchRect(int Group) const
{
	if (!OverlayWindowed || !SearchEnabled || Group < 0 || Group >= static_cast<int>(Workspace.Groups.size()) ||
		!Workspace.Groups[Group].InUse)
		return rect();

	const GroupItem& Item = Workspace.Groups[Group];
	const rect Rects = OverlayRectsRect(Group);

	if (Item.Container >= 0 || Rects.width() <= 0.f)
		return rect();

	const float Height = UiSearchHeight * Scale;
	const float Right = Rects.left - HeaderSearchGap * Scale;
	const float Left = Right - UiSearchWidth * Scale;
	const float Top = std::round(Item.Header.center().y - Height * 0.5f);
	return UiSnap(rect(Left, Top, Right, Top + Height));
}

bool UiShell::SearchPopupOpen() const
{
	return OverlayWindowed && SearchEnabled && SearchFocused && !SearchQuery.empty() && ActiveGroup >= 0;
}

rect UiShell::SearchPopupRect() const
{
	const rect Field = SearchRect(ActiveGroup);
	if (Field.width() <= 0.f)
		return rect();

	const int Rows = std::clamp(static_cast<int>(SearchResults.size()), 0, 8);
	const float RowHeight = 25.f * Scale;
	const float Height = static_cast<float>(std::max(Rows, 1)) * RowHeight + 8.f * Scale;
	const float Width = std::max(Field.width(), 320.f * Scale);
	const float Left = Field.left;
	const float Right = std::min(ClientSize.x - 8.f * Scale, Left + Width);

	return rect(Left, Field.bottom + 4.f * Scale, Right, Field.bottom + 4.f * Scale + Height);
}

static bool ContainsWideNoCase(const std::wstring& Haystack, const std::wstring& Needle)
{
	if (Needle.empty())
		return true;

	const size_t Length = Needle.size();

	for (size_t Index = 0; Index + Length <= Haystack.size(); Index++)
	{
		if (_wcsnicmp(Haystack.c_str() + Index, Needle.c_str(), Length) == 0)
			return true;
	}

	return false;
}

void UiShell::BuildSearchIndex()
{
	SearchIndex.clear();
	SearchIndexBuilt = true;

	for (int Panel = 0; Panel < static_cast<int>(Workspace.Panels.size()); Panel++)
	{
		if (!Workspace.Panels[Panel].Open)
			continue;

		const std::wstring Title = Workspace.Panels[Panel].Title;
		SearchHit TitleHit;
		TitleHit.Panel = Panel;
		TitleHit.Label = Title;
		SearchIndex.push_back(TitleHit);

		PanelContent* Content = ContentForPanel(Panel);
		if (!Content)
			continue;

		for (int Index = 0; Index < Content->NodeCount(); Index++)
		{
			const UiNode& Item = Content->Node(Index);

			if (!Item.Visible)
				continue;

			std::wstring Label = Item.SearchLabel;

			if (Label.empty())
			{
				switch (Item.Kind)
				{
				case UiNodeKind::Button:
				case UiNodeKind::Toggle:
				case UiNodeKind::Checkbox:
				case UiNodeKind::Radio:
				case UiNodeKind::Slider:
				case UiNodeKind::Dropdown:
				case UiNodeKind::Collapsible:
					Label = Item.Text;
					break;
				case UiNodeKind::Input:
					Label = Item.Placeholder.empty() ? Item.Text : Item.Placeholder;
					break;
				case UiNodeKind::Text:
					// Section headings and captions only; live readouts are values, not features.
					if (Item.Style.FontSize <= 12.f)
						Label = Item.Text;
					break;
				default:
					break;
				}
			}

			if (Label.empty() || Label.size() > 72)
				continue;

			if (Label.find_first_not_of(L"0123456789 .,:%/()+-x") == std::wstring::npos)
				continue;

			bool Duplicate = false;
			for (const SearchHit& Existing : SearchIndex)
			{
				if (Existing.Panel == Panel && Existing.Label == Label)
				{
					Duplicate = true;
					break;
				}
			}

			if (Duplicate)
				continue;

			SearchHit Hit;
			Hit.Panel = Panel;
			Hit.Node = Index;
			Hit.Label = std::move(Label);
			SearchIndex.push_back(std::move(Hit));
		}
	}
}

void UiShell::RefreshSearch()
{
	SearchResults.clear();
	SearchSelection = 0;

	if (SearchQuery.empty())
		return;

	for (int Index = 0; Index < static_cast<int>(SearchIndex.size()); Index++)
	{
		if (ContainsWideNoCase(SearchIndex[static_cast<size_t>(Index)].Label, SearchQuery))
			SearchResults.push_back(Index);
	}
}

void UiShell::FocusSearch()
{
	if (!SearchEnabled || !OverlayWindowed)
		return;

	ClearContentFocus();
	SearchFocused = true;
	SearchQuery.clear();
	SearchCaret = 0;
	SearchAnchor = -1;
	SearchResults.clear();
	SearchSelection = 0;

	if (!SearchIndexBuilt)
		BuildSearchIndex();
}

void UiShell::BeginSearchEdit()
{
	if (!SearchEnabled || !OverlayWindowed)
		return;

	ClearContentFocus();
	SearchFocused = true;
	SearchCaret = std::clamp(SearchCaret, 0, static_cast<int>(SearchQuery.size()));
	SearchAnchor = -1;

	if (!SearchIndexBuilt)
		BuildSearchIndex();
}

float UiShell::SearchTextOffset(int Group) const
{
	const rect Field = SearchRect(Group);
	if (Field.width() <= 0.f)
		return 0.f;

	const float Size = 11.5f * Scale;
	const float Visible = std::max(1.f, Field.width() - 28.f * Scale);
	const int Caret = std::clamp(SearchCaret, 0, static_cast<int>(SearchQuery.size()));
	const std::wstring Prefix = SearchQuery.substr(0, static_cast<size_t>(Caret));
	return std::max(0.f, renderer::measure_text(Prefix.c_str(), Size).width() - Visible);
}

int UiShell::SearchCaretAt(int Group, vec2 Point) const
{
	const rect Field = SearchRect(Group);
	if (Field.width() <= 0.f)
		return 0;

	const float Size = 11.5f * Scale;
	const float Offset = (SearchFocused && ActiveGroup == Group) ? SearchTextOffset(Group) : 0.f;
	const float LocalX = Point.x - (Field.left + 22.f * Scale) + Offset;
	int Best = 0;
	float BestDistance = 1e9f;
	std::wstring Prefix;
	Prefix.reserve(SearchQuery.size());

	for (int Index = 0; Index <= static_cast<int>(SearchQuery.size()); Index++)
	{
		Prefix.assign(SearchQuery, 0, static_cast<size_t>(Index));
		const float Distance = std::fabs(renderer::measure_text(Prefix.c_str(), Size).width() - LocalX);

		if (Distance < BestDistance)
		{
			BestDistance = Distance;
			Best = Index;
		}
	}

	return Best;
}

std::wstring UiShell::SearchSelected() const
{
	const int Length = static_cast<int>(SearchQuery.size());
	if (SearchAnchor < 0)
		return std::wstring();

	const int Start = std::clamp(std::min(SearchAnchor, SearchCaret), 0, Length);
	const int End = std::clamp(std::max(SearchAnchor, SearchCaret), 0, Length);
	return SearchQuery.substr(static_cast<size_t>(Start), static_cast<size_t>(End - Start));
}

void UiShell::SearchEraseSelection()
{
	if (SearchAnchor < 0)
	{
		SearchCaret = std::clamp(SearchCaret, 0, static_cast<int>(SearchQuery.size()));
		return;
	}

	const int Length = static_cast<int>(SearchQuery.size());
	const int Start = std::clamp(std::min(SearchAnchor, SearchCaret), 0, Length);
	const int End = std::clamp(std::max(SearchAnchor, SearchCaret), 0, Length);
	SearchQuery.erase(static_cast<size_t>(Start), static_cast<size_t>(End - Start));
	SearchCaret = Start;
	SearchAnchor = -1;
}

void UiShell::SearchInsert(const std::wstring& Text)
{
	SearchEraseSelection();
	SearchCaret = std::clamp(SearchCaret, 0, static_cast<int>(SearchQuery.size()));

	const int Room = 40 - static_cast<int>(SearchQuery.size());
	if (Text.empty())
	{
		RefreshSearch();
		return;
	}

	if (Room <= 0)
		return;

	const size_t Count = std::min(Text.size(), static_cast<size_t>(Room));
	SearchQuery.insert(static_cast<size_t>(SearchCaret), Text, 0, Count);
	SearchCaret += static_cast<int>(Count);
	SearchAnchor = -1;
	RefreshSearch();
}

int UiShell::SearchHitAt(vec2 Point) const
{
	if (!SearchPopupOpen())
		return -1;

	const rect Popup = SearchPopupRect();

	if (Popup.width() <= 0.f || !PointInRect(Popup, Point))
		return -1;

	const int Rows = std::clamp(static_cast<int>(SearchResults.size()), 0, 8);
	if (Rows <= 0)
		return -1;

	const float RowHeight = 25.f * Scale;
	const int Row = static_cast<int>((Point.y - Popup.top - 4.f * Scale) / RowHeight);
	return Row >= 0 && Row < Rows ? Row : -1;
}

void UiShell::JumpToSearchHit(int Index)
{
	if (Index < 0 || Index >= static_cast<int>(SearchResults.size()))
		return;

	const SearchHit Hit = SearchIndex[static_cast<size_t>(SearchResults[static_cast<size_t>(Index)])];

	if (Hit.Panel < 0 || Hit.Panel >= static_cast<int>(Workspace.Panels.size()) || !Workspace.Panels[Hit.Panel].Open)
		return;

	const int Group = Workspace.Panels[Hit.Panel].Group;
	if (Group < 0)
		return;

	Workspace.ActivatePanel(Group, Hit.Panel);
	ActiveGroup = Group;

	if (Hit.Node >= 0)
	{
		if (PanelContent* Content = ContentForPanel(Hit.Panel))
		{
			// An inactive tab is not laid out every frame, so its node bounds are stale. Lay it out
			// against the target group now, then scroll the owning container.
			Content->Layout(GroupContentBounds(Group), Scale);

			if (Hit.Node < Content->NodeCount())
				Content->ScrollToNode(Hit.Node);
		}
	}

	SearchFlashPanel = Hit.Panel;
	SearchFlashNode = Hit.Node;
	SearchFlashUntil = static_cast<double>(GetTickCount64()) + 1200.0;
	SearchFocused = false;
	SearchQuery.clear();
	SearchCaret = 0;
	SearchAnchor = -1;
	SearchResults.clear();
}

void UiShell::DrawSearchField(int Group, const UiTheme& Theme)
{
	const rect Field = SearchRect(Group);
	if (Field.width() <= 0.f)
		return;

	const bool Focused = SearchFocused && Group == ActiveGroup;
	const bool Hovered = MouseInside && PointInRect(Field, Mouse);
	const color Fill = UiMix(Opaque(Theme.Workspace), Opaque(Theme.Header), 0.35f);
	const color Edge = Focused ? Theme.Accent : (Hovered ? Theme.Muted : Theme.Border);

	renderer::draw_filled_rounded_rect(Field, 4.f * Scale, Fill);
	renderer::draw_rounded_rect(Field, 4.f * Scale, 1.f * Scale, Edge);

	const float Glyph = 12.f * Scale;
	const rect GlyphBox(Field.left + 6.f * Scale, Field.center().y - Glyph * 0.5f,
		Field.left + 6.f * Scale + Glyph, Field.center().y + Glyph * 0.5f);
	DrawUiIcon(UiIcon::Search, GlyphBox, Focused ? Theme.Accent : Theme.Muted, 1.2f * Scale);

	if (Focused && SearchAnchor >= 0 && !SearchQuery.empty())
	{
		const int Length = static_cast<int>(SearchQuery.size());
		const int Start = std::clamp(std::min(SearchAnchor, SearchCaret), 0, Length);
		const int End = std::clamp(std::max(SearchAnchor, SearchCaret), 0, Length);

		if (End > Start)
		{
			const float Size = 11.5f * Scale;
			const float Offset = SearchTextOffset(Group);
			const std::wstring Prefix = SearchQuery.substr(0, static_cast<size_t>(Start));
			const std::wstring Chosen = SearchQuery.substr(static_cast<size_t>(Start), static_cast<size_t>(End - Start));
			const float X0 = Field.left + 22.f * Scale - Offset + renderer::measure_text(Prefix.c_str(), Size).width();
			const float X1 = X0 + renderer::measure_text(Chosen.c_str(), Size).width();
			const rect Inner(Field.left + 20.f * Scale, Field.top + 3.f * Scale,
				Field.right - 4.f * Scale, Field.bottom - 3.f * Scale);
			const rect Highlight(std::max(Inner.left, X0), Inner.top, std::min(Inner.right, X1), Inner.bottom);

			if (Highlight.width() > 0.5f)
			{
				renderer::push_clip(Inner);
				renderer::draw_filled_rounded_rect(Highlight, 2.f * Scale, WithAlpha(Theme.Accent, 0.28f));
				renderer::pop_clip();
			}
		}
	}
}

void UiShell::DrawSearchText(int Group, const UiTheme& Theme, const std::vector<rect>& Clips)
{
	const rect Field = SearchRect(Group);
	if (Field.width() <= 0.f)
		return;

	const float Size = 11.5f * Scale;
	const float Top = Field.center().y - renderer::line_height(Size) * 0.5f;
	const float Left = Field.left + 22.f * Scale;
	const float Offset = SearchFocused ? SearchTextOffset(Group) : 0.f;
	const rect Area(Left, Field.top, Field.right - 6.f * Scale, Field.bottom);
	const bool Empty = SearchQuery.empty();
	const wchar_t* Label = Empty ? L"Search  (Ctrl+K)" : SearchQuery.c_str();
	const color Tint = Empty ? Theme.Muted : Theme.Text;

	for (const rect& Visible : Clips)
	{
		const rect Clip = IntersectRect(Area, Visible);
		if (Clip.width() <= 0.f || Clip.height() <= 0.f)
			continue;

		renderer::push_clip(Clip);
		renderer::draw_text(vec2(Left - Offset, Top), Size, text_align::left, Label, Tint);

		if (SearchFocused)
		{
			const int Length = static_cast<int>(SearchQuery.size());
			const int Caret = std::clamp(SearchCaret, 0, Length);
			const std::wstring Prefix = SearchQuery.substr(0, static_cast<size_t>(Caret));
			const float CaretX = Left - Offset + renderer::measure_text(Prefix.c_str(), Size).width() + 1.f * Scale;
			renderer::draw_filled_rect(rect(CaretX, Field.top + 4.f * Scale, CaretX + 1.f * Scale, Field.bottom - 4.f * Scale), Theme.Accent);
		}

		renderer::pop_clip();
	}
}

void UiShell::DrawSearchPopup()
{
	if (!SearchPopupOpen())
		return;

	const rect Popup = SearchPopupRect();
	if (Popup.width() <= 0.f)
		return;

	const UiTheme& Theme = CurrentTheme();
	const float RowHeight = 25.f * Scale;
	const float Inset = 4.f * Scale;
	const int Rows = std::clamp(static_cast<int>(SearchResults.size()), 0, 8);

	renderer::draw_filled_rounded_rect(Popup, 5.f * Scale, Opaque(Theme.Menu));
	renderer::draw_rounded_rect(Popup, 5.f * Scale, 1.f * Scale, Theme.MenuBorder);

	if (Rows == 0)
	{
		const float Size = 11.5f * Scale;
		renderer::draw_text(vec2(Popup.left + 10.f * Scale, Popup.center().y - renderer::line_height(Size) * 0.5f),
			Size, text_align::left, L"No matching control", Theme.Muted);
		return;
	}

	for (int Row = 0; Row < Rows; Row++)
	{
		const SearchHit& Hit = SearchIndex[static_cast<size_t>(SearchResults[static_cast<size_t>(Row)])];
		const float Top = Popup.top + Inset + static_cast<float>(Row) * RowHeight;
		const rect RowRect(Popup.left + Inset, Top, Popup.right - Inset, Top + RowHeight);
		const bool Hovered = MouseInside && PointInRect(RowRect, Mouse);

		if (Row == SearchSelection)
			renderer::draw_filled_rounded_rect(RowRect, 3.f * Scale, Theme.AccentSoft);
		else if (Hovered)
			renderer::draw_filled_rounded_rect(RowRect, 3.f * Scale, Theme.TabHover);

		if (Row == SearchSelection)
			renderer::draw_filled_rounded_rect(rect(RowRect.left, RowRect.top + 3.f * Scale, RowRect.left + 2.f * Scale, RowRect.bottom - 3.f * Scale),
				1.f * Scale, Theme.Accent);

		const std::wstring Group = Hit.Panel >= 0 && Hit.Panel < static_cast<int>(Workspace.Panels.size())
			? UiUpper(Workspace.Panels[Hit.Panel].Title) : std::wstring();
		const float GroupSize = 9.5f * Scale;
		const float GroupWidth = Group.empty() ? 0.f : renderer::measure_text(Group.c_str(), GroupSize).width();
		const float Size = 11.5f * Scale;
		const float TextTop = RowRect.center().y - renderer::line_height(Size) * 0.5f;

		renderer::draw_text(vec2(RowRect.left + 9.f * Scale, TextTop), Size, text_align::left, Hit.Label.c_str(), Theme.Text);

		if (!Group.empty())
			renderer::draw_text(vec2(RowRect.right - 8.f * Scale - GroupWidth, RowRect.center().y - renderer::line_height(GroupSize) * 0.5f),
				GroupSize, text_align::left, Group.c_str(), Theme.Muted);
	}
}

void UiShell::DrawFooter(int Group, const UiTheme& Theme)
{
	if (!OverlayWindowed || Group < 0 || Group >= static_cast<int>(Workspace.Groups.size()) || !Workspace.Groups[Group].InUse)
		return;

	const GroupItem& Item = Workspace.Groups[Group];
	if (Item.Container >= 0)
		return;

	const float Height = UiFooterHeight * Scale;
	if (Height < 2.f || Item.Bounds.height() < Height + 4.f * Scale)
		return;

	const rect Strip(Item.Bounds.left, Item.Bounds.bottom - Height, Item.Bounds.right, Item.Bounds.bottom);
	const float Radius = UiRadius * Scale;

	renderer::draw_filled_rounded_rect(Strip, Radius, Theme.Header);
	renderer::draw_filled_rect(rect(Strip.left, Strip.top, Strip.right, Strip.top + Radius), Theme.Header);
	renderer::draw_filled_rect(rect(Strip.left, Strip.top, Strip.right, Strip.top + 1.f * Scale), Theme.Border);
}

void UiShell::DrawFooterText(int Group, const std::vector<rect>& Clips)
{
	if (!OverlayWindowed || Group < 0 || Group >= static_cast<int>(Workspace.Groups.size()) || !Workspace.Groups[Group].InUse)
		return;

	const GroupItem& Item = Workspace.Groups[Group];
	if (Item.Container >= 0)
		return;

	const UiTheme& Theme = CurrentTheme();
	const float Height = UiFooterHeight * Scale;
	if (Height < 2.f || Item.Bounds.height() < Height + 4.f * Scale)
		return;

	const rect Strip(Item.Bounds.left, Item.Bounds.bottom - Height, Item.Bounds.right, Item.Bounds.bottom);
	const float Size = 10.5f * Scale;
	const float Top = Strip.center().y - renderer::line_height(Size) * 0.5f;
	wchar_t Fps[32];
	swprintf_s(Fps, L"%.0f FPS", FpsAverage);

	for (const rect& Visible : Clips)
	{
		const rect Clip = IntersectRect(Strip, Visible);
		if (Clip.width() <= 0.f || Clip.height() <= 0.f)
			continue;

		renderer::push_clip(Clip);

		if (!StatusText.empty())
			renderer::draw_text(vec2(Strip.left + 10.f * Scale, Top), Size, text_align::left, StatusText.c_str(), Theme.Text);

		if (!FooterHint.empty())
		{
			const float Width = renderer::measure_text(FooterHint.c_str(), Size).width();
			renderer::draw_text(vec2(Strip.center().x - Width * 0.5f, Top), Size, text_align::left, FooterHint.c_str(), Theme.Muted);
		}

		renderer::draw_text(vec2(Strip.right - 10.f * Scale, Top), Size, text_align::right, Fps, Theme.Muted);
		renderer::pop_clip();
	}
}

bool UiShell::IsPanelActive(int Panel) const
{
	if (Panel < 0 || Panel >= static_cast<int>(Workspace.Panels.size()) || !Workspace.Panels[Panel].Open)
		return false;

	const int Group = Workspace.Panels[Panel].Group;

	if (Group < 0 || Group >= static_cast<int>(Workspace.Groups.size()) || !Workspace.Groups[Group].InUse)
		return false;

	return Workspace.Groups[Group].Active == Panel;
}

void UiShell::ClearContentFocus()
{
	if (FocusedPanel >= 0)
	{
		if (PanelContent* Content = ContentForPanel(FocusedPanel))
			Content->ClearFocus();
	}

	FocusedPanel = -1;
}

void UiShell::LayoutContents(float Delta)
{
	for (size_t Group = 0; Group < Workspace.Groups.size(); Group++)
	{
		if (!Workspace.Groups[Group].InUse)
			continue;

		PanelContent* Content = ActiveContent(static_cast<int>(Group));

		if (Content)
			Content->Layout(GroupContentBounds(static_cast<int>(Group)), Scale);
	}

	if (FocusedPanel >= 0 && !IsPanelActive(FocusedPanel))
		ClearContentFocus();

	if (OpenDropPanel >= 0 && !IsPanelActive(OpenDropPanel))
	{
		OpenDropPanel = -1;
		OpenDropNode = -1;
	}

	if (FocusedPanel >= 0 && IsPanelActive(FocusedPanel))
	{
		InputCaretTimer += Delta;
		InputCaretVisible = (static_cast<int>(InputCaretTimer) % 2) == 0;
	}
	else
	{
		InputCaretTimer = 0.f;
		InputCaretVisible = true;
	}
}

void UiShell::DrawGroupContent(int Group, const UiTheme& Theme)
{
	PanelContent* Content = ActiveContent(Group);
	if (!Content)
		return;

	const rect Bounds = GroupContentBounds(Group);
	if (Bounds.width() < 2.f || Bounds.height() < 2.f)
		return;

	// Custom painters draw text during the shape pass; they need this frame's cuts too.
	Content->SetOccluders(GroupCuts(Group));

	renderer::push_clip(Bounds);
	Content->DrawShapes(Theme, Scale, Mouse, Group == HoverGroup);
	renderer::pop_clip();
}

void UiShell::DrawGroupContentText(int Group, const UiTheme& Theme, const std::vector<rect>& Clips)
{
	PanelContent* Content = ActiveContent(Group);
	if (!Content)
		return;

	const rect Bounds = GroupContentBounds(Group);

	// The settings scrim darkens the workspace; panel glyphs fade with it so they cannot sit bright on top.
	Content->SetTextAlpha(SettingsOpen ? 0.45f : 1.f);

	for (const rect& Visible : Clips)
	{
		const rect Clip = IntersectRect(Bounds, Visible);
		if (Clip.width() <= 0.f || Clip.height() <= 0.f)
			continue;

		renderer::push_clip(Clip);
		Content->DrawText(Theme, Scale, InputCaretVisible, Clip);
		renderer::pop_clip();
	}
}

void UiShell::DispatchContentMouseDown(int Group, vec2 Point)
{
	const int Panel = ActivePanel(Group);
	PanelContent* Content = ContentForPanel(Panel);
	if (!Content)
		return;

	int DragNode = -1;
	int DragKind = 0;
	const bool Consumed = Content->OnMouseDown(Point, DragNode, DragKind);

	if (Consumed)
	{
		ContentDragPanel = Panel;
		ContentDragNode = DragNode;
		ContentDragKind = DragKind;
	}

	TrackOpenDropdown(Panel);
}

void UiShell::DrawContentOverlay()
{
	if (SearchFlashNode >= 0 && static_cast<double>(GetTickCount64()) < SearchFlashUntil)
	{
		if (PanelContent* Content = ContentForPanel(SearchFlashPanel))
		{
			if (SearchFlashNode < Content->NodeCount())
			{
				const rect Bounds = Content->Node(SearchFlashNode).Bounds;
				const float Pulse = 0.6f + 0.4f * std::sin(static_cast<float>(GetTickCount64()) * 0.012f);
				renderer::draw_rounded_rect(Bounds, 6.f * Scale, 1.5f * Scale, WithAlpha(CurrentTheme().Accent, 0.65f * Pulse));
			}
		}
	}
	else if (SearchFlashNode >= 0)
	{
		SearchFlashNode = -1;
	}

	DrawSearchPopup();

	const UiTheme& Theme = CurrentTheme();
	const rect Limit(0.f, 0.f, ClientSize.x, ClientSize.y);
	int HintNode = -1;

	if (PanelContent* Content = FocusedHint(HintNode))
		Content->DrawInputHint(HintNode, Theme, Limit);

	if (OpenDropPanel < 0 || OpenDropNode < 0)
		return;

	if (!IsPanelActive(OpenDropPanel))
		return;

	PanelContent* Content = ContentForPanel(OpenDropPanel);
	if (!Content)
		return;

	Content->DrawDropdown(OpenDropNode, Theme, Scale, Mouse, MouseInside && !ModalOpen(), Limit);
}

PanelContent* UiShell::FocusedHint(int& Node)
{
	Node = -1;

	if (FocusedPanel < 0 || !IsPanelActive(FocusedPanel) || ModalOpen())
		return nullptr;

	PanelContent* Content = ContentForPanel(FocusedPanel);
	if (!Content || !Content->HasFocus())
		return nullptr;

	const UiNode& Item = Content->Node(Content->FocusedNode());
	if (Item.Kind != UiNodeKind::Input || Item.Hint.empty())
		return nullptr;

	Node = Content->FocusedNode();
	return Content;
}

bool UiShell::HandleContentOverlay(vec2 Point)
{
	if (OpenDropPanel < 0 || OpenDropNode < 0)
		return false;

	PanelContent* Content = ContentForPanel(OpenDropPanel);

	if (!Content || !IsPanelActive(OpenDropPanel) || Content->OpenNode() != OpenDropNode)
	{
		OpenDropPanel = -1;
		OpenDropNode = -1;
		return false;
	}

	const rect Limit(0.f, 0.f, ClientSize.x, ClientSize.y);
	const int Option = Content->DropdownOptionAt(OpenDropNode, Point, Limit);

	if (Option >= 0)
	{
		Content->SelectOption(OpenDropNode, Option);
		// Completion can leave the suggestion list open (a command that takes arguments).
		TrackOpenDropdown(OpenDropPanel);
		return true;
	}

	// An Input's suggestion list: a click on the input keeps it (caret move, refresh); any other
	// click dismisses it and still reaches what was clicked, so moving to another field takes one
	// click. Plain dropdowns keep dismiss-and-consume.
	const UiNode& Open = Content->Node(OpenDropNode);
	const bool Autocomplete = Open.Kind == UiNodeKind::Input;

	if (Autocomplete && PointInRect(Open.Bounds, Point))
		return false;

	Content->CloseDropdown();
	OpenDropPanel = -1;
	OpenDropNode = -1;
	return !Autocomplete;
}

void UiShell::TrackOpenDropdown(int Panel)
{
	PanelContent* Content = ContentForPanel(Panel);
	if (!Content)
		return;

	const int Open = Content->OpenNode();

	if (Open >= 0)
	{
		OpenDropPanel = Panel;
		OpenDropNode = Open;
	}
	else if (OpenDropPanel == Panel)
	{
		OpenDropPanel = -1;
		OpenDropNode = -1;
	}

	if (Content->HasFocus())
	{
		FocusedPanel = Panel;
		InputCaretTimer = 0.f;
		InputCaretVisible = true;
	}
	else if (FocusedPanel == Panel)
	{
		FocusedPanel = -1;
	}
}

bool UiShell::ModalOpen() const
{
	return SettingsOpen || PickerOpen;
}

void UiShell::UpdateHover(float Delta)
{
	// Only the topmost surface under the cursor may show hover feedback; otherwise docked panels
	// light up underneath floating panels, popups, and modal overlays.
	HoverGroup = -1;

	bool OverPopup = false;

	if (OpenDropPanel >= 0 && IsPanelActive(OpenDropPanel))
	{
		if (PanelContent* Content = ContentForPanel(OpenDropPanel))
			OverPopup = PointInRect(Content->DropdownPopup(OpenDropNode, rect(0.f, 0.f, ClientSize.x, ClientSize.y)), Mouse);
	}

	const bool Blocked = !MouseInside || ModalOpen() || OverPopup || Drag.Started || Drag.Kind == 3 || Drag.Kind == 4;

	if (!Blocked && PointInRect(WorkspaceRect, Mouse))
		HoverGroup = Workspace.GroupAt(Mouse);

	int Panel = -1;
	int Node = -1;

	if (HoverGroup >= 0 && ContentDragPanel < 0 && PointInRect(GroupContentBounds(HoverGroup), Mouse))
	{
		Panel = ActivePanel(HoverGroup);

		if (PanelContent* Content = ContentForPanel(Panel))
			Node = Content->TooltipAt(Mouse);
	}

	if (Node < 0)
		Panel = -1;

	if (Panel != TooltipPanel || Node != TooltipNode)
	{
		TooltipPanel = Panel;
		TooltipNode = Node;
		TooltipTimer = 0.f;
		TooltipDismissed = false;
	}
	else if (Node >= 0)
	{
		TooltipTimer += Delta;
	}

	TooltipBox = rect();

	if (TooltipNode < 0 || TooltipDismissed)
		return;

	PanelContent* Content = ContentForPanel(TooltipPanel);

	if (!Content || TooltipNode >= Content->NodeCount())
		return;

	const std::wstring& Text = Content->Node(TooltipNode).Tooltip;

	if (Text.empty())
		return;

	const float Size = 11.5f * Scale;
	const float Width = renderer::measure_text(Text.c_str(), Size).width() + 16.f * Scale;
	const float Height = renderer::line_height(Size) + 10.f * Scale;
	const float Edge = 4.f * Scale;
	const float Left = std::clamp(Mouse.x + 12.f * Scale, Edge, std::max(Edge, ClientSize.x - Width - Edge));
	float Top = Mouse.y + 20.f * Scale;

	if (Top + Height > ClientSize.y - Edge)
		Top = std::max(Edge, Mouse.y - Height - 8.f * Scale);

	TooltipBox = rect(Left, Top, Left + Width, Top + Height);
}

void UiShell::DrawOverlayClippedText(vec2 Point, float Size, const wchar_t* Text, color Tint) const
{
	// Text is batched after all geometry, so an overlay cannot paint over it. Draw the whole string once
	// per region left visible around the overlays; the scissor cuts glyphs at the overlay edge exactly.
	const rect Area = renderer::text_bounds(Point, Size, text_align::left, Text);
	const float Margin = renderer::line_height(Size);
	const rect Bounds(Area.left - Margin, Area.top - Margin, Area.right + Margin, Area.bottom + Margin);
	std::vector<rect> Pieces{ Bounds };
	bool Covered = false;

	for (const rect& Cut : OverlayOccluders)
	{
		const rect Overlap = IntersectRect(Bounds, Cut);

		if (Overlap.width() <= 0.f || Overlap.height() <= 0.f)
			continue;

		Covered = true;
		Pieces = SubtractRect(Pieces, Cut);
	}

	if (!Covered)
	{
		renderer::draw_text(Point, Size, text_align::left, Text, Tint);
		return;
	}

	for (const rect& Piece : Pieces)
	{
		renderer::push_clip(Piece);
		renderer::draw_text(Point, Size, text_align::left, Text, Tint);
		renderer::pop_clip();
	}
}

void UiShell::BuildOccluders()
{
	OverlayOccluders.clear();

	if (SearchPopupOpen())
	{
		const rect Popup = SearchPopupRect();
		if (Popup.width() > 0.f)
			OverlayOccluders.push_back(Popup);
	}

	if (SettingsOpen)
	{
		// The card floats over the workspace, so only the content it covers has to stop drawing text.
		OverlayOccluders.push_back(Settings.Card);
	}

	if (OpenDropPanel >= 0 && IsPanelActive(OpenDropPanel))
	{
		if (PanelContent* Content = ContentForPanel(OpenDropPanel))
			OverlayOccluders.push_back(Content->DropdownPopup(OpenDropNode, rect(0.f, 0.f, ClientSize.x, ClientSize.y)));
	}

	int HintNode = -1;
	if (PanelContent* Content = FocusedHint(HintNode))
		OverlayOccluders.push_back(Content->InputHintRect(HintNode, rect(0.f, 0.f, ClientSize.x, ClientSize.y)));

	if (PickerOpen)
		OverlayOccluders.push_back(PickerRect);

	// Only an active drag paints the ghost (DrawDragOverlay returns unless Drag.Started). Registering
	// the occluder earlier made a plain press on a tab cut every glyph under the cursor.
	if (Drag.Kind == 1 && Drag.Started && Drag.Panel >= 0 && Drag.Panel < static_cast<int>(Workspace.Panels.size()))
		OverlayOccluders.push_back(rect(Mouse.x + 14.f * Scale, Mouse.y + 12.f * Scale,
			Mouse.x + 14.f * Scale + 164.f * Scale, Mouse.y + 12.f * Scale + 34.f * Scale));

	if (TooltipBox.width() > 0.f && TooltipTimer >= 0.5f)
		OverlayOccluders.push_back(TooltipBox);
}

void UiShell::DrawTooltip()
{
	const float Delay = 0.5f;

	if (TooltipNode < 0 || TooltipDismissed || TooltipTimer < Delay || TooltipBox.width() <= 0.f)
		return;

	PanelContent* Content = ContentForPanel(TooltipPanel);
	if (!Content || TooltipNode >= Content->NodeCount())
		return;

	const std::wstring& Text = Content->Node(TooltipNode).Tooltip;
	if (Text.empty())
		return;

	const UiTheme& Theme = CurrentTheme();
	const float Alpha = std::clamp((TooltipTimer - Delay) / 0.12f, 0.f, 1.f);
	const float Size = 11.5f * Scale;
	const rect& Box = TooltipBox;
	renderer::draw_filled_rounded_rect(Box, 5.f * Scale, WithAlpha(Opaque(Theme.Menu), Alpha));
	renderer::draw_rounded_rect(Box, 5.f * Scale, 1.f * Scale, WithAlpha(Opaque(Theme.MenuBorder), Alpha));
	renderer::draw_text(vec2(Box.left + 8.f * Scale, Box.top + 5.f * Scale), Size, text_align::left, Text.c_str(), WithAlpha(Theme.Text, Alpha));
}

void UiShell::OnCaptureLost()
{
	if (ContentDragPanel >= 0)
	{
		if (PanelContent* Content = ContentForPanel(ContentDragPanel))
			Content->CancelInteraction();

		ContentDragPanel = -1;
		ContentDragNode = -1;
		ContentDragKind = 0;
	}

	Drag = DragInfo{};
	DraggingGlass = false;
	DraggingSurface = false;
	DraggingPickerSv = false;
	DraggingPickerHue = false;
	UpdateHoverCursor(Mouse);
}

rect UiShell::PickerCloseRect() const
{
	return rect(PickerRect.right - 30.f * Scale, PickerRect.top + 9.f * Scale,
		PickerRect.right - 10.f * Scale, PickerRect.top + 29.f * Scale);
}

rect UiShell::OverlayButtonRect(int Group, int Slot) const
{
	if (!OverlayWindowed || Group < 0 || Group >= static_cast<int>(Workspace.Groups.size()) || !Workspace.Groups[Group].InUse)
		return rect();

	const GroupItem& Item = Workspace.Groups[Group];
	if (!Item.Floating || Item.Container >= 0 || Item.Header.height() < 1.f)
		return rect();

	if (Slot >= HeaderWindowSlots && Item.Bounds.width() < UiHeaderToolsMinWidth * Scale)
		return rect();

	const float Size = HeaderButton * Scale;
	const float Right = Item.Bounds.right - HeaderSlotRight(Slot) * Scale;
	const float Top = std::round(Item.Header.center().y - Size * 0.5f);
	return UiSnap(rect(Right - Size, Top, Right, Top + Size));
}

rect UiShell::OverlayGearRect(int Group) const
{
	return OverlayButtonRect(Group, 3);
}

rect UiShell::OverlayRectsRect(int Group) const
{
	return OverlayButtonRect(Group, 4);
}

rect UiShell::ContainerButtonRect(int Container, int Slot) const
{
	if (!OverlayWindowed || Container < 0 || Container >= static_cast<int>(Workspace.Containers.size()) ||
		!Workspace.Containers[Container].InUse || Slot < 0 || Slot >= HeaderWindowSlots)
		return rect();

	const rect Header = ContainerHeaderBounds(Workspace.Containers[Container].Bounds, Scale);
	if (Header.width() < 90.f * Scale || Header.height() < 1.f)
		return rect();

	// Right to left: close, maximize, collapse. The gear and layout buttons sit left of these.
	const float Size = 18.f * Scale;
	const float Gap = 2.f * Scale;
	const float Right = Header.right - 5.f * Scale - Size - Slot * (Size + Gap);
	const float Top = std::round(Header.center().y - Size * 0.5f);
	return UiSnap(rect(Right - Size, Top, Right, Top + Size));
}

rect UiShell::ContainerGearRect(int Container) const
{
	const rect Collapse = ContainerButtonRect(Container, HeaderWindowSlots - 1);
	if (Collapse.width() <= 0.f)
		return rect();

	const float Size = 18.f * Scale;
	const float Right = Collapse.left - 6.f * Scale;
	const float Top = Collapse.top;
	return UiSnap(rect(Right - Size, Top, Right, Top + Size));
}

rect UiShell::ContainerRectsRect(int Container) const
{
	const rect Gear = ContainerGearRect(Container);
	if (Gear.width() <= 0.f)
		return rect();

	const float Gap = 5.f * Scale;
	return UiSnap(rect(Gear.left - Gap - Gear.width(), Gear.top, Gear.left - Gap, Gear.bottom));
}

void UiShell::UpdateMetrics()
{
	ClientSize = Overlay ? ExternalSize : renderer::display_size();
	Workspace.AllowNewTabs = PanelCreation;

	// In windowed overlay mode the shell is one floating group: no full-width app bar, and the
	// dock area is only the clamp region for dragging/resizing that window.
	const float BarHeight = OverlayWindowed ? 0.f : UiAppBarHeight * Scale;
	const float Pad = 8.f * Scale;

	AppBarRect = OverlayWindowed ? rect() : rect(0.f, 0.f, ClientSize.x, BarHeight);
	WorkspaceRect = OverlayWindowed
		? rect(Pad, Pad, std::max(Pad, ClientSize.x - Pad), std::max(Pad, ClientSize.y - Pad))
		: rect(Pad, BarHeight + Pad, std::max(Pad, ClientSize.x - Pad), std::max(BarHeight + Pad, ClientSize.y - Pad));

	// Tab rows stop short of the header controls by HeaderTabGap. BuildTabs already keeps a 6 DIP edge
	// pad, so the inset is the controls' width minus that pad.
	const float TabPad = 6.f;
	Workspace.HeaderRightInset = OverlayWindowed
		? (HeaderControlsWidth(true, SearchEnabled) + HeaderTabGap - TabPad) * Scale : 0.f;
	Workspace.HeaderNarrowInset = OverlayWindowed
		? (HeaderControlsWidth(false, false) + HeaderTabGap - TabPad) * Scale : 0.f;

	const float ButtonSize = 30.f * Scale;
	SettingsButton = rect(10.f * Scale, (BarHeight - ButtonSize) * 0.5f,
		10.f * Scale + ButtonSize, (BarHeight + ButtonSize) * 0.5f);

	if (!AppBarLabel.empty())
	{
		const float LabelWidth = renderer::measure_text(AppBarLabel.c_str(), UiBodyTextSize * Scale).width();
		const float ActionLeft = SettingsButton.right + 8.f * Scale;
		AppBarButton = UiSnap(rect(ActionLeft, SettingsButton.top, ActionLeft + LabelWidth + 44.f * Scale, SettingsButton.bottom));
	}
	else
	{
		AppBarButton = rect();
	}

	const float ControlWidth = 46.f * Scale;
	WindowClose = rect(ClientSize.x - ControlWidth, 0.f, ClientSize.x, BarHeight);
	WindowMax = rect(ClientSize.x - ControlWidth * 2.f, 0.f, ClientSize.x - ControlWidth, BarHeight);
	WindowMin = rect(ClientSize.x - ControlWidth * 3.f, 0.f, ClientSize.x - ControlWidth * 2.f, BarHeight);

	// Button edges are snapped so their 1 px outlines land on one pixel row instead of two half-lit ones.
	const float NewRight = WindowMin.left - 10.f * Scale;

	if (PanelCreation)
	{
		const float NewTextWidth = renderer::measure_text(L"New Panel", UiBodyTextSize * Scale).width();
		const float NewWidth = NewTextWidth + 44.f * Scale;
		NewPanelButton = UiSnap(rect(NewRight - NewWidth, (BarHeight - ButtonSize) * 0.5f,
			NewRight, (BarHeight + ButtonSize) * 0.5f));
	}
	else
	{
		NewPanelButton = rect();
	}

	const float DebugRight = PanelCreation ? NewPanelButton.left - 8.f * Scale : NewRight;
	DebugButton = UiSnap(rect(DebugRight - ButtonSize, (BarHeight - ButtonSize) * 0.5f,
		DebugRight, (BarHeight + ButtonSize) * 0.5f));

	LayoutSettings();
}

void UiShell::LayoutSettings()
{
	// Two columns under a header: THEME and SURFACE on the left, COLORS on the right. Every number
	// is in DIPs; the card anchors on the window that opened it (overlay) or the client (window).
	const float Pad = 20.f;
	const float HeaderHeight = 52.f;
	const float ColumnGap = 24.f;
	const float LeftWidth = 340.f;
	const float RightWidth = 276.f;
	const float HeadingHeight = 20.f;
	const float HeadingGap = 8.f;
	const float SectionGap = 18.f;
	const float ChipHeight = 30.f;
	const float ChipGap = 6.f;
	const float ToggleRowHeight = 32.f;
	const float SliderRowHeight = 44.f;
	const float ColorRowHeight = 30.f;
	const float ColorRowGap = 2.f;
	const float ButtonHeight = 30.f;

	const size_t ThemeCount = UiThemes().size();
	const size_t ColorCount = sizeof(ColorRoles) / sizeof(ColorRoles[0]);
	const size_t ChipRows = (ThemeCount + 1) / 2;
	const float GridHeight = static_cast<float>(ChipRows) * ChipHeight + static_cast<float>(ChipRows > 0 ? ChipRows - 1 : 0) * ChipGap;
	const size_t ExtraCount = SettingsToggles.size();
	const float LeftHeight = HeadingHeight + HeadingGap + GridHeight + SectionGap + HeadingHeight + HeadingGap +
		ToggleRowHeight + ToggleRowHeight * static_cast<float>(ExtraCount) + SliderRowHeight * 2.f;
	const float RightHeight = HeadingHeight + HeadingGap + static_cast<float>(ColorCount) * (ColorRowHeight + ColorRowGap) +
		12.f + ButtonHeight;
	const float Width = (Pad * 2.f + LeftWidth + ColumnGap + RightWidth) * Scale;
	const float Height = (HeaderHeight + 16.f + std::max(LeftHeight, RightHeight) + Pad) * Scale;

	SettingsLayout& L = Settings;
	const rect Client(0.f, 0.f, ClientSize.x, ClientSize.y);
	const bool Anchored = OverlayWindowed && ActiveGroup >= 0 && ActiveGroup < static_cast<int>(Workspace.Groups.size()) &&
		Workspace.Groups[ActiveGroup].InUse;
	const rect Anchor = Anchored ? Workspace.Groups[ActiveGroup].Bounds : Client;
	const float Margin = 8.f * Scale;
	const float Left = std::clamp(std::round(Anchor.center().x - Width * 0.5f), Margin, std::max(Margin, ClientSize.x - Width - Margin));
	const float Top = std::clamp(std::round(Anchor.center().y - Height * 0.5f), Margin, std::max(Margin, ClientSize.y - Height - Margin));

	L.Scrim = Anchor;
	L.Card = rect(Left, Top, Left + Width, Top + Height);
	L.Header = rect(Left, Top, Left + Width, Top + HeaderHeight * Scale);
	const float CloseSize = 26.f * Scale;
	const float CloseTop = std::round(L.Header.center().y - CloseSize * 0.5f);
	L.Close = UiSnap(rect(L.Card.right - 13.f * Scale - CloseSize, CloseTop, L.Card.right - 13.f * Scale, CloseTop + CloseSize));

	// Left column.
	const float ColumnLeft = Left + Pad * Scale;
	const float ColumnRight = ColumnLeft + LeftWidth * Scale;
	float Y = L.Header.bottom + 16.f * Scale;

	L.ThemeHeading = rect(ColumnLeft, Y, ColumnRight, Y + HeadingHeight * Scale);
	Y = L.ThemeHeading.bottom + HeadingGap * Scale;

	const float ChipWidth = (LeftWidth - ChipGap) * 0.5f * Scale;
	L.Themes.clear();

	for (size_t Index = 0; Index < ThemeCount; Index++)
	{
		const float ChipLeft = ColumnLeft + static_cast<float>(Index % 2) * (ChipWidth + ChipGap * Scale);
		const float ChipTop = Y + static_cast<float>(Index / 2) * (ChipHeight + ChipGap) * Scale;
		L.Themes.push_back(UiSnap(rect(ChipLeft, ChipTop, ChipLeft + ChipWidth, ChipTop + ChipHeight * Scale)));
	}

	Y += (GridHeight + SectionGap) * Scale;
	L.SurfaceHeading = rect(ColumnLeft, Y, ColumnRight, Y + HeadingHeight * Scale);
	Y = L.SurfaceHeading.bottom + HeadingGap * Scale;

	L.GlassRow = rect(ColumnLeft, Y, ColumnRight, Y + ToggleRowHeight * Scale);
	const float ToggleTop = std::round(L.GlassRow.center().y - 10.f * Scale);
	L.GlassToggle = UiSnap(rect(ColumnRight - 40.f * Scale, ToggleTop, ColumnRight, ToggleTop + 20.f * Scale));
	Y = L.GlassRow.bottom;

	L.ExtraRows.clear();
	L.ExtraToggles.clear();

	for (size_t Index = 0; Index < ExtraCount; Index++)
	{
		const rect Row(ColumnLeft, Y, ColumnRight, Y + ToggleRowHeight * Scale);
		const float ExtraTop = std::round(Row.center().y - 10.f * Scale);
		L.ExtraRows.push_back(Row);
		L.ExtraToggles.push_back(UiSnap(rect(ColumnRight - 40.f * Scale, ExtraTop, ColumnRight, ExtraTop + 20.f * Scale)));
		Y = Row.bottom;
	}

	// Slider rows: label and value on the first line, the track centred in the lower part.
	const auto SliderRow = [&](rect& Row, rect& Slider)
	{
		Row = rect(ColumnLeft, Y, ColumnRight, Y + SliderRowHeight * Scale);
		const float TrackY = std::round(Row.top + 31.f * Scale);
		Slider = rect(ColumnLeft + 6.f * Scale, TrackY - 8.f * Scale, ColumnRight - 6.f * Scale, TrackY + 8.f * Scale);
		Y = Row.bottom;
	};

	SliderRow(L.TintRow, L.TintSlider);
	SliderRow(L.SurfaceRow, L.SurfaceSlider);

	// Right column.
	const float RightLeft = ColumnRight + ColumnGap * Scale;
	const float RightRight = RightLeft + RightWidth * Scale;
	Y = L.Header.bottom + 16.f * Scale;

	L.ColorHeading = rect(RightLeft, Y, RightRight, Y + HeadingHeight * Scale);
	Y = L.ColorHeading.bottom + HeadingGap * Scale;
	L.Colors.clear();

	for (size_t Index = 0; Index < ColorCount; Index++)
	{
		L.Colors.push_back(UiSnap(rect(RightLeft, Y, RightRight, Y + ColorRowHeight * Scale)));
		Y += (ColorRowHeight + ColorRowGap) * Scale;
	}

	Y += 12.f * Scale;
	L.Reset = UiSnap(rect(RightRight - 132.f * Scale, Y, RightRight, Y + ButtonHeight * Scale));
}

void UiShell::Frame()
{
	if (!Window)
		return;

	renderer::begin_scene();

	const UINT Dpi = GetDpiForWindow(Window);
	Scale = Overlay ? (OverlayScale > 0.f ? OverlayScale : 1.f) : static_cast<float>(Dpi ? Dpi : 96) / UiScaleBase;

	if (!Ready)
		EnsureStartup();

	UpdateMetrics();

	const UiTheme& Theme = CurrentTheme();
	// The overlay never paints outside the floating group: the game frame is already in the target.
	if (!OverlayWindowed)
		renderer::draw_filled_rect(rect(0.f, 0.f, ClientSize.x, ClientSize.y), Theme.Workspace);

	const bool AreaChanged = LayoutSeen &&
		(LastLayoutArea.left != WorkspaceRect.left || LastLayoutArea.top != WorkspaceRect.top ||
		 LastLayoutArea.right != WorkspaceRect.right || LastLayoutArea.bottom != WorkspaceRect.bottom);

	if (AreaChanged)
		Workspace.BeginAnimationAll(0.14f);

	Workspace.Layout(WorkspaceRect, Scale);

	const float Delta = std::clamp(renderer::delta_time(), 0.f, 0.05f);
	if (Delta > 0.f)
	{
		const float Fps = 1.f / Delta;
		FpsAverage = FpsAverage <= 0.f ? Fps : FpsAverage + (Fps - FpsAverage) * 0.08f;
	}

	Workspace.StepAnimations(Delta);
	UpdateMotion(Delta);

	if (ActiveGroup >= 0 && (ActiveGroup >= static_cast<int>(Workspace.Groups.size()) || !Workspace.Groups[ActiveGroup].InUse))
		ActiveGroup = Workspace.DefaultGroup();

	if (!PendingRefresh.empty())
	{
		for (const std::wstring& Pending : PendingRefresh)
		{
			for (int Panel = 0; Panel < static_cast<int>(Workspace.Panels.size()); Panel++)
			{
				if (!Workspace.Panels[Panel].Open || Workspace.Panels[Panel].Title != Pending)
					continue;

				if (Panel < static_cast<int>(PanelBuilds.size()) && PanelBuilds[Panel])
					EnsurePanelContent(Panel, PanelBuilds[Panel]);
			}
		}

		PendingRefresh.clear();
		SearchIndexBuilt = false;
		if (SearchFocused && !SearchQuery.empty())
		{
			BuildSearchIndex();
			RefreshSearch();
		}
	}

	LayoutContents(Delta);
	BuildGroupClips();
	UpdateHover(Delta);
	BuildOccluders();

	LastLayoutArea = WorkspaceRect;
	LayoutSeen = true;

	DrawAppBar();

	for (int Group : DockedOrder)
		DrawGroup(Group);

	DrawDividers(Workspace.Root);

	for (int Ref : Workspace.WindowOrder)
	{
		if (IsContainerWindow(Ref))
			DrawContainer(ContainerFromWindowRef(Ref));
		else if (Ref >= 0 && Ref < static_cast<int>(Workspace.Groups.size()) && Workspace.Groups[Ref].InUse)
			DrawGroup(Ref);
	}

	for (int Group : DrawOrder)
		DrawGroupText(Group);

	DrawContentOverlay();
	DrawTooltip();
	DrawDragOverlay();

	if (SettingsOpen)
		DrawSettings();

	if (PickerOpen)
		DrawColorPicker();

	if (DebugRects)
		DrawDebugOverlay();

	if (WindowOverlay)
		WindowOverlay();

	renderer::end_scene(false);
}

void UiShell::DrawAppBar()
{
	// The overlay has no app bar: the floating group carries the gear and layout buttons itself.
	if (OverlayWindowed)
		return;

	const UiTheme& Theme = CurrentTheme();

	renderer::draw_filled_rect(AppBarRect, Theme.Window);
	renderer::draw_filled_rect(rect(0.f, AppBarRect.bottom - Scale, ClientSize.x, AppBarRect.bottom), Theme.Border);

	const bool BarHover = MouseInside && !ModalOpen();
	const bool SettingsHover = BarHover && PointInRect(SettingsButton, Mouse);
	if (SettingsHover || SettingsOpen)
		renderer::draw_filled_rounded_rect(SettingsButton, 8.f * Scale, Theme.TabHover);

	DrawGear(SettingsButton.center(), 8.f * Scale, SettingsHover || SettingsOpen ? Theme.Text : Theme.Muted);

	if (AppBarButton.width() > 0.f)
	{
		const bool ActionHover = BarHover && PointInRect(AppBarButton, Mouse);
		renderer::draw_filled_rounded_rect(AppBarButton, 6.f * Scale, ActionHover ? Theme.TabHover : Theme.Header);
		renderer::draw_rounded_rect(AppBarButton, 6.f * Scale, 1.f, Theme.Border);

		const float IconSize = 16.f * Scale;
		const rect IconBox(AppBarButton.left + 8.f * Scale, AppBarButton.center().y - IconSize * 0.5f,
			AppBarButton.left + 8.f * Scale + IconSize, AppBarButton.center().y + IconSize * 0.5f);
		DrawUiIcon(AppBarIcon, IconBox, ActionHover ? Theme.Text : Theme.Muted, 1.4f * Scale);

		const float ActionTextSize = UiBodyTextSize * Scale;
		const vec2 ActionPoint(IconBox.right + 6.f * Scale, AppBarButton.center().y - renderer::line_height(ActionTextSize) * 0.5f);

		DrawOverlayClippedText(ActionPoint, ActionTextSize, AppBarLabel.c_str(), WithAlpha(Theme.Text, SettingsOpen ? 0.45f : 1.f));
	}

	const float TitleSize = UiTitleTextSize * Scale;
	const float TitleTop = AppBarRect.center().y - renderer::line_height(TitleSize) * 0.5f;
	const float TitleLeft = (AppBarButton.width() > 0.f ? AppBarButton.right : SettingsButton.right) + 12.f * Scale;
	const vec2 TitlePoint(TitleLeft, TitleTop);

	DrawOverlayClippedText(TitlePoint, TitleSize, Title.c_str(), WithAlpha(Theme.Text, SettingsOpen ? 0.45f : 1.f));

	if (PanelCreation && NewPanelButton.width() > 0.f)
	{
		const bool NewHover = BarHover && PointInRect(NewPanelButton, Mouse);
		renderer::draw_filled_rounded_rect(NewPanelButton, 6.f * Scale, NewHover ? Theme.TabHover : Theme.Header);
		renderer::draw_rounded_rect(NewPanelButton, 6.f * Scale, 1.f, Theme.Border);

		const float PlusBox = 16.f * Scale;
		const rect PlusRect(NewPanelButton.left + 8.f * Scale, NewPanelButton.top, NewPanelButton.left + 8.f * Scale + PlusBox, NewPanelButton.bottom);
		DrawPlusGlyph(PlusRect, 14.f * Scale, Theme.Accent);

		const float TextSize = UiBodyTextSize * Scale;
		const float TextTop = NewPanelButton.center().y - renderer::line_height(TextSize) * 0.5f;
		const vec2 NewPoint(PlusRect.right + 6.f * Scale, TextTop);

		DrawOverlayClippedText(NewPoint, TextSize, L"New Panel", WithAlpha(Theme.Text, SettingsOpen ? 0.45f : 1.f));
	}

	const bool Maximized = IsZoomed(Window) != 0;
	const rect Controls[3] = { WindowMin, WindowMax, WindowClose };
	const CaptionGlyph Glyphs[3] = { CaptionGlyph::Minimize, Maximized ? CaptionGlyph::Restore : CaptionGlyph::Maximize, CaptionGlyph::Close };

	for (int Index = 0; Index < 3; Index++)
	{
		const bool Hovered = MouseInside && PointInRect(Controls[Index], Mouse);
		const bool CloseButton = Index == 2;

		if (Hovered)
			renderer::draw_filled_rect(Controls[Index], CloseButton ? Theme.Danger : Theme.TabHover);

		DrawCaptionGlyph(Glyphs[Index], Controls[Index].center(),
			Hovered ? (CloseButton ? UiInkOn(Theme.Danger) : Theme.Text) : Theme.Muted);
	}
}

void UiShell::DrawCaptionGlyph(CaptionGlyph Glyph, vec2 Center, color Tint)
{
	// Windows caption metrics: a 10 px glyph drawn with whole-pixel hairlines on the pixel grid, so
	// the minimize bar and maximize box are one crisp pixel wide instead of two half-lit rows.
	const float Hair = std::max(1.f, std::round(Scale));
	const float Size = std::round(10.f * Scale);
	const float Left = std::floor(Center.x - Size * 0.5f);
	const float Top = std::floor(Center.y - Size * 0.5f);
	const rect Box(Left, Top, Left + Size, Top + Size);

	switch (Glyph)
	{
	case CaptionGlyph::Minimize:
	{
		const float Y = std::floor(Center.y);
		renderer::draw_filled_rect(rect(Box.left, Y, Box.right, Y + Hair), Tint);
		break;
	}
	case CaptionGlyph::Maximize:
		renderer::draw_rect(Box, Hair, Tint);
		break;
	case CaptionGlyph::Restore:
	{
		// A front square at the bottom-left, and the top and right edges of the one behind it.
		const float Shift = std::round(2.f * Scale);
		renderer::draw_rect(rect(Box.left, Box.top + Shift, Box.right - Shift, Box.bottom), Hair, Tint);
		renderer::draw_filled_rect(rect(Box.left + Shift, Box.top, Box.right, Box.top + Hair), Tint);
		renderer::draw_filled_rect(rect(Box.right - Hair, Box.top, Box.right, Box.bottom - Shift), Tint);
		break;
	}
	case CaptionGlyph::Close:
	{
		const float Stroke = 1.2f * Scale;
		renderer::draw_line(vec2(Box.left, Box.top), vec2(Box.right, Box.bottom), Stroke, Tint);
		renderer::draw_line(vec2(Box.right, Box.top), vec2(Box.left, Box.bottom), Stroke, Tint);
		break;
	}
	case CaptionGlyph::Expand:
	{
		// A collapsed window's minimize button: a chevron pointing down, "open me again".
		const float Stroke = 1.2f * Scale;
		const float Y = std::floor(Center.y) - 2.f * Scale;
		renderer::draw_line(vec2(Box.left + Scale, Y), vec2(Center.x, Y + 4.f * Scale), Stroke, Tint);
		renderer::draw_line(vec2(Center.x, Y + 4.f * Scale), vec2(Box.right - Scale, Y), Stroke, Tint);
		break;
	}
	}
}

void UiShell::CollectGroups(int Node)
{
	if (Node < 0 || Node >= static_cast<int>(Workspace.Nodes.size()) || !Workspace.Nodes[Node].InUse)
		return;

	if (Workspace.Nodes[Node].Leaf)
	{
		DockedOrder.push_back(Workspace.Nodes[Node].Group);
		return;
	}

	CollectGroups(Workspace.Nodes[Node].First);
	CollectGroups(Workspace.Nodes[Node].Second);
}

void UiShell::BuildGroupClips()
{
	DockedOrder.clear();
	CollectGroups(Workspace.Root);

	DrawOrder = DockedOrder;

	const std::function<void(int)> CollectContainer = [&](int Node)
	{
		if (Node < 0 || Node >= static_cast<int>(Workspace.Nodes.size()) || !Workspace.Nodes[Node].InUse)
			return;

		if (Workspace.Nodes[Node].Leaf)
		{
			const int Group = Workspace.Nodes[Node].Group;
			if (Group >= 0 && Group < static_cast<int>(Workspace.Groups.size()) && Workspace.Groups[Group].InUse)
				DrawOrder.push_back(Group);
			return;
		}

		CollectContainer(Workspace.Nodes[Node].First);
		CollectContainer(Workspace.Nodes[Node].Second);
	};

	for (int Ref : Workspace.WindowOrder)
	{
		if (IsContainerWindow(Ref))
		{
			const int Container = ContainerFromWindowRef(Ref);
			if (Container >= 0 && Container < static_cast<int>(Workspace.Containers.size()) && Workspace.Containers[Container].InUse)
				CollectContainer(Workspace.Containers[Container].Root);
			continue;
		}

		if (Ref >= 0 && Ref < static_cast<int>(Workspace.Groups.size()) && Workspace.Groups[Ref].InUse)
			DrawOrder.push_back(Ref);
	}

	GroupClips.assign(Workspace.Groups.size(), std::vector<rect>());
	GroupOpaque.assign(Workspace.Groups.size(), false);

	for (size_t Index = 0; Index < DrawOrder.size(); Index++)
	{
		const int Group = DrawOrder[Index];
		if (Group < 0 || Group >= static_cast<int>(Workspace.Groups.size()) || !Workspace.Groups[Group].InUse)
			continue;

		const rect Bounds = Workspace.Groups[Group].Bounds;

		for (size_t Below = 0; Below < Index; Below++)
		{
			const int Lower = DrawOrder[Below];
			if (Lower < 0 || Lower >= static_cast<int>(Workspace.Groups.size()) || !Workspace.Groups[Lower].InUse)
				continue;

			const rect Overlap = IntersectRect(Bounds, Workspace.Groups[Lower].Bounds);

			if (Overlap.width() > 0.5f && Overlap.height() > 0.5f)
			{
				GroupOpaque[Group] = true;
				break;
			}
		}

		std::vector<rect> Clips;

		if (Bounds.width() > 0.5f && Bounds.height() > 0.5f)
			Clips.push_back(Bounds);

		for (size_t Above = Index + 1; Above < DrawOrder.size(); Above++)
		{
			const int Higher = DrawOrder[Above];
			if (Higher < 0 || Higher >= static_cast<int>(Workspace.Groups.size()) || !Workspace.Groups[Higher].InUse)
				continue;

			const rect Cut = Workspace.Groups[Higher].Bounds;
			if (Cut.width() <= 0.5f || Cut.height() <= 0.5f)
				continue;

			Clips = SubtractRect(Clips, Cut);

			if (Clips.empty())
				break;
		}

		GroupClips[Group] = Clips;
	}
}

std::vector<rect> UiShell::GroupCuts(int Group) const
{
	// The renderer paints every glyph after all geometry, so an opaque overlay drawn later cannot hide
	// text submitted earlier. Overlays and every group stacked above this one therefore cut the text.
	std::vector<rect> Cuts = OverlayOccluders;
	size_t Self = DrawOrder.size();

	for (size_t Index = 0; Index < DrawOrder.size(); Index++)
	{
		if (DrawOrder[Index] == Group)
		{
			Self = Index;
			break;
		}
	}

	for (size_t Above = Self + 1; Above < DrawOrder.size(); Above++)
	{
		const int Higher = DrawOrder[Above];

		if (Higher >= 0 && Higher < static_cast<int>(Workspace.Groups.size()) && Workspace.Groups[Higher].InUse)
			Cuts.push_back(Workspace.Groups[Higher].Bounds);
	}

	return Cuts;
}

void UiShell::DrawGroupText(int Group)
{
	if (Group < 0 || Group >= static_cast<int>(Workspace.Groups.size()) || !Workspace.Groups[Group].InUse)
		return;

	if (Group >= static_cast<int>(GroupClips.size()))
		return;

	const GroupItem& Early = Workspace.Groups[Group];
	if (Early.Container >= 0 && Early.Container < static_cast<int>(Workspace.Containers.size()) &&
		Workspace.Containers[Early.Container].InUse && Workspace.Containers[Early.Container].Collapsed)
		return;

	const std::vector<rect> Cuts = GroupCuts(Group);

	std::vector<rect> Clips = GroupClips[Group];

	for (rect Cut : Cuts)
		Clips = SubtractRect(Clips, Cut);

	if (Clips.empty())
		return;

	if (PanelContent* Content = ActiveContent(Group))
		Content->SetOccluders(Cuts);

	const UiTheme& Theme = CurrentTheme();
	const GroupItem& Item = Workspace.Groups[Group];
	const float Size = UiTabTextSize * Scale;

	for (const TabRect& Tab : Item.Tabs)
	{
		if (Tab.Panel < 0 || Tab.Panel >= static_cast<int>(Workspace.Panels.size()))
			continue;

		if (Tab.Label.empty())
			continue;

		const bool Active = Tab.Panel == Item.Active;
		const float Top = Tab.Bounds.center().y - renderer::line_height(Size) * 0.5f;
		const color TabTint = Active
			? (OverlayWindowed ? UiInkOn(Theme.Accent) : Theme.Text)
			: Theme.Muted;

		// The label is already fitted inside the tab with equal side insets (BuildTabs); the clip only
		// removes parts covered by overlays and higher floating groups.
		for (const rect& Visible : Clips)
		{
			const rect Clip = IntersectRect(Tab.Bounds, Visible);

			if (Clip.width() <= 0.f || Clip.height() <= 0.f)
				continue;

			renderer::push_clip(Clip);
			renderer::draw_text(vec2(Tab.LabelLeft, Top), Size, text_align::left,
				Tab.Label.c_str(), WithAlpha(TabTint, SettingsOpen ? 0.45f : 1.f));

			renderer::pop_clip();
		}
	}

	if (OverlayWindowed && SearchEnabled)
		DrawSearchText(Group, Theme, Clips);

	DrawFooterText(Group, Clips);
	DrawGroupContentText(Group, Theme, Clips);
}

void UiShell::DrawGroup(int GroupIndex)
{
	if (GroupIndex < 0 || GroupIndex >= static_cast<int>(Workspace.Groups.size()) || !Workspace.Groups[GroupIndex].InUse)
		return;

	const UiTheme& Theme = CurrentTheme();
	const GroupItem& Item = Workspace.Groups[GroupIndex];
	const rect Bounds = Item.Bounds;

	if (Bounds.width() < 2.f || Bounds.height() < 2.f)
		return;

	const float Radius = UiRadius * Scale;
	color Fill = Theme.Panel;

	if (GroupIndex < static_cast<int>(GroupOpaque.size()) && GroupOpaque[GroupIndex])
		Fill.a = 1.f;

	renderer::draw_filled_rounded_rect(Bounds, Radius, Fill);

	if (GroupBackdrop)
		GroupBackdrop(Bounds, Theme, Scale);

	DrawTabStrip(GroupIndex);
	DrawGroupContent(GroupIndex, Theme);

	if (GroupForeground)
		GroupForeground(GroupContentBounds(GroupIndex), Theme, Scale);

	DrawFooter(GroupIndex, Theme);

	// Floating windows and container panes both get an outline; the container's own frame is
	// drawn by DrawContainer, so the pane border reads as its child edge.
	if (Item.Floating || Item.Container >= 0)
		renderer::draw_rounded_rect(Bounds, Radius, 1.f, UiMix(Theme.Border, Theme.Muted, 0.25f));

	if (GroupIndex == ActiveGroup)
	{
		const float Outset = 1.f * Scale;
		const float OutlineRadius = Radius + Outset;
		renderer::draw_rounded_rect(rect(Bounds.left - Outset, Bounds.top - Outset, Bounds.right + Outset, Bounds.bottom + Outset),
			OutlineRadius, 1.f * Scale, WithAlpha(Theme.Accent, GlassMode ? 0.14f : 0.20f));
	}
}

void UiShell::DrawTabStrip(int GroupIndex)
{
	const UiTheme& Theme = CurrentTheme();
	const GroupItem& Item = Workspace.Groups[GroupIndex];

	if (Item.Header.width() <= 1.f || Item.Header.height() <= 1.f)
		return;

	const float Radius = UiRadius * Scale;

	renderer::draw_filled_rounded_rect(Item.Header, Radius, Theme.Header);
	renderer::draw_filled_rect(rect(Item.Header.left, Item.Header.center().y, Item.Header.right, Item.Header.bottom), Theme.Header);
	renderer::draw_filled_rect(rect(Item.Header.left, Item.Header.bottom - Scale, Item.Header.right, Item.Header.bottom), Theme.Border);

	if (Item.Floating)
		DrawGripGlyph(Item.Grip, Theme.Muted);

	const bool HoverHere = GroupIndex == HoverGroup;

	for (const TabRect& Tab : Item.Tabs)
	{
		const bool Active = Tab.Panel == Item.Active;
		const bool Hovered = HoverHere && PointInRect(Tab.Bounds, Mouse);

		if (Active)
		{
			if (OverlayWindowed)
			{
				renderer::draw_filled_rounded_rect(Tab.Bounds, 4.f * Scale, Theme.Accent);
			}
			else
			{
				renderer::draw_filled_rounded_rect(Tab.Bounds, 4.f * Scale, Theme.TabActive);
				renderer::draw_filled_rect(rect(Tab.Bounds.left, Tab.Bounds.center().y, Tab.Bounds.right, Tab.Bounds.bottom), Theme.TabActive);

				// Selection indicator over the header rule: accent in the focused group, neutral elsewhere.
				const float Indicator = std::max(1.f, std::round(2.f * Scale));
				const color IndicatorTint = GroupIndex == ActiveGroup ? Theme.Accent : UiMix(Theme.Border, Theme.Muted, 0.45f);
				renderer::draw_filled_rect(rect(Tab.Bounds.left, Tab.Bounds.bottom - Indicator, Tab.Bounds.right, Tab.Bounds.bottom), IndicatorTint);
			}
		}
		else if (Hovered)
		{
			renderer::draw_filled_rounded_rect(Tab.Bounds, 4.f * Scale, Theme.TabHover);
			renderer::draw_filled_rect(rect(Tab.Bounds.left, Tab.Bounds.center().y, Tab.Bounds.right, Tab.Bounds.bottom), Theme.TabHover);
		}
	}

	if (Item.NewTab.width() > 1.f)
	{
		const bool NewHover = HoverHere && PointInRect(Item.NewTab, Mouse);
		if (NewHover)
			renderer::draw_filled_rounded_rect(Item.NewTab, 5.f * Scale, Theme.TabHover);

		DrawPlusGlyph(Item.NewTab, 15.f * Scale, NewHover ? Theme.Text : Theme.Muted);
	}

	if (OverlayWindowed && SearchEnabled)
		DrawSearchField(GroupIndex, Theme);

	if (OverlayWindowed && Item.Floating)
	{
		const rect Gear = OverlayGearRect(GroupIndex);
		const rect Rects = OverlayRectsRect(GroupIndex);
		const bool Over = HoverHere && !ModalOpen();

		if (Gear.width() > 0.f)
		{
			const bool GearHover = Over && PointInRect(Gear, Mouse);
			if (GearHover || SettingsOpen)
				renderer::draw_filled_rounded_rect(Gear, 5.f * Scale, Theme.TabHover);
			DrawGear(Gear.center(), 8.f * Scale, GearHover || SettingsOpen ? Theme.Text : Theme.Muted);
		}

		if (Rects.width() > 0.f)
		{
			const bool RectsHover = Over && PointInRect(Rects, Mouse);
			if (RectsHover || DebugRects)
				renderer::draw_filled_rounded_rect(Rects, 5.f * Scale, Theme.TabHover);
			const float Glyph = 13.f * Scale;
			DrawUiIcon(UiIcon::Grid, rect(Rects.center().x - Glyph * 0.5f, Rects.center().y - Glyph * 0.5f,
				Rects.center().x + Glyph * 0.5f, Rects.center().y + Glyph * 0.5f),
				RectsHover || DebugRects ? Theme.Text : Theme.Muted, 1.3f * Scale);
		}

		// Window buttons: minimize (expand chevron while collapsed), maximize / restore, close.
		const CaptionGlyph Glyphs[HeaderWindowSlots] =
		{
			CaptionGlyph::Close,
			Item.Maximized ? CaptionGlyph::Restore : CaptionGlyph::Maximize,
			Item.Collapsed ? CaptionGlyph::Expand : CaptionGlyph::Minimize
		};

		for (int Slot = 0; Slot < HeaderWindowSlots; Slot++)
		{
			const rect Button = OverlayButtonRect(GroupIndex, Slot);
			if (Button.width() <= 0.f)
				continue;

			const bool Hovered = Over && PointInRect(Button, Mouse);
			const bool CloseButton = Slot == 0;

			if (Hovered)
				renderer::draw_filled_rounded_rect(Button, 5.f * Scale, CloseButton ? Theme.Danger : Theme.TabHover);

			DrawCaptionGlyph(Glyphs[Slot], Button.center(),
				Hovered ? (CloseButton ? UiInkOn(Theme.Danger) : Theme.Text) : Theme.Muted);
		}
	}
}

void UiShell::DrawTabDropMarker(int Group)
{
	if (Group < 0 || Group >= static_cast<int>(Workspace.Groups.size()) || !Workspace.Groups[Group].InUse)
		return;

	const GroupItem& Item = Workspace.Groups[Group];
	if (Item.Tabs.empty())
		return;

	float X = Item.Tabs.front().Bounds.left;

	if (Drag.TabIndex <= 0)
		X = Item.Tabs.front().Bounds.left;
	else if (Drag.TabIndex >= static_cast<int>(Item.Tabs.size()))
		X = Item.Tabs.back().Bounds.right;
	else
		X = (Item.Tabs[Drag.TabIndex - 1].Bounds.right + Item.Tabs[Drag.TabIndex].Bounds.left) * 0.5f;

	// Even width on whole pixels: a 3 px bar around a pixel edge rendered as a soft 4 px smear.
	const rect TabBounds = Item.Tabs.front().Bounds;
	const float Half = std::max(1.f, std::round(Scale));
	X = std::round(X);
	renderer::draw_filled_rounded_rect(rect(X - Half, TabBounds.top, X + Half, TabBounds.bottom), Half, CurrentTheme().Accent);
}

void UiShell::ApplyBackdrop()
{
	// Overlay hosts own the window (a game's, or a transparent overlay). A DWM backdrop there painted
	// acrylic behind every transparent pixel, which framed the overlay in a grey window.
	if (!Window || Overlay)
		return;

	const int Backdrop = GlassMode ? 3 : 1;
	DwmSetWindowAttribute(Window, DWMWA_SYSTEMBACKDROP_TYPE, &Backdrop, sizeof(Backdrop));

	const float Luma = Theme.Window.r * 0.2126f + Theme.Window.g * 0.7152f + Theme.Window.b * 0.0722f;
	const int Dark = Luma < 0.5f ? 1 : 0;
	DwmSetWindowAttribute(Window, DWMWA_USE_IMMERSIVE_DARK_MODE, &Dark, sizeof(Dark));
}

void UiShell::ApplyGlass()
{
	Theme = ThemeBase;

	if (!GlassMode)
	{
		ApplyBackdrop();
		return;
	}

	const float Tint = std::clamp(GlassTint, 0.12f, 0.95f);
	const float Surface = std::clamp(SurfaceOpacity, 0.20f, 0.95f);

	Theme.Workspace.a = std::clamp(Theme.Workspace.a * Tint, 0.f, 1.f);
	Theme.Window.a = std::clamp(Theme.Window.a * std::min(1.f, Tint + 0.30f), 0.f, 1.f);
	Theme.Panel.a = std::clamp(Theme.Panel.a * Surface, 0.f, 1.f);
	Theme.Header.a = std::clamp(Theme.Header.a * Surface * 0.82f, 0.f, 1.f);
	Theme.TabActive.a = std::clamp(Theme.TabActive.a * std::min(1.f, Surface + 0.12f), 0.f, 1.f);
	Theme.TabHover.a = std::clamp(Theme.TabHover.a * Surface * 0.80f, 0.f, 1.f);
	// Borders and separators carry the layout structure; fading them with the surface left 1 px rules at
	// half strength over a translucent panel, where they all but disappear.
	Theme.Border.a = std::clamp(Theme.Border.a * std::max(0.85f, Surface), 0.f, 1.f);
	Theme.Menu.a = std::clamp(Theme.Menu.a * std::min(1.f, Surface + 0.30f), 0.f, 1.f);

	ApplyBackdrop();
}

void UiShell::OpenPicker(int Role)
{
	if (Role < 0 || Role >= static_cast<int>(sizeof(ColorRoles) / sizeof(ColorRoles[0])))
		return;

	PickerRole = Role;
	CustomPicker = false;
	PickerOpen = true;

	const color Value = ThemeBase.*(ColorRoles[Role].Field);
	RgbToHsv(Value, PickerHue, PickerSat, PickerVal);
	PickerAlpha = Value.a;

	// Beside the card (right if it fits, else left), level with the row being edited.
	const float Width = 250.f * Scale;
	const float Height = 292.f * Scale;
	const rect Row = Role < static_cast<int>(Settings.Colors.size()) ? Settings.Colors[Role] : Settings.Card;
	const float Gap = 10.f * Scale;

	float Left = Settings.Card.right + Gap;
	if (Left + Width > ClientSize.x - Gap)
		Left = Settings.Card.left - Gap - Width;
	float Top = Row.top - 12.f * Scale;
	Left = std::clamp(Left, Gap, std::max(Gap, ClientSize.x - Width - Gap));
	Top = std::clamp(Top, Gap, std::max(Gap, ClientSize.y - Height - Gap));

	PickerRect = rect(Left, Top, Left + Width, Top + Height);
	PickerSv = rect(Left + 14.f * Scale, Top + 44.f * Scale, Left + Width - 14.f * Scale, Top + 44.f * Scale + 150.f * Scale);
	PickerHueBar = rect(Left + 14.f * Scale, PickerSv.bottom + 14.f * Scale, Left + Width - 14.f * Scale, PickerSv.bottom + 28.f * Scale);
}

void UiShell::OpenColorPicker(color Initial, std::function<void(color)> OnChange)
{
	PickerOpen = true;
	CustomPicker = true;
	PickerRole = -1;
	CustomPickerValue = Initial;
	CustomPickerOriginal = Initial;
	CustomPickerChange = std::move(OnChange);
	RgbToHsv(Initial, PickerHue, PickerSat, PickerVal);
	PickerAlpha = Initial.a;
	PickerTextureHue = -1.f;
	PickerTextureVal = -1.f;

	const float Width = 250.f * Scale;
	const float Wheel = Width - 28.f * Scale;
	const float Height = Wheel + 172.f * Scale;
	const rect Anchor = ActiveGroup >= 0 && ActiveGroup < static_cast<int>(Workspace.Groups.size()) && Workspace.Groups[ActiveGroup].InUse
		? Workspace.Groups[ActiveGroup].Bounds : rect(0.f, 0.f, ClientSize.x, ClientSize.y);
	const float Gap = 10.f * Scale;

	float Left = Anchor.right + Gap;
	if (Left + Width > ClientSize.x - Gap)
		Left = Anchor.left - Gap - Width;
	Left = std::clamp(Left, Gap, std::max(Gap, ClientSize.x - Width - Gap));

	const float Top = std::clamp(Anchor.top + 40.f * Scale, Gap, std::max(Gap, ClientSize.y - Height - Gap));
	PickerRect = rect(Left, Top, Left + Width, Top + Height);
	PickerSv = rect(Left + 14.f * Scale, Top + 44.f * Scale, Left + 14.f * Scale + Wheel, Top + 44.f * Scale + Wheel);
	PickerHueBar = rect(Left + 14.f * Scale, PickerSv.bottom + 14.f * Scale, Left + 14.f * Scale + Wheel, PickerSv.bottom + 28.f * Scale);

	const float ButtonTop = PickerHueBar.bottom + 52.f * Scale;
	const float ButtonWidth = 84.f * Scale;
	PickerReset = UiSnap(rect(PickerSv.left, ButtonTop, PickerSv.left + ButtonWidth, ButtonTop + 30.f * Scale));
	PickerApply = UiSnap(rect(PickerRect.right - 14.f * Scale - ButtonWidth, ButtonTop, PickerRect.right - 14.f * Scale, ButtonTop + 30.f * Scale));

	BuildPickerTextures();
}

void UiShell::BuildPickerTextures()
{
	const int SvSize = 192;

	if (CustomPicker)
	{
		if (!PickerSvTexture)
			PickerSvTexture = renderer::create_texture_dynamic(SvSize, SvSize);

		if (PickerSvTexture && (PickerTextureVal < 0.f || std::fabs(PickerVal - PickerTextureVal) > 0.0005f))
		{
			std::vector<uint32_t> Pixels(SvSize * SvSize);
			const float Center = static_cast<float>(SvSize - 1) * 0.5f;
			const float Radius = std::max(1.f, Center);

			for (int Y = 0; Y < SvSize; Y++)
			{
				for (int X = 0; X < SvSize; X++)
				{
					const float DX = (static_cast<float>(X) - Center) / Radius;
					const float DY = (static_cast<float>(Y) - Center) / Radius;
					const float Distance = std::sqrt(DX * DX + DY * DY);

					if (Distance > 1.f)
					{
						Pixels[Y * SvSize + X] = 0;
						continue;
					}

					float Hue = std::atan2(DY, DX) / 6.28318530718f;
					if (Hue < 0.f)
						Hue += 1.f;

					const color Value = HsvToRgb(Hue, std::clamp(Distance, 0.f, 1.f), PickerVal);
					const uint32_t R = static_cast<uint32_t>(std::clamp(Value.r, 0.f, 1.f) * 255.f + 0.5f);
					const uint32_t G = static_cast<uint32_t>(std::clamp(Value.g, 0.f, 1.f) * 255.f + 0.5f);
					const uint32_t B = static_cast<uint32_t>(std::clamp(Value.b, 0.f, 1.f) * 255.f + 0.5f);
					Pixels[Y * SvSize + X] = (255u << 24) | (B << 16) | (G << 8) | R;
				}
			}

			if (renderer::update_texture(PickerSvTexture, Pixels.data(), SvSize * 4))
				PickerTextureVal = PickerVal;
		}

		return;
	}

	if (!PickerSvTexture)
		PickerSvTexture = renderer::create_texture_dynamic(SvSize, SvSize);

	if (!PickerHueTexture)
	{
		const int HueSize = 256;
		const int HueHeight = 8;
		std::vector<uint32_t> Pixels(HueSize * HueHeight);

		for (int Y = 0; Y < HueHeight; Y++)
		{
			for (int X = 0; X < HueSize; X++)
			{
				const color Value = HsvToRgb(static_cast<float>(X) / static_cast<float>(HueSize - 1), 1.f, 1.f);
				const uint32_t R = static_cast<uint32_t>(std::clamp(Value.r, 0.f, 1.f) * 255.f + 0.5f);
				const uint32_t G = static_cast<uint32_t>(std::clamp(Value.g, 0.f, 1.f) * 255.f + 0.5f);
				const uint32_t B = static_cast<uint32_t>(std::clamp(Value.b, 0.f, 1.f) * 255.f + 0.5f);
				Pixels[Y * HueSize + X] = (255u << 24) | (B << 16) | (G << 8) | R;
			}
		}

		PickerHueTexture = renderer::create_texture(HueSize, HueHeight, Pixels.data(), HueSize * 4);
	}

	if (PickerSvTexture && (PickerTextureHue < 0.f || std::fabs(PickerHue - PickerTextureHue) > 0.0005f))
	{
		std::vector<uint32_t> Pixels(SvSize * SvSize);

		for (int Y = 0; Y < SvSize; Y++)
		{
			const float Val = 1.f - static_cast<float>(Y) / static_cast<float>(SvSize - 1);

			for (int X = 0; X < SvSize; X++)
			{
				const float Sat = static_cast<float>(X) / static_cast<float>(SvSize - 1);
				const color Value = HsvToRgb(PickerHue, Sat, Val);
				const uint32_t R = static_cast<uint32_t>(std::clamp(Value.r, 0.f, 1.f) * 255.f + 0.5f);
				const uint32_t G = static_cast<uint32_t>(std::clamp(Value.g, 0.f, 1.f) * 255.f + 0.5f);
				const uint32_t B = static_cast<uint32_t>(std::clamp(Value.b, 0.f, 1.f) * 255.f + 0.5f);
				Pixels[Y * SvSize + X] = (255u << 24) | (B << 16) | (G << 8) | R;
			}
		}

		if (renderer::update_texture(PickerSvTexture, Pixels.data(), SvSize * 4))
			PickerTextureHue = PickerHue;
	}
}

void UiShell::UpdatePickerColor()
{
	if (CustomPicker)
	{
		color Value = HsvToRgb(PickerHue, PickerSat, PickerVal);
		Value.a = PickerAlpha;
		CustomPickerValue = Value;
		BuildPickerTextures();
		return;
	}

	if (PickerRole < 0 || PickerRole >= static_cast<int>(sizeof(ColorRoles) / sizeof(ColorRoles[0])))
		return;

	color Value = HsvToRgb(PickerHue, PickerSat, PickerVal);
	Value.a = PickerAlpha;
	ThemeBase.*(ColorRoles[PickerRole].Field) = Value;
	ThemeIndex = -1;
	BuildPickerTextures();
	ApplyGlass();
}

void UiShell::DrawColorPicker()
{
	if (!PickerOpen || (!CustomPicker && (PickerRole < 0 || PickerRole >= static_cast<int>(sizeof(ColorRoles) / sizeof(ColorRoles[0])))))
		return;

	const UiTheme& Theme = CurrentTheme();
	const color Value = CustomPicker ? CustomPickerValue : ThemeBase.*(ColorRoles[PickerRole].Field);

	renderer::draw_filled_rounded_rect(PickerRect, 10.f * Scale, Opaque(Theme.Menu));
	renderer::draw_rounded_rect(PickerRect, 10.f * Scale, 1.f * Scale, Theme.MenuBorder);

	const float TitleSize = 12.5f * Scale;
	renderer::draw_text(vec2(PickerRect.left + 14.f * Scale, PickerRect.top + 12.f * Scale), TitleSize, text_align::left,
		CustomPicker ? L"Color" : ColorRoles[PickerRole].Name, Theme.Text);

	const rect Preview(PickerSv.left, PickerHueBar.bottom + 14.f * Scale, PickerSv.left + 54.f * Scale,
		PickerHueBar.bottom + 42.f * Scale);

	const float PreviewSize = 11.f * Scale;
	const float PreviewTop = Preview.center().y - renderer::line_height(PreviewSize) * 0.5f;
	const int Red = static_cast<int>(std::clamp(Value.r, 0.f, 1.f) * 255.f + 0.5f);
	const int Green = static_cast<int>(std::clamp(Value.g, 0.f, 1.f) * 255.f + 0.5f);
	const int Blue = static_cast<int>(std::clamp(Value.b, 0.f, 1.f) * 255.f + 0.5f);

	BuildPickerTextures();

	if (PickerSvTexture)
		renderer::draw_image(PickerSvTexture, PickerSv, color(1.f, 1.f, 1.f, 1.f));
	else
		renderer::draw_filled_rect(PickerSv, Theme.MenuHover);

	if (CustomPicker)
	{
		// Value bar: dark to full value at the selected hue/saturation.
		constexpr int Steps = 48;
		for (int Step = 0; Step < Steps; Step++)
		{
			const color Strip = HsvToRgb(PickerHue, PickerSat,
				(static_cast<float>(Step) + 0.5f) / static_cast<float>(Steps));
			const float Left = PickerHueBar.left + PickerHueBar.width() * static_cast<float>(Step) / static_cast<float>(Steps);
			const float Right = PickerHueBar.left + PickerHueBar.width() * static_cast<float>(Step + 1) / static_cast<float>(Steps);
			renderer::draw_filled_rect(rect(Left, PickerHueBar.top, Right, PickerHueBar.bottom), Strip);
		}
	}
	else if (PickerHueTexture)
	{
		renderer::draw_image(PickerHueTexture, PickerHueBar, color(1.f, 1.f, 1.f, 1.f));
	}

	renderer::draw_rect(PickerSv, 1.f * Scale, Theme.MenuBorder);
	renderer::draw_rounded_rect(PickerHueBar, 3.f * Scale, 1.f * Scale, Theme.MenuBorder);

	if (CustomPicker)
	{
		const vec2 Center = PickerSv.center();
		const float Radius = PickerSv.width() * 0.5f;
		const float Angle = PickerHue * 6.28318530718f;
		const vec2 Point(Center.x + std::cos(Angle) * Radius * PickerSat,
			Center.y + std::sin(Angle) * Radius * PickerSat);

		renderer::draw_circle(Point, 5.f * Scale, 2.f * Scale, color(0.f, 0.f, 0.f, 0.85f));
		renderer::draw_circle(Point, 5.f * Scale, 1.f * Scale, color(1.f, 1.f, 1.f, 1.f));

		const float ValueX = PickerHueBar.left + PickerVal * PickerHueBar.width();
		renderer::draw_filled_rect(rect(ValueX - 1.5f * Scale, PickerHueBar.top - 2.f * Scale,
			ValueX + 1.5f * Scale, PickerHueBar.bottom + 2.f * Scale), color(1.f, 1.f, 1.f, 1.f));
		renderer::draw_rect(rect(ValueX - 2.5f * Scale, PickerHueBar.top - 3.f * Scale,
			ValueX + 2.5f * Scale, PickerHueBar.bottom + 3.f * Scale), 1.f * Scale, color(0.f, 0.f, 0.f, 0.7f));
	}
	else
	{
		const vec2 SvPoint(PickerSv.left + PickerSat * PickerSv.width(), PickerSv.top + (1.f - PickerVal) * PickerSv.height());
		renderer::draw_circle(SvPoint, 5.f * Scale, 2.f * Scale, color(0.f, 0.f, 0.f, 0.85f));
		renderer::draw_circle(SvPoint, 5.f * Scale, 1.f * Scale, color(1.f, 1.f, 1.f, 1.f));

		const float HueX = PickerHueBar.left + PickerHue * PickerHueBar.width();
		renderer::draw_filled_rect(rect(HueX - 1.5f * Scale, PickerHueBar.top - 2.f * Scale,
			HueX + 1.5f * Scale, PickerHueBar.bottom + 2.f * Scale), color(1.f, 1.f, 1.f, 1.f));
		renderer::draw_rect(rect(HueX - 2.5f * Scale, PickerHueBar.top - 3.f * Scale,
			HueX + 2.5f * Scale, PickerHueBar.bottom + 3.f * Scale), 1.f * Scale, color(0.f, 0.f, 0.f, 0.7f));
	}

	renderer::draw_filled_rounded_rect(Preview, 5.f * Scale, Value);
	renderer::draw_rounded_rect(Preview, 5.f * Scale, 1.f * Scale, Theme.MenuBorder);
	renderer::draw_text_f(vec2(Preview.right + 12.f * Scale, PreviewTop), PreviewSize, text_align::left, Theme.Text,
		L"#%02X%02X%02X", Red, Green, Blue);

	if (CustomPicker)
	{
		const auto DrawButton = [&](const rect& Bounds, const wchar_t* Label, bool Primary)
		{
			const bool Hovered = MouseInside && PointInRect(Bounds, Mouse);
			const color Fill = Primary ? Theme.Accent : (Hovered ? Theme.TabHover : Theme.MenuHover);
			renderer::draw_filled_rounded_rect(Bounds, 5.f * Scale, Fill);
			renderer::draw_rounded_rect(Bounds, 5.f * Scale, 1.f * Scale, Theme.MenuBorder);
			renderer::draw_text(vec2(Bounds.center().x, Bounds.center().y - renderer::line_height(11.f * Scale) * 0.5f),
				11.f * Scale, text_align::center, Label, Primary ? UiInkOn(Theme.Accent) : Theme.Text);
		};

		DrawButton(PickerReset, L"Reset", false);
		DrawButton(PickerApply, L"Apply", true);
	}

	const rect Close = PickerCloseRect();
	const bool CloseHover = MouseInside && PointInRect(Close, Mouse);
	if (CloseHover)
		renderer::draw_filled_rounded_rect(Close, 5.f * Scale, Theme.TabHover);
	DrawCloseGlyph(Close, 14.f * Scale, CloseHover ? Theme.Text : Theme.Muted);
}

void UiShell::DrawContainer(int ContainerIndex)
{
	if (ContainerIndex < 0 || ContainerIndex >= static_cast<int>(Workspace.Containers.size()) || !Workspace.Containers[ContainerIndex].InUse)
		return;

	const UiTheme& Theme = CurrentTheme();
	const ContainerItem& Container = Workspace.Containers[ContainerIndex];
	const rect Bounds = Container.Bounds;

	if (Bounds.width() < 2.f || Bounds.height() < 2.f)
		return;

	const float Radius = UiRadius * Scale;
	const std::function<void(int)> DrawNode = [&](int Node)
	{
		if (Node < 0 || Node >= static_cast<int>(Workspace.Nodes.size()) || !Workspace.Nodes[Node].InUse)
			return;

		if (Workspace.Nodes[Node].Leaf)
		{
			DrawGroup(Workspace.Nodes[Node].Group);
			return;
		}

		DrawNode(Workspace.Nodes[Node].First);
		DrawNode(Workspace.Nodes[Node].Second);
	};

	renderer::draw_filled_rounded_rect(Bounds, Radius, Theme.Panel);

	const rect Header = ContainerHeaderBounds(Bounds, Scale);
	// The bar keeps its neutral fill as the move surface; it has no hover highlight or outline.
	const bool HeaderHover = MouseInside && !ModalOpen() && Drag.Kind == 0 && PointInRect(Header, Mouse);
	renderer::draw_filled_rounded_rect(Header, 6.f * Scale, Theme.Header);

	const rect Grip(Header.left + 8.f * Scale, Header.top, Header.left + 22.f * Scale, Header.bottom);
	DrawGripGlyph(Grip, Theme.Muted);

	if (OverlayWindowed)
	{
		const rect Gear = ContainerGearRect(ContainerIndex);
		const rect Rects = ContainerRectsRect(ContainerIndex);

		const bool OnGear = HeaderHover && PointInRect(Gear, Mouse);
		if (Gear.width() > 0.f)
		{
			if (OnGear || SettingsOpen)
				renderer::draw_filled_rounded_rect(Gear, 4.f * Scale, Theme.TabHover);
			DrawGear(Gear.center(), 7.f * Scale, OnGear || SettingsOpen ? Theme.Text : Theme.Muted);
		}

		const bool OnRects = HeaderHover && PointInRect(Rects, Mouse);
		if (Rects.width() > 0.f)
		{
			if (OnRects || DebugRects)
				renderer::draw_filled_rounded_rect(Rects, 4.f * Scale, Theme.TabHover);
			const float Glyph = 12.f * Scale;
			DrawUiIcon(UiIcon::Grid, rect(Rects.center().x - Glyph * 0.5f, Rects.center().y - Glyph * 0.5f,
				Rects.center().x + Glyph * 0.5f, Rects.center().y + Glyph * 0.5f),
				OnRects || DebugRects ? Theme.Text : Theme.Muted, 1.2f * Scale);
		}

		// Window controls: close, maximize/restore, collapse/expand. Without these a split window
		// had no chrome at all once its panes were wrapped in a floating container.
		const CaptionGlyph Glyphs[HeaderWindowSlots] =
		{
			CaptionGlyph::Close,
			Container.Maximized ? CaptionGlyph::Restore : CaptionGlyph::Maximize,
			Container.Collapsed ? CaptionGlyph::Expand : CaptionGlyph::Minimize
		};

		for (int Slot = 0; Slot < HeaderWindowSlots; Slot++)
		{
			const rect Button = ContainerButtonRect(ContainerIndex, Slot);
			if (Button.width() <= 0.f)
				continue;

			const bool Hovered = HeaderHover && PointInRect(Button, Mouse);
			const bool CloseButton = Slot == 0;

			if (Hovered)
				renderer::draw_filled_rounded_rect(Button, 4.f * Scale, CloseButton ? Theme.Danger : Theme.TabHover);

			DrawCaptionGlyph(Glyphs[Slot], Button.center(),
				Hovered ? (CloseButton ? UiInkOn(Theme.Danger) : Theme.Text) : Theme.Muted);
		}
	}

	if (!Container.Collapsed)
	{
		DrawNode(Container.Root);
		DrawDividers(Container.Root);
	}

	renderer::draw_rounded_rect(Bounds, Radius, 1.f, UiMix(Theme.Border, Theme.Muted, 0.25f));
}

void UiShell::DrawDividers(int RootNode)
{
	if (RootNode < 0 || RootNode >= static_cast<int>(Workspace.Nodes.size()) || !Workspace.Nodes[RootNode].InUse)
		return;

	const LayoutNode& Node = Workspace.Nodes[RootNode];
	if (Node.Leaf)
		return;

	const UiTheme& Theme = CurrentTheme();
	const bool Hovered = (MouseInside && !ModalOpen() && Drag.Kind == 0 && PointInRect(Node.Divider, Mouse) && Workspace.GroupAt(Mouse) < 0) ||
		(Drag.Kind == 3 && Drag.Divider == RootNode);

	const color Tint = Hovered ? Theme.Accent : Theme.Border;
	const vec2 Center(std::round(Node.Divider.center().x), std::round(Node.Divider.center().y));
	const float Half = std::max(1.f, std::round(Scale));
	const float Length = std::round(18.f * Scale);

	// Grab handle: an even-width bar on whole pixels, so both long edges are crisp.
	if (Node.Horizontal)
		renderer::draw_filled_rounded_rect(rect(Center.x - Half, Center.y - Length, Center.x + Half, Center.y + Length), Half, Tint);
	else
		renderer::draw_filled_rounded_rect(rect(Center.x - Length, Center.y - Half, Center.x + Length, Center.y + Half), Half, Tint);

	DrawDividers(Node.First);
	DrawDividers(Node.Second);
}

void UiShell::DrawDragOverlay()
{
	if (!Drag.Started)
		return;

	const UiTheme& Theme = CurrentTheme();

	if (Drag.EdgeActive && Drag.EdgeZone != DockZone::None)
	{
		DrawEdgePreview(EdgeAlpha);
		return;
	}

	if (Drag.RootDrop)
	{
		const rect RootRegion = RootDropRegion();
		const float Inset = 2.f * Scale + (1.f - GuideAlpha) * 12.f * Scale;
		const rect ZoneRect(RootRegion.left + Inset, RootRegion.top + Inset,
			RootRegion.right - Inset, RootRegion.bottom - Inset);
		renderer::draw_filled_rounded_rect(ZoneRect, 10.f * Scale, WithAlpha(Theme.AccentSoft, GuideAlpha * 2.4f));
		renderer::draw_rounded_rect(ZoneRect, 10.f * Scale, 2.f * Scale, WithAlpha(Theme.Accent, GuideAlpha));
	}
	else if (Drag.Target >= 0 && Drag.Target < static_cast<int>(Workspace.Groups.size()) &&
		Workspace.Groups[Drag.Target].InUse)
	{
		const rect Bounds = Workspace.Groups[Drag.Target].Bounds;

		if (Workspace.Groups[Drag.Target].Floating)
		{
			if (Drag.Zone != DockZone::None)
			{
				const rect Source = (ZoneAnimValid && ZoneMotionGroup == Drag.Target) ? ZoneAnimRect : Bounds;
				const float Inset = 2.f * Scale;
				const rect ZoneRect(Source.left + Inset, Source.top + Inset,
					Source.right - Inset, Source.bottom - Inset);

				renderer::draw_filled_rounded_rect(ZoneRect, 8.f * Scale, WithAlpha(Theme.AccentSoft, GuideAlpha));
				renderer::draw_rounded_rect(ZoneRect, 8.f * Scale, 2.f * Scale, WithAlpha(Theme.Accent, GuideAlpha));

				if (Drag.Kind == 1 && Drag.Zone == DockZone::Center)
					DrawTabDropMarker(Drag.Target);
				else if (Drag.Zone != DockZone::Center)
				{
					const float LabelSize = 10.f * Scale;
					renderer::draw_text(vec2(ZoneRect.center().x, ZoneRect.center().y - renderer::line_height(LabelSize) * 0.5f),
						LabelSize, text_align::center, L"SPLIT", WithAlpha(Theme.Text, GuideAlpha));
				}
			}
		}
		else
		{
			if (Drag.Zone != DockZone::None)
			{
				const rect Source = ZoneAnimValid ? ZoneAnimRect : Bounds;
				const float Strength = Drag.Zone == DockZone::Center ? 0.5f : 1.f;
				const float Inset = 2.f * Scale;
				const rect ZoneRect(Source.left + Inset, Source.top + Inset, Source.right - Inset, Source.bottom - Inset);
				renderer::draw_filled_rounded_rect(ZoneRect, 8.f * Scale, WithAlpha(Theme.AccentSoft, GuideAlpha * Strength));
				renderer::draw_rounded_rect(ZoneRect, 8.f * Scale, 2.f * Scale, WithAlpha(Theme.Accent, GuideAlpha * Strength));
			}

			DrawDockGuide(Drag.Target, GuideAlpha);

			if (Drag.Kind == 1 && Drag.Zone == DockZone::Center)
				DrawTabDropMarker(Drag.Target);

			return;
		}
	}

	if (Drag.Kind != 1 || Drag.Panel < 0 || Drag.Panel >= static_cast<int>(Workspace.Panels.size()))
		return;

	if (!Workspace.Panels[Drag.Panel].Open)
		return;

	const float Width = 164.f * Scale;
	const float Height = 34.f * Scale;
	const rect Ghost(Mouse.x + 14.f * Scale, Mouse.y + 12.f * Scale,
		Mouse.x + 14.f * Scale + Width, Mouse.y + 12.f * Scale + Height);

	renderer::draw_filled_rounded_rect(Ghost, 8.f * Scale, Opaque(Theme.Panel));
	renderer::draw_rounded_rect(Ghost, 8.f * Scale, 1.f, Theme.Accent);

	const float Size = UiTabTextSize * Scale;
	const float Top = Ghost.center().y - renderer::line_height(Size) * 0.5f;

	renderer::push_clip(Ghost);
	renderer::draw_text(vec2(Ghost.left + 12.f * Scale, Top), Size, text_align::left,
		Workspace.Panels[Drag.Panel].Title.c_str(), Theme.Text);
	renderer::pop_clip();
}

void UiShell::DrawDockGuide(int Group, float Alpha)
{
	if (Alpha <= 0.01f)
		return;

	if (Group < 0 || Group >= static_cast<int>(Workspace.Groups.size()) || !Workspace.Groups[Group].InUse)
		return;

	const UiTheme& Theme = CurrentTheme();
	const rect Bounds = Workspace.Groups[Group].Bounds;

	if (Bounds.width() < 60.f * Scale || Bounds.height() < 60.f * Scale)
		return;

	rect Cells[5];
	ComputeGuideCells(Bounds, Cells);

	rect Plate = Cells[0];
	for (int Index = 1; Index < 5; Index++)
	{
		Plate.left = std::min(Plate.left, Cells[Index].left);
		Plate.top = std::min(Plate.top, Cells[Index].top);
		Plate.right = std::max(Plate.right, Cells[Index].right);
		Plate.bottom = std::max(Plate.bottom, Cells[Index].bottom);
	}

	const float Pad = 7.f * Scale;
	Plate = rect(Plate.left - Pad, Plate.top - Pad, Plate.right + Pad, Plate.bottom + Pad);

	const float Pop = 0.92f + 0.08f * Alpha;
	renderer::push_scale(Pop, Pop, Bounds.center());

	renderer::draw_filled_rounded_rect(Plate, 12.f * Scale, WithAlpha(Opaque(Theme.Panel), Alpha * 0.97f));
	renderer::draw_rounded_rect(Plate, 12.f * Scale, 1.f * Scale, WithAlpha(Theme.Border, Alpha));

	for (int Index = 0; Index < 5; Index++)
	{
		renderer::draw_filled_rounded_rect(Cells[Index], 7.f * Scale, WithAlpha(Theme.Header, Alpha));
	}

	if (GuideCellValid)
	{
		renderer::draw_filled_rounded_rect(GuideAnimCell, 7.f * Scale, WithAlpha(Theme.Accent, Alpha));
	}

	for (int Index = 0; Index < 5; Index++)
	{
		const DockZone Zone = GuideZones[Index];
		const bool Active = Drag.Zone == Zone;

		renderer::draw_rounded_rect(Cells[Index], 7.f * Scale, 1.f * Scale,
			WithAlpha(Active ? Theme.Accent : Theme.Border, Alpha));

		DrawGuideIcon(Cells[Index], Zone, Active ? UiInkOn(Theme.Accent) : WithAlpha(Theme.Muted, Alpha));
	}

	renderer::pop_scale();
}

void UiShell::DrawGuideIcon(rect Cell, DockZone Zone, color Tint)
{
	const float Inset = std::min(Cell.width(), Cell.height()) * 0.26f;
	const rect Inner(Cell.left + Inset, Cell.top + Inset, Cell.right - Inset, Cell.bottom - Inset);
	const float Radius = 2.5f * Scale;

	renderer::draw_rounded_rect(Inner, Radius, 1.4f * Scale, WithAlpha(Tint, 0.55f));

	rect Fill = Inner;

	switch (Zone)
	{
	case DockZone::Left:
		Fill.right = Inner.left + Inner.width() * 0.42f;
		break;
	case DockZone::Right:
		Fill.left = Inner.right - Inner.width() * 0.42f;
		break;
	case DockZone::Top:
		Fill.bottom = Inner.top + Inner.height() * 0.42f;
		break;
	case DockZone::Bottom:
		Fill.top = Inner.bottom - Inner.height() * 0.42f;
		break;
	case DockZone::Center:
	{
		const float Shrink = std::min(Inner.width(), Inner.height()) * 0.24f;
		Fill = rect(Inner.left + Shrink, Inner.top + Shrink, Inner.right - Shrink, Inner.bottom - Shrink);
		break;
	}
	default:
		break;
	}

	renderer::draw_filled_rounded_rect(Fill, 1.5f * Scale, Tint);
}

void UiShell::DrawEdgePreview(float Alpha)
{
	if (Alpha <= 0.01f)
		return;

	const UiTheme& Theme = CurrentTheme();
	const float Inset = 2.f * Scale + (1.f - Alpha) * 12.f * Scale;
	const rect Region = EdgeAnimValid ? EdgeAnimRect : Drag.EdgeRect;
	const rect Preview(Region.left + Inset, Region.top + Inset, Region.right - Inset, Region.bottom - Inset);

	if (Preview.width() < 2.f || Preview.height() < 2.f)
		return;

	renderer::draw_filled_rounded_rect(Preview, 10.f * Scale, WithAlpha(Theme.AccentSoft, Alpha * 2.4f));
	renderer::draw_rounded_rect(Preview, 10.f * Scale, 2.f * Scale, WithAlpha(Theme.Accent, Alpha));

	const bool Half = Drag.EdgeZone == DockZone::Left || Drag.EdgeZone == DockZone::Right ||
		Drag.EdgeZone == DockZone::Top || Drag.EdgeZone == DockZone::Bottom;
	const float LabelSize = 10.f * Scale;
	const float LabelTop = Preview.center().y - renderer::line_height(LabelSize) * 0.5f;
	const wchar_t* Label = (OverlayWindowed || !Half) ? L"SNAP" : L"DOCK";
	renderer::draw_text(vec2(Preview.center().x, LabelTop), LabelSize, text_align::center,
		Label, WithAlpha(Theme.Text, Alpha));
}

void UiShell::DrawDebugOverlay()
{
	const UiTheme& Theme = CurrentTheme();
	const float FontSize = 9.5f * Scale;
	const color DockedTint = color(0.24f, 0.85f, 0.56f, 0.95f);
	const color FloatTint = color(1.f, 0.78f, 0.32f, 0.95f);
	const color SurfaceTint = color(0.60f, 0.46f, 1.f, 0.95f);
	const color HitTint = color(1.f, 0.36f, 0.55f, 0.95f);
	const color GuideTint = color(0.35f, 0.62f, 1.f, 0.95f);

	renderer::draw_rect(WorkspaceRect, 1.f * Scale, WithAlpha(GuideTint, 0.7f));

	// Widget outlines for every panel: the panel-system Rects toggle covers the layout tree, this
	// covers the nodes inside each panel's content.
	for (int Group : DrawOrder)
	{
		if (Group < 0 || Group >= static_cast<int>(Workspace.Groups.size()) || !Workspace.Groups[Group].InUse)
			continue;

		if (PanelContent* Content = ActiveContent(Group))
		{
			const rect Bounds = GroupContentBounds(Group);
			renderer::push_clip(Bounds);
			Content->DrawDebug(Scale);
			renderer::pop_clip();
		}
	}

	if (Workspace.Root < 0)
	{
		renderer::draw_rect(RootDropRegion(), 1.f * Scale, WithAlpha(GuideTint, 0.6f));
		renderer::draw_text_f(vec2(RootDropRegion().center().x, RootDropRegion().bottom - 13.f * Scale), 8.f * Scale,
			text_align::center, WithAlpha(GuideTint, 0.8f), L"root drop");
	}

	for (size_t Index = 0; Index < Workspace.Nodes.size(); Index++)
	{
		const LayoutNode& Node = Workspace.Nodes[Index];
		if (!Node.InUse || Node.Leaf)
			continue;

		renderer::draw_rect(Node.Bounds, 1.f * Scale, WithAlpha(GuideTint, 0.25f));
		renderer::draw_filled_rect(Node.Divider, WithAlpha(HitTint, 0.30f));
		renderer::draw_rect(Node.Divider, 1.f * Scale, HitTint);
		renderer::draw_text_f(Node.Divider.center() + vec2(4.f * Scale, 0.f), FontSize, text_align::left,
			HitTint, L"N%zu H%d", Index, Node.Horizontal ? 1 : 0);
	}

	for (size_t Index = 0; Index < Workspace.Groups.size(); Index++)
	{
		const GroupItem& Item = Workspace.Groups[Index];
		if (!Item.InUse)
			continue;

		const color Tone = Item.Floating ? FloatTint : DockedTint;

		renderer::draw_rect(Item.Bounds, 1.f * Scale, Tone);

		if (Item.AnimRemaining > 0.f)
			renderer::draw_rect(Item.TargetBounds, 1.f * Scale, WithAlpha(GuideTint, 0.9f));

		if (Item.Header.width() > 1.f)
			renderer::draw_filled_rect(Item.Header, WithAlpha(SurfaceTint, 0.10f));

		for (const TabRect& Tab : Item.Tabs)
		{
			renderer::draw_filled_rect(Tab.Bounds, WithAlpha(SurfaceTint, 0.16f));
			renderer::draw_rect(Tab.Bounds, 1.f * Scale, WithAlpha(SurfaceTint, 0.9f));
			renderer::draw_filled_circle(Tab.Bounds.center(), 2.f * Scale, HitTint);
		}

		if (Item.Floating)
		{
			renderer::draw_rect(Item.Grip, 1.f * Scale, SurfaceTint);

			const float Edge = 6.f * Scale;
			renderer::draw_filled_rect(rect(Item.Bounds.left, Item.Bounds.top, Item.Bounds.right, Item.Bounds.top + Edge), WithAlpha(FloatTint, 0.18f));
			renderer::draw_filled_rect(rect(Item.Bounds.left, Item.Bounds.bottom - Edge, Item.Bounds.right, Item.Bounds.bottom), WithAlpha(FloatTint, 0.18f));
			renderer::draw_filled_rect(rect(Item.Bounds.left, Item.Bounds.top, Item.Bounds.left + Edge, Item.Bounds.bottom), WithAlpha(FloatTint, 0.18f));
			renderer::draw_filled_rect(rect(Item.Bounds.right - Edge, Item.Bounds.top, Item.Bounds.right, Item.Bounds.bottom), WithAlpha(FloatTint, 0.18f));
		}

		if (Item.Header.width() > 1.f)
		{
			renderer::draw_filled_circle(Item.Header.center(), 2.f * Scale, SurfaceTint);

			if (Item.NewTab.width() > 1.f)
			{
				renderer::draw_rect(Item.NewTab, 1.f * Scale, SurfaceTint);
				renderer::draw_filled_circle(Item.NewTab.center(), 1.8f * Scale, SurfaceTint);
			}

			if (Item.Floating && Item.Grip.width() > 1.f)
			{
				renderer::draw_rect(Item.Grip, 1.f * Scale, HitTint);
				renderer::draw_filled_circle(Item.Grip.center(), 1.8f * Scale, HitTint);
			}
		}

		int Z = -1;
		for (size_t Order = 0; Order < Workspace.WindowOrder.size(); Order++)
		{
			const int Ref = Workspace.WindowOrder[Order];
			if (IsContainerWindow(Ref))
			{
				if (Item.Container == ContainerFromWindowRef(Ref))
					Z = static_cast<int>(Order);
			}
			else if (Ref == static_cast<int>(Index))
				Z = static_cast<int>(Order);
		}

		const float LabelHeight = 15.f * Scale;
		const float LabelTop = std::min(Item.Bounds.bottom - LabelHeight - 2.f * Scale, Item.Header.bottom + 3.f * Scale);
		const float LabelRight = Item.Bounds.right - 4.f * Scale;
		const rect LabelBox(std::max(Item.Bounds.left + 4.f * Scale, LabelRight - 342.f * Scale), LabelTop,
			LabelRight, LabelTop + LabelHeight);

		if (LabelBox.width() > 20.f && LabelBox.height() > 4.f)
		{
			renderer::draw_filled_rounded_rect(LabelBox, 4.f * Scale, WithAlpha(Theme.Window, 0.80f));
			renderer::draw_rounded_rect(LabelBox, 4.f * Scale, 1.f * Scale, WithAlpha(Tone, 0.8f));

			if (Item.Floating)
				renderer::draw_text_f(vec2(LabelBox.left + 4.f * Scale, LabelBox.top + 2.f * Scale), FontSize, text_align::left, Tone,
					L"G%zu float z%d %.0fx%.0f @%.0f,%.0f a%.2f", Index, Z, Item.Bounds.width(), Item.Bounds.height(),
					Item.Bounds.left, Item.Bounds.top, Item.AnimRemaining);
			else
				renderer::draw_text_f(vec2(LabelBox.left + 4.f * Scale, LabelBox.top + 2.f * Scale), FontSize, text_align::left, Tone,
					L"G%zu dock %.0fx%.0f @%.0f,%.0f a%.2f", Index, Item.Bounds.width(), Item.Bounds.height(),
					Item.Bounds.left, Item.Bounds.top, Item.AnimRemaining);
		}
	}

	if (Drag.Target >= 0 && Drag.Target < static_cast<int>(Workspace.Groups.size()) && Workspace.Groups[Drag.Target].InUse)
	{
		renderer::draw_rect(Workspace.Groups[Drag.Target].Bounds, 2.f * Scale, WithAlpha(GuideTint, 0.95f));
	}

	const int HoverGroup = Workspace.GroupAt(Mouse);

	if (HoverGroup >= 0 && HoverGroup < static_cast<int>(Workspace.Groups.size()))
	{
		rect Cells[5];
		ComputeGuideCells(Workspace.Groups[HoverGroup].Bounds, Cells);

		for (int Cell = 0; Cell < 5; Cell++)
		{
			renderer::draw_rect(Cells[Cell], 1.f * Scale, WithAlpha(HitTint, 0.9f));
			renderer::draw_filled_circle(Cells[Cell].center(), 1.8f * Scale, HitTint);
			renderer::draw_text_f(Cells[Cell].center() + vec2(0.f, 8.f * Scale), 8.f * Scale, text_align::center,
				HitTint, L"%s", ZoneName(GuideZones[Cell]));
		}
	}

	const float Band = 30.f * Scale;
	const rect Bands[4] =
	{
		rect(WorkspaceRect.left, WorkspaceRect.top, WorkspaceRect.left + Band, WorkspaceRect.bottom),
		rect(WorkspaceRect.right - Band, WorkspaceRect.top, WorkspaceRect.right, WorkspaceRect.bottom),
		rect(WorkspaceRect.left, WorkspaceRect.top, WorkspaceRect.right, WorkspaceRect.top + Band),
		rect(WorkspaceRect.left, WorkspaceRect.bottom - Band, WorkspaceRect.right, WorkspaceRect.bottom)
	};

	for (int BandIndex = 0; BandIndex < 4; BandIndex++)
	{
		renderer::draw_filled_rect(Bands[BandIndex], WithAlpha(GuideTint, 0.07f));
		renderer::draw_rect(Bands[BandIndex], 1.f * Scale, WithAlpha(GuideTint, 0.5f));
	}

	if (Drag.EdgeActive && Drag.EdgeZone != DockZone::None)
	{
		renderer::draw_filled_rect(Drag.EdgeRect, WithAlpha(FloatTint, 0.10f));
		renderer::draw_rect(Drag.EdgeRect, 2.f * Scale, FloatTint);
	}

	if (Drag.Started)
	{
		renderer::draw_rect(Drag.StartBounds, 1.f * Scale, WithAlpha(HitTint, 0.8f));
		renderer::draw_rounded_line(Drag.Origin, Mouse, 1.2f * Scale, WithAlpha(HitTint, 0.8f));
		renderer::draw_filled_circle(Drag.Origin, 2.5f * Scale, HitTint);
	}

	const float Cross = 7.f * Scale;
	renderer::draw_rounded_line(vec2(Mouse.x - Cross, Mouse.y), vec2(Mouse.x + Cross, Mouse.y), 1.f * Scale, HitTint);
	renderer::draw_rounded_line(vec2(Mouse.x, Mouse.y - Cross), vec2(Mouse.x, Mouse.y + Cross), 1.f * Scale, HitTint);
	renderer::draw_circle(Mouse, 4.f * Scale, 1.f * Scale, HitTint);

	int ActiveGroups = 0;
	for (const GroupItem& Item : Workspace.Groups)
	{
		if (Item.InUse)
			ActiveGroups++;
	}

	int ActiveNodes = 0;
	for (const LayoutNode& Node : Workspace.Nodes)
	{
		if (Node.InUse)
			ActiveNodes++;
	}

	const DockZone HoverZone = HoverGroup >= 0 ? Workspace.ZoneAt(HoverGroup, Mouse) : DockZone::None;
	const int HoverDivider = Workspace.DividerAt(Mouse);
	const float StatusWidth = std::min(820.f * Scale, WorkspaceRect.width() - 16.f * Scale);
	const rect StatusBar(WorkspaceRect.left + 8.f * Scale, WorkspaceRect.bottom - 76.f * Scale,
		WorkspaceRect.left + 8.f * Scale + StatusWidth, WorkspaceRect.bottom - 8.f * Scale);

	renderer::draw_filled_rounded_rect(StatusBar, 6.f * Scale, WithAlpha(Theme.Window, 0.94f));
	renderer::draw_rounded_rect(StatusBar, 6.f * Scale, 1.f * Scale, WithAlpha(Theme.Border, 0.9f));
	renderer::draw_text_f(vec2(StatusBar.left + 6.f * Scale, StatusBar.top + 3.f * Scale), FontSize, text_align::left, Theme.Text,
		L"F1 rects  mouse %.0f,%.0f  hit G%d  zone %s  divider %d  nodes %d",
		Mouse.x, Mouse.y, HoverGroup, ZoneName(HoverZone), HoverDivider, ActiveNodes);
	renderer::draw_text_f(vec2(StatusBar.left + 6.f * Scale, StatusBar.top + 18.f * Scale), FontSize, text_align::left, Theme.Muted,
		L"drag %d started %d target G%d zone %s edge %d root %d  floats %zu  groups %d",
		Drag.Kind, Drag.Started ? 1 : 0, Drag.Target, ZoneName(Drag.Zone), Drag.EdgeActive ? 1 : 0, Drag.RootDrop ? 1 : 0,
		Workspace.WindowOrder.size(), ActiveGroups);
	renderer::draw_text_f(vec2(StatusBar.left + 6.f * Scale, StatusBar.top + 33.f * Scale), FontSize, text_align::left, Theme.Muted,
		L"dock green  float amber  surface purple  hit pink  target/guide blue");
	renderer::draw_text_f(vec2(StatusBar.left + 6.f * Scale, StatusBar.top + 48.f * Scale), FontSize, text_align::left, Theme.Muted,
		L"widgets: control amber  layout green  inner blue  absolute violet");
}

void UiShell::UpdateMotion(float Delta)
{
	const float Step = std::clamp(Delta, 0.f, 0.05f);
	const float Factor = 1.f - std::exp(-Step / 0.04f);
	const float MorphFactor = 1.f - std::exp(-Step / 0.055f);

	const bool TargetValid = Drag.Target >= 0 && Drag.Target < static_cast<int>(Workspace.Groups.size()) &&
		Workspace.Groups[Drag.Target].InUse;
	const bool ZoneVisible = Drag.Started && !Drag.EdgeActive && TargetValid &&
		Drag.Zone != DockZone::None;
	const bool GuideHint = Drag.Kind == 2 && TargetValid && !Workspace.Groups[Drag.Target].Floating;
	const bool GuideVisible = Drag.Started && !Drag.EdgeActive &&
		(Drag.RootDrop || (TargetValid && (Drag.Zone != DockZone::None || GuideHint)));
	const bool EdgeVisible = Drag.Started && Drag.EdgeActive;

	if (ZoneVisible)
	{
		const rect Bounds = Workspace.Groups[Drag.Target].Bounds;
		rect Target = Bounds;

		switch (Drag.Zone)
		{
		case DockZone::Left:
			Target.right = Bounds.center().x;
			break;
		case DockZone::Right:
			Target.left = Bounds.center().x;
			break;
		case DockZone::Top:
			Target.bottom = Bounds.center().y;
			break;
		case DockZone::Bottom:
			Target.top = Bounds.center().y;
			break;
		default:
			break;
		}

		if (!ZoneAnimValid || ZoneMotionGroup != Drag.Target)
		{
			ZoneAnimRect = Target;
			ZoneAnimValid = true;
			ZoneMotionGroup = Drag.Target;
		}

		ZoneTargetRect = Target;
		ZoneAnimRect = LerpRect(ZoneAnimRect, ZoneTargetRect, MorphFactor);

		rect Cells[5];
		ComputeGuideCells(Bounds, Cells);

		for (int Index = 0; Index < 5; Index++)
		{
			if (GuideZones[Index] == Drag.Zone)
				GuideTargetCell = Cells[Index];
		}

		if (!GuideCellValid)
			GuideAnimCell = GuideTargetCell;

		GuideCellValid = true;
		GuideAnimCell = LerpRect(GuideAnimCell, GuideTargetCell, MorphFactor);
	}
	else
	{
		GuideCellValid = false;
	}

	if (EdgeVisible && Drag.EdgeZone != DockZone::None)
	{
		if (!EdgeAnimValid)
			EdgeAnimRect = Drag.EdgeRect;

		EdgeAnimValid = true;
		EdgeAnimRect = LerpRect(EdgeAnimRect, Drag.EdgeRect, MorphFactor);
	}

	GuideAlpha += ((GuideVisible ? 1.f : 0.f) - GuideAlpha) * Factor;
	EdgeAlpha += ((EdgeVisible ? 1.f : 0.f) - EdgeAlpha) * Factor;

	if (!GuideVisible && GuideAlpha < 0.005f)
	{
		ZoneAnimValid = false;
		GuideCellValid = false;
		ZoneMotionGroup = -1;
	}

	if (!EdgeVisible && EdgeAlpha < 0.005f)
		EdgeAnimValid = false;
}

void UiShell::ComputeGuideCells(rect Bounds, rect Cells[5]) const
{
	const float Cell = std::clamp(std::min(Bounds.width(), Bounds.height()) * 0.17f, 24.f * Scale, 34.f * Scale);
	const float Step = Cell + 5.f * Scale;
	const vec2 Center = Bounds.center();
	const float Half = Cell * 0.5f;

	Cells[0] = rect(Center.x - Half, Center.y - Half, Center.x + Half, Center.y + Half);
	Cells[1] = rect(Center.x - Half - Step, Center.y - Half, Center.x + Half - Step, Center.y + Half);
	Cells[2] = rect(Center.x - Half + Step, Center.y - Half, Center.x + Half + Step, Center.y + Half);
	Cells[3] = rect(Center.x - Half, Center.y - Half - Step, Center.x + Half, Center.y + Half - Step);
	Cells[4] = rect(Center.x - Half, Center.y - Half + Step, Center.x + Half, Center.y + Half + Step);
}

DockZone UiShell::GuideZoneAt(vec2 Point, rect Bounds) const
{
	rect Cells[5];
	ComputeGuideCells(Bounds, Cells);

	for (int Index = 0; Index < 5; Index++)
	{
		if (PointInRect(Cells[Index], Point))
			return GuideZones[Index];
	}

	return DockZone::None;
}

rect UiShell::RootDropRegion() const
{
	const vec2 Center = WorkspaceRect.center();
	const float Width = WorkspaceRect.width() * 0.5f;
	const float Height = WorkspaceRect.height() * 0.5f;
	return rect(Center.x - Width * 0.5f, Center.y - Height * 0.5f,
		Center.x + Width * 0.5f, Center.y + Height * 0.5f);
}

rect UiShell::EdgeRegion(DockZone Zone) const
{
	const rect Area = WorkspaceRect;
	const vec2 Center = Area.center();

	switch (Zone)
	{
	case DockZone::Left:
		return rect(Area.left, Area.top, Center.x, Area.bottom);
	case DockZone::Right:
		return rect(Center.x, Area.top, Area.right, Area.bottom);
	case DockZone::Top:
		return rect(Area.left, Area.top, Area.right, Center.y);
	case DockZone::Bottom:
		return rect(Area.left, Center.y, Area.right, Area.bottom);
	case DockZone::TopLeft:
		return rect(Area.left, Area.top, Center.x, Center.y);
	case DockZone::TopRight:
		return rect(Center.x, Area.top, Area.right, Center.y);
	case DockZone::BottomLeft:
		return rect(Area.left, Center.y, Center.x, Area.bottom);
	case DockZone::BottomRight:
		return rect(Center.x, Center.y, Area.right, Area.bottom);
	default:
		return Area;
	}
}

void UiShell::DrawSettingsHeading(rect Bounds, const wchar_t* Text, const UiTheme& Theme)
{
	// Same caption as the content cards: accent pip, small-caps label, hairline to the column edge.
	const float Pip = 3.f * Scale;
	const float Y = std::round(Bounds.center().y);
	renderer::draw_filled_rounded_rect(rect(Bounds.left, Y - Pip, Bounds.left + Pip * 2.f, Y + Pip), Pip, Theme.Accent);

	const float Size = 10.f * Scale;
	const std::wstring Label = UiUpper(Text);
	const float LabelLeft = Bounds.left + Pip * 2.f + 8.f * Scale;
	renderer::draw_text(vec2(LabelLeft, Y - renderer::line_height(Size) * 0.5f), Size, text_align::left, Label.c_str(), Theme.Text);

	const float LineLeft = std::round(LabelLeft + renderer::measure_text(Label.c_str(), Size).width() + 10.f * Scale);
	if (Bounds.right - LineLeft > 8.f * Scale)
		renderer::draw_filled_rect(rect(LineLeft, Y, Bounds.right, Y + std::max(1.f, std::round(Scale))),
			UiMix(Opaque(Theme.Panel), Opaque(Theme.Border), 0.7f));
}

void UiShell::DrawSettings()
{
	const UiTheme& Theme = CurrentTheme();
	const SettingsLayout& L = Settings;
	const float Hair = std::max(1.f, std::round(Scale));
	const bool Pointer = MouseInside && !PickerOpen;

	// Every surface of the card is opaque (glass alpha would let content show through). Derived
	// tones come from the live theme so the card follows theme and colour edits immediately.
	const color Surface = Opaque(Theme.Panel);
	const color Raised = UiMix(Surface, Opaque(Theme.Text), 0.035f);
	const color Hover = UiMix(Surface, Opaque(Theme.Text), 0.07f);
	const color Edge = UiMix(Surface, Opaque(Theme.Border), 0.9f);
	const color Selected = UiMix(Surface, Opaque(Theme.Accent), 0.14f);

	// Dim what the card belongs to: the anchoring window in overlay mode, the client otherwise.
	renderer::draw_filled_rounded_rect(L.Scrim, OverlayWindowed ? UiRadius * Scale : 0.f, color(0.f, 0.f, 0.f, 0.45f));

	const float Radius = 8.f * Scale;
	UiFramedRoundedRect(L.Card, Radius, Hair, Edge, Surface);

	// Header strip with the title and the close button.
	const rect HeaderFill(L.Header.left + Hair, L.Header.top + Hair, L.Header.right - Hair, L.Header.bottom);
	renderer::draw_filled_rounded_rect(HeaderFill, Radius - Hair, Opaque(Theme.Header));
	renderer::draw_filled_rect(rect(HeaderFill.left, HeaderFill.center().y, HeaderFill.right, HeaderFill.bottom), Opaque(Theme.Header));
	renderer::draw_filled_rect(rect(L.Header.left + Hair, L.Header.bottom - Hair, L.Header.right - Hair, L.Header.bottom), Edge);

	const float TitleSize = UiTitleTextSize * Scale;
	const float TitleLeft = L.Header.left + 20.f * Scale;
	const float TitleTop = L.Header.center().y - renderer::line_height(TitleSize) * 0.5f;
	renderer::draw_text(vec2(TitleLeft, TitleTop), TitleSize, text_align::left, L"Settings", Theme.Text);

	const float SubtitleSize = 11.f * Scale;
	const float SubtitleLeft = TitleLeft + renderer::measure_text(L"Settings", TitleSize).width() + 12.f * Scale;
	renderer::draw_text(vec2(SubtitleLeft, L.Header.center().y - renderer::line_height(SubtitleSize) * 0.5f), SubtitleSize,
		text_align::left, L"theme, surface and colours", Theme.Muted);

	const bool CloseHover = Pointer && PointInRect(L.Close, Mouse);
	if (CloseHover)
		renderer::draw_filled_rounded_rect(L.Close, 5.f * Scale, Hover);
	DrawCaptionGlyph(CaptionGlyph::Close, L.Close.center(), CloseHover ? Theme.Text : Theme.Muted);

	// THEME: a two-column grid of chips, each with a miniature of the theme (panel, accent, text).
	DrawSettingsHeading(L.ThemeHeading, L"Theme", Theme);
	const std::vector<UiTheme>& Themes = UiThemes();
	const float ChipText = 12.f * Scale;

	for (size_t Index = 0; Index < L.Themes.size() && Index < Themes.size(); Index++)
	{
		const rect Chip = L.Themes[Index];
		const UiTheme& Option = Themes[Index];
		const bool Active = static_cast<int>(Index) == ThemeIndex;
		const bool Hovered = Pointer && PointInRect(Chip, Mouse);

		UiFramedRoundedRect(Chip, 6.f * Scale, Hair, Active ? Opaque(Theme.Accent) : Edge,
			Active ? Selected : Hovered ? Hover : Raised);

		const float SwatchTop = std::round(Chip.center().y - 7.f * Scale);
		const rect Swatch(Chip.left + 8.f * Scale, SwatchTop, Chip.left + 34.f * Scale, SwatchTop + 14.f * Scale);
		UiFramedRoundedRect(Swatch, 3.f * Scale, Hair, Opaque(Option.Border), Opaque(Option.Panel));
		const vec2 Dot(std::round(Swatch.left + 7.f * Scale), std::round(Swatch.center().y));
		renderer::draw_filled_circle(Dot, 3.f * Scale, Opaque(Option.Accent));
		renderer::draw_filled_rect(UiSnap(rect(Swatch.left + 13.f * Scale, Dot.y - Hair, Swatch.right - 4.f * Scale, Dot.y + Hair)),
			Opaque(Option.Text));

		const std::wstring Name = UiFitText(Option.Name, ChipText, Chip.right - Swatch.right - 18.f * Scale);
		renderer::draw_text(vec2(Swatch.right + 9.f * Scale, Chip.center().y - renderer::line_height(ChipText) * 0.5f), ChipText,
			text_align::left, Name.c_str(), Active || Hovered ? Theme.Text : Theme.Muted);
	}

	// SURFACE: glass switch, then two sliders that only apply while glass is on.
	DrawSettingsHeading(L.SurfaceHeading, L"Surface", Theme);
	const float RowText = 12.5f * Scale;
	const float ValueText = 11.f * Scale;

	renderer::draw_text(vec2(L.GlassRow.left, L.GlassRow.center().y - renderer::line_height(RowText) * 0.5f), RowText,
		text_align::left, L"Glass background", Theme.Text);

	const rect Track = L.GlassToggle;
	if (GlassMode)
		renderer::draw_filled_rounded_rect(Track, Track.height() * 0.5f, Opaque(Theme.Accent));
	else
		UiFramedRoundedRect(Track, Track.height() * 0.5f, Hair, UiMix(Edge, Opaque(Theme.Muted), 0.35f), Raised);

	const float KnobX = GlassMode ? Track.right - Track.height() * 0.5f : Track.left + Track.height() * 0.5f;
	renderer::draw_filled_circle(vec2(KnobX, Track.center().y), 6.f * Scale, GlassMode ? UiInkOn(Theme.Accent) : Theme.Muted);

	for (size_t Index = 0; Index < SettingsToggles.size() && Index < L.ExtraRows.size(); Index++)
	{
		const HostToggle& Toggle = SettingsToggles[Index];
		const rect Row = L.ExtraRows[Index];
		const bool On = Toggle.Get ? Toggle.Get() : false;

		renderer::draw_text(vec2(Row.left, Row.center().y - renderer::line_height(RowText) * 0.5f), RowText,
			text_align::left, Toggle.Label.c_str(), Theme.Text);

		const rect ExtraTrack = L.ExtraToggles[Index];
		if (On)
			renderer::draw_filled_rounded_rect(ExtraTrack, ExtraTrack.height() * 0.5f, Opaque(Theme.Accent));
		else
			UiFramedRoundedRect(ExtraTrack, ExtraTrack.height() * 0.5f, Hair, UiMix(Edge, Opaque(Theme.Muted), 0.35f), Raised);

		const float ExtraKnob = On ? ExtraTrack.right - ExtraTrack.height() * 0.5f : ExtraTrack.left + ExtraTrack.height() * 0.5f;
		renderer::draw_filled_circle(vec2(ExtraKnob, ExtraTrack.center().y), 6.f * Scale, On ? UiInkOn(Theme.Accent) : Theme.Muted);
	}

	const auto SliderRow = [&](rect Row, rect Slider, const wchar_t* Label, float Value, float Fraction)
	{
		const color Ink = GlassMode ? Theme.Text : Theme.Muted;
		const float LabelTop = Row.top + 4.f * Scale;
		renderer::draw_text(vec2(Row.left, LabelTop), RowText, text_align::left, Label, Ink);
		renderer::draw_text_f(vec2(Row.right, LabelTop + (renderer::line_height(RowText) - renderer::line_height(ValueText)) * 0.5f),
			ValueText, text_align::right, Theme.Muted, L"%.0f%%", Value * 100.f);

		// Same construction as PanelContent sliders: whole-pixel track, knob as a framed disc (two fills).
		const float Y = std::round(Slider.center().y);
		const float X = Slider.left + Slider.width() * Fraction;
		const rect Rail(Slider.left, Y - 2.f * Scale, Slider.right, Y + 2.f * Scale);
		renderer::draw_filled_rounded_rect(Rail, 2.f * Scale, Edge);

		if (GlassMode)
			renderer::draw_filled_rounded_rect(rect(Rail.left, Rail.top, X, Rail.bottom), 2.f * Scale, Opaque(Theme.Accent));

		renderer::draw_filled_circle(vec2(X, Y), 7.f * Scale, Surface);
		renderer::draw_filled_circle(vec2(X, Y), 5.f * Scale, GlassMode ? Opaque(Theme.Accent) : Theme.Muted);
	};

	SliderRow(L.TintRow, L.TintSlider, L"Backdrop tint", GlassTint, std::clamp((GlassTint - 0.12f) / 0.83f, 0.f, 1.f));
	SliderRow(L.SurfaceRow, L.SurfaceSlider, L"Panel opacity", SurfaceOpacity, std::clamp((SurfaceOpacity - 0.20f) / 0.75f, 0.f, 1.f));

	// COLORS: one row per theme role; the swatch opens the picker, the hex shows the current value.
	DrawSettingsHeading(L.ColorHeading, L"Colors", Theme);

	for (size_t Index = 0; Index < L.Colors.size() && Index < sizeof(ColorRoles) / sizeof(ColorRoles[0]); Index++)
	{
		const rect Row = L.Colors[Index];
		const bool Editing = PickerOpen && PickerRole == static_cast<int>(Index);
		const bool Hovered = Pointer && PointInRect(Row, Mouse);

		if (Editing || Hovered)
			renderer::draw_filled_rounded_rect(Row, 5.f * Scale, Editing ? Selected : Hover);

		const float TextTop = Row.center().y - renderer::line_height(RowText) * 0.5f;
		renderer::draw_text(vec2(Row.left + 8.f * Scale, TextTop), RowText, text_align::left, ColorRoles[Index].Name, Theme.Text);

		const color Value = ThemeBase.*(ColorRoles[Index].Field);
		const rect Swatch = UiSnap(rect(Row.right - 34.f * Scale, Row.center().y - 7.f * Scale, Row.right - 8.f * Scale, Row.center().y + 7.f * Scale));
		UiFramedRoundedRect(Swatch, 4.f * Scale, Hair, Editing || Hovered ? Opaque(Theme.Accent) : Edge, Value);

		wchar_t Hex[16];
		swprintf(Hex, 16, L"#%02X%02X%02X",
			static_cast<int>(std::clamp(Value.r, 0.f, 1.f) * 255.f + 0.5f),
			static_cast<int>(std::clamp(Value.g, 0.f, 1.f) * 255.f + 0.5f),
			static_cast<int>(std::clamp(Value.b, 0.f, 1.f) * 255.f + 0.5f));
		renderer::draw_text(vec2(Swatch.left - 10.f * Scale, Row.center().y - renderer::line_height(ValueText) * 0.5f), ValueText,
			text_align::right, Hex, Theme.Muted);
	}

	// Reset returns every role to the theme the edits started from; inert until a colour changes.
	const bool Edited = ThemeIndex < 0;
	const bool ResetHover = Edited && Pointer && PointInRect(L.Reset, Mouse);
	UiFramedRoundedRect(L.Reset, 6.f * Scale, Hair, Edge, ResetHover ? Hover : Raised);

	const color ResetInk = Edited ? (ResetHover ? Theme.Text : UiMix(Theme.Muted, Theme.Text, 0.5f)) : WithAlpha(Theme.Muted, 0.55f);
	const float IconSize = 12.f * Scale;
	const float ResetText = 12.f * Scale;
	const float ContentWidth = IconSize + 7.f * Scale + renderer::measure_text(L"Reset colors", ResetText).width();
	const float ContentLeft = std::round(L.Reset.center().x - ContentWidth * 0.5f);
	DrawUiIcon(UiIcon::Refresh, rect(ContentLeft, L.Reset.center().y - IconSize * 0.5f, ContentLeft + IconSize, L.Reset.center().y + IconSize * 0.5f),
		ResetInk, 1.3f * Scale);
	renderer::draw_text(vec2(ContentLeft + IconSize + 7.f * Scale, L.Reset.center().y - renderer::line_height(ResetText) * 0.5f), ResetText,
		text_align::left, L"Reset colors", ResetInk);
}

void UiShell::DrawGear(vec2 Center, float Radius, color Tint)
{
	// The previous hand-drawn gear started its spokes inside the inner ring's band, so the two strokes
	// overlapped and read as a doubled, floating shape. The icon set keeps them separated.
	const rect Box(Center.x - Radius, Center.y - Radius, Center.x + Radius, Center.y + Radius);
	DrawUiIcon(UiIcon::Settings, Box, Tint, 1.6f * Scale);
}

// Chrome glyphs are drawn at an explicit size centred in their (larger) hit rect, with a hairline-weight
// stroke, so they sit at the visual weight of the 12-13 px labels next to them instead of filling the box.
namespace
{
	// Whole-pixel stroke for axis-aligned glyph lines (plus, minus, boxes).
	float HairlineStroke(float Scale)
	{
		return std::max(1.f, std::round(Scale));
	}

	// An axis-aligned line of odd pixel width is crisp only when centred on a pixel centre, an even one
	// only when centred on a pixel edge; otherwise it smears over two rows at partial intensity.
	rect GlyphBox(rect Bounds, float GlyphSize, float Stroke)
	{
		const bool Odd = static_cast<int>(std::round(Stroke)) % 2 == 1;
		const float Offset = Odd ? 0.5f : 0.f;
		const vec2 Center(std::floor(Bounds.center().x) + Offset, std::floor(Bounds.center().y) + Offset);
		const float Half = GlyphSize * 0.5f;
		return rect(Center.x - Half, Center.y - Half, Center.x + Half, Center.y + Half);
	}
}

void UiShell::DrawCloseGlyph(rect Bounds, float GlyphSize, color Tint)
{
	// Diagonals have no pixel grid to align to; a slightly heavier stroke keeps them from looking faint.
	const float Stroke = 1.2f * Scale;
	DrawUiIcon(UiIcon::Close, GlyphBox(Bounds, GlyphSize, Stroke), Tint, Stroke);
}

void UiShell::DrawPlusGlyph(rect Bounds, float GlyphSize, color Tint)
{
	const float Stroke = HairlineStroke(Scale);
	DrawUiIcon(UiIcon::Plus, GlyphBox(Bounds, GlyphSize, Stroke), Tint, Stroke);
}

void UiShell::DrawGripGlyph(rect Bounds, color Tint)
{
	if (Bounds.width() < 2.f || Bounds.height() < 2.f)
		return;

	// Dots this small rasterise differently at every sub-pixel offset (one reads as a square, the next as
	// a plus). Whole-pixel steps from a pixel-corner origin make all six identical.
	const vec2 Center(std::round(Bounds.center().x), std::round(Bounds.center().y));
	const float StepX = std::round(4.f * Scale);
	const float StepY = std::round(5.f * Scale);

	for (int Row = -1; Row <= 1; Row++)
	{
		for (int Column = 0; Column <= 1; Column++)
		{
			const vec2 Dot(Center.x + (Column == 0 ? -StepX * 0.5f : StepX * 0.5f), Center.y + static_cast<float>(Row) * StepY);
			renderer::draw_filled_circle(Dot, 1.25f * Scale, Tint);
		}
	}
}

int UiShell::TargetGroup() const
{
	if (ActiveGroup >= 0 && ActiveGroup < static_cast<int>(Workspace.Groups.size()) && Workspace.Groups[ActiveGroup].InUse)
		return ActiveGroup;

	return Workspace.DefaultGroup();
}

void UiShell::CreatePanelInTarget()
{
	int Group = TargetGroup();

	if (Group < 0)
	{
		Workspace.EnsureGroup(WorkspaceRect);
		Group = TargetGroup();
	}

	if (Group < 0)
		return;

	PanelCounter++;
	CreatePanelWithContent(L"Panel " + std::to_wstring(PanelCounter), Group, true, DefaultBuild);
	ActiveGroup = Group;
}

void UiShell::AddPanelToGroup(int Group)
{
	if (Group < 0 || Group >= static_cast<int>(Workspace.Groups.size()) || !Workspace.Groups[Group].InUse)
		return;

	PanelCounter++;
	CreatePanelWithContent(L"Panel " + std::to_wstring(PanelCounter), Group, true, DefaultBuild);
	ActiveGroup = Group;
}

void UiShell::StartTabDrag(int Group, int Panel, vec2 Point)
{
	Drag = DragInfo{};
	Drag.Kind = 1;
	Drag.Panel = Panel;
	Drag.Group = Group;
	Drag.Origin = Point;
}

void UiShell::StartGroupDrag(int Group, vec2 Point)
{
	Drag = DragInfo{};
	Drag.Kind = 2;
	Drag.Group = Group;
	Drag.Origin = Point;
	Drag.StartBounds = Workspace.Groups[Group].Bounds;
}

void UiShell::StartContainerDrag(int Container, vec2 Point)
{
	if (Container < 0 || Container >= static_cast<int>(Workspace.Containers.size()) || !Workspace.Containers[Container].InUse)
		return;

	Drag = DragInfo{};
	Drag.Kind = 5;
	Drag.Container = Container;
	Drag.Origin = Point;
	Drag.StartBounds = Workspace.Containers[Container].Bounds;
}

void UiShell::ToggleMaximizeGroup(int Group)
{
	if (Group < 0 || Group >= static_cast<int>(Workspace.Groups.size()) || !Workspace.Groups[Group].InUse)
		return;

	GroupItem& Item = Workspace.Groups[Group];
	const rect Current = Item.AnimRemaining > 0.f ? Item.TargetBounds : Item.Bounds;

	if (Item.Maximized)
	{
		Item.Maximized = false;
		Item.Collapsed = false;
		Workspace.AnimateGroupTo(Group, Item.RestoreBounds);
		return;
	}

	// Maximizing a collapsed window restores the height it had before collapsing on the way back.
	Item.RestoreBounds = Item.Collapsed
		? rect(Current.left, Current.top, Current.right, Current.top + Item.ExpandedHeight)
		: Current;
	Item.Collapsed = false;
	Item.Maximized = true;
	Workspace.MoveGroupToFront(Group);
	Workspace.AnimateGroupTo(Group, WorkspaceRect);
}

void UiShell::ToggleCollapseGroup(int Group)
{
	if (Group < 0 || Group >= static_cast<int>(Workspace.Groups.size()) || !Workspace.Groups[Group].InUse)
		return;

	GroupItem& Item = Workspace.Groups[Group];
	const rect Current = Item.AnimRemaining > 0.f ? Item.TargetBounds : Item.Bounds;

	if (Item.Collapsed)
	{
		Item.Collapsed = false;
		Workspace.AnimateGroupTo(Group, rect(Current.left, Current.top, Current.right, Current.top + Item.ExpandedHeight));
		return;
	}

	// Collapsed windows keep their header (tabs, buttons) and the status strip under it.
	Item.ExpandedHeight = Current.height();
	Item.CollapsedHeight = std::round((UiHeaderHeight + UiFooterHeight) * Scale);
	Item.Collapsed = true;
	Workspace.AnimateGroupTo(Group, rect(Current.left, Current.top, Current.right, Current.top + Item.CollapsedHeight));
}

void UiShell::CloseWindowGroup(int Group)
{
	if (Group < 0 || Group >= static_cast<int>(Workspace.Groups.size()) || !Workspace.Groups[Group].InUse)
		return;

	// A torn-off window hands its tabs back to the topmost other window, so closing it never loses a
	// page. Closing the last window closes the overlay itself.
	int Target = -1;

	for (int Ref : Workspace.WindowOrder)
	{
		if (IsContainerWindow(Ref))
		{
			const int First = Workspace.FirstGroupInContainer(ContainerFromWindowRef(Ref));
			if (First >= 0)
				Target = First;
		}
		else if (Ref != Group && Ref >= 0 && Ref < static_cast<int>(Workspace.Groups.size()) && Workspace.Groups[Ref].InUse)
		{
			Target = Ref;
		}
	}

	if (Target >= 0)
	{
		Workspace.DockGroup(Group, Target, DockZone::Center);
		ActiveGroup = Target;
		return;
	}

	const std::function<void()> Close = OverlayClose;
	if (Close)
		Close();
}

void UiShell::CloseContainerWindow(int Container)
{
	if (Container < 0 || Container >= static_cast<int>(Workspace.Containers.size()) ||
		!Workspace.Containers[Container].InUse)
		return;

	std::vector<int> Panels;
	for (const GroupItem& Group : Workspace.Groups)
	{
		if (Group.InUse && Group.Container == Container)
			Panels.insert(Panels.end(), Group.Panels.begin(), Group.Panels.end());
	}

	if (Panels.empty())
		return;

	// Hand the tabs back to the topmost other window, matching a standalone close. Closing the
	// last window closes the overlay itself.
	int Target = -1;
	for (int Ref : Workspace.WindowOrder)
	{
		if (IsContainerWindow(Ref))
		{
			const int Other = ContainerFromWindowRef(Ref);
			if (Other == Container)
				continue;

			const int First = Workspace.FirstGroupInContainer(Other);
			if (First >= 0)
				Target = First;
		}
		else if (Ref >= 0 && Ref < static_cast<int>(Workspace.Groups.size()) &&
			Workspace.Groups[Ref].InUse && Workspace.Groups[Ref].Container != Container)
		{
			Target = Ref;
		}
	}

	if (Target >= 0)
	{
		for (int Panel : Panels)
		{
			if (Panel < 0 || Panel >= static_cast<int>(Workspace.Panels.size()) || !Workspace.Panels[Panel].Open)
				continue;

			const int Group = Workspace.Panels[Panel].Group;
			if (Group < 0 || Group >= static_cast<int>(Workspace.Groups.size()) ||
				Workspace.Groups[Group].Container != Container)
				continue;

			Workspace.DockPanel(Panel, Target, DockZone::Center,
				static_cast<int>(Workspace.Groups[Target].Panels.size()));
		}

		ActiveGroup = Target;
		return;
	}

	const std::function<void()> Close = OverlayClose;
	if (Close)
		Close();
}

void UiShell::ToggleMaximizeContainer(int Container)
{
	if (Container < 0 || Container >= static_cast<int>(Workspace.Containers.size()) ||
		!Workspace.Containers[Container].InUse)
		return;

	ContainerItem& Item = Workspace.Containers[Container];
	const rect Current = Item.AnimRemaining > 0.f ? Item.TargetBounds : Item.Bounds;

	if (Item.Maximized)
	{
		Item.Maximized = false;
		Item.Collapsed = false;
		Workspace.AnimateContainerTo(Container, Item.RestoreBounds);
		return;
	}

	Item.RestoreBounds = Item.Collapsed
		? rect(Current.left, Current.top, Current.right, Current.top + Item.ExpandedHeight)
		: Current;
	Item.Collapsed = false;
	Item.Maximized = true;
	Workspace.MoveContainerToFront(Container);
	Workspace.AnimateContainerTo(Container, WorkspaceRect);
}

void UiShell::ToggleCollapseContainer(int Container)
{
	if (Container < 0 || Container >= static_cast<int>(Workspace.Containers.size()) ||
		!Workspace.Containers[Container].InUse)
		return;

	ContainerItem& Item = Workspace.Containers[Container];
	const rect Current = Item.AnimRemaining > 0.f ? Item.TargetBounds : Item.Bounds;

	if (Item.Collapsed)
	{
		Item.Collapsed = false;
		Workspace.AnimateContainerTo(Container,
			rect(Current.left, Current.top, Current.right, Current.top + Item.ExpandedHeight));
		return;
	}

	// Collapsed windows keep the container header (grip, settings and window buttons).
	Item.ExpandedHeight = Current.height();
	Item.CollapsedHeight = std::round(ContainerHeaderBounds(rect(), Scale).height() + 8.f * Scale);
	Item.Collapsed = true;
	Workspace.AnimateContainerTo(Container,
		rect(Current.left, Current.top, Current.right, Current.top + Item.CollapsedHeight));
}

void UiShell::HandleGroupPress(int GroupIndex, vec2 Point, bool Floating)
{
	GroupItem& Item = Workspace.Groups[GroupIndex];
	ActiveGroup = GroupIndex;

	const bool InContainer = Item.Container >= 0 && Item.Container < static_cast<int>(Workspace.Containers.size()) &&
		Workspace.Containers[Item.Container].InUse;
	const rect WindowBounds = InContainer ? Workspace.Containers[Item.Container].Bounds : Item.Bounds;

	if (OverlayWindowed && Floating)
	{
		if (PointInRect(OverlayGearRect(GroupIndex), Point))
		{
			SettingsOpen = !SettingsOpen;
			Drag = DragInfo{};
			return;
		}

		if (PointInRect(OverlayRectsRect(GroupIndex), Point))
		{
			DebugRects = !DebugRects;
			Drag = DragInfo{};
			return;
		}

		const auto Pressed = [&](int Slot) { return PointInRect(OverlayButtonRect(GroupIndex, Slot), Point); };

		if (Pressed(0) || Pressed(1) || Pressed(2))
		{
			Drag = DragInfo{};

			if (Pressed(0))
				CloseWindowGroup(GroupIndex);
			else if (Pressed(1))
				ToggleMaximizeGroup(GroupIndex);
			else
				ToggleCollapseGroup(GroupIndex);

			return;
		}
	}

	if (Item.NewTab.width() > 1.f && PointInRect(Item.NewTab, Point))
	{
		AddPanelToGroup(GroupIndex);
		return;
	}

	if (Floating && PointInRect(Item.Grip, Point))
	{
		StartGroupDrag(GroupIndex, Point);
		return;
	}

	for (const TabRect& Tab : Item.Tabs)
	{
		if (PointInRect(Tab.Bounds, Point))
		{
			Workspace.ActivatePanel(GroupIndex, Tab.Panel);
			if (RulesForGroup(GroupIndex).Movable)
				StartTabDrag(GroupIndex, Tab.Panel, Point);
			return;
		}
	}

	// Resize from the outer window edge, after the interactive header items so a tab or button
	// that sits in the top few pixels is not swallowed by the resize band.
	if (Floating || InContainer)
	{
		const int Edge = ResizeEdgeAt(WindowBounds, Point);
		if (Edge != 0)
		{
			// A manual resize ends maximize and collapse: the user owns the size again.
			if (!InContainer)
			{
				Item.Maximized = false;
				Item.Collapsed = false;
			}

			Drag = DragInfo{};
			Drag.Kind = InContainer ? 6 : 4;
			Drag.Group = InContainer ? -1 : GroupIndex;
			Drag.Container = InContainer ? Item.Container : -1;
			Drag.Edge = Edge;
			Drag.Started = true;
			Drag.Origin = Point;
			Drag.StartBounds = WindowBounds;
			HoverCursor = EdgeCursor(Edge);
			return;
		}
	}

	if (PointInRect(Item.Header, Point))
	{
		// Container panes are moved only by the parent header; their own header background is not
		// a drag handle. Standalone windows keep the normal header drag.
		if (!InContainer)
			StartGroupDrag(GroupIndex, Point);
		return;
	}

	if (Point.y >= Item.Header.bottom && PointInRect(GroupContentBounds(GroupIndex), Point))
	{
		DispatchContentMouseDown(GroupIndex, Point);
	}
}

void UiShell::UpdateDropTarget(vec2 Point, int IgnoreGroup)
{
	Drag.Target = -1;
	Drag.Zone = DockZone::None;
	Drag.TabIndex = 0;
	Drag.EdgeActive = false;
	Drag.RootDrop = false;
	Drag.EdgeZone = DockZone::None;
	Drag.EdgeRect = rect();

	const float Margin = 12.f * Scale;
	const bool InX = Point.x >= WorkspaceRect.left - Margin && Point.x <= WorkspaceRect.right + Margin;
	const bool InY = Point.y >= WorkspaceRect.top - Margin && Point.y <= WorkspaceRect.bottom + Margin;

	if (!InX || !InY)
		return;

	const int HoverGroup = Workspace.GroupAt(Point, IgnoreGroup);
	const bool OverTabHeader = Drag.Kind == 1 && HoverGroup >= 0 && HoverGroup < static_cast<int>(Workspace.Groups.size()) &&
		Point.y < Workspace.Groups[HoverGroup].Header.bottom;

	// Screen-edge bands are the screen-space dock gesture. In windowed overlay mode a hit here
	// snaps the floating window (or the torn-off tab) to that region; it never rebuilds a
	// full-screen root dock. The normal shell still docks to its root tree.
	if (!OverTabHeader)
	{
		const bool Left = Point.x >= WorkspaceRect.left - Margin && Point.x <= WorkspaceRect.left + Margin;
		const bool Right = Point.x >= WorkspaceRect.right - Margin && Point.x <= WorkspaceRect.right + Margin;
		const bool Top = Point.y >= WorkspaceRect.top - Margin && Point.y <= WorkspaceRect.top + Margin;
		const bool Bottom = Point.y >= WorkspaceRect.bottom - Margin && Point.y <= WorkspaceRect.bottom + Margin;

		DockZone Edge = DockZone::None;

		if (Left && Top)
			Edge = DockZone::TopLeft;
		else if (Right && Top)
			Edge = DockZone::TopRight;
		else if (Left && Bottom)
			Edge = DockZone::BottomLeft;
		else if (Right && Bottom)
			Edge = DockZone::BottomRight;
		else if (Left)
			Edge = DockZone::Left;
		else if (Right)
			Edge = DockZone::Right;
		else if (Top)
			Edge = DockZone::Top;
		else if (Bottom)
			Edge = DockZone::Bottom;

		if (Edge != DockZone::None)
		{
			Drag.EdgeActive = true;
			Drag.EdgeZone = Edge;
			Drag.EdgeRect = EdgeRegion(Edge);
			return;
		}
	}

	// Moving a whole container only uses the screen-edge snap; it is not a group dock drag.
	if (Drag.Kind == 5)
		return;

	if (!PointInRect(WorkspaceRect, Point))
		return;

	const int Group = HoverGroup;
	if (Group < 0)
	{
		// Windowed overlay: empty space is a tear-off target, never a full-screen root dock.
		if (!OverlayWindowed && Workspace.Root < 0 && PointInRect(RootDropRegion(), Point))
			Drag.RootDrop = true;

		return;
	}

	const rect GroupBounds = Workspace.Groups[Group].Bounds;
	const DockZone Guide = GuideZoneAt(Point, GroupBounds);

	if (Drag.Kind == 2)
	{
		if (Workspace.Groups[Group].Floating || Workspace.Groups[Group].Container >= 0)
		{
			if (Point.y < Workspace.Groups[Group].Header.bottom)
			{
				Drag.Target = Group;
				Drag.Zone = DockZone::Center;
				Drag.TabIndex = Workspace.InsertIndexAt(Group, Point.x);
				return;
			}

			// Body: tabs in the middle, split the window at the left/right/top/bottom edge zones.
			// GuideZoneAt only covers the five small cells near the centre, so windows whose body
			// is larger than that plate used to be undockable except as tabs.
			DockZone BodyZone = Workspace.ZoneAt(Group, Point);
			if (Guide != DockZone::None)
				BodyZone = Guide;

			if (BodyZone != DockZone::None)
			{
				Drag.Target = Group;
				Drag.Zone = BodyZone;
				Drag.TabIndex = Workspace.InsertIndexAt(Group, Point.x);
			}

			return;
		}

		rect Cells[5];
		ComputeGuideCells(GroupBounds, Cells);

		rect Plate = Cells[0];
		for (int Index = 1; Index < 5; Index++)
		{
			Plate.left = std::min(Plate.left, Cells[Index].left);
			Plate.top = std::min(Plate.top, Cells[Index].top);
			Plate.right = std::max(Plate.right, Cells[Index].right);
			Plate.bottom = std::max(Plate.bottom, Cells[Index].bottom);
		}

		const float HintPad = 23.f * Scale;
		const rect Hint(Plate.left - HintPad, Plate.top - HintPad, Plate.right + HintPad, Plate.bottom + HintPad);

		if (!PointInRect(Hint, Point))
			return;

		Drag.Target = Group;
		Drag.Zone = Guide;
		Drag.TabIndex = Workspace.InsertIndexAt(Group, Point.x);
		return;
	}

	Drag.Target = Group;
	Drag.Zone = Workspace.ZoneAt(Group, Point);
	Drag.TabIndex = Workspace.InsertIndexAt(Group, Point.x);

	if (Guide != DockZone::None)
		Drag.Zone = Guide;

	// Dropping on a floating window's or pane's header docks as a tab; its body edges split it.
	if ((Workspace.Groups[Group].Floating || Workspace.Groups[Group].Container >= 0) &&
		Point.y < Workspace.Groups[Group].Header.bottom)
		Drag.Zone = DockZone::Center;
}

void UiShell::UpdateGroupDrag(vec2 Point)
{
	if (Drag.Group < 0 || Drag.Group >= static_cast<int>(Workspace.Groups.size()) || !Workspace.Groups[Drag.Group].InUse)
		return;

	GroupItem& Item = Workspace.Groups[Drag.Group];

	if (!Item.Floating)
	{
		const rect Previous = Drag.StartBounds;
		Workspace.DetachGroup(Drag.Group);

		rect Restored = Previous;

		if (Previous.width() >= WorkspaceRect.width() - 2.f * Scale && Previous.height() >= WorkspaceRect.height() - 2.f * Scale)
		{
			const float Width = std::min(std::max(Previous.width() * 0.7f, 420.f * Scale), WorkspaceRect.width());
			const float Height = std::min(std::max(Previous.height() * 0.7f, 300.f * Scale), WorkspaceRect.height());
			const float Left = std::clamp(Drag.Origin.x - Width * 0.3f, WorkspaceRect.left, WorkspaceRect.right - Width);
			const float Top = std::clamp(Drag.Origin.y - 16.f * Scale, WorkspaceRect.top, WorkspaceRect.bottom - Height);
			Restored = rect(Left, Top, Left + Width, Top + Height);
		}

		Item.Bounds = Restored;
		Drag.StartBounds = Restored;
	}

	const vec2 Offset = Drag.Origin - Drag.StartBounds.point();
	Item.Bounds = rect(Point - Offset, Drag.StartBounds.size());
	Item.TargetBounds = Item.Bounds;
	Item.AnimRemaining = 0.f;

	UpdateDropTarget(Point, Drag.Group);
}

void UiShell::UpdateContainerDrag(vec2 Point)
{
	if (Drag.Container < 0 || Drag.Container >= static_cast<int>(Workspace.Containers.size()) || !Workspace.Containers[Drag.Container].InUse)
		return;

	ContainerItem& Container = Workspace.Containers[Drag.Container];
	const vec2 Offset = Drag.Origin - Drag.StartBounds.point();
	Container.Bounds = rect(Point - Offset, Drag.StartBounds.size());
	Container.TargetBounds = Container.Bounds;
	Container.AnimRemaining = 0.f;

	UpdateDropTarget(Point, -1);
}

void UiShell::ApplyContainerResize(vec2 Point)
{
	if (Drag.Container < 0 || Drag.Container >= static_cast<int>(Workspace.Containers.size()) || !Workspace.Containers[Drag.Container].InUse)
		return;

	const float MinWidth = 280.f * Scale;
	const float MinHeight = 180.f * Scale;

	float Left = Drag.StartBounds.left;
	float Top = Drag.StartBounds.top;
	float Right = Drag.StartBounds.right;
	float Bottom = Drag.StartBounds.bottom;

	if (Drag.Edge & 1)
		Left = std::min(Point.x, Right - MinWidth);
	if (Drag.Edge & 2)
		Right = std::max(Point.x, Left + MinWidth);
	if (Drag.Edge & 4)
		Top = std::min(Point.y, Bottom - MinHeight);
	if (Drag.Edge & 8)
		Bottom = std::max(Point.y, Top + MinHeight);

	ContainerItem& Container = Workspace.Containers[Drag.Container];
	Container.Bounds = rect(Left, Top, Right, Bottom);
	Container.TargetBounds = Container.Bounds;
	Container.AnimRemaining = 0.f;
}

void UiShell::ApplyDividerDrag(vec2 Point)
{
	if (Drag.Divider < 0 || Drag.Divider >= static_cast<int>(Workspace.Nodes.size()))
		return;

	LayoutNode& Node = Workspace.Nodes[Drag.Divider];
	if (!Node.InUse || Node.Leaf)
		return;

	const float Span = Node.Horizontal ? Node.Bounds.width() : Node.Bounds.height();
	if (Span <= 1.f)
		return;

	const float Ratio = Node.Horizontal ? (Point.x - Node.Bounds.left) / Span : (Point.y - Node.Bounds.top) / Span;
	const float MinRatio = std::clamp(120.f * Scale / Span, 0.05f, 0.5f);
	Node.Ratio = std::clamp(Ratio, MinRatio, 1.f - MinRatio);
}

void UiShell::ApplyFloatResize(vec2 Point)
{
	if (Drag.Group < 0 || Drag.Group >= static_cast<int>(Workspace.Groups.size()) || !Workspace.Groups[Drag.Group].InUse)
		return;

	const float MinWidth = 280.f * Scale;
	const float MinHeight = 180.f * Scale;

	float Left = Drag.StartBounds.left;
	float Top = Drag.StartBounds.top;
	float Right = Drag.StartBounds.right;
	float Bottom = Drag.StartBounds.bottom;

	if (Drag.Edge & 1)
		Left = std::min(Point.x, Right - MinWidth);
	if (Drag.Edge & 2)
		Right = std::max(Point.x, Left + MinWidth);
	if (Drag.Edge & 4)
		Top = std::min(Point.y, Bottom - MinHeight);
	if (Drag.Edge & 8)
		Bottom = std::max(Point.y, Top + MinHeight);

	Workspace.Groups[Drag.Group].Bounds = rect(Left, Top, Right, Bottom);
	Workspace.Groups[Drag.Group].TargetBounds = Workspace.Groups[Drag.Group].Bounds;
	Workspace.Groups[Drag.Group].AnimRemaining = 0.f;
}

void UiShell::TearOffPanel(int Panel, vec2 Point, rect Target)
{
	if (Panel < 0 || Panel >= static_cast<int>(Workspace.Panels.size()) || !Workspace.Panels[Panel].Open)
		return;

	const bool Snap = Target.width() > 1.f && Target.height() > 1.f;
	const float DefaultWidth = 340.f * Scale;
	const float DefaultHeight = 240.f * Scale;
	rect Bounds(Point.x - 40.f * Scale, Point.y - 16.f * Scale,
		Point.x - 40.f * Scale + DefaultWidth, Point.y - 16.f * Scale + DefaultHeight);

	if (Snap)
	{
		const float Width = std::min(280.f * Scale, Target.width());
		const float Height = std::min(190.f * Scale, Target.height());
		const float Left = std::clamp(Point.x - Width * 0.5f, Target.left, Target.right - Width);
		const float Top = std::clamp(Point.y - Height * 0.5f, Target.top, Target.bottom - Height);
		Bounds = rect(Left, Top, Left + Width, Top + Height);
	}

	const int Group = Workspace.CreateFloatingGroup(Bounds);
	Workspace.DockPanel(Panel, Group, DockZone::Center, 0);

	if (Snap)
		Workspace.AnimateGroupTo(Group, Target);

	if (Workspace.Groups[Group].InUse)
		ActiveGroup = Group;
}

int UiShell::ResizeEdgeAt(rect Bounds, vec2 Point) const
{
	if (!PointInRect(Bounds, Point))
		return 0;

	const float ZoneSize = 6.f * Scale;
	int Edge = 0;

	if (Point.x - Bounds.left <= ZoneSize)
		Edge |= 1;
	if (Bounds.right - Point.x <= ZoneSize)
		Edge |= 2;
	if (Point.y - Bounds.top <= ZoneSize)
		Edge |= 4;
	if (Bounds.bottom - Point.y <= ZoneSize)
		Edge |= 8;

	return Edge;
}

int UiShell::EdgeCursor(int Edge) const
{
	switch (Edge)
	{
	case 1:
	case 2:
		return 1;
	case 4:
	case 8:
		return 2;
	case 5:
	case 10:
		return 3;
	case 6:
	case 9:
		return 4;
	default:
		return 0;
	}
}

void UiShell::UpdateHoverCursor(vec2 Point)
{
	HoverCursor = 0;

	if (!MouseInside || SettingsOpen)
		return;

	for (size_t Index = Workspace.WindowOrder.size(); Index > 0; Index--)
	{
		const int Ref = Workspace.WindowOrder[Index - 1];

		if (IsContainerWindow(Ref))
		{
			const int Container = ContainerFromWindowRef(Ref);
			if (Container < 0 || Container >= static_cast<int>(Workspace.Containers.size()) || !Workspace.Containers[Container].InUse)
				continue;

			const ContainerItem& Item = Workspace.Containers[Container];
			if (!PointInRect(Item.Bounds, Point))
				continue;

			bool OnButton = false;
			for (int Slot = 0; Slot < HeaderWindowSlots; Slot++)
			{
				const rect Button = ContainerButtonRect(Container, Slot);
				if (Button.width() > 0.f && PointInRect(Button, Point))
					OnButton = true;
			}

			if (OnButton || PointInRect(ContainerGearRect(Container), Point) || PointInRect(ContainerRectsRect(Container), Point))
				return;

			if (PointInRect(ContainerHeaderBounds(Item.Bounds, Scale), Point))
			{
				HoverCursor = 5;
				return;
			}

			const int Edge = ResizeEdgeAt(Item.Bounds, Point);
			if (Edge != 0)
				HoverCursor = EdgeCursor(Edge);

			return;
		}

		const int Group = Ref;
		if (Group < 0 || Group >= static_cast<int>(Workspace.Groups.size()) || !Workspace.Groups[Group].InUse)
			continue;

		if (!PointInRect(Workspace.Groups[Group].Bounds, Point))
			continue;

		const int Edge = ResizeEdgeAt(Workspace.Groups[Group].Bounds, Point);
		if (Edge != 0)
			HoverCursor = EdgeCursor(Edge);

		return;
	}
	const int Divider = Workspace.DividerAt(Point);
	if (Divider >= 0 && Divider < static_cast<int>(Workspace.Nodes.size()))
		HoverCursor = Workspace.Nodes[Divider].Horizontal ? 1 : 2;
}

void UiShell::OnMouseMove(vec2 Point)
{
	Mouse = Point;
	MouseInside = true;

	if (!Ready)
		return;

	if (SearchDragging)
	{
		SearchCaret = SearchCaretAt(ActiveGroup, Point);
		return;
	}

	if (ContentDragPanel >= 0 && ContentDragKind != 0)
	{
		if (PanelContent* Content = ContentForPanel(ContentDragPanel))
			Content->OnMouseMove(Point, ContentDragNode, ContentDragKind);

		return;
	}

	if (PickerOpen && CustomPicker && DraggingPickerSv)
	{
		const vec2 Center = PickerSv.center();
		const float Radius = std::max(1.f, PickerSv.width() * 0.5f);
		const float DX = (Point.x - Center.x) / Radius;
		const float DY = (Point.y - Center.y) / Radius;
		const float Distance = std::sqrt(DX * DX + DY * DY);

		PickerSat = std::clamp(Distance, 0.f, 1.f);

		float Hue = std::atan2(DY, DX) / 6.28318530718f;
		if (Hue < 0.f)
			Hue += 1.f;

		PickerHue = Hue;
		UpdatePickerColor();
		return;
	}

	if (PickerOpen && CustomPicker && DraggingPickerHue)
	{
		PickerVal = std::clamp((Point.x - PickerHueBar.left) / std::max(1.f, PickerHueBar.width()), 0.f, 1.f);
		UpdatePickerColor();
		return;
	}

	if (PickerOpen && DraggingPickerSv)
	{
		const float Width = std::max(1.f, PickerSv.width());
		const float Height = std::max(1.f, PickerSv.height());
		PickerSat = std::clamp((Point.x - PickerSv.left) / Width, 0.f, 1.f);
		PickerVal = 1.f - std::clamp((Point.y - PickerSv.top) / Height, 0.f, 1.f);
		UpdatePickerColor();
		return;
	}

	if (PickerOpen && DraggingPickerHue)
	{
		const float Width = std::max(1.f, PickerHueBar.width());
		PickerHue = std::clamp((Point.x - PickerHueBar.left) / Width, 0.f, 1.f);
		UpdatePickerColor();
		return;
	}

	if (DraggingSurface && SettingsOpen)
	{
		SurfaceOpacity = 0.20f + SliderFraction(Settings.SurfaceSlider, Point.x) * 0.75f;
		ApplyGlass();
		return;
	}

	if (DraggingGlass && SettingsOpen)
	{
		GlassTint = 0.12f + SliderFraction(Settings.TintSlider, Point.x) * 0.83f;
		ApplyGlass();
		return;
	}

	if (Drag.Kind != 0)
	{
		if ((Drag.Kind == 1 || Drag.Kind == 2 || Drag.Kind == 5) && !Drag.Started)
		{
			if ((Point - Drag.Origin).length() > 4.f * Scale)
				Drag.Started = true;
		}

		if (Drag.Started)
		{

			if (Drag.Kind == 1)
			{
				UpdateDropTarget(Point, -1);
				HoverCursor = 5;
			}
			else if (Drag.Kind == 2)
			{
				UpdateGroupDrag(Point);
				HoverCursor = 5;
			}
			else if (Drag.Kind == 3)
			{
				ApplyDividerDrag(Point);
			}
			else if (Drag.Kind == 4)
			{
				ApplyFloatResize(Point);
			}
			else if (Drag.Kind == 5)
			{
				UpdateContainerDrag(Point);
				HoverCursor = 5;
			}
			else if (Drag.Kind == 6)
			{
				ApplyContainerResize(Point);
			}
		}

		return;
	}

	UpdateHoverCursor(Point);
}

void UiShell::OnMouseDown(vec2 Point)
{
	Mouse = Point;
	MouseInside = true;

	if (!Ready)
		return;

	if (OverlayWindowed && SearchEnabled)
	{
		// Topmost group first so a search field on a raised window wins over the one below it.
		for (int Index = static_cast<int>(DrawOrder.size()) - 1; Index >= 0; Index--)
		{
			const int Group = DrawOrder[static_cast<size_t>(Index)];
			const rect Field = SearchRect(Group);

			if (Field.width() <= 0.f || !PointInRect(Field, Point))
				continue;

			const bool Shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
			const bool WasFocused = SearchFocused && ActiveGroup == Group;
			const int OldAnchor = SearchAnchor;

			ActiveGroup = Group;
			BeginSearchEdit();
			SearchCaret = SearchCaretAt(Group, Point);
			SearchAnchor = Shift && WasFocused && OldAnchor >= 0 ? OldAnchor : SearchCaret;
			SearchDragging = true;
			return;
		}

		if (SearchFocused)
		{
			const int Hit = SearchHitAt(Point);

			if (Hit >= 0)
			{
				JumpToSearchHit(Hit);
				return;
			}

			if (SearchPopupOpen() && PointInRect(SearchPopupRect(), Point))
				return;

			SearchFocused = false;
			SearchQuery.clear();
			SearchCaret = 0;
			SearchAnchor = -1;
			SearchDragging = false;
			SearchResults.clear();
		}
	}

	// Popups go first: choosing a suggestion must not blur the input that owns it.
	if (HandleContentOverlay(Point))
		return;

	ClearContentFocus();
	TooltipDismissed = true;

	if (!OverlayWindowed && PointInRect(WindowClose, Point))
	{
		DestroyWindow(Window);
		return;
	}

	if (!OverlayWindowed && PointInRect(WindowMin, Point))
	{
		ShowWindow(Window, SW_MINIMIZE);
		return;
	}

	if (!OverlayWindowed && PointInRect(WindowMax, Point))
	{
		ShowWindow(Window, IsZoomed(Window) ? SW_RESTORE : SW_MAXIMIZE);
		return;
	}

	if (PickerOpen)
	{
		if (CustomPicker && PointInRect(PickerApply, Point))
		{
			if (CustomPickerChange)
				CustomPickerChange(CustomPickerValue);

			PickerOpen = false;
			DraggingPickerSv = false;
			DraggingPickerHue = false;
			return;
		}

		if (CustomPicker && PointInRect(PickerReset, Point))
		{
			CustomPickerValue = CustomPickerOriginal;
			RgbToHsv(CustomPickerOriginal, PickerHue, PickerSat, PickerVal);
			PickerAlpha = CustomPickerOriginal.a;
			PickerTextureVal = -1.f;
			BuildPickerTextures();
			return;
		}

		if (CustomPicker && PointInRect(PickerSv, Point))
		{
			const vec2 Center = PickerSv.center();
			const float Radius = std::max(1.f, PickerSv.width() * 0.5f);
			const float DX = (Point.x - Center.x) / Radius;
			const float DY = (Point.y - Center.y) / Radius;
			const float Distance = std::sqrt(DX * DX + DY * DY);

			if (Distance <= 1.f)
			{
				DraggingPickerSv = true;
				DraggingPickerHue = false;
				PickerSat = std::clamp(Distance, 0.f, 1.f);

				float Hue = std::atan2(DY, DX) / 6.28318530718f;
				if (Hue < 0.f)
					Hue += 1.f;

				PickerHue = Hue;
				UpdatePickerColor();
			}

			return;
		}

		if (CustomPicker && PointInRect(PickerHueBar, Point))
		{
			DraggingPickerHue = true;
			DraggingPickerSv = false;
			PickerVal = std::clamp((Point.x - PickerHueBar.left) / std::max(1.f, PickerHueBar.width()), 0.f, 1.f);
			UpdatePickerColor();
			return;
		}

		if (PointInRect(PickerSv, Point))
		{
			DraggingPickerSv = true;
			DraggingPickerHue = false;
			const float Width = std::max(1.f, PickerSv.width());
			const float Height = std::max(1.f, PickerSv.height());
			PickerSat = std::clamp((Point.x - PickerSv.left) / Width, 0.f, 1.f);
			PickerVal = 1.f - std::clamp((Point.y - PickerSv.top) / Height, 0.f, 1.f);
			UpdatePickerColor();
			return;
		}

		if (PointInRect(PickerHueBar, Point))
		{
			DraggingPickerHue = true;
			DraggingPickerSv = false;
			const float Width = std::max(1.f, PickerHueBar.width());
			PickerHue = std::clamp((Point.x - PickerHueBar.left) / Width, 0.f, 1.f);
			UpdatePickerColor();
			return;
		}

		// Clicks on the picker body keep it open; only the close glyph or an outside click dismisses it.
		if (PointInRect(PickerRect, Point) && !PointInRect(PickerCloseRect(), Point))
			return;

		PickerOpen = false;
		DraggingPickerSv = false;
		DraggingPickerHue = false;

		if (PointInRect(PickerRect, Point))
			return;

		// An outside click inside the settings card falls through so another swatch or row reacts immediately.
		if (!PointInRect(Settings.Card, Point))
		{
			SettingsOpen = false;
			return;
		}
	}

	if (SettingsOpen)
	{
		const SettingsLayout& L = Settings;

		if (PointInRect(L.Close, Point) || !PointInRect(L.Card, Point))
		{
			SettingsOpen = false;
			return;
		}

		if (PointInRect(L.GlassRow, Point))
		{
			GlassMode = !GlassMode;
			ApplyGlass();
			return;
		}

		for (size_t Index = 0; Index < SettingsToggles.size() && Index < L.ExtraRows.size(); Index++)
		{
			if (!PointInRect(L.ExtraRows[Index], Point))
				continue;

			HostToggle& Toggle = SettingsToggles[Index];
			const bool On = Toggle.Get ? Toggle.Get() : false;
			if (Toggle.Set)
				Toggle.Set(!On);
			return;
		}

		// Slider rows react anywhere on the row (label line included); they are inert while glass is off.
		if (GlassMode && PointInRect(L.TintRow, Point))
		{
			DraggingGlass = true;
			DraggingSurface = false;
			GlassTint = 0.12f + SliderFraction(L.TintSlider, Point.x) * 0.83f;
			ApplyGlass();
			return;
		}

		if (GlassMode && PointInRect(L.SurfaceRow, Point))
		{
			DraggingSurface = true;
			DraggingGlass = false;
			SurfaceOpacity = 0.20f + SliderFraction(L.SurfaceSlider, Point.x) * 0.75f;
			ApplyGlass();
			return;
		}

		for (size_t Index = 0; Index < L.Themes.size(); Index++)
		{
			if (PointInRect(L.Themes[Index], Point))
			{
				SetTheme(static_cast<int>(Index));
				return;
			}
		}

		for (size_t Index = 0; Index < L.Colors.size(); Index++)
		{
			if (PointInRect(L.Colors[Index], Point))
			{
				OpenPicker(static_cast<int>(Index));
				return;
			}
		}

		if (ThemeIndex < 0 && PointInRect(L.Reset, Point))
			SetTheme(ThemeOrigin);

		return;
	}

	if (!OverlayWindowed && PointInRect(SettingsButton, Point))
	{
		SettingsOpen = true;
		Drag = DragInfo{};
		return;
	}

	if (AppBarButton.width() > 0.f && PointInRect(AppBarButton, Point))
	{
		Drag = DragInfo{};
		std::function<void()> Click = AppBarClick;
		if (Click)
			Click();
		return;
	}

	if (PointInRect(NewPanelButton, Point))
	{
		CreatePanelInTarget();
		return;
	}

	for (size_t Index = Workspace.WindowOrder.size(); Index > 0; Index--)
	{
		const int Ref = Workspace.WindowOrder[Index - 1];

		if (IsContainerWindow(Ref))
		{
			const int Container = ContainerFromWindowRef(Ref);
			if (Container < 0 || Container >= static_cast<int>(Workspace.Containers.size()) || !Workspace.Containers[Container].InUse)
				continue;

			const ContainerItem& Item = Workspace.Containers[Container];
			if (!PointInRect(Item.Bounds, Point))
				continue;

			int Child = -1;
			for (size_t GroupIndex = 0; GroupIndex < Workspace.Groups.size(); GroupIndex++)
			{
				const GroupItem& Pane = Workspace.Groups[GroupIndex];
				if (Pane.InUse && Pane.Container == Container && PointInRect(Pane.Bounds, Point))
				{
					Child = static_cast<int>(GroupIndex);
					break;
				}
			}

			Workspace.MoveContainerToFront(Container);

			if (OverlayWindowed)
			{
				for (int Slot = 0; Slot < HeaderWindowSlots; Slot++)
				{
					const rect Button = ContainerButtonRect(Container, Slot);
					if (Button.width() <= 0.f || !PointInRect(Button, Point))
						continue;

					Drag = DragInfo{};

					if (Slot == 0)
						CloseContainerWindow(Container);
					else if (Slot == 1)
						ToggleMaximizeContainer(Container);
					else
						ToggleCollapseContainer(Container);

					return;
				}

				if (PointInRect(ContainerGearRect(Container), Point))
				{
					SettingsOpen = !SettingsOpen;
					Drag = DragInfo{};
					return;
				}

				if (PointInRect(ContainerRectsRect(Container), Point))
				{
					DebugRects = !DebugRects;
					Drag = DragInfo{};
					return;
				}
			}

			if (PointInRect(ContainerHeaderBounds(Item.Bounds, Scale), Point))
			{
				StartContainerDrag(Container, Point);
				return;
			}

			if (Child >= 0)
			{
				HandleGroupPress(Child, Point, true);
				return;
			}

			const int Edge = ResizeEdgeAt(Item.Bounds, Point);
			if (Edge != 0)
			{
				Drag = DragInfo{};
				Drag.Kind = 6;
				Drag.Container = Container;
				Drag.Edge = Edge;
				Drag.Started = true;
				Drag.Origin = Point;
				Drag.StartBounds = Item.Bounds;
				HoverCursor = EdgeCursor(Edge);
				return;
			}

			// Click landed on the container frame/gap; divider hit testing runs next.
			break;
		}

		const int Group = Ref;
		if (Group < 0 || Group >= static_cast<int>(Workspace.Groups.size()) || !Workspace.Groups[Group].InUse)
			continue;

		if (!PointInRect(Workspace.Groups[Group].Bounds, Point))
			continue;

		Workspace.MoveGroupToFront(Group);
		HandleGroupPress(Group, Point, true);
		return;
	}

	const int Divider = Workspace.DividerAt(Point);
	if (Divider >= 0 && Divider < static_cast<int>(Workspace.Nodes.size()))
	{
		Drag = DragInfo{};
		Drag.Kind = 3;
		Drag.Divider = Divider;
		Drag.Started = true;
		Drag.Origin = Point;
		HoverCursor = Workspace.Nodes[Divider].Horizontal ? 1 : 2;
		return;
	}

	const int Group = Workspace.GroupAt(Point, -1);
	if (Group >= 0)
	{
		HandleGroupPress(Group, Point, false);
		return;
	}

	ActiveGroup = -1;
}

void UiShell::OnMouseUp(vec2 Point)
{
	Mouse = Point;
	SearchDragging = false;
	DraggingGlass = false;
	DraggingSurface = false;
	DraggingPickerSv = false;
	DraggingPickerHue = false;

	if (!Ready)
		return;

	if (ContentDragPanel >= 0)
	{
		if (PanelContent* Content = ContentForPanel(ContentDragPanel))
			Content->OnMouseUp(Point);

		ContentDragPanel = -1;
		ContentDragNode = -1;
		ContentDragKind = 0;
	}

	if (Drag.Kind == 5)
	{
		if (Drag.Started && Drag.EdgeActive && Drag.EdgeZone != DockZone::None)
			Workspace.AnimateContainerTo(Drag.Container, Drag.EdgeRect);
	}
	else if (Drag.Kind == 6)
	{
		// Resize already applied while dragging.
	}
	else if (Drag.Kind == 1 && Drag.Started)
	{
		if (Drag.EdgeActive && Drag.EdgeZone != DockZone::None)
		{
			if (OverlayWindowed)
			{
				// Screen-space dock: a torn-off tab becomes a floating window occupying that
				// screen region. No root dock group is created.
				TearOffPanel(Drag.Panel, Point, Drag.EdgeRect);
			}
			else if (Drag.EdgeZone == DockZone::Left || Drag.EdgeZone == DockZone::Right ||
				Drag.EdgeZone == DockZone::Top || Drag.EdgeZone == DockZone::Bottom)
				Workspace.DockPanelToEdge(Drag.Panel, Drag.EdgeZone, WorkspaceRect);
			else
				TearOffPanel(Drag.Panel, Point, Drag.EdgeRect);
		}
		else if (Drag.Target >= 0 && Drag.Zone != DockZone::None)
			Workspace.DockPanel(Drag.Panel, Drag.Target, Drag.Zone, Drag.TabIndex);
		else if (Drag.RootDrop && Drag.Panel >= 0 && Drag.Panel < static_cast<int>(Workspace.Panels.size()) &&
			Workspace.Panels[Drag.Panel].Group >= 0)
			Workspace.RestoreRoot(Workspace.Panels[Drag.Panel].Group, WorkspaceRect);
		else
			TearOffPanel(Drag.Panel, Point, rect());
	}
	else if (Drag.Kind == 2 && Drag.Started)
	{
		if (Drag.EdgeActive && Drag.EdgeZone != DockZone::None)
		{
			if (OverlayWindowed)
			{
				if (Drag.Group >= 0 && Drag.Group < static_cast<int>(Workspace.Groups.size()) && Workspace.Groups[Drag.Group].InUse)
				{
					if (!Workspace.Groups[Drag.Group].Floating)
						Workspace.DetachGroup(Drag.Group);

					Workspace.MoveGroupToFront(Drag.Group);
					Workspace.AnimateGroupTo(Drag.Group, Drag.EdgeRect);
				}
			}
			else if (Drag.EdgeZone == DockZone::Left || Drag.EdgeZone == DockZone::Right ||
				Drag.EdgeZone == DockZone::Top || Drag.EdgeZone == DockZone::Bottom)
			{
				Workspace.DockGroupToEdge(Drag.Group, Drag.EdgeZone, WorkspaceRect);
			}
			else if (Drag.Group >= 0 && Drag.Group < static_cast<int>(Workspace.Groups.size()) && Workspace.Groups[Drag.Group].InUse)
			{
				if (!Workspace.Groups[Drag.Group].Floating)
					Workspace.DetachGroup(Drag.Group);

				Workspace.AnimateGroupTo(Drag.Group, Drag.EdgeRect);
			}
		}
		else if (Drag.Target >= 0 && Drag.Zone != DockZone::None)
		{
			Workspace.DockGroup(Drag.Group, Drag.Target, Drag.Zone);
		}
		else if (Drag.RootDrop)
		{
			Workspace.RestoreRoot(Drag.Group, WorkspaceRect);
		}
	}

	Drag = DragInfo{};
	UpdateHoverCursor(Point);
}

void UiShell::OnMouseWheel(float Delta, vec2 Point, bool Horizontal)
{
	if (!Ready || ModalOpen() || Drag.Kind != 0)
		return;

	const rect Client(0.f, 0.f, ClientSize.x, ClientSize.y);

	if (OpenDropPanel >= 0)
	{
		PanelContent* Popup = ContentForPanel(OpenDropPanel);

		if (Popup && IsPanelActive(OpenDropPanel) && PointInRect(Popup->DropdownPopup(OpenDropNode, Client), Point))
		{
			Popup->ScrollDropdown(OpenDropNode, Delta, Client);
			return;
		}

		// Scrolling content elsewhere would slide the dropdown out from under its open popup.
		if (Popup)
			Popup->CloseDropdown();

		OpenDropPanel = -1;
		OpenDropNode = -1;
	}

	const int Group = Workspace.GroupAt(Point);
	if (Group < 0)
		return;

	const GroupItem& Item = Workspace.Groups[Group];

	if (PointInRect(Item.Header, Point) && Item.Panels.size() > 1)
	{
		const auto Current = std::find(Item.Panels.begin(), Item.Panels.end(), Item.Active);
		const int Index = Current == Item.Panels.end() ? 0 : static_cast<int>(Current - Item.Panels.begin());
		const int Next = std::clamp(Index + (Delta < 0.f ? 1 : -1), 0, static_cast<int>(Item.Panels.size()) - 1);
		Workspace.ActivatePanel(Group, Item.Panels[Next]);
		ActiveGroup = Group;
		return;
	}

	PanelContent* Content = ActiveContent(Group);
	if (!Content || !PointInRect(GroupContentBounds(Group), Point))
		return;

	Content->OnWheel(Point, Delta, Horizontal);
}

void UiShell::OnMouseLeave()
{
	MouseInside = false;
	UpdateHoverCursor(Mouse);
}

void UiShell::OnKeyDown(int Key)
{
	if (OverlayWindowed && SearchEnabled)
	{
		const bool Control = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
		const bool Shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;

		if (Control && (Key == 'K' || Key == 'k'))
		{
			FocusSearch();
			return;
		}

		if (SearchFocused)
		{
			const int Length = static_cast<int>(SearchQuery.size());
			SearchCaret = std::clamp(SearchCaret, 0, Length);

			if (Control)
			{
				switch (Key)
				{
				case 'A':
					SearchAnchor = 0;
					SearchCaret = Length;
					return;
				case 'C':
					WriteShellClipboard(SearchAnchor >= 0 ? SearchSelected() : SearchQuery);
					return;
				case 'X':
				{
					if (SearchAnchor < 0)
						return;

					WriteShellClipboard(SearchSelected());
					SearchEraseSelection();
					RefreshSearch();
					return;
				}
				case 'V':
					SearchInsert(ReadShellClipboard());
					return;
				default:
					break;
				}
			}

			switch (Key)
			{
			case VK_ESCAPE:
				SearchFocused = false;
				SearchQuery.clear();
				SearchCaret = 0;
				SearchAnchor = -1;
				SearchResults.clear();
				return;
			case VK_RETURN:
				if (!SearchResults.empty())
					JumpToSearchHit(SearchSelection);
				return;
			case VK_UP:
				if (!SearchResults.empty())
					SearchSelection = (SearchSelection + static_cast<int>(SearchResults.size()) - 1) % static_cast<int>(SearchResults.size());
				return;
			case VK_DOWN:
				if (!SearchResults.empty())
					SearchSelection = (SearchSelection + 1) % static_cast<int>(SearchResults.size());
				return;
			case VK_LEFT:
				if (Shift)
				{
					if (SearchAnchor < 0)
						SearchAnchor = SearchCaret;

					SearchCaret = std::max(0, SearchCaret - 1);
				}
				else if (SearchAnchor >= 0)
				{
					SearchCaret = std::min(SearchAnchor, SearchCaret);
					SearchAnchor = -1;
				}
				else
				{
					SearchCaret = std::max(0, SearchCaret - 1);
				}

				return;
			case VK_RIGHT:
				if (Shift)
				{
					if (SearchAnchor < 0)
						SearchAnchor = SearchCaret;

					SearchCaret = std::min(Length, SearchCaret + 1);
				}
				else if (SearchAnchor >= 0)
				{
					SearchCaret = std::max(SearchAnchor, SearchCaret);
					SearchAnchor = -1;
				}
				else
				{
					SearchCaret = std::min(Length, SearchCaret + 1);
				}

				return;
			case VK_HOME:
				if (Shift && SearchAnchor < 0)
					SearchAnchor = SearchCaret;

				SearchCaret = 0;

				if (!Shift)
					SearchAnchor = -1;

				return;
			case VK_END:
				if (Shift && SearchAnchor < 0)
					SearchAnchor = SearchCaret;

				SearchCaret = Length;

				if (!Shift)
					SearchAnchor = -1;

				return;
			case VK_BACK:
				if (SearchAnchor >= 0)
				{
					SearchEraseSelection();
				}
				else if (SearchCaret > 0)
				{
					SearchQuery.erase(static_cast<size_t>(SearchCaret - 1), 1);
					SearchCaret--;
				}

				RefreshSearch();
				return;
			case VK_DELETE:
				if (SearchAnchor >= 0)
				{
					SearchEraseSelection();
				}
				else if (SearchCaret < Length)
				{
					SearchQuery.erase(static_cast<size_t>(SearchCaret), 1);
				}

				RefreshSearch();
				return;
			default:
				// Character keys arrive through OnChar; swallow the rest so content never sees them.
				return;
			}
		}
	}

	if (FocusedPanel >= 0)
	{
		PanelContent* Content = ContentForPanel(FocusedPanel);

		if (Content && IsPanelActive(FocusedPanel) && Content->OnKey(Key))
		{
			TrackOpenDropdown(FocusedPanel);

			return;
		}
	}

	if (Key == VK_ESCAPE)
	{
		if (Drag.Kind != 0 || ContentDragPanel >= 0)
		{
			OnCaptureLost();
			return;
		}

		if (OpenDropPanel >= 0)
		{
			if (PanelContent* Content = ContentForPanel(OpenDropPanel))
				Content->CloseDropdown();

			OpenDropPanel = -1;
			OpenDropNode = -1;
			return;
		}

		PickerOpen = false;
		SettingsOpen = false;
	}
}

void UiShell::OnChar(wchar_t Char)
{
	if (SearchFocused)
	{
		if (Char >= 32 && Char != 127 && SearchQuery.size() < 40)
			SearchInsert(std::wstring(1, Char));

		return;
	}

	if (OverlayWindowed && SearchEnabled && Char == L'/' && FocusedPanel < 0)
	{
		FocusSearch();
		return;
	}

	if (FocusedPanel >= 0)
	{
		PanelContent* Content = ContentForPanel(FocusedPanel);

		if (Content && IsPanelActive(FocusedPanel))
		{
			Content->OnChar(Char);
			TrackOpenDropdown(FocusedPanel);

			return;
		}
	}
}

void UiShell::OnRightMouseDown(vec2 Point)
{
	Mouse = Point;
	MouseInside = true;

	if (!Ready)
		return;

	if (SettingsOpen)
	{
		SettingsOpen = false;
		PickerOpen = false;
		return;
	}

	TooltipDismissed = true;

	if (OpenDropPanel >= 0)
	{
		if (PanelContent* Content = ContentForPanel(OpenDropPanel))
			Content->CloseDropdown();

		OpenDropPanel = -1;
		OpenDropNode = -1;
	}

	const int Group = Workspace.GroupAt(Point);
	if (Group < 0)
		return;

	if (PointInRect(GroupContentBounds(Group), Point))
	{
		PanelContent* Content = ActiveContent(Group);

		if (Content && Content->OnRightMouseDown(Point))
		{
			ActiveGroup = Group;
			FocusedPanel = ActivePanel(Group);
		}
	}
}

LPCWSTR UiShell::CursorName() const
{
	if (HoverCursor != 0)
	{
		switch (HoverCursor)
		{
		case 1:
			return IDC_SIZEWE;
		case 2:
			return IDC_SIZENS;
		case 3:
			return IDC_SIZENWSE;
		case 4:
			return IDC_SIZENESW;
		case 5:
			return IDC_SIZEALL;
		default:
			break;
		}
	}

	// Content widgets own their cursor while the pointer is over them (drag handles report resize).
	if (Window)
	{
		const int Group = Workspace.GroupAt(Mouse);
		const int Panel = Group >= 0 ? ActivePanel(Group) : -1;
		if (Panel >= 0 && Panel < static_cast<int>(PanelContents.size()) && PanelContents[Panel])
		{
			if (LPCWSTR ContentCursor = PanelContents[Panel]->CursorAt(Mouse))
				return ContentCursor;
		}
	}

	return IDC_ARROW;
}

LRESULT UiShell::HitTest(vec2 Point) const
{
	if (!Window || ClientSize.x < 1.f || ClientSize.y < 1.f)
		return HTCLIENT;

	// The overlay's window is the game's; never advertise non-client resize/caption regions.
	if (OverlayWindowed)
		return HTCLIENT;

	if (!IsZoomed(Window))
	{
		const float Border = 6.f * Scale;
		const bool Left = Point.x < Border;
		const bool Right = Point.x >= ClientSize.x - Border;
		const bool Top = Point.y < Border;
		const bool Bottom = Point.y >= ClientSize.y - Border;

		if (Top && Left)
			return HTTOPLEFT;
		if (Top && Right)
			return HTTOPRIGHT;
		if (Bottom && Left)
			return HTBOTTOMLEFT;
		if (Bottom && Right)
			return HTBOTTOMRIGHT;
		if (Left)
			return HTLEFT;
		if (Right)
			return HTRIGHT;
		if (Top)
			return HTTOP;
		if (Bottom)
			return HTBOTTOM;
	}

	if (Point.y < AppBarRect.bottom)
	{
		if (PointInRect(WindowMin, Point) || PointInRect(WindowMax, Point) || PointInRect(WindowClose, Point) ||
			PointInRect(SettingsButton, Point) || PointInRect(AppBarButton, Point) || PointInRect(NewPanelButton, Point))
			return HTCLIENT;

		return HTCAPTION;
	}

	return HTCLIENT;
}

bool UiShell::IsOverSurface(vec2 Point) const
{
	const rect Client(0.f, 0.f, ClientSize.x, ClientSize.y);

	if (!Ready || !PointInRect(Client, Point))
		return false;

	if (!OverlayWindowed)
		return true;

	// An interaction in progress keeps the pointer wherever it goes; a modal closes on outside clicks.
	if (Drag.Kind != 0 || ContentDragPanel >= 0 || SearchDragging || DraggingGlass || DraggingSurface ||
		DraggingPickerSv || DraggingPickerHue || ModalOpen())
		return true;

	if (SearchPopupOpen() && PointInRect(SearchPopupRect(), Point))
		return true;

	if (OpenDropPanel >= 0 && OpenDropPanel < static_cast<int>(PanelContents.size()) && IsPanelActive(OpenDropPanel))
	{
		if (const PanelContent* Content = PanelContents[OpenDropPanel].get())
		{
			if (PointInRect(Content->DropdownPopup(OpenDropNode, Client), Point))
				return true;
		}
	}

	if (Workspace.GroupAt(Point) >= 0)
		return true;

	for (const ContainerItem& Container : Workspace.Containers)
	{
		if (Container.InUse && PointInRect(Container.Bounds, Point))
			return true;
	}

	return false;
}
