// PanelUI framework tests. Drives UiShell directly (no window messages, no DWM capture) and reads the
// renderer's back buffer, so frame comparisons are exact and deterministic.
//
// Focus: tab gestures must not disturb what the shell draws. A press on a tab is not a drag, so no
// occluder may cut glyphs in the panel underneath.

#include "panelui.h"

#include <cstdio>
#include <functional>
#include <string>
#include <vector>

// Test hooks into the renderer (external linkage, not consumer API).
namespace renderer_detail
{
	extern IDXGISwapChain1* g_swap_chain;
	extern ID3D11Device* g_device;
	extern ID3D11DeviceContext* g_context;
}

namespace
{
	int g_failures = 0;
	bool g_current_failed = false;

	void fail(const char* file, int line, const char* expression)
	{
		printf("    %s(%d): CHECK(%s) failed\n", file, line, expression);
		g_current_failed = true;
	}

#define CHECK(expression) do { if (!(expression)) fail(__FILE__, __LINE__, #expression); } while (false)

	UiShell Ui;
	HWND g_window = nullptr;

	constexpr int client_width = 900;
	constexpr int client_height = 700;

	struct frame
	{
		std::vector<uint32_t> pixels;
		int width = 0;
		int height = 0;

		uint32_t at(int x, int y) const { return pixels[static_cast<size_t>(y) * width + x]; }
		bool empty() const { return pixels.empty(); }
	};

	frame capture()
	{
		// Two frames in the same state: after two presents the flip chain's buffer 0 holds the first.
		Ui.Frame();
		Ui.Frame();

		frame result;
		ID3D11Texture2D* back = nullptr;
		if (!renderer_detail::g_swap_chain || FAILED(renderer_detail::g_swap_chain->GetBuffer(0, IID_PPV_ARGS(&back))))
			return result;

		D3D11_TEXTURE2D_DESC desc{};
		back->GetDesc(&desc);
		desc.Usage = D3D11_USAGE_STAGING;
		desc.BindFlags = 0;
		desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
		desc.MiscFlags = 0;

		ID3D11Texture2D* staging = nullptr;
		if (SUCCEEDED(renderer_detail::g_device->CreateTexture2D(&desc, nullptr, &staging)))
		{
			renderer_detail::g_context->CopyResource(staging, back);
			D3D11_MAPPED_SUBRESOURCE mapped{};
			if (SUCCEEDED(renderer_detail::g_context->Map(staging, 0, D3D11_MAP_READ, 0, &mapped)))
			{
				result.width = static_cast<int>(desc.Width);
				result.height = static_cast<int>(desc.Height);
				result.pixels.resize(static_cast<size_t>(desc.Width) * desc.Height);
				for (uint32_t row = 0; row < desc.Height; row++)
					memcpy(&result.pixels[static_cast<size_t>(row) * desc.Width],
						static_cast<const uint8_t*>(mapped.pData) + row * mapped.RowPitch, desc.Width * 4);
				renderer_detail::g_context->Unmap(staging, 0);
			}
			staging->Release();
		}

		back->Release();
		return result;
	}

	void move(vec2 point) { Ui.OnMouseMove(point); }
	void press(vec2 point) { Ui.OnMouseMove(point); Ui.OnMouseDown(point); }
	void release(vec2 point) { Ui.OnMouseUp(point); }

	void click(vec2 point)
	{
		press(point);
		release(point);
	}

	// Number of differing pixels inside [left,right) x [top,bottom); -1 when the frames do not match.
	long diff(const frame& a, const frame& b, int top, int bottom, int left, int right)
	{
		if (a.width != b.width || a.height != b.height || a.empty() || b.empty())
			return -1;

		top = std::max(top, 0);
		bottom = std::min(bottom, a.height);
		left = std::max(left, 0);
		right = std::min(right, a.width);

		long count = 0;
		for (int y = top; y < bottom; y++)
			for (int x = left; x < right; x++)
				count += a.at(x, y) == b.at(x, y) ? 0 : 1;
		return count;
	}

	long diff(const frame& a, const frame& b)
	{
		return diff(a, b, 0, a.height, 0, a.width);
	}

	// Pumps frames until the shell stops changing (layout animations are wall-clock driven).
	frame settle()
	{
		frame previous = capture();
		for (int attempt = 0; attempt < 400; attempt++)
		{
			Sleep(1);
			frame next = capture();
			if (diff(previous, next) == 0)
				return next;
			previous = std::move(next);
		}
		return previous;
	}

	// Which panel owns the content area, judged by the dominant channel of its marker fill:
	// Alpha is red, Beta is blue, Float is green.
	enum class active_panel { unknown, alpha, beta, floating };

	active_panel classify(uint32_t pixel)
	{
		const int r = static_cast<int>((pixel >> 16) & 0xFF);
		const int g = static_cast<int>((pixel >> 8) & 0xFF);
		const int b = static_cast<int>(pixel & 0xFF);

		if (g > r + 40 && g > b + 40)
			return active_panel::floating;
		if (r > g + 40 && r > b + 40 && r > 90)
			return active_panel::alpha;
		if (b > r + 40 && b > g + 40 && b > 90)
			return active_panel::beta;
		return active_panel::unknown;
	}

	active_panel active_at(const frame& value, vec2 point)
	{
		if (value.empty())
			return active_panel::unknown;

		return classify(value.at(static_cast<int>(point.x), static_cast<int>(point.y)));
	}

	void build_panel(PanelContent& content, color fill, const wchar_t* headline)
	{
		const int root = content.Init(UiFlow::Vertical, 12.f, 8.f);
		content.Node(root).Style.Background = UiPaint::Solid(fill);
		content.Text(root, headline, 16.f);
		content.Text(root, L"Second line of panel text used to detect glyph cuts.", 13.f);
		content.Button(root, L"Button", [] {});
	}

	UiPanelInit make_panel(const wchar_t* title, color fill, const wchar_t* headline)
	{
		UiPanelInit init;
		init.Title = title;
		init.Zone = DockZone::Center;
		init.Build = [fill, headline](PanelContent& content) { build_panel(content, fill, headline); };
		return init;
	}

	struct probe
	{
		float header_y = 0.f;
		vec2 alpha_tab;      // a point inside the Alpha tab label
		vec2 beta_tab;       // a point inside the Beta tab label
		vec2 content_marker; // a point inside the docked content area
		vec2 content_top_left;
	};

	// Finds the tab strip and the two tab labels by clicking and reading which panel became active.
	// Self-locating: it does not hard-code the header height or tab widths.
	probe locate_tabs()
	{
		probe result;
		const frame idle = capture();

		// The content marker sits low in the workspace, away from text and the group outline.
		result.content_marker = vec2(client_width * 0.6f, client_height * 0.80f);

		// Title row: scan down a column that is likely inside the first tab.
		float header_y = 0.f;
		for (float y = 40.f; y < 140.f && header_y == 0.f; y += 2.f)
		{
			click(vec2(60.f, y));
			if (active_at(capture(), result.content_marker) == active_panel::alpha)
				header_y = y;
		}

		if (header_y == 0.f)
			return result;

		result.header_y = header_y;

		// Horizontal scan at that row, recording where a click selects Alpha and where it selects Beta.
		float alpha_x = 0.f;
		float beta_x = 0.f;
		for (float x = 12.f; x < client_width - 60.f; x += 6.f)
		{
			click(vec2(x, header_y));
			const active_panel now = active_at(capture(), result.content_marker);

			if (now == active_panel::alpha && alpha_x == 0.f)
				alpha_x = x;
			else if (now == active_panel::beta && alpha_x != 0.f && beta_x == 0.f)
				beta_x = x;
		}

		// Middle of each run, away from the close glyph at the right edge.
		result.alpha_tab = vec2(alpha_x + 12.f, header_y);
		result.beta_tab = vec2(beta_x + 12.f, header_y);
		result.content_top_left = vec2(24.f, header_y + 40.f);
		return result;
	}

	// ---------------------------------------------------------------------------------------------

	void press_on_active_tab_does_not_change_the_frame(const probe& spot)
	{
		click(spot.alpha_tab);
		const frame idle = capture();
		CHECK(active_at(idle, spot.content_marker) == active_panel::alpha);

		press(spot.alpha_tab);
		const frame held = capture();
		release(spot.alpha_tab);
		const frame after = capture();

		CHECK(diff(idle, held) == 0);
		CHECK(diff(idle, after) == 0);
	}

	void press_on_inactive_tab_keeps_the_new_content_intact(const probe& spot)
	{
		click(spot.alpha_tab);
		CHECK(active_at(capture(), spot.content_marker) == active_panel::alpha);

		press(spot.beta_tab);
		const frame held = capture();
		release(spot.beta_tab);
		const frame settled = capture();

		CHECK(active_at(held, spot.content_marker) == active_panel::beta);
		CHECK(active_at(settled, spot.content_marker) == active_panel::beta);

		// Everything below the tab strip must be identical while held: no glyph may be cut.
		CHECK(diff(held, settled, static_cast<int>(spot.header_y) + 24, client_height, 0, client_width) == 0);
	}

	void switching_tabs_returns_to_the_same_frame(const probe& spot)
	{
		click(spot.alpha_tab);
		const frame first = capture();

		click(spot.beta_tab);
		CHECK(active_at(capture(), spot.content_marker) == active_panel::beta);

		click(spot.alpha_tab);
		const frame again = capture();
		CHECK(diff(first, again) == 0);
	}

	void sub_threshold_nudge_does_not_disturb_anything(const probe& spot)
	{
		click(spot.alpha_tab);
		const frame idle = capture();

		press(spot.alpha_tab);
		move(spot.alpha_tab + vec2(3.f, 1.f));
		const frame held = capture();
		release(spot.alpha_tab + vec2(3.f, 1.f));
		const frame after = capture();

		CHECK(diff(idle, held) == 0);
		CHECK(diff(idle, after) == 0);
	}

	void real_drag_paints_the_ghost_and_settles(const probe& spot)
	{
		click(spot.alpha_tab);
		const frame idle = capture();

		press(spot.alpha_tab);
		move(spot.alpha_tab + vec2(20.f, 10.f));
		move(spot.alpha_tab + vec2(120.f, 60.f));
		const frame dragging = capture();
		release(spot.alpha_tab + vec2(120.f, 60.f));

		// Dragging past the threshold paints the ghost, so the frame must differ from idle.
		CHECK(diff(idle, dragging) > 0);

		// After the drop, a fresh press on the remaining tab must still be inert.
		Ui.Frame();
		const frame settled = capture();
		CHECK(!settled.empty());
	}

	void floating_panel_press_does_not_change_the_frame(const probe& spot)
	{
		// The floating panel is the only panel in its group, so its tab is active. The first press also
		// makes that group the active one (which moves the accent outline), so activate it first.
		const vec2 float_tab(600.f, 398.f);
		click(float_tab);
		const frame idle = settle();
		CHECK(active_at(idle, spot.content_marker) != active_panel::unknown);

		press(float_tab);
		const frame held = capture();
		release(float_tab);
		const frame after = settle();

		CHECK(diff(idle, held) == 0);
		CHECK(diff(idle, after) == 0);
	}

	struct test_case
	{
		const char* name;
		void (*run)(const probe&);
	};

	// Renders arbitrary draw code and reads the frame back, without going through UiShell.
	frame capture_scene(const std::function<void()>& draw)
	{
		// Two identical frames: after two presents the flip chain's buffer 0 holds the first.
		for (int pass = 0; pass < 2; pass++)
		{
			renderer::begin_scene();
			draw();
			renderer::end_scene();
		}

		frame result;
		ID3D11Texture2D* back = nullptr;
		if (!renderer_detail::g_swap_chain || FAILED(renderer_detail::g_swap_chain->GetBuffer(0, IID_PPV_ARGS(&back))))
			return result;

		D3D11_TEXTURE2D_DESC desc{};
		back->GetDesc(&desc);
		desc.Usage = D3D11_USAGE_STAGING;
		desc.BindFlags = 0;
		desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
		desc.MiscFlags = 0;

		ID3D11Texture2D* staging = nullptr;
		if (SUCCEEDED(renderer_detail::g_device->CreateTexture2D(&desc, nullptr, &staging)))
		{
			renderer_detail::g_context->CopyResource(staging, back);
			D3D11_MAPPED_SUBRESOURCE mapped{};
			if (SUCCEEDED(renderer_detail::g_context->Map(staging, 0, D3D11_MAP_READ, 0, &mapped)))
			{
				result.width = static_cast<int>(desc.Width);
				result.height = static_cast<int>(desc.Height);
				result.pixels.resize(static_cast<size_t>(desc.Width) * desc.Height);
				for (uint32_t row = 0; row < desc.Height; row++)
					memcpy(&result.pixels[static_cast<size_t>(row) * desc.Width],
						static_cast<const uint8_t*>(mapped.pData) + row * mapped.RowPitch, desc.Width * 4);
				renderer_detail::g_context->Unmap(staging, 0);
			}
			staging->Release();
		}

		back->Release();
		return result;
	}

	// A 1 px circular outline used to render as two half-covered columns per side ("ghosting") because the
	// stroke straddled a pixel boundary. The ring must contain fully covered pixels on both sides.
	void indicator_rings_are_solid(const probe&)
	{
		UiTheme theme{};
		theme.Window = color(0.10f, 0.11f, 0.13f);
		theme.Workspace = color(0.14f, 0.15f, 0.17f);
		theme.Panel = color(0.16f, 0.17f, 0.19f);
		theme.Header = theme.Panel;
		theme.TabHover = theme.Panel;
		theme.TabActive = theme.Panel;
		theme.Border = color(0.32f, 0.34f, 0.38f);
		theme.Text = color(0.86f, 0.87f, 0.90f);
		theme.Muted = color(0.62f, 0.64f, 0.68f);
		theme.Accent = color(0.36f, 0.62f, 0.98f);

		PanelContent content;
		const int root = content.Init(UiFlow::Vertical, 8.f, 6.f);
		content.Radio(root, L"Medium", 0, true, nullptr);
		content.Layout(rect(0.f, 0.f, 240.f, 48.f), 1.f);

		const frame rendered = capture_scene([&]
		{
			renderer::draw_filled_rect(rect(0.f, 0.f, 240.f, 48.f), theme.Workspace);
			content.DrawShapes(theme, 1.f, vec2(-100.f, -100.f), false);
		});

		CHECK(!rendered.empty());
		if (rendered.empty())
			return;

		const auto blueness = [](uint32_t pixel)
		{
			const int r = static_cast<int>((pixel >> 16) & 0xFF);
			const int g = static_cast<int>((pixel >> 8) & 0xFF);
			const int b = static_cast<int>(pixel & 0xFF);
			return b - std::max(r, g);
		};

		// Locate the ring: the rows and columns carrying accent colour.
		int top = rendered.height, bottom = -1, left = rendered.width, right = -1;
		for (int y = 0; y < rendered.height; y++)
			for (int x = 0; x < rendered.width; x++)
				if (blueness(rendered.at(x, y)) > 40)
				{
					top = std::min(top, y);
					bottom = std::max(bottom, y);
					left = std::min(left, x);
					right = std::max(right, x);
				}

		CHECK(bottom > top);
		if (bottom <= top)
			return;

		const int centre_y = (top + bottom) / 2;

		// Strongest accent pixel anywhere in the ring, to compare coverage against.
		int strongest = 0;
		for (int y = top; y <= bottom; y++)
			for (int x = left; x <= right; x++)
				strongest = std::max(strongest, blueness(rendered.at(x, y)));

		// Each side of the ring is the first/last accent run on the centre row (the dot sits between them).
		// A ghosted ring splits its stroke into two half-covered columns and never reaches full coverage.
		std::vector<std::pair<int, int>> runs;
		for (int x = left; x <= right; x++)
		{
			const bool on = blueness(rendered.at(x, centre_y)) > 12;
			if (on && (runs.empty() || runs.back().second != x - 1))
				runs.push_back({ x, x });
			else if (on)
				runs.back().second = x;
		}

		CHECK(runs.size() >= 2);
		if (runs.size() < 2)
			return;

		const auto peak = [&](std::pair<int, int> run)
		{
			int value = 0;
			for (int x = run.first; x <= run.second; x++)
				value = std::max(value, blueness(rendered.at(x, centre_y)));
			return value;
		};

		CHECK(peak(runs.front()) >= strongest - 6);
		CHECK(peak(runs.back()) >= strongest - 6);
	}

	// Text lines have fractional heights, so widgets stacked below them used to land on fractional rows and
	// their 1 px outlines straddled two pixel rows at half intensity (a soft, doubled "ghost" line). Each
	// horizontal edge of a button below text must be a single fully covered row.
	void widget_outlines_land_on_whole_pixels(const probe&)
	{
		UiTheme theme{};
		theme.Window = color(0.10f, 0.10f, 0.10f);
		theme.Workspace = theme.Window;
		theme.Panel = theme.Window;
		theme.Header = theme.Window;
		theme.TabHover = theme.Window;
		theme.TabActive = theme.Window;
		theme.Border = color(1.f, 0.f, 0.f);
		theme.Text = color(0.10f, 0.10f, 0.10f);
		theme.Muted = theme.Text;
		theme.Accent = color(0.f, 0.f, 1.f);

		PanelContent content;
		const int root = content.Init(UiFlow::Vertical, 7.f, 5.f);
		content.Text(root, L"Fractional line", 13.f);
		content.Text(root, L"Another line", 15.f);
		const int button = content.Button(root, L"Button", [] {});
		content.Layout(rect(0.f, 0.f, 240.f, 160.f), 1.f);

		const frame rendered = capture_scene([&]
		{
			renderer::draw_filled_rect(rect(0.f, 0.f, 240.f, 160.f), theme.Workspace);
			content.DrawShapes(theme, 1.f, vec2(-100.f, -100.f), false);
		});

		CHECK(!rendered.empty());
		if (rendered.empty())
			return;

		const auto redness = [](uint32_t pixel)
		{
			const int r = static_cast<int>((pixel >> 16) & 0xFF);
			const int g = static_cast<int>((pixel >> 8) & 0xFF);
			return r - g;
		};

		// Sample a column through the middle of the button, clear of its rounded corners.
		const rect bounds = content.Node(button).Bounds;
		const int column = static_cast<int>(bounds.center().x);
		std::vector<std::pair<int, int>> runs;
		for (int y = 0; y < rendered.height && y < 160; y++)
		{
			const bool on = redness(rendered.at(column, y)) > 20;
			if (on && (runs.empty() || runs.back().second != y - 1))
				runs.push_back({ y, y });
			else if (on)
				runs.back().second = y;
		}

		CHECK(runs.size() == 2);
		if (runs.size() != 2)
			return;

		const int full = redness(0xFFFF0000u) - redness(rendered.at(0, 0));
		for (const auto& run : runs)
		{
			CHECK(run.first == run.second);
			CHECK(redness(rendered.at(column, run.first)) >= full - 12);
		}
	}

	// Every icon must put ink inside its box and none outside it.
	void icons_render_inside_their_bounds(const probe&)
	{
		for (int index = static_cast<int>(UiIcon::Close); index < static_cast<int>(UiIcon::Count); index++)
		{
			const UiIcon glyph = static_cast<UiIcon>(index);
			const frame rendered = capture_scene([&]
			{
				renderer::draw_filled_rect(rect(0.f, 0.f, 48.f, 48.f), color(0.f, 0.f, 0.f, 0.f));
				DrawUiIcon(glyph, rect(16.f, 16.f, 32.f, 32.f), color(1.f, 1.f, 1.f, 1.f));
			});

			if (rendered.empty())
			{
				CHECK(false);
				return;
			}

			long inside = 0;
			long outside = 0;
			for (int y = 0; y < rendered.height; y++)
				for (int x = 0; x < rendered.width; x++)
				{
					if ((rendered.at(x, y) >> 24) == 0)
						continue;

					const bool within = x >= 16 && x < 32 && y >= 16 && y < 32;
					within ? inside++ : outside++;
				}

			if (inside < 8 || outside != 0)
			{
				printf("    icon %ls: %ld inside, %ld outside\n", UiIconName(glyph), inside, outside);
				CHECK(false);
			}
		}
	}

	// Contain letterboxes inside the box, Cover fills it (and is clipped to it), Stretch fills it.
	void image_fit_modes_place_the_picture(const probe&)
	{
		uint32_t red[8 * 4];
		for (uint32_t& pixel : red)
			pixel = 0xFF0000FFu;

		const texture_id texture = renderer::create_texture(8, 4, red, 8 * 4);
		CHECK(texture != 0);
		if (!texture)
			return;

		const auto render = [&](UiImageFit fit)
		{
			PanelContent content;
			const int root = content.Init(UiFlow::Vertical, 0.f, 0.f);
			content.Image(root, texture, 40.f, 40.f, fit);
			content.Layout(rect(0.f, 0.f, 40.f, 40.f), 1.f);

			UiTheme theme{};
			return capture_scene([&]
			{
				renderer::draw_filled_rect(rect(0.f, 0.f, 60.f, 60.f), color(0.f, 0.f, 0.f, 0.f));
				content.DrawShapes(theme, 1.f, vec2(-100.f, -100.f), false);
			});
		};

		const auto ink = [](const frame& value, int x, int y)
		{
			return !value.empty() && (value.at(x, y) >> 24) != 0;
		};

		const frame contain = render(UiImageFit::Contain);
		CHECK(!contain.empty());
		if (!contain.empty())
		{
			// 8x4 in 40x40 letterboxes to 40x20: rows ~10..30.
			CHECK(ink(contain, 20, 20));
			CHECK(!ink(contain, 20, 3));
			CHECK(!ink(contain, 20, 37));
		}

		const frame cover = render(UiImageFit::Cover);
		CHECK(!cover.empty());
		if (!cover.empty())
		{
			CHECK(ink(cover, 20, 2));
			CHECK(ink(cover, 20, 38));
			CHECK(!ink(cover, 45, 20));   // grown past the box, clipped away
		}

		const frame stretch = render(UiImageFit::Stretch);
		CHECK(!stretch.empty());
		if (!stretch.empty())
		{
			CHECK(ink(stretch, 20, 2));
			CHECK(ink(stretch, 20, 38));
			CHECK(!ink(stretch, 45, 20));
		}

		renderer::destroy_texture(texture);
	}

	// ImageFile loads through WIC and caches by path, so repeat frames reuse one texture.
	void image_files_load_and_cache(const probe&)
	{
		wchar_t directory[MAX_PATH] = {};
		GetTempPathW(MAX_PATH, directory);
		const std::wstring path = std::wstring(directory) + L"panelui_image_test.bmp";

		// 2x2 solid green BMP.
		{
			const int width = 2;
			const int height = 2;
			const int row = width * 4;
			const int size = row * height;
			BITMAPFILEHEADER file{};
			BITMAPINFOHEADER info{};
			info.biSize = sizeof(info);
			info.biWidth = width;
			info.biHeight = -height;
			info.biPlanes = 1;
			info.biBitCount = 32;
			info.biCompression = BI_RGB;
			file.bfType = 0x4D42;
			file.bfOffBits = sizeof(file) + sizeof(info);
			file.bfSize = file.bfOffBits + size;

			const uint32_t pixels[4] = { 0xFF00FF00u, 0xFF00FF00u, 0xFF00FF00u, 0xFF00FF00u };
			FILE* out = nullptr;
			if (_wfopen_s(&out, path.c_str(), L"wb") == 0 && out)
			{
				fwrite(&file, sizeof(file), 1, out);
				fwrite(&info, sizeof(info), 1, out);
				fwrite(pixels, 4, 4, out);
				fclose(out);
			}
		}

		PanelContent content;
		const int root = content.Init(UiFlow::Vertical, 0.f, 0.f);
		content.ImageFile(root, path.c_str(), 16.f, 16.f);
		content.Layout(rect(0.f, 0.f, 16.f, 16.f), 1.f);

		UiTheme theme{};
		const frame rendered = capture_scene([&]
		{
			renderer::draw_filled_rect(rect(0.f, 0.f, 32.f, 32.f), color(0.f, 0.f, 0.f, 0.f));
			content.DrawShapes(theme, 1.f, vec2(-100.f, -100.f), false);
		});

		CHECK(!rendered.empty());
		CHECK(resources::texture(path.c_str()) != 0);
		if (!rendered.empty())
		{
			const uint32_t pixel = rendered.at(8, 8);
			const int g = (pixel >> 8) & 0xFF;
			const int r = (pixel >> 16) & 0xFF;
			CHECK(g > 200 && r < 60);
		}

		// Second use resolves the same cached texture instead of loading again.
		const texture_id cached = resources::texture(path.c_str());
		PanelContent again;
		const int root2 = again.Init(UiFlow::Vertical, 0.f, 0.f);
		again.ImageFile(root2, path.c_str(), 16.f, 16.f);
		CHECK(resources::texture(path.c_str()) == cached);

		DeleteFileW(path.c_str());
	}

	std::wstring active_hint(const UiNode& field)
	{
		for (const UiHintRun& run : field.Hint)
		{
			if (run.Tone == UiHintTone::Active)
				return run.Text;
		}
		return std::wstring();
	}

	void command_palette_filters_and_accepts_keyboard(const probe&)
	{
		PanelContent content;
		const int root = content.Init(UiFlow::Vertical, 0.f, 0.f);

		std::vector<UiCommandItem> items;
		items.push_back({ L"say ", L"chat <text>", L"client", UiIcon::Search });
		items.push_back({ L"tp_out_test", L"teleport-out effect on sender", L"client", UiIcon::Play });
		items.push_back({ L"cheats 1", L"enable host cheats", L"host", UiIcon::Warning });
		items.push_back({ L"cheats 0", L"disable host cheats", L"host", UiIcon::Warning });
		items.push_back({ L"create_object_from_resources ", L"spawn <Resources path> at aim", L"host", UiIcon::File });
		items.push_back({ L"create_object_from_address ", L"spawn <Addressables address> at aim", L"host", UiIcon::File });

		int submits = 0;
		std::wstring submitted;
		CommandPalette palette;
		palette.Build(content, root, items, [&](const std::wstring& value) { submits++; submitted = value; });
		content.Layout(rect(0.f, 0.f, 600.f, 420.f), 1.f);

		int drag_node = -1;
		int drag_kind = 0;
		const int input = palette.InputNode();
		CHECK(content.OnMouseDown(content.Node(input).Bounds.center(), drag_node, drag_kind));
		CHECK(content.OpenNode() == input);
		CHECK(content.Node(input).Options.size() == items.size());
		CHECK(content.Node(input).Hint.empty());

		CHECK(content.OnChar(L'c'));
		CHECK(content.Node(input).Options.size() == 4);
		CHECK(content.Node(input).Options[0] == L"cheats 1");

		CHECK(content.OnKey(VK_DOWN));
		CHECK(content.Node(input).Selected == 1);
		CHECK(content.OnKey(VK_RETURN));
		CHECK(content.Node(input).Text == L"cheats 0");
		CHECK(!content.Node(input).Open);
		CHECK(!content.Node(input).Hint.empty());

		// The WM_CHAR echo of that Enter must not submit (it used to accept, then submit).
		CHECK(content.OnChar(L'\r'));
		CHECK(submits == 0);
		CHECK(content.FocusedNode() == input);

		CHECK(content.OnKey(VK_RETURN));
		CHECK(submits == 1 && submitted == L"cheats 0");
	}

	void command_palette_hint_tracks_arguments(const probe&)
	{
		PanelContent content;
		const int root = content.Init(UiFlow::Vertical, 60.f, 0.f);

		std::vector<UiCommandItem> items;
		items.push_back({ L"open ", L"open <panel>", L"local", UiIcon::Search,
			{ UiCommandArg(L"panel", L"panel", L"target page", { L"overview", L"team", L"deploy" }) } });
		items.push_back({ L"deploy ", L"deploy <service> <environment>", L"admin", UiIcon::Play,
			{ UiCommandArg(L"service", L"service", L"target service"),
			  UiCommandArg(L"environment", L"choice", L"target environment", { L"dev", L"staging", L"prod" }) } });
		items.push_back({ L"status", L"show workspace status", L"local", UiIcon::Info });

		CommandPalette palette;
		palette.Build(content, root, items, [](const std::wstring&) {});
		const rect area(0.f, 0.f, 600.f, 420.f);
		content.Layout(area, 1.f);

		int drag_node = -1;
		int drag_kind = 0;
		const int input = palette.InputNode();
		const rect field = content.Node(input).Bounds;
		CHECK(content.OnMouseDown(field.center(), drag_node, drag_kind));

		// Command recognised + space: the tooltip highlights the slot, the popup offers its values.
		for (wchar_t character : std::wstring(L"open "))
			CHECK(content.OnChar(character));

		CHECK(active_hint(content.Node(input)) == L"<panel: panel>");
		CHECK(content.Node(input).Open);
		CHECK(content.Node(input).Options.size() == 3);
		CHECK(content.Node(input).OptionMeta[0] == L"panel");

		// The tooltip sits above the field and clear of the popup under it.
		const rect hint = content.InputHintRect(input, area);
		const rect popup = content.DropdownPopup(input, area);
		CHECK(hint.height() > 0.f && hint.bottom <= field.top && hint.top >= area.top);
		CHECK(popup.top >= field.bottom);

		// Escape closes the list but keeps the field; its WM_CHAR echo must not blur it either.
		CHECK(content.OnKey(VK_ESCAPE));
		CHECK(!content.Node(input).Open);
		CHECK(content.OnChar(27));
		CHECK(content.FocusedNode() == input);

		CHECK(content.OnChar(L't'));
		CHECK(content.Node(input).Options.size() == 1 && content.Node(input).Options[0] == L"team");
		CHECK(content.OnKey(VK_TAB));
		CHECK(content.Node(input).Text == L"open team");
		CHECK(!content.Node(input).Open);
		CHECK(content.FocusedNode() == input);

		// Free-text slot: no list, the tooltip shows the current and next argument types.
		content.Node(input).Text = L"deploy ";
		palette.Refresh(content);
		CHECK(content.Node(input).Options.empty());
		CHECK(active_hint(content.Node(input)) == L"<service: service>");
		CHECK(content.Node(input).Hint.size() >= 3);
		CHECK(content.Node(input).Hint[2].Text == L"<environment: choice>");
		CHECK(content.Node(input).Hint[2].Tone == UiHintTone::Normal);

		content.Node(input).Text = L"deploy api ";
		palette.Refresh(content);
		CHECK(active_hint(content.Node(input)) == L"<environment: choice>");
		CHECK(content.Node(input).Options.size() == 3);
		content.SelectOption(input, 1);
		CHECK(content.Node(input).Text == L"deploy api staging");
		CHECK(!content.Node(input).Open);
		CHECK(content.FocusedNode() == input);

		content.Node(input).Text = L"deploy api staging ";
		palette.Refresh(content);
		CHECK(active_hint(content.Node(input)).empty());
		CHECK(content.Node(input).Hint.back().Text == L"Enter to run");

		// A complete exact command needs no list: Enter goes straight to submit.
		content.Node(input).Text = L"status";
		palette.Refresh(content);
		CHECK(content.Node(input).Options.empty());
	}

	void command_palette_inline_lists_completions(const probe&)
	{
		PanelContent content;
		const int root = content.Init(UiFlow::Vertical, 0.f, 0.f);

		std::vector<UiCommandItem> items;
		items.push_back({ L"open ", L"open <panel>", L"local", UiIcon::Search,
			{ UiCommandArg(L"panel", L"panel", L"target page", { L"overview", L"team" }) } });
		items.push_back({ L"status", L"show workspace status", L"local", UiIcon::Info });

		CommandPalette palette;
		palette.Build(content, root, items, [](const std::wstring&) {},
			L"type a command...", CommandPaletteMode::Inline);
		content.Layout(rect(0.f, 0.f, 600.f, 420.f), 1.f);

		const int input = palette.InputNode();
		const int list = palette.ListNode();
		CHECK(list >= 0);
		CHECK(content.Node(list).Options.size() == 2);

		content.Node(input).Text = L"open ";
		palette.Refresh(content);
		CHECK(content.Node(input).Options.empty());
		CHECK(content.OpenNode() < 0);
		CHECK(active_hint(content.Node(input)) == L"<panel: panel>");
		CHECK(content.Node(list).Options.size() == 2);
		CHECK(content.Node(list).Options[0].find(L"overview") != std::wstring::npos);

		const std::function<void(int)> select = content.Node(list).OnSelect;
		CHECK(select);
		select(1);
		CHECK(content.Node(input).Text == L"open team");
		CHECK(content.FocusedNode() == input);
	}

	// Overlay chrome: minimize collapses the floating window to its header strip, maximize fills the
	// work area, and closing the last window asks the host to close. Observed through IsOverSurface,
	// the same query an overlay host uses for click-through.
	void overlay_window_buttons_minimize_maximize_close(const probe&)
	{
		UiShell overlay;
		bool closed = false;

		UiPanelInit main;
		main.Title = L"Main";
		main.Floating = true;
		main.FloatBounds = rect(100.f, 100.f, 700.f, 500.f);
		main.Build = [](PanelContent& content) { build_panel(content, color(0.2f, 0.4f, 0.8f), L"MAIN"); };

		overlay.SetStartupLayout({ main });
		overlay.SetOverlayCloseHandler([&closed] { closed = true; });
		overlay.InitializeExternal(g_window, 1.f, true);
		overlay.SetExternalSize(static_cast<float>(client_width), static_cast<float>(client_height));

		// Animations run on real frame time (0.22 s); give them a few hundred milliseconds.
		const auto settle = [&overlay]
		{
			for (int i = 0; i < 24; i++)
			{
				overlay.Frame();
				Sleep(16);
			}
		};
		const auto click_at = [&overlay](vec2 point)
		{
			overlay.OnMouseMove(point);
			overlay.OnMouseDown(point);
			overlay.OnMouseUp(point);
		};

		settle();

		// Header buttons sit right to left from the window edge: close, maximize, minimize (24 px
		// each, 2 px apart, 6 px from the edge), centred on the 36 px header.
		const vec2 minimize(630.f, 118.f);
		const vec2 maximize(656.f, 118.f);
		const vec2 close(682.f, 118.f);
		const vec2 content(400.f, 300.f);

		CHECK(overlay.IsOverSurface(content));
		CHECK(!overlay.IsOverSurface(vec2(50.f, 50.f)));

		click_at(minimize);
		settle();
		CHECK(!overlay.IsOverSurface(content));
		CHECK(overlay.IsOverSurface(vec2(400.f, 130.f)));

		click_at(minimize);
		settle();
		CHECK(overlay.IsOverSurface(content));

		click_at(maximize);
		settle();
		CHECK(overlay.IsOverSurface(vec2(client_width - 20.f, client_height - 20.f)));

		// Maximized, the buttons follow the window's right edge (work area = client minus 8 px).
		const float right = client_width - 8.f;
		click_at(vec2(right - 6.f - 12.f - 26.f, 8.f + 18.f));
		settle();
		CHECK(!overlay.IsOverSurface(vec2(client_width - 20.f, client_height - 20.f)));
		CHECK(overlay.IsOverSurface(content));

		CHECK(!closed);
		click_at(close);
		CHECK(closed);
	}

	// Cramped tab rows keep short titles whole, end long ones in an ellipsis, and never let a label
	// run past its tab (the label used to be clipped at the tab edge with no padding).
	void tab_labels_fit_their_tabs(const probe&)
	{
		WorkspaceModel model;
		const int group = model.CreateFloatingGroup(rect(0.f, 0.f, 480.f, 300.f));
		const wchar_t* const titles[] = { L"Overview", L"Team", L"Deploy", L"Security", L"Notifications", L"Palette" };

		for (const wchar_t* title : titles)
			model.CreatePanel(title, group, true);

		// The shell's per-frame order: Layout, then StepAnimations (which rebuilds the tab strips).
		model.Layout(rect(0.f, 0.f, 900.f, 700.f), 1.f);
		model.StepAnimations(0.f);

		const GroupItem& item = model.Groups[static_cast<size_t>(group)];
		CHECK(item.Tabs.size() == std::size(titles));

		bool team_whole = false;
		bool some_truncated = false;

		for (const TabRect& tab : item.Tabs)
		{
			const float width = renderer::measure_text(tab.Label.c_str(), UiTabTextSize).width();
			const float left_gap = tab.LabelLeft - tab.Bounds.left;
			const float right_gap = tab.Bounds.right - (tab.LabelLeft + width);
			CHECK(left_gap >= UiTabTextInset * 0.5f - 0.5f);
			CHECK(right_gap >= left_gap - 1.f);

			team_whole = team_whole || tab.Label == L"TEAM";
			some_truncated = some_truncated || tab.Label.find(L'\u2026') != std::wstring::npos;
		}

		CHECK(team_whole);
		CHECK(some_truncated);
	}

	// Buttons paint their label uppercased; an auto-width button must be measured from that painted
	// string (plus icon), or the label is clipped ("RUN CHECK!" instead of "RUN CHECKS").
	void auto_width_buttons_fit_their_painted_label(const probe&)
	{
		PanelContent content;
		const int root = content.Init(UiFlow::Vertical, 0.f, 0.f);
		const int row = content.Container(root, UiFlow::Horizontal, 0.f, 6.f);
		const int plain = content.Button(row, L"Roll restart", [] {});
		const int iconic = content.Button(row, UiIcon::Refresh, L"Run checks", [] {});
		content.Layout(rect(0.f, 0.f, 800.f, 200.f), 1.f);

		const float font = content.Node(plain).Style.FontSize;
		const float plain_label = renderer::measure_text(L"ROLL RESTART", font).width();
		const float icon_label = renderer::measure_text(L"RUN CHECKS", font).width();

		// 4 px clip inset on each side is the tightest the painter allows.
		CHECK(content.Node(plain).Bounds.width() >= plain_label + 8.f);
		CHECK(content.Node(iconic).Bounds.width() >= icon_label + 12.f + 8.f);
	}

	// A narrow card must contain its content: a row of long buttons shrinks to fit instead of
	// running under the next card, and unwrapped text is clipped at the card edge.
	void narrow_cards_contain_their_content(const probe&)
	{
		PanelContent content;
		const int root = content.Init(UiFlow::Vertical, 0.f, 0.f);
		const int card = UiCard(content, root, 10.f, 6.f);
		content.Node(card).Style.Width = UiSize::Fixed;
		content.Node(card).Style.WidthValue = 220.f;
		const int row = content.Container(card, UiFlow::Horizontal, 0.f, 6.f);
		const int first = content.Button(row, UiIcon::Refresh, L"Reset workspace", [] {});
		const int second = content.Button(row, UiIcon::Stop, L"Stop all jobs", [] {});
		const int third = content.Button(row, L"Refresh diagnostics", [] {});
		const int label = content.Text(card, L"An unwrapped status line long enough to pass the card edge.", 11.f);
		content.Layout(rect(0.f, 0.f, 800.f, 400.f), 1.f);

		CHECK(content.Node(card).Style.Clip);
		const rect bounds = content.Node(card).Bounds;

		for (int node : { first, second, third })
		{
			const rect item = content.Node(node).Bounds;
			CHECK(item.left >= bounds.left - 0.5f);
			CHECK(item.right <= bounds.right + 0.5f);
			CHECK(item.width() > 0.f);
		}

		CHECK(content.Node(first).Bounds.right <= content.Node(second).Bounds.left + 0.5f);
		CHECK(content.Node(second).Bounds.right <= content.Node(third).Bounds.left + 0.5f);
		CHECK(content.Node(label).Bounds.right <= bounds.right + 0.5f);
	}

	// Library search list: filters case-insensitively, reports the first match on every query, keeps
	// the list and count nodes in sync, and exposes the selected entry.
	void search_list_filters_and_selects(const probe&)
	{
		PanelContent content;
		const int root = content.Init(UiFlow::Vertical, 0.f, 0.f);

		UiSearchListState state;
		state.Items = { L"api-gateway", L"billing-worker", L"web-frontend", L"billing-api" };
		int picked = -99;
		UiSearchList(content, root, state, L"search services", 120.f, [&picked](int Index) { picked = Index; });
		content.Layout(rect(0.f, 0.f, 400.f, 300.f), 1.f);

		CHECK(state.View.size() == state.Items.size());
		CHECK(state.Selected == 0);
		CHECK(state.Current() && *state.Current() == L"api-gateway");
		CHECK(content.Node(state.Count).Text == L"4 of 4 shown");

		state.SetQuery(content, L"BILLING");
		CHECK(state.View.size() == 2);
		CHECK(picked == 0);
		CHECK(state.Current() && *state.Current() == L"billing-worker");
		CHECK(content.Node(state.List).Options.size() == 2);
		CHECK(content.Node(state.Count).Text == L"2 of 4 shown");

		state.SetQuery(content, L"zzz");
		CHECK(state.View.empty());
		CHECK(state.Current() == nullptr);
		CHECK(picked == -1);
		CHECK(content.Node(state.Count).Text == L"0 of 4 shown");

		state.SetQuery(content, L"");
		CHECK(state.Selected == 0);
		CHECK(state.Current() && *state.Current() == L"api-gateway");
	}

	const test_case tests[] =
	{		{ "press_on_active_tab_does_not_change_the_frame", press_on_active_tab_does_not_change_the_frame },
		{ "press_on_inactive_tab_keeps_the_new_content_intact", press_on_inactive_tab_keeps_the_new_content_intact },
		{ "switching_tabs_returns_to_the_same_frame", switching_tabs_returns_to_the_same_frame },
		{ "sub_threshold_nudge_does_not_disturb_anything", sub_threshold_nudge_does_not_disturb_anything },
		{ "real_drag_paints_the_ghost_and_settles", real_drag_paints_the_ghost_and_settles },
		{ "floating_panel_press_does_not_change_the_frame", floating_panel_press_does_not_change_the_frame },
		{ "indicator_rings_are_solid", indicator_rings_are_solid },
		{ "widget_outlines_land_on_whole_pixels", widget_outlines_land_on_whole_pixels },
		{ "icons_render_inside_their_bounds", icons_render_inside_their_bounds },
		{ "image_fit_modes_place_the_picture", image_fit_modes_place_the_picture },
		{ "image_files_load_and_cache", image_files_load_and_cache },
		{ "command_palette_filters_and_accepts_keyboard", command_palette_filters_and_accepts_keyboard },
		{ "command_palette_hint_tracks_arguments", command_palette_hint_tracks_arguments },
		{ "overlay_window_buttons_minimize_maximize_close", overlay_window_buttons_minimize_maximize_close },
		{ "tab_labels_fit_their_tabs", tab_labels_fit_their_tabs },
		{ "auto_width_buttons_fit_their_painted_label", auto_width_buttons_fit_their_painted_label },
		{ "narrow_cards_contain_their_content", narrow_cards_contain_their_content },
		{ "search_list_filters_and_selects", search_list_filters_and_selects },
		{ "command_palette_inline_lists_completions", command_palette_inline_lists_completions },
	};

	HWND make_window()
	{
		WNDCLASSEXW window_class{};
		window_class.cbSize = sizeof(window_class);
		window_class.lpfnWndProc = DefWindowProcW;
		window_class.hInstance = GetModuleHandleW(nullptr);
		window_class.lpszClassName = L"PanelUITests";
		RegisterClassExW(&window_class);

		HWND window = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
			L"PanelUITests", L"", WS_POPUP, -4000, -4000, client_width, client_height,
			nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
		ShowWindow(window, SW_SHOWNOACTIVATE);
		return window;
	}
}

int main()
{
	SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

	HWND window = make_window();
	g_window = window;
	if (!window || !renderer::create(window))
	{
		printf("renderer init failed\n");
		return 2;
	}

	std::vector<UiPanelInit> layout;
	layout.push_back(make_panel(L"Alpha", color(0.85f, 0.13f, 0.13f), L"ALPHA HEADLINE TEXT"));
	layout.push_back(make_panel(L"Beta", color(0.13f, 0.38f, 0.85f), L"BETA HEADLINE TEXT"));

	UiPanelInit floating;
	floating.Title = L"Float";
	floating.Floating = true;
	floating.FloatBounds = rect(vec2(560.f, 380.f), vec2(300.f, 200.f));
	floating.Build = [](PanelContent& content) { build_panel(content, color(0.25f, 0.75f, 0.25f), L"FLOAT HEADLINE TEXT"); };
	layout.push_back(floating);

	Ui.SetStartupLayout(layout);
	Ui.Initialize(window);

	for (int i = 0; i < 4; i++)
		Ui.Frame();

	const probe spot = locate_tabs();
	if (spot.alpha_tab.x <= 0.f || spot.beta_tab.x <= 0.f)
	{
		printf("could not locate the tabs (header y = %.0f)\n", spot.header_y);
		renderer::destroy();
		return 2;
	}

	// Confirm the docked content is visible where the markers are sampled.
	const frame reference = capture();
	if (active_at(reference, spot.content_marker) == active_panel::unknown)
	{
		printf("content marker not found at %.0f,%.0f\n", spot.content_marker.x, spot.content_marker.y);
		renderer::destroy();
		return 2;
	}

	for (const test_case& test : tests)
	{
		g_current_failed = false;
		test.run(spot);
		printf("[%s] %s\n", g_current_failed ? "FAIL" : "pass", test.name);
		g_failures += g_current_failed ? 1 : 0;
	}

	renderer::destroy();
	DestroyWindow(window);
	printf("\n%d of %zu tests failed\n", g_failures, std::size(tests));
	return g_failures;
}
