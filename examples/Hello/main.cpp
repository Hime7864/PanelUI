// PanelUI Hello: the smallest useful host for the library.
//
// One custom-chrome window, three startup panels and a handful of widgets. It implements the full
// host-window contract from README.md, so it can be copied as the starting point for a real app:
//   - per-monitor DPI awareness, maximized frame insets, live-resize rendering;
//   - mouse capture, tracking, wheel (Alt for horizontal), keyboard and focus routing;
//   - local state only, so every control works without a backend.
//
// The larger examples/Demo shows the overlay host, theming, command palette and the full widget set.

#include "panelui.h"

#include <dwmapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#pragma comment(lib, "dwmapi.lib")

namespace
{
	constexpr UINT_PTR SizeMoveTimer = 1;

	UiShell Ui;
	HWND MainWindow = nullptr;
	bool MouseTracked = false;
	int ThemeIndex = 0;

	struct HelloState
	{
		std::wstring Name;
		int Density = 0;
		double Volume = 60.0;
		bool Notifications = true;
		bool Animations = true;
		int Greetings = 0;
	};

	HelloState State;

	void LogToDebugger(log_level Level, const char* Message)
	{
		static const char* const Labels[] = { "debug", "info", "warning", "error" };
		char Line[1200];
		snprintf(Line, sizeof(Line), "[hello %s] %s\n", Labels[static_cast<int>(Level)], Message);
		OutputDebugStringA(Line);
	}

	std::wstring Trim(std::wstring Value)
	{
		const size_t First = Value.find_first_not_of(L" \t");
		if (First == std::wstring::npos)
			return std::wstring();

		const size_t Last = Value.find_last_not_of(L" \t");
		return Value.substr(First, Last - First + 1);
	}

	std::wstring GreetingFor(const std::wstring& Name)
	{
		const std::wstring Trimmed = Trim(Name);
		return Trimmed.empty() ? L"Hello, world." : L"Hello, " + Trimmed + L".";
	}

	void CycleTheme()
	{
		const int Count = static_cast<int>(UiThemes().size());
		ThemeIndex = (ThemeIndex + 1) % Count;
		Ui.SetTheme(ThemeIndex);
		Ui.SetAppBarLabel(L"Theme: " + std::wstring(UiThemes()[ThemeIndex].Name));
	}

	void BuildWelcome(PanelContent& Content)
	{
		const int Root = Content.Init(UiFlow::Vertical, 14.f, 10.f);
		Content.Node(Root).Style.Scroll = true;

		Content.Text(Root, L"Hello, PanelUI", 24.f);
		const int Intro = Content.Paragraph(Root,
			L"A dockable panel shell plus an immediate-mode widget vocabulary, shipped as one static "
			L"library. Drag the Playground tab onto an edge to split the layout, or tear it off to float.",
			13.f);
		Content.Node(Intro).Style.TextColor = UiPaint::RolePaint(UiColorRole::Muted);

		const int Tiles = Content.Container(Root, UiFlow::Horizontal, 0.f, 8.f);
		UiStatTile(Content, Tiles, L"Panels", [] { return std::to_wstring(3); });
		UiStatTile(Content, Tiles, L"Theme", [] { return std::wstring(UiThemes()[ThemeIndex].Name); });
		UiStatTile(Content, Tiles, L"Greetings", [] { return std::to_wstring(State.Greetings); });

		const int Card = UiCard(Content, Root, 14.f, 8.f);
		Content.Node(Card).Style.Width = UiSize::Fill;
		UiCardHeading(Content, Card, L"Say hello");

		const int NameInput = Content.Input(Card, State.Name, [](const std::wstring& Value)
		{
			State.Name = Value;
		}, L"your name");
		Content.Node(NameInput).Style.Width = UiSize::Fill;

		const int Greeting = Content.Text(Card, GreetingFor(State.Name), 20.f);
		const int Status = Content.Text(Card, L"Type a name, then press Enter or Greet.", 11.f);
		Content.Node(Status).Style.TextColor = UiPaint::RolePaint(UiColorRole::Muted);

		const int Actions = Content.Container(Card, UiFlow::Horizontal, 0.f, 8.f);
		Content.Button(Actions, UiIcon::Play, L"Greet", [&Content, NameInput, Greeting, Status]
		{
			const std::wstring Name = Content.Node(NameInput).Text;
			State.Name = Name;
			State.Greetings++;
			Content.Node(Greeting).Text = GreetingFor(Name);
			Content.Node(Status).Text = L"Greeting updated locally.";
		});
		Content.Button(Actions, UiIcon::Refresh, L"Reset", [&Content, NameInput, Greeting, Status]
		{
			State.Name.clear();
			Content.Node(NameInput).Text.clear();
			Content.Node(Greeting).Text = L"Hello, world.";
			Content.Node(Status).Text = L"Name cleared.";
		});

		const int About = UiCard(Content, Root, 14.f, 8.f);
		Content.Node(About).Style.Width = UiSize::Fill;
		UiCardHeading(Content, About, L"About this example");
		const int AboutText = Content.Paragraph(About,
			L"Every panel is built by a UiPanelInit::Build callback. The app bar button cycles the "
			L"built-in themes; F1 toggles the layout and widget debug overlay.", 12.f);
		Content.Node(AboutText).Style.TextColor = UiPaint::RolePaint(UiColorRole::Muted);
	}

	void BuildPlayground(PanelContent& Content)
	{
		const int Root = Content.Init(UiFlow::Vertical, 14.f, 10.f);
		Content.Node(Root).Style.Scroll = true;

		Content.Text(Root, L"Playground", 22.f);
		const int Intro = Content.Paragraph(Root, L"Controls write to local state and read it back every frame.", 12.f);
		Content.Node(Intro).Style.TextColor = UiPaint::RolePaint(UiColorRole::Muted);

		const int Card = UiCard(Content, Root, 14.f, 8.f);
		Content.Node(Card).Style.Width = UiSize::Fill;
		UiCardHeading(Content, Card, L"Controls");

		const int Status = Content.Text(Card, L"Change a control to see its state here.", 11.f);
		Content.Node(Status).Style.TextColor = UiPaint::RolePaint(UiColorRole::Muted);

		Content.Dropdown(Card, { L"Comfortable", L"Compact", L"Dense" }, State.Density, [&Content, Status](int Index)
		{
			State.Density = Index;
			static const wchar_t* const Names[] = { L"Comfortable", L"Compact", L"Dense" };
			Content.Node(Status).Text = std::wstring(L"Density: ") + Names[std::clamp(Index, 0, 2)];
		});

		const int Level = Content.Progress(Card, L"Level", State.Volume / 100.0);
		Content.Slider(Card, L"Volume", 0.0, 100.0, State.Volume, [&Content, Level, Status](double Value)
		{
			State.Volume = Value;
			Content.SetValue(Level, Value / 100.0);
			Content.Node(Status).Text = L"Volume: " + std::to_wstring(static_cast<int>(Value + 0.5)) + L"%";
		}, 1.0);

		UiSwitchRow(Content, Card, L"Notifications", [] { return State.Notifications; }, [&Content, Status](bool On)
		{
			State.Notifications = On;
			Content.Node(Status).Text = On ? L"Notifications enabled." : L"Notifications muted.";
		});
		UiSwitchRow(Content, Card, L"Animations", [] { return State.Animations; }, [&Content, Status](bool On)
		{
			State.Animations = On;
			Content.Node(Status).Text = On ? L"Animations enabled." : L"Animations disabled.";
		});

		Content.Button(Card, UiIcon::Refresh, L"Reset controls", []
		{
			State.Density = 0;
			State.Volume = 60.0;
			State.Notifications = true;
			State.Animations = true;
			Ui.RefreshPanels(L"Playground");
		});

		const int Tip = UiCard(Content, Root, 14.f, 8.f);
		Content.Node(Tip).Style.Width = UiSize::Fill;
		UiCardHeading(Content, Tip, L"Try the shell");
		const int TipText = Content.Paragraph(Tip,
			L"Drag a tab within the strip to reorder it, onto a pane edge to split, or outside the "
			L"window to float it. Right-click a tab for the tab menu; F1 shows every layout rect.", 12.f);
		Content.Node(TipText).Style.TextColor = UiPaint::RolePaint(UiColorRole::Muted);
	}

	void BuildNotes(PanelContent& Content)
	{
		const int Root = Content.Init(UiFlow::Vertical, 14.f, 10.f);
		Content.Node(Root).Style.Scroll = true;

		Content.Text(Root, L"Shortcuts & tips", 22.f);
		const int Intro = Content.Paragraph(Root, L"The host forwards input; the shell decides what it means.", 12.f);
		Content.Node(Intro).Style.TextColor = UiPaint::RolePaint(UiColorRole::Muted);

		const int MouseCard = UiCard(Content, Root, 14.f, 8.f);
		Content.Node(MouseCard).Style.Width = UiSize::Fill;
		UiCardHeading(Content, MouseCard, L"Mouse");

		std::vector<std::vector<std::wstring>> MouseRows =
		{
			{ L"Drag a tab", L"Reorder it, tear it off, or drop it on a pane edge to split" },
			{ L"Drag a divider", L"Resize the two neighbouring panes" },
			{ L"Right-click a tab", L"Open the tab menu (close, float, new panel)" },
			{ L"Alt + wheel", L"Scroll the hovered panel horizontally" },
		};
		Content.TableList(MouseCard, { L"Gesture", L"Result" }, std::move(MouseRows), { 170.f, 420.f }, 128.f);

		const int KeysCard = UiCard(Content, Root, 14.f, 8.f);
		Content.Node(KeysCard).Style.Width = UiSize::Fill;
		UiCardHeading(Content, KeysCard, L"Keyboard");

		std::vector<std::vector<std::wstring>> KeyRows =
		{
			{ L"F1", L"Toggle the layout and widget rect overlay" },
			{ L"Escape", L"Close an open popup or leave the focused field" },
			{ L"Enter", L"Submit the focused field or accept a dropdown row" },
			{ L"Up / Down", L"Move through an open dropdown or suggestion list" },
		};
		Content.TableList(KeysCard, { L"Key", L"Action" }, std::move(KeyRows), { 170.f, 420.f }, 128.f);

		const int NoteCard = UiCard(Content, Root, 14.f, 8.f);
		Content.Node(NoteCard).Style.Width = UiSize::Fill;
		UiCardHeading(Content, NoteCard, L"Next steps");
		const int Note = Content.Paragraph(NoteCard,
			L"Replace the Build callbacks with your own content. UiShell::SetDefaultPanelBuild gives "
			L"shell-created tabs their content; without it they stay empty by design.", 12.f);
		Content.Node(Note).Style.TextColor = UiPaint::RolePaint(UiColorRole::Muted);
	}

	void BuildScratch(PanelContent& Content)
	{
		const int Root = Content.Init(UiFlow::Vertical, 14.f, 10.f);
		Content.Text(Root, L"New panel", 18.f);
		const int Note = Content.Paragraph(Root,
			L"This tab was created by the shell. Set UiShell::SetDefaultPanelBuild to give new tabs "
			L"their content.", 12.f);
		Content.Node(Note).Style.TextColor = UiPaint::RolePaint(UiColorRole::Muted);
	}

	vec2 ClientPoint(LPARAM LParam)
	{
		return vec2(GET_X_LPARAM(LParam), GET_Y_LPARAM(LParam));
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
			const bool Horizontal = (GetKeyState(VK_MENU) & 0x8000) != 0;
			Ui.OnMouseWheel(GET_WHEEL_DELTA_WPARAM(WParam) / static_cast<float>(WHEEL_DELTA), vec2(Point), Horizontal);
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
			Info->ptMinTrackSize.x = MulDiv(720, Dpi, USER_DEFAULT_SCREEN_DPI);
			Info->ptMinTrackSize.y = MulDiv(480, Dpi, USER_DEFAULT_SCREEN_DPI);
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
				Ui.Frame();
				return 0;
			}
			break;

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

	bool RenderFrame()
	{
		if (!IsWindow(MainWindow))
			return false;

		Ui.Frame();
		DwmFlush();
		return true;
	}
}

int WINAPI wWinMain(HINSTANCE Instance, HINSTANCE, PWSTR, int ShowCommand)
{
	SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

	renderer::set_log_handler(LogToDebugger);

	WNDCLASSEXW WindowClass{};
	WindowClass.cbSize = sizeof(WindowClass);
	WindowClass.lpfnWndProc = WindowProc;
	WindowClass.hInstance = Instance;
	WindowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
	WindowClass.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
	WindowClass.lpszClassName = L"PanelUIHello";
	RegisterClassExW(&WindowClass);

	const UINT Dpi = GetDpiForSystem();
	const int Width = MulDiv(1120, Dpi, USER_DEFAULT_SCREEN_DPI);
	const int Height = MulDiv(720, Dpi, USER_DEFAULT_SCREEN_DPI);

	MONITORINFO Monitor{};
	Monitor.cbSize = sizeof(Monitor);
	GetMonitorInfoW(MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY), &Monitor);

	const RECT& Work = Monitor.rcWork;
	const int Left = Work.left + ((Work.right - Work.left) - Width) / 2;
	const int Top = Work.top + ((Work.bottom - Work.top) - Height) / 2;

	MainWindow = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_APPWINDOW, WindowClass.lpszClassName,
		L"PanelUI Hello", WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU,
		Left, Top, Width, Height, nullptr, nullptr, Instance, nullptr);
	if (!MainWindow)
		return 1;

	std::vector<UiPanelInit> Layout(3);
	Layout[0].Title = L"Welcome";
	Layout[0].Zone = DockZone::Center;
	Layout[0].Build = BuildWelcome;

	Layout[1].Title = L"Playground";
	Layout[1].Zone = DockZone::Right;
	Layout[1].RelativeTo = 0;
	Layout[1].Share = 0.42f;
	Layout[1].Build = BuildPlayground;

	Layout[2].Title = L"Notes";
	Layout[2].Zone = DockZone::Center;
	Layout[2].RelativeTo = 0;
	Layout[2].Activate = false;
	Layout[2].Build = BuildNotes;

	Ui.SetTitle(L"PanelUI Hello");
	Ui.SetStartupLayout(std::move(Layout));
	Ui.SetDefaultPanelBuild(BuildScratch);
	Ui.SetAppBarAction(UiIcon::Settings, L"Theme: Dark", CycleTheme);
	Ui.Initialize(MainWindow);
	Ui.SetTheme(ThemeIndex);

	ShowWindow(MainWindow, ShowCommand);
	return app::run(MainWindow, RenderFrame);
}
