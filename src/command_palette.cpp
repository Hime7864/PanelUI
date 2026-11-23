#include "command_palette.h"

#include <cwctype>
#include <string>
#include <vector>

namespace
{
	std::wstring Lower(std::wstring Value)
	{
		for (wchar_t& Character : Value)
			Character = static_cast<wchar_t>(std::towlower(Character));
		return Value;
	}

	std::wstring Trim(const std::wstring& Value)
	{
		size_t Start = 0;
		size_t End = Value.size();

		while (Start < End && std::iswspace(Value[Start]))
			Start++;

		while (End > Start && std::iswspace(Value[End - 1]))
			End--;

		return Value.substr(Start, End - Start);
	}

	std::wstring InferType(const std::wstring& Name)
	{
		static const wchar_t* const Choice[] = { L"environment", L"env", L"audience" };
		static const wchar_t* const Number[] = { L"replicas", L"count", L"number" };
		const std::wstring Key = Lower(Name);

		for (const wchar_t* Item : Choice)
		{
			if (Key == Item)
				return L"choice";
		}

		for (const wchar_t* Item : Number)
		{
			if (Key == Item)
				return L"number";
		}

		return Key;
	}

	// Commands that do not spell their arguments out in `Args` get them from the `<name>`
	// placeholders of their usage line.
	std::vector<UiCommandArg> EffectiveArgs(const UiCommandItem& Item)
	{
		if (!Item.Args.empty())
			return Item.Args;

		std::vector<UiCommandArg> Result;
		size_t Offset = 0;

		while ((Offset = Item.Usage.find(L'<', Offset)) != std::wstring::npos)
		{
			const size_t End = Item.Usage.find(L'>', Offset + 1);
			if (End == std::wstring::npos)
				break;

			const std::wstring Name = Trim(Item.Usage.substr(Offset + 1, End - Offset - 1));
			Offset = End + 1;

			if (!Name.empty())
				Result.emplace_back(Name, InferType(Name));
		}

		return Result;
	}

	bool StartsWith(const std::wstring& Value, const std::wstring& Prefix)
	{
		return Lower(Value).rfind(Lower(Prefix), 0) == 0;
	}

	// Tooltip runs for a recognised command: its name, every argument as <name: type> with the slot
	// being typed highlighted and the next one in normal ink, then what to do next.
	std::vector<UiHintRun> Signature(const std::wstring& Name, const std::vector<UiCommandArg>& Args, size_t Slot)
	{
		std::vector<UiHintRun> Runs;
		Runs.push_back({ Name, UiHintTone::Normal });

		for (size_t Index = 0; Index < Args.size(); Index++)
		{
			const UiHintTone Tone = Index == Slot ? UiHintTone::Active
				: Index == Slot + 1 ? UiHintTone::Normal : UiHintTone::Muted;
			Runs.push_back({ L"<" + Args[Index].Name + L": " + Args[Index].Type + L">", Tone });
		}

		if (Args.empty())
			Runs.push_back({ L"no arguments \u00b7 Enter to run", UiHintTone::Muted });
		else if (Slot >= Args.size())
			Runs.push_back({ L"Enter to run", UiHintTone::Muted });
		else if (!Args[Slot].Detail.empty())
			Runs.push_back({ Args[Slot].Detail, UiHintTone::Muted });

		return Runs;
	}
}

int CommandPalette::Build(PanelContent& Panel, int Parent,
	const std::vector<UiCommandItem>& NewItems,
	std::function<void(const std::wstring&)> Submit,
	const std::wstring& Placeholder,
	CommandPaletteMode BuildMode)
{
	Content = &Panel;
	Items = NewItems;
	OnSubmit = std::move(Submit);
	Mode = BuildMode;
	Completions.clear();
	List = -1;

	Input = Panel.Input(Parent, L"", [this](const std::wstring& Value)
	{
		if (OnSubmit)
			OnSubmit(Value);
	}, Placeholder);

	UiNode& Field = Panel.Node(Input);
	Field.OnSelect = [this](int Index) { Accept(Index); };
	Field.OnEdit = [this](const std::wstring&)
	{
		Refresh(*Content);
		Show(*Content);
	};
	Field.OnClick = [this]
	{
		Refresh(*Content);
		Show(*Content);
	};

	if (Mode == CommandPaletteMode::Inline)
		List = Panel.ListBox(Parent, {}, -1, [this](int Index) { Accept(Index); }, 190.f);

	Refresh(Panel);
	return Input;
}

void CommandPalette::Refresh(PanelContent& Panel)
{
	if (Input < 0)
		return;

	const std::wstring Text = Panel.Node(Input).Text;
	std::vector<UiHintRun> Hint;
	Completions.clear();

	// The longest command name followed by end-of-text or a space is the recognised command, so
	// "flag on x" resolves to "flag on", not a shorter overlapping name.
	const UiCommandItem* Active = nullptr;
	std::wstring ActiveName;

	for (const UiCommandItem& Item : Items)
	{
		const std::wstring Name = Trim(Item.Command);

		if (Name.empty() || Name.size() <= ActiveName.size() || Text.size() < Name.size() || !StartsWith(Text, Name))
			continue;

		if (Text.size() == Name.size() || Text[Name.size()] == L' ')
		{
			Active = &Item;
			ActiveName = Name;
		}
	}

	const std::wstring Rest = Active ? Text.substr(ActiveName.size()) : std::wstring();

	if (Active && !Rest.empty())
	{
		// Argument mode: split what follows the command into tokens. The slot being typed is the
		// last token, or the next one when the text ends with a space.
		const std::vector<UiCommandArg> Args = EffectiveArgs(*Active);
		std::vector<size_t> Starts;
		size_t Offset = 0;

		while (Offset < Rest.size())
		{
			while (Offset < Rest.size() && Rest[Offset] == L' ')
				Offset++;

			if (Offset < Rest.size())
				Starts.push_back(Offset);

			while (Offset < Rest.size() && Rest[Offset] != L' ')
				Offset++;
		}

		const bool Trailing = Rest.back() == L' ';
		const size_t Slot = Trailing ? Starts.size() : Starts.size() - 1;
		const size_t TokenStart = Trailing ? Rest.size() : Starts.back();
		const std::wstring Token = Rest.substr(TokenStart);
		const std::wstring Before = Text.substr(0, ActiveName.size() + TokenStart);

		if (Slot < Args.size())
		{
			const UiCommandArg& Arg = Args[Slot];
			const bool More = Slot + 1 < Args.size();

			for (const std::wstring& Choice : Arg.Choices)
			{
				if (StartsWith(Choice, Token))
					Completions.push_back({ Before + Choice + (More ? L" " : L""), Choice, Arg.Detail, Arg.Type, UiIcon::None });
			}

			// A value typed out in full needs no list; Enter goes to the field instead.
			if (Completions.size() == 1 && Lower(Completions[0].Label) == Lower(Token))
				Completions.clear();
		}

		Hint = Signature(ActiveName, Args, Slot);
	}
	else
	{
		// Command mode: prefix match on the command names.
		const std::wstring Query = Trim(Text);

		for (const UiCommandItem& Item : Items)
		{
			const std::wstring Name = Trim(Item.Command);

			if (!Name.empty() && StartsWith(Name, Query))
				Completions.push_back({ Item.Command, Name, Item.Usage, Item.Meta, Item.Icon });
		}

		if (Completions.size() == 1 && Lower(Completions[0].Label) == Lower(Query))
			Completions.clear();

		if (Active)
			Hint = Signature(ActiveName, EffectiveArgs(*Active), 0); // typed exactly: first argument next
		else if (Completions.empty() && !Query.empty())
		{
			Hint.push_back({ L"no command starts with \u201c" + Query + L"\u201d", UiHintTone::Muted });
		}
	}

	UiNode& Field = Panel.Node(Input);
	Field.Hint = std::move(Hint);

	if (Mode == CommandPaletteMode::Inline)
	{
		std::vector<std::wstring> Labels;
		Labels.reserve(Completions.size());

		for (const Completion& Row : Completions)
		{
			std::wstring Label = Row.Label;

			if (!Row.Meta.empty())
				Label += L"   [" + Row.Meta + L"]";

			if (!Row.Detail.empty())
				Label += L"  \u2014  " + Row.Detail;

			Labels.push_back(std::move(Label));
		}

		// No preselected row: ListBox only reports a click on a row other than the selected one.
		UiNode& Box = Panel.Node(List);
		Box.Options = std::move(Labels);
		Box.Selected = -1;
		Box.Scroll = 0.f;
		return;
	}

	Field.Options.clear();
	Field.OptionDetails.clear();
	Field.OptionMeta.clear();
	Field.OptionIcons.clear();

	for (const Completion& Row : Completions)
	{
		Field.Options.push_back(Row.Label);
		Field.OptionDetails.push_back(Row.Detail);
		Field.OptionMeta.push_back(Row.Meta);
		Field.OptionIcons.push_back(Row.Icon);
	}

	Field.Selected = 0;
	Field.PopupScroll = 0.f;

	if (Field.Options.empty())
		Field.Open = false;
}

void CommandPalette::Show(PanelContent& Panel)
{
	if (Mode == CommandPaletteMode::Popup && Input >= 0)
		Panel.Node(Input).Open = !Panel.Node(Input).Options.empty();
}

void CommandPalette::Accept(int Index)
{
	if (!Content || Index < 0 || Index >= static_cast<int>(Completions.size()))
		return;

	const std::wstring Insert = Completions[static_cast<size_t>(Index)].Insert;

	UiNode& Field = Content->Node(Input);
	Field.Text = Insert;
	Field.Caret = static_cast<int>(Insert.size());
	Field.SelAnchor = -1;

	Content->FocusNode(Input);
	Refresh(*Content);

	// Keep completing only when the accepted row opened the next slot (it ends with a space).
	if (!Insert.empty() && Insert.back() == L' ')
		Show(*Content);
}
