#ifndef CLASSIFICATIONASSIGNMENT_HPP
#define CLASSIFICATIONASSIGNMENT_HPP

#include <string>

namespace BSDDModel {

	struct ClassificationConcept {
		std::string dictionaryName;
		std::string dictionaryUri;
		std::string dictionaryCode;
		std::string dictionaryVersion;
		std::string organizationName;
		std::string organizationCode;
		std::string className;
		std::string classCode;
		std::string referenceCode;
		std::string classUri;
		std::string classType;

		bool HasIdentity() const
		{
			return !dictionaryUri.empty() && !classUri.empty();
		}

		bool HasSameIdentity(const ClassificationConcept& other) const
		{
			return dictionaryUri == other.dictionaryUri && dictionaryVersion == other.dictionaryVersion &&
				classUri == other.classUri;
		}
	};

	struct ClassificationAssignment {
		std::string elementGuid;
		ClassificationConcept classification;
	};

}

#endif
