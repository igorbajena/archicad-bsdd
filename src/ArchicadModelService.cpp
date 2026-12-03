#include "ArchicadModelService.hpp"

#include "ElementAssignmentStore.hpp"
#include "HashSet.hpp"

#include <algorithm>
#include <utility>

namespace {

	using BSDDModel::ClassificationConcept;
	using ArchicadModelService::AssignmentState;

	GS::UniString HostError(const char* operation, GSErrCode code)
	{
		return GS::UniString(operation) + " (Archicad error " + GS::ValueToUniString(code) + ").";
	}

	GSErrCode GetSelectedGuids(GS::HashSet<API_Guid>& elements)
	{
		elements.Clear();
		API_SelectionInfo selection {};
		GS::Array<API_Neig> neighbors;
		const GSErrCode result = ACAPI_Selection_Get(&selection, &neighbors, false);
		if (selection.marquee.coords != nullptr) {
			BMKillHandle(reinterpret_cast<GSHandle*>(&selection.marquee.coords));
		}
		if (result == APIERR_NOSEL) {
			return NoError;
		}
		if (result != NoError) {
			return result;
		}

		for (const auto& neighbor : neighbors) {
			if (neighbor.guid != APINULLGuid) {
				elements.Add(neighbor.guid);
			}
		}
		return NoError;
	}

	bool SameProject(const API_ProjectInfo& initial, const API_ProjectInfo& current)
	{
		const auto sameLocation = [](const IO::Location* first, const IO::Location* second) {
			if (first == nullptr || second == nullptr) {
				return first == second;
			}
			return *first == *second;
		};
		return initial.untitled == current.untitled && initial.teamwork == current.teamwork &&
			initial.userId == current.userId && sameLocation(initial.location, current.location) &&
			sameLocation(initial.location_team, current.location_team);
	}

	bool CheckWritable(const API_Guid& guid, bool teamwork, GS::UniString& detail)
	{
		API_Elem_Head header {};
		header.guid = guid;
		const GSErrCode result = ACAPI_Element_GetHeader(&header);
		if (result != NoError) {
			detail = HostError("Could not access element", result);
			return false;
		}
		if (header.hotlinkGuid != APINULLGuid || (!teamwork && header.lockId != 0)) {
			detail = "Element is locked or belongs to a hotlinked module.";
			return false;
		}

		UInt32 filters = APIFilt_IsEditable | APIFilt_HasAccessRight;
		if (teamwork) {
			filters |= APIFilt_InMyWorkspace;
		}
		if (!ACAPI_Element_Filter(guid, filters)) {
			detail = "Element is not editable or reserved for another user.";
			return false;
		}
		return true;
	}

	bool HasAssignment(const std::vector<ClassificationConcept>& stored, const ClassificationConcept& classification)
	{
		return std::any_of(stored.begin(), stored.end(), [&classification](const ClassificationConcept& entry) {
			return entry.HasSameIdentity(classification);
		});
	}

	void ReadNativeClassifications(ArchicadModelService::SelectedElement& element)
	{
		GS::Array<GS::Pair<API_Guid, API_Guid>> systemItemPairs;
		const GSErrCode result = ACAPI_Element_GetClassificationItems(element.guid, systemItemPairs);
		if (result != NoError) {
			element.readErrors.Push(HostError("Could not read native classifications", result));
			return;
		}

		for (const auto& pair : systemItemPairs) {
			if (pair.second == APINULLGuid) {
				continue;
			}
			API_ClassificationSystem system;
			system.guid = pair.first;
			API_ClassificationItem item;
			item.guid = pair.second;
			const GSErrCode systemResult = ACAPI_Classification_GetClassificationSystem(system);
			const GSErrCode itemResult = ACAPI_Classification_GetClassificationItem(item);
			if (systemResult != NoError || itemResult != NoError) {
				element.readErrors.Push(HostError("Could not read a native classification",
					systemResult != NoError ? systemResult : itemResult));
				continue;
			}
			element.nativeClassifications.push_back({ system.name, system.editionVersion, item.id, item.name });
		}
	}

}

namespace ArchicadModelService {

	GSErrCode GetSelectionCount(USize& count)
	{
		GS::HashSet<API_Guid> elements;
		const GSErrCode result = GetSelectedGuids(elements);
		count = elements.GetSize();
		return result;
	}

	bool ReadSelectedElements(std::vector<SelectedElement>& elements, GS::UniString& error)
	{
		elements.clear();
		error.Clear();
		GS::HashSet<API_Guid> selectedGuids;
		const GSErrCode selectionResult = GetSelectedGuids(selectedGuids);
		if (selectionResult != NoError) {
			error = HostError("Could not read the selection", selectionResult);
			return false;
		}

		for (const auto& guid : selectedGuids) {
			SelectedElement element;
			element.guid = guid;
			API_Elem_Head header {};
			header.guid = guid;
			const GSErrCode headerResult = ACAPI_Element_GetHeader(&header);
			if (headerResult != NoError) {
				element.readErrors.Push(HostError("Could not access element", headerResult));
				elements.push_back(std::move(element));
				continue;
			}
			ACAPI_Element_GetElemTypeName(header.type, element.typeName);
			ACAPI_Element_GetElementInfoString(&guid, &element.elementId);
			ReadNativeClassifications(element);

			std::vector<ClassificationConcept> stored;
			GS::UniString storeError;
			if (ElementAssignmentStore::Read(guid, stored, storeError)) {
				element.bsddAssignmentsRead = true;
				const auto guidText = APIGuidToString(guid).ToCStr(CC_UTF8);
				for (auto& entry : stored) {
					element.bsddAssignments.push_back({ std::string(guidText.ToStringView()), std::move(entry) });
				}
			}
			else {
				element.readErrors.Push(storeError);
			}
			elements.push_back(std::move(element));
		}
		return true;
	}

	ApplyReport AssignToSelection(const ClassificationConcept& classification)
	{
		ApplyReport report;
		if (!classification.HasIdentity()) {
			report.error = "Select a bSDD class with a class and dictionary URI.";
			return report;
		}

		API_ProjectInfo project;
		const GSErrCode projectResult = ACAPI_ProjectOperation_Project(&project);
		if (projectResult != NoError) {
			report.error = HostError("Could not access the current project", projectResult);
			return report;
		}

		GS::HashSet<API_Guid> selectedGuids;
		const GSErrCode selectionResult = GetSelectedGuids(selectedGuids);
		if (selectionResult != NoError) {
			report.error = HostError("Could not read the selection", selectionResult);
			return report;
		}
		if (selectedGuids.IsEmpty()) {
			report.error = "Select at least one model element.";
			return report;
		}

		struct PendingWrite {
			std::size_t outcomeIndex;
			std::vector<ClassificationConcept> assignments;
		};
		std::vector<PendingWrite> pendingWrites;
		for (const auto& guid : selectedGuids) {
			auto& outcome = report.outcomes.emplace_back(AssignmentOutcome { guid });
			std::vector<ClassificationConcept> stored;
			if (!ElementAssignmentStore::Read(guid, stored, outcome.detail)) {
				report.error = "Could not apply bSDD classification. No elements were changed.";
				continue;
			}
			if (HasAssignment(stored, classification)) {
				outcome.state = AssignmentState::AlreadyAssigned;
				continue;
			}
			if (!CheckWritable(guid, project.teamwork, outcome.detail)) {
				report.error = "Could not apply bSDD classification. No elements were changed.";
				continue;
			}

			pendingWrites.push_back({ report.outcomes.size() - 1, {} });
		}
		if (!report.error.IsEmpty() || pendingWrites.empty()) {
			return report;
		}

		bool writeAttempted = false;
		const GSErrCode writeResult = ACAPI_CallUndoableCommand("Apply bSDD classification", [&]() -> GSErrCode {
			API_ProjectInfo currentProject;
			GS::HashSet<API_Guid> currentSelection;
			if (ACAPI_ProjectOperation_Project(&currentProject) != NoError || !SameProject(project, currentProject) ||
				GetSelectedGuids(currentSelection) != NoError || selectedGuids != currentSelection) {
				report.error = "The project or selection changed. Apply again to the current selection.";
				return APIERR_CANCEL;
			}

			for (auto& pending : pendingWrites) {
				auto& outcome = report.outcomes[pending.outcomeIndex];
				if (!CheckWritable(outcome.guid, project.teamwork, outcome.detail)) {
					report.error = "Could not apply bSDD classification. No elements were changed.";
					return APIERR_READONLY;
				}
				if (!ElementAssignmentStore::Read(outcome.guid, pending.assignments, outcome.detail)) {
					report.error = "Could not apply bSDD classification. No elements were changed.";
					return APIERR_CANCEL;
				}
				if (HasAssignment(pending.assignments, classification)) {
					outcome.state = AssignmentState::AlreadyAssigned;
				}
				else {
					pending.assignments.push_back(classification);
				}
			}

			for (const auto& pending : pendingWrites) {
				auto& outcome = report.outcomes[pending.outcomeIndex];
				if (outcome.state == AssignmentState::AlreadyAssigned) {
					continue;
				}
				writeAttempted = true;
				const GSErrCode result = ElementAssignmentStore::Write(outcome.guid, pending.assignments);
				if (result != NoError) {
					outcome.detail = HostError("Element data write failed", result);
					return result;
				}
			}
			return NoError;
		});

		if (writeResult != NoError && report.error.IsEmpty()) {
			report.error = HostError("The bSDD assignment command failed", writeResult);
		}
		if (!writeAttempted) {
			return report;
		}

		// Audit the persisted data even when the host rejected the transaction.
		API_ProjectInfo currentProject;
		const bool sameProject = ACAPI_ProjectOperation_Project(&currentProject) == NoError && SameProject(project, currentProject);
		for (const auto& pending : pendingWrites) {
			auto& outcome = report.outcomes[pending.outcomeIndex];
			if (outcome.state == AssignmentState::AlreadyAssigned) {
				continue;
			}
			std::vector<ClassificationConcept> stored;
			GS::UniString error;
			if (!sameProject) {
				error = "The current project changed before verification.";
			}
			if (!sameProject || !ElementAssignmentStore::Read(outcome.guid, stored, error)) {
				outcome.state = AssignmentState::Unverified;
				outcome.detail = error;
			}
			else if (HasAssignment(stored, classification)) {
				outcome.state = AssignmentState::Written;
			}
			if (outcome.state != AssignmentState::Written && report.error.IsEmpty()) {
				report.error = "The assignment could not be verified on all elements.";
			}
		}
		return report;
	}

}
