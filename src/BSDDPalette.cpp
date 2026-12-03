#include "BSDDPalette.hpp"
#include "ArchicadModelService.hpp"

#include <chrono>
#include <utility>

static const GS::Guid paletteGuid("{A1D8F7F2-3D56-4D98-90B1-0C8F7D2E4B11}");

GS::Ref<BSDDPalette> BSDDPalette::instance;

static GSErrCode NotificationHandler(API_NotifyEventID notifID, Int32 /*param*/)
{
	switch (notifID) {
	case APINotify_Quit:
		BSDDPalette::DestroyInstance();
		break;

	default:
		break;
	}

	return NoError;
}

static GS::UniString ToLowerCopy(const GS::UniString& input)
{
	GS::UniString result = input;
	result.ToLowerCase();
	return result;
}

static void AppendMetadataLine(GS::Array<GS::UniString>& lines, const GS::UniString& label, const GS::UniString& value)
{
	if (value.IsEmpty()) {
		return;
	}

	GS::UniString line = label;
	line.Append(": ");
	line.Append(value);
	lines.Push(line);
}

static std::string ToUtf8(const GS::UniString& value)
{
	const auto text = value.ToCStr(CC_UTF8);
	return std::string(text.ToStringView());
}

BSDDPalette::BSDDPalette() :
	DG::Palette(ACAPI_GetOwnResModule(), BSDDPaletteResId, ACAPI_GetOwnResModule(), paletteGuid),
	topSeparator(GetReference(), TopSeparatorId),
	bottomSeparator(GetReference(), BottomSeparatorId),
	searchEdit(GetReference(), SearchEditId),
	dictionaryFilterEdit(GetReference(), DictionaryFilterEditId),
	dictionaryContext(GetReference(), DictionaryContextId),
	resultsCaption(GetReference(), ResultsCaptionId),
	resultsList(GetReference(), ResultsListId),
	metadataCaption(GetReference(), MetadataCaptionId),
	metadataList(GetReference(), MetadataListId),
	classDetails(*this, metadataList.GetRect(), DG::MultiLineEdit::HVScroll,
		DG::EditControl::Frame, DG::EditControl::Update, DG::EditControl::ReadOnly),
	statusText(GetReference(), StatusTextId),
	searchButton(GetReference(), SearchButtonId),
	clearButton(GetReference(), ClearButtonId),
	hideButton(GetReference(), HideButtonId),
	dictionariesButton(GetReference(), DictionariesButtonId),
	moreButton(GetReference(), MoreButtonId),
	applyClassificationButton(GetReference(), ApplyClassificationButtonId),
	showAssignmentsButton(GetReference(), ShowAssignmentsButtonId),
	modelSelectionCaption(GetReference(), ModelSelectionCaptionId)
{
	ACAPI_ProjectOperation_CatchProjectEvent(APINotify_Quit, NotificationHandler);

	Attach(*this);
	resultsList.Attach(*this);
	searchEdit.Attach(*this);
	dictionaryFilterEdit.Attach(*this);
	searchButton.Attach(*this);
	clearButton.Attach(*this);
	hideButton.Attach(*this);

	dictionariesButton.Attach(*this);
	moreButton.Attach(*this);
	applyClassificationButton.Attach(*this);
	showAssignmentsButton.Attach(*this);
	selectionObserverInstalled = ACAPI_Notification_CatchSelectionChange(OnModelSelectionChanged) == NoError;

	SetView(ResultMode::None);
	UpdateSearchControls();
	EnableIdleEvent(true);
	BeginEventProcessing();
}

BSDDPalette::~BSDDPalette()
{
	if (selectionObserverInstalled) {
		ACAPI_Notification_CatchSelectionChange(nullptr);
	}
	showAssignmentsButton.Detach(*this);
	applyClassificationButton.Detach(*this);
	moreButton.Detach(*this);
	dictionariesButton.Detach(*this);
	hideButton.Detach(*this);
	clearButton.Detach(*this);
	searchButton.Detach(*this);
	dictionaryFilterEdit.Detach(*this);
	searchEdit.Detach(*this);
	resultsList.Detach(*this);
	Detach(*this);

	EndEventProcessing();
}

bool BSDDPalette::HasInstance()
{
	return instance != nullptr;
}

void BSDDPalette::CreateInstance()
{
	DBASSERT(!HasInstance());
	instance = new BSDDPalette();
	ACAPI_KeepInMemory(true);
}

BSDDPalette& BSDDPalette::GetInstance()
{
	DBASSERT(HasInstance());
	return *instance;
}

void BSDDPalette::DestroyInstance()
{
	instance = nullptr;
}

void BSDDPalette::SetMenuItemCheckedState(bool isChecked)
{
	API_MenuItemRef itemRef{};
	GSFlags itemFlags{};

	itemRef.menuResID = BSDDPaletteMenuResId;
	itemRef.itemIndex = BSDDPaletteMenuItemIndex;

	ACAPI_MenuItem_GetMenuItemFlags(&itemRef, &itemFlags);

	if (isChecked) {
		itemFlags |= API_MenuItemChecked;
	}
	else {
		itemFlags &= ~API_MenuItemChecked;
	}

	ACAPI_MenuItem_SetMenuItemFlags(&itemRef, &itemFlags);
}

void BSDDPalette::EnsureDictionariesLoaded()
{
	if (!currentDictionaries.IsEmpty() || dictionaryFuture.valid()) {
		return;
	}

	SetView(ResultMode::None);
	ClearResultsList();
	ClearMetadataList();
	statusText.SetText("Loading dictionaries...");
	UpdateSearchControls();

	try {
		dictionaryFuture = std::async(std::launch::async, [] {
			DictionaryReply reply;
			try {
				reply.success = BSDDService::TryLoadDictionaries(reply.dictionaries, reply.errorMessage, 1000);
			}
			catch (...) {
				reply.errorMessage = "Dictionary loading could not be completed.";
			}
			return reply;
		});
	}
	catch (...) {
		statusText.SetText("Could not start loading dictionaries. Use Dictionaries to retry.");
	}
	UpdateSearchControls();
}

void BSDDPalette::CheckLoadedDictionaries()
{
	if (!IsVisible() || !dictionaryFuture.valid() ||
		dictionaryFuture.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
		return;
	}

	DictionaryReply reply = dictionaryFuture.get();
	if (!reply.success) {
		statusText.SetText("Could not load dictionaries. Use Dictionaries to retry.");
		SetMetadataLines({ reply.errorMessage });
		UpdateSearchControls();
		return;
	}

	currentDictionaries = std::move(reply.dictionaries);
	SetView(ResultMode::Dictionaries);
	ApplyDictionaryFilter();
}

void BSDDPalette::ClearResultsList()
{
	resultsList.DeleteItem(DG::ListBox::AllItems);
}

void BSDDPalette::ClearMetadataList()
{
	metadataList.DeleteItem(DG::ListBox::AllItems);
}

const BSDDService::DictionaryInfo* BSDDPalette::GetSelectedDictionary() const
{
	if (!selectedDictionaryIndex.has_value()) {
		return nullptr;
	}
	return &currentDictionaries[*selectedDictionaryIndex];
}

void BSDDPalette::UpdateSearchControls()
{
	const auto* dictionary = GetSelectedDictionary();
	GS::UniString context = "Select a dictionary";
	if (dictionary != nullptr) {
		context = "Dictionary: " + dictionary->displayName;
	}
	dictionaryContext.SetText(context);

	searchButton.SetStatus(!dictionaryFuture.valid());
	dictionariesButton.SetStatus(!dictionaryFuture.valid() &&
		(currentMode != ResultMode::Dictionaries || currentDictionaries.IsEmpty()));
	moreButton.SetStatus(CanLoadMore());

	if (currentMode == ResultMode::Classes) {
		GS::UniString caption = "Classes (" + GS::ValueToUniString(currentSearchResults.GetSize());
		if (currentSearchResults.GetSize() != totalClassCount) {
			caption.Append(" / " + GS::ValueToUniString(totalClassCount));
		}
		resultsCaption.SetText(caption + ")");
	}
	else {
		resultsCaption.SetText("Dictionaries (" + GS::ValueToUniString(visibleDictionaryIndexes.GetSize()) + ")");
	}
}

bool BSDDPalette::CanLoadMore() const
{
	if (currentMode != ResultMode::Classes || isSearching || nextClassOffset >= totalClassCount) {
		return false;
	}

	GS::UniString query = searchEdit.GetText();
	query.Trim();
	return query == activeSearchText;
}

void BSDDPalette::SetView(ResultMode mode)
{
	currentMode = mode;
	ShowNormalMetadata();
}

void BSDDPalette::ShowNormalMetadata()
{
	showingModelDetails = false;
	const bool showClasses = currentMode == ResultMode::Classes;
	metadataList.SetVisibility(!showClasses);
	classDetails.SetVisibility(showClasses);
	metadataCaption.SetText(showClasses ? "Class metadata" : "Dictionary metadata");
}

void BSDDPalette::BrowseDictionaries()
{
	InvalidateSearch();
	currentSearchResults.Clear();
	displayedClassUris.Clear();
	if (currentDictionaries.IsEmpty()) {
		EnsureDictionariesLoaded();
		return;
	}

	SetView(ResultMode::Dictionaries);
	ApplyDictionaryFilter();
}

void BSDDPalette::ApplyDictionaryFilter()
{
	const auto previousDictionary = selectedDictionaryIndex;
	ClearResultsList();
	visibleDictionaryIndexes.Clear();

	const GS::UniString filterText = ToLowerCopy(dictionaryFilterEdit.GetText());
	short previousRow = 0;
	for (UIndex i = 0; i < currentDictionaries.GetSize(); ++i) {
		GS::UniString candidate = currentDictionaries[i].displayName;
		candidate.Append(" ");
		candidate.Append(currentDictionaries[i].uri);
		candidate = ToLowerCopy(candidate);

		if (filterText.IsEmpty() || candidate.Contains(filterText)) {
			visibleDictionaryIndexes.Push(i);
			resultsList.AppendItem();
			resultsList.SetTabItemText(DG::ListBox::BottomItem, 1, currentDictionaries[i].displayName);
			if (previousDictionary == i) {
				previousRow = resultsList.GetItemCount();
			}
		}
	}

	if (visibleDictionaryIndexes.IsEmpty()) {
		selectedDictionaryIndex.reset();
		statusText.SetText("No dictionaries match the filter.");
	}
	else {
		resultsList.SelectItem(previousRow > 0 ? previousRow : 1);
		statusText.SetText("");
	}
	UpdateDetailsFromSelection();
	UpdateSearchControls();
}

void BSDDPalette::SetMetadataLines(const GS::Array<GS::UniString>& lines)
{
	ClearMetadataList();

	for (UIndex i = 0; i < lines.GetSize(); ++i) {
		metadataList.AppendItem();
		metadataList.SetTabItemText(DG::ListBox::BottomItem, 1, lines[i]);
	}
}

void BSDDPalette::ShowSearchResultMetadata(const BSDDService::SearchResult& item)
{
	GS::Array<GS::UniString> lines;
	AppendMetadataLine(lines, "Name", item.name);
	AppendMetadataLine(lines, "Code", item.code);
	AppendMetadataLine(lines, "ReferenceCode", item.referenceCode);
	AppendMetadataLine(lines, "URI", item.uri);
	AppendMetadataLine(lines, "ClassType", item.classType);

	const auto* dictionary = GetSelectedDictionary();
	GS::UniString dictionaryName = item.dictionaryName;
	if (dictionaryName.IsEmpty() && dictionary != nullptr) {
		dictionaryName = dictionary->name;
	}
	AppendMetadataLine(lines, "DictionaryName", dictionaryName);
	AppendMetadataLine(lines, "DictionaryURI", item.dictionaryUri);
	for (const auto& field : item.additionalMetadata) {
		AppendMetadataLine(lines, field.name, field.value);
	}
	SetDetailsText(lines);
}

void BSDDPalette::SetDetailsText(const GS::Array<GS::UniString>& lines)
{
	GS::UniString text;
	for (const auto& line : lines) {
		if (!text.IsEmpty()) {
			text.Append("\r\n");
		}
		text.Append(line);
	}
	classDetails.SetText(text);
}

void BSDDPalette::ShowDictionaryMetadata(const BSDDService::DictionaryInfo& item)
{
	GS::Array<GS::UniString> lines;

	AppendMetadataLine(lines, "Name", item.name);
	AppendMetadataLine(lines, "Version", item.version);
	AppendMetadataLine(lines, "Identifier (URI)", item.uri);
	AppendMetadataLine(lines, "Organization", item.organizationNameOwner);
	AppendMetadataLine(lines, "Organization code", item.organizationCodeOwner);
	AppendMetadataLine(lines, "Release date", item.releaseDate);
	AppendMetadataLine(lines, "Code", item.code);
	AppendMetadataLine(lines, "Primary language", item.defaultLanguageCode);
	AppendMetadataLine(lines, "Status", item.status);
	AppendMetadataLine(lines, "License", item.license);
	AppendMetadataLine(lines, "License URL", item.licenseUrl);
	AppendMetadataLine(lines, "Quality Assurance Procedure", item.qualityAssuranceProcedure);
	AppendMetadataLine(lines, "Quality Assurance Procedure URL", item.qualityAssuranceProcedureUrl);
	AppendMetadataLine(lines, "Available languages", item.availableLanguagesText);
	AppendMetadataLine(lines, "Last updated", item.lastUpdatedUtc);
	AppendMetadataLine(lines, "More info", item.moreInfoUrl);

	if (lines.IsEmpty()) {
		lines.Push("No item selected.");
	}

	SetMetadataLines(lines);
}

void BSDDPalette::ClearMetadata()
{
	if (currentMode == ResultMode::Classes) {
		classDetails.SetText("");
	}
	else {
		SetMetadataLines({ "No item selected." });
	}
}

void BSDDPalette::UpdateDetailsFromSelection()
{
	if (showingModelDetails) {
		ShowNormalMetadata();
	}
	const short selectedRow = resultsList.GetSelectedItem();
	if (selectedRow > 0) {
		const UIndex row = static_cast<UIndex>(selectedRow - 1);
		if (currentMode == ResultMode::Classes && row < currentSearchResults.GetSize()) {
			ShowSearchResultMetadata(currentSearchResults[row]);
			return;
		}
		if (currentMode == ResultMode::Dictionaries && row < visibleDictionaryIndexes.GetSize()) {
			selectedDictionaryIndex = visibleDictionaryIndexes[row];
			ShowDictionaryMetadata(*GetSelectedDictionary());
			UpdateSearchControls();
			return;
		}
	}

	if (currentMode == ResultMode::Dictionaries) {
		selectedDictionaryIndex.reset();
		UpdateSearchControls();
	}
	ClearMetadata();
}

void BSDDPalette::RunSearch()
{
	const auto* dictionary = GetSelectedDictionary();
	if (dictionary == nullptr || dictionary->uri.IsEmpty()) {
		statusText.SetText("Select a dictionary with a URI.");
		return;
	}

	GS::UniString query = searchEdit.GetText();
	query.Trim();
	if (query.IsEmpty()) {
		statusText.SetText("Enter a search term.");
		return;
	}

	activeSearchText = std::move(query);
	totalClassCount = 0;
	nextClassOffset = 0;
	currentSearchResults.Clear();
	displayedClassUris.Clear();
	SetView(ResultMode::Classes);
	ClearResultsList();
	ClearMetadata();
	QueueSearch(0);
}

void BSDDPalette::QueueSearch(UInt32 offset)
{
	const auto* dictionary = GetSelectedDictionary();
	if (dictionary == nullptr) {
		return;
	}

	pendingSearch = SearchRequest { dictionary->uri, activeSearchText, offset, ++searchGeneration };
	isSearching = true;
	statusText.SetText(offset == 0 ? "Searching..." : "Loading more classes...");
	UpdateSearchControls();
	LaunchPendingSearch();
}

void BSDDPalette::LaunchPendingSearch()
{
	if (!pendingSearch.has_value() || searchFuture.valid()) {
		return;
	}

	SearchRequest request = std::move(*pendingSearch);
	pendingSearch.reset();
	try {
		searchFuture = std::async(std::launch::async, [request = std::move(request)] {
			SearchReply reply;
			reply.generation = request.generation;
			try {
				reply.success = BSDDService::TrySearchInDictionary(request.dictionaryUri, request.query,
					request.offset, reply.page, reply.errorMessage);
			}
			catch (...) {
				reply.errorMessage = "Search could not be completed.";
			}
			return reply;
		});
	}
	catch (...) {
		isSearching = false;
		statusText.SetText("Could not start the search. Try again.");
		UpdateSearchControls();
	}
}

void BSDDPalette::ApplySearchReply(SearchReply&& reply)
{
	isSearching = false;
	if (!reply.success) {
		statusText.SetText(reply.errorMessage);
		UpdateSearchControls();
		return;
	}

	totalClassCount = reply.page.totalCount;
	nextClassOffset = reply.page.offset + reply.page.count;
	statusText.SetText(totalClassCount == 0 ? "No matching classes." : "");

	for (auto& item : reply.page.classes) {
		if (displayedClassUris.Contains(item.uri)) {
			continue;
		}
		if (!resultsList.AppendItem()) {
			statusText.SetText("The palette cannot display more rows.");
			nextClassOffset = totalClassCount;
			break;
		}
		displayedClassUris.Add(item.uri);
		resultsList.SetTabItemText(DG::ListBox::BottomItem, 1, item.name.IsEmpty() ? item.uri : item.name);
		currentSearchResults.Push(std::move(item));
	}

	if (!currentSearchResults.IsEmpty() && resultsList.GetSelectedItem() <= 0) {
		resultsList.SelectItem(1);
	}
	UpdateDetailsFromSelection();
	UpdateSearchControls();
}

void BSDDPalette::InvalidateSearch()
{
	++searchGeneration;
	pendingSearch.reset();
	isSearching = false;
}

void BSDDPalette::ClearResults()
{
	searchEdit.SetText("");
	dictionaryFilterEdit.SetText("");
	BrowseDictionaries();
}

GSErrCode BSDDPalette::OnModelSelectionChanged(const API_Neig*)
{
	if (HasInstance()) {
		GetInstance().modelSelectionDirty = true;
	}
	return NoError;
}

void BSDDPalette::UpdateModelSelection()
{
	modelSelectionDirty = false;
	USize count = 0;
	if (ArchicadModelService::GetSelectionCount(count) == NoError) {
		modelSelectionCaption.SetText("Selected: " + GS::ValueToUniString(count));
	}
	else {
		modelSelectionCaption.SetText("Selected: unknown");
	}
}

void BSDDPalette::ShowModelDetails(const GS::UniString& caption, const GS::Array<GS::UniString>& lines)
{
	showingModelDetails = true;
	metadataList.Hide();
	classDetails.Show();
	metadataCaption.SetText(caption);
	SetDetailsText(lines);
}

void BSDDPalette::ApplySelectedClassification()
{
	UpdateModelSelection();
	const short selectedRow = resultsList.GetSelectedItem();
	const auto* dictionary = GetSelectedDictionary();
	if (currentMode != ResultMode::Classes || selectedRow <= 0 ||
		static_cast<UIndex>(selectedRow - 1) >= currentSearchResults.GetSize() || dictionary == nullptr) {
		statusText.SetText("Select a class from the bSDD search results.");
		return;
	}

	const auto& selectedClass = currentSearchResults[static_cast<UIndex>(selectedRow - 1)];
	if (selectedClass.dictionaryUri != dictionary->uri) {
		statusText.SetText("The selected class and dictionary URI do not match.");
		return;
	}
	for (const auto& entry : currentDictionaries) {
		if (entry.uri == dictionary->uri && entry.version != dictionary->version) {
			statusText.SetText("The API cannot distinguish editions for this dictionary URI.");
			return;
		}
	}

	const BSDDModel::ClassificationConcept classification {
		.dictionaryName = ToUtf8(selectedClass.dictionaryName.IsEmpty() ? dictionary->name : selectedClass.dictionaryName),
		.dictionaryUri = ToUtf8(selectedClass.dictionaryUri),
		.dictionaryCode = ToUtf8(dictionary->code),
		.dictionaryVersion = ToUtf8(dictionary->version),
		.organizationName = ToUtf8(dictionary->organizationNameOwner),
		.organizationCode = ToUtf8(dictionary->organizationCodeOwner),
		.className = ToUtf8(selectedClass.name),
		.classCode = ToUtf8(selectedClass.code),
		.referenceCode = ToUtf8(selectedClass.referenceCode),
		.classUri = ToUtf8(selectedClass.uri),
		.classType = ToUtf8(selectedClass.classType)
	};

	const auto report = ArchicadModelService::AssignToSelection(classification);
	if (!report.error.IsEmpty()) {
		statusText.SetText(report.error);
		GS::Array<GS::UniString> lines { report.error };
		for (const auto& outcome : report.outcomes) {
			using ArchicadModelService::AssignmentState;
			GS::UniString message;
			switch (outcome.state) {
			case AssignmentState::AlreadyAssigned: message = "Already assigned"; break;
			case AssignmentState::Written: message = "New assignment found after the error"; break;
			case AssignmentState::Unverified: message = "Result could not be verified"; break;
			case AssignmentState::NotWritten: message = "No new assignment"; break;
			}
			AppendMetadataLine(lines, APIGuidToString(outcome.guid), message);
			AppendMetadataLine(lines, "Details", outcome.detail);
		}
		ShowModelDetails("Assignment report", lines);
		return;
	}

	USize written = 0;
	USize alreadyAssigned = 0;
	for (const auto& outcome : report.outcomes) {
		written += outcome.state == ArchicadModelService::AssignmentState::Written;
		alreadyAssigned += outcome.state == ArchicadModelService::AssignmentState::AlreadyAssigned;
	}
	ShowAssignedClassifications();
	statusText.SetText("Assigned to " + GS::ValueToUniString(written) + " element(s). Already assigned: " +
		GS::ValueToUniString(alreadyAssigned) + ".");
}

void BSDDPalette::ShowAssignedClassifications()
{
	UpdateModelSelection();
	statusText.SetText("");
	std::vector<ArchicadModelService::SelectedElement> elements;
	GS::UniString error;
	if (!ArchicadModelService::ReadSelectedElements(elements, error)) {
		ShowModelDetails("Assigned classifications", { error });
		return;
	}
	if (elements.empty()) {
		ShowModelDetails("Assigned classifications", { "Select at least one model element." });
		return;
	}

	GS::Array<GS::UniString> lines;
	for (const auto& element : elements) {
		if (!lines.IsEmpty()) {
			lines.Push("");
		}
		AppendMetadataLine(lines, "Element GUID", APIGuidToString(element.guid));
		AppendMetadataLine(lines, "Element type", element.typeName);
		AppendMetadataLine(lines, "Element ID", element.elementId);
		if (element.bsddAssignmentsRead && element.bsddAssignments.empty()) {
			lines.Push("No bSDD assignments.");
		}
		for (const auto& entry : element.bsddAssignments) {
			const auto& item = entry.classification;
			lines.Push("");
			AppendMetadataLine(lines, "Class name", GS::UniString(item.className, CC_UTF8));
			AppendMetadataLine(lines, "Class URI", GS::UniString(item.classUri, CC_UTF8));
			AppendMetadataLine(lines, "Code", GS::UniString(item.classCode, CC_UTF8));
			AppendMetadataLine(lines, "ReferenceCode", GS::UniString(item.referenceCode, CC_UTF8));
			AppendMetadataLine(lines, "Class type", GS::UniString(item.classType, CC_UTF8));
			AppendMetadataLine(lines, "Dictionary", GS::UniString(item.dictionaryName, CC_UTF8));
			AppendMetadataLine(lines, "Dictionary version", GS::UniString(item.dictionaryVersion, CC_UTF8));
			AppendMetadataLine(lines, "Dictionary URI", GS::UniString(item.dictionaryUri, CC_UTF8));
			AppendMetadataLine(lines, "Dictionary code", GS::UniString(item.dictionaryCode, CC_UTF8));
			AppendMetadataLine(lines, "Organization", GS::UniString(item.organizationName, CC_UTF8));
			AppendMetadataLine(lines, "Organization code", GS::UniString(item.organizationCode, CC_UTF8));
		}
		for (const auto& native : element.nativeClassifications) {
			AppendMetadataLine(lines, "Native classification", native.systemName + " " + native.systemVersion +
				" / " + native.itemId + " " + native.itemName);
		}
		for (const auto& readError : element.readErrors) {
			AppendMetadataLine(lines, "Read error", readError);
		}
	}
	ShowModelDetails("Assigned classifications", lines);
}

void BSDDPalette::Show()
{
	DG::Palette::Show();
	DG::Palette::BringToFront();
	SetMenuItemCheckedState(true);

	EnsureDictionariesLoaded();
	UpdateSearchControls();
	UpdateModelSelection();
}

void BSDDPalette::Hide()
{
	if (isSearching) {
		InvalidateSearch();
		statusText.SetText("Search interrupted. Try again.");
		UpdateSearchControls();
	}
	DG::Palette::Hide();
	SetMenuItemCheckedState(false);
}

void BSDDPalette::ButtonClicked(const DG::ButtonClickEvent& ev)
{
	if (ev.GetSource() == &applyClassificationButton) {
		ApplySelectedClassification();
		return;
	}
	if (ev.GetSource() == &showAssignmentsButton) {
		ShowAssignedClassifications();
		return;
	}
	if (ev.GetSource() == &searchButton) {
		RunSearch();
		return;
	}

	if (ev.GetSource() == &dictionariesButton) {
		BrowseDictionaries();
		return;
	}

	if (ev.GetSource() == &moreButton) {
		if (CanLoadMore()) {
			QueueSearch(nextClassOffset);
		}
		return;
	}

	if (ev.GetSource() == &clearButton) {
		ClearResults();
		return;
	}

	if (ev.GetSource() == &hideButton) {
		Hide();
		return;
	}
}

void BSDDPalette::ListBoxSelectionChanged(const DG::ListBoxSelectionEvent& ev)
{
	if (ev.GetSource() == &resultsList) {
		UpdateDetailsFromSelection();
	}
}

void BSDDPalette::TextEditChanged(const DG::TextEditChangeEvent& ev)
{
	if (ev.GetSource() == &dictionaryFilterEdit && currentMode != ResultMode::None) {
		BrowseDictionaries();
	}
	else if (ev.GetSource() == &searchEdit) {
		UpdateSearchControls();
	}
}

void BSDDPalette::PanelIdle(const DG::PanelIdleEvent&)
{
	if (modelSelectionDirty && IsVisible()) {
		UpdateModelSelection();
	}
	CheckLoadedDictionaries();
	if (searchFuture.valid() && searchFuture.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
		SearchReply reply = searchFuture.get();
		if (reply.generation == searchGeneration && currentMode == ResultMode::Classes) {
			ApplySearchReply(std::move(reply));
		}
	}
	LaunchPendingSearch();
}

void BSDDPalette::PanelResized(const DG::PanelResizeEvent& ev)
{
	short dh = ev.GetHorizontalChange();
	short dv = ev.GetVerticalChange();

	if (dh == 0 && dv == 0) {
		return;
	}

	BeginMoveResizeItems();

	topSeparator.Resize(dh, 0);

	searchEdit.Resize(dh, 0);
	dictionaryFilterEdit.Resize(dh, 0);
	dictionaryContext.Resize(dh, 0);

	resultsCaption.Resize(dh, 0);
	resultsList.Resize(dh, dv);

	bottomSeparator.Move(0, dv);
	bottomSeparator.Resize(dh, 0);

	metadataCaption.Move(0, dv);
	metadataCaption.Resize(dh, 0);

	metadataList.Move(0, dv);
	metadataList.Resize(dh, 0);
	classDetails.Move(0, dv);
	classDetails.Resize(dh, 0);
	statusText.Move(0, dv);
	statusText.Resize(dh, 0);

	// PRZYCISKI: tylko pionowo, bez przesuwania w poziomie
	searchButton.Move(0, dv);
	clearButton.Move(0, dv);
	hideButton.Move(0, dv);
	dictionariesButton.Move(0, dv);
	moreButton.Move(0, dv);
	applyClassificationButton.Move(0, dv);
	showAssignmentsButton.Move(0, dv);
	modelSelectionCaption.Move(0, dv);

	EndMoveResizeItems();
}

void BSDDPalette::PanelCloseRequested(const DG::PanelCloseRequestEvent&, bool* accepted)
{
	Hide();
	*accepted = true;
}

GSErrCode BSDDPalette::PaletteControlCallBack(Int32, API_PaletteMessageID messageID, GS::IntPtr param)
{
	switch (messageID) {
	case APIPalMsg_OpenPalette:
		if (!HasInstance()) {
			CreateInstance();
		}
		GetInstance().Show();
		break;

	case APIPalMsg_ClosePalette:
		if (HasInstance()) {
			GetInstance().Hide();
		}
		break;

	case APIPalMsg_HidePalette_Begin:
		if (HasInstance() && GetInstance().IsVisible()) {
			GetInstance().Hide();
		}
		break;

	case APIPalMsg_HidePalette_End:
		if (HasInstance() && !GetInstance().IsVisible()) {
			GetInstance().Show();
		}
		break;

	case APIPalMsg_DisableItems_Begin:
		if (HasInstance() && GetInstance().IsVisible()) {
			GetInstance().DisableItems();
		}
		break;

	case APIPalMsg_DisableItems_End:
		if (HasInstance() && GetInstance().IsVisible()) {
			GetInstance().EnableItems();
			GetInstance().UpdateSearchControls();
		}
		break;

	case APIPalMsg_IsPaletteVisible:
		*(reinterpret_cast<bool*> (param)) = HasInstance() && GetInstance().IsVisible();
		break;

	default:
		break;
	}

	return NoError;
}

GSErrCode BSDDPalette::RegisterPaletteControlCallBack()
{
	return ACAPI_RegisterModelessWindow(
		GS::CalculateHashValue(paletteGuid),
		PaletteControlCallBack,
		API_PalEnabled_FloorPlan +
		API_PalEnabled_Section +
		API_PalEnabled_Elevation +
		API_PalEnabled_InteriorElevation +
		API_PalEnabled_3D +
		API_PalEnabled_Detail +
		API_PalEnabled_Worksheet +
		API_PalEnabled_Layout +
		API_PalEnabled_DocumentFrom3D,
		GSGuid2APIGuid(paletteGuid)
	);
}
