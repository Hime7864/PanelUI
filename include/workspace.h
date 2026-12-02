#pragma once

#include "graphics.hpp"

#include <string>
#include <vector>

enum class DockZone
{
	None,
	Center,
	Left,
	Right,
	Top,
	Bottom,
	TopLeft,
	TopRight,
	BottomLeft,
	BottomRight
};

struct PanelItem
{
	bool Open = false;
	int Group = -1;
	std::wstring Title;
};

struct TabRect
{
	int Panel = -1;
	rect Bounds;
	// Upper-cased title fitted to the tab with an ellipsis, drawn from LabelLeft; the gap to the tab's
	// right edge is at least the gap on the left.
	std::wstring Label;
	float LabelLeft = 0.f;
};

struct GroupItem
{
	bool InUse = false;
	bool Floating = false;
	// >= 0 when this group is a pane inside Containers[Container]; Floating is then false and the
	// container owns the window chrome, move and resize.
	int Container = -1;
	std::vector<int> Panels;
	int Active = -1;
	rect Bounds;
	rect TargetBounds;
	float AnimRemaining = 0.f;
	rect Header;
	rect Grip;
	rect NewTab;
	std::vector<TabRect> Tabs;
	// Floating-window state (overlay chrome). A maximized window fills the work area and returns to
	// RestoreBounds; a collapsed one shrinks to CollapsedHeight (its header strip) and returns to
	// ExpandedHeight. Cleared with the group, so a recycled group id never inherits it.
	bool Maximized = false;
	bool Collapsed = false;
	rect RestoreBounds;
	float ExpandedHeight = 0.f;
	float CollapsedHeight = 0.f;
};

// A floating window that owns a local dock tree. Its pane groups are laid out by Nodes[C.Root];
// the container draws the window frame, moves/resizes as one unit, and disappears when only one
// pane remains (that pane is promoted back to a standalone floating group).
struct ContainerItem
{
	bool InUse = false;
	int Root = -1;
	rect Bounds;
	rect TargetBounds;
	float AnimRemaining = 0.f;
	// Overlay window state, mirroring GroupItem: the container header carries close, maximize and
	// collapse controls, so a split window is never left without chrome.
	bool Maximized = false;
	bool Collapsed = false;
	rect RestoreBounds;
	float ExpandedHeight = 0.f;
	float CollapsedHeight = 0.f;
};

struct LayoutNode
{
	bool InUse = false;
	bool Leaf = true;
	bool Horizontal = true;
	float Ratio = 0.5f;
	int First = -1;
	int Second = -1;
	int Parent = -1;
	int Group = -1;
	rect Bounds;
	rect Divider;
};

inline bool PointInRect(rect Bounds, vec2 Point)
{
	return Point.x >= Bounds.left && Point.x < Bounds.right && Point.y >= Bounds.top && Point.y < Bounds.bottom;
}

class WorkspaceModel
{
public:
	int CreatePanel(const std::wstring& Title, int Group, bool Activate);
	void EnsureGroup(rect Area);
	int CreateFloatingGroup(rect Bounds);
	int CreateFloatingContainer(rect Bounds);
	void ClosePanel(int Panel);
	void ActivatePanel(int Group, int Panel);
	void DockPanel(int Panel, int TargetGroup, DockZone Zone, int TabIndex);
	void DockGroup(int Group, int TargetGroup, DockZone Zone);
	void DetachGroup(int Group);
	void MoveGroupToFront(int Group);
	void MoveContainerToFront(int Container);
	void ClampFloatingGroups(rect Area);
	void Layout(rect Area, float Scale);
	void StepAnimations(float Delta);
	void BeginAnimation(int Group, float Duration = 0.2f);
	void BeginAnimationAll(float Duration = 0.2f);
	void AnimateGroupTo(int Group, rect Bounds);
	void AnimateContainerTo(int Container, rect Bounds);
	void RestoreRoot(int Group, rect Area);
	void DockGroupToEdge(int Group, DockZone Zone, rect Area);
	void DockPanelToEdge(int Panel, DockZone Zone, rect Area);
	// Sets how much of its parent split this group's leaf occupies (0.05..0.95).
	bool SetGroupShare(int Group, float Share);
	int GroupAt(vec2 Point) const;
	int GroupAt(vec2 Point, int IgnoreGroup) const;
	int DividerAt(vec2 Point) const;
	int InsertIndexAt(int Group, float X) const;
	DockZone ZoneAt(int Group, vec2 Point) const;
	int DefaultGroup() const;
	int FirstGroupInContainer(int Container) const;
	bool GroupInContainer(int Group) const;

	std::vector<PanelItem> Panels;
	std::vector<GroupItem> Groups;
	std::vector<ContainerItem> Containers;
	std::vector<LayoutNode> Nodes;
	// Window z-order. >= 0 is a standalone floating group; < 0 encodes a container index:
	// container = -1 - Value. Use WindowRefContainer()/WindowRefGroup().
	std::vector<int> WindowOrder;
	int Root = -1;
	float LayoutScale = 1.f;
	// Cleared by the shell when it suppresses panel creation: no "+" button in group headers.
	bool AllowNewTabs = true;
	// Space reserved at the right of a standalone floating header for the overlay controls: the wide
	// value (window buttons, settings, layout, search) applies from UiHeaderToolsMinWidth, the narrow
	// one (window buttons only) below it. Container panes carry no controls of their own.
	float HeaderRightInset = 0.f;
	float HeaderNarrowInset = 0.f;

private:
	int AllocPanel();
	int AllocGroup();
	int AllocNode();
	void FreeNode(int Node);
	void ReorderPanel(int Panel, int Group, int Index);
	void CloseGroup(int Group);
	void RemoveGroupFromTree(int Group);
	void WrapRootWithGroup(int Group, DockZone Zone, rect Area);
	void SplitLeaf(int Leaf, DockZone Zone, int Group);
	void CollapseNode(int Node);
	void ComputeNode(int Node, rect Area);
	void BuildTabs(int Group);
	void RemovePanelFromGroup(int Panel, int Group);
	int LeafOfGroup(int Group) const;
	int AllocContainer();
	void FreeContainer(int Container);
	// Removes Group from Containers[Group.Container] and collapses the container if needed.
	void RemoveGroupFromContainer(int Group);
	void CollapseContainerIfNeeded(int Container);
	// Removes Group from whichever parent it has (container, standalone window or root tree).
	void RemoveGroupFromParent(int Group);
	// Splits TargetGroup's pane with a new pane for NewGroup; creates a container when TargetGroup
	// is a standalone floating group.
	int AddPaneBeside(int TargetGroup, int NewGroup, DockZone Zone);
	void PromoteContainerChild(int Container, int Group);
};

inline bool IsContainerWindow(int WindowRef)
{
	return WindowRef < 0;
}

inline int ContainerFromWindowRef(int WindowRef)
{
	return -1 - WindowRef;
}

inline int WindowRefForContainer(int Container)
{
	return -1 - Container;
}

// The pane tree is inset from the container frame so pane headers and borders never sit flush
// against the window edge. A header strip above the panes is the container's explicit move grip.
inline rect ContainerHeaderBounds(rect Bounds, float Scale)
{
	const float Pad = 4.f * Scale;
	return rect(Bounds.left + Pad, Bounds.top + Pad, Bounds.right - Pad, Bounds.top + Pad + 22.f * Scale);
}

inline rect ContainerContentBounds(rect Bounds, float Scale)
{
	const float Pad = 4.f * Scale;
	const rect Header = ContainerHeaderBounds(Bounds, Scale);
	const float Top = Header.bottom + Pad < Bounds.bottom - Pad ? Header.bottom + Pad : Bounds.bottom - Pad;
	return rect(Bounds.left + Pad, Top, Bounds.right - Pad, Bounds.bottom - Pad);
}
