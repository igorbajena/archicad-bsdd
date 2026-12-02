#include "BSDDService.hpp"

#include <windows.h>
#include <winhttp.h>
#include <string>
#include <string_view>
#include <utility>

#include <rapidjson/document.h>
#include <rapidjson/stringbuffer.h>
#include <rapidjson/writer.h>

#pragma comment(lib, "winhttp.lib")

namespace {

	class WinHttpHandle {
	public:
		WinHttpHandle() : handle(nullptr) {}
		explicit WinHttpHandle(HINTERNET h) : handle(h) {}

		~WinHttpHandle()
		{
			if (handle != nullptr) {
				WinHttpCloseHandle(handle);
				handle = nullptr;
			}
		}

		operator HINTERNET () const
		{
			return handle;
		}

		bool IsValid() const
		{
			return handle != nullptr;
		}

	private:
		HINTERNET handle;
	};


	GS::UniString DecodeJsonString(const rapidjson::Value& value)
	{
		return GS::UniString(value.GetString(), value.GetStringLength(), CC_UTF8);
	}

	void SetNetworkError(const char* operation, GS::UniString& errorMessage)
	{
		const DWORD code = GetLastError();
		errorMessage = code == ERROR_WINHTTP_TIMEOUT ? "bSDD connection timed out" : "bSDD connection error";
		errorMessage.Append(" (");
		errorMessage.Append(operation);
		errorMessage.Append(", ");
		errorMessage.Append(GS::ValueToUniString(code));
		errorMessage.Append(").");
	}

	GS::UniString GetStringMember(const rapidjson::Value& object, const char* memberName)
	{
		if (object.HasMember(memberName) && object[memberName].IsString()) {
			return DecodeJsonString(object[memberName]);
		}

		return GS::UniString();
	}


	bool GetBoolMember(const rapidjson::Value& object, const char* memberName, bool defaultValue = false)
	{
		if (object.HasMember(memberName) && object[memberName].IsBool()) {
			return object[memberName].GetBool();
		}

		return defaultValue;
	}


	GS::UniString JoinAvailableLanguages(const rapidjson::Value& arrayValue)
	{
		GS::UniString result;

		if (!arrayValue.IsArray()) {
			return result;
		}

		for (rapidjson::SizeType i = 0; i < arrayValue.Size(); ++i) {
			const rapidjson::Value& language = arrayValue[i];
			if (!language.IsObject()) {
				continue;
			}

			GS::UniString name = GetStringMember(language, "name");
			if (name.IsEmpty()) {
				name = GetStringMember(language, "code");
			}

			if (name.IsEmpty()) {
				continue;
			}

			if (!result.IsEmpty()) {
				result.Append(", ");
			}

			result.Append(name);
		}

		return result;
	}


	bool ReadResponseBody(HINTERNET request, std::string& body, GS::UniString& errorMessage)
	{
		body.clear();

		DWORD availableSize = 0;

		while (true) {
			availableSize = 0;

			if (!WinHttpQueryDataAvailable(request, &availableSize)) {
				SetNetworkError("WinHttpQueryDataAvailable", errorMessage);
				return false;
			}

			if (availableSize == 0) {
				break;
			}

			std::string chunk;
			chunk.resize(availableSize);

			DWORD downloadedSize = 0;
			if (!WinHttpReadData(request, chunk.data(), availableSize, &downloadedSize)) {
				SetNetworkError("WinHttpReadData", errorMessage);
				return false;
			}

			if (downloadedSize == 0) {
				break;
			}

			body.append(chunk.data(), downloadedSize);
		}

		return true;
	}


	bool QueryStatusCode(HINTERNET request, DWORD& statusCode, GS::UniString& errorMessage)
	{
		DWORD bufferSize = sizeof(statusCode);

		if (!WinHttpQueryHeaders(
			request,
			WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
			WINHTTP_HEADER_NAME_BY_INDEX,
			&statusCode,
			&bufferSize,
			WINHTTP_NO_HEADER_INDEX))
		{
			errorMessage = "Could not read HTTP status code.";
			return false;
		}

		return true;
	}


	GS::UniString BuildDictionaryDisplayName(const BSDDService::DictionaryInfo& item)
	{
		GS::UniString text = item.name;

		if (!item.version.IsEmpty()) {
			if (!text.IsEmpty()) {
				text.Append(" ");
			}
			text.Append(item.version);
		}

		if (!item.code.IsEmpty()) {
			text.Append(" [");
			text.Append(item.code);
			text.Append("]");
		}

		return text;
	}

	bool TryGetJson(const std::wstring& path, rapidjson::Document& document, GS::UniString& errorMessage)
	{
		WinHttpHandle session(
			WinHttpOpen(
				L"ArchicadBSDD/0.1",
				WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
				WINHTTP_NO_PROXY_NAME,
				WINHTTP_NO_PROXY_BYPASS,
				0
			)
		);

		if (!session.IsValid()) {
			SetNetworkError("WinHttpOpen", errorMessage);
			return false;
		}

		constexpr int resolveTimeoutMs = 4000;
		constexpr int connectAndSendTimeoutMs = 5000;
		constexpr int receiveTimeoutMs = 15000;
		if (!WinHttpSetTimeouts(session, resolveTimeoutMs, connectAndSendTimeoutMs, connectAndSendTimeoutMs, receiveTimeoutMs)) {
			SetNetworkError("WinHttpSetTimeouts", errorMessage);
			return false;
		}

		WinHttpHandle connection(
			WinHttpConnect(
				session,
				L"api.bsdd.buildingsmart.org",
				INTERNET_DEFAULT_HTTPS_PORT,
				0
			)
		);

		if (!connection.IsValid()) {
			SetNetworkError("WinHttpConnect", errorMessage);
			return false;
		}

		WinHttpHandle request(
			WinHttpOpenRequest(
				connection,
				L"GET",
				path.c_str(),
				nullptr,
				WINHTTP_NO_REFERER,
				WINHTTP_DEFAULT_ACCEPT_TYPES,
				WINHTTP_FLAG_SECURE
			)
		);

		if (!request.IsValid()) {
			SetNetworkError("WinHttpOpenRequest", errorMessage);
			return false;
		}

		const wchar_t* headers =
			L"Accept: application/json\r\n"
			L"X-User-Agent: ArchicadBSDD/0.1\r\n";

		if (!WinHttpAddRequestHeaders(request, headers, -1L, WINHTTP_ADDREQ_FLAG_ADD)) {
			SetNetworkError("WinHttpAddRequestHeaders", errorMessage);
			return false;
		}

		if (!WinHttpSendRequest(
			request,
			WINHTTP_NO_ADDITIONAL_HEADERS,
			0,
			WINHTTP_NO_REQUEST_DATA,
			0,
			0,
			0))
		{
			SetNetworkError("WinHttpSendRequest", errorMessage);
			return false;
		}

		if (!WinHttpReceiveResponse(request, nullptr)) {
			SetNetworkError("WinHttpReceiveResponse", errorMessage);
			return false;
		}

		DWORD statusCode = 0;
		if (!QueryStatusCode(request, statusCode, errorMessage)) {
			return false;
		}

		if (statusCode != 200) {
			errorMessage = "bSDD API returned HTTP status " + GS::ValueToUniString(statusCode) + ".";
			return false;
		}

		std::string responseBody;
		if (!ReadResponseBody(request, responseBody, errorMessage)) {
			return false;
		}

		document.Parse<rapidjson::kParseValidateEncodingFlag>(responseBody.data(), responseBody.size());

		if (document.HasParseError() || !document.IsObject()) {
			errorMessage = "Could not parse JSON response.";
			return false;
		}

		return true;
	}

	std::wstring EncodeQueryValue(const GS::UniString& value)
	{
		const auto utf8 = value.ToCStr(CC_UTF8);
		const wchar_t hex[] = L"0123456789ABCDEF";
		std::wstring encoded;
		encoded.reserve(utf8.GetLength());
		for (unsigned char byte : utf8.ToStringView()) {
			if ((byte >= 'A' && byte <= 'Z') || (byte >= 'a' && byte <= 'z') ||
				(byte >= '0' && byte <= '9') || byte == '-' || byte == '.' || byte == '_' || byte == '~') {
				encoded += static_cast<wchar_t>(byte);
			}
			else {
				encoded += L'%';
				encoded += hex[byte >> 4];
				encoded += hex[byte & 0x0F];
			}
		}

		return encoded;
	}

	// The API has used both camelCase and PascalCase. Prefer the documented camelCase key.
	const rapidjson::Value* FindSearchMember(const rapidjson::Value& object, const char* name)
	{
		auto member = object.FindMember(name);
		if (member == object.MemberEnd()) {
			std::string pascalCase(name);
			pascalCase.front() = static_cast<char>(pascalCase.front() - 'a' + 'A');
			member = object.FindMember(pascalCase.c_str());
		}
		return member != object.MemberEnd() ? &member->value : nullptr;
	}

	GS::UniString ReadSearchString(const rapidjson::Value& object, const char* name)
	{
		const auto* value = FindSearchMember(object, name);
		return value != nullptr && value->IsString() ? DecodeJsonString(*value) : GS::UniString();
	}

	bool ReadSearchCount(const rapidjson::Value& object, const char* name, UInt32& count)
	{
		const auto* value = FindSearchMember(object, name);
		if (value == nullptr || !value->IsUint()) {
			return false;
		}
		count = value->GetUint();
		return true;
	}

	bool IsModeledClassField(std::string_view name)
	{
		const std::string_view fields[] = {
			"name", "code", "referenceCode", "uri", "classType", "dictionaryName", "dictionaryUri"
		};
		for (const auto field : fields) {
			if (name.size() == field.size() && name.substr(1) == field.substr(1) &&
				(name.front() == field.front() || name.front() == field.front() - 'a' + 'A')) {
				return true;
			}
		}
		return false;
	}

	void ReadAdditionalClassMetadata(const rapidjson::Value& object, BSDDService::SearchResult& result)
	{
		for (auto member = object.MemberBegin(); member != object.MemberEnd(); ++member) {
			const auto name = std::string_view(member->name.GetString(), member->name.GetStringLength());
			if (IsModeledClassField(name)) {
				continue;
			}

			GS::UniString value;
			if (member->value.IsString()) {
				value = DecodeJsonString(member->value);
			}
			else {
				rapidjson::StringBuffer buffer;
				rapidjson::Writer<rapidjson::StringBuffer> writer(buffer);
				member->value.Accept(writer);
				value = GS::UniString(std::string_view(buffer.GetString(), buffer.GetSize()), CC_UTF8);
			}
			result.additionalMetadata.Push({ GS::UniString(name, CC_UTF8), value });
		}
	}

	constexpr UInt32 SearchPageSize = 100;

	bool ParseSearchPage(const rapidjson::Value& document, const GS::UniString& requestedUri,
		UInt32 requestedOffset, BSDDService::SearchPage& page, GS::UniString& errorMessage)
	{
		BSDDService::SearchPage parsed;
		if (!ReadSearchCount(document, "totalCount", parsed.totalCount) ||
			!ReadSearchCount(document, "offset", parsed.offset) ||
			!ReadSearchCount(document, "count", parsed.count) ||
			parsed.offset != requestedOffset || parsed.count > SearchPageSize ||
			parsed.offset > parsed.totalCount || parsed.count > parsed.totalCount - parsed.offset ||
			(parsed.count == 0 && parsed.offset < parsed.totalCount)) {
			errorMessage = "The search response contains invalid pagination information.";
			return false;
		}

		const auto* dictionary = FindSearchMember(document, "dictionary");
		if (dictionary == nullptr || !dictionary->IsObject()) {
			errorMessage = "The search response does not contain a valid dictionary.";
			return false;
		}

		const auto* classes = FindSearchMember(*dictionary, "classes");
		if (parsed.count == 0 && (classes == nullptr || classes->IsNull())) {
			page = std::move(parsed);
			return true;
		}
		if (classes == nullptr || !classes->IsArray() || classes->Size() != parsed.count) {
			errorMessage = "The search response does not contain the expected class list.";
			return false;
		}

		const auto dictionaryName = ReadSearchString(*dictionary, "name");
		const auto dictionaryUri = ReadSearchString(*dictionary, "uri");
		for (const auto& entry : classes->GetArray()) {
			if (!entry.IsObject()) {
				errorMessage = "The search response contains an invalid class.";
				return false;
			}

			BSDDService::SearchResult result;
			result.uri = ReadSearchString(entry, "uri");
			if (result.uri.IsEmpty()) {
				errorMessage = "The search response contains a class without a URI.";
				return false;
			}

			result.name = ReadSearchString(entry, "name");
			result.code = ReadSearchString(entry, "code");
			result.referenceCode = ReadSearchString(entry, "referenceCode");
			result.classType = ReadSearchString(entry, "classType");
			result.dictionaryName = ReadSearchString(entry, "dictionaryName");
			if (result.dictionaryName.IsEmpty()) {
				result.dictionaryName = dictionaryName;
			}
			result.dictionaryUri = ReadSearchString(entry, "dictionaryUri");
			if (result.dictionaryUri.IsEmpty()) {
				result.dictionaryUri = dictionaryUri.IsEmpty() ? requestedUri : dictionaryUri;
			}
			ReadAdditionalClassMetadata(entry, result);
			parsed.classes.Push(std::move(result));
		}

		page = std::move(parsed);
		return true;
	}

} // namespace

namespace BSDDService {

	bool TrySearchInDictionary(const GS::UniString& dictionaryUri, const GS::UniString& query,
		UInt32 offset, SearchPage& page, GS::UniString& errorMessage)
	{
		page = SearchPage {};
		errorMessage.Clear();
		if (dictionaryUri.IsEmpty() || query.IsEmpty()) {
			errorMessage = "Select a dictionary and enter a search term.";
			return false;
		}

		const std::wstring path = L"/api/SearchInDictionary/v1?DictionaryUri=" + EncodeQueryValue(dictionaryUri) +
			L"&SearchText=" + EncodeQueryValue(query) + L"&Offset=" + std::to_wstring(offset) +
			L"&Limit=" + std::to_wstring(SearchPageSize);

		rapidjson::Document document;
		return TryGetJson(path, document, errorMessage) &&
			ParseSearchPage(document, dictionaryUri, offset, page, errorMessage);
	}

	bool TryLoadDictionaries(GS::Array<DictionaryInfo>& dictionaries, GS::UniString& errorMessage, UInt32 limit)
	{
		dictionaries.Clear();
		errorMessage.Clear();

		const std::wstring path =
			std::wstring(L"/api/Dictionary/v1?IncludeTestDictionaries=true&Offset=0&Limit=") +
			std::to_wstring(limit);

		rapidjson::Document document;
		if (!TryGetJson(path, document, errorMessage)) {
			return false;
		}

		if (!document.HasMember("dictionaries") || !document["dictionaries"].IsArray()) {
			errorMessage = "JSON response does not contain a valid 'dictionaries' array.";
			return false;
		}

		const rapidjson::Value& dictionariesJson = document["dictionaries"];

		for (rapidjson::SizeType i = 0; i < dictionariesJson.Size(); ++i) {
			const rapidjson::Value& itemJson = dictionariesJson[i];

			if (!itemJson.IsObject()) {
				continue;
			}

			DictionaryInfo item;

			item.name = GetStringMember(itemJson, "name");
			item.code = GetStringMember(itemJson, "code");
			item.uri = GetStringMember(itemJson, "uri");
			item.version = GetStringMember(itemJson, "version");

			item.organizationNameOwner = GetStringMember(itemJson, "organizationNameOwner");
			item.organizationCodeOwner = GetStringMember(itemJson, "organizationCodeOwner");
			item.defaultLanguageCode = GetStringMember(itemJson, "defaultLanguageCode");
			item.license = GetStringMember(itemJson, "license");
			item.licenseUrl = GetStringMember(itemJson, "licenseUrl");
			item.qualityAssuranceProcedure = GetStringMember(itemJson, "qualityAssuranceProcedure");
			item.qualityAssuranceProcedureUrl = GetStringMember(itemJson, "qualityAssuranceProcedureUrl");
			item.status = GetStringMember(itemJson, "status");
			item.moreInfoUrl = GetStringMember(itemJson, "moreInfoUrl");
			item.releaseDate = GetStringMember(itemJson, "releaseDate");
			item.lastUpdatedUtc = GetStringMember(itemJson, "lastUpdatedUtc");

			item.isLatestVersion = GetBoolMember(itemJson, "isLatestVersion");
			item.isVerified = GetBoolMember(itemJson, "isVerified");
			item.isPrivate = GetBoolMember(itemJson, "isPrivate");

			if (itemJson.HasMember("availableLanguages")) {
				item.availableLanguagesText = JoinAvailableLanguages(itemJson["availableLanguages"]);
			}

			item.displayName = BuildDictionaryDisplayName(item);
			dictionaries.Push(item);
		}

		return true;
	}

} // namespace BSDDService
