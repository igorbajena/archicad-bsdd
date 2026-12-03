#include "ElementAssignmentStore.hpp"

#include <rapidjson/document.h>
#include <rapidjson/stringbuffer.h>
#include <rapidjson/writer.h>

#include <cstring>
#include <iterator>
#include <limits>
#include <string_view>
#include <utility>

namespace {

	using BSDDModel::ClassificationConcept;

	constexpr short FormatVersion = 1;

	struct Field {
		const char* name;
		std::string ClassificationConcept::* value;
	};

	constexpr Field Fields[] = {
		{ "dictionaryName", &ClassificationConcept::dictionaryName },
		{ "dictionaryUri", &ClassificationConcept::dictionaryUri },
		{ "dictionaryCode", &ClassificationConcept::dictionaryCode },
		{ "dictionaryVersion", &ClassificationConcept::dictionaryVersion },
		{ "organizationName", &ClassificationConcept::organizationName },
		{ "organizationCode", &ClassificationConcept::organizationCode },
		{ "className", &ClassificationConcept::className },
		{ "classCode", &ClassificationConcept::classCode },
		{ "referenceCode", &ClassificationConcept::referenceCode },
		{ "classUri", &ClassificationConcept::classUri },
		{ "classType", &ClassificationConcept::classType }
	};

	struct UserDataHandle {
		API_ElementUserData data {};

		~UserDataHandle()
		{
			if (data.dataHdl != nullptr) {
				BMKillHandle(&data.dataHdl);
			}
		}
	};

	bool DecodeAssignments(std::string_view bytes, std::vector<ClassificationConcept>& assignments, GS::UniString& error)
	{
		error = "Stored bSDD assignments are damaged or have an unsupported structure.";
		if (bytes.empty() || bytes.find('\0') != std::string_view::npos) {
			return false;
		}

		rapidjson::Document document;
		document.Parse<rapidjson::kParseValidateEncodingFlag>(bytes.data(), bytes.size());
		if (document.HasParseError() || !document.IsObject()) {
			return false;
		}

		const auto version = document.FindMember("schemaVersion");
		if (version == document.MemberEnd() || !version->value.IsInt()) {
			return false;
		}
		if (version->value.GetInt() != FormatVersion) {
			error = "Stored bSDD assignments use an unsupported schema version.";
			return false;
		}
		const auto entries = document.FindMember("assignments");
		if (document.MemberCount() != 2 || entries == document.MemberEnd() || !entries->value.IsArray()) {
			return false;
		}

		std::vector<ClassificationConcept> decoded;
		for (const auto& entry : entries->value.GetArray()) {
			if (!entry.IsObject() || entry.MemberCount() != std::size(Fields)) {
				return false;
			}
			ClassificationConcept classification;
			for (const auto& field : Fields) {
				const auto member = entry.FindMember(field.name);
				if (member == entry.MemberEnd() || !member->value.IsString()) {
					return false;
				}
				classification.*(field.value) = std::string(member->value.GetString(), member->value.GetStringLength());
			}
			if (!classification.HasIdentity()) {
				return false;
			}
			decoded.push_back(std::move(classification));
		}

		assignments = std::move(decoded);
		error.Clear();
		return true;
	}

	bool EncodeAssignments(const std::vector<ClassificationConcept>& assignments, rapidjson::StringBuffer& buffer)
	{
		rapidjson::Writer<rapidjson::StringBuffer, rapidjson::UTF8<>, rapidjson::UTF8<>,
			rapidjson::CrtAllocator, rapidjson::kWriteValidateEncodingFlag> writer(buffer);
		writer.StartObject();
		writer.Key("schemaVersion");
		writer.Int(FormatVersion);
		writer.Key("assignments");
		writer.StartArray();
		for (const auto& classification : assignments) {
			if (!classification.HasIdentity()) {
				return false;
			}
			writer.StartObject();
			for (const auto& field : Fields) {
				const auto& value = classification.*(field.value);
				writer.Key(field.name);
				if (value.size() > (std::numeric_limits<rapidjson::SizeType>::max)() ||
					!writer.String(value.data(), static_cast<rapidjson::SizeType>(value.size()))) {
					return false;
				}
			}
			writer.EndObject();
		}
		writer.EndArray();
		writer.EndObject();
		return true;
	}

}

namespace ElementAssignmentStore {

	bool Read(const API_Guid& elementGuid, std::vector<ClassificationConcept>& assignments, GS::UniString& error)
	{
		assignments.clear();
		error.Clear();
		API_Elem_Head header {};
		header.guid = elementGuid;
		UserDataHandle userData;
		const GSErrCode result = ACAPI_Element_GetUserData(&header, &userData.data);
		if (result == APIERR_NOUSERDATA) {
			return true;
		}
		if (result != NoError) {
			error = "Could not read element user data (" + GS::ValueToUniString(result) + ").";
			return false;
		}
		if (userData.data.dataVersion != FormatVersion) {
			error = "Element user data uses an unsupported format version.";
			return false;
		}
		if (userData.data.dataHdl == nullptr || *userData.data.dataHdl == nullptr) {
			error = "Stored bSDD assignments are damaged.";
			return false;
		}
		const GSSize size = BMhGetSize(userData.data.dataHdl);
		if (size <= 0) {
			error = "Stored bSDD assignments are damaged.";
			return false;
		}
		return DecodeAssignments({ *userData.data.dataHdl, static_cast<std::size_t>(size) }, assignments, error);
	}

	GSErrCode Write(const API_Guid& elementGuid, const std::vector<ClassificationConcept>& assignments)
	{
		rapidjson::StringBuffer buffer;
		if (!EncodeAssignments(assignments, buffer) || buffer.GetSize() > (std::numeric_limits<GSSize>::max)()) {
			return APIERR_BADPARS;
		}

		UserDataHandle userData;
		userData.data.dataVersion = FormatVersion;
		userData.data.platformSign = GS::Act_Platform_Sign;
		userData.data.dataHdl = BMAllocateHandle(static_cast<GSSize>(buffer.GetSize()), ALLOCATE_CLEAR, 0);
		if (userData.data.dataHdl == nullptr) {
			return APIERR_MEMFULL;
		}
		std::memcpy(*userData.data.dataHdl, buffer.GetString(), buffer.GetSize());

		API_Elem_Head header {};
		header.guid = elementGuid;
		return ACAPI_Element_SetUserData(&header, &userData.data);
	}

}
