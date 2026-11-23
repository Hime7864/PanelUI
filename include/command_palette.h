#pragma once

// Reusable CLI-style command field for PanelUI.
//
// One Input carries everything: its Options are the completions (shown as the input's own popup in
// Popup mode, or in a ListBox under it in Inline mode) and its Hint is the signature tooltip above
// the field. Clicking the field lists every command; typing filters by prefix. Once a command is
// recognised the tooltip shows its arguments with types, the one being typed highlighted, and the
// completions switch to that argument's choices. Up/Down select, Tab/Enter accept, Escape closes,
// Enter with no list open submits.
//
// The caller owns the CommandPalette instance and must keep it alive for the panel lifetime.

#include "framework.h"

#include <functional>
#include <string>
#include <utility>
#include <vector>

// One positional argument of a command. Its name and type are shown in the signature tooltip; Choices
// turn it into a value-completion list.
struct UiCommandArg
{
	std::wstring Name;               // placeholder name, without the angle brackets
	std::wstring Type = L"text";     // shown in the tooltip and the completion meta column
	std::wstring Detail;             // optional one-line description
	std::vector<std::wstring> Choices;

	UiCommandArg() = default;
	UiCommandArg(std::wstring InName, std::wstring InType, std::wstring InDetail = L"",
		std::vector<std::wstring> InChoices = {})
		: Name(std::move(InName))
		, Type(std::move(InType))
		, Detail(std::move(InDetail))
		, Choices(std::move(InChoices))
	{
	}
};

struct UiCommandItem
{
	std::wstring Command;   // full command, including a trailing space when it takes arguments
	std::wstring Usage;     // description shown next to the command
	std::wstring Meta;      // optional right-aligned status ("host", "off", ...)
	UiIcon Icon = UiIcon::None;
	std::vector<UiCommandArg> Args;

	UiCommandItem() = default;
	UiCommandItem(std::wstring InCommand, std::wstring InUsage, std::wstring InMeta = L"",
		UiIcon InIcon = UiIcon::None, std::vector<UiCommandArg> InArgs = {})
		: Command(std::move(InCommand))
		, Usage(std::move(InUsage))
		, Meta(std::move(InMeta))
		, Icon(InIcon)
		, Args(std::move(InArgs))
	{
	}
};

enum class CommandPaletteMode
{
	Popup,  // completions open as the input's popup
	Inline, // completions stay in a ListBox directly under the input
};

class CommandPalette
{
public:
	CommandPalette() = default;
	CommandPalette(const CommandPalette&) = delete;
	CommandPalette& operator=(const CommandPalette&) = delete;

	// Creates the input and, in Inline mode, the list under it. Returns the input node id.
	int Build(PanelContent& Content, int Parent,
		const std::vector<UiCommandItem>& Items,
		std::function<void(const std::wstring&)> Submit,
		const std::wstring& Placeholder = L"type a command...",
		CommandPaletteMode BuildMode = CommandPaletteMode::Popup);

	// Recomputes completions and the signature hint from the current text. Call it after changing
	// the field programmatically; the input callbacks already do.
	void Refresh(PanelContent& Content);

	int InputNode() const { return Input; }
	int ListNode() const { return List; }

private:
	struct Completion
	{
		std::wstring Insert;   // full field text after accepting the row
		std::wstring Label;
		std::wstring Detail;
		std::wstring Meta;
		UiIcon Icon = UiIcon::None;
	};

	void Accept(int Index);
	void Show(PanelContent& Content);

	PanelContent* Content = nullptr;
	int Input = -1;
	int List = -1;
	CommandPaletteMode Mode = CommandPaletteMode::Popup;
	std::vector<UiCommandItem> Items;
	std::vector<Completion> Completions;
	std::function<void(const std::wstring&)> OnSubmit;
};
