#include "workspace.h"
#include "theme.h"

#include <algorithm>
#include <cmath>

namespace
{
	rect CollapsedBounds(DockZone Zone, rect Area)
	{
		switch (Zone)
		{
		case DockZone::Left:
			return rect(Area.left, Area.top, Area.left, Area.bottom);
		case DockZone::Right:
			return rect(Area.right, Area.top, Area.right, Area.bottom);
		case DockZone::Top:
			return rect(Area.left, Area.top, Area.right, Area.top);
		case DockZone::Bottom:
			return rect(Area.left, Area.bottom, Area.right, Area.bottom);
		default:
			return Area;
		}
	}

	bool IsHalfZone(DockZone Zone)
	{
		return Zone == DockZone::Left || Zone == DockZone::Right || Zone == DockZone::Top || Zone == DockZone::Bottom;
	}
}

int WorkspaceModel::AllocPanel()
{
	for (size_t Index = 0; Index < Panels.size(); Index++)
	{
		if (!Panels[Index].Open)
			return static_cast<int>(Index);
	}

	Panels.push_back(PanelItem{});
	return static_cast<int>(Panels.size()) - 1;
}

int WorkspaceModel::AllocGroup()
{
	for (size_t Index = 0; Index < Groups.size(); Index++)
	{
		if (!Groups[Index].InUse)
			return static_cast<int>(Index);
	}

	Groups.push_back(GroupItem{});
	return static_cast<int>(Groups.size()) - 1;
}

int WorkspaceModel::AllocContainer()
{
	for (size_t Index = 0; Index < Containers.size(); Index++)
	{
		if (!Containers[Index].InUse)
		{
			Containers[Index] = ContainerItem{};
			Containers[Index].InUse = true;
			return static_cast<int>(Index);
		}
	}

	Containers.push_back(ContainerItem{});
	Containers.back().InUse = true;
	return static_cast<int>(Containers.size()) - 1;
}

void WorkspaceModel::FreeContainer(int Container)
{
	if (Container < 0 || Container >= static_cast<int>(Containers.size()) || !Containers[Container].InUse)
		return;

	const int Ref = WindowRefForContainer(Container);
	for (size_t Index = 0; Index < WindowOrder.size(); Index++)
	{
		if (WindowOrder[Index] == Ref)
		{
			WindowOrder.erase(WindowOrder.begin() + Index);
			break;
		}
	}

	// Free the local tree nodes; the groups themselves are owned by their callers.
	const int RootNode = Containers[Container].Root;
	if (RootNode >= 0)
	{
		std::vector<int> Pending{ RootNode };
		while (!Pending.empty())
		{
			const int Node = Pending.back();
			Pending.pop_back();

			if (Node < 0 || Node >= static_cast<int>(Nodes.size()) || !Nodes[Node].InUse)
				continue;

			if (!Nodes[Node].Leaf)
			{
				Pending.push_back(Nodes[Node].First);
				Pending.push_back(Nodes[Node].Second);
			}

			FreeNode(Node);
		}
	}

	Containers[Container] = ContainerItem{};
}

int WorkspaceModel::AllocNode()
{
	for (size_t Index = 0; Index < Nodes.size(); Index++)
	{
		if (!Nodes[Index].InUse)
		{
			Nodes[Index] = LayoutNode{};
			Nodes[Index].InUse = true;
			return static_cast<int>(Index);
		}
	}

	Nodes.push_back(LayoutNode{});
	Nodes.back().InUse = true;
	return static_cast<int>(Nodes.size()) - 1;
}

void WorkspaceModel::FreeNode(int Node)
{
	if (Node < 0 || Node >= static_cast<int>(Nodes.size()))
		return;

	Nodes[Node] = LayoutNode{};
}

int WorkspaceModel::CreatePanel(const std::wstring& Title, int Group, bool Activate)
{
	if (Group < 0 || Group >= static_cast<int>(Groups.size()) || !Groups[Group].InUse)
		return -1;

	const int Panel = AllocPanel();
	Panels[Panel].Open = true;
	Panels[Panel].Group = Group;
	Panels[Panel].Title = Title;

	Groups[Group].Panels.push_back(Panel);
	if (Activate || Groups[Group].Active < 0)
		Groups[Group].Active = Panel;

	return Panel;
}

void WorkspaceModel::EnsureGroup(rect Area)
{
	if (Root >= 0)
		return;

	const int Group = AllocGroup();
	Groups[Group].InUse = true;
	Groups[Group].Floating = false;
	Groups[Group].Bounds = Area;
	Groups[Group].TargetBounds = Area;

	const int Node = AllocNode();
	Nodes[Node].Leaf = true;
	Nodes[Node].Group = Group;
	Nodes[Node].Parent = -1;

	Root = Node;
}

int WorkspaceModel::CreateFloatingGroup(rect Bounds)
{
	const int Group = AllocGroup();
	Groups[Group].InUse = true;
	Groups[Group].Floating = true;
	Groups[Group].Container = -1;
	Groups[Group].Bounds = Bounds;
	Groups[Group].TargetBounds = Bounds;
	WindowOrder.push_back(Group);
	return Group;
}

int WorkspaceModel::CreateFloatingContainer(rect Bounds)
{
	const int Container = AllocContainer();
	Containers[Container].Bounds = Bounds;
	Containers[Container].TargetBounds = Bounds;
	WindowOrder.push_back(WindowRefForContainer(Container));
	return Container;
}

void WorkspaceModel::RemovePanelFromGroup(int Panel, int Group)
{
	if (Group < 0 || Group >= static_cast<int>(Groups.size()))
		return;

	std::vector<int>& List = Groups[Group].Panels;
	for (size_t Index = 0; Index < List.size(); Index++)
	{
		if (List[Index] != Panel)
			continue;

		List.erase(List.begin() + Index);

		if (Groups[Group].Active == Panel)
			Groups[Group].Active = List.empty() ? -1 : List[std::min(Index, List.size() - 1)];

		return;
	}
}

void WorkspaceModel::ClosePanel(int Panel)
{
	if (Panel < 0 || Panel >= static_cast<int>(Panels.size()) || !Panels[Panel].Open)
		return;

	const int Group = Panels[Panel].Group;
	if (Group >= 0)
	{
		RemovePanelFromGroup(Panel, Group);

		if (Groups[Group].Panels.empty())
			CloseGroup(Group);
	}

	Panels[Panel] = PanelItem{};
}

void WorkspaceModel::CloseGroup(int Group)
{
	if (Group < 0 || Group >= static_cast<int>(Groups.size()) || !Groups[Group].InUse)
		return;

	for (int Panel : Groups[Group].Panels)
	{
		Panels[Panel].Open = false;
		Panels[Panel].Group = -1;
	}

	Groups[Group].Panels.clear();
	Groups[Group].Active = -1;

	RemoveGroupFromParent(Group);
	Groups[Group] = GroupItem{};
	BeginAnimationAll();
}

void WorkspaceModel::RemoveGroupFromParent(int Group)
{
	if (Group < 0 || Group >= static_cast<int>(Groups.size()) || !Groups[Group].InUse)
		return;

	if (Groups[Group].Container >= 0)
	{
		RemoveGroupFromContainer(Group);
		Groups[Group].Container = -1;
		return;
	}

	if (Groups[Group].Floating)
	{
		for (size_t Index = 0; Index < WindowOrder.size(); Index++)
		{
			if (WindowOrder[Index] == Group)
			{
				WindowOrder.erase(WindowOrder.begin() + Index);
				break;
			}
		}

		Groups[Group].Floating = false;
		return;
	}

	RemoveGroupFromTree(Group);
}

void WorkspaceModel::PromoteContainerChild(int Container, int Group)
{
	if (Container < 0 || Container >= static_cast<int>(Containers.size()) || !Containers[Container].InUse)
		return;

	const rect Bounds = Containers[Container].Bounds;
	FreeContainer(Container);

	if (Group < 0 || Group >= static_cast<int>(Groups.size()) || !Groups[Group].InUse)
		return;

	Groups[Group].Container = -1;
	Groups[Group].Floating = true;
	Groups[Group].Bounds = Bounds;
	Groups[Group].TargetBounds = Bounds;
	Groups[Group].AnimRemaining = 0.f;
	WindowOrder.push_back(Group);
}

void WorkspaceModel::CollapseContainerIfNeeded(int Container)
{
	if (Container < 0 || Container >= static_cast<int>(Containers.size()) || !Containers[Container].InUse)
		return;

	int Count = 0;
	int Only = -1;

	for (size_t Index = 0; Index < Groups.size(); Index++)
	{
		const GroupItem& Item = Groups[Index];
		if (!Item.InUse || Item.Container != Container)
			continue;

		Count++;
		Only = static_cast<int>(Index);
	}

	if (Count == 0)
	{
		FreeContainer(Container);
		return;
	}

	if (Count == 1)
		PromoteContainerChild(Container, Only);
}

void WorkspaceModel::RemoveGroupFromContainer(int Group)
{
	if (Group < 0 || Group >= static_cast<int>(Groups.size()) || !Groups[Group].InUse)
		return;

	const int Container = Groups[Group].Container;
	if (Container < 0 || Container >= static_cast<int>(Containers.size()) || !Containers[Container].InUse)
	{
		Groups[Group].Container = -1;
		return;
	}

	const int Leaf = LeafOfGroup(Group);
	Groups[Group].Container = -1;

	if (Leaf < 0)
	{
		CollapseContainerIfNeeded(Container);
		return;
	}

	if (Nodes[Leaf].Parent < 0)
	{
		// The pane being removed is the container's only leaf.
		if (Containers[Container].Root == Leaf)
			Containers[Container].Root = -1;

		FreeNode(Leaf);
		CollapseContainerIfNeeded(Container);
		return;
	}

	CollapseNode(Leaf);
	CollapseContainerIfNeeded(Container);
}

int WorkspaceModel::FirstGroupInContainer(int Container) const
{
	if (Container < 0 || Container >= static_cast<int>(Containers.size()) || !Containers[Container].InUse)
		return -1;

	int Node = Containers[Container].Root;
	while (Node >= 0 && Node < static_cast<int>(Nodes.size()) && Nodes[Node].InUse && !Nodes[Node].Leaf)
		Node = Nodes[Node].First;

	if (Node < 0 || Node >= static_cast<int>(Nodes.size()) || !Nodes[Node].InUse)
		return -1;

	return Nodes[Node].Group;
}

bool WorkspaceModel::GroupInContainer(int Group) const
{
	return Group >= 0 && Group < static_cast<int>(Groups.size()) && Groups[Group].InUse && Groups[Group].Container >= 0;
}

void WorkspaceModel::ActivatePanel(int Group, int Panel)
{
	if (Group < 0 || Group >= static_cast<int>(Groups.size()) || !Groups[Group].InUse)
		return;

	for (int Existing : Groups[Group].Panels)
	{
		if (Existing == Panel)
		{
			Groups[Group].Active = Panel;
			return;
		}
	}
}

void WorkspaceModel::ReorderPanel(int Panel, int Group, int Index)
{
	if (Group < 0 || Group >= static_cast<int>(Groups.size()))
		return;

	std::vector<int>& List = Groups[Group].Panels;

	size_t Current = List.size();
	for (size_t Position = 0; Position < List.size(); Position++)
	{
		if (List[Position] == Panel)
		{
			Current = Position;
			break;
		}
	}

	if (Current >= List.size())
		return;

	List.erase(List.begin() + Current);

	if (Current < static_cast<size_t>(Index))
		Index--;

	Index = std::clamp(Index, 0, static_cast<int>(List.size()));
	List.insert(List.begin() + Index, Panel);
	Groups[Group].Active = Panel;
}

void WorkspaceModel::DockPanel(int Panel, int TargetGroup, DockZone Zone, int TabIndex)
{
	if (Panel < 0 || Panel >= static_cast<int>(Panels.size()) || !Panels[Panel].Open)
		return;

	if (TargetGroup < 0 || TargetGroup >= static_cast<int>(Groups.size()) || !Groups[TargetGroup].InUse)
		return;

	const int SourceGroup = Panels[Panel].Group;
	if (SourceGroup < 0)
		return;

	if (Zone == DockZone::Center)
	{
		if (SourceGroup == TargetGroup)
		{
			ReorderPanel(Panel, TargetGroup, TabIndex);
			return;
		}

		RemovePanelFromGroup(Panel, SourceGroup);
		const bool SourceEmpty = Groups[SourceGroup].Panels.empty();
		const int Index = std::clamp(TabIndex, 0, static_cast<int>(Groups[TargetGroup].Panels.size()));

		Groups[TargetGroup].Panels.insert(Groups[TargetGroup].Panels.begin() + Index, Panel);
		Groups[TargetGroup].Active = Panel;
		Panels[Panel].Group = TargetGroup;

		if (SourceEmpty)
			CloseGroup(SourceGroup);

		BeginAnimationAll();
		return;
	}

	if (SourceGroup == TargetGroup)
	{
		if (Groups[TargetGroup].Panels.size() <= 1)
			return;

		RemovePanelFromGroup(Panel, SourceGroup);
	}
	else
	{
		RemovePanelFromGroup(Panel, SourceGroup);

		if (Groups[SourceGroup].Panels.empty())
			CloseGroup(SourceGroup);
	}

	if (!Groups[TargetGroup].InUse)
		return;

	const int NewGroup = AllocGroup();
	Groups[NewGroup].InUse = true;
	Groups[NewGroup].Floating = false;
	Groups[NewGroup].Container = -1;
	Groups[NewGroup].Panels.push_back(Panel);
	Groups[NewGroup].Active = Panel;
	Panels[Panel].Group = NewGroup;

	AddPaneBeside(TargetGroup, NewGroup, Zone);
	BeginAnimationAll();
}

int WorkspaceModel::AddPaneBeside(int TargetGroup, int NewGroup, DockZone Zone)
{
	if (TargetGroup < 0 || TargetGroup >= static_cast<int>(Groups.size()) || !Groups[TargetGroup].InUse)
		return -1;

	if (NewGroup < 0 || NewGroup >= static_cast<int>(Groups.size()) || !Groups[NewGroup].InUse)
		return -1;

	const int Container = Groups[TargetGroup].Container;

	if (Container >= 0 && Container < static_cast<int>(Containers.size()) && Containers[Container].InUse)
	{
		Groups[NewGroup].Floating = false;
		Groups[NewGroup].Container = Container;
		Groups[NewGroup].Bounds = CollapsedBounds(Zone, Groups[TargetGroup].Bounds);
		Groups[NewGroup].TargetBounds = Groups[NewGroup].Bounds;

		const int Leaf = LeafOfGroup(TargetGroup);
		if (Leaf >= 0)
			SplitLeaf(Leaf, Zone, NewGroup);

		ComputeNode(Containers[Container].Root, ContainerContentBounds(Containers[Container].Bounds, LayoutScale));

		for (GroupItem& Item : Groups)
		{
			if (Item.InUse && Item.Container == Container)
				Item.AnimRemaining = std::max(Item.AnimRemaining, 0.2f);
		}

		return Container;
	}

	if (Groups[TargetGroup].Floating)
	{
		// Wrap the standalone window and the new pane in one container: the target pane becomes a
		// child of the container, and the new pane becomes its sibling.
		const rect Bounds = Groups[TargetGroup].Bounds;
		const int Wrapped = CreateFloatingContainer(Bounds);

		for (size_t Index = 0; Index < WindowOrder.size(); Index++)
		{
			if (WindowOrder[Index] == TargetGroup)
			{
				WindowOrder.erase(WindowOrder.begin() + Index);
				break;
			}
		}

		Groups[TargetGroup].Floating = false;
		Groups[TargetGroup].Container = Wrapped;

		Groups[NewGroup].Floating = false;
		Groups[NewGroup].Container = Wrapped;
		Groups[NewGroup].Bounds = CollapsedBounds(Zone, Bounds);
		Groups[NewGroup].TargetBounds = Groups[NewGroup].Bounds;

		ContainerItem& Item = Containers[Wrapped];
		Item.Root = AllocNode();
		Nodes[Item.Root].Leaf = true;
		Nodes[Item.Root].Group = TargetGroup;
		Nodes[Item.Root].Parent = -1;

		SplitLeaf(Item.Root, Zone, NewGroup);
		ComputeNode(Item.Root, Item.Bounds);

		Groups[TargetGroup].AnimRemaining = 0.2f;
		Groups[NewGroup].AnimRemaining = 0.2f;
		return Wrapped;
	}

	// Docked group: split the root tree as before.
	Groups[NewGroup].Floating = false;
	Groups[NewGroup].Container = -1;
	Groups[NewGroup].Bounds = CollapsedBounds(Zone, Groups[TargetGroup].Bounds);
	Groups[NewGroup].TargetBounds = Groups[NewGroup].Bounds;

	const int Leaf = LeafOfGroup(TargetGroup);
	if (Leaf >= 0)
		SplitLeaf(Leaf, Zone, NewGroup);

	return -1;
}


void WorkspaceModel::DockGroup(int Group, int TargetGroup, DockZone Zone)
{
	if (Group < 0 || Group >= static_cast<int>(Groups.size()) || !Groups[Group].InUse)
		return;

	if (TargetGroup < 0 || TargetGroup >= static_cast<int>(Groups.size()) || !Groups[TargetGroup].InUse)
		return;

	if (Group == TargetGroup)
		return;

	if (Groups[Group].Panels.empty())
	{
		CloseGroup(Group);
		return;
	}

	if (Zone == DockZone::Center)
	{
		const int Active = Groups[Group].Active >= 0 ? Groups[Group].Active : Groups[Group].Panels.back();

		RemoveGroupFromParent(Group);

		for (int Panel : Groups[Group].Panels)
		{
			Panels[Panel].Group = TargetGroup;
			Groups[TargetGroup].Panels.push_back(Panel);
		}

		Groups[TargetGroup].Active = Active;
		Groups[Group] = GroupItem{};

		BeginAnimationAll();
		return;
	}

	// Non-centre: the whole group becomes a pane beside the target, inside the target's container
	// (a container is created when the target was a standalone window).
	RemoveGroupFromParent(Group);
	Groups[Group].Floating = false;
	Groups[Group].Container = -1;

	AddPaneBeside(TargetGroup, Group, Zone);
	BeginAnimationAll();
}

void WorkspaceModel::DetachGroup(int Group)
{
	if (Group < 0 || Group >= static_cast<int>(Groups.size()) || !Groups[Group].InUse)
		return;

	if (Groups[Group].Container >= 0)
	{
		const rect Bounds = Groups[Group].Bounds;
		RemoveGroupFromContainer(Group);

		// Removing the only pane promotes that pane (this group) to a standalone window.
		if (Groups[Group].Floating)
			return;

		Groups[Group].Floating = true;
		Groups[Group].Bounds = Bounds;
		Groups[Group].TargetBounds = Bounds;
		Groups[Group].AnimRemaining = 0.f;
		WindowOrder.push_back(Group);
		return;
	}

	if (Groups[Group].Floating)
	{
		MoveGroupToFront(Group);
		return;
	}

	RemoveGroupFromTree(Group);
	Groups[Group].Floating = true;
	Groups[Group].TargetBounds = Groups[Group].Bounds;
	Groups[Group].AnimRemaining = 0.f;
	WindowOrder.push_back(Group);
}

void WorkspaceModel::MoveGroupToFront(int Group)
{
	if (Group < 0 || Group >= static_cast<int>(Groups.size()) || !Groups[Group].InUse)
		return;

	if (Groups[Group].Container >= 0)
	{
		MoveContainerToFront(Groups[Group].Container);
		return;
	}

	if (!Groups[Group].Floating)
		return;

	for (size_t Index = 0; Index < WindowOrder.size(); Index++)
	{
		if (WindowOrder[Index] == Group)
		{
			WindowOrder.erase(WindowOrder.begin() + Index);
			break;
		}
	}

	WindowOrder.push_back(Group);
}

void WorkspaceModel::MoveContainerToFront(int Container)
{
	if (Container < 0 || Container >= static_cast<int>(Containers.size()) || !Containers[Container].InUse)
		return;

	const int Ref = WindowRefForContainer(Container);
	for (size_t Index = 0; Index < WindowOrder.size(); Index++)
	{
		if (WindowOrder[Index] == Ref)
		{
			WindowOrder.erase(WindowOrder.begin() + Index);
			break;
		}
	}

	WindowOrder.push_back(Ref);
}

void WorkspaceModel::ClampFloatingGroups(rect Area)
{
	const float MinWidth = 280.f * LayoutScale;
	const float MinHeight = 180.f * LayoutScale;

	const auto Clamp = [&](rect& Bounds, float Floor)
	{
		vec2 Size = Bounds.size();
		Size.x = std::max(Size.x, MinWidth);
		Size.y = std::max(Size.y, Floor);
		Size.x = std::min(Size.x, Area.width());
		Size.y = std::min(Size.y, Area.height());

		const float X = std::clamp(Bounds.left, Area.left, Area.right - Size.x);
		const float Y = std::clamp(Bounds.top, Area.top, Area.bottom - Size.y);
		Bounds = rect(X, Y, X + Size.x, Y + Size.y);
	};

	for (int Ref : WindowOrder)
	{
		if (IsContainerWindow(Ref))
		{
			const int Container = ContainerFromWindowRef(Ref);
			if (Container < 0 || Container >= static_cast<int>(Containers.size()) || !Containers[Container].InUse)
				continue;

			if (Containers[Container].AnimRemaining > 0.f)
				continue;

			rect Bounds = Containers[Container].Bounds;
			Clamp(Bounds, MinHeight);
			Containers[Container].Bounds = Bounds;
			Containers[Container].TargetBounds = Bounds;
			continue;
		}

		if (Ref < 0 || Ref >= static_cast<int>(Groups.size()) || !Groups[Ref].InUse)
			continue;

		if (Groups[Ref].AnimRemaining > 0.f)
			continue;

		// A collapsed window keeps its header-strip height; the minimum applies to open windows only.
		rect Bounds = Groups[Ref].Bounds;
		Clamp(Bounds, Groups[Ref].Collapsed ? Groups[Ref].CollapsedHeight : MinHeight);
		Groups[Ref].Bounds = Bounds;
	}
}

void WorkspaceModel::Layout(rect Area, float Scale)
{
	LayoutScale = Scale;

	ClampFloatingGroups(Area);

	if (Root >= 0)
		ComputeNode(Root, Area);

	for (ContainerItem& Container : Containers)
	{
		if (!Container.InUse || Container.Root < 0)
			continue;

		ComputeNode(Container.Root, ContainerContentBounds(Container.Bounds, LayoutScale));
	}

	for (GroupItem& Item : Groups)
	{
		if (Item.InUse && Item.Floating && Item.AnimRemaining <= 0.f)
			Item.TargetBounds = Item.Bounds;
	}
}

void WorkspaceModel::BeginAnimation(int Group, float Duration)
{
	if (Group < 0 || Group >= static_cast<int>(Groups.size()) || !Groups[Group].InUse)
		return;

	Groups[Group].AnimRemaining = std::max(Groups[Group].AnimRemaining, Duration);
}

void WorkspaceModel::BeginAnimationAll(float Duration)
{
	for (size_t Index = 0; Index < Groups.size(); Index++)
	{
		if (Groups[Index].InUse)
			Groups[Index].AnimRemaining = std::max(Groups[Index].AnimRemaining, Duration);
	}

	for (ContainerItem& Container : Containers)
	{
		if (Container.InUse)
			Container.AnimRemaining = std::max(Container.AnimRemaining, Duration);
	}
}

void WorkspaceModel::AnimateGroupTo(int Group, rect Bounds)
{
	if (Group < 0 || Group >= static_cast<int>(Groups.size()) || !Groups[Group].InUse)
		return;

	if (Groups[Group].Container >= 0)
	{
		AnimateContainerTo(Groups[Group].Container, Bounds);
		return;
	}

	Groups[Group].TargetBounds = Bounds;
	Groups[Group].AnimRemaining = 0.22f;
	BeginAnimation(Group, 0.22f);
}

void WorkspaceModel::AnimateContainerTo(int Container, rect Bounds)
{
	if (Container < 0 || Container >= static_cast<int>(Containers.size()) || !Containers[Container].InUse)
		return;

	Containers[Container].TargetBounds = Bounds;
	Containers[Container].AnimRemaining = 0.22f;
}

void WorkspaceModel::RestoreRoot(int Group, rect Area)
{
	if (Group < 0 || Group >= static_cast<int>(Groups.size()) || !Groups[Group].InUse)
		return;

	if (Groups[Group].Panels.empty())
	{
		CloseGroup(Group);
		return;
	}

	if (Root >= 0)
	{
		const int Target = DefaultGroup();
		if (Target >= 0 && Target != Group)
			DockGroup(Group, Target, DockZone::Center);

		return;
	}

	RemoveGroupFromParent(Group);
	Groups[Group].Floating = false;
	Groups[Group].Container = -1;
	Groups[Group].TargetBounds = Area;

	const int Node = AllocNode();
	Nodes[Node].Leaf = true;
	Nodes[Node].Group = Group;
	Nodes[Node].Parent = -1;
	Root = Node;

	BeginAnimationAll(0.24f);
}

void WorkspaceModel::WrapRootWithGroup(int Group, DockZone Zone, rect Area)
{
	if (Root < 0)
	{
		const int Node = AllocNode();
		Nodes[Node].Leaf = true;
		Nodes[Node].Group = Group;
		Nodes[Node].Parent = -1;
		Root = Node;
		Groups[Group].TargetBounds = Area;
		return;
	}

	const int OldRoot = Root;
	const int NewRoot = AllocNode();
	const int NewLeaf = AllocNode();

	Nodes[NewLeaf].Leaf = true;
	Nodes[NewLeaf].Group = Group;
	Nodes[NewLeaf].Parent = NewRoot;

	Nodes[NewRoot].Leaf = false;
	Nodes[NewRoot].Horizontal = Zone == DockZone::Left || Zone == DockZone::Right;
	Nodes[NewRoot].Ratio = 0.5f;
	Nodes[NewRoot].Parent = -1;
	Nodes[NewRoot].Group = -1;

	if (Zone == DockZone::Left || Zone == DockZone::Top)
	{
		Nodes[NewRoot].First = NewLeaf;
		Nodes[NewRoot].Second = OldRoot;
	}
	else
	{
		Nodes[NewRoot].First = OldRoot;
		Nodes[NewRoot].Second = NewLeaf;
	}

	Nodes[OldRoot].Parent = NewRoot;
	Root = NewRoot;
}

void WorkspaceModel::DockGroupToEdge(int Group, DockZone Zone, rect Area)
{
	if (Group < 0 || Group >= static_cast<int>(Groups.size()) || !Groups[Group].InUse)
		return;

	if (!IsHalfZone(Zone))
		return;

	if (Groups[Group].Panels.empty())
	{
		CloseGroup(Group);
		return;
	}

	RemoveGroupFromParent(Group);
	Groups[Group].Floating = false;
	Groups[Group].Container = -1;
	WrapRootWithGroup(Group, Zone, Area);
	BeginAnimationAll(0.24f);
}

void WorkspaceModel::DockPanelToEdge(int Panel, DockZone Zone, rect Area)
{
	if (Panel < 0 || Panel >= static_cast<int>(Panels.size()) || !Panels[Panel].Open)
		return;

	if (!IsHalfZone(Zone))
		return;

	const int SourceGroup = Panels[Panel].Group;
	if (SourceGroup < 0 || SourceGroup >= static_cast<int>(Groups.size()) || !Groups[SourceGroup].InUse)
		return;

	const int NewGroup = AllocGroup();
	Groups[NewGroup].InUse = true;
	Groups[NewGroup].Floating = false;
	Groups[NewGroup].Container = -1;
	Groups[NewGroup].Panels.push_back(Panel);
	Groups[NewGroup].Active = Panel;
	Panels[Panel].Group = NewGroup;

	RemovePanelFromGroup(Panel, SourceGroup);

	if (Groups[SourceGroup].Panels.empty())
		CloseGroup(SourceGroup);

	const rect Start = CollapsedBounds(Zone, Area);
	Groups[NewGroup].Bounds = Start;
	Groups[NewGroup].TargetBounds = Start;

	WrapRootWithGroup(NewGroup, Zone, Area);
	BeginAnimationAll(0.24f);
}

void WorkspaceModel::StepAnimations(float Delta)
{
	const float Step = std::clamp(Delta, 0.f, 0.05f);
	const float Factor = 1.f - std::exp(-Step / 0.045f);

	for (ContainerItem& Container : Containers)
	{
		if (!Container.InUse || Container.AnimRemaining <= 0.f)
			continue;

		Container.Bounds = rect(
			Container.Bounds.left + (Container.TargetBounds.left - Container.Bounds.left) * Factor,
			Container.Bounds.top + (Container.TargetBounds.top - Container.Bounds.top) * Factor,
			Container.Bounds.right + (Container.TargetBounds.right - Container.Bounds.right) * Factor,
			Container.Bounds.bottom + (Container.TargetBounds.bottom - Container.Bounds.bottom) * Factor);

		Container.AnimRemaining -= Step;

		if (Container.AnimRemaining <= 0.f)
		{
			Container.AnimRemaining = 0.f;
			Container.Bounds = Container.TargetBounds;
		}
	}

	for (ContainerItem& Container : Containers)
	{
		if (Container.InUse && Container.Root >= 0)
			ComputeNode(Container.Root, ContainerContentBounds(Container.Bounds, LayoutScale));
	}

	for (GroupItem& Item : Groups)
	{
		if (!Item.InUse)
			continue;

		if (Item.AnimRemaining > 0.f)
		{
			Item.Bounds = rect(
				Item.Bounds.left + (Item.TargetBounds.left - Item.Bounds.left) * Factor,
				Item.Bounds.top + (Item.TargetBounds.top - Item.Bounds.top) * Factor,
				Item.Bounds.right + (Item.TargetBounds.right - Item.Bounds.right) * Factor,
				Item.Bounds.bottom + (Item.TargetBounds.bottom - Item.Bounds.bottom) * Factor);

			Item.AnimRemaining -= Step;

			if (Item.AnimRemaining <= 0.f)
			{
				Item.AnimRemaining = 0.f;
				Item.Bounds = Item.TargetBounds;
			}
		}
		else if (!Item.Floating)
		{
			Item.Bounds = Item.TargetBounds;
		}
	}

	for (size_t Index = 0; Index < Groups.size(); Index++)
	{
		if (Groups[Index].InUse)
			BuildTabs(static_cast<int>(Index));
	}
}

void WorkspaceModel::ComputeNode(int Node, rect Area)
{
	if (Node < 0 || Node >= static_cast<int>(Nodes.size()) || !Nodes[Node].InUse)
		return;

	Nodes[Node].Bounds = Area;

	if (Nodes[Node].Leaf)
	{
		const int Group = Nodes[Node].Group;
		if (Group >= 0 && Group < static_cast<int>(Groups.size()) && Groups[Group].InUse)
			Groups[Group].TargetBounds = UiSnap(Area);

		return;
	}

	const float Gap = 6.f * LayoutScale;

	if (Nodes[Node].Horizontal)
	{
		const float Split = Area.left + Area.width() * Nodes[Node].Ratio;
		Nodes[Node].Divider = UiSnap(rect(Split - Gap * 0.5f, Area.top, Split + Gap * 0.5f, Area.bottom));
		ComputeNode(Nodes[Node].First, rect(Area.left, Area.top, Nodes[Node].Divider.left, Area.bottom));
		ComputeNode(Nodes[Node].Second, rect(Nodes[Node].Divider.right, Area.top, Area.right, Area.bottom));
	}
	else
	{
		const float Split = Area.top + Area.height() * Nodes[Node].Ratio;
		Nodes[Node].Divider = UiSnap(rect(Area.left, Split - Gap * 0.5f, Area.right, Split + Gap * 0.5f));
		ComputeNode(Nodes[Node].First, rect(Area.left, Area.top, Area.right, Nodes[Node].Divider.top));
		ComputeNode(Nodes[Node].Second, rect(Area.left, Nodes[Node].Divider.bottom, Area.right, Area.bottom));
	}
}

void WorkspaceModel::BuildTabs(int GroupIndex)
{
	GroupItem& Group = Groups[GroupIndex];
	Group.Tabs.clear();

	const float Pad = 6.f * LayoutScale;
	const float HeaderHeight = UiHeaderHeight * LayoutScale;
	const float PlusSize = 26.f * LayoutScale;
	const float GripWidth = Group.Floating ? 18.f * LayoutScale : 0.f;
	const float TextInset = UiTabTextInset * LayoutScale;
	const float MinTab = 72.f * LayoutScale;
	const float MaxTab = 210.f * LayoutScale;
	const float TabTop = 4.f * LayoutScale;

	const rect Bounds = Group.Bounds;
	if (Bounds.width() <= 1.f || Bounds.height() <= 1.f)
	{
		Group.Header = rect();
		Group.Grip = rect();
		Group.NewTab = rect();
		return;
	}

	const float Header = std::min(HeaderHeight, Bounds.height());
	Group.Header = rect(Bounds.left, Bounds.top, Bounds.right, Bounds.top + Header);
	Group.Grip = rect(Bounds.left + Pad, Group.Header.top, Bounds.left + Pad + GripWidth, Group.Header.bottom);

	// The new-tab button is a square centred on the tab row (tabs start TabTop below the header top).
	const float TabCenterY = std::round((Group.Header.top + TabTop + Group.Header.bottom) * 0.5f);

	if (AllowNewTabs)
		Group.NewTab = UiSnap(rect(Bounds.right - Pad - PlusSize, TabCenterY - PlusSize * 0.5f, Bounds.right - Pad, TabCenterY + PlusSize * 0.5f));
	else
		Group.NewTab = rect();

	const float ContentLeft = Bounds.left + Pad + GripWidth;
	const bool Standalone = Group.Floating && Group.Container < 0;
	const float ControlsInset = !Standalone ? 0.f
		: Bounds.width() >= UiHeaderToolsMinWidth * LayoutScale ? HeaderRightInset : HeaderNarrowInset;
	const float ContentRight = Bounds.right - Pad - (AllowNewTabs ? PlusSize + 4.f * LayoutScale : 0.f) - ControlsInset;
	const float Available = std::max(0.f, ContentRight - ContentLeft);

	const size_t Count = Group.Panels.size();
	std::vector<float> Widths(Count, 0.f);
	float Total = 0.f;

	for (size_t Index = 0; Index < Count; Index++)
	{
		const std::wstring Title = UiUpper(Panels[Group.Panels[Index]].Title);
		const float TextWidth = renderer::measure_text(Title.c_str(), UiTabTextSize * LayoutScale).width();
		// Label and its inset only: tabs have no close button.
		const float Width = std::clamp(std::ceil(TextInset + TextWidth + TextInset), MinTab, MaxTab);
		Widths[Index] = Width;
		Total += Width;
	}

	if (Total > Available && Total > 0.f)
	{
		// Cap the widest tabs first: find the largest width C with sum(min(Width, C)) == Available, so
		// short titles keep their full width and only long ones give way (proportional shrinking cut
		// "TEAM" as hard as "SECURITY").
		std::vector<float> Sorted = Widths;
		std::sort(Sorted.begin(), Sorted.end());
		float Remaining = Available;
		float Cap = Available / static_cast<float>(Count);

		for (size_t Index = 0; Index < Count; Index++)
		{
			const float Share = Remaining / static_cast<float>(Count - Index);
			if (Sorted[Index] > Share)
			{
				Cap = Share;
				break;
			}

			Remaining -= Sorted[Index];
		}

		for (float& Width : Widths)
			Width = std::min(Width, Cap);
	}

	float X = ContentLeft;

	for (size_t Index = 0; Index < Count; Index++)
	{
		if (X >= ContentRight)
			break;

		float Width = Widths[Index];
		if (X + Width > ContentRight)
			Width = ContentRight - X;

		if (Width < 1.f)
			break;

		TabRect Tab;
		Tab.Panel = Group.Panels[Index];
		Tab.Bounds = UiSnap(rect(X, Group.Header.top + TabTop, X + Width, Group.Header.bottom));

		// Equal insets on both sides. Padding gives way before characters do: the inset shrinks from
		// TextInset to half of it, and only a label that still does not fit ends in an ellipsis
		// (instead of glyphs clipped at the tab edge).
		const std::wstring Title = UiUpper(Panels[Tab.Panel].Title);
		const float TextSize = UiTabTextSize * LayoutScale;
		const float TextWidth = renderer::measure_text(Title.c_str(), TextSize).width();
		const float Inset = std::clamp((Tab.Bounds.width() - TextWidth) * 0.5f, TextInset * 0.5f, TextInset);
		Tab.LabelLeft = std::round(Tab.Bounds.left + Inset);
		Tab.Label = UiFitText(Title, TextSize, Tab.Bounds.width() - Inset * 2.f);

		Group.Tabs.push_back(Tab);
		X += Width;
	}
}

int WorkspaceModel::LeafOfGroup(int Group) const
{
	for (size_t Index = 0; Index < Nodes.size(); Index++)
	{
		if (Nodes[Index].InUse && Nodes[Index].Leaf && Nodes[Index].Group == Group)
			return static_cast<int>(Index);
	}

	return -1;
}

bool WorkspaceModel::SetGroupShare(int Group, float Share)
{
	const int Leaf = LeafOfGroup(Group);
	if (Leaf < 0)
		return false;

	const int Parent = Nodes[Leaf].Parent;
	if (Parent < 0)
		return false;

	const float Clamped = std::clamp(Share, 0.05f, 0.95f);
	Nodes[Parent].Ratio = Nodes[Parent].First == Leaf ? Clamped : 1.f - Clamped;
	return true;
}

void WorkspaceModel::SplitLeaf(int Leaf, DockZone Zone, int Group)
{
	if (Leaf < 0 || Leaf >= static_cast<int>(Nodes.size()) || !Nodes[Leaf].InUse || !Nodes[Leaf].Leaf)
		return;

	const int OldGroup = Nodes[Leaf].Group;
	const int OldParent = Nodes[Leaf].Parent;

	const int OldLeaf = AllocNode();
	Nodes[OldLeaf].Leaf = true;
	Nodes[OldLeaf].Group = OldGroup;
	Nodes[OldLeaf].Parent = Leaf;

	const int NewLeaf = AllocNode();
	Nodes[NewLeaf].Leaf = true;
	Nodes[NewLeaf].Group = Group;
	Nodes[NewLeaf].Parent = Leaf;

	Nodes[Leaf].Leaf = false;
	Nodes[Leaf].Horizontal = Zone == DockZone::Left || Zone == DockZone::Right;
	Nodes[Leaf].Ratio = 0.5f;
	Nodes[Leaf].Group = -1;
	Nodes[Leaf].Parent = OldParent;

	if (Zone == DockZone::Left || Zone == DockZone::Top)
	{
		Nodes[Leaf].First = NewLeaf;
		Nodes[Leaf].Second = OldLeaf;
	}
	else
	{
		Nodes[Leaf].First = OldLeaf;
		Nodes[Leaf].Second = NewLeaf;
	}
}

void WorkspaceModel::CollapseNode(int Node)
{
	if (Node < 0 || Node >= static_cast<int>(Nodes.size()) || !Nodes[Node].InUse)
		return;

	const int Parent = Nodes[Node].Parent;

	if (Parent < 0)
	{
		if (Root == Node)
			Root = -1;

		FreeNode(Node);
		return;
	}

	const int Sibling = Nodes[Parent].First == Node ? Nodes[Parent].Second : Nodes[Parent].First;
	if (Sibling < 0)
		return;

	const int Grand = Nodes[Parent].Parent;

	Nodes[Parent] = Nodes[Sibling];
	Nodes[Parent].Parent = Grand;

	if (!Nodes[Parent].Leaf)
	{
		Nodes[Nodes[Parent].First].Parent = Parent;
		Nodes[Nodes[Parent].Second].Parent = Parent;
	}

	FreeNode(Sibling);
	FreeNode(Node);
}

void WorkspaceModel::RemoveGroupFromTree(int Group)
{
	const int Leaf = LeafOfGroup(Group);
	if (Leaf >= 0)
		CollapseNode(Leaf);
}

int WorkspaceModel::GroupAt(vec2 Point) const
{
	return GroupAt(Point, -1);
}

int WorkspaceModel::GroupAt(vec2 Point, int IgnoreGroup) const
{
	for (size_t Index = WindowOrder.size(); Index > 0; Index--)
	{
		const int Ref = WindowOrder[Index - 1];

		if (IsContainerWindow(Ref))
		{
			const int Container = ContainerFromWindowRef(Ref);
			if (Container < 0 || Container >= static_cast<int>(Containers.size()) || !Containers[Container].InUse)
				continue;

			const ContainerItem& Item = Containers[Container];
			if (!PointInRect(Item.Bounds, Point))
				continue;

			// The header is a drop target for the first pane (tabs dock there) and the container's
			// drag grip for presses. It must consume the hit so a lower window does not receive it.
			if (PointInRect(ContainerHeaderBounds(Item.Bounds, LayoutScale), Point))
			{
				const int HeaderGroup = FirstGroupInContainer(Container);
				if (HeaderGroup >= 0 && HeaderGroup != IgnoreGroup)
					return HeaderGroup;
				return -1;
			}

			for (size_t GroupIndex = 0; GroupIndex < Groups.size(); GroupIndex++)
			{
				const GroupItem& Pane = Groups[GroupIndex];
				if (!Pane.InUse || Pane.Container != Container)
					continue;

				if (static_cast<int>(GroupIndex) == IgnoreGroup)
					continue;

				if (PointInRect(Pane.Bounds, Point))
					return static_cast<int>(GroupIndex);
			}

			// Container frame/gap: consume it instead of falling through to a lower window.
			return -1;
		}

		const int Group = Ref;
		if (Group < 0 || Group >= static_cast<int>(Groups.size()) || !Groups[Group].InUse)
			continue;

		if (Group == IgnoreGroup)
			continue;

		if (PointInRect(Groups[Group].Bounds, Point))
			return Group;
	}

	for (size_t Index = 0; Index < Nodes.size(); Index++)
	{
		if (!Nodes[Index].InUse || !Nodes[Index].Leaf)
			continue;

		const int Group = Nodes[Index].Group;
		if (Group < 0 || Group >= static_cast<int>(Groups.size()) || !Groups[Group].InUse)
			continue;

		// Pane groups live in a container's own tree, not in the root dock.
		if (Groups[Group].Container >= 0)
			continue;

		if (Group == IgnoreGroup)
			continue;

		if (PointInRect(Groups[Group].Bounds, Point))
			return Group;
	}

	return -1;
}

int WorkspaceModel::DividerAt(vec2 Point) const
{
	for (size_t Index = 0; Index < Nodes.size(); Index++)
	{
		if (!Nodes[Index].InUse || Nodes[Index].Leaf)
			continue;

		if (PointInRect(Nodes[Index].Divider, Point))
			return static_cast<int>(Index);
	}

	return -1;
}

int WorkspaceModel::InsertIndexAt(int Group, float X) const
{
	if (Group < 0 || Group >= static_cast<int>(Groups.size()))
		return 0;

	const GroupItem& Item = Groups[Group];
	for (size_t Index = 0; Index < Item.Tabs.size(); Index++)
	{
		if (X < Item.Tabs[Index].Bounds.center().x)
			return static_cast<int>(Index);
	}

	return static_cast<int>(Item.Tabs.size());
}

DockZone WorkspaceModel::ZoneAt(int Group, vec2 Point) const
{
	if (Group < 0 || Group >= static_cast<int>(Groups.size()) || !Groups[Group].InUse)
		return DockZone::None;

	const GroupItem& Item = Groups[Group];
	const rect Bounds = Item.Bounds;

	if (!PointInRect(Bounds, Point))
		return DockZone::None;

	if (Point.y < Item.Header.bottom)
		return DockZone::Center;

	const float MarginX = std::clamp(Bounds.width() * 0.26f, 20.f, 120.f);
	const float MarginY = std::clamp(Bounds.height() * 0.26f, 20.f, 120.f);

	if (Point.x < Bounds.left + MarginX)
		return DockZone::Left;

	if (Point.x > Bounds.right - MarginX)
		return DockZone::Right;

	if (Point.y < Bounds.top + MarginY)
		return DockZone::Top;

	if (Point.y > Bounds.bottom - MarginY)
		return DockZone::Bottom;

	return DockZone::Center;
}

int WorkspaceModel::DefaultGroup() const
{
	for (size_t Index = 0; Index < Nodes.size(); Index++)
	{
		if (!Nodes[Index].InUse || !Nodes[Index].Leaf)
			continue;

		const int Group = Nodes[Index].Group;
		if (Group >= 0 && Group < static_cast<int>(Groups.size()) && Groups[Group].InUse && Groups[Group].Container < 0)
			return Group;
	}

	for (int Ref : WindowOrder)
	{
		if (IsContainerWindow(Ref))
		{
			const int Group = FirstGroupInContainer(ContainerFromWindowRef(Ref));
			if (Group >= 0)
				return Group;
			continue;
		}

		if (Ref >= 0 && Ref < static_cast<int>(Groups.size()) && Groups[Ref].InUse)
			return Ref;
	}

	return -1;
}
