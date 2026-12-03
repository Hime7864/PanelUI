#pragma once

#include "graphics.hpp"
#include "theme.h"
#include "workspace.h"
#include "framework.h"

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

// Per-group tab rules: whether tabs can be dragged, reordered and torn off.
struct UiTabRules
{
	bool Movable = true;
};

struct UiPanelInit
{
	std::wstring Title;
	DockZone Zone = DockZone::Center;
	int RelativeTo = -1;
	bool Floating = false;
	rect FloatBounds;
	// Fraction of the new split this panel's group occupies when it docks beside another group.
	float Share = 0.5f;
	// False creates the panel without making it the active tab (e.g. a sibling tab after the default).
	bool Activate = true;
	std::function<void(PanelContent&)> Build;
};

class UiShell
{
public:
	void Initialize(HWND Window);
	// In-hook overlay mode: the host owns the renderer (renderer::create_external), the window and
	// the render target. The shell only lays out and draws; window chrome is reduced to a hide
	// button, the app bar disappears and nothing is painted outside the floating group.
	void InitializeExternal(HWND Window, float Scale, bool Windowed = false);
	// Size of the surface the host is drawing into, in pixels. Call whenever it changes.
	void SetExternalSize(float Width, float Height);
	void SetOverlayCloseHandler(std::function<void()> Handler);
	// Tab behaviour. Rules are keyed by group; the title overload resolves the panel's group.
	void SetDefaultTabRules(const UiTabRules& Rules);
	void SetPanelTabRules(const std::wstring& Title, const UiTabRules& Rules);
	bool IsReady() const;
	int FindPanelByTitle(const std::wstring& Title) const;
	// Surface the shell is laying out against, in pixels (external size in overlay mode).
	vec2 ClientArea() const;
	// Bounds of the active floating group (or the first window), in pixels. Hosts use it to size
	// panel-bound effects such as the fluid simulation.
	rect PrimaryGroupBounds() const;
	color AccentColor() const;
	// Effective palette after glass tinting and theme selection.
	const UiTheme& CurrentTheme() const;
	// True when this panel's content is actually drawn: the panel is open, its group is not
	// collapsed, and it is the active tab (a lone pane in a container is always active).
	// Used by overlay hosts to skip per-frame model sync for hidden tabs.
	bool IsContentVisible(const PanelContent* Content) const;
	// True while the shell owns this content object. Refreshes replace the object; hosts that
	// cached a raw PanelContent* (role gates) use this to evict stale pointers.
	bool IsLiveContent(const PanelContent* Content) const;
	void Frame();
	void SetStartupLayout(std::vector<UiPanelInit> Panels);
	// Adds a panel to the running workspace; the first call creates the dock area if the shell has
	// none. Before Initialize the panel is queued as part of the startup layout instead.
	int OpenPanel(UiPanelInit Panel);
	void SetTitle(std::wstring Value);
	// Content factory for tabs created by the shell ("+", New Panel, tab menu New panel).
	// Unset means those tabs open empty.
	void SetDefaultPanelBuild(std::function<void(PanelContent&)> Build);
	// False removes every "add panel" affordance: header "+" buttons, the New Panel app-bar button and
	// the tab-menu entry. Existing panels keep their tab menus.
	void SetPanelCreationEnabled(bool Enabled);
	// Floating overlay chrome. Search adds a field to the active group's header (Ctrl+K or '/'),
	// indexing every panel title and control label; picking a hit activates its panel and scrolls
	// the owning control into view. Status/hint draw in the footer strip under the content.
	void SetSearchEnabled(bool Enabled);
	void SetStatusText(std::wstring Text);
	void SetFooterHint(std::wstring Text);
	// One custom action button in the app bar, drawn next to the settings button as icon + label.
	void SetAppBarAction(UiIcon Icon, std::wstring Label, std::function<void()> OnClick);
	// Swaps only the label (e.g. after picking a file); keeps the icon and callback.
	void SetAppBarLabel(std::wstring Label);
	// Queues a rebuild of every open panel with this title for the next frame. Use it when a model a
	// Build callback reads has changed and the panel must repopulate.
	void RefreshPanels(const std::wstring& Title);
	// Makes the first open panel with this title its group's active tab.
	bool ActivatePanel(const std::wstring& Title);
	void OnMouseMove(vec2 Point);
	void OnMouseDown(vec2 Point);
	void OnRightMouseDown(vec2 Point);
	void OnMouseUp(vec2 Point);
	// Horizontal is the alt+wheel axis: it moves the panel's horizontal scrollbar instead of scrolling
	// vertically. Hosts pass the Alt key state; default keeps the plain wheel vertical.
	void OnMouseWheel(float Delta, vec2 Point, bool Horizontal = false);
	void OnMouseLeave();
	void OnKeyDown(int Key);
	void OnChar(wchar_t Char);
	void OnCaptureLost();
	LPCWSTR CursorName() const;
	LRESULT HitTest(vec2 Point) const;
	// Whether the shell paints or handles input at this client point. Window mode: the whole client.
	// Overlay mode: windows, open popups, an active drag, or anywhere while a modal (settings, colour
	// picker) is open. Transparent overlay hosts make the window click-through when this is false.
	bool IsOverSurface(vec2 Point) const;
	// Applies a palette from UiThemes(); used by the settings card and the standalone style playground.
	void SetTheme(int Index);
	// Opens the floating color wheel for an arbitrary value. OnChange fires live while the user drags.
	void OpenColorPicker(color Initial, std::function<void(color)> OnChange);
	// Host toggles appended to the settings card (the overlay uses them for the fluid backdrop and
	// capture exclusion).
	void AddSettingsToggle(std::wstring Label, std::function<bool()> Get, std::function<void(bool)> Set);
	// Painted over the panel fill and under the tab strip, content shapes and text. Hosts use it for
	// an animated backdrop that belongs to the panel surface (the fluid simulation).
	void SetGroupBackdrop(std::function<void(const rect&, const UiTheme&, float)> Painter);
	// Painted over the content shapes and under the content text, clipped to the content area. Hosts
	// use it for a faint second fluid pass that keeps the marbling visible across cards.
	void SetGroupForeground(std::function<void(const rect&, const UiTheme&, float)> Painter);
	// Painted over the finished frame, above the shell chrome and popups, just before presentation.
	// Hosts use it for window-level indicators such as a drag-and-drop highlight.
	void SetWindowOverlay(std::function<void()> Painter);

private:
	enum class CaptionGlyph
	{
		Minimize,
		Maximize,
		Restore,
		Close,
		Expand
	};

	struct DragInfo
	{
		int Kind = 0;
		int Panel = -1;
		int Group = -1;
		int Container = -1;
		int Divider = -1;
		int Edge = 0;
		bool Started = false;
		vec2 Origin;
		rect StartBounds;
		int Target = -1;
		DockZone Zone = DockZone::None;
		int TabIndex = 0;
		bool EdgeActive = false;
		bool RootDrop = false;
		DockZone EdgeZone = DockZone::None;
		rect EdgeRect;
	};

	void UpdateMetrics();
	void EnsureStartup();
	int CreatePanelWithContent(const std::wstring& Title, int Group, bool Activate, const std::function<void(PanelContent&)>& Build);
	void EnsurePanelContent(int Panel, const std::function<void(PanelContent&)>& Build);
	PanelContent* ContentForPanel(int Panel);
	PanelContent* ActiveContent(int Group);
	int ActivePanel(int Group) const;
	rect GroupContentBounds(int Group) const;
	void LayoutContents(float Delta);
	void DrawGroupContent(int Group, const UiTheme& Theme);
	void DrawGroupContentText(int Group, const UiTheme& Theme, const std::vector<rect>& Clips);
	bool IsPanelActive(int Panel) const;
	void ClearContentFocus();
	void DispatchContentMouseDown(int Group, vec2 Point);
	void DrawContentOverlay();
	bool HandleContentOverlay(vec2 Point);
	// Re-reads which dropdown/autocomplete popup and input of this panel are open/focused after any
	// content input (mouse, key, char), so popups opened from the keyboard are painted and hit-tested.
	void TrackOpenDropdown(int Panel);
	// Content and node of the focused Input when it has a hint tooltip to show; null otherwise.
	PanelContent* FocusedHint(int& Node);
	// Rects that must cut this group's content text: overlays plus every group stacked above it.
	std::vector<rect> GroupCuts(int Group) const;
	bool ModalOpen() const;
	void UpdateHover(float Delta);
	void BuildOccluders();
	void DrawOverlayClippedText(vec2 Point, float Size, const wchar_t* Text, color Tint) const;
	void DrawTooltip();
	rect PickerCloseRect() const;
	void DrawAppBar();
	void CollectGroups(int Node);
	void BuildGroupClips();
	void DrawGroupText(int Group);
	void DrawGroup(int Group);
	void DrawContainer(int Container);
	void DrawDividers(int RootNode);
	void DrawDragOverlay();
	void DrawDebugOverlay();
	void DrawDockGuide(int Group, float Alpha);
	void DrawGuideIcon(rect Cell, DockZone Zone, color Tint);
	void DrawEdgePreview(float Alpha);
	void DrawSettings();
	void LayoutSettings();
	void DrawSettingsHeading(rect Bounds, const wchar_t* Text, const UiTheme& Theme);
	void DrawGear(vec2 Center, float Radius, color Tint);
	void DrawCloseGlyph(rect Bounds, float GlyphSize, color Tint);
	void DrawCaptionGlyph(CaptionGlyph Glyph, vec2 Center, color Tint);
	void DrawPlusGlyph(rect Bounds, float GlyphSize, color Tint);
	void DrawGripGlyph(rect Bounds, color Tint);
	void DrawTabStrip(int Group);
	void DrawTabDropMarker(int Group);
	UiTabRules RulesForGroup(int Group) const;
	// Overlay floating-window header buttons. Slots from the right: 0 close, 1 maximize, 2 minimize,
	// 3 settings, 4 layout rects (3 and 4 only on headers at least UiHeaderToolsMinWidth wide).
	rect OverlayButtonRect(int Group, int Slot) const;
	rect OverlayGearRect(int Group) const;
	rect OverlayRectsRect(int Group) const;
	// Window-button actions for a standalone floating group (overlay mode).
	void ToggleMaximizeGroup(int Group);
	void ToggleCollapseGroup(int Group);
	void CloseWindowGroup(int Group);
	rect ContainerButtonRect(int Container, int Slot) const;
	rect ContainerGearRect(int Container) const;
	rect ContainerRectsRect(int Container) const;
	// Window-button actions for a floating container (overlay mode).
	void CloseContainerWindow(int Container);
	void ToggleMaximizeContainer(int Container);
	void ToggleCollapseContainer(int Container);
	void ApplyGlass();
	void ApplyBackdrop();
	void OpenPicker(int Role);
	void BuildPickerTextures();
	void DrawColorPicker();
	void UpdatePickerColor();
	void UpdateMotion(float Delta);
	void ComputeGuideCells(rect Bounds, rect Cells[5]) const;
	DockZone GuideZoneAt(vec2 Point, rect Bounds) const;
	rect RootDropRegion() const;
	rect EdgeRegion(DockZone Zone) const;
	int TargetGroup() const;
	void CreatePanelInTarget();
	void AddPanelToGroup(int Group);
	void HandleGroupPress(int Group, vec2 Point, bool Floating);
	void StartTabDrag(int Group, int Panel, vec2 Point);
	void StartGroupDrag(int Group, vec2 Point);
	void StartContainerDrag(int Container, vec2 Point);
	void UpdateDropTarget(vec2 Point, int IgnoreGroup);
	void UpdateGroupDrag(vec2 Point);
	void UpdateContainerDrag(vec2 Point);
	void ApplyDividerDrag(vec2 Point);
	void ApplyFloatResize(vec2 Point);
	void ApplyContainerResize(vec2 Point);
	void TearOffPanel(int Panel, vec2 Point, rect Target = rect());
	int ResizeEdgeAt(rect Bounds, vec2 Point) const;
	int EdgeCursor(int Edge) const;
	void UpdateHoverCursor(vec2 Point);
	// Floating overlay search + footer.
	struct SearchHit
	{
		int Panel = -1;
		int Node = -1;
		std::wstring Label;
	};
	rect SearchRect(int Group) const;
	bool SearchPopupOpen() const;
	rect SearchPopupRect() const;
	void BuildSearchIndex();
	void RefreshSearch();
	void FocusSearch();
	void BeginSearchEdit();
	int SearchCaretAt(int Group, vec2 Point) const;
	float SearchTextOffset(int Group) const;
	void SearchInsert(const std::wstring& Text);
	void SearchEraseSelection();
	std::wstring SearchSelected() const;
	int SearchHitAt(vec2 Point) const;
	void JumpToSearchHit(int Index);
	void DrawSearchField(int Group, const UiTheme& Theme);
	void DrawSearchText(int Group, const UiTheme& Theme, const std::vector<rect>& Clips);
	void DrawSearchPopup();
	void DrawFooter(int Group, const UiTheme& Theme);
	void DrawFooterText(int Group, const std::vector<rect>& Clips);

	HWND Window = nullptr;
	WorkspaceModel Workspace;
	bool Ready = false;
	bool Overlay = false;
	bool OverlayWindowed = false;
	float OverlayScale = 0.f;
	vec2 ExternalSize = vec2(1.f, 1.f);
	std::function<void()> OverlayClose;
	UiTabRules DefaultTabRules;
	std::map<int, UiTabRules> GroupTabRules;
	bool MouseInside = false;
	bool SettingsOpen = false;
	bool DebugRects = false;
	bool PanelCreation = true;
	bool SearchEnabled = false;
	bool SearchFocused = false;
	bool SearchIndexBuilt = false;
	std::wstring SearchQuery;
	int SearchCaret = 0;
	int SearchAnchor = -1;
	bool SearchDragging = false;
	std::wstring StatusText;
	std::wstring FooterHint;
	std::vector<SearchHit> SearchIndex;
	std::vector<int> SearchResults;
	int SearchSelection = 0;
	int SearchFlashPanel = -1;
	int SearchFlashNode = -1;
	double SearchFlashUntil = 0.0;
	float FpsAverage = 0.f;
	UiIcon AppBarIcon = UiIcon::None;
	std::wstring AppBarLabel;
	std::function<void()> AppBarClick;
	std::function<void(const rect&, const UiTheme&, float)> GroupBackdrop;
	std::function<void(const rect&, const UiTheme&, float)> GroupForeground;
	std::function<void()> WindowOverlay;
	bool GlassMode = true;
	bool DraggingGlass = false;
	bool DraggingSurface = false;
	bool PickerOpen = false;
	bool DraggingPickerSv = false;
	bool DraggingPickerHue = false;
	int PickerRole = -1;
	bool CustomPicker = false;
	color CustomPickerValue;
	color CustomPickerOriginal;
	std::function<void(color)> CustomPickerChange;
	int ThemeIndex = 0;
	int ActiveGroup = -1;
	int PanelCounter = 0;
	int HoverCursor = 0;
	float GuideAlpha = 0.f;
	float EdgeAlpha = 0.f;
	rect ZoneAnimRect;
	rect ZoneTargetRect;
	bool ZoneAnimValid = false;
	int ZoneMotionGroup = -1;
	rect GuideAnimCell;
	rect GuideTargetCell;
	bool GuideCellValid = false;
	rect EdgeAnimRect;
	bool EdgeAnimValid = false;
	float GlassTint = 0.55f;
	float SurfaceOpacity = 0.55f;
	float PickerHue = 0.f;
	float PickerSat = 1.f;
	float PickerVal = 1.f;
	float PickerAlpha = 1.f;
	float PickerTextureHue = -1.f;
	float PickerTextureVal = -1.f;
	texture_id PickerSvTexture = 0;
	texture_id PickerHueTexture = 0;
	int ContentDragPanel = -1;
	int ContentDragNode = -1;
	int ContentDragKind = 0;
	int FocusedPanel = -1;
	int HoverGroup = -1;
	int TooltipPanel = -1;
	int TooltipNode = -1;
	float TooltipTimer = 0.f;
	bool TooltipDismissed = false;
	rect TooltipBox;
	std::vector<rect> OverlayOccluders;
	int OpenDropPanel = -1;
	int OpenDropNode = -1;
	float InputCaretTimer = 0.f;
	bool InputCaretVisible = true;
	UiTheme ThemeBase;
	UiTheme Theme;
	std::wstring Title = L"Workspace";
	std::function<void(PanelContent&)> DefaultBuild;
	std::vector<std::unique_ptr<PanelContent>> PanelContents;
	std::vector<std::function<void(PanelContent&)>> PanelBuilds;
	std::vector<std::wstring> PendingRefresh;
	std::vector<UiPanelInit> StartupPanels;
	bool StartupLayoutSet = false;
	vec2 Mouse;
	float Scale = 1.f;
	vec2 ClientSize;
	rect LastLayoutArea;
	bool LayoutSeen = false;
	rect AppBarRect;
	rect WorkspaceRect;
	rect SettingsButton;
	rect AppBarButton;
	rect NewPanelButton;
	rect DebugButton;
	rect WindowMin;
	rect WindowMax;
	rect WindowClose;
	// Settings card geometry, computed once per frame by LayoutSettings and read by both the painter
	// and the input handlers, so what is drawn is exactly what is clickable.
	struct SettingsLayout
	{
		rect Scrim;            // area dimmed behind the card (the anchoring window in overlay mode)
		rect Card;
		rect Header;
		rect Close;
		rect ThemeHeading;
		rect SurfaceHeading;
		rect ColorHeading;
		std::vector<rect> Themes;
		std::vector<rect> Colors;
		rect GlassRow;
		rect GlassToggle;
		std::vector<rect> ExtraRows;
		std::vector<rect> ExtraToggles;
		rect TintRow;
		rect TintSlider;
		rect SurfaceRow;
		rect SurfaceSlider;
		rect Reset;
	};
	SettingsLayout Settings;
	struct HostToggle
	{
		std::wstring Label;
		std::function<bool()> Get;
		std::function<void(bool)> Set;
	};
	std::vector<HostToggle> SettingsToggles;
	// Theme the colour edits started from; "Reset colors" returns to it.
	int ThemeOrigin = 0;
	rect PickerRect;
	rect PickerSv;
	rect PickerHueBar;
	rect PickerApply;
	rect PickerReset;
	std::vector<int> DockedOrder;
	std::vector<int> DrawOrder;
	std::vector<std::vector<rect>> GroupClips;
	std::vector<bool> GroupOpaque;
	DragInfo Drag;
};
