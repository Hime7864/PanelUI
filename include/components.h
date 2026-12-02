#pragma once

// Theme-driven composite components built on PanelContent: raised cards with a heading, switch rows,
// stat tiles, plus painters for custom rows (pills, progress rings). Every colour is resolved from
// the UiTheme passed at paint time, so these follow theme switches, glass and colour edits exactly
// like the built-in widgets. Nothing here carries a literal colour.

#include "framework.h"

#include <functional>
#include <string>

// Resolves a theme role to its colour (the same mapping UiPaint::RolePaint uses).
color UiThemeColor(const UiTheme& Theme, UiColorRole Role);

// Raised card: a vertical container painted as a surface above the panel (shadow, slightly lifted
// fill, top sheen and outline). Returns the container node; add children to it.
int UiCard(PanelContent& Content, int Parent, float Padding = 12.f, float Gap = 8.f);

// Card caption: accent pip, small-caps label and a hairline out to the card edge. Searchable.
int UiCardHeading(PanelContent& Content, int Parent, const std::wstring& Text);

// Full-width row with the label on the left and a switch on the right. Get is read every frame, so
// the row always shows the model's state; a click calls Set with the toggled value.
int UiSwitchRow(PanelContent& Content, int Parent, const std::wstring& Label,
	std::function<bool()> Get, std::function<void(bool)> Set);

// Metric tile: a large value over a small-caps label. Value is read every frame; Tone colours it.
int UiStatTile(PanelContent& Content, int Parent, const std::wstring& Label,
	std::function<std::wstring()> Value, UiColorRole Tone = UiColorRole::Text);

// Small-caps badge in Tint (typically UiThemeColor(Theme, UiColorRole::Accent)) for Paint callbacks.
void UiPaintPill(rect Bounds, float Scale, const wchar_t* Text, color Tint);

// Progress ring (accent arc over a border track) with an optional centred caption, for Paint callbacks.
void UiPaintRing(vec2 Centre, float Radius, const UiTheme& Theme, float Scale, float Fraction, const wchar_t* Caption);

// A searchable option list: input + filtered ListBox + "n of m shown" line. The caller owns the
// state and keeps it alive with the panel. Set Items before the first build; afterwards use
// SetItems / SetQuery, which re-filter and refresh the nodes. OnSelect receives an index into View.
struct UiSearchListState
{
	std::vector<std::wstring> Items;
	std::vector<std::wstring> View;
	// Index into Items for each View row, so callers with parallel data can resolve a selection.
	std::vector<int> ViewIndex;
	std::wstring Query;
	int Input = -1;
	int List = -1;
	int Count = -1;
	int Selected = -1;
	std::function<void(int)> OnSelect;

	// Selected entry, or null when the filter matched nothing.
	const std::wstring* Current() const
	{
		return Selected >= 0 && Selected < static_cast<int>(View.size()) ? &View[static_cast<size_t>(Selected)] : nullptr;
	}

	void Refresh(PanelContent& Content);
	void SetItems(PanelContent& Content, std::vector<std::wstring> NewItems);
	void SetQuery(PanelContent& Content, const std::wstring& NewQuery);
};

// Builds the search input, list and count under Parent and returns the list node.
int UiSearchList(PanelContent& Content, int Parent, UiSearchListState& State,
	const std::wstring& Placeholder, float Height = 140.f, std::function<void(int)> OnSelect = nullptr);
