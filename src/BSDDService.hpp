#ifndef BSDDSERVICE_HPP
#define BSDDSERVICE_HPP

#include "ACAPinc.h"

namespace BSDDService {

	struct SearchMetadata {
		GS::UniString name;
		GS::UniString value;
	};

	struct SearchResult {
		GS::UniString name;
		GS::UniString code;
		GS::UniString referenceCode;
		GS::UniString uri;
		GS::UniString classType;
		GS::UniString dictionaryName;
		GS::UniString dictionaryUri;
		GS::Array<SearchMetadata> additionalMetadata;
	};

	struct SearchPage {
		GS::Array<SearchResult> classes;
		UInt32 totalCount = 0;
		UInt32 offset = 0;
		UInt32 count = 0;
	};

	struct DictionaryInfo {
		GS::UniString displayName;

		GS::UniString name;
		GS::UniString code;
		GS::UniString uri;
		GS::UniString version;

		GS::UniString organizationNameOwner;
		GS::UniString organizationCodeOwner;
		GS::UniString defaultLanguageCode;
		GS::UniString license;
		GS::UniString licenseUrl;
		GS::UniString qualityAssuranceProcedure;
		GS::UniString qualityAssuranceProcedureUrl;
		GS::UniString status;
		GS::UniString moreInfoUrl;
		GS::UniString releaseDate;
		GS::UniString lastUpdatedUtc;
		GS::UniString availableLanguagesText;

		bool isLatestVersion = false;
		bool isVerified = false;
		bool isPrivate = false;
	};

	bool TrySearchInDictionary(const GS::UniString& dictionaryUri, const GS::UniString& query,
		UInt32 offset, SearchPage& page, GS::UniString& errorMessage);
	bool TryLoadDictionaries(GS::Array<DictionaryInfo>& dictionaries, GS::UniString& errorMessage, UInt32 limit = 20);

}

#endif
