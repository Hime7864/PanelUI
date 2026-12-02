# PanelUI

Dockable panel shell + immediate-mode widget framework for Win32/D3D11, shipped as a **single static
library** that already contains PowerlayGraphics.

```
include/panelui.h   umbrella header (only include a consumer needs)
include/*.h         theme, icons, framework (widgets), workspace (dock model), ui (shell)
src/*.cpp           implementation, compiled into PanelUI.lib
third_party/PowerlayGraphics/lib/<Config>/PowerlayGraphics.lib   vendored renderer archive
```

`PanelUI.lib` is built by merging the project's own objects with the vendored PowerlayGraphics archive,
so a consumer links exactly one file.

---

## Requirements

- Windows 10+, MSVC / ClangCL, C++20, x64.
- `PowerlayGraphics.lib` present in `third_party/PowerlayGraphics/lib/<Configuration>/`, built from the
  same revision as `include/graphics.hpp` (copy both together from the PowerlayGraphics build output).
- Fonts are **optional**: the renderer's embedded fallback is Segoe UI. Ship `segoeui.ttf` /
  `seguisb.ttf` next to the consumer executable only if you want the named regular/semibold slots;
  without them `UiShell::EnsureStartup` falls back to the embedded face.

## Build

```bat
msbuild PanelUI.sln -p:Configuration=Release -p:Platform=x64
msbuild PanelUI.sln -p:Configuration=Debug   -p:Platform=x64
```

Outputs: `x64/<Configuration>/PanelUI.lib` (merged), `x64/<Configuration>/PanelUI.core.lib`
(own objects only, intermediate), `x64/<Configuration>/PanelUIDemo.exe`,
`x64/<Configuration>/PanelUIHello.exe` and `x64/<Configuration>/PanelUI.Tests.exe`. Only `x64` exists
because no x86 graphics archive is vendored.

`PanelUI.Tests.exe` drives `UiShell` in-process (no window messages, no DWM capture) and compares the
renderer's back buffer pixel-for-pixel. Run it after any change to input handling or the text pass; it
needs an interactive desktop session and exits with the number of failed tests:

```bat
x64\Release\PanelUI.Tests.exe
```

In-tree projects link `PanelUI.core.lib` plus the vendored `PowerlayGraphics.lib` directly, so
incremental builds relink; only consumers outside this repository link the merged `PanelUI.lib`.

`examples/Demo/main.cpp` is the reference host: a borderless, per-monitor DPI-aware window that implements
the full host-window contract below (including maximized insets and rendering during live resize).
It also shows docked, tabbed and floating panels, most widget kinds, a runtime texture, and a renderer
log handler.

`examples/Hello/main.cpp` is the minimal starter: one normal window, three startup panels, a handful of
widgets and the same host-window contract, all in one file. Copy it as the base for a new app; use the
Demo when you need overlay mode, the command palette or the full widget tour.

## Consume

```xml
<AdditionalIncludeDirectories>$(PanelUIRoot)\include;%(AdditionalIncludeDirectories)</AdditionalIncludeDirectories>
<AdditionalLibraryDirectories>$(PanelUIRoot)\x64\$(Configuration);%(AdditionalLibraryDirectories)</AdditionalLibraryDirectories>
<AdditionalDependencies>PanelUI.lib;%(AdditionalDependencies)</AdditionalDependencies>
```

Do **not** also link `PowerlayGraphics.lib`; it is already inside `PanelUI.lib`.

```cpp
#include "panelui.h"

static UiShell Ui;
static HWND MainWindow = nullptr;

static bool RenderFrame()
{
    if (!IsWindow(MainWindow))
        return false;

    Ui.Frame();
    DwmFlush();
    return true;
}

int WINAPI wWinMain(HINSTANCE Instance, HINSTANCE, PWSTR, int)
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    WNDCLASSEXW WindowClass{};
    WindowClass.cbSize = sizeof(WindowClass);
    WindowClass.lpfnWndProc = WindowProc;              // forwarding below
    WindowClass.hInstance = Instance;
    WindowClass.lpszClassName = L"MyApp";
    RegisterClassExW(&WindowClass);

    HWND Window = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP, L"MyApp", L"App",
        WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU,
        100, 100, 1280, 800, nullptr, nullptr, Instance, nullptr);
    MainWindow = Window;

    std::vector<UiPanelInit> Layout(1);
    Layout[0].Title = L"Main";
    Layout[0].Zone = DockZone::Center;
    Layout[0].Build = [](PanelContent& Content)
    {
        const int Root = Content.Init(UiFlow::Vertical, 12.f, 8.f);
        Content.Node(Root).Style.Scroll = true;
        Content.Text(Root, L"Hello", 18.f);
        Content.Button(Root, L"Click me", [] { /* work */ });
    };

    Ui.SetTitle(L"My App");            // optional, defaults to L"Workspace"
    Ui.SetStartupLayout(Layout);       // before Initialize
    Ui.Initialize(Window);
    ShowWindow(Window, SW_SHOW);
    return app::run(Window, RenderFrame);
}
```

### Host window contract

`UiShell` is not a subclassable window; it expects these messages forwarded from the consumer's
`WindowProc`:

| Message | Call |
|---|---|
| `WM_NCHITTEST` | `return Ui.HitTest(vec2(clientX, clientY));` |
| `WM_SETCURSOR` (`HTCLIENT`) | `SetCursor(LoadCursorW(nullptr, Ui.CursorName())); return TRUE;` |
| `WM_MOUSEMOVE` | `Ui.OnMouseMove(point)` (+ `TrackMouseEvent(TME_LEAVE)` once) |
| `WM_MOUSELEAVE` | `Ui.OnMouseLeave()` |
| `WM_LBUTTONDOWN` / `WM_LBUTTONUP` | `SetCapture(hwnd)` + `Ui.OnMouseDown(point)` / `Ui.OnMouseUp(point)` + `ReleaseCapture()` |
| `WM_RBUTTONDOWN` | `Ui.OnRightMouseDown(point)` |
| `WM_MOUSEWHEEL` | `Ui.OnMouseWheel(delta / 120.f, clientPoint)` |
| `WM_CHAR` / `WM_KEYDOWN` | `Ui.OnChar(wchar)` / `Ui.OnKeyDown(vk)` |
| `WM_CAPTURECHANGED` | `if (hwnd != Window) Ui.OnCaptureLost();` |
| `WM_NCCALCSIZE`, `WM_DPICHANGED`, `WM_GETMINMAXINFO` | DPI-correct frame handling (see any prior sample) |
| `WM_ERASEBKGND` | `return 1;` |

Render loop: call `Ui.Frame()` per frame (`app::run` from PowerlayGraphics does the pump and skips
frames while minimized, or drive it from a timer during `WM_ENTERSIZEMOVE`). Renderer diagnostics
(missing fonts, device loss and recovery, misuse) go through `renderer::set_log_handler`.

---

## Architecture

```
UiShell (ui.h/ui.cpp)            window chrome, dock model owner, tabs, drag/dock, settings, picker
 └─ WorkspaceModel (workspace.h) pure layout state: groups, layout tree, floating order, animations
     └─ GroupItem               tabbed container; Tabs are rebuilt every frame in BuildTabs()
 └─ PanelContent (framework.h)   one content tree per panel (widgets)
     └─ UiNode                 style + rects + state + callbacks
```

- **Panels** are ids into `WorkspaceModel::Panels`; **groups** own tabs; **layout nodes** are the
  binary split tree (`Horizontal`, `Ratio`, `Divider`).
- `PanelContents[panel]` holds one `PanelContent`; it is rebuilt from `UiPanelInit::Build` on creation
  (`EnsurePanelContent`) so **node ids are not stable across rebuilds** — capture nodes by index in
  lambdas only for the lifetime of that content.
- **An absent `Build` callback produces an empty panel.** The library never inserts placeholder
  widgets. Register `UiShell::SetDefaultPanelBuild(...)` to give shell-created tabs (`+`, New Panel,
  tab-menu *New panel*) their content; without it those tabs stay empty.
- Layout every frame: `Workspace.Layout(WorkspaceRect, Scale)` → `StepAnimations` →
  `LayoutContents` (widget layout) → `BuildGroupClips` → `UpdateHover` → `BuildOccluders` → draw.

## Invariants an agent must keep

1. **Rects are `left, top, right, bottom`** (`rect` in graphics.hpp); `size()`, `center()`, `width()`
   are helpers. `PointInRect` is half-open.
2. **Every style length is in 96-DPI units multiplied by `Scale`.** Never bake pixels.
3. **Callbacks may reallocate the node vector** (`Add`, `Init`, `SetVisible`…). Always copy the
   `std::function` before invoking it — use the `Invoke()` helper in framework.cpp; never call
   `Item.OnClick()` through a reference into `Nodes`.
4. **Text is rendered in a separate pass after all geometry.** Glyphs respect the clip stack (nested
   clips intersect correctly), but anything opaque drawn later still paints *under* text, so overlap
   is solved in the framework:
   - `PanelContent::SetOccluders(cuts)` — opaque surfaces (popup, menu, tooltip, settings card,
     drag ghost, every group stacked above) that text must not paint through.
   - `DrawTextLine()` emits per-character runs when a string intersects a cut. Route **all** text
     through it; do not call `renderer::draw_text` directly in a widget branch.
   - `DrawTextNode(..., rect Visible)` culls nodes wholly outside the group viewport.
   - `UiNode::Paint` callbacks may call `renderer::draw_text` directly. The shell sets the same
     cuts before the shape pass, and a painter whose bounds are covered runs once per uncovered piece
     (`PanelContent::VisiblePieces`), so its glyphs are cut like widget text.
   If you add an overlay surface, add it to `UiShell::BuildOccluders()` **and** keep its shape opaque
   (`Opaque(Theme.X)`), otherwise content text shows through it. Conversely, register an occluder only
   while that surface is actually painted in the same frame: `DrawDragOverlay` draws the tab ghost only
   after `Drag.Started`, so `BuildOccluders` gates on `Drag.Started` too. A stale occluder cuts glyphs
   with nothing visible to justify it (that was the "text breaks when clicking a tab" bug).
5. **Layout order is fixed**: flow children first, then `Absolute` children (`DeferredAbsolute`), so
   `AnchorTo` resolves against this frame's bounds. Hidden nodes get zeroed bounds via `HideSubtree`.
6. **Measurement rules**: a fixed `Width`/`Height` always wins; `Fill`/`Percent` return 0 in
   `Measure*` (the parent supplies the space); cross-axis margins are subtracted before measuring.
   Any new widget must implement both `MeasureHeight` and `MeasureWidth`.
7. **Hit testing and hover are gated**: only the topmost group under the cursor gets hover
   (`UiShell::HoverGroup`); `PanelContent::HitTestNode` skips `!Visible`, `!Enabled` and
   clip-violating subtrees. Interactive kinds list lives in `IsInteractive()` / `IsPressable()`.
8. **Scrolling is explicit**: `LayoutFlow` computes `ScrollMax`; `FindScrollNode` never returns a node
   with `ScrollMax == 0`; list rows are culled by row rect in `DrawTextNode`.
9. **Ids**: `UiNode::Id` is only for `AnchorTo` lookups (`PanelContent::Find`). `RadioGroup` ids are
   negative for generated groups.
10. **Small outlined shapes are two fills, never fill + stroke.** A stroked `draw_circle` straddles the
    fill's edge and leaves a faint halo or double rim on small shapes. Draw outlined rings as two
    `draw_filled_circle` calls (outer ink, inner surface) and outlined rounded rects (checkbox, toggle
    track, swatches) with `UiFramedRoundedRect` (theme.h). Outline tone for unchecked indicators is
    `ControlEdge(Theme)`; `Theme.Border` alone vanishes against the workspace fill.
    `PanelUI.Tests` checks the radio (`indicator_rings_are_solid`).
11. **Geometry lands on whole pixels.** `LayoutNode` snaps every node's bounds (`UiSnap`), dock leaves
    and dividers are snapped in `ComputeNode`, and tabs in `BuildTabs`; text is fractional-height, so
    without this every widget under a text line put its 1 px border across two half-lit rows (the
    "ghost line" look). Inside a widget, derive edges from snapped bounds with `std::round`, never
    `Center.y ± Size/2` raw. Axis-aligned hairlines (minus, plus, caption glyphs, divider handles) need
    whole-pixel widths: odd widths centred on a pixel centre, even ones on a pixel edge. Test:
    `widget_outlines_land_on_whole_pixels`.
12. **Chrome glyphs are sized explicitly.** `DrawCloseGlyph` / `DrawPlusGlyph` take a glyph size
    centred in the (larger) hit rect, so a hit target can grow without the glyph growing with it. Tab
    metrics shared by layout and painter live in theme.h (`UiTabTextInset`, `UiTabCloseSize`,
    `UiTabCloseInset`).
13. **The shell requests 8x MSAA** (`UiShell::Initialize`). At 4x a 2-3 px radius (track caps,
    scrollbar ends, grip dots) rasterises as a notch or nub. Keep thin pills at least 6 px wide.

## Command palette (CLI autocomplete)

`include/command_palette.h` provides a reusable CLI-style command field. It is one `Input`; the
framework gives every `Input` two optional overlays, so the palette needs no helper nodes:

- **suggestions**: an `Input` with `Options` (plus `OptionDetails`/`OptionMeta`/`OptionIcons`) is its
  own popup while `Open`. `PanelContent::OnKey` routes Up/Down, Tab/Enter (accept → `OnSelect`) and
  Escape (close) to it; losing focus closes it. The shell draws and hit-tests it like a `Dropdown`.
- **hint**: `UiNode::Hint` is a list of `UiHintRun { Text, Tone }` drawn as a tooltip above the
  focused field (`Muted` context, `Normal` upcoming, `Active` highlighted). It stacks on the far side
  of an open popup and drops below the field when there is no room above.

`CommandPaletteMode::Popup` (default) uses the suggestion popup; `CommandPaletteMode::Inline` puts
the same completions in a `ListBox` under the field. Both show the same hint.

```cpp
CommandPalette Palette;

Palette.Build(Content, Card, {
    { L"open ",   L"open <panel>", L"local", UiIcon::Search,
        { UiCommandArg(L"panel", L"panel", L"target page", { L"overview", L"team" }) } },
    { L"deploy ", L"deploy <service> to <env>", L"admin", UiIcon::Play,
        { UiCommandArg(L"service", L"service", L"target service"),
          UiCommandArg(L"env", L"choice", L"target environment", { L"dev", L"prod" }) } },
    { L"status",  L"show workspace status", L"local", UiIcon::Info },
}, [](const std::wstring& Command) { Run(Command); });

// Same data, always-visible list instead of a popup:
Inline.Build(Content, Card, Items, Submit, L"type a command...", CommandPaletteMode::Inline);
```

Behavior:

- clicking the field lists every command; typing filters by command prefix (`d` -> `deploy`, `docs`);
- once a command is recognised (typed in full, or followed by a space) the tooltip shows its
  signature: `deploy <service: service> <environment: choice>  target service`, with the argument
  being typed highlighted, the next one in normal ink and that argument's description at the end;
  after the last argument it reads `Enter to run`;
- in argument mode the completions are the current argument's `Choices`, filtered by the token being
  typed; accepting one fills it in (plus a space when more arguments follow, which reopens the list);
  free-text arguments show no list, only the tooltip;
- a single completion that already equals what was typed is hidden, so Enter submits directly;
- commands without explicit `Args` derive them from the `<name>` placeholders in `Usage`.

Keys: Enter, Escape and Tab are handled on `WM_KEYDOWN` (`OnKey`) only. Their `WM_CHAR` echoes are
ignored by inputs; handling both made one Enter accept a suggestion and then submit, and one Escape
close the list and then blur the field. Clicks: the shell routes a popup click before clearing
content focus (accepting a row keeps the field focused); a click on the owning input keeps the list;
any other click closes it and still reaches the clicked control. The demo's **Palette** page shows
both modes side by side. `PanelUI.Tests` covers filtering, keyboard accept without double submit,
hint tones per argument slot, tooltip placement, choice completion, focus retention and the inline
list.

## Host configurations

| | window | overlay |
|---|---|---|
| shell setup | `UiShell::Initialize(hwnd)` | `UiShell::InitializeExternal(hwnd, scale, /*Windowed*/ true)` |
| chrome | app bar, window controls, docking, New Panel | floating windows only; each header carries search, layout, settings and minimize / maximize / close (narrow headers keep just the three window buttons) |
| window | normal app window, DWM backdrop, `HitTest` resize/caption | host-owned; the shell never touches its backdrop or non-client area |
| pixels outside the UI | workspace fill | transparent (the renderer's DirectComposition surface is premultiplied and cleared to alpha 0) |
| pointer outside the UI | handled | host makes it click-through when `UiShell::IsOverSurface(point)` is false |

Desktop overlay recipe (what `PanelUIDemo --mode=overlay` does): a monitor-sized
`WS_POPUP` with `WS_EX_NOREDIRECTIONBITMAP | WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW`,
`SetLayeredWindowAttributes(hwnd, 0, 255, LWA_ALPHA)`, and once per frame toggle `WS_EX_TRANSPARENT`
from `IsOverSurface` at the cursor (keep it off while the window holds capture). For an in-game hook,
create the renderer with `renderer::create_external` and call `renderer::set_external_target` before
each `Frame()`; the shell setup is the same.

`PanelUIDemo.exe --mode=overlay` (default) or `--mode=window`; `--page=N` (0-10) opens a page and
`--style=N` applies a theme. Escape goes to the focused control (closing a popup, leaving a field);
the overlay closes from the close button of its last window.

Overlay window buttons: **minimize** collapses the window to its header and status strip (the button
turns into an expand chevron), **maximize** fills the work area and restores the previous bounds,
**close** on a torn-off window hands its tabs back to another window, and on the last window calls
the overlay close handler. The state lives on `GroupItem` (`Collapsed`, `Maximized`, restore
bounds), so a recycled group id never inherits it; a manual edge resize clears it. Button rects,
the search field and the space the tab row reserves all derive from one set of header metrics
(`HeaderSlotRight` / `HeaderControlsWidth` in ui.cpp), so tabs can no longer run under the search
field. Tab labels keep equal side insets: the inset shrinks to half before characters go, and only
then does the label end in an ellipsis; tab widths shrink widest-first so short titles stay whole.

## Components and theming

`include/components.h` holds the composite pieces the demo pages are built from: `UiCard`,
`UiCardHeading`, `UiSwitchRow`, `UiStatTile`, `UiSearchList` (search input + filtered list + count),
plus `UiPaintPill` / `UiPaintRing` for custom painters. They resolve every colour from the theme
passed at paint time (`UiThemeColor(Theme, Role)`), so they follow theme switches, glass and colour
edits like the built-in widgets.

`UiSearchListState` owns the item list, the filtered view, the query and the selection; the caller
keeps it alive with the panel. `UiSearchList` builds the nodes and wires the edits, `SetItems` /
`SetQuery` re-filter, and `Current()` returns the selected entry.

Pages are self-contained: `UiCard` sets `Clip`, so children cannot paint outside their card, and a
flow row that does not fit shrinks its auto-sized children (buttons end their labels in an ellipsis)
instead of running under the next container. Scrolling containers are exempt: they keep their content
width and scroll.


Theming rules for anything drawn by the library:

- no literal colours except fully transparent fills and the debug overlay legend; derive tones with
  `UiMix` from theme roles;
- ink on a solid accent or danger fill (check marks, checked toggle knobs, the active overlay tab, the
  close button's hover) uses `UiInkOn(Fill)`, which picks near-black or white by luminance;
- surfaces are flat: no glows, drop shadows or sheens. Overlays separate by an opaque fill and a 1 px
  outline; floating windows by their outline;
- buttons size from the label as painted (uppercased) plus the icon at the button's height.

The settings card (gear button) is laid out once per frame into `UiShell::Settings` and both the
painter and the click handlers read those rects. In overlay mode it centres on the window that
opened it and dims only that window. **Reset colors** returns every role to the theme the edits
started from.

## Icons and images

**Icons** (`include/icons.h`) are drawn from vector primitives, not glyphs or textures, so they stay
sharp at any size and DPI and take the theme tint directly:

```cpp
DrawUiIcon(UiIcon::Search, rect(16.f, 16.f, 32.f, 32.f), Theme.Text);

Content.Icon(Root, UiIcon::Folder, 18.f);                     // icon widget
Content.Button(Root, UiIcon::Play, L"Run", [] { });           // icon + label button
```

The set covers window chrome (`WindowMaximize`, `WindowRestore`, `Minus`, `Close`), navigation
(chevrons, `Menu`, `Grid`, `List`), files (`Folder`, `File`, `Image`), media (`Play`, `Pause`, `Stop`,
`Refresh`) and status (`Info`, `Warning`, `Error`, `Check`, `Lock`, `Star`, `Search`, `Settings`,
`Trash`, `Plus`, `Minus`). `UiIconName()` returns the stable name. The shell's window controls, tab
close and new-tab glyphs all go through the set, so a restyle is one place.

**Images** (`PanelContent::Image`) take a `texture_id` plus a fit mode:

| mode | placement |
|---|---|
| `UiImageFit::Contain` | whole image inside the box, aspect kept, letterboxed (default) |
| `UiImageFit::Cover` | fills the box, aspect kept, clipped to the box |
| `UiImageFit::Stretch` | fills the box, aspect ignored |

`PanelContent::ImageFile(Parent, path, w, h, fit)` loads PNG/JPG/BMP through WIC and caches one texture
per path in the named-texture registry, so per-frame calls do not touch disk. Set
`Node(id).Style.TextColor = UiPaint::Solid(tint)` to tint an image; missing or undecodable files fall
back to the placeholder box. Textures survive device loss (the renderer retains their pixels).

## Adding a widget (checklist)

1. `UiNodeKind` — add the enum value.
2. `PanelContent` — add a constructor method that fills `UiStyle` and the default state.
3. `MeasureHeight` / `MeasureWidth` — size rules (fixed wins, flexible returns 0).
4. `LayoutNode` — only if the node owns children or computes `ScrollMax`.
5. `HitTestNode` — add to `IsInteractive()`; `OnMouseDown`/`OnMouseUp`/`Activate` for input.
6. `DrawShapesNode` — background/indicator geometry (respect `Off` tinting and `Hovered`).
7. `DrawTextNode` — label/value via `DrawTextLine`.
8. `DrawDebugNode` — kind name for the Rects overlay.
9. No new state in `UiShell` unless it must outlive a panel rebuild.

## Debugging

`Rects` button / `F1` toggles `UiShell::DrawDebugOverlay`:
- panel-system layer: workspace rect, split nodes, dividers, group bounds, tabs, grips, float edges;
- widget layer: every `PanelContent` node with `index kind` chip (amber = control, green = layout/text,
  blue = inner padding box, violet = absolute, pink = scroll track/thumb, `off` = disabled).
- status bar shows mouse, hit group/zone/divider, drag state, and the colour legend.

`UiShell::DebugRects`, `UiShell::SettingsOpen`, `OpenDropPanel/OpenDropNode`, `Drag` are the state to
inspect when reproducing layout/overlap bugs.

## Known limitations

- Overlay text clipping is per character run (kerning across a cut is approximate).
- No horizontal scrolling, no multi-line text input, no wrapping inside buttons.
- Single content tree per panel; tabs keep separate contents, switching does not re-run `Build`.
- `Win32` configurations exist in the project files but require an x86 `PowerlayGraphics.lib`.
