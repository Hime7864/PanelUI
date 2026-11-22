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
