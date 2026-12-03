#ifndef ARCHICADMODELSERVICE_HPP
#define ARCHICADMODELSERVICE_HPP

#include "APIEnvir.h"
#include "ACAPinc.h"
#include "ClassificationAssignment.hpp"

#include <vector>

namespace ArchicadModelService {

	struct NativeClassification {
		GS::UniString systemName;
		GS::UniString systemVersion;
		GS::UniString itemId;
		GS::UniString itemName;
	};

	struct SelectedElement {
		API_Guid guid = APINULLGuid;
		GS::UniString typeName;
		GS::UniString elementId;
		std::vector<NativeClassification> nativeClassifications;
		std::vector<BSDDModel::ClassificationAssignment> bsddAssignments;
		bool bsddAssignmentsRead = false;
		GS::Array<GS::UniString> readErrors;
	};

	enum class AssignmentState { NotWritten, AlreadyAssigned, Written, Unverified };

	struct AssignmentOutcome {
		API_Guid guid;
		AssignmentState state = AssignmentState::NotWritten;
		GS::UniString detail;
	};

	struct ApplyReport {
		GS::UniString error;
		std::vector<AssignmentOutcome> outcomes;
	};

	// Call these entry points from the Archicad UI thread.
	GSErrCode GetSelectionCount(USize& count);
	bool ReadSelectedElements(std::vector<SelectedElement>& elements, GS::UniString& error);
	ApplyReport AssignToSelection(const BSDDModel::ClassificationConcept& classification);

}

#endif
