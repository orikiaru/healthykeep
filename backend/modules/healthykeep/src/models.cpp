#include "app.h"
#include "archive_mgr.h"
#include "auth.h"
#include "indicators.h"
#include "model_service.h"
#include "model_routes.h"
#include "oi_http_json.h"
#include "oi_http.h"
#include "oi_rpcdata_reportdraft.h"
#include "oi_rpcdata_metrictrendfacts.h"
#include "oi_rpcdata_standardcatalogresult.h"
#include "oi_rpcdata_standardmatchfacts.h"
#include "oi_rpcdata_chatcompletionrequest.h"
#include "oi_rpcdata_chatcompletionresponse.h"
#include "oi_rpcdata_compatiblemodelroutes.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <openssl/evp.h>
#include <set>
#include <tuple>

std::atomic_flag ModelService::m_stModelInUse = ATOMIC_FLAG_INIT;
OI::RpcData::ModelPromptConfig ModelService::m_stPrompts;

namespace
{
class ModelPrivacy
{
  public:
	static std::string FilterText(const std::string& sText)
	{
		std::string sFiltered;
		bool bNextLineContainsIdentity = false;
		size_t iStart = 0;
		while (iStart < sText.size())
		{
			const auto iEnd = sText.find_first_of("\r\n", iStart);
			const auto sLine = sText.substr(iStart, iEnd - iStart);
			std::string sCompact = sLine;
			std::erase_if(sCompact, [](unsigned char iByte)
			{
				return iByte == ' ' || iByte == '\t';
			});
			bool bIdentifying = bNextLineContainsIdentity;
			if (!sCompact.empty())
			{
				bNextLineContainsIdentity = false;
			}
			for (const char* pLabel : {"姓名", "受检人：", "受检人:", "工作单位", "体检单位", "公司名称", "公司名", "单位名称", "身份证", "证件号码", "手机号", "联系电话", "家庭住址", "通讯地址", "体检编号", "报告编号", "有限公司", "股份公司"})
			{
				if (sCompact.find(pLabel) != std::string::npos)
				{
					bIdentifying = true;
					std::string sLabel(pLabel);
					if (sCompact == sLabel || sCompact == sLabel + ":" || sCompact == sLabel + "：")
					{
						bNextLineContainsIdentity = true;
					}
					break;
				}
			}
			if (!bIdentifying)
			{
				sFiltered += sLine;
				if (iEnd != std::string::npos)
				{
					sFiltered += '\n';
				}
			}
			if (iEnd == std::string::npos)
			{
				break;
			}
			iStart = sText.find_first_not_of("\r\n", iEnd);
		}
		return sFiltered;
	}

	static void FilterFields(Json::Value& stValue)
	{
		if (stValue.isString())
		{
			stValue = FilterText(stValue.asString());
		}
		else if (stValue.isObject() || stValue.isArray())
		{
			for (auto& stField : stValue)
			{
				FilterFields(stField);
			}
		}
	}
};
}

void ModelService::InitPrompts()
{
	const auto sRules = ServiceSettings::Environment("HEALTHYKEEP_RULES", "backend/deploy/config/indicators.json");
	const auto sDefault = (std::filesystem::path(sRules).parent_path() / "model-prompts.json").string();
	std::ifstream stFile(ServiceSettings::Environment("HEALTHYKEEP_PROMPTS", sDefault), std::ios::binary);
	std::string sConfig{std::istreambuf_iterator<char>(stFile), std::istreambuf_iterator<char>()};
	OI::RpcData::ModelPromptConfig stPrompts;
	RequestError::Check(stFile.is_open() && OI::Rpc::FromJsonText(sConfig, stPrompts) && stPrompts.iVersion == 1, 500, "模型提示词配置缺失或版本无效");
	for (const auto* pLines : {&stPrompts.vTranscription, &stPrompts.vConflictReview, &stPrompts.vSummary, &stPrompts.vTrend, &stPrompts.vStandardMatching})
	{
		RequestError::Check(!pLines->empty() && std::all_of(pLines->begin(), pLines->end(), [](const auto& sLine)
		{
			return !ReportText::Trim(sLine).empty();
		}),
		    500, "模型提示词配置含空项");
	}
	m_stPrompts = std::move(stPrompts);
	Providers();
}

std::string ModelService::PromptText(const std::vector<std::string>& vLines)
{
	std::string sPrompt;
	for (const auto& sLine : vLines)
	{
		if (!sPrompt.empty())
		{
			sPrompt += '\n';
		}
		sPrompt += sLine;
	}
	return sPrompt;
}

class ModelSlot
{
  public:
	explicit ModelSlot(std::atomic_flag& stBusy)
	    : m_stBusy(stBusy)
	{
		RequestError::Check(!m_stBusy.test_and_set(), 429, "模型正在处理其他请求");
	}
	~ModelSlot()
	{
		m_stBusy.clear();
	}

  private:
	std::atomic_flag& m_stBusy;
};

namespace
{
std::vector<OI::RpcData::CompatibleModelRoute> LoadCompatibleRoutes()
{
	const auto sPath = ServiceSettings::Environment("HEALTHYKEEP_MODEL_ROUTES");
	if (sPath.empty())
	{
		return {};
	}
	std::ifstream stFile(sPath, std::ios::binary);
	std::string sConfig{std::istreambuf_iterator<char>(stFile), std::istreambuf_iterator<char>()};
	OI::RpcData::CompatibleModelRoutes stConfig;
	RequestError::Check(stFile.is_open() && OI::Rpc::FromJsonText(sConfig, stConfig), 503, "模型线路配置无效");
	std::set<std::string> vIds{"deepseek", "gpt"};
	for (const auto& stRoute : stConfig.vRoutes)
	{
		auto sFoldedId = stRoute.sId;
		std::transform(sFoldedId.begin(), sFoldedId.end(), sFoldedId.begin(), [](unsigned char iChar)
		{
			return static_cast<char>(std::tolower(iChar));
		});
		RequestError::Check(!stRoute.sId.empty() && stRoute.sId.size() <= 32 && std::all_of(stRoute.sId.begin(), stRoute.sId.end(), [](unsigned char iChar)
		{
			return (iChar >= 'a' && iChar <= 'z') || (iChar >= 'A' && iChar <= 'Z') || (iChar >= '0' && iChar <= '9') || iChar == '-' || iChar == '_';
		}) && vIds.insert(sFoldedId).second && !stRoute.sPlatformModel.empty() && !stRoute.sPersonalModel.empty() && stRoute.sPlatformUrl.starts_with("https://") && stRoute.sPersonalUrl.starts_with("https://"), 503, "模型线路配置无效");
	}
	return stConfig.vRoutes;
}

const std::vector<OI::RpcData::CompatibleModelRoute>& CompatibleRoutes()
{
	static const auto vRoutes = LoadCompatibleRoutes();
	return vRoutes;
}
}

std::vector<OI::RpcData::ManagedModelRoute> ModelService::BaseRoutes()
{
	std::vector<OI::RpcData::ManagedModelRoute> vRoutes;
	for (const auto& sId : {std::string("DeepSeek"), std::string("GPT")})
	{
		OI::RpcData::ManagedModelRoute stRoute;
		stRoute.sId = sId; stRoute.sSource = "builtin"; stRoute.bEnabled = true;
		stRoute.sPlatformModel = sId == "GPT" ? ServiceSettings::Environment("HEALTHYKEEP_GPT_MODEL") : ServiceSettings::Environment("HEALTHYKEEP_DEEPSEEK_MODEL", "deepseek-flash");
		stRoute.sPersonalModel = PersonalModel(sId);
		stRoute.sPlatformUrl = RouteUrl(sId, false); stRoute.sPersonalUrl = RouteUrl(sId, true);
		stRoute.bImages = stRoute.bPdf = SupportsDocuments(sId, true);
		vRoutes.push_back(std::move(stRoute));
	}
	for (const auto& stSource : CompatibleRoutes())
	{
		OI::RpcData::ManagedModelRoute stRoute;
		stRoute.sId = stSource.sId; stRoute.sSource = "static"; stRoute.bEnabled = true;
		stRoute.sPlatformUrl = stSource.sPlatformUrl; stRoute.sPlatformModel = stSource.sPlatformModel;
		stRoute.sPersonalUrl = stSource.sPersonalUrl; stRoute.sPersonalModel = stSource.sPersonalModel;
		stRoute.bImages = stRoute.bPdf = stSource.bDocuments;
		vRoutes.push_back(std::move(stRoute));
	}
	return vRoutes;
}

std::vector<std::string> ModelService::Providers()
{
	std::vector<std::string> vProviders;
	for (const auto& stRoute : ModelRoutes::All())
	{
		if (stRoute.bEnabled && !stRoute.sPlatformModel.empty())
		{
			vProviders.push_back(stRoute.sId);
		}
	}
	return vProviders;
}

std::vector<std::string> ModelService::KeyProviders()
{
	std::vector<std::string> vProviders;
	for (const auto& stRoute : ModelRoutes::All())
	{
		vProviders.push_back(stRoute.sId);
	}
	return vProviders;
}

std::string ModelService::PersonalModel(const std::string& sProvider)
{
	for (const auto& stRoute : CompatibleRoutes())
	{
		if (stRoute.sId == sProvider)
		{
			return stRoute.sPersonalModel;
		}
	}
	return sProvider == "GPT" ? ServiceSettings::Environment("HEALTHYKEEP_PERSONAL_GPT_MODEL", "gpt-4.1-mini") : ServiceSettings::Environment("HEALTHYKEEP_PERSONAL_DEEPSEEK_MODEL", "deepseek-flash");
}

std::string ModelService::RouteUrl(const std::string& sProvider, bool bPersonal)
{
	for (const auto& stRoute : CompatibleRoutes())
	{
		if (stRoute.sId == sProvider)
		{
			return bPersonal ? stRoute.sPersonalUrl : stRoute.sPlatformUrl;
		}
	}
	if (!bPersonal)
	{
		return sProvider == "GPT" ? ServiceSettings::Environment("HEALTHYKEEP_PLATFORM_GPT_URL", "https://api.openai.com/v1/chat/completions") : ServiceSettings::Environment("HEALTHYKEEP_PLATFORM_DEEPSEEK_URL", "https://api.deepseek.com/v1/chat/completions");
	}
	return sProvider == "GPT" ? ServiceSettings::Environment("HEALTHYKEEP_PERSONAL_GPT_URL", "https://api.openai.com/v1/chat/completions") : ServiceSettings::Environment("HEALTHYKEEP_PERSONAL_DEEPSEEK_URL", "https://api.deepseek.com/v1/chat/completions");
}

static bool PlatformDeepSeekFiles()
{
	return ServiceSettings::Environment("HEALTHYKEEP_DEEPSEEK_FILE_RELAY") == "1";
}

std::string ModelService::DeepSeekFilesUrl(bool bPersonal)
{
	const char* pSetting = bPersonal ? "HEALTHYKEEP_PERSONAL_DEEPSEEK_FILES_URL" : "HEALTHYKEEP_PLATFORM_DEEPSEEK_FILES_URL";
	return ServiceSettings::Environment(pSetting, "https://api.deepseek.com/files");
}

bool ModelService::SupportsDocuments(const std::string& sProvider, bool bPersonal)
{
	for (const auto& stRoute : CompatibleRoutes())
	{
		if (stRoute.sId == sProvider)
		{
			return stRoute.bDocuments;
		}
	}
	if (sProvider == "GPT")
	{
		return bPersonal || ServiceSettings::Environment("HEALTHYKEEP_GPT_DOCUMENTS") == "1";
	}
	if (sProvider == "DeepSeek")
	{
		if (bPersonal)
		{
			return PersonalModel(sProvider) == "deepseek-flash";
		}
		return PlatformDeepSeekFiles() || ServiceSettings::Environment("HEALTHYKEEP_DEEPSEEK_DOCUMENTS") == "1";
	}
	return false;
}

bool ModelService::SupportsImages(const std::string& sProvider, bool bPersonal)
{
	OI::RpcData::ManagedModelRoute stRoute;
	if (ModelRoutes::Find(sProvider, stRoute) && stRoute.sSource == "dynamic")
	{
		return stRoute.bImages;
	}
	return SupportsDocuments(sProvider, bPersonal);
}

bool ModelService::SupportsPdf(const std::string& sProvider, bool bPersonal)
{
	OI::RpcData::ManagedModelRoute stRoute;
	if (ModelRoutes::Find(sProvider, stRoute) && stRoute.sSource == "dynamic")
	{
		return stRoute.bPdf;
	}
	return SupportsDocuments(sProvider, bPersonal);
}

Json::Value ModelService::DecodeModelObject(std::string sText)
{
	sText = ReportText::Trim(sText);
	if (sText.starts_with("```") && sText.ends_with("```"))
	{
		auto iNewline = sText.find('\n');
		RequestError::Check(iNewline != std::string::npos && iNewline + 4 <= sText.size(), 422, "返回格式错误");
		sText = sText.substr(iNewline + 1, sText.size() - iNewline - 4);
	}
	Json::CharReaderBuilder stBuilder;
	Json::CharReaderBuilder::strictMode(&stBuilder.settings_);
	stBuilder["stackLimit"] = 48;
	Json::Value stJson;
	auto pReader = std::unique_ptr<Json::CharReader>(stBuilder.newCharReader());
	RequestError::Check(pReader->parse(sText.data(), sText.data() + sText.size(), &stJson, nullptr) && stJson.isObject() && OI::Rpc::ValidJsonTree(stJson), 422, "返回格式错误");
	return stJson;
}

ModelService::DraftPass ModelService::ValidateDraft(std::string sText, const DraftPass* pBaseline, const std::vector<std::string>& vConflicts, bool bPdf)
{
	auto stJson = DecodeModelObject(std::move(sText));
	if (stJson["metrics"].isArray())
	{
		for (auto& stMetric : stJson["metrics"])
		{
			if (stMetric.isObject())
			{
				const auto& stPage = stMetric["sourcePage"];
				RequestError::Check(stPage.isNull() || (stPage.isIntegral() && stPage.isUInt()), 422, "指标页码格式错误");
				stMetric["sourcePage"] = stPage.isNull() ? 0U : stPage.asUInt();
			}
		}
	}
	OI::RpcData::ReportDraft stDraft;
	RequestError::Check(stDraft.FromJson(stJson), 422, "返回格式错误");
	// 模型必须返回完整协议。生成的 FromJson 同时支持客户端的部分字段更新。
	Json::Value stCanonical;
	stDraft.ToJson(stCanonical);
	RequestError::Check(stCanonical == stJson, 422, "模型指标字段与协议不符");
	RequestError::Check(stDraft.sDay.empty() || ReportDate::Valid(stDraft.sDay), 422, "日期格式错误");
	RequestError::Check(stDraft.sSex == "male" || stDraft.sSex == "female" || stDraft.sSex == "unknown", 422, "体检人性别格式错误");
	if (bPdf && !stDraft.vMetrics.empty())
	{
		IndicatorCatalog::DeduplicateDraft(stDraft.vMetrics);
	}
	DraftPass stPass;
	stPass.sDay = stDraft.sDay;
	stPass.sSex = stDraft.sSex;
	if (pBaseline)
	{
		const auto fnDisputed = [&vConflicts](const OI::RpcData::ReportMetric& stMetric)
		{
			return std::find(vConflicts.begin(), vConflicts.end(), stMetric.sName) != vConflicts.end();
		};
		std::erase_if(stDraft.vMetrics, [&fnDisputed](const auto& stMetric)
		{
			return !fnDisputed(stMetric);
		});
		// Rebuild the full row context before assigning codes to duplicate names and aliases.
		for (const auto& [sCode, stMetric] : pBaseline->mRows)
		{
			if (!fnDisputed(stMetric))
			{
				stDraft.vMetrics.push_back(stMetric);
			}
		}
		if (stDraft.vMetrics.empty())
		{
			return stPass;
		}
	}
	for (const auto& stMetric : IndicatorCatalog::Instance().Parse(stDraft.vMetrics))
	{
		OI::RpcData::ReportMetric stValue;
		stValue.sName = stMetric.sName;
		stValue.sValue = stMetric.sValue;
		stValue.sUnit = stMetric.sUnit;
		stValue.sReference = stMetric.sReference;
		stValue.iSourcePage = stMetric.iSourcePage;
		stPass.mRows[stMetric.sCode] = std::move(stValue);
	}
	return stPass;
}

OI::RpcData::ImportResult ModelService::Reconcile(const std::vector<DraftPass>& vPasses, std::vector<std::string>& vConflicts, bool bPdf)
{
	std::set<std::string> vKeys;
	for (const auto& stPass : vPasses)
	{
		for (const auto& [sKey, stValue] : stPass.mRows)
		{
			vKeys.insert(sKey);
		}
	}
	vConflicts.clear();
	OI::RpcData::ImportResult stResult;
	auto fnReconcileField = [&](std::string DraftPass::*pField, std::string& sResult, const char* pLabel)
	{
		for (size_t iIndex = 0; iIndex < vPasses.size(); ++iIndex)
		{
			const auto& sValue = vPasses[iIndex].*pField;
			for (size_t iOther = iIndex + 1; iOther < vPasses.size(); ++iOther)
			{
				if (sValue == vPasses[iOther].*pField)
				{
					sResult = sValue;
					return;
				}
			}
		}
		vConflicts.emplace_back(pLabel);
	};
	fnReconcileField(&DraftPass::sDay, stResult.sDay, "体检日期");
	fnReconcileField(&DraftPass::sSex, stResult.sSex, "体检人性别");
	for (const auto& sKey : vKeys)
	{
		bool bVoted = false;
		for (size_t iIndex = 0; iIndex < vPasses.size() && !bVoted; ++iIndex)
		{
			auto firstIt = vPasses[iIndex].mRows.find(sKey);
			for (size_t iOther = iIndex + 1; iOther < vPasses.size(); ++iOther)
			{
				auto secondIt = vPasses[iOther].mRows.find(sKey);
				if (firstIt == vPasses[iIndex].mRows.end() && secondIt == vPasses[iOther].mRows.end())
				{
					bVoted = true;
					break;
				}
				if (firstIt == vPasses[iIndex].mRows.end() || secondIt == vPasses[iOther].mRows.end())
				{
					continue;
				}
				const auto& stFirst = firstIt->second;
				const auto& stSecond = secondIt->second;
				const bool bSameReference = stFirst.sReference == stSecond.sReference ||
				                            (bPdf && IndicatorCatalog::SameReference(stFirst.sReference, stSecond.sReference));
				const bool bSameValue = stFirst.sValue == stSecond.sValue || (bPdf && IndicatorCatalog::SameValue(stFirst.sValue, stSecond.sValue));
				if (stFirst.sName == stSecond.sName && stFirst.sUnit == stSecond.sUnit && bSameValue && bSameReference)
				{
					stResult.vMetrics.push_back(stFirst);
					if (stFirst.iSourcePage != stSecond.iSourcePage)
					{
						stResult.vMetrics.back().iSourcePage = 0;
					}
					bVoted = true;
					break;
				}
			}
		}
		if (!bVoted)
		{
			for (const auto& stPass : vPasses)
			{
				auto it = stPass.mRows.find(sKey);
				if (it != stPass.mRows.end() && std::find(vConflicts.begin(), vConflicts.end(), it->second.sName) == vConflicts.end())
				{
					vConflicts.push_back(it->second.sName);
				}
			}
		}
	}
	return stResult;
}

OI::Coro::TaskResult<std::string> ModelService::RequestModel(uint64_t iMemberId, const std::string& sDay, bool bImporting, const ModelRoute& stRoute, const std::string& sInstruction, const std::string& sSource, const std::string& sMimeType, const std::vector<std::string>& vConflicts, std::shared_ptr<RecognitionProgress> pProgress, std::string* pFileId, std::optional<OI::Coro::TaskResult<std::string>>* pUpload)
{
	auto& stManager = ArchiveMgr::Instance();
	OI::RpcData::ChatCompletionRequest stBody;
	stBody.sModel = stRoute.sModel;
	stBody.bStream = pProgress != nullptr;
	OI::RpcData::ChatMessage stSystem;
	stSystem.sRole = "system";
	stSystem.sContent = sInstruction;
	OI::RpcData::ChatMessage stUser;
	stUser.sRole = "user";
	OI::Http::Message stReview;
	if (!vConflicts.empty())
	{
		Json::Value stReviewFields;
		OI::Rpc::ToJsonValue(stReviewFields["conflictFields"], vConflicts);
		ModelPrivacy::FilterFields(stReviewFields);
		if (sMimeType.empty())
		{
			stReviewFields["source"] = sSource;
		}
		RequestError::Check(stReview.SetJson(stReviewFields) == OI_OK, 500, "复核项目编码失败");
	}
	if (sMimeType.empty())
	{
		stUser.sContent = vConflicts.empty() ? sSource : stReview.sBody;
	}
	stBody.vMessages.push_back(std::move(stSystem));
	stBody.vMessages.push_back(std::move(stUser));
	OI::Http::Request stRequest;
	stRequest.sMethod = "POST";
	Json::Value stPayload;
	stBody.ToJson(stPayload);
	if (bImporting && stRoute.sProvider == "DeepSeek")
	{
		stPayload["thinking"]["type"] = "disabled";
	}
	if (sMimeType.empty())
	{
		RequestError::Check(stRequest.SetJson(stPayload) == OI_OK, 500, "模型请求编码失败");
	}
	else
	{
		Json::Value stContent(Json::arrayValue);
		Json::Value stPart;
		if (pFileId)
		{
			stPart["type"] = "file";
			stPart["file_id"] = *pFileId;
		}
		else if (sMimeType == "application/pdf")
		{
			stPart["type"] = "file";
			stPart["file"]["filename"] = "report.pdf";
			stPart["file"]["file_data"] = "data:" + sMimeType + ";base64," + sSource;
		}
		else
		{
			stPart["type"] = "image_url";
			stPart["image_url"]["url"] = "data:" + sMimeType + ";base64," + sSource;
		}
		if (!vConflicts.empty())
		{
			Json::Value stReviewPart;
			stReviewPart["type"] = "text";
			stReviewPart["text"] = std::move(stReview.sBody);
			stContent.append(std::move(stReviewPart));
		}
		stContent.append(stPart);
		stPayload["messages"][1]["content"] = stContent;
		// The base64 representation of an 8 MiB upload exceeds the buffered SetJson limit.
		Json::StreamWriterBuilder stWriter;
		stWriter["indentation"] = "";
		stWriter["emitUTF8"] = true;
		stRequest.sContentType = "application/json";
		stRequest.sBody = Json::writeString(stWriter, stPayload);
	}
	if (pProgress)
	{
		RequestError::Check(!pProgress->WorkCancelled(), 499, "识别已取消");
	}
	if (!stRoute.bPersonal)
	{
		co_await stManager.ReserveModel(iMemberId, sDay, bImporting, stRoute.sProvider);
	}
	std::exception_ptr pFailure;
	try
	{
		if (pUpload)
		{
			if (!pUpload->has_value())
			{
				if (pProgress)
				{
					pProgress->Parsing();
				}
				pUpload->emplace(UploadDeepSeekPdf(DeepSeekFilesUrl(stRoute.bPersonal), stRoute.sApiKey, sSource));
			}
			const auto sUploadedId = co_await pUpload->value();
			if (pFileId->empty())
			{
				*pFileId = sUploadedId;
				if (pProgress)
				{
					pProgress->Round(2);
				}
			}
			RequestError::Check(!pProgress || !pProgress->WorkCancelled(), 499, "识别已取消");
			auto& stContent = stPayload["messages"][1]["content"];
			stContent[stContent.size() - 1]["file_id"] = *pFileId;
			RequestError::Check(stRequest.SetJson(stPayload) == OI_OK, 500, "文件请求编码失败");
		}
		co_return co_await SendModel(stRoute, stRequest, pProgress);
	}
	catch (...)
	{
		pFailure = std::current_exception();
	}
	if (!stRoute.bPersonal)
	{
		co_await stManager.RefundModel(iMemberId, sDay, bImporting, stRoute.sProvider);
	}
	std::rethrow_exception(pFailure);
}

OI::Coro::TaskResult<std::string> ModelService::SendModel(const ModelRoute& stRoute, OI::Http::Request& stRequest, std::shared_ptr<RecognitionProgress> pProgress)
{
	const auto& sUrl = stRoute.sUrl;
	RequestError::Check(sUrl.starts_with("https://") && !stRoute.sApiKey.empty(), 503, "模型线路需要 HTTPS 和有效密钥");
	stRequest.vHeaders.emplace_back("Authorization", "Bearer " + stRoute.sApiKey);
	std::shared_ptr<ModelStreamSink> pSink;
	if (pProgress)
	{
		pSink = std::make_shared<ModelStreamSink>(pProgress);
		stRequest.pBodySink = pSink;
		pProgress->Attach(pSink);
	}
	OI::Http::ClientOptions stOptions;
	stOptions.iTimeoutMilliseconds = pProgress ? 300000 : 75000;
	stOptions.sCaFile = ServiceSettings::Environment("HEALTHYKEEP_PERSONAL_CA");
	auto stResponse = co_await OI::Http::Client::SendUrl(sUrl, stRequest, stOptions);
	RequestError::Check(!pSink || !pSink->Idle(), 504, "连续 100 秒未收到模型输出");
	RequestError::Check(stResponse.iCode != OI_ERR_TIMEOUT, 504, pProgress ? "本轮模型识别超过 5 分钟" : "模型响应超时");
	RequestError::Check(stResponse.iCode == OI_OK, 502, "模型连接失败");
	if (stResponse.iStatus != 200)
	{
		if (pSink)
		{
			stResponse.sBody = std::move(pSink->sRaw);
		}
		throw ModelResponseError(stResponse, stRoute.sApiKey);
	}
	std::string sAnswer;
	if (pSink && pSink->Complete())
	{
		sAnswer = ReportText::Trim(std::move(pSink->sAnswer));
	}
	else
	{
		if (pSink)
		{
			stResponse.sBody = std::move(pSink->sRaw);
		}
		OI::RpcData::ChatCompletionResponse stPacket;
		if (stResponse.GetJson(stPacket) == OI_OK && !stPacket.vChoices.empty())
		{
			sAnswer = ReportText::Trim(stPacket.vChoices[0].stMessage.sContent);
		}
	}
	RequestError::Check(!sAnswer.empty(), 502, "模型响应格式错误");
	co_return ProviderKey::Redact(std::move(sAnswer), stRoute.sApiKey);
}

OI::Coro::TaskResult<OI::RpcData::ImportResult> ModelService::Import(uint64_t iMemberId, const ModelRoute& stRoute, const std::string& sSource, const std::string& sMimeType, std::shared_ptr<RecognitionProgress> pProgress, std::string* pFileId)
{
	co_await IndicatorCatalog::Instance().Refresh();
	const auto sPrompt = PromptText(m_stPrompts.vTranscription);
	std::vector<DraftPass> vPasses;
	std::vector<std::string> vConflicts;
	std::string sDay = ReportDate::Today();
	std::string sFiltered;
	if (sMimeType.empty())
	{
		sFiltered = ModelPrivacy::FilterText(sSource);
		RequestError::Check(!ReportText::Trim(sFiltered).empty(), 400, "去除身份信息后没有可识别的文本");
	}
	const auto& sModelSource = sMimeType.empty() ? sFiltered : sSource;
	std::optional<OI::Coro::TaskResult<std::string>> stUpload;
	for (int32_t iAttempt : {2, 3})
	{
		if (pProgress)
		{
			pProgress->Round(iAttempt);
		}
		std::string sInstruction = sPrompt;
		if (iAttempt == 3 && !vConflicts.empty())
		{
			sInstruction += "\n" + PromptText(m_stPrompts.vConflictReview);
		}
		const int32_t iCalls = iAttempt == 2 ? 2 : 1;
		std::vector<OI::Coro::TaskResult<std::string>> vTasks;
		vTasks.reserve(iCalls);
		for (int32_t iCall = 0; iCall < iCalls; ++iCall)
		{
			vTasks.push_back(RequestModel(iMemberId, sDay, true, stRoute, sInstruction, sModelSource, sMimeType, vConflicts, pProgress, pFileId, pFileId ? &stUpload : nullptr));
		}
		auto vAnswers = co_await OI::Coro::WhenAll(std::move(vTasks));
		if (pProgress)
		{
			pProgress->Compare();
		}
		for (auto& sAnswer : vAnswers)
		{
			try
			{
				const auto* pBaseline = vConflicts.empty() ? nullptr : &vPasses.front();
				vPasses.push_back(ValidateDraft(std::move(sAnswer), pBaseline, vConflicts, sMimeType == "application/pdf"));
			}
			catch (const std::exception&)
			{
				continue;
			}
		}
		if (vPasses.size() >= 2)
		{
			auto stResult = Reconcile(vPasses, vConflicts, sMimeType == "application/pdf");
			if (vConflicts.empty() && !stResult.vMetrics.empty())
			{
				stResult.iAttempts = iAttempt;
				co_return stResult;
			}
		}
	}
	std::string sReason = "已达 3 次识别上限，未能核实";
	if (vConflicts.empty())
	{
		sReason += "返回格式或指标";
	}
	else
	{
		for (size_t iIndex = 0; iIndex < std::min<size_t>(12, vConflicts.size()); ++iIndex)
		{
			sReason += vConflicts[iIndex] + " ";
		}
	}
	throw RequestError(422, sReason + "。请核对原文后重试。");
}

ModelService::AnalysisMode ModelService::GetAnalysisMode(bool bHistoryOnly, bool bRegenerate)
{
	if (bHistoryOnly)
	{
		return AnalysisMode::Lookup;
	}
	return bRegenerate ? AnalysisMode::Regenerate : AnalysisMode::Generate;
}

OI::Coro::TaskResult<OI::RpcData::SummaryResult> ModelService::Summary(uint64_t iMemberId, const ModelRoute& stRoute, AnalysisMode eMode)
{
	auto& stManager = ArchiveMgr::Instance();
	auto vHistory = co_await stManager.History(iMemberId);
	RequestError::Check(vHistory.size() >= 2, 400, "至少需要两份报告");
	for (size_t iIndex = 0; iIndex < 2; ++iIndex)
	{
		std::erase_if(vHistory[iIndex].vMetrics, [](const auto& stMetric)
		{
			return stMetric.sValue.empty();
		});
	}
	auto vComparison = IndicatorCatalog::Instance().Compare(vHistory[0], &vHistory[1]);
	RequestError::Check(!vComparison.empty(), 400, "最近两份报告均无适用的指标原值");
	Json::Value stFacts;
	stFacts["dates"].append(vHistory[1].sDay);
	stFacts["dates"].append(vHistory[0].sDay);
	auto& stComparison = stFacts["comparison"];
	stComparison = Json::arrayValue;
	for (const auto& stItem : vComparison)
	{
		Json::Value stFact;
		stFact["name"] = stItem.sName;
		const auto fnReading = [](const OI::RpcData::ArchivedMetric& stMetric)
		{
			Json::Value stReading;
			if (!stMetric.sValue.empty())
			{
				stReading["value"] = stMetric.sValue;
				stReading["unit"] = stMetric.sUnit;
				stReading["reference"] = stMetric.sReference;
			}
			return stReading;
		};
		stFact["current"] = fnReading(stItem.stCurrent);
		stFact["previous"] = fnReading(stItem.stPrevious);
		stComparison.append(std::move(stFact));
	}
	ModelPrivacy::FilterFields(stFacts);
	OI::Http::Message stMessage;
	RequestError::Check(stMessage.SetJson(stFacts) == OI_OK, 500, "摘要生成失败");
	const auto sInstruction = PromptText(m_stPrompts.vSummary);
	OI::RpcData::AnalysisEntry stEntry;
	stEntry.sTitle = "体检报告对比";
	stEntry.sThroughDay = vHistory[0].sDay;
	stEntry.sContextDay = vHistory[1].sDay;
	stEntry.sScope = "comparison";
	std::map<uint64_t, uint32_t> mInputs{{vHistory[0].iId, vHistory[0].iRevision}, {vHistory[1].iId, vHistory[1].iRevision}};
	co_return co_await CachedAnalysis(iMemberId, stRoute, sInstruction, stMessage.sBody, std::move(stEntry), std::move(mInputs), eMode);
}

OI::Coro::TaskResult<OI::RpcData::SummaryResult> ModelService::CachedAnalysis(uint64_t iMemberId, const ModelRoute& stRoute, const std::string& sInstruction, const std::string& sFacts, OI::RpcData::AnalysisEntry stEntry, std::map<uint64_t, uint32_t> mInputs, AnalysisMode eMode, std::string sSelectionKey, std::shared_ptr<RecognitionProgress> pProgress)
{
	auto& stManager = ArchiveMgr::Instance();
	stEntry.sProvider = stRoute.sProvider;
	const auto sFactsFingerprint = MemberCredential::Digest(sInstruction + "|" + stRoute.sProvider + "|" + stRoute.sModel + "|" + stRoute.sUrl + (stRoute.bPersonal ? "|personal" : "") + "|" + sFacts);
	const auto sInputFingerprint = sSelectionKey.empty() ? sFactsFingerprint : MemberCredential::Digest(sFactsFingerprint + "|" + sSelectionKey);
	OI::RpcData::SummaryResult stResult;
	if (eMode != AnalysisMode::Regenerate)
	{
		const auto sLegacyFingerprint = sSelectionKey.empty() ? std::string{} : sFactsFingerprint;
		co_await stManager.LoadSummary(iMemberId, sInputFingerprint, stResult, eMode == AnalysisMode::Generate, sLegacyFingerprint, stEntry.sThroughDay, stEntry.sScope);
		if (eMode == AnalysisMode::Lookup || stResult.bCached)
		{
			co_return stResult;
		}
	}
	ModelSlot stSlot(m_stModelInUse);
	auto sDay = ReportDate::Today();
	if (pProgress)
	{
		pProgress->Round(0);
	}
	stEntry.sFingerprint = eMode == AnalysisMode::Regenerate ? AuthService::RandomHex(32) : sInputFingerprint;
	const auto sSummary = co_await RequestModel(iMemberId, sDay, false, stRoute, sInstruction, sFacts, {}, {}, pProgress);
	co_await stManager.SaveSummary(iMemberId, sInputFingerprint, mInputs, stEntry, sSummary, stResult);
	co_return stResult;
}

OI::Coro::TaskResult<ServiceStatus> ModelService::AnalyzeTrend(uint64_t iMemberId, bool bTls, bool bHistoryOnly, const OI::RpcData::MetricTrendRequest& stSelection, OI::RpcData::SummaryResult& stResult, std::shared_ptr<RecognitionProgress> pProgress)
{
	const auto sInstruction = PromptText(m_stPrompts.vTrend);
	try
	{
		RequestError::Check(bHistoryOnly || stSelection.bConsent, 400, "请确认向所选模型发送该指标历史");
		RequestError::Check(!stSelection.sCode.empty() && stSelection.sCode.size() <= 512 && ReportDate::Valid(stSelection.sThroughDay), 400, "指标或截止日期无效");
		const auto vHistory = co_await ArchiveMgr::Instance().History(iMemberId);
		const auto itSelected = std::find_if(vHistory.begin(), vHistory.end(), [&stSelection](const auto& stReport)
		{
			return stReport.sDay <= stSelection.sThroughDay;
		});
		RequestError::Check(itSelected != vHistory.end(), 400, "截止日期前没有体检报告");
		std::map<uint64_t, uint32_t> mInputs;
		OI::RpcData::MetricTrendFacts stFacts;
		for (auto itReport = vHistory.rbegin(); itReport != vHistory.rend(); ++itReport)
		{
			if (itReport->sDay > stSelection.sThroughDay)
			{
				break;
			}
			for (const auto& stMetric : itReport->vMetrics)
			{
				if (!stMetric.sValue.empty() && stMetric.sCode == stSelection.sCode && (itReport->sSex == itSelected->sSex || IndicatorCatalog::Instance().CommonMetric(stMetric)))
				{
					mInputs.emplace(itReport->iId, itReport->iRevision);
					stFacts.sName = stMetric.sName;
					auto& stPoint = stFacts.vObservations.emplace_back();
					stPoint.sDay = itReport->sDay;
					stPoint.sValue = stMetric.sValue;
					stPoint.sUnit = stMetric.sUnit;
					stPoint.sReference = stMetric.sReference;
					break;
				}
			}
		}
		RequestError::Check(stFacts.vObservations.size() >= 2, 400, "同一指标至少需要两次记录");
		const auto& sScope = stSelection.sScope;
		const bool bContext = sScope == "source" || sScope == "report";
		const bool bLegacy = !stSelection.sContextDay.empty();
		std::set<std::string> vDays(stSelection.vDays.begin(), stSelection.vDays.end());
		const std::set<uint64_t> vFiles(stSelection.vSourceIds.begin(), stSelection.vSourceIds.end());
		RequestError::Check(bContext || sScope.empty() || sScope == "metric", 400, "趋势分析范围无效");
		if (bLegacy)
		{
			RequestError::Check(bContext && vDays.empty() && vFiles.empty(), 400, "报告范围重复");
			vDays.insert(stSelection.sContextDay);
		}
		else if (sScope == "source")
		{
			RequestError::Check(!vFiles.empty() && !vFiles.count(0) && vDays.empty(), 400, "请选择导入文件");
		}
		else
		{
			RequestError::Check(vFiles.empty() && (bContext != vDays.empty()), 400, "报告日期与分析范围不符");
		}
		for (const auto& sDay : vDays)
		{
			RequestError::Check(ReportDate::Valid(sDay) && sDay <= stSelection.sThroughDay, 400, "分析日期无效");
		}
		Json::Value stPayload;
		stFacts.ToJson(stPayload);
		std::string sContextDays;
		if (bContext)
		{
			stPayload["scope"] = sScope;
			auto& stReports = stPayload["reports"];
			stReports = Json::arrayValue;
			std::set<uint64_t> vFoundFiles;
			for (auto itReport = vHistory.rbegin(); itReport != vHistory.rend(); ++itReport)
			{
				const auto& stReport = *itReport;
				if (stReport.sDay > stSelection.sThroughDay || (!vDays.empty() && !vDays.count(stReport.sDay)))
				{
					continue;
				}
				uint64_t iLegacySource = 0;
				if (bLegacy && sScope == "source")
				{
					const auto it = std::find_if(stReport.vMetrics.begin(), stReport.vMetrics.end(), [&stSelection](const auto& stMetric)
					{
						return stMetric.sCode == stSelection.sCode && !stMetric.sValue.empty();
					});
					RequestError::Check(it != stReport.vMetrics.end() && it->iSourceId && (stReport.sSex == itSelected->sSex || IndicatorCatalog::Instance().CommonMetric(*it)), 400, "该记录未关联导入文件");
					iLegacySource = it->iSourceId;
				}
				Json::Value stContext;
				stContext["day"] = stReport.sDay;
				auto& stRows = stContext["metrics"];
				for (const auto& stMetric : stReport.vMetrics)
				{
					if (stMetric.sValue.empty() || (sScope == "source" && !vFiles.count(stMetric.iSourceId) && !(iLegacySource && iLegacySource == stMetric.iSourceId)) ||
					    (stReport.sSex != itSelected->sSex && !IndicatorCatalog::Instance().CommonMetric(stMetric)))
					{
						continue;
					}
					if (sScope == "source" && !bLegacy)
					{
						vFoundFiles.insert(stMetric.iSourceId);
					}
					Json::Value stRow;
					stRow["name"] = stMetric.sName;
					stRow["value"] = stMetric.sValue;
					stRow["unit"] = stMetric.sUnit;
					stRow["reference"] = stMetric.sReference;
					stRows.append(std::move(stRow));
				}
				if (!stRows.empty())
				{
					sContextDays += sContextDays.empty() ? stReport.sDay : "、" + stReport.sDay;
					mInputs.emplace(stReport.iId, stReport.iRevision);
					stReports.append(std::move(stContext));
				}
			}
			RequestError::Check(!stReports.empty() && (vDays.empty() || vDays.size() == stReports.size()) && vFoundFiles == vFiles, 400, "所选范围没有可发送的记录");
		}
		OI::Http::Message stMessage;
		ModelPrivacy::FilterFields(stPayload);
		RequestError::Check(stMessage.SetJson(stPayload) == OI_OK, 413, "趋势数据过大，请缩小分析范围");
		const auto stRoute = co_await ProviderKey::Resolve(iMemberId, stSelection.sProvider, bTls, bHistoryOnly);
		OI::RpcData::AnalysisEntry stEntry;
		stEntry.sTitle = stFacts.sName + "比对";
		stEntry.sThroughDay = stSelection.sThroughDay;
		stEntry.sContextDay = std::move(sContextDays);
		stEntry.sScope = sScope.empty() ? "metric" : sScope;
		OI::RpcData::MetricTrendRequest stIdentity;
		stIdentity.sCode = stSelection.sCode;
		stIdentity.sThroughDay = stSelection.sThroughDay;
		stIdentity.sScope = stEntry.sScope;
		stIdentity.vDays.assign(vDays.begin(), vDays.end());
		stIdentity.vSourceIds.assign(vFiles.begin(), vFiles.end());
		OI::Http::Message stIdentityJson;
		RequestError::Check(stIdentityJson.SetJson(stIdentity) == OI_OK, 400, "趋势分析范围无效");
		stResult = co_await CachedAnalysis(iMemberId, stRoute, sInstruction, stMessage.sBody, std::move(stEntry), std::move(mInputs), GetAnalysisMode(bHistoryOnly, stSelection.bRegenerate), std::move(stIdentityJson.sBody), pProgress);
		co_return ServiceStatus{};
	}
	catch (const std::exception& stError)
	{
		co_return ServiceStatus::FromException(stError);
	}
}

OI::Coro::TaskResult<ServiceStatus> ModelService::SuggestStandard(uint64_t iActorId, bool bTls, const OI::RpcData::StandardSuggestionRequest& stInput, OI::RpcData::StandardSuggestion& stResult)
{
	const auto sPrompt = PromptText(m_stPrompts.vStandardMatching);
	try
	{
		RequestError::Check(stInput.bConsent, 400, "请确认向所选模型发送关键词和标准目录");
		const auto stRoute = co_await ProviderKey::Resolve(iActorId, stInput.sProvider, bTls);
		const auto fnValidText = [](const std::string& sText)
		{
			return sText.size() <= 320 && std::none_of(sText.begin(), sText.end(), [](unsigned char iByte)
			{
				return iByte < 0x20 || iByte == 0x7f;
			}) && std::count_if(sText.begin(), sText.end(), [](unsigned char iByte)
			{
				return (iByte & 0xc0) != 0x80;
			}) <= 80;
		};
		OI::RpcData::StandardMatchFacts stFacts;
		stFacts.sKeyword = ReportText::Trim(stInput.sName);
		stFacts.sUnit = ReportText::Trim(stInput.sUnit);
		stFacts.sSex = IndicatorCatalog::ReportSex(stInput.sSex);
		RequestError::Check(!stFacts.sKeyword.empty() && fnValidText(stFacts.sKeyword) && fnValidText(stFacts.sUnit), 400, "请输入不超过 80 字的项目关键词和单位");
		OI::RpcData::StandardCatalogResult stCatalog;
		const auto stStatus = co_await IndicatorCatalog::Instance().ListStandards(stFacts.sSex, stCatalog);
		if (stStatus.iCode != OI_OK)
		{
			co_return stStatus;
		}
		stFacts.vStandards = std::move(stCatalog.vStandards);
		OI::Http::Message stMessage;
		Json::Value stOutbound;
		stFacts.ToJson(stOutbound);
		ModelPrivacy::FilterFields(stOutbound);
		RequestError::Check(!stOutbound["keyword"].asString().empty(), 400, "关键词含身份信息，请只填写检查名称");
		RequestError::Check(stMessage.SetJson(stOutbound) == OI_OK, 503, "标准目录过大，无法发送给模型");
		ModelSlot stSlot(m_stModelInUse);
		auto sAnswer = co_await RequestModel(iActorId, ReportDate::Today(), false, stRoute, sPrompt, stMessage.sBody);
		RequestError::Check(sAnswer.size() <= 8192, 422, "模型标签建议过长");
		const auto stReply = DecodeModelObject(std::move(sAnswer));
		RequestError::Check(stResult.FromJson(stReply), 422, "模型标签格式错误");
		Json::Value stCanonical;
		stResult.ToJson(stCanonical);
		RequestError::Check(stCanonical == stReply && stResult.sKeyword == stFacts.sKeyword, 422, "模型返回的标签与输入格式不符");
		if (!stResult.sCode.empty())
		{
			const auto it = std::find_if(stFacts.vStandards.begin(), stFacts.vStandards.end(), [&stResult](const auto& stStandard)
			{
				return stStandard.sCode == stResult.sCode;
			});
			RequestError::Check(it != stFacts.vStandards.end(), 422, "模型建议的标准编号不在目录中");
			stResult.sGroup = it->sGroup;
			stResult.sName = it->sName;
			stResult.sSexScope = it->sSexScope;
			stResult.bIsPrivate = it->bIsPrivate;
		}
		else
		{
			stResult.sGroup = ReportText::Trim(stResult.sGroup);
			stResult.sName = ReportText::Trim(stResult.sName);
			RequestError::Check(!stResult.sGroup.empty() && !stResult.sName.empty() && fnValidText(stResult.sGroup) && fnValidText(stResult.sName), 422, "模型建议的大分组或小项目无效");
			RequestError::Check(stResult.sSexScope == "all" || stResult.sSexScope == "male" || stResult.sSexScope == "female", 422, "模型建议的适用性别无效");
			if (stResult.sSexScope != "all")
			{
				// 体检人的性别本身不能证明项目为专属。保守采用关键词中明示的部位或性别。
				const std::vector<std::string> vMale{"男性专用", "男性专属", "前列腺", "睾丸", "精囊", "精子", "精液"};
				const std::vector<std::string> vFemale{"女性专用", "女性专属", "子宫", "宫颈", "卵巢", "输卵管", "阴道", "外阴"};
				const auto fnHasTerm = [&stFacts](const auto& vTerms)
				{
					return std::any_of(vTerms.begin(), vTerms.end(), [&stFacts](const auto& sTerm)
					{
						return stFacts.sKeyword.find(sTerm) != std::string::npos;
					});
				};
				const bool bMale = fnHasTerm(vMale);
				const bool bFemale = fnHasTerm(vFemale);
				if (stResult.sSexScope != stFacts.sSex || bMale == bFemale || (bMale && stResult.sSexScope != "male") || (bFemale && stResult.sSexScope != "female"))
				{
					stResult.sSexScope = "all";
				}
			}
		}
		co_return ServiceStatus{};
	}
	catch (const std::exception& stError)
	{
		co_return ServiceStatus::FromException(stError);
	}
}

OI::Coro::TaskResult<ServiceStatus> ModelService::ImportDraft(uint64_t iMemberId, bool bTls, const OI::RpcData::ModelSelection& stSelection, OI::RpcData::ImportResult& stResult, std::shared_ptr<RecognitionProgress> pProgress)
{
	try
	{
		RequestError::Check(stSelection.bConsent, 400, "请确认向所选模型发送报告");
		const auto stRoute = co_await ProviderKey::Resolve(iMemberId, stSelection.sProvider, bTls);
		const auto sSource = ReportText::Trim(stSelection.sText);
		auto iCount = std::count_if(sSource.begin(), sSource.end(), [](unsigned char iByte)
		{
			return (iByte & 0xc0) != 0x80;
		});
		RequestError::Check(iCount > 0 && iCount <= 30000, 400, "请提供 1 至 30000 字的报告");
		stResult = co_await Import(iMemberId, stRoute, sSource, {}, pProgress);
		co_return ServiceStatus{};
	}
	catch (const std::exception& stError)
	{
		co_return ServiceStatus::FromException(stError);
	}
}

OI::Coro::TaskResult<ServiceStatus> ModelService::ImportDocument(uint64_t iMemberId, bool bTls, const OI::RpcData::ModelSelection& stSelection, const std::string& sMimeType, const std::string& sFile, OI::RpcData::ImportResult& stResult, std::shared_ptr<RecognitionProgress> pProgress)
{
	try
	{
		RequestError::Check(stSelection.bConsent, 400, "请确认向所选模型发送文件");
		ReportFile::Validate(sMimeType, sFile);
		const auto stRoute = co_await ProviderKey::Resolve(iMemberId, stSelection.sProvider, bTls);
		RequestError::Check(sMimeType == "application/pdf" ? stRoute.bPdf : stRoute.bImages, 400, "所选模型未启用该文件识别");
		if (stRoute.sProvider == "DeepSeek" && sMimeType == "application/pdf" && (stRoute.bPersonal || PlatformDeepSeekFiles()))
		{
			std::string sId;
			std::exception_ptr pFailure;
			try
			{
				RequestError::Check(!pProgress || !pProgress->WorkCancelled(), 499, "识别已取消");
				stResult = co_await Import(iMemberId, stRoute, sFile, sMimeType, pProgress, &sId);
			}
			catch (...)
			{
				pFailure = std::current_exception();
			}
			if (!sId.empty())
			{
				co_await DeleteDeepSeekPdf(DeepSeekFilesUrl(stRoute.bPersonal) + "/" + sId, stRoute.sApiKey);
			}
			if (pFailure)
			{
				std::rethrow_exception(pFailure);
			}
			co_return ServiceStatus{};
		}
		std::string sEncoded(4 * ((sFile.size() + 2) / 3) + 1, '\0');
		const int iEncoded = EVP_EncodeBlock(reinterpret_cast<unsigned char*>(sEncoded.data()), reinterpret_cast<const unsigned char*>(sFile.data()), static_cast<int>(sFile.size()));
		RequestError::Check(iEncoded > 0, 500, "文件编码失败");
		sEncoded.resize(static_cast<size_t>(iEncoded));
		stResult = co_await Import(iMemberId, stRoute, sEncoded, sMimeType, pProgress);
		if (sMimeType.starts_with("image/"))
		{
			for (auto& stMetric : stResult.vMetrics)
			{
				stMetric.iSourcePage = 1;
			}
		}
		co_return ServiceStatus{};
	}
	catch (const std::exception& stError)
	{
		co_return ServiceStatus::FromException(stError);
	}
}

OI::Coro::TaskResult<ServiceStatus> ModelService::Summarize(uint64_t iMemberId, bool bTls, bool bHistoryOnly, const OI::RpcData::AnalysisRequest& stSelection, OI::RpcData::SummaryResult& stResult)
{
	try
	{
		RequestError::Check(bHistoryOnly || stSelection.bConsent, 400, "请确认向所选模型发送文字");
		const auto stRoute = co_await ProviderKey::Resolve(iMemberId, stSelection.sProvider, bTls, bHistoryOnly);
		stResult = co_await Summary(iMemberId, stRoute, GetAnalysisMode(bHistoryOnly, stSelection.bRegenerate));

		co_return ServiceStatus{};
	}
	catch (const std::exception& stError)
	{
		co_return ServiceStatus::FromException(stError);
	}
}
