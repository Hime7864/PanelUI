#include "components.h"

#include <algorithm>
#include <cmath>
#include <cwctype>
#include <vector>

namespace
{
	// Scales a theme colour's own alpha (keeps glass translucency proportional).
	color Fade(color Value, float Alpha)
	{
		Value.a = std::clamp(Value.a * Alpha, 0.f, 1.f);
		return Value;
	}

	// A theme colour's hue at an explicit alpha (washes, sheens, outlines of a tint).
	color Wash(color Value, float Alpha)
	{
		Value.a = Alpha;
		return Value;
	}

	constexpr float CardRadius = 8.f;
	constexpr float LabelSize = 10.f;
	constexpr float BodySize = 12.f;
	constexpr float ValueSize = 15.f;
	constexpr float SwitchWidth = 40.f;
	constexpr float SwitchHeight = 20.f;

	// Same construction as PanelContent's Toggle: accent track with a contrast knob when on; a track
	// mixed from panel and muted ink, framed by the control edge, with a muted knob when off.
	void PaintSwitch(rect Track, const UiTheme& Theme, float Scale, bool On)
	{
		const float Radius = Track.height() * 0.5f;

		if (On)
		{
			renderer::draw_filled_rounded_rect(Track, Radius, Theme.Accent);
		}
		else
		{
			const color Panel = Wash(Theme.Panel, 1.f);
			UiFramedRoundedRect(Track, Radius, std::max(1.f, std::round(Scale)),
				UiMix(Theme.Border, Theme.Muted, 0.35f), UiMix(Panel, Wash(Theme.Muted, 1.f), 0.22f));
		}

		const float Knob = Radius - 3.f * Scale;
		const vec2 Centre(On ? Track.right - Radius : Track.left + Radius, Track.center().y);
		renderer::draw_filled_circle(Centre, Knob, On ? UiInkOn(Theme.Accent) : Theme.Muted);
	}
}

color UiThemeColor(const UiTheme& Theme, UiColorRole Role)
{
	return UiPaint::RolePaint(Role).Resolve(Theme);
}

int UiCard(PanelContent& Content, int Parent, float Padding, float Gap)
{
	// The card keeps its inner padding but is square: no rounded corners.
	const int Card = Content.Container(Parent, UiFlow::Vertical, Padding, Gap);
	UiStyle& Style = Content.Node(Card).Style;
	Style.Background = UiPaint{};
	Style.Border = UiPaint{};
	Style.Radius = 0.f;
	// A card is a self-contained surface: children that cannot fit are cut at its edge instead of
	// painting over the card next to it.
	Style.Clip = true;

	Content.Node(Card).Paint = [](const rect& Bounds, const UiTheme& Theme, float Scale)
	{
		// Flat surface: the panel tone nudged toward the header tone and a touch more opaque. Only the
		// top and bottom edges carry a hairline; the vertical (side) borders are omitted.
		color Fill = UiMix(Theme.Panel, Theme.Header, 0.35f);
		Fill.a = std::min(1.f, std::max(Theme.Panel.a, Theme.Header.a) + 0.08f);

		renderer::draw_filled_rect(Bounds, Fill);

		const float Hair = std::max(1.f, std::round(Scale));
		const color Edge = Fade(UiMix(Theme.Border, Theme.Text, 0.08f), 0.9f);
		renderer::draw_filled_rect(rect(Bounds.left, Bounds.top, Bounds.right, Bounds.top + Hair), Edge);
		renderer::draw_filled_rect(rect(Bounds.left, Bounds.bottom - Hair, Bounds.right, Bounds.bottom), Edge);
	};

	return Card;
}

int UiCardHeading(PanelContent& Content, int Parent, const std::wstring& Text)
{
	UiStyle Style;
	Style.Height = UiSize::Fixed;
	Style.HeightValue = 18.f;
	Style.Width = UiSize::Fill;
	// Painter-only node: a Rect fills with the Header colour by default, which drew a band behind the
	// heading on light themes.
	Style.Background = UiPaint::Solid(color(0.f, 0.f, 0.f, 0.f));

	const int Node = Content.Add(UiNodeKind::Rect, Parent, Style, L"");
	const std::wstring Label = UiUpper(Text);
	Content.Node(Node).SearchLabel = Text;
	Content.Node(Node).Paint = [Label](const rect& Bounds, const UiTheme& Theme, float Scale)
	{
		const float Pip = 3.f * Scale;
		const float Y = Bounds.top + Bounds.height() * 0.5f;

		renderer::draw_filled_rounded_rect(rect(Bounds.left, Y - Pip, Bounds.left + Pip * 2.f, Y + Pip), Pip, Theme.Accent);

		const float Size = LabelSize * Scale;
		const float LabelX = Bounds.left + Pip * 2.f + 9.f * Scale;
		renderer::draw_text(vec2(LabelX, Y - renderer::line_height(Size) * 0.5f), Size, text_align::left, Label.c_str(), Theme.Text);

		const float LineLeft = LabelX + renderer::measure_text(Label.c_str(), Size).width() + 9.f * Scale;
		if (Bounds.right - LineLeft > 8.f * Scale)
		{
			const float LineY = std::round(Y);
			renderer::draw_filled_rect(rect(std::round(LineLeft), LineY, Bounds.right, LineY + std::max(1.f, std::round(Scale))),
				Fade(Theme.Border, 0.55f));
		}
	};

	return Node;
}

int UiSwitchRow(PanelContent& Content, int Parent, const std::wstring& Label,
	std::function<bool()> Get, std::function<void(bool)> Set)
{
	// A Button node (so it is pressable, hoverable and searchable) whose only visuals come from the
	// painter: no label text and a fully transparent fill and border.
	UiStyle Style;
	Style.Height = UiSize::Fixed;
	Style.HeightValue = 30.f;
	Style.Width = UiSize::Fill;
	Style.Radius = 5.f;
	Style.Background = UiPaint::Solid(color(0.f, 0.f, 0.f, 0.f));
	Style.Border = UiPaint::Solid(color(0.f, 0.f, 0.f, 0.f));

	const int Node = Content.Add(UiNodeKind::Button, Parent, Style, L"");
	Content.Node(Node).SearchLabel = Label;
	Content.Node(Node).OnClick = [Get, Set]
	{
		if (Set)
			Set(!(Get && Get()));
	};
	Content.Node(Node).Paint = [Label, Get](const rect& Bounds, const UiTheme& Theme, float Scale)
	{
		const bool On = Get && Get();
		const float Size = BodySize * Scale;
		const float LabelX = Bounds.left + 8.f * Scale;
		renderer::draw_text(vec2(LabelX, Bounds.center().y - renderer::line_height(Size) * 0.5f), Size, text_align::left,
			Label.c_str(), On ? Theme.Text : Theme.Muted);

		const float TrackTop = std::round(Bounds.center().y - SwitchHeight * 0.5f * Scale);
		const float TrackRight = Bounds.right - 8.f * Scale;
		const rect Track(TrackRight - SwitchWidth * Scale, TrackTop, TrackRight, TrackTop + SwitchHeight * Scale);

		// Dotted leader from the label to the switch so long rows read as one line.
		const float Y = std::round(Bounds.center().y);
		const float Dot = std::max(1.f, std::round(Scale));
		for (float X = LabelX + renderer::measure_text(Label.c_str(), Size).width() + 10.f * Scale; X < Track.left - 10.f * Scale; X += 3.f * Scale)
			renderer::draw_filled_rect(rect(std::round(X), Y, std::round(X) + Dot, Y + Dot), Fade(Theme.Border, 0.35f));

		PaintSwitch(Track, Theme, Scale, On);
	};

	return Node;
}

int UiStatTile(PanelContent& Content, int Parent, const std::wstring& Label,
	std::function<std::wstring()> Value, UiColorRole Tone)
{
	UiStyle Style;
	Style.Height = UiSize::Fixed;
	Style.HeightValue = 54.f;
	Style.Background = UiPaint::Solid(color(0.f, 0.f, 0.f, 0.f));
	Style.Width = UiSize::Fill;
	Style.Grow = 1.f;

	const int Node = Content.Add(UiNodeKind::Rect, Parent, Style, L"");
	const std::wstring Caption = UiUpper(Label);
	Content.Node(Node).SearchLabel = Label;
	Content.Node(Node).Paint = [Caption, Value, Tone](const rect& Bounds, const UiTheme& Theme, float Scale)
	{
		const float Radius = CardRadius * Scale;
		renderer::draw_filled_rounded_rect(Bounds, Radius, Theme.Header);
		renderer::draw_rounded_rect(Bounds, Radius, 1.f * Scale, Fade(Theme.Border, 0.55f));

		const float Pad = 12.f * Scale;
		const std::wstring Text = Value ? Value() : std::wstring();
		renderer::draw_text(vec2(Bounds.left + Pad, Bounds.top + 8.f * Scale), ValueSize * Scale, text_align::left,
			Text.c_str(), UiThemeColor(Theme, Tone));
		renderer::draw_text(vec2(Bounds.left + Pad, Bounds.bottom - LabelSize * Scale - 8.f * Scale), LabelSize * Scale,
			text_align::left, Caption.c_str(), Theme.Muted);
	};

	return Node;
}

void UiPaintPill(rect Bounds, float Scale, const wchar_t* Text, color Tint)
{
	const float Radius = 5.f * Scale;
	renderer::draw_filled_rounded_rect(Bounds, Radius, Wash(Tint, 0.20f));
	renderer::draw_rounded_rect(Bounds, Radius, 1.f * Scale, Wash(Tint, 0.70f));

	if (!Text || !*Text)
		return;

	const float Size = LabelSize * Scale;
	const std::wstring Label = UiUpper(Text);
	renderer::draw_text(vec2(Bounds.center().x, Bounds.top + (Bounds.height() - renderer::line_height(Size)) * 0.5f),
		Size, text_align::center, Label.c_str(), Wash(Tint, 1.f));
}

namespace
{
	std::wstring Lower(std::wstring Value)
	{
		for (wchar_t& Character : Value)
			Character = static_cast<wchar_t>(std::towlower(Character));
		return Value;
	}
}

void UiSearchListState::Refresh(PanelContent& Content)
{
	// Case-insensitive substring filter; empty query keeps every item in order.
	View.clear();
	ViewIndex.clear();

	if (Query.empty())
	{
		View = Items;
		for (int Index = 0; Index < static_cast<int>(Items.size()); Index++)
			ViewIndex.push_back(Index);
	}
	else
	{
		const std::wstring Needle = Lower(Query);

		for (int Index = 0; Index < static_cast<int>(Items.size()); Index++)
		{
			if (Lower(Items[static_cast<size_t>(Index)]).find(Needle) != std::wstring::npos)
			{
				View.push_back(Items[static_cast<size_t>(Index)]);
				ViewIndex.push_back(Index);
			}
		}
	}

	if (View.empty())
	{
		Selected = -1;
	}
	else
	{
		Selected = Selected < 0 ? 0 : std::clamp(Selected, 0, static_cast<int>(View.size()) - 1);
	}

	if (List >= 0 && List < Content.NodeCount())
	{
		UiNode& Node = Content.Node(List);
		Node.Options = View;
		Node.Selected = Selected;
	}

	if (Count >= 0 && Count < Content.NodeCount())
	{
		Content.Node(Count).Text = std::to_wstring(View.size()) + L" of " + std::to_wstring(Items.size()) + L" shown";
	}
}

void UiSearchListState::SetItems(PanelContent& Content, std::vector<std::wstring> NewItems)
{
	Items = std::move(NewItems);
	Selected = -1;
	Refresh(Content);
}

void UiSearchListState::SetQuery(PanelContent& Content, const std::wstring& NewQuery)
{
	Query = NewQuery;
	Selected = -1;
	Refresh(Content);

	// The owner wants to react to the new first match (or to an empty result) on every edit.
	if (OnSelect)
		OnSelect(Selected);
}

int UiSearchList(PanelContent& Content, int Parent, UiSearchListState& State,
	const std::wstring& Placeholder, float Height, std::function<void(int)> OnSelect)
{
	State.OnSelect = std::move(OnSelect);

	PanelContent* Panel = &Content;
	State.Input = Content.Input(Parent, State.Query,
		[Panel, &State](const std::wstring& Value) { State.SetQuery(*Panel, Value); }, Placeholder);

	State.List = Content.ListBox(Parent, {}, -1, [&State](int Index)
	{
		State.Selected = Index;

		if (State.OnSelect)
			State.OnSelect(Index);
	}, Height);

	State.Count = Content.Text(Parent, L"", 10.f);
	Content.Node(State.Count).Style.TextColor = UiPaint::RolePaint(UiColorRole::Muted);

	State.Selected = -1;
	State.Refresh(Content);
	return State.List;
}

void UiPaintRing(vec2 Centre, float Radius, const UiTheme& Theme, float Scale, float Fraction, const wchar_t* Caption)
{
	// Track as two fills (border ring, panel centre), then the accent arc on top.
	renderer::draw_filled_circle(Centre, Radius, Theme.Border);
	renderer::draw_filled_circle(Centre, Radius - 2.5f * Scale, Wash(Theme.Panel, 1.f));

	Fraction = std::clamp(Fraction, 0.f, 1.f);
	if (Fraction > 0.01f)
	{
		std::vector<vec2> Points;
		const int Steps = 32;
		const float Sweep = 6.2831853f * Fraction;
		Points.reserve(Steps + 1);

		for (int Step = 0; Step <= Steps; Step++)
		{
			const float Angle = -1.5707964f + Sweep * (static_cast<float>(Step) / Steps);
			Points.push_back(vec2(Centre.x + std::cos(Angle) * (Radius - 1.5f * Scale),
				Centre.y + std::sin(Angle) * (Radius - 1.5f * Scale)));
		}

		renderer::draw_polyline(Points, 3.f * Scale, Theme.Accent);
	}

	if (Caption && *Caption)
	{
		const float Size = BodySize * Scale;
		renderer::draw_text(vec2(Centre.x, Centre.y - renderer::line_height(Size) * 0.5f), Size, text_align::center, Caption, Theme.Text);
	}
}
