#include "BSDDIfcExport.hpp"

#include "ElementAssignmentStore.hpp"

#include "ACAPI/IFCClassificationReference.hpp"
#include "ACAPI/IFCHookManager.hpp"
#include "ACAPI/IFCObjectAccessor.hpp"
#include "ACAPI/IFCPropertyBuilder.hpp"

#include <algorithm>
#include <functional>
#include <optional>
#include <unordered_set>

namespace {

	bool hookRegistered = false;

	std::optional<GS::UniString> OptionalText(const std::string& value)
	{
		if (value.empty()) {
			return std::nullopt;
		}
		return GS::UniString(value, CC_UTF8);
	}

	void AddClassificationReferences(const IFCAPI::ObjectID& objectId,
		std::vector<IFCAPI::ClassificationReference>& references)
	{
		const auto elementId = IFCAPI::GetObjectAccessor().GetAPIElementID(objectId);
		if (!elementId.IsOk() || *elementId == APINULLGuid) {
			return;
		}

		std::vector<BSDDModel::ClassificationConcept> assignments;
		GS::UniString error;
		if (!ElementAssignmentStore::Read(*elementId, assignments, error)) {
			ACAPI_WriteReport("bSDD IFC: element %T: %T", false, APIGuidToString(*elementId).ToPrintf(), error.ToPrintf());
			return;
		}

		std::unordered_set<std::size_t> relationshipKeys;
		for (const auto& assignment : assignments) {
			if (assignment.classType != "Class") {
				ACAPI_WriteReport("bSDD IFC: skipping category %T for element %T.", false,
					GS::UniString(assignment.classType, CC_UTF8).ToPrintf(), APIGuidToString(*elementId).ToPrintf());
				continue;
			}

			const auto dictionaryUri = OptionalText(assignment.dictionaryUri);
			const auto edition = OptionalText(assignment.dictionaryVersion);
			const auto classUri = OptionalText(assignment.classUri);
			const bool alreadyPresent = std::any_of(references.begin(), references.end(), [&](const auto& reference) {
				const auto source = reference.GetReferencedSource();
				return reference.GetLocation() == classUri && source.GetLocation() == dictionaryUri &&
					source.GetEdition() == edition;
			});
			if (alreadyPresent) {
				continue;
			}

			const auto builder = IFCAPI::GetPropertyBuilder();
			const auto classification = builder.CreateClassification(GS::UniString(assignment.dictionaryName, CC_UTF8),
				OptionalText(assignment.organizationCode), edition, std::nullopt, std::nullopt, dictionaryUri);
			if (!classification.IsOk()) {
				ACAPI_WriteReport("bSDD IFC: cannot build classification for %T (%d).", false,
					APIGuidToString(*elementId).ToPrintf(), classification.UnwrapErr().kind);
				continue;
			}

			// Give different concepts distinct relationship names on each exported object.
			const auto key = assignment.dictionaryUri + '\n' + assignment.dictionaryVersion + '\n' + assignment.classUri;
			std::size_t relationshipKey = std::hash<std::string>{}(key);
			while (!relationshipKeys.insert(relationshipKey).second) {
				++relationshipKey;
			}
			const GS::UniString relationshipName = "bSDD " + GS::ValueToUniString(static_cast<UInt64>(relationshipKey));
			// ReferenceCode is this add-on's fallback when bSDD does not supply Code.
			const auto identification = OptionalText(assignment.classCode.empty() ? assignment.referenceCode : assignment.classCode);
			const auto reference = builder.CreateClassificationReference(classUri, identification, OptionalText(assignment.className),
				std::nullopt, std::nullopt, *classification, relationshipName);
			if (reference.IsOk()) {
				references.push_back(*reference);
			}
			else {
				ACAPI_WriteReport("bSDD IFC: cannot build reference for %T on element %T (%d).", false,
					GS::UniString(assignment.classUri, CC_UTF8).ToPrintf(), APIGuidToString(*elementId).ToPrintf(),
					reference.UnwrapErr().kind);
			}
		}
	}

}

namespace BSDDIfcExport {

	bool IsEnabled()
	{
		return hookRegistered;
	}

	GSErrCode SetEnabled(bool enabled)
	{
		if (hookRegistered == enabled) {
			return NoError;
		}
		auto manager = IFCAPI::GetHookManager();
		const auto result = enabled
			? manager.RegisterClassificationReferenceHook(AddClassificationReferences)
			: manager.UnregisterClassificationReferenceHook();
		if (!result.IsOk()) {
			return result.UnwrapErr().kind;
		}
		hookRegistered = enabled;
		return NoError;
	}

}
