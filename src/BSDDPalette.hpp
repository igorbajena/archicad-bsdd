#ifndef BSDDPALETTE_HPP
#define BSDDPALETTE_HPP

#include "APIEnvir.h"
#include "ACAPinc.h"
#include "DGModule.hpp"

#include "BSDDService.hpp"
#include "HashSet.hpp"

#include <future>
#include <optional>

#define BSDDPaletteResId 32520
#define BSDDPaletteMenuResId 32500
#define BSDDPaletteMenuItemIndex 1

class BSDDPalette final : public DG::Palette,
	public DG::PanelObserver,
	public DG::ButtonItemObserver,
	public DG::ListBoxObserver,
	public DG::TextEditBaseObserver
{
private:
	enum {
		DictionaryContextId = 2,
		TopSeparatorId = 3,
		SearchEditId = 5,
		DictionaryFilterEditId = 7,
		ResultsCaptionId = 8,
		ResultsListId = 9,
		BottomSeparatorId = 10,
		MetadataCaptionId = 11,
		MetadataListId = 12,
		StatusTextId = 13,

		SearchButtonId = 14,
		ClearButtonId = 15,
		HideButtonId = 16,
		DictionariesButtonId = 18,
		MoreButtonId = 19,
		ApplyClassificationButtonId = 20,
		ShowAssignmentsButtonId = 21,
		ModelSelectionCaptionId = 22
	};

	enum class ResultMode {
		None,
		Classes,
		Dictionaries
	};

	struct SearchRequest {
		GS::UniString dictionaryUri;
		GS::UniString query;
		UInt32 offset;
		UInt64 generation;
	};

	struct DictionaryReply {
		GS::Array<BSDDService::DictionaryInfo> dictionaries;
		GS::UniString errorMessage;
		bool success = false;
	};

	struct SearchReply {
		BSDDService::SearchPage page;
		GS::UniString errorMessage;
		UInt64 generation = 0;
		bool success = false;
	};

	static GS::Ref<BSDDPalette> instance;

	DG::Separator topSeparator;
	DG::Separator bottomSeparator;

	DG::TextEdit searchEdit;
	DG::TextEdit dictionaryFilterEdit;
	DG::LeftText dictionaryContext;
	DG::LeftText resultsCaption;
	DG::SingleSelListBox resultsList;

	DG::LeftText metadataCaption;
	DG::SingleSelListBox metadataList;
	DG::MultiLineEdit classDetails;
	DG::LeftText statusText;

	DG::Button searchButton;
	DG::Button clearButton;
	DG::Button hideButton;
	DG::Button dictionariesButton;
	DG::Button moreButton;
	DG::Button applyClassificationButton;
	DG::Button showAssignmentsButton;
	DG::LeftText modelSelectionCaption;

	GS::Array<BSDDService::SearchResult> currentSearchResults;
	GS::Array<BSDDService::DictionaryInfo> currentDictionaries;
	GS::Array<UIndex> visibleDictionaryIndexes;
	GS::HashSet<GS::UniString> displayedClassUris;
	std::optional<UIndex> selectedDictionaryIndex;

	ResultMode currentMode = ResultMode::None;
	GS::UniString activeSearchText;
	UInt32 totalClassCount = 0;
	UInt32 nextClassOffset = 0;
	UInt64 searchGeneration = 0;
	bool isSearching = false;
	std::optional<SearchRequest> pendingSearch;
	std::future<SearchReply> searchFuture;
	std::future<DictionaryReply> dictionaryFuture;
	bool selectionObserverInstalled = false;
	bool modelSelectionDirty = true;
	bool showingModelDetails = false;

	void SetMenuItemCheckedState(bool isChecked);

	void EnsureDictionariesLoaded();
	void CheckLoadedDictionaries();
	void ClearResultsList();
	void ClearMetadataList();
	void UpdateSearchControls();
	bool CanLoadMore() const;
	void SetView(ResultMode mode);
	void BrowseDictionaries();
	void ApplyDictionaryFilter();
	void UpdateDetailsFromSelection();
	const BSDDService::DictionaryInfo* GetSelectedDictionary() const;

	void RunSearch();
	void QueueSearch(UInt32 offset);
	void LaunchPendingSearch();
	void ApplySearchReply(SearchReply&& reply);
	void InvalidateSearch();
	void ClearResults();

	void UpdateModelSelection();
	void ApplySelectedClassification();
	void ShowAssignedClassifications();
	void ShowModelDetails(const GS::UniString& caption, const GS::Array<GS::UniString>& lines);
	void ShowNormalMetadata();
	void SetDetailsText(const GS::Array<GS::UniString>& lines);
	void ShowSearchResultMetadata(const BSDDService::SearchResult& item);
	void ShowDictionaryMetadata(const BSDDService::DictionaryInfo& item);
	void SetMetadataLines(const GS::Array<GS::UniString>& lines);
	void ClearMetadata();

	static GSErrCode PaletteControlCallBack(Int32 paletteId, API_PaletteMessageID messageID, GS::IntPtr param);
	static GSErrCode OnModelSelectionChanged(const API_Neig* element);

	BSDDPalette();

public:
	~BSDDPalette() override;

	static bool HasInstance();
	static void CreateInstance();
	static BSDDPalette& GetInstance();
	static void DestroyInstance();

	void Show();
	void Hide();

	void ButtonClicked(const DG::ButtonClickEvent& ev) override;
	void ListBoxSelectionChanged(const DG::ListBoxSelectionEvent& ev) override;
	void TextEditChanged(const DG::TextEditChangeEvent& ev) override;
	void PanelIdle(const DG::PanelIdleEvent& ev) override;
	void PanelResized(const DG::PanelResizeEvent& ev) override;
	void PanelCloseRequested(const DG::PanelCloseRequestEvent& ev, bool* accepted) override;

	static GSErrCode RegisterPaletteControlCallBack();
};

#endif
