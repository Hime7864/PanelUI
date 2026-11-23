// PanelUI demo: a generic workspace console built from the shipped widget vocabulary.
//
// Two host configurations share the same pages:
//  - --mode=overlay (default): a transparent, topmost window covering the primary monitor. Only the
//    floating 1000x620 group (search field, footer strip) and its popups are painted; everything else
//    shows the desktop and is click-through (UiShell::IsOverSurface drives WS_EX_TRANSPARENT).
//  - --mode=window: a custom-chrome normal window with the full dockable shell (app bar, tabs, splits).
//
// All state is local, so every page can be inspected without a backend.

#include "panelui.h"

#include <dwmapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <cwctype>
#include <functional>
#include <string>
#include <vector>

#pragma comment(lib, "dwmapi.lib")

namespace
{
	constexpr UINT_PTR SizeMoveTimer = 1;

	enum class HostMode
	{
		Overlay,
		Window,
	};

	UiShell Ui;
	HWND MainWindow = nullptr;
	HostMode ActiveMode = HostMode::Overlay;
	bool MouseTracked = false;

	int InitialStyle = -1;
	int InitialPage = -1;
	int PendingPage = -1;

	const wchar_t* const PageTitles[] =
	{
		L"Overview", L"Team", L"Deploy", L"Flags", L"Runtime",
		L"Monitor", L"Messages", L"Network", L"Security", L"Settings", L"Palette"
	};

	struct DemoState
	{
		float Load = 72.f;
		float LoadMax = 100.f;
		float Budget = 4255.f;
		float Traffic = 1.f;

		bool AutoScale = false;
		bool QuietHours = false;
		bool AutoRetry = false;
		bool Watchdog = false;

		bool PreviewMode = false;
		bool PauseSchedule = false;

		bool ShowSignals = true;
		bool SignalTrend = true;
		bool SignalLabels = true;
		bool SignalRelative = true;
		bool SignalThreshold = true;
		float SignalWindow = 150.f;

		bool NotifyEmail = true;
		bool NotifyPush = true;
		bool NotifyMentions = false;

		bool MemberAdminAccess = false;
		bool MemberEditorAccess = true;
		bool MemberBillingAccess = false;

		bool MuteJoin = false;
		bool SuppressWelcome = false;
		bool RotateTemplates = false;

		bool RequireSso = false;
		bool IdleDisconnect = false;
		bool BlockDuplicate = false;

		bool ArmPreset = false;

		int SelectedMember = 0;
		int EventCount = 0;
		int RowsShown = 0;
	};

	DemoState State;

	std::vector<UiCommandItem> PaletteItems()
	{
		std::vector<std::wstring> Pages;
		for (const wchar_t* Page : PageTitles)
			Pages.emplace_back(Page);

		std::vector<std::wstring> Themes;
		for (const UiTheme& Theme : UiThemes())
			Themes.emplace_back(Theme.Name);

		return
		{
			{ L"open ", L"open <panel>", L"local", UiIcon::Search,
				{ { L"panel", L"panel", L"target page", Pages } } },
			{ L"theme ", L"switch theme <name>", L"local", UiIcon::Settings,
				{ { L"name", L"choice", L"theme palette", Themes } } },
			{ L"search ", L"search <query>", L"local", UiIcon::Search,
				{ { L"query", L"text", L"substring to find" } } },
			{ L"deploy ", L"deploy <service> to <environment>", L"admin", UiIcon::Play,
				{ { L"service", L"service", L"target service" },
				  { L"environment", L"choice", L"target environment", { L"dev", L"staging", L"prod", L"prod-eu" } } } },
			{ L"rollback ", L"rollback <service> <version>", L"admin", UiIcon::Warning,
				{ { L"service", L"service", L"target service" },
				  { L"version", L"version", L"release tag", {} } } },
			{ L"scale ", L"scale <service> <replicas>", L"admin", UiIcon::Settings,
				{ { L"service", L"service", L"target service" },
				  { L"replicas", L"number", L"desired replica count", {} } } },
			{ L"flag on ", L"enable <flag> for <audience>", L"admin", UiIcon::Check,
				{ { L"flag", L"flag", L"feature flag name" },
				  { L"audience", L"choice", L"who sees it", { L"everyone", L"beta", L"internal" } } } },
			{ L"flag off ", L"disable <flag>", L"admin", UiIcon::Check,
				{ { L"flag", L"flag", L"feature flag name" } } },
			{ L"invite ", L"invite <email>", L"admin", UiIcon::Plus,
				{ { L"email", L"email", L"recipient address" } } },
			{ L"audit ", L"export audit since <date>", L"admin", UiIcon::File,
				{ { L"date", L"date", L"ISO date or relative day" } } },
			{ L"status", L"show workspace status", L"local", UiIcon::Info, {} },
			{ L"sync", L"refresh all panels", L"local", UiIcon::Refresh, {} },
			{ L"diagnostics", L"copy diagnostics bundle", L"local", UiIcon::File, {} },
			{ L"docs ", L"open docs for <topic>", L"local", UiIcon::Star,
				{ { L"topic", L"topic", L"documentation page", {} } } },
			{ L"shortcuts", L"show keyboard shortcuts", L"local", UiIcon::Grid, {} },
			{ L"sign out", L"end this session", L"local", UiIcon::Lock, {} }
		};
	}

	struct TeamRefs
	{
		int Status = -1;
		int Name = -1;
		int Meta = -1;
		int Detail = -1;
		int List = -1;
		int Events = -1;
	};

	struct DeployRefs
	{
		UiSearchListState Services;
		UiSearchListState Previews;
		int Selected = -1;
		int Amount = -1;
		int TargetAmount = -1;
		int Status = -1;
	};

	struct FlagRefs
	{
		UiSearchListState Flags;
		int Selected = -1;
		int Rollout = -1;
		int Target = -1;
		int Status = -1;
	};

	struct RuntimeRefs
	{
		UiSearchListState Jobs;
		UiSearchListState Effects;
		UiSearchListState Alerts;
		int JobSelected = -1;
		int EffectSelected = -1;
		int AlertSelected = -1;
		int Status = -1;
	};

	struct MessageRefs
	{
		int Status = -1;
		int MessageInput = -1;
		int RichInput = -1;
		int Interval = -1;
		int RecipientCount = -1;
	};

	struct NetworkRefs
	{
		UiSearchListState Saved;
		int Status = -1;
		int Target = -1;
	};

	struct SecurityRefs
	{
		int Status = -1;
		bool Checks[12] =
		{
			true, true, true, true, false, true,
			true, true, false, true, true, false
		};
	};

	struct SettingsRefs
	{
		UiSearchListState Keys;
		int Status = -1;
	};

	struct MemberEntry
	{
		const wchar_t* Name;
		const wchar_t* Role;
		const wchar_t* Meta;
		bool You;
		bool Online;
	};

	TeamRefs Team;
	DeployRefs Deploy;
	FlagRefs Flags;
	RuntimeRefs Runtime;
	MessageRefs Messages;
	NetworkRefs Network;
	SecurityRefs Security;
	SettingsRefs SettingsPanel;

	const MemberEntry MemberRoster[] =
	{
		{ L"Avery Chen", L"Owner", L"online  /  17 sessions  /  admin", true, true },
		{ L"Peter Adams", L"Engineer", L"online  /  14 sessions  /  member", false, true },
		{ L"Rae Kim", L"Analyst", L"idle  /  last active 12m ago", false, false },
		{ L"Cleanup Bot", L"Automation", L"online  /  service account", false, true }
	};

	int AmountValue(PanelContent& Content, int Node, int Fallback)
	{
		if (Node < 0 || Node >= Content.NodeCount())
			return Fallback;

		const int Value = _wtoi(Content.Node(Node).Text.c_str());
		return Value == 0 ? Fallback : Value;
	}

	void Status(std::wstring Value)
	{
		Ui.SetStatusText(std::move(Value));
	}

	// ------------------------------------------------------------------ shared page vocabulary

	int Row(PanelContent& Content, int Parent, float Gap = 6.f)
	{
		return Content.Container(Parent, UiFlow::Horizontal, 0.f, Gap);
	}

	int ColumnCard(PanelContent& Content, int Parent, float Grow)
	{
		const int Panel = UiCard(Content, Parent);
		Content.Node(Panel).Style.Width = UiSize::Fill;
		Content.Node(Panel).Style.Grow = Grow;
		return Panel;
	}

	int LayoutColumn(PanelContent& Content, int Parent, float Grow)
	{
		const int Column = Content.Container(Parent, UiFlow::Vertical, 0.f, 8.f);
		Content.Node(Column).Style.Width = UiSize::Fill;
		Content.Node(Column).Style.Grow = Grow;
		return Column;
	}

	int PageHeader(PanelContent& Content, const wchar_t* Subtitle)
	{
		const int Page = Content.Init(UiFlow::Vertical, 12.f, 10.f);
		Content.Node(Page).Style.Scroll = true;

		const int Header = Content.Container(Page, UiFlow::Vertical, 0.f, 0.f);
		const int Note = Content.Text(Header, Subtitle, 10.5f);
		Content.Node(Note).Style.TextColor = UiPaint::RolePaint(UiColorRole::Muted);
		return Page;
	}

	int Note(PanelContent& Content, int Parent, const wchar_t* Text, bool Warning = false)
	{
		const int Node = Content.Text(Parent, Text, 10.f);
		Content.Node(Node).Style.Wrap = true;
		Content.Node(Node).Style.TextColor = UiPaint::RolePaint(Warning ? UiColorRole::Danger : UiColorRole::Muted);
		return Node;
	}

	int ScopeChip(PanelContent& Content, int Parent, const wchar_t* Text, UiColorRole Role = UiColorRole::Accent)
	{
		const int Node = Content.Text(Parent, Text, 9.f);
		Content.Node(Node).Style.TextColor = UiPaint::RolePaint(Role);
		return Node;
	}

	void Indent(PanelContent& Content, int Node, float Width)
	{
		Content.Node(Node).Style.Margin = Width;
	}

	// ------------------------------------------------------------------ overview page

	void RefreshMemberDetail(PanelContent& Content)
	{
		const MemberEntry& Entry = MemberRoster[std::clamp(State.SelectedMember, 0, 3)];

		if (Team.Name >= 0)
			Content.Node(Team.Name).Text = Entry.Name;
		if (Team.Meta >= 0)
			Content.Node(Team.Meta).Text = std::wstring(Entry.Role) + L"  /  " + Entry.Meta;
		if (Team.Detail >= 0)
		{
			Content.Node(Team.Detail).Text = std::wstring(L"role: ") + Entry.Role +
				L"\nstatus: " + (Entry.Online ? L"online" : L"idle") +
				L"\naccess: " + (Entry.You ? L"owner" : L"member") +
				L"\nseats: " + (Entry.You ? L"12" : L"1");
		}
	}

	void BuildOverview(PanelContent& Content)
	{
		const int Root = PageHeader(Content, L"your workspace, load, budget, automation and diagnostics");

		UiStyle HeroStyle;
		HeroStyle.Height = UiSize::Fixed;
		HeroStyle.HeightValue = 104.f;
		HeroStyle.Radius = 8.f;
		HeroStyle.Background = UiPaint::RolePaint(UiColorRole::Header);
		HeroStyle.Border = UiPaint::RolePaint(UiColorRole::Border);
		const int Hero = Content.Add(UiNodeKind::Rect, Root, HeroStyle, L"");
		Content.Node(Hero).Paint = [](const rect& Bounds, const UiTheme& Theme, float Scale)
		{
			const float Fraction = State.LoadMax > 0.f ? State.Load / State.LoadMax : 0.f;
			wchar_t Percent[8];
			swprintf_s(Percent, L"%d", static_cast<int>(std::round(std::clamp(Fraction, 0.f, 1.f) * 100.f)));
			UiPaintRing(vec2(Bounds.left + 54.f * Scale, Bounds.center().y), 30.f * Scale, Theme, Scale, Fraction, Percent);

			const float TextLeft = Bounds.left + 104.f * Scale;
			renderer::draw_text(vec2(TextLeft, Bounds.top + 14.f * Scale), 17.f * Scale, text_align::left, L"Atlas Production", Theme.Text);

			// Badges sized to their label.
			float X = TextLeft;
			const float BadgeY = Bounds.top + 40.f * Scale;
			const auto Badge = [&](const wchar_t* Text, color Tint)
			{
				const float Width = std::ceil(renderer::measure_text(UiUpper(Text).c_str(), 10.f * Scale).width() + 16.f * Scale);
				UiPaintPill(rect(X, BadgeY, X + Width, BadgeY + 17.f * Scale), Scale, Text, Tint);
				X += Width + 6.f * Scale;
			};
			Badge(L"Live", Theme.Accent);
			Badge(L"Admin", Theme.Text);

			wchar_t Meta[128];
			swprintf_s(Meta, L"%.0f / %.0f load    $%.0f budget    x%.2f traffic", State.Load, State.LoadMax, State.Budget, State.Traffic);
			renderer::draw_text(vec2(TextLeft, Bounds.top + 66.f * Scale), 10.f * Scale, text_align::left, Meta, Theme.Muted);
			renderer::draw_text(vec2(TextLeft, Bounds.top + 82.f * Scale), 10.f * Scale, text_align::left,
				L"workspace atlas  /  region us-east-1  /  production", Theme.Muted);
		};

		const int Tiles = Content.Container(Root, UiFlow::Horizontal, 0.f, 8.f);
		UiStatTile(Content, Tiles, L"Load", []()
		{
			wchar_t Text[48];
			swprintf_s(Text, L"%.0f/%.0f", State.Load, State.LoadMax);
			return std::wstring(Text);
		});
		UiStatTile(Content, Tiles, L"Budget", []()
		{
			wchar_t Text[32];
			swprintf_s(Text, L"$%.0f", State.Budget);
			return std::wstring(Text);
		}, UiColorRole::Accent);
		UiStatTile(Content, Tiles, L"Traffic", []()
		{
			wchar_t Text[32];
			swprintf_s(Text, L"x%.2f", State.Traffic);
			return std::wstring(Text);
		});

		const int ManageCard = UiCard(Content, Root);
		UiCardHeading(Content, ManageCard, L"WORKSPACE");
		ScopeChip(Content, ManageCard, L"TEAM");
		const int ManageRow = Row(Content, ManageCard);
		const int ManageStatus = Content.Text(ManageCard, L"all regions green, no open alerts", 11.f);
		Content.Node(ManageStatus).Style.TextColor = UiPaint::RolePaint(UiColorRole::Muted);
		Content.Button(ManageRow, UiIcon::Refresh, L"Run checks", [&Content, ManageStatus]
		{
			Content.Node(ManageStatus).Text = L"All checks passed.";
			Status(L"WORKSPACE · CHECKS PASSED");
		});
		Content.Button(ManageRow, UiIcon::Play, L"Roll restart", [&Content, ManageStatus]
		{
			Content.Node(ManageStatus).Text = L"Rolling restart queued.";
			Status(L"WORKSPACE · RESTART QUEUED");
		});
		Note(Content, ManageCard, L"Rolling restart drains one node at a time while the load balancer steers traffic to healthy nodes.");

		const int AutomationCard = UiCard(Content, Root);
		UiCardHeading(Content, AutomationCard, L"AUTOMATION AND RETRIES");
		ScopeChip(Content, AutomationCard, L"WORKSPACE-WIDE", UiColorRole::Muted);
		UiSwitchRow(Content, AutomationCard, L"Auto-scaling", [] { return State.AutoScale; },
			[](bool On) { State.AutoScale = On; });
		UiSwitchRow(Content, AutomationCard, L"Quiet hours", [] { return State.QuietHours; },
			[](bool On) { State.QuietHours = On; });
		UiSwitchRow(Content, AutomationCard, L"Automatic retries", [] { return State.AutoRetry; },
			[](bool On) { State.AutoRetry = On; });
		Note(Content, AutomationCard, L"Automation runs on the workspace; manual overrides last until the next policy sync.");

		const int WatchdogCard = UiCard(Content, Root);
		UiCardHeading(Content, WatchdogCard, L"WATCHDOG");
		ScopeChip(Content, WatchdogCard, L"LOCAL");
		Content.Slider(WatchdogCard, L"Window (s)", 1.0, 60.0, 12.0, [](double) {});
		Content.Slider(WatchdogCard, L"Interval (ms)", 50.0, 5000.0, 200.0, [](double) {});
		UiSwitchRow(Content, WatchdogCard, L"Enabled", [] { return State.Watchdog; }, [](bool On) { State.Watchdog = On; });
		Note(Content, WatchdogCard, L"Restarts unhealthy services inside the window. One sweep runs per interval.");

		const int BudgetCard = UiCard(Content, Root);
		UiCardHeading(Content, BudgetCard, L"BUDGET");
		ScopeChip(Content, BudgetCard, L"ADMIN");
		const int BudgetRow = Row(Content, BudgetCard);
		const int BudgetAmount = Content.Input(BudgetRow, L"1000", [](const std::wstring&) {}, L"amount");
		Content.Node(BudgetAmount).Style.Width = UiSize::Fixed;
		Content.Node(BudgetAmount).Style.WidthValue = 100.f;
		Content.Button(BudgetRow, UiIcon::Plus, L"Add budget", [&Content, BudgetAmount]
		{
			State.Budget += static_cast<float>(AmountValue(Content, BudgetAmount, 1000));
		});
		Note(Content, BudgetCard, L"Budget changes apply to the current billing cycle and appear on the Overview tiles.");

		const int WindowCard = UiCard(Content, Root);
		UiCardHeading(Content, WindowCard, L"MAINTENANCE WINDOW");
		ScopeChip(Content, WindowCard, L"ADMIN");
		const int WindowRow = Row(Content, WindowCard);
		Content.Button(WindowRow, UiIcon::Play, L"Open scheduler", [] { Status(L"SCHEDULER · OPEN"); });
		const int WindowFields = Row(Content, WindowCard);
		Content.Input(WindowFields, L"", [](const std::wstring&) {}, L"start");
		Content.Input(WindowFields, L"", [](const std::wstring&) {}, L"duration");
		Content.Input(WindowFields, L"", [](const std::wstring&) {}, L"zone");
		Content.Button(WindowFields, L"Apply", [] { Status(L"MAINTENANCE · WINDOW SET"); });
		Note(Content, WindowCard, L"One-off windows merge with recurring windows; overlapping regions are drained in order.");

		const int AccessCard = UiCard(Content, Root);
		UiCardHeading(Content, AccessCard, L"FEATURE ACCESS");
		ScopeChip(Content, AccessCard, L"LOCAL PROFILE", UiColorRole::Muted);
		const int AccessRow = Row(Content, AccessCard);
		Content.Button(AccessRow, UiIcon::Lock, L"Enable all", [] { Status(L"PROFILE · ALL ENABLED"); });
		Content.Button(AccessRow, UiIcon::Lock, L"Disable all", [] { Status(L"PROFILE · ALL DISABLED"); });

		const int Advanced = UiCard(Content, Root);
		UiCardHeading(Content, Advanced, L"ADVANCED DIAGNOSTICS");
		Note(Content, Advanced, L"Trace export, request replay and log bundles for this workspace. "
			L"These tools are local and do not change workspace policy.");
		const int AdvancedRow = Row(Content, Advanced);
		Content.Button(AdvancedRow, UiIcon::Warning, L"Open trace viewer", [] { Status(L"TRACE VIEWER · LOCAL"); });
		Content.Button(AdvancedRow, UiIcon::Info, L"Copy diagnostics", [] { Status(L"DIAGNOSTICS COPIED"); });
	}

	// ------------------------------------------------------------------ team page

	void BuildTeam(PanelContent& Content)
	{
		const int Root = PageHeader(Content, L"inspect members and roles; admin-only actions are disabled as a viewer");

		const int Columns = Content.Container(Root, UiFlow::Horizontal, 0.f, 8.f);
		const int Left = LayoutColumn(Content, Columns, 1.f);
		const int Middle = LayoutColumn(Content, Columns, 1.f);
		const int Right = LayoutColumn(Content, Columns, 1.f);

		const int StatusCard = UiCard(Content, Left);
		Team.Status = Content.Text(StatusCard, L"4 members in the workspace", 13.f);
		Note(Content, StatusCard, L"live roster from the directory");

		const int ListCard = UiCard(Content, Left);
		UiCardHeading(Content, ListCard, L"ROSTER");
		std::vector<std::wstring> Rows;
		for (const MemberEntry& Entry : MemberRoster)
			Rows.push_back(std::wstring(Entry.Name) + L"\t" + (Entry.Online ? L"ONLINE" : L"IDLE"));
		Team.List = Content.ListBox(ListCard, Rows, State.SelectedMember, [&Content](int Index)
		{
			State.SelectedMember = std::clamp(Index, 0, 3);
			RefreshMemberDetail(Content);
		}, 150.f);
		Content.Node(Team.List).ColumnWidths = { 130.f, 52.f };

		const int AccessCard = UiCard(Content, Left);
		UiCardHeading(Content, AccessCard, L"PER-MEMBER ACCESS");
		UiSwitchRow(Content, AccessCard, L"Admin access", [] { return State.MemberAdminAccess; }, [](bool On) { State.MemberAdminAccess = On; });
		UiSwitchRow(Content, AccessCard, L"Editor access", [] { return State.MemberEditorAccess; }, [](bool On) { State.MemberEditorAccess = On; });
		UiSwitchRow(Content, AccessCard, L"Billing access", [] { return State.MemberBillingAccess; }, [](bool On) { State.MemberBillingAccess = On; });
		Note(Content, AccessCard, L"Remote permission changes require an owner role; a viewer sees its own access only.");

		const int ActionCard = UiCard(Content, Left);
		UiCardHeading(Content, ActionCard, L"ACTIONS");
		ScopeChip(Content, ActionCard, L"ADMIN");
		const int ActionRow = Row(Content, ActionCard);
		Content.Button(ActionRow, UiIcon::Play, L"Impersonate", [] { Status(L"MEMBER · IMPERSONATING"); });
		Content.Button(ActionRow, UiIcon::Refresh, L"Reset MFA", [] { Status(L"MEMBER · MFA RESET"); });
		Content.Button(ActionRow, UiIcon::Warning, L"Suspend", [] { Status(L"MEMBER · SUSPENDED"); });
		const int ActionRow2 = Row(Content, ActionCard);
		Content.Button(ActionRow2, UiIcon::Star, L"Add credits", [] { Status(L"MEMBER · +1,000 CREDITS"); });
		Content.Button(ActionRow2, UiIcon::Lock, L"Grant access", [] { Status(L"MEMBER · ACCESS GRANTED"); });
		Content.Button(ActionRow2, UiIcon::Info, L"Log IDs", [] { Status(L"MEMBER · IDS LOGGED"); });

		const int DetailCard = UiCard(Content, Middle);
		UiCardHeading(Content, DetailCard, L"SELECTED MEMBER");
		Team.Name = Content.Text(DetailCard, L"Avery Chen", 22.f);
		Team.Meta = Content.Text(DetailCard, L"Owner  /  online  /  admin", 11.f);
		Content.Node(Team.Meta).Style.TextColor = UiPaint::RolePaint(UiColorRole::Muted);
		Content.Progress(DetailCard, L"Seat usage", static_cast<double>(State.Load / State.LoadMax));
		Team.Detail = Content.Text(DetailCard, L"", 11.f);
		Content.Node(Team.Detail).Style.TextColor = UiPaint::RolePaint(UiColorRole::Muted);
		Content.Node(Team.Detail).Style.Wrap = true;
		RefreshMemberDetail(Content);

		const int StatsCard = UiCard(Content, Middle);
		UiCardHeading(Content, StatsCard, L"STATS");
		const int StatsRow = Content.Container(StatsCard, UiFlow::Horizontal, 0.f, 8.f);
		UiStatTile(Content, StatsRow, L"Requests", []() { return std::wstring(L"1,284"); });
		UiStatTile(Content, StatsRow, L"Storage", []() { return std::wstring(L"212 GB"); }, UiColorRole::Accent);
		UiStatTile(Content, StatsRow, L"Incidents", []() { return std::wstring(L"3"); }, UiColorRole::Danger);

		const int InviteCard = UiCard(Content, Middle);
		UiCardHeading(Content, InviteCard, L"INVITES");
		ScopeChip(Content, InviteCard, L"ADMIN", UiColorRole::Accent);
		const int InviteRow = Row(Content, InviteCard);
		Content.Button(InviteRow, UiIcon::Plus, L"Invite member", [] { Status(L"INVITE · QUEUED"); });
		Content.Button(InviteRow, UiIcon::Star, L"Add seats", [] { Status(L"INVITE · 100 SEATS"); });
		const int InviteRow2 = Row(Content, InviteCard);
		Content.Button(InviteRow2, UiIcon::Info, L"Open profile", [] { Status(L"PROFILE · MEMBER"); });
		Content.Button(InviteRow2, UiIcon::Refresh, L"Reactivate", [] { Status(L"INVITE · REACTIVATED"); });

		const int SeatsCard = UiCard(Content, Right);
		UiCardHeading(Content, SeatsCard, L"SEATS - ADMIN ONLY");
		const int SeatsRow = Row(Content, SeatsCard);
		Content.Input(SeatsRow, L"100", [](const std::wstring&) {}, L"amount");
		Content.Button(SeatsRow, UiIcon::Star, L"Allocate", [] { Status(L"SEATS · ALLOCATED"); });
		Content.Button(SeatsRow, UiIcon::Plus, L"Release", [] { Status(L"SEATS · RELEASED"); });

		const int AssignCard = UiCard(Content, Right);
		UiCardHeading(Content, AssignCard, L"ASSIGN AT TARGET");
		const int AssignRow = Row(Content, AssignCard);
		Content.Input(AssignRow, L"1", [](const std::wstring&) {}, L"count");
		Content.Checkbox(AssignRow, L"Notify owner", true, [](bool) {});
		Content.Button(AssignCard, UiIcon::Plus, L"Assign here", [] { Status(L"ASSIGN · AT MEMBER"); });
		Note(Content, AssignCard, L"Uses the member selected in Team. With ALL selected, every member is included.");

		const int NotificationCard = UiCard(Content, Right);
		UiCardHeading(Content, NotificationCard, L"NOTIFICATIONS");
		UiSwitchRow(Content, NotificationCard, L"Email digest", [] { return State.NotifyEmail; }, [](bool On) { State.NotifyEmail = On; });
		UiSwitchRow(Content, NotificationCard, L"Push alerts", [] { return State.NotifyPush; }, [](bool On) { State.NotifyPush = On; });
		UiSwitchRow(Content, NotificationCard, L"Mentions only", [] { return State.NotifyMentions; }, [](bool On) { State.NotifyMentions = On; });
		Note(Content, NotificationCard, L"Notification preferences are stored per member and apply immediately.");

		const int EventCard = UiCard(Content, Right);
		UiCardHeading(Content, EventCard, L"AUDIT");
		Team.Events = Content.Text(EventCard, L"0 recent events", 12.f);
		const int EventRow = Row(Content, EventCard);
		Content.Button(EventRow, UiIcon::Warning, L"Log event", [&Content]
		{
			State.EventCount++;
			wchar_t Text[48];
			swprintf_s(Text, L"%d recent events", State.EventCount);
			Content.Node(Team.Events).Text = Text;
		});
		Content.Button(EventRow, UiIcon::Info, L"Inspect", [] { Status(L"AUDIT · MEMBER STATE"); });
	}

	// ------------------------------------------------------------------ deploy page

	void BuildDeploy(PanelContent& Content)
	{
		const int Root = PageHeader(Content, L"pick a service, a rollout shape and a target environment; batches queue across frames");

		const int Columns = Content.Container(Root, UiFlow::Horizontal, 0.f, 8.f);
		const int Picker = ColumnCard(Content, Columns, 1.6f);
		UiCardHeading(Content, Picker, L"CATALOGUE");

		Deploy.Services.Items =
		{
			L"api-gateway", L"billing-worker", L"search-index", L"web-frontend", L"auth-service",
			L"event-bus", L"batch-runner", L"metrics-agent", L"notifier", L"reporting",
			L"gateway-edge", L"cron-scheduler"
		};
		Deploy.Selected = Content.Text(Picker, L"No service selected", 14.f);
		Content.Node(Deploy.Selected).Style.Wrap = true;
		UiSearchList(Content, Picker, Deploy.Services, L"search services", 360.f, [&Content](int Index)
		{
			const std::wstring* Name = Deploy.Services.Current();
			Content.Node(Deploy.Selected).Text = Name ? L"Selected: " + *Name : L"No service selected";
			(void)Index;
		});

		const int Side = ColumnCard(Content, Columns, 1.f);
		UiCardHeading(Content, Side, L"AMOUNT");
		const int AmountRow = Row(Content, Side);
		Deploy.Amount = Content.Input(AmountRow, L"1", [](const std::wstring&) {}, L"count");
		auto Preset = [&Content](int Value)
		{
			Content.ClearFocus();
			Content.Node(Deploy.Amount).Text = std::to_wstring(Value);
		};
		Content.Button(AmountRow, L"10", [Preset] { Preset(10); });
		Content.Button(AmountRow, L"100", [Preset] { Preset(100); });
		Content.Button(AmountRow, L"1000", [Preset] { Preset(1000); });
		const int AmountRow2 = Row(Content, Side);
		Content.Button(AmountRow2, L"10000", [Preset] { Preset(10000); });
		Content.Button(AmountRow2, L"Reset", [Preset] { Preset(1); });
		Note(Content, Side, L"Large counts are queued across batches. Burst bypasses the queue and can exhaust the deployment runner.", true);

		Content.Checkbox(Side, L"Canary first", true, [](bool) {});
		Content.Checkbox(Side, L"Burst all at once (no batch queue)", false, [](bool) {});
		Deploy.Status = Content.Text(Side, L"", 11.f);
		Content.Node(Deploy.Status).Style.TextColor = UiPaint::RolePaint(UiColorRole::Muted);

		Content.Button(Side, UiIcon::Plus, L"Roll out shape", [&Content]
		{
			const std::wstring* Name = Deploy.Services.Current();
			Content.Node(Deploy.Status).Text = Name ? L"Queued " + *Name : L"Pick a service first.";
		});
		Content.Button(Side, UiIcon::Play, L"Roll out via runner (admin)", [&Content]
		{
			const std::wstring* Name = Deploy.Services.Current();
			Content.Node(Deploy.Status).Text = Name ? L"Remote rollout: " + *Name : L"Pick a service first.";
		});
		Content.Button(Side, UiIcon::Refresh, L"Stop queued rollouts", [&Content]
		{
			Content.Node(Deploy.Status).Text = L"Rollout queue cleared.";
		});

		const int LowerRow = Content.Container(Root, UiFlow::Horizontal, 0.f, 8.f);

		const int Target = ColumnCard(Content, LowerRow, 1.f);
		UiCardHeading(Content, Target, L"TARGET");
		Content.Dropdown(Target, { L"Production", L"Staging", L"Preview", L"Explicit region" }, 0,
			[](int) {});
		UiCardHeading(Content, Target, L"EXPLICIT REGION");
		const int RegionFields = Row(Content, Target);
		Content.Input(RegionFields, L"us-east", [](const std::wstring&) {}, L"region");
		Content.Input(RegionFields, L"1a", [](const std::wstring&) {}, L"zone");
		Content.Input(RegionFields, L"1", [](const std::wstring&) {}, L"weight");
		Content.Button(Target, UiIcon::Search, L"Use current selection", [] { Status(L"TARGET · CURRENT SELECTION"); });
		UiCardHeading(Content, Target, L"TRAFFIC WEIGHT");
		Content.Input(Target, L"0", [](const std::wstring&) {}, L"weight");

		const int Rollout = ColumnCard(Content, LowerRow, 1.f);
		UiCardHeading(Content, Rollout, L"ROLLOUT");
		Content.Dropdown(Rollout, { L"Canary (5%)", L"Linear (10% steps)", L"Blue / green", L"All at once", L"Ring" }, 0,
			[](int) {});
		UiCardHeading(Content, Rollout, L"BATCH SIZE / INTERVAL / CONCURRENCY");
		const int BatchFields = Row(Content, Rollout);
		Content.Input(BatchFields, L"4", [](const std::wstring&) {}, L"batch");
		Content.Input(BatchFields, L"8", [](const std::wstring&) {}, L"interval");
		Content.Input(BatchFields, L"4", [](const std::wstring&) {}, L"concurrency");
		UiCardHeading(Content, Rollout, L"REPLICA SCALE");
		Content.Input(Rollout, L"1", [](const std::wstring&) {}, L"replicas");
		Content.Checkbox(Rollout, L"Canary first", true, [](bool) {});

		const int TargetCard = UiCard(Content, Root);
		UiCardHeading(Content, TargetCard, L"AT THE TEAM TAB TARGET");
		const int TargetText = Content.Text(TargetCard, L"Avery Chen", 12.f);
		(void)TargetText;
		const int TargetRow = Row(Content, TargetCard);
		Content.Checkbox(TargetRow, L"Notify owner", true, [](bool) {});
		Deploy.TargetAmount = Content.Input(TargetRow, L"1", [](const std::wstring&) {}, L"count");
		Content.Button(TargetRow, UiIcon::Plus, L"Deploy here", [] { Status(L"DEPLOY · AT MEMBER"); });
		Content.Button(TargetRow, UiIcon::ChevronDown, L"Schedule", [] { Status(L"DEPLOY · SCHEDULED"); });
		Note(Content, TargetCard, L"Uses the member selected in Team. With ALL selected, every member is notified.");

		const int PreviewCard = UiCard(Content, Root);
		UiCardHeading(Content, PreviewCard, L"PREVIEW ENVIRONMENT (CUSTOM SCALE)");
		ScopeChip(Content, PreviewCard, L"ADMIN FOR REPLICAS", UiColorRole::Muted);
		Deploy.Previews.Items = { L"web-frontend", L"api-gateway", L"billing-worker", L"search-index", L"notifier", L"scheduler" };
		UiSearchList(Content, PreviewCard, Deploy.Previews, L"search preview services", 150.f);
		const int PreviewRow = Row(Content, PreviewCard);
		Content.Input(PreviewRow, L"1", [](const std::wstring&) {}, L"count");
		Content.Input(PreviewRow, L"1", [](const std::wstring&) {}, L"replicas");
		Content.Checkbox(PreviewCard, L"Canary first", true, [](bool) {});
		Content.Checkbox(PreviewCard, L"Tear down after 1h", false, [](bool) {});
		Content.Button(PreviewCard, UiIcon::Plus, L"Start preview", [] { Status(L"PREVIEW · STARTED"); });
		Note(Content, PreviewCard, L"Preview changes are isolated and expire automatically.");
	}

	// ------------------------------------------------------------------ flags page

	void BuildFlags(PanelContent& Content)
	{
		const int Root = PageHeader(Content, L"search feature flags by name, tag or owner; roll out any percentage");

		const int Columns = Content.Container(Root, UiFlow::Horizontal, 0.f, 8.f);
		const int Picker = ColumnCard(Content, Columns, 1.4f);
		UiCardHeading(Content, Picker, L"CATALOGUE");

		Flags.Flags.Items =
		{
			L"new-checkout", L"dark-mode", L"beta-search", L"enhanced-export",
			L"smart-routing", L"usage-insights", L"onboarding-v2", L"realtime-sync",
			L"audit-export", L"bulk-actions", L"keyboard-first", L"ai-summary",
			L"custom-domains", L"sso-enforced", L"webhooks-v2", L"usage-alerts"
		};
		Flags.Selected = Content.Text(Picker, L"No flag selected", 14.f);
		Content.Node(Flags.Selected).Style.Wrap = true;
		UiSearchList(Content, Picker, Flags.Flags, L"search flags", 400.f, [&Content](int Index)
		{
			const std::wstring* Name = Flags.Flags.Current();
			Content.Node(Flags.Selected).Text = Name ? L"Selected: " + *Name : L"No flag selected";
			(void)Index;
		});

		const int Side = ColumnCard(Content, Columns, 1.f);
		UiCardHeading(Content, Side, L"ROLLOUT %");
		const int RolloutRow = Row(Content, Side);
		Flags.Rollout = Content.Input(RolloutRow, L"10", [](const std::wstring&) {}, L"percent");
		auto Preset = [&Content](int Value)
		{
			Content.ClearFocus();
			Content.Node(Flags.Rollout).Text = std::to_wstring(Value);
		};
		Content.Button(RolloutRow, L"10", [Preset] { Preset(10); });
		Content.Button(RolloutRow, L"100", [Preset] { Preset(100); });

		UiCardHeading(Content, Side, L"TARGET");
		Flags.Target = Content.Text(Side, L"Avery Chen  /  Owner", 11.f);
		Content.Node(Flags.Target).Style.Wrap = true;

		Flags.Status = Content.Text(Side, L"", 11.f);
		Content.Node(Flags.Status).Style.TextColor = UiPaint::RolePaint(UiColorRole::Muted);

		const int EnableRow = Row(Content, Side);
		Content.Button(EnableRow, UiIcon::Plus, L"Enable for me", [&Content]
		{
			const std::wstring* Name = Flags.Flags.Current();
			Content.Node(Flags.Status).Text = Name ? L"Enabled " + *Name : L"Pick a flag first.";
		});
		Content.Button(EnableRow, UiIcon::Play, L"Enable for target", [&Content]
		{
			const std::wstring* Name = Flags.Flags.Current();
			Content.Node(Flags.Status).Text = Name ? L"Target enabled " + *Name : L"Pick a flag first.";
		});
		Content.Button(Side, UiIcon::Star, L"Enable for everyone", [&Content]
		{
			Content.Node(Flags.Status).Text = L"Flag enabled for the workspace.";
		});
		Content.Button(Side, UiIcon::ChevronDown, L"Schedule rollout", [&Content]
		{
			const std::wstring* Name = Flags.Flags.Current();
			Content.Node(Flags.Status).Text = Name ? L"Scheduled " + *Name : L"Pick a flag first.";
		});
		Note(Content, Side, L"Enable for me applies to this session only. Targeting everyone persists in the "
			L"workspace and is recorded in the audit log.");
	}

	// ------------------------------------------------------------------ runtime page

	void BuildRuntime(PanelContent& Content)
	{
		const int Root = PageHeader(Content, L"region, schedule, health, service actions, jobs and local alerts");

		const int TopRow = Content.Container(Root, UiFlow::Horizontal, 0.f, 8.f);

		const int RegionCard = ColumnCard(Content, TopRow, 1.2f);
		UiCardHeading(Content, RegionCard, L"REGION");
		UiSwitchRow(Content, RegionCard, L"Preview mode", [] { return State.PreviewMode; }, [](bool On) { State.PreviewMode = On; });
		Content.Button(RegionCard, UiIcon::Play, L"Run health probe", [] { Status(L"REGION · PROBE STARTED"); });
		Content.Button(RegionCard, UiIcon::Search, L"Open region map", [] { Status(L"REGION · MAP OPEN"); });

		const int ScheduleCard = ColumnCard(Content, TopRow, 1.f);
		UiCardHeading(Content, ScheduleCard, L"SCHEDULE");
		ScopeChip(Content, ScheduleCard, L"ADMIN CHANGES GLOBAL SCHEDULE", UiColorRole::Muted);
		UiSwitchRow(Content, ScheduleCard, L"Pause schedule", [] { return State.PauseSchedule; }, [](bool On) { State.PauseSchedule = On; });
		Content.Slider(ScheduleCard, L"Traffic multiplier", 0.05, 5.0, static_cast<double>(State.Traffic), [](double Value)
		{
			State.Traffic = static_cast<float>(Value);
		});
		Note(Content, ScheduleCard, L"On a viewer this pauses or scales only the local dashboard; the workspace keeps running.");

		const int ActionCard = ColumnCard(Content, TopRow, 0.8f);
		UiCardHeading(Content, ActionCard, L"ACTIONS");
		Content.Button(ActionCard, UiIcon::Warning, L"Drain all nodes", [] { Status(L"RUNTIME · DRAIN ALL"); });
		Content.Button(ActionCard, UiIcon::Search, L"Drain selected region", [] { Status(L"RUNTIME · DRAIN REGION"); });
		Note(Content, ActionCard, L"Draining shifts traffic first and only then stops accepting new jobs.");

		const int MidRow = Content.Container(Root, UiFlow::Horizontal, 0.f, 8.f);

		const int JobCard = ColumnCard(Content, MidRow, 1.f);
		UiCardHeading(Content, JobCard, L"JOB CONFIG");
		Runtime.Jobs.Items =
		{
			L"nightly-backup", L"index-rebuild", L"report-export", L"cache-warm",
			L"db-vacuum", L"log-rotate", L"health-sweep", L"schema-migrate"
		};
		Runtime.JobSelected = Content.Text(JobCard, L"nightly-backup", 11.f);
		UiSearchList(Content, JobCard, Runtime.Jobs, L"search jobs", 220.f, [&Content](int)
		{
			const std::wstring* Name = Runtime.Jobs.Current();
			Content.Node(Runtime.JobSelected).Text = Name ? *Name : L"none";
		});
		const int JobParams = Row(Content, JobCard);
		Content.Input(JobParams, L"1", [](const std::wstring&) {}, L"retries");
		Content.Input(JobParams, L"1", [](const std::wstring&) {}, L"count");
		Content.Input(JobParams, L"1000", [](const std::wstring&) {}, L"timeout");
		const int JobButtons = Row(Content, JobCard);
		Content.Button(JobButtons, L"Use for probe", [] { Status(L"JOB · SET FOR PROBE"); });
		Content.Button(JobButtons, L"Run now", [] { Status(L"JOB · STARTED"); });

		const int EffectCard = ColumnCard(Content, MidRow, 1.f);
		UiCardHeading(Content, EffectCard, L"EVENT PREVIEW");
		Runtime.Effects.Items =
		{
			L"banner", L"toast", L"inline", L"digest",
			L"modal", L"banner-stack", L"silent", L"alert"
		};
		Runtime.EffectSelected = Content.Text(EffectCard, L"banner", 11.f);
		UiSearchList(Content, EffectCard, Runtime.Effects, L"search events", 220.f, [&Content](int)
		{
			const std::wstring* Name = Runtime.Effects.Current();
			Content.Node(Runtime.EffectSelected).Text = Name ? *Name : L"none";
		});
		Content.Button(EffectCard, UiIcon::Play, L"Preview selected", [] { Status(L"EVENT · PREVIEW SHOWN"); });

		const int BottomRow = Content.Container(Root, UiFlow::Horizontal, 0.f, 8.f);

		const int AlertCard = ColumnCard(Content, BottomRow, 0.7f);
		UiCardHeading(Content, AlertCard, L"LOG LEVEL");
		Runtime.Alerts.Items = { L"info", L"success", L"warning", L"error" };
		Runtime.AlertSelected = Content.Text(AlertCard, L"info", 11.f);
		UiSearchList(Content, AlertCard, Runtime.Alerts, L"search levels", 200.f, [&Content](int)
		{
			const std::wstring* Name = Runtime.Alerts.Current();
			Content.Node(Runtime.AlertSelected).Text = Name ? *Name : L"none";
		});
		Content.Button(AlertCard, UiIcon::Play, L"Emit test entry", [] { Status(L"LOG · TEST ENTRY"); });

		const int StatusCard = ColumnCard(Content, BottomRow, 1.f);
		UiCardHeading(Content, StatusCard, L"RECENT ACTIONS");
		Runtime.Status = Content.Text(StatusCard,
			L"preview mode off\njob nightly-backup\nbanner toast ready\nlog level info", 11.f);
		Content.Node(Runtime.Status).Style.Wrap = true;
		Content.Node(Runtime.Status).Style.TextColor = UiPaint::RolePaint(UiColorRole::Muted);
		const int ClearRow = Row(Content, StatusCard);
		Content.Button(ClearRow, UiIcon::Trash, L"Clear log", [&Content]
		{
			Content.Node(Runtime.Status).Text = L"log cleared";
		});
		Content.Button(ClearRow, UiIcon::Info, L"Workspace state", [] { Status(L"WORKSPACE · 3 REGIONS"); });
	}

	// ------------------------------------------------------------------ monitor page

	void BuildMonitor(PanelContent& Content)
	{
		const int Root = PageHeader(Content, L"dashboards and on-screen signals; sampling runs locally, drawing is native");

		const int ToggleCard = UiCard(Content, Root);
		UiCardHeading(Content, ToggleCard, L"ELEMENTS");
		Note(Content, ToggleCard, L"Local view only. Works in production, staging or preview; the workspace is not involved.");
		UiSwitchRow(Content, ToggleCard, L"Enabled", [] { return State.ShowSignals; }, [](bool On) { State.ShowSignals = On; });
		UiSwitchRow(Content, ToggleCard, L"Trend", [] { return State.SignalTrend; }, [](bool On) { State.SignalTrend = On; });
		UiSwitchRow(Content, ToggleCard, L"Labels", [] { return State.SignalLabels; }, [](bool On) { State.SignalLabels = On; });
		UiSwitchRow(Content, ToggleCard, L"Relative time", [] { return State.SignalRelative; }, [](bool On) { State.SignalRelative = On; });
		UiSwitchRow(Content, ToggleCard, L"Threshold bar", [] { return State.SignalThreshold; }, [](bool On) { State.SignalThreshold = On; });

		const int RangeCard = UiCard(Content, Root);
		UiCardHeading(Content, RangeCard, L"WINDOW");
		Content.Slider(RangeCard, L"Max window (min)", 25.0, 500.0, static_cast<double>(State.SignalWindow), [](double Value)
		{
			State.SignalWindow = static_cast<float>(Value);
		});
		Note(Content, RangeCard, L"Sampling runs locally; the dashboard only draws the result.");

		const int StatusCard = UiCard(Content, Root);
		UiCardHeading(Content, StatusCard, L"SIGNAL STATE");
		const int StatusText = Content.Text(StatusCard, L"coral traces, labels and thresholds", 12.f);
		(void)StatusText;
		ScopeChip(Content, StatusCard, L"LOCAL");
		const int RowNode = Row(Content, StatusCard);
		Content.Button(RowNode, UiIcon::Refresh, L"Re-read metrics", [] { Status(L"SIGNALS · METRICS REFRESHED"); });
		Content.Button(RowNode, UiIcon::Grid, L"Toggle layout view", [] { Status(L"SIGNALS · LAYOUT VIEW"); });
	}

	// ------------------------------------------------------------------ messages page

	void BuildMessages(PanelContent& Content)
	{
		const int Root = PageHeader(Content, L"compose, format, filter, schedule and broadcast announcements");

		const int SizeCard = UiCard(Content, Root);
		Messages.Status = Content.Text(SizeCard, L"size changes apply immediately", 12.f);
		const int SizeRow = Row(Content, SizeCard);
		Content.Button(SizeRow, UiIcon::Plus, L"Size +2", [&Content]
		{
			Content.Node(Messages.Status).Text = L"message size increased";
		});
		Content.Button(SizeRow, UiIcon::Minus, L"Size -2", [&Content]
		{
			Content.Node(Messages.Status).Text = L"message size decreased";
		});
		Content.Button(SizeRow, UiIcon::Refresh, L"Reset size", [&Content]
		{
			Content.Node(Messages.Status).Text = L"message size reset";
		});

		const int MessageCard = UiCard(Content, Root);
		UiCardHeading(Content, MessageCard, L"SEND A MESSAGE");
		const int MessageRow = Row(Content, MessageCard);
		Messages.MessageInput = Content.Input(MessageRow, L"", [](const std::wstring&) {}, L"message");
		Content.Button(MessageRow, UiIcon::Play, L"Send", [&Content]
		{
			Content.Node(Messages.Status).Text = L"message sent: " + Content.Node(Messages.MessageInput).Text;
		});

		const int RichCard = UiCard(Content, Root);
		UiCardHeading(Content, RichCard, L"RICH TEXT");
		ScopeChip(Content, RichCard, L"CLIENT");
		Messages.RichInput = Content.Input(RichCard, L"<b>hello</b>", [](const std::wstring&) {}, L"markdown");
		Content.Button(RichCard, UiIcon::Image, L"Send rich text", [] { Status(L"MESSAGES · RICH TEXT SENT"); });
		Note(Content, RichCard, L"Sends the composed markdown as a workspace notification; "
			L"unsupported tags are escaped.");

		const int LogCard = UiCard(Content, Root);
		UiCardHeading(Content, LogCard, L"MESSAGE LOG");
		const int LogRow = Row(Content, LogCard);
		Content.Button(LogRow, UiIcon::Trash, L"Clear message log", [] { Status(L"MESSAGES · LOG CLEARED"); });
		Content.Button(LogRow, UiIcon::Star, L"Template gallery", [] { Status(L"MESSAGES · TEMPLATE GALLERY"); });

		const int JoinCard = UiCard(Content, Root);
		UiCardHeading(Content, JoinCard, L"MEMBERSHIP EVENTS");
		UiSwitchRow(Content, JoinCard, L"Mute join notices locally", [] { return State.MuteJoin; }, [](bool On) { State.MuteJoin = On; });
		UiSwitchRow(Content, JoinCard, L"Suppress welcome broadcast", [] { return State.SuppressWelcome; }, [](bool On) { State.SuppressWelcome = On; });
		Note(Content, JoinCard, L"Suppressing the broadcast requires admin; muting notices is local.");

		const int ScheduleCard = UiCard(Content, Root);
		UiCardHeading(Content, ScheduleCard, L"SCHEDULED ANNOUNCEMENTS - templates.txt");
		Messages.Interval = Content.Slider(ScheduleCard, L"Interval ms", 0.0, 30000.0, 1000.0, [](double) {});
		const int ScheduleRow = Row(Content, ScheduleCard);
		Content.Button(ScheduleRow, UiIcon::Play, L"Start", [&Content]
		{
			Content.Node(Messages.Status).Text = L"announcements started";
		});
		Content.Button(ScheduleRow, UiIcon::Stop, L"Stop", [&Content]
		{
			Content.Node(Messages.Status).Text = L"announcements stopped";
		});
		const int ScheduleRow2 = Row(Content, ScheduleCard);
		Content.Button(ScheduleRow2, UiIcon::Refresh, L"Reload templates", [&Content]
		{
			Content.Node(Messages.Status).Text = L"templates reloaded";
		});
		Content.Button(ScheduleRow2, UiIcon::Play, L"Send one", [&Content]
		{
			Content.Node(Messages.Status).Text = L"sent one announcement";
		});
		Content.Button(ScheduleRow2, UiIcon::Info, L"Status", [&Content]
		{
			Content.Node(Messages.Status).Text = L"announcements idle · 24 templates";
		});
		UiSwitchRow(Content, ScheduleCard, L"Random order", [] { return State.RotateTemplates; }, [](bool On) { State.RotateTemplates = On; });
		Note(Content, ScheduleCard, L"Interval 0-30000 ms (0 = one message per frame). templates.txt sits next to "
			L"the app. One template per line; blank lines and lines starting with # are ignored.");

		const int RecipientCard = UiCard(Content, Root);
		UiCardHeading(Content, RecipientCard, L"TEST RECIPIENTS");
		const int RecipientRow = Row(Content, RecipientCard);
		Messages.RecipientCount = Content.Input(RecipientRow, L"3", [](const std::wstring&) {}, L"count");
		Content.Input(RecipientRow, L"2000", [](const std::wstring&) {}, L"interval ms");
		Content.Button(RecipientRow, UiIcon::Play, L"Start", [&Content]
		{
			wchar_t Text[64];
			swprintf_s(Text, L"%d synthetic recipients started", AmountValue(Content, Messages.RecipientCount, 3));
			Content.Node(Messages.Status).Text = Text;
		});
		Content.Button(RecipientCard, UiIcon::Stop, L"Stop test recipients", [&Content]
		{
			Content.Node(Messages.Status).Text = L"test recipients stopped";
		});
		Note(Content, RecipientCard, L"Synthetic TESTUSER-n notifications. They do not occupy real seats or use real ids.");
	}

	// ------------------------------------------------------------------ network page

	void BuildNetwork(PanelContent& Content)
	{
		const int Root = PageHeader(Content, L"browse, test and join environments; identity, access policy and the on-open preset");
		Note(Content, Root, L"Import actions and sample payloads are client-only. Access-policy rows say whether they protect a shared environment or only this device.");

		const int ListCard = UiCard(Content, Root);
		UiCardHeading(Content, ListCard, L"AVAILABLE ENVIRONMENTS");
		const int RefreshRow = Row(Content, ListCard);
		Content.Button(RefreshRow, UiIcon::Refresh, L"Refresh now", [] { Status(L"ENVIRONMENTS · REFRESHED"); });
		Content.Checkbox(RefreshRow, L"Auto refresh", true, [](bool) {});
		Content.Input(RefreshRow, L"5", [](const std::wstring&) {}, L"seconds");
		Content.Button(RefreshRow, L"Set interval", [] { Status(L"ENVIRONMENTS · INTERVAL 5S"); });

		Network.Status = Content.Text(ListCard, L"4 environments found", 11.f);
		Content.Node(Network.Status).Style.TextColor = UiPaint::RolePaint(UiColorRole::Muted);

		const int EnvironmentList = Content.ListBox(ListCard,
			{
				L"northwind-prod\t4/4\tOPEN\tUS East\tv2.18.0",
				L"peter-sandbox\t3/4\tOPEN\tEU West\tv2.19.0-rc1",
				L"analytics-lab\t1/4\tOPEN\tUS West\tv2.17.2",
				L"ops-staging\t4/4\tLOCKED\tAP South\tv2.16.4"
			}, 0, [&Content](int Index)
			{
				const wchar_t* Map[] = { L"northwind-prod", L"peter-sandbox", L"analytics-lab", L"ops-staging" };
				Content.Node(Network.Status).Text = std::wstring(L"selected: ") + Map[std::clamp(Index, 0, 3)];
			}, 180.f);
		Content.Node(EnvironmentList).ColumnWidths = { 230.f, 64.f, 58.f, 82.f };

		const int SelectRow = Row(Content, ListCard);
		Indent(Content, SelectRow, 12.f);
		Network.Target = Content.Input(SelectRow, L"", [](const std::wstring&) {}, L"URL, ID, invite code");
		Content.Button(SelectRow, UiIcon::Search, L"Select", [] { Status(L"ENVIRONMENT · TARGET SET"); });

		UiCardHeading(Content, ListCard, L"SAVED CONNECTIONS");
		Network.Saved.Items =
		{
			L"northwind-prod  /  https://northwind.dev",
			L"analytics-lab  /  https://analytics.lab",
			L"ops-staging  /  https://staging.ops"
		};
		UiSearchList(Content, ListCard, Network.Saved, L"search saved names or URLs", 120.f, [&Content](int)
		{
			const std::wstring* Name = Network.Saved.Current();
			if (Name)
				Content.Node(Network.Target).Text = *Name;
		});

		const int LowerRow = Content.Container(Root, UiFlow::Horizontal, 0.f, 8.f);

		const int ConnectionCard = ColumnCard(Content, LowerRow, 1.f);
		UiCardHeading(Content, ConnectionCard, L"CONNECTION");
		const int ConnectRow = Row(Content, ConnectionCard);
		Content.Button(ConnectRow, UiIcon::Play, L"Connect", [] { Status(L"CONNECTION · CONNECTING"); });
		Content.Button(ConnectRow, UiIcon::Stop, L"Disconnect", [] { Status(L"CONNECTION · DISCONNECTED"); });
		const int SessionRow = Row(Content, ConnectionCard);
		Content.Button(SessionRow, UiIcon::Close, L"Leave environment", [] { Status(L"CONNECTION · LEFT ENVIRONMENT"); });
		Content.Button(SessionRow, UiIcon::Plus, L"Create environment", [] { Status(L"CONNECTION · CREATING"); });
		Note(Content, ConnectionCard, L"Connect uses the target above. Disconnecting keeps the environment open unless you leave it separately.");

		const int PolicyCard = ColumnCard(Content, LowerRow, 1.f);
		UiCardHeading(Content, PolicyCard, L"ACCESS POLICY");
		ScopeChip(Content, PolicyCard, L"ADMIN PROTECTIONS", UiColorRole::Muted);
		UiSwitchRow(Content, PolicyCard, L"Require SSO", [] { return State.RequireSso; }, [](bool On) { State.RequireSso = On; });
		UiSwitchRow(Content, PolicyCard, L"Disconnect on idle", [] { return State.IdleDisconnect; }, [](bool On) { State.IdleDisconnect = On; });
		UiSwitchRow(Content, PolicyCard, L"Block duplicate device", [] { return State.BlockDuplicate; }, [](bool On) { State.BlockDuplicate = On; });
		Note(Content, PolicyCard, L"Require SSO protects a shared environment; the other rows are local client policy.");

		const int PresetCard = ColumnCard(Content, LowerRow, 1.f);
		UiCardHeading(Content, PresetCard, L"ON-OPEN PRESET");
		ScopeChip(Content, PresetCard, L"CLIENT");
		UiSwitchRow(Content, PresetCard, L"Apply on open", [] { return State.ArmPreset; }, [](bool On) { State.ArmPreset = On; });
		Content.Slider(PresetCard, L"Steps", 1.0, 8.0, 4.0, [](double) {});
		Content.Slider(PresetCard, L"Changes per step", 100.0, 5000.0, 5000.0, [](double) {});
		const int PresetRow = Row(Content, PresetCard);
		Content.Button(PresetRow, UiIcon::Warning, L"Apply now", [] { Status(L"PRESET · APPLIED"); });
		Content.Button(PresetRow, UiIcon::Stop, L"Reset", [] { Status(L"PRESET · RESET"); });
		Note(Content, PresetCard, L"Apply now reconnects: the first step and profile are already on the wire.");
	}

	// ------------------------------------------------------------------ security page

	void BuildSecurity(PanelContent& Content)
	{
		const int Root = PageHeader(Content, L"workspace and client protections plus performance patches; the role tag says which side is covered");

		const int StatusCard = UiCard(Content, Root);
		Security.Status = Content.Text(StatusCard, L"22 checks applied · 0 failed · 49 methods covered", 13.f);
		Note(Content, StatusCard, L"Tags: [workspace] protects a shared workspace, [client] protects this device, "
			L"[workspace+client] covers both, [local perf] only changes rendering cost.");
		const int AllRow = Row(Content, StatusCard);
		Content.Button(AllRow, UiIcon::Check, L"All checks on", [&Content]
		{
			for (bool& Check : Security.Checks)
				Check = true;
			Content.Node(Security.Status).Text = L"all checks enabled";
		});
		Content.Button(AllRow, UiIcon::Close, L"All checks off", [&Content]
		{
			for (bool& Check : Security.Checks)
				Check = false;
			Content.Node(Security.Status).Text = L"all checks disabled";
		});

		static const wchar_t* const CheckNames[] =
		{
			L"[workspace] Require MFA for admins",
			L"[workspace] Reject unsigned clients",
			L"[workspace] Verify audit ownership",
			L"[workspace+client] Guard permission grants",
			L"[client] Sanitize message markdown",
			L"[client] Clamp notification rate",
			L"[client] Validate network calls",
			L"[client] Limit import size",
			L"[workspace] Rate-limit API tokens",
			L"[local perf] Skip off-screen panels",
			L"[local perf] Throttle live counters",
			L"[local perf] Cache theme assets"
		};

		const int ListCard = UiCard(Content, Root);
		for (int Index = 0; Index < 12; Index++)
		{
			UiSwitchRow(Content, ListCard, CheckNames[Index],
				[Index] { return Security.Checks[Index]; },
				[&Content, Index](bool On)
				{
					Security.Checks[Index] = On;
					wchar_t Text[96];
					swprintf_s(Text, L"%s · %s", CheckNames[Index], On ? L"on" : L"off");
					Content.Node(Security.Status).Text = Text;
				});
		}
	}

	// ------------------------------------------------------------------ settings page

	void BuildSettings(PanelContent& Content)
	{
		const int Root = PageHeader(Content, L"shortcuts, profile, diagnostics, command finder and app lifecycle");

		const int KeyCard = UiCard(Content, Root);
		UiCardHeading(Content, KeyCard, L"SHORTCUTS");
		SettingsPanel.Keys.Items =
		{
			L"Command palette / CTRL+K",
			L"Open settings   / CTRL+,",
			L"Toggle theme    / CTRL+T",
			L"Focus search    / /",
			L"New panel       / CTRL+N",
			L"Reload data     / F5",
			L"Toggle debug    / F1",
			L"Close window    / CTRL+W"
		};
		UiSearchList(Content, KeyCard, SettingsPanel.Keys, L"search commands, ids or current keys", 220.f);
		const int KeyRow = Row(Content, KeyCard);
		Content.Button(KeyRow, UiIcon::Settings, L"Set key", [] { Status(L"SHORTCUTS · PRESS A KEY"); });
		Content.Button(KeyRow, UiIcon::Trash, L"Clear", [] { Status(L"SHORTCUTS · BIND CLEARED"); });
		Content.Button(KeyRow, UiIcon::Close, L"Cancel", [] { Status(L"SHORTCUTS · CAPTURE CANCELLED"); });
		SettingsPanel.Status = Content.Text(KeyCard, L"", 12.f);
		Note(Content, KeyCard, L"Shortcuts apply immediately (same config as the settings section). Esc cancels a capture.");

		const int LowerRow = Content.Container(Root, UiFlow::Horizontal, 0.f, 8.f);

		const int LifeCard = ColumnCard(Content, LowerRow, 1.f);
		UiCardHeading(Content, LifeCard, L"APP LIFECYCLE");
		const int LifeRow = Row(Content, LifeCard);
		Content.Button(LifeRow, UiIcon::Close, L"Reset workspace", [] { Status(L"WORKSPACE · RESET"); });
		Content.Button(LifeRow, UiIcon::Refresh, L"Refresh data", [] { Status(L"DATA · REFRESHED"); });
		const int LifeRow2 = Row(Content, LifeCard);
		Content.Button(LifeRow2, UiIcon::Stop, L"Stop all jobs", [] { Status(L"JOBS · STOPPED"); });
		Content.Button(LifeRow2, UiIcon::Info, L"Copy diagnostics", [] { Status(L"DIAGNOSTICS · COPIED"); });
		Note(Content, LifeCard, L"Reset workspace clears local preview state; Stop all jobs cancels every background "
			L"import, sync and report.");

		const int StyleCard = ColumnCard(Content, LowerRow, 1.f);
		UiCardHeading(Content, StyleCard, L"PALETTE");
		const std::vector<UiTheme>& Themes = UiThemes();
		for (size_t Index = 0; Index < Themes.size(); Index += 2)
		{
			const int StyleRow = Row(Content, StyleCard);
			for (size_t Column = 0; Column < 2 && Index + Column < Themes.size(); Column++)
			{
				const size_t Style = Index + Column;
				const int Button = Content.Button(StyleRow, Themes[Style].Name,
					[Style] { Ui.SetTheme(static_cast<int>(Style)); });
				Content.Node(Button).Style.Width = UiSize::Fill;
			}
		}
		Note(Content, StyleCard, L"Clicking a palette restyles the shell and every custom-painted card live.");

		const int InfoCard = UiCard(Content, Root);
		UiCardHeading(Content, InfoCard, L"DIAGNOSTICS");
		const int InfoText = Content.Text(InfoCard,
			L"workspace atlas  ·  region us-east-1  ·  production\n"
			L"window 1000x620  ·  scale 1.00  ·  search indexed\n"
			L"last refresh: 414 runs / 296 flags / 204 services", 11.f);
		Content.Node(InfoText).Style.Wrap = true;
		Content.Node(InfoText).Style.TextColor = UiPaint::RolePaint(UiColorRole::Muted);
		const int InfoRow = Row(Content, InfoCard);
		Content.Button(InfoRow, UiIcon::Info, L"Open layer inspector", [] { Status(L"INSPECTOR · LAYERS"); });
		Content.Button(InfoRow, UiIcon::Refresh, L"Rebuild panels", [] { Status(L"PANELS · REBUILT"); });
	}

	// ------------------------------------------------------------------ scratch and host glue

	void BuildPalette(PanelContent& Content)
	{
		static CommandPalette PopupPalette;
		static CommandPalette InlinePalette;

		const int Root = PageHeader(Content,
			L"A/B: popup palette versus inline list. Both share the same command/argument model.");
		const int Top = Content.Container(Root, UiFlow::Horizontal, 0.f, 8.f);

		// Status lines sit under the fields (the signature tooltip uses the space above them); the
		// callbacks read the ids at submit time, after the nodes exist.
		static int AStatus = -1;
		static int BStatus = -1;

		const int Left = ColumnCard(Content, Top, 1.f);
		UiCardHeading(Content, Left, L"A · POPUP PALETTE");
		PopupPalette.Build(Content, Left, PaletteItems(),
			[Panel = &Content](const std::wstring& Value) { Panel->Node(AStatus).Text = L"submitted: " + Value; });
		AStatus = Content.Text(Left, L"", 10.f);
		Content.Node(AStatus).Style.TextColor = UiPaint::RolePaint(UiColorRole::Muted);
		Note(Content, Left,
			L"Click the field to list every command; typing filters by prefix. Once a command is "
			L"recognised, the tooltip above the field shows its arguments and types with the current one "
			L"highlighted, and the popup offers that argument's values. Up/Down select, Tab/Enter accept, "
			L"Escape closes, Enter submits.");

		const int Right = ColumnCard(Content, Top, 1.f);
		UiCardHeading(Content, Right, L"B · INLINE LIST");
		InlinePalette.Build(Content, Right, PaletteItems(),
			[Panel = &Content](const std::wstring& Value) { Panel->Node(BStatus).Text = L"submitted: " + Value; },
			L"type a command...", CommandPaletteMode::Inline);
		BStatus = Content.Text(Right, L"", 10.f);
		Content.Node(BStatus).Style.TextColor = UiPaint::RolePaint(UiColorRole::Muted);
		Note(Content, Right,
			L"Control variant: the same completions stay in a list under the field; the signature "
			L"tooltip is identical.");
	}

	void BuildScratch(PanelContent& Content)
	{
		const int Root = Content.Init(UiFlow::Vertical, 14.f, 8.f);
		Content.Text(Root, L"New panel", 16.f);
		Content.Paragraph(Root, L"Panels opened with + use SetDefaultPanelBuild.", 13.f);
	}

	void LogToDebugger(log_level Level, const char* Message)
	{
		static const char* const Labels[] = { "debug", "info", "warning", "error" };
		char Line[1200];
		snprintf(Line, sizeof(Line), "[demo %s] %s\n", Labels[static_cast<int>(Level)], Message);
		OutputDebugStringA(Line);
	}

	vec2 ClientPoint(LPARAM LParam)
	{
		return vec2(GET_X_LPARAM(LParam), GET_Y_LPARAM(LParam));
	}

	void SizeToClient(HWND Window)
	{
		if (ActiveMode != HostMode::Overlay)
			return;

		RECT Client{};
		if (!GetClientRect(Window, &Client))
			return;

		const UINT Width = static_cast<UINT>(Client.right - Client.left);
		const UINT Height = static_cast<UINT>(Client.bottom - Client.top);

		Ui.SetExternalSize(static_cast<float>(Width), static_cast<float>(Height));
	}

	LRESULT CALLBACK WindowProc(HWND Window, UINT Message, WPARAM WParam, LPARAM LParam)
	{
		switch (Message)
		{
		case WM_NCCALCSIZE:
			if (WParam)
			{
				if (IsZoomed(Window))
				{
					const UINT Dpi = GetDpiForWindow(Window);
					const int Frame = GetSystemMetricsForDpi(SM_CXFRAME, Dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, Dpi);
					NCCALCSIZE_PARAMS* Params = reinterpret_cast<NCCALCSIZE_PARAMS*>(LParam);
					Params->rgrc[0].left += Frame;
					Params->rgrc[0].top += Frame;
					Params->rgrc[0].right -= Frame;
					Params->rgrc[0].bottom -= Frame;
				}
				return 0;
			}
			break;

		case WM_NCHITTEST:
		{
			POINT Point{ GET_X_LPARAM(LParam), GET_Y_LPARAM(LParam) };
			ScreenToClient(Window, &Point);
			return Ui.HitTest(vec2(static_cast<float>(Point.x), static_cast<float>(Point.y)));
		}

		case WM_SETCURSOR:
			if (LOWORD(LParam) == HTCLIENT)
			{
				SetCursor(LoadCursorW(nullptr, Ui.CursorName()));
				return TRUE;
			}
			break;

		case WM_MOUSEMOVE:
			if (!MouseTracked)
			{
				TRACKMOUSEEVENT Track{ sizeof(Track), TME_LEAVE, Window, 0 };
				TrackMouseEvent(&Track);
				MouseTracked = true;
			}
			Ui.OnMouseMove(ClientPoint(LParam));
			return 0;

		case WM_MOUSELEAVE:
			MouseTracked = false;
			Ui.OnMouseLeave();
			return 0;

		case WM_LBUTTONDOWN:
			SetCapture(Window);
			Ui.OnMouseDown(ClientPoint(LParam));
			return 0;

		case WM_LBUTTONUP:
			Ui.OnMouseUp(ClientPoint(LParam));
			ReleaseCapture();
			return 0;

		case WM_RBUTTONDOWN:
			Ui.OnRightMouseDown(ClientPoint(LParam));
			return 0;

		case WM_MOUSEWHEEL:
		{
			POINT Point{ GET_X_LPARAM(LParam), GET_Y_LPARAM(LParam) };
			ScreenToClient(Window, &Point);
			Ui.OnMouseWheel(GET_WHEEL_DELTA_WPARAM(WParam) / static_cast<float>(WHEEL_DELTA), vec2(Point));
			return 0;
		}

		case WM_CHAR:
			Ui.OnChar(static_cast<wchar_t>(WParam));
			return 0;

		case WM_KEYDOWN:
			// Escape belongs to the focused field/popup. Closing the host stays on the overlay hide
			// button or the window controls, so dismissing a palette never kills the app.
			Ui.OnKeyDown(static_cast<int>(WParam));
			return 0;

		case WM_CAPTURECHANGED:
			if (reinterpret_cast<HWND>(LParam) != Window)
				Ui.OnCaptureLost();
			return 0;

		case WM_GETMINMAXINFO:
		{
			const UINT Dpi = GetDpiForWindow(Window);
			MINMAXINFO* Info = reinterpret_cast<MINMAXINFO*>(LParam);
			Info->ptMinTrackSize.x = MulDiv(640, Dpi, USER_DEFAULT_SCREEN_DPI);
			Info->ptMinTrackSize.y = MulDiv(420, Dpi, USER_DEFAULT_SCREEN_DPI);
			return 0;
		}

		case WM_DPICHANGED:
		{
			const RECT* Suggested = reinterpret_cast<const RECT*>(LParam);
			SetWindowPos(Window, nullptr, Suggested->left, Suggested->top, Suggested->right - Suggested->left,
				Suggested->bottom - Suggested->top, SWP_NOZORDER | SWP_NOACTIVATE);
			return 0;
		}

		case WM_ENTERSIZEMOVE:
			SetTimer(Window, SizeMoveTimer, USER_TIMER_MINIMUM, nullptr);
			return 0;

		case WM_EXITSIZEMOVE:
			KillTimer(Window, SizeMoveTimer);
			return 0;

		case WM_TIMER:
			if (WParam == SizeMoveTimer)
			{
				SizeToClient(Window);
				Ui.Frame();
				return 0;
			}
			break;

		case WM_SIZE:
			SizeToClient(Window);
			return 0;

		case WM_PAINT:
		{
			PAINTSTRUCT Paint{};
			BeginPaint(Window, &Paint);
			EndPaint(Window, &Paint);
			return 0;
		}

		case WM_ERASEBKGND:
			return 1;

		case WM_DESTROY:
			PostQuitMessage(0);
			return 0;
		}

		return DefWindowProcW(Window, Message, WParam, LParam);
	}

	// Overlay only: pointer input outside the UI must reach the windows underneath. Captured drags
	// keep the window solid so a drag that leaves the panel still ends here.
	void UpdateClickThrough()
	{
		POINT Cursor{};
		GetCursorPos(&Cursor);
		ScreenToClient(MainWindow, &Cursor);

		const bool Solid = GetCapture() == MainWindow ||
			Ui.IsOverSurface(vec2(static_cast<float>(Cursor.x), static_cast<float>(Cursor.y)));
		const LONG_PTR ExStyle = GetWindowLongPtrW(MainWindow, GWL_EXSTYLE);
		const LONG_PTR Wanted = Solid ? (ExStyle & ~static_cast<LONG_PTR>(WS_EX_TRANSPARENT))
			: (ExStyle | WS_EX_TRANSPARENT);

		if (Wanted != ExStyle)
			SetWindowLongPtrW(MainWindow, GWL_EXSTYLE, Wanted);
	}

	bool RenderFrame()
	{
		if (!IsWindow(MainWindow))
			return false;

		if (PendingPage >= 0 && Ui.IsReady())
		{
			Ui.ActivatePanel(PageTitles[PendingPage]);
			PendingPage = -1;
		}

		if (ActiveMode == HostMode::Overlay)
			SizeToClient(MainWindow);

		Ui.Frame();

		if (ActiveMode == HostMode::Overlay)
			UpdateClickThrough();

		DwmFlush();
		return true;
	}
}

int WINAPI wWinMain(HINSTANCE Instance, HINSTANCE, PWSTR CommandLine, int ShowCommand)
{
	SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

	if (CommandLine && *CommandLine)
	{
		const wchar_t* Value = wcsstr(CommandLine, L"--style=");
		if (Value)
			InitialStyle = _wtoi(Value + 8);

		const wchar_t* Page = wcsstr(CommandLine, L"--page=");
		if (Page)
			InitialPage = std::clamp(_wtoi(Page + 7), 0, 10);

		if (wcsstr(CommandLine, L"--mode=window") || wcsstr(CommandLine, L"--window"))
			ActiveMode = HostMode::Window;
		else if (wcsstr(CommandLine, L"--mode=overlay") || wcsstr(CommandLine, L"--overlay"))
			ActiveMode = HostMode::Overlay;
	}

	renderer::set_log_handler(LogToDebugger);

	WNDCLASSEXW WindowClass{};
	WindowClass.cbSize = sizeof(WindowClass);
	WindowClass.lpfnWndProc = WindowProc;
	WindowClass.hInstance = Instance;
	WindowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
	WindowClass.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
	WindowClass.lpszClassName = L"PanelUIDemo";
	RegisterClassExW(&WindowClass);

	const UINT Dpi = GetDpiForSystem();
	const float StartScale = static_cast<float>(Dpi) / USER_DEFAULT_SCREEN_DPI;

	// Overlay: a transparent, topmost window over the whole monitor; the floating group starts
	// centred and can be dragged anywhere on it. Window: a custom-chrome app window.
	const int GroupWidth = MulDiv(1000, Dpi, USER_DEFAULT_SCREEN_DPI);
	const int GroupHeight = MulDiv(620, Dpi, USER_DEFAULT_SCREEN_DPI);

	MONITORINFO Monitor{};
	Monitor.cbSize = sizeof(Monitor);
	GetMonitorInfoW(MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY), &Monitor);

	RECT Frame = Monitor.rcMonitor;
	if (ActiveMode == HostMode::Window)
	{
		const int Width = MulDiv(1280, Dpi, USER_DEFAULT_SCREEN_DPI);
		const int Height = MulDiv(800, Dpi, USER_DEFAULT_SCREEN_DPI);
		const RECT& Work = Monitor.rcWork;
		Frame.left = Work.left + ((Work.right - Work.left) - Width) / 2;
		Frame.top = Work.top + ((Work.bottom - Work.top) - Height) / 2;
		Frame.right = Frame.left + Width;
		Frame.bottom = Frame.top + Height;
	}

	// Overlay pixels outside the UI are fully transparent (premultiplied DirectComposition surface);
	// WS_EX_LAYERED lets the host switch WS_EX_TRANSPARENT so those pixels are click-through too.
	const DWORD Style = ActiveMode == HostMode::Overlay
		? WS_POPUP
		: (WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU);
	const DWORD ExStyle = WS_EX_NOREDIRECTIONBITMAP | (ActiveMode == HostMode::Overlay
		? WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_LAYERED
		: WS_EX_APPWINDOW);

	MainWindow = CreateWindowExW(ExStyle, WindowClass.lpszClassName, L"PanelUI - workspace demo",
		Style, Frame.left, Frame.top, Frame.right - Frame.left, Frame.bottom - Frame.top,
		nullptr, nullptr, Instance, nullptr);
	if (!MainWindow)
		return 1;

	if (ActiveMode == HostMode::Overlay)
		SetLayeredWindowAttributes(MainWindow, 0, 255, LWA_ALPHA);

	RECT Client{};
	GetClientRect(MainWindow, &Client);
	const float ClientWidth = static_cast<float>(Client.right - Client.left);
	const float ClientHeight = static_cast<float>(Client.bottom - Client.top);
	const float GroupLeft = std::round((ClientWidth - static_cast<float>(GroupWidth)) * 0.5f);
	const float GroupTop = std::round((ClientHeight - static_cast<float>(GroupHeight)) * 0.5f);

	std::vector<UiPanelInit> Layout(11);
	Layout[0].Title = PageTitles[0];
	Layout[0].Floating = ActiveMode == HostMode::Overlay;
	Layout[0].Zone = DockZone::Center;
	Layout[0].FloatBounds = rect(GroupLeft, GroupTop, GroupLeft + static_cast<float>(GroupWidth),
		GroupTop + static_cast<float>(GroupHeight));
	Layout[0].Build = BuildOverview;

	const std::function<void(PanelContent&)> Builders[] =
	{
		BuildOverview, BuildTeam, BuildDeploy, BuildFlags, BuildRuntime,
		BuildMonitor, BuildMessages, BuildNetwork, BuildSecurity, BuildSettings, BuildPalette
	};

	for (size_t Index = 1; Index < Layout.size(); Index++)
	{
		Layout[Index].Title = PageTitles[Index];
		Layout[Index].Zone = DockZone::Center;
		Layout[Index].RelativeTo = 0;
		Layout[Index].Activate = false;
		Layout[Index].Build = Builders[Index];
	}

	Ui.SetTitle(L"ATLAS");
	Ui.SetStartupLayout(Layout);
	Ui.SetDefaultPanelBuild(BuildScratch);

	if (ActiveMode == HostMode::Overlay)
	{
		SizeToClient(MainWindow);
		Ui.SetSearchEnabled(true);
		Ui.SetStatusText(L"ONLINE · 4 MEMBERS");
		Ui.SetFooterHint(L"[ESC] dismiss   [INSERT] menu   [Ctrl+K] search");
		Ui.SetOverlayCloseHandler([] { if (MainWindow) DestroyWindow(MainWindow); });
		Ui.InitializeExternal(MainWindow, StartScale, true);
	}
	else
	{
		Ui.Initialize(MainWindow);
	}

	if (InitialStyle >= 0)
		Ui.SetTheme(InitialStyle);

	PendingPage = InitialPage;
	ShowWindow(MainWindow, ShowCommand);

	return app::run(MainWindow, RenderFrame);
}
