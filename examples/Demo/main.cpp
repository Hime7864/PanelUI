// PanelUI demo: a borderless, DPI-aware window hosting the dock shell with a few widget panels.
// Implements the host-window contract from README.md ("Host window contract").

#include "panelui.h"

#include <dwmapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <string>
#include <vector>

#pragma comment(lib, "dwmapi.lib")

namespace
{
	constexpr UINT_PTR SizeMoveTimer = 1;

	UiShell Ui;
	HWND MainWindow = nullptr;
	bool MouseTracked = false;

	vec2 ClientPoint(LPARAM LParam)
	{
		return vec2(GET_X_LPARAM(LParam), GET_Y_LPARAM(LParam));
	}

	void LogToDebugger(log_level Level, const char* Message)
	{
		static const char* const Labels[] = { "debug", "info", "warning", "error" };
		char Line[1200];
		snprintf(Line, sizeof(Line), "[demo %s] %s\n", Labels[static_cast<int>(Level)], Message);
		OutputDebugStringA(Line);
	}

	// A 256x256 RGBA gradient, created once the renderer exists (panel Build callbacks run in Frame).
	texture_id GradientTexture()
	{
		static texture_id Texture = 0;
		if (Texture)
			return Texture;

		constexpr uint32_t Size = 256;
		std::vector<uint32_t> Pixels(Size * Size);
		for (uint32_t Y = 0; Y < Size; Y++)
		{
			for (uint32_t X = 0; X < Size; X++)
			{
				const color Value = color::hsv(360.f * X / Size, 0.75f, 1.f - 0.6f * Y / Size);
				const uint32_t R = static_cast<uint32_t>(Value.r * 255.f + 0.5f);
				const uint32_t G = static_cast<uint32_t>(Value.g * 255.f + 0.5f);
				const uint32_t B = static_cast<uint32_t>(Value.b * 255.f + 0.5f);
				Pixels[Y * Size + X] = 0xFF000000u | (B << 16) | (G << 8) | R;
			}
		}

		Texture = resources::import_texture(L"demo.gradient", Size, Size, Pixels.data(), Size * 4);
		return Texture;
	}

	void BuildWelcome(PanelContent& Content)
	{
		const int Root = Content.Init(UiFlow::Vertical, 16.f, 10.f);
		Content.Node(Root).Style.Scroll = true;

		Content.Text(Root, L"PanelUI demo", 22.f);
		Content.Paragraph(Root,
			L"Drag tabs to re-dock them, drag the dividers to resize, and use + to open new panels. "
			L"Press F1 (or the Rects button) for the layout debug overlay.", 13.f);
		Content.Separator(Root);

		const int Row = Content.Container(Root, UiFlow::Horizontal, 0.f, 8.f);
		const int Status = Content.Text(Root, L"No button pressed yet.", 13.f);
		Content.Button(Row, UiIcon::Play, L"Primary action", [&Content, Status] { Content.Node(Status).Text = L"Primary action pressed."; });
		Content.Button(Row, UiIcon::Refresh, L"Secondary", [&Content, Status] { Content.Node(Status).Text = L"Secondary pressed."; });

		Content.Separator(Root);
		Content.Text(Root, L"Typography", 15.f);
		Content.Text(Root, L"Em dash \u2014 en dash \u2013 ellipsis \u2026 bullets \u2022 \u00A9 \u00AE \u2122", 13.f);
		Content.Text(Root, L"Accents: na\u00EFve caf\u00E9 \u00FCber \u00E5ngstr\u00F6m \u0141\u00F3d\u017A", 13.f);
		Content.Text(Root, L"Greek \u03B1\u03B2\u03B3\u03B4  Cyrillic \u0416\u0443\u0440\u043D\u0430\u043B", 13.f);
	}

	void BuildControls(PanelContent& Content)
	{
		const int Root = Content.Init(UiFlow::Vertical, 14.f, 8.f);
		Content.Node(Root).Style.Scroll = true;

		const int Progress = Content.Progress(Root, L"Progress", 0.35);
		Content.Slider(Root, L"Value", 0.0, 1.0, 0.35, [&Content, Progress](double Value) { Content.SetValue(Progress, Value); });
		Content.Slider(Root, L"Stepped", 0.0, 100.0, 40.0, [](double) {}, 5.0);
		Content.Separator(Root);

		const int Extra = Content.Text(Root, L"This line is toggled by the checkbox.", 13.f);
		Content.Checkbox(Root, L"Show extra line", true, [&Content, Extra](bool On) { Content.SetVisible(Extra, On); });

		const int Danger = Content.Button(Root, L"Guarded button", [] {});
		Content.Toggle(Root, L"Enable guarded button", false, [&Content, Danger](bool On) { Content.SetEnabled(Danger, On); });
		Content.SetEnabled(Danger, false);
		Content.Separator(Root);

		Content.Text(Root, L"Quality", 13.f);
		Content.RadioGroup(Root, { L"Low", L"Medium", L"High" }, 1, [](int) {});
		Content.Dropdown(Root, { L"Segoe UI", L"Consolas", L"Arial", L"Tahoma" }, 0, [](int) {});

		const int Echo = Content.Text(Root, L"Type and press Enter.", 13.f);
		Content.Input(Root, L"", [&Content, Echo](const std::wstring& Value) { Content.Node(Echo).Text = L"You entered: " + Value; }, L"Search\u2026");
	}

	void BuildLists(PanelContent& Content)
	{
		const int Root = Content.Init(UiFlow::Vertical, 14.f, 8.f);
		Content.Node(Root).Style.Scroll = true;

		std::vector<std::wstring> Items;
		for (int Index = 1; Index <= 40; Index++)
			Items.push_back(L"Item " + std::to_wstring(Index));

		const int Picked = Content.Text(Root, L"Selected: Item 1", 13.f);
		Content.ListBox(Root, Items, 0, [&Content, Picked](int Index) { Content.Node(Picked).Text = L"Selected: Item " + std::to_wstring(Index + 1); }, 180.f);

		const int Details = Content.Collapsible(Root, L"Details", true);
		Content.Text(Details, L"Collapsible sections hold any widgets.", 13.f);
		Content.Checkbox(Details, L"Nested option", false, [](bool) {});

		const int More = Content.Collapsible(Root, L"More (collapsed)", false);
		Content.Text(More, L"Hidden until expanded.", 13.f);
	}

	void BuildImage(PanelContent& Content)
	{
		const int Root = Content.Init(UiFlow::Vertical, 14.f, 8.f);
		const texture_id Gradient = GradientTexture();

		Content.Text(Root, L"Texture generated at runtime", 13.f);
		Content.Image(Root, Gradient, 256.f, 256.f);

		Content.Text(Root, L"Contain (letterboxed)", 13.f);
		Content.Image(Root, Gradient, 220.f, 64.f, UiImageFit::Contain);

		Content.Text(Root, L"Cover (clipped)", 13.f);
		Content.Image(Root, Gradient, 220.f, 64.f, UiImageFit::Cover);

		Content.Text(Root, L"Stretch", 13.f);
		Content.Image(Root, Gradient, 220.f, 64.f, UiImageFit::Stretch);
	}

	void BuildIcons(PanelContent& Content)
	{
		const int Root = Content.Init(UiFlow::Vertical, 14.f, 6.f);
		Content.Node(Root).Style.Scroll = true;
		Content.Text(Root, L"Built-in icons", 15.f);

		for (int Index = static_cast<int>(UiIcon::Close); Index < static_cast<int>(UiIcon::Count); Index++)
		{
			const UiIcon Glyph = static_cast<UiIcon>(Index);
			const int Row = Content.Container(Root, UiFlow::Horizontal, 0.f, 10.f);
			Content.Node(Content.Icon(Row, Glyph, 18.f)).Style.Width = UiSize::Fixed;
			Content.Text(Row, UiIconName(Glyph), 13.f);
		}
	}

	void BuildStyles(PanelContent& Content)
	{
		const int Root = Content.Init(UiFlow::Vertical, 16.f, 10.f);
		Content.Node(Root).Style.Scroll = true;

		Content.Text(Root, L"Menu styles", 22.f);
		Content.Paragraph(Root,
			L"A small gallery of palettes for the dock shell. Clicking a style applies it to the "
			L"whole playground immediately; the same palettes appear in the gear menu of the in-game overlay.",
			13.f);
		Content.Separator(Root);

		const std::vector<UiTheme>& Themes = UiThemes();
		for (size_t Index = 0; Index < Themes.size(); Index += 2)
		{
			const int Row = Content.Container(Root, UiFlow::Horizontal, 0.f, 8.f);
			for (size_t Column = 0; Column < 2 && Index + Column < Themes.size(); Column++)
			{
				const size_t Style = Index + Column;
				Content.Node(Content.Button(Row, Themes[Style].Name,
					[Style] { Ui.SetTheme(static_cast<int>(Style)); })).Style.Width = UiSize::Fill;
			}
		}

		Content.Separator(Root);
		Content.Paragraph(Root,
			L"Current palette names: Dark, Graphite, Midnight, Cyber, Light, Arctic, Sand, Lavender, "
			L"Amber Ops, Neon Grid, Terminal, Porcelain, Vapor.", 12.f);
	}

	int g_initialLayout = 0;

	int LabCard(PanelContent& Content, int Parent, float Grow = 1.f, float FixedWidth = -1.f)
	{
		UiStyle Style;
		Style.Padding = 12.f;
		Style.Gap = 7.f;
		Style.Radius = 9.f;
		Style.Background = UiPaint::RolePaint(UiColorRole::Panel);
		Style.Border = UiPaint::RolePaint(UiColorRole::Border);
		Style.BorderThickness = 1.f;
		Style.Grow = Grow;
		if (FixedWidth > 0.f)
		{
			Style.Width = UiSize::Fixed;
			Style.WidthValue = FixedWidth;
		}
		else
		{
			Style.Width = UiSize::Fill;
		}
		return Content.Add(UiNodeKind::Container, Parent, Style, L"");
	}

	int LabStat(PanelContent& Content, int Parent, const wchar_t* Label, const wchar_t* Value, UiIcon Glyph)
	{
		const int Card = LabCard(Content, Parent);
		const int Head = Content.Container(Card, UiFlow::Horizontal, 0.f, 8.f);
		Content.Node(Content.Icon(Head, Glyph, 18.f)).Style.Width = UiSize::Fixed;
		Content.Node(Content.Text(Head, Label, 11.f)).Style.TextColor = UiPaint::RolePaint(UiColorRole::Muted);
		Content.Text(Card, Value, 24.f);
		return Card;
	}

	void BuildLayoutLab(PanelContent& Content)
	{
		const int Root = Content.Init(UiFlow::Vertical, 16.f, 10.f);
		Content.Node(Root).Style.Scroll = true;

		Content.Text(Root, L"Layout lab", 22.f);
		Content.Paragraph(Root,
			L"Three ways to arrange the same command surface. The palette stays whatever the Styles tab "
			L"selected; these are about hierarchy and glanceability, not colour.", 13.f);

		const int SwitchRow = Content.Container(Root, UiFlow::Horizontal, 0.f, 8.f);
		const int Deck = Content.Container(Root, UiFlow::Vertical, 0.f, 10.f);
		const int Detail = Content.Container(Root, UiFlow::Vertical, 0.f, 10.f);
		const int Grid = Content.Container(Root, UiFlow::Vertical, 0.f, 10.f);
		Content.SetVisible(Detail, false);
		Content.SetVisible(Grid, false);

		auto Show = [&Content, Deck, Detail, Grid](int Which)
		{
			Content.SetVisible(Deck, Which == 0);
			Content.SetVisible(Detail, Which == 1);
			Content.SetVisible(Grid, Which == 2);
		};
		Content.Button(SwitchRow, UiIcon::Grid, L"Command deck", [Show] { Show(0); });
		Content.Button(SwitchRow, UiIcon::List, L"Master / detail", [Show] { Show(1); });
		Content.Button(SwitchRow, UiIcon::Star, L"Card grid", [Show] { Show(2); });
		Show(g_initialLayout);

		// ---- A. Command deck: hero, narrow nav rail, stat tiles, quick actions, activity feed.
		{
			const int Hero = Content.Container(Deck, UiFlow::Horizontal, 16.f, 16.f);
			UiNode& HeroStyle = Content.Node(Hero);
			HeroStyle.Style.Background = UiPaint::RolePaint(UiColorRole::Header);
			HeroStyle.Style.Border = UiPaint::RolePaint(UiColorRole::Border);
			HeroStyle.Style.BorderThickness = 1.f;
			HeroStyle.Style.Radius = 10.f;

			const int Identity = LabCard(Content, Hero, 1.4f);
			Content.Node(Identity).Style.Background = UiPaint::RolePaint(UiColorRole::Panel);
			Content.Text(Identity, L"COMMAND DECK", 24.f);
			Content.Text(Identity, L"Risk of Rain 2  /  session 01  /  host", 12.f);
			const int Pills = Content.Container(Identity, UiFlow::Horizontal, 0.f, 6.f);
			Content.Button(Pills, UiIcon::Check, L"HOST", [] {});
			Content.Button(Pills, UiIcon::Star, L"GOD", [] {});
			Content.Button(Pills, UiIcon::Warning, L"3 threats", [] {});

			const int Summary = LabCard(Content, Hero, 1.f);
			Content.Text(Summary, L"$ 4,255", 26.f);
			Content.Text(Summary, L"lunar 12   items 34   stage 4", 12.f);
			Content.Progress(Summary, L"Survivor health", 0.72);

			const int Body = Content.Container(Deck, UiFlow::Horizontal, 0.f, 10.f);
			const int Rail = LabCard(Content, Body, 0.f, 154.f);
			Content.Text(Rail, L"NAVIGATE", 10.f);
			Content.Button(Rail, UiIcon::Info, L"Overview", [] {});
			Content.Button(Rail, UiIcon::List, L"Players", [] {});
			Content.Button(Rail, UiIcon::Search, L"Spawn", [] {});
			Content.Button(Rail, UiIcon::Grid, L"World", [] {});
			Content.Button(Rail, UiIcon::Settings, L"Config", [] {});

			const int Main = LabCard(Content, Body, 1.f);
			const int Stats = Content.Container(Main, UiFlow::Horizontal, 0.f, 8.f);
			LabStat(Content, Stats, L"GOLD", L"4,255", UiIcon::Star);
			LabStat(Content, Stats, L"LUNAR", L"12", UiIcon::Star);
			LabStat(Content, Stats, L"ITEMS", L"34", UiIcon::Grid);

			Content.Text(Main, L"QUICK ACTIONS", 10.f);
			const int Actions = Content.Container(Main, UiFlow::Horizontal, 0.f, 8.f);
			Content.Button(Actions, UiIcon::Play, L"Start run", [] {});
			Content.Button(Actions, UiIcon::Plus, L"Spawn 100", [] {});
			Content.Button(Actions, UiIcon::Refresh, L"Refresh", [] {});
			Content.Button(Actions, UiIcon::Warning, L"Kill all", [] {});

			Content.Text(Main, L"RECENT ACTIVITY", 10.f);
			Content.ListBox(Main, { L"JESUS joined the lobby", L"teleporter charged 73%",
				L"item pickup: Dio's Best Friend", L"host changed rulebook" }, 0, [](int) {}, 108.f);
		}

		// ---- B. Master / detail: roster list + selected player's full card.
		{
			const int Body = Content.Container(Detail, UiFlow::Horizontal, 0.f, 10.f);
			const int List = LabCard(Content, Body, 0.f, 250.f);
			Content.Text(List, L"ROSTER", 10.f);
			const int Picked = Content.Text(List, L"JESUS  /  alive", 15.f);
			Content.ListBox(List, { L"JESUS  (you)", L"peterad17", L"radcat", L"Cleanup Drone" }, 0,
				[&Content, Picked](int Index)
				{
					static const wchar_t* Names[] = { L"JESUS  /  alive", L"peterad17  /  alive",
						L"radcat  /  dead", L"Cleanup Drone  /  drone" };
					Content.Node(Picked).Text = Names[std::clamp(Index, 0, 3)];
				}, 260.f);

			const int DetailCard = LabCard(Content, Body, 1.f);
			Content.Text(DetailCard, L"JESUS", 22.f);
			Content.Text(DetailCard, L"survivor  /  host  /  alive", 12.f);
			Content.Progress(DetailCard, L"Health", 0.72);
			const int Stats = Content.Container(DetailCard, UiFlow::Horizontal, 0.f, 8.f);
			LabStat(Content, Stats, L"GOLD", L"4,255", UiIcon::Star);
			LabStat(Content, Stats, L"LUNAR", L"12", UiIcon::Star);
			LabStat(Content, Stats, L"ITEMS", L"34", UiIcon::Grid);
			Content.Text(DetailCard, L"ACTIONS", 10.f);
			const int Actions = Content.Container(DetailCard, UiFlow::Horizontal, 0.f, 8.f);
			Content.Button(Actions, UiIcon::Info, L"Heal", [] {});
			Content.Button(Actions, UiIcon::Play, L"Respawn", [] {});
			Content.Button(Actions, UiIcon::Warning, L"Kill", [] {});
			Content.Button(Actions, UiIcon::Settings, L"Give item", [] {});
		}

		// ---- C. Card grid: equal-weight command tiles, search at the top.
		{
			const int Search = Content.Container(Grid, UiFlow::Horizontal, 0.f, 8.f);
			Content.Input(Search, L"", [](const std::wstring&) {}, L"Search a command, player, item or master");
			Content.Button(Search, UiIcon::Refresh, L"Refresh", [] {});

			for (int Row = 0; Row < 2; Row++)
			{
				const int Cards = Content.Container(Grid, UiFlow::Horizontal, 0.f, 10.f);
				for (int Column = 0; Column < 3; Column++)
				{
					const int Index = Row * 3 + Column;
					static const wchar_t* Titles[] = { L"Players", L"Spawn", L"Items",
						L"World", L"Fixes", L"Chat" };
					static const wchar_t* Values[] = { L"4 online", L"204 masters", L"296 items",
						L"3 threats", L"22 active", L"5 new" };
					static const UiIcon Glyphs[] = { UiIcon::List, UiIcon::Plus, UiIcon::Star,
						UiIcon::Grid, UiIcon::Check, UiIcon::Info };
					const int Card = LabCard(Content, Cards);
					const int Head = Content.Container(Card, UiFlow::Horizontal, 0.f, 8.f);
					Content.Node(Content.Icon(Head, Glyphs[Index], 18.f)).Style.Width = UiSize::Fixed;
					Content.Text(Head, Titles[Index], 12.f);
					Content.Text(Card, Values[Index], 20.f);
					Content.Text(Card, L"Open workspace", 10.f);
					Content.Button(Card, L"Open", [] {});
				}
			}
		}
	}

	void BuildScratch(PanelContent& Content)
	{
		const int Root = Content.Init(UiFlow::Vertical, 14.f, 8.f);
		Content.Text(Root, L"New panel", 16.f);
		Content.Paragraph(Root, L"Panels opened with + or New Panel use SetDefaultPanelBuild.", 13.f);
	}

	// Borderless window with a resizable frame: the client area covers the whole window, and the shell
	// draws its own title bar and reports caption/border regions through HitTest.
	LRESULT CALLBACK WindowProc(HWND Window, UINT Message, WPARAM WParam, LPARAM LParam)
	{
		switch (Message)
		{
		case WM_NCCALCSIZE:
			if (WParam)
			{
				// Maximized windows extend past the monitor by the frame size; inset so nothing is cut off.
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
			return Ui.HitTest(vec2(Point));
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

		// The modal size/move loop blocks app::run's pump; keep rendering from a timer meanwhile.
		case WM_ENTERSIZEMOVE:
			SetTimer(Window, SizeMoveTimer, USER_TIMER_MINIMUM, nullptr);
			return 0;

		case WM_EXITSIZEMOVE:
			KillTimer(Window, SizeMoveTimer);
			return 0;

		case WM_TIMER:
			if (WParam == SizeMoveTimer)
			{
				Ui.Frame();
				return 0;
			}
			break;


		case WM_ERASEBKGND:
			return 1;

		case WM_DESTROY:
			PostQuitMessage(0);
			return 0;
		}

		return DefWindowProcW(Window, Message, WParam, LParam);
	}

	bool RenderFrame()
	{
		if (!IsWindow(MainWindow))
			return false;

		Ui.Frame();
		DwmFlush();
		return true;
	}
}

int WINAPI wWinMain(HINSTANCE Instance, HINSTANCE, PWSTR CommandLine, int ShowCommand)
{
	SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

	int InitialStyle = -1;
	if (CommandLine && *CommandLine)
	{
		const wchar_t* Value = wcsstr(CommandLine, L"--style=");
		if (Value)
			InitialStyle = _wtoi(Value + 8);

		const wchar_t* Layout = wcsstr(CommandLine, L"--layout=");
		if (Layout)
			g_initialLayout = std::clamp(_wtoi(Layout + 9), 0, 2);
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
	const int Width = MulDiv(1280, Dpi, USER_DEFAULT_SCREEN_DPI);
	const int Height = MulDiv(800, Dpi, USER_DEFAULT_SCREEN_DPI);
	MainWindow = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP, WindowClass.lpszClassName, L"PanelUI Demo",
		WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU,
		CW_USEDEFAULT, CW_USEDEFAULT, Width, Height, nullptr, nullptr, Instance, nullptr);
	if (!MainWindow)
		return 1;

	std::vector<UiPanelInit> Layout(8);
	Layout[0].Title = L"Welcome";
	Layout[0].Zone = DockZone::Center;
	Layout[0].Build = BuildWelcome;
	Layout[1].Title = L"Controls";
	Layout[1].Zone = DockZone::Right;
	Layout[1].Build = BuildControls;
	Layout[2].Title = L"Lists";
	Layout[2].Zone = DockZone::Bottom;
	Layout[2].RelativeTo = 1;
	Layout[2].Build = BuildLists;
	Layout[3].Title = L"Image";
	Layout[3].Zone = DockZone::Center;
	Layout[3].RelativeTo = 0;
	Layout[3].Build = BuildImage;
	Layout[4].Title = L"Scratch";
	Layout[4].Zone = DockZone::Center;
	Layout[4].RelativeTo = 1;
	Layout[4].Activate = false;
	Layout[4].Build = BuildScratch;
	Layout[5].Title = L"Icons";
	Layout[5].Zone = DockZone::Center;
	Layout[5].RelativeTo = 0;
	Layout[5].Build = BuildIcons;
	Layout[6].Title = L"Styles";
	Layout[6].Zone = DockZone::Center;
	Layout[6].RelativeTo = 0;
	Layout[6].Build = BuildStyles;
	Layout[7].Title = L"Layouts";
	Layout[7].Zone = DockZone::Center;
	Layout[7].RelativeTo = 0;
	Layout[7].Build = BuildLayoutLab;

	Ui.SetTitle(L"PanelUI Demo");
	Ui.SetDefaultPanelBuild(BuildScratch);
	Ui.SetStartupLayout(Layout);
	Ui.Initialize(MainWindow);
	if (InitialStyle >= 0)
		Ui.SetTheme(InitialStyle);
	ShowWindow(MainWindow, ShowCommand);

	return app::run(MainWindow, RenderFrame);
}
