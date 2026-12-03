#ifndef ELEMENTASSIGNMENTSTORE_HPP
#define ELEMENTASSIGNMENTSTORE_HPP

#include "APIEnvir.h"
#include "ACAPinc.h"
#include "ClassificationAssignment.hpp"

#include <vector>

namespace ElementAssignmentStore {

	bool Read(const API_Guid& elementGuid, std::vector<BSDDModel::ClassificationConcept>& assignments,
		GS::UniString& error);
	GSErrCode Write(const API_Guid& elementGuid, const std::vector<BSDDModel::ClassificationConcept>& assignments);

}

#endif
